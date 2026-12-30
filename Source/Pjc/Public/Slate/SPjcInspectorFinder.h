// Copyright Ashot Barkhudaryan. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "PjcScanResult.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/Views/SListView.h"

struct FPjcInspectorContext;
class SPjcClassBar;
class SPjcFilterPills;
class SSearchBox;

// Asset of the list
struct FPjcInspectorRow
{
	FAssetData Asset;
	FString Name;
	FString Path;
	FName ClassName;
	FString ClassLabel;
	FLinearColor Color = FLinearColor::White;
	EPjcAssetStatus Status = EPjcAssetStatus::Used;
};

/**
 * The left side of the Inspector: status and class filters, then the scanned assets with their previews. A click shows the asset.
 */
class SPjcInspectorFinder final : public SCompoundWidget
{
  public:

	SLATE_BEGIN_ARGS(SPjcInspectorFinder) {}
	SLATE_ARGUMENT(TSharedPtr<FPjcInspectorContext>, Context)
	SLATE_EVENT(FSimpleDelegate, OnUnloadAll)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	// The assets of the last scan
	void Rebuild();

	// Filters again: what is loaded changed
	void ApplyFilter();

	// Selects the asset the Inspector shows
	void Reveal();

	int32 GetNumRows() const {
		return Rows.Num();
	}

  private:

	using FRowPtr = TSharedPtr<FPjcInspectorRow>;

	enum class EStatusFilter : uint8
	{
		All,
		Used,
		EditorOnly,
		Review,
		Unused,
		// not a status: the assets the Inspector loaded to read where references are set
		Loaded,
	};

	TSharedRef<SWidget> MakeFilters();

	TSharedRef<SWidget> MakeList();

	// Status filters as pills, each with how many assets the search leaves of it
	void RebuildPills(const TMap<EStatusFilter, int32>& Counts);

	// The class filter: lists what its classes leave of the rows status and search kept
	void FilterClasses();

	void ClearFilters();

	TSharedRef<ITableRow> OnGenerateRow(FRowPtr Row, const TSharedRef<STableViewBase>& Table);

	TSharedPtr<SWidget> OnContextMenu();

	TSharedPtr<FPjcInspectorContext> Context;
	FSimpleDelegate OnUnloadAll;

	TArray<FRowPtr> All;

	// Rows that pass status and search, before the class filter
	TArray<FRowPtr> Base;
	TArray<FRowPtr> Rows;
	FString Search;
	EStatusFilter Status = EStatusFilter::All;

	TSharedPtr<SPjcFilterPills> Pills;
	TSharedPtr<SPjcClassBar> Classes;
	TSharedPtr<SSearchBox> SearchBox;
	TSharedPtr<SListView<FRowPtr>> List;
};
