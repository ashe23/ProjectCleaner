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
#include "Misc/PackageName.h"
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
			TArray<FName> Packages;
			for (const UPackage* Package : Dirty) Packages.Add(Package->GetFName());
			return SPjcAssetList::FindAssets(Packages);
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

	FPjcWindowView MakeLoading(const TCHAR* Title) {
		FPjcWindowView View = MakeView(Title, TEXT("Scan"), TEXT("Link"), TEXT("Assets are still loading"), TEXT("Try again when they are loaded."));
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

	FPjcWindowView MakeRedirectorsKept(const FPjcRedirectorFixResult& Result) {
		const int32 NumKept = Result.Kept.Num();
		const int32 NumDeleted = Result.Deleted.Num();
		const FString Total = PjcFormat::Plural(NumDeleted + NumKept, TEXT("redirector"));
		const FString Heading = NumDeleted > 0 ? FString::Printf(TEXT("%s of %s fixed"), *PjcFormat::Count(NumDeleted), *Total)
											   : FString {TEXT("No redirector was fixed")};
		FString Text = NumKept == 1 ? TEXT("1 redirector still works. You can fix it later.")
									: PjcFormat::Count(NumKept) + TEXT(" redirectors still work. You can fix them later.");
		if (Result.NumResaved > 0) {
			Text += TEXT(" ") + PjcFormat::Plural(Result.NumResaved, TEXT("asset")) + (Result.NumResaved == 1 ? TEXT(" is") : TEXT(" are"))
				+ TEXT(" saved with the new path.");
		}
		FPjcWindowView View = MakeView(TEXT("Issues"), TEXT("Issues"), TEXT("Yellow"), Heading, Text);
		FPjcTable Table;
		Table.Columns.SetNum(3);
		Table.Columns[0].Label = TEXT("Redirector");
		Table.Columns[1].Label = TEXT("Reason");
		Table.Columns[1].Fill = 1.2f;
		Table.Columns[2].Label = TEXT("Next step");
		Table.Columns[2].Fill = 1.4f;
		for (const auto& Pair : Result.Kept) {
			FPjcTableRow& Row = Table.Rows.AddDefaulted_GetRef();
			const FString Name = FPackageName::GetShortName(Pair.Key);
			const FString Next = Result.KeptHints.FindRef(Pair.Key);
			Row.Cells = {Name, Pair.Value, Next};
			Row.ToolTipTitle = Name;
			Row.ToolTip = Pair.Value;
			Row.ToolTipMore = Next;
		}
		View.Width = 760.0f;
		View.Parts.Add({SNew(SPjcTable).Table(Table), true});
		View.SetRestoreFooter();
		AddButton(View, TEXT("Done"), EPjcWindowButton::Main);
		return View;
	}

	FPjcWindowView MakeNotRepaired(const FString& Name, const FString& Error) {
		FPjcWindowView View = MakeView(TEXT("Issues"), TEXT("Link"), TEXT("Red"), Name + TEXT(" was not repaired"), Error + TEXT("."));
		const TCHAR* Next = TEXT("Next: see Output Log, then repair again.");
		if (Error.Contains(TEXT("read-only"))) Next = TEXT("Next: check the file out, then repair again.");
		if (Error.Contains(TEXT("Saving"))) Next = TEXT("Next: close programs that use the file, then repair again.");
		View.Parts.Add({SPjcWindow::MakeNote(Next, TEXT("ProjectCleaner.Color.Link"), View.Width)});
		AddButton(View, LabelLog);
		AddButton(View, TEXT("Close"));
		return View;
	}

	FPjcWindowView MakeNotLoaded(const TArray<FName>& Packages) {
		const bool bOne = Packages.Num() == 1;
		const FString Heading = PjcFormat::Plural(Packages.Num(), TEXT("asset")) + TEXT(" could not be loaded");
		const TCHAR* Text
			= bOne ? TEXT("The list does not show where it sets its references.") : TEXT("The list does not show where they set their references.");
		FPjcWindowView View = MakeView(TEXT("Inspector"), TEXT("Issues"), TEXT("Yellow"), Heading, Text);
		const TArray<FAssetData> Assets = SPjcAssetList::FindAssets(Packages);
		if (Assets.Num() > 0) View.Parts.Add({SNew(SPjcAssetList).Assets(Assets), true});
		AddButton(View, LabelLog);
		AddButton(View, TEXT("Close"));
		return View;
	}

	FPjcWindowView MakeNoCollection() {
		const TCHAR* Text = TEXT("Saving failed. The Output Log has the reason.");
		FPjcWindowView View = MakeView(TEXT("Inspector"), TEXT("Issues"), TEXT("Yellow"), TEXT("The collection was not made"), Text);
		View.FooterText = TEXT("Nothing was changed");
		AddButton(View, LabelLog);
		AddButton(View, TEXT("Close"));
		return View;
	}

	TArray<FAssetData> GetEditedAssets(const TArray<UObject*>& Edited) {
		TArray<FAssetData> Assets;
		for (const UObject* Asset : Edited) {
			// some editors also list their own temporary objects, the material editor a copy and its preview parameters
			if (Asset && !Asset->HasAnyFlags(RF_Transient) && Asset->GetOutermost() != GetTransientPackage()) Assets.Add(FAssetData {Asset});
		}
		return Assets;
	}

	FPjcWindowView MakeEditorsOpen() {
		TArray<FAssetData> Assets;
		if (GEditor) Assets = GetEditedAssets(GEditor->GetEditorSubsystem<UAssetEditorSubsystem>()->GetAllEditedAssets());
		const bool bOne = Assets.Num() == 1;
		const TCHAR* Heading = bOne ? TEXT("Close 1 asset editor first") : TEXT("Close all asset editors first");
		const TCHAR* Text
			= bOne ? TEXT("It did not close by itself. Nothing was deleted.") : TEXT("They did not close by themselves. Nothing was deleted.");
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
