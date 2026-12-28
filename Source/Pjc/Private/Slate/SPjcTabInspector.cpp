// Copyright Ashot Barkhudaryan. All Rights Reserved.

#include "Slate/SPjcTabInspector.h"
#include "Slate/PjcActions.h"
#include "Slate/PjcTabs.h"
#include "Slate/PjcWidgets.h"
#include "Slate/SPjcClassBar.h"
#include "Slate/SPjcDialog.h"
#include "Slate/SPjcScanBar.h"
#include "Slate/SPjcToolFrame.h"
#include "PjcFormat.h"
#include "PjcSettings.h"
#include "PjcShim.h"
#include "PjcStyles.h"
#include "PjcSubsystem.h"
#include "PjcUnused.h"
// Engine Headers
#include "ContentBrowserModule.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "HAL/PlatformApplicationMisc.h"
#include "IContentBrowserSingleton.h"
#include "Misc/PackageName.h"
#include "Misc/ScopedSlowTask.h"
#include "Styling/CoreStyle.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Input/SMenuAnchor.h"
#include "Widgets/Input/SSearchBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Layout/SSplitter.h"
#include "Widgets/Layout/SWrapBox.h"
#include "Widgets/Notifications/SNotificationList.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Views/SExpanderArrow.h"
#include "Widgets/Views/SHeaderRow.h"
#include "Widgets/Views/STableRow.h"

namespace
{
	// unity builds join files: names unique to this file

	// a level with more rows is grouped by class; a group shows this many at first, Show more adds MorePage
	constexpr int32 PjcInspectorGroupAt = 12;
	constexpr int32 PjcInspectorPage = 50;
	constexpr int32 PjcInspectorMorePage = 100;
	constexpr int32 PjcInspectorMaxChain = 6;
	constexpr int32 PjcInspectorMaxList = 8;
	constexpr int64 PjcInspectorAskAbove = 200ll * 1024 * 1024;

	const FName PjcInspectorColAsset {TEXT("Asset")};
	const FName PjcInspectorColKind {TEXT("Kind")};
	const FName PjcInspectorColWhere {TEXT("Where")};
	const FName PjcInspectorColMeta {TEXT("Meta")};
	const FName PjcInspectorColGo {TEXT("Go")};

	FLinearColor PjcInspectorColor(const FName Name) {
		return PjcWidgets::GetColor(Name);
	}

	// status as text shows it: the light shade of each status color
	FName PjcInspectorStatusColorName(const EPjcAssetStatus Status, const bool bScanned) {
		if (!bScanned) return TEXT("ProjectCleaner.Color.Muted");
		switch (Status) {
			case EPjcAssetStatus::Unused :	   return TEXT("ProjectCleaner.Color.Red");
			case EPjcAssetStatus::EditorOnly : return TEXT("ProjectCleaner.Color.Editor");
			case EPjcAssetStatus::Review :	   return TEXT("ProjectCleaner.Color.Review");
			default :						   return TEXT("ProjectCleaner.Color.Ok");
		}
	}

	FLinearColor PjcInspectorStatusColor(const EPjcAssetStatus Status, const bool bScanned) {
		return PjcInspectorColor(PjcInspectorStatusColorName(Status, bScanned));
	}

	const TCHAR* PjcInspectorStatusText(const EPjcAssetStatus Status, const bool bScanned) {
		if (!bScanned) return TEXT("Not scanned");
		switch (Status) {
			case EPjcAssetStatus::Unused :	   return TEXT("Unused");
			case EPjcAssetStatus::EditorOnly : return TEXT("Editor only");
			case EPjcAssetStatus::Review :	   return TEXT("Review");
			default :						   return TEXT("Used");
		}
	}

	// sort order of what uses an asset: used first, then editor only and review, not scanned, unused last
	int32 PjcInspectorStatusRank(const EPjcAssetStatus Status, const bool bScanned) {
		if (!bScanned) return 2;
		switch (Status) {
			case EPjcAssetStatus::Unused :	   return 3;
			case EPjcAssetStatus::EditorOnly :
			case EPjcAssetStatus::Review :	   return 1;
			default :						   return 0;
		}
	}

	const TCHAR* PjcInspectorKindText(const EPjcLinkKind Kind) {
		switch (Kind) {
			case EPjcLinkKind::Soft :		return TEXT("soft");
			case EPjcLinkKind::EditorOnly : return TEXT("editor only");
			default :						return TEXT("hard");
		}
	}

	const TCHAR* PjcInspectorKindToolTip(const EPjcLinkKind Kind) {
		switch (Kind) {
			case EPjcLinkKind::Soft :		return TEXT("Soft reference. Loads on demand, by path");
			case EPjcLinkKind::EditorOnly : return TEXT("Editor-only reference. Used in the editor, not cooked");
			default :						return TEXT("Hard reference. Loads with the asset");
		}
	}

	FName PjcInspectorKindColor(const EPjcLinkKind Kind) {
		switch (Kind) {
			case EPjcLinkKind::Soft :		return TEXT("ProjectCleaner.Color.SoftLink");
			case EPjcLinkKind::EditorOnly : return TEXT("ProjectCleaner.Color.Editor");
			default :						return TEXT("ProjectCleaner.Color.Muted");
		}
	}

	// Who keeps a root used, in a few words
	const TCHAR* PjcInspectorSourceTitle(const EPjcUsageReason Reason) {
		switch (Reason) {
			case EPjcUsageReason::Primary :
			case EPjcUsageReason::ConfigFolder :		return TEXT("Asset Manager");
			case EPjcUsageReason::PrimaryClass :		return TEXT("Primary class");
			case EPjcUsageReason::EngineReferenced :	return TEXT("Engine or plugins");
			case EPjcUsageReason::Indirect :			return TEXT("Source & config");
			case EPjcUsageReason::Excluded :			return TEXT("Exclusion");
			case EPjcUsageReason::Cinematic :			return TEXT("Cinematics");
			case EPjcUsageReason::Editor :				return TEXT("Editor asset");
			case EPjcUsageReason::Splash :				return TEXT("Splash folder");
			case EPjcUsageReason::EditorSource :		return TEXT("Editor code");
			case EPjcUsageReason::GameplayCue :			return TEXT("GameplayCue");
			case EPjcUsageReason::Megascans :			return TEXT("Megascans");
			case EPjcUsageReason::Localized :			return TEXT("Localization");
			case EPjcUsageReason::FolderLabelAsset :
			case EPjcUsageReason::FolderLabel :			return TEXT("Folder label");
			case EPjcUsageReason::CookPackaged :		return TEXT("Last cook");
			case EPjcUsageReason::GameplayCueNotFired : return TEXT("Cue not triggered");
			case EPjcUsageReason::EngineContentOnly :	return TEXT("Engine content only");
			case EPjcUsageReason::FolderInCode :		return TEXT("Folder in code");
			default :									return TEXT("Root");
		}
	}

	FString PjcInspectorPlural(const int32 Num, const FString& One) {
		return PjcFormat::Plural(Num, One);
	}

	FString PjcInspectorSteps(const int32 Steps) {
		return Steps == 0 ? FString {TEXT("itself a root")} : PjcInspectorPlural(Steps, TEXT("step"));
	}

	// Plural of a class label: "Level Sequences", "Blueprint Classes"
	FString PjcInspectorClassPlural(const int32 Num, const FString& Label) {
		if (Num == 1) return Label;
		return Label.EndsWith(TEXT("s")) ? Label + TEXT("es") : Label + TEXT("s");
	}

	FString PjcInspectorShortName(const FName Package) {
		return FPackageName::GetShortName(Package);
	}

	TSharedRef<SWidget> PjcInspectorText(const FString& Text, const FName Color = NAME_None, const bool bMono = false) {
		// clang-format off
		return SNew(STextBlock)
			.Text(FText::FromString(Text))
			.Font(bMono ? PjcWidgets::GetFontMono(9) : FPjcStyles::GetFont("Regular", 9))
			.ColorAndOpacity(Color.IsNone() ? FSlateColor::UseForeground() : FSlateColor {PjcInspectorColor(Color)});
		// clang-format on
	}

	// A number of the answer: mono, bright
	TSharedRef<SWidget> PjcInspectorNumber(const FString& Text) {
		return SNew(STextBlock)
			.Text(FText::FromString(Text))
			.Font(PjcWidgets::GetFontMono(9))
			.ColorAndOpacity(PjcInspectorColor("ProjectCleaner.Color.Strong"));
	}

	// Small caption: bold, upper case, muted
	TSharedRef<SWidget> PjcInspectorCaption(const FString& Text, const FString& ToolTip = FString {}) {
		// clang-format off
		return SNew(STextBlock)
			.Text(FText::FromString(Text))
			.ToolTip(PjcWidgets::MakeToolTip(FText::FromString(ToolTip)))
			.Font(FPjcStyles::GetFont("Bold", 8))
			.ColorAndOpacity(FSlateColor::UseSubduedForeground());
		// clang-format on
	}

	TSharedRef<SWidget> PjcInspectorLine(const bool bVertical) {
		// clang-format off
		return SNew(SBox).WidthOverride(bVertical ? FOptionalSize {1.0f} : FOptionalSize {}).HeightOverride(bVertical ? FOptionalSize {} : FOptionalSize {1.0f})
			[
				SNew(SImage).Image(FCoreStyle::Get().GetBrush("WhiteBrush")).ColorAndOpacity(PjcInspectorColor("ProjectCleaner.Color.Line"))
			];
		// clang-format on
	}

	// Button of the toolbar: an icon of the plugin set, then the label
	TSharedRef<SWidget> PjcInspectorToolButton(
		const FName Brush,
		const FString& Label,
		const FString& ToolTip,
		const bool bDanger,
		TFunction<bool()> Enabled,
		TFunction<void()> OnClick,
		const FSlateBrush* Icon = nullptr,
		const bool bMenu = false,
		const FString& Why = TEXT("The asset is not in the last scan")
	) {
		const FSlateColor TextColor = bDanger ? FSlateColor {PjcInspectorColor("ProjectCleaner.Color.DangerText")} : FSlateColor::UseForeground();
		// clang-format off
		const TSharedRef<SHorizontalBox> Content = SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(FMargin {0.0f, 0.0f, 6.0f, 0.0f})
			[
				SNew(SBox).WidthOverride(14.0f).HeightOverride(14.0f)
				[
					SNew(SImage).Image(Icon ? Icon : FPjcStyles::Get().GetBrush(Brush))
				]
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
			[
				SNew(STextBlock).Text(FText::FromString(Label)).ColorAndOpacity(TextColor)
			];
		// a button that opens a menu: the chevron the other menus have
		if (bMenu) {
			Content->AddSlot().AutoWidth().VAlign(VAlign_Center).Padding(FMargin {6.0f, 0.0f, 0.0f, 0.0f})
			[
				SNew(SBox).WidthOverride(10.0f).HeightOverride(10.0f)
				[
					SNew(SImage).Image(FPjcStyles::Get().GetBrush("TreeArrow_Expanded"))
				]
			];
		}
		if (bDanger) {
			return SNew(SButton)
				.ButtonStyle(&FPjcStyles::Get().GetWidgetStyle<FButtonStyle>("ProjectCleaner.Button.DangerQuiet"))
#if ENGINE_MAJOR_VERSION < 5
				.ForegroundColor(FSlateColor::UseForeground())
#endif
				.ContentPadding(FMargin {8.0f, 1.0f, 10.0f, 1.0f})
				.ToolTip(PjcWidgets::MakeActionToolTip(ToolTip, Enabled, Why))
				.IsEnabled_Lambda([Enabled]() { return Enabled(); })
				.OnClicked_Lambda([OnClick]() { OnClick(); return FReply::Handled(); })
				[
					Content
				];
		}
		return SNew(SButton)
#if ENGINE_MAJOR_VERSION < 5
			.ButtonStyle(&PjcShim::GetButtonStyle427(false))
			.ForegroundColor(FSlateColor::UseForeground())
#endif
			.ContentPadding(FMargin {8.0f, 1.0f, 10.0f, 1.0f})
			.ToolTip(PjcWidgets::MakeActionToolTip(ToolTip, Enabled, Why))
			.IsEnabled_Lambda([Enabled]() { return Enabled(); })
			.OnClicked_Lambda([OnClick]() { OnClick(); return FReply::Handled(); })
			[
				Content
			];
		// clang-format on
	}

	// A toggle chip: a color square, the label, a count; picked: on the marked color
	TSharedRef<SWidget> PjcInspectorChipToggle(
		const FString& Label,
		const FString& ToolTip,
		const FLinearColor& Color,
		const int32 Num,
		TFunction<bool()> IsOn,
		TFunction<void()> OnClick
	) {
		// clang-format off
		const TSharedRef<SHorizontalBox> Box = SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(FMargin {0.0f, 0.0f, 6.0f, 0.0f})
			[
				SNew(SBox).WidthOverride(8.0f).HeightOverride(8.0f)
				[
					SNew(SImage)
					.Image(FCoreStyle::Get().GetBrush("WhiteBrush"))
					.ColorAndOpacity_Lambda([IsOn, Color]() { return FSlateColor {IsOn() ? Color : Color.CopyWithNewOpacity(0.35f)}; })
				]
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Text(FText::FromString(Label))
				.Font(FPjcStyles::GetFont("Regular", 8))
				.ColorAndOpacity_Lambda([IsOn]() { return IsOn() ? FSlateColor::UseForeground() : FSlateColor::UseSubduedForeground(); })
			];
		if (Num >= 0) {
			Box->AddSlot().AutoWidth().VAlign(VAlign_Center).Padding(FMargin {6.0f, 0.0f, 0.0f, 0.0f})
			[
				SNew(STextBlock).Text(FText::FromString(PjcFormat::Count(Num))).Font(PjcWidgets::GetFontMono(7)).ColorAndOpacity(FSlateColor::UseSubduedForeground())
			];
		}
		return SNew(SButton)
			.ButtonStyle(&PjcShim::GetStyle().GetWidgetStyle<FButtonStyle>(TEXT("NoBorder")))
#if ENGINE_MAJOR_VERSION < 5
			.ForegroundColor(FSlateColor::UseForeground())
#endif
			.ContentPadding(FMargin {0.0f})
			.ToolTip(PjcWidgets::MakeToolTip(FText::FromString(ToolTip)))
			.OnClicked_Lambda([OnClick]() { OnClick(); return FReply::Handled(); })
			[
				SNew(SBorder)
				.BorderImage(FPjcStyles::Get().GetBrush("ProjectCleaner.Pill"))
				.BorderBackgroundColor_Lambda([IsOn]() { return FSlateColor {PjcInspectorColor(IsOn() ? "ProjectCleaner.Color.Marked" : "ProjectCleaner.Color.Hover")}; })
				.Padding(FMargin {8.0f, 2.0f})
				[
					Box
				]
			];
		// clang-format on
	}

	bool PjcInspectorExists(const FName Package) {
		TArray<FAssetData> Assets;
		UPjcSubsystem::GetModuleAssetRegistry().Get().GetAssetsByPackageName(Package, Assets);
		return Assets.Num() > 0;
	}

	void PjcInspectorCopy(const FString& Text, const FString& What) {
		FPlatformApplicationMisc::ClipboardCopy(*Text);
		UPjcSubsystem::ShowNotification(TEXT("Copied ") + What, SNotificationItem::CS_None, 2.0f);
	}

	void PjcInspectorBrowse(const TArray<FAssetData>& Assets) {
		TArray<FAssetData> Valid;
		for (const FAssetData& Asset : Assets) {
			if (Asset.IsValid()) Valid.Add(Asset);
		}
		if (Valid.Num() > 0) UPjcSubsystem::GetModuleContentBrowser().Get().SyncBrowserToAssets(Valid);
	}
}	// namespace

// One row of the tree: the asset with its expander, the reference kind, where it is set, how far to a root or its size
class SPjcInspectorTreeRow final : public SMultiColumnTableRow<SPjcTabInspector::FItemPtr>
{
  public:

	SLATE_BEGIN_ARGS(SPjcInspectorTreeRow) {}
	SLATE_ARGUMENT(SPjcTabInspector::FItemPtr, Item)
	SLATE_ARGUMENT(TFunction<TSharedRef<SWidget>(const SPjcTabInspector::FItemPtr&, const FName, const TSharedRef<ITableRow>&)>, MakeCell)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs, const TSharedRef<STableViewBase>& Table) {
		Item = InArgs._Item;
		MakeCell = InArgs._MakeCell;
		// clang-format off
		SMultiColumnTableRow<SPjcTabInspector::FItemPtr>::Construct(
			FSuperRowType::FArguments()
#if ENGINE_MAJOR_VERSION < 5
			.Style(&PjcShim::GetRowStyle427())
#endif
			.Padding(FMargin {0.0f, 1.0f}),
			Table
		);
		// clang-format on
	}

	virtual TSharedRef<SWidget> GenerateWidgetForColumn(const FName& Column) override {
		return MakeCell(Item, Column, SharedThis(this));
	}

  private:

	SPjcTabInspector::FItemPtr Item;
	TFunction<TSharedRef<SWidget>(const SPjcTabInspector::FItemPtr&, const FName, const TSharedRef<ITableRow>&)> MakeCell;
};

void SPjcTabInspector::Construct(const FArguments& InArgs) {
	TabManager = InArgs._TabManager;
	ScanFinishedHandle = UPjcSubsystem::OnScanFinished().AddSP(this, &SPjcTabInspector::OnScanFinished);

	// clang-format off
	ChildSlot
	[
		SNew(SPjcToolFrame).PageName(TEXT("Inspector")).PanelOpen(false)
		[
			SNew(SSplitter).PhysicalSplitterHandleSize(3.0f)
			+ SSplitter::Slot().Value(0.36f)
			[
				MakeFinder()
			]
			+ SSplitter::Slot().Value(0.64f)
			[
				MakeMain()
			]
		]
	];
	// clang-format on

	OnScanFinished();
}

SPjcTabInspector::~SPjcTabInspector() {
	UPjcSubsystem::OnScanFinished().Remove(ScanFinishedHandle);
}

void SPjcTabInspector::Inspect(const FName Package) {
	if (Package.IsNone()) return;

	if (!UPjcSubsystem::GetScanResult().IsValid()) {
		Pending = Package;
		return;
	}
	SetFocus(Package, true);
}

void SPjcTabInspector::OnScanFinished() {
	RebuildFinder();

	// numbers of assets in the model of the scan before
	WhatIfUser = INDEX_NONE;
	RouteRoot = INDEX_NONE;
	Keepers.Reset();

	const FPjcScanResult& Result = UPjcSubsystem::GetScanResult();
	if (!Pending.IsNone() && Result.IsValid()) {
		const FName Package = Pending;
		Pending = NAME_None;
		SetFocus(Package, true);
		return;
	}
	// the asset may be gone (deleted, renamed)
	if (!Focus.IsNone() && !Result.Usage.Contains(Focus) && !PjcInspectorExists(Focus)) {
		HistoryBack.Remove(Focus);
		HistoryForward.Remove(Focus);
		Focus = NAME_None;
	}
	RebuildAll();
}

bool SPjcTabInspector::EnsureModel() {
	const FPjcScanResult& Result = UPjcSubsystem::GetScanResult();
	if (!Result.IsValid()) return false;
	if (Model.IsBuiltFor(Result)) return true;

	// what was read belongs to the scan it was read in; what was loaded for it stays to be unloaded
	Cache.Reset();
	Locations.Reset();
	Model.Build(Result, &Cache);
	// the model holds every reference now: the registry answers are not needed again
	Cache.Reset();
	return true;
}

void SPjcTabInspector::SetFocus(const FName Package, const bool bRecord) {
	if (Package.IsNone()) return;

	if (bRecord && !Focus.IsNone() && Package != Focus) {
		HistoryBack.Add(Focus);
		HistoryForward.Reset();
	}
	Focus = Package;
	RouteRoot = INDEX_NONE;
	OpenList = EOpenList::None;
	WhatIfUser = INDEX_NONE;
	Keepers.Reset();
	ClearTreeSearch();
	ClassChips.Reset();
	Expanded.Reset();
	bAutoExpand = true;
	Closed.Reset();
	Pages.Reset();
	RebuildAll();

	// the finder shows it
	if (FinderList.IsValid()) {
		const FRowPtr* Row = FinderRows.FindByPredicate([Package](const FRowPtr& Existing) {
			return Existing->Package == Package;
		});
		if (Row) {
			FinderList->SetSelection(*Row, ESelectInfo::Direct);
			FinderList->RequestScrollIntoView(*Row);
		}
		else {
			FinderList->ClearSelection();
		}
	}
}

