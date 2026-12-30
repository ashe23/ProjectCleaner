// Copyright Ashot Barkhudaryan. All Rights Reserved.

#include "Slate/PjcActions.h"
#include "Slate/SPjcDeleteDialog.h"
#include "Slate/SPjcWindow.h"
#include "Slate/PjcProblems.h"
#include "Slate/SPjcScanBar.h"
#include "PjcFormat.h"
#include "PjcScanDraft.h"
#include "PjcSettings.h"
#include "PjcShim.h"
#include "PjcStyles.h"
#include "PjcSubsystem.h"
#include "PjcUnused.h"
#include "Pjc.h"
// Engine Headers
#include "FileHelpers.h"
#include "Framework/Docking/TabManager.h"
#include "Framework/Notifications/NotificationManager.h"
#include "Widgets/Notifications/SNotificationList.h"

namespace PjcActions
{
	namespace
	{
		int32 NumDirty() {
			TArray<UPackage*> Dirty;
			FEditorFileUtils::GetDirtyWorldPackages(Dirty);
			FEditorFileUtils::GetDirtyContentPackages(Dirty);
			return Dirty.Num();
		}

		TArray<FAssetData> GetScannedAssets(const TArray<FName>& Packages) {
			const TSet<FName> Wanted {Packages};
			return UPjcSubsystem::GetScanResult().Assets.FilterByPredicate([&Wanted](const FAssetData& Asset) {
				return Wanted.Contains(Asset.PackageName);
			});
		}

		// Scans again and leaves out the packages that are used by now. False when the scan did not run
		bool ScanAndLeaveOutUsed(TArray<FName>& Packages) {
			TSet<FName> UsedBefore;
			for (const auto& Pair : UPjcSubsystem::GetScanResult().Usage) {
				if (Pair.Value.bUsed) UsedBefore.Add(Pair.Key);
			}
			if (!SPjcScanBar::ScanProject()) return false;

			const TArray<FName> UsedNow = LeaveOutNewlyUsed(UsedBefore, UPjcSubsystem::GetScanResult().Usage, Packages);
			if (UsedNow.Num() == 0) return true;

			for (const FName Package : UsedNow) {
				UE_LOG(LogProjectCleaner, Warning, TEXT("Kept, used since the last scan: %s"), *Package.ToString());
			}
			PjcProblems::Show(PjcProblems::MakeUsedNow(GetScannedAssets(UsedNow)));
			return true;
		}

		// Before a delete: the saved files and the newest results. The editor reports changed assets, but not changed
		// packaging settings or source files, so the scan always runs
		bool PrepareDelete(TArray<FName>& Packages) {
			const bool bOutdated = SPjcScanBar::NeedsRescan();
			if (Packages.Num() == 0 || !ResultsAreCurrent(&Packages)) return false;

			bool bSaved = false;
			if (!SaveForDelete(&bSaved)) return false;

			if ((bSaved || !bOutdated) && !ScanAndLeaveOutUsed(Packages)) return false;
			return Packages.Num() > 0 && ResultsAreCurrent();
		}
	}	// namespace

	int32 CountOnlyKeptBy(const FPjcScanResult& Result, const TArray<FName>& Packages) {
		const TSet<FName> Marked {Packages};
		TSet<FName> Seen;
		TArray<FName> Stack;
		for (const auto& Pair : Result.Usage) {
			if (FPjcScanResult::IsReviewReason(Pair.Value.Reason) && !Marked.Contains(Pair.Key)) {
				Seen.Add(Pair.Key);
				Stack.Add(Pair.Key);
			}
		}
		TArray<FName> Uses;
		while (Stack.Num() > 0) {
			Uses.Reset();
			UPjcSubsystem::GetModuleAssetRegistry().Get().GetDependencies(PjcShim::PopArray(Stack), Uses);
			for (const FName Use : Uses) {
				if (Seen.Contains(Use) || !Result.Usage.Contains(Use)) continue;

				Seen.Add(Use);
				Stack.Add(Use);
			}
		}

		int32 Num = 0;
		for (const auto& Pair : Result.Status) {
			if (Pair.Value != EPjcAssetStatus::Review || Marked.Contains(Pair.Key) || Seen.Contains(Pair.Key)) continue;

			Num += Marked.Contains(Result.GetChainRoot(Pair.Key)) ? 1 : 0;
		}
		return Num;
	}

