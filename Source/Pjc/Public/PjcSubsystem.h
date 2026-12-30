// Copyright Ashot Barkhudaryan. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "EditorSubsystem.h"
#include "AssetToolsModule.h"
#include "ContentBrowserModule.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Widgets/Notifications/SNotificationList.h"
#include "PjcKept.h"
#include "PjcTypes.h"
#include "PjcScanResult.h"
#include "PjcSubsystem.generated.h"

class FPropertyEditorModule;
class IPlugin;
class UObjectRedirector;
class UPrimaryAssetLabel;

/**
 * While alive, expensive asset queries (all, used, unused, indirect, excluded, externally referenced) are computed
 * once and reused. Use it around a batch of read only queries, never across deleting or creating assets.
 */
// Progress of DeleteAssets for a window that shows it: told while a batch loads and after it. A stop request ends the
// delete before the batch that loads, or after the one that is deleted; what is deleted stays deleted. The engine opens
// no progress windows of its own then
struct FPjcDeleteProgress
{
	// assets tried so far (deleted or kept), of all, and the last one
	TFunction<void(int32 NumTried, int32 NumTotal, const FString& Current)> OnBatch;

	// assets loaded so far, of all, and the last one
	TFunction<void(int32 NumLoaded, int32 NumTotal, const FString& Current)> OnLoad;

	// after the batches: what is left is tried once more
	TFunction<void()> OnLeft;

	bool bStopRequested = false;

	// out: false when the delete could not start, nothing was deleted
	bool bStarted = false;

	// out: a stop request left assets that the delete had not finished with
	bool bStopped = false;
	int32 NumTried = 0;
};

// Steps of a scan, as the Scan window lists them
enum class EPjcScanStep : uint8
{
	Registry,
	Assets,
	SourceConfig,
	Rules,
	References,
	Files,
	Cook,
	Num,
};

// Progress of Scan for a window that shows it: told when a step starts or reads an item, and what a step found; a
// cancel request ends the scan at the next step, the last result stays
struct FPjcScanProgress
{
	TFunction<void(EPjcScanStep Step, const FString& Current)> OnStep;
	TFunction<void(EPjcScanStep Step, const FString& Found)> OnFound;
	bool bCancelRequested = false;

	// out: the scan stopped on request
	bool bCanceled = false;

	// out: assets the scan lists, once the Assets step is done (-1 before)
	int32 NumAssets = -1;
};

class FPjcScanCacheScope
{
  public:

	FPjcScanCacheScope();

	~FPjcScanCacheScope();

	FPjcScanCacheScope(const FPjcScanCacheScope&) = delete;

	FPjcScanCacheScope& operator=(const FPjcScanCacheScope&) = delete;
};

UCLASS(Config = EditorPerProjectUserSettings, DisplayName = "ProjectCleanerSubsystem")
class UPjcSubsystem final : public UEditorSubsystem
{
	GENERATED_BODY()

  public:

	virtual void Initialize(FSubsystemCollectionBase& Collection) override;

	virtual void Deinitialize() override;

#if WITH_EDITOR
	virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
#endif

	// Returns all assets in scanned content roots (/Game and project plugins if enabled in settings).
	// Redirectors are not assets here, see GetProjectRedirectors
	// @param Assets TArray<FAssetData>
	UFUNCTION(BlueprintCallable, Category = "ProjectCleanerSubsystem|Lib_Asset")
	static void GetAssetsAll(TArray<FAssetData>& Assets);

	// Returns all used assets in project
	// @param Assets TArray<FAssetData>
	// @param bShowSlowTask bool
	UFUNCTION(BlueprintCallable, Category = "ProjectCleanerSubsystem|Lib_Asset")
	static void GetAssetsUsed(TArray<FAssetData>& Assets, const bool bShowSlowTask = true);

	// Returns all unused assets in project
	// @param Assets TArray<FAssetData>
	// @param bShowSlowTask bool
	UFUNCTION(BlueprintCallable, Category = "ProjectCleanerSubsystem|Lib_Asset")
	static void GetAssetsUnused(TArray<FAssetData>& Assets, const bool bShowSlowTask = true);

	// Returns assets that only folder labels (Primary Asset Labels with "Label Assets In My Directory") keep used:
	// in the folder of a label whose cook rule packages it, and nothing else uses them.
	// @param Assets TArray<FAssetData>
	// @param bShowSlowTask bool
	UFUNCTION(BlueprintCallable, Category = "ProjectCleanerSubsystem|Lib_Asset")
	static void GetAssetsFolderLabelOnly(TArray<FAssetData>& Assets, const bool bShowSlowTask = true);

