// Copyright Ashot Barkhudaryan. All Rights Reserved.

#include "Slate/SPjcTabInspector.h"
#include "Slate/PjcActions.h"
#include "Slate/PjcProblems.h"
#include "Slate/PjcTabs.h"
#include "Slate/PjcWidgets.h"
#include "Slate/SPjcInspectorList.h"
#include "Slate/SPjcInspectorWhy.h"
#include "Slate/SPjcToolFrame.h"
#include "Slate/SPjcWindow.h"
#include "PjcFormat.h"
#include "PjcShim.h"
#include "PjcStyles.h"
#include "PjcSubsystem.h"
#include "PjcUnused.h"
// Engine Headers
#include "Framework/Application/SlateApplication.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Misc/ScopedSlowTask.h"
#include "Styling/CoreStyle.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SSplitter.h"
#include "Widgets/Notifications/SNotificationList.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

namespace
{
	// a bigger load is asked about first: the editor stops while it loads
	constexpr int32 PjcInspectorAskAbove = 100;
	constexpr int64 PjcInspectorAskAboveSize = 1024ll * 1024 * 1024;

	bool PjcInspectorExists(const FName Package) {
		TArray<FAssetData> Assets;
		UPjcSubsystem::GetModuleAssetRegistry().Get().GetAssetsByPackageName(Package, Assets);
		return Assets.Num() > 0;
	}

	TSharedRef<SWidget> PjcInspectorArrow(const FSlateBrush* Icon, const FString& ToolTip, TFunction<bool()> CanGo, TFunction<void()> OnGo) {
		// clang-format off
		return SNew(SButton)
			.ButtonStyle(&PjcShim::GetStyle().GetWidgetStyle<FButtonStyle>(TEXT("NoBorder")))
			.ContentPadding(FMargin {4.0f})
			.Cursor_Lambda([CanGo]() -> TOptional<EMouseCursor::Type> { return CanGo() ? EMouseCursor::Hand : EMouseCursor::Default; })
			.IsEnabled_Lambda([CanGo]() { return CanGo(); })
			.ToolTip(PjcWidgets::MakeToolTip(FText::FromString(ToolTip)))
			.OnClicked_Lambda([OnGo]() {
				OnGo();
				return FReply::Handled();
			})
			[
				SNew(SBox).WidthOverride(16.0f).HeightOverride(16.0f)
				[
					SNew(SImage).Image(Icon)
				]
			];
		// clang-format on
	}
}	// namespace

void SPjcTabInspector::Construct(const FArguments& InArgs) {
	TabManager = InArgs._TabManager;
	ScanFinishedHandle = UPjcSubsystem::OnScanFinished().AddSP(this, &SPjcTabInspector::OnScanFinished);

	Context = MakeShared<FPjcInspectorContext>();
	Context->Pool = PjcWidgets::MakeThumbnailPool();
	Context->Inspect = [this](const FName Package) {
		SetFocus(Package, true);
	};
	Context->Read = [this](const TArray<FName>& Holders) {
		Read(Holders, true);
	};
	Context->SelectInAssets = [this](const TArray<FName>& Packages) {
		PjcTabs::SelectAssets(TabManager, Packages);
	};
	Context->MakeMenu = [this](const int32 Node, const TFunction<void(FMenuBuilder&)>& AddWhere) {
		return MakeMenu(Node, AddWhere);
	};

	// clang-format off
	ChildSlot
	[
		SNew(SPjcToolFrame).PageName(TEXT("Inspector")).PanelOpen(false)
		[
			SNew(SSplitter).PhysicalSplitterHandleSize(3.0f)
			+ SSplitter::Slot().Value(0.32f)
			[
				SAssignNew(Finder, SPjcInspectorFinder)
				.Context(Context)
				.OnUnloadAll(FSimpleDelegate::CreateSP(this, &SPjcTabInspector::UnloadAll))
			]
			+ SSplitter::Slot().Value(0.68f)
			[
				SNew(SBorder).BorderImage(PjcShim::GetBrush(TEXT("ToolPanel.GroupBorder"))).Padding(0.0f)
				[
					SAssignNew(MainBox, SBox)
				]
			]
		]
	];
	// clang-format on

	OnScanFinished();
}

