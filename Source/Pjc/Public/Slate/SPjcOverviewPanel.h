// Copyright Ashot Barkhudaryan. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "PjcOverview.h"
#include "Slate/PjcWidgets.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/SBoxPanel.h"

class FTabManager;
class SBox;
class SToolTip;
struct FPjcCookInfo;
enum class EPjcAssetSet : uint8;

DECLARE_DELEGATE_TwoParams(FPjcOnShowSet, const EPjcAssetSet /* Set */, const EPjcUsageReason /* Reason, None for all */);
DECLARE_DELEGATE_RetVal_TwoParams(bool, FPjcIsSetShown, const EPjcAssetSet /* Set */, const EPjcUsageReason /* Reason, None for all */);

/**
 * What the scan found for the whole project, compact, for the side column of Assets: the assets by status, Unused first
 * (a row opens its list, the reasons under Used open with its arrow), the issues found and, with a cook, what it shipped.
 */
class SPjcOverviewPanel final : public SCompoundWidget
{
  public:

	SLATE_BEGIN_ARGS(SPjcOverviewPanel) {}
	// Tabs the issues link to (none in tests)
	SLATE_ARGUMENT(TSharedPtr<FTabManager>, TabManager)
	// Shows a list of Assets, only the assets of one reason when given
	SLATE_EVENT(FPjcOnShowSet, OnShowSet)
	// Whether Assets shows that list now: its row is marked
	SLATE_EVENT(FPjcIsSetShown, IsSetShown)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	virtual ~SPjcOverviewPanel() override;

	// Order of the reasons: 0 by number of assets, then 1 Dependencies, 2 Other
	static int32 GetReasonRank(const EPjcUsageReason Reason);

	// Name, explanation and color of a usage reason as the tools show it (Assets uses it for its Used list)
	static void GetReasonInfo(const EPjcUsageReason Reason, FString& OutName, FString& OutToolTip, FLinearColor& OutColor);

  private:

	// One cooked platform: when, and what it shipped of the scan (unset when its asset registry could not be read)
	struct FCook
	{
		FString Platform;
		FString File;
		FDateTime Time;
		TOptional<FPjcOverview::FShipped> Shipped;
	};

	struct FRow
	{
		FString Name;
		TOptional<FLinearColor> Swatch;
		FString Number;

		FSlateColor NumberColor = FSlateColor::UseForeground();

		FString Size;
		TSharedPtr<SToolTip> ToolTip;

		// A button when bound, marked while IsOn is true
		FSimpleDelegate OnClick;
		TAttribute<bool> IsOn = false;

		// Under another row: smaller, more to the right
		bool bInner = false;

		// Opens another tab: an arrow in place of the size
		bool bLink = false;

		// Shows or hides the rows under it
		FSimpleDelegate OnFold;
		bool bOpen = false;
	};

	void OnScanFinished();

	void Rebuild();

	TSharedRef<SWidget> MakeStatus();

	// Why used: a small row per reason under Used, Dependencies and Other last
	void AddReasonRows(const TSharedRef<SVerticalBox>& Rows);

	TSharedRef<SWidget> MakeIssues();

	// Empty without a cook
	TSharedRef<SWidget> MakeShipped();

	TSharedRef<SWidget> MakeCookRow(const int32 Index);

	TSharedRef<SWidget> MakeCookNumbers(const FCook& Cook) const;

	// Whether the numbers of the cook are up to date, with the reason
	static bool GetCookState(const FCook& Cook, FString& OutState, FString& OutToolTip);

	// Heading with a value on the right, its rows under them
	static TSharedRef<SWidget> MakeCard(const FString& Title, const TSharedRef<SWidget>& Value, const TSharedRef<SWidget>& Content);

	static TSharedRef<SWidget> MakeRow(const FRow& Row);

	static void AddRow(const TSharedRef<SVerticalBox>& Rows, const FRow& Row);

	// "Nov 5, 22:18" in local time, "Nov 5, 2026, 22:18" with the year
	static FString FormatCookTime(const FDateTime& UtcTime, const bool bWithYear);

	// "9 days ago"
	static FString FormatAgo(const FDateTime& UtcTime);

	FDelegateHandle ScanFinishedHandle;
	TWeakPtr<FTabManager> TabManager;
	FPjcOnShowSet OnShowSet;
	FPjcIsSetShown IsSetShown;

	TSharedPtr<SBox> Body;
	FPjcOverview Overview;

	// Newest first; the one shown below the list
	TArray<FCook> Cooks;
	int32 SelectedCook = 0;

	// The reasons under Used are shown
	bool bReasonsOpen = false;
};
