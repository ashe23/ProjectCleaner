// Copyright Ashot Barkhudaryan. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "PjcSubsystem.h"
#include "Widgets/SCompoundWidget.h"

class SBox;
class SWindow;

/**
 * Scan window: a centered modal window while the project is scanned. A progress bar, the steps with what each found, the
 * item being read, and Cancel (the last result stays). It closes by itself when the scan ends.
 */
class SPjcScanWindow final : public SCompoundWidget
{
  public:

	SLATE_BEGIN_ARGS(SPjcScanWindow) {}
	SLATE_ARGUMENT(TSharedPtr<SWindow>, Window)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	// Scans in the window, true when the scan finished.
	// @param OutCanceled the user stopped it, else a scan without a result failed
	static bool Run(bool* OutCanceled = nullptr);

  private:

	// runs the scan, the window drawn between its steps
	void StartScan();

	// the running step, or how the scan ended
	FString GetStatus() const;

	void Close() const;

	float GetPercent() const;

	bool IsCanceled() const;

	static void PumpUi();

	TWeakPtr<SWindow> Window;
	FPjcScanProgress Progress;
	bool bScanned = false;
	bool bFinished = false;
	double StartTime = 0.0;
	double EndTime = 0.0;
	int32 StepIndex = 0;
	FString CurrentText;
	TArray<FString> Found;
};
