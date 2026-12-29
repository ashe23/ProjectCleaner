// Copyright Ashot Barkhudaryan. All Rights Reserved.

#include "Slate/SPjcDeleteDialog.h"
#include "Slate/PjcWidgets.h"
#include "Slate/SPjcTable.h"
#include "PjcFormat.h"
#include "PjcSubsystem.h"

namespace
{
	// unity builds join files: names unique to this file
	int64 PjcDeleteDialogSize(const TArray<FAssetData>& Assets) {
		int64 Size = 0;
		for (const auto& Asset : Assets) {
			Size += UPjcSubsystem::GetAssetSize(Asset);
		}
		return Size;
	}

	TArray<FString> PjcDeleteDialogWhy(const TArray<FAssetData>& Assets, const TMap<FName, FPjcKept>& Kept, const TCHAR* Before) {
		TArray<FString> Why;
		for (const auto& Asset : Assets) {
			const FPjcKept* Found = Kept.Find(Asset.PackageName);
			Why.Add(Found ? Before + Found->GetText() : FString {});
		}
		return Why;
	}

	FPjcWindowView PjcDeleteDialogView(const TCHAR* Title, const FString& Heading, const FString& Confirm) {
		FPjcWindowView View;
		View.Title = Title;
		View.Icon = TEXT("Clean");
		View.Color = TEXT("Red");
		View.Heading = Heading;
		View.SetRestoreFooter();
		View.Buttons.SetNum(2);
		View.Buttons[0].Label = TEXT("Cancel");
		View.Buttons[1].Label = Confirm;
		View.Buttons[1].Look = EPjcWindowButton::Danger;
		return View;
	}
}	// namespace

FPjcWindowView SPjcDeleteDialog::MakeView(const TArray<FAssetData>& Selected, const TArray<FAssetData>& With, const TMap<FName, FPjcKept>& Kept) {
	const FString All = TEXT("Delete ") + PjcFormat::Plural(Selected.Num() + With.Num(), TEXT("asset"));
	const FString OnDisk = PjcFormat::Size(PjcDeleteDialogSize(Selected) + PjcDeleteDialogSize(With)) + TEXT(" on disk.");
	const TArray<FString> WhySelected = PjcDeleteDialogWhy(Selected, Kept, TEXT("Failed last time: "));

	FPjcWindowView View = PjcDeleteDialogView(TEXT("Assets"), All, All);
	View.Text = OnDisk;
	if (With.Num() == 0) {
		View.Parts.Add({SNew(SPjcAssetList).Assets(Selected).Why(WhySelected), true});
	}
	else {
		// more than the user selected: the heading says it, and the list shows which
		const FString NumWith = PjcFormat::Count(With.Num());
		View.Heading = TEXT("Delete ") + PjcFormat::Plural(Selected.Num(), TEXT("selected asset"));
		View.HeadingMore = FString::Printf(TEXT("and %s more"), *NumWith);
		const FString Uses = With.Num() == 1 ? FString {TEXT("The other one uses your selection. ")}
											 : FString::Printf(TEXT("The other %s use your selection. "), *NumWith);
		View.Text = Uses + OnDisk;
		View.Width = 640.0f;
		const FString SelectedTitle = TEXT("Selected \u00B7 ") + PjcFormat::Count(Selected.Num());
		View.Parts.Add({PjcWidgets::MakeCardTitle(SelectedTitle)});
		View.Parts.Add({SNew(SPjcAssetList).Assets(Selected).Why(WhySelected).NumVisible(3)});
		View.Parts.Add({PjcWidgets::MakeCardTitle(TEXT("Also deleted \u00B7 ") + NumWith)});
		const TArray<FString> WhyWith = PjcDeleteDialogWhy(With, Kept, TEXT("Failed last time: "));
		View.Parts.Add({SNew(SPjcAssetList).Assets(With).Why(WhyWith), true});
	}

	for (const auto& Asset : Selected) {
		const FPjcKept* Found = Kept.Find(Asset.PackageName);
		if (!Found || Found->Cause != EPjcKeptCause::InMemory) continue;

		const TCHAR* Again = TEXT("Close the editors that use it first, or it can fail again.");
		View.Parts.Add({SPjcWindow::MakeNote(Again, TEXT("ProjectCleaner.Color.Yellow"), View.Width)});
		break;
	}
	return View;
}

bool SPjcDeleteDialog::Confirm(const TArray<FAssetData>& Selected, const TArray<FAssetData>& With, const TMap<FName, FPjcKept>& Kept) {
	return Selected.Num() > 0 && SPjcWindow::Show(MakeView(Selected, With, Kept)) == 1;
}

bool SPjcDeleteDialog::ConfirmForce(const TArray<FAssetData>& Assets, const TMap<FName, FPjcKept>& Kept) {
	const FString What = TEXT("Force delete ") + PjcFormat::Plural(Assets.Num(), TEXT("asset"));
	FPjcWindowView View = PjcDeleteDialogView(TEXT("Assets"), What, What);
	View.Text = PjcFormat::Size(PjcDeleteDialogSize(Assets)) + TEXT(" on disk.");
	const TCHAR* Risk = TEXT("Clears all references to these assets in the editor. You can lose unsaved changes in open editors.");
	View.Parts.Add({SPjcWindow::MakeNote(Risk, TEXT("ProjectCleaner.Color.Red"), View.Width)});
	View.Parts.Add({SNew(SPjcAssetList).Assets(Assets).Why(PjcDeleteDialogWhy(Assets, Kept, TEXT(""))), true});
	return SPjcWindow::Show(View) == 1;
}

bool SPjcDeleteDialog::ConfirmFiles(const TArray<FString>& Paths, const bool bFolders) {
	const FString Count = PjcFormat::Plural(Paths.Num(), bFolders ? TEXT("folder") : TEXT("file"));
	const FString Heading = bFolders ? PjcFormat::Plural(Paths.Num(), TEXT("empty folder")) : Count;
	FPjcWindowView View = PjcDeleteDialogView(TEXT("Issues"), TEXT("Delete ") + Heading, TEXT("Delete ") + Count);
	if (bFolders) {
		View.FooterIcon = NAME_None;
		View.FooterColor = TEXT("Muted");
		View.FooterText = TEXT("They have no files in them");
		View.FooterToolTip.Reset();
	}
	else {
		int64 Size = 0;
		for (const auto& Path : Paths) {
			Size += FMath::Max<int64>(UPjcSubsystem::GetFileSize(Path), 0);
		}
		View.Text = PjcFormat::Size(Size) + TEXT(" on disk.");
	}
	View.Parts.Add({SNew(SPjcTable).Table(bFolders ? FPjcTable::MakeFolders(Paths) : FPjcTable::MakeFiles(Paths)), true});
	return SPjcWindow::Show(View) == 1;
}