void SPjcTabInspector::Back() {
	if (HistoryBack.Num() == 0) return;

	HistoryForward.Add(Focus);
	SetFocus(PjcShim::PopArray(HistoryBack), false);
}

void SPjcTabInspector::Forward() {
	if (HistoryForward.Num() == 0) return;

	HistoryBack.Add(Focus);
	SetFocus(PjcShim::PopArray(HistoryForward), false);
}

void SPjcTabInspector::RebuildAll() {
	FocusNode = !Focus.IsNone() && EnsureModel() ? Model.Find(Focus) : INDEX_NONE;
	ComputeAnswer();
	RebuildHead();
	RebuildTree();
}

void SPjcTabInspector::ShowUses(const bool bInUses) {
	if (bUses == bInUses) return;

	bUses = bInUses;
	ClearTreeSearch();
	ClassChips.Reset();
	RebuildAll();
}

void SPjcTabInspector::ClearTreeSearch() {
	TreeSearch.Reset();
	if (TreeSearchBox.IsValid()) TreeSearchBox->SetText(FText::GetEmpty());
}

// finder

TSharedRef<SWidget> SPjcTabInspector::MakeFinder() {
	// clang-format off
	return SNew(SBorder).BorderImage(PjcShim::GetBrush(TEXT("ToolPanel.GroupBorder"))).Padding(0.0f)
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight().Padding(FMargin {8.0f, 8.0f, 8.0f, 6.0f})
			[
				SAssignNew(FinderSearch, SSearchBox)
				.Style(&PjcShim::GetSearchBoxStyle())
				.HintText(FText::FromString(TEXT("Search assets")))
				.OnTextChanged_Lambda([this](const FText& Text) {
					FinderText = Text.ToString();
					ApplyFinderFilter();
				})
			]
			+ SVerticalBox::Slot().FillHeight(1.0f)
			[
				SNew(SHorizontalBox)
				// filters next to the list, as in the Assets tab: status filters one above the other, then the class bar
				+ SHorizontalBox::Slot().AutoWidth()
				[
					SNew(SBox).WidthOverride(196.0f)
					[
						SNew(SBorder).BorderImage(PjcShim::GetBrush(TEXT("ToolPanel.DarkGroupBorder"))).Padding(FMargin {0.0f, 4.0f})
						[
							SNew(SVerticalBox)
							+ SVerticalBox::Slot().AutoHeight().Padding(FMargin {10.0f, 2.0f, 10.0f, 5.0f})
							[
								PjcWidgets::MakeFilterHeading(FText::FromString(TEXT("STATUS FILTERS")), FText::FromString(TEXT("Filters the list by asset status")))
							]
							+ SVerticalBox::Slot().AutoHeight()
							[
								SAssignNew(FinderPills, SVerticalBox)
							]
							+ SVerticalBox::Slot().AutoHeight().Padding(FMargin {6.0f, 2.0f, 6.0f, 6.0f})
							[
								SNew(SBox).HeightOverride(1.0f)
								[
									SNew(SImage).Image(FCoreStyle::Get().GetBrush("WhiteBrush")).ColorAndOpacity(PjcInspectorColor("ProjectCleaner.Color.Line"))
								]
							]
							+ SVerticalBox::Slot().AutoHeight().Padding(FMargin {10.0f, 2.0f, 10.0f, 5.0f})
							[
								PjcWidgets::MakeFilterHeading(FText::FromString(TEXT("ASSET FILTERS")), FText::FromString(TEXT("Filters by asset class. Classes in color are listed")))
							]
							+ SVerticalBox::Slot().FillHeight(1.0f)
							[
								SAssignNew(FinderClasses, SPjcClassBar).OnChanged(FSimpleDelegate::CreateSP(this, &SPjcTabInspector::FilterFinderRows))
							]
						]
					]
				]
				+ SHorizontalBox::Slot().FillWidth(1.0f)
				[
					SNew(SVerticalBox)
					+ SVerticalBox::Slot().AutoHeight()
					[
						SNew(SBorder)
						.BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush"))
						.BorderBackgroundColor(PjcInspectorColor("ProjectCleaner.Color.Header"))
						.Padding(FMargin {10.0f, 5.0f})
						[
							SNew(SHorizontalBox)
							+ SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center)
							[
								SNew(STextBlock).Text(FText::FromString(TEXT("NAME"))).Font(FPjcStyles::GetFont("Bold", 8)).ColorAndOpacity(FSlateColor::UseSubduedForeground())
							]
							+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
							[
								SNew(STextBlock)
								.Text_Lambda([this]() { return FText::FromString(PjcFormat::Count(FinderRows.Num())); })
								.ToolTip(PjcWidgets::MakeToolTip(FText::FromString(TEXT("Assets listed"))))
								.Font(PjcWidgets::GetFontMono(8))
								.ColorAndOpacity(FSlateColor::UseSubduedForeground())
							]
						]
					]
					// the Loaded filter: check boxes, Unload and Unload all
					+ SVerticalBox::Slot().AutoHeight()
					[
						SNew(SBorder)
						.Visibility_Lambda([this]() { return FinderStatus == EStatusFilter::Loaded ? EVisibility::Visible : EVisibility::Collapsed; })
						.BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush"))
						.BorderBackgroundColor(PjcInspectorColor("ProjectCleaner.Color.Panel"))
						.Padding(FMargin {4.0f, 4.0f, 8.0f, 4.0f})
						[
							SNew(SHorizontalBox)
							+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(FMargin {0.0f, 0.0f, 8.0f, 0.0f})
							[
								SNew(SCheckBox)
								.Style(&PjcShim::GetCheckBoxStyle())
								.ToolTip(PjcWidgets::MakeToolTip(FText::FromString(TEXT("Select all, or none"))))
								.IsChecked_Lambda([this]() {
									if (UnloadPicked.Num() == 0) return ECheckBoxState::Unchecked;
									return UnloadPicked.Num() >= FinderRows.Num() ? ECheckBoxState::Checked : ECheckBoxState::Undetermined;
								})
								.OnCheckStateChanged_Lambda([this](ECheckBoxState) {
									const bool bAll = FinderRows.Num() > 0 && UnloadPicked.Num() >= FinderRows.Num();
									UnloadPicked.Reset();
									if (!bAll) {
										for (const FRowPtr& Row : FinderRows) UnloadPicked.Add(Row->Package);
									}
								})
							]
							+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(FMargin {0.0f, 0.0f, 6.0f, 0.0f})
							[
								SNew(SButton)
								.ButtonStyle(&FPjcStyles::Get().GetWidgetStyle<FButtonStyle>("ProjectCleaner.Button.DangerQuiet"))
#if ENGINE_MAJOR_VERSION < 5
								.ForegroundColor(FSlateColor::UseForeground())
#endif
								.ContentPadding(FMargin {8.0f, 1.0f})
								.IsEnabled_Lambda([this]() { return UnloadPicked.Num() > 0; })
								.ToolTip(PjcWidgets::MakeToolTip(FText::FromString(TEXT("Unloads selected assets. Found locations stay until next scan"))))
								.OnClicked_Lambda([this]() {
									UnloadPackages(UnloadPicked.Array());
									return FReply::Handled();
								})
								[
									SNew(STextBlock)
									.Text_Lambda([this]() { return FText::FromString(UnloadPicked.Num() > 0 ? TEXT("Unload ") + PjcFormat::Count(UnloadPicked.Num()) : FString {TEXT("Unload")}); })
									.Font(FPjcStyles::GetFont("Regular", 9))
									.ColorAndOpacity(PjcWidgets::GetColor("ProjectCleaner.Color.DangerText"))
								]
							]
							+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
							[
								SNew(SButton)
#if ENGINE_MAJOR_VERSION < 5
								.ButtonStyle(&PjcShim::GetButtonStyle427(false))
								.ForegroundColor(FSlateColor::UseForeground())
#endif
								.ContentPadding(FMargin {8.0f, 1.0f})
								.ToolTip(PjcWidgets::MakeToolTip(FText::FromString(TEXT("Unloads all assets that the Inspector loaded"))))
								.OnClicked_Lambda([this]() {
									UnloadRead();
									return FReply::Handled();
								})
								[
									SNew(STextBlock).Text(FText::FromString(TEXT("Unload all"))).Font(FPjcStyles::GetFont("Regular", 9))
								]
							]
							+ SHorizontalBox::Slot().FillWidth(1.0f).HAlign(HAlign_Right).VAlign(VAlign_Center)
							[
								SNew(STextBlock)
								.Text_Lambda([this]() {
									const FPjcScanResult& Result = UPjcSubsystem::GetScanResult();
									int64 Size = 0;
									for (const FName Package : LoadedHere) Size += Result.GetSize(Package);
									return FText::FromString(PjcFormat::Size(Size));
								})
								.ToolTip(PjcWidgets::MakeToolTip(FText::FromString(TEXT("Disk size of loaded assets"))))
								.Font(PjcWidgets::GetFontMono(8))
								.ColorAndOpacity(FSlateColor::UseSubduedForeground())
							]
						]
					]
					+ SVerticalBox::Slot().FillHeight(1.0f)
					[
						SNew(SOverlay)
						+ SOverlay::Slot()
						[
							SAssignNew(FinderList, SListView<FRowPtr>)
							.ListItemsSource(&FinderRows)
							.SelectionMode(ESelectionMode::Single)
							.OnGenerateRow(this, &SPjcTabInspector::OnGenerateFinderRow)
							.OnSelectionChanged_Lambda([this](FRowPtr Row, ESelectInfo::Type SelectInfo) {
								if (Row.IsValid() && SelectInfo != ESelectInfo::Direct && Row->Package != Focus) {
									SetFocus(Row->Package, true);
								}
							})
						]
						+ SOverlay::Slot().HAlign(HAlign_Center).VAlign(VAlign_Center)
						[
							SNew(SBox)
							.Visibility_Lambda([this]() { return FinderAll.Num() > 0 && FinderRows.Num() == 0 ? EVisibility::Visible : EVisibility::Collapsed; })
							[
								PjcWidgets::MakeFilteredOut(TAttribute<FText>::Create(TAttribute<FText>::FGetter::CreateLambda([this]() {
									return FText::FromString(FString::Printf(TEXT("0 of %s shown"), *PjcFormat::Count(FinderAll.Num())));
								})), [this]() { ClearFinderFilters(); })
							]
						]
					]
				]
			]
		];
	// clang-format on
}

void SPjcTabInspector::RebuildFinderPills(const TMap<EStatusFilter, int32>& Counts) {
	if (!FinderPills.IsValid()) return;

	struct FPill
	{
		EStatusFilter Filter;
		const TCHAR* Label;
		const TCHAR* ToolTip;
		const TCHAR* Color;
	};
	// clang-format off
	const FPill Pills[] = {
		{EStatusFilter::All, TEXT("All"), TEXT("Every scanned asset"), TEXT("ProjectCleaner.Color.Accent")},
		{EStatusFilter::Used, TEXT("Used"), TEXT("Used by the game or the editor"), TEXT("ProjectCleaner.Color.UsedFill")},
		{EStatusFilter::EditorOnly, TEXT("Editor only"), TEXT("Part of Used: only the editor needs it. Clean project keeps it."), TEXT("ProjectCleaner.Color.EditorFill")},
		{EStatusFilter::Unused, TEXT("Unused"), TEXT("Nothing uses it. Clean project deletes it."), TEXT("ProjectCleaner.Color.UnusedFill")},
		{EStatusFilter::Review, TEXT("Review"), TEXT("Possibly used. Clean project keeps it."), TEXT("ProjectCleaner.Color.ReviewFill")},
	};
	// clang-format on
	FinderPills->ClearChildren();
	for (const FPill& Pill : Pills) {
		const EStatusFilter Filter = Pill.Filter;
		// clang-format off
		FinderPills->AddSlot().AutoHeight().Padding(FMargin {6.0f, 0.0f, 6.0f, 4.0f})
		[
			PjcWidgets::MakeFilterPill(
				Pill.Label,
				Pill.ToolTip,
				FString {},
				PjcInspectorColor(Pill.Color),
				Counts.FindRef(Filter),
				Filter != EStatusFilter::All,
				[this, Filter]() { return FinderStatus == Filter; },
				[this, Filter]() { return Filter != EStatusFilter::All && FinderStatus != EStatusFilter::All && FinderStatus != Filter; },
				[this, Filter]() {
					FinderStatus = Filter;
					ApplyFinderFilter();
				}
			)
		];
		// clang-format on
	}

	// Loaded is not a status: the assets the Inspector loaded to read where references are set, until unloaded or a new scan
	const int32 NumLoaded = Counts.FindRef(EStatusFilter::Loaded);
	// clang-format off
	FinderPills->AddSlot().AutoHeight().Padding(FMargin {8.0f, 2.0f, 8.0f, 6.0f})
	[
		SNew(SBox).HeightOverride(1.0f)
		[
			SNew(SImage).Image(FCoreStyle::Get().GetBrush("WhiteBrush")).ColorAndOpacity(PjcInspectorColor("ProjectCleaner.Color.Line"))
		]
	];
	FinderPills->AddSlot().AutoHeight().Padding(FMargin {6.0f, 0.0f, 6.0f, 4.0f})
	[
		SNew(SBox)
		.IsEnabled(NumLoaded > 0)
		[
			PjcWidgets::MakeFilterPill(
				TEXT("Loaded"),
				TEXT("Assets loaded by the Inspector to read reference locations. They stay in memory until you unload them or scan again."),
				TEXT("Click to list and unload them"),
				PjcInspectorColor("ProjectCleaner.Color.Yellow"),
				NumLoaded,
				true,
				[this]() { return FinderStatus == EStatusFilter::Loaded; },
				[this]() { return FinderStatus != EStatusFilter::All && FinderStatus != EStatusFilter::Loaded; },
				[this]() {
					FinderStatus = EStatusFilter::Loaded;
					ApplyFinderFilter();
				}
			)
		]
	];
	// clang-format on
}

void SPjcTabInspector::RebuildFinder() {
	const FPjcScanResult& Result = UPjcSubsystem::GetScanResult();
	FinderAll.Reset(Result.Assets.Num());
	for (const FAssetData& Asset : Result.Assets) {
		const PjcWidgets::FAssetType& Type = PjcWidgets::GetAssetType(Asset);
		const FRowPtr Row = MakeShared<FPjcInspectorRow>();
		Row->Package = Asset.PackageName;
		Row->Name = Asset.AssetName.ToString();
		Row->Path = Asset.PackagePath.ToString();
		Row->ClassName = PjcShim::GetAssetClassName(Asset);
		Row->ClassLabel = Type.Label;
		Row->Icon = Type.Icon;
		Row->IconColor = Type.Color;
		Row->Status = Result.GetStatus(Asset.PackageName);
		FinderAll.Add(Row);
	}
	FinderAll.Sort([](const FRowPtr& A, const FRowPtr& B) {
		const int32 Compare = A->Name.Compare(B->Name, ESearchCase::IgnoreCase);
		return Compare != 0 ? Compare < 0 : A->Path < B->Path;
	});
	ApplyFinderFilter();
}

void SPjcTabInspector::ApplyFinderFilter() {
	// status and search first: the class bar counts what they leave
	FinderBase.Reset();
	TMap<FName, FPjcClassBarItem> Classes;
	TMap<EStatusFilter, int32> Counts;
	if (FinderStatus == EStatusFilter::Loaded && LoadedHere.Num() == 0) FinderStatus = EStatusFilter::All;
	for (const FRowPtr& Row : FinderAll) {
		if (!FinderText.IsEmpty() && !Row->Name.Contains(FinderText) && !Row->Path.Contains(FinderText) && !Row->ClassLabel.Contains(FinderText))
			continue;

		const EStatusFilter RowFilter = Row->Status == EPjcAssetStatus::Used ? EStatusFilter::Used
			: Row->Status == EPjcAssetStatus::EditorOnly					 ? EStatusFilter::EditorOnly
			: Row->Status == EPjcAssetStatus::Review						 ? EStatusFilter::Review
																			 : EStatusFilter::Unused;
		const bool bLoaded = LoadedHere.Contains(Row->Package);
		++Counts.FindOrAdd(EStatusFilter::All);
		++Counts.FindOrAdd(RowFilter);
		if (bLoaded) ++Counts.FindOrAdd(EStatusFilter::Loaded);
		// as in the Overview and in Assets: editor only is part of used
		const bool bUsedToo = RowFilter == EStatusFilter::EditorOnly;
		if (bUsedToo) ++Counts.FindOrAdd(EStatusFilter::Used);
		const bool bStatus = FinderStatus == EStatusFilter::All || FinderStatus == RowFilter || (bUsedToo && FinderStatus == EStatusFilter::Used);
		if (FinderStatus == EStatusFilter::Loaded ? !bLoaded : !bStatus) continue;

		FinderBase.Add(Row);
		FPjcClassBarItem& Item = Classes.FindOrAdd(Row->ClassName);
		Item.ClassName = Row->ClassName;
		Item.Label = Row->ClassLabel;
		Item.Color = Row->IconColor;
		Item.ToolTip = Row->ClassName.ToString();
		++Item.Num;
	}
	if (FinderClasses.IsValid()) {
		TArray<FPjcClassBarItem> Items;
		Classes.GenerateValueArray(Items);
		Items.Sort([](const FPjcClassBarItem& A, const FPjcClassBarItem& B) {
			return A.Num != B.Num ? A.Num > B.Num : A.Label < B.Label;
		});
		FinderClasses->SetItems(Items);
	}
	RebuildFinderPills(Counts);
	FilterFinderRows();
}

void SPjcTabInspector::ClearFinderFilters() {
	FinderStatus = EStatusFilter::All;
	FinderClasses->Reset();
	FinderText.Reset();
	FinderSearch->SetText(FText::GetEmpty());
	ApplyFinderFilter();
}

void SPjcTabInspector::FilterFinderRows() {
	FinderRows.Reset();
	for (const FRowPtr& Row : FinderBase) {
		if (FinderClasses.IsValid() && !FinderClasses->IsShown(Row->ClassName)) continue;

		FinderRows.Add(Row);
	}
	if (FinderList.IsValid()) {
		FinderList->RequestListRefresh();
		const FRowPtr* Row = FinderRows.FindByPredicate([this](const FRowPtr& Existing) {
			return Existing->Package == Focus;
		});
		if (Row) {
			FinderList->SetSelection(*Row, ESelectInfo::Direct);
		}
	}
}