SPjcTabInspector::~SPjcTabInspector() {
	UPjcSubsystem::OnScanFinished().Remove(ScanFinishedHandle);
}

// the asset it shows

void SPjcTabInspector::Inspect(const FName Package) {
	if (Package.IsNone()) return;

	if (!UPjcSubsystem::GetScanResult().IsValid()) {
		Pending = Package;
		return;
	}
	SetFocus(Package, true);
}

void SPjcTabInspector::OnScanFinished() {
	Context->Folds.Reset();
	Context->Opened.Reset();
	Finder->Rebuild();

	const FPjcScanResult& Result = UPjcSubsystem::GetScanResult();
	if (!Pending.IsNone() && Result.IsValid()) {
		const FName Package = Pending;
		Pending = NAME_None;
		SetFocus(Package, true);
		return;
	}
	// the asset may be gone (deleted, renamed)
	FName& Focus = Context->Focus;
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
	if (Context->Model.IsBuiltFor(Result)) return true;

	// what was read belongs to the scan it was read in; what was loaded for it stays to be unloaded
	Cache.Reset();
	Context->Locations.ResetRead();
	Context->Model.Build(Result, &Cache);
	// the model holds every reference now: the registry answers are not needed again
	Cache.Reset();
	return true;
}

void SPjcTabInspector::SetFocus(const FName Package, const bool bRecord) {
	if (Package.IsNone()) return;

	if (bRecord && !Context->Focus.IsNone() && Package != Context->Focus) {
		HistoryBack.Add(Context->Focus);
		HistoryForward.Reset();
	}
	if (Package != Context->Focus) View = EPjcInspectorView::None;
	Context->Focus = Package;
	RebuildAll();
	Finder->Reveal();
}

void SPjcTabInspector::Back() {
	if (HistoryBack.Num() == 0) return;

	HistoryForward.Add(Context->Focus);
	SetFocus(PjcShim::PopArray(HistoryBack), false);
}

void SPjcTabInspector::Forward() {
	if (HistoryForward.Num() == 0) return;

	HistoryBack.Add(Context->Focus);
	SetFocus(PjcShim::PopArray(HistoryForward), false);
}

TArray<SPjcTabInspector::FView> SPjcTabInspector::GetViews() const {
	TArray<FView> Out;
	const int32 Node = Context->Node;
	if (Node == INDEX_NONE) return Out;

	const auto Add = [&Out](const EPjcInspectorView Each, const TCHAR* Label, const TCHAR* ToolTip, const int32 Num) {
		if (Num == 0) return;

		FView& Next = Out.AddDefaulted_GetRef();
		Next.View = Each;
		Next.Label = Label;
		Next.ToolTip = ToolTip;
		Next.Num = Num;
	};
	const TCHAR* WhyTip = TEXT("Maps, experiences, game features and other sources that bring it into the game, each with the path to it");
	Add(EPjcInspectorView::WhyUsed, TEXT("Why used"), WhyTip, SPjcInspectorWhy::Count(Sources));
	Add(EPjcInspectorView::UsedBy, TEXT("Used by"), TEXT("Assets that use it directly"), Context->Model.UsedBy[Node].Num());
	Add(EPjcInspectorView::Needs, TEXT("Needs"), TEXT("Assets that it uses directly"), Context->Model.Uses[Node].Num());
	return Out;
}

void SPjcTabInspector::ShowView(const EPjcInspectorView InView) {
	const bool bHas = GetViews().ContainsByPredicate([InView](const FView& Each) {
		return Each.View == InView;
	});
	if (!bHas || View == InView) return;

	View = InView;
	RebuildAll();
}