	// Returns for every scanned asset (by package name) whether it is used and why. Same result as GetAssetsUsed,
	// used assets also tell which used asset references them (Parent), so chain to the asset used for its own reason can be shown.
	// @param Usage TMap<FName, FPjcAssetUsage>
	// @param bShowSlowTask bool
	UFUNCTION(BlueprintCallable, Category = "ProjectCleanerSubsystem|Lib_Asset")
	static void GetAssetsUsage(TMap<FName, FPjcAssetUsage>& Usage, const bool bShowSlowTask = true);

	DECLARE_MULTICAST_DELEGATE(FPjcDelegateScanFinished);

	// Scans the project once for every tab: scanned assets, used and unused, usage reasons and sizes.
	// Returns false and keeps the last result while the asset registry is still discovering assets, or when canceled.
	// @param Progress tells a window about every step and cancels on request, may be null
	static bool Scan(const bool bShowSlowTask = true, FPjcScanProgress* Progress = nullptr);

	// Result of the last Scan, IsValid() is false before the first one
	static const FPjcScanResult& GetScanResult();

	// After new exclusion rules: the last scan result takes them in place, without a scan. Excluded assets that were
	// unused or to review become used, with the unused assets and assets to review they reference (as a scan does). Only
	// more assets become used, never fewer, so nothing more is deleted than after a scan. A full scan can still tell some
	// of them apart as editor only. False when there is no scan result to update (then scan).
	static bool ApplyExclusionsInPlace();

	// Broadcast after every Scan that made a new result
	static FPjcDelegateScanFinished& OnScanFinished();

	// Assets added, removed, renamed or saved in the scanned content since the last scan; nothing before the first scan
	static const FPjcProjectChanges& GetChangesSinceScan();

	// Scan settings or exclusions differ from the ones of the last scan. False before the first scan
	static bool HasSettingsChanges();

	// Levels or assets with unsaved changes. Clean project waits for them: a delete reads the saved files, and the save can
	// make an asset used (an actor placed in an unsaved level)
	static bool HasUnsavedAssets();

	// Asks to save the unsaved assets. False when some are still unsaved: the window was cancelled, or an asset left out
	static bool SaveUnsavedAssets();

	// Lets the asset registry read the files saved since the last call. It does it some frames after a save by itself, a
	// scan before that misses the new references
	static void ReadSavedFiles();

	// False with -NoDependsGathering: the asset registry has no references then, so used assets look unused
	static bool KnowsReferences();

	// Finds all assets of the project and waits, once in a commandlet. The engine starts this search by itself only in
	// the editor, without it a commandlet misses references and used assets look unused
	static void SearchAssetsInCommandlet();

	// True while the engine still discovers assets: a query would miss references
	static bool AssetsAreLoading();

	// Closes every asset editor. False when one stays open (the user cancelled its "save changes" prompt)
	static bool CloseAssetEditors();

	// Returns what holds given asset in memory, so deleting it is refused. Empty when asset is not loaded or nothing outside it holds it.
	// @param InAsset FAssetData
	// @return FString
	UFUNCTION(BlueprintCallable, Category = "ProjectCleanerSubsystem|Lib_Asset")
	static FString GetAssetHolder(const FAssetData& InAsset);

	// Assets the last delete (DeleteAssetsUnused, DeleteAssets) could not delete, by package name, and what kept them
	static const TMap<FName, FPjcKept>& GetLastCleanupKept();

	// Short plain words for usage reason, e.g. "Primary asset Map:L_Main"
	static FString GetUsageReasonText(const FPjcAssetUsage& Usage);

	// Returns all primary and derived from primary assets in project. See AssetManager Settings for more info.
	// @param Assets TArray<FAssetData>
	// @param bShowSlowTask bool
	UFUNCTION(BlueprintCallable, Category = "ProjectCleanerSubsystem|Lib_Asset")
	static void GetAssetsPrimary(TArray<FAssetData>& Assets, const bool bShowSlowTask = true);

	// Returns assets that are named in source code or config files.
	// @param Assets TArray<FAssetData> - Assets
	// @param AssetsIndirectInfos TArray<FPjcAssetIndirectInfo> - Assets and their usage information
	// @param bShowSlowTask bool - Show slow task progress bar or not
	UFUNCTION(BlueprintCallable, Category = "ProjectCleanerSubsystem|Lib_Asset")
	static void GetAssetsIndirect(TArray<FAssetData>& Assets, TArray<FPjcAssetIndirectInfo>& AssetsIndirectInfos, const bool bShowSlowTask = true);

