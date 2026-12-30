// Copyright Ashot Barkhudaryan. All Rights Reserved.

#include "Slate/SPjcTabIssues.h"
#include "Slate/SPjcWindow.h"
#include "FileHelpers.h"
#include "Slate/PjcActions.h"
#include "ContentBrowserModule.h"
#include "IContentBrowserSingleton.h"
#include "Slate/PjcTabs.h"
#include "Slate/PjcWidgets.h"
#include "Slate/SPjcDeleteDialog.h"
#include "Slate/PjcProblems.h"
#include "Slate/SPjcFilterPills.h"
#include "Slate/SPjcScanBar.h"
#include "Slate/SPjcToolFrame.h"
#include "PjcFormat.h"
#include "PjcSettings.h"
#include "PjcShim.h"
#include "PjcStyles.h"
#include "PjcTypes.h"
#include "PjcSubsystem.h"
#include "PjcUnused.h"
// Engine Headers
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "PropertyCustomizationHelpers.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Styling/CoreStyle.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Input/SSearchBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Layout/SSplitter.h"
#include "Widgets/Layout/SWrapBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Views/SHeaderRow.h"
#include "Widgets/Views/STableRow.h"

namespace
{
	// unity builds join files: names unique to this file
	const FName PjcIssueColFirst {TEXT("First")};

	// Filter key of a reason, a cause or a state
	template<typename T>
	FString PjcIssueKey(const T Value) {
		return FString::FromInt(static_cast<int32>(Value));
	}

	// Name, tooltip and color of the cause of a failed delete
	void PjcIssueCauseInfo(const EPjcFailedCause Cause, FString& OutName, FString& OutToolTip, FName& OutColor) {
		switch (Cause) {
			case EPjcFailedCause::VersionControl :
				OutName = TEXT("Version control");
				OutToolTip = TEXT("Blocked by version control. Force delete cannot remove them.");
				OutColor = TEXT("ProjectCleaner.Color.Yellow");
				break;
			case EPjcFailedCause::Referenced :
				OutName = TEXT("Referenced");
				OutToolTip = TEXT("Referenced by another saved asset. Force delete breaks this reference.");
				OutColor = TEXT("ProjectCleaner.Color.Link");
				break;
			case EPjcFailedCause::Memory :
				OutName = TEXT("In use by the editor");
				OutToolTip = TEXT("Still in use by the editor. Force delete clears these references.");
				OutColor = TEXT("ProjectCleaner.Color.Red");
				break;
			case EPjcFailedCause::NotTried :
				OutName = TEXT("Not tried");
				OutToolTip = TEXT("The cleanup ended before these assets. Clean again.");
				OutColor = TEXT("ProjectCleaner.Color.Gray");
				break;
			default :
				OutName = TEXT("Other");
				OutToolTip = TEXT("Reason unknown. See Output Log.");
				OutColor = TEXT("ProjectCleaner.Color.Gray");
				break;
		}
	}

	// Filter of the Delete failed list that a cause belongs to
	EPjcFailedCause PjcIssueFailedCause(const FPjcKept& Kept) {
		if (Kept.IsVersionControl()) return EPjcFailedCause::VersionControl;

		switch (Kept.Cause) {
			case EPjcKeptCause::Referenced : return EPjcFailedCause::Referenced;
			case EPjcKeptCause::InMemory :	 return EPjcFailedCause::Memory;
			case EPjcKeptCause::NotTried :	 return EPjcFailedCause::NotTried;
			default :						 return EPjcFailedCause::Other;
		}
	}
	const FName PjcIssueColCheck {TEXT("Check")};

	FName PjcIssueStateColor(const EPjcRedirectorState State) {
		switch (State) {
			case EPjcRedirectorState::InUse :		 return TEXT("ProjectCleaner.Color.Yellow");
			case EPjcRedirectorState::UsedByUnused : return TEXT("ProjectCleaner.Color.Editor");
			case EPjcRedirectorState::NamedInFiles : return TEXT("ProjectCleaner.Color.Reason.Source");
			case EPjcRedirectorState::UsedOutside :	 return TEXT("ProjectCleaner.Color.Reason.Outside");
			case EPjcRedirectorState::TargetUnused : return TEXT("ProjectCleaner.Color.Editor");
			case EPjcRedirectorState::Broken :		 return TEXT("ProjectCleaner.Color.Red");
			default :								 return TEXT("ProjectCleaner.Color.Muted");
		}
	}

	// "1 asset", "3 assets"
	FString PjcIssuePlural(const int32 Num, const FString& One, const FString& Many = FString {}) {
		return PjcFormat::Count(Num) + TEXT(" ") + (Num == 1 ? One : (Many.IsEmpty() ? One + TEXT("s") : Many));
	}

	FString PjcIssueFolder(const FName Package) {
		return FPaths::GetPath(Package.ToString()).Mid(1);
	}

	// What a redirector is, for the windows that fix it
	FString PjcIssueStateText(const EPjcRedirectorState State) {
		switch (State) {
			case EPjcRedirectorState::InUse :		 return TEXT("Assets use it");
			case EPjcRedirectorState::UsedByUnused : return TEXT("Unused assets use it");
			case EPjcRedirectorState::NamedInFiles : return TEXT("Named in code or settings");
			case EPjcRedirectorState::UsedOutside :	 return TEXT("Used outside the scan");
			case EPjcRedirectorState::TargetUnused : return TEXT("Its asset is unused");
			case EPjcRedirectorState::Broken :		 return TEXT("Its asset is missing");
			default :								 return TEXT("Nothing uses it");
		}
	}

	void PjcIssueButton(FPjcWindowView& View, const FString& Label, const EPjcWindowButton Look, const bool bEnabled = true) {
		FPjcWindowButton& Button = View.Buttons.AddDefaulted_GetRef();
		Button.Label = Label;
		Button.Look = Look;
		if (!bEnabled) {
			Button.IsEnabled = []() {
				return false;
			};
		}
	}

	FString PjcIssueRelative(const FString& AbsolutePath) {
		FString Path = UPjcSubsystem::PathNormalize(AbsolutePath);
		const FString ProjectDir = UPjcSubsystem::PathNormalize(FPaths::ConvertRelativePathToFull(FPaths::ProjectDir())) + TEXT("/");
		Path.RemoveFromStart(ProjectDir);
		return Path;
	}

	// Issues row: name with tag and muted path, then cells
	class SPjcIssueRowWidget final : public SMultiColumnTableRow<TSharedPtr<FPjcIssueRow>>
	{
	  public:

		SLATE_BEGIN_ARGS(SPjcIssueRowWidget) {}
		SLATE_ARGUMENT(TSharedPtr<FPjcIssueRow>, Row)
		SLATE_ARGUMENT(TArray<FName>, Columns)
		SLATE_ARGUMENT(TArray<bool>, MonoColumns)
		SLATE_ARGUMENT(TArray<bool>, RightColumns)
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs, const TSharedRef<STableViewBase>& InTable) {
			Row = InArgs._Row;
			Columns = InArgs._Columns;
			MonoColumns = InArgs._MonoColumns;
			RightColumns = InArgs._RightColumns;
			SMultiColumnTableRow::FArguments RowArgs;
#if ENGINE_MAJOR_VERSION < 5
			RowArgs.Style(&PjcShim::GetRowStyle427());
#endif
			SMultiColumnTableRow::Construct(RowArgs.Padding(FMargin {0.0f, 2.0f}), InTable);
			SetCursor(EMouseCursor::Hand);
			// the tooltip in the arguments is applied only by SNew, not by a direct Construct of the base row
			if (!Row->ToolTip.IsEmpty()) {
				// first line: the path, as the title; the lines below it: the explanation
				FString Title = Row->ToolTip;
				FString Text;
				Row->ToolTip.Split(TEXT("\n"), &Title, &Text);
				SetToolTip(PjcWidgets::MakeToolTip(Title, Text));
			}
		}

		virtual TSharedRef<SWidget> GenerateWidgetForColumn(const FName& Column) override {
			const FSlateColor Muted = FSlateColor::UseSubduedForeground();
			if (Column == PjcIssueColCheck) {
				// a click adds the row to the selection or takes it off, the others stay
				// clang-format off
				return SNew(SBox).HAlign(HAlign_Center).VAlign(VAlign_Center)
					[
						SNew(SCheckBox)
						.Style(&PjcShim::GetCheckBoxStyle()).Cursor(EMouseCursor::Hand)
						.IsChecked_Lambda([this]() { return IsSelected() ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
						.OnCheckStateChanged_Lambda([this](ECheckBoxState) {
							const TSharedPtr<ITypedTableView<TSharedPtr<FPjcIssueRow>>> Table = OwnerTablePtr.Pin();
							if (!Table.IsValid()) return;
							Table->Private_SetItemSelection(Row, !IsSelected(), true);
							Table->Private_SignalSelectionChanged(ESelectInfo::OnMouseClick);
						})
					];
				// clang-format on
			}
			const int32 Index = Columns.IndexOfByKey(Column);

			if (Index == 0) {
				const TSharedRef<SHorizontalBox> CellBox = SNew(SHorizontalBox).Clipping(EWidgetClipping::ClipToBounds);
				// clang-format off
				CellBox->AddSlot().AutoWidth().VAlign(VAlign_Center).Padding(FMargin {6.0f, 0.0f, 0.0f, 0.0f})
				[
					SNew(STextBlock).Text(FText::FromString(Row->Name))
				];
				// clang-format on
				if (!Row->Tag.IsEmpty()) {
					// clang-format off
					CellBox->AddSlot().AutoWidth().VAlign(VAlign_Center).Padding(FMargin {6.0f, 0.0f, 0.0f, 0.0f})
					[
						SNew(SBorder)
						.BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush"))
						.BorderBackgroundColor(PjcWidgets::GetColor(Row->TagColor) * FLinearColor {0.3f, 0.3f, 0.3f, 1.0f})
						.Padding(FMargin {4.0f, 0.0f})
						.ToolTip(PjcWidgets::MakeToolTip(FText::FromString(Row->TagToolTip)))
						[
							SNew(STextBlock)
							.Text(FText::FromString(Row->Tag))
							.Font(PjcWidgets::GetFontMono(7))
							.ColorAndOpacity(PjcWidgets::GetColor(Row->TagColor))
						]
					];
					// clang-format on
				}
				if (!Row->Sub.IsEmpty()) {
					// clang-format off
					CellBox->AddSlot().FillWidth(1.0f).VAlign(VAlign_Center).Padding(FMargin {7.0f, 0.0f, 0.0f, 0.0f})
					[
						SNew(STextBlock).Text(FText::FromString(Row->Sub)).Font(FPjcStyles::GetFont("Regular", 8)).ColorAndOpacity(Muted)
					];
					// clang-format on
				}
				return CellBox;
			}

			const int32 Cell = Index - 1;
			if (!Row->Cells.IsValidIndex(Cell)) return SNullWidget::NullWidget;

			const FName Color = Row->CellColors.IsValidIndex(Cell) ? Row->CellColors[Cell] : NAME_None;
			const bool bMono = MonoColumns.IsValidIndex(Index) && MonoColumns[Index];
			const bool bRight = RightColumns.IsValidIndex(Index) && RightColumns[Index];
			const TSharedRef<SHorizontalBox> CellBox = SNew(SHorizontalBox).Clipping(EWidgetClipping::ClipToBounds);
			// clang-format off
			CellBox->AddSlot().AutoWidth().VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Text(FText::FromString(Row->Cells[Cell]))
				.Font(bMono ? PjcWidgets::GetFontMono(9) : FPjcStyles::GetFont("Regular", 9))
				.ColorAndOpacity(Color.IsNone() ? FSlateColor::UseForeground() : FSlateColor {PjcWidgets::GetColor(Color)})
			];
			// clang-format on
			if (Row->CellSubs.IsValidIndex(Cell) && !Row->CellSubs[Cell].IsEmpty()) {
				// clang-format off
				CellBox->AddSlot().FillWidth(1.0f).VAlign(VAlign_Center).Padding(FMargin {7.0f, 0.0f, 0.0f, 0.0f})
				[
					SNew(STextBlock).Text(FText::FromString(Row->CellSubs[Cell])).Font(FPjcStyles::GetFont("Regular", 8)).ColorAndOpacity(Muted)
				];
				// clang-format on
			}
			// clang-format off
			return SNew(SBox).HAlign(bRight ? HAlign_Right : HAlign_Fill).Padding(FMargin {4.0f, 0.0f, bRight ? 8.0f : 4.0f, 0.0f})
				[
					CellBox
				];
			// clang-format on
		}

	  private:

		TSharedPtr<FPjcIssueRow> Row;
		TArray<FName> Columns;
		TArray<bool> MonoColumns;
		TArray<bool> RightColumns;
	};
}	// namespace

namespace
{
	// Name of a reason to review
	const TCHAR* PjcIssueReviewName(const EPjcUsageReason Reason) {
		switch (Reason) {
			case EPjcUsageReason::GameplayCueNotFired : return TEXT("Cue not triggered");
			case EPjcUsageReason::EngineContentOnly :	return TEXT("Engine content only");
			case EPjcUsageReason::FolderInCode :		return TEXT("Folder in code");
			default :									return TEXT("Packaged by last cook");
		}
	}