	TArray<FName> LeaveOutNewlyUsed(const TSet<FName>& UsedBefore, const TMap<FName, FPjcAssetUsage>& Usage, TArray<FName>& Packages) {
		TArray<FName> UsedNow;
		Packages.RemoveAll([&Usage, &UsedBefore, &UsedNow](const FName Package) {
			const FPjcAssetUsage* Now = Usage.Find(Package);
			if (!Now || !Now->bUsed || UsedBefore.Contains(Package)) return false;

			UsedNow.Add(Package);
			return true;
		});
		return UsedNow;
	}

	void ShowWarning(const FString& Text) {
		FNotificationInfo Info {FText::FromString(Text)};
		Info.Image = FPjcStyles::Get().GetBrush(TEXT("ProjectCleaner.Icon.Warning"));
		Info.ExpireDuration = 8.0f;
		Info.Hyperlink = FSimpleDelegate::CreateLambda([]() {
			FGlobalTabmanager::Get()->TryInvokeTab(FName {TEXT("OutputLog")});
		});
		Info.HyperlinkText = FText::FromString(TEXT("Show Output Log..."));
		FSlateNotificationManager::Get().AddNotification(Info);
	}

	bool ResultsAreCurrent(TArray<FName>* Packages) {
		if (!SPjcScanBar::NeedsRescan()) return true;
		if (!PjcProblems::Show(PjcProblems::MakeOutdated())) return false;

		if (FPjcScanDraft::IsChanged()) FPjcScanDraft::Get().ApplyToSettings();
		if (Packages) {
			ScanAndLeaveOutUsed(*Packages);
		}
		else {
			SPjcScanBar::ScanProject();
		}
		return !SPjcScanBar::NeedsRescan();
	}

	bool SaveForDelete(bool* OutSaved) {
		if (OutSaved) *OutSaved = false;
		if (NumDirty() == 0) {
			UPjcSubsystem::ReadSavedFiles();
			return true;
		}

		while (!UPjcSubsystem::SaveUnsavedAssets()) {
			if (!PjcProblems::Show(PjcProblems::MakeUnsaved(true))) return false;
		}
		UPjcSubsystem::ReadSavedFiles();
		if (OutSaved) *OutSaved = true;
		return true;
	}

