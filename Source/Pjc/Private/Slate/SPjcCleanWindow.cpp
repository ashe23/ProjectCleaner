// Copyright Ashot Barkhudaryan. All Rights Reserved.

#include "Slate/SPjcCleanWindow.h"
#include "Slate/SPjcTabIssues.h"
#include "Slate/PjcTabs.h"
#include "Slate/PjcWidgets.h"
#include "Slate/SPjcScanBar.h"
#include "Slate/SPjcTable.h"
#include "PjcFormat.h"
#include "PjcScanDraft.h"
#include "PjcShim.h"
#include "PjcStyles.h"
#include "PjcSubsystem.h"
#include "PjcUnused.h"
#include "Pjc.h"
// Engine Headers
#include "FileHelpers.h"
#include "HAL/FileManager.h"
#include "Misc/PackageName.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Docking/TabManager.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Slate/PjcActions.h"
#include "Slate/PjcProblems.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SWidgetSwitcher.h"
#include "Widgets/Notifications/SProgressBar.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SWindow.h"
#include "Widgets/Text/STextBlock.h"

namespace
{
	// unity builds join files: names unique to this file
	constexpr float PjcCleanWidth = 860.0f;
	constexpr float PjcCleanWidthSmall = 560.0f;
	const FName PjcCleanYellow {TEXT("ProjectCleaner.Color.Yellow")};
	const FName PjcCleanRed {TEXT("ProjectCleaner.Color.Red")};

	FPjcWindowView PjcCleanView(const FName Icon, const FName Color, const FString& Heading, const FString& Text, const float Width) {
		FPjcWindowView View;
		View.Title = TEXT("Clean project");
		View.Icon = Icon;
		View.Color = Color;
		View.Heading = Heading;
		View.Text = Text;
		View.Width = Width;
		return View;
	}

	void PjcCleanButton(
		FPjcWindowView& View,
		const TCHAR* Label,
		const EPjcWindowButton Look,
		TFunction<void()> OnClick,
		const TCHAR* ToolTip = TEXT("")
	) {
		FPjcWindowButton& Button = View.Buttons.AddDefaulted_GetRef();
		Button.Label = Label;
		Button.Look = Look;
		Button.OnClick = OnClick;
		Button.ToolTip = ToolTip;
	}

	// a line about assets that stay, with a button that shows them
	TSharedRef<SWidget> PjcCleanLine(const FString& Text, const TCHAR* ToolTip, const TCHAR* Label, TFunction<void()> OnClick) {
		// clang-format off
		return SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center)
			[
				SNew(STextBlock).Text(FText::FromString(Text)).ToolTip(PjcWidgets::MakeToolTip(FText::FromString(ToolTip)))
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
			[
				SNew(SButton)
#if ENGINE_MAJOR_VERSION < 5
				.ButtonStyle(&PjcShim::GetButtonStyle427(false))
				.ForegroundColor(FSlateColor::UseForeground())
#endif
				.ContentPadding(FMargin {10.0f, 1.0f})
				.Cursor(EMouseCursor::Hand)
				.ToolTip(PjcWidgets::MakeToolTip(FText::FromString(TEXT("Closes this window and opens Issues"))))
				.OnClicked_Lambda([OnClick]() {
					OnClick();
					return FReply::Handled();
				})
				[
					SNew(STextBlock).Text(FText::FromString(Label))
				]
			];
		// clang-format on
	}

	// result of the last Clean project in this editor session
	TOptional<FPjcCleanResult> PjcLastCleanResult;
}	// namespace

void SPjcCleanWindow::Construct(const FArguments& InArgs) {
	Window = InArgs._Window;
	Plan = FPjcCleanPlan::Make(UPjcSubsystem::GetScanResult());
	if (InArgs._Result.IsSet()) {
		CleanResult = InArgs._Result.GetValue();
		Phase = EPhase::Done;
	}

	Rebuild();
}