	// Why an asset is to review: the reason of the asset its chain starts at, which its filter matches
	EPjcUsageReason PjcIssueReviewReason(const FPjcScanResult& Result, const FName Package, FString& OutReason, FString& OutDetail, FString& OutTip) {
		FName Root = Package;
		const FPjcAssetUsage* RootUsage = Result.Usage.Find(Package);
		for (int32 NumSteps = 0; RootUsage && RootUsage->Reason == EPjcUsageReason::Dependency && NumSteps < 1024; ++NumSteps) {
			Root = RootUsage->Parent;
			RootUsage = Result.Usage.Find(Root);
		}
		const bool bCue = RootUsage && RootUsage->Reason == EPjcUsageReason::GameplayCueNotFired;
		const bool bOutside = bCue && RootUsage->bOutsideCuePaths;
		const bool bEngine = RootUsage && RootUsage->Reason == EPjcUsageReason::EngineContentOnly;
		const bool bFolder = RootUsage && RootUsage->Reason == EPjcUsageReason::FolderInCode;
		const EPjcUsageReason Reason = bCue || bEngine || bFolder ? RootUsage->Reason : EPjcUsageReason::CookPackaged;
		if (Root != Package) {
			const FString RootName = FPackageName::GetShortName(Root);
			OutReason = PjcIssueReviewName(Reason);
			OutDetail = TEXT("Only used by ") + RootName;
			OutTip = TEXT("Only ") + RootName + TEXT(" uses it, and ") + RootName + TEXT(" is to review. Clean project keeps both.");
			return Reason;
		}
		// clang-format off
		const TCHAR* CookTip = TEXT("No references were found, but last cook packaged it. ")
			TEXT("The game may load it at runtime.");
		const TCHAR* CueTip = TEXT("GameplayCue notify. Its tag was not found in used assets, C++ or config files. ")
			TEXT("The game may build tags at runtime.");
		// clang-format on
		const TCHAR* OutsideTip = TEXT("GameplayCue notify outside the cue notify paths. GameplayCue manager does not load it.");
		const FString Detail = RootUsage ? RootUsage->Detail : FString {};
		if (bEngine) {
			OutReason = PjcIssueReviewName(Reason);
			OutDetail = TEXT("Referenced by ") + FPackageName::GetShortName(Detail);
			OutTip = TEXT("Not used by the project. Referenced only by engine asset ") + Detail + TEXT(" references it.");
			return Reason;
		}
		if (bFolder) {
			OutReason = PjcIssueReviewName(Reason);
			OutDetail = Detail;
			// clang-format off
			OutTip = TEXT("Asset folder is used in ") + Detail + TEXT(". ")
				TEXT("Code may load assets from this folder at runtime. No other references were found.");
			// clang-format on
			return Reason;
		}
		OutReason = bOutside ? TEXT("Outside cue paths") : PjcIssueReviewName(Reason);
		OutDetail = bCue ? Detail : TEXT("Cooked for ") + Detail;
		OutTip = bOutside ? OutsideTip : (bCue ? CueTip : CookTip);
		return Reason;
	}
}	// namespace

void SPjcTabIssues::Construct(const FArguments& InArgs) {
	TabManager = InArgs._TabManager;
	ScanFinishedHandle = UPjcSubsystem::OnScanFinished().AddSP(this, &SPjcTabIssues::OnScanFinished);
	SAssignNew(FilterPills, SPjcFilterPills);

	// clang-format off
	ChildSlot
	[
		SNew(SPjcToolFrame).PageName(TEXT("Issues")).Settings(false)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth()
			[
				SNew(SBox).WidthOverride(220.0f)
				[
					SNew(SBorder).BorderImage(PjcShim::GetBrush(TEXT("ToolPanel.GroupBorder"))).Padding(FMargin {0.0f, 8.0f})
					[
						SNew(SScrollBox)
						+ SScrollBox::Slot()
						[
							MakeCategories()
						]
						+ SScrollBox::Slot().Padding(FMargin {0.0f, 6.0f, 0.0f, 0.0f})
						[
							SNew(SVerticalBox)
							.Visibility_Lambda([this]() { return FilterPills->IsEmpty() ? EVisibility::Collapsed : EVisibility::Visible; })
							+ SVerticalBox::Slot().AutoHeight().Padding(FMargin {6.0f, 0.0f, 6.0f, 8.0f})
							[
								SNew(SBox).HeightOverride(1.0f)
								[
									SNew(SImage).Image(FCoreStyle::Get().GetBrush("WhiteBrush")).ColorAndOpacity(PjcWidgets::GetColor("ProjectCleaner.Color.Line"))
								]
							]
							+ SVerticalBox::Slot().AutoHeight()
							[
								FilterPills.ToSharedRef()
							]
						]
					]
				]
			]
			+ SHorizontalBox::Slot().AutoWidth()
			[
				SNew(SBox).WidthOverride(1.0f)
				[
					SNew(SImage).Image(FCoreStyle::Get().GetBrush("WhiteBrush")).ColorAndOpacity(PjcWidgets::GetColor("ProjectCleaner.Color.Line"))
				]
			]
			+ SHorizontalBox::Slot().FillWidth(1.0f)
			[
				SNew(SBorder).BorderImage(PjcShim::GetBrush(TEXT("ToolPanel.GroupBorder"))).Padding(0.0f)
				[
					SNew(SVerticalBox)
					+ SVerticalBox::Slot().AutoHeight()
					[
						MakeHeader()
					]
					+ SVerticalBox::Slot().AutoHeight().Padding(FMargin {12.0f, 4.0f, 12.0f, 6.0f})
					[
						MakeToolbar()
					]
					+ SVerticalBox::Slot().FillHeight(1.0f)
					[
						SAssignNew(ListBox, SBox)
					]
				]
			]
		]
	];
	// clang-format on

	OnScanFinished();
	// assets to review come first when there are some
	if (NumReview > 0) {
		ShowCategory(EPjcIssueCategory::Review);
	}
}

SPjcTabIssues::~SPjcTabIssues() {
	UPjcSubsystem::OnScanFinished().Remove(ScanFinishedHandle);
}

void SPjcTabIssues::ShowCategory(const EPjcIssueCategory InCategory, const bool bShowKept, const EPjcUsageReason InReason) {
	const bool bAll = InReason == EPjcUsageReason::None;
	const bool bSameFilter = bAll ? Filters.Num() == 0 : Filters.Num() == 1 && Filters.Contains(PjcIssueKey(InReason));
	if (Category == InCategory && bKept == bShowKept && bSameFilter) return;

	if (Category != InCategory || bKept != bShowKept) {
		SortColumn = INDEX_NONE;
	}
	Category = InCategory;
	bKept = bShowKept && HasKept();
	// asset files that cannot be read here, and none that is broken
	const FPjcScanResult& Result = UPjcSubsystem::GetScanResult();
	if (InCategory == EPjcIssueCategory::Corrupted && Result.FilesCorrupted.Num() == 0 && Result.FilesCorruptedKept.Num() > 0) bKept = true;
	bMarked = false;
	Filters.Reset();
	if (InCategory == EPjcIssueCategory::Review && !bAll) {
		Filters.Add(PjcIssueKey(InReason));
	}
	RebuildRows();
	DropOldFilters();
	RebuildList();
}

bool SPjcTabIssues::HasKept() const {
	return Category == EPjcIssueCategory::External || Category == EPjcIssueCategory::Corrupted;
}

void SPjcTabIssues::DropOldFilters() {
	bool bChanged = false;
	if (bMarked && AllRows.Num() == 0) {
		bMarked = false;
		bChanged = true;
	}
	if (bKept && GetTotal() == 0) {
		bKept = false;
		bChanged = true;
	}
	for (auto It = Filters.CreateIterator(); It; ++It) {
		if (FilterKeys.Contains(*It)) continue;

		It.RemoveCurrent();
		bChanged = true;
	}
	if (bChanged) RebuildRows();
}

int32 SPjcTabIssues::GetTotal() const {
	const FPjcScanResult& Result = UPjcSubsystem::GetScanResult();
	if (bKept) return Category == EPjcIssueCategory::External ? Result.FilesExternalKept.Num() : Result.FilesCorruptedKept.Num();
	if (bMarked) return Result.MarkedUnusedRoots.Num();

	return GetCount(Category);
}

void SPjcTabIssues::ClearFilters() {
	Filters.Reset();
	Search.Reset();
	if (SearchBox.IsValid()) SearchBox->SetText(FText::GetEmpty());
	RebuildRows();
	RebuildList();
}

void SPjcTabIssues::OnScanFinished() {
	const FPjcScanResult& Result = UPjcSubsystem::GetScanResult();
	PjcIssues::GetRedirectors(Result, Redirectors);
	NumReview = 0;
	for (const auto& Asset : Result.Assets) {
		NumReview += FPjcUnusedTree::IsInSet(Result, Asset.PackageName, EPjcAssetSet::Review) ? 1 : 0;
	}
	RebuildRows();
	DropOldFilters();
	RebuildList();
}

int32 SPjcTabIssues::GetCount(const EPjcIssueCategory InCategory) const {
	const FPjcScanResult& Result = UPjcSubsystem::GetScanResult();
	switch (InCategory) {
		case EPjcIssueCategory::Redirectors : return Redirectors.Num();
		case EPjcIssueCategory::External :	  return Result.FilesExternal.Num();
		case EPjcIssueCategory::Corrupted :	  return Result.FilesCorrupted.Num();
		case EPjcIssueCategory::Empty :		  return Result.FoldersEmpty.Num();
		case EPjcIssueCategory::Review :	  return NumReview;
		case EPjcIssueCategory::Failed :	  return UPjcSubsystem::GetLastCleanupKept().Num();
	}
	return 0;
}

