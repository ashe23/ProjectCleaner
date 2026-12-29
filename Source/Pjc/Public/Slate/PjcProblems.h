// Copyright Ashot Barkhudaryan. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "AssetRegistry/AssetData.h"
#include "PjcKept.h"
#include "Slate/SPjcWindow.h"

// Windows for an action that did not work, or not fully: what happened, which assets, and what to do next
namespace PjcProblems
{
	// Shows it, and writes it to the log. True when the user clicked the last button. Without a user at the editor
	// (unattended, tests) only a notification
	bool Show(const FPjcWindowView& View);

	// The scan
	FPjcWindowView MakeLoading();
	FPjcWindowView MakeNoReferences();
	FPjcWindowView MakeScanFailed();
	// Unsaved assets stop a scan or a delete: the last button asks to save them again
	FPjcWindowView MakeUnsaved(const bool bDelete);

	// Clean project: asset editors that did not close
	FPjcWindowView MakeEditorsOpen();

	// The delete
	FPjcWindowView MakeOutdated();
	FPjcWindowView MakeStillUsed(const TArray<FAssetData>& Holders);
	FPjcWindowView MakeUsedNow(const TArray<FAssetData>& Assets);
	FPjcWindowView MakeNotStarted();
	FPjcWindowView MakeAssetsKept(const int32 NumDeleted, const TArray<FAssetData>& Assets, const TMap<FName, FPjcKept>& Kept);
	FPjcWindowView MakeFilesKept(const int32 NumDeleted, const TMap<FString, FPjcKept>& Kept, const bool bFolders);
}	// namespace PjcProblems
