// Copyright Ashot Barkhudaryan. All Rights Reserved.

#include "Slate/SPjcTabIssues.h"
#include "FileHelpers.h"
#include "Slate/PjcActions.h"
#include "ContentBrowserModule.h"
#include "IContentBrowserSingleton.h"
#include "Slate/PjcTabs.h"
#include "Slate/PjcWidgets.h"
#include "Slate/SPjcDialog.h"
#include "Slate/SPjcFixWindow.h"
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
				OutName = TEXT("Revision control");
				OutToolTip
					= TEXT("Checked out by someone else, not at the latest revision, or used by such an asset. Force delete cannot remove them.");
				OutColor = TEXT("ProjectCleaner.Color.Yellow");
				break;
			case EPjcFailedCause::Referenced :
				OutName = TEXT("Referenced");
				OutToolTip = TEXT("Referenced by another saved asset. Force delete breaks this reference.");
				OutColor = TEXT("ProjectCleaner.Color.Link");
				break;
			case EPjcFailedCause::Memory :
				OutName = TEXT("Held in memory");
				OutToolTip = TEXT("Still in use by the editor. Force delete clears these references.");
				OutColor = TEXT("ProjectCleaner.Color.Red");
				break;
			default :
				OutName = TEXT("Other");
				OutToolTip = TEXT("Not deleted by the editor. See the Output Log.");
				OutColor = TEXT("ProjectCleaner.Color.Gray");
				break;
		}
	}

	// Why the last delete kept an asset, for the Delete failed list: the cause (its filter), the reason and what to do
	EPjcFailedCause PjcIssueFailedCause(const FName Package, const FString& Holder, FString& OutReason, FString& OutToDo) {
		OutReason = Holder.Left(1).ToUpper() + Holder.Mid(1);
		if (UPjcSubsystem::GetLastCleanupBlocked().Contains(Package)) {
			if (Holder.StartsWith(TEXT("checked out"))) {
				OutToDo = TEXT("Wait until it is checked in, then clean again");
			}
			else if (Holder.StartsWith(TEXT("not at the latest"))) {
				OutToDo = TEXT("Sync to latest revision, then clean again");
			}
			else if (Holder.StartsWith(TEXT("used by "))) {
				// "used by SM_Ramp, which revision control keeps"
				FString User = Holder.Mid(8);
				int32 Comma = INDEX_NONE;
				if (User.FindChar(TEXT(','), Comma)) User = User.Left(Comma);
				OutToDo = TEXT("Deleted together with ") + User;
			}
			else {
				OutToDo = TEXT("Check its state in revision control");
			}
			return EPjcFailedCause::VersionControl;
		}
		if (Holder.StartsWith(TEXT("referenced by "))) {
			OutToDo = TEXT("Inspect what references it, or use Force delete");
			return EPjcFailedCause::Referenced;
		}
		if (Holder.StartsWith(TEXT("could not")) || Holder.StartsWith(TEXT("the editor refused"))) {
			OutToDo = TEXT("See the Output Log, or use Force delete");
			return EPjcFailedCause::Other;
		}
		// "in memory by <object>" from the delete, else what holds it
		OutReason = (Holder.StartsWith(TEXT("in memory by ")) ? TEXT("Held ") : TEXT("Held by ")) + Holder;
		OutToDo = TEXT("Close editors that use it and clean again, or use Force delete");
		return EPjcFailedCause::Memory;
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

	FPjcFixStat PjcIssueStat(const int32 Num, const TCHAR* Label, const TCHAR* Color) {
		FPjcFixStat Stat;
		Stat.Num = Num;
		Stat.Label = Label;
		Stat.Color = Color;
		return Stat;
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
						.Style(&PjcShim::GetCheckBoxStyle())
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
		const bool bOutside = bCue && RootUsage->Detail.Contains(TEXT("outside"));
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
		FString Detail = RootUsage ? RootUsage->Detail : FString {};
		int32 Comma = INDEX_NONE;
		if (bCue && Detail.FindChar(TEXT(','), Comma)) {
			Detail.LeftInline(Comma);
		}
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
	SAssignNew(FilterBox, SVerticalBox);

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
							.Visibility_Lambda([this]() { return bHasFilters ? EVisibility::Visible : EVisibility::Collapsed; })
							+ SVerticalBox::Slot().AutoHeight().Padding(FMargin {6.0f, 0.0f, 6.0f, 8.0f})
							[
								SNew(SBox).HeightOverride(1.0f)
								[
									SNew(SImage).Image(FCoreStyle::Get().GetBrush("WhiteBrush")).ColorAndOpacity(PjcWidgets::GetColor("ProjectCleaner.Color.Line"))
								]
							]
							+ SVerticalBox::Slot().AutoHeight()
							[
								FilterBox.ToSharedRef()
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
				const TMap<FName, FString>& Kept = UPjcSubsystem::GetLastCleanupKept();
				for (int32 Index = 0; Index < Result.Assets.Num() && Kept.Num() > 0; ++Index) {
					const FAssetData& Asset = Result.Assets[Index];
					const FString* Holder = Kept.Find(Asset.PackageName);
					if (!Holder) continue;

					FString Reason;
					FString ToDo;
					const EPjcFailedCause Cause = PjcIssueFailedCause(Asset.PackageName, *Holder, Reason, ToDo);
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
					Row->Size = Result.GetSize(Asset.PackageName);
					Row->Cells = {Reason, ToDo, PjcFormat::Size(Row->Size)};
					Row->CellColors = {Color, TEXT("ProjectCleaner.Color.Gray"), NAME_None};
					Row->ToolTip = Row->Id + TEXT("\n") + Reason + TEXT("\n") + ToDo;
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
					Row->Tag = bBlocked ? TEXT("BLOCKED: REVISION CONTROL") : TEXT("FIX FAILED");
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
				Row.Cells = {PjcFormat::Size(Row.Size), TEXT("Asset Registry cannot read it")};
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
			.Style(&PjcShim::GetCheckBoxStyle())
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
	.OnContextMenuOpening(this, &SPjcTabIssues::OnContextMenu)
	.OnKeyDownHandler(this, &SPjcTabIssues::OnListKeyDown)
	.OnGenerateRow_Lambda([Ids, Mono, Right](FRowPtr Row, const TSharedRef<STableViewBase>& Table) -> TSharedRef<ITableRow> {
		return SNew(SPjcIssueRowWidget, Table).Row(Row).Columns(Ids).MonoColumns(Mono).RightColumns(Right);
	});
	// clang-format on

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
				.ToolTip(PjcWidgets::MakeToolTip(
					TEXT("Force delete"), PjcActions::GetForceDeleteWarning(), TEXT("Not for assets that revision control keeps.")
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

TArray<SPjcTabIssues::FRowPtr> SPjcTabIssues::GetSelected() const {
	TArray<FRowPtr> Selected;
	if (!ListView.IsValid()) return Selected;

	for (const auto& Row : Rows) {
		if (ListView->IsItemSelected(Row)) {
			Selected.Add(Row);
		}
	}
	return Selected;
}

FText SPjcTabIssues::GetSelectionText() const {
	if (AllRows.Num() == 0) return FText::GetEmpty();

	const TArray<FRowPtr> Selected = GetSelected();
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
		UPjcSubsystem::ShowNotification(TEXT("Asset Registry is still loading. Fix again when it has finished"), SNotificationItem::CS_Fail, 4.0f);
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
	// a redirector: its name, the real asset at the end of its chain, the folders, its state
	const auto RedirectorRow = [this](const int32 Index) {
		const FPjcRedirectorInfo& Info = Redirectors[Index];
		FPjcFixRow Row;
		Row.Name = FPackageName::GetShortName(Info.Asset.PackageName);
		Row.Target = Info.FinalTarget.IsNone() ? FString {} : FPackageName::GetShortName(Info.FinalTarget);
		Row.bTargetMissing = !Info.bTargetExists;
		const FString To = Info.FinalTarget.IsNone() ? FString {} : TEXT(" \u2192 ") + PjcIssueFolder(Info.FinalTarget);
		const FString Through = Info.Via.Num() > 0 ? TEXT(" \u00B7 through ") + PjcIssuePlural(Info.Via.Num(), TEXT("redirector")) : FString {};
		Row.Detail = PjcIssueFolder(Info.Asset.PackageName) + To + Through;
		Row.Pill = PjcIssues::GetStateName(Info.State);
		Row.PillColor = PjcIssueStateColor(Info.State);
		return Row;
	};

	const bool bTeam = UPjcSubsystem::ProjectHasVersionControl();
	const auto Build = [this, MakePlan, RedirectorRow, bTeam]() {
		const FPlan Plan = MakePlan();
		const int32 Num = Plan.Delete.Num();
		const int32 NumRedirects = bAddRedirects ? Plan.NumNamed : 0;
		FPjcFixView View;
		View.Title = Num > 0 ? TEXT("Fix ") + PjcIssuePlural(Num, TEXT("redirector")) : FString {TEXT("Fix redirectors")};
		if (Num == 0) {
			View.Lead = TEXT("None of them can be fixed safely. See the reasons below.");
		}
		else if (Plan.Users.Num() > 0) {
			const FString Which = Num == 1 ? FString {TEXT("the redirector")} : TEXT("the ") + PjcIssuePlural(Num, TEXT("redirector"));
			const FString Resaved = PjcIssuePlural(Plan.Users.Num(), TEXT("asset"));
			View.Lead = FString::Printf(TEXT("Resaves %s so they point to the real asset, then deletes %s."), *Resaved, *Which);
		}
		else {
			View.Lead = Num == 1 ? TEXT("Not referenced. Fix deletes it.") : TEXT("Not referenced. Fix deletes them.");
		}
		View.Stats.Add(PjcIssueStat(Num, TEXT("deleted"), TEXT("ProjectCleaner.Color.Text")));
		View.Stats.Add(PjcIssueStat(Plan.Users.Num(), TEXT("resaved"), TEXT("ProjectCleaner.Color.Link")));
		if (NumRedirects > 0) {
			View.Stats.Add(PjcIssueStat(NumRedirects, TEXT("redirects added"), TEXT("ProjectCleaner.Color.Reason.Source")));
		}
		View.Stats.Add(PjcIssueStat(Plan.Kept.Num(), TEXT("kept"), TEXT("ProjectCleaner.Color.Yellow")));

		if (Num > 0) {
			FPjcFixSection& Section = View.Sections.AddDefaulted_GetRef();
			Section.Title = TEXT("Redirectors deleted");
			Section.Color = TEXT("ProjectCleaner.Color.Text");
			for (const int32 Index : Plan.Delete) {
				FPjcFixRow Row = RedirectorRow(Index);
				if (Redirectors[Index].State == EPjcRedirectorState::NamedInFiles) {
					Row.Detail = Redirectors[Index].KeptBy + TEXT(" \u00B7 a redirect keeps that path working");
					Row.DetailColor = TEXT("ProjectCleaner.Color.Reason.Source");
				}
				Section.Rows.Add(MoveTemp(Row));
			}
		}
		if (Plan.Users.Num() > 0) {
			FPjcFixSection& Section = View.Sections.AddDefaulted_GetRef();
			Section.Title = TEXT("Assets resaved");
			Section.Color = TEXT("ProjectCleaner.Color.Link");
			for (const FName User : Plan.Users) {
				FPjcFixRow& Row = Section.Rows.AddDefaulted_GetRef();
				Row.Name = FPackageName::GetShortName(User);
				Row.Detail = PjcIssueFolder(User);
				TArray<FString> Uses;
				for (const int32 Index : Plan.Delete) {
					if (Redirectors[Index].UsedBy.Contains(User)) Uses.Add(FPackageName::GetShortName(Redirectors[Index].Asset.PackageName));
				}
				Row.Side = TEXT("uses ") + FString::Join(Uses, TEXT(", "));
				const UPackage* Package = FindPackage(nullptr, *User.ToString());
				Row.bUnsaved = Package && Package->IsDirty();
			}
		}
		if (Plan.Kept.Num() > 0) {
			FPjcFixSection& Section = View.Sections.AddDefaulted_GetRef();
			Section.Title = TEXT("Kept");
			Section.Color = TEXT("ProjectCleaner.Color.Yellow");
			for (const int32 Index : Plan.Kept) {
				const FPjcRedirectorInfo& Info = Redirectors[Index];
				FPjcFixRow Row = RedirectorRow(Index);
				Row.DetailColor = TEXT("ProjectCleaner.Color.Yellow");
				if (Info.State == EPjcRedirectorState::NamedInFiles) {
					Row.Detail = Info.KeptBy + TEXT(". Deleting it breaks that file");
				}
				else if (Info.State == EPjcRedirectorState::UsedOutside) {
					Row.Detail = Info.KeptBy + TEXT(". Fix cannot resave it");
				}
				else {
					const FString Users = PjcIssuePlural(Info.UsedBy.Num(), TEXT("asset uses"), TEXT("assets use"));
					Row.Detail = FString::Printf(TEXT("%s is missing and %s it"), *Row.Target, *Users);
					Row.DetailColor = TEXT("ProjectCleaner.Color.Red");
					Row.Button = TEXT("Repair\u2026");
					Row.bButtonCloses = true;
					Row.OnButton = [this, Index]() {
						RepairRedirector(Index);
					};
					Section.Note = TEXT(
						"A broken redirector that assets use needs a repair. Repair\u2026 points it to another asset or clears its references."
					);
				}
				Section.Rows.Add(MoveTemp(Row));
			}
		}

		if (Plan.NumNamed > 0) {
			FPjcFixOption& Option = View.Options.AddDefaulted_GetRef();
			Option.Label = TEXT("Keep old paths named in files working");
			const TCHAR* Them = Plan.NumNamed == 1 ? TEXT("it") : TEXT("them");
			const FString Redirects = PjcIssuePlural(Plan.NumNamed, TEXT("redirect"));
			Option.Description = FString::Printf(
				TEXT("Adds %s to Config/DefaultEngine.ini. Then C++, Python or config files that name %s still find the asset."), *Redirects, Them
			);
			Option.Value = &bAddRedirects;
		}
		if (Num > 0) {
			FPjcFixOption& Option = View.Options.AddDefaulted_GetRef();
			Option.Label = TEXT("Delete folders left empty");
			Option.Description = TEXT("Folders that held only the deleted redirectors.");
			Option.Value = &bDeleteEmptyFolders;
		}
		if (bTeam && Num > 0) {
			View.WarningTitle = TEXT("Team projects");
			View.Warning = TEXT("Fix redirectors after everyone has checked in. Unsubmitted work may still use the old paths.");
		}
		View.Confirm = Num > 0 ? TEXT("Fix ") + PjcFormat::Count(Num) : FString {TEXT("Fix")};
		View.bConfirmEnabled = Num > 0;
		return View;
	};
	if (!SPjcFixWindow::Show(TEXT("Fix redirectors"), Build)) return;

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
		UPjcSubsystem::ShowNotification(TEXT("Asset Registry is still loading. Repair again when it has finished"), SNotificationItem::CS_Fail, 4.0f);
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

	const TSharedRef<int32> Choice = MakeShared<int32>(0);
	const TSharedRef<FAssetData> Picked = MakeShared<FAssetData>();
	const auto Build = [Info, Name, TargetName, TargetClass, Suggestion, Choice, Picked]() {
		const int32 NumUsers = Info.UsedBy.Num();
		const FString Users = PjcIssuePlural(NumUsers, TEXT("asset uses"), TEXT("assets use"));
		FPjcFixView View;
		View.Title = TEXT("Repair ") + Name;
		const FString Folder = PjcIssueFolder(Info.FinalTarget);
		View.Lead = FString::Printf(TEXT("It points to %s (%s), which is missing. %s it. The reference loads empty."), *TargetName, *Folder, *Users);

		FPjcFixSection& Section = View.Sections.AddDefaulted_GetRef();
		Section.Title = TEXT("Used by");
		Section.Color = TEXT("ProjectCleaner.Color.Red");
		for (const FName User : Info.UsedBy) {
			FPjcFixRow& Row = Section.Rows.AddDefaulted_GetRef();
			Row.Name = FPackageName::GetShortName(User);
			Row.Detail = PjcIssueFolder(User);
			Row.Button = TEXT("Open");
			Row.OnButton = [User]() {
				TArray<FAssetData> Assets;
				UPjcSubsystem::GetModuleAssetRegistry().Get().GetAssetsByPackageName(User, Assets);
				if (Assets.Num() > 0) UPjcSubsystem::OpenAssetEditor(Assets[0]);
			};
		}

		// point to another asset: an asset picker of its type, and an asset with the same name to take at once
		const FString PickedPath = Picked->IsValid() ? PjcShim::GetObjectPathString(*Picked) : FString {};
		const TSharedRef<SVerticalBox> Picker = SNew(SVerticalBox);
		// clang-format off
		Picker->AddSlot().AutoHeight().HAlign(HAlign_Left)
		[
			SNew(SBox).WidthOverride(320.0f)
			[
				SNew(SObjectPropertyEntryBox)
				.AllowedClass(TargetClass ? TargetClass : UObject::StaticClass())
				.ObjectPath(PickedPath)
				.AllowClear(false)
				.DisplayThumbnail(false)
				.OnObjectChanged_Lambda([Picked](const FAssetData& Asset) {
					*Picked = Asset;
					SPjcFixWindow::RefreshOpen();
				})
			]
		];
		// clang-format on
		if (Suggestion.IsValid() && Suggestion.PackageName != Picked->PackageName) {
			const FString SuggestionName = Suggestion.AssetName.ToString();
			// clang-format off
			Picker->AddSlot().AutoHeight().Padding(FMargin {0.0f, 6.0f, 0.0f, 0.0f})
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
				[
					SNew(STextBlock).Text(FText::FromString(TEXT("Same name:"))).ColorAndOpacity(FSlateColor::UseSubduedForeground())
				]
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(FMargin {4.0f, 0.0f})
				[
					SNew(SButton)
					.ButtonStyle(&FCoreStyle::Get().GetWidgetStyle<FButtonStyle>("NoBorder"))
					.ContentPadding(FMargin {2.0f, 0.0f})
					.OnClicked_Lambda([Picked, Suggestion]() {
						*Picked = Suggestion;
						SPjcFixWindow::RefreshOpen();
						return FReply::Handled();
					})
					[
						SNew(STextBlock).Text(FText::FromString(SuggestionName)).ColorAndOpacity(PjcWidgets::GetColor("ProjectCleaner.Color.Link"))
					]
				]
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
				[
					SNew(STextBlock).Text(FText::FromString(PjcIssueFolder(Suggestion.PackageName))).ColorAndOpacity(FSlateColor::UseSubduedForeground())
				]
			];
			// clang-format on
		}
		const FString TheUsers = NumUsers == 1 ? FString {TEXT("the asset")} : TEXT("the ") + PjcIssuePlural(NumUsers, TEXT("asset"));
		FPjcFixChoice& Point = View.Choices.AddDefaulted_GetRef();
		Point.Title = TEXT("Point to another asset");
		Point.Description = FString::Printf(TEXT("The redirector points there. Then Fix resaves %s and deletes the redirector."), *TheUsers);
		if (TargetClass) {
			Point.Description += FString::Printf(TEXT(" Only assets of its type (%s) load in its place."), *TargetClass->GetName());
		}
		Point.Extra = Picker;
		FPjcFixChoice& Clear = View.Choices.AddDefaulted_GetRef();
		Clear.Title = TEXT("Clear the references");
		Clear.bDanger = true;
		const TCHAR* Lose = NumUsers == 1 ? TEXT("The asset loses") : TEXT("The assets lose");
		const TCHAR* Them = NumUsers == 1 ? TEXT("it") : TEXT("them");
		Clear.Description = FString::Printf(TEXT("%s the reference. It already loads empty. Fix resaves %s and deletes the redirector."), Lose, Them);
		View.Choice = &Choice.Get();
		View.Tip = FString::Printf(TEXT("Or restore %s from version control. Then fix the redirector as usual."), *Info.FinalTarget.ToString());
		if (*Choice == 0) {
			View.Confirm = TEXT("Point and fix");
			View.bConfirmEnabled = Picked->IsValid();
		}
		else {
			View.Confirm = TEXT("Clear and delete");
			View.bConfirmDanger = true;
		}
		return View;
	};
	if (!SPjcFixWindow::Show(TEXT("Repair redirector"), Build) || !SaveFirst(Info.UsedBy)) return;

	FPjcRedirectorFixOptions Options;
	Options.bDeleteEmptyFolders = true;
	if (*Choice == 0) {
		const FString Error = UPjcSubsystem::RepointRedirector(Info.Asset, *Picked);
		if (!Error.IsEmpty()) {
			UPjcSubsystem::ShowNotification(FString::Printf(TEXT("%s was not repaired: %s"), *Name, *Error), SNotificationItem::CS_Fail, 6.0f);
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

	// what stays, why, and what to do
	const auto Build = [Result, NumDeleted]() {
		const int32 NumKept = Result.Kept.Num();
		FPjcFixView View;
		const FString Fixed = FString::Printf(TEXT("Fixed %s of %s"), *PjcFormat::Count(NumDeleted), *PjcFormat::Count(NumDeleted + NumKept));
		// assets resaved but no redirector deleted: part of the work is done, a fix again finishes it
		View.Title = NumDeleted > 0 ? Fixed : FString {Result.NumResaved > 0 ? TEXT("Partly fixed") : TEXT("Nothing was fixed")};
		const TCHAR* Stay = NumKept == 1 ? TEXT("stays") : TEXT("stay");
		View.Lead = FString::Printf(TEXT("%s %s. Remaining redirectors still work."), *PjcIssuePlural(NumKept, TEXT("redirector")), Stay);
		View.Stats.Add(PjcIssueStat(NumDeleted, TEXT("deleted"), TEXT("ProjectCleaner.Color.Text")));
		View.Stats.Add(PjcIssueStat(Result.NumResaved, TEXT("resaved"), TEXT("ProjectCleaner.Color.Link")));
		if (Result.NumRedirects > 0) {
			View.Stats.Add(PjcIssueStat(Result.NumRedirects, TEXT("redirects added"), TEXT("ProjectCleaner.Color.Reason.Source")));
		}
		View.Stats.Add(PjcIssueStat(NumKept, TEXT("kept"), TEXT("ProjectCleaner.Color.Yellow")));
		FPjcFixSection& Section = View.Sections.AddDefaulted_GetRef();
		Section.Title = TEXT("Kept");
		Section.Color = TEXT("ProjectCleaner.Color.Yellow");
		for (const auto& Pair : Result.Kept) {
			FPjcFixRow& Row = Section.Rows.AddDefaulted_GetRef();
			Row.Name = FPackageName::GetShortName(Pair.Key);
			Row.Detail = Pair.Value;
			Row.DetailColor = TEXT("ProjectCleaner.Color.Yellow");
			Row.Hint = Result.KeptHints.FindRef(Pair.Key);
		}
		View.bCancel = false;
		View.Confirm = TEXT("OK");
		return View;
	};
	SPjcFixWindow::Show(TEXT("Fix redirectors"), Build);
}

bool SPjcTabIssues::SaveFirst(const TArray<FName>& Packages) {
	TArray<UPackage*> Dirty;
	for (const FName Name : Packages) {
		UPackage* Package = FindPackage(nullptr, *Name.ToString());
		if (Package && Package->IsDirty()) Dirty.Add(Package);
	}
	if (Dirty.Num() == 0) return true;

	const auto Build = [Dirty]() {
		FPjcFixView View;
		View.Title = TEXT("Save changes first");
		const TCHAR* Have = Dirty.Num() == 1 ? TEXT("has") : TEXT("have");
		View.Lead = FString::Printf(
			TEXT("%s that Fix resaves %s unsaved changes. Save and fix saves them first. Cancel fixes nothing."),
			*PjcIssuePlural(Dirty.Num(), TEXT("asset")),
			Have
		);
		FPjcFixSection& Section = View.Sections.AddDefaulted_GetRef();
		Section.Title = TEXT("Unsaved");
		Section.Color = TEXT("ProjectCleaner.Color.Yellow");
		for (const UPackage* Package : Dirty) {
			FPjcFixRow& Row = Section.Rows.AddDefaulted_GetRef();
			Row.Name = FPackageName::GetShortName(Package->GetFName());
			Row.Detail = PjcIssueFolder(Package->GetFName());
			Row.bUnsaved = true;
		}
		View.Confirm = TEXT("Save and fix");
		return View;
	};
	if (!SPjcFixWindow::Show(TEXT("Save changes first"), Build)) return false;
	return FEditorFileUtils::PromptForCheckoutAndSave(Dirty, false, false) == FEditorFileUtils::PR_Success;
}

void SPjcTabIssues::RebuildFilters() {
	if (!FilterBox.IsValid()) return;

	FilterBox->ClearChildren();
	FilterKeys.Reset();
	bHasFilters = false;
	const FPjcScanResult& Result = UPjcSubsystem::GetScanResult();
	const auto AddHeading = [this](const TCHAR* Text, const TCHAR* ToolTip) {
		// clang-format off
		FilterBox->AddSlot().AutoHeight().Padding(FMargin {10.0f, 2.0f, 10.0f, 5.0f})
		[
			PjcWidgets::MakeFilterHeading(FText::FromString(Text), FText::FromString(ToolTip))
		];
		// clang-format on
	};
	// a filter: All (empty key) or one value; picked ones in their color, the others grey while one is picked
	const auto AddPill = [this](const FString& Key, const FString& Label, const FString& ToolTip, const FLinearColor& Color, const int32 Num) {
		if (!Key.IsEmpty()) {
			FilterKeys.Add(Key);
		}
		const auto IsOn = [this, Key]() {
			return Key.IsEmpty() ? Filters.Num() == 0 : Filters.Contains(Key);
		};
		const auto IsGrey = [this, Key, IsOn]() {
			return !Key.IsEmpty() && !IsOn() && Filters.Num() > 0;
		};
		const FString More = Key.IsEmpty() ? TEXT("Click to show every item") : TEXT("Click to show them. Click more to add them");
		// clang-format off
		FilterBox->AddSlot().AutoHeight().Padding(FMargin {6.0f, 0.0f, 6.0f, 4.0f})
		[
			PjcWidgets::MakeFilterPill(Label, ToolTip, More, Color, Num, !Key.IsEmpty(), IsOn, IsGrey, [this, Key]() { OnFilterClicked(Key); })
		];
		// clang-format on
	};
	const FLinearColor Accent = PjcWidgets::GetColor("ProjectCleaner.Color.Accent");

	if (Category == EPjcIssueCategory::Failed && FailedCauses.Num() > 0) {
		AddHeading(TEXT("CAUSE FILTERS"), TEXT("Filters by reason the delete failed"));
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
		bHasFilters = true;
	}

	const int32 NumMarked = Result.MarkedUnusedRoots.Num();
	if (Category == EPjcIssueCategory::Review && (NumReview > 0 || NumMarked > 0)) {
		AddHeading(TEXT("REASON FILTERS"), TEXT("Filters by reason for review"));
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
			// clang-format off
			FilterBox->AddSlot().AutoHeight().Padding(FMargin {8.0f, 2.0f, 8.0f, 6.0f})
			[
				SNew(SBox).HeightOverride(1.0f)
				[
					SNew(SImage).Image(FCoreStyle::Get().GetBrush("WhiteBrush")).ColorAndOpacity(PjcWidgets::GetColor("ProjectCleaner.Color.Line"))
				]
			];
			FilterBox->AddSlot().AutoHeight().Padding(FMargin {6.0f, 0.0f, 6.0f, 4.0f})
			[
				PjcWidgets::MakeFilterPill(TEXT("Marked unused"),
					TEXT("Assets you marked unused. Clean project deletes them and the assets that only they use. Saved to Config/DefaultEditor.ini for the team."),
					TEXT("Click to list them and remove marks"), PjcWidgets::GetColor("ProjectCleaner.Color.Red"), NumMarked, true,
					[this]() { return bMarked; }, [this]() { return !bMarked && Filters.Num() > 0; },
					[this]() {
						bMarked = true;
						Filters.Reset();
						RebuildRows();
						RebuildList();
					})
			];
			// clang-format on
		}
		bHasFilters = true;
	}
	else if (Category == EPjcIssueCategory::Redirectors && Redirectors.Num() > 0) {
		AddHeading(TEXT("STATUS FILTERS"), TEXT("What each redirector needs"));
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
		bHasFilters = true;
	}
	else if (Category == EPjcIssueCategory::External || (Category == EPjcIssueCategory::Corrupted && Result.FilesCorruptedKept.Num() > 0)) {
		// to review or kept: two lists with their own actions
		AddHeading(TEXT("STATUS FILTERS"), TEXT("Files you can delete, or files the plugin never deletes"));
		const auto AddMode = [this](const bool bKeptMode, const TCHAR* Label, const TCHAR* ToolTip, const FName Color, const int32 Num) {
			const auto IsOn = [this, bKeptMode]() {
				return bKept == bKeptMode;
			};
			// clang-format off
			FilterBox->AddSlot().AutoHeight().Padding(FMargin {6.0f, 0.0f, 6.0f, 4.0f})
			[
				PjcWidgets::MakeFilterPill(Label, ToolTip, FString {}, PjcWidgets::GetColor(Color), Num, true, IsOn, []() { return false; },
					[this, bKeptMode]() { ShowCategory(Category, bKeptMode); })
			];
			// clang-format on
		};
		if (Category == EPjcIssueCategory::Corrupted) {
			const TCHAR* KeptTip = TEXT("Not broken: Git LFS did not download them, a newer Unreal version saved them, or another program uses them");
			AddMode(false, TEXT("Broken"), TEXT("The engine cannot read them"), TEXT("ProjectCleaner.Color.Red"), Result.FilesCorrupted.Num());
			AddMode(true, TEXT("Kept"), KeptTip, TEXT("ProjectCleaner.Color.Ok"), Result.FilesCorruptedKept.Num());
			bHasFilters = true;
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
			// clang-format off
			FilterBox->AddSlot().AutoHeight().Padding(FMargin {10.0f, 6.0f, 10.0f, 5.0f})
			[
				PjcWidgets::MakeFilterHeading(FText::FromString(TEXT("KEPT BY")), FText::FromString(TEXT("Filters by reason the files are kept")))
			];
			// clang-format on
			AddPill(FString {}, TEXT("All"), TEXT("Every kept file"), Accent, Result.FilesExternalKept.Num());
			for (const auto& Pair : ByReason) {
				AddPill(Pair.Key, Pair.Key, FString {}, PjcWidgets::GetColor("ProjectCleaner.Color.Muted"), Pair.Value);
			}
		}
		bHasFilters = true;
	}
}

void SPjcTabIssues::OnFilterClicked(const FString& Key) {
	bMarked = false;
	// All: every item; a value: added to the picked ones, or taken off; every value picked is All again
	if (Key.IsEmpty()) {
		Filters.Reset();
	}
	else {
		if (Filters.Contains(Key)) {
			Filters.Remove(Key);
		}
		else {
			Filters.Add(Key);
		}
		if (FilterKeys.Num() > 0 && FilterKeys.Difference(Filters).Num() == 0) {
			Filters.Reset();
		}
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
				TEXT("Uses the engine's Force Delete. Not for assets that revision control keeps"),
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
	return Menu.MakeWidget();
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
		return Row->Cause != EPjcFailedCause::VersionControl;
	});
}

void SPjcTabIssues::ForceDeleteRows(const TArray<FRowPtr>& InRows) {
	TArray<FName> Packages;
	for (const auto& Row : InRows) {
		if (Row->Cause != EPjcFailedCause::VersionControl) Packages.Add(Row->Package);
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
	if (InRows.Num() == 0 || !PjcActions::ResultsAreCurrent()) return;

	const bool bFolders = Category == EPjcIssueCategory::Empty;
	TArray<FString> Paths;
	int64 Size = 0;
	FPjcDialogPart List;
	for (const auto& Row : InRows) {
		Paths.Add(Row->Id);
		Size += FMath::Max<int64>(Row->Size, 0);
	}
	List.Table = bFolders ? FPjcTable::MakeFolders(Paths) : FPjcTable::MakeFiles(Paths);
	const FString PathsText = PjcFormat::Count(Paths.Num());
	const FString FilesText = FString::Printf(TEXT("Files \u00B7 %s \u00B7 %s"), *PathsText, *PjcFormat::Size(Size));
	List.Heading = bFolders ? FString::Printf(TEXT("Folders \u00B7 %s"), *PathsText) : FilesText;

	const TCHAR* Noun = bFolders ? TEXT("folder") : TEXT("file");
	const FString What = FString::Printf(TEXT("%s %s%s"), *PjcFormat::Count(Paths.Num()), Noun, Paths.Num() == 1 ? TEXT("") : TEXT("s"));
	const TArray<FPjcDialogPart> DeleteParts {List, SPjcDialog::MakeVersionControlNote()};
	if (!SPjcDialog::Show(TEXT("Delete ") + What, DeleteParts, TEXT("Delete"), TEXT("ProjectCleaner.Color.UnusedFill"))) {
		return;
	}

	TMap<FString, FString> Kept;
	const int32 NumDeleted = bFolders ? UPjcSubsystem::DeleteFolders(Paths) : UPjcSubsystem::DeleteFiles(Paths, &Kept);
	if (NumDeleted == Paths.Num()) {
		UPjcSubsystem::ShowNotification(TEXT("Deleted ") + What, SNotificationItem::CS_Success, 4.0f);
	}
	else if (NumDeleted + Kept.Num() == Paths.Num()) {
		// the rest wait for revision control: checked out by someone else or not at the latest revision
		PjcActions::ShowWarning(
			FString::Printf(
				TEXT("Deleted %s of %s. %s kept by revision control. Sync to latest or wait until they are checked in"),
				*PjcFormat::Count(NumDeleted),
				*What,
				*PjcFormat::Count(Kept.Num())
			)
		);
	}
	else {
		const FString Partly = FString::Printf(TEXT("Deleted %s of %s. See Output Log for the others"), *PjcFormat::Count(NumDeleted), *What);
		UPjcSubsystem::ShowNotificationWithOutputLog(Partly, SNotificationItem::CS_Fail, 6.0f);
	}
	SPjcScanBar::ScanProject();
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
	return Menu.MakeWidget();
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