	// Assets directly in a content folder that C++ or Python code names as a whole string ("/Game/UI/Icons", "/Game/UI/%s"),
	// with the file and line. Code can build their paths at runtime: the ones nothing else uses are to review
	static void GetAssetsInNamedFolders(TArray<FPjcAssetIndirectInfo>& Infos, const bool bShowSlowTask = true);

	// Returns assets that have circular dependencies
	// @param Assets TArray<FAssetData>
	// @param bShowSlowTask bool
	UFUNCTION(BlueprintCallable, Category = "ProjectCleanerSubsystem|Lib_Asset")
	static void GetAssetsCircular(TArray<FAssetData>& Assets, const bool bShowSlowTask = true);

	// Returns assets that are editor specific, like EditorUtilityBlueprint or EditorUtilityWidget.
	// @param Assets TArray<FAssetData>
	// @param bShowSlowTask bool
	UFUNCTION(BlueprintCallable, Category = "ProjectCleanerSubsystem|Lib_Asset")
	static void GetAssetsEditor(TArray<FAssetData>& Assets, const bool bShowSlowTask = true);

	// Returns all excluded assets in project (exclude settings and used classes from project settings)
	// @param Assets TArray<FAssetData>
	// @param bShowSlowTask bool
	UFUNCTION(BlueprintCallable, Category = "ProjectCleanerSubsystem|Lib_Asset")
	static void GetAssetsExcluded(TArray<FAssetData>& Assets, const bool bShowSlowTask = true);

	// Splits excluded assets by rule: the user's exclude settings (assets, folders, classes), the always used classes of
	// the scan settings, the cinematic classes. An asset the user excluded counts there, as the scan reports it
	static void SplitAssetsExcluded(
		const TArray<FAssetData>& Excluded,
		TArray<FAssetData>& OutByUser,
		TArray<FAssetData>& OutAlwaysUsed,
		TArray<FAssetData>& OutCinematic
	);

	// Returns all assets that have referencers outside scanned content roots (e.g. Engine or not scanned plugins)
	// @param Assets TArray<FAssetData>
	//  @param bShowSlowTask bool
	UFUNCTION(BlueprintCallable, Category = "ProjectCleanerSubsystem|Lib_Asset")
	static void GetAssetsEngineReferenced(TArray<FAssetData>& Assets, const bool bShowSlowTask = true);

	// Returns all primary assets class names
	// @param ClassNames TSet<FName>
	UFUNCTION(BlueprintCallable, Category = "ProjectCleanerSubsystem|Lib_Asset")
	static void GetClassNamesPrimary(TSet<FName>& ClassNames);

	// Packages of primary assets: every map in scanned content and every asset the Asset Manager registered
	static void GetPackagesPrimary(TSet<FName>& Packages);

	// Folders the cook always takes whole (package path -> setting): Additional Asset Directories to Cook, Data Registry scan folders
	static void GetConfigFolders(TMap<FString, FString>& Folders);

	// Always used classes (scan settings) are excluded classes now: moved there once, returns how many
	static int32 MoveUsedClassesToExclusions();

	// Exclusions are shared with the team since 3.1 (DefaultEditor.ini). Moves what this user still has in the per user
	// settings of older versions into the project settings, once. Returns how many entries moved.
	static int32 MoveExclusionsToProject();

	// Moves the file exclusions of versions before 3.1 (per user) to the project settings, part of MoveExclusionsToProject
	static int32 MoveFileExclusionsToProject();

	// Returns all editor assets class names
	// @param ClassNames TSet<FName>
	UFUNCTION(BlueprintCallable, Category = "ProjectCleanerSubsystem|Lib_Asset")
	static void GetClassNamesEditor(TSet<FName>& ClassNames);

	// Returns all excluded assets class names
	// @param ClassNames TSet<FName>
	UFUNCTION(BlueprintCallable, Category = "ProjectCleanerSubsystem|Lib_Asset")
	static void GetClassNamesExcluded(TSet<FName>& ClassNames);

	// Returns list of files inside given path with specified settings
	// @param InSearchPath FString
	// @param bSearchRecursive bool
	// @param OutFiles
	UFUNCTION(BlueprintCallable, Category = "ProjectCleanerSubsystem|Lib_Path")
	static void GetFiles(const FString& InSearchPath, const bool bSearchRecursive, TArray<FString>& OutFiles);