void SPjcTabIssues::RebuildRows() {
	const FPjcScanResult& Result = UPjcSubsystem::GetScanResult();
	AllRows.Reset();
	SelectedRows.Reset();

	const auto AddFile = [this](const FString& File) -> FPjcIssueRow& {
		const FRowPtr Row = MakeShared<FPjcIssueRow>();
		const FString Relative = PjcIssueRelative(File);
		Row->Id = File;
		Row->Name = FPaths::GetCleanFilename(File);
		Row->ToolTip = Relative;
		Row->Size = UPjcSubsystem::GetFileSize(File);
		AllRows.Add(Row);
		return *Row;
	};

	switch (Category) {
		case EPjcIssueCategory::Review :
			ReviewReasons.Reset();
			for (int32 Index = 0; Index < Result.Assets.Num(); ++Index) {
				const FAssetData& Asset = Result.Assets[Index];
				if (bMarked && Result.MarkedUnusedRoots.Contains(Asset.PackageName)) {
					// decided: unused now, until the mark comes off or the asset is deleted
					const FRowPtr Row = MakeShared<FPjcIssueRow>();
					Row->Id = Asset.PackageName.ToString();
					Row->Package = Asset.PackageName;
					Row->Asset = Index;
					Row->Name = Asset.AssetName.ToString();
					Row->Sub = PjcWidgets::GetAssetType(Asset).Label + TEXT(" \u00B7 ") + Asset.PackagePath.ToString().Mid(1);
					Row->Reason = TEXT("Marked unused");
					Row->Size = Result.GetSize(Asset.PackageName);
					Row->Cells = {Row->Reason, TEXT("Clean project deletes it"), PjcFormat::Size(Row->Size)};
					Row->CellColors = {TEXT("ProjectCleaner.Color.Red"), TEXT("ProjectCleaner.Color.Gray"), NAME_None};
					Row->ToolTip = Row->Id + TEXT("\nMarked unused by hand. Remove mark returns it to Assets to review");
					AllRows.Add(Row);
					continue;
				}
				if (!FPjcUnusedTree::IsInSet(Result, Asset.PackageName, EPjcAssetSet::Review)) continue;

				FString Reason;
				FString Detail;
				FString Tip;
				const EPjcUsageReason ReviewReason = PjcIssueReviewReason(Result, Asset.PackageName, Reason, Detail, Tip);
				ReviewReasons.FindOrAdd(ReviewReason)++;
				if (bMarked || (Filters.Num() > 0 && !Filters.Contains(PjcIssueKey(ReviewReason)))) continue;

				const FRowPtr Row = MakeShared<FPjcIssueRow>();
				Row->Id = Asset.PackageName.ToString();
				Row->Package = Asset.PackageName;
				Row->Asset = Index;
				Row->Name = Asset.AssetName.ToString();
				Row->Sub = PjcWidgets::GetAssetType(Asset).Label + TEXT(" \u00B7 ") + Asset.PackagePath.ToString().Mid(1);
				Row->Reason = PjcIssueReviewName(ReviewReason);
				Row->Size = Result.GetSize(Asset.PackageName);
				Row->Cells = {Reason, Detail, PjcFormat::Size(Row->Size)};
				Row->CellColors = {TEXT("ProjectCleaner.Color.Review"), TEXT("ProjectCleaner.Color.Gray"), NAME_None};
				Row->ToolTip = Row->Id + TEXT("\n") + Tip;
				AllRows.Add(Row);
			}
			AllRows.Sort([](const FRowPtr& A, const FRowPtr& B) {
				return A->Size != B->Size ? A->Size > B->Size : A->Name < B->Name;
			});
			break;

		case EPjcIssueCategory::Failed :
			{
				FailedCauses.Reset();
				const TMap<FName, FPjcKept>& Kept = UPjcSubsystem::GetLastCleanupKept();
				for (int32 Index = 0; Index < Result.Assets.Num() && Kept.Num() > 0; ++Index) {
					const FAssetData& Asset = Result.Assets[Index];
					const FPjcKept* Why = Kept.Find(Asset.PackageName);
					if (!Why) continue;

					const FString Reason = Why->GetText();
					const FString ToDo = Why->GetToDo();
					const EPjcFailedCause Cause = PjcIssueFailedCause(*Why);
					FailedCauses.FindOrAdd(Cause)++;
					if (Filters.Num() > 0 && !Filters.Contains(PjcIssueKey(Cause))) continue;

					FString CauseName;
					FString CauseTip;
					FName Color;
					PjcIssueCauseInfo(Cause, CauseName, CauseTip, Color);

					const FRowPtr Row = MakeShared<FPjcIssueRow>();
					Row->Id = Asset.PackageName.ToString();
					Row->Package = Asset.PackageName;
					Row->Asset = Index;
					Row->Name = Asset.AssetName.ToString();
					Row->Sub = PjcWidgets::GetAssetType(Asset).Label + TEXT(" \u00B7 ") + Asset.PackagePath.ToString().Mid(1);
					Row->Reason = CauseName;
					Row->Cause = Cause;
					Row->bCanForceDelete = Why->CanForceDelete();
					Row->Size = Result.GetSize(Asset.PackageName);
					Row->Cells = {Reason, ToDo, PjcFormat::Size(Row->Size)};
					Row->CellColors = {Color, TEXT("ProjectCleaner.Color.Gray"), NAME_None};
					// what holds it, with its full path
					const FString Holder = Why->Holder.IsEmpty() || Why->Cause == EPjcKeptCause::CheckedOut ? FString {} : TEXT("\n") + Why->Holder;
					Row->ToolTip = Row->Id + TEXT("\n") + Reason + Holder + TEXT("\n") + ToDo;
					AllRows.Add(Row);
				}
				AllRows.Sort([](const FRowPtr& A, const FRowPtr& B) {
					return A->Reason != B->Reason ? A->Reason < B->Reason : (A->Size != B->Size ? A->Size > B->Size : A->Name < B->Name);
				});
			}
			break;

		case EPjcIssueCategory::Redirectors :
			for (int32 Index = 0; Index < Redirectors.Num(); ++Index) {
				const FPjcRedirectorInfo& Info = Redirectors[Index];
				if (Filters.Num() > 0 && !Filters.Contains(PjcIssueKey(Info.State))) continue;
				const FString Path = Info.Asset.PackageName.ToString();
				const FString Final = Info.FinalTarget.ToString();
				const FRowPtr Row = MakeShared<FPjcIssueRow>();
				Row->Id = Path;
				Row->Redirector = Index;
				Row->NumUsers = Info.UsedBy.Num();
				Row->Name = FPackageName::GetShortName(Info.Asset.PackageName);
				Row->Sub = FPaths::GetPath(Path).Mid(1);
				Row->ToolTip = Path;
				if (const FString* Kept = FixKept.Find(Info.Asset.PackageName)) {
					// revision control: a fix again works only after the checkout ends or the latest is synced
					const bool bBlocked = FixKeptRevisionControl.Contains(Info.Asset.PackageName);
					Row->Tag = bBlocked ? TEXT("BLOCKED") : TEXT("FIX FAILED");
					Row->TagColor = bBlocked ? TEXT("ProjectCleaner.Color.Yellow") : TEXT("ProjectCleaner.Color.Red");
					const FString* Hint = FixKeptHints.Find(Info.Asset.PackageName);
					Row->TagToolTip = Hint && !Hint->IsEmpty() ? *Kept + TEXT("\n\u2192 ") + *Hint : *Kept;
				}
				Row->Cells.Add(Info.FinalTarget.IsNone() ? TEXT("outside scan") : TEXT("\u2192 ") + FPackageName::GetShortName(Info.FinalTarget));
				const TCHAR* Missing = Info.bTargetExists ? TEXT("") : TEXT(" \u00B7 missing");
				const FString Through
					= Info.Via.Num() > 0 ? FString::Printf(TEXT(" \u00B7 through %s"), *PjcFormat::Count(Info.Via.Num())) : FString {};
				Row->CellSubs.Add(Info.FinalTarget.IsNone() ? FString {} : FPaths::GetPath(Final).Mid(1) + Missing + Through);
				Row->CellColors.Add(
					Info.FinalTarget.IsNone() ? FName {} : (Info.bTargetExists ? FName {} : FName {TEXT("ProjectCleaner.Color.Red")})
				);
				Row->Cells.Add(Info.UsedBy.Num() > 0 ? PjcFormat::Count(Info.UsedBy.Num()) : TEXT("\u2014"));
				Row->CellSubs.Add(FString {});
				Row->CellColors.Add(NAME_None);
				Row->Cells.Add(PjcIssues::GetStateName(Info.State));
				Row->CellSubs.Add(FString {});
				Row->CellColors.Add(PjcIssueStateColor(Info.State));
				TArray<FString> Users;
				for (const FName User : Info.UsedBy) {
					Users.Add(FPackageName::GetShortName(User));
				}
				const FString UsedByText = Users.Num() > 0 ? TEXT("\nUsed by: ") + FString::Join(Users, TEXT(", ")) : FString {};
				const FString KeptText = Info.KeptBy.IsEmpty() ? FString {} : TEXT("\n") + Info.KeptBy;
				TArray<FString> ViaNames;
				for (const FName Via : Info.Via) {
					ViaNames.Add(FPackageName::GetShortName(Via));
				}
				const FString ViaText = ViaNames.Num() > 0 ? TEXT("\nThrough ") + FString::Join(ViaNames, TEXT(" \u2192 ")) : FString {};
				Row->ToolTip
					= FString::Printf(TEXT("%s\n%s%s%s%s"), *Path, *PjcIssues::GetStateDescription(Info.State), *KeptText, *ViaText, *UsedByText);
				AllRows.Add(Row);
			}
			break;

		case EPjcIssueCategory::External :
			if (bKept) {
				for (int32 Index = 0; Index < Result.FilesExternalKept.Num(); ++Index) {
					const FString& File = Result.FilesExternalKept[Index];
					const FString Reason = Result.FilesExternalKeptReasons.IsValidIndex(Index) ? Result.FilesExternalKeptReasons[Index] : FString {};
					if (Filters.Num() > 0 && !Filters.Contains(Reason)) continue;

					FPjcIssueRow& Row = AddFile(File);
					Row.Sub = FPaths::GetPath(PjcIssueRelative(File));
					Row.Reason = Reason;
					Row.Cells = {TEXT(".") + FPaths::GetExtension(File).ToLower(), PjcFormat::Size(Row.Size), Reason};
					Row.CellColors = {TEXT("ProjectCleaner.Color.Gray"), NAME_None, TEXT("ProjectCleaner.Color.Gray")};
					Row.ToolTip = PjcIssueRelative(File) + TEXT("\nKept: ") + Reason + TEXT(". The plugin never deletes it.");
				}
				break;
			}
			for (const auto& File : Result.FilesExternal) {
				FPjcIssueRow& Row = AddFile(File);
				Row.Cells = {TEXT(".") + FPaths::GetExtension(File).ToLower(), PjcFormat::Size(Row.Size), FPaths::GetPath(PjcIssueRelative(File))};
				Row.CellColors = {TEXT("ProjectCleaner.Color.Gray"), NAME_None, TEXT("ProjectCleaner.Color.Gray")};
			}
			break;

		case EPjcIssueCategory::Corrupted :
			for (int32 Index = 0; bKept && Index < Result.FilesCorruptedKept.Num(); ++Index) {
				const FString& File = Result.FilesCorruptedKept[Index];
				FPjcIssueRow& Row = AddFile(File);
				Row.Sub = FPaths::GetPath(PjcIssueRelative(File));
				Row.Reason = Result.FilesCorruptedKeptReasons[Index];
				Row.Cells = {PjcFormat::Size(Row.Size), Row.Reason};
				Row.CellColors = {NAME_None, TEXT("ProjectCleaner.Color.Gray")};
				Row.ToolTip = PjcIssueRelative(File) + TEXT("\nKept: ") + Row.Reason + TEXT(". The plugin never deletes it.");
			}
			if (bKept) break;

			for (const auto& File : Result.FilesCorrupted) {
				FPjcIssueRow& Row = AddFile(File);
				Row.Sub = FPaths::GetPath(PjcIssueRelative(File));
				Row.Cells = {PjcFormat::Size(Row.Size), TEXT("Unreadable")};
				Row.CellColors = {NAME_None, TEXT("ProjectCleaner.Color.Gray")};
			}
			break;

		case EPjcIssueCategory::Empty :
			for (const auto& Folder : Result.FoldersEmpty) {
				const FRowPtr Row = MakeShared<FPjcIssueRow>();
				const FString Path = UPjcSubsystem::PathConvertToRelative(Folder);
				Row->Id = Folder;
				Row->Name = Path.StartsWith(TEXT("/")) ? Path.Mid(1) : PjcIssueRelative(Folder);
				Row->ToolTip = Folder;
				AllRows.Add(Row);
			}
			break;
	}

	ApplyFilter();
	RebuildFilters();
}

TArray<SPjcTabIssues::FColumn> SPjcTabIssues::GetColumns() const {
	TArray<FColumn> Columns;
	const auto Add = [&Columns](
						 const TCHAR* Label,
						 float Width,
						 float Fill,
						 bool bRight,
						 bool bMono,
						 const TCHAR* ToolTip = TEXT(""),
						 const ESortBy SortBy = ESortBy::Text
					 ) {
		FColumn& Column = Columns.AddDefaulted_GetRef();
		Column.Id = Columns.Num() == 1 ? PjcIssueColFirst : FName {Label};
		Column.Label = Label;
		Column.Width = Width;
		Column.Fill = Fill;
		Column.bRight = bRight;
		Column.bMono = bMono;
		Column.ToolTip = ToolTip;
		Column.SortBy = SortBy;
	};

	switch (Category) {
		case EPjcIssueCategory::Review :
			Add(TEXT("Asset"), 0.0f, 1.0f, false, false);
			Add(TEXT("Reason"), 170.0f, 0.0f, false, false, TEXT("Reason for review"));
			Add(TEXT("Detail"), 0.0f, 0.6f, false, false);
			Add(TEXT("Size"), 90.0f, 0.0f, true, true, TEXT(""), ESortBy::Size);
			break;
		case EPjcIssueCategory::Failed :
			Add(TEXT("Asset"), 0.0f, 1.0f, false, false);
			Add(TEXT("Reason"), 0.0f, 0.8f, false, false, TEXT("Reason the delete failed"));
			Add(TEXT("What to do"), 0.0f, 0.8f, false, false);
			Add(TEXT("Size"), 90.0f, 0.0f, true, true, TEXT(""), ESortBy::Size);
			break;
		case EPjcIssueCategory::Redirectors :
			Add(TEXT("Redirector"), 0.0f, 1.0f, false, false);
			Add(TEXT("Points to"), 0.0f, 0.8f, false, false, TEXT("Target asset"));
			Add(TEXT("Used by"), 80.0f, 0.0f, true, true, TEXT("Assets that use the redirector"), ESortBy::Users);
			Add(TEXT("State"), 130.0f, 0.0f, false, false);
			break;
		case EPjcIssueCategory::External :
			Add(TEXT("File"), 0.0f, 1.0f, false, false);
			Add(TEXT("Type"), 80.0f, 0.0f, false, true);
			Add(TEXT("Size"), 90.0f, 0.0f, true, true, TEXT(""), ESortBy::Size);
			if (bKept) {
				Add(TEXT("Kept by"), 220.0f, 0.0f, false, false, TEXT("Reason the file is kept"));
			}
			else {
				Add(TEXT("Folder"), 0.0f, 0.7f, false, false);
			}
			break;
		case EPjcIssueCategory::Corrupted :
			Add(TEXT("File"), 0.0f, 1.0f, false, false);
			Add(TEXT("Size"), 90.0f, 0.0f, true, true, TEXT(""), ESortBy::Size);
			Add(TEXT("Problem"), 0.0f, 0.6f, false, false);
			break;
		case EPjcIssueCategory::Empty : Add(TEXT("Folder"), 0.0f, 1.0f, false, false); break;
	}
	return Columns;
}

void SPjcTabIssues::RebuildList() {
	const TArray<FColumn> Columns = GetColumns();
	const TSharedRef<SHeaderRow> Header = SNew(SHeaderRow);
	TArray<FName> Ids;
	TArray<bool> Mono;
	TArray<bool> Right;
	// select all, or none when all are selected
	// clang-format off
	Header->AddColumn(
		SHeaderRow::Column(PjcIssueColCheck)
		.FixedWidth(30.0f)
		.HAlignHeader(HAlign_Center)
		.HAlignCell(HAlign_Center)
		[
			SNew(SCheckBox)
			.Style(&PjcShim::GetCheckBoxStyle()).Cursor(EMouseCursor::Hand)
			.ToolTip(PjcWidgets::MakeToolTip(FText::FromString(TEXT("Select all, or none"))))
			.IsChecked_Lambda([this]() {
				const int32 NumSelected = ListView.IsValid() ? ListView->GetNumItemsSelected() : 0;
				if (NumSelected == 0) return ECheckBoxState::Unchecked;
				return NumSelected >= Rows.Num() ? ECheckBoxState::Checked : ECheckBoxState::Undetermined;
			})
			.OnCheckStateChanged_Lambda([this](ECheckBoxState) {
				if (!ListView.IsValid()) return;
				const bool bAll = Rows.Num() > 0 && ListView->GetNumItemsSelected() >= Rows.Num();
				ListView->ClearSelection();
				if (!bAll) {
					for (const auto& Row : Rows) {
						ListView->Private_SetItemSelection(Row, true, false);
					}
				}
				ListView->Private_SignalSelectionChanged(ESelectInfo::OnMouseClick);
			})
		]
	);
	// clang-format on
	for (const auto& Column : Columns) {
		SHeaderRow::FColumn::FArguments Arguments;
		const int32 Index = Ids.Num();
		Arguments.ColumnId(Column.Id).DefaultLabel(FText::FromString(Column.Label));
		Arguments = PjcWidgets::MakeColumn(Arguments, FText::FromString(Column.ToolTip));
		Arguments.SortMode_Lambda([this, Index]() {
			return SortColumn == Index ? SortMode : EColumnSortMode::None;
		});
		Arguments.OnSort(this, &SPjcTabIssues::OnSort);
		if (Column.bRight) {
			Arguments.HAlignHeader(HAlign_Right);
		}
		// a click sorts
		const TSharedRef<SWidget> Label = SNew(STextBlock).Text(FText::FromString(Column.Label)).Cursor(EMouseCursor::Hand);
		Arguments.HeaderContent()[Label];
		if (Column.Width > 0.0f) {
			Arguments.FixedWidth(Column.Width);
		}
		else {
			Arguments.FillWidth(Column.Fill);
		}
		Header->AddColumn(Arguments);
		Ids.Add(Column.Id);
		Mono.Add(Column.bMono);
		Right.Add(Column.bRight);
	}

	// clang-format off
	SAssignNew(ListView, SListView<FRowPtr>)
	.ListItemsSource(&Rows)
	.SelectionMode(ESelectionMode::Multi)
	.HeaderRow(Header)
	.OnSelectionChanged_Lambda([this](FRowPtr, ESelectInfo::Type) { UpdateSelected(); })
	.OnContextMenuOpening(this, &SPjcTabIssues::OnContextMenu)
	.OnKeyDownHandler(this, &SPjcTabIssues::OnListKeyDown)
	.OnGenerateRow_Lambda([Ids, Mono, Right](FRowPtr Row, const TSharedRef<STableViewBase>& Table) -> TSharedRef<ITableRow> {
		return SNew(SPjcIssueRowWidget, Table).Row(Row).Columns(Ids).MonoColumns(Mono).RightColumns(Right);
	});
	// clang-format on

	UpdateSelected();
	ShowList();
}