TSharedRef<ITableRow> SPjcTabInspector::OnGenerateFinderRow(FRowPtr Row, const TSharedRef<STableViewBase>& Table) {
	// one line as in the Assets list: class stripe, class icon, name; the status only when it is not Used
	const FString Size = PjcFormat::Size(UPjcSubsystem::GetScanResult().GetSize(Row->Package));
	const FString More = Row->ClassLabel + TEXT(" \u00B7 ") + Size + TEXT(" \u00B7 ") + PjcInspectorStatusText(Row->Status, true);
	// clang-format off
	return SNew(STableRow<FRowPtr>, Table)
#if ENGINE_MAJOR_VERSION < 5
		.Style(&PjcShim::GetRowStyle427())
#endif
		.Padding(FMargin {4.0f, 3.0f, 8.0f, 3.0f})
		.ToolTip(PjcWidgets::MakeToolTip(Row->Name, Row->Package.ToString(), More))
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(FMargin {0.0f, 0.0f, 6.0f, 0.0f})
			[
				SNew(SCheckBox)
				.Style(&PjcShim::GetCheckBoxStyle())
				.Visibility_Lambda([this]() { return FinderStatus == EStatusFilter::Loaded ? EVisibility::Visible : EVisibility::Collapsed; })
				.IsChecked_Lambda([this, Row]() { return UnloadPicked.Contains(Row->Package) ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
				.OnCheckStateChanged_Lambda([this, Row](ECheckBoxState) {
					if (UnloadPicked.Contains(Row->Package)) UnloadPicked.Remove(Row->Package);
					else UnloadPicked.Add(Row->Package);
				})
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(FMargin {0.0f, 0.0f, 6.0f, 0.0f})
			[
				SNew(SBox).WidthOverride(3.0f).HeightOverride(16.0f)
				[
					SNew(SImage).Image(FCoreStyle::Get().GetBrush("WhiteBrush")).ColorAndOpacity(Row->IconColor)
				]
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(FMargin {0.0f, 0.0f, 6.0f, 0.0f})
			[
				SNew(SBox).WidthOverride(16.0f).HeightOverride(16.0f)
				[
					SNew(SImage).Image(Row->Icon)
				]
			]
			+ SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Text(FText::FromString(Row->Name))
				.HighlightText_Lambda([this]() { return FText::FromString(FinderText); })
				.Clipping(EWidgetClipping::ClipToBounds)
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(FMargin {6.0f, 0.0f, 0.0f, 0.0f})
			[
				SNew(STextBlock)
				.Visibility_Lambda([this, Row]() {
					return FinderStatus != EStatusFilter::Loaded && LoadedHere.Contains(Row->Package) ? EVisibility::Visible : EVisibility::Collapsed;
				})
				.ToolTip(PjcWidgets::MakeToolTip(FText::FromString(TEXT("Loaded by the Inspector"))))
				.Text(FText::FromString(TEXT("\u25CF")))
				.Font(FPjcStyles::GetFont("Regular", 7))
				.ColorAndOpacity(PjcInspectorColor("ProjectCleaner.Color.Yellow"))
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(FMargin {6.0f, 0.0f, 0.0f, 0.0f})
			[
				SNew(STextBlock)
				.Visibility(Row->Status == EPjcAssetStatus::Used ? EVisibility::Collapsed : EVisibility::Visible)
				.Text(FText::FromString(PjcInspectorStatusText(Row->Status, true)))
				.Font(FPjcStyles::GetFont("Regular", 8))
				.ColorAndOpacity(PjcInspectorStatusColor(Row->Status, true))
			]
		];
	// clang-format on
}

// the asset and the answer

TSharedRef<SWidget> SPjcTabInspector::MakeMain() {
	// clang-format off
	TreeView = SNew(STreeView<FItemPtr>)
		.TreeItemsSource(&TreeItems)
		.SelectionMode(ESelectionMode::Single)
		.OnGenerateRow(this, &SPjcTabInspector::OnGenerateTreeRow)
		.OnGetChildren_Lambda([this](FItemPtr Item, TArray<FItemPtr>& OutChildren) {
			BuildChildren(Item);
			OutChildren = Item->Children;
		})
		.OnExpansionChanged(this, &SPjcTabInspector::OnExpansionChanged)
		.OnContextMenuOpening(this, &SPjcTabInspector::OnTreeContextMenu)
		.OnMouseButtonDoubleClick(this, &SPjcTabInspector::OnTreeDoubleClick)
		.HeaderRow(
			SNew(SHeaderRow)
			+ SHeaderRow::Column(PjcInspectorColAsset).FillWidth(0.42f)
			.HeaderContent()
			[
				// centered as the default labels of the other columns
				SNew(SBox).VAlign(VAlign_Center)
				[
					SNew(STextBlock).Text_Lambda([this]() { return FText::FromString(bUses ? TEXT("Uses") : TEXT("Used by")); })
				]
			]
			+ PjcWidgets::MakeColumn(SHeaderRow::Column(PjcInspectorColKind).FixedWidth(86.0f).DefaultLabel(FText::FromString(TEXT("Kind"))),
				FText::FromString(TEXT("Hard: loads with the asset. Soft: loaded on demand by path. Editor only: not cooked")))
			+ SHeaderRow::Column(PjcInspectorColWhere).FillWidth(0.4f)
			.HeaderContent()
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
				[
					SNew(STextBlock)
					.Text(FText::FromString(TEXT("Where")))
					.ToolTip(PjcWidgets::MakeToolTip(TAttribute<FText>::Create(TAttribute<FText>::FGetter::CreateLambda([this]() {
						return FText::FromString(
							bUses ? TEXT("Where the asset above sets each reference") : TEXT("Where each asset sets its reference to the asset above"));
					}))))
				]
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(FMargin {8.0f, 0.0f, 0.0f, 0.0f})
				[
					SNew(SButton)
#if ENGINE_MAJOR_VERSION < 5
					.ButtonStyle(&PjcShim::GetButtonStyle427(true))
					.ForegroundColor(FSlateColor::UseForeground())
#endif
					.ButtonColorAndOpacity(PjcInspectorColor("ProjectCleaner.Color.Accent"))
					.ContentPadding(FMargin {8.0f, 0.0f})
					.Visibility_Lambda([this]() { return NeedRead.Num() > 0 ? EVisibility::Visible : EVisibility::Collapsed; })
					.ToolTip(PjcWidgets::MakeToolTip(
						TEXT("Show where"),
						TEXT("Shows the property that holds each reference. ")
						TEXT("Loads the assets in the visible rows to read it. Levels are not loaded."),
						TEXT("Found locations stay until next scan")))
					.OnClicked_Lambda([this]() {
						ShowWhere(true);
						return FReply::Handled();
					})
					[
						SNew(STextBlock).Text(FText::FromString(TEXT("Show"))).Font(FPjcStyles::GetFont("Regular", 8)).ColorAndOpacity(FLinearColor::White)
					]
				]
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(FMargin {8.0f, 0.0f, 0.0f, 0.0f})
				[
					// a link: selects what the Inspector loaded in Assets
					SNew(SButton)
#if ENGINE_MAJOR_VERSION < 5
					.ForegroundColor(FSlateColor::UseForeground())
#endif
					.ButtonStyle(&PjcShim::GetStyle().GetWidgetStyle<FButtonStyle>(TEXT("NoBorder")))
					.ContentPadding(FMargin {0.0f})
					.Cursor(EMouseCursor::Hand)
					.Visibility_Lambda([this]() { return NeedRead.Num() == 0 && LoadedHere.Num() > 0 ? EVisibility::Visible : EVisibility::Collapsed; })
					.ToolTip(PjcWidgets::MakeToolTip(FText::FromString(
						TEXT("The Inspector loaded these assets to read reference locations. ")
						TEXT("Click to select them in Assets"))))
					.OnClicked_Lambda([this]() {
						PjcTabs::SelectAssets(TabManager, LoadedHere);
						return FReply::Handled();
					})
					[
						SNew(STextBlock)
						.Text_Lambda([this]() { return FText::FromString(FString::Printf(TEXT("\u25CF %d loaded"), LoadedHere.Num())); })
						.Font(FPjcStyles::GetFont("Regular", 8))
						.ColorAndOpacity(PjcInspectorColor("ProjectCleaner.Color.Yellow"))
					]
				]
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(FMargin {6.0f, 0.0f, 0.0f, 0.0f})
				[
					SNew(SButton)
#if ENGINE_MAJOR_VERSION < 5
					.ButtonStyle(&PjcShim::GetButtonStyle427(false))
					.ForegroundColor(FSlateColor::UseForeground())
#endif
					.ContentPadding(FMargin {8.0f, 0.0f})
					.Visibility_Lambda([this]() { return NeedRead.Num() == 0 && LoadedHere.Num() > 0 ? EVisibility::Visible : EVisibility::Collapsed; })
					.ToolTip(PjcWidgets::MakeToolTip(FText::FromString(TEXT("Unloads assets that the Inspector loaded. Found locations stay until next scan"))))
					.OnClicked_Lambda([this]() {
						UnloadRead();
						return FReply::Handled();
					})
					[
						SNew(STextBlock).Text(FText::FromString(TEXT("Unload all"))).Font(FPjcStyles::GetFont("Regular", 8))
					]
				]
			]
			+ SHeaderRow::Column(PjcInspectorColMeta).FixedWidth(150.0f).HAlignHeader(HAlign_Right).HAlignCell(HAlign_Right)
			.HeaderContent()
			[
				// centered as the default labels of the other columns
				SNew(SBox).VAlign(VAlign_Center)
				[
					SNew(STextBlock).Text_Lambda([this]() { return FText::FromString(bUses ? TEXT("Size") : TEXT("To a root")); })
				]
			]
			+ SHeaderRow::Column(PjcInspectorColGo).FixedWidth(30.0f).DefaultLabel(FText::GetEmpty())
		);

	return SNew(SBorder).BorderImage(PjcShim::GetBrush(TEXT("ToolPanel.GroupBorder"))).Padding(0.0f)
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight()
			[
				SAssignNew(HeadBox, SBox)
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(FMargin {12.0f, 8.0f, 12.0f, 4.0f})
			[
				SNew(SHorizontalBox)
				.Visibility_Lambda([this]() { return FocusNode != INDEX_NONE ? EVisibility::Visible : EVisibility::Collapsed; })
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
				[
					SNew(SBox).WidthOverride(280.0f)
					[
						SAssignNew(TreeSearchBox, SSearchBox)
						.Style(&PjcShim::GetSearchBoxStyle())
						.HintText(FText::FromString(TEXT("Search all levels by name or property")))
						.OnTextChanged_Lambda([this](const FText& Text) {
							const FString Search = Text.ToString().TrimStartAndEnd();
							if (Search.Equals(TreeSearch)) return;

							TreeSearch = Search;
							RebuildTree();
						})
					]
				]
				+ SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center).Padding(FMargin {12.0f, 0.0f, 0.0f, 0.0f})
				[
					SNew(STextBlock)
					.Text_Lambda([this]() { return FText::FromString(GetStatsText()); })
					.ColorAndOpacity(FSlateColor::UseSubduedForeground())
					.Font(FPjcStyles::GetFont("Regular", 8))
				]
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(FMargin {12.0f, 0.0f, 12.0f, 4.0f})
			[
				SAssignNew(ChipsBox, SWrapBox).UseAllottedSize(true).InnerSlotPadding(FVector2D {4.0f, 4.0f})
			]
			+ SVerticalBox::Slot().FillHeight(1.0f).Padding(FMargin {12.0f, 0.0f, 12.0f, 10.0f})
			[
				SNew(SOverlay)
				+ SOverlay::Slot()
				[
					SNew(SBorder).BorderImage(PjcShim::GetBrush(TEXT("ToolPanel.DarkGroupBorder"))).Padding(0.0f)
					.Visibility_Lambda([this]() { return TreeItems.Num() > 0 ? EVisibility::Visible : EVisibility::Collapsed; })
					[
						TreeView.ToSharedRef()
					]
				]
				+ SOverlay::Slot().HAlign(HAlign_Center).VAlign(VAlign_Top).Padding(FMargin {0.0f, 24.0f})
				[
					SNew(STextBlock)
					.Visibility_Lambda([this]() { return TreeItems.Num() == 0 && FocusNode != INDEX_NONE ? EVisibility::HitTestInvisible : EVisibility::Collapsed; })
					.Text_Lambda([this]() { return FText::FromString(GetEmptyText()); })
					.ColorAndOpacity(FSlateColor::UseSubduedForeground())
				]
			]
		];
	// clang-format on
}

void SPjcTabInspector::RebuildHead() {
	if (!HeadBox.IsValid()) return;

	HeadBox->SetContent(MakeHead());
}

void SPjcTabInspector::ComputeAnswer() {
	Routes.Reset();
	KeyRoutes.Reset();
	Retained.Reset();
	RetainedSet.Reset();
	Choke.Reset();
	ReachUp = {};
	ReachDown = {};
	DeletedWith.Reset();
	if (FocusNode == INDEX_NONE) return;

	const FPjcScanResult& Result = UPjcSubsystem::GetScanResult();
	if (Model.bScanned[FocusNode] && !Result.IsInUse(Focus)) FPjcUnusedTree::GetDeleteGroup(Result, {Focus}, DeletedWith);

	Prefer.Reset();
	for (const auto& Pair : PreferPackages) {
		const int32 Node = Model.Find(Pair.Key);
		if (Node != INDEX_NONE) Prefer.Add(Node, Pair.Value);
	}
	if (Model.bUsed[FocusNode]) {
		Routes = Model.GetRoutes(FocusNode, Kinds, Prefer);
		KeyRoutes = Model.GetKeyRoutes(Routes);
		Retained = Model.GetRetained(FocusNode, Kinds);
		// engine content is not part of the project: it never becomes unused
		Retained.RemoveAll([this](const int32 Node) {
			return Node != FocusNode && !Model.bScanned[Node];
		});
		RetainedSet.Append(Retained);
		Choke = Model.GetChoke(FocusNode, Kinds);
	}
	ReachUp = Model.GetReach(FocusNode, true, Kinds);
	ReachDown = Model.GetReach(FocusNode, false, Kinds);
}

const FPjcRoute* SPjcTabInspector::GetPickedRoute() const {
	const FPjcRoute* Picked = Routes.FindByPredicate([this](const FPjcRoute& Route) {
		return Route.Root == RouteRoot;
	});
	return Picked ? Picked : (Routes.Num() > 0 ? &Routes[0] : nullptr);
}

FString SPjcTabInspector::GetEmptyText() const {
	if (FocusNode == INDEX_NONE) return FString {};
	if (IsTreeSearch()) return TEXT("Nothing matches on any level");
	if (bUses) return TEXT("It uses no other asset");
	return Model.bRoot[FocusNode] ? TEXT("Root asset. No other asset uses it") : TEXT("Nothing uses it");
}

TSharedRef<SWidget> SPjcTabInspector::MakeHead() {
	if (Focus.IsNone()) {
		// clang-format off
		return SNew(SBox).Padding(FMargin {16.0f, 40.0f}).HAlign(HAlign_Center)
			[
				SNew(STextBlock)
				.Text(FText::FromString(TEXT("Select an asset on the left to see why it is used, what uses it and what it uses")))
				.ColorAndOpacity(FSlateColor::UseSubduedForeground())
			];
		// clang-format on
	}

	const FPjcScanResult& Result = UPjcSubsystem::GetScanResult();
	const FAssetData Asset = FocusNode != INDEX_NONE ? Model.Assets[FocusNode] : FAssetData {};
	const PjcWidgets::FAssetType& Type = PjcWidgets::GetAssetType(Asset);
	const bool bScanned = Result.Usage.Contains(Focus);
	const EPjcAssetStatus Status = Result.GetStatus(Focus);
	const FName StatusColor = PjcInspectorStatusColorName(Status, bScanned);
	const TCHAR* Quiet = !bScanned				? TEXT("ProjectCleaner.Color.Hover")
		: Status == EPjcAssetStatus::Unused		? TEXT("ProjectCleaner.Color.DangerQuiet")
		: Status == EPjcAssetStatus::EditorOnly ? TEXT("ProjectCleaner.Color.Marked")
		: Status == EPjcAssetStatus::Review		? TEXT("ProjectCleaner.Color.ReviewQuiet")
												: TEXT("ProjectCleaner.Color.UsedQuiet");
	const FString Path = Focus.ToString();

	// back, forward, and the assets inspected before
	const TSharedRef<SHorizontalBox> Trail = SNew(SHorizontalBox);
	const auto NavButton = [this](const FName Brush, const TCHAR* ToolTip, TFunction<bool()> Enabled, TFunction<void()> OnClick) {
		// clang-format off
		return SNew(SButton)
			.ButtonStyle(&FPjcStyles::Get().GetWidgetStyle<FButtonStyle>("ProjectCleaner.Button.Row"))
#if ENGINE_MAJOR_VERSION < 5
			.ForegroundColor(FSlateColor::UseForeground())
#endif
			.ContentPadding(FMargin {4.0f, 3.0f})
			.ToolTip(PjcWidgets::MakeToolTip(FText::FromString(ToolTip)))
			.IsEnabled_Lambda([Enabled]() { return Enabled(); })
			.OnClicked_Lambda([OnClick]() { OnClick(); return FReply::Handled(); })
			[
				SNew(SBox).WidthOverride(14.0f).HeightOverride(14.0f)
				[
					SNew(SImage).Image(FPjcStyles::Get().GetBrush(Brush))
				]
			];
		// clang-format on
	};
	Trail->AddSlot().AutoWidth().VAlign(VAlign_Center)[NavButton(
		"ProjectCleaner.Icon.Back",
		TEXT("Back (Alt+Left, Backspace)"),
		[this]() {
			return HistoryBack.Num() > 0;
		},
		[this]() {
			Back();
		}
	)];
	Trail->AddSlot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		.Padding(FMargin {2.0f, 0.0f, 8.0f, 0.0f})[NavButton(
			"ProjectCleaner.Icon.Forward",
			TEXT("Forward (Alt+Right)"),
			[this]() {
				return HistoryForward.Num() > 0;
			},
			[this]() {
				Forward();
			}
		)];
	for (int32 Index = FMath::Max(0, HistoryBack.Num() - 4); Index < HistoryBack.Num(); ++Index) {
		const FName Earlier = HistoryBack[Index];
		// clang-format off
		Trail->AddSlot().AutoWidth().VAlign(VAlign_Center)
		[
			SNew(SButton)
			.ButtonStyle(&FPjcStyles::Get().GetWidgetStyle<FButtonStyle>("ProjectCleaner.Button.Row"))
#if ENGINE_MAJOR_VERSION < 5
			.ForegroundColor(FSlateColor::UseForeground())
#endif
			.ContentPadding(FMargin {2.0f, 0.0f})
			.ToolTip(PjcWidgets::MakeToolTip(FText::FromString(TEXT("Inspect ") + Earlier.ToString())))
			.OnClicked_Lambda([this, Earlier]() { SetFocus(Earlier, true); return FReply::Handled(); })
			[
				SNew(STextBlock).Text(FText::FromString(PjcInspectorShortName(Earlier))).Font(FPjcStyles::GetFont("Regular", 8)).ColorAndOpacity(FSlateColor::UseSubduedForeground())
			]
		];
		Trail->AddSlot().AutoWidth().VAlign(VAlign_Center).Padding(FMargin {3.0f, 0.0f})
		[
			SNew(STextBlock).Text(FText::FromString(TEXT("\u203A"))).Font(FPjcStyles::GetFont("Regular", 8)).ColorAndOpacity(FSlateColor::UseSubduedForeground())
		];
		// clang-format on
	}
	if (HistoryBack.Num() > 0) {
		Trail->AddSlot().AutoWidth().VAlign(
			VAlign_Center
		)[SNew(STextBlock).Text(FText::FromString(PjcInspectorShortName(Focus))).Font(FPjcStyles::GetFont("Regular", 8))];
	}

	// clang-format off
	return SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight().Padding(FMargin {10.0f, 6.0f, 12.0f, 0.0f})
		[
			Trail
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(FMargin {14.0f, 4.0f, 14.0f, 0.0f})
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(FMargin {0.0f, 0.0f, 8.0f, 0.0f})
			[
				SNew(SBox).WidthOverride(20.0f).HeightOverride(20.0f)
				[
					SNew(SImage).Image(Type.Icon)
				]
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
			[
				SNew(STextBlock).Text(FText::FromString(PjcInspectorShortName(Focus))).Font(FPjcStyles::GetFont("Bold", 12)).ColorAndOpacity(PjcInspectorColor("ProjectCleaner.Color.Strong"))
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(FMargin {10.0f, 0.0f, 0.0f, 0.0f})
			[
				SNew(SBorder)
				.BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush"))
				.BorderBackgroundColor(PjcInspectorColor(Quiet))
				.Padding(FMargin {7.0f, 2.0f})
				.ToolTip(PjcWidgets::MakeToolTip(PjcInspectorStatusText(Status, bScanned), GetBasisText()))
				[
					SNew(STextBlock)
					.Text(FText::FromString(bScanned && Status == EPjcAssetStatus::EditorOnly ? TEXT("Used \u00B7 editor only") : PjcInspectorStatusText(Status, bScanned)))
					.Font(FPjcStyles::GetFont("Bold", 8))
					.ColorAndOpacity(PjcInspectorColor(StatusColor))
				]
			]
			+ SHorizontalBox::Slot().FillWidth(1.0f)
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Text(FText::FromString(bScanned || Result.GetSize(Focus) > 0 ? PjcFormat::Size(Result.GetSize(Focus)) : FString {}))
				.ToolTip(PjcWidgets::MakeToolTip(FText::FromString(TEXT("Size on disk"))))
				.Font(PjcWidgets::GetFontMono(9))
			]
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(FMargin {42.0f, 2.0f, 14.0f, 6.0f})
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
			[
				SNew(STextBlock).Text(FText::FromString(Type.Label + TEXT("  \u00B7  "))).Font(FPjcStyles::GetFont("Regular", 8)).ColorAndOpacity(FSlateColor::UseSubduedForeground())
			]
			+ SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center)
			[
				SNew(SButton)
				.ButtonStyle(&FPjcStyles::Get().GetWidgetStyle<FButtonStyle>("ProjectCleaner.Button.Row"))
#if ENGINE_MAJOR_VERSION < 5
				.ForegroundColor(FSlateColor::UseForeground())
#endif
				.ContentPadding(FMargin {0.0f})
				.ToolTip(PjcWidgets::MakeToolTip(FText::FromString(TEXT("Click to copy the path (Ctrl+C)"))))
				.OnClicked_Lambda([Path]() { PjcInspectorCopy(Path, TEXT("the path")); return FReply::Handled(); })
				[
					SNew(STextBlock).Text(FText::FromString(Path)).Font(FPjcStyles::GetFont("Regular", 8)).ColorAndOpacity(FSlateColor::UseSubduedForeground())
				]
			]
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(FMargin {12.0f, 2.0f, 12.0f, 8.0f})
		[
			MakeToolbar()
		]
		+ SVerticalBox::Slot().AutoHeight()
		[
			PjcInspectorLine(false)
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(FMargin {14.0f, 8.0f, 14.0f, 10.0f})
		[
			MakeAnswer()
		]
		+ SVerticalBox::Slot().AutoHeight()
		[
			PjcInspectorLine(false)
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(FMargin {8.0f, 0.0f, 12.0f, 0.0f})
		[
			MakeTabs()
		]
		+ SVerticalBox::Slot().AutoHeight()
		[
			PjcInspectorLine(false)
		];
	// clang-format on
}

FString SPjcTabInspector::GetBasisText() const {
	TArray<FString> KindNames;
	if (Kinds & PjcLinkKinds::Hard) KindNames.Add(TEXT("hard"));
	if (Kinds & PjcLinkKinds::Soft) KindNames.Add(TEXT("soft"));
	if (Kinds & PjcLinkKinds::EditorOnly) KindNames.Add(TEXT("editor only"));
	int32 Named = 0;
	for (const FPjcRoute& Route : Routes) {
		if (Model.Reasons[Route.Root] == EPjcUsageReason::Indirect) ++Named;
	}
	FString Text = TEXT("Based on saved asset data \u00B7 ") + FString::Join(KindNames, TEXT(" + ")) + TEXT(" references");
	if (Named > 0) Text += FString::Printf(TEXT(" \u00B7 %s named in config or source, counted as used"), *PjcInspectorPlural(Named, TEXT("root")));
	return Text;
}

TSharedRef<SWidget> SPjcTabInspector::MakeToolbar() {
	const FPjcScanResult& Result = UPjcSubsystem::GetScanResult();
	const bool bScanned = Result.Usage.Contains(Focus);
	const bool bDeletable = bScanned && (!Result.IsUsed(Focus) || Result.GetStatus(Focus) == EPjcAssetStatus::Review);
	const FAssetData Asset = FocusNode != INDEX_NONE ? Model.Assets[FocusNode] : FAssetData {};
	const FSlateBrush* ClassIcon = PjcWidgets::GetAssetType(Asset).Icon;
	// weak: the button in the anchor holds it
	const TSharedRef<TWeakPtr<SMenuAnchor>> ExcludeMenu = MakeShared<TWeakPtr<SMenuAnchor>>();

	// clang-format off
	return SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(FMargin {0.0f, 0.0f, 4.0f, 0.0f})
		[
			PjcInspectorToolButton("ProjectCleaner.Menu.Delete", TEXT("Delete\u2026"),
				TEXT("Deletes it and the unused assets that use it. Asks first"),
				true, [bDeletable]() { return bDeletable; }, [this]() { DeleteFocus(); }, nullptr, false,
				TEXT("Only unused assets and assets to review are deleted here"))
		]
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(FMargin {0.0f, 0.0f, 4.0f, 0.0f})
		[
			// the same button as Open, Browse and Size map, opening the menu
			SAssignNew(*ExcludeMenu, SMenuAnchor)
			.Placement(MenuPlacement_BelowAnchor)
			.OnGetMenuContent(this, &SPjcTabInspector::MakeExcludeMenu)
			[
				PjcInspectorToolButton("ProjectCleaner.Menu.Exclude", TEXT("Exclude"), TEXT("Counts it as used. Saved to project settings"), false,
					[bScanned]() { return bScanned; },
					[ExcludeMenu]() { if (const TSharedPtr<SMenuAnchor> Anchor = ExcludeMenu->Pin()) Anchor->SetIsOpen(!Anchor->IsOpen()); },
					nullptr, true)
			]
		]
		// to review: the user's decision; marked: the mark comes off
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(FMargin {0.0f, 0.0f, 4.0f, 0.0f})
		[
			Result.GetStatus(Focus) == EPjcAssetStatus::Review && bScanned
				? PjcInspectorToolButton("ProjectCleaner.Icon.App16", TEXT("Mark unused"),
					TEXT("Marks it as unused. Clean project deletes it and the assets that only it keeps used. ")
					TEXT("Saved to Config/DefaultEditor.ini, shared with the team"), false,
					[]() { return true; }, [this]() { PjcActions::MarkUnused({Focus}); })
				: Result.MarkedUnusedRoots.Contains(Focus)
				? PjcInspectorToolButton("ProjectCleaner.Menu.Include", TEXT("Remove mark"), TEXT("Removes the mark. The asset goes back to Review"), false,
					[]() { return true; }, [this]() { PjcActions::RemoveMarks({Focus}); })
				: SNullWidget::NullWidget
		]
		+ SHorizontalBox::Slot().AutoWidth().Padding(FMargin {4.0f, 3.0f})
		[
			PjcInspectorLine(true)
		]
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(FMargin {4.0f, 0.0f, 4.0f, 0.0f})
		[
			PjcInspectorToolButton(NAME_None, TEXT("Open"), TEXT("Opens it in its editor"), false,
				[Asset]() { return Asset.IsValid(); }, [Asset]() { UPjcSubsystem::OpenAssetEditor(Asset); }, ClassIcon)
		]
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(FMargin {0.0f, 0.0f, 4.0f, 0.0f})
		[
			PjcInspectorToolButton("ProjectCleaner.Menu.Browse", TEXT("Browse"), TEXT("Shows it in the Content Browser (Ctrl+B)"), false,
				[Asset]() { return Asset.IsValid(); }, [Asset]() { PjcInspectorBrowse({Asset}); })
		]
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(FMargin {0.0f, 0.0f, 4.0f, 0.0f})
		[
			PjcInspectorToolButton("ProjectCleaner.Menu.SizeMap", TEXT("Size map"), TEXT("Shows it and its dependencies, by size"), false,
				[Asset]() { return Asset.IsValid(); }, [Asset]() { UPjcSubsystem::OpenSizeMapViewer({Asset}); })
		]
		+ SHorizontalBox::Slot().FillWidth(1.0f)
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
		[
			SNew(STextBlock)
			.Text(FText::FromString(TEXT("Saved asset data")))
			.ToolTip(PjcWidgets::MakeToolTip(TEXT("Source of this information"), GetBasisText()))
			.Font(FPjcStyles::GetFont("Regular", 8))
			.ColorAndOpacity(FSlateColor::UseSubduedForeground())
		];
	// clang-format on
}

TSharedRef<SWidget> SPjcTabInspector::MakeChip(const int32 Node) {
	if (!Model.Packages.IsValidIndex(Node)) return SNullWidget::NullWidget;

	const bool bMe = Node == FocusNode;
	const FAssetData& Asset = Model.Assets[Node];
	const PjcWidgets::FAssetType& Type = PjcWidgets::GetAssetType(Asset);
	const FName Package = Model.Packages[Node];
	const FString Name = bMe ? FString {TEXT("this")} : PjcInspectorShortName(Package);
	const FString More = Type.Label + TEXT(" \u00B7 ") + PjcFormat::Size(Model.Sizes[Node]) + (bMe ? TEXT("") : TEXT("\nClick to inspect it"));
	// clang-format off
	return SNew(SButton)
		.ButtonStyle(&PjcShim::GetStyle().GetWidgetStyle<FButtonStyle>(TEXT("NoBorder")))
#if ENGINE_MAJOR_VERSION < 5
		.ForegroundColor(FSlateColor::UseForeground())
#endif
		.ContentPadding(FMargin {0.0f})
		.ToolTip(PjcWidgets::MakeToolTip(PjcInspectorShortName(Package), Package.ToString(), More))
		.IsEnabled(!bMe)
		.OnClicked_Lambda([this, Package]() { SetFocus(Package, true); return FReply::Handled(); })
		[
			SNew(SBorder)
			.BorderImage(FPjcStyles::Get().GetBrush("ProjectCleaner.Pill"))
			.BorderBackgroundColor(PjcInspectorColor(bMe ? "ProjectCleaner.Color.Marked" : "ProjectCleaner.Color.Hover"))
			.Padding(FMargin {5.0f, 1.0f, 7.0f, 1.0f})
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(FMargin {0.0f, 0.0f, 5.0f, 0.0f})
				[
					SNew(SBox).WidthOverride(14.0f).HeightOverride(14.0f)
					[
						SNew(SImage).Image(Type.Icon)
					]
				]
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
				[
					SNew(STextBlock)
					.Text(FText::FromString(Name))
					.Font(FPjcStyles::GetFont("Regular", 9))
					.ColorAndOpacity(PjcInspectorColor(bMe ? "ProjectCleaner.Color.Strong" : "ProjectCleaner.Color.Text"))
				]
			]
		];
	// clang-format on
}

TSharedRef<SWidget> SPjcTabInspector::MakeAnswer() {
	const TSharedRef<SVerticalBox> Facts = SNew(SVerticalBox);
	const auto Fact = [&Facts](const FString& Caption, const TSharedRef<SWrapBox>& Value, const FString& ToolTip = FString {}) {
		// clang-format off
		Facts->AddSlot().AutoHeight().Padding(FMargin {0.0f, 2.0f})
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Top).Padding(FMargin {0.0f, 4.0f, 0.0f, 0.0f})
			[
				SNew(SBox).WidthOverride(96.0f)
				[
					PjcInspectorCaption(Caption, ToolTip)
				]
			]
			+ SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center)
			[
				Value
			]
		];
		// clang-format on
	};
	const auto Line = []() {
		return SNew(SWrapBox).UseAllottedSize(true).InnerSlotPadding(FVector2D {4.0f, 4.0f});
	};
	const auto Add = [](const TSharedRef<SWrapBox>& Box, const TSharedRef<SWidget>& Widget) {
		Box->AddSlot().VAlign(VAlign_Center)[Widget];
	};
	const auto Separator = []() {
		return PjcInspectorText(TEXT("\u203A"), TEXT("ProjectCleaner.Color.Muted"));
	};
	const auto ShowButton = [this](const int32 Num, const EOpenList List) -> TSharedRef<SWidget> {
		if (Num <= 0) return SNullWidget::NullWidget;
		// clang-format off
		return SNew(SButton)
			.ButtonStyle(&FPjcStyles::Get().GetWidgetStyle<FButtonStyle>("ProjectCleaner.Button.Row"))
#if ENGINE_MAJOR_VERSION < 5
			.ForegroundColor(FSlateColor::UseForeground())
#endif
			.ContentPadding(FMargin {4.0f, 0.0f})
			.OnClicked_Lambda([this, List]() { OpenList = OpenList == List ? EOpenList::None : List; RebuildHead(); return FReply::Handled(); })
			[
				SNew(STextBlock).Text(FText::FromString(OpenList == List ? TEXT("Hide") : TEXT("Show"))).ColorAndOpacity(PjcInspectorColor("ProjectCleaner.Color.Link"))
			];
		// clang-format on
	};

	const FPjcScanResult& Result = UPjcSubsystem::GetScanResult();
	const bool bReview = FocusNode != INDEX_NONE && Result.GetStatus(Focus) == EPjcAssetStatus::Review;
	TArray<int32> GoesWith;
	// what Delete takes with it
	const auto AddDeleted = [&]() {
		int64 Size = Result.GetSize(Focus);
		for (const FName Other : DeletedWith) {
			Size += Result.GetSize(Other);
			const int32 Node = Model.Find(Other);
			if (Node != INDEX_NONE && OpenList == EOpenList::Deleted) GoesWith.Add(Node);
		}
		const TSharedRef<SWrapBox> Deleted = Line();
		if (DeletedWith.Num() > 0) {
			Add(Deleted, PjcInspectorText(TEXT("Deleted together with")));
			Add(Deleted, PjcInspectorNumber(PjcFormat::Count(DeletedWith.Num())));
			const TCHAR* Others = bReview ? TEXT("other unused or review") : TEXT("other unused");
			Add(Deleted,
				PjcInspectorText(FString::Printf(TEXT("%s %s \u00B7 frees"), Others, DeletedWith.Num() == 1 ? TEXT("asset") : TEXT("assets"))));
		}
		else {
			Add(Deleted, PjcInspectorText(TEXT("No other assets \u00B7 frees")));
		}
		Add(Deleted, PjcInspectorNumber(PjcFormat::Size(Size)));
		Add(Deleted, ShowButton(DeletedWith.Num(), EOpenList::Deleted));
		Fact(TEXT("IF DELETED"), Deleted, TEXT("Delete also removes the unused assets that use it, so no reference breaks"));
	};
	if (FocusNode == INDEX_NONE || !Model.bScanned[FocusNode]) {
		const TSharedRef<SWrapBox> Why = Line();
		Add(Why, PjcInspectorText(TEXT("Not scanned and never deleted"), TEXT("ProjectCleaner.Color.Muted")));
		Fact(TEXT("WHY USED"), Why);
	}
	else if (!Model.bUsed[FocusNode]) {
		TArray<int32> Users;
		for (const FPjcModelLink& Link : Model.UsedBy[FocusNode]) {
			Users.AddUnique(Link.Other);
		}
		const TSharedRef<SWrapBox> Why = Line();
		if (Users.Num() == 0) {
			Add(Why, PjcInspectorText(TEXT("Nothing in the project uses it")));
		}
		else {
			Add(Why, PjcInspectorText(TEXT("Only unused assets use it")));
			if (Users.Num() <= 3) {
				for (const int32 User : Users) Add(Why, MakeChip(User));
			}
			else {
				Add(Why, PjcInspectorText(TEXT("\u00B7")));
				Add(Why, PjcInspectorNumber(PjcFormat::Count(Users.Num())));
				Add(Why, PjcInspectorText(TEXT("of them")));
			}
		}
		if (Result.FolderLabelUnused.Contains(Model.Packages[FocusNode])) {
			Add(Why, PjcInspectorText(TEXT("\u00B7 its folder label does not package it"), TEXT("ProjectCleaner.Color.Muted")));
		}
		Fact(TEXT("WHY UNUSED"), Why);

		AddDeleted();
		if (const FString* Holder = UPjcSubsystem::GetLastCleanupKept().Find(Focus)) {
			const TSharedRef<SWrapBox> Failed = Line();
			Add(Failed, PjcInspectorText(TEXT("Failed to delete. Reason: ") + *Holder, TEXT("ProjectCleaner.Color.Yellow")));
			Fact(TEXT("LAST DELETE"), Failed);
		}
	}
	else {
		const FPjcRoute* Route = GetPickedRoute();
		const int32 NumRoutes = Routes.Num();
		const TSharedRef<SWrapBox> Why = Line();
		if (!Route) {
			Add(Why, PjcInspectorText(TEXT("No root reaches it with the selected reference kinds"), TEXT("ProjectCleaner.Color.Muted")));
		}
		else if (Route->Steps == 0) {
			const FPjcAssetUsage* Usage = Result.Usage.Find(Focus);
			if (!bReview) Add(Why, PjcInspectorText(TEXT("It is a root \u00B7 ") + (Usage ? UPjcSubsystem::GetUsageReasonText(*Usage) : FString {})));
		}
		else {
			const TArray<int32>& Path = Route->Path;
			const bool bLong = Path.Num() > PjcInspectorMaxChain;
			for (int32 Index = 0; Index < Path.Num(); ++Index) {
				if (bLong && Index >= 2 && Index < Path.Num() - 3) {
					if (Index == 2) {
						TArray<FString> Hidden;
						for (int32 Step = 2; Step < Path.Num() - 3; ++Step) Hidden.Add(PjcInspectorShortName(Model.Packages[Path[Step]]));
						// clang-format off
						Add(Why, SNew(SBorder)
							.BorderImage(FPjcStyles::Get().GetBrush("ProjectCleaner.Pill"))
							.BorderBackgroundColor(PjcInspectorColor("ProjectCleaner.Color.Hover"))
							.Padding(FMargin {7.0f, 1.0f})
							.ToolTip(PjcWidgets::MakeToolTip(TEXT("Steps not shown"), FString::Join(Hidden, TEXT("\n")), TEXT("The Used by tab shows all of them")))
							[
								SNew(STextBlock).Text(FText::FromString(FString::Printf(TEXT("+%d"), Path.Num() - 5))).ColorAndOpacity(FSlateColor::UseSubduedForeground())
							]);
						// clang-format on
						Add(Why, Separator());
					}
					continue;
				}
				Add(Why, MakeChip(Path[Index]));
				if (Index < Path.Num() - 1) Add(Why, Separator());
			}
			if (Route->bEditor) Add(Why, PjcInspectorText(TEXT("editor only"), TEXT("ProjectCleaner.Color.Editor"), true));
			// the references say editor only, the cook packaged it: it ships
			if (Route->bEditor && Result.CookShipped.Contains(Focus)) {
				Add(Why, PjcInspectorText(TEXT("but the last cook includes it"), TEXT("ProjectCleaner.Color.Muted")));
			}
		}
		// to review: the reason of the asset where the route starts
		if (bReview) {
			const FPjcAssetUsage* Usage = Route ? Result.Usage.Find(Model.Packages[Route->Root]) : nullptr;
			const FString Reason = Usage ? UPjcSubsystem::GetUsageReasonText(*Usage) : FString {TEXT("Used only through assets to review")};
			Add(Why, PjcInspectorText((Route && Route->Steps > 0 ? TEXT("\u00B7 ") : TEXT("")) + Reason, TEXT("ProjectCleaner.Color.Review")));
		}
		if (NumRoutes > 1) {
			const int32 Picked = Routes.IndexOfByPredicate([Route](const FPjcRoute& Existing) {
				return Route && Existing.Root == Route->Root;
			});
			// clang-format off
			Add(Why, SNew(SComboButton)
				.ComboButtonStyle(&PjcShim::GetComboButtonStyle())
#if ENGINE_MAJOR_VERSION < 5
				.ForegroundColor(FSlateColor::UseForeground())
#endif
				.ContentPadding(FMargin {6.0f, 0.0f})
				.ToolTip(PjcWidgets::MakeToolTip(FText::FromString(TEXT("Other roots that keep it used, and the routes that differ most"))))
				.OnGetMenuContent(this, &SPjcTabInspector::MakeRouteMenu)
				.ButtonContent()
				[
					SNew(STextBlock)
					.Text(FText::FromString(FString::Printf(TEXT("Route %s of %s"), *PjcFormat::Count(Picked + 1), *PjcFormat::Count(NumRoutes))))
					.Font(FPjcStyles::GetFont("Regular", 8))
				]);
			// clang-format on
		}
		if (bReview) {
			Fact(TEXT("WHY REVIEW"), Why, TEXT("Possibly used. Clean project keeps it until you mark it unused, delete or exclude it"));
		}
		else {
			Fact(TEXT("WHY USED"), Why);
		}

		if (NumRoutes > 0 && !(NumRoutes == 1 && Routes[0].Steps == 0)) {
			const TSharedRef<SWrapBox> Kept = Line();
			if (NumRoutes == 1) {
				Add(Kept, PjcInspectorText(TEXT("1 root \u00B7 ") + PjcWidgets::GetAssetType(Model.Assets[Routes[0].Root]).Label));
			}
			else {
				TMap<FString, int32> ByClass;
				for (const FPjcRoute& Each : Routes) {
					++ByClass.FindOrAdd(PjcWidgets::GetAssetType(Model.Assets[Each.Root]).Label);
				}
				ByClass.ValueSort([](const int32 A, const int32 B) {
					return A > B;
				});
				TArray<FString> Parts;
				for (const auto& Pair : ByClass) {
					if (Parts.Num() == 3) {
						Parts.Add(TEXT("+") + PjcInspectorPlural(ByClass.Num() - 3, TEXT("kind")));
						break;
					}
					Parts.Add(PjcFormat::Count(Pair.Value) + TEXT(" ") + PjcInspectorClassPlural(Pair.Value, Pair.Key));
				}
				Add(Kept, PjcInspectorNumber(PjcFormat::Count(NumRoutes)));
				Add(Kept, PjcInspectorText(TEXT("roots \u00B7 ") + FString::Join(Parts, TEXT(" \u00B7 "))));
			}
			if (!Model.bRoot[FocusNode]) {
				if (Choke.Num() > 0) {
					Add(Kept, PjcInspectorText(TEXT("\u00B7 every route goes through")));
					Add(Kept, MakeChip(Choke[0]));
				}
				else if (NumRoutes > 1) {
					Add(Kept, PjcInspectorText(TEXT("\u00B7 no single asset on every route"), TEXT("ProjectCleaner.Color.Muted")));
				}
			}
			Fact(TEXT("KEPT BY"), Kept, TEXT("Roots that keep it used, and the asset that every route goes through"));
		}

		// the used assets that use it, when that says more than the line above
		if (!Model.bRoot[FocusNode]) {
			TArray<int32> Users;
			for (const FPjcModelLink& Link : Model.UsedBy[FocusNode]) {
				if (FPjcInspectorModel::Counts(Kinds, Link) && Model.GetDepth(Link.Other, Kinds) != INDEX_NONE) Users.AddUnique(Link.Other);
			}
			if (Users.Num() > 0 && Users.Num() <= 3 && !(Users.Num() == 1 && Choke.Num() > 0 && Choke[0] == Users[0])) {
				const TSharedRef<SWrapBox> Free = Line();
				Add(Free, PjcInspectorText(TEXT("Remove the references in")));
				for (const int32 User : Users) Add(Free, MakeChip(User));
				Fact(TEXT("TO FREE IT"), Free, TEXT("References to remove to make it unused"));
			}
		}

		if (bReview) AddDeleted();
		if (Retained.Num() > 1) {
			int64 Size = 0;
			for (int32 Index = 1; Index < Retained.Num(); ++Index) {
				Size += Model.Sizes[Retained[Index]];
				if (OpenList == EOpenList::UnusedAfter) GoesWith.Add(Retained[Index]);
			}
			const TSharedRef<SWrapBox> After = Line();
			Add(After, PjcInspectorNumber(PjcFormat::Count(Retained.Num() - 1)));
			Add(After, PjcInspectorText(Retained.Num() == 2 ? TEXT("other asset \u00B7") : TEXT("other assets \u00B7")));
			Add(After, PjcInspectorNumber(PjcFormat::Size(Size)));
			Add(After, ShowButton(Retained.Num() - 1, EOpenList::UnusedAfter));
			Fact(TEXT("UNUSED AFTER"), After, TEXT("Assets that only it keeps used. They become unused without it. Delete does not remove them"));
		}
	}

	// what if a user did not use it
	if (WhatIfUser != INDEX_NONE && FocusNode != INDEX_NONE) {
		const FPjcInspectorModel::FWhatIf What = Model.GetWhatIf(FocusNode, WhatIfUser, Kinds);
		const TSharedRef<SWrapBox> If = Line();
		Add(If, PjcInspectorText(TEXT("Without")));
		Add(If, MakeChip(WhatIfUser));
		if (What.bStill) {
			Add(If, PjcInspectorText(TEXT("it is still used via")));
			for (int32 Index = 0; Index < What.Path.Num(); ++Index) {
				Add(If, MakeChip(What.Path[Index]));
				if (Index < What.Path.Num() - 1) Add(If, Separator());
			}
			if (What.bEditor) Add(If, PjcInspectorText(TEXT("editor only"), TEXT("ProjectCleaner.Color.Editor"), true));
		}
		else {
			const int32 Others = FMath::Max(0, What.Num - 1);
			Add(If,
				PjcInspectorText(
					Others > 0 ? FString::Printf(TEXT("it becomes unused, with %s \u00B7 frees"), *PjcInspectorPlural(Others, TEXT("other asset")))
							   : TEXT("it becomes unused \u00B7 frees"),
					TEXT("ProjectCleaner.Color.Red")
				));
			Add(If, PjcInspectorNumber(PjcFormat::Size(What.Size)));
		}
		// clang-format off
		Add(If, SNew(SButton)
			.ButtonStyle(&FPjcStyles::Get().GetWidgetStyle<FButtonStyle>("ProjectCleaner.Button.Row"))
#if ENGINE_MAJOR_VERSION < 5
			.ForegroundColor(FSlateColor::UseForeground())
#endif
			.ContentPadding(FMargin {4.0f, 0.0f})
			.OnClicked_Lambda([this]() { WhatIfUser = INDEX_NONE; RebuildHead(); return FReply::Handled(); })
			[
				SNew(STextBlock).Text(FText::FromString(TEXT("Close"))).ColorAndOpacity(PjcInspectorColor("ProjectCleaner.Color.Link"))
			]);
		// clang-format on
		Fact(TEXT("WHAT IF"), If, TEXT("Result if that asset did not use it"));
	}

	// who keeps the assets of a group
	if (Keepers.Num() > 0) {
		const TSharedRef<SWrapBox> Keep = Line();
		Add(Keep, PjcInspectorText(KeepersLabel));
		for (int32 Index = 0; Index < Keepers.Num(); Index += 2) {
			const int32 Keeper = Keepers[Index];
			const int32 Num = Keepers[Index + 1];
			if (Keeper >= 0) {
				Add(Keep, MakeChip(Keeper));
				Add(Keep, PjcInspectorText(TEXT("keeps ") + PjcFormat::Count(Num)));
			}
			else {
				const TCHAR* What = Keeper == FPjcInspectorModel::SeveralRoots ? TEXT("several roots")
					: Keeper == -10											   ? TEXT("roots themselves")
																			   : TEXT("nothing: unused");
				Add(Keep, PjcInspectorText(FString::Printf(TEXT("%s %s"), What, *PjcFormat::Count(Num)), TEXT("ProjectCleaner.Color.Muted")));
			}
			if (Index + 2 < Keepers.Num()) Add(Keep, PjcInspectorText(TEXT("\u00B7"), TEXT("ProjectCleaner.Color.Muted")));
		}
		// clang-format off
		Add(Keep, SNew(SButton)
			.ButtonStyle(&FPjcStyles::Get().GetWidgetStyle<FButtonStyle>("ProjectCleaner.Button.Row"))
#if ENGINE_MAJOR_VERSION < 5
			.ForegroundColor(FSlateColor::UseForeground())
#endif
			.ContentPadding(FMargin {4.0f, 0.0f})
			.OnClicked_Lambda([this]() { Keepers.Reset(); RebuildHead(); return FReply::Handled(); })
			[
				SNew(STextBlock).Text(FText::FromString(TEXT("Close"))).ColorAndOpacity(PjcInspectorColor("ProjectCleaner.Color.Link"))
			]);
		// clang-format on
		Fact(TEXT("KEPT BY"), Keep, TEXT("Assets that keep the selected assets used"));
	}

	if (GoesWith.Num() > 0) {
		const TSharedRef<SVerticalBox> List = SNew(SVerticalBox);
		for (int32 Index = 0; Index < GoesWith.Num() && Index < PjcInspectorMaxList; ++Index) {
			const int32 Node = GoesWith[Index];
			const FName Package = Model.Packages[Node];
			const PjcWidgets::FAssetType& Type = PjcWidgets::GetAssetType(Model.Assets[Node]);
			// clang-format off
			List->AddSlot().AutoHeight()
			[
				SNew(SButton)
				.ButtonStyle(&FPjcStyles::Get().GetWidgetStyle<FButtonStyle>("ProjectCleaner.Button.Row"))
#if ENGINE_MAJOR_VERSION < 5
				.ForegroundColor(FSlateColor::UseForeground())
#endif
				.ContentPadding(FMargin {8.0f, 2.0f})
				.ToolTip(PjcWidgets::MakeToolTip(FText::FromString(Package.ToString() + TEXT("\nClick to inspect it"))))
				.OnClicked_Lambda([this, Package]() { SetFocus(Package, true); return FReply::Handled(); })
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(FMargin {0.0f, 0.0f, 6.0f, 0.0f})
					[
						SNew(SBox).WidthOverride(16.0f).HeightOverride(16.0f)
						[
							SNew(SImage).Image(Type.Icon)
						]
					]
					+ SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center)
					[
						SNew(STextBlock).Text(FText::FromString(PjcInspectorShortName(Package)))
					]
					+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
					[
						SNew(STextBlock).Text(FText::FromString(PjcFormat::Size(Model.Sizes[Node]))).Font(PjcWidgets::GetFontMono(8)).ColorAndOpacity(FSlateColor::UseSubduedForeground())
					]
				]
			];
			// clang-format on
		}
		if (GoesWith.Num() > PjcInspectorMaxList) {
			TArray<FName> All;
			for (const int32 Node : GoesWith) All.Add(Model.Packages[Node]);
			const TWeakPtr<FTabManager> Tabs = TabManager;
			// clang-format off
			List->AddSlot().AutoHeight()
			[
				SNew(SButton)
				.ButtonStyle(&FPjcStyles::Get().GetWidgetStyle<FButtonStyle>("ProjectCleaner.Button.Row"))
#if ENGINE_MAJOR_VERSION < 5
				.ForegroundColor(FSlateColor::UseForeground())
#endif
				.ContentPadding(FMargin {8.0f, 2.0f})
				.ToolTip(PjcWidgets::MakeToolTip(FText::FromString(TEXT("Selects them all in the Assets tab"))))
				.OnClicked_Lambda([Tabs, All]() { PjcTabs::SelectAssets(Tabs, All); return FReply::Handled(); })
				[
					SNew(STextBlock)
					.Text(FText::FromString(FString::Printf(TEXT("+%s more \u00B7 Select in Assets"), *PjcFormat::Count(GoesWith.Num() - PjcInspectorMaxList))))
					.ColorAndOpacity(FSlateColor::UseSubduedForeground())
				]
			];
			// clang-format on
		}
		// clang-format off
		Facts->AddSlot().AutoHeight().Padding(FMargin {96.0f, 4.0f, 0.0f, 0.0f})
		[
			SNew(SBox).MaxDesiredWidth(560.0f)
			[
				SNew(SBorder).BorderImage(PjcShim::GetBrush(TEXT("ToolPanel.DarkGroupBorder"))).Padding(FMargin {2.0f})
				[
					List
				]
			]
		];
		// clang-format on
	}
	return Facts;
}