	bool DeleteWithGroup(const TArray<FName>& InPackages) {
		TArray<FName> Packages = InPackages;
		if (!PrepareDelete(Packages)) return false;

		const FPjcScanResult& Result = UPjcSubsystem::GetScanResult();

		// a used asset that references them would break: refused, they are not deleted alone
		TArray<FName> Holders;
		FPjcUnusedTree::GetUsedHolders(Result, Packages, Holders);
		if (Holders.Num() > 0) {
			PjcProblems::Show(PjcProblems::MakeStillUsed(GetScannedAssets(Holders)));
			return false;
		}

		TArray<FName> GroupPackages;
		FPjcUnusedTree::GetDeleteGroup(Result, Packages, GroupPackages);

		// asset data of scanned assets and redirectors
		TMap<FName, const FAssetData*> ByPackage;
		for (const auto& Asset : Result.Assets) {
			ByPackage.Add(Asset.PackageName, &Asset);
		}
		for (const auto& Asset : Result.Redirectors) {
			ByPackage.Add(Asset.PackageName, &Asset);
		}
		const auto ToAssets = [&ByPackage](const TArray<FName>& Names, TArray<FAssetData>& Out) {
			for (const FName Name : Names) {
				if (const FAssetData* const* Found = ByPackage.Find(Name)) {
					Out.Add(**Found);
				}
			}
		};
		TArray<FAssetData> Selected;
		TArray<FAssetData> With;
		ToAssets(Packages, Selected);
		ToAssets(GroupPackages, With);

		if (!SPjcDeleteDialog::Confirm(Selected, With, UPjcSubsystem::GetLastCleanupKept())) return false;

		TArray<FAssetData> All = Selected;
		All.Append(With);
		const bool bDeleted = UPjcSubsystem::DeleteAssets(All, true, false);
		const TArray<FAssetData> Left = All.FilterByPredicate([](const FAssetData& Asset) {
			return FPackageName::DoesPackageExist(Asset.PackageName.ToString());
		});
		const TMap<FName, FPjcKept> KeptNow = UPjcSubsystem::GetLastCleanupKept();
		SPjcScanBar::ScanProject();
		if (Left.Num() == 0) {
			const FString Message = TEXT("Deleted ") + PjcFormat::Plural(All.Num(), TEXT("asset"));
			UPjcSubsystem::ShowNotification(Message, SNotificationItem::CS_Success, 3.0f);
		}
		else {
			// it can end before the first asset: an asset editor did not close, or its asset was saved
			const bool bStarted = bDeleted || Left.Num() < All.Num() || KeptNow.Num() > 0;
			PjcProblems::Show(bStarted ? PjcProblems::MakeAssetsKept(All.Num() - Left.Num(), Left, KeptNow) : PjcProblems::MakeNotStarted());
		}
		return Left.Num() < All.Num();
	}

	void MarkUnused(const TArray<FName>& Packages) {
		const FPjcScanResult& Result = UPjcSubsystem::GetScanResult();
		TArray<FString> Paths;
		TArray<FAssetData> Assets;
		TArray<int64> Sizes;
		int64 Size = 0;
		for (const auto& Asset : Result.Assets) {
			if (!Packages.Contains(Asset.PackageName)) continue;

			Paths.Add(PjcShim::GetObjectPathString(Asset));
			Assets.Add(Asset);
			Sizes.Add(Result.GetSize(Asset.PackageName));
			Size += Sizes.Last();
		}
		if (Paths.Num() == 0) return;

		// the assets to review only they keep go with them
		const int32 NumWith = CountOnlyKeptBy(Result, Packages);

		const bool bOne = Assets.Num() == 1;
		FPjcWindowView View;
		View.Title = TEXT("Issues");
		View.Icon = TEXT("Tag");
		View.Heading = FString::Printf(TEXT("Mark %s unused"), *PjcFormat::Plural(Assets.Num(), TEXT("asset")));
		View.Text
			= bOne ? TEXT("Nothing is deleted now. It moves to the list Unused.") : TEXT("Nothing is deleted now. They move to the list Unused.");
		View.Parts.Add({SNew(SPjcAssetList).Assets(Assets), true});
		if (NumWith > 0) {
			const FString More
				= PjcFormat::Count(NumWith) + (NumWith == 1 ? TEXT(" more asset to review becomes") : TEXT(" more assets to review become"));
			const FString With = More + (bOne ? TEXT(" unused: only this asset uses ") : TEXT(" unused: only these assets use "))
				+ (NumWith == 1 ? TEXT("it.") : TEXT("them."));
			View.Parts.Add({SPjcWindow::MakeNote(With, TEXT("ProjectCleaner.Color.Yellow"), View.Width)});
		}
		View.FooterText = TEXT("Your team shares these marks");
		View.FooterToolTip = TEXT("Saved in Config/DefaultEditor.ini. To undo it: Issues \u203A Assets to review \u203A Marked unused");
		View.Buttons.SetNum(2);
		View.Buttons[0].Label = TEXT("Cancel");
		View.Buttons[1].Label = TEXT("Mark unused");
		View.Buttons[1].Look = EPjcWindowButton::Main;
		if (SPjcWindow::Show(View) != 1) return;

		UPjcAssetExcludeSettings* Settings = GetMutableDefault<UPjcAssetExcludeSettings>();
		for (const auto& Path : Paths) {
			Settings->MarkedUnusedAssets.AddUnique(TSoftObjectPtr<UObject> {FSoftObjectPath {Path}});
		}
		PjcShim::UpdateDefaultConfigFile(Settings);

		const FString Message = FString::Printf(
			TEXT("Marked %s asset%s unused"), *PjcFormat::Count(Paths.Num() + NumWith), Paths.Num() + NumWith == 1 ? TEXT("") : TEXT("s")
		);
		UPjcSubsystem::ShowNotification(Message + TEXT(" \u00B7 saved to Config/DefaultEditor.ini"), SNotificationItem::CS_Success, 4.0f);
		SPjcScanBar::ScanProject();
	}