	// Returns list of files inside given path with specified file extension settings
	// @param InSearchPath FString
	// @param bSearchRecursive bool
	// @param bExtSearchInvert bool
	// @param InExtensions TSet<FString>
	// @param OutFiles
	UFUNCTION(BlueprintCallable, Category = "ProjectCleanerSubsystem|Lib_Path")
	static void GetFilesByExt(
		const FString& InSearchPath,
		const bool bSearchRecursive,
		const bool bExtSearchInvert,
		const TSet<FString>& InExtensions,
		TArray<FString>& OutFiles
	);

	// Returns all external files in the project: files in content folders that are not assets
	// @param Files
	UFUNCTION(BlueprintCallable, Category = "ProjectCleanerSubsystem|Lib_Path")
	static void GetFilesExternalAll(TArray<FString>& Files);

	// Returns all external files minus excluded files
	// @param Files
	// @param bShowSlowTask bool
	UFUNCTION(BlueprintCallable, Category = "ProjectCleanerSubsystem|Lib_Path")
	static void GetFilesExternalFiltered(TArray<FString>& Files, const bool bShowSlowTask = true);

	// Returns all external files that have been excluded
	// @param Files
	// @param bShowSlowTask bool
	UFUNCTION(BlueprintCallable, Category = "ProjectCleanerSubsystem|Lib_Path")
	static void GetFilesExternalExcluded(TArray<FString>& Files, const bool bShowSlowTask = true);

	// Returns all corrupted asset files in project
	// @param Files
	// @param bShowSlowTask bool
	UFUNCTION(BlueprintCallable, Category = "ProjectCleanerSubsystem|Lib_Path")
	static void GetFilesCorrupted(TArray<FString>& Files, const bool bShowSlowTask = true);

	// Same, and the asset files that are not broken but cannot be read here, by file with the reason. They are never deleted
	static void FindFilesCorrupted(TArray<FString>& Files, TMap<FString, FString>& OutKept, const bool bShowSlowTask = true);

	// Why an asset file that is not broken cannot be read: Git LFS did not download it, a newer Unreal version saved it,
	// another program uses it. Empty for a broken file
	static FString GetFileUnreadableReason(const FString& InFile);

	// Returns all subfolders in given path
	// @param InSearchPath FString
	// @param bSearchRecursive bool
	// @param OutFolders
	UFUNCTION(BlueprintCallable, Category = "ProjectCleanerSubsystem|Lib_Path")
	static void GetFolders(const FString& InSearchPath, const bool bSearchRecursive, TArray<FString>& OutFolders);

	// Returns all empty folders in project
	// @param Folders TSet<FString>
	UFUNCTION(BlueprintCallable, Category = "ProjectCleanerSubsystem|Lib_Path")
	static void GetFoldersEmpty(TArray<FString>& Folders);

	// Delete all unused assets in project. This does not delete excluded assets.
	// @param bShowSlowTask bool
	// @param bShowEditorNotification bool
	// @return true if nothing failed; assets kept because something still holds them count as success (GetLastCleanupKept)
	UFUNCTION(BlueprintCallable, Category = "ProjectCleanerSubsystem|Lib_Asset")
	static bool DeleteAssetsUnused(const bool bShowSlowTask = true, const bool bShowEditorNotification = false);

	// Delete given assets the way DeleteAssetsUnused does: referencers first, what something holds is kept and recorded (GetLastCleanupKept).
	// Callers pass unused assets with the unused assets that reference them; a referenced asset is not deleted.
	// @param Assets assets to delete
	// @param bShowSlowTask bool
	// @param bShowEditorNotification bool
	// @return true if nothing failed; assets kept because something still holds them count as success (GetLastCleanupKept)
	// @param Progress tells a window about every batch and stops on request, may be null
	static bool DeleteAssets(
		const TArray<FAssetData>& Assets,
		const bool bShowSlowTask = true,
		const bool bShowEditorNotification = false,
		FPjcDeleteProgress* Progress = nullptr
	);

	// The engine's Force Delete (as in the Content Browser) for assets a normal delete kept because something in memory
	// holds them: it clears those references, also in open editors, then deletes. Cannot be undone.
	// @return how many of the packages are gone; the rest stay in GetLastCleanupKept
	static int32 ForceDeleteAssets(const TArray<FName>& Packages);

	// Packages revision control does not let the editor delete: checked out by someone else or not at the latest revision.
	// The engine refuses a whole delete batch for one of them, so they are left out before the delete. Read-only files that
	// version control does not manage too: the engine asks for each, or fails without a word.
	// bForSave: packages it does not let the editor check out and save instead
	static void GetRevisionControlBlocks(const TArray<FName>& Packages, TMap<FName, FPjcKept>& OutBlocked, const bool bForSave = false);