TSharedRef<SWidget> SPjcTabInspector::MakeRouteMenu() {
	FMenuBuilder Menu {true, nullptr};
	const FPjcRoute* Picked = GetPickedRoute();
	const auto Label = [this, Picked](const FPjcRoute& Route, const bool bVia) {
		FString Text = (Picked && Picked->Root == Route.Root ? TEXT("\u2713 ") : TEXT("")) + PjcInspectorShortName(Model.Packages[Route.Root]);
		Text += TEXT(" \u00B7 ") + FString {PjcInspectorSourceTitle(Model.Reasons[Route.Root])};
		if (bVia && Route.Path.Num() > 2) Text += TEXT(" \u00B7 via ") + PjcInspectorShortName(Model.Packages[Route.Path[Route.Path.Num() - 2]]);
		Text += TEXT(" \u00B7 ") + PjcInspectorSteps(Route.Steps) + (Route.bEditor ? TEXT(" \u00B7 editor only") : TEXT(""));
		return Text;
	};
	const auto Pick = [this](const int32 Root) {
		RouteRoot = Root;
		Expanded.Reset();
		bAutoExpand = true;
		Closed.Reset();
		bUses = false;
		RebuildAll();
	};

	Menu.BeginSection(NAME_None, FText::FromString(TEXT("Key routes. Top route and the routes that differ most")));
	for (const int32 Index : KeyRoutes) {
		const FPjcRoute& Route = Routes[Index];
		const int32 Root = Route.Root;
		PjcWidgets::AddMenuEntry(Menu, EPjcMenuIcon::None, Label(Route, true), Model.Packages[Root].ToString(), [Pick, Root]() {
			Pick(Root);
		});
	}
	Menu.EndSection();

	if (Picked) {
		// the ranking can be told: a root to take first, or last, for every asset
		const FName RootPackage = Model.Packages[Picked->Root];
		const FString RootName = PjcInspectorShortName(RootPackage);
		const int32 Now = PreferPackages.FindRef(RootPackage);
		const auto SetPrefer = [this, RootPackage](const int32 Value) {
			if (PreferPackages.FindRef(RootPackage) == Value)
				PreferPackages.Remove(RootPackage);
			else
				PreferPackages.Add(RootPackage, Value);
			RouteRoot = INDEX_NONE;
			Expanded.Reset();
			bAutoExpand = true;
			Closed.Reset();
			RebuildAll();
		};
		Menu.BeginSection(NAME_None, FText::FromString(TEXT("This root")));
		const FString Mark = TEXT("\u2713 ");
		PjcWidgets::AddMenuEntry(
			Menu,
			EPjcMenuIcon::None,
			(Now == 1 ? Mark : FString {}) + TEXT("Prefer ") + RootName,
			TEXT("Shows routes from this root first, for all assets. Click again to reset"),
			[SetPrefer]() {
				SetPrefer(1);
			}
		);
		PjcWidgets::AddMenuEntry(
			Menu,
			EPjcMenuIcon::None,
			(Now == -1 ? Mark : FString {}) + TEXT("Avoid ") + RootName,
			TEXT("Shows routes from this root last, for all assets. Click again to reset"),
			[SetPrefer]() {
				SetPrefer(-1);
			}
		);
		if (PreferPackages.Num() > 0) {
			PjcWidgets::AddMenuEntry(
				Menu,
				EPjcMenuIcon::Reset,
				FString::Printf(TEXT("Reset preferred and avoided roots (%d)"), PreferPackages.Num()),
				TEXT("Restores default order of routes"),
				[this]() {
					PreferPackages.Reset();
					RouteRoot = INDEX_NONE;
					RebuildAll();
				}
			);
		}
		Menu.EndSection();
	}

	const int32 Rest = Routes.Num() - KeyRoutes.Num();
	if (Rest > 0) {
		// every route by the class of its root, each class in a menu of its own
		TMap<FString, TArray<int32>> ByClass;
		for (int32 Index = 0; Index < Routes.Num(); ++Index) {
			ByClass.FindOrAdd(PjcWidgets::GetAssetType(Model.Assets[Routes[Index].Root]).Label).Add(Index);
		}
		ByClass.ValueSort([](const TArray<int32>& A, const TArray<int32>& B) {
			return A.Num() > B.Num();
		});
		Menu.BeginSection(
			NAME_None, FText::FromString(FString::Printf(TEXT("%s \u00B7 by kind of root"), *PjcInspectorPlural(Routes.Num(), TEXT("route"))))
		);
		for (const auto& Pair : ByClass) {
			const TArray<int32> Indices = Pair.Value;
			const FString Title = PjcFormat::Count(Indices.Num()) + TEXT(" ") + PjcInspectorClassPlural(Indices.Num(), Pair.Key);
			Menu.AddSubMenu(
				FText::FromString(Title), FText::GetEmpty(), FNewMenuDelegate::CreateLambda([this, Indices, Label, Pick](FMenuBuilder& Sub) {
					for (int32 Each = 0; Each < Indices.Num() && Each < PjcInspectorPage; ++Each) {
						const FPjcRoute& Route = Routes[Indices[Each]];
						const int32 Root = Route.Root;
						PjcWidgets::AddMenuEntry(Sub, EPjcMenuIcon::None, Label(Route, true), Model.Packages[Root].ToString(), [Pick, Root]() {
							Pick(Root);
						});
					}
					if (Indices.Num() > PjcInspectorPage) {
						Sub.AddMenuEntry(
							FText::FromString(FString::Printf(TEXT("+%s more"), *PjcFormat::Count(Indices.Num() - PjcInspectorPage))),
							FText::GetEmpty(),
							FSlateIcon {},
							FUIAction {FExecuteAction {}, FCanExecuteAction::CreateLambda([]() {
										   return false;
									   })}
						);
					}
				})
			);
		}
		Menu.EndSection();
	}
	return Menu.MakeWidget();
}