	void RemoveMarks(const TArray<FName>& Packages) {
		const auto IsOneOf = [&Packages](const FString& Path) {
			return Packages.Contains(FName {*FSoftObjectPath {Path}.GetLongPackageName()});
		};
		UPjcAssetExcludeSettings* Settings = GetMutableDefault<UPjcAssetExcludeSettings>();
		const int32 Num = Settings->MarkedUnusedAssets.RemoveAll([&IsOneOf](const TSoftObjectPtr<UObject>& Asset) {
			return IsOneOf(Asset.ToSoftObjectPath().ToString());
		});
		if (Num == 0) return;

		PjcShim::UpdateDefaultConfigFile(Settings);

		const FString Message
			= FString::Printf(TEXT("Removed %s mark%s \u00B7 to review again"), *PjcFormat::Count(Num), Num == 1 ? TEXT("") : TEXT("s"));
		UPjcSubsystem::ShowNotification(Message, SNotificationItem::CS_Success, 4.0f);
		SPjcScanBar::ScanProject();
	}

	FString GetForceDeleteWarning() {
		return TEXT("Same as Force Delete in Content Browser. ")
			TEXT("Clears all references to these assets in memory and in open asset editors, then deletes them. ")
				TEXT("Unsaved changes in these editors can be lost. This cannot be undone.");
	}

	int32 ForceDelete(const TArray<FName>& InPackages, const bool bAsk, const bool bScan, int32* OutInMemory) {
		TArray<FName> Packages = InPackages;
		if (!PrepareDelete(Packages)) return 0;

		// failed to delete before, used by now
		const int32 NumUsed = Packages.RemoveAll([](const FName Package) {
			return UPjcSubsystem::GetScanResult().IsInUse(Package);
		});
		if (NumUsed > 0) {
			const TCHAR* Noun = NumUsed == 1 ? TEXT("asset") : TEXT("assets");
			ShowWarning(FString::Printf(TEXT("%s %s kept: used now"), *PjcFormat::Count(NumUsed), Noun));
		}
		if (Packages.Num() == 0) return 0;

		if (bAsk) {
			TArray<FAssetData> Assets;
			for (const FName Package : Packages) {
				TArray<FAssetData> InPackage;
				UPjcSubsystem::GetModuleAssetRegistry().Get().GetAssetsByPackageName(Package, InPackage, true);
				if (InPackage.Num() > 0) Assets.Add(InPackage[0]);
			}
			if (!SPjcDeleteDialog::ConfirmForce(Assets, UPjcSubsystem::GetLastCleanupKept())) return 0;
		}

		const int32 NumGone = UPjcSubsystem::ForceDeleteAssets(Packages);
		int32 NumInMemory = 0;
		for (const FName Package : Packages) {
			if (!FPackageName::DoesPackageExist(Package.ToString()) && FindPackage(nullptr, *Package.ToString())) ++NumInMemory;
		}
		if (OutInMemory) *OutInMemory = NumInMemory;
		if (bAsk) {
			FString Text
				= FString::Printf(TEXT("Force deleted %s of %s"), *PjcFormat::Count(NumGone), *PjcFormat::Plural(Packages.Num(), TEXT("asset")));
			if (NumInMemory > 0) Text += TEXT(". Restart the editor to remove them from the lists");
			UPjcSubsystem::ShowNotification(Text, NumGone == Packages.Num() ? SNotificationItem::CS_Success : SNotificationItem::CS_Fail, 5.0f);
		}
		if (bScan) SPjcScanBar::ScanProject();
		return NumGone;
	}

