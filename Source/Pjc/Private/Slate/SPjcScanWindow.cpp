// Copyright Ashot Barkhudaryan. All Rights Reserved.

#include "Slate/SPjcScanWindow.h"
#include "Slate/PjcTabs.h"
#include "Slate/PjcWidgets.h"
#include "Slate/SPjcTable.h"
#include "Slate/SPjcWindow.h"
#include "PjcFormat.h"
#include "PjcShim.h"
#include "PjcStyles.h"
// Engine Headers
#include "Framework/Application/SlateApplication.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Notifications/SProgressBar.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SWindow.h"
#include "Widgets/Text/STextBlock.h"

namespace
{
	// unity builds join files: names unique to this file
	struct FPjcScanWindowStep
	{
		const TCHAR* Name;
		const TCHAR* ToolTip;
		// share of the scan time
		float Weight;
	};

	// clang-format off
	const FPjcScanWindowStep PjcScanWindowSteps[] = {
		{TEXT("Asset Registry"), TEXT("Waits until Asset Registry finds all assets"), 0.5f},
		{TEXT("Assets"), TEXT("Lists assets, folders and redirectors"), 0.5f},
		{TEXT("Code and settings"), TEXT("Searches C++, C#, Python and .ini files for asset paths"), 1.5f},
		{TEXT("Rules"), TEXT("Primary assets, labels, editor assets, cinematics and exclusions"), 0.8f},
		{TEXT("References"), TEXT("Follows references from every root"), 2.2f},
		{TEXT("Files"), TEXT("External files, corrupted files and empty folders"), 0.7f},
		{TEXT("Cook check"), TEXT("Compares unused assets with last cook"), 0.4f},
	};
	// clang-format on
	constexpr int32 PjcScanWindowNumSteps = UE_ARRAY_COUNT(PjcScanWindowSteps);
	constexpr float PjcScanWindowWidth = 560.0f;
}	// namespace

