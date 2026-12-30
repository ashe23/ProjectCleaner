// Copyright Ashot Barkhudaryan. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "PjcClean.h"
#include "PjcKept.h"
#include "Slate/SPjcWindow.h"
#include "Widgets/SCompoundWidget.h"

class SWindow;

// What Clean project did, for its result step
struct FPjcCleanResult
{
	int32 NumDeleted = 0;
	int64 SizeFreed = 0;
	int32 NumFoldersRemoved = 0;
	int32 NumRedirectorsRemoved = 0;

	// stopped after a batch, with the unused assets left
	bool bStopped = false;
	int32 NumLeft = 0;

	// force deleted from disk, the editor still holds them
	int32 NumInMemory = 0;

	// what was not deleted, and why
	TMap<FName, FPjcKept> Kept;

	// used by now, not deleted
	TArray<FName> Skipped;

	// still on disk, they reference a deleted asset
	TArray<FName> Broken;

	int32 GetNumForceable() const;
};

/**
 * Clean project in one modal window: what gets deleted (or what must be done before it), the progress batch by batch (Stop
 * ends after the running batch), and the result with what was not deleted and why.
 */
class SPjcCleanWindow final : public SCompoundWidget
{
  public:

	SLATE_BEGIN_ARGS(SPjcCleanWindow) {}
	SLATE_ARGUMENT(TSharedPtr<SWindow>, Window)
	// Opens on the result step with this result
	SLATE_ARGUMENT(TOptional<FPjcCleanResult>, Result)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	// Shows the window as a modal window over the active one
	// @param bLastResult opens on the result of the last Clean project of this editor session, when there is one
	static void Open(const bool bLastResult = false);

	// Numbers of the last Clean project of this editor session
	// @return false when there was none
	static bool GetLastResult(int32& OutDeleted, int32& OutNotDeleted);

  private:

	enum class EPhase : uint8
	{
		Confirm,
		Run,
		Done,
	};

	// Shows the current step, the window gets the size of its content
	void Rebuild();

	FPjcWindowView MakeConfirm();

	// What must be done before the delete: a scan, a save. Not set when nothing is in the way
	TOptional<FPjcWindowView> MakeFirst();

	FPjcWindowView MakeRun();

	FPjcWindowView MakeDone();

	// The assets, their folders and their classes, as tabs
	TSharedRef<SWidget> MakeWhat();

	static TSharedRef<SWidget> MakeTotals(const TArray<TPair<FString, FPjcOverview::FTotal>>& Totals, const int64 Size, const bool bFolders);

	// Why assets were not deleted: how many for each reason, with the next step
	TSharedRef<SWidget> MakeReasons() const;

	// No unused assets and no empty folders in the plan
	bool IsNothingToDelete() const;

	void ScanAgain();

	void Run();

	void ForceDelete();

	void SetStep(const int32 Step, const FString& Current);

	static void PumpUi();

	void Close();

	TWeakPtr<SWindow> Window;
	EPhase Phase = EPhase::Confirm;
	FPjcCleanPlan Plan;
	TMap<FName, int64> Sizes;

	// without version control the user must agree first
	bool bAgreed = false;
	int32 Tab = 0;

	// a modal window blocks the editor, so the log opens after it closes
	bool bOpenLogOnClose = false;

	// run
	TArray<FString> Steps;
	int32 StepIndex = 0;
	float Percent = 0.0f;
	FString CurrentText;
	bool bStopRequested = false;

	FPjcCleanResult CleanResult;
};