TSharedRef<SWidget> SPjcTabInspector::MakeTabs() {
	const auto Tab = [this](const bool bForUses, const TCHAR* Label, const int32 Num) {
		// clang-format off
		return SNew(SButton)
			.ButtonStyle(&PjcShim::GetStyle().GetWidgetStyle<FButtonStyle>(TEXT("NoBorder")))
#if ENGINE_MAJOR_VERSION < 5
			.ForegroundColor(FSlateColor::UseForeground())
#endif
			.ContentPadding(FMargin {0.0f})
			.OnClicked_Lambda([this, bForUses]() { ShowUses(bForUses); return FReply::Handled(); })
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight().Padding(FMargin {10.0f, 7.0f, 10.0f, 5.0f})
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
					[
						SNew(STextBlock)
						.Text(FText::FromString(Label))
						.ColorAndOpacity(bUses == bForUses ? FSlateColor {PjcInspectorColor("ProjectCleaner.Color.Strong")} : FSlateColor::UseSubduedForeground())
					]
					+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(FMargin {6.0f, 0.0f, 0.0f, 0.0f})
					[
						SNew(STextBlock).Text(FText::FromString(PjcFormat::Count(Num))).Font(PjcWidgets::GetFontMono(8)).ColorAndOpacity(FSlateColor::UseSubduedForeground())
					]
				]
				+ SVerticalBox::Slot().AutoHeight()
				[
					SNew(SBox).HeightOverride(2.0f)
					[
						SNew(SImage)
						.Image(FCoreStyle::Get().GetBrush("WhiteBrush"))
						.ColorAndOpacity(bUses == bForUses ? PjcInspectorColor("ProjectCleaner.Color.Accent") : FLinearColor::Transparent)
					]
				]
			];
		// clang-format on
	};
	int32 NumBy = 0;
	int32 NumUses = 0;
	if (FocusNode != INDEX_NONE) {
		for (const FPjcModelLink& Link : Model.UsedBy[FocusNode]) {
			if (FPjcInspectorModel::Counts(Kinds, Link) || Link.Via != EPjcUsageReason::None) ++NumBy;
		}
		for (const FPjcModelLink& Link : Model.Uses[FocusNode]) {
			if (FPjcInspectorModel::Counts(Kinds, Link) || Link.Via != EPjcUsageReason::None) ++NumUses;
		}
	}
	const auto KindChip = [this](const uint8 Bit, const TCHAR* Label, const FName Color, const TCHAR* ToolTip) {
		return PjcInspectorChipToggle(
			Label,
			ToolTip,
			PjcInspectorColor(Color),
			-1,
			[this, Bit]() {
				return (Kinds & Bit) != 0;
			},
			[this, Bit]() {
				if ((Kinds & Bit) != 0 && (Kinds & ~Bit) == 0) {
					UPjcSubsystem::ShowNotification(TEXT("At least one reference kind must stay on"), SNotificationItem::CS_None, 2.0f);
					return;
				}
				Kinds ^= Bit;
				WhatIfUser = INDEX_NONE;
				Expanded.Reset();
				bAutoExpand = true;
				Closed.Reset();
				RebuildAll();
			}
		);
	};

	// clang-format off
	return SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Bottom)
		[
			Tab(false, TEXT("Used by"), NumBy)
		]
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Bottom)
		[
			Tab(true, TEXT("Uses"), NumUses)
		]
		+ SHorizontalBox::Slot().FillWidth(1.0f)
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(FMargin {0.0f, 0.0f, 8.0f, 0.0f})
		[
			PjcInspectorCaption(TEXT("REFERENCES"), TEXT("Reference kinds that count for all results on this page"))
		]
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(FMargin {0.0f, 0.0f, 4.0f, 0.0f})
		[
			KindChip(PjcLinkKinds::Hard, TEXT("Hard"), "ProjectCleaner.Color.Muted", PjcInspectorKindToolTip(EPjcLinkKind::Hard))
		]
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(FMargin {0.0f, 0.0f, 4.0f, 0.0f})
		[
			KindChip(PjcLinkKinds::Soft, TEXT("Soft"), "ProjectCleaner.Color.SoftLink", PjcInspectorKindToolTip(EPjcLinkKind::Soft))
		]
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
		[
			KindChip(PjcLinkKinds::EditorOnly, TEXT("Editor only"), "ProjectCleaner.Color.Editor", PjcInspectorKindToolTip(EPjcLinkKind::EditorOnly))
		];
	// clang-format on
}