void SPjcTabIssues::ShowList() {
	if (!ListBox.IsValid() || !ListView.IsValid()) return;

	const int32 Total = GetTotal();
	if (Total > 0 && Rows.Num() == 0) {
		const FText Shown = FText::FromString(FString::Printf(TEXT("0 of %s shown"), *PjcFormat::Count(Total)));
		// clang-format off
		ListBox->SetContent(
			SNew(SBox).HAlign(HAlign_Center).VAlign(VAlign_Center)
			[
				PjcWidgets::MakeFilteredOut(Shown, [this]() { ClearFilters(); })
			]
		);
		// clang-format on
		return;
	}
	if (Total == 0) {
		// clang-format off
		ListBox->SetContent(
			SNew(SBox).HAlign(HAlign_Center).VAlign(VAlign_Center)
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center)
				[
					SNew(STextBlock)
					.Text(FText::FromString(TEXT("\u2713 None")))
					.Font(FPjcStyles::GetFont("Bold", 11))
					.ColorAndOpacity(PjcWidgets::GetColor("ProjectCleaner.Color.Ok"))
				]
				+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center).Padding(FMargin {0.0f, 4.0f})
				[
					SNew(STextBlock)
					.Text(FText::FromString(TEXT("No ") + GetTitle().ToString().ToLower() + TEXT(" found in this scan.")))
					.ColorAndOpacity(FSlateColor::UseSubduedForeground())
				]
			]
		);
		// clang-format on
		return;
	}
	ListBox->SetContent(ListView.ToSharedRef());
}

void SPjcTabIssues::ApplyFilter() {
	Rows.Reset();
	for (const auto& Row : AllRows) {
		if (Search.IsEmpty() || Row->Id.Contains(Search) || Row->Name.Contains(Search) || Row->Reason.Contains(Search)) {
			Rows.Add(Row);
		}
	}
	// sorted by the picked column: names and texts a to z, sizes and counts by value
	const TArray<FColumn> Columns = GetColumns();
	if (Columns.IsValidIndex(SortColumn)) {
		const int32 Cell = SortColumn - 1;
		const ESortBy SortBy = Columns[SortColumn].SortBy;
		const bool bAscending = SortMode == EColumnSortMode::Ascending;
		Rows.Sort([Cell, SortBy, bAscending](const FRowPtr& A, const FRowPtr& B) {
			int32 Compare = 0;
			if (Cell < 0) {
				Compare = A->Name.Compare(B->Name, ESearchCase::IgnoreCase);
			}
			else if (SortBy == ESortBy::Size) {
				Compare = A->Size < B->Size ? -1 : (A->Size > B->Size ? 1 : 0);
			}
			else if (SortBy == ESortBy::Users) {
				Compare = A->NumUsers - B->NumUsers;
			}
			else {
				const FString X = A->Cells.IsValidIndex(Cell) ? A->Cells[Cell] : FString {};
				const FString Y = B->Cells.IsValidIndex(Cell) ? B->Cells[Cell] : FString {};
				Compare = X.Compare(Y, ESearchCase::IgnoreCase);
			}
			if (Compare == 0) return A->Name < B->Name;
			return bAscending ? Compare < 0 : Compare > 0;
		});
	}
	if (ListView.IsValid()) {
		ListView->RequestListRefresh();
	}
	UpdateSelected();
	ShowList();
}

TSharedRef<SWidget> SPjcTabIssues::MakeCategories() {
	const TSharedRef<SVerticalBox> Box = SNew(SVerticalBox);
	// clang-format off
	Box->AddSlot().AutoHeight().Padding(FMargin {12.0f, 0.0f, 12.0f, 8.0f})
	[
		PjcWidgets::MakeCardTitle(TEXT("Issues"))
	];
	// clang-format on

	struct FEntry
	{
		EPjcIssueCategory Category;
		const TCHAR* Name;
		const TCHAR* ToolTip;
		FName Icon;
		FName IconColor;
	};
	const FName White {TEXT("ProjectCleaner.Color.Strong")};
	const FEntry Entries[] = {
	  {		EPjcIssueCategory::Review,
	   TEXT("Assets to review"),
	   TEXT("Possibly used assets. Clean project keeps them until you mark them unused or exclude them"),
	   TEXT("ProjectCleaner.Icon.Warning"),
	   White							 },
	  {EPjcIssueCategory::Redirectors,
	   TEXT("Redirectors"),
	   TEXT("Left by moved or renamed assets"),
	   TEXT("ProjectCleaner.Icon.Forward"),
	   TEXT("ProjectCleaner.Color.Muted")},
	  {	  EPjcIssueCategory::External,
	   TEXT("External files"),
	   TEXT("Files in content folders that are not assets"),
	   TEXT("ProjectCleaner.Menu.Explorer"),
	   White							 },
	  {	 EPjcIssueCategory::Corrupted,
	   TEXT("Corrupted files"),
	   TEXT("Asset files the engine cannot read"),
	   TEXT("ProjectCleaner.Icon.Close"),
	   TEXT("ProjectCleaner.Color.Red")	 },
	  {		 EPjcIssueCategory::Empty,
	   TEXT("Empty folders"),
	   TEXT("Folders without assets or files"),
	   TEXT("ProjectCleaner.Icon.Folder"),
	   TEXT("ProjectCleaner.Color.Muted")},
	  {		EPjcIssueCategory::Failed,
	   TEXT("Delete failed"),
	   TEXT("Unused assets that last cleanup could not delete"),
	   TEXT("ProjectCleaner.Icon.DeleteFailed"),
	   White							 },
	};
	for (const auto& Entry : Entries) {
		const EPjcIssueCategory EntryCategory = Entry.Category;
		// clang-format off
		Box->AddSlot().AutoHeight()
		[
			SNew(SButton)
#if ENGINE_MAJOR_VERSION < 5
			.ForegroundColor(FSlateColor::UseForeground())
#endif
			.ButtonStyle(&FPjcStyles::Get().GetWidgetStyle<FButtonStyle>("ProjectCleaner.Button.Row"))
			.ContentPadding(FMargin {0.0f})
			.Cursor(EMouseCursor::Hand)
			.ToolTip(PjcWidgets::MakeToolTip(FText::FromString(Entry.ToolTip)))
			.OnClicked_Lambda([this, EntryCategory]() {
				ShowCategory(EntryCategory);
				return FReply::Handled();
			})
			[
				SNew(SBorder)
				.BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush"))
				.BorderBackgroundColor_Lambda([this, EntryCategory]() {
					return Category == EntryCategory ? PjcWidgets::GetColor("ProjectCleaner.Color.Marked") : FLinearColor::Transparent;
				})
				.Padding(FMargin {12.0f, 6.0f})
				[
					SNew(SHorizontalBox)
					// what kind of thing is listed
					+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(FMargin {0.0f, 0.0f, 8.0f, 0.0f})
					[
						SNew(SBox).WidthOverride(14.0f).HeightOverride(14.0f)
						[
							SNew(SImage).Image(FPjcStyles::Get().GetBrush(Entry.Icon)).ColorAndOpacity(PjcWidgets::GetColor(Entry.IconColor))
						]
					]
					+ SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center)
					[
						SNew(STextBlock).Text(FText::FromString(Entry.Name))
					]
					+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
					[
						SNew(STextBlock)
						.Font(PjcWidgets::GetFontMono(9))
						.Text_Lambda([this, EntryCategory]() { return FText::FromString(PjcFormat::Count(GetCount(EntryCategory))); })
						.ColorAndOpacity_Lambda([this, EntryCategory]() {
							const TCHAR* Color = GetCount(EntryCategory) > 0 ? TEXT("ProjectCleaner.Color.Yellow") : TEXT("ProjectCleaner.Color.Ok");
							return FSlateColor {PjcWidgets::GetColor(Color)};
						})
					]
				]
			]
		];
		// clang-format on
	}
	return Box;
}

TSharedRef<SWidget> SPjcTabIssues::MakeHeader() {
	// clang-format off
	return SNew(SBox).Padding(FMargin {12.0f, 8.0f, 12.0f, 4.0f})
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center)
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight()
				[
					SNew(STextBlock).Text(this, &SPjcTabIssues::GetTitle).Font(FPjcStyles::GetFont("Bold", 10))
				]
				+ SVerticalBox::Slot().AutoHeight()
				[
					SNew(STextBlock)
					.Text(this, &SPjcTabIssues::GetDescription)
					.ToolTip(PjcWidgets::MakeToolTip(TAttribute<FText>::Create(TAttribute<FText>::FGetter::CreateSP(this, &SPjcTabIssues::GetDescription))))
					.ColorAndOpacity(FSlateColor::UseSubduedForeground())
					.Clipping(EWidgetClipping::ClipToBounds)
				]
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(FMargin {12.0f, 0.0f, 0.0f, 0.0f})
			[
				SNew(STextBlock).Text(this, &SPjcTabIssues::GetCountText).ColorAndOpacity(FSlateColor::UseSubduedForeground())
			]
		];
	// clang-format on
}

FText SPjcTabIssues::GetCountText() const {
	const int32 Num = GetTotal();
	if (Num == 0) return FText::GetEmpty();

	const TCHAR* Noun = TEXT("file");
	Noun = Category == EPjcIssueCategory::Redirectors ? TEXT("redirector") : Noun;
	Noun = Category == EPjcIssueCategory::Empty ? TEXT("folder") : Noun;
	Noun = Category == EPjcIssueCategory::Review || Category == EPjcIssueCategory::Failed ? TEXT("asset") : Noun;
	const FString All = PjcFormat::Plural(Num, Noun);
	return FText::FromString(Rows.Num() == Num ? All : PjcFormat::Count(Rows.Num()) + TEXT(" of ") + All);
}