void SPjcTabInspector::RebuildAll() {
	// the list that has the keyboard goes away: keys go on to work here
	if (MainBox->HasFocusedDescendants()) FSlateApplication::Get().SetKeyboardFocus(AsShared(), EFocusCause::SetDirectly);

	const FName Focus = Context->Focus;
	const bool bModel = !Focus.IsNone() && EnsureModel();
	Context->Node = bModel ? Context->Model.Find(Focus) : INDEX_NONE;
	Context->Picked = INDEX_NONE;
	Sources.Reset();
	const int32 Node = Context->Node;
	if (Node != INDEX_NONE && Context->Model.bGame[Node] && !PjcInspectorUi::IsMap(Context->Model.Assets[Node])) {
		Sources = Context->Model.GetSources(Node);
	}

	// the view stays when the asset still has it
	const TArray<FView> Views = GetViews();
	const bool bHas = Views.ContainsByPredicate([this](const FView& Each) {
		return Each.View == View;
	});
	if (!bHas) View = Views.Num() > 0 ? Views[0].View : EPjcInspectorView::None;

	Why.Reset();
	List.Reset();
	if (Focus.IsNone()) {
		// clang-format off
		MainBox->SetContent(
			SNew(SBox).HAlign(HAlign_Center).VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Text(FText::FromString(TEXT("Select an asset on the left to see why it is used, what uses it and what it uses")))
				.ColorAndOpacity(FSlateColor::UseSubduedForeground())
			]
		);
		// clang-format on
		return;
	}
	const TSharedRef<SWidget> Content = MakeContent();
	// clang-format off
	MainBox->SetContent(
		SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight()
		[
			MakeHead()
		]
		+ SVerticalBox::Slot().AutoHeight()
		[
			MakeTabs()
		]
		+ SVerticalBox::Slot().FillHeight(1.0f)
		[
			Content
		]
	);
	// clang-format on
}

// draw

FString SPjcTabInspector::GetReason() const {
	const int32 Node = Context->Node;
	if (Node == INDEX_NONE) return FString {};

	const FPjcInspectorModel& Model = Context->Model;
	const int32 Num = Model.UsedBy[Node].Num();
	const EPjcAssetStatus Status = PjcInspectorUi::GetStatus(Context->Focus);
	const bool bScanned = Model.bScanned[Node];
	if (bScanned && Status == EPjcAssetStatus::Unused) {
		return Num > 0 ? TEXT("only in ") + PjcFormat::Plural(Num, TEXT("unused asset")) : FString {};
	}
	if (bScanned && Status == EPjcAssetStatus::Review) {
		if (Num == 0) return TEXT("check it before you delete it");

		return FString::Printf(TEXT("in %s. Check it before you delete it"), *PjcFormat::Plural(Num, TEXT("asset")));
	}
	if (Num > 0) return TEXT("in ") + PjcFormat::Plural(Num, TEXT("asset"));
	if (!bScanned) return FString {};
	if (PjcInspectorUi::IsMap(Model.Assets[Node])) return TEXT("as a map");
	if (!Model.PrimaryTypes[Node].IsNone()) return TEXT("as a primary asset");
	if (Status == EPjcAssetStatus::EditorOnly) return TEXT("by the editor");
	switch (Model.Reasons[Node]) {
		case EPjcUsageReason::GameplayCue :		 return TEXT("as a gameplay cue");
		case EPjcUsageReason::Excluded :		 return TEXT("by an exclusion");
		case EPjcUsageReason::EngineReferenced : return TEXT("by the engine or a plugin");
		default :								 return TEXT("in project settings or code");
	}
}

FString SPjcTabInspector::GetDeleteLabel(const FName Package) const {
	TArray<FName> Group;
	FPjcUnusedTree::GetDeleteGroup(UPjcSubsystem::GetScanResult(), {Package}, Group);
	// the group is what goes with it, without the asset itself
	const int32 Num = Group.Num() + 1;
	return Num > 1 ? FString::Printf(TEXT("Delete %s assets\u2026"), *PjcFormat::Count(Num)) : FString {TEXT("Delete\u2026")};
}