// the tree

void SPjcTabInspector::RebuildTree() {
	TreeItems.Reset();
	if (TreeView.IsValid()) TreeView->ClearExpandedItems();

	SearchResult = FPjcInspectorModel::FSearch {};
	TMap<FString, TPair<int32, FLinearColor>> Classes;
	if (FocusNode != INDEX_NONE) {
		if (IsTreeSearch()) {
			// a name, or where a reference is set when that was read
			SearchResult = Model.Search(FocusNode, !bUses, Kinds, [this](const int32 From, const FPjcModelLink& Link) {
				if (PjcInspectorShortName(Model.Packages[Link.Other]).Contains(TreeSearch)) return true;
				FPjcInspectorItem Probe;
				Probe.Holder = bUses ? From : Link.Other;
				Probe.Target = bUses ? Link.Other : From;
				Probe.Link = Link;
				FString ToolTip;
				FName Color;
				return GetWhereText(Probe, ToolTip, Color).Contains(TreeSearch) || ToolTip.Contains(TreeSearch);
			});
		}
		TArray<int32> RouteRest;
		const FPjcRoute* Route = bUses ? nullptr : GetPickedRoute();
		if (Route) {
			for (int32 Index = Route->Path.Num() - 2; Index >= 0; --Index) RouteRest.Add(Route->Path[Index]);
		}
		TreeItems = MakeLevel(FocusNode, 0, nullptr, Focus.ToString(), Route ? &RouteRest : nullptr);

		for (const FPjcModelLink& Link : bUses ? Model.Uses[FocusNode] : Model.UsedBy[FocusNode]) {
			if (!FPjcInspectorModel::Counts(Kinds, Link) && Link.Via == EPjcUsageReason::None) continue;

			const PjcWidgets::FAssetType& Type = PjcWidgets::GetAssetType(Model.Assets[Link.Other]);
			TPair<int32, FLinearColor>& Entry = Classes.FindOrAdd(Type.Label, TPair<int32, FLinearColor> {0, Type.Color});
			++Entry.Key;
		}
	}

	// class chips over the first level
	if (ChipsBox.IsValid()) {
		ChipsBox->ClearChildren();
		if (Classes.Num() > 1) {
			Classes.ValueSort([](const TPair<int32, FLinearColor>& A, const TPair<int32, FLinearColor>& B) {
				return A.Key > B.Key;
			});
			for (const auto& Pair : Classes) {
				const FString Label = Pair.Key;
				// clang-format off
				ChipsBox->AddSlot()
				[
					PjcInspectorChipToggle(Label, TEXT("Shows only these on the first level"), Pair.Value.Value, Pair.Value.Key,
						[this, Label]() { return ClassChips.Num() == 0 || ClassChips.Contains(Label); },
						[this, Label]() {
							if (ClassChips.Contains(Label)) ClassChips.Remove(Label);
							else ClassChips.Add(Label);
							RebuildTree();
						})
				];
				// clang-format on
			}
		}
	}

	if (TreeView.IsValid()) {
		TreeView->RequestTreeRefresh();
		if (bAutoExpand && !IsTreeSearch() && TreeItems.Num() > 0) {
			bAutoExpand = false;
			AutoExpand();
		}
		if (IsTreeSearch()) {
			ExpandSearch();
		}
		else {
			RestoreExpansion(TreeItems);
		}
	}
	UpdateNeedRead();
}

void SPjcTabInspector::AutoExpand() {
	// up to three levels on screen, a level only while the tree stays at 30 rows or fewer
	constexpr int32 MaxRows = 30;
	constexpr int32 MaxOpenLevels = 2;
	int32 NumRows = TreeItems.Num();
	TSet<int32> Opened;
	TArray<FItemPtr> Level = TreeItems;
	for (int32 Depth = 0; Depth < MaxOpenLevels && Level.Num() > 0; ++Depth) {
		TArray<FItemPtr> Open;
		TArray<FItemPtr> Next;
		int32 NumAdded = 0;
		for (const FItemPtr& Item : Level) {
			if (ShouldExpand(Item)) {
				// open already (a route): its rows are on screen
				BuildChildren(Item);
				NumRows += Item->Children.Num();
				Next.Append(Item->Children);
				continue;
			}
			if (Item->Kind != FPjcInspectorItem::EKind::Asset || Item->bCircular || Opened.Contains(Item->Node)) continue;

			BuildChildren(Item);
			if (Item->Children.Num() == 0) continue;

			Open.Add(Item);
			NumAdded += Item->Children.Num();
			Next.Append(Item->Children);
		}
		if (Open.Num() == 0 || NumRows + NumAdded > MaxRows) break;

		for (const FItemPtr& Item : Open) {
			Expanded.Add(Item->Key);
			Opened.Add(Item->Node);
		}
		NumRows += NumAdded;
		Level = MoveTemp(Next);
	}
}

void SPjcTabInspector::SortLinks(TArray<FPjcModelLink>& Links) const {
	const FPjcScanResult& Result = UPjcSubsystem::GetScanResult();
	// Used by: closest to a root first, unused last. Uses: what only this keeps first, then the biggest
	Links.Sort([this, &Result](const FPjcModelLink& A, const FPjcModelLink& B) {
		const FName PackageA = Model.Packages[A.Other];
		const FName PackageB = Model.Packages[B.Other];
		if (!bUses) {
			const int32 RankA = PjcInspectorStatusRank(Result.GetStatus(PackageA), Model.bScanned[A.Other]);
			const int32 RankB = PjcInspectorStatusRank(Result.GetStatus(PackageB), Model.bScanned[B.Other]);
			if (RankA != RankB) return RankA < RankB;
			const int32 DepthA = Model.GetDepth(A.Other, Kinds);
			const int32 DepthB = Model.GetDepth(B.Other, Kinds);
			if (DepthA != DepthB) return DepthA == INDEX_NONE ? false : DepthB == INDEX_NONE ? true : DepthA < DepthB;
		}
		else {
			const bool bOnlyA = RetainedSet.Contains(A.Other);
			const bool bOnlyB = RetainedSet.Contains(B.Other);
			if (bOnlyA != bOnlyB) return bOnlyA;
			if (Model.Sizes[A.Other] != Model.Sizes[B.Other]) return Model.Sizes[A.Other] > Model.Sizes[B.Other];
		}
		return PjcInspectorShortName(PackageA) < PjcInspectorShortName(PackageB);
	});
}

SPjcTabInspector::FItemPtr
SPjcTabInspector::MakeAssetItem(const int32 Owner, const FPjcModelLink& Link, const int32 Depth, const FItemPtr& Parent, const FString& Key) {
	const FItemPtr Item = MakeShared<FPjcInspectorItem>();
	Item->Kind = FPjcInspectorItem::EKind::Asset;
	Item->Node = Link.Other;
	Item->Link = Link;
	Item->Holder = bUses ? Owner : Link.Other;
	Item->Target = bUses ? Link.Other : Owner;
	Item->Owner = Owner;
	Item->Depth = Depth;
	Item->Parent = Parent;
	Item->Key = Key + TEXT(">") + Model.Packages[Link.Other].ToString();
	// a reference back to an asset above it: no further levels
	Item->bCircular = Link.Other == FocusNode;
	for (FItemPtr Up = Parent; Up.IsValid() && !Item->bCircular; Up = Up->Parent.Pin()) {
		if (Up->Kind == FPjcInspectorItem::EKind::Asset && Up->Node == Link.Other) Item->bCircular = true;
	}
	return Item;
}

TArray<SPjcTabInspector::FItemPtr>
SPjcTabInspector::MakeLevel(const int32 Owner, const int32 Depth, const FItemPtr& Parent, const FString& Key, const TArray<int32>* RouteRest) {
	TArray<FItemPtr> Out;
	TArray<FPjcModelLink> Links;
	for (const FPjcModelLink& Link : bUses ? Model.Uses[Owner] : Model.UsedBy[Owner]) {
		if (!FPjcInspectorModel::Counts(Kinds, Link) && Link.Via == EPjcUsageReason::None) continue;
		if (IsTreeSearch() && !SearchResult.Keep.Contains(Link.Other)) continue;
		if (!IsTreeSearch() && Depth == 0 && ClassChips.Num() > 0 && !ClassChips.Contains(PjcWidgets::GetAssetType(Model.Assets[Link.Other]).Label))
			continue;

		Links.Add(Link);
	}
	SortLinks(Links);

	// the route the answer shows first, open: the answer to why inside the tree
	if (!IsTreeSearch() && RouteRest && RouteRest->Num() > 0) {
		const int32 Next = (*RouteRest)[0];
		const int32 Index = Links.IndexOfByPredicate([Next](const FPjcModelLink& Link) {
			return Link.Other == Next;
		});
		if (Index != INDEX_NONE) {
			const FItemPtr Item = MakeAssetItem(Owner, Links[Index], Depth, Parent, Key);
			Item->bRoute = true;
			Item->RouteRest = TArray<int32> {RouteRest->GetData() + 1, RouteRest->Num() - 1};
			Out.Add(Item);
			Links.RemoveAt(Index);
		}
	}

	// what a read asset uses, as its Details panel shows it: categories, then the property and its asset
	const FName OwnerPackage = Model.Packages[Owner];
	const FPjcLocations* Read = bUses && !IsTreeSearch() ? Locations.Find(OwnerPackage) : nullptr;
	if (Read && Links.Num() > 0) {
		struct FCat
		{
			FString Label;
			TArray<TSharedPtr<FCat>> Kids;
			TArray<TPair<FPjcModelLink, FString>> Rows;
		};
		const TSharedPtr<FCat> Root = MakeShared<FCat>();
		const auto Child = [](const TSharedPtr<FCat>& Cat, const FString& Label) {
			for (const TSharedPtr<FCat>& Kid : Cat->Kids) {
				if (Kid->Label == Label) return Kid;
			}
			const TSharedPtr<FCat> Kid = MakeShared<FCat>();
			Kid->Label = Label;
			Cat->Kids.Add(Kid);
			return Kid;
		};
		for (const FPjcModelLink& Link : Links) {
			const FName Target = Model.Packages[Link.Other];
			bool bPlaced = false;
			for (const FPjcLocation& Place : Read->Places) {
				if (Place.Target != Target) continue;

				TSharedPtr<FCat> Cat = Root;
				for (const FString& Part : Place.Parts) Cat = Child(Cat, Part);
				Cat->Rows.Emplace(Link, Place.Property);
				bPlaced = true;
			}
			if (!bPlaced) {
				const TCHAR* Where = Link.Via != EPjcUsageReason::None ? TEXT("Kept for it")
					: Read->NotFound.Contains(Target)				   ? TEXT("Not in a property")
																	   : TEXT("Other");
				Child(Root, Where)->Rows.Emplace(Link, FString {});
			}
		}
		// entries of an array in index order: "[2] ..." before "[10] ..."
		const auto EntryIndex = [](const FString& Property) {
			return Property.StartsWith(TEXT("[")) ? FCString::Atoi(*Property + 1) : INDEX_NONE;
		};
		const TFunction<void(const TSharedPtr<FCat>&, int32, const FItemPtr&, const FString&, TArray<FItemPtr>&)> Draw
			= [&](const TSharedPtr<FCat>& Cat, const int32 AtDepth, const FItemPtr& Up, const FString& UpKey, TArray<FItemPtr>& Into) {
				  Cat->Rows.StableSort([&EntryIndex](const TPair<FPjcModelLink, FString>& A, const TPair<FPjcModelLink, FString>& B) {
					  return EntryIndex(A.Value) < EntryIndex(B.Value);
				  });
				  for (const TPair<FPjcModelLink, FString>& Row : Cat->Rows) {
					  const FItemPtr Item = MakeAssetItem(Owner, Row.Key, AtDepth, Up, UpKey);
					  Item->Property = Row.Value;
					  Item->Key += TEXT("@") + Row.Value;
					  Into.Add(Item);
				  }
				  for (const TSharedPtr<FCat>& Kid : Cat->Kids) {
					  // a category with one sub category and nothing else reads as one line
					  TArray<FString> Label {Kid->Label};
					  TSharedPtr<FCat> Inner = Kid;
					  while (Inner->Rows.Num() == 0 && Inner->Kids.Num() == 1) {
						  Inner = Inner->Kids[0];
						  Label.Add(Inner->Label);
					  }
					  const FItemPtr Item = MakeShared<FPjcInspectorItem>();
					  Item->Kind = FPjcInspectorItem::EKind::Category;
					  Item->Label = FString::Join(Label, TEXT(" \u203A "));
					  Item->Key = UpKey + TEXT("|c:") + FString::Join(Label, TEXT("/"));
					  Item->Depth = AtDepth;
					  Item->Parent = Up;
					  Item->Owner = Owner;
					  Item->bBuilt = true;
					  Draw(Inner, AtDepth + 1, Item, Item->Key, Item->Children);
					  int32 Num = 0;
					  TArray<FItemPtr> Count = Item->Children;
					  for (int32 Head = 0; Head < Count.Num(); ++Head) {
						  if (Count[Head]->Kind == FPjcInspectorItem::EKind::Asset) ++Num;
						  Count.Append(Count[Head]->Children);
					  }
					  Item->Shown = Num;
					  Into.Add(Item);
				  }
			  };
		Draw(Root, Depth, Parent, Key, Out);
		return Out;
	}

	if (IsTreeSearch() || Links.Num() <= PjcInspectorGroupAt) {
		for (const FPjcModelLink& Link : Links) {
			Out.Add(MakeAssetItem(Owner, Link, Depth, Parent, Key));
		}
		return Out;
	}

	// a big level: a group per class
	TMap<FString, TArray<FPjcModelLink>> ByClass;
	for (const FPjcModelLink& Link : Links) {
		ByClass.FindOrAdd(PjcWidgets::GetAssetType(Model.Assets[Link.Other]).Label).Add(Link);
	}
	ByClass.ValueSort([](const TArray<FPjcModelLink>& A, const TArray<FPjcModelLink>& B) {
		return A.Num() > B.Num();
	});
	for (auto& Pair : ByClass) {
		const FItemPtr Item = MakeShared<FPjcInspectorItem>();
		Item->Kind = FPjcInspectorItem::EKind::Group;
		Item->Label = Pair.Key;
		Item->Key = Key + TEXT("|") + Pair.Key;
		Item->Depth = Depth;
		Item->Parent = Parent;
		Item->Owner = Owner;
		Item->IconNode = Pair.Value[0].Other;
		Item->Members = MoveTemp(Pair.Value);
		Out.Add(Item);
	}
	return Out;
}

void SPjcTabInspector::AddGroupChildren(const FItemPtr& Item) {
	const FPjcScanResult& Result = UPjcSubsystem::GetScanResult();
	const auto StatusOf = [this, &Result](const FPjcModelLink& Link) {
		return Result.GetStatus(Model.Packages[Link.Other]);
	};
	const auto Group = [this, &Item](const FString& Label, const FString& KeyPart, TArray<FPjcModelLink>&& Members) {
		const FItemPtr Sub = MakeShared<FPjcInspectorItem>();
		Sub->Kind = FPjcInspectorItem::EKind::Group;
		Sub->Label = Label;
		Sub->Key = Item->Key + KeyPart;
		Sub->Depth = Item->Depth + 1;
		Sub->Parent = Item;
		Sub->Owner = Item->Owner;
		Sub->IconNode = Members.Num() > 0 ? Members[0].Other : INDEX_NONE;
		Sub->Members = MoveTemp(Members);
		return Sub;
	};

	// a class group splits by status, then by folder, then shows pages
	if (!Item->bStatusGroup && !Item->bFolder) {
		TMap<EPjcAssetStatus, TArray<FPjcModelLink>> ByStatus;
		for (const FPjcModelLink& Link : Item->Members) {
			ByStatus.FindOrAdd(StatusOf(Link)).Add(Link);
		}
		if (ByStatus.Num() > 1) {
			ByStatus.KeySort([](const EPjcAssetStatus A, const EPjcAssetStatus B) {
				return PjcInspectorStatusRank(A, true) < PjcInspectorStatusRank(B, true);
			});
			for (auto& Pair : ByStatus) {
				const FItemPtr Sub = Group(
					PjcInspectorStatusText(Pair.Key, true), FString::Printf(TEXT("|s:%d"), static_cast<int32>(Pair.Key)), MoveTemp(Pair.Value)
				);
				Sub->bStatusGroup = true;
				Sub->GroupStatus = Pair.Key;
				Item->Children.Add(Sub);
			}
			return;
		}
	}
	if (!Item->bFolder && Item->Members.Num() > PjcInspectorPage) {
		TMap<FString, TArray<FPjcModelLink>> ByFolder;
		for (const FPjcModelLink& Link : Item->Members) {
			ByFolder.FindOrAdd(FPackageName::GetLongPackagePath(Model.Packages[Link.Other].ToString())).Add(Link);
		}
		if (ByFolder.Num() > 1) {
			ByFolder.KeySort([](const FString& A, const FString& B) {
				return A < B;
			});
			for (auto& Pair : ByFolder) {
				TArray<FString> Parts;
				Pair.Key.ParseIntoArray(Parts, TEXT("/"));
				const FString Short = Parts.Num() >= 2 ? Parts[Parts.Num() - 2] + TEXT("/") + Parts.Last() : Pair.Key;
				const FItemPtr Sub = Group(Short, TEXT("|f:") + Pair.Key, MoveTemp(Pair.Value));
				Sub->bFolder = true;
				Item->Children.Add(Sub);
			}
			return;
		}
	}
	const int32 Shown = FMath::Min(Item->Members.Num(), Pages.FindRef(Item->Key) > 0 ? Pages.FindRef(Item->Key) : PjcInspectorPage);
	for (int32 Index = 0; Index < Shown; ++Index) {
		Item->Children.Add(MakeAssetItem(Item->Owner, Item->Members[Index], Item->Depth + 1, Item, Item->Key));
	}
	if (Shown < Item->Members.Num()) {
		const FItemPtr More = MakeShared<FPjcInspectorItem>();
		More->Kind = FPjcInspectorItem::EKind::More;
		More->Key = Item->Key + TEXT("|more");
		More->Depth = Item->Depth + 1;
		More->Parent = Item;
		More->Owner = Item->Owner;
		More->Shown = Item->Members.Num() - Shown;
		Item->Children.Add(More);
	}
}

void SPjcTabInspector::BuildChildren(const FItemPtr& Item) {
	if (!Item.IsValid() || Item->bBuilt) return;

	Item->bBuilt = true;
	if (Item->Kind == FPjcInspectorItem::EKind::Group) {
		AddGroupChildren(Item);
		return;
	}
	if (Item->Kind != FPjcInspectorItem::EKind::Asset || Item->bCircular) return;

	Item->Children = MakeLevel(Item->Node, Item->Depth + 1, Item, Item->Key, Item->bRoute ? &Item->RouteRest : nullptr);
}

bool SPjcTabInspector::ShouldExpand(const FItemPtr& Item) const {
	if (IsTreeSearch()) {
		if (Item->Kind != FPjcInspectorItem::EKind::Asset || Item->bCircular) return false;
		for (const FPjcModelLink& Link : bUses ? Model.Uses[Item->Node] : Model.UsedBy[Item->Node]) {
			if (SearchResult.Keep.Contains(Link.Other)) return true;
		}
		return false;
	}
	if (Item->bRoute || Item->Kind == FPjcInspectorItem::EKind::Category) return !Closed.Contains(Item->Key);
	return Expanded.Contains(Item->Key);
}

void SPjcTabInspector::ExpandSearch() {
	// level by level. Many ways can lead to the same asset: only its first row opens, and the tree stays short
	constexpr int32 MaxRows = 500;
	int32 NumRows = TreeItems.Num();
	TSet<int32> Opened;
	TArray<FItemPtr> Queue = TreeItems;
	for (int32 Head = 0; Head < Queue.Num() && NumRows < MaxRows; ++Head) {
		const FItemPtr Item = Queue[Head];
		if (Opened.Contains(Item->Node) || !ShouldExpand(Item)) continue;

		Opened.Add(Item->Node);
		BuildChildren(Item);
		if (Item->Children.Num() == 0) continue;

		TreeView->SetItemExpansion(Item, true);
		NumRows += Item->Children.Num();
		Queue.Append(Item->Children);
	}
}

