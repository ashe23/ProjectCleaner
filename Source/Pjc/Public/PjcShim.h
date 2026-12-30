// Copyright Ashot Barkhudaryan. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "AssetRegistry/AssetData.h"
#include "Styling/SlateColor.h"
#include "Textures/SlateIcon.h"
#include "Runtime/Launch/Resources/Version.h"
#include "Settings/ContentBrowserSettings.h"

class FTabManager;
enum class EPjcToolbarLocation : uint8;
class FMultiBox;
class FAssetThumbnailPool;
struct FARFilter;
struct FAssetBundleEntry;
enum class EPrimaryAssetCookRule : uint8;
struct FButtonStyle;
struct FCheckBoxStyle;
struct FComboButtonStyle;
struct FEditableTextBoxStyle;
struct FProgressBarStyle;
struct FSearchBoxStyle;
struct FTableRowStyle;

#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 1
#include "Styling/AppStyle.h"
#else
#include "EditorStyleSet.h"
#endif

// This is compatibility layer for handling different engine api versions
namespace PjcShim
{
	const ISlateStyle& GetStyle();

	const FSlateBrush* GetBrush(const FName PropertyName, const ANSICHAR* Specifier = nullptr);

	FSlateColor GetSlateColor(const FName PropertyName, const ANSICHAR* Specifier = nullptr);

	// editor icons and styles under their name in each engine version
	const FSlateBrush* GetIconBack();

	const FSlateBrush* GetIconForward();

	const FSlateBrush* GetIconClose();

	const FSlateBrush* GetIconLock();

	const FSlateBrush* GetIconSettings();

	// Icon of the editor style by its name in UE 5 and in UE 4.27 (the names differ), no icon for an empty name
	FSlateIcon GetEditorIcon(const TCHAR* Name, const TCHAR* Name427);

	// Background of a card in the Overview
	const FSlateBrush* GetBrushCard();

	// Background of a tool page, behind its panels
	const FSlateBrush* GetBrushPage();

	const FButtonStyle& GetPrimaryButtonStyle();

	// Red button that confirms a delete
	const FButtonStyle& GetDangerButtonStyle();

	// Dark red button for Clean project in the scan bar: its red icon stays visible
	const FButtonStyle& GetDangerQuietButtonStyle();

	// On and off buttons (filter chips)
	const FCheckBoxStyle& GetToggleStyle();

	// The plugin's own checkbox and search box, the same in every engine
	const FCheckBoxStyle& GetCheckBoxStyle();

	const FSearchBoxStyle& GetSearchBoxStyle();

	// Drop-down buttons (View, Exclude), the same in every engine
	const FComboButtonStyle& GetComboButtonStyle();
#if ENGINE_MAJOR_VERSION < 5
	const FButtonStyle& GetButtonStyle427(const bool bColored);

	const FEditableTextBoxStyle& GetTextBoxStyle427();

	const FTableRowStyle& GetRowStyle427();

	const FProgressBarStyle& GetProgressStyle427();
#endif

	FName GetLevelEditorToolBarName(const EPjcToolbarLocation Location);

	TSet<FName> GetCachedEmptyPackages();

	FAssetPackageData GetAssetPackageData(const FName PackageName);

	// Digest of what a package file was saved with (5.4+ saved hash, a new guid per save before), 0 when unknown
	uint32 GetPackageSavedDigest(const FAssetPackageData& PackageData);

	// Same for a package of the editor asset registry, 0 when it has none
	uint32 GetPackageSavedDigest(const FName PackageName);

	FString GetPathExternalActors();

	FString GetPathExternalObjects();

	// one file per actor folder names (World Partition and OFPA levels)
	FString GetExternalActorsFolderName();

	FString GetExternalObjectsFolderName();

	void SetTabManagerMenuMultiBox(const TSharedPtr<FTabManager>& InTabManager, const TSharedRef<FMultiBox>& InMultiBox);

	void AddFilterClass(FARFilter& InFilter, const UClass* InClass);

	void AddFilterObjectPath(FARFilter& InFilter, const FAssetData& InAssetData);

	void ReserveFilterObjectPaths(FARFilter& InFilter, const int32 InNum);

	bool HasFilterObjectPaths(const FARFilter& InFilter);

	FName GetAssetClassName(const FAssetData& InAssetData);

	FName GetClassName(const UClass* InClass);

	FName GetClassNameFromObjectPath(const FString& InClassObjectPath);

