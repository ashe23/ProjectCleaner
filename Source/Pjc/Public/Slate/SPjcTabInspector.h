// Copyright Ashot Barkhudaryan. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "PjcInspector.h"
#include "PjcLocations.h"
#include "Slate/PjcInspectorWidgets.h"
#include "Slate/SPjcInspectorFinder.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"

class FTabManager;
class SBox;
class SPjcInspectorList;
class SPjcInspectorWhy;

// What the Inspector shows of an asset
enum class EPjcInspectorView : uint8
{
	None,
	// what brings it into the game, with the path
	WhyUsed,
	// assets that use it directly
	UsedBy,
	// assets that it uses directly
	Needs,
};

/**
 * Inspector tool: the assets on the left, one asset on the right. On top what it is and why it is used or not, then one list:
 * why it is used, what uses it, or what it needs. Where a reference is set is read only when the user asks for it.
 */
class SPjcTabInspector final : public SCompoundWidget
{
  public:

	SLATE_BEGIN_ARGS(SPjcTabInspector) {}
	// Tabs it links to (none in tests)
	SLATE_ARGUMENT(TSharedPtr<FTabManager>, TabManager)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	virtual ~SPjcTabInspector() override;

	virtual bool SupportsKeyboardFocus() const override {
		return true;
	}

	virtual FReply OnKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent) override;

	// Shows the asset, after the scan when none is done yet
	void Inspect(const FName Package);

	// One of the lists. Nothing when the asset has no such list
	void ShowView(const EPjcInspectorView InView);

	FName GetFocus() const {
		return Context->Focus;
	}

	const FPjcInspectorModel& GetModel() const {
		return Context->Model;
	}

	EPjcInspectorView GetView() const {
		return View;
	}

	int32 GetNumFinderRows() const {
		return Finder->GetNumRows();
	}

	const TArray<FPjcSource>& GetSources() const {
		return Sources;
	}

	// The list that is shown, null when it is another view
	const TSharedPtr<SPjcInspectorWhy>& GetWhy() const {
		return Why;
	}

	const TSharedPtr<SPjcInspectorList>& GetList() const {
		return List;
	}

	const TMap<FName, FPjcLocations>& GetLocations() const {
		return Context->Locations.GetRead();
	}

	// Reads where the references of the shown list are set
	// bAsk: many assets are asked about first
	void ShowWhere(const bool bAsk = true);

	// The menu of the asset on top
	TSharedRef<SWidget> MakeFocusMenu() const {
		return Context->MakeMenu(Context->Node, nullptr);
	}

  private:

	void OnScanFinished();

	// The model of this scan, read when the scan changed
	bool EnsureModel();

	void SetFocus(const FName Package, const bool bRecord);

	void Back();

	void Forward();

	void RebuildAll();

	struct FView
	{
		EPjcInspectorView View = EPjcInspectorView::None;
		const TCHAR* Label = nullptr;
		const TCHAR* ToolTip = nullptr;
		int32 Num = 0;
	};
	// The lists that have something to show
	TArray<FView> GetViews() const;

	TSharedRef<SWidget> MakeHead();

	TSharedRef<SWidget> MakeActions();

	TSharedRef<SWidget> MakeTabs();

	TSharedRef<SWidget> MakeContent();

	TSharedRef<SWidget> MakeMenu(const int32 Node, const TFunction<void(FMenuBuilder& Menu)>& AddWhere);

	// Why it has its status: "in 46 assets"
	FString GetReason() const;

	FString GetDeleteLabel(const FName Package) const;

	void Exclude(const int32 Node) const;

	void Read(const TArray<FName>& Holders, const bool bAsk);

	void UnloadAll();

	TSharedPtr<FTabManager> TabManager;
	FDelegateHandle ScanFinishedHandle;

	TSharedPtr<FPjcInspectorContext> Context;

	// what was read from the asset registry for this scan
	FPjcInspectorCache Cache;

	// Inspect asked before a scan
	FName Pending;
	TArray<FName> HistoryBack;
	TArray<FName> HistoryForward;

	EPjcInspectorView View = EPjcInspectorView::None;
	TArray<FPjcSource> Sources;

	TSharedPtr<SPjcInspectorFinder> Finder;
	TSharedPtr<SBox> MainBox;
	TSharedPtr<SPjcInspectorWhy> Why;
	TSharedPtr<SPjcInspectorList> List;
};
