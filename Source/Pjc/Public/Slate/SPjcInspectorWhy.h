// Copyright Ashot Barkhudaryan. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "PjcInspector.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/Views/SListView.h"

struct FPjcInspectorContext;
class SBox;

/**
 * Why used: the maps, other primary assets and other sources that bring the asset into the game. The picked one shows its path
 * to the asset, one row for each asset on it. With one source there is only the path.
 */
class SPjcInspectorWhy final : public SCompoundWidget
{
  public:

	SLATE_BEGIN_ARGS(SPjcInspectorWhy) {}
	SLATE_ARGUMENT(TSharedPtr<FPjcInspectorContext>, Context)
	SLATE_ARGUMENT(TArray<FPjcSource>, Sources)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	// Reading found places
	void Refresh() {
		RebuildPath();
	}

	void ShowSource(const int32 Index);

	int32 GetNumSources() const {
		return Sources.Num();
	}

	// Assets of the path that can be read and were not
	TArray<FName> GetUnread() const;

	// How many the tab counts: the primary assets, the other sources only when there is no primary asset
	static int32 Count(const TArray<FPjcSource>& Sources);

  private:

	// A source, or the heading over the sources of one type
	struct FRow
	{
		int32 Source = INDEX_NONE;
		FString Heading;
	};
	using FRowPtr = TSharedPtr<FRow>;

	// Position on the path
	using FStepPtr = TSharedPtr<int32>;

	void RebuildRows();

	void RebuildPath();

	FString GetLabel(const FPjcSource& Source) const;

	TSharedRef<ITableRow> OnGenerateRow(FRowPtr Row, const TSharedRef<STableViewBase>& Table);

	TSharedRef<ITableRow> OnGenerateStep(FStepPtr Step, const TSharedRef<STableViewBase>& Table);

	TSharedPtr<SWidget> OnRowMenu();

	TSharedPtr<SWidget> OnStepMenu();

	TSharedPtr<FPjcInspectorContext> Context;
	TArray<FPjcSource> Sources;
	int32 Picked = 0;
	FString Search;

	TArray<FRowPtr> Rows;
	TSharedPtr<SListView<FRowPtr>> List;
	TArray<FStepPtr> Steps;
	TSharedPtr<SListView<FStepPtr>> StepList;
	TSharedPtr<SBox> PathBox;
};
