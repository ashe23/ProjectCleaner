// Copyright Ashot Barkhudaryan. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "PjcSubsystem.h"
#include "Widgets/SCompoundWidget.h"

class SBox;
class SWindow;

/**
 * Scan window: a centered modal window while the project is scanned. A stats card (progress, time, step, assets; when
 * done assets, time, unused, to review), a progress bar, the steps with what each found, the item being read, and Cancel
 * (the last result stays). It closes by itself when the scan is done.
 */
class SPjcScanWindow final : public SCompoundWidget
{
  public:

	SLATE_BEGIN_ARGS(SPjcScanWindow) {}
	SLATE_ARGUMENT(TSharedPtr<SWindow>, Window)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	// Scans in the window, true when the scan finished (false when canceled or the registry was not ready)
	// bStayOpen: the window shows the result until the user closes it (the Scan button); scans after an action
	// (delete, exclude, fix) close it by themselves
	// OutCanceled: the user stopped it, else a scan without a result failed
	static bool Run(const bool bStayOpen, bool* OutCanceled = nullptr);

  private:

	// runs the scan, the window drawn between its steps
	void StartScan();
	// the stats card while the scan runs, or of the scan result when it is done
	TSharedRef<SWidget> MakeStats(const bool bDone);
	void Close() const;
	float GetPercent() const;
	bool IsCanceled() const;
	static void PumpUi();

	TWeakPtr<SWindow> Window;
	TSharedPtr<SBox> StatsBox;
	FPjcScanProgress Progress;
	bool bScanned = false;
	bool bFinished = false;
	double StartTime = 0.0;
	double EndTime = 0.0;
	int32 StepIndex = 0;
	FString CurrentText;
	TArray<FString> Found;
};