void SPjcCleanWindow::Open(const bool bLastResult) {
	// clang-format off
	const TSharedRef<SWindow> CleanWindow = SNew(SWindow)
		.Title(FText::FromString(TEXT("Clean project")))
		.ClientSize(FVector2D {PjcCleanWidth, 620.0f})
		.MinWidth(420.0f)
		.MinHeight(140.0f)
		.SupportsMaximize(false)
		.SupportsMinimize(false)
		.SizingRule(ESizingRule::UserSized);
	// clang-format on
	const bool bResult = bLastResult && PjcLastCleanResult.IsSet();
	const TSharedRef<SPjcCleanWindow> Content
		= bResult ? SNew(SPjcCleanWindow).Window(CleanWindow).Result(PjcLastCleanResult) : SNew(SPjcCleanWindow).Window(CleanWindow);
	CleanWindow->SetContent(Content);
	CleanWindow->SetWidgetToFocusOnActivate(Content->ChildSlot.GetWidget());

	// the window stays while assets are deleted
	const TWeakPtr<SPjcCleanWindow> WeakContent = Content;
	CleanWindow->SetRequestDestroyWindowOverride(FRequestDestroyWindowOverride::CreateLambda([WeakContent](const TSharedRef<SWindow>& Closing) {
		const TSharedPtr<SPjcCleanWindow> Pinned = WeakContent.Pin();
		if (!Pinned.IsValid() || Pinned->Phase != EPhase::Run) {
			FSlateApplication::Get().RequestDestroyWindow(Closing);
		}
	}));

	PjcTabs::SetWindowOpen(true);
	PjcWidgets::ShowModal(CleanWindow);
	PjcTabs::SetWindowOpen(false);

	if (Content->bOpenLogOnClose) {
		FGlobalTabmanager::Get()->TryInvokeTab(FTabId {FName {TEXT("OutputLog")}});
	}
}

bool SPjcCleanWindow::GetLastResult(int32& OutDeleted, int32& OutNotDeleted) {
	if (!PjcLastCleanResult.IsSet()) return false;

	OutDeleted = PjcLastCleanResult->NumDeleted;
	OutNotDeleted = PjcLastCleanResult->Kept.Num();
	return true;
}

int32 FPjcCleanResult::GetNumForceable() const {
	int32 Num = 0;
	for (const auto& Pair : Kept) {
		Num += Pair.Value.CanForceDelete() ? 1 : 0;
	}
	return Num;
}

void SPjcCleanWindow::Rebuild() {
	if (Phase == EPhase::Done) PjcLastCleanResult = CleanResult;

	FPjcWindowView View;
	if (Phase == EPhase::Confirm) {
		const TOptional<FPjcWindowView> First = MakeFirst();
		View = First.IsSet() ? First.GetValue() : MakeConfirm();
	}
	else {
		View = Phase == EPhase::Run ? MakeRun() : MakeDone();
	}
	const TSharedRef<SPjcWindow> Content = SNew(SPjcWindow).View(View);
	ChildSlot[Content];

	const TSharedPtr<SWindow> Pinned = Window.Pin();
	if (!Pinned.IsValid()) return;

	const FVector2D Desired = PjcWidgets::GetContentSize(Content);
	const FVector2D Size {FMath::Max(View.Width, static_cast<float>(Desired.X)), FMath::Clamp(static_cast<float>(Desired.Y), 140.0f, 800.0f)};
	PjcWidgets::ResizeForContent(Pinned.ToSharedRef(), Size);
}

TSharedRef<SWidget> SPjcCleanWindow::MakeTotals(const TArray<TPair<FString, FPjcOverview::FTotal>>& Totals, const int64 Size, const bool bFolders) {
	const auto Column = [](const TCHAR* Label, const float FixedWidth, const bool bNumber, const bool bBar) {
		FPjcTableColumn Out;
		Out.Label = Label;
		Out.FixedWidth = FixedWidth;
		Out.bNumber = bNumber;
		Out.bBar = bBar;
		return Out;
	};
	FPjcTable Table;
	Table.Columns = {
	  Column(TEXT("Name"), 0.0f, false, false),
	  Column(TEXT(""), 44.0f, false, true),
	  Column(TEXT("Size"), 72.0f, true, false),
	  Column(TEXT("Assets"), 56.0f, true, false),
	};
	Table.NumVisible = 9;
	Table.bFixedHeight = true;
	for (const auto& Total : Totals) {
		FPjcTableRow& Row = Table.Rows.AddDefaulted_GetRef();
		FString Name = Total.Key;
		if (bFolders) {
			// Game/ muted, then the folder in it
			Name.RemoveFromStart(TEXT("/"));
			int32 Slash = INDEX_NONE;
			if (Name.FindChar(TEXT('/'), Slash)) {
				Row.Prefix = Name.Left(Slash + 1);
				Name.RightChopInline(Slash + 1);
			}
		}
		Row.Cells = {Name, FString {}, PjcFormat::Size(Total.Value.Size), PjcFormat::Count(Total.Value.Num)};
		Row.Share = Size > 0 ? static_cast<float>(static_cast<double>(Total.Value.Size) / static_cast<double>(Size)) : 0.0f;
		Row.ToolTipTitle = Total.Key;
		Row.ToolTip = FString::Printf(
			TEXT("%s \u00B7 %s \u00B7 %s of space freed"),
			*FPjcTable::Plural(Total.Value.Num, TEXT("asset")),
			*PjcFormat::Size(Total.Value.Size),
			*PjcFormat::Percent(Total.Value.Size, Size)
		);
	}

	return SNew(SPjcTable).Table(Table);
}