void SPjcTabInspector::Exclude(const int32 Node) const {
	const FAssetData& Asset = Context->Model.Assets[Node];
	PjcActions::Exclude({}, {}, {PjcShim::GetObjectPathString(Asset)}, TEXT("Excluded ") + Asset.AssetName.ToString());
}

TSharedRef<SWidget> SPjcTabInspector::MakeActions() {
	const int32 Node = Context->Node;
	const TSharedRef<SHorizontalBox> Row = SNew(SHorizontalBox);
	if (Node == INDEX_NONE) return Row;

	const FName Focus = Context->Focus;
	const FAssetData Asset = Context->Model.Assets[Node];
	const FPjcScanResult& Result = UPjcSubsystem::GetScanResult();
	const EPjcAssetStatus Status = PjcInspectorUi::GetStatus(Focus);
	const auto Add = [&Row](const TSharedRef<SWidget>& Button) {
		Row->AddSlot().AutoWidth().VAlign(VAlign_Center).Padding(FMargin {6.0f, 0.0f, 0.0f, 0.0f})[Button];
	};
	using PjcInspectorUi::EButton;
	if (Context->Model.bScanned[Node]) {
		if (Status == EPjcAssetStatus::Unused) {
			const TCHAR* Tip = TEXT("Deletes it with the unused assets that use it. A window shows them first");
			Add(PjcInspectorUi::MakeButton(GetDeleteLabel(Focus), Tip, EButton::Danger, [Focus]() {
				PjcActions::DeleteWithGroup({Focus});
			}));
		}
		// marked in the project settings: the mark can come off
		if (Status == EPjcAssetStatus::Review) {
			const TCHAR* Tip = TEXT("Marks it as unused. Clean project deletes it and the assets that only it keeps used. ")
				TEXT("Saved to Config/DefaultEditor.ini, shared with the team");
			Add(PjcInspectorUi::MakeButton(TEXT("Mark unused"), Tip, EButton::Plain, [Focus]() {
				PjcActions::MarkUnused({Focus});
			}));
		}
		else if (Result.MarkedUnusedRoots.Contains(Focus)) {
			const TCHAR* Tip = TEXT("Removes the mark. The asset goes back to Review");
			Add(PjcInspectorUi::MakeButton(TEXT("Remove mark"), Tip, EButton::Plain, [Focus]() {
				PjcActions::RemoveMarks({Focus});
			}));
		}
		Add(PjcInspectorUi::MakeButton(TEXT("Exclude"), TEXT("Counts it as used. Clean project keeps it"), EButton::Plain, [this, Node]() {
			Exclude(Node);
		}));
	}
	Add(PjcInspectorUi::MakeButton(TEXT("Open"), TEXT("Opens it in its editor"), EButton::Plain, [Asset]() {
		UPjcSubsystem::OpenAssetEditor(Asset);
	}));
	Add(PjcInspectorUi::MakeButton(TEXT("Browse"), TEXT("Shows it in the Content Browser (Ctrl+B)"), EButton::Plain, [Asset]() {
		PjcInspectorUi::Browse({Asset});
	}));
	return Row;
}