void SPjcScanWindow::Construct(const FArguments& InArgs) {
	Window = InArgs._Window;
	Found.SetNum(PjcScanWindowNumSteps);

	// the steps: a mark (done, running, waiting), the name, what the step found
	FPjcTable Steps;
	FPjcTableColumn Mark;
	Mark.FixedWidth = 34.0f;
	Mark.bLead = true;
	FPjcTableColumn Name;
	Name.Label = TEXT("Step");
	FPjcTableColumn Result;
	Result.Label = TEXT("Found");
	Result.Fill = 2.2f;
	Result.bNumber = true;
	Steps.Columns = {Mark, Name, Result};
	Steps.NumVisible = PjcScanWindowNumSteps;
	Steps.bFixedHeight = true;
	const FSlateColor Strong {PjcWidgets::GetColor("ProjectCleaner.Color.Strong")};
	for (int32 Index = 0; Index < PjcScanWindowNumSteps; ++Index) {
		const auto IsDone = [this, Index]() {
			return bScanned || Index < StepIndex;
		};
		const auto IsRunning = [this, Index]() {
			return !bFinished && Index == StepIndex;
		};
		FPjcTableRow& Row = Steps.Rows.AddDefaulted_GetRef();
		Row.Cells = {
		  FString {},
		  FString {PjcScanWindowSteps[Index].Name},
		  TAttribute<FString>::Create(TAttribute<FString>::FGetter::CreateLambda([this, Index]() {
			  return Found[Index];
		  })),
		};
		Row.ToolTipTitle = PjcScanWindowSteps[Index].Name;
		Row.ToolTip = PjcScanWindowSteps[Index].ToolTip;
		Row.MakeLead = [IsDone, IsRunning]() {
			return PjcWidgets::MakeStepMark(IsDone, IsRunning);
		};
		Row.Marked = TAttribute<bool>::Create(TAttribute<bool>::FGetter::CreateLambda(IsRunning));
		Row.TextColor = TAttribute<FSlateColor>::Create(TAttribute<FSlateColor>::FGetter::CreateLambda([IsDone, IsRunning, Strong]() {
			return IsRunning() ? Strong : (IsDone() ? FSlateColor::UseForeground() : FSlateColor::UseSubduedForeground());
		}));
	}

	const FLinearColor Accent = PjcWidgets::GetColor("ProjectCleaner.Color.Accent");
	const FLinearColor Ok = PjcWidgets::GetColor("ProjectCleaner.Color.Ok");
	// clang-format off
	const TSharedRef<SWidget> Line = SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight()
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center)
			[
				SNew(STextBlock).Text_Lambda([this]() { return FText::FromString(GetStatus()); })
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
			[
				SNew(STextBlock).Font(PjcWidgets::GetFontMono(9)).Text_Lambda([this]() {
					const double Seconds = (bFinished ? EndTime : FPlatformTime::Seconds()) - StartTime;
					const FString Percent = FString::Printf(TEXT("%d %%"), FMath::FloorToInt(GetPercent() * 100.0f));
					return FText::FromString(bScanned ? FString::Printf(TEXT("%.1f s"), Seconds) : Percent);
				})
			]
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(FMargin {0.0f, 6.0f, 0.0f, 0.0f})
		[
			SNew(SBox).HeightOverride(4.0f)
			[
				SNew(SProgressBar)
				.Style(&FPjcStyles::Get().GetWidgetStyle<FProgressBarStyle>("ProjectCleaner.ProgressFlat"))
				.BorderPadding(FVector2D {0.0f, 0.0f})
				.FillColorAndOpacity_Lambda([this, Accent, Ok]() { return FSlateColor {bScanned ? Ok : Accent}; })
				.Percent_Lambda([this]() { return TOptional<float> {GetPercent()}; })
			]
		];
	const TSharedRef<SWidget> Reading = SNew(SPjcFitText)
		.Text_Lambda([this]() { return CurrentText; })
		.TrimStart(true)
		.Font(PjcWidgets::GetFontMono(8))
		.ColorAndOpacity(FSlateColor::UseSubduedForeground());
	// clang-format on

	FPjcWindowView View;
	View.Title = TEXT("Scan");
	View.Icon = TEXT("Scan");
	View.Heading = TEXT("Scanning the project");
	View.Width = PjcScanWindowWidth;
	View.Parts.Add({Line});
	View.Parts.Add({SNew(SPjcTable).Table(Steps), true});
	View.Parts.Add({Reading});
	View.FooterText = TEXT("If you cancel, the last results stay");
	FPjcWindowButton& Cancel = View.Buttons.AddDefaulted_GetRef();
	Cancel.Label = TEXT("Cancel");
	Cancel.IsEnabled = [this]() {
		return !bFinished && !Progress.bCancelRequested;
	};
	Cancel.OnClick = [this]() {
		Progress.bCancelRequested = true;
	};
	ChildSlot[SNew(SPjcWindow).View(View)];

	Progress.OnStep = [this](const EPjcScanStep Step, const FString& Current) {
		StepIndex = static_cast<int32>(Step);
		CurrentText = Current;
		PumpUi();
	};
	Progress.OnFound = [this](const EPjcScanStep Step, const FString& InFound) {
		Found[static_cast<int32>(Step)] = InFound;
		PumpUi();
	};

	StartTime = FPlatformTime::Seconds();
}

FString SPjcScanWindow::GetStatus() const {
	if (!bFinished) return PjcScanWindowSteps[FMath::Clamp(StepIndex, 0, PjcScanWindowNumSteps - 1)].Name;
	if (!bScanned) return IsCanceled() ? TEXT("Scan canceled") : TEXT("Scan failed");

	const FPjcScanResult& Result = UPjcSubsystem::GetScanResult();
	int32 NumReview = 0;
	for (const auto& Pair : Result.Status) {
		NumReview += Pair.Value == EPjcAssetStatus::Review ? 1 : 0;
	}
	return FString::Printf(
		TEXT("Scan finished \u00B7 %s unused \u00B7 %s to review"), *PjcFormat::Count(Result.Unused.Num()), *PjcFormat::Count(NumReview)
	);
}

