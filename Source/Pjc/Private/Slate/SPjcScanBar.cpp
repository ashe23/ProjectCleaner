// Copyright Ashot Barkhudaryan. All Rights Reserved.

#include "Slate/SPjcScanBar.h"
#include "Slate/PjcWidgets.h"
#include "Slate/SPjcCleanWindow.h"
#include "Slate/SPjcScanWindow.h"
#include "PjcConstants.h"
#include "PjcFormat.h"
#include "PjcScanDraft.h"
#include "PjcStyles.h"
#include "PjcShim.h"
#include "PjcSubsystem.h"
#include "Slate/PjcActions.h"
#include "Pjc.h"
#include "Editor.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "TimerManager.h"
// Engine Headers
#include "FileHelpers.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/PackageName.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Styling/CoreStyle.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SSpacer.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

void SPjcScanBar::Construct(const FArguments& InArgs) {
	const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(PjcConstants::ModulePjcName.ToString());
	const FString Version = Plugin.IsValid() ? Plugin->GetDescriptor().VersionName : FString {};

	// clang-format off
	ChildSlot
	[
		SNew(SBorder).BorderImage(PjcShim::GetBrush(TEXT("ToolPanel.GroupBorder"))).Padding(FMargin {6.0f, 5.0f})
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
			[
				SNew(SButton)
#if ENGINE_MAJOR_VERSION < 5
				.ButtonStyle(&PjcShim::GetButtonStyle427(false))
				.ForegroundColor(FSlateColor::UseForeground())
#endif
				.ContentPadding(FMargin {10.0f, 4.0f, 14.0f, 4.0f})
				.ToolTip(PjcWidgets::MakeToolTip(FText::FromString(TEXT("Scans project again"))))
				.Visibility(this, &SPjcScanBar::GetScanVisibility)
				.OnClicked(this, &SPjcScanBar::OnScanClicked)
				[
					MakeButtonLabel(TEXT("Scan"))
				]
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
			[
				SNew(SButton)
#if ENGINE_MAJOR_VERSION < 5
				.ForegroundColor(FSlateColor::UseForeground())
#endif
				.ButtonStyle(&PjcShim::GetPrimaryButtonStyle())
				.ContentPadding(FMargin {10.0f, 4.0f, 14.0f, 4.0f})
				.ToolTip(PjcWidgets::MakeToolTip(TAttribute<FText>::Create(TAttribute<FText>::FGetter::CreateLambda([]() {
					const TCHAR* Settings = TEXT("Applies changed settings and scans again");
					return FText::FromString(FPjcScanDraft::IsChanged() || UPjcSubsystem::HasSettingsChanges() ? Settings : TEXT("Scans changed project again"));
				}))))
				.Visibility(this, &SPjcScanBar::GetRescanVisibility)
				.OnClicked(this, &SPjcScanBar::OnRescanClicked)
				[
					MakeButtonLabel(TEXT("Rescan"))
				]
			]
			// a line between the two project wide actions
			+ SHorizontalBox::Slot().AutoWidth().Padding(FMargin {8.0f, 2.0f})
			[
				SNew(SBox).WidthOverride(1.0f)
				[
					SNew(SImage).Image(FCoreStyle::Get().GetBrush("WhiteBrush")).ColorAndOpacity(FLinearColor {1.0f, 1.0f, 1.0f, 0.12f})
				]
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
			[
				SNew(SButton)
#if ENGINE_MAJOR_VERSION < 5
				.ForegroundColor(FSlateColor::UseForeground())
#endif
				.ButtonStyle(&PjcShim::GetDangerQuietButtonStyle())
				.ContentPadding(FMargin {10.0f, 4.0f, 14.0f, 4.0f})
				.ToolTip(PjcWidgets::MakeToolTip(TAttribute<FText>::Create(TAttribute<FText>::FGetter::CreateSP(this, &SPjcScanBar::GetCleanToolTip))))
				.IsEnabled(this, &SPjcScanBar::IsCleanEnabled)
				.OnClicked(this, &SPjcScanBar::OnCleanClicked)
				[
					MakeButtonLabel(TEXT("Clean project"))
				]
			]
			+ SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center).Padding(FMargin {10.0f, 0.0f})
			[
				// the status, and under it the date and time of the last scan
				SNew(SVerticalBox)
				.ToolTip(PjcWidgets::MakeToolTip(TAttribute<FText>::Create(TAttribute<FText>::FGetter::CreateSP(this, &SPjcScanBar::GetStatusToolTip))))
				+ SVerticalBox::Slot().AutoHeight()
				[
					SNew(STextBlock)
					.Text(this, &SPjcScanBar::GetStatusText)
					.ColorAndOpacity(this, &SPjcScanBar::GetStatusColor)
				]
				+ SVerticalBox::Slot().AutoHeight()
				[
					SNew(STextBlock)
					.Visibility_Lambda([]() { return UPjcSubsystem::GetScanResult().IsValid() ? EVisibility::Visible : EVisibility::Collapsed; })
					.Text_Lambda([]() { return FText::FromString(PjcFormat::DateTime(UPjcSubsystem::GetScanResult().Time, true)); })
					.Font(FPjcStyles::GetFont("Regular", 8))
					.ColorAndOpacity(FSlateColor::UseSubduedForeground())
				]
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(FMargin {10.0f, 0.0f, 0.0f, 0.0f})
			[
				// the result of the last Clean project, its window opens again
				SNew(SButton)
				.ButtonStyle(&PjcShim::GetStyle().GetWidgetStyle<FButtonStyle>(TEXT("NoBorder")))
				.ContentPadding(FMargin {4.0f, 2.0f})
				.Cursor(EMouseCursor::Hand)
				.ToolTip(PjcWidgets::MakeToolTip(
					TEXT("Last cleanup"), TEXT("Opens the result of the last cleanup again. Kept until the editor restarts.")
				))
				.Visibility_Lambda([]() {
					int32 Deleted = 0;
					int32 NotDeleted = 0;
					return SPjcCleanWindow::GetLastResult(Deleted, NotDeleted) ? EVisibility::Visible : EVisibility::Collapsed;
				})
				.OnClicked_Lambda([]() {
					SPjcCleanWindow::Open(true);
					return FReply::Handled();
				})
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().AutoWidth()
					[
						SNew(STextBlock)
						.Text_Lambda([]() {
							int32 Deleted = 0;
							int32 NotDeleted = 0;
							SPjcCleanWindow::GetLastResult(Deleted, NotDeleted);
							return FText::FromString(TEXT("Last cleanup: ") + PjcFormat::Count(Deleted) + TEXT(" deleted"));
						})
						.ColorAndOpacity(FSlateColor::UseSubduedForeground())
					]
					+ SHorizontalBox::Slot().AutoWidth()
					[
						SNew(STextBlock)
						.Visibility_Lambda([]() {
							int32 Deleted = 0;
							int32 NotDeleted = 0;
							SPjcCleanWindow::GetLastResult(Deleted, NotDeleted);
							return NotDeleted > 0 ? EVisibility::Visible : EVisibility::Collapsed;
						})
						.Text_Lambda([]() {
							int32 Deleted = 0;
							int32 NotDeleted = 0;
							SPjcCleanWindow::GetLastResult(Deleted, NotDeleted);
							return FText::FromString(TEXT(" \u00B7 ") + PjcFormat::Count(NotDeleted) + TEXT(" not deleted"));
						})
						.ColorAndOpacity(PjcWidgets::GetColor("ProjectCleaner.Color.Yellow"))
					]
				]
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(FMargin {10.0f, 0.0f, 4.0f, 0.0f})
			[
				SNew(STextBlock)
				.Text(FText::FromString(TEXT("v") + Version))
				.ToolTip(PjcWidgets::MakeToolTip(FText::FromString(TEXT("Project Cleaner ") + Version)))
				.Font(PjcWidgets::GetFontMono(8))
				.ColorAndOpacity(PjcWidgets::GetColor("ProjectCleaner.Color.Muted"))
			]
		]
	];
	// clang-format on
}

SPjcScanBar::~SPjcScanBar() {}

TSharedRef<SWidget> SPjcScanBar::MakeButtonLabel(const FString& Text) {
	// Clean project: the red bin, Scan and Rescan: the arrows
	const bool bClean = Text.Equals(TEXT("Clean project"));
	const FName Icon = bClean ? TEXT("ProjectCleaner.Icon.Clean20") : TEXT("ProjectCleaner.Icon.Scan20");
	// light red on the dark red button; the lens blue, white on the blue Rescan button
	const FSlateColor TextColor = bClean ? FSlateColor {PjcWidgets::GetColor("ProjectCleaner.Color.DangerText")} : FSlateColor::UseForeground();
	const FLinearColor ScanColor = Text.Equals(TEXT("Rescan")) ? FLinearColor::White : PjcWidgets::GetColor("ProjectCleaner.Color.Link");
	const FLinearColor IconColor = bClean ? PjcWidgets::GetColor("ProjectCleaner.Color.DangerIcon") : ScanColor;
	// clang-format off
	return SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(FMargin {0.0f, 0.0f, 7.0f, 0.0f})
		[
			SNew(SBox).WidthOverride(20.0f).HeightOverride(20.0f)
			[
				SNew(SImage).Image(FPjcStyles::Get().GetBrush(Icon)).ColorAndOpacity(IconColor)
			]
		]
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
		[
			SNew(STextBlock).Text(FText::FromString(Text)).Font(FPjcStyles::GetFont("Regular", 10)).ColorAndOpacity(TextColor)
		];
	// clang-format on
}

bool SPjcScanBar::NeedsRescan() {
	const bool bProject = UPjcSubsystem::GetScanResult().IsValid() && UPjcSubsystem::GetChangesSinceScan().Num() > 0;
	return bProject || UPjcSubsystem::HasSettingsChanges() || FPjcScanDraft::IsChanged();
}

void SPjcScanBar::ScanProject(const bool bByUser) {
	if (UPjcSubsystem::GetModuleAssetRegistry().Get().IsLoadingAssets()) {
		const TCHAR* Discovering = TEXT("Asset Registry is still loading. Scan again when it has finished");
		UPjcSubsystem::ShowNotificationWithOutputLog(Discovering, SNotificationItem::CS_Fail, 5.0f);
		return;
	}

	if (!UPjcSubsystem::KnowsReferences()) {
		const TCHAR* NoReferences = TEXT("The editor runs with -NoDependsGathering. Start it without this option");
		UPjcSubsystem::ShowNotificationWithOutputLog(NoReferences, SNotificationItem::CS_Fail, 8.0f);
		return;
	}

	if (!FEditorFileUtils::SaveDirtyPackages(true, true, true, false, false, false)) {
		const TCHAR* Unsaved = TEXT("Save all assets before you scan.");
		UPjcSubsystem::ShowNotificationWithOutputLog(Unsaved, SNotificationItem::CS_Fail, 5.0f);
		return;
	}

	// the window closes when the scan ends, a notification says how it went (a failed scan the user started stays open)
	const double StartTime = FPlatformTime::Seconds();
	bool bCanceled = false;
	const bool bScanned = SPjcScanWindow::Run(bByUser, &bCanceled);
	if (!bScanned) {
		if (!bByUser && !bCanceled) {
			const TCHAR* Failed = TEXT("Scan failed \u00B7 results are from last scan");
			UPjcSubsystem::ShowNotificationWithOutputLog(Failed, SNotificationItem::CS_Fail, 5.0f);
		}
		else if (!bByUser) {
			UPjcSubsystem::ShowNotification(TEXT("Scan canceled \u00B7 results are from last scan"), SNotificationItem::CS_None, 3.0f);
		}
		return;
	}
	const FString Assets = PjcFormat::Plural(UPjcSubsystem::GetScanResult().Assets.Num(), TEXT("asset"));
	const FString Message = FString::Printf(TEXT("Scanned %s in %.1f s"), *Assets, FPlatformTime::Seconds() - StartTime);
	UPjcSubsystem::ShowNotification(Message, SNotificationItem::CS_Success, 3.0f);
}

void SPjcScanBar::CleanProject() {
	if (!GEditor) {
		SPjcCleanWindow::Open();
		return;
	}

	// the Clean window is modal and stops the engine tick that removes closed editor tabs: close them here, open the
	// window on the next tick
	if (!UPjcSubsystem::CloseAssetEditors()) {
		const TCHAR* Open = TEXT("Close all asset editors, then clean again");
		UPjcSubsystem::ShowNotificationWithOutputLog(Open, SNotificationItem::CS_Fail, 5.0f);
		return;
	}
	GEditor->GetTimerManager()->SetTimerForNextTick([]() {
		// an editor can ask about its changes after the close call
		if (!UPjcSubsystem::CloseAssetEditors()) {
			const TCHAR* Open = TEXT("Close all asset editors, then clean again");
			UPjcSubsystem::ShowNotificationWithOutputLog(Open, SNotificationItem::CS_Fail, 5.0f);
			return;
		}
		// closing an editor can change its asset (a compile, an applied edit): then Clean waits for a save and a scan
		if (UPjcSubsystem::HasUnsavedAssets()) {
			UE_LOG(LogProjectCleaner, Warning, TEXT("Clean project: closing the asset editors changed assets, save them and scan again"));
			PjcActions::ShowWarning(TEXT("Some assets changed when their editors closed. Save them and scan again"));
			return;
		}
		SPjcCleanWindow::Open();
	});
}

FReply SPjcScanBar::OnScanClicked() const {
	ScanProject(true);
	return FReply::Handled();
}

FReply SPjcScanBar::OnRescanClicked() const {
	if (FPjcScanDraft::IsChanged()) {
		FPjcScanDraft::Get().ApplyToSettings();
	}
	ScanProject(true);
	return FReply::Handled();
}

EVisibility SPjcScanBar::GetScanVisibility() const {
	return NeedsRescan() ? EVisibility::Collapsed : EVisibility::Visible;
}

EVisibility SPjcScanBar::GetRescanVisibility() const {
	return NeedsRescan() ? EVisibility::Visible : EVisibility::Collapsed;
}

FSlateColor SPjcScanBar::GetStatusColor() const {
	return NeedsRescan() ? FSlateColor {FPjcStyles::Get().GetColor("ProjectCleaner.Color.Yellow")} : FSlateColor::UseSubduedForeground();
}

FReply SPjcScanBar::OnCleanClicked() const {
	CleanProject();
	return FReply::Handled();
}

FText SPjcScanBar::GetStatusText() const {
	const FPjcScanResult& Result = UPjcSubsystem::GetScanResult();
	if (FPjcScanDraft::IsChanged() || UPjcSubsystem::HasSettingsChanges()) {
		return FText::FromString(TEXT("Settings changed \u00B7 results are outdated"));
	}
	if (!Result.IsValid()) {
		return FText::FromString(TEXT("Not scanned yet"));
	}
	if (UPjcSubsystem::GetChangesSinceScan().Num() > 0) {
		return FText::FromString(TEXT("Project changed \u00B7 results are outdated"));
	}

	const FTimespan Age = FDateTime::UtcNow() - Result.Time;
	const int32 Minutes = FMath::FloorToInt(Age.GetTotalMinutes());
	const FString Ago = Minutes < 60 ? FString::Printf(TEXT("%d min ago"), Minutes) : FString::Printf(TEXT("%d h ago"), Minutes / 60);
	return FText::FromString(Minutes < 1 ? FString {TEXT("Scanned just now")} : TEXT("Scanned ") + Ago);
}

FText SPjcScanBar::GetStatusToolTip() const {
	const FPjcScanResult& Result = UPjcSubsystem::GetScanResult();
	if (!Result.IsValid()) {
		return FText::FromString(TEXT("Scan finds which assets are used, unused or to review"));
	}

	const FString When = FString::Printf(TEXT("Last scan %s, took %.1f s"), *Result.Time.ToString(TEXT("%Y-%m-%d %H:%M UTC")), Result.Seconds);
	const FPjcProjectChanges& Changes = UPjcSubsystem::GetChangesSinceScan();
	if (FPjcScanDraft::IsChanged() || Changes.Num() == 0) {
		return FText::FromString(When);
	}

	// what changed since, the newest first
	TArray<FString> Lines;
	const auto AddCount = [&Lines](const int32 Num, const TCHAR* What) {
		if (Num > 0) {
			Lines.Add(FString::Printf(TEXT("%s %s"), *PjcFormat::Count(Num), What));
		}
	};
	AddCount(Changes.NumAdded, TEXT("added"));
	AddCount(Changes.NumRemoved, TEXT("removed"));
	AddCount(Changes.NumRenamed, TEXT("renamed"));
	AddCount(Changes.NumSaved, TEXT("saved"));
	const FString Counts = FString::Join(Lines, TEXT(" \u00B7 "));
	TArray<FString> Names;
	for (int32 Index = Changes.Recent.Num() - 1; Index >= 0; --Index) {
		Names.Add(FPackageName::GetShortName(Changes.Recent[Index]));
	}
	return FText::FromString(When + TEXT("\nSince: ") + Counts + TEXT("\n") + FString::Join(Names, TEXT(", ")));
}

bool SPjcScanBar::IsCleanEnabled() const {
	const FPjcScanResult& Result = UPjcSubsystem::GetScanResult();
	return Result.IsValid() && !NeedsRescan() && Result.Unused.Num() + Result.FoldersEmpty.Num() > 0 && !UPjcSubsystem::HasUnsavedAssets();
}

FText SPjcScanBar::GetCleanToolTip() const {
	const FPjcScanResult& Result = UPjcSubsystem::GetScanResult();
	if (!Result.IsValid()) {
		return FText::FromString(TEXT("Scan project first"));
	}
	if (NeedsRescan()) {
		return FText::FromString(TEXT("Scan results are outdated. Scan again first"));
	}
	if (UPjcSubsystem::HasUnsavedAssets()) {
		return FText::FromString(TEXT("Unsaved assets. Save all, then scan again"));
	}
	if (Result.Unused.Num() + Result.FoldersEmpty.Num() == 0) {
		return FText::FromString(TEXT("Nothing to delete. No unused assets or empty folders"));
	}
	return FText::FromString(TEXT("Deletes all unused assets and empty folders"));
}