TSharedRef<SWidget> SPjcTabInspector::MakeHead() {
	const FName Focus = Context->Focus;
	const int32 Node = Context->Node;
	const bool bScanned = Node != INDEX_NONE && Context->Model.bScanned[Node];
	const FAssetData Asset = Node != INDEX_NONE ? Context->Model.Assets[Node] : FAssetData {};
	const EPjcAssetStatus Status = PjcInspectorUi::GetStatus(Focus);
	const FString Reason = GetReason();
	const FPjcAssetUsage* Usage = UPjcSubsystem::GetScanResult().Usage.Find(Focus);
	const FString ReasonTip = Usage ? UPjcSubsystem::GetUsageReasonText(*Usage) : FString {};

	FString Path = Focus.ToString();
	int32 Slash = INDEX_NONE;
	if (Path.FindLastChar(TEXT('/'), Slash)) Path.LeftInline(Slash);
	if (Asset.IsValid()) {
		const int64 Size = bScanned ? UPjcSubsystem::GetScanResult().GetSize(Focus) : UPjcSubsystem::GetAssetSize(Asset);
		Path = PjcWidgets::GetAssetType(Asset).Label + TEXT(" \u00B7 ") + PjcFormat::Size(Size) + TEXT(" \u00B7 ") + Path;
	}

	// clang-format off
	return SNew(SBox).Padding(FMargin {10.0f, 10.0f, 12.0f, 8.0f})
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
			[
				PjcInspectorArrow(PjcShim::GetIconBack(), TEXT("Back (Alt+Left)"), [this]() { return HistoryBack.Num() > 0; }, [this]() { Back(); })
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(FMargin {0.0f, 0.0f, 10.0f, 0.0f})
			[
				PjcInspectorArrow(PjcShim::GetIconForward(), TEXT("Forward (Alt+Right)"), [this]() { return HistoryForward.Num() > 0; }, [this]() { Forward(); })
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(FMargin {0.0f, 0.0f, 14.0f, 0.0f})
			[
				SNew(SBox).WidthOverride(72.0f).HeightOverride(72.0f)
				[
					Asset.IsValid() ? PjcWidgets::MakeThumbnail(Asset, Context->Pool) : SNullWidget::NullWidget
				]
			]
			+ SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center)
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight()
				[
					SNew(STextBlock)
					.Text(FText::FromString(PjcInspectorUi::GetName(Focus)))
					.Font(FPjcStyles::GetFont("Bold", 14))
					.ColorAndOpacity(PjcWidgets::GetColor("ProjectCleaner.Color.Strong"))
					.Clipping(EWidgetClipping::ClipToBounds)
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(FMargin {0.0f, 2.0f})
				[
					SNew(SHorizontalBox).ToolTip(PjcWidgets::MakeToolTip(FText::FromString(ReasonTip)))
					+ SHorizontalBox::Slot().AutoWidth()
					[
						SNew(STextBlock)
						.Text(FText::FromString(PjcInspectorUi::GetStatusText(Status, bScanned)))
						.Font(FPjcStyles::GetFont("Bold", 10))
						.ColorAndOpacity(PjcInspectorUi::GetStatusColor(Status, bScanned))
					]
					+ SHorizontalBox::Slot().AutoWidth()
					[
						SNew(STextBlock)
						.Text(FText::FromString(Reason.IsEmpty() ? FString {} : TEXT(" \u00B7 ") + Reason))
						.Font(FPjcStyles::GetFont("Regular", 10))
					]
				]
				+ SVerticalBox::Slot().AutoHeight()
				[
					SNew(STextBlock)
					.Text(FText::FromString(Path))
					.ToolTip(PjcWidgets::MakeToolTip(FText::FromName(Focus)))
					.ColorAndOpacity(FSlateColor::UseSubduedForeground())
					.Clipping(EWidgetClipping::ClipToBounds)
				]
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(FMargin {8.0f, 0.0f, 0.0f, 0.0f})
			[
				MakeActions()
			]
		];
	// clang-format on
}

TSharedRef<SWidget> SPjcTabInspector::MakeTabs() {
	const FSlateBrush* White = FCoreStyle::Get().GetBrush("WhiteBrush");
	const TSharedRef<SHorizontalBox> Row = SNew(SHorizontalBox);
	for (const FView& Each : GetViews()) {
		const EPjcInspectorView Target = Each.View;
		const bool bOn = Target == View;
		const FLinearColor TextColor = PjcWidgets::GetColor(bOn ? "ProjectCleaner.Color.Strong" : "ProjectCleaner.Color.Muted");
		// clang-format off
		Row->AddSlot().AutoWidth().Padding(FMargin {0.0f, 0.0f, 20.0f, 0.0f})
		[
			SNew(SButton)
			.ButtonStyle(&PjcShim::GetStyle().GetWidgetStyle<FButtonStyle>(TEXT("NoBorder")))
			.ContentPadding(FMargin {0.0f})
			.Cursor(EMouseCursor::Hand)
			.ToolTip(PjcWidgets::MakeToolTip(FText::FromString(Each.ToolTip)))
			.OnClicked_Lambda([this, Target]() {
				ShowView(Target);
				return FReply::Handled();
			})
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight().Padding(FMargin {0.0f, 4.0f, 0.0f, 6.0f})
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(FMargin {0.0f, 0.0f, 8.0f, 0.0f})
					[
						SNew(STextBlock).Text(FText::FromString(Each.Label)).Font(FPjcStyles::GetFont("Regular", 10)).ColorAndOpacity(TextColor)
					]
					+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
					[
						SNew(SBorder)
						.BorderImage(FPjcStyles::Get().GetBrush("ProjectCleaner.Pill"))
						.BorderBackgroundColor(PjcWidgets::GetColor(bOn ? "ProjectCleaner.Color.Marked" : "ProjectCleaner.Color.Hover"))
						.Padding(FMargin {8.0f, 1.0f})
						[
							SNew(STextBlock)
							.Text(FText::FromString(PjcFormat::Count(Each.Num)))
							.Font(PjcWidgets::GetFontMono(8))
							.ColorAndOpacity(PjcWidgets::GetColor(bOn ? "ProjectCleaner.Color.Link" : "ProjectCleaner.Color.Muted"))
						]
					]
				]
				+ SVerticalBox::Slot().AutoHeight()
				[
					SNew(SBox).HeightOverride(2.0f)
					[
						SNew(SImage).Image(White).ColorAndOpacity(bOn ? PjcWidgets::GetColor("ProjectCleaner.Color.Accent") : FLinearColor::Transparent)
					]
				]
			]
		];
		// clang-format on
	}
	// clang-format off
	return SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight().Padding(FMargin {14.0f, 0.0f})
		[
			Row
		]
		+ SVerticalBox::Slot().AutoHeight()
		[
			SNew(SBox).HeightOverride(1.0f)
			[
				SNew(SImage).Image(White).ColorAndOpacity(PjcWidgets::GetColor("ProjectCleaner.Color.Line"))
			]
		];
	// clang-format on
}