	// Delete all empty folders in project
	// @param bShowSlowTask bool
	// @param bShowEditorNotification bool
	// @return true if all empty folders were deleted
	UFUNCTION(BlueprintCallable, Category = "ProjectCleanerSubsystem|Lib_Path")
	static bool DeleteFoldersEmpty(const bool bShowSlowTask = true, const bool bShowEditorNotification = false);

	// Deletes files that are not assets (external, corrupted), read-only ones too. Returns how many are gone.
	// With revision control: tracked files are marked for delete, added ones reverted, files it blocks (checked out by
	// someone else, not at the latest revision) stay in OutKept with the reason
	static int32 DeleteFiles(const TArray<FString>& Files, TMap<FString, FPjcKept>* OutKept = nullptr);

	// Deletes empty folders and removes them from the asset registry paths. Returns how many are gone
	static int32 DeleteFolders(const TArray<FString>& Folders);

	// Deletes a folder that holds only folders. False when a file is in it: nothing with a file goes
	static bool DeleteFolder(const FString& Folder);

	// Delete all external files in project. This does not delete excluded files.
	// @param bShowSlowTask bool
	// @param bShowEditorNotification bool
	// @return true if all external files were deleted
	UFUNCTION(BlueprintCallable, Category = "ProjectCleanerSubsystem|Lib_Path")
	static bool DeleteFilesExternal(const bool bShowSlowTask = true, const bool bShowEditorNotification = false);

	// Delete all corrupted asset files in project
	// @param bShowSlowTask bool
	// @param bShowEditorNotification bool
	// @return true if all corrupted files were deleted
	UFUNCTION(BlueprintCallable, Category = "ProjectCleanerSubsystem|Lib_Path")
	static bool DeleteFilesCorrupted(const bool bShowSlowTask = true, const bool bShowEditorNotification = false);

	// Returns all redirectors in project, in packages that hold nothing else (a redirector next to a real asset is part of it)
	// @param Redirectors TArray<FAssetData>
	UFUNCTION(BlueprintCallable, Category = "ProjectCleanerSubsystem|Lib_Asset")
	static void GetProjectRedirectors(TArray<FAssetData>& Redirectors);

	// Checks if project contains any redirector asset
	// @return bool
	UFUNCTION(BlueprintCallable, Category = "ProjectCleanerSubsystem|Lib_Asset")
	static bool ProjectHasRedirectors();

	// Fixup given redirector assets
	// @param Redirectors TArray<FAssetData>
	// @param bShowSlowTask bool
	UFUNCTION(BlueprintCallable, Category = "ProjectCleanerSubsystem|Lib_Asset")
	static void FixProjectRedirectors(const TArray<FAssetData>& Redirectors, const bool bShowSlowTask = true);

	// Fixes redirectors without the engine dialogs: resaves the assets that use them (checked out when source control
	// is on), then deletes the redirectors nothing points to anymore. Redirectors to missing assets stay, with their
	// users. Tells what was not resaved and which redirectors stay, and why.
	static FPjcRedirectorFixResult FixRedirectorsWithReport(
		const TArray<FAssetData>& Redirectors,
		const bool bShowSlowTask = true,
		const FPjcRedirectorFixOptions& Options = FPjcRedirectorFixOptions {}

	);

	// Redirectors that something besides the scanned assets needs: files that name their old path (C++, Python, config), with
	// the file and line, and content the scan leaves out (engine, other plugins, Developers, UE 4.27 actor files)
	// Points a redirector to another asset (repair of a broken one) and saves it. Loaded assets that use it are loaded again,
	// so they find the new asset. Empty when done, else why not
	static FString RepointRedirector(const FAssetData& Redirector, const FAssetData& Target);

	// Class of the asset the redirector was saved pointing to, read from its package also when that asset is gone; null when
	// unknown
	static UClass* GetRedirectorTargetClass(const FAssetData& Redirector);

	static void
	GetRedirectorsNeededOutside(const TArray<FAssetData>& Redirectors, TMap<FName, FString>& OutNamedInFiles, TMap<FName, FString>& OutUsedOutside);

	// Redirectors that go with deleted packages: their chain ends at one of them, and only those packages or such redirectors
	// point through them (chains, redirectors used only by unused assets)
	static void GetRedirectorsStale(const TSet<FName>& PackagesDeleted, TArray<FAssetData>& Redirectors);

	// Packages a level's actor files reference (UE 4.27 keeps them out of the asset registry), by package the actor files
	static void GetExternalActorsDependencies(TSet<FName>& OutPackages, TMap<FName, TArray<FName>>* OutActorFiles = nullptr);