	FAssetData GetAssetByObjectPath(const FString& InObjectPath);

	bool DoesPackageExist(const FString& InPackageName, FString* OutFilename);

	// Asset file saved by a newer engine than this one, from the versions at its start
	bool IsPackageFileNewer(const FString& InFile);

	// Waits for async asset compilation (UE5: textures, meshes, animations, ...) and shader jobs, they hold loaded assets
	void FinishAssetCompilation();

	// A short part of that work without waiting: while a modal window is open the editor does none of it
	void TickAssetCompilation();

	// Loads previews, also while the engine pauses them for a smooth UI: a notification that fades in starts such a pause, and
	// a modal window stops the notification, so the pause lasts as long as the window
	void TickThumbnails(FAssetThumbnailPool& Pool, const float DeltaTime);

	// Drops transient helpers assets keep for themselves while loaded in the editor (UE5 animation data controller).
	// Helper references asset internals, so engine treats it as outside reference and refuses deleting the asset.
	// Asset creates it again when needed. Returns true if any was dropped (collect garbage before deleting).
	bool ReleaseEditorHelpers(const TArray<UObject*>& Assets);

	// Objects outside Ignore whose references make the engine refuse deleting Referencees, as its delete check finds
	// them: strong references from UE 5.1 on (weak caches such as a parent blueprint's dependents do not count), every
	// reference before
	TArray<UObject*> GetDeleteBlockers(const TArray<UObject*>& Referencees, const TSet<UObject*>* Ignore);

	// Before 5.5 deleting a redirector removes its redirection and ensures it was registered; loaded redirectors
	// are not always registered (4.27). Registers it to TargetObjectPath when missing.
	void RegisterRedirection(const UObject* Redirector, const FString& TargetObjectPath);

	void GetDerivedClassNames(const TArray<FName>& ClassNames, const TSet<FName>& ExcludedClassNames, TSet<FName>& OutDerivedClassNames);

	void OpenAssetEditor(const FAssetData& InAssetData);

	FString GetObjectPathString(const FAssetData& InAssetData);

	bool IsAssetManagerValid();

	// Class by its name (Texture2D) or path, null when there is none
	UClass* FindClass(const FString& Name);

	// Cook rules UAssetManager::ModifyCook cooks by: Always Cook and the Development Always rules
	bool IsCookRuleAlways(const EPrimaryAssetCookRule CookRule);

	// Packages of the assets in an asset bundle
	void GetBundlePackages(const FAssetBundleEntry& Entry, TArray<FName>& OutPackages);

	// Packages of the assets in a collection of any share type, with its child collections
	void GetPackagesInCollection(const FName CollectionName, TArray<FName>& OutPackages);

	// A new local collection of the assets, named after BaseName (made unique). False when it could not be made
	bool MakeCollection(const FString& BaseName, const TArray<FAssetData>& Assets, FName& OutName);

	// Writes object config to project default config file (e.g. Config/DefaultEditor.ini)
	void UpdateDefaultConfigFile(UObject* InObject);

	// @param bOutCanceled the user stopped it, not known before UE 5.4
	bool LoadAssetsIfNeeded(
		const TArray<FString>& ObjectPaths,
		TArray<UObject*>& LoadedObjects,
		bool bAllowedToPromptToLoad,
		bool bLoadRedirects,
		bool* bOutCanceled = nullptr
	);

	// UE5.5 EAllowShrinking Deprecations
	template<typename ArrayType>
	auto PopArray(ArrayType& InArray) {
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 5
		return InArray.Pop(EAllowShrinking::No);
#else
		return InArray.Pop(false);
#endif
	}

	template<typename ArrayType, typename Predicate>
	void RemoveAllSwapArray(ArrayType& InArray, Predicate Pred) {
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 5
		InArray.RemoveAllSwap(Pred, EAllowShrinking::No);
#else
		InArray.RemoveAllSwap(Pred, false);
#endif
	}

	inline void LeftInlineString(FString& InString, const int32 Count) {
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 5
		InString.LeftInline(Count, EAllowShrinking::No);
#else
		InString.LeftInline(Count, false);
#endif
	}

	// Collections that list a redirector point to its target instead (the engine's fixup does it too), false when one failed to save
	bool HandleCollectionRedirectorDeleted(const UObject* Redirector);

	// UE 5.1+: lets the packages of a level instance world be saved again (the engine's fixup does it before resaving)
	void ResetLoadersForWorld(const FString& WorldPackage);
}	// namespace PjcShim