TSharedRef<SWidget> SPjcTabInspector::MakeContent() {
	switch (View) {
		case EPjcInspectorView::WhyUsed : return SAssignNew(Why, SPjcInspectorWhy).Context(Context).Sources(Sources);
		case EPjcInspectorView::UsedBy :
		case EPjcInspectorView::Needs :	  return SAssignNew(List, SPjcInspectorList).Context(Context).Needs(View == EPjcInspectorView::Needs);
		default :						  break;
	}
	const TCHAR* Text
		= Context->Node == INDEX_NONE ? TEXT("The asset is not in the last scan.") : TEXT("No asset uses it, and it uses no other asset.");
	// clang-format off
	return SNew(SBox).HAlign(HAlign_Center).Padding(FMargin {0.0f, 24.0f})
		[
			SNew(STextBlock).Text(FText::FromString(Text)).ColorAndOpacity(FSlateColor::UseSubduedForeground())
		];
	// clang-format on
}

TSharedRef<SWidget> SPjcTabInspector::MakeMenu(const int32 Node, const TFunction<void(FMenuBuilder& Menu)>& AddWhere) {
	FMenuBuilder Menu = PjcInspectorUi::MakeMenuBuilder();
	if (!Context->Model.Packages.IsValidIndex(Node)) return Menu.MakeWidget();

	const FName Package = Context->Model.Packages[Node];
	const FAssetData Asset = Context->Model.Assets[Node];
	const FString Name = PjcInspectorUi::GetName(Package);
	const bool bAsset = Asset.IsValid();
	const bool bScanned = Context->Model.bScanned[Node];

	if (Package != Context->Focus) {
		PjcInspectorUi::AddMenuEntry(Menu, TEXT("Inspect"), TEXT("Enter"), TEXT("Shows it here"), [this, Package]() {
			SetFocus(Package, true);
		});
	}
	const auto Open = [Asset]() {
		UPjcSubsystem::OpenAssetEditor(Asset);
	};
	const auto Browse = [Asset]() {
		PjcInspectorUi::Browse({Asset});
	};
	PjcInspectorUi::AddMenuEntry(Menu, TEXT("Open"), FString {}, TEXT("Opens it in its editor"), Open, bAsset);
	PjcInspectorUi::AddMenuEntry(Menu, TEXT("Browse to asset"), TEXT("Ctrl+B"), TEXT("Shows it in the Content Browser"), Browse, bAsset);
	if (AddWhere) AddWhere(Menu);

	Menu.AddMenuSeparator();
	const auto References = [Asset]() {
		UPjcSubsystem::OpenReferenceViewer({Asset});
	};
	const auto SizeMap = [Asset]() {
		UPjcSubsystem::OpenSizeMapViewer({Asset});
	};
	PjcInspectorUi::AddMenuEntry(
		Menu, TEXT("Reference Viewer"), TEXT("Alt+Shift+R"), TEXT("Opens the Reference Viewer of the engine"), References, bAsset
	);
	PjcInspectorUi::AddMenuEntry(Menu, TEXT("Size map"), TEXT("Alt+Shift+M"), TEXT("Shows it and what it needs, by size"), SizeMap, bAsset);

	Menu.AddMenuSeparator();
	PjcInspectorUi::AddMenuEntry(Menu, TEXT("Copy path"), TEXT("Ctrl+C"), FString {}, [Package]() {
		PjcInspectorUi::Copy(Package.ToString(), TEXT("the path"));
	});
	PjcInspectorUi::AddMenuEntry(Menu, TEXT("Copy name"), FString {}, FString {}, [Name]() {
		PjcInspectorUi::Copy(Name, Name);
	});

	if (bScanned) {
		Menu.AddMenuSeparator();
		PjcInspectorUi::AddMenuEntry(Menu, TEXT("Select in Assets"), FString {}, TEXT("Shows it selected in the Assets tab"), [this, Package]() {
			Context->SelectInAssets({Package});
		});
		PjcInspectorUi::AddMenuEntry(Menu, TEXT("Exclude"), FString {}, TEXT("Counts it as used. Clean project keeps it"), [this, Node]() {
			Exclude(Node);
		});
		if (PjcInspectorUi::GetStatus(Package) == EPjcAssetStatus::Unused) {
			const TCHAR* Tip = TEXT("Deletes it with the unused assets that use it. A window shows them first");
			const auto Delete = [Package]() {
				PjcActions::DeleteWithGroup({Package});
			};
			PjcInspectorUi::AddMenuEntry(Menu, GetDeleteLabel(Package), TEXT("Delete"), Tip, Delete, true, "Red");
		}
	}
	return Menu.MakeWidget();
}

