// Copyright Ashot Barkhudaryan. All Rights Reserved.

#include "Slate/SPjcDialog.h"
#include "Slate/PjcWidgets.h"
#include "Slate/SPjcWindow.h"
#include "PjcFormat.h"
#include "PjcSubsystem.h"
// Engine Headers
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

namespace
{
	// unity builds join files: names unique to this file
	constexpr int32 PjcDialogMaxRows = 60;

	TSharedRef<SWidget> PjcDialogRows(const TArray<TPair<FString, FString>>& Rows) {
		const TSharedRef<SVerticalBox> List = SNew(SVerticalBox);
		for (int32 Index = 0; Index < Rows.Num() && Index < PjcDialogMaxRows; ++Index) {
			// clang-format off
			List->AddSlot().AutoHeight().Padding(FMargin {0.0f, 1.0f})
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().FillWidth(1.0f)
				[
					SNew(STextBlock).Text(FText::FromString(Rows[Index].Key))
				]
				+ SHorizontalBox::Slot().AutoWidth().Padding(FMargin {12.0f, 0.0f, 0.0f, 0.0f})
				[
					SNew(STextBlock).Text(FText::FromString(Rows[Index].Value)).ColorAndOpacity(FSlateColor::UseSubduedForeground())
				]
			];
			// clang-format on
		}
		if (Rows.Num() > PjcDialogMaxRows) {
			const FString More = FString::Printf(TEXT("and %s more"), *PjcFormat::Count(Rows.Num() - PjcDialogMaxRows));
			// clang-format off
			List->AddSlot().AutoHeight()
			[
				SNew(STextBlock).Text(FText::FromString(More)).ColorAndOpacity(FSlateColor::UseSubduedForeground())
			];
			// clang-format on
		}
		// clang-format off
		return SNew(SBox).MaxDesiredHeight(160.0f)
			[
				SNew(SScrollBox)
				+ SScrollBox::Slot()
				[
					List
				]
			];
		// clang-format on
	}
}	// namespace

bool SPjcDialog::Show(
	const FString& Title,
	const TArray<FPjcDialogPart>& Parts,
	const FString& ConfirmText,
	const FName ConfirmColor,
	const float Width
) {
	const bool bDanger = ConfirmColor == TEXT("ProjectCleaner.Color.UnusedFill");
	FPjcWindowView View;
	View.Title = TEXT("Project Cleaner");
	View.Heading = Title;
	View.Icon = bDanger ? TEXT("Clean") : TEXT("List");
	View.Color = bDanger ? TEXT("Red") : TEXT("Link");
	View.Width = Width;
	for (const auto& Part : Parts) {
		if (!Part.Heading.IsEmpty()) View.Parts.Add({PjcWidgets::MakeCardTitle(Part.Heading)});
		if (!Part.Note.IsEmpty()) View.Parts.Add({SPjcWindow::MakeNote(Part.Note, Part.NoteColor, Width)});
		if (Part.Rows.Num() > 0) View.Parts.Add({PjcDialogRows(Part.Rows)});
		if (Part.Table.IsSet()) View.Parts.Add({SNew(SPjcTable).Table(Part.Table)});
	}

	if (!ConfirmText.IsEmpty()) {
		FPjcWindowButton& Cancel = View.Buttons.AddDefaulted_GetRef();
		Cancel.Label = TEXT("Cancel");
	}
	FPjcWindowButton& Confirm = View.Buttons.AddDefaulted_GetRef();
	Confirm.Label = ConfirmText.IsEmpty() ? FString {TEXT("OK")} : ConfirmText;
	Confirm.Look = bDanger ? EPjcWindowButton::Danger : EPjcWindowButton::Main;
	return SPjcWindow::Show(View) == View.Buttons.Num() - 1;
}

FPjcDialogPart SPjcDialog::MakeVersionControlNote() {
	FPjcDialogPart Part;
	if (UPjcSubsystem::ProjectHasVersionControl()) {
		Part.Note = TEXT("Deleted and resaved files can be restored from version control.");
		Part.NoteColor = TEXT("ProjectCleaner.Color.Ok");
	}
	else {
		Part.Note = TEXT("No version control found for this project. ") TEXT("Changes cannot be undone. Back up the project folder first.");
		Part.NoteColor = TEXT("ProjectCleaner.Color.Yellow");
	}
	return Part;
}
