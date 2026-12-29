// Copyright Ashot Barkhudaryan. All Rights Reserved.

#include "Slate/PjcProblems.h"
#include "Slate/PjcWidgets.h"
#include "Slate/SPjcTable.h"
#include "Pjc.h"
#include "PjcFormat.h"
#include "PjcSubsystem.h"
// Engine Headers
#include "Editor.h"
#include "FileHelpers.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Docking/TabManager.h"
#include "Misc/App.h"
#include "Misc/Paths.h"
#include "Subsystems/AssetEditorSubsystem.h"

namespace PjcProblems
{
	namespace
	{
		const TCHAR* const LabelLog = TEXT("Output Log");

		FPjcWindowView MakeView(const TCHAR* Title, const FName Icon, const FName Color, const FString& Heading, const FString& Text) {
			FPjcWindowView View;
			View.Title = Title;
			View.Icon = Icon;
			View.Color = Color;
			View.Heading = Heading;
			View.Text = Text;
			return View;
		}

		void AddButton(FPjcWindowView& View, const TCHAR* Label, const EPjcWindowButton Look = EPjcWindowButton::Plain) {
			FPjcWindowButton& Button = View.Buttons.AddDefaulted_GetRef();
			Button.Label = Label;
			Button.Look = Look;
			if (Label == LabelLog) Button.ToolTip = TEXT("Closes this window and shows all messages of this action");
		}

		TArray<FAssetData> GetUnsavedAssets() {
			TArray<UPackage*> Dirty;
			FEditorFileUtils::GetDirtyWorldPackages(Dirty);
			FEditorFileUtils::GetDirtyContentPackages(Dirty);
			TArray<FAssetData> Assets;
			for (const UPackage* Package : Dirty) {
				TArray<FAssetData> InPackage;
				UPjcSubsystem::GetModuleAssetRegistry().Get().GetAssetsByPackageName(Package->GetFName(), InPackage);
				if (InPackage.Num() > 0) Assets.Add(InPackage[0]);
			}
			return Assets;
		}
	}	// namespace

	bool Show(const FPjcWindowView& View) {
		UE_LOG(LogProjectCleaner, Warning, TEXT("%s. %s"), *View.Heading, *View.Text);
		if (IsRunningCommandlet() || !FSlateApplication::IsInitialized()) return false;
		if (FApp::IsUnattended() || GIsAutomationTesting) {
			UPjcSubsystem::ShowNotificationWithOutputLog(View.Heading, SNotificationItem::CS_Fail, 5.0f);
			return false;
		}

		const int32 Clicked = SPjcWindow::Show(View);
		if (View.Buttons.IsValidIndex(Clicked) && View.Buttons[Clicked].Label.Equals(LabelLog)) {
			FGlobalTabmanager::Get()->TryInvokeTab(FName {TEXT("OutputLog")});
		}
		return Clicked == View.Buttons.Num() - 1;
	}

	FPjcWindowView MakeLoading() {
		FPjcWindowView View
			= MakeView(TEXT("Scan"), TEXT("Scan"), TEXT("Link"), TEXT("Assets are still loading"), TEXT("Scan again when they are loaded."));
		View.FooterText = TEXT("Nothing was changed");
		AddButton(View, TEXT("Close"));
		return View;
	}

	FPjcWindowView MakeNoReferences() {
		const TCHAR* Text = TEXT("It was started with the option -NoDependsGathering. Remove the option, then start the editor again.");
		FPjcWindowView View = MakeView(TEXT("Scan"), TEXT("Issues"), TEXT("Yellow"), TEXT("This editor cannot scan"), Text);
		AddButton(View, TEXT("Close"));
		return View;
	}

	FPjcWindowView MakeScanFailed() {
		FPjcWindowView View = MakeView(
			TEXT("Scan"), TEXT("Issues"), TEXT("Yellow"), TEXT("Scan failed"), TEXT("Wait a moment, then scan again. The Output Log has the reason.")
		);
		View.FooterText = TEXT("The last results stay");
		AddButton(View, LabelLog);
		AddButton(View, TEXT("Close"));
		AddButton(View, TEXT("Scan again"), EPjcWindowButton::Main);
		return View;
	}

	FPjcWindowView MakeUnsaved(const bool bDelete) {
		const TArray<FAssetData> Assets = GetUnsavedAssets();
		const FString Num = Assets.Num() == 0
			? FString {TEXT("Some assets are not saved. ")}
			: PjcFormat::Plural(Assets.Num(), TEXT("asset")) + (Assets.Num() == 1 ? TEXT(" is") : TEXT(" are")) + TEXT(" not saved. ");
		const TCHAR* Why = bDelete ? TEXT("Unsaved work can use the assets that you delete.") : TEXT("The scan reads only saved files.");
		const TCHAR* Heading = bDelete ? TEXT("Nothing was deleted") : TEXT("Nothing was scanned");
		FPjcWindowView View = MakeView(bDelete ? TEXT("Assets") : TEXT("Scan"), TEXT("Save"), TEXT("Yellow"), Heading, Num + Why);
		if (Assets.Num() > 0) View.Parts.Add({SNew(SPjcAssetList).Assets(Assets), true});
		AddButton(View, TEXT("Cancel"));
		AddButton(View, TEXT("Save and continue"), EPjcWindowButton::Main);
		return View;
	}