TSharedRef<SWidget> SPjcTabIssues::MakeToolbar() {
	const auto Is = [this](const EPjcIssueCategory InCategory) {
		return [this, InCategory]() {
			return Category == InCategory ? EVisibility::Visible : EVisibility::Collapsed;
		};
	};
	const auto ToDecide = [this]() {
		return Category == EPjcIssueCategory::Review && !bMarked ? EVisibility::Visible : EVisibility::Collapsed;
	};
	const auto HasSelection = [this]() {
		return GetSelected().Num() > 0;
	};
	const auto SelectedRedirectors = [this]() {
		TArray<int32> Indices;
		for (const auto& Row : GetSelected()) {
			if (Row->Redirector != INDEX_NONE) Indices.Add(Row->Redirector);
		}
		return Indices;
	};
	const auto CanFixSelected = [this, SelectedRedirectors]() {
		return SelectedRedirectors().ContainsByPredicate([this](const int32 Index) {
			return Redirectors[Index].CanFix();
		});
	};
	const auto Label = [](const FName Brush, const TCHAR* Text, const FSlateColor& TextColor) -> TSharedRef<SWidget> {
		// clang-format off
		return SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(FMargin {0.0f, 0.0f, 6.0f, 0.0f})
			[
				SNew(SBox).WidthOverride(14.0f).HeightOverride(14.0f)
				[
					SNew(SImage).Image(FPjcStyles::Get().GetBrush(Brush))
				]
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
			[
				SNew(STextBlock).Text(FText::FromString(Text)).ColorAndOpacity(TextColor)
			];
		// clang-format on
	};
	const auto Button = [&Label](
							const FName Brush,
							const TCHAR* Text,
							const TCHAR* ToolTip,
							TFunction<EVisibility()> Visible,
							TFunction<bool()> Enabled,
							TFunction<void()> OnClick,
							const TCHAR* Why = TEXT("Select items in the list first")
						) -> TSharedRef<SWidget> {
		// clang-format off
		return SNew(SButton)
#if ENGINE_MAJOR_VERSION < 5
			.ButtonStyle(&PjcShim::GetButtonStyle427(false))
			.ForegroundColor(FSlateColor::UseForeground())
#endif
			.ContentPadding(FMargin {8.0f, 1.0f, 10.0f, 1.0f})
			.Cursor(EMouseCursor::Hand)
			.ToolTip(PjcWidgets::MakeActionToolTip(ToolTip, Enabled, Why))
			.Visibility_Lambda([Visible]() { return Visible(); })
			.IsEnabled_Lambda([Enabled]() { return Enabled(); })
			.OnClicked_Lambda([OnClick]() {
				OnClick();
				return FReply::Handled();
			})
			[
				Label(Brush, Text, FSlateColor::UseForeground())
			];
		// clang-format on
	};
	const TCHAR* Why = TEXT("Select items in the list first");
	const TCHAR* WhyOne = TEXT("Select one asset first");
	const auto DeleteButton
		= [Why, &Label](const TCHAR* ToolTip, TFunction<EVisibility()> Visible, TFunction<bool()> Enabled, TFunction<void()> OnClick) {
			  // clang-format off
		return SNew(SButton)
			.ButtonStyle(&FPjcStyles::Get().GetWidgetStyle<FButtonStyle>("ProjectCleaner.Button.DangerQuiet"))
#if ENGINE_MAJOR_VERSION < 5
			.ForegroundColor(FSlateColor::UseForeground())
#endif
			.ContentPadding(FMargin {8.0f, 1.0f, 10.0f, 1.0f})
			.Cursor(EMouseCursor::Hand)
			.ToolTip(PjcWidgets::MakeActionToolTip(ToolTip, Enabled, Why))
			.Visibility_Lambda([Visible]() { return Visible(); })
			.IsEnabled_Lambda([Enabled]() { return Enabled(); })
			.OnClicked_Lambda([OnClick]() {
				OnClick();
				return FReply::Handled();
			})
			[
				Label("ProjectCleaner.Menu.Delete", TEXT("Delete\u2026"), PjcWidgets::GetColor("ProjectCleaner.Color.DangerText"))
			];
			  // clang-format on
		  };
	const auto DeletesHere = [this]() {
		// assets to review are decided here, deleted in Assets and by Clean project
		return (HasKept() && !bKept) || Category == EPjcIssueCategory::Empty ? EVisibility::Visible : EVisibility::Collapsed;
	};
	const auto ExplorerHere = [this]() {
		const bool bFiles = Category == EPjcIssueCategory::External || Category == EPjcIssueCategory::Corrupted;
		return bFiles ? EVisibility::Visible : EVisibility::Collapsed;
	};

	// clang-format off
	return SNew(SBox).MinDesiredHeight(28.0f)
		[
			SNew(SWrapBox).UseAllottedSize(true).InnerSlotPadding(FVector2D {6.0f, 4.0f})
			+ SWrapBox::Slot().VAlign(VAlign_Center)
			[
				SNew(SBox).WidthOverride(240.0f)
				[
					SAssignNew(SearchBox, SSearchBox)
					.Style(&PjcShim::GetSearchBoxStyle())
					.HintText_Lambda([this]() { return FText::FromString(TEXT("Search ") + GetTitle().ToString().ToLower()); })
					.OnTextChanged_Lambda([this](const FText& Text) {
						const FString NewSearch = Text.ToString().TrimStartAndEnd();
						if (NewSearch.Equals(Search)) return;

						Search = NewSearch;
						ApplyFilter();
					})
				]
			]
			+ SWrapBox::Slot().VAlign(VAlign_Center).Padding(FMargin {2.0f, 0.0f})
			[
				SNew(SBox).WidthOverride(1.0f).HeightOverride(22.0f)
				[
					SNew(SImage).Image(FCoreStyle::Get().GetBrush("WhiteBrush")).ColorAndOpacity(PjcWidgets::GetColor("ProjectCleaner.Color.Line"))
				]
			]
			// delete: assets to review with the unused assets that reference them, files and folders from disk
			+ SWrapBox::Slot().VAlign(VAlign_Center)
			[
				DeleteButton(TEXT("Deletes the selection (Delete)"), DeletesHere, HasSelection, [this]() { DeleteRows(GetSelected()); })
			]
			+ SWrapBox::Slot().VAlign(VAlign_Center)
			[
				Button("ProjectCleaner.Icon.App16", TEXT("Mark unused"),
					TEXT("Marks them unused. Clean project deletes them and the assets that only they use. Saved to Config/DefaultEditor.ini for the team"),
					ToDecide, HasSelection, [this]() { MarkAssetsUnused(GetSelected()); })
			]
			+ SWrapBox::Slot().VAlign(VAlign_Center)
			[
				Button("ProjectCleaner.Menu.Include", TEXT("Remove mark"), TEXT("Removes the mark. They move back to Assets to review"),
					[this]() { return Category == EPjcIssueCategory::Review && bMarked ? EVisibility::Visible : EVisibility::Collapsed; },
					HasSelection, [this]() { RemoveMarks(GetSelected()); })
			]
			+ SWrapBox::Slot().VAlign(VAlign_Center)
			[
				Button("ProjectCleaner.Menu.Exclude", TEXT("Exclude"), TEXT("Adds them to the exclusions in Config/DefaultEditor.ini. Clean project never deletes them"),
					ToDecide, HasSelection, [this]() { KeepAssets(GetSelected()); })
			]
			+ SWrapBox::Slot().VAlign(VAlign_Center)
			[
				Button("ProjectCleaner.Menu.Inspect", TEXT("Inspect"), TEXT("Shows the reason in the Inspector"),
					Is(EPjcIssueCategory::Review), [this]() { return GetSelected().Num() == 1; }, [this]() {
						const TArray<FRowPtr> Selected = GetSelected();
						if (Selected.Num() == 1) PjcTabs::Inspect(TabManager, Selected[0]->Package);
					}, WhyOne)
			]
			// delete failed: the engine's Force Delete, never for what revision control keeps
			+ SWrapBox::Slot().VAlign(VAlign_Center)
			[
				SNew(SButton)
				.ButtonStyle(&FPjcStyles::Get().GetWidgetStyle<FButtonStyle>("ProjectCleaner.Button.DangerQuiet"))
#if ENGINE_MAJOR_VERSION < 5
				.ForegroundColor(FSlateColor::UseForeground())
#endif
				.ContentPadding(FMargin {8.0f, 1.0f, 10.0f, 1.0f})
				.Cursor(EMouseCursor::Hand)
				.ToolTip(PjcWidgets::MakeToolTip(
					TEXT("Force delete"), PjcActions::GetForceDeleteWarning(), TEXT("Not for assets that version control keeps.")
				))
				.Visibility_Lambda(Is(EPjcIssueCategory::Failed))
				.IsEnabled_Lambda([this]() { return CanForceDelete(GetSelected()); })
				.OnClicked_Lambda([this]() {
					ForceDeleteRows(GetSelected());
					return FReply::Handled();
				})
				[
					Label("ProjectCleaner.Menu.Delete", TEXT("Force delete\u2026"), PjcWidgets::GetColor("ProjectCleaner.Color.DangerText"))
				]
			]
			+ SWrapBox::Slot().VAlign(VAlign_Center)
			[
				Button("ProjectCleaner.Menu.Inspect", TEXT("Inspect"), TEXT("Shows in the Inspector what uses it and what it uses"),
					Is(EPjcIssueCategory::Failed), [this]() { return GetSelected().Num() == 1; }, [this]() {
						const TArray<FRowPtr> Selected = GetSelected();
						if (Selected.Num() == 1) PjcTabs::Inspect(TabManager, Selected[0]->Package);
					}, WhyOne)
			]
			+ SWrapBox::Slot().VAlign(VAlign_Center)
			[
				Button("ProjectCleaner.Menu.Browse", TEXT("Browse"), TEXT("Shows the selection in the Content Browser"),
					Is(EPjcIssueCategory::Failed), HasSelection, [this]() { BrowseRows(GetSelected()); })
			]
			// redirectors
			+ SWrapBox::Slot().VAlign(VAlign_Center)
			[
				SNew(SButton)
#if ENGINE_MAJOR_VERSION < 5
				.ButtonStyle(&PjcShim::GetButtonStyle427(true))
				.ForegroundColor(FSlateColor::UseForeground())
#endif
				.ButtonColorAndOpacity(PjcWidgets::GetColor("ProjectCleaner.Color.Accent"))
				.ContentPadding(FMargin {8.0f, 1.0f, 10.0f, 1.0f})
				.Cursor(EMouseCursor::Hand)
				.ToolTip(PjcWidgets::MakeActionToolTip(TEXT("Fixes the selected redirectors"), CanFixSelected, TEXT("Select redirectors that can be fixed first")))
				.Visibility_Lambda(Is(EPjcIssueCategory::Redirectors))
				.IsEnabled_Lambda(CanFixSelected)
				.OnClicked_Lambda([this, SelectedRedirectors]() {
					FixRedirectors(SelectedRedirectors());
					return FReply::Handled();
				})
				[
					Label("ProjectCleaner.Graph.Loop", TEXT("Fix\u2026"), FSlateColor {FLinearColor::White})
				]
			]
			+ SWrapBox::Slot().VAlign(VAlign_Center)
			[
				Button("ProjectCleaner.Graph.Loop", TEXT("Fix all\u2026"), TEXT("Fixes every redirector that can be fixed"), Is(EPjcIssueCategory::Redirectors),
					[this]() { return Redirectors.ContainsByPredicate([](const FPjcRedirectorInfo& Info) { return Info.CanFix(); }); },
					[this]() {
						TArray<int32> All;
						for (int32 Index = 0; Index < Redirectors.Num(); ++Index) All.Add(Index);
						FixRedirectors(All);
					}, TEXT("No redirector can be fixed"))
			]
			+ SWrapBox::Slot().VAlign(VAlign_Center)
			[
				Button("ProjectCleaner.Graph.Pair", TEXT("Repair\u2026"), TEXT("Repairs a broken redirector that assets use. Points it to another asset or clears its references"),
					Is(EPjcIssueCategory::Redirectors),
					[this, SelectedRedirectors]() {
						const TArray<int32> Selected = SelectedRedirectors();
						return Selected.Num() == 1 && Redirectors[Selected[0]].State == EPjcRedirectorState::Broken && Redirectors[Selected[0]].UsedBy.Num() > 0;
					},
					[this, SelectedRedirectors]() {
						const TArray<int32> Selected = SelectedRedirectors();
						if (Selected.Num() == 1) RepairRedirector(Selected[0]);
					}, TEXT("Select one broken redirector that assets use"))
			]
			// external files: exclude them by file, extension or folder
			+ SWrapBox::Slot().VAlign(VAlign_Center)
			[
				SNew(SComboButton)
				.Cursor(EMouseCursor::Hand)
				.ComboButtonStyle(&PjcShim::GetComboButtonStyle())
#if ENGINE_MAJOR_VERSION < 5
				.ForegroundColor(FSlateColor::UseForeground())
#endif
				.ToolTip(PjcWidgets::MakeActionToolTip(TEXT("Excludes them by file, extension or folder in Config/DefaultEditor.ini. Clean project never deletes them"), HasSelection, Why))
				.Visibility_Lambda([this]() { return Category == EPjcIssueCategory::External && !bKept ? EVisibility::Visible : EVisibility::Collapsed; })
				.IsEnabled_Lambda(HasSelection)
				.OnGetMenuContent(this, &SPjcTabIssues::MakeExcludeMenu)
				.ButtonContent()
				[
					Label("ProjectCleaner.Menu.Exclude", TEXT("Exclude"), FSlateColor::UseForeground())
				]
			]
			+ SWrapBox::Slot().VAlign(VAlign_Center)
			[
				Button("ProjectCleaner.Menu.Delete", TEXT("Delete all\u2026"), TEXT("Deletes every empty folder"), Is(EPjcIssueCategory::Empty),
					[this]() { return AllRows.Num() > 0; }, [this]() { DeleteRows(AllRows); }, TEXT("No empty folders"))
			]
			+ SWrapBox::Slot().VAlign(VAlign_Center)
			[
				Button("ProjectCleaner.Menu.Explorer", TEXT("Show in Explorer"), TEXT("Opens the folder of the selected file"), ExplorerHere, HasSelection, [this]() {
					const TArray<FRowPtr> Selected = GetSelected();
					if (Selected.Num() > 0) UPjcSubsystem::OpenPathInFileExplorer(FPaths::GetPath(Selected[0]->Id));
				})
			]
			// the selection, or what selecting is for
			+ SWrapBox::Slot().VAlign(VAlign_Center).Padding(FMargin {4.0f, 0.0f, 0.0f, 0.0f})
			[
				SNew(STextBlock)
				.Text(this, &SPjcTabIssues::GetSelectionText)
				.ColorAndOpacity_Lambda([this]() { return GetSelected().Num() > 0 ? FSlateColor::UseForeground() : FSlateColor::UseSubduedForeground(); })
			]
		];
	// clang-format on
}

FText SPjcTabIssues::GetTitle() const {
	switch (Category) {
		case EPjcIssueCategory::Redirectors : return FText::FromString(TEXT("Redirectors"));
		case EPjcIssueCategory::External :	  return FText::FromString(TEXT("External files"));
		case EPjcIssueCategory::Corrupted :	  return FText::FromString(TEXT("Corrupted files"));
		case EPjcIssueCategory::Empty :		  return FText::FromString(TEXT("Empty folders"));
		case EPjcIssueCategory::Review :	  return FText::FromString(TEXT("Assets to review"));
		case EPjcIssueCategory::Failed :	  return FText::FromString(TEXT("Delete failed"));
	}
	return FText::GetEmpty();
}

FText SPjcTabIssues::GetDescription() const {
	switch (Category) {
		case EPjcIssueCategory::Redirectors :
			return FText::FromString(TEXT("Redirectors in your project. Fix resaves assets that use the old path and deletes the redirectors."));
		case EPjcIssueCategory::External :
			{
				const TCHAR* Kept = TEXT("Files in engine folders, staged folders or exclusions, or named in source or config. ")
					TEXT("The plugin never deletes them.");
				const TCHAR* ToReview
					= TEXT("These files are not assets. The engine and the project do not use them. ") TEXT("Review them before you delete them.");
				return FText::FromString(bKept ? Kept : ToReview);
			}
		case EPjcIssueCategory::Corrupted :
			if (bKept) return FText::FromString(TEXT("Asset files that are not broken, but cannot be read here. The plugin never deletes them."));
			return FText::FromString(TEXT("Asset files the engine cannot load. The plugin can only delete them."));
		case EPjcIssueCategory::Empty : return FText::FromString(TEXT("Folders without assets or files. Moved assets often leave them."));
		case EPjcIssueCategory::Review :
			return FText::FromString(TEXT("Possibly used assets. Clean project keeps them until you mark them unused or exclude them."));
		case EPjcIssueCategory::Failed :
			return FText::FromString(TEXT("Unused assets that could not be deleted. ")
										 TEXT("The list is cleared by the next delete or an editor restart."));
	}
	return FText::GetEmpty();
}

void SPjcTabIssues::UpdateSelected() {
	SelectedRows.Reset();
	if (!ListView.IsValid() || ListView->GetNumItemsSelected() == 0) return;

	for (const auto& Row : Rows) {
		if (ListView->IsItemSelected(Row)) SelectedRows.Add(Row);
	}
}

FText SPjcTabIssues::GetSelectionText() const {
	if (AllRows.Num() == 0) return FText::GetEmpty();

	const TArray<FRowPtr>& Selected = GetSelected();
	if (Selected.Num() == 0) {
		// what selecting is for
		if (Category == EPjcIssueCategory::Review)
			return FText::FromString(
				bMarked ? TEXT("Select assets to remove their mark or inspect") : TEXT("Select assets to mark unused, exclude or inspect")
			);
		if (Category == EPjcIssueCategory::Failed) return FText::FromString(TEXT("Select assets to force delete or inspect"));
		if (Category == EPjcIssueCategory::Redirectors) return FText::FromString(TEXT("Select redirectors to fix"));
		if (Category == EPjcIssueCategory::Empty) return FText::FromString(TEXT("Select folders to delete"));
		if (bKept) return FText::FromString(TEXT("Never deleted"));

		return FText::FromString(
			Category == EPjcIssueCategory::External ? TEXT("Select files to delete or exclude") : TEXT("Select files to delete")
		);
	}

	int64 Size = 0;
	for (const auto& Row : Selected) {
		Size += FMath::Max<int64>(Row->Size, 0);
	}
	const FString SelectedText = FString::Printf(TEXT("%s selected"), *PjcFormat::Count(Selected.Num()));
	return FText::FromString(Size > 0 ? SelectedText + TEXT(" \u00B7 ") + PjcFormat::Size(Size) : SelectedText);
}

void SPjcTabIssues::FixRedirectors(const TArray<int32>& Indices) {
	if (Indices.Num() == 0) return;
	if (UPjcSubsystem::GetModuleAssetRegistry().Get().IsLoadingAssets()) {
		PjcProblems::Show(PjcProblems::MakeLoading(TEXT("Issues")));
		return;
	}

	static bool bAddRedirects = true;
	static bool bDeleteEmptyFolders = true;
	// what the options decide: the redirectors deleted and kept, the assets resaved
	struct FPlan
	{
		TArray<int32> Delete;
		TArray<int32> Kept;
		int32 NumNamed = 0;
		TArray<FName> Users;
	};
	const auto MakePlan = [this, Indices]() {
		FPlan Plan;
		TSet<FName> Gone;
		for (const int32 Index : Indices) {
			const FPjcRedirectorInfo& Info = Redirectors[Index];
			const bool bNamed = Info.CanFix() && Info.State == EPjcRedirectorState::NamedInFiles;
			Plan.NumNamed += bNamed ? 1 : 0;
			if (Info.CanFix() && (!bNamed || bAddRedirects)) {
				Plan.Delete.Add(Index);
				Gone.Add(Info.Asset.PackageName);
			}
			else {
				Plan.Kept.Add(Index);
			}
		}
		TSet<FName> Users;
		for (const int32 Index : Plan.Delete) {
			for (const FName User : Redirectors[Index].UsedBy) {
				if (!Gone.Contains(User)) Users.Add(User);
			}
		}
		Plan.Users = Users.Array();
		return Plan;
	};
	// a redirector: its name and the real asset at the end of its chain, then the folders
	const auto RedirectorRow = [this](const int32 Index) {
		const FPjcRedirectorInfo& Info = Redirectors[Index];
		FPjcWindowRow Row;
		Row.Name = FPackageName::GetShortName(Info.Asset.PackageName);
		Row.Detail = PjcIssueFolder(Info.Asset.PackageName);
		if (!Info.FinalTarget.IsNone()) {
			Row.Name += TEXT(" \u2192 ") + FPackageName::GetShortName(Info.FinalTarget);
			Row.Detail += TEXT(" \u2192 ") + PjcIssueFolder(Info.FinalTarget);
		}
		Row.Side = PjcIssueStateText(Info.State);
		if (Info.Via.Num() > 0) Row.ToolTip = TEXT("Through ") + PjcFormat::Plural(Info.Via.Num(), TEXT("redirector"));
		return Row;
	};

	const bool bTeam = UPjcSubsystem::ProjectHasVersionControl();
	bool bShowUsers = false;
	bool bShowDeleted = false;
	int32 Repair = INDEX_NONE;
	const auto Build = [&]() {
		const FPlan Plan = MakePlan();
		const int32 Num = Plan.Delete.Num();
		FPjcWindowView View;
		View.Title = TEXT("Issues");
		View.Icon = Num > 0 ? TEXT("Link") : TEXT("Issues");
		View.Color = Num > 0 ? TEXT("Link") : TEXT("Yellow");
		View.Heading = Num > 0 ? TEXT("Fix ") + PjcFormat::Plural(Num, TEXT("redirector")) : FString {TEXT("No redirector can be fixed now")};
		View.Text = Num > 0 ? TEXT("A redirector is a link that stays at the old path when an asset moves.") : TEXT("The reasons are below.");

		if (Plan.Users.Num() > 0) {
			const TCHAR* Saved = Plan.Users.Num() == 1 ? TEXT(" is saved with the new path") : TEXT(" are saved with the new path");
			const FString Label = PjcFormat::Plural(Plan.Users.Num(), TEXT("asset")) + Saved;
			const TSharedRef<SWidget> Users = SNew(SPjcAssetList).Assets(SPjcAssetList::FindAssets(Plan.Users));
			View.Parts.Add({SPjcWindow::MakeFold(Label, FString {}, Users, bShowUsers)});
		}
		if (Num > 0) {
			TArray<FPjcWindowRow> DeletedRows;
			for (const int32 Index : Plan.Delete) {
				FPjcWindowRow Row = RedirectorRow(Index);
				if (Redirectors[Index].State == EPjcRedirectorState::NamedInFiles) Row.Detail = Redirectors[Index].KeptBy;
				DeletedRows.Add(MoveTemp(Row));
			}
			const FString Label = PjcFormat::Plural(Num, TEXT("redirector")) + (Num == 1 ? TEXT(" is deleted") : TEXT(" are deleted"));
			const TCHAR* NotUsed = Num == 1 ? TEXT("nothing uses it") : TEXT("nothing uses them");
			const FString Side = Plan.Users.Num() == 0 && Plan.NumNamed == 0 ? NotUsed : TEXT("");
			View.Parts.Add({SPjcWindow::MakeFold(Label, Side, SNew(SPjcRowList).Rows(DeletedRows), bShowDeleted)});
		}
		if (Plan.Kept.Num() > 0) {
			TArray<FPjcWindowRow> KeptRows;
			for (const int32 Index : Plan.Kept) {
				const FPjcRedirectorInfo& Info = Redirectors[Index];
				FPjcWindowRow Row = RedirectorRow(Index);
				Row.DetailColor = TEXT("Yellow");
				Row.Detail = Info.KeptBy;
				if (Info.State == EPjcRedirectorState::Broken) {
					const FString Users = PjcIssuePlural(Info.UsedBy.Num(), TEXT("asset uses"), TEXT("assets use"));
					const FString Target = FPackageName::GetShortName(Info.FinalTarget);
					Row.Detail = FString::Printf(TEXT("Its asset %s is missing, and %s it"), *Target, *Users);
					Row.DetailColor = TEXT("Red");
					Row.Button = TEXT("Repair\u2026");
					Row.OnButton = [&Repair, Index]() {
						Repair = Index;
						SPjcWindow::Cancel();
					};
				}
				KeptRows.Add(MoveTemp(Row));
			}
			const FString Label = PjcFormat::Plural(KeptRows.Num(), TEXT("redirector")) + (KeptRows.Num() == 1 ? TEXT(" stays") : TEXT(" stay"));
			View.Parts.Add({PjcWidgets::MakeCardTitle(Label)});
			View.Parts.Add({SNew(SPjcRowList).Rows(KeptRows), true});
		}

		if (Plan.NumNamed > 0) {
			const TCHAR* Label = Plan.NumNamed == 1 ? TEXT("Keep the old path working for code and settings")
													: TEXT("Keep the old paths working for code and settings");
			const FString ToolTip = TEXT("Adds ") + PjcFormat::Plural(Plan.NumNamed, TEXT("redirect")) + TEXT(" to Config/DefaultEngine.ini");
			View.Parts.Add({SPjcWindow::MakeCheck(Label, ToolTip, bAddRedirects)});
		}
		if (Num > 0) {
			View.Parts.Add({SPjcWindow::MakeCheck(
				TEXT("Delete folders that become empty"), TEXT("Only folders that held these redirectors"), bDeleteEmptyFolders
			)});
		}
		if (bTeam && Num > 0) {
			const TCHAR* Team = TEXT("Ask your team to check in first. Work that is not checked in can still use the old paths.");
			View.Parts.Add({SPjcWindow::MakeNote(Team, TEXT("ProjectCleaner.Color.Yellow"), View.Width)});
		}
		View.SetRestoreFooter();
		PjcIssueButton(View, TEXT("Cancel"), EPjcWindowButton::Plain);
		PjcIssueButton(View, Num > 0 ? View.Heading : FString {TEXT("Fix")}, EPjcWindowButton::Main, Num > 0);
		return View;
	};
	const int32 Clicked = SPjcWindow::ShowLive(Build);
	if (Repair != INDEX_NONE) {
		RepairRedirector(Repair);
		return;
	}
	if (Clicked != 1) return;

	const FPlan Plan = MakePlan();
	if (Plan.Delete.Num() == 0 || !SaveFirst(Plan.Users)) return;

	TArray<FAssetData> Assets;
	for (const int32 Index : Plan.Delete) {
		Assets.Add(Redirectors[Index].Asset);
	}
	FPjcRedirectorFixOptions Options;
	Options.bAddRedirects = bAddRedirects;
	Options.bDeleteEmptyFolders = bDeleteEmptyFolders;
	ShowFixResult(UPjcSubsystem::FixRedirectorsWithReport(Assets, true, Options));
}

void SPjcTabIssues::RepairRedirector(const int32 Index) {
	if (!Redirectors.IsValidIndex(Index)) return;
	if (UPjcSubsystem::GetModuleAssetRegistry().Get().IsLoadingAssets()) {
		PjcProblems::Show(PjcProblems::MakeLoading(TEXT("Issues")));
		return;
	}

	// a copy: fixing scans again and builds the list anew
	const FPjcRedirectorInfo Info = Redirectors[Index];
	const FString Name = FPackageName::GetShortName(Info.Asset.PackageName);
	const FString TargetName = FPackageName::GetShortName(Info.FinalTarget);
	// the users load it only as an asset of the type the missing one had
	UClass* TargetClass = UPjcSubsystem::GetRedirectorTargetClass(Info.Asset);
	// an asset with the same name elsewhere: often where the missing one went
	FAssetData Suggestion;
	for (const FAssetData& Asset : UPjcSubsystem::GetScanResult().Assets) {
		if (Asset.AssetName.ToString() != TargetName || Asset.PackageName == Info.FinalTarget) continue;

		const UClass* Class = Asset.GetClass();
		if (TargetClass && (!Class || !Class->IsChildOf(TargetClass))) continue;

		Suggestion = Asset;
		break;
	}

	int32 Choice = 0;
	FAssetData Picked;
	const auto Build = [&]() {
		const int32 NumUsers = Info.UsedBy.Num();
		const FString Users = PjcFormat::Plural(NumUsers, TEXT("asset")) + (NumUsers == 1 ? TEXT(" still uses") : TEXT(" still use"));
		FPjcWindowView View;
		View.Title = TEXT("Issues");
		View.Icon = TEXT("Link");
		View.Color = TEXT("Red");
		View.Heading = TargetName + TEXT(" is missing");
		View.Text = FString::Printf(TEXT("%s it, through the redirector %s."), *Users, *Name);
		View.Parts.Add({SNew(SPjcAssetList).Assets(SPjcAssetList::FindAssets(Info.UsedBy)).NumVisible(4).CanOpen(true), true});

		// an asset picker of its type, and an asset with the same name to take at once
		const TSharedRef<SVerticalBox> Picker = SNew(SVerticalBox).IsEnabled(Choice == 0);
		// clang-format off
		Picker->AddSlot().AutoHeight().HAlign(HAlign_Left)
		[
			SNew(SBox).WidthOverride(320.0f)
			[
				SNew(SObjectPropertyEntryBox)
				.AllowedClass(TargetClass ? TargetClass : UObject::StaticClass())
				.ObjectPath(Picked.IsValid() ? PjcShim::GetObjectPathString(Picked) : FString {})
				.AllowClear(false)
				.DisplayThumbnail(false)
				.OnObjectChanged_Lambda([&Picked](const FAssetData& Asset) {
					Picked = Asset;
					SPjcWindow::Refresh();
				})
			]
		];
		// clang-format on
		if (Suggestion.IsValid() && Suggestion.PackageName != Picked.PackageName) {
			const FString SameName = FString::Printf(TEXT("Same name: %s"), *Suggestion.PackageName.ToString().Mid(1));
			// clang-format off
			Picker->AddSlot().AutoHeight().HAlign(HAlign_Left).Padding(FMargin {0.0f, 6.0f, 0.0f, 0.0f})
			[
				SNew(SButton)
				.ButtonStyle(&FCoreStyle::Get().GetWidgetStyle<FButtonStyle>("NoBorder"))
				.ContentPadding(FMargin {0.0f})
				.Cursor(EMouseCursor::Hand)
				.ToolTip(PjcWidgets::MakeToolTip(FText::FromString(TEXT("Click to choose this asset"))))
				.OnClicked_Lambda([&Picked, &Suggestion]() {
					Picked = Suggestion;
					SPjcWindow::Refresh();
					return FReply::Handled();
				})
				[
					SNew(STextBlock).Text(FText::FromString(SameName)).ColorAndOpacity(PjcWidgets::GetColor("ProjectCleaner.Color.Link"))
				]
			];
			// clang-format on
		}
		const FString Type = TargetClass ? TEXT("An asset of the same type: ") + TargetClass->GetName() : FString {TEXT("Its type is not known")};
		const FString Both = NumUsers == 1 ? TEXT("The asset loses its link to ") : TEXT("The assets lose their link to ");
		// clang-format off
		View.Parts.Add({
			SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight()
			[
				SPjcWindow::MakeChoice(TEXT("Use another asset instead"), Type, Choice, 0)
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(FMargin {22.0f, 6.0f, 0.0f, 12.0f})
			[
				Picker
			]
			+ SVerticalBox::Slot().AutoHeight()
			[
				SPjcWindow::MakeChoice(TEXT("Remove the reference"), TEXT("It already loads empty"), Choice, 1)
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(FMargin {22.0f, 2.0f, 0.0f, 0.0f})
			[
				SNew(STextBlock).Text(FText::FromString(Both + TargetName + TEXT("."))).ColorAndOpacity(FSlateColor::UseSubduedForeground())
			]
		});
		// clang-format on
		if (UPjcSubsystem::ProjectHasVersionControl()) {
			View.FooterIcon = TEXT("Reset");
			View.FooterColor = TEXT("Ok");
			View.FooterText = TEXT("Or restore it from version control");
			View.FooterToolTip = FString::Printf(TEXT("Restore %s, then fix the redirector"), *Info.FinalTarget.ToString());
		}
		PjcIssueButton(View, TEXT("Cancel"), EPjcWindowButton::Plain);
		if (Choice == 0) {
			PjcIssueButton(View, TEXT("Replace"), EPjcWindowButton::Main, Picked.IsValid());
		}
		else {
			PjcIssueButton(View, NumUsers == 1 ? TEXT("Remove reference") : TEXT("Remove references"), EPjcWindowButton::Danger);
		}
		return View;
	};
	if (SPjcWindow::ShowLive(Build) != 1 || !SaveFirst(Info.UsedBy)) return;

	FPjcRedirectorFixOptions Options;
	Options.bDeleteEmptyFolders = true;
	if (Choice == 0) {
		const FString Error = UPjcSubsystem::RepointRedirector(Info.Asset, Picked);
		if (!Error.IsEmpty()) {
			PjcProblems::Show(PjcProblems::MakeNotRepaired(Name, Error));
			return;
		}
	}
	else {
		Options.bClearBroken = true;
	}
	ShowFixResult(UPjcSubsystem::FixRedirectorsWithReport({Info.Asset}, true, Options));
}

void SPjcTabIssues::ShowFixResult(const FPjcRedirectorFixResult& Result) {
	FixKept = Result.Kept;
	FixKeptHints = Result.KeptHints;
	FixKeptRevisionControl = Result.KeptRevisionControl;
	SPjcScanBar::ScanProject();

	const int32 NumDeleted = Result.Deleted.Num();
	if (Result.Kept.Num() == 0) {
		FString Text = TEXT("Fixed ") + PjcIssuePlural(NumDeleted, TEXT("redirector")) + TEXT(" \u00B7 resaved ")
			+ PjcIssuePlural(Result.NumResaved, TEXT("asset"));
		if (Result.NumRedirects > 0) {
			Text += TEXT(" \u00B7 ") + PjcIssuePlural(Result.NumRedirects, TEXT("redirect")) + TEXT(" added to Config/DefaultEngine.ini");
		}
		if (Result.NumFoldersDeleted > 0) {
			Text += TEXT(" \u00B7 ") + PjcIssuePlural(Result.NumFoldersDeleted, TEXT("empty folder")) + TEXT(" deleted");
		}
		UPjcSubsystem::ShowNotification(Text, SNotificationItem::CS_Success, 4.0f);
		return;
	}

	SPjcWindow::Show(PjcProblems::MakeRedirectorsKept(Result));
}

bool SPjcTabIssues::SaveFirst(const TArray<FName>& Packages) {
	TArray<UPackage*> Dirty;
	for (const FName Name : Packages) {
		UPackage* Package = FindPackage(nullptr, *Name.ToString());
		if (Package && Package->IsDirty()) Dirty.Add(Package);
	}
	if (Dirty.Num() == 0) return true;

	TArray<FName> Names;
	for (const UPackage* Package : Dirty) Names.Add(Package->GetFName());
	const bool bOne = Dirty.Num() == 1;
	FPjcWindowView View;
	View.Title = TEXT("Issues");
	View.Icon = TEXT("Save");
	View.Color = TEXT("Yellow");
	View.Heading = TEXT("Save ") + PjcFormat::Plural(Dirty.Num(), TEXT("asset")) + TEXT(" first");
	View.Text = bOne ? TEXT("The fix must change it, but it has unsaved work.") : TEXT("The fix must change them, but they have unsaved work.");
	View.Parts.Add({SNew(SPjcAssetList).Assets(SPjcAssetList::FindAssets(Names)), true});
	PjcIssueButton(View, TEXT("Cancel"), EPjcWindowButton::Plain);
	PjcIssueButton(View, TEXT("Save and fix"), EPjcWindowButton::Main);
	if (SPjcWindow::Show(View) != 1) return false;

	return FEditorFileUtils::PromptForCheckoutAndSave(Dirty, false, false) == FEditorFileUtils::PR_Success;
}

void SPjcTabIssues::RebuildFilters() {
	if (!FilterPills.IsValid()) return;

	FilterPills->Clear();
	FilterKeys.Reset();
	const FPjcScanResult& Result = UPjcSubsystem::GetScanResult();
	// a filter: All (empty key) or one value; picked ones in their color, the others grey while one is picked
	const auto AddPill = [this](const FString& Key, const FString& Label, const FString& ToolTip, const FLinearColor& Color, const int32 Num) {
		if (!Key.IsEmpty()) {
			FilterKeys.Add(Key);
		}
		FPjcFilterPill Pill;
		Pill.Label = Label;
		Pill.ToolTip = ToolTip;
		Pill.More = Key.IsEmpty() ? TEXT("Click to show every item") : TEXT("Click to show them. Click more to add them");
		Pill.Color = Color;
		Pill.Num = Num;
		Pill.bAll = Key.IsEmpty();
		Pill.IsOn = [this, Key]() {
			return Key.IsEmpty() ? Filters.Num() == 0 && !bMarked : Filters.Contains(Key);
		};
		Pill.OnClick = [this, Key]() {
			OnFilterClicked(Key);
		};
		FilterPills->AddPill(Pill);
	};
	const FLinearColor Accent = PjcWidgets::GetColor("ProjectCleaner.Color.Accent");

	if (Category == EPjcIssueCategory::Failed && FailedCauses.Num() > 0) {
		FilterPills->AddHeading(TEXT("CAUSE FILTERS"), TEXT("Filters by reason the delete failed"));
		AddPill(FString {}, TEXT("All"), TEXT("All assets that could not be deleted"), Accent, GetCount(EPjcIssueCategory::Failed));
		struct FCausePill
		{
			EPjcFailedCause Cause;
			FString Name;
			FString ToolTip;
			FName Color;
		};
		TArray<FCausePill> Causes;
		for (const auto& Pair : FailedCauses) {
			FCausePill& Pill = Causes.AddDefaulted_GetRef();
			Pill.Cause = Pair.Key;
			PjcIssueCauseInfo(Pill.Cause, Pill.Name, Pill.ToolTip, Pill.Color);
		}
		Causes.Sort([](const FCausePill& A, const FCausePill& B) {
			return A.Name < B.Name;
		});
		for (const FCausePill& Pill : Causes) {
			AddPill(PjcIssueKey(Pill.Cause), Pill.Name, Pill.ToolTip, PjcWidgets::GetColor(Pill.Color), FailedCauses[Pill.Cause]);
		}
	}

	const int32 NumMarked = Result.MarkedUnusedRoots.Num();
	if (Category == EPjcIssueCategory::Review && (NumReview > 0 || NumMarked > 0)) {
		FilterPills->AddHeading(TEXT("REASON FILTERS"), TEXT("Filters by reason for review"));
		AddPill(FString {}, TEXT("All"), TEXT("Every asset to review"), Accent, NumReview);
		TArray<EPjcUsageReason> Reasons;
		ReviewReasons.GenerateKeyArray(Reasons);
		Reasons.Sort([](const EPjcUsageReason A, const EPjcUsageReason B) {
			return FString {PjcIssueReviewName(A)} < PjcIssueReviewName(B);
		});
		for (const EPjcUsageReason Reason : Reasons) {
			const bool bCue = Reason == EPjcUsageReason::GameplayCueNotFired;
			const FLinearColor Color = PjcWidgets::GetColor(bCue ? "ProjectCleaner.Color.Reason.GameplayCue" : "ProjectCleaner.Color.Review");
			AddPill(PjcIssueKey(Reason), PjcIssueReviewName(Reason), FString {}, Color, ReviewReasons[Reason]);
		}
		if (NumMarked > 0) {
			// decided ones apart from the ones to decide, as the Loaded filter of the Inspector
			FilterPills->AddLine();
			FPjcFilterPill Pill;
			Pill.Label = TEXT("Marked unused");
			// clang-format off
			Pill.ToolTip = TEXT("Assets you marked unused. Clean project deletes them and the assets that only they use. ")
				TEXT("Saved to Config/DefaultEditor.ini for the team.");
			// clang-format on
			Pill.More = TEXT("Click to list them and remove marks");
			Pill.Color = PjcWidgets::GetColor("ProjectCleaner.Color.Red");
			Pill.Num = NumMarked;
			Pill.IsOn = [this]() {
				return bMarked;
			};
			Pill.OnClick = [this]() {
				bMarked = true;
				Filters.Reset();
				RebuildRows();
				RebuildList();
			};
			FilterPills->AddPill(Pill);
		}
	}
	else if (Category == EPjcIssueCategory::Redirectors && Redirectors.Num() > 0) {
		FilterPills->AddHeading(TEXT("STATUS FILTERS"), TEXT("What each redirector needs"));
		AddPill(FString {}, TEXT("All"), TEXT("Every redirector"), Accent, Redirectors.Num());
		const TPair<EPjcRedirectorState, FName> States[] = {
		  TPair<EPjcRedirectorState, FName> {		 EPjcRedirectorState::InUse,		 FName {TEXT("ProjectCleaner.Color.Yellow")}},
		  TPair<EPjcRedirectorState, FName> { EPjcRedirectorState::UsedByUnused,		 FName {TEXT("ProjectCleaner.Color.Editor")}},
		  TPair<EPjcRedirectorState, FName> { EPjcRedirectorState::NamedInFiles,  FName {TEXT("ProjectCleaner.Color.Reason.Source")}},
		  TPair<EPjcRedirectorState, FName> {  EPjcRedirectorState::UsedOutside, FName {TEXT("ProjectCleaner.Color.Reason.Outside")}},
		  TPair<EPjcRedirectorState, FName> {EPjcRedirectorState::NotReferenced,		  FName {TEXT("ProjectCleaner.Color.Muted")}},
		  TPair<EPjcRedirectorState, FName> { EPjcRedirectorState::TargetUnused,		 FName {TEXT("ProjectCleaner.Color.Editor")}},
		  TPair<EPjcRedirectorState, FName> {		EPjcRedirectorState::Broken,			FName {TEXT("ProjectCleaner.Color.Red")}},
		};
		for (const auto& State : States) {
			const int32 Num = Redirectors
								  .FilterByPredicate([&State](const FPjcRedirectorInfo& Info) {
									  return Info.State == State.Key;
								  })
								  .Num();
			if (Num == 0) continue;
			const FString Name = PjcIssues::GetStateName(State.Key);
			AddPill(PjcIssueKey(State.Key), Name, PjcIssues::GetStateDescription(State.Key), PjcWidgets::GetColor(State.Value), Num);
		}
	}
	else if (Category == EPjcIssueCategory::External || (Category == EPjcIssueCategory::Corrupted && Result.FilesCorruptedKept.Num() > 0)) {
		// to review or kept: two lists with their own actions
		FilterPills->AddHeading(TEXT("STATUS FILTERS"), TEXT("Files you can delete, or files the plugin never deletes"));
		const auto AddMode = [this](const bool bKeptMode, const TCHAR* Label, const TCHAR* ToolTip, const FName Color, const int32 Num) {
			FPjcFilterPill Pill;
			Pill.Label = Label;
			Pill.ToolTip = ToolTip;
			Pill.Color = PjcWidgets::GetColor(Color);
			Pill.Num = Num;
			Pill.IsOn = [this, bKeptMode]() {
				return bKept == bKeptMode;
			};
			Pill.OnClick = [this, bKeptMode]() {
				ShowCategory(Category, bKeptMode);
			};
			FilterPills->AddPill(Pill);
		};
		if (Category == EPjcIssueCategory::Corrupted) {
			const TCHAR* KeptTip = TEXT("Not broken, but not readable here");
			AddMode(false, TEXT("Broken"), TEXT("The engine cannot read them"), TEXT("ProjectCleaner.Color.Red"), Result.FilesCorrupted.Num());
			AddMode(true, TEXT("Kept"), KeptTip, TEXT("ProjectCleaner.Color.Ok"), Result.FilesCorruptedKept.Num());
			return;
		}
		AddMode(
			false,
			TEXT("To review"),
			TEXT("These files are not assets. The engine and the project do not use them. Review them before you delete them."),
			TEXT("ProjectCleaner.Color.Yellow"),
			Result.FilesExternal.Num()
		);
		AddMode(
			true,
			TEXT("Kept"),
			TEXT("Files in engine folders, staged folders or exclusions, or named in source or config. The plugin never deletes them"),
			TEXT("ProjectCleaner.Color.Ok"),
			Result.FilesExternalKept.Num()
		);
		if (bKept && Result.FilesExternalKept.Num() > 0) {
			TMap<FString, int32> ByReason;
			for (const auto& Reason : Result.FilesExternalKeptReasons) {
				ByReason.FindOrAdd(Reason)++;
			}
			ByReason.ValueSort([](const int32 A, const int32 B) {
				return A > B;
			});
			FilterPills->AddHeading(TEXT("KEPT BY"), TEXT("Filters by reason the files are kept"));
			AddPill(FString {}, TEXT("All"), TEXT("Every kept file"), Accent, Result.FilesExternalKept.Num());
			for (const auto& Pair : ByReason) {
				AddPill(Pair.Key, Pair.Key, FString {}, PjcWidgets::GetColor("ProjectCleaner.Color.Muted"), Pair.Value);
			}
		}
	}
}

void SPjcTabIssues::OnFilterClicked(const FString& Key) {
	bMarked = false;
	// All: every item; a value: added to the picked ones, or taken off; every value picked is All again
	if (Key.IsEmpty()) {
		Filters.Reset();
	}
	else {
		SPjcFilterPills::Toggle(Filters, Key, FilterKeys);
	}
	RebuildRows();
	RebuildList();
}

void SPjcTabIssues::OnSort(EColumnSortPriority::Type Priority, const FName& Column, EColumnSortMode::Type Mode) {
	const TArray<FColumn> Columns = GetColumns();
	const int32 Index = Columns.IndexOfByPredicate([&Column](const FColumn& Each) {
		return Each.Id == Column;
	});
	if (Index == INDEX_NONE) return;

	// a new column starts with the biggest sizes and counts, names a to z
	if (Index != SortColumn) {
		const bool bNumber = Columns[Index].SortBy != ESortBy::Text;
		Mode = bNumber ? EColumnSortMode::Descending : EColumnSortMode::Ascending;
	}
	SortColumn = Index;
	SortMode = Mode;
	ApplyFilter();
}

TSharedPtr<SWidget> SPjcTabIssues::OnContextMenu() {
	const TArray<FRowPtr> Selected = GetSelected();
	if (Selected.Num() == 0) return nullptr;

	// the toolbar's actions for the selection
	FMenuBuilder Menu {true, nullptr};
	const FString DeleteLabel = FString::Printf(TEXT("Delete\u2026 (%s)"), *PjcFormat::Count(Selected.Num()));
	switch (Category) {
		case EPjcIssueCategory::Review :
			if (bMarked) {
				PjcWidgets::AddMenuEntry(
					Menu, EPjcMenuIcon::Include, TEXT("Remove mark"), TEXT("Removes the mark. They move back to Assets to review"), [this]() {
						RemoveMarks(GetSelected());
					}
				);
			}
			else {
				PjcWidgets::AddMenuEntry(
					Menu,
					EPjcMenuIcon::None,
					TEXT("Mark unused"),
					TEXT("Marks them unused. Clean project deletes them and the assets that only they use"),
					[this]() {
						MarkAssetsUnused(GetSelected());
					}
				);
				PjcWidgets::AddMenuEntry(
					Menu, EPjcMenuIcon::Exclude, TEXT("Exclude"), TEXT("Adds them to the exclusions. Clean project never deletes them"), [this]() {
						KeepAssets(GetSelected());
					}
				);
			}
			PjcWidgets::AddMenuEntry(
				Menu, EPjcMenuIcon::Inspect, TEXT("Inspect"), TEXT("Shows the reason in the Inspector"), Selected.Num() == 1, [this]() {
					const TArray<FRowPtr> Picked = GetSelected();
					if (Picked.Num() == 1) PjcTabs::Inspect(TabManager, Picked[0]->Package);
				}
			);
			break;
		case EPjcIssueCategory::Failed :
			PjcWidgets::AddMenuEntry(
				Menu,
				EPjcMenuIcon::Delete,
				TEXT("Force delete\u2026"),
				TEXT("Uses the engine's Force Delete. Not for assets that version control keeps"),
				CanForceDelete(Selected),
				[this]() {
					ForceDeleteRows(GetSelected());
				}
			);
			PjcWidgets::AddMenuEntry(
				Menu, EPjcMenuIcon::Inspect, TEXT("Inspect"), TEXT("Shows what uses it and what it uses"), Selected.Num() == 1, [this]() {
					const TArray<FRowPtr> Picked = GetSelected();
					if (Picked.Num() == 1) PjcTabs::Inspect(TabManager, Picked[0]->Package);
				}
			);
			PjcWidgets::AddMenuEntry(Menu, EPjcMenuIcon::Browse, TEXT("Browse"), TEXT("Shows the selection in the Content Browser"), [this]() {
				BrowseRows(GetSelected());
			});
			break;
		case EPjcIssueCategory::Redirectors :
			{
				TArray<int32> Indices;
				for (const auto& Row : Selected) {
					if (Row->Redirector != INDEX_NONE) Indices.Add(Row->Redirector);
				}
				const bool bCanFix = Indices.ContainsByPredicate([this](const int32 Index) {
					return Redirectors[Index].CanFix();
				});
				const FString FixLabel = FString::Printf(TEXT("Fix\u2026 (%s)"), *PjcFormat::Count(Indices.Num()));
				PjcWidgets::AddMenuEntry(Menu, EPjcMenuIcon::None, FixLabel, TEXT("Fixes the selected redirectors"), bCanFix, [this, Indices]() {
					FixRedirectors(Indices);
				});
				const bool bBroken = Indices.Num() == 1 && Redirectors[Indices[0]].State == EPjcRedirectorState::Broken;
				const bool bCanRepair = bBroken && Redirectors[Indices[0]].UsedBy.Num() > 0;
				const TCHAR* RepairTip = TEXT("Points the broken redirector to another asset, or clears its references");
				PjcWidgets::AddMenuEntry(Menu, EPjcMenuIcon::None, TEXT("Repair\u2026"), RepairTip, bCanRepair, [this, Indices]() {
					RepairRedirector(Indices[0]);
				});
			}
			break;
		case EPjcIssueCategory::External :
			if (!bKept) {
				PjcWidgets::AddMenuEntry(Menu, EPjcMenuIcon::Delete, DeleteLabel, TEXT("Deletes the selection from disk"), [this]() {
					DeleteRows(GetSelected());
				});
				Menu.AddSeparator();
				AddExcludeEntries(Menu);
				Menu.AddSeparator();
			}
			PjcWidgets::AddMenuEntry(Menu, EPjcMenuIcon::Explorer, TEXT("Show in Explorer"), TEXT("Opens the folder of the file"), [this]() {
				const TArray<FRowPtr> Picked = GetSelected();
				if (Picked.Num() > 0) UPjcSubsystem::OpenPathInFileExplorer(FPaths::GetPath(Picked[0]->Id));
			});
			break;
		case EPjcIssueCategory::Corrupted :
			if (!bKept) {
				PjcWidgets::AddMenuEntry(Menu, EPjcMenuIcon::Delete, DeleteLabel, TEXT("Deletes the selection from disk"), [this]() {
					DeleteRows(GetSelected());
				});
			}
			PjcWidgets::AddMenuEntry(Menu, EPjcMenuIcon::Explorer, TEXT("Show in Explorer"), TEXT("Opens the folder of the file"), [this]() {
				const TArray<FRowPtr> Picked = GetSelected();
				if (Picked.Num() > 0) UPjcSubsystem::OpenPathInFileExplorer(FPaths::GetPath(Picked[0]->Id));
			});
			break;
		case EPjcIssueCategory::Empty :
			PjcWidgets::AddMenuEntry(Menu, EPjcMenuIcon::Delete, DeleteLabel, TEXT("Deletes the selected empty folders"), [this]() {
				DeleteRows(GetSelected());
			});
			break;
	}
	return PjcWidgets::MakeMenu(Menu);
}

FReply SPjcTabIssues::OnListKeyDown(const FGeometry& Geometry, const FKeyEvent& KeyEvent) {
	if (KeyEvent.GetKey() != EKeys::Delete || GetSelected().Num() == 0) return FReply::Unhandled();

	if ((HasKept() && !bKept) || Category == EPjcIssueCategory::Empty) {
		DeleteRows(GetSelected());
		return FReply::Handled();
	}
	return FReply::Unhandled();
}

bool SPjcTabIssues::CanForceDelete(const TArray<FRowPtr>& InRows) {
	return InRows.ContainsByPredicate([](const FRowPtr& Row) {
		return Row->bCanForceDelete;
	});
}

void SPjcTabIssues::ForceDeleteRows(const TArray<FRowPtr>& InRows) {
	TArray<FName> Packages;
	for (const auto& Row : InRows) {
		if (Row->bCanForceDelete) Packages.Add(Row->Package);
	}
	// asks first, then scans again: the list is rebuilt
	if (Packages.Num() > 0) PjcActions::ForceDelete(Packages, true, true);
}

void SPjcTabIssues::BrowseRows(const TArray<FRowPtr>& InRows) {
	const FPjcScanResult& Result = UPjcSubsystem::GetScanResult();
	TArray<FAssetData> Assets;
	for (const auto& Row : InRows) {
		if (Result.Assets.IsValidIndex(Row->Asset)) Assets.Add(Result.Assets[Row->Asset]);
	}
	if (Assets.Num() > 0) {
		UPjcSubsystem::GetModuleContentBrowser().Get().SyncBrowserToAssets(Assets);
	}
}

void SPjcTabIssues::DeleteRows(const TArray<FRowPtr>& InRows) {
	// a new scan rebuilds the rows
	const bool bFolders = Category == EPjcIssueCategory::Empty;
	TArray<FString> Paths;
	for (const auto& Row : InRows) {
		Paths.Add(Row->Id);
	}
	if (Paths.Num() == 0) return;

	// the editor does not report changed packaging settings or files on disk: the newest results say what may go
	const bool bOutdated = SPjcScanBar::NeedsRescan();
	if (!PjcActions::ResultsAreCurrent() || (!bOutdated && !SPjcScanBar::ScanProject())) return;

	const FPjcScanResult& Result = UPjcSubsystem::GetScanResult();
	Paths.RemoveAll([&Result](const FString& Path) {
		return !Result.FilesExternal.Contains(Path) && !Result.FilesCorrupted.Contains(Path) && !Result.FoldersEmpty.Contains(Path);
	});
	if (Paths.Num() == 0 || !SPjcDeleteDialog::ConfirmFiles(Paths, bFolders)) return;

	TMap<FString, FPjcKept> Kept;
	const int32 NumDeleted = bFolders ? UPjcSubsystem::DeleteFolders(Paths) : UPjcSubsystem::DeleteFiles(Paths, &Kept);
	for (const auto& Path : Paths) {
		const bool bExists = bFolders ? FPaths::DirectoryExists(Path) : FPaths::FileExists(Path);
		if (bExists && !Kept.Contains(Path)) Kept.Add(Path).Cause = EPjcKeptCause::FileInUse;
	}
	SPjcScanBar::ScanProject();
	if (Kept.Num() > 0) {
		PjcProblems::Show(PjcProblems::MakeFilesKept(NumDeleted, Kept, bFolders));
		return;
	}
	const FString What = PjcFormat::Plural(Paths.Num(), bFolders ? TEXT("folder") : TEXT("file"));
	UPjcSubsystem::ShowNotification(TEXT("Deleted ") + What, SNotificationItem::CS_Success, 4.0f);
}

void SPjcTabIssues::KeepAssets(const TArray<FRowPtr>& InRows) {
	const FPjcScanResult& Result = UPjcSubsystem::GetScanResult();
	TArray<FString> Assets;
	for (const auto& Row : InRows) {
		if (Result.Assets.IsValidIndex(Row->Asset)) {
			Assets.Add(PjcShim::GetObjectPathString(Result.Assets[Row->Asset]));
		}
	}
	if (Assets.Num() == 0) return;

	const TCHAR* Plural = Assets.Num() == 1 ? TEXT("") : TEXT("s");
	PjcActions::Exclude({}, {}, Assets, FString::Printf(TEXT("Kept %s asset%s"), *PjcFormat::Count(Assets.Num()), Plural));
}

void SPjcTabIssues::RemoveMarks(const TArray<FRowPtr>& InRows) {
	TArray<FName> Packages;
	for (const auto& Row : InRows) {
		Packages.Add(Row->Package);
	}
	PjcActions::RemoveMarks(Packages);
}

void SPjcTabIssues::MarkAssetsUnused(const TArray<FRowPtr>& InRows) {
	TArray<FName> Packages;
	for (const auto& Row : InRows) {
		Packages.Add(Row->Package);
	}
	if (Packages.Num() > 0) {
		PjcActions::MarkUnused(Packages);
	}
}

TSharedRef<SWidget> SPjcTabIssues::MakeExcludeMenu() {
	FMenuBuilder Menu {true, nullptr};
	AddExcludeEntries(Menu);
	return PjcWidgets::MakeMenu(Menu);
}

void SPjcTabIssues::AddExcludeEntries(FMenuBuilder& Menu) {
	TArray<FString> Files;
	TSet<FString> Extensions;
	TSet<FString> Folders;
	for (const auto& Row : GetSelected()) {
		Files.Add(Row->Id);
		Extensions.Add(FPaths::GetExtension(Row->Id).ToLower());
		Folders.Add(UPjcSubsystem::PathConvertToRelative(FPaths::GetPath(Row->Id)));
	}
	TArray<FString> ExtensionList = Extensions.Array();
	TArray<FString> FolderList = Folders.Array();
	FolderList.RemoveAll([](const FString& Folder) {
		return !Folder.StartsWith(TEXT("/"));
	});
	TArray<FString> Dotted;
	for (const auto& Extension : ExtensionList) {
		Dotted.Add(TEXT(".") + Extension);
	}

	const FString FilesLabel = FString::Printf(TEXT("Exclude files (%s)"), *PjcFormat::Count(Files.Num()));
	const FString FilesWhat = FString::Printf(TEXT("%s file%s"), *PjcFormat::Count(Files.Num()), Files.Num() == 1 ? TEXT("") : TEXT("s"));
	PjcWidgets::AddMenuEntry(Menu, EPjcMenuIcon::Exclude, FilesLabel, TEXT("Excludes the selected files"), [this, Files, FilesWhat]() {
		ExcludeFiles(Files, {}, {}, FilesWhat);
	});
	const FString DottedText = FString::Join(Dotted, TEXT(" "));
	const FString ExtensionLabel = TEXT("Exclude extension ") + DottedText;
	PjcWidgets::AddMenuEntry(
		Menu, EPjcMenuIcon::Exclude, ExtensionLabel, TEXT("Excludes every file with the extension"), [this, ExtensionList, DottedText]() {
			ExcludeFiles({}, ExtensionList, {}, TEXT("extension ") + DottedText);
		}
	);
	const FString FoldersText = PjcFormat::Plural(FolderList.Num(), TEXT("folder"));
	const FString FirstFolder = FolderList.Num() == 1 ? FPaths::GetCleanFilename(FolderList[0]) : FString {};
	const FString ExcludeLabel = FolderList.Num() == 1 ? TEXT("Exclude folder ") + FirstFolder : TEXT("Exclude ") + FoldersText;
	const FString FolderWhat = FolderList.Num() == 1 ? FolderList[0] : FoldersText;
	const TCHAR* FolderTip = TEXT("Excludes every file in the folder of the selection");
	PjcWidgets::AddMenuEntry(Menu, EPjcMenuIcon::Exclude, ExcludeLabel, FolderTip, FolderList.Num() > 0, [this, FolderList, FolderWhat]() {
		ExcludeFiles({}, {}, FolderList, FolderWhat);
	});
}

void SPjcTabIssues::ExcludeFiles(
	const TArray<FString>& Files,
	const TArray<FString>& Extensions,
	const TArray<FString>& Folders,
	const FString& What
) {
	UPjcFileExcludeSettings* Settings = GetMutableDefault<UPjcFileExcludeSettings>();
	const FString ProjectDir = UPjcSubsystem::PathNormalize(FPaths::ConvertRelativePathToFull(FPaths::ProjectDir())) + TEXT("/");
	for (const auto& File : Files) {
		// relative to the project, like the settings picker
		FString Relative = UPjcSubsystem::PathNormalize(File);
		Relative.RemoveFromStart(ProjectDir);
		if (!Settings->ExcludedFiles.ContainsByPredicate([&Relative](const FFilePath& Path) {
				return Path.FilePath == Relative;
			})) {
			FFilePath Path;
			Path.FilePath = Relative;
			Settings->ExcludedFiles.Add(Path);
		}
	}
	for (const auto& Extension : Extensions) {
		Settings->ExcludedExtensions.AddUnique(Extension);
	}
	for (const auto& Folder : Folders) {
		if (!Settings->ExcludedFolders.ContainsByPredicate([&Folder](const FDirectoryPath& Path) {
				return Path.Path == Folder;
			})) {
			Settings->ExcludedFolders.Add(FDirectoryPath {Folder});
		}
	}
	PjcShim::UpdateDefaultConfigFile(Settings);

	const FString Note = TEXT("Excluded ") + What + TEXT(" \u00B7 saved to Config/DefaultEditor.ini");
	UPjcSubsystem::ShowNotification(Note, SNotificationItem::CS_Success, 4.0f);
	SPjcScanBar::ScanProject();
}