	// Checks if editor is in play mode or simulation or not
	// @return bool
	UFUNCTION(BlueprintCallable, Category = "ProjectCleanerSubsystem|Lib_Editor")
	static bool EditorIsInPlayMode();

	// Checks if given asset is blueprint or not
	// @param InAsset FAssetData
	// @return bool
	UFUNCTION(BlueprintCallable, Category = "ProjectCleanerSubsystem|Lib_Asset")
	static bool AssetIsBlueprint(const FAssetData& InAsset);

	// Checks if given asset has referencers outside project (e.g. Engine) or not
	// @param InAsset FAssetData
	// @return bool
	UFUNCTION(BlueprintCallable, Category = "ProjectCleanerSubsystem|Lib_Asset")
	static bool AssetIsEngineReferenced(const FAssetData& InAsset);

	// Checks if given asset has circular dependencies or not
	// @param InAsset FAssetData
	// @return bool
	UFUNCTION(BlueprintCallable, Category = "ProjectCleanerSubsystem|Lib_Asset")
	static bool AssetIsCircular(const FAssetData& InAsset);

	// Checks if asset is loaded by engine systems without references to it, e.g. GameplayCue notifies
	// @param InAsset FAssetData
	// @return bool
	UFUNCTION(BlueprintCallable, Category = "ProjectCleanerSubsystem|Lib_Asset")
	static bool AssetIsLoadedByTag(const FAssetData& InAsset);

	// Normalize given path
	// @param InPath FString
	// @return FString
	UFUNCTION(BlueprintCallable, Category = "ProjectCleanerSubsystem|Lib_Path")
	static FString PathNormalize(const FString& InPath);

	// Convert given path to absolute
	// @param InPath FString
	// @return FString
	UFUNCTION(BlueprintCallable, Category = "ProjectCleanerSubsystem|Lib_Path")
	static FString PathConvertToAbsolute(const FString& InPath);

	// Convert given path relative to Content folder
	// @param InPath FString
	// @return FString
	UFUNCTION(BlueprintCallable, Category = "ProjectCleanerSubsystem|Lib_Path")
	static FString PathConvertToRelative(const FString& InPath);

	// Convert given path to object path
	// @param InPath FString
	// @return FString
	UFUNCTION(BlueprintCallable, Category = "ProjectCleanerSubsystem|Lib_Path")
	static FString PathConvertToObjectPath(const FString& InPath);

	// Returns given asset size on disk in bytes
	// @param InAsset FAssetData
	// @return int64
	UFUNCTION(BlueprintCallable, Category = "ProjectCleanerSubsystem|Lib_Asset")
	static int64 GetAssetSize(const FAssetData& InAsset);

	// Returns total size of given assets in bytes
	// @param InAssets TArray<FAssetData>
	// @return int64
	UFUNCTION(BlueprintCallable, Category = "ProjectCleanerSubsystem|Lib_Asset")
	static int64 GetAssetsTotalSize(const TArray<FAssetData>& InAssets);

	// Returns size of given file in bytes
	// @param InFile FString
	// @return int64
	UFUNCTION(BlueprintCallable, Category = "ProjectCleanerSubsystem|Lib_Path")
	static int64 GetFileSize(const FString& InFile);

	// Returns total size of given files in bytes
	// @param Files TArray<FString>
	// @return int64
	UFUNCTION(BlueprintCallable, Category = "ProjectCleanerSubsystem|Lib_Path")
	static int64 GetFilesTotalSize(const TArray<FString>& Files);

	// Returns asset exact class name, if its blueprint it will return generated class name
	// @param InAsset FAssetData
	// @return FName
	UFUNCTION(BlueprintCallable, Category = "ProjectCleanerSubsystem|Lib_Asset")
	static FName GetAssetExactClassName(const FAssetData& InAsset);

	// Scanned content roots: "/Game" and mount paths of project plugins when plugin scanning is enabled
	static TArray<FString> GetProjectRootPaths();

	// Absolute disk folders of scanned content roots
	static TArray<FString> GetProjectContentDirs();

	static bool FileIsExcluded(const FString& InFile);

	// Why an external file is kept: Engine folder (Localization), Staged folder, Named in source or config, Excluded in settings. Empty when not
	// kept
	static FString GetFileKeptReason(const FString& InFile);

	// Non asset file the engine or project reads from content folders (localization, staged folders, named in code or config)
	static bool FileIsUsedByProject(const FString& InFile);

	static void GetFoldersUsedByProject(TArray<FString>& Folders);

	static void GetSourceAndConfigWords(TSet<FString>& Words);

	// Words of a text: letters, digits, "_" and "-"
	static void GetWords(const FString& Text, TArray<FString>& Words);