void SPjcTabInspector::RestoreExpansion(const TArray<FItemPtr>& Items) {
	for (const FItemPtr& Item : Items) {
		if (!ShouldExpand(Item)) continue;

		BuildChildren(Item);
		if (Item->Children.Num() == 0) continue;

		TreeView->SetItemExpansion(Item, true);
		RestoreExpansion(Item->Children);
	}
}

void SPjcTabInspector::OnExpansionChanged(FItemPtr Item, bool bExpanded) {
	if (!Item.IsValid()) return;

	// every row opens where it is, also when the same asset is open in another row

	if (!IsTreeSearch()) {
		if (Item->bRoute || Item->Kind == FPjcInspectorItem::EKind::Category) {
			if (bExpanded)
				Closed.Remove(Item->Key);
			else
				Closed.Add(Item->Key);
		}
		else if (bExpanded) {
			Expanded.Add(Item->Key);
		}
		else {
			Expanded.Remove(Item->Key);
		}
	}
	UpdateNeedRead();
}

void SPjcTabInspector::UpdateNeedRead() {
	NeedRead.Reset();
	if (!TreeView.IsValid()) return;

	// the holders of the rows on screen that can be read and were not
	TArray<FItemPtr> Visible = TreeItems;
	for (int32 Head = 0; Head < Visible.Num(); ++Head) {
		const FItemPtr& Item = Visible[Head];
		if (Item->Kind == FPjcInspectorItem::EKind::Asset && Item->Link.Via == EPjcUsageReason::None) {
			const FName Holder = Model.Packages[Item->Holder];
			if (!Locations.Contains(Holder) && !NeedRead.Contains(Holder) && FPjcLocationReader::CanRead(Holder)) NeedRead.Add(Holder);
		}
		if (Item->bBuilt && TreeView->IsItemExpanded(Item)) Visible.Append(Item->Children);
	}
}

void SPjcTabInspector::ShowMore(const FItemPtr& Item) {
	const FItemPtr Group = Item.IsValid() ? Item->Parent.Pin() : nullptr;
	if (!Group.IsValid()) return;

	const int32 Now = Pages.FindRef(Group->Key) > 0 ? Pages.FindRef(Group->Key) : PjcInspectorPage;
	Pages.Add(Group->Key, Now + PjcInspectorMorePage);
	Group->Children.Reset();
	Group->bBuilt = false;
	BuildChildren(Group);
	TreeView->RequestTreeRefresh();
	UpdateNeedRead();
}

SPjcTabInspector::FItemPtr SPjcTabInspector::GetSelectedItem() const {
	if (!TreeView.IsValid()) return nullptr;

	const TArray<FItemPtr> Selected = TreeView->GetSelectedItems();
	return Selected.Num() > 0 ? Selected[0] : nullptr;
}

FString SPjcTabInspector::GetWhereText(const FPjcInspectorItem& Item, FString& OutToolTip, FName& OutColor) const {
	OutColor = TEXT("ProjectCleaner.Color.Muted");
	OutToolTip.Reset();
	if (!Model.Packages.IsValidIndex(Item.Holder) || !Model.Packages.IsValidIndex(Item.Target)) return FString {};

	const FName Holder = Model.Packages[Item.Holder];
	const FName Target = Model.Packages[Item.Target];
	const FString HolderName = PjcInspectorShortName(Holder);
	if (Item.Link.Via != EPjcUsageReason::None) {
		const FPjcAssetUsage* Usage = UPjcSubsystem::GetScanResult().Usage.Find(Model.Packages[Item.Target]);
		OutToolTip = Usage ? UPjcSubsystem::GetUsageReasonText(*Usage) : FString {};
		switch (Item.Link.Via) {
			case EPjcUsageReason::Localized :		 return TEXT("localized copy");
			case EPjcUsageReason::FolderLabelAsset : return TEXT("listed by the label");
			case EPjcUsageReason::FolderLabel :		 return TEXT("in the folder of the label");
			case EPjcUsageReason::GameplayCue :		 return TEXT("triggers the cue");
			default :								 return PjcInspectorSourceTitle(Item.Link.Via);
		}
	}
	if (Item.Link.bThrough) {
		OutToolTip = TEXT("Through a level actor saved in its own file (World Partition)");
		return TEXT("\u25A3 level actor");
	}
	if (!FPjcLocationReader::CanRead(Holder)) {
		OutToolTip = FString::Printf(TEXT("Levels are not loaded. Location inside %s is not known"), *HolderName);
		return TEXT("in the level");
	}
	const FPjcLocations* Read = Locations.Find(Holder);
	if (!Read) {
		OutToolTip = FString::Printf(TEXT("Location not read yet. Click Show in the heading to load %s and read it"), *HolderName);
		OutColor = TEXT("ProjectCleaner.Color.Line");
		return TEXT("\u00B7");
	}
	TArray<FString> Places;
	for (const FPjcLocation& Place : Read->Places) {
		if (Place.Target != Target) continue;

		Places.Add(FString::Join(Place.Parts, TEXT(" \u203A ")) + (Place.Parts.Num() > 0 ? TEXT(" \u203A ") : TEXT("")) + Place.Property);
	}
	if (Places.Num() == 0) {
		OutColor = TEXT("ProjectCleaner.Color.Yellow");
		OutToolTip = TEXT("Asset Registry lists this reference, but it was not found in asset properties. ")
			TEXT("It is stored in custom data of the asset");
		return TEXT("not in a property");
	}
	OutToolTip = TEXT("Where in ") + HolderName + TEXT(":\n") + FString::Join(Places, TEXT("\n"));
	OutColor = TEXT("ProjectCleaner.Color.Text");
	if (!Item.Property.IsEmpty()) return Item.Property;

	// the last two parts say most
	const FPjcLocation* First = Read->Places.FindByPredicate([Target](const FPjcLocation& Place) {
		return Place.Target == Target;
	});
	TArray<FString> Short;
	if (First->Parts.Num() > 0) Short.Add(First->Parts.Last());
	Short.Add(First->Property);
	return FString::Join(Short, TEXT(" \u203A ")) + (Places.Num() > 1 ? FString::Printf(TEXT("  +%d"), Places.Num() - 1) : FString {});
}

FString SPjcTabInspector::GetStatsText() const {
	if (FocusNode == INDEX_NONE) return FString {};
	if (IsTreeSearch()) {
		const int32 Hits = SearchResult.Hits.Num();
		return FString::Printf(
			TEXT("%s%s in %s \u00B7 branches that lead to them"),
			*PjcInspectorPlural(Hits, TEXT("match")).Replace(TEXT("matchs"), TEXT("matches")),
			Hits >= FPjcInspectorModel::MaxHits ? TEXT(" (the first)") : TEXT(""),
			*PjcInspectorPlural(SearchResult.Searched, TEXT("asset"))
		);
	}
	int32 Direct = 0;
	for (const FPjcModelLink& Link : bUses ? Model.Uses[FocusNode] : Model.UsedBy[FocusNode]) {
		if (FPjcInspectorModel::Counts(Kinds, Link) || Link.Via != EPjcUsageReason::None) ++Direct;
	}
	if (!bUses)
		return FString::Printf(
			TEXT("%s direct \u00B7 %s in all \u00B7 closest to a root first"), *PjcFormat::Count(Direct), *PjcFormat::Count(ReachUp.Num)
		);

	FString Text = FString::Printf(TEXT("%s direct \u00B7 %s in all"), *PjcFormat::Count(Direct), *PjcFormat::Count(ReachDown.Num));
	if (ReachDown.Num > 0) Text += TEXT(" \u00B7 ") + PjcFormat::Size(ReachDown.Size) + TEXT(" pulled in");
	if (Retained.Num() > 1) {
		int64 Only = 0;
		for (int32 Index = 1; Index < Retained.Num(); ++Index) Only += Model.Sizes[Retained[Index]];
		Text += TEXT(" \u00B7 ") + PjcFormat::Size(Only) + TEXT(" only through this");
	}
	return Text;
}

TSharedRef<ITableRow> SPjcTabInspector::OnGenerateTreeRow(FItemPtr Item, const TSharedRef<STableViewBase>& Table) {
	// clang-format off
	return SNew(SPjcInspectorTreeRow, Table)
		.Item(Item)
		.MakeCell([this](const FItemPtr& Row, const FName Column, const TSharedRef<ITableRow>& TableRow) { return MakeCell(Row, Column, TableRow); });
	// clang-format on
}

TSharedRef<SWidget> SPjcTabInspector::MakeCell(const FItemPtr& Item, const FName Column, const TSharedRef<ITableRow>& TableRow) {
	const FPjcScanResult& Result = UPjcSubsystem::GetScanResult();
	const bool bAsset = Item->Kind == FPjcInspectorItem::EKind::Asset;
	const FName Package = bAsset ? Model.Packages[Item->Node] : NAME_None;
	const auto Small = [](const FString& Text, const FName Color, const bool bMono, const FString& ToolTip = FString {}) -> TSharedRef<SWidget> {
		// clang-format off
		return SNew(STextBlock)
			.Text(FText::FromString(Text))
			.ToolTip(PjcWidgets::MakeToolTip(FText::FromString(ToolTip)))
			.Font(bMono ? PjcWidgets::GetFontMono(8) : FPjcStyles::GetFont("Regular", 8))
			.ColorAndOpacity(PjcInspectorColor(Color));
		// clang-format on
	};

	if (Column == PjcInspectorColAsset) {
		const TSharedRef<SHorizontalBox> Box = SNew(SHorizontalBox).Clipping(EWidgetClipping::ClipToBounds);
		// clang-format off
		Box->AddSlot().AutoWidth()
		[
			SNew(SBox).WidthOverride(2.0f)
			[
				SNew(SImage)
				.Image(FCoreStyle::Get().GetBrush("WhiteBrush"))
				.ColorAndOpacity(Item->bRoute ? PjcInspectorColor("ProjectCleaner.Color.Link") : FLinearColor::Transparent)
			]
		];
		Box->AddSlot().AutoWidth().VAlign(VAlign_Center).Padding(FMargin {4.0f, 0.0f, 2.0f, 0.0f})
		[
			SNew(SExpanderArrow, TableRow).StyleSet(&FPjcStyles::Get()).IndentAmount(16.0f).ShouldDrawWires(false)
		];
		// clang-format on
		if (bAsset) {
			const PjcWidgets::FAssetType& Type = PjcWidgets::GetAssetType(Model.Assets[Item->Node]);
			const EPjcAssetStatus Status = Result.GetStatus(Package);
			const FString More = Type.Label + TEXT(" \u00B7 ") + PjcFormat::Size(Model.Sizes[Item->Node]) + TEXT(" \u00B7 ")
				+ PjcInspectorStatusText(Status, Model.bScanned[Item->Node]) + TEXT("\nDouble-click or press Enter to inspect it");
			// clang-format off
			Box->AddSlot().AutoWidth().VAlign(VAlign_Center).Padding(FMargin {0.0f, 0.0f, 6.0f, 0.0f})
			[
				SNew(SBox).WidthOverride(16.0f).HeightOverride(16.0f)
				[
					SNew(SImage).Image(Type.Icon).ColorAndOpacity(PjcWidgets::GetIconColor(Type.Color))
				]
			];
			Box->AddSlot().AutoWidth().VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Text(FText::FromString(PjcInspectorShortName(Package)))
				.ToolTip(PjcWidgets::MakeToolTip(PjcInspectorShortName(Package), Package.ToString(), More))
				.ColorAndOpacity(Item->bRoute ? FSlateColor {PjcInspectorColor("ProjectCleaner.Color.Strong")} : FSlateColor::UseForeground())
			];
			// clang-format on
			return Box;
		}
		if (Item->Kind == FPjcInspectorItem::EKind::Group) {
			const FLinearColor IconColor = !Item->bFolder && Model.Assets.IsValidIndex(Item->IconNode)
				? PjcWidgets::GetIconColor(PjcWidgets::GetAssetType(Model.Assets[Item->IconNode]).Color)
				: FLinearColor::White;
			const FSlateBrush* Icon = Item->bFolder			? FPjcStyles::Get().GetBrush("ProjectCleaner.Icon.Folder")
				: Item->bStatusGroup						? nullptr
				: Model.Assets.IsValidIndex(Item->IconNode) ? PjcWidgets::GetAssetType(Model.Assets[Item->IconNode]).Icon
															: nullptr;
			// clang-format off
			Box->AddSlot().AutoWidth().VAlign(VAlign_Center).Padding(FMargin {0.0f, 0.0f, 6.0f, 0.0f})
			[
				SNew(SBox).WidthOverride(16.0f).HeightOverride(16.0f).HAlign(HAlign_Center).VAlign(VAlign_Center)
				[
					Item->bStatusGroup
						? PjcWidgets::MakeSwatch(PjcInspectorStatusColor(Item->GroupStatus, true), 7.0f)
						: StaticCastSharedRef<SWidget>(SNew(SImage).Image(Icon).ColorAndOpacity(Item->bFolder ? PjcInspectorColor("ProjectCleaner.Color.FolderTint") : IconColor))
				]
			];
			Box->AddSlot().AutoWidth().VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Text(FText::FromString(Item->Label))
				.ColorAndOpacity(Item->bStatusGroup ? FSlateColor {PjcInspectorStatusColor(Item->GroupStatus, true)} : FSlateColor::UseForeground())
			];
			Box->AddSlot().AutoWidth().VAlign(VAlign_Center).Padding(FMargin {7.0f, 0.0f, 0.0f, 0.0f})
			[
				SNew(STextBlock).Text(FText::FromString(PjcFormat::Count(Item->Members.Num()))).Font(PjcWidgets::GetFontMono(8)).ColorAndOpacity(FSlateColor::UseSubduedForeground())
			];
			// clang-format on
			return Box;
		}
		if (Item->Kind == FPjcInspectorItem::EKind::Category) {
			// clang-format off
			Box->AddSlot().AutoWidth().VAlign(VAlign_Center)
			[
				SNew(STextBlock).Text(FText::FromString(Item->Label)).Font(FPjcStyles::GetFont("Bold", 9))
			];
			Box->AddSlot().AutoWidth().VAlign(VAlign_Center).Padding(FMargin {7.0f, 0.0f, 0.0f, 0.0f})
			[
				SNew(STextBlock).Text(FText::FromString(PjcFormat::Count(Item->Shown))).Font(PjcWidgets::GetFontMono(8)).ColorAndOpacity(FSlateColor::UseSubduedForeground())
			];
			// clang-format on
			return Box;
		}
		// more of a group
		const FItemPtr More = Item;
		// clang-format off
		Box->AddSlot().AutoWidth().VAlign(VAlign_Center)
		[
			SNew(SButton)
#if ENGINE_MAJOR_VERSION < 5
			.ButtonStyle(&PjcShim::GetButtonStyle427(false))
			.ForegroundColor(FSlateColor::UseForeground())
#endif
			.ContentPadding(FMargin {8.0f, 0.0f})
			.OnClicked_Lambda([this, More]() { ShowMore(More); return FReply::Handled(); })
			[
				SNew(STextBlock)
				.Text(FText::FromString(FString::Printf(TEXT("Show %s more"), *PjcFormat::Count(FMath::Min(Item->Shown, PjcInspectorMorePage)))))
				.Font(FPjcStyles::GetFont("Regular", 8))
			]
		];
		Box->AddSlot().AutoWidth().VAlign(VAlign_Center).Padding(FMargin {8.0f, 0.0f, 0.0f, 0.0f})
		[
			SNew(STextBlock)
			.Text(FText::FromString(FString::Printf(TEXT("%s not shown \u00B7 or Browse to the group's assets"), *PjcFormat::Count(Item->Shown))))
			.Font(FPjcStyles::GetFont("Regular", 8))
			.ColorAndOpacity(FSlateColor::UseSubduedForeground())
		];
		// clang-format on
		return Box;
	}

	if (Column == PjcInspectorColKind) {
		if (bAsset) {
			if (Item->Link.Via != EPjcUsageReason::None)
				return Small(
					TEXT("kept for"), TEXT("ProjectCleaner.Color.Muted"), true, TEXT("Not a reference. Kept together with the asset it belongs to")
				);
			return Small(
				PjcInspectorKindText(Item->Link.Kind), PjcInspectorKindColor(Item->Link.Kind), true, PjcInspectorKindToolTip(Item->Link.Kind)
			);
		}
		if (Item->Kind == FPjcInspectorItem::EKind::Group) {
			TArray<FString> KindNames;
			for (const FPjcModelLink& Link : Item->Members) {
				KindNames.AddUnique(PjcInspectorKindText(Link.Kind));
			}
			return Small(FString::Join(KindNames, TEXT(" ")), TEXT("ProjectCleaner.Color.Muted"), true);
		}
		return SNullWidget::NullWidget;
	}

	if (Column == PjcInspectorColWhere) {
		if (bAsset) {
			FString ToolTip;
			FName Color;
			const FString Text = GetWhereText(*Item, ToolTip, Color);
			// clang-format off
			return SNew(STextBlock)
				.Text(FText::FromString(Text))
				.ToolTip(PjcWidgets::MakeToolTip(FText::FromString(ToolTip)))
				.Font(PjcWidgets::GetFontMono(8))
				.ColorAndOpacity(PjcInspectorColor(Color))
				.Clipping(EWidgetClipping::ClipToBounds);
			// clang-format on
		}
		if (Item->Kind == FPjcInspectorItem::EKind::Group) {
			// what the group holds by status
			TMap<EPjcAssetStatus, int32> Counts;
			for (const FPjcModelLink& Link : Item->Members) {
				++Counts.FindOrAdd(Result.GetStatus(Model.Packages[Link.Other]));
			}
			Counts.KeySort([](const EPjcAssetStatus A, const EPjcAssetStatus B) {
				return PjcInspectorStatusRank(A, true) < PjcInspectorStatusRank(B, true);
			});
			const TSharedRef<SHorizontalBox> Box = SNew(SHorizontalBox);
			for (const auto& Pair : Counts) {
				// clang-format off
				Box->AddSlot().AutoWidth().VAlign(VAlign_Center).Padding(FMargin {0.0f, 0.0f, 10.0f, 0.0f})
				[
					SNew(STextBlock)
					.Text(FText::FromString(PjcFormat::Count(Pair.Value) + TEXT(" ") + FString {PjcInspectorStatusText(Pair.Key, true)}.ToLower()))
					.Font(FPjcStyles::GetFont("Regular", 8))
					.ColorAndOpacity(PjcInspectorStatusColor(Pair.Key, true))
				];
				// clang-format on
			}
			return Box;
		}
		return SNullWidget::NullWidget;
	}

	if (Column == PjcInspectorColMeta) {
		if (bAsset) {
			if (Item->bCircular)
				return Small(TEXT("circular"), TEXT("ProjectCleaner.Color.Circular"), false, TEXT("Circular reference to an asset above"));

			const EPjcAssetStatus Status = Result.GetStatus(Package);
			const bool bScanned = Model.bScanned[Item->Node];
			if (!bUses) {
				if (Model.bRoot[Item->Node]) {
					const FPjcAssetUsage* Usage = Result.Usage.Find(Package);
					return Small(
						TEXT("Root \u00B7 ") + FString {PjcInspectorSourceTitle(Model.Reasons[Item->Node])},
						TEXT("ProjectCleaner.Color.Yellow"),
						false,
						Usage ? UPjcSubsystem::GetUsageReasonText(*Usage) : FString {}
					);
				}
				const int32 Steps = Model.GetDepth(Item->Node, Kinds);
				if (Steps != INDEX_NONE) return Small(PjcInspectorSteps(Steps) + TEXT(" to a root"), TEXT("ProjectCleaner.Color.Muted"), false);
				return Small(PjcInspectorStatusText(Status, bScanned), PjcInspectorStatusColorName(Status, bScanned), false);
			}
			const TSharedRef<SHorizontalBox> Box = SNew(SHorizontalBox);
			const EPjcAssetStatus Mine = Result.GetStatus(Focus);
			if (Status != Mine || !bScanned) {
				Box->AddSlot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					.Padding(
						FMargin {0.0f, 0.0f, 6.0f, 0.0f}
					)[Small(PjcInspectorStatusText(Status, bScanned), PjcInspectorStatusColorName(Status, bScanned), false)];
			}
			if (RetainedSet.Contains(Item->Node) && Item->Depth == 0) {
				Box->AddSlot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					.Padding(
						FMargin {0.0f, 0.0f, 6.0f, 0.0f}
					)[Small(TEXT("only here"), TEXT("ProjectCleaner.Color.Ok"), false, TEXT("Only this asset keeps it used"))];
			}
			// content outside the scan has no size: no "0 B" next to Not scanned
			if (bScanned || Model.Sizes[Item->Node] > 0) {
				Box->AddSlot().AutoWidth().VAlign(
					VAlign_Center
				)[Small(PjcFormat::Size(Model.Sizes[Item->Node]), TEXT("ProjectCleaner.Color.Text"), true)];
			}
			return Box;
		}
		if (Item->Kind == FPjcInspectorItem::EKind::Group) {
			int64 Size = 0;
			for (const FPjcModelLink& Link : Item->Members) Size += Model.Sizes[Link.Other];
			return Small(PjcFormat::Size(Size), TEXT("ProjectCleaner.Color.Muted"), true);
		}
		return SNullWidget::NullWidget;
	}

	if (Column == PjcInspectorColGo && bAsset) {
		// clang-format off
		return SNew(SButton)
			.ButtonStyle(&FPjcStyles::Get().GetWidgetStyle<FButtonStyle>("ProjectCleaner.Button.Row"))
#if ENGINE_MAJOR_VERSION < 5
			.ForegroundColor(FSlateColor::UseForeground())
#endif
			.ContentPadding(FMargin {4.0f, 2.0f})
			.ToolTip(PjcWidgets::MakeToolTip(FText::FromString(TEXT("Inspect ") + PjcInspectorShortName(Package))))
			.OnClicked_Lambda([this, Package]() { SetFocus(Package, true); return FReply::Handled(); })
			[
				SNew(SBox).WidthOverride(12.0f).HeightOverride(12.0f)
				[
					SNew(SImage).Image(FPjcStyles::Get().GetBrush("ProjectCleaner.Icon.Forward")).ColorAndOpacity(FSlateColor::UseSubduedForeground())
				]
			];
		// clang-format on
	}
	return SNullWidget::NullWidget;
}

