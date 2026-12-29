// Copyright Ashot Barkhudaryan. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Slate/SPjcTable.h"

// Part of a dialog: a heading, a note with a colored edge, a list of rows (name, value), and a table
struct FPjcDialogPart
{
	FString Heading;
	FString Note;
	// Style color of the note edge, e.g. ProjectCleaner.Color.Yellow
	FName NoteColor = TEXT("ProjectCleaner.Color.Line");
	TArray<TPair<FString, FString>> Rows;
	FPjcTable Table;
};

// Dialog made from parts, in the frame of all windows (SPjcWindow): Cancel and a confirm button, or only OK
class SPjcDialog final
{
  public:

	// Shows the dialog modal, true when confirmed (or OK).
	// @param ConfirmColor ProjectCleaner.Color.UnusedFill for deleting, Accent otherwise
	static bool Show(
		const FString& Title,
		const TArray<FPjcDialogPart>& Parts,
		const FString& ConfirmText,
		const FName ConfirmColor = TEXT("ProjectCleaner.Color.Accent"),
		const float Width = 560.0f
	);

	// Note that version control can restore what is deleted or resaved, or a warning that nothing can
	static FPjcDialogPart MakeVersionControlNote();
};