// where references are set

void SPjcTabInspector::ShowWhere(const bool bAsk) {
	if (Why.IsValid())
		Read(Why->GetUnread(), bAsk);
	else if (List.IsValid())
		Read(List->GetUnread(), bAsk);
}

void SPjcTabInspector::Read(const TArray<FName>& Holders, const bool bAsk) {
	if (Holders.Num() == 0) return;

	const int32 Num = Holders.Num();
	if (bAsk && (Num > PjcInspectorAskAbove || FPjcLocationReader::GetLoadSize(Holders) > PjcInspectorAskAboveSize)) {
		FPjcWindowView Ask;
		Ask.Title = TEXT("Inspector");
		Ask.Icon = TEXT("Scan");
		Ask.Heading = FString::Printf(TEXT("Load %s?"), *PjcFormat::Plural(Num, TEXT("asset")));
		Ask.Text = Num == 1 ? TEXT("The editor loads it with everything it needs. You cannot use the editor during this time.")
							: TEXT("The editor loads them with everything they need. You cannot use the editor during this time. ")
								  TEXT("To load less, use Show where of 1 group.");
		Ask.Parts.Add({SNew(SPjcAssetList).Assets(SPjcAssetList::FindAssets(Holders)), true});
		Ask.Buttons.SetNum(2);
		Ask.Buttons[0].Label = TEXT("Cancel");
		Ask.Buttons[1].Label = TEXT("Load");
		Ask.Buttons[1].Look = EPjcWindowButton::Main;
		if (SPjcWindow::Show(Ask) != 1) return;
	}

	TArray<FName> Failed;
	{
		FScopedSlowTask Loading {static_cast<float>(Num), FText::FromString(TEXT("Reading where references are set"))};
		// Cancel keeps what is read
		Loading.MakeDialogDelayed(0.3f, true);
		int32 Done = 0;
		Context->Locations.ReadAll(
			Holders,
			[&Loading, &Done, Num](const FName Holder) {
				const FString Text = FString::Printf(
					TEXT("%s \u00B7 %s of %s"), *PjcInspectorUi::GetName(Holder), *PjcFormat::Count(++Done), *PjcFormat::Count(Num)
				);
				Loading.EnterProgressFrame(1.0f, FText::FromString(Text));
				return !Loading.ShouldCancel();
			},
			Failed
		);
	}
	Finder->ApplyFilter();
	if (Why.IsValid()) Why->Refresh();
	if (List.IsValid()) List->Refresh();
	if (Failed.Num() > 0) PjcProblems::Show(PjcProblems::MakeNotLoaded(Failed));
}