TSharedPtr<SWidget> SPjcTabInspector::OnTreeContextMenu() {
	const FItemPtr Item = GetSelectedItem();
	if (!Item.IsValid()) return nullptr;

	FMenuBuilder Menu {true, nullptr};
	const bool bOpen = TreeView->IsItemExpanded(Item);
	const auto AddToggle = [this, &Menu, &Item, bOpen]() {
		BuildChildren(Item);
		if (Item->Children.Num() == 0) return;

		const FItemPtr Row = Item;
		PjcWidgets::AddMenuEntry(
			Menu,
			bOpen ? EPjcMenuIcon::Collapse : EPjcMenuIcon::Expand,
			bOpen ? TEXT("Collapse") : TEXT("Expand"),
			TEXT("Left and Right arrow keys also open and close rows"),
			[this, Row, bOpen]() {
				TreeView->SetItemExpansion(Row, !bOpen);
			}
		);
		// the whole tree below the row, breadth first, up to a row count that stays readable
		PjcWidgets::AddMenuEntry(
			Menu, EPjcMenuIcon::Expand, TEXT("Expand all below"), TEXT("Opens every row below it, up to 500 rows"), [this, Row]() {
				constexpr int32 MaxRows = 500;
				int32 NumRows = 0;
				TArray<FItemPtr> Queue {Row};
				for (int32 Index = 0; Index < Queue.Num() && NumRows < MaxRows; ++Index) {
					const FItemPtr Current = Queue[Index];
					if (Current->bCircular) continue;

					BuildChildren(Current);
					if (Current->Children.Num() == 0) continue;

					TreeView->SetItemExpansion(Current, true);
					NumRows += Current->Children.Num();
					Queue.Append(Current->Children);
				}
				if (NumRows >= MaxRows) {
					UPjcSubsystem::ShowNotification(TEXT("Opened the first 500 rows. Open more rows one by one"), SNotificationItem::CS_None, 3.0f);
				}
			}
		);
	};

	if (Item->Kind == FPjcInspectorItem::EKind::Asset) {
		const FName Package = Model.Packages[Item->Node];
		const FAssetData Asset = Model.Assets[Item->Node];
		const FString Name = PjcInspectorShortName(Package);
		Menu.BeginSection(NAME_None);
		PjcWidgets::AddMenuEntry(Menu, EPjcMenuIcon::Inspect, TEXT("Inspect"), TEXT("Shows it here (Enter, double-click)"), [this, Package]() {
			SetFocus(Package, true);
		});
		PjcWidgets::AddMenuEntry(Menu, EPjcMenuIcon::None, TEXT("Open"), TEXT("Opens it in its editor"), Asset.IsValid(), [Asset]() {
			UPjcSubsystem::OpenAssetEditor(Asset);
		});
		PjcWidgets::AddMenuEntry(
			Menu, EPjcMenuIcon::Browse, TEXT("Browse to asset"), TEXT("Shows it in the Content Browser (Ctrl+B)"), Asset.IsValid(), [Asset]() {
				PjcInspectorBrowse({Asset});
			}
		);
		PjcWidgets::AddMenuEntry(
			Menu, EPjcMenuIcon::SizeMap, TEXT("Size map"), TEXT("Shows it and its dependencies, by size"), Asset.IsValid(), [Asset]() {
				UPjcSubsystem::OpenSizeMapViewer({Asset});
			}
		);
		Menu.EndSection();
		Menu.BeginSection(NAME_None);
		PjcWidgets::AddMenuEntry(Menu, EPjcMenuIcon::None, TEXT("Copy path"), TEXT("Ctrl+C"), [Package]() {
			PjcInspectorCopy(Package.ToString(), TEXT("the path"));
		});
		PjcWidgets::AddMenuEntry(Menu, EPjcMenuIcon::None, TEXT("Copy name"), FString {}, [Name]() {
			PjcInspectorCopy(Name, Name);
		});
		const TWeakPtr<FTabManager> Tabs = TabManager;
		PjcWidgets::AddMenuEntry(
			Menu,
			EPjcMenuIcon::None,
			TEXT("Select in Assets"),
			TEXT("Shows it selected in the Assets tab"),
			Model.bScanned[Item->Node],
			[Tabs, Package]() {
				PjcTabs::SelectAssets(Tabs, {Package});
			}
		);
		Menu.EndSection();
		Menu.BeginSection(NAME_None);
		const FName Holder = Model.Packages[Item->Holder];
		if (Item->Link.Via == EPjcUsageReason::None && !Locations.Contains(Holder) && FPjcLocationReader::CanRead(Holder)) {
			PjcWidgets::AddMenuEntry(
				Menu,
				EPjcMenuIcon::None,
				TEXT("Show where (loads ") + PjcInspectorShortName(Holder) + TEXT(")"),
				TEXT("Loads the asset that holds the reference and reads where it is set"),
				[this, Holder]() {
					ReadHolders({Holder}, true);
				}
			);
		}
		if (!bUses && Item->Depth == 0 && FocusNode != INDEX_NONE && Model.bUsed[FocusNode] && Model.GetDepth(Item->Node, Kinds) != INDEX_NONE) {
			const int32 User = Item->Node;
			PjcWidgets::AddMenuEntry(
				Menu,
				EPjcMenuIcon::None,
				TEXT("What if ") + Name + TEXT(" did not use it"),
				TEXT("Shows what keeps it then, or what becomes unused"),
				[this, User]() {
					WhatIfUser = User;
					RebuildHead();
				}
			);
		}
		AddToggle();
		Menu.EndSection();
		return Menu.MakeWidget();
	}

	if (Item->Kind == FPjcInspectorItem::EKind::Group) {
		TArray<FAssetData> Assets;
		TArray<FString> Paths;
		TArray<FName> Packages;
		for (const FPjcModelLink& Link : Item->Members) {
			Assets.Add(Model.Assets[Link.Other]);
			Paths.Add(Model.Packages[Link.Other].ToString());
			Packages.Add(Model.Packages[Link.Other]);
		}
		const FItemPtr Group = Item;
		const TWeakPtr<FTabManager> Tabs = TabManager;
		PjcWidgets::AddMenuEntry(
			Menu,
			EPjcMenuIcon::None,
			FString::Printf(TEXT("Select in Assets (%s)"), *PjcFormat::Count(Packages.Num())),
			TEXT("Shows them selected in the Assets tab"),
			[Tabs, Packages]() {
				PjcTabs::SelectAssets(Tabs, Packages);
			}
		);
		const FString CollectionName = TEXT("PJC ") + Group->Label;
		PjcWidgets::AddMenuEntry(
			Menu,
			EPjcMenuIcon::None,
			TEXT("Make collection"),
			TEXT("Makes a local collection of them in the Content Browser"),
			[Assets, CollectionName]() {
				FName Made;
				if (PjcShim::MakeCollection(CollectionName, Assets, Made)) {
					const FString Text
						= FString::Printf(TEXT("Collection %s made with %s"), *Made.ToString(), *PjcInspectorPlural(Assets.Num(), TEXT("asset")));
					UPjcSubsystem::ShowNotification(Text, SNotificationItem::CS_Success, 4.0f);
				}
				else {
					UPjcSubsystem::ShowNotification(TEXT("The collection could not be made"), SNotificationItem::CS_Fail, 4.0f);
				}
			}
		);
		PjcWidgets::AddMenuEntry(
			Menu,
			EPjcMenuIcon::Browse,
			FString::Printf(TEXT("Browse to these %s"), *PjcFormat::Count(Assets.Num())),
			TEXT("Selects them in the Content Browser"),
			[Assets]() {
				PjcInspectorBrowse(Assets);
			}
		);
		PjcWidgets::AddMenuEntry(Menu, EPjcMenuIcon::None, TEXT("Copy list"), TEXT("Copies their paths"), [Paths]() {
			PjcInspectorCopy(FString::Join(Paths, TEXT("\n")), PjcInspectorPlural(Paths.Num(), TEXT("path")));
		});
		PjcWidgets::AddMenuEntry(Menu, EPjcMenuIcon::None, TEXT("Find what keeps these used"), TEXT("Which assets keep them used"), [this, Group]() {
			ShowKeepers(Group);
		});
		AddToggle();
		return Menu.MakeWidget();
	}
	if (Item->Kind == FPjcInspectorItem::EKind::More) {
		const FItemPtr More = Item;
		PjcWidgets::AddMenuEntry(Menu, EPjcMenuIcon::Expand, TEXT("Show more"), FString {}, [this, More]() {
			ShowMore(More);
		});
		return Menu.MakeWidget();
	}
	AddToggle();
	return Menu.MakeWidget();
}

void SPjcTabInspector::ShowKeepers(const FItemPtr& Group) {
	// the asset that keeps each one used on every route, counted
	TMap<int32, int32> Counts;
	for (const FPjcModelLink& Link : Group->Members) {
		const int32 Node = Link.Other;
		const int32 Keeper = Model.bRoot[Node] ? -10 : Model.GetDepth(Node, Kinds) == INDEX_NONE ? INDEX_NONE : Model.GetKeeper(Node, Kinds);
		++Counts.FindOrAdd(Keeper);
	}
	Counts.ValueSort([](const int32 A, const int32 B) {
		return A > B;
	});
	Keepers.Reset();
	for (const auto& Pair : Counts) {
		if (Keepers.Num() >= 16) break;
		Keepers.Add(Pair.Key);
		Keepers.Add(Pair.Value);
	}
	KeepersLabel = FString::Printf(TEXT("%s %s:"), *PjcFormat::Count(Group->Members.Num()), *Group->Label);
	RebuildHead();
}

void SPjcTabInspector::OpenTreeMenu() {
	const FItemPtr Item = GetSelectedItem();
	const TSharedPtr<SWidget> Menu = Item.IsValid() ? OnTreeContextMenu() : nullptr;
	if (!Menu.IsValid()) return;

	// under the row, a little in from its left
	FVector2D Where = FSlateApplication::Get().GetCursorPos();
	const TSharedPtr<ITableRow> Row = TreeView->WidgetFromItem(Item);
	if (Row.IsValid()) {
		const FGeometry Geometry = Row->AsWidget()->GetTickSpaceGeometry();
		Where = Geometry.LocalToAbsolute(FVector2D {40.0f, Geometry.GetLocalSize().Y});
	}
	FSlateApplication::Get().PushMenu(
		AsShared(), FWidgetPath {}, Menu.ToSharedRef(), Where, FPopupTransitionEffect {FPopupTransitionEffect::ContextMenu}
	);
}

void SPjcTabInspector::OnTreeDoubleClick(FItemPtr Item) {
	if (!Item.IsValid()) return;

	if (Item->Kind == FPjcInspectorItem::EKind::Asset) {
		SetFocus(Model.Packages[Item->Node], true);
		return;
	}
	if (Item->Kind == FPjcInspectorItem::EKind::More) {
		ShowMore(Item);
		return;
	}
	TreeView->SetItemExpansion(Item, !TreeView->IsItemExpanded(Item));
}

// where references are set

void SPjcTabInspector::ShowWhere(const bool bAsk) {
	UpdateNeedRead();
	ReadHolders(NeedRead, bAsk);
}

void SPjcTabInspector::ReadHolders(const TArray<FName>& Holders, const bool bAsk) {
	if (Holders.Num() == 0) return;

	// a big load is asked about first: the editor stops while it loads. Each asset counts with what it loads that is not
	// in memory yet
	TArray<int64> Sizes;
	int64 Size = 0;
	for (const FName Holder : Holders) {
		Sizes.Add(FPjcLocationReader::GetLoadSize(Holder));
		Size += Sizes.Last();
	}
	if (bAsk && Size > PjcInspectorAskAbove) {
		TArray<FPjcDialogPart> Parts;
		FPjcDialogPart& What = Parts.AddDefaulted_GetRef();
		What.Note = TEXT("To show where references are set, the editor loads these assets and all their dependencies. ")
			TEXT("The editor may stop responding for a while.");
		What.NoteColor = TEXT("ProjectCleaner.Color.Yellow");
		FPjcDialogPart& List = Parts.AddDefaulted_GetRef();
		List.Table = FPjcTable::MakePackages(Holders, Sizes, {}, false);
		List.Table.bHeader = false;
		List.Table.bTotalOnTop = true;
		List.Table.TotalValue = PjcFormat::Size(Size) + TEXT(" on disk");
		if (!SPjcDialog::Show(TEXT("Show where"), Parts, TEXT("Load"), TEXT("ProjectCleaner.Color.Accent"), 500.0f)) return;
	}

	int32 Failed = 0;
	{
		FScopedSlowTask Loading {static_cast<float>(Holders.Num()), FText::FromString(TEXT("Reading where references are set..."))};
		Loading.MakeDialogDelayed(0.3f);
		for (const FName Holder : Holders) {
			Loading.EnterProgressFrame(1.0f, FText::FromString(PjcInspectorShortName(Holder)));
			FPjcLocations Read;
			if (!FPjcLocationReader::Read(Holder, Read)) {
				++Failed;
				continue;
			}
			if (Read.bLoadedHere) LoadedHere.AddUnique(Holder);
			Locations.Add(Holder, MoveTemp(Read));
		}
	}
	ApplyFinderFilter();
	if (Failed > 0) {
		UPjcSubsystem::ShowNotification(
			FString::Printf(TEXT("%s could not be loaded"), *PjcInspectorPlural(Failed, TEXT("asset"))), SNotificationItem::CS_Fail, 4.0f
		);
	}
	RebuildTree();
}

void SPjcTabInspector::UnloadRead() {
	UnloadPackages(TArray<FName> {LoadedHere});
}

void SPjcTabInspector::UnloadPackages(const TArray<FName>& Packages) {
	const int32 Num = Packages.Num();
	const int32 Gone = FPjcLocationReader::Unload(Packages);
	LoadedHere.RemoveAll([&Packages](const FName Package) {
		return Packages.Contains(Package);
	});
	for (const FName Package : Packages) UnloadPicked.Remove(Package);
	ApplyFinderFilter();
	if (Num > 0) {
		const FString Text = Gone == Num
			? FString::Printf(TEXT("Unloaded %s \u00B7 found locations stay until next scan"), *PjcInspectorPlural(Num, TEXT("asset")))
			: FString::Printf(TEXT("Unloaded %d of %d assets. The editor still uses the others"), Gone, Num);
		UPjcSubsystem::ShowNotification(Text, SNotificationItem::CS_None, 4.0f);
	}
}

// keys

FReply SPjcTabInspector::OnKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent) {
	const FKey Key = InKeyEvent.GetKey();
	if (InKeyEvent.IsAltDown() && Key == EKeys::Left) {
		Back();
		return FReply::Handled();
	}
	if (InKeyEvent.IsAltDown() && Key == EKeys::Right) {
		Forward();
		return FReply::Handled();
	}
	// the text boxes take their own keys: what comes here is not typing
	if (Key == EKeys::BackSpace) {
		Back();
		return FReply::Handled();
	}
	if (Key == EKeys::Slash && TreeSearchBox.IsValid() && FocusNode != INDEX_NONE) {
		FSlateApplication::Get().SetKeyboardFocus(TreeSearchBox, EFocusCause::Navigation);
		return FReply::Handled();
	}

	const bool bTree = TreeView.IsValid() && TreeView->HasKeyboardFocus();
	const FItemPtr Item = bTree ? GetSelectedItem() : nullptr;
	if (!Item.IsValid()) return FReply::Unhandled();

	const bool bAsset = Item->Kind == FPjcInspectorItem::EKind::Asset;
	if (Key == EKeys::F10 && InKeyEvent.IsShiftDown()) {
		OpenTreeMenu();
		return FReply::Handled();
	}
	if (Key == EKeys::Enter) {
		OnTreeDoubleClick(Item);
		return FReply::Handled();
	}
	if (InKeyEvent.IsControlDown() && Key == EKeys::C && bAsset) {
		PjcInspectorCopy(Model.Packages[Item->Node].ToString(), TEXT("the path"));
		return FReply::Handled();
	}
	if (InKeyEvent.IsControlDown() && Key == EKeys::B && bAsset) {
		PjcInspectorBrowse({Model.Assets[Item->Node]});
		return FReply::Handled();
	}
	return FReply::Unhandled();
}

// actions

void SPjcTabInspector::DeleteFocus() {
	if (!Focus.IsNone()) {
		PjcActions::DeleteWithGroup({Focus});
	}
}

TSharedRef<SWidget> SPjcTabInspector::MakeExcludeMenu() {
	FMenuBuilder Menu {true, nullptr};
	const FAssetData Asset = (FocusNode != INDEX_NONE ? Model.Assets[FocusNode] : FAssetData {});
	if (!Asset.IsValid()) return Menu.MakeWidget();

	const FString ObjectPath = PjcShim::GetObjectPathString(Asset);
	const FString Folder = Asset.PackagePath.ToString();
	const UClass* AssetClass = Asset.GetClass();
	const FString ClassPath = AssetClass ? AssetClass->GetPathName() : FString {};
	const FString ClassLabel = PjcWidgets::GetAssetType(Asset).Label;

	PjcWidgets::AddMenuEntry(
		Menu,
		EPjcMenuIcon::Exclude,
		TEXT("Exclude asset ") + Asset.AssetName.ToString(),
		TEXT("Counts as used and is never deleted"),
		[ObjectPath, Asset]() {
			PjcActions::Exclude({}, {}, {ObjectPath}, TEXT("Excluded ") + Asset.AssetName.ToString());
		}
	);
	const TCHAR* FolderTip = TEXT("Counts all assets in the folder and its subfolders as used");
	PjcWidgets::AddMenuEntry(Menu, EPjcMenuIcon::Exclude, TEXT("Exclude folder ") + Folder, FolderTip, [Folder]() {
		PjcActions::Exclude({Folder}, {}, {}, TEXT("Excluded folder ") + Folder);
	});
	if (!ClassPath.IsEmpty()) {
		const TCHAR* ClassTip = TEXT("Counts all assets of the class as used");
		PjcWidgets::AddMenuEntry(Menu, EPjcMenuIcon::Exclude, TEXT("Exclude class ") + ClassLabel, ClassTip, [ClassPath, ClassLabel]() {
			PjcActions::Exclude({}, {ClassPath}, {}, TEXT("Excluded ") + ClassLabel);
		});
	}
	return Menu.MakeWidget();
}
