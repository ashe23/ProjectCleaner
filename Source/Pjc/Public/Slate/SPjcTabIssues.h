// Copyright Ashot Barkhudaryan. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "PjcIssues.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/Views/SListView.h"

class FMenuBuilder;
struct FPjcRedirectorFixResult;
class FTabManager;
class SPjcFilterPills;
class SBox;
class SHorizontalBox;
class SSearchBox;
class SVerticalBox;

enum class EPjcIssueCategory : uint8
{
	Redirectors,
	External,
	Corrupted,
	Empty,
	// assets the scan is not sure about, listed first
	Review,
	// unused assets the last delete could not remove, listed last
	Failed,
};

// Why the last delete kept an asset
enum class EPjcFailedCause : uint8
{
	None,
	VersionControl,
	Referenced,
	Memory,
	NotTried,
	Other,
};

// Row of an Issues list: the first column is a name with a tag and a muted path, then plain cells
struct FPjcIssueRow
{
	// Package name or absolute path
	FString Id;
	FString Name;
	FString Sub;
	FString Tag;
	FName TagColor;
	FString TagToolTip;
	TArray<FString> Cells;
	TArray<FString> CellSubs;
	TArray<FName> CellColors;
	FString ToolTip;
	int64 Size = -1;

	// Redirectors: assets that use it
	int32 NumUsers = 0;

	// Index into the redirectors
	int32 Redirector = INDEX_NONE;

	// Assets to review: the asset, index into FPjcScanResult::Assets
	FName Package;
	int32 Asset = INDEX_NONE;

	// Why it is listed or kept, as shown
	FString Reason;

	// Delete failed: what force delete may do depends on it
	EPjcFailedCause Cause = EPjcFailedCause::None;
	bool bCanForceDelete = false;
};

/**
 * Issues tool: what the scan found besides unused assets. Assets to review, redirectors, external files, corrupted files,
 * empty folders and the assets the last delete could not remove, each with its list and the actions that fix it.
 */
class SPjcTabIssues final : public SCompoundWidget
{
  public:

	SLATE_BEGIN_ARGS(SPjcTabIssues) {}
	// Tabs it links to (none in tests)
	SLATE_ARGUMENT(TSharedPtr<FTabManager>, TabManager)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	virtual ~SPjcTabIssues() override;

	// Shows a category; for external files the kept ones when asked, for assets to review only one reason when given
	void ShowCategory(const EPjcIssueCategory InCategory, const bool bShowKept = false, const EPjcUsageReason InReason = EPjcUsageReason::None);

	EPjcIssueCategory GetCategory() const {
		return Category;
	}

	int32 GetNumRows() const {
		return Rows.Num();
	}

	const TArray<TSharedPtr<FPjcIssueRow>>& GetRows() const {
		return Rows;
	}

	// Delete failed: rows per cause, before the cause filters
	const TMap<EPjcFailedCause, int32>& GetFailedCauses() const {
		return FailedCauses;
	}

  private:

	using FRowPtr = TSharedPtr<FPjcIssueRow>;

	// What a column sorts by
	enum class ESortBy : uint8
	{
		Text,
		Size,
		Users,
	};

	struct FColumn
	{
		FName Id;
		FString Label;

		// Fixed width, 0 fills with Fill
		float Width = 0.0f;
		float Fill = 1.0f;
		bool bRight = false;
		bool bMono = false;
		FString ToolTip;
		ESortBy SortBy = ESortBy::Text;
	};

	void OnScanFinished();

	void RebuildRows();

	void RebuildList();

	void ApplyFilter();

	// The list, or in its place that nothing was found or that the filters hide every item
	void ShowList();

	// Takes off the filters that match nothing anymore, after a scan or in another category
	void DropOldFilters();

	void ClearFilters();

	// Items of the category in this mode (kept, marked unused), before the filters and the search
	int32 GetTotal() const;

	// Categories with files the plugin never deletes, listed apart
	bool HasKept() const;

	int32 GetCount(const EPjcIssueCategory InCategory) const;

	TArray<FColumn> GetColumns() const;

	TSharedRef<SWidget> MakeCategories();