	void Exclude(const TArray<FString>& Folders, const TArray<FString>& Classes, const TArray<FString>& Assets, const FString& Message) {
		// other changed settings still need a scan
		const bool bOnlyThese = !FPjcScanDraft::IsChanged() && !UPjcSubsystem::HasSettingsChanges();
		UPjcAssetExcludeSettings* Settings = GetMutableDefault<UPjcAssetExcludeSettings>();
		for (const auto& Folder : Folders) {
			if (!Settings->ExcludedFolders.ContainsByPredicate([&Folder](const FDirectoryPath& Path) {
					return Path.Path.Equals(Folder);
				})) {
				Settings->ExcludedFolders.Add(FDirectoryPath {Folder});
			}
		}
		for (const auto& Class : Classes) {
			Settings->ExcludedClasses.AddUnique(TSoftClassPtr<UObject> {FSoftObjectPath {Class}});
		}
		for (const auto& Asset : Assets) {
			Settings->ExcludedAssets.AddUnique(TSoftObjectPtr<UObject> {FSoftObjectPath {Asset}});
		}
		PjcShim::UpdateDefaultConfigFile(Settings);

		// an edited draft keeps its edits and gets the exclusions too, so Rescan does not drop them
		FPjcScanDraft& Draft = FPjcScanDraft::Get();
		for (const auto& Folder : Folders) {
			Draft.ExcludedFolders.AddUnique(Folder);
		}
		for (const auto& Class : Classes) {
			Draft.ExcludedClasses.AddUnique(Class);
		}
		for (const auto& Asset : Assets) {
			Draft.ExcludedAssets.AddUnique(Asset);
		}
		FPjcScanDraft::OnEdited().Broadcast();

		UPjcSubsystem::ShowNotification(Message + TEXT(" \u00B7 saved to Config/DefaultEditor.ini"), SNotificationItem::CS_Success, 4.0f);
		// an exclusion only keeps more assets: the last result takes it at once
		if (!bOnlyThese || !UPjcSubsystem::ApplyExclusionsInPlace()) {
			SPjcScanBar::ScanProject();
		}
	}

	void RemoveExclusions(const TArray<FString>& Folders, const TArray<FString>& Classes, const TArray<FString>& Assets, const FString& Message) {
		UPjcAssetExcludeSettings* Settings = GetMutableDefault<UPjcAssetExcludeSettings>();
		Settings->ExcludedFolders.RemoveAll([&Folders](const FDirectoryPath& Path) {
			return Folders.Contains(Path.Path);
		});
		Settings->ExcludedClasses.RemoveAll([&Classes](const TSoftClassPtr<UObject>& Class) {
			return Classes.Contains(Class.ToSoftObjectPath().ToString());
		});
		Settings->ExcludedAssets.RemoveAll([&Assets](const TSoftObjectPtr<UObject>& Asset) {
			return Assets.Contains(Asset.ToSoftObjectPath().ToString());
		});
		PjcShim::UpdateDefaultConfigFile(Settings);

		// an edited draft keeps its other edits
		FPjcScanDraft& Draft = FPjcScanDraft::Get();
		Draft.ExcludedFolders.RemoveAll([&Folders](const FString& Folder) {
			return Folders.Contains(Folder);
		});
		Draft.ExcludedClasses.RemoveAll([&Classes](const FString& Class) {
			return Classes.Contains(Class);
		});
		Draft.ExcludedAssets.RemoveAll([&Assets](const FString& Asset) {
			return Assets.Contains(Asset);
		});
		FPjcScanDraft::OnEdited().Broadcast();

		UPjcSubsystem::ShowNotification(Message + TEXT(" \u00B7 saved to Config/DefaultEditor.ini"), SNotificationItem::CS_Success, 4.0f);
		SPjcScanBar::ScanProject();
	}
}	// namespace PjcActions