	// A file name of more than one word, e.g. "My Icon", is in source or config. Words: all of source and config
	static bool FileNameIsInText(const FString& Name, const TSet<FString>& Words);

	// Media source asset that plays the file, or a sequence of images in its folder. None when there is none
	static FName GetMediaSource(const FString& InFile);

	// Dotted names in source and config files (e.g. GameplayCue.Weapon.Fire), leaving out the config sections that define gameplay tags
	static void GetSourceAndConfigTagNames(TSet<FName>& Names);

	// Folders the GameplayCue manager finds notifies in: GameplayCueNotifyPaths in the game config, folders game feature
	// actions add (relative to their plugin), /Game when none is set
	static void GetGameplayCueNotifyPaths(TArray<FString>& Paths);

	static bool PathIsInsideProject(const FString& InPath);

	// Content of the engine or of a plugin in the engine folder (Fab plugins are installed there too)
	static bool PathIsEngineContent(const FString& InPath);

	// A project plugin in the project folder. The project can also load plugins from other folders
	// (AdditionalPluginDirectories): other projects can share those, so they are no project content
	static bool PluginIsInProject(const IPlugin& Plugin);

	// Content/Developers while Scan settings leave it out: treated as content outside the project, like an ignored plugin
	static bool PathIsLeftOut(const FString& InPath);

	static bool AssetIsInsideProject(const FAssetData& InAsset);

	static bool FolderIsEmpty(const FString& InPath);

	static bool FolderIsExcluded(const FString& InPath);

	static bool FolderIsEngineGenerated(const FString& InPath);

	static bool FolderIsExternal(const FString& InPath);

	// The map an actor or object file belongs to ('/Game/__ExternalActors__/Maps/Main/A/BC/Hash' is of '/Game/Maps/Main'),
	// None when that map does not exist
	static FName GetExternalOwner(const FName External);

	static void GetSourceAndConfigFiles(TSet<FString>& Files);

	static void GetAssetsDependencies(TSet<FAssetData>& Assets, const TSet<FName>& PackagesNotFollowed = {});

	// Used labels with "Label Assets In My Directory", those whose cook rule packages their folder, and assets they
	// list explicitly (asset package -> label package)
	static void GetFolderLabels(
		const TArray<FAssetData>& AssetsAll,
		const TMap<FName, FPjcAssetUsage>& Usage,
		TSet<FName>& OutFolderLabels,
		TSet<FName>& OutFolderLabelsPackaged,
		TMap<FName, FName>& OutLabelAssets
	);

	static void ComputeAssetsUsed(
		TArray<FAssetData>& OutUsed,
		TArray<FAssetData>& OutFolderLabelOnly,
		TMap<FName, FPjcAssetUsage>& OutUsage,
		const bool bShowSlowTask
	);

	static void ShowNotification(const FString& Msg, const SNotificationItem::ECompletionState State, const float Duration);

	// Source control provider is set up, or repository files (.git, .svn, ...) found next to project or above it
	static bool ProjectHasVersionControl();

	// Added to every delete confirmation, plain words for everyone (not only programmers)
	static FString GetDeleteWarning();

	static void ShowNotificationWithOutputLog(const FString& Msg, const SNotificationItem::ECompletionState State, const float Duration);

	static void ShaderCompilationEnable();

	static void ShaderCompilationDisable();

	static void OpenPathInFileExplorer(const FString& InPath);

	static void OpenAssetEditor(const FAssetData& InAsset);

	static void OpenSizeMapViewer(const TArray<FAssetData>& InAssets);

	static void OpenReferenceViewer(const TArray<FAssetData>& InAssets);

	static void OpenAssetAuditViewer(const TArray<FAssetData>& InAssets);

	static void TryOpenFile(const FString& InPath);

	static FString GetPathExternalActors();

	static FString GetPathExternalObjects();

	static FAssetToolsModule& GetModuleAssetTools();

	static FAssetRegistryModule& GetModuleAssetRegistry();

	static FContentBrowserModule& GetModuleContentBrowser();

	static FPropertyEditorModule& GetModulePropertyEditor();

  private:

	// project changes since the last scan
	void OnAssetAddedEvent(const FAssetData& Asset);

	void OnAssetRemovedEvent(const FAssetData& Asset);

	void OnAssetRenamedEvent(const FAssetData& Asset, const FString& OldObjectPath);

	void OnPackageSavedEvent(const FString& Filename, UObject* Package);

	static bool IsProjectChange(const FName Package);

	FDelegateHandle AssetAddedHandle;
	FDelegateHandle AssetRemovedHandle;
	FDelegateHandle AssetRenamedHandle;
	FDelegateHandle PackageSavedHandle;