	TSharedRef<SWidget> MakeHeader();

	// search, the actions of the category with icons, the selection
	TSharedRef<SWidget> MakeToolbar();

	FText GetCountText() const;

	FText GetTitle() const;

	FText GetDescription() const;

	FText GetSelectionText() const;

	const TArray<FRowPtr>& GetSelected() const {
		return SelectedRows;
	}

	// Reads the selection of the list again: the toolbar asks for it many times per frame
	void UpdateSelected();

	// redirectors: fixed, a broken one repaired (pointed to another asset, or its references cleared), and what stays
	void FixRedirectors(const TArray<int32>& Indices);

	void RepairRedirector(const int32 Index);

	void ShowFixResult(const FPjcRedirectorFixResult& Result);

	// Assets with unsaved changes that a fix resaves: saved first when the user agrees. False: nothing is fixed
	static bool SaveFirst(const TArray<FName>& Packages);

	// filters of the category, under the categories: several can be picked
	void RebuildFilters();

	void OnFilterClicked(const FString& Key);

	// sort by a column, right-click menu, Delete key (as Assets)
	void OnSort(EColumnSortPriority::Type Priority, const FName& Column, EColumnSortMode::Type Mode);

	TSharedPtr<SWidget> OnContextMenu();

	FReply OnListKeyDown(const FGeometry& Geometry, const FKeyEvent& KeyEvent);

	void AddExcludeEntries(FMenuBuilder& Menu);

	// files and folders
	void DeleteRows(const TArray<FRowPtr>& InRows);

	TSharedRef<SWidget> MakeExcludeMenu();

	// Assets to review: kept for good (exclusions), deleted, or inspected
	void KeepAssets(const TArray<FRowPtr>& InRows);

	void MarkAssetsUnused(const TArray<FRowPtr>& InRows);

	void RemoveMarks(const TArray<FRowPtr>& InRows);

	// Delete failed: the engine's Force Delete for the rows revision control does not keep, and the rows in the Content Browser
	void ForceDeleteRows(const TArray<FRowPtr>& InRows);

	static bool CanForceDelete(const TArray<FRowPtr>& InRows);

	static void BrowseRows(const TArray<FRowPtr>& InRows);

	// Adds file exclusions to the project settings (DefaultEditor.ini) and scans again
	void ExcludeFiles(const TArray<FString>& Files, const TArray<FString>& Extensions, const TArray<FString>& Folders, const FString& What);

	FDelegateHandle ScanFinishedHandle;
	TWeakPtr<FTabManager> TabManager;

	EPjcIssueCategory Category = EPjcIssueCategory::Redirectors;
	TArray<FPjcRedirectorInfo> Redirectors;

	// Redirectors the last fix kept, and why
	TMap<FName, FString> FixKept;
	TMap<FName, FString> FixKeptHints;

	// of those, the ones revision control keeps
	TSet<FName> FixKeptRevisionControl;

	TArray<FRowPtr> AllRows;
	TArray<FRowPtr> Rows;

	// Of Rows, in their order
	TArray<FRowPtr> SelectedRows;
	FString Search;
	TSharedPtr<SSearchBox> SearchBox;

	// External and corrupted files: kept ones instead of those to delete
	bool bKept = false;

	// Assets to review: the ones marked unused instead of the ones to decide
	bool bMarked = false;

	// Picked filters (reason, state, why kept), none for all
	TSet<FString> Filters;

	// Every filter the category offers: all picked is all
	TSet<FString> FilterKeys;
	TSharedPtr<SPjcFilterPills> FilterPills;

	// Sorted by this column (index), none: as found
	int32 SortColumn = INDEX_NONE;
	EColumnSortMode::Type SortMode = EColumnSortMode::Ascending;

	// Assets to review, and how many of each reason
	int32 NumReview = 0;
	TMap<EPjcUsageReason, int32> ReviewReasons;

	// Delete failed: how many assets each cause keeps
	TMap<EPjcFailedCause, int32> FailedCauses;
	TSharedPtr<SBox> ListBox;
	TSharedPtr<SListView<FRowPtr>> ListView;
};