bool SPjcScanWindow::Run(bool* OutCanceled) {
	// the content first: the window opens with its size, centered
	const TSharedRef<SPjcScanWindow> Content = SNew(SPjcScanWindow);
	// clang-format off
	const TSharedRef<SWindow> ScanWindow = SNew(SWindow)
		.Title(FText::FromString(TEXT("Scan")))
		.ClientSize(FVector2D {PjcScanWindowWidth, static_cast<float>(PjcWidgets::GetContentSize(Content).Y)})
		.MinWidth(420.0f)
		.MinHeight(300.0f)
		.SupportsMaximize(false)
		.SupportsMinimize(false)
		.SizingRule(ESizingRule::UserSized);
	// clang-format on
	Content->Window = ScanWindow;
	ScanWindow->SetContent(Content);

	// closing the window cancels the scan
	const TWeakPtr<SPjcScanWindow> WeakContent = Content;
	ScanWindow->SetRequestDestroyWindowOverride(FRequestDestroyWindowOverride::CreateLambda([WeakContent](const TSharedRef<SWindow>& Closing) {
		const TSharedPtr<SPjcScanWindow> Pinned = WeakContent.Pin();
		if (Pinned.IsValid() && !Pinned->bFinished) {
			Pinned->Progress.bCancelRequested = true;
			return;
		}
		FSlateApplication::Get().RequestDestroyWindow(Closing);
	}));

	// modal without a loop of its own, like the engine's progress windows: the scan runs right here and draws the
	// window between its steps. A scan started from a widget timer would start again in every Tick it calls
	// the tools behind stay dimmed until the window is closed
	PjcTabs::SetWindowOpen(true);
	ScanWindow->SetOnWindowClosed(FOnWindowClosed::CreateLambda([](const TSharedRef<SWindow>&) {
		PjcTabs::SetWindowOpen(false);
	}));
	FSlateApplication::Get().AddModalWindow(ScanWindow, FSlateApplication::Get().GetActiveTopLevelWindow(), true);
	ScanWindow->ShowWindow();
	Content->StartScan();
	// closes by itself when the scan ends, with every step ticked for a moment
	const bool bCanceled = !Content->bScanned && Content->IsCanceled();
	FPlatformProcess::Sleep(Content->bScanned ? 0.35f : 0.0f);
	Content->Close();
	if (OutCanceled) *OutCanceled = bCanceled;
	return Content->bScanned;
}

void SPjcScanWindow::Close() const {
	if (const TSharedPtr<SWindow> Pinned = Window.Pin()) {
		Pinned->RequestDestroyWindow();
	}
}

void SPjcScanWindow::StartScan() {
	PumpUi();
	bScanned = UPjcSubsystem::Scan(false, &Progress);
	bFinished = true;
	EndTime = FPlatformTime::Seconds();
	CurrentText.Reset();
	PumpUi();
}

bool SPjcScanWindow::IsCanceled() const {
	return Progress.bCancelRequested;
}

float SPjcScanWindow::GetPercent() const {
	if (bScanned) return 1.0f;

	float Total = 0.0f;
	float Done = 0.0f;
	for (int32 Index = 0; Index < PjcScanWindowNumSteps; ++Index) {
		Total += PjcScanWindowSteps[Index].Weight;
		Done += Index < StepIndex ? PjcScanWindowSteps[Index].Weight : 0.0f;
	}
	return Total > 0.0f ? Done / Total : 0.0f;
}

void SPjcScanWindow::PumpUi() {
	// the scan runs here: the window is drawn and Cancel is read between steps
	if (FSlateApplication::IsInitialized()) {
		FSlateApplication::Get().PumpMessages();
		FSlateApplication::Get().Tick();
	}
}