void SPjcTabInspector::UnloadAll() {
	const TArray<FName> Packages = Context->Locations.GetLoaded().Array();
	const int32 Num = Packages.Num();
	if (Num == 0) return;

	const int32 Gone = Context->Locations.Unload(Packages);
	Finder->ApplyFilter();
	const FString Text = Gone == Num ? FString::Printf(TEXT("Unloaded %s. The places that were found stay"), *PjcFormat::Plural(Num, TEXT("asset")))
									 : FString::Printf(TEXT("Unloaded %d of %d assets. The editor still uses the others"), Gone, Num);
	UPjcSubsystem::ShowNotification(Text, SNotificationItem::CS_None, 4.0f);
}

// keys

FReply SPjcTabInspector::OnKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent) {
	const FKey Key = InKeyEvent.GetKey();
	const bool bAlt = InKeyEvent.IsAltDown();
	const bool bControl = InKeyEvent.IsControlDown();
	// the text boxes take their own keys: what comes here is not typing
	if (Key == EKeys::BackSpace || (bAlt && Key == EKeys::Left)) {
		Back();
		return FReply::Handled();
	}
	if (bAlt && Key == EKeys::Right) {
		Forward();
		return FReply::Handled();
	}

	const FPjcInspectorModel& Model = Context->Model;
	const int32 Node = Context->Picked != INDEX_NONE ? Context->Picked : Context->Node;
	if (!Model.Packages.IsValidIndex(Node)) return FReply::Unhandled();

	const FName Package = Model.Packages[Node];
	const FAssetData Asset = Model.Assets[Node];
	if (bAlt && InKeyEvent.IsShiftDown() && (Key == EKeys::R || Key == EKeys::M)) {
		if (Key == EKeys::R)
			UPjcSubsystem::OpenReferenceViewer({Asset});
		else
			UPjcSubsystem::OpenSizeMapViewer({Asset});
		return FReply::Handled();
	}
	if (Key == EKeys::Enter && Node != Context->Node) {
		SetFocus(Package, true);
		return FReply::Handled();
	}
	if (bControl && Key == EKeys::C) {
		PjcInspectorUi::Copy(Package.ToString(), TEXT("the path"));
		return FReply::Handled();
	}
	if (bControl && Key == EKeys::B) {
		PjcInspectorUi::Browse({Asset});
		return FReply::Handled();
	}
	if (Key == EKeys::Platform_Delete && Model.bScanned[Node] && PjcInspectorUi::GetStatus(Package) == EPjcAssetStatus::Unused) {
		PjcActions::DeleteWithGroup({Package});
		return FReply::Handled();
	}
	return FReply::Unhandled();
}
