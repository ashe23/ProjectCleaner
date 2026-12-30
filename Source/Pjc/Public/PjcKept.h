// Copyright Ashot Barkhudaryan. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

// Why a delete or a save left an asset as it is
enum class EPjcKeptCause : uint8
{
	None,
	// version control: checked out by someone else, a newer revision on the server, not allowed, or used by such an asset
	CheckedOut,
	NotLatest,
	Blocked,
	UsedByBlocked,
	// the file is read-only and version control does not manage it, or such an asset uses it
	ReadOnly,
	UsedByReadOnly,
	// a saved asset that stays references it
	Referenced,
	// an object of the editor holds it
	InMemory,
	LoadFailed,
	// a part of the editor does not allow it, for example a lock of multi-user editing
	Refused,
	// a file or a folder: another program holds it
	FileInUse,
	// the delete ended before it
	NotTried,
	Unknown,
};

/**
 * What kept an asset: the cause and who or what holds it. The tools show the texts and never read them.
 */
struct FPjcKept
{
	EPjcKeptCause Cause = EPjcKeptCause::None;

	// CheckedOut: the users, may be empty. UsedByBlocked, UsedByReadOnly, Referenced: the package. InMemory: class and path of the object
	FString Holder;

	// Force delete cannot remove these
	bool IsVersionControl() const;

	bool IsReadOnly() const;

	bool CanForceDelete() const;

	// "Checked out by anna"
	FString GetText() const;

	// The same inside a sentence, with the full path of the holder: for the log, which CI scripts read
	FString GetLogText() const;

	// One line for all assets with this cause: "Checked out by others"
	FString GetGroupText() const;

	// "Wait for the check-in, then clean again"
	FString GetToDo() const;
};