	FPjcWindowView MakeEditorsOpen() {
		TArray<FAssetData> Assets;
		if (GEditor) {
			for (UObject* Asset : GEditor->GetEditorSubsystem<UAssetEditorSubsystem>()->GetAllEditedAssets()) {
				if (Asset) Assets.Add(FAssetData {Asset});
			}
		}
		const FString Heading = Assets.Num() == 1 ? FString {TEXT("Close 1 asset editor first")} : FString {TEXT("Close all asset editors first")};
		const TCHAR* Text = TEXT("They did not close by themselves. Nothing was deleted.");
		FPjcWindowView View = MakeView(TEXT("Clean project"), TEXT("Lock"), TEXT("Yellow"), Heading, Text);
		if (Assets.Num() > 0) View.Parts.Add({SNew(SPjcAssetList).Assets(Assets).CanOpen(true), true});
		AddButton(View, TEXT("Cancel"));
		AddButton(View, TEXT("Try again"), EPjcWindowButton::Main);
		return View;
	}

	FPjcWindowView MakeOutdated() {
		const TCHAR* Text = TEXT("The project or the scan settings changed after the last scan. Nothing was deleted.");
		FPjcWindowView View = MakeView(TEXT("Assets"), TEXT("Scan"), TEXT("Yellow"), TEXT("Scan again first"), Text);
		View.FooterText = TEXT("Then the delete window opens again");
		AddButton(View, TEXT("Cancel"));
		AddButton(View, TEXT("Scan and continue"), EPjcWindowButton::Main);
		return View;
	}

	FPjcWindowView MakeStillUsed(const TArray<FAssetData>& Holders) {
		const TCHAR* Text = TEXT("Remove the references in these assets first.");
		FPjcWindowView View = MakeView(TEXT("Assets"), TEXT("Lock"), TEXT("Yellow"), TEXT("Cannot delete: still used"), Text);
		View.Parts.Add({SNew(SPjcAssetList).Assets(Holders).CanOpen(true), true});
		View.FooterText = TEXT("Nothing was deleted");
		AddButton(View, TEXT("Close"));
		return View;
	}

	FPjcWindowView MakeUsedNow(const TArray<FAssetData>& Assets) {
		const bool bOne = Assets.Num() == 1;
		const FString Heading
			= PjcFormat::Plural(Assets.Num(), TEXT("asset")) + (bOne ? TEXT(" stays: it is used now") : TEXT(" stay: they are used now"));
		const FString Text = FString {TEXT("Something started to use ")} + (bOne ? TEXT("it") : TEXT("them")) + TEXT(" after the last scan.");
		FPjcWindowView View = MakeView(TEXT("Assets"), TEXT("Ok"), TEXT("Link"), Heading, Text);
		View.Parts.Add({SNew(SPjcAssetList).Assets(Assets), true});
		AddButton(View, TEXT("Done"), EPjcWindowButton::Main);
		return View;
	}

	FPjcWindowView MakeNotStarted() {
		const TCHAR* Text = TEXT("An asset editor is still open, or assets were saved when their editors closed. Scan again, then delete.");
		FPjcWindowView View = MakeView(TEXT("Assets"), TEXT("Lock"), TEXT("Yellow"), TEXT("Nothing was deleted"), Text);
		AddButton(View, LabelLog);
		AddButton(View, TEXT("Close"));
		return View;
	}

	FPjcWindowView MakeAssetsKept(const int32 NumDeleted, const TArray<FAssetData>& Assets, const TMap<FName, FPjcKept>& Kept) {
		const FString Heading
			= FString::Printf(TEXT("%s deleted, %s not deleted"), *PjcFormat::Plural(NumDeleted, TEXT("asset")), *PjcFormat::Count(Assets.Num()));
		FPjcWindowView View
			= MakeView(TEXT("Assets"), TEXT("Issues"), TEXT("Yellow"), Heading, TEXT("Issues \u203A Delete failed has the next steps."));
		TArray<FString> Why;
		for (const auto& Asset : Assets) {
			const FPjcKept* Found = Kept.Find(Asset.PackageName);
			Why.Add(Found ? Found->GetText() : FString {TEXT("Reason unknown")});
		}
		View.Parts.Add({SNew(SPjcAssetList).Assets(Assets).Why(Why), true});
		AddButton(View, LabelLog);
		AddButton(View, TEXT("Done"), EPjcWindowButton::Main);
		return View;
	}

	FPjcWindowView MakeFilesKept(const int32 NumDeleted, const TMap<FString, FPjcKept>& Kept, const bool bFolders) {
		const FString Heading = FString::Printf(
			TEXT("%s deleted, %s not deleted"),
			*PjcFormat::Plural(NumDeleted, bFolders ? TEXT("folder") : TEXT("file")),
			*PjcFormat::Count(Kept.Num())
		);
		FPjcWindowView View = MakeView(TEXT("Issues"), TEXT("Issues"), TEXT("Yellow"), Heading, FString {});
		FPjcTable Table;
		Table.Columns.SetNum(3);
		Table.Columns[0].Label = bFolders ? TEXT("Folder") : TEXT("File");
		Table.Columns[1].Label = TEXT("Reason");
		Table.Columns[2].Label = TEXT("Next step");
		Table.Columns[2].Fill = 1.4f;
		for (const auto& Pair : Kept) {
			FPjcTableRow& Row = Table.Rows.AddDefaulted_GetRef();
			const FString Name = FPaths::GetCleanFilename(Pair.Key);
			Row.Cells = {Name, Pair.Value.GetText(), Pair.Value.GetToDo()};
			Row.ToolTipTitle = Name;
			Row.ToolTip = Pair.Key;
		}
		View.Width = 700.0f;
		View.Parts.Add({SNew(SPjcTable).Table(Table), true});
		AddButton(View, LabelLog);
		AddButton(View, TEXT("Done"), EPjcWindowButton::Main);
		return View;
	}
}	// namespace PjcProblems