bool SPjcCleanWindow::IsNothingToDelete() const {
	return Plan.Assets.Num() == 0 && Plan.NumFoldersEmpty == 0;
}

TSharedRef<SWidget> SPjcCleanWindow::MakeWhat() {
	TArray<TPair<FString, FPjcOverview::FTotal>> Classes;
	for (const auto& Class : Plan.Classes) {
		FString ClassName = Class.Key.ToString();
		int32 Dot = INDEX_NONE;
		if (ClassName.FindLastChar(TEXT('.'), Dot)) {
			ClassName.RightChopInline(Dot + 1);
		}
		Classes.Emplace(ClassName, Class.Value);
	}

	TArray<TSharedRef<SWidget>> Tabs;
	const TCHAR* Names[] = {TEXT("Assets"), TEXT("Folders"), TEXT("Classes")};
	const int32 Counts[] = {Plan.Assets.Num(), Plan.Folders.Num(), Plan.Classes.Num()};
	for (int32 Index = 0; Index < UE_ARRAY_COUNT(Names); ++Index) {
		const auto IsOn = TAttribute<bool>::FGetter::CreateLambda([this, Index]() {
			return Tab == Index;
		});
		Tabs.Add(PjcWidgets::MakeTab(Names[Index], Counts[Index], TAttribute<bool>::Create(IsOn), [this, Index]() {
			Tab = Index;
		}));
	}
	// clang-format off
	return SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight().Padding(FMargin {0.0f, 0.0f, 0.0f, 6.0f})
		[
			PjcWidgets::MakeTabStrip(Tabs)
		]
		+ SVerticalBox::Slot().FillHeight(1.0f)
		[
			SNew(SWidgetSwitcher)
			.WidgetIndex_Lambda([this]() { return Tab; })
			+ SWidgetSwitcher::Slot()
			[
				SNew(SPjcAssetList).Assets(Plan.Assets).NumVisible(10)
			]
			+ SWidgetSwitcher::Slot()
			[
				MakeTotals(Plan.Folders, Plan.Size, true)
			]
			+ SWidgetSwitcher::Slot()
			[
				MakeTotals(Classes, Plan.Size, false)
			]
		];
	// clang-format on
}

TOptional<FPjcWindowView> SPjcCleanWindow::MakeFirst() {
	const auto OnClose = [this]() {
		Close();
	};
	const auto OnScan = [this]() {
		ScanAgain();
	};
	TArray<UPackage*> Dirty;
	FEditorFileUtils::GetDirtyWorldPackages(Dirty);
	FEditorFileUtils::GetDirtyContentPackages(Dirty);
	if (Dirty.Num() > 0) {
		const FString Text = PjcFormat::Plural(Dirty.Num(), TEXT("asset")) + (Dirty.Num() == 1 ? TEXT(" is") : TEXT(" are"))
			+ TEXT(" not saved. The scan reads only saved files.");
		FPjcWindowView View = PjcCleanView(TEXT("Save"), TEXT("Yellow"), TEXT("Save your work first"), Text, PjcCleanWidthSmall);
		TArray<FName> Packages;
		for (const UPackage* Package : Dirty) Packages.Add(Package->GetFName());
		const TArray<FAssetData> Assets = SPjcAssetList::FindAssets(Packages);
		if (Assets.Num() > 0) View.Parts.Add({SNew(SPjcAssetList).Assets(Assets), true});
		PjcCleanButton(View, TEXT("Cancel"), EPjcWindowButton::Plain, OnClose);
		PjcCleanButton(View, TEXT("Save and scan"), EPjcWindowButton::Main, OnScan);
		return View;
	}
	if (SPjcScanBar::NeedsRescan()) {
		const bool bSettings = FPjcScanDraft::IsChanged() || UPjcSubsystem::HasSettingsChanges();
		const TCHAR* Text = bSettings ? TEXT("The scan settings changed after the last scan.") : TEXT("The project changed after the last scan.");
		FPjcWindowView View = PjcCleanView(TEXT("Scan"), TEXT("Yellow"), TEXT("Scan again first"), Text, PjcCleanWidthSmall);
		PjcCleanButton(View, TEXT("Cancel"), EPjcWindowButton::Plain, OnClose);
		PjcCleanButton(View, TEXT("Scan"), EPjcWindowButton::Main, OnScan);
		return View;
	}
	if (IsNothingToDelete()) {
		const TCHAR* Text = TEXT("The last scan found no unused assets and no empty folders.");
		FPjcWindowView View = PjcCleanView(TEXT("Ok"), TEXT("Ok"), TEXT("Nothing to delete"), Text, PjcCleanWidthSmall);
		PjcCleanButton(View, TEXT("Close"), EPjcWindowButton::Main, OnClose);
		return View;
	}
	return {};
}