	void OnPackageDirtyEvent(UPackage* Package);

	FDelegateHandle PackageDirtyHandle;

	// Assets of the scanned roots, one per package, redirectors included: reference chains and roots go through them
	static void GetAssetsScanned(TArray<FAssetData>& Assets);

	// Reads source and config files once for GetAssetsIndirect and GetAssetsInNamedFolders
	static void SearchSourceAndConfig(
		TArray<FAssetData>& Assets,
		TArray<FPjcAssetIndirectInfo>& Infos,
		TArray<FPjcAssetIndirectInfo>& FolderInfos,
		const bool bShowSlowTask
	);

	// Packages of GetProjectRedirectors
	static void GetPackagesRedirector(TSet<FName>& Packages);

	// Localized copies (L10N) of the redirectors that are redirectors too: they are fixed together
	static void AddLocalizedRedirectors(TArray<FAssetData>& Redirectors);

	// Adds redirects for the old paths of the redirectors to Config/DefaultEngine.ini ([CoreRedirects]) and to this session,
	// how many redirectors got one. False when the file could not be written: nothing was added
	static bool AddCoreRedirects(const TArray<UObjectRedirector*>& Redirectors, int32& OutNum);

	// Why a redirector cannot be deleted now (checked out by someone else, not at the latest revision) and what to do, empty
	// when it can
	static FString GetRedirectorDeleteBlock(const FName Package, FString& OutHint);

	// Why a package does not load when its file name differs from the asset name only in letter case, empty otherwise
	static FString GetCaseMismatch(const FName Package);

	// Asset registry ready, asset editors closed, unsaved assets saved
	static bool PrepareDelete();

	// Takes the next assets that no asset on the list references, or a circle when there are none. Ends at the number of
	// assets or at their size on disk
	// @return false for a circle, its assets only go together
	static bool BucketFill(TArray<FAssetData>& AssetsUnused, TArray<FAssetData>& Bucket, const int32 BucketSize);

	static int32 DeleteAssetsReferencedByFolderLabels(const TArray<FAssetData>& Assets);

	static int32 DeleteAssetsHeldByEachOther(const TArray<FAssetData>& Assets, FPjcDeleteProgress* Progress);

	// OutHolders: by object path, class and path of what holds it
	static void RemoveAssetsHeldOutside(TArray<UObject*>& Assets, TMap<FString, FString>* OutHolders = nullptr);

	// Why an asset no live object holds was not deleted: the first saved asset that references it
	static FPjcKept GetKeptReason(const FName& PackageName);

	// Label with "Label Assets In My Directory" in the package, null when there is none
	static const UPrimaryAssetLabel* GetFolderLabel(const FName& PackageName);

	// The cook packages every asset in the label's folder: Always Cook or a Development Always rule, label type not editor only
	static bool FolderLabelIsPackaged(const UPrimaryAssetLabel& Label);

	// Class names that exclude settings make used: excluded by user (exact), always used classes and cinematic classes (derived)
	static void GetClassNamesExcludedBy(TSet<FName>& OutUserExcluded, TSet<FName>& OutUsedClasses, TSet<FName>& OutCinematic);

	static FString
	GetExcludedDetail(const FAssetData& Asset, const TSet<FName>& UserExcluded, const TSet<FName>& UsedClasses, const TSet<FName>& Cinematic);

	static FString GetPrimaryDetail(const FAssetData& Asset);

	// Exclusion rule that matches the asset (excluded classes match exactly and must be loaded), false when none does
	static bool GetExclusion(const FAssetData& Asset, FPjcExclusion& OutExclusion);

	static FString GetEngineReferencedDetail(const FAssetData& Asset);

	// Loads the assets of a batch. False when some did not load, or the user stopped it
	// @param bCanSplit little free memory ends the loading early. OutRest: the assets that are not in the batch then
	static bool BucketPrepare(
		TArray<FAssetData>& Bucket,
		const bool bCanSplit,
		TArray<FAssetData>& OutRest,
		TArray<UObject*>& LoadedAssets,
		bool& bOutCanceled,
		const TFunction<bool(int32 NumLoaded, const FString& Current)>& OnLoad
	);

	// Takes out the assets that something outside the list references on disk: the engine deletes none of a list then
	// @param CanIgnore says which referencers do not count
	static void RemoveAssetsHeldOnDisk(TArray<UObject*>& Assets, const TFunction<bool(FName)>& CanIgnore = nullptr);

	static int32 BucketDelete(const TArray<UObject*>& LoadedAssets);
};
