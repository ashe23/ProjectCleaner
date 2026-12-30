// Copyright Ashot Barkhudaryan. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "AssetRegistry/AssetData.h"
#include "PjcKept.h"
#include "Slate/SPjcWindow.h"

// Windows that ask before a delete: how much goes, what goes, and whether version control can restore it
struct SPjcDeleteDialog
{
	// The selection, and the unused assets that go with it because they reference it.
	// @param Kept what kept some of them in the last delete
	static FPjcWindowView MakeView(const TArray<FAssetData>& Selected, const TArray<FAssetData>& With, const TMap<FName, FPjcKept>& Kept);

	static bool Confirm(const TArray<FAssetData>& Selected, const TArray<FAssetData>& With, const TMap<FName, FPjcKept>& Kept);

	// Assets that the last delete could not remove
	static bool ConfirmForce(const TArray<FAssetData>& Assets, const TMap<FName, FPjcKept>& Kept);

	// Files or empty folders on disk, full paths
	static bool ConfirmFiles(const TArray<FString>& Paths, const bool bFolders);
};