FPjcWindowView SPjcCleanWindow::MakeConfirm() {
	Sizes = UPjcSubsystem::GetScanResult().Sizes;

	const bool bAssets = Plan.Assets.Num() > 0;
	const FString Folders = PjcFormat::Plural(Plan.NumFoldersEmpty, TEXT("empty folder"));
	const FString What = bAssets ? PjcFormat::Plural(Plan.Assets.Num(), TEXT("unused asset")) : Folders;
	FString Text = TEXT("No unused assets found.");
	if (bAssets) {
		Text = PjcFormat::Size(Plan.Size) + TEXT(" on disk");
		if (Plan.NumFoldersEmpty > 0) Text += TEXT(", and ") + Folders;
		Text += TEXT(". Open asset editors close first.");
	}
	FPjcWindowView View = PjcCleanView(TEXT("Clean"), TEXT("Red"), TEXT("Delete ") + What, Text, bAssets ? PjcCleanWidth : PjcCleanWidthSmall);

	const bool bVersionControl = UPjcSubsystem::ProjectHasVersionControl();
	View.SetRestoreFooter();
	if (!bVersionControl) {
		const TCHAR* Warning = TEXT("No version control: this cannot be undone. Copy the project folder first if you are not sure.");
		// clang-format off
		const TSharedRef<SWidget> Agree = SNew(SCheckBox)
			.Style(&PjcShim::GetCheckBoxStyle())
			.Cursor(EMouseCursor::Hand)
			.IsChecked_Lambda([this]() { return bAgreed ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
			.OnCheckStateChanged_Lambda([this](const ECheckBoxState State) { bAgreed = State == ECheckBoxState::Checked; })
			[
				SNew(STextBlock).Text(FText::FromString(TEXT("I understand that these files are gone for good")))
			];
		// clang-format on
		View.Parts.Add({SPjcWindow::MakeNote(Warning, PjcCleanRed, View.Width)});
		View.Parts.Add({Agree});
	}
	if (Plan.NumReview > 0) {
		const FString Review
			= PjcFormat::Plural(Plan.NumReview, TEXT("asset")) + (Plan.NumReview == 1 ? TEXT(" to review stays") : TEXT(" to review stay"));
		View.Parts.Add({PjcCleanLine(Review, TEXT("Possibly used. You decide in Issues"), TEXT("Review"), [this]() {
			Close();
			PjcTabs::ShowIssues(PjcTabs::GetMain(), static_cast<uint8>(EPjcIssueCategory::Review));
		})});
	}
	// redirectors never block Clean: the scan follows them, so nothing used is deleted through one
	if (Plan.NumRedirectorsLeft > 0) {
		const FString Left
			= PjcFormat::Plural(Plan.NumRedirectorsLeft, TEXT("redirector")) + (Plan.NumRedirectorsLeft == 1 ? TEXT(" stays") : TEXT(" stay"));
		View.Parts.Add({PjcCleanLine(Left, TEXT("Their target assets stay. You can fix them in Issues"), TEXT("Show"), [this]() {
			Close();
			PjcTabs::ShowIssues(PjcTabs::GetMain(), static_cast<uint8>(EPjcIssueCategory::Redirectors));
		})});
	}
	if (bAssets) View.Parts.Add({MakeWhat(), true});

	PjcCleanButton(View, TEXT("Cancel"), EPjcWindowButton::Plain, [this]() {
		Close();
	});
	const FString Count = bAssets ? PjcFormat::Plural(Plan.Assets.Num(), TEXT("asset")) : PjcFormat::Plural(Plan.NumFoldersEmpty, TEXT("folder"));
	PjcCleanButton(View, *(TEXT("Delete ") + Count), EPjcWindowButton::Danger, [this]() {
		Run();
	});
	View.Buttons.Last().IsEnabled = [this, bVersionControl]() {
		return bVersionControl || bAgreed;
	};
	return View;
}

void SPjcCleanWindow::ScanAgain() {
	// the window stays; the scan saves unsaved assets first (it asks)
	if (FPjcScanDraft::IsChanged()) {
		FPjcScanDraft::Get().ApplyToSettings();
	}
	SPjcScanBar::ScanProject();
	Plan = FPjcCleanPlan::Make(UPjcSubsystem::GetScanResult());
	Rebuild();
}

FPjcWindowView SPjcCleanWindow::MakeRun() {
	const TSharedRef<SVerticalBox> StepList = SNew(SVerticalBox);
	for (int32 Index = 0; Index < Steps.Num(); ++Index) {
		const auto IsDone = [this, Index]() {
			return Index < StepIndex;
		};
		const auto IsRunning = [this, Index]() {
			return Index == StepIndex;
		};
		// clang-format off
		StepList->AddSlot().AutoHeight().Padding(FMargin {0.0f, 2.0f})
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(FMargin {0.0f, 0.0f, 8.0f, 0.0f})
			[
				PjcWidgets::MakeStepMark(IsDone, IsRunning)
			]
			+ SHorizontalBox::Slot().FillWidth(1.0f)
			[
				SNew(STextBlock)
				.Text(FText::FromString(Steps[Index]))
				.ColorAndOpacity_Lambda([this, Index]() { return Index <= StepIndex ? FSlateColor::UseForeground() : FSlateColor::UseSubduedForeground(); })
			]
		];
		// clang-format on
	}

	// clang-format off
	const TSharedRef<SWidget> Line = SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight()
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(1.0f)
			[
				SNew(SPjcFitText).Text_Lambda([this]() { return CurrentText; })
			]
			+ SHorizontalBox::Slot().AutoWidth().Padding(FMargin {10.0f, 0.0f, 0.0f, 0.0f})
			[
				SNew(STextBlock)
				.Text_Lambda([this]() { return FText::FromString(FString::Printf(TEXT("%d %%"), FMath::FloorToInt(Percent * 100.0f))); })
				.Font(PjcWidgets::GetFontMono(9))
			]
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(FMargin {0.0f, 6.0f, 0.0f, 0.0f})
		[
			SNew(SBox).HeightOverride(4.0f)
			[
				SNew(SProgressBar)
				.Style(&FPjcStyles::Get().GetWidgetStyle<FProgressBarStyle>("ProjectCleaner.ProgressFlat"))
				.BorderPadding(FVector2D {0.0f, 0.0f})
				.FillColorAndOpacity(PjcWidgets::GetColor("ProjectCleaner.Color.Accent"))
				.Percent_Lambda([this]() { return TOptional<float> {Percent}; })
			]
		];
	// clang-format on
	FPjcWindowView View = PjcCleanView(TEXT("Clean"), TEXT("Red"), TEXT("Deleting assets"), FString {}, PjcCleanWidthSmall);
	View.Parts.Add({Line});
	View.Parts.Add({StepList});
	View.FooterText = TEXT("If you stop, deleted assets stay deleted");
	const TCHAR* Tip = TEXT("Stops after the current group of assets");
	PjcCleanButton(
		View,
		TEXT("Stop"),
		EPjcWindowButton::Plain,
		[this]() {
			bStopRequested = true;
		},
		Tip
	);
	View.Buttons.Last().IsEnabled = [this]() {
		return !bStopRequested;
	};
	return View;
}

void SPjcCleanWindow::SetStep(const int32 Step, const FString& Current) {
	StepIndex = Step;
	CurrentText = Current;
	PumpUi();
}

void SPjcCleanWindow::PumpUi() {
	// the delete runs here: the window is drawn and Stop is read between batches
	if (FSlateApplication::IsInitialized()) {
		FSlateApplication::Get().PumpMessages();
		FSlateApplication::Get().Tick();
	}
}

void SPjcCleanWindow::Run() {
	// the check below reads the saved files: save first, the save can make an asset used
	bool bSaved = false;
	if (!PjcActions::SaveForDelete(&bSaved)) return;
	// the plan is from before a change: the window asks for a scan
	if (bSaved || SPjcScanBar::NeedsRescan()) {
		Rebuild();
		return;
	}

	CleanResult = FPjcCleanResult {};
	bStopRequested = false;
	Phase = EPhase::Run;
	Steps = {
	  TEXT("Check that assets are still unused"),
	  TEXT("Delete assets"),
	  TEXT("Delete empty folders"),
	  TEXT("Scan again"),
	};
	Percent = 0.0f;
	Rebuild();

	// every asset is checked again: one that is used by now is skipped and named
	SetStep(0, PjcFormat::Plural(Plan.Assets.Num(), TEXT("asset")));
	TArray<FAssetData> UnusedNow;
	UPjcSubsystem::GetAssetsUnused(UnusedNow, false);
	TSet<FName> UnusedPackages;
	for (const auto& Asset : UnusedNow) {
		UnusedPackages.Add(Asset.PackageName);
	}
	TArray<FAssetData> ToDelete;
	for (const auto& Asset : Plan.Assets) {
		if (UnusedPackages.Contains(Asset.PackageName)) {
			ToDelete.Add(Asset);
		}
		else {
			CleanResult.Skipped.Add(Asset.PackageName);
		}
	}
	Percent = 0.05f;

	// batches; Stop ends after the running one
	SetStep(1, TEXT("Closing asset editors\u2026"));
	FPjcDeleteProgress Progress;
	FPjcDeleteProgress* ProgressPtr = &Progress;
	Progress.OnBatch = [this, ProgressPtr](const int32 NumTried, const int32 NumTotal, const FString& Current) {
		Percent = 0.05f + 0.8f * static_cast<float>(NumTried) / static_cast<float>(FMath::Max(1, NumTotal));
		// after the last batch the delete still checks what is left: the bar covers every step, not only the batches
		if (NumTried >= NumTotal) {
			SetStep(1, TEXT("Checking what is left\u2026"));
		}
		else {
			SetStep(1, FString::Printf(TEXT("%s of %s \u00B7 %s"), *PjcFormat::Count(NumTried), *PjcFormat::Count(NumTotal), *Current));
		}
		ProgressPtr->bStopRequested = bStopRequested;
	};
	Progress.OnLoad = [this, ProgressPtr](const int32 NumLoaded, const int32 NumTotal, const FString& Current) {
		SetStep(1, FString::Printf(TEXT("Loading %s of %s \u00B7 %s"), *PjcFormat::Count(NumLoaded), *PjcFormat::Count(NumTotal), *Current));
		ProgressPtr->bStopRequested = bStopRequested;
	};
	Progress.OnLeft = [this, ProgressPtr]() {
		SetStep(1, TEXT("Checking what is left\u2026"));
		ProgressPtr->bStopRequested = bStopRequested;
	};
	TArray<FString> RedirectorsBefore;
	for (const auto& Redirector : UPjcSubsystem::GetScanResult().Redirectors) {
		RedirectorsBefore.Add(Redirector.PackageName.ToString());
	}
	Progress.bStopRequested = bStopRequested;
	UPjcSubsystem::DeleteAssets(ToDelete, false, false, &Progress);
	if (!Progress.bStarted) {
		// an asset editor stayed open, or its asset was saved: nothing was deleted, folders stay too
		Phase = EPhase::Confirm;
		Rebuild();
		PjcProblems::Show(PjcProblems::MakeNotStarted());
		return;
	}
	CleanResult.bStopped = Progress.bStopped;
	Percent = 0.85f;

	TArray<FName> Deleted;
	for (const auto& Asset : ToDelete) {
		if (FPackageName::DoesPackageExist(Asset.PackageName.ToString())) continue;

		Deleted.Add(Asset.PackageName);
		++CleanResult.NumDeleted;
		CleanResult.SizeFreed += Sizes.FindRef(Asset.PackageName);
	}
	CleanResult.NumLeft = CleanResult.bStopped ? ToDelete.Num() - Progress.NumTried : 0;
	CleanResult.NumRedirectorsRemoved = 0;
	for (const auto& Redirector : RedirectorsBefore) {
		CleanResult.NumRedirectorsRemoved += FPackageName::DoesPackageExist(Redirector) ? 0 : 1;
	}

	// empty folders, not after a stop: the rest is still there
	CleanResult.NumFoldersRemoved = 0;
	if (!CleanResult.bStopped && !bStopRequested) SetStep(2, FString {});
	// the step draws the window: Stop can come there too
	if (!CleanResult.bStopped && !bStopRequested) {
		TArray<FString> FoldersBefore;
		UPjcSubsystem::GetFoldersEmpty(FoldersBefore);
		UPjcSubsystem::DeleteFoldersEmpty(false, false);
		for (const auto& Folder : FoldersBefore) {
			CleanResult.NumFoldersRemoved += IFileManager::Get().DirectoryExists(*Folder) ? 0 : 1;
		}
	}
	Percent = 0.9f;

	SetStep(3, FString {});
	UPjcSubsystem::Scan(false);
	Percent = 1.0f;

	// what was not deleted, and what lost a reference
	CleanResult.Kept = UPjcSubsystem::GetLastCleanupKept();
	FPjcCleanPlan::GetBrokenReferencers(Deleted, CleanResult.Broken);
	for (const FName Referencer : CleanResult.Broken) {
		UE_LOG(LogProjectCleaner, Warning, TEXT("Clean project: %s references a deleted asset"), *Referencer.ToString());
	}

	Phase = EPhase::Done;
	Rebuild();
}

TSharedRef<SWidget> SPjcCleanWindow::MakeReasons() const {
	// one row for each cause, the most assets first
	TMap<EPjcKeptCause, int32> Counts;
	TMap<EPjcKeptCause, FPjcKept> Examples;
	for (const auto& Pair : CleanResult.Kept) {
		++Counts.FindOrAdd(Pair.Value.Cause);
		Examples.Add(Pair.Value.Cause, Pair.Value);
	}
	Counts.ValueSort([](const int32 A, const int32 B) {
		return A > B;
	});
	FPjcTable Table;
	Table.Columns.SetNum(3);
	Table.Columns[0].Label = TEXT("Assets");
	Table.Columns[0].FixedWidth = 56.0f;
	Table.Columns[1].Label = TEXT("Reason");
	Table.Columns[2].Label = TEXT("Next step");
	Table.Columns[2].Fill = 1.3f;
	for (const auto& Count : Counts) {
		const FPjcKept& Example = Examples[Count.Key];
		FPjcTableRow& Row = Table.Rows.AddDefaulted_GetRef();
		// the next step of these names one asset
		const bool bNames = Count.Key == EPjcKeptCause::UsedByBlocked || Count.Key == EPjcKeptCause::UsedByReadOnly;
		const FString Next = bNames ? FString {TEXT("They can go when those assets go")} : Example.GetToDo();
		Row.Cells = {PjcFormat::Count(Count.Value), Example.GetGroupText(), Next};
		Row.ToolTipTitle = Example.GetGroupText();
		Row.ToolTip = Next;
	}
	return SNew(SPjcTable).Table(Table);
}

FPjcWindowView SPjcCleanWindow::MakeDone() {
	const int32 NumKept = CleanResult.Kept.Num();
	const bool bWarn = CleanResult.bStopped || NumKept > 0 || CleanResult.Broken.Num() > 0;
	const FString NumDeleted = PjcFormat::Plural(CleanResult.NumDeleted, TEXT("asset")) + TEXT(" deleted");
	const FString NotDeleted = NumKept > 0 ? FString::Printf(TEXT(", %s not deleted"), *PjcFormat::Count(NumKept)) : FString {};
	FString Text = PjcFormat::Size(CleanResult.SizeFreed) + TEXT(" freed.");
	TArray<FString> Also;
	if (CleanResult.NumFoldersRemoved > 0) Also.Add(PjcFormat::Plural(CleanResult.NumFoldersRemoved, TEXT("empty folder")));
	if (CleanResult.NumRedirectorsRemoved > 0) Also.Add(PjcFormat::Plural(CleanResult.NumRedirectorsRemoved, TEXT("redirector")));
	if (Also.Num() > 0) Text += TEXT(" ") + FString::Join(Also, TEXT(" and ")) + TEXT(" deleted.");

	FString Heading = NumDeleted + NotDeleted;
	// a stop after the last batch leaves only assets with a reason
	if (CleanResult.bStopped && CleanResult.NumLeft > 0) {
		Heading = TEXT("Stopped: ") + PjcFormat::Plural(CleanResult.NumLeft, TEXT("unused asset")) + TEXT(" left");
		Text = NumDeleted + NotDeleted + TEXT(". ") + Text;
	}
	FPjcWindowView View = PjcCleanView(bWarn ? TEXT("Issues") : TEXT("Ok"), bWarn ? TEXT("Yellow") : TEXT("Ok"), Heading, Text, PjcCleanWidthSmall);

	if (CleanResult.Broken.Num() > 0) {
		const FString Broken = PjcFormat::Plural(CleanResult.Broken.Num(), TEXT("asset"))
			+ (CleanResult.Broken.Num() == 1 ? TEXT(" points") : TEXT(" point")) + TEXT(" to deleted assets. Fix this before you check in.");
		View.Parts.Add({SPjcWindow::MakeNote(Broken, PjcCleanRed, View.Width)});
		View.Parts.Add({SNew(SPjcAssetList).Assets(SPjcAssetList::FindAssets(CleanResult.Broken)).NumVisible(3).CanOpen(true)});
	}
	if (CleanResult.Skipped.Num() > 0) {
		const bool bOne = CleanResult.Skipped.Num() == 1;
		const FString Stay = PjcFormat::Plural(CleanResult.Skipped.Num(), TEXT("asset"))
			+ (bOne ? TEXT(" stays: it is used now") : TEXT(" stay: they are used now"));
		View.Parts.Add({PjcWidgets::MakeCardTitle(Stay)});
		View.Parts.Add({SNew(SPjcAssetList).Assets(SPjcAssetList::FindAssets(CleanResult.Skipped)).NumVisible(2)});
	}
	if (NumKept > 0) {
		TArray<FName> Packages;
		CleanResult.Kept.GetKeys(Packages);
		const TArray<FAssetData> Assets = SPjcAssetList::FindAssets(Packages);
		TArray<FString> Why;
		for (const auto& Asset : Assets) {
			Why.Add(CleanResult.Kept.FindRef(Asset.PackageName).GetText());
		}
		View.Width = PjcCleanWidth;
		View.Parts.Add({PjcWidgets::MakeCardTitle(TEXT("Not deleted"))});
		View.Parts.Add({MakeReasons()});
		if (Assets.Num() > 0) View.Parts.Add({SNew(SPjcAssetList).Assets(Assets).Why(Why).NumVisible(8), true});
	}
	if (CleanResult.NumInMemory > 0) {
		const FString InMemory = PjcFormat::Plural(CleanResult.NumInMemory, TEXT("deleted asset"))
			+ (CleanResult.NumInMemory == 1 ? TEXT(" is") : TEXT(" are")) + TEXT(" still in memory. Restart the editor to update the lists.");
		View.Parts.Add({SPjcWindow::MakeNote(InMemory, PjcCleanYellow, View.Width)});
	}
	const bool bVersionControl = UPjcSubsystem::ProjectHasVersionControl();
	if (CleanResult.NumDeleted > 0) {
		const TCHAR* Next = bVersionControl ? TEXT("Next: play your main maps, then check in the changes.")
											: TEXT("Next: play your main maps. Keep your backup until then.");
		View.Parts.Add({SPjcWindow::MakeNote(Next, TEXT("ProjectCleaner.Color.Link"), View.Width)});
	}
	if (bVersionControl) View.SetRestoreFooter();

	if (NumKept > 0) {
		PjcCleanButton(View, TEXT("Show in Issues"), EPjcWindowButton::Plain, [this]() {
			Close();
			PjcTabs::ShowNotDeleted(PjcTabs::GetMain());
		});
	}
	if (CleanResult.GetNumForceable() > 0) {
		PjcCleanButton(
			View,
			TEXT("Force delete\u2026"),
			EPjcWindowButton::Plain,
			[this]() {
				ForceDelete();
			},
			TEXT("Shows the assets first. Not for assets that version control keeps")
		);
	}
	PjcCleanButton(
		View,
		TEXT("Output Log"),
		EPjcWindowButton::Plain,
		[this]() {
			bOpenLogOnClose = true;
			Close();
		},
		TEXT("Closes this window and shows all messages of this action")
	);
	PjcCleanButton(
		View, CleanResult.bStopped ? TEXT("Close") : TEXT("Done"), CleanResult.bStopped ? EPjcWindowButton::Plain : EPjcWindowButton::Main, [this]() {
			Close();
		}
	);
	if (CleanResult.bStopped) {
		PjcCleanButton(
			View,
			TEXT("Continue\u2026"),
			EPjcWindowButton::Main,
			[this]() {
				// the scan at the end of the run knows what is left
				Plan = FPjcCleanPlan::Make(UPjcSubsystem::GetScanResult());
				Phase = EPhase::Confirm;
				Rebuild();
			},
			TEXT("Shows the assets that are left, then deletes them")
		);
	}
	return View;
}

void SPjcCleanWindow::ForceDelete() {
	TArray<FName> Held;
	// the shown result: another delete can have run after it
	for (const auto& Pair : CleanResult.Kept) {
		if (Pair.Value.CanForceDelete()) Held.Add(Pair.Key);
	}
	int32 InMemory = 0;
	const int32 Gone = PjcActions::ForceDelete(Held, true, false, &InMemory);
	if (Gone == 0) return;

	// the result again, with what is gone now
	CleanResult.NumInMemory += InMemory;
	CleanResult.NumDeleted += Gone;
	for (const FName Package : Held) {
		if (!FPackageName::DoesPackageExist(Package.ToString())) CleanResult.SizeFreed += Sizes.FindRef(Package);
	}
	UPjcSubsystem::Scan(false);
	for (const FName Package : Held) {
		if (!FPackageName::DoesPackageExist(Package.ToString())) {
			CleanResult.Kept.Remove(Package);
		}
		else if (const FPjcKept* Why = UPjcSubsystem::GetLastCleanupKept().Find(Package)) {
			CleanResult.Kept.Add(Package, *Why);
		}
	}
	Rebuild();
}

void SPjcCleanWindow::Close() {
	if (const TSharedPtr<SWindow> Pinned = Window.Pin()) {
		Pinned->RequestDestroyWindow();
	}
}
