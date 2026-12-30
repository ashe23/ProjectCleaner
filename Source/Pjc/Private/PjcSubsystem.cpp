// Copyright Ashot Barkhudaryan. All Rights Reserved.

#include "PjcSubsystem.h"
#include "SourceControlHelpers.h"
#include "SourceControlOperations.h"
#include "ISourceControlProvider.h"
#include "UObject/CoreRedirects.h"
#include "PjcCookInfo.h"
#include "PjcFormat.h"
#include "PjcScanDraft.h"
#include "PjcConstants.h"
#include "PjcShim.h"
#include "PjcSettings.h"
#include "Pjc.h"
// Engine Headers
#include "AssetManagerEditorModule.h"
#include "BlueprintActionDatabase.h"
#include "AnimationModifier.h"
#include "EditorUtilityBlueprint.h"
#include "EditorUtilityWidget.h"
#include "EditorUtilityWidgetBlueprint.h"
#include "FileHelpers.h"
#include "ISourceControlModule.h"
#if ENGINE_MAJOR_VERSION >= 5
#include "HAL/PlatformFileManager.h"
#include "UObject/ObjectSaveContext.h"
#else
#include "HAL/PlatformFilemanager.h"
#endif
#include "ObjectTools.h"
#include "PackageTools.h"
#include "ShaderCompiler.h"
#include "Misc/ScopeExit.h"
#include "Settings/ContentBrowserSettings.h"
#include "Settings/ProjectPackagingSettings.h"
#include "Engine/AssetManager.h"
#include "Engine/PrimaryAssetLabel.h"
#include "GameplayTagContainer.h"
#include "GameplayTagsManager.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Notifications/NotificationManager.h"
#include "Internationalization/Regex.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/ScopedSlowTask.h"
#include "Editor.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformMemory.h"
#include "HAL/IConsoleManager.h"
#include "Misc/Paths.h"
#include "Misc/PackageName.h"
#include "UObject/ObjectRedirector.h"
#include "UObject/Linker.h"
#include "UObject/LinkerLoad.h"
#include "UObject/ReferencerFinder.h"
#include "UObject/StrongObjectPtr.h"
#include "Widgets/Notifications/SNotificationList.h"
#include "Framework/Docking/TabManager.h"
#include "HAL/PlatformProcess.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "AssetToolsModule.h"
#include "ContentBrowserModule.h"
#include "PropertyEditorModule.h"
#include "Misc/App.h"
#include "Misc/ConfigCacheIni.h"

namespace
{
	struct FPjcScanCache
	{
		int32 Depth = 0;
		TOptional<TArray<FAssetData>> AssetsAll;
		TOptional<TArray<FAssetData>> AssetsUsed;
		TOptional<TArray<FAssetData>> AssetsUnused;
		TOptional<TArray<FAssetData>> AssetsIndirect;
		TOptional<TArray<FPjcAssetIndirectInfo>> AssetsIndirectInfos;
		TOptional<TArray<FPjcAssetIndirectInfo>> AssetsInNamedFolders;
		TOptional<TArray<FAssetData>> AssetsExcluded;
		TOptional<TArray<FAssetData>> AssetsEngineReferenced;
		TOptional<TArray<FAssetData>> AssetsFolderLabelOnly;
		TOptional<TMap<FName, FPjcAssetUsage>> AssetsUsage;
		TOptional<TArray<FString>> PlatformsCookAll;
		TOptional<TArray<FString>> FoldersUsedByProject;
		TOptional<TSet<FString>> SourceAndConfigWords;
		TOptional<TSet<FString>> FileNamesInText;
		TOptional<TMap<FString, FName>> MediaPaths;
		TOptional<TArray<FString>> RootPaths;

		void Reset() {
			AssetsAll.Reset();
			AssetsUsed.Reset();
			AssetsUnused.Reset();
			AssetsIndirect.Reset();
			AssetsIndirectInfos.Reset();
			AssetsInNamedFolders.Reset();
			AssetsExcluded.Reset();
			AssetsEngineReferenced.Reset();
			AssetsFolderLabelOnly.Reset();
			AssetsUsage.Reset();
			PlatformsCookAll.Reset();
			FoldersUsedByProject.Reset();
			SourceAndConfigWords.Reset();
			FileNamesInText.Reset();
			MediaPaths.Reset();
			RootPaths.Reset();
		}
	};

	FPjcScanCache ScanCache;

	// progress of the running scan, for the Scan window
	FPjcScanProgress* PjcScanProgress = nullptr;
	EPjcScanStep PjcScanStepNow = EPjcScanStep::Registry;
	double PjcScanProgressTime = 0.0;

	void PjcScanStep(const EPjcScanStep Step, const FString& Current = FString {}) {
		PjcScanStepNow = Step;
		PjcScanProgressTime = FPlatformTime::Seconds();
		if (PjcScanProgress && PjcScanProgress->OnStep) {
			PjcScanProgress->OnStep(Step, Current);
		}
	}

	void PjcScanFound(const EPjcScanStep Step, const FString& Found) {
		if (PjcScanProgress && PjcScanProgress->OnFound) {
			PjcScanProgress->OnFound(Step, Found);
		}
	}

	// The position is inside a quoted string of the line ("..." or '...'), escaped quotes skipped
	bool PjcIsInQuotes(const FString& Line, const int32 Position) {
		TCHAR Quote = 0;
		for (int32 Index = 0; Index < Position && Index < Line.Len(); ++Index) {
			const TCHAR Char = Line[Index];
			if (Char == TEXT('\\')) {
				++Index;
			}
			else if (Quote == 0 && (Char == TEXT('"') || Char == TEXT('\''))) {
				Quote = Char;
			}
			else if (Char == Quote) {
				Quote = 0;
			}
		}
		return Quote != 0;
	}

	// Whether revision control can answer now. Without a window the engine connects only at the first command and says "not
	// available" until then: connect first, or files that someone else has checked out look free
	bool PjcRevisionControlReady() {
		ISourceControlModule& Module = ISourceControlModule::Get();
		if (!Module.IsEnabled()) return false;

		ISourceControlProvider& Provider = Module.GetProvider();
		if (!Provider.IsAvailable() && (IsRunningCommandlet() || FApp::IsUnattended())) {
			Provider.Login();
		}
		return Provider.IsAvailable();
	}

	// The same question the engine asks before each delete
	bool PjcEditorAllowsDelete(const TArray<UObject*>& Objects) {
		FCanDeleteAssetResult Answer;
		if (Objects.Num() > 0) FEditorDelegates::OnAssetsCanDelete.Broadcast(Objects, Answer);
		return Answer.Get();
	}

	// [AssetRegistry] in Engine.ini can hide folders from the asset registry: their files are not corrupted
	bool PjcIsHiddenFromRegistry(const FString& Package) {
		TArray<FString> Hidden;
		TArray<FString> HiddenInRoots;
		GConfig->GetArray(TEXT("AssetRegistry"), TEXT("BlacklistPackagePathScanFilters"), Hidden, GEngineIni);
		GConfig->GetArray(TEXT("AssetRegistry"), TEXT("BlacklistContentSubPathScanFilters"), HiddenInRoots, GEngineIni);
		int32 RootEnd = INDEX_NONE;
		if (Package.Mid(1).FindChar(TEXT('/'), RootEnd)) {
			for (const FString& Folder : HiddenInRoots) {
				Hidden.Add(Package.Left(RootEnd + 1) / Folder);
			}
		}
		return Hidden.ContainsByPredicate([&Package](FString Folder) {
			Folder.RemoveFromEnd(TEXT("/"));
			return !Folder.IsEmpty() && (Package.Equals(Folder, ESearchCase::IgnoreCase) || Package.StartsWith(Folder + TEXT("/")));
		});
	}

	// Cancel in the Scan window: long steps stop in their loop, the scan then ends and the last result stays
	bool PjcScanCanceled() {
		return PjcScanProgress && PjcScanProgress->bCancelRequested;
	}

	// the item being read, at most 20 times a second
	void PjcScanCurrent(const FString& Current) {
		if (!PjcScanProgress || FPlatformTime::Seconds() - PjcScanProgressTime < 0.05) return;

		PjcScanStep(PjcScanStepNow, Current);
	}

	// what kept each asset last cleanup could not delete, shown by the Inspector and Assets Unused
	TMap<FName, FPjcKept> LastCleanupKept;

	// last Scan, shared by every tab
	FPjcScanResult LastScan;
	UPjcSubsystem::FPjcDelegateScanFinished ScanFinished;
	FPjcProjectChanges ProjectChanges;
	// files saved since the asset registry last read them: it reads a saved file only some frames later
	TSet<FString> FilesSaved;
	int32 NumSaves = 0;
	// packages that got dirty, the engine's list is checked only while this is not empty
	TSet<TWeakObjectPtr<UPackage>> PackagesDirty;
	uint64 UnsavedFrame = MAX_uint64;
	bool bUnsaved = false;

	// the settings the last scan used: an object gets the values its class has now
	TArray<TStrongObjectPtr<UObject>> SettingsScanned;

	TArray<TStrongObjectPtr<UObject>> PjcCopySettings() {
		TArray<TStrongObjectPtr<UObject>> Copies;
		for (UClass* Class : {UPjcScanSettings::StaticClass(), UPjcAssetExcludeSettings::StaticClass(), UPjcFileExcludeSettings::StaticClass()}) {
			Copies.Emplace(NewObject<UObject>(GetTransientPackage(), Class));
		}
		return Copies;
	}

	// detail of the cinematic reason, then the class
	const FString PjcCinematicDetail = TEXT("Cinematic ");

	template<typename T>
	bool ScanCacheGet(const TOptional<T>& Cached, T& Out) {
		if (ScanCache.Depth == 0 || !Cached.IsSet()) return false;

		Out = Cached.GetValue();
		return true;
	}

	template<typename T>
	void ScanCacheSet(TOptional<T>& Cached, const T& Value) {
		if (ScanCache.Depth == 0) return;

		Cached = Value;
	}

	// the real asset at the end of a chain (redirector to redirector to asset), null when the chain ends nowhere
	UObject* GetFinalDestination(const UObjectRedirector* Redirector) {
		UObject* Destination = Redirector ? Redirector->DestinationObject : nullptr;
		for (int32 Step = 0; Step < 64; ++Step) {
			const UObjectRedirector* Next = Cast<UObjectRedirector>(Destination);
			if (!Next) return Destination;

			Destination = Next->DestinationObject;
		}
		return nullptr;
	}

	// Files only the editor reads, so a name in them keeps an asset for the editor only: the source of an editor module
	// (its type in the .uproject or a .uplugin: Editor, EditorNoCommandlet, EditorAndProgram, UncookedOnly), Python
	// scripts (the editor runs them) and editor config files (DefaultEditor*.ini, <Platform>/<Platform>Editor*.ini).
	// Everything else counts for the game: a module no descriptor names, Developer modules (development games load
	// them), game config
	class FPjcEditorFiles
	{
	  public:

		FPjcEditorFiles() {
			ProjectDir = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir());
			ProjectDir.RemoveFromEnd(TEXT("/"));

			TArray<FString> Descriptors;
			IFileManager::Get().FindFilesRecursive(Descriptors, *FPaths::ProjectPluginsDir(), TEXT("*.uplugin"), true, false);
			Descriptors.Add(FPaths::GetProjectFilePath());
			for (const FString& Descriptor : Descriptors) {
				FString Text;
				TSharedPtr<FJsonObject> Root;
				if (!FFileHelper::LoadFileToString(Text, *Descriptor) || !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Root)
					|| !Root.IsValid()) {
					continue;
				}

				const TArray<TSharedPtr<FJsonValue>>* ModuleList = nullptr;
				if (!Root->TryGetArrayField(TEXT("Modules"), ModuleList)) continue;

				for (const TSharedPtr<FJsonValue>& Value : *ModuleList) {
					const TSharedPtr<FJsonObject>* Module = nullptr;
					FString Name;
					FString Type;
					if (!Value->TryGetObject(Module) || !(*Module)->TryGetStringField(TEXT("Name"), Name)
						|| !(*Module)->TryGetStringField(TEXT("Type"), Type)) {
						continue;
					}
					(IsEditorType(Type) ? EditorModules : GameModules).Add(Name);
				}
			}
		}

		bool Contains(const FString& File) const {
			const FString Extension = FPaths::GetExtension(File);
			if (PjcConstants::PythonFileExtensions.Contains(Extension)) return true;

			if (PjcConstants::ConfigFileExtensions.Contains(Extension)) {
				const FString Name = FPaths::GetBaseFilename(File);
				const FString Platform = FPaths::GetCleanFilename(FPaths::GetPath(File));
				return Name.StartsWith(TEXT("DefaultEditor")) || Name.StartsWith(Platform + TEXT("Editor"));
			}

			const FString Module = ModuleOf(FPaths::GetPath(File));
			return EditorModules.Contains(Module) && !GameModules.Contains(Module);
		}

	  private:

		static bool IsEditorType(const FString& Type) {
			return Type == TEXT("Editor") || Type == TEXT("EditorNoCommandlet") || Type == TEXT("EditorAndProgram") || Type == TEXT("UncookedOnly");
		}

		// the module a folder belongs to: the nearest folder up with a <Module>.Build.cs, inside the project
		FString ModuleOf(const FString& Folder) const {
			if (const FString* Known = FolderModules.Find(Folder)) return *Known;

			FString Module;
			TArray<FString> BuildFiles;
			IFileManager::Get().FindFiles(BuildFiles, *(Folder / TEXT("*.Build.cs")), true, false);
			if (BuildFiles.Num() > 0) {
				Module = BuildFiles[0].LeftChop(FString {TEXT(".Build.cs")}.Len());
			}
			else if (Folder.Len() > ProjectDir.Len() && Folder.StartsWith(ProjectDir)) {
				Module = ModuleOf(FPaths::GetPath(Folder));
			}
			FolderModules.Add(Folder, Module);
			return Module;
		}

		FString ProjectDir;
		TSet<FString> EditorModules;
		TSet<FString> GameModules;
		mutable TMap<FString, FString> FolderModules;
	};

	// excluded classes and the names of their subclasses, for GetExclusion. Each scan finds them again: new Blueprint
	// subclasses come with new assets
	TArray<FString> PjcExclusionClassPaths;
	TArray<TSet<FName>> PjcExclusionClassNames;

	// marks of assets that are gone (deleted by a cleanup or elsewhere) come off the settings: the list holds only what exists
	void PjcPruneMarkedUnused() {
		UPjcAssetExcludeSettings* Settings = GetMutableDefault<UPjcAssetExcludeSettings>();
		const auto IsGone = [](const FString& Path) {
			const FString Package = FSoftObjectPath {Path}.GetLongPackageName();
			return !Package.IsEmpty() && !FPackageName::DoesPackageExist(Package);
		};
		const int32 Num = Settings->MarkedUnusedAssets.RemoveAll([&IsGone](const TSoftObjectPtr<UObject>& Asset) {
			return IsGone(Asset.ToSoftObjectPath().ToString());
		});
		if (Num == 0) return;

		PjcShim::UpdateDefaultConfigFile(Settings);
		UE_LOG(LogProjectCleaner, Display, TEXT("Removed %d marks of deleted assets"), Num);
	}

	// packages of the assets to review the user marked unused
	TSet<FName> PjcGetPackagesMarkedUnused() {
		TSet<FName> Packages;
		for (const auto& Asset : GetDefault<UPjcAssetExcludeSettings>()->MarkedUnusedAssets) {
			const FString Package = Asset.ToSoftObjectPath().GetLongPackageName();
			if (!Package.IsEmpty()) Packages.Add(FName {*Package});
		}
		return Packages;
	}
}	// namespace

FPjcScanCacheScope::FPjcScanCacheScope() {
	++ScanCache.Depth;
}

FPjcScanCacheScope::~FPjcScanCacheScope() {
	if (--ScanCache.Depth == 0) {
		ScanCache.Reset();
	}
}

void UPjcSubsystem::Initialize(FSubsystemCollectionBase& Collection) {
	Super::Initialize(Collection);

	MoveExclusionsToProject();
	MoveUsedClassesToExclusions();

	IAssetRegistry& Registry = GetModuleAssetRegistry().Get();
	AssetAddedHandle = Registry.OnAssetAdded().AddUObject(this, &UPjcSubsystem::OnAssetAddedEvent);
	AssetRemovedHandle = Registry.OnAssetRemoved().AddUObject(this, &UPjcSubsystem::OnAssetRemovedEvent);
	AssetRenamedHandle = Registry.OnAssetRenamed().AddUObject(this, &UPjcSubsystem::OnAssetRenamedEvent);
#if ENGINE_MAJOR_VERSION >= 5
	const auto OnSaved = [this](const FString& Filename, UPackage* Package, FObjectPostSaveContext) {
		OnPackageSavedEvent(Filename, Package);
	};
	PackageSavedHandle = UPackage::PackageSavedWithContextEvent.AddWeakLambda(this, OnSaved);
#else
	PackageSavedHandle = UPackage::PackageSavedEvent.AddUObject(this, &UPjcSubsystem::OnPackageSavedEvent);
#endif

	TArray<UPackage*> Dirty;
	FEditorFileUtils::GetDirtyWorldPackages(Dirty);
	FEditorFileUtils::GetDirtyContentPackages(Dirty);
	for (UPackage* Package : Dirty) {
		PackagesDirty.Add(Package);
	}
	PackageDirtyHandle = UPackage::PackageDirtyStateChangedEvent.AddUObject(this, &UPjcSubsystem::OnPackageDirtyEvent);
}

int32 UPjcSubsystem::MoveUsedClassesToExclusions() {
	UPjcScanSettings* ScanSettings = GetMutableDefault<UPjcScanSettings>();
	if (ScanSettings->UsedClasses.Num() == 0) return 0;

	UPjcAssetExcludeSettings* Exclusions = GetMutableDefault<UPjcAssetExcludeSettings>();
	int32 NumMoved = 0;
	for (const auto& UsedClass : ScanSettings->UsedClasses) {
		if (UsedClass.IsNull() || Exclusions->ExcludedClasses.Contains(UsedClass)) continue;

		Exclusions->ExcludedClasses.Add(UsedClass);
		++NumMoved;
	}
	ScanSettings->UsedClasses.Reset();
	PjcShim::UpdateDefaultConfigFile(Exclusions);
	PjcShim::UpdateDefaultConfigFile(ScanSettings);
	UE_LOG(LogProjectCleaner, Display, TEXT("Moved %d always used classes into the excluded classes"), NumMoved);
	return NumMoved;
}

int32 UPjcSubsystem::MoveExclusionsToProject() {
	if (!GConfig) return 0;

	const int32 NumFilesMoved = MoveFileExclusionsToProject();

	const FString Section = UPjcAssetExcludeSettings::StaticClass()->GetPathName();
	TArray<FString> Folders;
	TArray<FString> Classes;
	TArray<FString> Assets;
	GConfig->GetArray(*Section, TEXT("ExcludedFolders"), Folders, GEditorPerProjectIni);
	GConfig->GetArray(*Section, TEXT("ExcludedClasses"), Classes, GEditorPerProjectIni);
	GConfig->GetArray(*Section, TEXT("ExcludedAssets"), Assets, GEditorPerProjectIni);
	if (Folders.Num() + Classes.Num() + Assets.Num() == 0) return NumFilesMoved;

	const auto Unquote = [](FString Value) {
		Value.TrimStartAndEndInline();
		Value.TrimQuotesInline();
		return Value;
	};

	UPjcAssetExcludeSettings* Settings = GetMutableDefault<UPjcAssetExcludeSettings>();
	int32 NumMoved = 0;
	for (const auto& Entry : Folders) {
		FString Path;
		if (!FParse::Value(*Entry, TEXT("Path="), Path)) continue;

		Path.RemoveFromEnd(TEXT(")"));
		Path = Unquote(Path);
		if (Path.IsEmpty() || Settings->ExcludedFolders.ContainsByPredicate([&Path](const FDirectoryPath& Dir) {
				return Dir.Path == Path;
			}))
			continue;

		Settings->ExcludedFolders.Add(FDirectoryPath {Path});
		++NumMoved;
	}
	for (const auto& Entry : Classes) {
		const TSoftClassPtr<UObject> Class {FSoftObjectPath {Unquote(Entry)}};
		if (Class.IsNull() || Settings->ExcludedClasses.Contains(Class)) continue;

		Settings->ExcludedClasses.Add(Class);
		++NumMoved;
	}
	for (const auto& Entry : Assets) {
		const TSoftObjectPtr<UObject> Asset {FSoftObjectPath {Unquote(Entry)}};
		if (Asset.IsNull() || Settings->ExcludedAssets.Contains(Asset)) continue;

		Settings->ExcludedAssets.Add(Asset);
		++NumMoved;
	}

	PjcShim::UpdateDefaultConfigFile(Settings);
	GConfig->EmptySection(*Section, GEditorPerProjectIni);
	GConfig->Flush(false, GEditorPerProjectIni);

	const TCHAR* Where = TEXT("the project settings (Config/DefaultEditor.ini)");
	UE_LOG(LogProjectCleaner, Display, TEXT("Moved %d exclusion(s) from your editor preferences to %s, shared with the team"), NumMoved, Where);
	return NumMoved + NumFilesMoved;
}

int32 UPjcSubsystem::MoveFileExclusionsToProject() {
	const FString Section = UPjcFileExcludeSettings::StaticClass()->GetPathName();
	TArray<FString> Files;
	TArray<FString> Extensions;
	GConfig->GetArray(*Section, TEXT("ExcludedFiles"), Files, GEditorPerProjectIni);
	GConfig->GetArray(*Section, TEXT("ExcludedExtensions"), Extensions, GEditorPerProjectIni);
	if (Files.Num() + Extensions.Num() == 0) return 0;

	UPjcFileExcludeSettings* Settings = GetMutableDefault<UPjcFileExcludeSettings>();
	int32 NumMoved = 0;
	for (const auto& Entry : Files) {
		FString Path;
		if (!FParse::Value(*Entry, TEXT("FilePath="), Path)) continue;

		Path.RemoveFromEnd(TEXT(")"));
		Path.TrimStartAndEndInline();
		Path.TrimQuotesInline();
		if (Path.IsEmpty() || Settings->ExcludedFiles.ContainsByPredicate([&Path](const FFilePath& File) {
				return File.FilePath == Path;
			}))
			continue;

		FFilePath FilePath;
		FilePath.FilePath = Path;
		Settings->ExcludedFiles.Add(FilePath);
		++NumMoved;
	}
	for (const auto& Entry : Extensions) {
		const FString Extension = Entry.TrimStartAndEnd().TrimQuotes();
		if (Extension.IsEmpty() || Settings->ExcludedExtensions.Contains(Extension)) continue;

		Settings->ExcludedExtensions.Add(Extension);
		++NumMoved;
	}

	PjcShim::UpdateDefaultConfigFile(Settings);
	GConfig->EmptySection(*Section, GEditorPerProjectIni);
	GConfig->Flush(false, GEditorPerProjectIni);
	return NumMoved;
}

void UPjcSubsystem::Deinitialize() {
	if (FModuleManager::Get().IsModuleLoaded(TEXT("AssetRegistry"))) {
		IAssetRegistry& Registry = GetModuleAssetRegistry().Get();
		Registry.OnAssetAdded().Remove(AssetAddedHandle);
		Registry.OnAssetRemoved().Remove(AssetRemovedHandle);
		Registry.OnAssetRenamed().Remove(AssetRenamedHandle);
	}
#if ENGINE_MAJOR_VERSION >= 5
	UPackage::PackageSavedWithContextEvent.Remove(PackageSavedHandle);
#else
	UPackage::PackageSavedEvent.Remove(PackageSavedHandle);
#endif
	UPackage::PackageDirtyStateChangedEvent.Remove(PackageDirtyHandle);
	PackagesDirty.Reset();
	SettingsScanned.Reset();

	Super::Deinitialize();
}

const FPjcProjectChanges& UPjcSubsystem::GetChangesSinceScan() {
	return ProjectChanges;
}

bool UPjcSubsystem::HasSettingsChanges() {
	if (!LastScan.IsValid()) return false;

	for (const auto& Scanned : SettingsScanned) {
		const UObject* Now = Scanned->GetClass()->GetDefaultObject();
		for (TFieldIterator<FProperty> It {Scanned->GetClass()}; It; ++It) {
			if (It->HasAnyPropertyFlags(CPF_Config) && !It->Identical_InContainer(Now, Scanned.Get())) return true;
		}
	}
	return false;
}

bool UPjcSubsystem::HasUnsavedAssets() {
	for (auto It = PackagesDirty.CreateIterator(); It; ++It) {
		if (!It->IsValid() || !(*It)->IsDirty()) It.RemoveCurrent();
	}
	if (PackagesDirty.Num() == 0) return false;

	// the same packages the save prompt lists; buttons ask every frame, the list is read once a frame
	if (UnsavedFrame != GFrameCounter) {
		UnsavedFrame = GFrameCounter;
		TArray<UPackage*> Dirty;
		FEditorFileUtils::GetDirtyWorldPackages(Dirty);
		FEditorFileUtils::GetDirtyContentPackages(Dirty);
		bUnsaved = Dirty.Num() > 0;
	}
	return bUnsaved;
}

void UPjcSubsystem::ReadSavedFiles() {
	IAssetRegistry& Registry = GetModuleAssetRegistry().Get();
	if (FilesSaved.Num() == 0 || Registry.IsLoadingAssets()) return;

	const TArray<FString> Files = FilesSaved.Array().FilterByPredicate([](const FString& File) {
		return FPaths::FileExists(File);
	});
	FilesSaved.Reset();
	if (Files.Num() > 0) Registry.ScanFilesSynchronous(Files, true);
}

bool UPjcSubsystem::KnowsReferences() {
	const TCHAR* CommandLine = FCommandLine::Get();
	if (!FParse::Param(CommandLine, TEXT("NoDependsGathering")) || FParse::Param(CommandLine, TEXT("ForceDependsGathering"))) return true;

	UE_LOG(LogProjectCleaner, Error, TEXT("The editor runs with -NoDependsGathering and knows no references. Start it without this option"));
	return false;
}

bool UPjcSubsystem::CloseAssetEditors() {
	if (!GEditor) return true;

	// the engine reports success when an editor stays open after its "save changes" prompt was cancelled: count what is open
	UAssetEditorSubsystem* Editors = GEditor->GetEditorSubsystem<UAssetEditorSubsystem>();
	Editors->CloseAllAssetEditors();
	return Editors->GetAllEditedAssets().Num() == 0;
}

void UPjcSubsystem::OnPackageDirtyEvent(UPackage* Package) {
	// the answer of this frame is old now
	UnsavedFrame = MAX_uint64;
	if (Package && Package->IsDirty()) PackagesDirty.Add(Package);
}

bool UPjcSubsystem::IsProjectChange(const FName Package) {
	// before the first scan and while the registry discovers assets nothing is compared yet
	if (!LastScan.IsValid() || GetModuleAssetRegistry().Get().IsLoadingAssets()) return false;

	return PathIsInsideProject(Package.ToString());
}

void UPjcSubsystem::OnAssetAddedEvent(const FAssetData& Asset) {
	if (IsProjectChange(Asset.PackageName)) {
		ProjectChanges.Add(ProjectChanges.NumAdded, Asset.PackageName);
	}
}

void UPjcSubsystem::OnAssetRemovedEvent(const FAssetData& Asset) {
	if (IsProjectChange(Asset.PackageName)) {
		ProjectChanges.Add(ProjectChanges.NumRemoved, Asset.PackageName);
	}
}

void UPjcSubsystem::OnAssetRenamedEvent(const FAssetData& Asset, const FString& OldObjectPath) {
	if (IsProjectChange(Asset.PackageName)) {
		ProjectChanges.Add(ProjectChanges.NumRenamed, Asset.PackageName);
	}
}

void UPjcSubsystem::OnPackageSavedEvent(const FString& Filename, UObject* Package) {
	const FName PackageName = Package ? Package->GetOutermost()->GetFName() : NAME_None;
	// not an autosave, which goes to another file
	FString SavedAs;
	if (FPackageName::TryConvertFilenameToLongPackageName(Filename, SavedAs) && PackageName.ToString().Equals(SavedAs)) {
		FilesSaved.Add(FPaths::ConvertRelativePathToFull(Filename));
		++NumSaves;
	}
	if (!PackageName.IsNone() && IsProjectChange(PackageName)) {
		ProjectChanges.Add(ProjectChanges.NumSaved, PackageName);
	}
}

#if WITH_EDITOR
void UPjcSubsystem::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) {
	Super::PostEditChangeProperty(PropertyChangedEvent);

	SaveConfig();
}
#endif

void UPjcSubsystem::GetAssetsAll(TArray<FAssetData>& Assets) {
	if (GetModuleAssetRegistry().Get().IsLoadingAssets()) return;

	GetAssetsScanned(Assets);

	// redirectors are not content: GetProjectRedirectors lists them and only fixing them removes them
	TSet<FName> PackagesRedirector;
	GetPackagesRedirector(PackagesRedirector);
	Assets.RemoveAll([&PackagesRedirector](const FAssetData& Asset) {
		return PackagesRedirector.Contains(Asset.PackageName);
	});
}

void UPjcSubsystem::GetAssetsScanned(TArray<FAssetData>& Assets) {
	if (GetModuleAssetRegistry().Get().IsLoadingAssets()) return;
	if (ScanCacheGet(ScanCache.AssetsAll, Assets)) return;

	Assets.Reset();

	for (const auto& RootPath : GetProjectRootPaths()) {
		TArray<FAssetData> TempAssets;
		GetModuleAssetRegistry().Get().GetAssetsByPath(FName {*RootPath}, TempAssets, true);
		Assets.Append(TempAssets);
	}

	// Registry loaded from disk (commandlets) lists more than one asset per package, for example
	// BlueprintGeneratedClass next to its Blueprint. Everything here works per package, so keep
	// one entry per package: the main asset if there is one.
	TSet<FName> PackagesWithMainAsset;
	for (const auto& Asset : Assets) {
		if (Asset.IsUAsset()) {
			PackagesWithMainAsset.Add(Asset.PackageName);
		}
	}

	TSet<FName> PackagesAdded;
	PjcShim::RemoveAllSwapArray(Assets, [&](const FAssetData& Asset) {
		// World Partition actors and objects ('__ExternalActors__', '__ExternalObjects__') belong to their map
		if (FolderIsExternal(Asset.PackagePath.ToString())) return true;
		if (PathIsLeftOut(Asset.PackagePath.ToString())) return true;
		if (PackagesWithMainAsset.Contains(Asset.PackageName) && !Asset.IsUAsset()) return true;

		bool bAlreadyAdded = false;
		PackagesAdded.Add(Asset.PackageName, &bAlreadyAdded);
		return bAlreadyAdded;
	});

	ScanCacheSet(ScanCache.AssetsAll, Assets);
}

void UPjcSubsystem::GetAssetsUsed(TArray<FAssetData>& Assets, const bool bShowSlowTask) {
	if (GetModuleAssetRegistry().Get().IsLoadingAssets()) return;
	if (ScanCacheGet(ScanCache.AssetsUsed, Assets)) return;

	TArray<FAssetData> AssetsFolderLabelOnly;
	TMap<FName, FPjcAssetUsage> AssetsUsage;
	ComputeAssetsUsed(Assets, AssetsFolderLabelOnly, AssetsUsage, bShowSlowTask);

	ScanCacheSet(ScanCache.AssetsUsed, Assets);
	ScanCacheSet(ScanCache.AssetsFolderLabelOnly, AssetsFolderLabelOnly);
	ScanCacheSet(ScanCache.AssetsUsage, AssetsUsage);
}

void UPjcSubsystem::GetAssetsFolderLabelOnly(TArray<FAssetData>& Assets, const bool bShowSlowTask) {
	if (GetModuleAssetRegistry().Get().IsLoadingAssets()) return;
	if (ScanCacheGet(ScanCache.AssetsFolderLabelOnly, Assets)) return;

	TArray<FAssetData> AssetsUsed;
	TMap<FName, FPjcAssetUsage> AssetsUsage;
	ComputeAssetsUsed(AssetsUsed, Assets, AssetsUsage, bShowSlowTask);

	ScanCacheSet(ScanCache.AssetsUsed, AssetsUsed);
	ScanCacheSet(ScanCache.AssetsFolderLabelOnly, Assets);
	ScanCacheSet(ScanCache.AssetsUsage, AssetsUsage);
}

bool UPjcSubsystem::Scan(const bool bShowSlowTask, FPjcScanProgress* Progress) {
	if (GetModuleAssetRegistry().Get().IsLoadingAssets() || !KnowsReferences()) return false;

	ReadSavedFiles();
	const double StartTime = FPlatformTime::Seconds();
	PjcScanProgress = Progress;
	ON_SCOPE_EXIT {
		PjcScanProgress = nullptr;
	};
	// a cancel ends the scan between steps, the last result stays
	const auto IsCanceled = [Progress]() {
		if (Progress && Progress->bCancelRequested) {
			Progress->bCanceled = true;
		}
		return Progress && Progress->bCanceled;
	};
	PjcScanStep(EPjcScanStep::Registry);
	PjcScanFound(EPjcScanStep::Registry, TEXT("ready"));
	PjcPruneMarkedUnused();
	TArray<TStrongObjectPtr<UObject>> Settings = PjcCopySettings();
	PjcExclusionClassPaths.Reset();
	PjcExclusionClassNames.Reset();

	// the queries below share their intermediate results (references, source and config search)
	FPjcScanCacheScope ScanCacheScope;

	FPjcScanResult Result;
	PjcScanStep(EPjcScanStep::Assets);
	GetAssetsAll(Result.Assets);
	TSet<FName> Folders;
	for (const auto& Asset : Result.Assets) {
		Folders.Add(Asset.PackagePath);
	}
	const FString NumAssets = PjcFormat::Plural(Result.Assets.Num(), TEXT("asset"));
	if (PjcScanProgress) PjcScanProgress->NumAssets = Result.Assets.Num();
	PjcScanFound(EPjcScanStep::Assets, FString::Printf(TEXT("%s \u00B7 %s"), *NumAssets, *PjcFormat::Plural(Folders.Num(), TEXT("folder"))));
	if (IsCanceled()) return false;

	GetAssetsUsage(Result.Usage, bShowSlowTask);
	if (IsCanceled()) return false;

	// every place source and config files name an asset (the usage keeps the first), from the files the usage read
	{
		TArray<FAssetData> AssetsIndirect;
		TArray<FPjcAssetIndirectInfo> AssetsIndirectInfos;
		GetAssetsIndirect(AssetsIndirect, AssetsIndirectInfos, false);
		const FString ProjectDir = PathNormalize(FPaths::ConvertRelativePathToFull(FPaths::ProjectDir())) + TEXT("/");
		for (const auto& Info : AssetsIndirectInfos) {
			FString File = PathNormalize(Info.FilePath);
			FPaths::MakePathRelativeTo(File, *ProjectDir);
			FPjcSourceRef& Ref = Result.SourceRefs.FindOrAdd(Info.Asset.PackageName).AddDefaulted_GetRef();
			Ref.File = File;
			Ref.Line = Info.FileNum;
		}
	}

	GetAssetsUsed(Result.Used, bShowSlowTask);
	GetAssetsUnused(Result.Unused, bShowSlowTask);
	GetAssetsFolderLabelOnly(Result.FolderLabelOnly, bShowSlowTask);
	const FString NumUsed = PjcFormat::Count(Result.Used.Num());
	PjcScanFound(EPjcScanStep::References, FString::Printf(TEXT("%s used \u00B7 %s unused"), *NumUsed, *PjcFormat::Count(Result.Unused.Num())));
	if (IsCanceled()) return false;

	// redirectors are not content (none of the lists above has them): one per package, its main asset
	TArray<FAssetData> Redirectors;
	GetProjectRedirectors(Redirectors);
	TMap<FName, FAssetData> RedirectorByPackage;
	for (const auto& Redirector : Redirectors) {
		const FAssetData* Found = RedirectorByPackage.Find(Redirector.PackageName);
		if (!Found || (!Found->IsUAsset() && Redirector.IsUAsset())) {
			RedirectorByPackage.Add(Redirector.PackageName, Redirector);
		}
	}
	RedirectorByPackage.GenerateValueArray(Result.Redirectors);

	Result.Sizes.Reserve(Result.Assets.Num());
	for (const auto& Asset : Result.Assets) {
		Result.Sizes.Add(Asset.PackageName, GetAssetSize(Asset));
	}

	// the game uses what ships: roots that are not editor assets, assets the Asset Manager cooks by its rules (folders
	// of labels among them), and what those reach through the references the cooker follows (game hard and soft
	// references). Labels are left out with their references: they cook nothing themselves, and editor only label
	// types ignore AlwaysCook rules, so what a label lists ships only through a cook rule or another reference. What
	// only editor assets, labels or editor-only references reach is editor only.
	TSet<FName> Labels;
	for (const auto& Asset : Result.Assets) {
		const UClass* AssetClass = Asset.GetClass();
		if (AssetClass && AssetClass->IsChildOf(UPrimaryAssetLabel::StaticClass())) {
			Labels.Add(Asset.PackageName);
		}
	}

	// unused assets a folder label lists whose cook rule does not package them
	for (const auto& Label : Labels) {
		const UPrimaryAssetLabel* FolderLabel = GetFolderLabel(Label);
		if (!FolderLabel) continue;
		Result.FolderLabels.Add(Label);
		if (FolderLabelIsPackaged(*FolderLabel)) continue;

		const FString LabelPath = FPackageName::GetLongPackagePath(Label.ToString());
		for (const auto& Asset : Result.Unused) {
			const FString AssetPath = Asset.PackagePath.ToString();
			if (AssetPath == LabelPath || AssetPath.StartsWith(LabelPath + TEXT("/"))) {
				Result.FolderLabelUnused.Add(Asset.PackageName);
			}
		}
	}

	const UAssetManager* AssetManager = PjcShim::IsAssetManagerValid() ? &UAssetManager::Get() : nullptr;
	const auto IsCookedByRule = [AssetManager](const FName Package) {
		if (!AssetManager) return false;

		const EPrimaryAssetCookRule CookRule = AssetManager->GetPackageCookRule(Package);
		return CookRule == EPrimaryAssetCookRule::AlwaysCook || CookRule == EPrimaryAssetCookRule::DevelopmentAlwaysCook;
	};

	TSet<FName> GameUsed;
	TArray<FName> Stack;
	for (const auto& Pair : Result.Usage) {
		const FPjcAssetUsage& AssetUsage = Pair.Value;
		if (!AssetUsage.bUsed) continue;
		// the cook packages what a label labels, not the label: editor only, unless a cook packaged it (below)
		if (Labels.Contains(Pair.Key)) continue;

		const bool bEditorRoot = AssetUsage.Reason == EPjcUsageReason::Editor || AssetUsage.Reason == EPjcUsageReason::Splash
			|| AssetUsage.Reason == EPjcUsageReason::EditorSource || AssetUsage.Reason == EPjcUsageReason::Megascans;
		const bool bRoot = AssetUsage.Parent.IsNone() && !bEditorRoot;
		const bool bLabelPackaged = AssetUsage.Reason == EPjcUsageReason::FolderLabel;
		if (bRoot || bLabelPackaged || IsCookedByRule(Pair.Key)) {
			GameUsed.Add(Pair.Key);
			Stack.Add(Pair.Key);
		}
	}

	TArray<FName> Deps;
	IAssetRegistry& Registry = GetModuleAssetRegistry().Get();

	// a label whose cook rule packages it ships what it lists (explicit assets and Blueprints, its collection), as a
	// folder label ships its folder
	for (const auto& Label : Labels) {
		TArray<FAssetData> LabelData;
		Registry.GetAssetsByPackageName(Label, LabelData);
		const UPrimaryAssetLabel* LabelAsset = LabelData.Num() > 0 ? Cast<UPrimaryAssetLabel>(LabelData[0].GetAsset()) : nullptr;
		if (!LabelAsset || !FolderLabelIsPackaged(*LabelAsset)) continue;

		TArray<FName> Listed;
		for (const auto& Explicit : LabelAsset->ExplicitAssets) {
			Listed.Add(FName {*Explicit.ToSoftObjectPath().GetLongPackageName()});
		}
		for (const auto& Explicit : LabelAsset->ExplicitBlueprints) {
			Listed.Add(FName {*Explicit.ToSoftObjectPath().GetLongPackageName()});
		}
		if (!LabelAsset->AssetCollection.CollectionName.IsNone()) {
			TArray<FName> InCollection;
			PjcShim::GetPackagesInCollection(LabelAsset->AssetCollection.CollectionName, InCollection);
			Listed.Append(InCollection);
		}
		for (const FName Package : Listed) {
			if (!Result.IsUsed(Package)) continue;

			bool bAlreadyUsed = false;
			GameUsed.Add(Package, &bAlreadyUsed);
			if (!bAlreadyUsed) Stack.Add(Package);
		}
	}

	// a map ships with its actor files (World Partition, one file per actor) though it does not reference them: what
	// they use in game ships with the map
	TMap<FName, TArray<FName>> ActorFilesOfMap;
#if ENGINE_MAJOR_VERSION >= 5
	// from the files: the registry of 5.0 does not list actor files by path
	TArray<FString> ActorFiles;
	for (const FString& ContentDir : GetProjectContentDirs()) {
		for (const FString& Folder : {PjcShim::GetExternalActorsFolderName(), PjcShim::GetExternalObjectsFolderName()}) {
			const FString Dir = ContentDir / Folder;
			if (Folder.IsEmpty() || !IFileManager::Get().DirectoryExists(*Dir)) continue;

			ActorFiles.Reset();
			IFileManager::Get().FindFilesRecursive(ActorFiles, *Dir, *(TEXT("*") + FPackageName::GetAssetPackageExtension()), true, false);
			for (const FString& File : ActorFiles) {
				FString PackageName;
				if (!FPackageName::TryConvertFilenameToLongPackageName(File, PackageName)) continue;

				const FName Map = GetExternalOwner(FName {*PackageName});
				if (!Map.IsNone()) ActorFilesOfMap.FindOrAdd(Map).AddUnique(FName {*PackageName});
			}
		}
	}
#endif

	const auto WalkGameReferences = [&]() {
		while (Stack.Num() > 0) {
			const FName Current = PjcShim::PopArray(Stack);

			if (const TArray<FName>* Files = ActorFilesOfMap.Find(Current)) {
				for (const FName File : *Files) {
					bool bAlreadyUsed = false;
					GameUsed.Add(File, &bAlreadyUsed);
					if (!bAlreadyUsed) {
						Stack.Add(File);
					}
				}
			}

			UE::AssetRegistry::EDependencyQuery Query = UE::AssetRegistry::EDependencyQuery::Game;
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION == 0
			// the 5.0 registry records no game flag on what actor files reference: their hard references count
			if (FolderIsExternal(Current.ToString())) Query = UE::AssetRegistry::EDependencyQuery::Hard;
#endif
			Deps.Reset();
			Registry.GetDependencies(Current, Deps, UE::AssetRegistry::EDependencyCategory::Package, Query);
			for (const auto& Dep : Deps) {
				if (Labels.Contains(Dep) || !PathIsInsideProject(Dep.ToString())) continue;

				bool bAlreadyUsed = false;
				GameUsed.Add(Dep, &bAlreadyUsed);
				if (!bAlreadyUsed) {
					Stack.Add(Dep);
				}
			}
		}
	};
	WalkGameReferences();

	// localized copies ship with their source, the cooker adds them
	for (const auto& Pair : Result.Usage) {
		const FPjcAssetUsage& AssetUsage = Pair.Value;
		const bool bLocalizedUsed = AssetUsage.Reason == EPjcUsageReason::Localized && AssetUsage.bUsed;
		if (bLocalizedUsed && GameUsed.Contains(AssetUsage.Parent) && !GameUsed.Contains(Pair.Key)) {
			GameUsed.Add(Pair.Key);
			Stack.Add(Pair.Key);
		}
	}
	WalkGameReferences();

	// a cook is what ships: what it packaged is not editor only, whatever the references say. Cooks that took nearly
	// every asset tell nothing
	TArray<FString> PlatformsCookAll;
	ScanCacheGet(ScanCache.PlatformsCookAll, PlatformsCookAll);
	TArray<const FPjcCookInfo*> ShipCooks = FPjcCookInfo::GetAll();
	ShipCooks.RemoveAll([&PlatformsCookAll](const FPjcCookInfo* Cook) {
		return !Cook->IsValid() || PlatformsCookAll.Contains(Cook->Platform);
	});

	Result.Status.Reserve(Result.Assets.Num());
	for (const auto& Asset : Result.Assets) {
		const bool bReview = FPjcScanResult::IsReviewReason(Result.GetChainReason(Asset.PackageName));
		EPjcAssetStatus GameStatus = GameUsed.Contains(Asset.PackageName) ? EPjcAssetStatus::Used : EPjcAssetStatus::EditorOnly;
		const bool bCooked = GameStatus == EPjcAssetStatus::EditorOnly && ShipCooks.ContainsByPredicate([&Asset](const FPjcCookInfo* Cook) {
			return Cook->Cooked.Contains(Asset.PackageName);
		});
		if (bCooked && Result.IsUsed(Asset.PackageName) && !bReview) {
			GameStatus = EPjcAssetStatus::Used;
			Result.CookShipped.Add(Asset.PackageName);
		}
		const EPjcAssetStatus UsedStatus = bReview ? EPjcAssetStatus::Review : GameStatus;
		Result.Status.Add(Asset.PackageName, Result.IsUsed(Asset.PackageName) ? UsedStatus : EPjcAssetStatus::Unused);
	}

	// marked unused and unused now: the marks, and what only they kept (unused assets they reference)
	for (const FName Package : PjcGetPackagesMarkedUnused()) {
		if (!Result.Status.Contains(Package) || Result.IsUsed(Package)) continue;

		Result.MarkedUnusedRoots.Add(Package);
		TArray<FName> Queue {Package};
		while (Queue.Num() > 0) {
			const FName Current = Queue.Pop();
			if (Result.MarkedUnused.Contains(Current)) continue;

			Result.MarkedUnused.Add(Current);
			TArray<FName> Dependencies;
			GetModuleAssetRegistry().Get().GetDependencies(Current, Dependencies);
			for (const FName Dependency : Dependencies) {
				if (Result.Status.Contains(Dependency) && !Result.IsUsed(Dependency)) Queue.Add(Dependency);
			}
		}
	}

	// exclusion rules: what each keeps, and whether it is used without the rule (a used referencer outside exclusions)
	TSet<FName> ClassNamesUserExcluded;
	TSet<FName> ClassNamesUsed;
	TSet<FName> ClassNamesCinematic;
	GetClassNamesExcludedBy(ClassNamesUserExcluded, ClassNamesUsed, ClassNamesCinematic);
	TArray<FName> Referencers;
	for (const auto& Asset : Result.Assets) {
		FPjcExclusion Exclusion;
		if (!GetExclusion(Asset, Exclusion)) continue;

		Exclusion.bUsedAnyway = Result.GetChainReason(Asset.PackageName) != EPjcUsageReason::Excluded;
		Referencers.Reset();
		Registry.GetReferencers(Asset.PackageName, Referencers);
		for (const auto& Referencer : Referencers) {
			const bool bUsedOutside = Result.IsUsed(Referencer) && Result.GetChainReason(Referencer) != EPjcUsageReason::Excluded;
			Exclusion.bUsedAnyway |= bUsedOutside && Referencer != Asset.PackageName;
		}
		Result.Excluded.Add(Asset.PackageName, Exclusion);
	}

	// cook check: what the cooks saw of the unused assets
	TArray<const FPjcCookInfo*> Cooks = FPjcCookInfo::GetAll();
	for (const auto& Cook : Cooks) {
		Result.CookCheck.Platforms.Add(Cook->Platform);
	}
	Result.CookCheck.Time = Cooks.Num() > 0 ? Cooks[0]->Time : FDateTime {0};
	ScanCacheGet(ScanCache.PlatformsCookAll, Result.CookCheck.PlatformsCookAll);
	Cooks.RemoveAll([&Result](const FPjcCookInfo* Cook) {
		return Result.CookCheck.PlatformsCookAll.Contains(Cook->Platform);
	});
	for (const auto& Pair : Result.Usage) {
		Result.CookCheck.NumPackaged += Pair.Value.Reason == EPjcUsageReason::CookPackaged ? 1 : 0;
	}
	// a cook lists only the packages it visited: an unused asset nothing references is not in it, and the cook left it
	// out. Checked unless saved or added after the cook
	for (const auto& Asset : Result.Unused) {
		const auto IsChecked = [&Asset](const FPjcCookInfo* Cook) {
			return Cook->IsValid() && !Cook->IsSavedSince(Asset.PackageName);
		};
		const bool bChecked = Cooks.ContainsByPredicate(IsChecked);
		Result.CookCheck.NumChecked += bChecked ? 1 : 0;
		Result.CookCheck.NumNotChecked += bChecked || Cooks.Num() == 0 ? 0 : 1;
	}
	Result.CookCheck.NumChecked += Result.CookCheck.NumPackaged;

	// files that are not assets, and empty folders
	PjcScanStep(EPjcScanStep::Files);
	TArray<FString> FilesExternal;
	GetFilesExternalAll(FilesExternal);
	for (auto& File : FilesExternal) {
		FString Reason = GetFileKeptReason(File);
		if (Reason.IsEmpty()) {
			Result.FilesExternal.Add(MoveTemp(File));
		}
		else {
			Result.FilesExternalKept.Add(MoveTemp(File));
			Result.FilesExternalKeptReasons.Add(MoveTemp(Reason));
		}
	}
	TMap<FString, FString> CorruptedKept;
	FindFilesCorrupted(Result.FilesCorrupted, CorruptedKept, bShowSlowTask);
	CorruptedKept.GenerateKeyArray(Result.FilesCorruptedKept);
	CorruptedKept.GenerateValueArray(Result.FilesCorruptedKeptReasons);
	GetFoldersEmpty(Result.FoldersEmpty);
	const FString NumExternal = PjcFormat::Count(Result.FilesExternal.Num());
	const FString NumCorrupted = PjcFormat::Count(Result.FilesCorrupted.Num());
	const FString NumEmpty = PjcFormat::Count(Result.FoldersEmpty.Num());
	const FString FilesFound = FString::Printf(TEXT("%s external \u00B7 %s corrupted \u00B7 %s empty"), *NumExternal, *NumCorrupted, *NumEmpty);
	PjcScanFound(EPjcScanStep::Files, FilesFound);
	if (Result.CookCheck.IsFound()) {
		PjcScanStep(EPjcScanStep::Cook);
		const FString Packaged = PjcFormat::Count(Result.CookCheck.NumPackaged) + TEXT(" packaged \u00B7 in Review");
		const FString Checked = PjcFormat::Count(Result.CookCheck.NumChecked) + TEXT(" unused the cook left out");
		const TCHAR* CookAll = TEXT("cook includes almost all assets \u00B7 not compared");
		PjcScanFound(EPjcScanStep::Cook, Result.CookCheck.IsCookAll() ? FString {CookAll} : (Result.CookCheck.NumPackaged > 0 ? Packaged : Checked));
	}
	if (IsCanceled()) return false;

	Result.Time = FDateTime::UtcNow();
	Result.Seconds = FPlatformTime::Seconds() - StartTime;
	LastScan = MoveTemp(Result);
	SettingsScanned = MoveTemp(Settings);
	ProjectChanges = FPjcProjectChanges {};

	// what the last delete kept and something uses now is no failed delete anymore
	for (auto It = LastCleanupKept.CreateIterator(); It; ++It) {
		if (LastScan.IsInUse(It.Key())) It.RemoveCurrent();
	}

	ScanFinished.Broadcast();
	return true;
}

bool UPjcSubsystem::ApplyExclusionsInPlace() {
	FPjcScanResult& Result = LastScan;
	if (!Result.IsValid() || GetModuleAssetRegistry().Get().IsLoadingAssets()) return false;

	ReadSavedFiles();

	SettingsScanned = PjcCopySettings();
	// the rules changed: excluded classes and their subclasses are found again
	PjcExclusionClassPaths.Reset();
	PjcExclusionClassNames.Reset();

	TSet<FName> Scanned;
	// localized copies (L10N) by their source: the game loads them in its place
	TMap<FName, TArray<FName>> CopiesOf;
	for (const auto& Asset : Result.Assets) {
		Scanned.Add(Asset.PackageName);
		const FString PackageName = Asset.PackageName.ToString();
		if (FPackageName::IsLocalizedPackage(PackageName)) {
			CopiesOf.FindOrAdd(FName {*FPackageName::GetSourcePackagePath(PackageName)}).Add(Asset.PackageName);
		}
	}

	// every asset a rule matches now: listed in Excluded; the ones not used yet start the walk
	TArray<FName> Queue;
	TSet<FName> Reached;
	for (const auto& Asset : Result.Assets) {
		FPjcExclusion Exclusion;
		if (!GetExclusion(Asset, Exclusion)) continue;

		const EPjcAssetStatus Status = Result.GetStatus(Asset.PackageName);
		const bool bWasKept = Status == EPjcAssetStatus::Used || Status == EPjcAssetStatus::EditorOnly;
		if (!Result.Excluded.Contains(Asset.PackageName)) {
			Exclusion.bUsedAnyway = bWasKept;
			Result.Excluded.Add(Asset.PackageName, Exclusion);
		}
		if (bWasKept) continue;

		FPjcAssetUsage& Usage = Result.Usage.FindOrAdd(Asset.PackageName);
		Usage.bUsed = true;
		Usage.Reason = EPjcUsageReason::Excluded;
		Usage.Parent = NAME_None;
		Usage.Detail = Exclusion.Kind == EPjcExclusionKind::Asset ? TEXT("Excluded asset")
			: Exclusion.Kind == EPjcExclusionKind::Folder		  ? TEXT("In excluded folder ") + Exclusion.Value
																  : TEXT("Excluded class ") + Exclusion.Value;
		Queue.Add(Asset.PackageName);
		Reached.Add(Asset.PackageName);
	}
	if (Queue.Num() == 0) {
		ScanFinished.Broadcast();
		return true;
	}

	// what they reference and is not kept yet: used through them, as the scan follows references from a root
	IAssetRegistry& Registry = GetModuleAssetRegistry().Get();
	const auto Reach = [&](const FName Package, const EPjcUsageReason Reason, const FName Parent) {
		if (Reached.Contains(Package) || !Scanned.Contains(Package) || Result.IsInUse(Package)) return;

		FPjcAssetUsage& Usage = Result.Usage.FindOrAdd(Package);
		Usage.bUsed = true;
		Usage.Reason = Reason;
		Usage.Parent = Parent;
		Usage.Detail.Reset();
		Reached.Add(Package);
		Queue.Add(Package);
	};
	TArray<FName> Deps;
	for (int32 Head = 0; Head < Queue.Num(); ++Head) {
		const FName Package = Queue[Head];
		Deps.Reset();
		Registry.GetDependencies(Package, Deps);
		Deps.Sort(FNameLexicalLess {});
		for (const FName Dep : Deps) {
			Reach(Dep, EPjcUsageReason::Dependency, Package);
		}
		if (const TArray<FName>* Copies = CopiesOf.Find(Package)) {
			for (const FName Copy : *Copies) {
				Reach(Copy, EPjcUsageReason::Localized, Package);
			}
		}
	}

	// statuses from the new chains: a new used asset counts as Used (a scan can find some of them editor only)
	Result.Used.Reset();
	Result.Unused.Reset();
	for (const auto& Asset : Result.Assets) {
		EPjcAssetStatus& Status = Result.Status.FindOrAdd(Asset.PackageName);
		if (!Result.IsUsed(Asset.PackageName)) {
			Status = EPjcAssetStatus::Unused;
		}
		else if (FPjcScanResult::IsReviewReason(Result.GetChainReason(Asset.PackageName))) {
			Status = EPjcAssetStatus::Review;
		}
		else if (Status == EPjcAssetStatus::Unused || Status == EPjcAssetStatus::Review) {
			Status = EPjcAssetStatus::Used;
		}
		(Status == EPjcAssetStatus::Unused ? Result.Unused : Result.Used).Add(Asset);
	}
	for (const FName Package : Reached) {
		Result.MarkedUnused.Remove(Package);
		Result.MarkedUnusedRoots.Remove(Package);
	}
	UE_LOG(LogProjectCleaner, Display, TEXT("Exclusions applied without a scan: %d assets are used now"), Reached.Num());
	ScanFinished.Broadcast();
	return true;
}

const FPjcScanResult& UPjcSubsystem::GetScanResult() {
	return LastScan;
}

UPjcSubsystem::FPjcDelegateScanFinished& UPjcSubsystem::OnScanFinished() {
	return ScanFinished;
}

void UPjcSubsystem::GetAssetsUsage(TMap<FName, FPjcAssetUsage>& Usage, const bool bShowSlowTask) {
	if (GetModuleAssetRegistry().Get().IsLoadingAssets()) return;
	if (ScanCacheGet(ScanCache.AssetsUsage, Usage)) return;

	TArray<FAssetData> AssetsUsed;
	TArray<FAssetData> AssetsFolderLabelOnly;
	ComputeAssetsUsed(AssetsUsed, AssetsFolderLabelOnly, Usage, bShowSlowTask);

	ScanCacheSet(ScanCache.AssetsUsed, AssetsUsed);
	ScanCacheSet(ScanCache.AssetsFolderLabelOnly, AssetsFolderLabelOnly);
	ScanCacheSet(ScanCache.AssetsUsage, Usage);
}

FString UPjcSubsystem::GetAssetHolder(const FAssetData& InAsset) {
	UObject* Object = FindObject<UObject>(nullptr, *PjcShim::GetObjectPathString(InAsset));
	if (!Object) return FString {};

	TArray<UObject*> Objects {Object};
	TMap<FString, FString> Holders;
	RemoveAssetsHeldOutside(Objects, &Holders);

	const FString* Holder = Holders.Find(Object->GetPathName());
	return Holder ? FPjcKept {EPjcKeptCause::InMemory, *Holder}.GetLogText() : FString {};
}

int32 UPjcSubsystem::ForceDeleteAssets(const TArray<FName>& PackagesIn) {
	if (PackagesIn.Num() == 0 || !PrepareDelete()) return 0;

	// force delete cannot pass revision control or a read-only file either: those stay kept with their reason
	TMap<FName, FPjcKept> Blocked;
	GetRevisionControlBlocks(PackagesIn, Blocked);
	TArray<FName> Packages;
	for (const FName Package : PackagesIn) {
		// the last delete kept it for revision control, also when only a blocked asset uses it
		const FPjcKept* Before = LastCleanupKept.Find(Package);
		if (Before && (Before->IsVersionControl() || Before->IsReadOnly())) continue;

		if (const FPjcKept* Why = Blocked.Find(Package)) {
			const TCHAR* What = Why->IsReadOnly() ? TEXT("read-only") : TEXT("revision control");
			UE_LOG(LogProjectCleaner, Warning, TEXT("Force delete failed, %s: %s (%s)"), What, *Package.ToString(), *Why->GetLogText());
			LastCleanupKept.Add(Package, *Why);
			continue;
		}
		Packages.Add(Package);
	}
	if (Packages.Num() == 0) return 0;

	IAssetRegistry& Registry = GetModuleAssetRegistry().Get();
	TArray<UObject*> Objects;
	for (const FName Package : Packages) {
		TArray<FAssetData> Assets;
		Registry.GetAssetsByPackageName(Package, Assets, true);
		for (const FAssetData& Asset : Assets) {
			if (UObject* Object = Asset.GetAsset()) Objects.AddUnique(Object);
		}
	}
	// a part of the editor can refuse a delete (a lock of multi-user editing): the engine then deletes nothing, and
	// the cleanup below must not do it either
	if (!PjcEditorAllowsDelete(Objects)) {
		for (UObject* Object : Objects) {
			if (PjcEditorAllowsDelete({Object})) continue;

			const FName Package = Object->GetOutermost()->GetFName();
			LastCleanupKept.Add(Package, FPjcKept {EPjcKeptCause::Refused});
			Packages.Remove(Package);
			UE_LOG(LogProjectCleaner, Warning, TEXT("Force delete failed, refused by the editor: %s"), *Package.ToString());
		}
		Objects.RemoveAll([&Packages](const UObject* Object) {
			return !Packages.Contains(Object->GetOutermost()->GetFName());
		});
		// refused only together: nothing says which one
		if (!PjcEditorAllowsDelete(Objects)) return 0;
	}
	if (Objects.Num() > 0) {
		ObjectTools::ForceDeleteObjects(Objects, false);
	}
	// before UE 5.7 the engine keeps every string table alive, also after Force Delete: the engine cleanup deletes their
	// files without the reference check. The pointers above may be gone, so the packages are looked up again
	TArray<UPackage*> Left;
	for (const FName Package : Packages) {
		if (!FPackageName::DoesPackageExist(Package.ToString())) continue;

		if (UPackage* Found = FindPackage(nullptr, *Package.ToString())) Left.Add(Found);
	}
	if (Left.Num() > 0) {
		ObjectTools::CleanupAfterSuccessfulDelete(Left, false);
	}

	int32 NumGone = 0;
	for (const FName Package : Packages) {
		if (FPackageName::DoesPackageExist(Package.ToString())) {
			UE_LOG(LogProjectCleaner, Warning, TEXT("Force delete failed: %s"), *Package.ToString());
			continue;
		}
		LastCleanupKept.Remove(Package);
		++NumGone;
	}
	UE_LOG(LogProjectCleaner, Display, TEXT("Force deleted %d of %d assets"), NumGone, Packages.Num());
	return NumGone;
}

const TMap<FName, FPjcKept>& UPjcSubsystem::GetLastCleanupKept() {
	return LastCleanupKept;
}

FString UPjcSubsystem::GetUsageReasonText(const FPjcAssetUsage& Usage) {
	switch (Usage.Reason) {
		case EPjcUsageReason::Primary :			 return Usage.Detail.IsEmpty() ? TEXT("Primary asset") : TEXT("Primary asset ") + Usage.Detail;
		case EPjcUsageReason::PrimaryClass :	 return TEXT("Unregistered primary class");
		case EPjcUsageReason::EngineReferenced : return TEXT("Used by engine or plugins");
		case EPjcUsageReason::Indirect :		 return TEXT("Named in ") + Usage.Detail;
		case EPjcUsageReason::Excluded :		 return Usage.Detail.IsEmpty() ? TEXT("Excluded") : Usage.Detail;
		case EPjcUsageReason::Editor :			 return TEXT("Editor asset");
		case EPjcUsageReason::GameplayCue :		 return TEXT("GameplayCue notify ") + Usage.Detail;
		case EPjcUsageReason::Megascans :		 return TEXT("Megascans preset");
		case EPjcUsageReason::Localized :		 return TEXT("Localized copy of ") + FPackageName::GetShortName(Usage.Parent);
		case EPjcUsageReason::ConfigFolder :	 return TEXT("In folder ") + Usage.Detail;
		case EPjcUsageReason::FolderLabelAsset : return TEXT("Listed by folder label ") + FPackageName::GetShortName(Usage.Parent);
		case EPjcUsageReason::Dependency :
			// placed in a level by its actor file (World Partition, One File Per Actor)
			return (FolderIsExternal(Usage.Detail) ? TEXT("Placed in ") : TEXT("Referenced by ")) + FPackageName::GetShortName(Usage.Parent);
		case EPjcUsageReason::FolderLabel :	 return TEXT("In folder of label ") + FPackageName::GetShortName(Usage.Parent);
		case EPjcUsageReason::CookPackaged : return TEXT("Packaged by last cook (") + Usage.Detail + TEXT(")");
		case EPjcUsageReason::GameplayCueNotFired :
			{
				const TCHAR* Outside = Usage.bOutsideCuePaths ? TEXT(", outside the GameplayCue notify paths") : TEXT("");
				return TEXT("GameplayCue notify, never triggered (") + Usage.Detail + Outside + TEXT(")");
			}
		case EPjcUsageReason::Cinematic :	 return Usage.Detail;
		case EPjcUsageReason::Splash :		 return TEXT("Splash content");
		case EPjcUsageReason::EditorSource : return TEXT("Named in editor code, ") + Usage.Detail;
		case EPjcUsageReason::EngineContentOnly :
			return TEXT("Referenced only by engine content (") + FPackageName::GetShortName(Usage.Detail) + TEXT(")");
		case EPjcUsageReason::FolderInCode : return TEXT("Folder named in ") + Usage.Detail;
		case EPjcUsageReason::None :
		default :							 return TEXT("Nothing uses it");
	}
}

// The cook took nearly every asset of the project, and nearly every asset nothing uses: the cooker was told to take
// everything, or not told what to take. Such a cook says nothing about what the game needs. Few unused assets cannot show it
static bool IsCookOfEverything(const FPjcCookInfo& Cook, const TArray<FAssetData>& Assets, const TMap<FName, FPjcAssetUsage>& Usage) {
	if (!Cook.IsValid()) return false;

	int32 NumCooked = 0;
	int32 NumUnused = 0;
	int32 NumUnusedCooked = 0;
	for (const auto& Asset : Assets) {
		const bool bCooked = Cook.Cooked.Contains(Asset.PackageName);
		NumCooked += bCooked ? 1 : 0;
		if (Usage.Contains(Asset.PackageName) || Cook.IsSavedSince(Asset.PackageName)) continue;

		++NumUnused;
		NumUnusedCooked += bCooked ? 1 : 0;
	}
	return NumUnused >= 10 && NumUnusedCooked * 10 >= NumUnused * 9 && NumCooked * 10 >= Assets.Num() * 9;
}

void UPjcSubsystem::ComputeAssetsUsed(
	TArray<FAssetData>& OutUsed,
	TArray<FAssetData>& OutFolderLabelOnly,
	TMap<FName, FPjcAssetUsage>& OutUsage,
	const bool bShowSlowTask
) {
	// source and config files are read once for the assets they name and the folders code names
	FPjcScanCacheScope ScanCacheScope;
	const UPjcScanSettings* ScanSettings = GetDefault<UPjcScanSettings>();

	TSet<FName> ClassNamesPrimary;
	TSet<FName> ClassNamesEditor;
	TArray<FAssetData> AssetsAll;
	TArray<FAssetData> AssetsIndirect;
	TArray<FAssetData> AssetsExcluded;
	TArray<FAssetData> AssetsMegascans;
	TArray<FAssetData> AssetsEngineReferenced;
	TArray<FPjcAssetIndirectInfo> AssetsIndirectInfos;

	GetAssetsScanned(AssetsAll);
	// the registry gives assets and references in another order each editor session: walked in name order, every
	// package gets the same parent and chain start in every scan
	AssetsAll.Sort([](const FAssetData& A, const FAssetData& B) {
		return A.PackageName.LexicalLess(B.PackageName);
	});
	GetAssetsEngineReferenced(AssetsEngineReferenced, bShowSlowTask);
	const TSet<FAssetData> AssetsEngineReferencedSet {AssetsEngineReferenced};
	PjcScanStep(EPjcScanStep::SourceConfig);
	GetAssetsIndirect(AssetsIndirect, AssetsIndirectInfos, bShowSlowTask);
	TSet<FName> PackagesNamed;
	for (const auto& Info : AssetsIndirectInfos) {
		PackagesNamed.Add(Info.Asset.PackageName);
	}
	for (const auto& Asset : AssetsIndirect) {
		PackagesNamed.Add(Asset.PackageName);
	}
	PjcScanFound(EPjcScanStep::SourceConfig, PjcFormat::Plural(PackagesNamed.Num(), TEXT("asset")) + TEXT(" named"));
	PjcScanStep(EPjcScanStep::Rules);
	GetAssetsExcluded(AssetsExcluded, bShowSlowTask);
	GetClassNamesPrimary(ClassNamesPrimary);
	GetClassNamesEditor(ClassNamesEditor);
	TSet<FName> PackagesPrimary;
	GetPackagesPrimary(PackagesPrimary);

	// the Megascans plugin (Bridge) loads its presets by path when it imports, also on a machine where it is not loaded
	// now: the folder is kept with or without the plugin's module
	GetModuleAssetRegistry().Get().GetAssetsByPath(PjcConstants::PathMSPresets, AssetsMegascans, true);

	// GameplayCue notifies (package -> tag, folder)
	TMap<FName, FName> CueNotifies;
	TMap<FName, FString> CueNotifyPaths;

	// every used package remembers why: its own reason, or the used package that references it (closest to a root)
	TMap<FName, FPjcAssetUsage> Usage;
	TArray<FName> Queue;
	const auto AddUsed = [&](const FName& PackageName, const EPjcUsageReason Reason, const FName& Parent, const FString& Detail) -> FPjcAssetUsage* {
		if (Usage.Contains(PackageName)) return nullptr;

		FPjcAssetUsage& AssetUsage = Usage.Add(PackageName);
		AssetUsage.bUsed = true;
		AssetUsage.Reason = Reason;
		AssetUsage.Parent = Parent;
		AssetUsage.Detail = Detail;
		Queue.Add(PackageName);

		return &AssetUsage;
	};

	// actor files (World Partition, One File Per Actor) and what they reference. The UE4 registry does not have them
	TSet<FName> ActorFileDependencies;
	TMap<FName, TArray<FName>> ActorFilesOf;
#if ENGINE_MAJOR_VERSION < 5
	GetExternalActorsDependencies(ActorFileDependencies, &ActorFilesOf);
#endif

	// engine content names some project paths without the project using it: sample content of the engine points to the
	// mannequin rig of the template projects. Such an asset is used only when the project uses that engine content.
	// Assets every outside referencer of which is engine content wait here (asset -> its engine referencers) until the
	// used assets of the project are known
	TMap<FName, TArray<FName>> EngineOnly;
	TArray<FName> EngineReferencers;
	const auto FindEngineOnlyReferencers = [&ActorFileDependencies](const FName PackageName, TArray<FName>& OutEngine) {
		OutEngine.Reset();
		if (ActorFileDependencies.Contains(PackageName)) return false;

		TArray<FName> Referencers;
		GetModuleAssetRegistry().Get().GetReferencers(PackageName, Referencers);
		Referencers.Sort(FNameLexicalLess {});
		for (const auto& Referencer : Referencers) {
			const FString Path = Referencer.ToString();
			const bool bActorFile = FolderIsExternal(Path);
			if (!bActorFile && PathIsInsideProject(Path)) continue;

			// actor files, plugins left out of the scan, Developers folders: used, as before
			if (bActorFile || !PathIsEngineContent(Path)) {
				OutEngine.Reset();
				return false;
			}
			OutEngine.Add(Referencer);
		}
		return OutEngine.Num() > 0;
	};

	FScopedSlowTask SlowTask {
	  static_cast<float>(AssetsAll.Num()),
	  FText::FromString(TEXT("Searching used assets\u2026")),
	  bShowSlowTask && GIsEditor && !IsRunningCommandlet()
	};
	SlowTask.MakeDialog(false, false);

	// first reason found is the one reported, most telling first
	for (const auto& Asset : AssetsAll) {
		if (PjcScanCanceled()) break;

		PjcScanCurrent(Asset.PackageName.ToString());
		SlowTask.EnterProgressFrame(1.0f, FText::FromString(Asset.GetFullName()));

		const FName AssetClassName = PjcShim::GetAssetClassName(Asset);
		const FName AssetExactClassName = GetAssetExactClassName(Asset);

		EngineReferencers.Reset();
		if (PackagesPrimary.Contains(Asset.PackageName)) {
			AddUsed(Asset.PackageName, EPjcUsageReason::Primary, NAME_None, GetPrimaryDetail(Asset));
		}
		else if (AssetsEngineReferencedSet.Contains(Asset) && !FindEngineOnlyReferencers(Asset.PackageName, EngineReferencers)) {
			AddUsed(Asset.PackageName, EPjcUsageReason::EngineReferenced, NAME_None, GetEngineReferencedDetail(Asset));
		}
		else if (ClassNamesEditor.Contains(AssetClassName) || ClassNamesEditor.Contains(AssetExactClassName)) {
			AddUsed(Asset.PackageName, EPjcUsageReason::Editor, NAME_None, FString {});
		}
		else if (AssetIsLoadedByTag(Asset)) {
			// fired by tag: decided after what references them
			FString GameplayCueName;
			Asset.GetTagValue(FName {TEXT("GameplayCueName")}, GameplayCueName);
			CueNotifies.Add(Asset.PackageName, FName {*GameplayCueName});
			CueNotifyPaths.Add(Asset.PackageName, Asset.PackagePath.ToString());
		}
		if (EngineReferencers.Num() > 0) {
			EngineOnly.Add(Asset.PackageName, EngineReferencers);
		}
	}

	const FString ProjectDir = PathNormalize(FPaths::ConvertRelativePathToFull(FPaths::ProjectDir())) + TEXT("/");
	const auto FileAndLine = [&ProjectDir](const FPjcAssetIndirectInfo& Info) {
		FString File = PathNormalize(Info.FilePath);
		FPaths::MakePathRelativeTo(File, *ProjectDir);
		return FString::Printf(TEXT("%s, line %d"), *File, Info.FileNum);
	};
	// named in game files: used. Named only in files the editor reads: an editor root, added with the other editor roots
	TSet<FName> NamedInEditorOnly;
	for (const auto& Info : AssetsIndirectInfos) {
		if (Info.bEditorOnly) {
			NamedInEditorOnly.Add(Info.Asset.PackageName);
			continue;
		}
		AddUsed(Info.Asset.PackageName, EPjcUsageReason::Indirect, NAME_None, FileAndLine(Info));
	}
	for (const auto& Asset : AssetsIndirect) {
		if (NamedInEditorOnly.Contains(Asset.PackageName)) continue;
		AddUsed(Asset.PackageName, EPjcUsageReason::Indirect, NAME_None, FString {});
	}

	if (AssetsExcluded.Num() > 0) {
		TSet<FName> ClassNamesUserExcluded;
		TSet<FName> ClassNamesUsedClasses;
		TSet<FName> ClassNamesCinematic;
		GetClassNamesExcludedBy(ClassNamesUserExcluded, ClassNamesUsedClasses, ClassNamesCinematic);

		for (const auto& Asset : AssetsExcluded) {
			if (Usage.Contains(Asset.PackageName)) continue;

			const FString ExcludedDetail = GetExcludedDetail(Asset, ClassNamesUserExcluded, ClassNamesUsedClasses, ClassNamesCinematic);
			const bool bCinematic = ExcludedDetail.StartsWith(PjcCinematicDetail);
			AddUsed(Asset.PackageName, bCinematic ? EPjcUsageReason::Cinematic : EPjcUsageReason::Excluded, NAME_None, ExcludedDetail);
		}
	}

	for (const auto& Asset : AssetsMegascans) {
		AddUsed(Asset.PackageName, EPjcUsageReason::Megascans, NAME_None, FString {});
	}

	// the Splash folder holds the editor and game splash images (Content/Splash/EdSplash.png, Splash.png). The engine
	// shows the image files; the editor imports texture copies of them, and imports them again after a delete
	const FString SplashFolder = TEXT("/Game/Splash");
	for (const auto& Asset : AssetsAll) {
		const FString AssetPath = Asset.PackagePath.ToString();
		if (AssetPath == SplashFolder || AssetPath.StartsWith(SplashFolder + TEXT("/"))) {
			AddUsed(Asset.PackageName, EPjcUsageReason::Splash, NAME_None, FString {});
		}
	}
	for (const auto& Info : AssetsIndirectInfos) {
		if (Info.bEditorOnly) AddUsed(Info.Asset.PackageName, EPjcUsageReason::EditorSource, NAME_None, FileAndLine(Info));
	}

	// assets in the collection a used Primary Asset Label names are labeled like its explicit assets
	for (const auto& Asset : AssetsAll) {
		const UClass* AssetClass = Asset.GetClass();
		if (!AssetClass || !AssetClass->IsChildOf(UPrimaryAssetLabel::StaticClass()) || !Usage.Contains(Asset.PackageName)) continue;

		const UPrimaryAssetLabel* Label = Cast<UPrimaryAssetLabel>(Asset.GetAsset());
		if (!Label || Label->AssetCollection.CollectionName.IsNone()) continue;

		TArray<FName> CollectionPackages;
		PjcShim::GetPackagesInCollection(Label->AssetCollection.CollectionName, CollectionPackages);
		for (const auto& CollectionPackage : CollectionPackages) {
			const FString InCollection = TEXT("in collection ") + Label->AssetCollection.CollectionName.ToString();
			AddUsed(CollectionPackage, EPjcUsageReason::Dependency, Asset.PackageName, InCollection);
		}
	}

	// folders the cook always takes whole: every asset inside is used
	TMap<FString, FString> ConfigFolders;
	GetConfigFolders(ConfigFolders);
	if (ConfigFolders.Num() > 0) {
		for (const auto& Asset : AssetsAll) {
			const FString AssetPath = Asset.PackagePath.ToString();
			for (const auto& Folder : ConfigFolders) {
				if (AssetPath == Folder.Key || AssetPath.StartsWith(Folder.Key + TEXT("/"))) {
					AddUsed(Asset.PackageName, EPjcUsageReason::ConfigFolder, NAME_None, Folder.Value + TEXT(" ") + Folder.Key);
					break;
				}
			}
		}
	}

	// folder labels reference every asset in their folder. That is a cook rule, not usage: their references are never
	// followed. A label whose cook rule packages its folder keeps every asset in it used, added last so what only labels
	// keep is told apart. Other folder labels only sort assets into chunks, their folder assets follow their references
	TSet<FName> FolderLabels;
	TSet<FName> FolderLabelsPackaged;
	TMap<FName, FName> LabelAssets;
	GetFolderLabels(AssetsAll, Usage, FolderLabels, FolderLabelsPackaged, LabelAssets);
	LabelAssets.KeySort(FNameLexicalLess {});
	for (const auto& LabelAsset : LabelAssets) {
		AddUsed(LabelAsset.Key, EPjcUsageReason::FolderLabelAsset, LabelAsset.Value, FString {});
	}

	TSet<FName> PackagesScanned;
	PackagesScanned.Reserve(AssetsAll.Num());
	for (const auto& Asset : AssetsAll) {
		PackagesScanned.Add(Asset.PackageName);
	}

	// breadth first, so parent chains are short
	int32 QueueHead = 0;
	TArray<FName> Deps;
	const auto FollowDependencies = [&](const bool bFolderLabelOnly) {
		while (QueueHead < Queue.Num()) {
			if (PjcScanCanceled()) {
				QueueHead = Queue.Num();
				return;
			}
			const FName PackageName = Queue[QueueHead++];
			if (FolderLabels.Contains(PackageName)) continue;

			PjcScanCurrent(PackageName.ToString());

			// packages that are not scanned assets (e.g. actors saved in their own files) pass their parent on
			FName Parent = PackageName;
			FString Detail;
			if (!PackagesScanned.Contains(PackageName)) {
				const FPjcAssetUsage* ParentUsage = Usage.Find(PackageName);
				if (ParentUsage && !ParentUsage->Parent.IsNone()) {
					Parent = ParentUsage->Parent;
					Detail = TEXT("through ") + PackageName.ToString();
				}
			}

			Deps.Reset();
			GetModuleAssetRegistry().Get().GetDependencies(PackageName, Deps);
			Deps.Sort(FNameLexicalLess {});

			for (const auto& Dep : Deps) {
				if (!PathIsInsideProject(Dep.ToString())) continue;

				FPjcAssetUsage* DepUsage = AddUsed(Dep, EPjcUsageReason::Dependency, Parent, Detail);
				if (DepUsage && bFolderLabelOnly) {
					DepUsage->bFolderLabelOnly = true;
				}
			}
		}
	};

	// localized copies (Content/L10N/<culture>/...) are loaded in place of their source for that culture: they are
	// used as their source is, also when only a folder label keeps it
	const auto AddLocalized = [&]() {
		for (const auto& Asset : AssetsAll) {
			const FString PackageName = Asset.PackageName.ToString();
			if (Usage.Contains(Asset.PackageName) || !FPackageName::IsLocalizedPackage(PackageName)) continue;

			const FName Source {*FPackageName::GetSourcePackagePath(PackageName)};
			const FPjcAssetUsage* SourceUsage = Usage.Find(Source);
			if (!SourceUsage) continue;

			const bool bSourceUsed = SourceUsage->bUsed;
			const bool bSourceFolderLabelOnly = SourceUsage->bFolderLabelOnly;
			FPjcAssetUsage* CopyUsage = AddUsed(Asset.PackageName, EPjcUsageReason::Localized, Source, FString {});
			if (CopyUsage) {
				CopyUsage->bUsed = bSourceUsed;
				CopyUsage->bFolderLabelOnly = bSourceFolderLabelOnly;
			}
		}
	};

	// roots by their own reason, then what they reach
	TMap<EPjcUsageReason, int32> NumRoots;
	for (const auto& Pair : Usage) {
		NumRoots.FindOrAdd(Pair.Value.Reason)++;
	}
	const FString NumPrimary = PjcFormat::Count(NumRoots.FindRef(EPjcUsageReason::Primary));
	const FString NumEditor = PjcFormat::Count(
		NumRoots.FindRef(EPjcUsageReason::Editor) + NumRoots.FindRef(EPjcUsageReason::Splash) + NumRoots.FindRef(EPjcUsageReason::EditorSource)
		+ NumRoots.FindRef(EPjcUsageReason::Megascans)
	);
	const FString NumExcluded = PjcFormat::Count(NumRoots.FindRef(EPjcUsageReason::Excluded) + NumRoots.FindRef(EPjcUsageReason::Cinematic));
	PjcScanFound(EPjcScanStep::Rules, FString::Printf(TEXT("%s primary \u00B7 %s editor \u00B7 %s excluded"), *NumPrimary, *NumEditor, *NumExcluded));
	PjcScanStep(EPjcScanStep::References);
	FollowDependencies(false);

	// assets of a primary class the Asset Manager did not register (outside the type's folders, or in a game feature
	// plugin that is not registered yet) are uncertain, so used. After the references above, which tell more, and
	// before folder labels, so labels keep only what nothing else does
	for (const auto& Asset : AssetsAll) {
		if (!ScanSettings->bUnregisteredPrimaryUsed) break;
		if (Usage.Contains(Asset.PackageName)) continue;

		const FName AssetClassName = PjcShim::GetAssetClassName(Asset);
		const FName AssetExactClassName = GetAssetExactClassName(Asset);
		if (ClassNamesPrimary.Contains(AssetClassName) || ClassNamesPrimary.Contains(AssetExactClassName)) {
			AddUsed(Asset.PackageName, EPjcUsageReason::PrimaryClass, NAME_None, AssetExactClassName.ToString());
		}
	}
	FollowDependencies(false);
	AddLocalized();
	FollowDependencies(false);

	// GameplayCue notifies are loaded by their tag from the cue notify paths, nothing references them. A tag fires the
	// notify of that tag, or of its nearest parent tag that has one. Tags in assets are searchable names in the registry
	TMap<FName, TArray<FName>> NotifiesByTag;
	for (const auto& Notify : CueNotifies) {
		NotifiesByTag.FindOrAdd(Notify.Value).Add(Notify.Key);
	}
	const auto FindNotifyTag = [&NotifiesByTag](FString Tag) {
		while (!Tag.IsEmpty()) {
			const FName TagName {*Tag};
			if (NotifiesByTag.Contains(TagName)) return TagName;

			int32 Dot = INDEX_NONE;
			if (!Tag.FindLastChar(TEXT('.'), Dot)) break;
			Tag.LeftInline(Dot);
		}
		return FName {};
	};

	// notify tag -> (referencing package, tag it references); a notify references its own tag
	TMap<FName, TArray<TPair<FName, FName>>> CueReferencers;
	TMap<FName, FName> CueNamed;
	if (CueNotifies.Num() > 0) {
		TSet<FName> Tags;
		NotifiesByTag.GetKeys(Tags);
		FGameplayTagContainer AllTags;
		UGameplayTagsManager::Get().RequestAllGameplayTags(AllTags, false);
		for (const auto& Tag : AllTags) {
			Tags.Add(Tag.GetTagName());
		}
		TArray<FName> TagsSorted = Tags.Array();
		TagsSorted.Sort(FNameLexicalLess {});

		TArray<FAssetIdentifier> TagReferencers;
		for (const auto& Tag : TagsSorted) {
			const FName NotifyTag = FindNotifyTag(Tag.ToString());
			if (NotifyTag.IsNone()) continue;

			TagReferencers.Reset();
			const FAssetIdentifier TagId {FGameplayTag::StaticStruct(), Tag};
			GetModuleAssetRegistry().Get().GetReferencers(TagId, TagReferencers, UE::AssetRegistry::EDependencyCategory::SearchableName);
			for (const auto& Referencer : TagReferencers) {
				const FName* ReferencerTag = CueNotifies.Find(Referencer.PackageName);
				if (ReferencerTag && *ReferencerTag == NotifyTag) continue;

				CueReferencers.FindOrAdd(NotifyTag).Emplace(Referencer.PackageName, Tag);
			}
		}

		TSet<FName> NamedTags;
		GetSourceAndConfigTagNames(NamedTags);
		TArray<FName> NamedSorted = NamedTags.Array();
		NamedSorted.Sort(FNameLexicalLess {});
		for (const auto& Named : NamedSorted) {
			const FName NotifyTag = FindNotifyTag(Named.ToString());
			if (!NotifyTag.IsNone() && !CueNamed.Contains(NotifyTag)) {
				CueNamed.Add(NotifyTag, Named);
			}
		}
		for (auto& Pair : CueReferencers) {
			Pair.Value.Sort([](const TPair<FName, FName>& A, const TPair<FName, FName>& B) {
				return A.Key.LexicalLess(B.Key);
			});
		}
	}

	TArray<FString> CuePaths;
	if (CueNotifies.Num() > 0) {
		GetGameplayCueNotifyPaths(CuePaths);
	}
	const auto IsInCuePaths = [&CuePaths, &CueNotifyPaths](const FName Notify) {
		const FString& NotifyPath = CueNotifyPaths.FindRef(Notify);
		return CuePaths.ContainsByPredicate([&NotifyPath](const FString& CuePath) {
			return NotifyPath == CuePath || NotifyPath.StartsWith(CuePath + TEXT("/"));
		});
	};

	// until nothing more fires: fired notifies may fire others
	const auto FireCues = [&](const bool bFolderLabelOnly) {
		bool bFired = CueNotifies.Num() > 0;
		while (bFired) {
			bFired = false;
			for (const auto& Notify : CueNotifies) {
				if (Usage.Contains(Notify.Key) || !IsInCuePaths(Notify.Key)) continue;

				FString Fired;
				if (const FName* Named = CueNamed.Find(Notify.Value)) {
					Fired = Named->ToString() + TEXT(", named in source or config");
				}
				for (const auto& Referencer : CueReferencers.FindRef(Notify.Value)) {
					const FPjcAssetUsage* ReferencerUsage = Usage.Find(Referencer.Key);
					if (!Fired.IsEmpty() || !ReferencerUsage || !ReferencerUsage->bUsed) continue;

					Fired = Referencer.Value.ToString() + TEXT(", fired by ") + FPackageName::GetShortName(Referencer.Key);
				}
				if (Fired.IsEmpty()) continue;

				FPjcAssetUsage* CueUsage = AddUsed(Notify.Key, EPjcUsageReason::GameplayCue, NAME_None, Fired);
				if (CueUsage) {
					CueUsage->bFolderLabelOnly = bFolderLabelOnly;
				}
				bFired = true;
			}
			if (bFired) {
				FollowDependencies(bFolderLabelOnly);
				AddLocalized();
				FollowDependencies(bFolderLabelOnly);
			}
		}
	};
	FireCues(false);

	// engine content the project uses: a used project asset references it, directly or through other engine content.
	// Anything else that references it and is not engine content counts as a user too (not scanned, so not known)
	TSet<FName> EngineContentUsed;
	const auto IsEngineContentUsed = [&](const FName EnginePackage) {
		if (EngineContentUsed.Contains(EnginePackage)) return true;

		constexpr int32 MaxVisited = 4096;
		TSet<FName> Visited {EnginePackage};
		TArray<FName> Stack {EnginePackage};
		TArray<FName> Referencers;
		bool bUsed = false;
		while (Stack.Num() > 0 && !bUsed) {
			const FName Current = Stack.Last();
			Stack.RemoveAt(Stack.Num() - 1);
			Referencers.Reset();
			GetModuleAssetRegistry().Get().GetReferencers(Current, Referencers);
			for (const auto& Referencer : Referencers) {
				const FString Path = Referencer.ToString();
				if (FolderIsExternal(Path)) {
					// an actor placed in a level: used as its map is
					const FPjcAssetUsage* MapUsage = Usage.Find(GetExternalOwner(Referencer));
					bUsed = MapUsage && MapUsage->bUsed;
				}
				else if (PathIsInsideProject(Path)) {
					const FPjcAssetUsage* ReferencerUsage = Usage.Find(Referencer);
					bUsed = ReferencerUsage && ReferencerUsage->bUsed;
				}
				else if (!PathIsEngineContent(Path) || Visited.Num() >= MaxVisited) {
					// not sure means used
					bUsed = true;
				}
				else if (!Visited.Contains(Referencer)) {
					Visited.Add(Referencer);
					Stack.Add(Referencer);
				}
				if (bUsed) break;
			}
		}
		if (bUsed) {
			EngineContentUsed.Add(EnginePackage);
		}
		return bUsed;
	};
	EngineOnly.KeySort(FNameLexicalLess {});
	const auto AddEngineReferenced = [&](const bool bFolderLabelOnly) {
		bool bAdded = false;
		for (const auto& Pair : EngineOnly) {
			if (Usage.Contains(Pair.Key)) continue;

			for (const auto& EnginePackage : Pair.Value) {
				if (!IsEngineContentUsed(EnginePackage)) continue;

				FPjcAssetUsage* EngineUsage = AddUsed(Pair.Key, EPjcUsageReason::EngineReferenced, NAME_None, EnginePackage.ToString());
				if (EngineUsage) {
					EngineUsage->bFolderLabelOnly = bFolderLabelOnly;
				}
				bAdded = true;
				break;
			}
		}
		if (bAdded) {
			FollowDependencies(bFolderLabelOnly);
			AddLocalized();
			FollowDependencies(bFolderLabelOnly);
		}
		return bAdded;
	};
	// until nothing more is added: what they use may use more engine content, and fire cues
	while (AddEngineReferenced(false)) {
		FireCues(false);
	}

	// the cook takes the whole folder as it is now (the label finds it again when it loads), not the list it saved
	TArray<FName> FolderLabelsPackagedSorted = FolderLabelsPackaged.Array();
	FolderLabelsPackagedSorted.Sort(FNameLexicalLess {});
	for (const auto& FolderLabel : FolderLabelsPackagedSorted) {
		const FString LabelPath = FPackageName::GetLongPackagePath(FolderLabel.ToString());
		for (const auto& Asset : AssetsAll) {
			const FString AssetPath = Asset.PackagePath.ToString();
			if (AssetPath != LabelPath && !AssetPath.StartsWith(LabelPath + TEXT("/"))) continue;

			FPjcAssetUsage* LabelUsage = AddUsed(Asset.PackageName, EPjcUsageReason::FolderLabel, FolderLabel, FString {});
			if (LabelUsage) {
				LabelUsage->bFolderLabelOnly = true;
			}
		}
	}
	if (FolderLabelsPackaged.Num() > 0) {
		FollowDependencies(true);
		AddLocalized();
		FollowDependencies(true);
		FireCues(true);
		while (AddEngineReferenced(true)) {
			FireCues(true);
		}
	}

	// assets to review the user marked unused: no review reason keeps them, only a used referencer does (as above)
	const TSet<FName> PackagesMarked = PjcGetPackagesMarkedUnused();

	// notifies nothing fires, or outside the cue notify paths: tags can be built at runtime, so kept for review
	for (const auto& Notify : CueNotifies) {
		if (Usage.Contains(Notify.Key) || PackagesMarked.Contains(Notify.Key)) continue;

		FPjcAssetUsage* CueUsage = AddUsed(Notify.Key, EPjcUsageReason::GameplayCueNotFired, NAME_None, Notify.Value.ToString());
		if (CueUsage) CueUsage->bOutsideCuePaths = !IsInCuePaths(Notify.Key);
	}
	FollowDependencies(false);
	AddLocalized();
	FollowDependencies(false);

	// only engine content references them, and the project does not use that engine content. Engine code can still
	// load its content by path, which the scan cannot see, so they are kept for review with what they use
	for (const auto& Pair : EngineOnly) {
		if (Usage.Contains(Pair.Key) || PackagesMarked.Contains(Pair.Key)) continue;

		AddUsed(Pair.Key, EPjcUsageReason::EngineContentOnly, NAME_None, Pair.Value[0].ToString());
	}
	FollowDependencies(false);
	AddLocalized();
	FollowDependencies(false);

	// unused assets the last cook of a platform packaged: the game may load them in a way the scan cannot follow, so
	// they are kept for review with what they use. Assets saved since that cook are not checked
	TArray<const FPjcCookInfo*> Cooks = FPjcCookInfo::GetAll();
	TArray<FString> PlatformsCookAll;
	Cooks.RemoveAll([&AssetsAll, &Usage, &PlatformsCookAll](const FPjcCookInfo* Cook) {
		const bool bCookAll = IsCookOfEverything(*Cook, AssetsAll, Usage);
		if (bCookAll) {
			PlatformsCookAll.Add(Cook->Platform);
		}
		return bCookAll;
	});
	ScanCacheSet(ScanCache.PlatformsCookAll, PlatformsCookAll);
	for (const auto& Asset : AssetsAll) {
		if (Usage.Contains(Asset.PackageName) || Cooks.Num() == 0 || PackagesMarked.Contains(Asset.PackageName)) continue;

		for (const auto& Cook : Cooks) {
			if (!Cook->IsValid() || !Cook->Cooked.Contains(Asset.PackageName) || Cook->IsSavedSince(Asset.PackageName)) continue;

			AddUsed(Asset.PackageName, EPjcUsageReason::CookPackaged, NAME_None, Cook->Platform);
			break;
		}
	}
	FollowDependencies(false);
	AddLocalized();
	FollowDependencies(false);

	// in a folder code names as a whole string: code can add the asset name at runtime, which the scan cannot follow. Kept
	// for review with what they use
	TArray<FPjcAssetIndirectInfo> AssetsInNamedFolders;
	GetAssetsInNamedFolders(AssetsInNamedFolders, bShowSlowTask);
	for (const auto& Info : AssetsInNamedFolders) {
		if (Usage.Contains(Info.Asset.PackageName) || PackagesMarked.Contains(Info.Asset.PackageName)) continue;

		AddUsed(Info.Asset.PackageName, EPjcUsageReason::FolderInCode, NAME_None, FileAndLine(Info));
	}
	FollowDependencies(false);
	AddLocalized();
	FollowDependencies(false);

	// assets placed in a level that saves each actor in its own file (World Partition, One File Per Actor) are used
	// because their map is: they show as its dependencies. Only the reason changes, never whether an
	// asset is used: they stay used as above. The map does not reference its actor files (the files point to the map),
	// so following references from the map would never reach them. Kept as outside references when any other outside
	// package references them, or a map of their actor files is not scanned or not used (actor files of a deleted map)
	{
		IAssetRegistry& Registry = GetModuleAssetRegistry().Get();
		for (auto& Pair : Usage) {
			FPjcAssetUsage& AssetUsage = Pair.Value;
			if (!AssetUsage.bUsed || AssetUsage.Reason != EPjcUsageReason::EngineReferenced || !AssetUsage.Parent.IsNone()) continue;

			TArray<FName> ActorFiles;
			bool bOtherOutside = false;
			TArray<FName> Referencers;
			Registry.GetReferencers(Pair.Key, Referencers);
			for (const auto& Referencer : Referencers) {
				if (FolderIsExternal(Referencer.ToString())) {
					ActorFiles.AddUnique(Referencer);
				}
				else if (!PathIsInsideProject(Referencer.ToString())) {
					bOtherOutside = true;
				}
			}
			if (const TArray<FName>* Read = ActorFilesOf.Find(Pair.Key)) {
				for (const auto& ActorFile : *Read) {
					ActorFiles.AddUnique(ActorFile);
				}
			}
			if (bOtherOutside || ActorFiles.Num() == 0) continue;

			// every actor file belongs to a scanned, used map whose chain does not go through this asset
			FName Map;
			bool bAllMapsUsed = true;
			for (const auto& ActorFile : ActorFiles) {
				const FName Owner = GetExternalOwner(ActorFile);
				const FPjcAssetUsage* MapUsage = Owner.IsNone() ? nullptr : Usage.Find(Owner);
				if (!MapUsage || !MapUsage->bUsed || Owner == Pair.Key) {
					bAllMapsUsed = false;
					break;
				}
				const FPjcAssetUsage* Step = MapUsage;
				for (int32 NumSteps = 0; Step && !Step->Parent.IsNone() && NumSteps < 1024; ++NumSteps) {
					if (Step->Parent == Pair.Key) {
						bAllMapsUsed = false;
						break;
					}
					Step = Usage.Find(Step->Parent);
				}
				if (!bAllMapsUsed) break;
				Map = Map.IsNone() || Owner.LexicalLess(Map) ? Owner : Map;
			}
			if (!bAllMapsUsed || Map.IsNone()) continue;

			AssetUsage.Reason = EPjcUsageReason::Dependency;
			AssetUsage.Parent = Map;
			AssetUsage.Detail = ActorFiles[0].ToString();
		}
	}

	// dependencies come per package, map them back to scanned assets so used + unused = all. Redirectors keep their
	// usage (chains go through them), but are neither used nor unused assets
	TSet<FName> PackagesRedirector;
	GetPackagesRedirector(PackagesRedirector);
	OutUsed.Reset(AssetsAll.Num());
	OutFolderLabelOnly.Reset();
	OutUsage.Reset();
	OutUsage.Reserve(AssetsAll.Num());
	for (const auto& Asset : AssetsAll) {
		const FPjcAssetUsage* AssetUsage = Usage.Find(Asset.PackageName);
		OutUsage.Add(Asset.PackageName, AssetUsage ? *AssetUsage : FPjcAssetUsage {});
		if (!AssetUsage || PackagesRedirector.Contains(Asset.PackageName)) continue;

		if (AssetUsage->bUsed) {
			OutUsed.Emplace(Asset);
		}
		if (AssetUsage->bFolderLabelOnly) {
			OutFolderLabelOnly.Emplace(Asset);
		}
	}
	OutUsed.Shrink();

	// tell what each folder label decides, e.g. Lyra DefaultGame_Label covers all of /Game but packages nothing
	for (const auto& FolderLabel : FolderLabels) {
		const FString LabelPath = FPackageName::GetLongPackagePath(FolderLabel.ToString());
		int32 NumOnlyByLabel = 0;
		int32 NumUnused = 0;
		for (const auto& Asset : AssetsAll) {
			const FString AssetPath = Asset.PackagePath.ToString();
			if (AssetPath != LabelPath && !AssetPath.StartsWith(LabelPath + TEXT("/"))) continue;

			const FPjcAssetUsage* AssetUsage = Usage.Find(Asset.PackageName);
			NumOnlyByLabel += AssetUsage && AssetUsage->Reason == EPjcUsageReason::FolderLabel && AssetUsage->Parent == FolderLabel ? 1 : 0;
			NumUnused += AssetUsage ? 0 : 1;
		}

		const bool bPackaged = FolderLabelsPackaged.Contains(FolderLabel);
		if (!bPackaged && NumUnused == 0) continue;

		const FString Packaged = FString::Printf(TEXT("packages its folder, %d asset(s) used only by it"), NumOnlyByLabel);
		const FString NotPackaged = FString::Printf(TEXT("does not package its folder, %d asset(s) in it are unused"), NumUnused);
		const FString& LabelDetail = bPackaged ? Packaged : NotPackaged;
		UE_LOG(LogProjectCleaner, Display, TEXT("Folder label %s: its cook rule %s"), *FolderLabel.ToString(), *LabelDetail);
	}
}

void UPjcSubsystem::GetAssetsUnused(TArray<FAssetData>& Assets, const bool bShowSlowTask) {
	if (GetModuleAssetRegistry().Get().IsLoadingAssets()) return;
	if (ScanCacheGet(ScanCache.AssetsUnused, Assets)) return;

	TArray<FAssetData> AssetsAll;
	TArray<FAssetData> AssetsUsed;

	GetAssetsAll(AssetsAll);
	GetAssetsUsed(AssetsUsed, bShowSlowTask);

	const TSet<FAssetData> AssetsUsedSet {AssetsUsed};
	Assets.Reset(AssetsAll.Num());

	FScopedSlowTask SlowTask {
	  static_cast<float>(AssetsAll.Num()),
	  FText::FromString(TEXT("Searching unused assets\u2026")),
	  bShowSlowTask && GIsEditor && !IsRunningCommandlet()
	};
	SlowTask.MakeDialog(false, false);

	for (const auto& Asset : AssetsAll) {
		SlowTask.EnterProgressFrame(1.0f, FText::FromString(Asset.GetFullName()));

		if (!AssetsUsedSet.Contains(Asset)) {
			Assets.Emplace(Asset);
		}
	}
	Assets.Shrink();

	ScanCacheSet(ScanCache.AssetsUnused, Assets);
}

void UPjcSubsystem::GetAssetsPrimary(TArray<FAssetData>& Assets, const bool bShowSlowTask) {
	if (GetModuleAssetRegistry().Get().IsLoadingAssets()) return;

	TArray<FAssetData> AssetsAll;
	GetAssetsScanned(AssetsAll);

	TSet<FName> PackagesPrimary;
	GetPackagesPrimary(PackagesPrimary);

	Assets.Reset(AssetsAll.Num());
	for (const auto& Asset : AssetsAll) {
		if (PackagesPrimary.Contains(Asset.PackageName)) {
			Assets.Emplace(Asset);
		}
	}

	Assets.Shrink();
}

void UPjcSubsystem::GetAssetsIndirect(TArray<FAssetData>& Assets, TArray<FPjcAssetIndirectInfo>& AssetsIndirectInfos, const bool bShowSlowTask) {
	if (GetModuleAssetRegistry().Get().IsLoadingAssets()) return;
	if (ScanCacheGet(ScanCache.AssetsIndirect, Assets) && ScanCacheGet(ScanCache.AssetsIndirectInfos, AssetsIndirectInfos)) return;

	TArray<FPjcAssetIndirectInfo> FolderInfos;
	SearchSourceAndConfig(Assets, AssetsIndirectInfos, FolderInfos, bShowSlowTask);
}

void UPjcSubsystem::GetAssetsInNamedFolders(TArray<FPjcAssetIndirectInfo>& Infos, const bool bShowSlowTask) {
	if (GetModuleAssetRegistry().Get().IsLoadingAssets()) return;
	if (ScanCacheGet(ScanCache.AssetsInNamedFolders, Infos)) return;

	TArray<FAssetData> Assets;
	TArray<FPjcAssetIndirectInfo> AssetsIndirectInfos;
	SearchSourceAndConfig(Assets, AssetsIndirectInfos, Infos, bShowSlowTask);
}

void UPjcSubsystem::SearchSourceAndConfig(
	TArray<FAssetData>& Assets,
	TArray<FPjcAssetIndirectInfo>& AssetsIndirectInfos,
	TArray<FPjcAssetIndirectInfo>& FolderInfos,
	const bool bShowSlowTask
) {
	Assets.Reset();
	AssetsIndirectInfos.Reset();
	FolderInfos.Reset();

	TSet<FString> ScanFiles;
	GetSourceAndConfigFiles(ScanFiles);

	FScopedSlowTask SlowTask {
	  static_cast<float>(ScanFiles.Num()),
	  FText::FromString(TEXT("Searching indirectly used assets\u2026")),
	  bShowSlowTask && GIsEditor && !IsRunningCommandlet()
	};
	SlowTask.MakeDialog(false, false);

	// asset paths of every scanned root, e.g. "/Game/Maps/Main.Main" or "/ShooterCore/Weapons/Rifle"
	TArray<FString> RootPatterns;
	for (const auto& RootPath : GetProjectRootPaths()) {
		RootPatterns.Add(RootPath.Replace(TEXT("/"), TEXT("\\/")));
	}
	// everything allowed in package names (e.g. "ButtonStyle-Primary-M"), stops at quotes, separators and brackets. Letter
	// case does not matter, as in the engine: "/game/maps/main.main" loads "/Game/Maps/Main"
	const FString StopChars = TEXT("\"'`,:;=*?<>|&!~@#\\()[]{}");
	const FRegexPattern Pattern {FString::Printf(TEXT(R"((?i)(%s)\/[^\s"'`,:;=*?<>|&!~@#\\()\[\]{}]+)"), *FString::Join(RootPatterns, TEXT("|")))};
	// object path of an asset named like its package, the class of a blueprint too ("BP_Door.BP_Door_C"), also without
	// its folders: code can build them, as in TEXT(INPUT_PATH "/IA_Move.IA_Move")
	const FRegexPattern NamePattern {FString {TEXT(R"((?<![\w.\-])([\w\-]+)\.\1(?:_C)?(?![\w.\-]))")}};

	// a path that starts with a mounted root ("/Game/", "/Engine/", "/Script/") is a full path: the search above decides it
	TArray<FString> MountedRoots;
	FPackageName::QueryRootContentPaths(MountedRoots, true, false, false);

	TArray<FAssetData> AssetsScanned;
	GetAssetsScanned(AssetsScanned);
	TMap<FName, TArray<FAssetData>> AssetsByName;
	TMap<FName, TArray<FAssetData>> AssetsByFolder;
	for (const auto& Asset : AssetsScanned) {
		AssetsByName.FindOrAdd(Asset.AssetName).Add(Asset);
		if (!Asset.IsRedirector()) {
			AssetsByFolder.FindOrAdd(Asset.PackagePath).Add(Asset);
		}
	}

	const auto IsQuote = [](const TCHAR Char) {
		return Char == TCHAR('"') || Char == TCHAR('\'');
	};
	// a string that is a whole folder path: the literal ends after it, or a format part follows ("%s", "{0}"). Empty when not
	const auto GetNamedFolder = [&IsQuote](const FString& Line, const int32 Begin, const int32 End) {
		if (Begin == 0 || !IsQuote(Line[Begin - 1])) return FString {};

		FString Folder = Line.Mid(Begin, End - Begin);
		const int32 Format = Folder.Find(TEXT("%"));
		const TCHAR After = End < Line.Len() ? Line[End] : TCHAR('\0');
		if (Format != INDEX_NONE) {
			Folder.LeftInline(Format);
			int32 Slash = INDEX_NONE;
			Folder.FindLastChar(TCHAR('/'), Slash);
			Folder.LeftInline(FMath::Max(Slash, 0));
		}
		else if (!IsQuote(After) && After != TCHAR('{')) {
			return FString {};
		}
		while (Folder.EndsWith(TEXT("/"))) {
			Folder.LeftChopInline(1);
		}
		// a root alone ("/Game") names no folder
		const bool bUnderRoot = Folder.Find(TEXT("/"), ESearchCase::CaseSensitive, ESearchDir::FromStart, 1) != INDEX_NONE;
		return bUnderRoot ? Folder : FString {};
	};

	const FPjcEditorFiles EditorFiles;
	TArray<FString> Lines;
	for (const auto& File : ScanFiles) {
		if (PjcScanCanceled()) break;

		SlowTask.EnterProgressFrame(1.0f, FText::FromString(File));
		PjcScanCurrent(File);

		Lines.Reset();
		FFileHelper::LoadFileToStringArray(Lines, *File);
		const FString FilePathAbs = FPaths::ConvertRelativePathToFull(File);
		const bool bEditorFile = EditorFiles.Contains(FilePathAbs);
		// the plugin's own settings name assets without using them: exclusions added with Exclude are not Source & config
		const bool bConfig = FPaths::GetExtension(File).Equals(TEXT("ini"), ESearchCase::IgnoreCase);
		bool bPluginSection = false;

		for (int32 i = 0; i < Lines.Num(); ++i) {
			const FString& Line = Lines[i];
			if (bConfig) {
				const FString Trimmed = Line.TrimStartAndEnd();
				if (Trimmed.StartsWith(TEXT("[")) && Trimmed.EndsWith(TEXT("]"))) {
					bPluginSection = Trimmed.StartsWith(TEXT("[/Script/Pjc."));
					continue;
				}
				if (bPluginSection) continue;
			}
			FRegexMatcher Matcher(Pattern, Line);
			while (Matcher.FindNext()) {
				// a folder in code. Not in config: Asset Manager and cook settings name folders for their own rules
				FString Folder = bConfig ? FString {} : GetNamedFolder(Line, Matcher.GetMatchBeginning(), Matcher.GetMatchEnding());
				if (Folder.Len() >= NAME_SIZE) Folder.Reset();
				if (const TArray<FAssetData>* InFolder = Folder.IsEmpty() ? nullptr : AssetsByFolder.Find(FName {*Folder})) {
					for (const auto& Asset : *InFolder) {
						FolderInfos.AddUnique(FPjcAssetIndirectInfo {Asset, FilePathAbs, i + 1, bEditorFile});
					}
				}

				FString Match = Matcher.GetCaptureGroup(0);
				while (Match.EndsWith(TEXT(".")) || Match.EndsWith(TEXT("/"))) {
					Match.LeftChopInline(1);
				}
				// longer than any name: no asset, and the engine stops on such a name
				if (Match.Len() >= NAME_SIZE) continue;
				// package file names count as package names, e.g. "/Game/Maps/Main.umap" in a map list
				for (const FString& Extension : {FPackageName::GetAssetPackageExtension(), FPackageName::GetMapPackageExtension()}) {
					if (Match.EndsWith(Extension)) {
						Match.LeftChopInline(Extension.Len());
						break;
					}
				}
				FString ObjectPath = PathConvertToObjectPath(Match);

				// package names are common in configs too, e.g. "/Game/Maps/Main" instead of "/Game/Maps/Main.Main"
				if (ObjectPath.IsEmpty() && !Match.Contains(TEXT("."))) {
					ObjectPath = PathConvertToObjectPath(Match + TEXT(".") + FPackageName::GetShortName(Match));
				}

				if (ObjectPath.IsEmpty() || ObjectPath.Len() >= NAME_SIZE) continue;

				const FAssetData AssetData = PjcShim::GetAssetByObjectPath(ObjectPath);
				if (!AssetData.IsValid() || FolderIsExternal(AssetData.PackagePath.ToString())) continue;

				AssetsIndirectInfos.AddUnique(FPjcAssetIndirectInfo {AssetData, FilePathAbs, i + 1, bEditorFile});
				Assets.AddUnique(AssetData);
			}

			// "Name.Name" without a mounted root before it: every scanned asset of that name, the scan cannot tell which one.
			// Only inside quotes, as code writes paths: not a name in a comment or an identifier
			if (!Line.Contains(TEXT("."))) continue;

			FRegexMatcher NameMatcher(NamePattern, Line);
			while (NameMatcher.FindNext()) {
				if (!PjcIsInQuotes(Line, NameMatcher.GetMatchBeginning())) continue;

				int32 Start = NameMatcher.GetMatchBeginning();
				int32 Stop = INDEX_NONE;
				while (Start > 0 && !FChar::IsWhitespace(Line[Start - 1]) && !StopChars.FindChar(Line[Start - 1], Stop)) {
					--Start;
				}
				const FString Prefix = Line.Mid(Start, NameMatcher.GetMatchBeginning() - Start);
				const bool bFullPath = MountedRoots.ContainsByPredicate([&Prefix](const FString& Root) {
					return Prefix.StartsWith(Root);
				});
				const FString Name = NameMatcher.GetCaptureGroup(1);
				const TArray<FAssetData>* Named = bFullPath || Name.Len() >= NAME_SIZE ? nullptr : AssetsByName.Find(FName {*Name});
				if (!Named) continue;

				for (const auto& AssetData : *Named) {
					AssetsIndirectInfos.AddUnique(FPjcAssetIndirectInfo {AssetData, FilePathAbs, i + 1, bEditorFile});
					Assets.AddUnique(AssetData);
				}
			}
		}
	}

	ScanCacheSet(ScanCache.AssetsIndirect, Assets);
	ScanCacheSet(ScanCache.AssetsIndirectInfos, AssetsIndirectInfos);
	ScanCacheSet(ScanCache.AssetsInNamedFolders, FolderInfos);
}

void UPjcSubsystem::GetAssetsCircular(TArray<FAssetData>& Assets, const bool bShowSlowTask) {
	if (GetModuleAssetRegistry().Get().IsLoadingAssets()) return;

	TArray<FAssetData> AssetsAll;
	GetAssetsScanned(AssetsAll);

	Assets.Reset(AssetsAll.Num());

	FScopedSlowTask SlowTask {
	  static_cast<float>(AssetsAll.Num()),
	  FText::FromString(TEXT("Searching circular assets\u2026")),
	  bShowSlowTask && GIsEditor && !IsRunningCommandlet()
	};
	SlowTask.MakeDialog(false, false);

	for (const auto& Asset : AssetsAll) {
		SlowTask.EnterProgressFrame(1.0f, FText::FromString(Asset.GetFullName()));

		if (AssetIsCircular(Asset)) {
			Assets.Emplace(Asset);
		}
	}

	Assets.Shrink();
}

void UPjcSubsystem::GetAssetsEditor(TArray<FAssetData>& Assets, const bool bShowSlowTask) {
	if (GetModuleAssetRegistry().Get().IsLoadingAssets()) return;

	TArray<FAssetData> AssetsAll;
	GetAssetsScanned(AssetsAll);

	TSet<FName> ClassNamesEditor;
	GetClassNamesEditor(ClassNamesEditor);

	Assets.Reset(AssetsAll.Num());

	FScopedSlowTask SlowTask {
	  static_cast<float>(AssetsAll.Num()),
	  FText::FromString(TEXT("Searching editor assets\u2026")),
	  bShowSlowTask && GIsEditor && !IsRunningCommandlet()
	};
	SlowTask.MakeDialog(false, false);

	for (const auto& Asset : AssetsAll) {
		SlowTask.EnterProgressFrame(1.0f, FText::FromString(Asset.GetFullName()));

		if (ClassNamesEditor.Contains(PjcShim::GetAssetClassName(Asset)) || ClassNamesEditor.Contains(GetAssetExactClassName(Asset))) {
			Assets.Emplace(Asset);
		}
	}

	Assets.Shrink();
}

void UPjcSubsystem::GetAssetsExcluded(TArray<FAssetData>& Assets, const bool bShowSlowTask) {
	if (GetModuleAssetRegistry().Get().IsLoadingAssets()) return;
	if (ScanCacheGet(ScanCache.AssetsExcluded, Assets)) return;

	Assets.Reset();

	const UPjcAssetExcludeSettings* AssetExcludeSettings = GetDefault<UPjcAssetExcludeSettings>();
	if (!AssetExcludeSettings) return;

	FScopedSlowTask SlowTask {4.0f, FText::FromString(TEXT("Searching excluded assets\u2026")), bShowSlowTask && GIsEditor && !IsRunningCommandlet()};
	SlowTask.MakeDialog(false, false);
	SlowTask.EnterProgressFrame(1.0f);

	TArray<FAssetData> AssetsAll;
	GetAssetsScanned(AssetsAll);

	TSet<FAssetData> AssetsExcluded;
	AssetsExcluded.Reserve(AssetsAll.Num());

	SlowTask.EnterProgressFrame(1.0f);
	// assets excluded by class names (user excluded classes and project used classes)
	{
		TSet<FName> ClassNamesExcluded;
		GetClassNamesExcluded(ClassNamesExcluded);

		for (const auto& Asset : AssetsAll) {
			if (ClassNamesExcluded.Contains(PjcShim::GetAssetClassName(Asset)) || ClassNamesExcluded.Contains(GetAssetExactClassName(Asset))) {
				AssetsExcluded.Emplace(Asset);
			}
		}
	}

	SlowTask.EnterProgressFrame(1.0f);
	// assets excluded by package paths
	{
		FARFilter Filter;

		Filter.bRecursivePaths = true;
		Filter.PackagePaths.Reserve(AssetExcludeSettings->ExcludedFolders.Num());

		for (const auto& ExcludedFolder : AssetExcludeSettings->ExcludedFolders) {
			if (!PathIsInsideProject(ExcludedFolder.Path)) continue;

			Filter.PackagePaths.Emplace(ExcludedFolder.Path);
		}

		if (Filter.PackagePaths.Num() > 0) {
			TArray<FAssetData> AssetsExcludedByPackagePaths;
			GetModuleAssetRegistry().Get().GetAssets(Filter, AssetsExcludedByPackagePaths);

			AssetsExcluded.Append(AssetsExcludedByPackagePaths);
		}
	}

	SlowTask.EnterProgressFrame(1.0f);
	// assets excluded by object paths
	{
		FARFilter Filter;

		PjcShim::ReserveFilterObjectPaths(Filter, AssetExcludeSettings->ExcludedAssets.Num());

		for (const auto& ExcludedAsset : AssetExcludeSettings->ExcludedAssets) {
			if (!ExcludedAsset.LoadSynchronous()) continue;

			FAssetData AssetData(ExcludedAsset.Get());
			PjcShim::AddFilterObjectPath(Filter, AssetData);
		}

		if (PjcShim::HasFilterObjectPaths(Filter)) {
			TArray<FAssetData> AssetsExcludedByObjectPaths;
			GetModuleAssetRegistry().Get().GetAssets(Filter, AssetsExcludedByObjectPaths);

			AssetsExcluded.Append(AssetsExcludedByObjectPaths);
		}
	}

	// registry queries above may return extra assets of same packages, keep scanned ones only
	TSet<FName> PackagesExcluded;
	for (const auto& Asset : AssetsExcluded) {
		PackagesExcluded.Add(Asset.PackageName);
	}

	Assets.Reset(PackagesExcluded.Num());
	for (const auto& Asset : AssetsAll) {
		if (PackagesExcluded.Contains(Asset.PackageName)) {
			Assets.Emplace(Asset);
		}
	}

	ScanCacheSet(ScanCache.AssetsExcluded, Assets);
}

void UPjcSubsystem::SplitAssetsExcluded(
	const TArray<FAssetData>& Excluded,
	TArray<FAssetData>& OutByUser,
	TArray<FAssetData>& OutAlwaysUsed,
	TArray<FAssetData>& OutCinematic
) {
	OutByUser.Reset();
	OutAlwaysUsed.Reset();
	OutCinematic.Reset();

	TSet<FName> ClassNamesUserExcluded;
	TSet<FName> ClassNamesUsedClasses;
	TSet<FName> ClassNamesCinematic;
	GetClassNamesExcludedBy(ClassNamesUserExcluded, ClassNamesUsedClasses, ClassNamesCinematic);

	for (const auto& Asset : Excluded) {
		const FName ClassName = PjcShim::GetAssetClassName(Asset);
		const FName ExactClassName = GetAssetExactClassName(Asset);
		FPjcExclusion Exclusion;
		if (GetExclusion(Asset, Exclusion)) {
			OutByUser.Emplace(Asset);
		}
		else if (ClassNamesUsedClasses.Contains(ClassName) || ClassNamesUsedClasses.Contains(ExactClassName)) {
			OutAlwaysUsed.Emplace(Asset);
		}
		else {
			OutCinematic.Emplace(Asset);
		}
	}
}

void UPjcSubsystem::GetAssetsEngineReferenced(TArray<FAssetData>& Assets, const bool bShowSlowTask) {
	if (GetModuleAssetRegistry().Get().IsLoadingAssets()) return;
	if (ScanCacheGet(ScanCache.AssetsEngineReferenced, Assets)) return;

	TArray<FAssetData> AssetsAll;
	GetAssetsScanned(AssetsAll);

	Assets.Reset(AssetsAll.Num());

	TSet<FName> ExternalActorsDependencies;
	GetExternalActorsDependencies(ExternalActorsDependencies);

	FScopedSlowTask SlowTask {
	  static_cast<float>(AssetsAll.Num()),
	  FText::FromString(TEXT("Searching assets with external referencers\u2026")),
	  bShowSlowTask && GIsEditor && !IsRunningCommandlet()
	};
	SlowTask.MakeDialog(false, false);

	for (const auto& Asset : AssetsAll) {
		SlowTask.EnterProgressFrame(1.0f, FText::FromString(Asset.GetFullName()));

		if (AssetIsEngineReferenced(Asset) || ExternalActorsDependencies.Contains(Asset.PackageName)) {
			Assets.Emplace(Asset);
		}
	}

	Assets.Shrink();

	ScanCacheSet(ScanCache.AssetsEngineReferenced, Assets);
}

void UPjcSubsystem::GetClassNamesPrimary(TSet<FName>& ClassNames) {
	ClassNames.Empty();

	// getting list of primary asset classes that are defined in AssetManager
	if (!PjcShim::IsAssetManagerValid()) return;

	const auto& AssetManager = UAssetManager::Get();

	TSet<FName> ClassNamesPrimaryBase;
	TArray<FPrimaryAssetTypeInfo> AssetTypeInfos;
	AssetManager.Get().GetPrimaryAssetTypeInfoList(AssetTypeInfos);
	ClassNamesPrimaryBase.Reserve(AssetTypeInfos.Num());

	for (const auto& AssetTypeInfo : AssetTypeInfos) {
		if (!AssetTypeInfo.AssetBaseClassLoaded) continue;

		// type registered without real base class (e.g. GameFeature plugins in Lyra like projects)
		// would make every asset used (#58)
		if (AssetTypeInfo.AssetBaseClassLoaded == UObject::StaticClass()) {
			const FString TypeName = AssetTypeInfo.PrimaryAssetType.ToString();
			UE_LOG(LogProjectCleaner, Verbose, TEXT("Primary asset type %s has UObject base class, ignored"), *TypeName);
			continue;
		}

		ClassNamesPrimaryBase.Emplace(PjcShim::GetClassName(AssetTypeInfo.AssetBaseClassLoaded));
	}

	// getting list of primary assets classes that are derived from main primary assets
	PjcShim::GetDerivedClassNames(ClassNamesPrimaryBase.Array(), TSet<FName> {}, ClassNames);
}

void UPjcSubsystem::GetPackagesPrimary(TSet<FName>& Packages) {
	Packages.Reset();

	// levels are opened by name, so every map is primary, not only the ones the Asset Manager registers (e.g. Lyra TransitionMap)
	TArray<FAssetData> AssetsAll;
	GetAssetsScanned(AssetsAll);
	const FName ClassNameWorld = PjcShim::GetClassName(UWorld::StaticClass());
	for (const auto& Asset : AssetsAll) {
		if (PjcShim::GetAssetClassName(Asset) == ClassNameWorld) {
			Packages.Add(Asset.PackageName);
		}
	}

	if (!PjcShim::IsAssetManagerValid()) return;

	const UAssetManager& AssetManager = UAssetManager::Get();
	TArray<FPrimaryAssetTypeInfo> TypeInfos;
	AssetManager.GetPrimaryAssetTypeInfoList(TypeInfos);
	for (const auto& TypeInfo : TypeInfos) {
		TArray<FPrimaryAssetId> Ids;
		AssetManager.GetPrimaryAssetIdList(TypeInfo.PrimaryAssetType, Ids);
		for (const auto& Id : Ids) {
			const FString ObjectPath = AssetManager.GetPrimaryAssetPath(Id).ToString();
			if (!ObjectPath.IsEmpty()) {
				Packages.Add(FName {*FPackageName::ObjectPathToPackageName(ObjectPath)});
			}
		}
	}
}

void UPjcSubsystem::GetConfigFolders(TMap<FString, FString>& Folders) {
	Folders.Reset();

	// full package paths (/Game/Folder, /PluginName/Folder) or relative to /Game, as the cooker reads them
	const auto AddFolder = [&Folders](FString Path, const TCHAR* Setting) {
		Path = Path.TrimStartAndEnd().Replace(TEXT("\\"), TEXT("/"));
		Path.RemoveFromEnd(TEXT("/"));
		if (Path.IsEmpty()) return;

		if (!Path.StartsWith(TEXT("/"))) {
			Path = TEXT("/Game/") + Path;
		}
		Folders.Add(Path, Setting);
	};

	for (const auto& Dir : GetDefault<UProjectPackagingSettings>()->DirectoriesToAlwaysCook) {
		AddFolder(Dir.Path, TEXT("Additional Asset Directories to Cook"));
	}

	// Data Registry plugin may not be enabled or loaded: its setting is read from config
	TArray<FString> RegistryDirs;
	GConfig->GetArray(TEXT("/Script/DataRegistry.DataRegistrySettings"), TEXT("DirectoriesToScan"), RegistryDirs, GGameIni);
	for (const auto& Entry : RegistryDirs) {
		FString Path;
		if (FParse::Value(*Entry, TEXT("Path="), Path)) {
			Path.RemoveFromEnd(TEXT(")"));
			AddFolder(Path, TEXT("Data Registry Directories to Scan"));
		}
	}
}

void UPjcSubsystem::GetClassNamesEditor(TSet<FName>& ClassNames) {
	ClassNames.Empty();

	// animation modifiers are editor tools too: applied to animations in the editor, never used by the game
	TArray<FName> ClassNamesEditorBase {
	  PjcShim::GetClassName(UEditorUtilityWidget::StaticClass()),
	  PjcShim::GetClassName(UEditorUtilityBlueprint::StaticClass()),
	  PjcShim::GetClassName(UEditorUtilityWidgetBlueprint::StaticClass()),
	  PjcShim::GetClassName(UAnimationModifier::StaticClass())
	};
	for (const auto& ClassPath : UPjcScanSettings::GetEditorClassPaths()) {
		// no loading: classes of disabled plugins or other engine versions are just skipped
		const UClass* EditorClass = FSoftClassPath {ClassPath}.ResolveClass();
		if (EditorClass) {
			ClassNamesEditorBase.Emplace(PjcShim::GetClassName(EditorClass));
		}
	}

	PjcShim::GetDerivedClassNames(ClassNamesEditorBase, TSet<FName> {}, ClassNames);
}

void UPjcSubsystem::GetClassNamesExcluded(TSet<FName>& ClassNames) {
	TSet<FName> ClassNamesUserExcluded;
	TSet<FName> ClassNamesUsedClasses;
	TSet<FName> ClassNamesCinematic;
	GetClassNamesExcludedBy(ClassNamesUserExcluded, ClassNamesUsedClasses, ClassNamesCinematic);

	ClassNames.Empty();
	ClassNames.Append(ClassNamesUserExcluded);
	ClassNames.Append(ClassNamesUsedClasses);
	ClassNames.Append(ClassNamesCinematic);
}

void UPjcSubsystem::GetClassNamesExcludedBy(TSet<FName>& OutUserExcluded, TSet<FName>& OutUsedClasses, TSet<FName>& OutCinematic) {
	OutUserExcluded.Empty();
	OutUsedClasses.Empty();
	OutCinematic.Empty();

	// excluded classes match with their subclasses
	const UPjcAssetExcludeSettings* AssetExcludeSettings = GetDefault<UPjcAssetExcludeSettings>();
	TArray<FName> ClassNamesExcludedBase;
	for (const auto& ExcludedClass : AssetExcludeSettings->ExcludedClasses) {
		if (!ExcludedClass.LoadSynchronous() || ExcludedClass.IsNull()) continue;

		ClassNamesExcludedBase.Emplace(PjcShim::GetClassName(ExcludedClass.Get()));
	}
	if (ClassNamesExcludedBase.Num() > 0) {
		PjcShim::GetDerivedClassNames(ClassNamesExcludedBase, TSet<FName> {}, OutUserExcluded);
	}

	// project used classes match with derived classes
	const UPjcScanSettings* ScanSettings = GetDefault<UPjcScanSettings>();
	TArray<FName> ClassNamesUsedBase;

	for (const auto& UsedClass : ScanSettings->UsedClasses) {
		if (!UsedClass.LoadSynchronous() || UsedClass.IsNull()) continue;

		ClassNamesUsedBase.Emplace(PjcShim::GetClassName(UsedClass.Get()));
	}

	if (ClassNamesUsedBase.Num() > 0) {
		PjcShim::GetDerivedClassNames(ClassNamesUsedBase, TSet<FName> {}, OutUsedClasses);
	}

	if (ScanSettings->bCinematicAssetsUsed) {
		TArray<FName> ClassNamesCinematicBase;
		for (const auto& ClassPath : UPjcScanSettings::GetCinematicClassPaths()) {
			// no loading: classes of disabled plugins or other engine versions are just skipped
			const UClass* CinematicClass = FSoftClassPath {ClassPath}.ResolveClass();
			if (!CinematicClass) continue;

			ClassNamesCinematicBase.Emplace(PjcShim::GetClassName(CinematicClass));
		}

		if (ClassNamesCinematicBase.Num() > 0) {
			PjcShim::GetDerivedClassNames(ClassNamesCinematicBase, TSet<FName> {}, OutCinematic);
		}
	}
}

FString UPjcSubsystem::GetExcludedDetail(
	const FAssetData& Asset,
	const TSet<FName>& UserExcluded,
	const TSet<FName>& UsedClasses,
	const TSet<FName>& Cinematic
) {
	const UPjcAssetExcludeSettings* AssetExcludeSettings = GetDefault<UPjcAssetExcludeSettings>();

	for (const auto& ExcludedAsset : AssetExcludeSettings->ExcludedAssets) {
		if (ExcludedAsset.ToSoftObjectPath().GetLongPackageName() == Asset.PackageName.ToString()) {
			return TEXT("Excluded asset");
		}
	}

	const FString PackagePath = Asset.PackagePath.ToString();
	for (const auto& ExcludedFolder : AssetExcludeSettings->ExcludedFolders) {
		if (PackagePath == ExcludedFolder.Path || PackagePath.StartsWith(ExcludedFolder.Path + TEXT("/"))) {
			return TEXT("In excluded folder ") + ExcludedFolder.Path;
		}
	}

	const FName ClassName = PjcShim::GetAssetClassName(Asset);
	const FName ExactClassName = GetAssetExactClassName(Asset);
	const auto HasClass = [&](const TSet<FName>& ClassNames) {
		return ClassNames.Contains(ClassName) || ClassNames.Contains(ExactClassName);
	};

	if (HasClass(UserExcluded)) return TEXT("Excluded class ") + ExactClassName.ToString();
	if (HasClass(UsedClasses)) return TEXT("Always used class ") + ExactClassName.ToString();
	if (HasClass(Cinematic)) return PjcCinematicDetail + ExactClassName.ToString();

	return TEXT("Excluded");
}

bool UPjcSubsystem::GetExclusion(const FAssetData& Asset, FPjcExclusion& OutExclusion) {
	const UPjcAssetExcludeSettings* AssetExcludeSettings = GetDefault<UPjcAssetExcludeSettings>();

	for (const auto& ExcludedAsset : AssetExcludeSettings->ExcludedAssets) {
		if (ExcludedAsset.ToSoftObjectPath().GetLongPackageName() == Asset.PackageName.ToString()) {
			OutExclusion.Kind = EPjcExclusionKind::Asset;
			OutExclusion.Value = ExcludedAsset.ToSoftObjectPath().ToString();
			return true;
		}
	}

	const FString PackagePath = Asset.PackagePath.ToString();
	for (const auto& ExcludedFolder : AssetExcludeSettings->ExcludedFolders) {
		if (PackagePath == ExcludedFolder.Path || PackagePath.StartsWith(ExcludedFolder.Path + TEXT("/"))) {
			OutExclusion.Kind = EPjcExclusionKind::Folder;
			OutExclusion.Value = ExcludedFolder.Path;
			return true;
		}
	}

	// classes match with their subclasses, as the scan excludes them (GetClassNamesExcludedBy). The subclasses of each
	// excluded class are found once for the current list
	TArray<FString>& CachedPaths = PjcExclusionClassPaths;
	TArray<TSet<FName>>& CachedNames = PjcExclusionClassNames;
	TArray<FString> Paths;
	for (const auto& ExcludedClass : AssetExcludeSettings->ExcludedClasses) {
		Paths.Add(ExcludedClass.ToSoftObjectPath().ToString());
	}
	if (Paths != CachedPaths) {
		CachedPaths = Paths;
		CachedNames.Reset();
		for (const auto& ExcludedClass : AssetExcludeSettings->ExcludedClasses) {
			TSet<FName>& Names = CachedNames.AddDefaulted_GetRef();
			const UClass* Class = ExcludedClass.Get();
			if (Class) PjcShim::GetDerivedClassNames({PjcShim::GetClassName(Class)}, TSet<FName> {}, Names);
		}
	}
	const FName ClassName = PjcShim::GetAssetClassName(Asset);
	const FName ExactClassName = GetAssetExactClassName(Asset);
	for (int32 Index = 0; Index < CachedNames.Num(); ++Index) {
		if (CachedNames[Index].Contains(ClassName) || CachedNames[Index].Contains(ExactClassName)) {
			OutExclusion.Kind = EPjcExclusionKind::Class;
			OutExclusion.Value = CachedPaths[Index];
			return true;
		}
	}

	return false;
}

FString UPjcSubsystem::GetPrimaryDetail(const FAssetData& Asset) {
	if (PjcShim::IsAssetManagerValid()) {
		const FPrimaryAssetId PrimaryAssetId = UAssetManager::Get().GetPrimaryAssetIdForData(Asset);
		if (PrimaryAssetId.IsValid()) {
			return PrimaryAssetId.ToString();
		}
	}

	return GetAssetExactClassName(Asset).ToString();
}

FString UPjcSubsystem::GetEngineReferencedDetail(const FAssetData& Asset) {
	TArray<FName> Refs;
	GetModuleAssetRegistry().Get().GetReferencers(Asset.PackageName, Refs);

	for (const auto& Ref : Refs) {
		if (!PathIsInsideProject(Ref.ToString()) || FolderIsExternal(Ref.ToString())) {
			return Ref.ToString();
		}
	}

	// UE4 registry has no dependencies of actor packages, they are read from package files
	return TEXT("actor placed in a level (one file per actor)");
}

void UPjcSubsystem::GetFiles(const FString& InSearchPath, const bool bSearchRecursive, TArray<FString>& OutFiles) {
	OutFiles.Empty();

	struct FFindFilesVisitor : IPlatformFile::FDirectoryVisitor
	{
		TArray<FString>& Files;

		explicit FFindFilesVisitor(TArray<FString>& InFiles) : Files(InFiles) {}

		virtual bool Visit(const TCHAR* FilenameOrDirectory, bool bIsDirectory) override {
			if (!bIsDirectory) {
				Files.Emplace(FPaths::ConvertRelativePathToFull(FilenameOrDirectory));
			}

			return true;
		}
	};

	FFindFilesVisitor FindFilesVisitor {OutFiles};

	if (bSearchRecursive) {
		FPlatformFileManager::Get().GetPlatformFile().IterateDirectoryRecursively(*InSearchPath, FindFilesVisitor);
	}
	else {
		FPlatformFileManager::Get().GetPlatformFile().IterateDirectory(*InSearchPath, FindFilesVisitor);
	}
}

void UPjcSubsystem::GetFilesByExt(
	const FString& InSearchPath,
	const bool bSearchRecursive,
	const bool bExtSearchInvert,
	const TSet<FString>& InExtensions,
	TArray<FString>& OutFiles
) {
	OutFiles.Empty();

	struct FFindFilesVisitor : IPlatformFile::FDirectoryVisitor
	{
		const bool bSearchInvert;
		TArray<FString>& Files;
		const TSet<FString>& Extensions;

		explicit FFindFilesVisitor(const bool bInSearchInvert, TArray<FString>& InFiles, const TSet<FString>& InExtensions) :
			bSearchInvert(bInSearchInvert),
			Files(InFiles),
			Extensions(InExtensions) {}

		virtual bool Visit(const TCHAR* FilenameOrDirectory, bool bIsDirectory) override {
			if (!bIsDirectory) {
				const FString FullPath = FPaths::ConvertRelativePathToFull(FilenameOrDirectory);

				if (Extensions.Num() == 0) {
					Files.Emplace(FullPath);
					return true;
				}

				const FString Ext = FPaths::GetExtension(FullPath, false);
				const bool bExistsInSearchList = Extensions.Contains(Ext);

				if ((bExistsInSearchList && !bSearchInvert) || (!bExistsInSearchList && bSearchInvert)) {
					Files.Emplace(FullPath);
				}
			}

			return true;
		}
	};

	TSet<FString> ExtensionsNormalized;
	ExtensionsNormalized.Reserve(InExtensions.Num());

	for (const auto& Ext : InExtensions) {
		const FString ExtNormalized = Ext.Replace(TEXT("."), TEXT(""));
		ExtensionsNormalized.Emplace(ExtNormalized);
	}

	FFindFilesVisitor FindFilesVisitor {bExtSearchInvert, OutFiles, ExtensionsNormalized};
	if (bSearchRecursive) {
		FPlatformFileManager::Get().GetPlatformFile().IterateDirectoryRecursively(*InSearchPath, FindFilesVisitor);
	}
	else {
		FPlatformFileManager::Get().GetPlatformFile().IterateDirectory(*InSearchPath, FindFilesVisitor);
	}
}

void UPjcSubsystem::GetFilesExternalAll(TArray<FString>& Files) {
	Files.Reset();

	TArray<FString> RootFiles;
	for (const auto& ContentDir : GetProjectContentDirs()) {
		GetFilesByExt(ContentDir, true, true, PjcConstants::EngineFileExtensions, RootFiles);
		Files.Append(RootFiles);
	}
	PjcShim::RemoveAllSwapArray(Files, [](const FString& File) {
		return PathIsLeftOut(PathConvertToRelative(FPaths::GetPath(File)));
	});
}

void UPjcSubsystem::GetFilesExternalFiltered(TArray<FString>& Files, const bool bShowSlowTask) {
	TArray<FString> FilesExternalAll;
	GetFilesExternalAll(FilesExternalAll);

	Files.Reset(FilesExternalAll.Num());

	FPjcScanCacheScope ScanCacheScope;
	FScopedSlowTask SlowTask(
		static_cast<float>(FilesExternalAll.Num()),
		FText::FromString(TEXT("Searching for external files\u2026")),
		bShowSlowTask && GIsEditor && !IsRunningCommandlet()
	);
	SlowTask.MakeDialog(false, false);

	for (const auto& File : FilesExternalAll) {
		SlowTask.EnterProgressFrame(1.0f, FText::FromString(File));

		if (FileIsExcluded(File)) continue;

		Files.Emplace(File);
	}

	Files.Shrink();
}

void UPjcSubsystem::GetFilesExternalExcluded(TArray<FString>& Files, const bool bShowSlowTask) {
	TArray<FString> FilesExternalAll;
	GetFilesExternalAll(FilesExternalAll);

	Files.Reset(FilesExternalAll.Num());

	FPjcScanCacheScope ScanCacheScope;
	FScopedSlowTask SlowTask(
		static_cast<float>(FilesExternalAll.Num()),
		FText::FromString(TEXT("Searching for external files\u2026")),
		bShowSlowTask && GIsEditor && !IsRunningCommandlet()
	);
	SlowTask.MakeDialog(false, false);

	for (const auto& File : FilesExternalAll) {
		SlowTask.EnterProgressFrame(1.0f, FText::FromString(File));

		if (FileIsExcluded(File)) {
			Files.Emplace(File);
		}
	}

	Files.Shrink();
}

FString UPjcSubsystem::GetFileUnreadableReason(const FString& InFile) {
	const TUniquePtr<FArchive> Reader {IFileManager::Get().CreateFileReader(*InFile, FILEREAD_Silent)};
	if (!Reader) return TEXT("File in use");

	// Git LFS writes this text in the place of a file it did not download
	const FTCHARToUTF8 Pointer {TEXT("version https://git-lfs")};
	TArray<uint8> Head;
	Head.SetNumZeroed(FMath::Min<int64>(Reader->TotalSize(), Pointer.Length()));
	Reader->Serialize(Head.GetData(), Head.Num());
	if (Head.Num() == Pointer.Length() && FMemory::Memcmp(Head.GetData(), Pointer.Get(), Head.Num()) == 0) {
		return TEXT("Not downloaded by Git LFS");
	}

	return PjcShim::IsPackageFileNewer(InFile) ? TEXT("Saved by a newer Unreal version") : TEXT("");
}

void UPjcSubsystem::GetFilesCorrupted(TArray<FString>& Files, const bool bShowSlowTask) {
	TMap<FString, FString> Kept;
	FindFilesCorrupted(Files, Kept, bShowSlowTask);
}

void UPjcSubsystem::FindFilesCorrupted(TArray<FString>& Files, TMap<FString, FString>& OutKept, const bool bShowSlowTask) {
	Files.Reset();
	OutKept.Reset();

	// files are corrupted when registry does not know them, so incomplete registry would report every asset
	if (GetModuleAssetRegistry().Get().IsLoadingAssets()) return;

	TArray<FString> FileAssets;
	TArray<FString> RootFiles;

	for (const auto& ContentDir : GetProjectContentDirs()) {
		GetFilesByExt(ContentDir, true, false, PjcConstants::AssetFileExtensions, RootFiles);
		FileAssets.Append(RootFiles);
	}

	Files.Reset(FileAssets.Num());

	FScopedSlowTask SlowTask(
		static_cast<float>(FileAssets.Num()),
		FText::FromString(TEXT("Searching for corrupted asset files\u2026")),
		bShowSlowTask && GIsEditor && !IsRunningCommandlet()
	);
	SlowTask.MakeDialog(false, false);

	for (const auto& File : FileAssets) {
		SlowTask.EnterProgressFrame(1.0f, FText::FromString(File));

		const FString FileFolder = PathConvertToRelative(FPaths::GetPath(File));
		if (FolderIsExternal(FileFolder) || PathIsLeftOut(FileFolder)) continue;

		// by package: the asset in a package can have another name than its file (Line271_1.uasset holds Line271)
		const FName PackageName {*(FileFolder / FPaths::GetBaseFilename(File))};
		TArray<FAssetData> PackageAssets;
		GetModuleAssetRegistry().Get().GetAssetsByPackageName(PackageName, PackageAssets, true);
		if (PackageAssets.Num() > 0 || PjcIsHiddenFromRegistry(PackageName.ToString())) continue;

		const FString Unreadable = GetFileUnreadableReason(File);
		if (Unreadable.IsEmpty()) {
			Files.Emplace(File);
		}
		else {
			OutKept.Add(File, Unreadable);
		}
	}

	Files.Shrink();
}

void UPjcSubsystem::GetFolders(const FString& InSearchPath, const bool bSearchRecursive, TArray<FString>& OutFolders) {
	OutFolders.Empty();

	struct FFindFoldersVisitor : IPlatformFile::FDirectoryVisitor
	{
		TArray<FString>& Folders;

		explicit FFindFoldersVisitor(TArray<FString>& InFolders) : Folders(InFolders) {}

		virtual bool Visit(const TCHAR* FilenameOrDirectory, bool bIsDirectory) override {
			if (bIsDirectory) {
				Folders.Emplace(FPaths::ConvertRelativePathToFull(FilenameOrDirectory));
			}

			return true;
		}
	};

	FFindFoldersVisitor FindFoldersVisitor {OutFolders};
	if (bSearchRecursive) {
		FPlatformFileManager::Get().GetPlatformFile().IterateDirectoryRecursively(*InSearchPath, FindFoldersVisitor);
	}
	else {
		FPlatformFileManager::Get().GetPlatformFile().IterateDirectory(*InSearchPath, FindFoldersVisitor);
	}
}

void UPjcSubsystem::GetFoldersEmpty(TArray<FString>& Folders) {
	TArray<FString> FoldersAll;

	for (const auto& RootPath : GetProjectRootPaths()) {
		TArray<FString> RootFolders;
		GetFolders(PathConvertToAbsolute(RootPath), true, RootFolders);
		FoldersAll.Append(RootFolders);
	}

	Folders.Reset(FoldersAll.Num());

	// a folder that stays keeps the folders above it
	TSet<FString> Staying;
	for (const auto& Folder : FoldersAll) {
		if (!FolderIsEmpty(Folder)) continue;

		if (!FolderIsEngineGenerated(Folder) && !FolderIsExcluded(Folder) && !PathIsLeftOut(PathConvertToRelative(Folder))) {
			Folders.Emplace(Folder);
			continue;
		}
		for (FString Parent = FPaths::GetPath(Folder); !Parent.IsEmpty() && !Staying.Contains(Parent); Parent = FPaths::GetPath(Parent)) {
			Staying.Add(Parent);
		}
	}
	Folders.RemoveAll([&Staying](const FString& Folder) {
		return Staying.Contains(Folder);
	});

	Folders.Shrink();
}

bool UPjcSubsystem::DeleteAssetsUnused(const bool bShowSlowTask, const bool bShowEditorNotification) {
	// saved first: unsaved edits could reference assets that look unused on disk
	if (!PrepareDelete()) return false;

	TArray<FAssetData> AssetsUnused;
	GetAssetsUnused(AssetsUnused);

	if (AssetsUnused.Num() == 0) {
		UE_LOG(LogProjectCleaner, Display, TEXT("No unused assets to delete."));
		return true;
	}

	return DeleteAssets(AssetsUnused, bShowSlowTask, bShowEditorNotification);
}

bool UPjcSubsystem::PrepareDelete() {
	if (GetModuleAssetRegistry().Get().IsLoadingAssets()) {
		UE_LOG(LogProjectCleaner, Warning, TEXT("Cannot delete unused assets while Asset Registry is loading."));
		UE_LOG(LogProjectCleaner, Warning, TEXT("Try again when it has finished."));
		return false;
	}

	if (!KnowsReferences()) return false;

	if (!CloseAssetEditors()) {
		UE_LOG(LogProjectCleaner, Warning, TEXT("Cannot delete unused assets while asset editors are open."));
		// clang-format off
		UE_LOG(LogProjectCleaner, Warning, TEXT("Close all asset editors and try again. ")
			TEXT("See Output Log for details."));
		// clang-format on
		return false;
	}

	// unsaved edits could reference assets that look unused on disk. Commandlets have no user edits, packages there
	// only get dirty when loading updates them (e.g. Niagara systems after redirector fixup) and nobody can answer a prompt
	if (!IsRunningCommandlet() && !SaveUnsavedAssets()) {
		UE_LOG(LogProjectCleaner, Warning, TEXT("Cannot delete unused assets while the project has unsaved assets."));
		UE_LOG(LogProjectCleaner, Warning, TEXT("Save them and try again. See Output Log for details"));
		return false;
	}

	ReadSavedFiles();
	return true;
}

bool UPjcSubsystem::SaveUnsavedAssets() {
	if (!FEditorFileUtils::SaveDirtyPackages(true, true, true, false, false, false)) return false;

	// the save window closes without an error when the user leaves an asset unchecked or saves nothing
	UnsavedFrame = MAX_uint64;
	return !HasUnsavedAssets();
}

bool UPjcSubsystem::DeleteAssets(
	const TArray<FAssetData>& Assets,
	const bool bShowSlowTask,
	const bool bShowEditorNotification,
	FPjcDeleteProgress* Progress
) {
	// closing the asset editors can save assets: a new reference in them is not in the given list
	const int32 NumSavesBefore = NumSaves;
	if (!PrepareDelete()) return false;
	if (Assets.Num() == 0) {
		if (Progress) Progress->bStarted = true;
		return true;
	}
	if (!IsRunningCommandlet() && NumSaves != NumSavesBefore) {
		UE_LOG(LogProjectCleaner, Warning, TEXT("Assets were saved before the delete. Nothing was deleted, scan again"));
		if (bShowEditorNotification) {
			ShowNotificationWithOutputLog(TEXT("Assets were saved. Scan again, then delete"), SNotificationItem::CS_Fail, 5.0f);
		}
		return false;
	}

	if (Progress) Progress->bStarted = true;
	TArray<FAssetData> AssetsUnused = Assets;

	// asset delete handlers (e.g. RigVM) create it on first use, building it while assets are half deleted asserts (UE 5.4)
	FBlueprintActionDatabase::Get();

	LastCleanupKept.Reset();

	// stopped before the first asset
	if (Progress && Progress->bStopRequested) {
		Progress->bStopped = true;
		return true;
	}

	// the engine refuses a whole batch, with a message box, when revision control blocks one asset in it. A read-only file
	// stays when the user says so there, but what it uses is gone by then
	TArray<FName> PackagesAll;
	for (const auto& Asset : AssetsUnused) {
		PackagesAll.AddUnique(Asset.PackageName);
	}
	TMap<FName, FPjcKept> Blocked;
	GetRevisionControlBlocks(PackagesAll, Blocked);
	if (Blocked.Num() > 0) {
		// what a blocked asset uses stays too: deleting it, also by force delete, would break the blocked asset
		const TSet<FName> InSet {PackagesAll};
		TArray<FName> Stack;
		Blocked.GetKeys(Stack);
		while (Stack.Num() > 0) {
			const FName Current = PjcShim::PopArray(Stack);
			TArray<FName> Dependencies;
			GetModuleAssetRegistry().Get().GetDependencies(Current, Dependencies);
			for (const FName Dependency : Dependencies) {
				if (!InSet.Contains(Dependency) || Blocked.Contains(Dependency)) continue;

				// the holder is the blocked file itself, not an asset between: that file is the one to act on
				const FPjcKept User = Blocked[Current];
				const bool bBetween = User.Cause == EPjcKeptCause::UsedByReadOnly || User.Cause == EPjcKeptCause::UsedByBlocked;
				const EPjcKeptCause Cause = User.IsReadOnly() ? EPjcKeptCause::UsedByReadOnly : EPjcKeptCause::UsedByBlocked;
				Blocked.Add(Dependency, FPjcKept {Cause, bBetween ? User.Holder : Current.ToString()});
				Stack.Add(Dependency);
			}
		}
		AssetsUnused.RemoveAll([&Blocked](const FAssetData& Asset) {
			return Blocked.Contains(Asset.PackageName);
		});
		for (const auto& Pair : Blocked) {
			const TCHAR* What = Pair.Value.IsReadOnly() ? TEXT("read-only") : TEXT("revision control");
			UE_LOG(LogProjectCleaner, Warning, TEXT("Delete failed, %s: %s (%s)"), What, *Pair.Key.ToString(), *Pair.Value.GetLogText());
			LastCleanupKept.Add(Pair.Key, Pair.Value);
		}
	}

	constexpr int32 BucketSize = PjcConstants::BucketSize;
	const TArray<FAssetData> AssetsToDelete = AssetsUnused;
	// the caller shows the progress: the engine opens no progress window while one counts as open
	const TGuardValue<bool> EngineWindows {GIsSlowTask, GIsSlowTask || Progress != nullptr};
	TSet<FName> PackagesUnused;
	for (const auto& Asset : AssetsUnused) {
		PackagesUnused.Add(Asset.PackageName);
	}
	const int32 NumAssetsTotal = Assets.Num();
	int32 NumAssetsDeleted = 0;

	// an unreferenced redirector to an asset that goes would be left broken and hold that asset: it goes first.
	// Redirectors are no unused assets, only this and fixing remove them
	TArray<FAssetData> RedirectorsStale;
	GetRedirectorsStale(PackagesUnused, RedirectorsStale);
	if (RedirectorsStale.Num() > 0) {
		FPjcRedirectorFixOptions Options;
		Options.bCheckNeeded = false;
		const FPjcRedirectorFixResult Fixed = FixRedirectorsWithReport(RedirectorsStale, false, Options);
		UE_LOG(LogProjectCleaner, Display, TEXT("Deleted %d redirector(s) to deleted assets"), Fixed.Deleted.Num());
	}

	// Engine asks before loading many assets (UE 5.4+). In commandlets and unattended runs nobody can answer,
	// default answer cancels loading and deletion aborts. Users can skip it too, they already confirmed deletion (#60).
	UContentBrowserSettings* ContentBrowserSettings = GetMutableDefault<UContentBrowserSettings>();
	const int32 NumObjectsToLoadBeforeWarning = ContentBrowserSettings->NumObjectsToLoadBeforeWarning;
	if (IsRunningCommandlet() || FApp::IsUnattended() || GetDefault<UPjcEditorSettings>()->bSkipAssetLoadWarning) {
		ContentBrowserSettings->NumObjectsToLoadBeforeWarning = MAX_int32;
	}
	ON_SCOPE_EXIT {
		ContentBrowserSettings->NumObjectsToLoadBeforeWarning = NumObjectsToLoadBeforeWarning;
	};

	TArray<FAssetData> Bucket;
	TArray<UObject*> LoadedAssets;
	LoadedAssets.Reserve(BucketSize);
	Bucket.Reserve(BucketSize);

	// Assets must be loaded first when deleting, which can cause a lot of unnecessary shader compilation work.
	// Therefore, we disable shader compilation during this stage for faster deletion and then enable it afterward.
	ShaderCompilationDisable();

	FScopedSlowTask SlowTask(
		AssetsUnused.Num(), FText::FromString(TEXT("Deleting unused assets\u2026")), bShowSlowTask && GIsEditor && !IsRunningCommandlet()
	);
	SlowTask.MakeDialog(false, false);

	bool bErrors = false;
	int32 NumProgress = 0;
	// what the batches tried: after a stop only these are looked at
	TArray<FAssetData> AssetsTried;
	// the user stopped the loading of a batch: this batch and the rest were not tried
	bool bLoadCanceled = false;

	while (AssetsUnused.Num() > 0) {
		const int32 NumTriedBefore = NumAssetsTotal - AssetsUnused.Num();
		const bool bCanSplit = BucketFill(AssetsUnused, Bucket, BucketSize);

		if (Bucket.Num() == 0) {
			break;
		}

		TFunction<bool(int32, const FString&)> OnLoad;
		if (Progress && Progress->OnLoad) {
			OnLoad = [Progress, NumTriedBefore, NumAssetsTotal](const int32 NumLoaded, const FString& Current) {
				Progress->OnLoad(NumTriedBefore + NumLoaded, NumAssetsTotal, Current);
				return !Progress->bStopRequested;
			};
		}
		TArray<FAssetData> Rest;
		const bool bPrepared = BucketPrepare(Bucket, bCanSplit, Rest, LoadedAssets, bLoadCanceled, OnLoad);
		// first in the next batch: what references them went before them
		AssetsUnused.Insert(Rest, 0);
		if (bLoadCanceled && Progress && Progress->bStopRequested) {
			// a stop, no error: nothing of this batch was deleted
			bLoadCanceled = false;
			Progress->bStopped = true;
			Bucket.Reset();
			LoadedAssets.Reset();
			break;
		}
		if (!bPrepared) {
			bErrors = true;
			if (bLoadCanceled) {
				UE_LOG(LogProjectCleaner, Warning, TEXT("Loading was canceled. The other assets are not deleted."));
				break;
			}
			// the ones that did not load stay with their reason, the others go
			UE_LOG(LogProjectCleaner, Warning, TEXT("Some assets did not load. They are not deleted."));
		}
		AssetsTried.Append(Bucket);

		if (LoadedAssets.Num() > 0) NumAssetsDeleted += BucketDelete(LoadedAssets);
		// the ones folder labels list go with their batch, so their memory is free before the next one loads
		NumAssetsDeleted += DeleteAssetsReferencedByFolderLabels(Bucket);
		const FString DeletedText = PjcFormat::Count(NumAssetsDeleted);
		const FString ProgressMsg = FString::Printf(TEXT("Deleted %s of %s"), *DeletedText, *PjcFormat::Plural(NumAssetsTotal, TEXT("asset")));
		const int32 ProgressWork = FMath::Min(Bucket.Num(), NumAssetsTotal - NumProgress);
		NumProgress += ProgressWork;
		SlowTask.EnterProgressFrame(ProgressWork, FText::FromString(ProgressMsg));

		if (Progress) {
			// assets taken off the list, each once
			Progress->NumTried = NumAssetsTotal - AssetsUnused.Num();
			if (Progress->OnBatch) {
				Progress->OnBatch(Progress->NumTried, NumAssetsTotal, Bucket.Last().AssetName.ToString());
			}
			if (Progress->bStopRequested && AssetsUnused.Num() > 0) {
				Progress->bStopped = true;
				Bucket.Reset();
				LoadedAssets.Reset();
				break;
			}
		}

		Bucket.Reset();
		LoadedAssets.Reset();
	}

	// stopped: what was not tried stays as it is
	const TArray<FAssetData> AssetsDone = bLoadCanceled || (Progress && Progress->bStopped) ? AssetsTried : AssetsToDelete;

	// packages left empty by this deletion only: registry "empty" list also holds packages of other loaded assets
	const TSet<FName> EmptyPackages = PjcShim::GetCachedEmptyPackages();
	TArray<UPackage*> AssetPackages;
	for (const auto& Asset : AssetsDone) {
		if (!EmptyPackages.Contains(Asset.PackageName)) continue;

		UPackage* Package = FindPackage(nullptr, *Asset.PackageName.ToString());
		if (Package && Package->IsValidLowLevel()) {
			AssetPackages.AddUnique(Package);
		}
	}

	if (AssetPackages.Num() > 0) {
		ObjectTools::CleanupAfterSuccessfulDelete(AssetPackages);
	}

	// what the batches left can go now that the others are gone. A stop is a stop here too
	const auto IsStopped = [Progress, bLoadCanceled]() {
		if (Progress && Progress->OnLeft) Progress->OnLeft();
		return bLoadCanceled || (Progress && Progress->bStopRequested);
	};
	if (!IsStopped()) DeleteAssetsReferencedByFolderLabels(AssetsDone);
	if (!IsStopped()) DeleteAssetsHeldByEachOther(AssetsDone, Progress);

	ShaderCompilationEnable();

	// assets can be deleted together with other assets, so count what is really gone
	TArray<UObject*> AssetsRemaining;
	int32 NumNotLoaded = 0;
	for (const auto& Asset : AssetsDone) {
		if (!FPackageName::DoesPackageExist(Asset.PackageName.ToString())) continue;

		if (UObject* Object = FindObject<UObject>(nullptr, *PjcShim::GetObjectPathString(Asset))) {
			AssetsRemaining.Add(Object);
		}
		else {
			UE_LOG(LogProjectCleaner, Warning, TEXT("Delete failed: %s"), *PjcShim::GetObjectPathString(Asset));
			LastCleanupKept.Add(Asset.PackageName, FPjcKept {EPjcKeptCause::LoadFailed});
			++NumNotLoaded;
		}
	}

	if (bLoadCanceled) {
		TSet<FName> Tried;
		for (const auto& Asset : AssetsTried) {
			Tried.Add(Asset.PackageName);
		}
		for (const auto& Asset : AssetsToDelete) {
			if (Tried.Contains(Asset.PackageName) || !FPackageName::DoesPackageExist(Asset.PackageName.ToString())) continue;

			LastCleanupKept.Add(Asset.PackageName, FPjcKept {EPjcKeptCause::NotTried});
		}
	}

	// tell who keeps each of them, a live reference means something uses it even when no saved asset does
	TMap<FString, FString> Holders;
	TArray<UObject*> HeldByEachOther = AssetsRemaining;
	RemoveAssetsHeldOutside(HeldByEachOther, &Holders);
	const bool bStopped = Progress && Progress->bStopRequested;
	if (bStopped && AssetsRemaining.Num() > 0) Progress->bStopped = true;
	for (const UObject* Asset : AssetsRemaining) {
		const FString* Holder = Holders.Find(Asset->GetPathName());
		// after a stop, what nothing holds in memory was not tried to the end
		if (bStopped && !Holder) {
			LastCleanupKept.Add(Asset->GetOutermost()->GetFName(), FPjcKept {EPjcKeptCause::NotTried});
			continue;
		}
		const FPjcKept HeldBy = Holder ? FPjcKept {EPjcKeptCause::InMemory, *Holder} : GetKeptReason(Asset->GetOutermost()->GetFName());
		// the line CI scripts and polygon read: keep its start as it is
		UE_LOG(LogProjectCleaner, Warning, TEXT("Delete failed, still referenced: %s (%s)"), *Asset->GetPathName(), *HeldBy.GetLogText());
		LastCleanupKept.Add(Asset->GetOutermost()->GetFName(), HeldBy);
	}
	int32 NumAssetsRemaining = 0;
	for (const auto& Asset : AssetsDone) {
		NumAssetsRemaining += FPackageName::DoesPackageExist(Asset.PackageName.ToString()) ? 1 : 0;
	}
	NumAssetsDeleted = AssetsDone.Num() - NumAssetsRemaining;

	const FString Msg
		= FString::Printf(TEXT("Deleted %s of %s"), *PjcFormat::Count(NumAssetsDeleted), *PjcFormat::Plural(NumAssetsTotal, TEXT("asset")));
	UE_LOG(LogProjectCleaner, Display, TEXT("%s"), *Msg);

	if (bErrors && !bLoadCanceled) {
		UE_LOG(LogProjectCleaner, Error, TEXT("Some assets could not be deleted. See Output Log."));
	}

	if (bShowEditorNotification && GEditor) {
		if (NumAssetsDeleted == NumAssetsTotal) {
			ShowNotification(Msg, SNotificationItem::CS_Success, 3.0f);
		}
		else {
			ShowNotificationWithOutputLog(Msg, SNotificationItem::CS_Fail, 5.0f);
		}
	}

	// kept on purpose is no failure: something still holds those assets, deleting them would break it
	return !bErrors && NumNotLoaded == 0;
}

int32 UPjcSubsystem::DeleteFiles(const TArray<FString>& Files, TMap<FString, FPjcKept>* OutKept) {
	// revision control records the delete: tracked files are marked for delete, added or checked out ones reverted first
	TArray<FString> ToDisk;
	TArray<FString> ToMarkForDelete;
	TArray<FString> ToRevert;
	TArray<FString> ToRevertThenDisk;
	ISourceControlModule& RevisionControl = ISourceControlModule::Get();
	const auto Keep = [OutKept](const FString& File, const FPjcKept& Why) {
		UE_LOG(LogProjectCleaner, Warning, TEXT("Not deleted, revision control: %s (%s)"), *File, *Why.GetLogText());
		if (OutKept) OutKept->Add(File, Why);
	};
	// revision control says nothing about the file: a read-only one can be under its control
	const auto AddUnknown = [&ToDisk, &Keep](const FString& File) {
		if (IFileManager::Get().IsReadOnly(*File)) {
			Keep(File, FPjcKept {EPjcKeptCause::ReadOnly});
		}
		else {
			ToDisk.Add(File);
		}
	};
	if (Files.Num() > 0 && PjcRevisionControlReady()) {
		TMap<FString, FString> FileByFull;
		TArray<FString> Full;
		for (const auto& File : Files) {
			FString Path = FPaths::ConvertRelativePathToFull(File);
			FPaths::NormalizeFilename(Path);
			FileByFull.Add(Path, File);
			Full.Add(Path);
		}
		TArray<FSourceControlStateRef> States;
		RevisionControl.GetProvider().GetState(Full, States, EStateCacheUsage::ForceUpdate);
		TSet<FString> Sorted;
		for (const FSourceControlStateRef& State : States) {
			FString Path = State->GetFilename();
			FPaths::NormalizeFilename(Path);
			const FString* File = FileByFull.Find(Path);
			if (!File) continue;

			Sorted.Add(*File);
			if (State->IsAdded()) {
				ToRevertThenDisk.Add(*File);
			}
			else if (State->IsCheckedOut()) {
				ToRevert.Add(*File);
				ToMarkForDelete.Add(*File);
			}
			else if (!State->IsSourceControlled() || State->IsDeleted()) {
				ToDisk.Add(*File);
			}
			else if (State->CanDelete()) {
				ToMarkForDelete.Add(*File);
			}
			else {
				FPjcKept Why;
				Why.Cause = EPjcKeptCause::Blocked;
				if (State->IsCheckedOutOther(&Why.Holder)) {
					Why.Cause = EPjcKeptCause::CheckedOut;
				}
				else {
					Why.Holder.Reset();
					if (!State->IsCurrent()) Why.Cause = EPjcKeptCause::NotLatest;
				}
				Keep(*File, Why);
			}
		}
		for (const auto& File : Files) {
			if (!Sorted.Contains(File)) AddUnknown(File);
		}
	}
	else if (RevisionControl.IsEnabled()) {
		// no connection to the server
		for (const auto& File : Files) {
			AddUnknown(File);
		}
	}
	else {
		ToDisk = Files;
	}

	if (ToRevert.Num() > 0) USourceControlHelpers::RevertFiles(ToRevert, true);
	if (ToRevertThenDisk.Num() > 0) {
		USourceControlHelpers::RevertFiles(ToRevertThenDisk, true);
		// still marked for add: the revert failed, and this file is the only copy
		for (const auto& File : ToRevertThenDisk) {
			const FString Full = FPaths::ConvertRelativePathToFull(File);
			const FSourceControlStatePtr State = RevisionControl.GetProvider().GetState(Full, EStateCacheUsage::ForceUpdate);
			if (State.IsValid() && State->IsAdded()) {
				Keep(File, FPjcKept {EPjcKeptCause::Blocked});
			}
			else {
				ToDisk.Add(File);
			}
		}
	}
	if (ToMarkForDelete.Num() > 0) {
		// the provider marks the files itself: the engine helper deletes a file from disk even when the server
		// refuses the delete, which leaves a missing file that is not marked for delete
		TArray<FString> Full;
		for (const auto& File : ToMarkForDelete) {
			Full.Add(FPaths::ConvertRelativePathToFull(File));
		}
		ISourceControlProvider& Provider = RevisionControl.GetProvider();
		Provider.Execute(ISourceControlOperation::Create<FDelete>(), Full);
		TArray<FSourceControlStateRef> States;
		Provider.GetState(Full, States, EStateCacheUsage::ForceUpdate);
		for (int32 Index = 0; Index < ToMarkForDelete.Num(); ++Index) {
			if (States.IsValidIndex(Index) && States[Index]->IsDeleted()) {
				ToDisk.Add(ToMarkForDelete[Index]);
			}
			else {
				Keep(ToMarkForDelete[Index], FPjcKept {EPjcKeptCause::Blocked});
			}
		}
	}

	// marked files are gone already; the rest go from disk, read-only ones too
	int32 NumDeleted = 0;
	for (const auto& File : ToDisk) {
		if (FPaths::FileExists(File)) IFileManager::Get().Delete(*File, false, true, true);
		if (!FPaths::FileExists(File)) {
			++NumDeleted;
		}
		else {
			UE_LOG(LogProjectCleaner, Error, TEXT("Failed to delete file: %s"), *File);
		}
	}
	return NumDeleted;
}

bool UPjcSubsystem::DeleteFolder(const FString& Folder) {
	// from the inside out, each folder without its content: a file another program just wrote stops the delete
	TArray<FString> Inside;
	IFileManager::Get().FindFilesRecursive(Inside, *Folder, TEXT("*"), false, true);
	Inside.Sort([](const FString& A, const FString& B) {
		return A.Len() > B.Len();
	});
	Inside.Add(Folder);
	for (const auto& Path : Inside) {
		if (!IFileManager::Get().DeleteDirectory(*Path, false, false)) return false;
	}
	return !IFileManager::Get().DirectoryExists(*Folder);
}

int32 UPjcSubsystem::DeleteFolders(const TArray<FString>& Folders) {
	int32 NumDeleted = 0;
	for (const auto& Folder : Folders) {
		// gone with an empty parent folder deleted before it
		if (!IFileManager::Get().DirectoryExists(*Folder)) {
			++NumDeleted;
			GetModuleAssetRegistry().Get().RemovePath(PathConvertToRelative(Folder));
			continue;
		}
		if (!FolderIsEmpty(Folder) || !DeleteFolder(Folder)) {
			UE_LOG(LogProjectCleaner, Error, TEXT("Failed to delete folder: %s"), *Folder);
			continue;
		}
		++NumDeleted;
		GetModuleAssetRegistry().Get().RemovePath(PathConvertToRelative(Folder));
	}
	return NumDeleted;
}

bool UPjcSubsystem::DeleteFoldersEmpty(const bool bShowSlowTask, const bool bShowEditorNotification) {
	TArray<FString> FoldersEmpty;
	GetFoldersEmpty(FoldersEmpty);

	if (FoldersEmpty.Num() == 0) {
		UE_LOG(LogProjectCleaner, Display, TEXT("No empty folders to delete."));
		return true;
	}

	FScopedSlowTask SlowTaskMain(1.0f, FText::FromString(TEXT("Deleting empty folders\u2026")), bShowSlowTask && GIsEditor && !IsRunningCommandlet());
	SlowTaskMain.MakeDialog(false, false);
	SlowTaskMain.EnterProgressFrame(1.0f);

	FScopedSlowTask SlowTask(FoldersEmpty.Num(), FText::FromString(TEXT(" ")), bShowSlowTask && GIsEditor && !IsRunningCommandlet());
	SlowTask.MakeDialog(false, false);

	bool bErrors = false;

	const int32 NumFoldersTotal = FoldersEmpty.Num();
	int32 NumFoldersDeleted = 0;

	for (const auto& Folder : FoldersEmpty) {
		SlowTask.EnterProgressFrame(1.0f, FText::FromString(Folder));

		if (!DeleteFolder(Folder)) {
			bErrors = true;
			UE_LOG(LogProjectCleaner, Error, TEXT("Failed to delete folder: %s"), *Folder);
			continue;
		}

		++NumFoldersDeleted;

		// if folder deleted successfully, we must remove it from cached AssetRegistry paths also.
		GetModuleAssetRegistry().Get().RemovePath(PathConvertToRelative(Folder));
	}

	const FString DeletedText = PjcFormat::Count(NumFoldersDeleted);
	const FString Msg = FString::Printf(TEXT("Deleted %s of %s empty folders"), *DeletedText, *PjcFormat::Count(NumFoldersTotal));
	UE_LOG(LogProjectCleaner, Display, TEXT("%s"), *Msg);

	if (bErrors) {
		UE_LOG(LogProjectCleaner, Error, TEXT("Some folders could not be deleted. See Output Log"));
	}

	if (bShowEditorNotification && GEditor) {
		if (NumFoldersDeleted == NumFoldersTotal) {
			ShowNotification(Msg, SNotificationItem::CS_Success, 3.0f);
		}
		else {
			ShowNotificationWithOutputLog(Msg, SNotificationItem::CS_Fail, 5.0f);
		}
	}

	return !bErrors;
}

bool UPjcSubsystem::DeleteFilesExternal(const bool bShowSlowTask, const bool bShowEditorNotification) {
	TArray<FString> FilesExternalFiltered;
	GetFilesExternalFiltered(FilesExternalFiltered);

	if (FilesExternalFiltered.Num() == 0) {
		UE_LOG(LogProjectCleaner, Display, TEXT("No external files to delete."));
		return true;
	}

	FScopedSlowTask SlowTask(
		FilesExternalFiltered.Num(), FText::FromString(TEXT("Deleting external files\u2026")), bShowSlowTask && GIsEditor && !IsRunningCommandlet()
	);
	SlowTask.MakeDialog(false, false);

	bool bErrors = false;

	const int32 NumFilesTotal = FilesExternalFiltered.Num();
	int32 NumFilesDeleted = 0;

	// files revision control keeps count as done: nothing failed, they wait for the checkout or the latest
	SlowTask.EnterProgressFrame(static_cast<float>(NumFilesTotal));
	TMap<FString, FPjcKept> Kept;
	NumFilesDeleted = DeleteFiles(FilesExternalFiltered, &Kept);
	bErrors = NumFilesDeleted + Kept.Num() < NumFilesTotal;

	const FString DeletedText = PjcFormat::Count(NumFilesDeleted);
	FString Msg = FString::Printf(TEXT("Deleted %s of %s external files"), *DeletedText, *PjcFormat::Count(NumFilesTotal));
	if (Kept.Num() > 0) Msg += FString::Printf(TEXT(", %s kept by version control"), *PjcFormat::Count(Kept.Num()));
	UE_LOG(LogProjectCleaner, Display, TEXT("%s"), *Msg);

	if (bErrors) {
		UE_LOG(LogProjectCleaner, Error, TEXT("Some files could not be deleted. See Output Log"));
	}

	if (bShowEditorNotification && GEditor) {
		if (NumFilesDeleted == NumFilesTotal) {
			ShowNotification(Msg, SNotificationItem::CS_Success, 3.0f);
		}
		else {
			ShowNotificationWithOutputLog(Msg, SNotificationItem::CS_Fail, 5.0f);
		}
	}

	return !bErrors;
}

bool UPjcSubsystem::DeleteFilesCorrupted(const bool bShowSlowTask, const bool bShowEditorNotification) {
	if (GetModuleAssetRegistry().Get().IsLoadingAssets()) {
		UE_LOG(LogProjectCleaner, Warning, TEXT("Cannot delete corrupted files while Asset Registry is loading."));
		return false;
	}

	TArray<FString> FilesCorrupted;
	GetFilesCorrupted(FilesCorrupted);

	if (FilesCorrupted.Num() == 0) {
		UE_LOG(LogProjectCleaner, Display, TEXT("No corrupted files to delete."));
		return true;
	}

	FScopedSlowTask SlowTask(
		FilesCorrupted.Num(), FText::FromString(TEXT("Deleting corrupted asset files\u2026")), bShowSlowTask && GIsEditor && !IsRunningCommandlet()
	);
	SlowTask.MakeDialog(false, false);

	bool bErrors = false;

	const int32 NumFilesTotal = FilesCorrupted.Num();
	int32 NumFilesDeleted = 0;

	// files revision control keeps count as done: nothing failed, they wait for the checkout or the latest
	SlowTask.EnterProgressFrame(static_cast<float>(NumFilesTotal));
	TMap<FString, FPjcKept> Kept;
	NumFilesDeleted = DeleteFiles(FilesCorrupted, &Kept);
	bErrors = NumFilesDeleted + Kept.Num() < NumFilesTotal;

	const FString DeletedText = PjcFormat::Count(NumFilesDeleted);
	FString Msg = FString::Printf(TEXT("Deleted %s of %s corrupted files"), *DeletedText, *PjcFormat::Count(NumFilesTotal));
	if (Kept.Num() > 0) Msg += FString::Printf(TEXT(", %s kept by version control"), *PjcFormat::Count(Kept.Num()));
	UE_LOG(LogProjectCleaner, Display, TEXT("%s"), *Msg);

	if (bErrors) {
		UE_LOG(LogProjectCleaner, Error, TEXT("Some files could not be deleted. See Output Log"));
	}

	if (bShowEditorNotification && GEditor) {
		if (NumFilesDeleted == NumFilesTotal) {
			ShowNotification(Msg, SNotificationItem::CS_Success, 3.0f);
		}
		else {
			ShowNotificationWithOutputLog(Msg, SNotificationItem::CS_Fail, 5.0f);
		}
	}

	return !bErrors;
}

void UPjcSubsystem::GetProjectRedirectors(TArray<FAssetData>& Redirectors) {
	FARFilter Filter;
	Filter.bRecursivePaths = true;
	for (const auto& RootPath : GetProjectRootPaths()) {
		Filter.PackagePaths.Emplace(FName {*RootPath});
	}
	PjcShim::AddFilterClass(Filter, UObjectRedirector::StaticClass());

	Redirectors.Reset();
	IAssetRegistry& AssetRegistry = GetModuleAssetRegistry().Get();
	AssetRegistry.GetAssets(Filter, Redirectors);
	PjcShim::RemoveAllSwapArray(Redirectors, [](const FAssetData& Redirector) {
		return PathIsLeftOut(Redirector.PackagePath.ToString());
	});

	// a redirector next to a real asset (e.g. of a renamed Director Blueprint inside a Level Sequence) is part of that
	// asset: fixing cannot delete it, only resaving that asset does
	const FName RedirectorClass = PjcShim::GetClassName(UObjectRedirector::StaticClass());
	TMap<FName, bool> PackagesRedirectorOnly;
	TArray<FAssetData> PackageAssets;
	for (const auto& Redirector : Redirectors) {
		if (PackagesRedirectorOnly.Contains(Redirector.PackageName)) continue;

		PackageAssets.Reset();
		AssetRegistry.GetAssetsByPackageName(Redirector.PackageName, PackageAssets);
		const bool bHasOtherAsset = PackageAssets.ContainsByPredicate([&RedirectorClass](const FAssetData& Asset) {
			return PjcShim::GetAssetClassName(Asset) != RedirectorClass;
		});
		PackagesRedirectorOnly.Add(Redirector.PackageName, !bHasOtherAsset);
	}
	Redirectors.RemoveAll([&PackagesRedirectorOnly](const FAssetData& Redirector) {
		return !PackagesRedirectorOnly.FindRef(Redirector.PackageName);
	});
}

void UPjcSubsystem::GetRedirectorsStale(const TSet<FName>& PackagesDeleted, TArray<FAssetData>& Redirectors) {
	GetProjectRedirectors(Redirectors);

	// the package each redirector points to
	IAssetRegistry& AssetRegistry = GetModuleAssetRegistry().Get();
	TMap<FName, FName> TargetOf;
	TArray<FName> Links;
	for (const auto& Redirector : Redirectors) {
		Links.Reset();
		AssetRegistry.GetDependencies(Redirector.PackageName, Links);
		Links.Sort(FNameLexicalLess {});
		for (const FName Dependency : Links) {
			if (Dependency.ToString().StartsWith(TEXT("/Script/")) || Dependency == Redirector.PackageName) continue;

			TargetOf.Add(Redirector.PackageName, Dependency);
			break;
		}
	}

	// candidates: the chain ends at a deleted package (redirector to redirector to asset)
	TSet<FName> Stale;
	for (const auto& Pair : TargetOf) {
		FName End = Pair.Value;
		for (int32 Step = 0; Step < 64 && TargetOf.Contains(End); ++Step) {
			End = TargetOf[End];
		}
		if (PackagesDeleted.Contains(End)) {
			Stale.Add(Pair.Key);
		}
	}
	// a candidate something staying still points through stays, until nothing changes: only deleted packages and other
	// stale redirectors may use one (redirectors used only by unused assets, chains)
	for (bool bChanged = true; bChanged;) {
		bChanged = false;
		for (const FName Package : Stale.Array()) {
			Links.Reset();
			AssetRegistry.GetReferencers(Package, Links);
			const bool bUsed = Links.ContainsByPredicate([&](const FName Referencer) {
				return !PackagesDeleted.Contains(Referencer) && !Stale.Contains(Referencer);
			});
			if (bUsed) {
				Stale.Remove(Package);
				bChanged = true;
			}
		}
	}
	Redirectors.RemoveAll([&Stale](const FAssetData& Redirector) {
		return !Stale.Contains(Redirector.PackageName);
	});
}

void UPjcSubsystem::AddLocalizedRedirectors(TArray<FAssetData>& Redirectors) {
	// "/Game/L10N/fr/UI/Old" is the French copy of "/Game/UI/Old"
	TSet<FName> Sources;
	for (const auto& Redirector : Redirectors) {
		Sources.Add(Redirector.PackageName);
	}
	TArray<FAssetData> All;
	GetProjectRedirectors(All);
	for (const auto& Redirector : All) {
		const FString Path = Redirector.PackageName.ToString();
		const int32 L10N = Path.Find(TEXT("/L10N/"), ESearchCase::IgnoreCase);
		if (L10N == INDEX_NONE || Sources.Contains(Redirector.PackageName)) continue;

		const int32 CultureEnd = Path.Find(TEXT("/"), ESearchCase::CaseSensitive, ESearchDir::FromStart, L10N + 6);
		if (CultureEnd == INDEX_NONE) continue;

		const FName Source {*(Path.Left(L10N) + Path.Mid(CultureEnd))};
		if (Sources.Contains(Source)) {
			Redirectors.Add(Redirector);
		}
	}
}

void UPjcSubsystem::GetRedirectorsNeededOutside(
	const TArray<FAssetData>& Redirectors,
	TMap<FName, FString>& OutNamedInFiles,
	TMap<FName, FString>& OutUsedOutside
) {
	OutNamedInFiles.Reset();
	OutUsedOutside.Reset();
	TSet<FName> Packages;
	for (const auto& Redirector : Redirectors) {
		Packages.Add(Redirector.PackageName);
	}
	if (Packages.Num() == 0) return;

	// files that name the old path: C++, Python, config
	{
		FPjcScanCacheScope ScanCacheScope;
		TArray<FAssetData> AssetsIndirect;
		TArray<FPjcAssetIndirectInfo> AssetsIndirectInfos;
		GetAssetsIndirect(AssetsIndirect, AssetsIndirectInfos, false);
		const FString ProjectDir = PathNormalize(FPaths::ConvertRelativePathToFull(FPaths::ProjectDir())) + TEXT("/");
		for (const auto& Info : AssetsIndirectInfos) {
			if (!Packages.Contains(Info.Asset.PackageName) || OutNamedInFiles.Contains(Info.Asset.PackageName)) continue;

			FString File = PathNormalize(Info.FilePath);
			FPaths::MakePathRelativeTo(File, *ProjectDir);
			OutNamedInFiles.Add(Info.Asset.PackageName, FString::Printf(TEXT("Named in %s, line %d"), *File, Info.FileNum));
		}
	}

	// content the scan leaves out: engine, other plugins, Developers folders
	IAssetRegistry& AssetRegistry = GetModuleAssetRegistry().Get();
	TArray<FName> Referencers;
	for (const FName Package : Packages) {
		Referencers.Reset();
		AssetRegistry.GetReferencers(Package, Referencers);
		const FName* Outside = Referencers.FindByPredicate([&Packages](const FName Referencer) {
			return !Packages.Contains(Referencer) && !Referencer.ToString().StartsWith(TEXT("/Script/"))
				&& !PathIsInsideProject(Referencer.ToString());
		});
		if (Outside) {
			OutUsedOutside.Add(Package, FString::Printf(TEXT("Used by %s, not scanned"), *Outside->ToString()));
		}
	}
#if ENGINE_MAJOR_VERSION < 5
	// UE 4.27: a level's actor files are not in the asset registry, fixing cannot find and resave them
	TSet<FName> ActorFileDependencies;
	GetExternalActorsDependencies(ActorFileDependencies);
	for (const FName Package : Packages) {
		if (ActorFileDependencies.Contains(Package) && !OutUsedOutside.Contains(Package)) {
			OutUsedOutside.Add(Package, TEXT("Placed in a level by its actor files, which UE 4.27 cannot resave here"));
		}
	}
#endif
}

bool UPjcSubsystem::AddCoreRedirects(const TArray<UObjectRedirector*>& Redirectors, int32& OutNum) {
	OutNum = 0;
	// the old package, the old object (when renamed) and a Blueprint's old class name resolve to the new ones
	TArray<FString> Lines;
	TArray<FCoreRedirect> Redirects;
	int32 NumRedirected = 0;
	for (const UObjectRedirector* Redirector : Redirectors) {
		const UObject* Destination = GetFinalDestination(Redirector);
		if (!Destination) continue;

		const FString OldPackage = Redirector->GetOutermost()->GetName();
		const FString NewPackage = Destination->GetOutermost()->GetName();
		const FString OldObject = Redirector->GetPathName();
		const FString NewObject = Destination->GetPathName();
		const int32 Before = Lines.Num();
		if (OldPackage != NewPackage) {
			Lines.Add(FString::Printf(TEXT("+PackageRedirects=(OldName=\"%s\",NewName=\"%s\")"), *OldPackage, *NewPackage));
			Redirects.Emplace(ECoreRedirectFlags::Type_Package, OldPackage, NewPackage);
		}
		if (OldObject != NewObject) {
			Lines.Add(FString::Printf(TEXT("+ObjectRedirects=(OldName=\"%s\",NewName=\"%s\")"), *OldObject, *NewObject));
			Redirects.Emplace(ECoreRedirectFlags::Type_Object, OldObject, NewObject);
			if (Cast<UBlueprint>(Destination)) {
				Lines.Add(FString::Printf(TEXT("+ClassRedirects=(OldName=\"%s_C\",NewName=\"%s_C\")"), *OldObject, *NewObject));
				Redirects.Emplace(ECoreRedirectFlags::Type_Class, OldObject + TEXT("_C"), NewObject + TEXT("_C"));
			}
		}
		NumRedirected += Lines.Num() > Before ? 1 : 0;
	}
	if (Lines.Num() == 0) return true;

	// Config/DefaultEngine.ini, in its [CoreRedirects] section (made when missing), lines already there not again
	const FString File = FPaths::ConvertRelativePathToFull(FPaths::ProjectConfigDir() / TEXT("DefaultEngine.ini"));
	if (ISourceControlModule::Get().IsEnabled()) {
		USourceControlHelpers::CheckOutOrAddFile(File);
	}
	if (IFileManager::Get().IsReadOnly(*File)) {
		FPlatformFileManager::Get().GetPlatformFile().SetReadOnly(*File, false);
	}
	TArray<FString> Text;
	FFileHelper::LoadFileToStringArray(Text, *File);
	Lines.RemoveAll([&Text](const FString& Line) {
		return Text.Contains(Line);
	});
	if (Lines.Num() > 0) {
		const int32 Section = Text.IndexOfByPredicate([](const FString& Line) {
			return Line.TrimStartAndEnd().Equals(TEXT("[CoreRedirects]"), ESearchCase::IgnoreCase);
		});
		if (Section == INDEX_NONE) {
			if (Text.Num() > 0 && !Text.Last().TrimStartAndEnd().IsEmpty()) {
				Text.Add(FString {});
			}
			Text.Add(TEXT("[CoreRedirects]"));
			Text.Append(Lines);
		}
		else {
			int32 End = Section + 1;
			while (End < Text.Num() && !Text[End].TrimStart().StartsWith(TEXT("["))) {
				++End;
			}
			while (End > Section + 1 && Text[End - 1].TrimStartAndEnd().IsEmpty()) {
				--End;
			}
			Text.Insert(Lines, End);
		}
		if (!FFileHelper::SaveStringArrayToFile(Text, *File)) {
			UE_LOG(LogProjectCleaner, Error, TEXT("Could not write redirects to %s"), *File);
			return false;
		}
	}
	// this session too: the old paths resolve without a restart
	FCoreRedirects::AddRedirectList(Redirects, TEXT("ProjectCleaner"));
	UE_LOG(LogProjectCleaner, Display, TEXT("Added redirects for %d redirector(s) to %s"), NumRedirected, *File);
	OutNum = NumRedirected;
	return true;
}

FString UPjcSubsystem::RepointRedirector(const FAssetData& Redirector, const FAssetData& Target) {
	UObjectRedirector* Object = Cast<UObjectRedirector>(Redirector.GetAsset());
	if (!Object) return TEXT("Loading the redirector failed");
	UObject* TargetObject = Target.GetAsset();
	if (!TargetObject || Cast<UObjectRedirector>(TargetObject)) return TEXT("Loading the asset failed");

	UPackage* Package = Object->GetOutermost();
	FString Filename;
	if (!PjcShim::DoesPackageExist(Package->GetName(), &Filename)) return TEXT("The redirector has no file");
	Filename = FPaths::ConvertRelativePathToFull(Filename);
	if (ISourceControlModule::Get().IsEnabled()) {
		FEditorFileUtils::CheckoutPackages({Package}, nullptr, false);
	}
	if (IFileManager::Get().IsReadOnly(*Filename)) return TEXT("File is read-only");

	Object->DestinationObject = TargetObject;
	Package->MarkPackageDirty();
	if (!UEditorLoadingAndSavingUtils::SavePackages({Package}, false)) return TEXT("Saving failed");
	IAssetRegistry& AssetRegistry = GetModuleAssetRegistry().Get();
	AssetRegistry.ScanFilesSynchronous({Filename}, true);
	PjcShim::RegisterRedirection(Object, TargetObject->GetPathName());

	// loaded assets that use it hold the empty reference they loaded: loaded again, they find the new asset
	TArray<FName> Referencers;
	AssetRegistry.GetReferencers(Package->GetFName(), Referencers);
	TArray<UPackage*> Loaded;
	for (const FName Referencer : Referencers) {
		if (UPackage* User = FindPackage(nullptr, *Referencer.ToString())) {
			Loaded.Add(User);
		}
	}
	FText Error;
	if (Loaded.Num() > 0 && !UPackageTools::ReloadPackages(Loaded, Error, EReloadPackagesInteractionMode::AssumePositive)) {
		return Error.IsEmpty() ? FString {TEXT("Loading the assets that use it failed")} : Error.ToString();
	}
	return FString {};
}

UClass* UPjcSubsystem::GetRedirectorTargetClass(const FAssetData& Redirector) {
	// the import of its target keeps the class the target had
	const UObject* Object = Redirector.GetAsset();
	FLinkerLoad* Linker = Object ? FLinkerLoad::FindExistingLinkerForPackage(Object->GetOutermost()) : nullptr;
	if (!Linker) return nullptr;

	for (const FObjectImport& Import : Linker->ImportMap) {
		if (!Import.OuterIndex.IsImport()) continue;

		const FObjectImport& Outer = Linker->Imp(Import.OuterIndex);
		if (Outer.ClassName != NAME_Package || Outer.ObjectName.ToString().StartsWith(TEXT("/Script/"))) continue;

		const FString ClassPath = Import.ClassPackage.ToString() + TEXT(".") + Import.ClassName.ToString();
		if (UClass* Class = FSoftClassPath {ClassPath}.ResolveClass()) return Class;
	}
	return nullptr;
}

namespace
{
	// Perforce gives "user @ stream" for each user, the stream is empty outside streams
	FString PjcUserNames(const FString& Who) {
		TArray<FString> Users;
		Who.ParseIntoArray(Users, TEXT(","), true);
		for (FString& User : Users) {
			User.TrimStartAndEndInline();
			User.RemoveFromEnd(TEXT("@"));
			User.TrimEndInline();
		}
		return FString::Join(Users, TEXT(", "));
	}
}	// namespace

void UPjcSubsystem::GetRevisionControlBlocks(const TArray<FName>& Packages, TMap<FName, FPjcKept>& OutBlocked, const bool bForSave) {
	OutBlocked.Reset();
	const bool bReady = PjcRevisionControlReady();
	if (Packages.Num() == 0 || (bForSave && !bReady)) return;

	TArray<FString> Files;
	TMap<FString, FName> PackageByFile;
	for (const FName Package : Packages) {
		FString Filename;
		if (!PjcShim::DoesPackageExist(Package.ToString(), &Filename)) continue;

		Filename = FPaths::ConvertRelativePathToFull(Filename);
		FPaths::NormalizeFilename(Filename);
		Files.Add(Filename);
		PackageByFile.Add(Filename, Package);
	}
	if (Files.Num() == 0) return;

	// the same test the engine runs before each delete, in one request
	TArray<FSourceControlStateRef> States;
	if (bReady) ISourceControlModule::Get().GetProvider().GetState(Files, States, EStateCacheUsage::ForceUpdate);
	TSet<FString> Controlled;
	for (const FSourceControlStateRef& State : States) {
		// the engine's own tests (FSourceControlModule::OnAssetsCanDelete, the checkout before a save), so every provider is covered
		if (!State->IsSourceControlled()) continue;

		FString Filename = State->GetFilename();
		FPaths::NormalizeFilename(Filename);
		Controlled.Add(Filename);
		if (bForSave ? State->CanEdit() || State->CanCheckout() : State->CanDelete()) continue;

		const FName* Package = PackageByFile.Find(Filename);
		if (!Package) continue;

		FString Who;
		if (State->IsCheckedOutOther(&Who)) {
			OutBlocked.Add(*Package, FPjcKept {EPjcKeptCause::CheckedOut, PjcUserNames(Who)});
		}
		else {
			OutBlocked.Add(*Package, FPjcKept {State->IsCurrent() ? EPjcKeptCause::Blocked : EPjcKeptCause::NotLatest});
		}
	}
	if (bForSave) return;

	for (const auto& Pair : PackageByFile) {
		if (!Controlled.Contains(Pair.Key) && IFileManager::Get().IsReadOnly(*Pair.Key)) {
			OutBlocked.Add(Pair.Value, FPjcKept {EPjcKeptCause::ReadOnly});
		}
	}
}

FString UPjcSubsystem::GetRedirectorDeleteBlock(const FName Package, FString& OutHint) {
	if (!ISourceControlModule::Get().IsEnabled()) return FString {};

	FString Filename;
	if (!PjcShim::DoesPackageExist(Package.ToString(), &Filename)) return FString {};

	ISourceControlProvider& Provider = ISourceControlModule::Get().GetProvider();
	const FSourceControlStatePtr State = Provider.GetState(FPaths::ConvertRelativePathToFull(Filename), EStateCacheUsage::ForceUpdate);
	if (!State.IsValid()) return FString {};
	FString Who;
	FPjcKept Kept;
	if (State->IsCheckedOutOther(&Who)) {
		Kept = FPjcKept {EPjcKeptCause::CheckedOut, PjcUserNames(Who)};
	}
	else if (State->IsSourceControlled() && !State->IsCurrent()) {
		Kept = FPjcKept {EPjcKeptCause::NotLatest};
	}
	else {
		return FString {};
	}
	OutHint = Kept.GetToDo();
	return Kept.GetText();
}

FString UPjcSubsystem::GetCaseMismatch(const FName Package) {
	// the file is there, but its name differs in letter case from the package (a case-only rename): it does not load
	const FString Expected = FPackageName::LongPackageNameToFilename(Package.ToString(), FPackageName::GetAssetPackageExtension());
	const FString Directory = FPaths::GetPath(Expected);
	TArray<FString> Files;
	IFileManager::Get().FindFiles(Files, *Directory, *FPackageName::GetAssetPackageExtension());
	const FString Wanted = FPaths::GetCleanFilename(Expected);
	for (const auto& File : Files) {
		if (File.Equals(Wanted, ESearchCase::IgnoreCase) && !File.Equals(Wanted, ESearchCase::CaseSensitive)) {
			return FString::Printf(TEXT("Its file is named %s on disk"), *File);
		}
	}
	return FString {};
}

void UPjcSubsystem::GetPackagesRedirector(TSet<FName>& Packages) {
	TArray<FAssetData> Redirectors;
	GetProjectRedirectors(Redirectors);

	Packages.Reset();
	for (const auto& Redirector : Redirectors) {
		Packages.Add(Redirector.PackageName);
	}
}

bool UPjcSubsystem::ProjectHasRedirectors() {
	TArray<FAssetData> Redirectors;
	GetProjectRedirectors(Redirectors);

	return Redirectors.Num() > 0;
}

void UPjcSubsystem::FixProjectRedirectors(const TArray<FAssetData>& Redirectors, const bool bShowSlowTask) {
	if (Redirectors.Num() == 0) return;

	// same fix as Issues: keeps what files or content outside the scan still need
	const FPjcRedirectorFixResult Result = FixRedirectorsWithReport(Redirectors, bShowSlowTask);
	for (const auto& Pair : Result.Kept) {
		const FString* Hint = Result.KeptHints.Find(Pair.Key);
		UE_LOG(LogProjectCleaner, Warning, TEXT("Redirector %s kept: %s. %s"), *Pair.Key.ToString(), *Pair.Value, Hint ? **Hint : TEXT(""));
	}
}

FPjcRedirectorFixResult
UPjcSubsystem::FixRedirectorsWithReport(const TArray<FAssetData>& InRedirectors, const bool bShowSlowTask, const FPjcRedirectorFixOptions& Options) {
	FPjcRedirectorFixResult Result;
	IAssetRegistry& AssetRegistry = GetModuleAssetRegistry().Get();
	const auto Keep = [&Result](const FName Package, const FString& Why, const FString& Hint) {
		Result.Kept.Add(Package, Why);
		Result.KeptHints.Add(Package, Hint);
	};

	// every referencer must be known before a redirector goes
	if (AssetRegistry.IsLoadingAssets()) {
		for (const auto& Redirector : InRedirectors) {
			Keep(Redirector.PackageName, TEXT("Assets are still loading"), TEXT("Wait, then fix again"));
		}
		return Result;
	}

	// localized copies (L10N) go with their redirector
	TArray<FAssetData> Redirectors = InRedirectors;
	AddLocalizedRedirectors(Redirectors);

	// what still needs the old path stays: files that name it, unless a redirect keeps it working, and
	// content the scan leaves out, which fixing cannot resave
	TSet<FName> Redirected;
	if (Options.bCheckNeeded) {
		TMap<FName, FString> NamedInFiles;
		TMap<FName, FString> UsedOutside;
		GetRedirectorsNeededOutside(Redirectors, NamedInFiles, UsedOutside);
		Redirectors.RemoveAll([&](const FAssetData& Redirector) {
			if (const FString* Why = UsedOutside.Find(Redirector.PackageName)) {
				Keep(Redirector.PackageName, *Why, TEXT("This content cannot be resaved. Keep the redirector or include the content in the scan"));
				return true;
			}
			if (const FString* Why = NamedInFiles.Find(Redirector.PackageName)) {
				if (Options.bAddRedirects) {
					Redirected.Add(Redirector.PackageName);
					return false;
				}
				Keep(Redirector.PackageName, *Why, TEXT("Deleting it breaks this file. Turn on the redirect option and fix again"));
				return true;
			}
			return false;
		});
	}

	FScopedSlowTask SlowTask {3.0f, FText::FromString(TEXT("Fixing redirectors\u2026")), bShowSlowTask && GIsEditor && !IsRunningCommandlet()};
	SlowTask.MakeDialog(false, false);
	SlowTask.EnterProgressFrame(1.0f, FText::FromString(TEXT("Loading redirectors")));

	TArray<UObjectRedirector*> RedirectorObjects;
	for (const auto& Redirector : Redirectors) {
		if (UObjectRedirector* RedirectorObject = Cast<UObjectRedirector>(Redirector.GetAsset())) {
			RedirectorObjects.Add(RedirectorObject);
		}
		else {
			const FString CaseMismatch = GetCaseMismatch(Redirector.PackageName);
			if (CaseMismatch.IsEmpty()) {
				Keep(Redirector.PackageName, TEXT("Loading failed"), TEXT("See Output Log"));
			}
			else {
				Keep(Redirector.PackageName, CaseMismatch, TEXT("Rename the asset back, or the file to match"));
			}
		}
	}

	// old paths that files name keep working through a redirect (Config/DefaultEngine.ini)
	if (Redirected.Num() > 0) {
		const TArray<UObjectRedirector*> ToRedirect = RedirectorObjects.FilterByPredicate([&Redirected](const UObjectRedirector* Object) {
			return Redirected.Contains(Object->GetOutermost()->GetFName());
		});
		if (!AddCoreRedirects(ToRedirect, Result.NumRedirects)) {
			for (const UObjectRedirector* Object : ToRedirect) {
				Keep(
					Object->GetOutermost()->GetFName(),
					TEXT("Saving DefaultEngine.ini failed"),
					TEXT("Close programs that use this file, then fix again")
				);
			}
			RedirectorObjects.RemoveAll([&ToRedirect](UObjectRedirector* Object) {
				return ToRedirect.Contains(Object);
			});
		}
	}

	// resaving rewrites soft references through registered redirections (not always registered before 5.5), and soft paths
	// of a Blueprint's class and defaults (_C, Default__) like the engine's fixup
	TSet<FName> RedirectorPackageNames;
	TMap<FSoftObjectPath, FSoftObjectPath> SoftPaths;
	for (const auto& RedirectorObject : RedirectorObjects) {
		RedirectorPackageNames.Add(RedirectorObject->GetOutermost()->GetFName());
		const UObject* Destination = GetFinalDestination(RedirectorObject);
		if (!Destination) {
			if (Options.bClearBroken) {
				SoftPaths.Add(FSoftObjectPath {RedirectorObject}, FSoftObjectPath {});
			}
			continue;
		}

		PjcShim::RegisterRedirection(RedirectorObject, Destination->GetPathName());
		const FSoftObjectPath OldPath {RedirectorObject};
		const FSoftObjectPath NewPath {Destination};
		SoftPaths.Add(OldPath, NewPath);
		if (Cast<UBlueprint>(Destination)) {
			SoftPaths.Add(FSoftObjectPath {OldPath.ToString() + TEXT("_C")}, FSoftObjectPath {NewPath.ToString() + TEXT("_C")});
			const FString OldDefault = FString::Printf(TEXT("%s.Default__%s_C"), *OldPath.GetLongPackageName(), *OldPath.GetAssetName());
			const FString NewDefault = FString::Printf(TEXT("%s.Default__%s_C"), *NewPath.GetLongPackageName(), *NewPath.GetAssetName());
			SoftPaths.Add(FSoftObjectPath {OldDefault}, FSoftObjectPath {NewDefault});
		}
	}

	// redirector to missing asset: resaving its referencers replaces the broken reference with null, both stay unless clearing
	TSet<FName> ReferencersToSkip;
	for (const auto& RedirectorObject : RedirectorObjects) {
		if (Options.bClearBroken || GetFinalDestination(RedirectorObject)) continue;

		TArray<FName> Referencers;
		AssetRegistry.GetReferencers(RedirectorObject->GetOutermost()->GetFName(), Referencers);
		ReferencersToSkip.Append(Referencers);
		UE_LOG(LogProjectCleaner, Warning, TEXT("Redirector %s points to missing asset, not fixed"), *RedirectorObject->GetPathName());
	}

	// referencers of the scan only: content it leaves out is never edited
	TSet<FName> ReferencerNames;
	for (const FName& PackageName : RedirectorPackageNames) {
		TArray<FName> Referencers;
		AssetRegistry.GetReferencers(PackageName, Referencers);
		for (const FName& Referencer : Referencers) {
			const bool bInside = PathIsInsideProject(Referencer.ToString());
			if (bInside && !RedirectorPackageNames.Contains(Referencer) && !ReferencersToSkip.Contains(Referencer)) {
				ReferencerNames.Add(Referencer);
			}
		}
	}

	// referencers revision control does not let the editor check out stay as they are: no engine message box, a reason each
	TMap<FName, FPjcKept> Blocked;
	GetRevisionControlBlocks(ReferencerNames.Array(), Blocked, true);

	// an asset that also uses a broken redirector stays as it is: a save would empty that reference for good
	TSet<FName> UsesBroken;
	TSet<FName> ReadOnly;
	TMap<FName, bool> BrokenByPackage;
	const auto IsBrokenRedirector = [&](const FName Package) {
		if (const bool* Known = BrokenByPackage.Find(Package)) return *Known;

		bool bBroken = false;
		TArray<FAssetData> Assets;
		if (!RedirectorPackageNames.Contains(Package)) AssetRegistry.GetAssetsByPackageName(Package, Assets);
		for (const FAssetData& Asset : Assets) {
			if (!Asset.IsRedirector()) continue;

			const UObjectRedirector* Object = Cast<UObjectRedirector>(Asset.GetAsset());
			bBroken |= Object && !GetFinalDestination(Object);
		}
		BrokenByPackage.Add(Package, bBroken);
		return bBroken;
	};
	for (const FName& ReferencerName : ReferencerNames) {
		if (Blocked.Contains(ReferencerName)) continue;

		TArray<FName> Dependencies;
		AssetRegistry.GetDependencies(ReferencerName, Dependencies);
		if (const FName* Broken = Dependencies.FindByPredicate(IsBrokenRedirector)) {
			Result.NotResaved.Add(ReferencerName, TEXT("also uses the broken redirector ") + FPackageName::GetShortName(*Broken));
			UsesBroken.Add(ReferencerName);
		}
	}

	// loading referencers resolves redirectors (loaded redirectors also fix soft references on save)
	SlowTask.EnterProgressFrame(1.0f, FText::FromString(TEXT("Resaving the assets that use them")));
	TArray<UPackage*> PackagesToSave;
	TArray<FString> PackageFiles;
	int32 NumLoaded = 0;
	TSet<FString> Worlds;
	for (const FName& ReferencerName : ReferencerNames) {
		if (const FPjcKept* BlockedBy = Blocked.Find(ReferencerName)) {
			const FString Why = BlockedBy->GetLogText();
			UE_LOG(LogProjectCleaner, Warning, TEXT("Not resaved, revision control: %s (%s)"), *ReferencerName.ToString(), *Why);
			Result.NotResaved.Add(ReferencerName, Why);
			continue;
		}
		if (Result.NotResaved.Contains(ReferencerName)) continue;

		FString Filename;
		if (!PjcShim::DoesPackageExist(ReferencerName.ToString(), &Filename)) continue;

		UPackage* Package = FindPackage(nullptr, *ReferencerName.ToString());
		if (!Package) {
			Package = LoadPackage(nullptr, *ReferencerName.ToString(), LOAD_None);
			NumLoaded += Package ? 1 : 0;
		}
		if (!Package) {
			Result.NotResaved.Add(ReferencerName, TEXT("loading failed"));
			continue;
		}
		if (Package->HasAnyPackageFlags(PKG_CompiledIn)) continue;

		// a redirector that points to one of these (a chain) points to the real asset from now on
		UObjectRedirector* Link = FindObject<UObjectRedirector>(Package, *FPackageName::GetShortName(ReferencerName));
		UObject* LinkFinal = Link ? GetFinalDestination(Link) : nullptr;
		if (LinkFinal && Link->DestinationObject != LinkFinal) {
			Link->DestinationObject = LinkFinal;
			Package->MarkPackageDirty();
		}

		PackagesToSave.Add(Package);
		PackageFiles.Add(FPaths::ConvertRelativePathToFull(Filename));
		// a level's actor files and the level itself: its loaders are reset before saving (the engine does it too)
		const FName Owner = FolderIsExternal(ReferencerName.ToString()) ? GetExternalOwner(ReferencerName) : NAME_None;
		if (!Owner.IsNone()) {
			Worlds.Add(Owner.ToString());
		}
	}
	for (const auto& World : Worlds) {
		PjcShim::ResetLoadersForWorld(World);
	}
	if (PackagesToSave.Num() > 0 && SoftPaths.Num() > 0) {
		GetModuleAssetTools().Get().RenameReferencingSoftObjectPaths(PackagesToSave, SoftPaths);
	}

	if (PackagesToSave.Num() > 0 && ISourceControlModule::Get().IsEnabled()) {
		FEditorFileUtils::CheckoutPackages(PackagesToSave, nullptr, false);
	}
	// one by one, so a failure names its asset
	TArray<FString> FilesToRescan;
	for (int32 Index = 0; Index < PackagesToSave.Num(); ++Index) {
		UPackage* Package = PackagesToSave[Index];
		if (IFileManager::Get().IsReadOnly(*PackageFiles[Index])) {
			Result.NotResaved.Add(Package->GetFName(), TEXT("file is read-only"));
			ReadOnly.Add(Package->GetFName());
			continue;
		}
		if (!UEditorLoadingAndSavingUtils::SavePackages({Package}, false)) {
			Result.NotResaved.Add(Package->GetFName(), TEXT("saving failed"));
			continue;
		}
		++Result.NumResaved;
		FilesToRescan.Add(PackageFiles[Index]);
	}
	if (FilesToRescan.Num() > 0) {
		AssetRegistry.ScanFilesSynchronous(FilesToRescan, true);
	}

	// delete only redirectors nothing points to anymore (other redirectors do not count)
	SlowTask.EnterProgressFrame(1.0f, FText::FromString(TEXT("Deleting fixed redirectors")));
	TArray<UObject*> ObjectsToDelete;
	TArray<FName> PackagesToDelete;
	for (const auto& RedirectorObject : RedirectorObjects) {
		const FName PackageName = RedirectorObject->GetOutermost()->GetFName();
		TArray<FName> Referencers;
		AssetRegistry.GetReferencers(PackageName, Referencers);
		const FName* User = Referencers.FindByPredicate([&](const FName& Referencer) {
			return !RedirectorPackageNames.Contains(Referencer);
		});

		// a redirector to a missing asset goes when nothing uses it; assets that use it need a repair
		FString BlockHint;
		const FString Block = User ? FString {} : GetRedirectorDeleteBlock(PackageName, BlockHint);
		const FString UserName = User ? FPackageName::GetShortName(*User) : FString {};
		// every user that was not resaved, with its reason
		TArray<FString> NotResaved;
		bool bReadOnly = false;
		bool bRevisionControl = false;
		bool bBroken = false;
		for (const FName& Referencer : Referencers) {
			const FString* Why = Result.NotResaved.Find(Referencer);
			if (!Why) continue;

			NotResaved.Add(FString::Printf(TEXT("%s (%s)"), *FPackageName::GetShortName(Referencer), **Why));
			bReadOnly |= ReadOnly.Contains(Referencer);
			bBroken |= UsesBroken.Contains(Referencer);
			bRevisionControl |= Blocked.Contains(Referencer);
		}
		if (User && !GetFinalDestination(RedirectorObject) && !Options.bClearBroken) {
			const FString Missing = FString::Printf(TEXT("Its target is missing and %s uses it"), *UserName);
			Keep(PackageName, Missing, TEXT("Repair it. Set another target or clear the references"));
		}
		else if (NotResaved.Num() > 0) {
			const FString Why = TEXT("Not resaved: ") + FString::Join(NotResaved, TEXT(", "));
			const TCHAR* Hint = bRevisionControl ? TEXT("Sync to latest or wait until it is checked in, then fix again")
				: bReadOnly						 ? TEXT("Check it out, then fix again")
				: bBroken						 ? TEXT("Repair the broken redirector, then fix again")
												 : TEXT("See Output Log");
			Keep(PackageName, Why, Hint);
			if (bRevisionControl) Result.KeptRevisionControl.Add(PackageName);
		}
		else if (User) {
			Keep(PackageName, UserName + TEXT(" still uses it"), TEXT("Open it and check the reference"));
		}
		else if (!Block.IsEmpty()) {
			Keep(PackageName, Block, BlockHint);
			Result.KeptRevisionControl.Add(PackageName);
		}
		else {
			ObjectsToDelete.Add(RedirectorObject);
			PackagesToDelete.Add(PackageName);
		}
	}

	if (ObjectsToDelete.Num() > 0) {
		// target path: its destination, or for a missing one the package it was saved with
		for (UObject* Object : ObjectsToDelete) {
			const UObjectRedirector* RedirectorObject = Cast<UObjectRedirector>(Object);
			const UObject* Destination = GetFinalDestination(RedirectorObject);
			FString TargetPath = Destination ? Destination->GetPathName() : FString {};
			if (TargetPath.IsEmpty()) {
				TArray<FName> Dependencies;
				AssetRegistry.GetDependencies(Object->GetOutermost()->GetFName(), Dependencies);
				for (const FName Dependency : Dependencies) {
					if (Dependency.ToString().StartsWith(TEXT("/Script/"))) continue;

					TargetPath = Dependency.ToString() + TEXT(".") + FPackageName::GetShortName(Dependency);
					break;
				}
			}
			PjcShim::RegisterRedirection(Object, TargetPath);
			// collections that list the redirector list its target instead
			if (!PjcShim::HandleCollectionRedirectorDeleted(Object)) {
				UE_LOG(LogProjectCleaner, Warning, TEXT("A collection listing %s could not be saved"), *Object->GetPathName());
			}
		}
		ObjectTools::DeleteObjects(ObjectsToDelete, false);
	}
	// gone from disk and from the asset registry (a package can stay in memory)
	TArray<FAssetData> Left;
	for (const FName& PackageName : PackagesToDelete) {
		Left.Reset();
		AssetRegistry.GetAssetsByPackageName(PackageName, Left);
		if (PjcShim::DoesPackageExist(PackageName.ToString(), nullptr) || Left.Num() > 0) {
			Keep(PackageName, TEXT("Reason unknown"), TEXT("See Output Log"));
		}
		else {
			Result.Deleted.Add(PackageName);
		}
	}

	// folders that held only the deleted redirectors
	if (Options.bDeleteEmptyFolders && Result.Deleted.Num() > 0) {
		TSet<FString> Folders;
		for (const FName& PackageName : Result.Deleted) {
			Folders.Add(FPackageName::GetLongPackagePath(PackageName.ToString()));
		}
		TArray<FString> Empty;
		GetFoldersEmpty(Empty);
		Empty.RemoveAll([&Folders](const FString& Folder) {
			return !Folders.Contains(PathConvertToRelative(Folder));
		});
		Result.NumFoldersDeleted = Empty.Num() > 0 ? DeleteFolders(Empty) : 0;
	}

	// what fixing loaded leaves memory
	if (NumLoaded > 0) {
		CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
	}
	return Result;
}

bool UPjcSubsystem::EditorIsInPlayMode() {
	return (GEditor && GEditor->PlayWorld) || GIsPlayInEditorWorld;
}

bool UPjcSubsystem::AssetIsBlueprint(const FAssetData& InAsset) {
	if (!InAsset.IsValid()) return false;

	const UClass* AssetClass = InAsset.GetClass();
	if (!AssetClass) return false;

	return AssetClass->IsChildOf(UBlueprint::StaticClass());
}

bool UPjcSubsystem::AssetIsEngineReferenced(const FAssetData& InAsset) {
	if (!InAsset.IsValid()) return false;

	TArray<FName> Refs;
	GetModuleAssetRegistry().Get().GetReferencers(InAsset.PackageName, Refs);

	return Refs.ContainsByPredicate([](const FName& Ref) {
		return !PathIsInsideProject(Ref.ToString()) || FolderIsExternal(Ref.ToString());
	});
}

bool UPjcSubsystem::AssetIsLoadedByTag(const FAssetData& InAsset) {
	// GameplayAbilities: notifies found in GameplayCueNotifyPaths are loaded by their cue tag, nothing references them.
	// Tag is written for every GameplayCueNotify_Static and GameplayCueNotify_Actor (blueprints too)
	static const FName GameplayCueNameTag {TEXT("GameplayCueName")};

	FString GameplayCueName;
	return InAsset.GetTagValue(GameplayCueNameTag, GameplayCueName) && !GameplayCueName.IsEmpty() && GameplayCueName != TEXT("None");
}

bool UPjcSubsystem::AssetIsCircular(const FAssetData& InAsset) {
	if (!InAsset.IsValid()) return false;

	TArray<FName> Refs;
	TArray<FName> Deps;

	GetModuleAssetRegistry().Get().GetReferencers(InAsset.PackageName, Refs);
	GetModuleAssetRegistry().Get().GetDependencies(InAsset.PackageName, Deps);

	for (const auto& Ref : Refs) {
		if (Deps.Contains(Ref)) {
			return true;
		}
	}

	return false;
}

FString UPjcSubsystem::PathNormalize(const FString& InPath) {
	if (InPath.IsEmpty()) return {};

	// Ensure the path don't start with a slash or a disk drive letter
	if (!(InPath.StartsWith(TEXT("/")) || InPath.StartsWith(TEXT("\\")) || (InPath.Len() > 2 && InPath[1] == ':'))) {
		return {};
	}

	// backslashes first: on Linux a path starting with one "\" counts as relative, and the engine dir gets prepended
	FString Path = FPaths::ConvertRelativePathToFull(InPath.Replace(TEXT("\\"), TEXT("/"))).TrimStartAndEnd();
	FPaths::RemoveDuplicateSlashes(Path);

	// Collapse any ".." or "." references in the path
	FPaths::CollapseRelativeDirectories(Path);

	if (FPaths::GetExtension(Path).IsEmpty()) {
		FPaths::NormalizeDirectoryName(Path);
	}
	else {
		FPaths::NormalizeFilename(Path);
	}

	// Ensure the path does not end with a trailing slash
	if (Path.EndsWith(TEXT("/")) || Path.EndsWith(TEXT("\\"))) {
		Path = Path.LeftChop(1);
	}

	return Path;
}

FString UPjcSubsystem::PathConvertToAbsolute(const FString& InPath) {
	const FString PathNormalized = PathNormalize(InPath);

	if (PathNormalized.IsEmpty()) return {};

	// trailing slash makes mount roots like "/Game" convertible too.
	// result is relative to engine binaries when project and engine are on same drive, so make it full.
	FString AbsolutePath;
	if (FPackageName::TryConvertLongPackageNameToFilename(PathNormalized + TEXT("/"), AbsolutePath)) {
		return PathNormalize(FPaths::ConvertRelativePathToFull(AbsolutePath));
	}

	return PathNormalized;
}

FString UPjcSubsystem::PathConvertToRelative(const FString& InPath) {
	const FString PathNormalized = PathNormalize(InPath);

	if (PathNormalized.IsEmpty()) return {};

	// files convert as is, folders (including content root itself) need trailing slash
	FString RelativePath;
	bool bConverted = FPackageName::TryConvertFilenameToLongPackageName(PathNormalized, RelativePath);
	if (!bConverted) bConverted = FPackageName::TryConvertFilenameToLongPackageName(PathNormalized + TEXT("/"), RelativePath);
	if (bConverted) {
		return PathNormalize(RelativePath);
	}

	return PathNormalized;
}

FString UPjcSubsystem::PathConvertToObjectPath(const FString& InPath) {
	if (FPaths::FileExists(InPath)) {
		const FString FileName = FPaths::GetBaseFilename(InPath);
		const FString AssetPath = PathConvertToRelative(FPaths::GetPath(InPath));

		return FString::Printf(TEXT("%s/%s.%s"), *AssetPath, *FileName, *FileName);
	}

	FString ObjectPath = FPackageName::ExportTextPathToObjectPath(InPath);
	if (!PathIsInsideProject(ObjectPath)) return {};

	FString Left;
	FString Right;
	if (!FPaths::GetCleanFilename(ObjectPath).Split(TEXT("."), &Left, &Right) || Left.IsEmpty()) return {};
	if (Left.Equals(Right)) return ObjectPath;

	// the class of a blueprint. Second: the name of an asset can end in _C too
	if (Right.Equals(Left + TEXT("_C"))) return ObjectPath.LeftChop(2);

	return {};
}

int64 UPjcSubsystem::GetAssetSize(const FAssetData& InAsset) {
	if (!InAsset.IsValid()) return 0;

	const FAssetPackageData AssetPackageData = PjcShim::GetAssetPackageData(InAsset.PackageName);

	return AssetPackageData.DiskSize;
}

int64 UPjcSubsystem::GetAssetsTotalSize(const TArray<FAssetData>& InAssets) {
	int64 Size = 0;

	for (const auto& Asset : InAssets) {
		if (!Asset.IsValid()) continue;

		const FAssetPackageData AssetPackageData = PjcShim::GetAssetPackageData(Asset.PackageName);
		Size += AssetPackageData.DiskSize;
	}

	return Size;
}

int64 UPjcSubsystem::GetFileSize(const FString& InFile) {
	if (InFile.IsEmpty() || !FPaths::FileExists(InFile)) return 0;

	return IFileManager::Get().FileSize(*InFile);
}

int64 UPjcSubsystem::GetFilesTotalSize(const TArray<FString>& Files) {
	int64 Size = 0;

	for (const auto& File : Files) {
		if (File.IsEmpty() || !FPaths::FileExists(File)) continue;

		Size += IFileManager::Get().FileSize(*File);
	}

	return Size;
}

FName UPjcSubsystem::GetAssetExactClassName(const FAssetData& InAsset) {
	if (!InAsset.IsValid()) return NAME_None;

	if (AssetIsBlueprint(InAsset)) {
		const FString GeneratedClassName = InAsset.TagsAndValues.FindTag(TEXT("GeneratedClass")).GetValue();
		const FString ClassObjectPath = FPackageName::ExportTextPathToObjectPath(*GeneratedClassName);
		return PjcShim::GetClassNameFromObjectPath(ClassObjectPath);
	}

	return PjcShim::GetAssetClassName(InAsset);
}

bool UPjcSubsystem::PluginIsInProject(const IPlugin& Plugin) {
	if (Plugin.GetLoadedFrom() != EPluginLoadedFrom::Project) return false;

	const FString ProjectDir = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir());
	return FPaths::IsUnderDirectory(FPaths::ConvertRelativePathToFull(Plugin.GetBaseDir()), ProjectDir);
}

TArray<FString> UPjcSubsystem::GetProjectRootPaths() {
	TArray<FString> Paths;
	if (ScanCacheGet(ScanCache.RootPaths, Paths)) return Paths;

	Paths.Add(TEXT("/Game"));

	const UPjcScanSettings* ScanSettings = GetDefault<UPjcScanSettings>();
	if (!ScanSettings->bScanProjectPlugins) return Paths;

	for (const auto& Plugin : IPluginManager::Get().GetEnabledPluginsWithContent()) {
		if (!PluginIsInProject(*Plugin)) continue;
		if (Plugin->GetName().Equals(PjcConstants::ModulePjcName.ToString())) continue;
		if (ScanSettings->IgnoredPlugins.Contains(Plugin->GetName())) continue;

		FString MountedPath = Plugin->GetMountedAssetPath();
		MountedPath.RemoveFromEnd(TEXT("/"));
		if (!MountedPath.IsEmpty()) {
			Paths.AddUnique(MountedPath);
		}
	}

	ScanCacheSet(ScanCache.RootPaths, Paths);
	return Paths;
}

TArray<FString> UPjcSubsystem::GetProjectContentDirs() {
	TArray<FString> Dirs;
	for (const auto& RootPath : GetProjectRootPaths()) {
		const FString Dir = PathConvertToAbsolute(RootPath);
		if (!Dir.IsEmpty() && FPaths::DirectoryExists(Dir)) {
			Dirs.Add(Dir);
		}
	}
	return Dirs;
}

bool UPjcSubsystem::FileIsExcluded(const FString& InFile) {
	if (FileIsUsedByProject(InFile)) return true;

	const UPjcFileExcludeSettings* FileExcludeSettings = GetDefault<UPjcFileExcludeSettings>();

	const FString File = PathNormalize(InFile);
	const bool bInExcludedFolder = FileExcludeSettings->ExcludedFolders.ContainsByPredicate([&File](const FDirectoryPath& Folder) {
		const FString FolderPath = Folder.Path.TrimStartAndEnd();
		if (FolderPath.IsEmpty()) return false;

		const FString FolderAbs = PathNormalize(PathConvertToAbsolute(FolderPath));
		return !FolderAbs.IsEmpty() && File.StartsWith(FolderAbs + TEXT("/"));
	});
	if (bInExcludedFolder) return true;

	const FString FileExt = FPaths::GetExtension(InFile, false);
	const bool bExcludedByExt = FileExcludeSettings->ExcludedExtensions.ContainsByPredicate([&](const FString& ExcludedExt) {
		FString Ext = ExcludedExt.TrimStartAndEnd();
		Ext.RemoveFromStart(TEXT("."));
		return Ext.Equals(FileExt, ESearchCase::IgnoreCase);
	});
	if (bExcludedByExt) return true;

	return FileExcludeSettings->ExcludedFiles.ContainsByPredicate([&](const FFilePath& InFilePath) {
		if (InFilePath.FilePath.IsEmpty()) return false;

		// picker stores paths relative to project dir, absolute ones are accepted too
		const FString Path = FPaths::IsRelative(InFilePath.FilePath) ? FPaths::ProjectDir() / InFilePath.FilePath : InFilePath.FilePath;
		const FString PathAbs = PathNormalize(FPaths::ConvertRelativePathToFull(Path));
		return !PathAbs.IsEmpty() && FPaths::IsSamePath(PathAbs, InFile);
	});
}

FString UPjcSubsystem::GetFileKeptReason(const FString& InFile) {
	if (!FileIsExcluded(InFile)) return FString {};

	const FString File = PathNormalize(InFile);
	for (const auto& ContentDir : GetProjectContentDirs()) {
		for (const TCHAR* FolderName : {TEXT("Localization"), TEXT("Movies"), TEXT("Splash"), TEXT("Python"), TEXT("Collections")}) {
			if (File.StartsWith(PathNormalize(ContentDir / FolderName) + TEXT("/"))) {
				return FString::Printf(TEXT("Engine folder (%s)"), FolderName);
			}
		}
		const FString DevelopersDir = PathNormalize(ContentDir / TEXT("Developers")) + TEXT("/");
		if (File.StartsWith(DevelopersDir) && File.RightChop(DevelopersDir.Len()).Contains(TEXT("/Collections/"))) {
			return TEXT("Engine folder (Collections)");
		}
	}
	if (!FileIsUsedByProject(InFile)) return TEXT("Excluded in settings");

	// used by the project: staged as is, or named in source or config
	TArray<FString> Folders;
	GetFoldersUsedByProject(Folders);
	const bool bStaged = Folders.ContainsByPredicate([&File](const FString& Folder) {
		return File.StartsWith(Folder + TEXT("/"));
	});
	if (bStaged) return TEXT("Staged folder");

	return GetMediaSource(File).IsNone() ? TEXT("Named in source or config") : TEXT("Used by a media source");
}

bool UPjcSubsystem::FileIsUsedByProject(const FString& InFile) {
	const FString File = PathNormalize(InFile);
	if (File.IsEmpty()) return false;

	// called per file, rules come from scan cache when there is one (no copies of big word set)
	TArray<FString> FoldersLocal;
	TSet<FString> WordsLocal;
	if (ScanCache.Depth > 0 && !ScanCache.FoldersUsedByProject.IsSet()) {
		ScanCache.FoldersUsedByProject.Emplace();
		GetFoldersUsedByProject(ScanCache.FoldersUsedByProject.GetValue());
	}
	if (ScanCache.Depth == 0) {
		GetFoldersUsedByProject(FoldersLocal);
	}
	const TArray<FString>& Folders = ScanCache.Depth > 0 ? ScanCache.FoldersUsedByProject.GetValue() : FoldersLocal;

	for (const auto& Folder : Folders) {
		if (File.StartsWith(Folder + TEXT("/"))) return true;
	}

	// Developers/<User>/Collections
	for (const auto& ContentDir : GetProjectContentDirs()) {
		const FString DevelopersDir = PathNormalize(ContentDir / TEXT("Developers")) + TEXT("/");
		if (File.StartsWith(DevelopersDir) && File.RightChop(DevelopersDir.Len()).Contains(TEXT("/Collections/"))) return true;
	}

	// loaded by code or config by file name, e.g. FPaths::ProjectContentDir() / "Slate/Icon.svg"
	if (ScanCache.Depth > 0 && !ScanCache.SourceAndConfigWords.IsSet()) {
		ScanCache.SourceAndConfigWords.Emplace();
		GetSourceAndConfigWords(ScanCache.SourceAndConfigWords.GetValue());
	}
	if (ScanCache.Depth == 0) {
		GetSourceAndConfigWords(WordsLocal);
	}
	const TSet<FString>& Words = ScanCache.Depth > 0 ? ScanCache.SourceAndConfigWords.GetValue() : WordsLocal;

	const FString Name = FPaths::GetBaseFilename(File);
	return Words.Contains(Name) || FileNameIsInText(Name, Words) || !GetMediaSource(File).IsNone();
}

bool UPjcSubsystem::FileNameIsInText(const FString& Name, const TSet<FString>& Words) {
	// "My Icon" or "Font.v2": more than one word. Files are searched only for names whose every word is in them
	const auto IsCandidate = [&Words](const FString& Each) {
		TArray<FString> Parts;
		GetWords(Each, Parts);
		return Parts.Num() > 0 && !(Parts.Num() == 1 && Parts[0].Len() == Each.Len()) && !Parts.ContainsByPredicate([&Words](const FString& Part) {
			return !Words.Contains(Part);
		});
	};
	if (!IsCandidate(Name)) return false;

	const auto Search = [](TSet<FString> Names, TSet<FString>& Found) {
		TSet<FString> Files;
		GetSourceAndConfigFiles(Files);
		FString Content;
		for (const auto& File : Files) {
			if (Names.Num() == 0) break;

			Content.Reset();
			if (!FFileHelper::LoadFileToString(Content, *File)) continue;

			for (auto It = Names.CreateIterator(); It; ++It) {
				if (!Content.Contains(*It)) continue;

				Found.Add(*It);
				It.RemoveCurrent();
			}
		}
	};
	TSet<FString> Local;
	if (ScanCache.Depth == 0) {
		Search({Name}, Local);
		return Local.Contains(Name);
	}
	// in a scan: every such name of the project in one pass over the files
	if (!ScanCache.FileNamesInText.IsSet()) {
		TArray<FString> External;
		GetFilesExternalAll(External);
		TSet<FString> Names;
		for (const auto& File : External) {
			const FString Each = FPaths::GetBaseFilename(File);
			if (IsCandidate(Each)) Names.Add(Each);
		}
		ScanCache.FileNamesInText.Emplace();
		Search(MoveTemp(Names), ScanCache.FileNamesInText.GetValue());
	}
	return ScanCache.FileNamesInText.GetValue().Contains(Name);
}

FName UPjcSubsystem::GetMediaSource(const FString& InFile) {
	TMap<FString, FName> Local;
	TMap<FString, FName>& Paths = ScanCache.Depth > 0 && ScanCache.MediaPaths.IsSet() ? ScanCache.MediaPaths.GetValue() : Local;
	if (ScanCache.Depth == 0 || !ScanCache.MediaPaths.IsSet()) {
		// a File Media Source has a file, an Img Media Source a folder of images
		UClass* MediaSource = FindObject<UClass>(nullptr, TEXT("/Script/MediaAssets.BaseMediaSource"));
		TArray<FAssetData> Assets;
		if (MediaSource) {
			FARFilter Filter;
			PjcShim::AddFilterClass(Filter, MediaSource);
			Filter.bRecursiveClasses = true;
			GetModuleAssetRegistry().Get().GetAssets(Filter, Assets);
		}
		for (const auto& Asset : Assets) {
			const UObject* Source = Asset.GetAsset();
			if (!Source) continue;

			FString Path;
			if (const FStrProperty* File = FindFProperty<FStrProperty>(Source->GetClass(), TEXT("FilePath"))) {
				Path = File->GetPropertyValue_InContainer(Source);
			}
			else if (const FStructProperty* Folder = FindFProperty<FStructProperty>(Source->GetClass(), TEXT("SequencePath"))) {
				if (Folder->Struct->GetFName() == TEXT("DirectoryPath")) Path = Folder->ContainerPtrToValuePtr<FDirectoryPath>(Source)->Path;
			}
			Path.ReplaceInline(TEXT("{project_dir}"), *FPaths::ProjectDir());
			if (Path.IsEmpty()) continue;

			// "./" is the Content folder; image sequences of UE5 start at the project folder
			const bool bRelative = FPaths::IsRelative(Path) && !Path.StartsWith(TEXT(".."));
			if (bRelative) Path.RemoveFromStart(TEXT("./"));
			for (const FString& Base : {FPaths::ProjectContentDir(), FPaths::ProjectDir()}) {
				Paths.Add(PathNormalize(FPaths::ConvertRelativePathToFull(bRelative ? Base / Path : Path)), Asset.PackageName);
			}
		}
		if (ScanCache.Depth > 0) ScanCache.MediaPaths = Paths;
	}
	const FString File = PathNormalize(InFile);
	if (const FName* Found = Paths.Find(File)) return *Found;

	const FName* Sequence = Paths.Find(FPaths::GetPath(File));
	return Sequence ? *Sequence : NAME_None;
}

void UPjcSubsystem::GetWords(const FString& Text, TArray<FString>& Words) {
	int32 Start = INDEX_NONE;
	for (int32 i = 0; i <= Text.Len(); ++i) {
		const bool bWordChar = i < Text.Len() && (FChar::IsAlnum(Text[i]) || Text[i] == TCHAR('_') || Text[i] == TCHAR('-'));
		if (bWordChar && Start == INDEX_NONE) {
			Start = i;
		}
		else if (!bWordChar && Start != INDEX_NONE) {
			Words.Add(Text.Mid(Start, i - Start));
			Start = INDEX_NONE;
		}
	}
}

void UPjcSubsystem::GetFoldersUsedByProject(TArray<FString>& Folders) {
	Folders.Reset();

	// read by engine from every content root
	for (const auto& ContentDir : GetProjectContentDirs()) {
		for (const TCHAR* FolderName : {TEXT("Localization"), TEXT("Movies"), TEXT("Splash"), TEXT("Python"), TEXT("Collections")}) {
			Folders.Add(PathNormalize(ContentDir / FolderName));
		}
	}

	// staged as is with packaged builds, paths are relative to project Content folder
	const UProjectPackagingSettings* PackagingSettings = GetDefault<UProjectPackagingSettings>();
	TArray<FDirectoryPath> StagedDirs;
	StagedDirs.Append(PackagingSettings->DirectoriesToAlwaysStageAsUFS);
	StagedDirs.Append(PackagingSettings->DirectoriesToAlwaysStageAsNonUFS);
	StagedDirs.Append(PackagingSettings->DirectoriesToAlwaysStageAsUFSServer);
	StagedDirs.Append(PackagingSettings->DirectoriesToAlwaysStageAsNonUFSServer);

	for (const auto& StagedDir : StagedDirs) {
		FString Path = StagedDir.Path.TrimStartAndEnd();
		if (Path.IsEmpty()) continue;

		Path.RemoveFromStart(TEXT("/Game/"));
		Folders.Add(PathNormalize(FPaths::ConvertRelativePathToFull(FPaths::ProjectContentDir() / Path)));
	}

	Folders.RemoveAll([](const FString& Folder) {
		return Folder.IsEmpty();
	});
}

void UPjcSubsystem::GetSourceAndConfigWords(TSet<FString>& Words) {
	Words.Reset();

	TSet<FString> Files;
	GetSourceAndConfigFiles(Files);

	FString Content;
	for (const auto& File : Files) {
		Content.Reset();
		if (!FFileHelper::LoadFileToString(Content, *File)) continue;

		TArray<FString> InFile;
		GetWords(Content, InFile);
		Words.Append(InFile);
	}
}

void UPjcSubsystem::GetSourceAndConfigTagNames(TSet<FName>& Names) {
	Names.Reset();

	TSet<FString> Files;
	GetSourceAndConfigFiles(Files);

	// sections that define gameplay tags: a definition does not use the tag
	const TCHAR* TagSettings = TEXT("[/Script/GameplayTags.GameplayTagsSettings]");
	const TCHAR* TagList = TEXT("[/Script/GameplayTags.GameplayTagsList]");

	FString Content;
	TArray<FString> Lines;
	for (const auto& File : Files) {
		Content.Reset();
		if (!FFileHelper::LoadFileToString(Content, *File)) continue;

		const bool bConfig = FPaths::GetExtension(File).Equals(TEXT("ini"), ESearchCase::IgnoreCase);
		bool bTagDefinitions = false;
		Lines.Reset();
		Content.ParseIntoArrayLines(Lines, false);
		for (const auto& Line : Lines) {
			if (bConfig) {
				const FString Trimmed = Line.TrimStartAndEnd();
				if (Trimmed.StartsWith(TEXT("["))) {
					bTagDefinitions = Trimmed.Equals(TagSettings) || Trimmed.Equals(TagList);
					continue;
				}
				if (bTagDefinitions) continue;
			}

			// names of word parts joined by dots
			int32 Start = INDEX_NONE;
			for (int32 i = 0; i <= Line.Len(); ++i) {
				const bool bNameChar = i < Line.Len() && (FChar::IsAlnum(Line[i]) || Line[i] == TCHAR('_') || Line[i] == TCHAR('.'));
				if (bNameChar && Start == INDEX_NONE) {
					Start = i;
				}
				else if (!bNameChar && Start != INDEX_NONE) {
					FString Name = Line.Mid(Start, i - Start);
					Name.TrimCharInline(TCHAR('.'), nullptr);
					if (Name.Contains(TEXT(".")) && Name.Len() < NAME_SIZE) {
						Names.Add(FName {*Name});
					}
					Start = INDEX_NONE;
				}
			}
		}
	}
}

void UPjcSubsystem::GetGameplayCueNotifyPaths(TArray<FString>& Paths) {
	Paths.Reset();

	// AbilitySystemGlobals (and project classes based on it) and GameplayAbilitiesDeveloperSettings
	if (GConfig) {
		TArray<FString> Sections;
		GConfig->GetSectionNames(GGameIni, Sections);
		for (const auto& Section : Sections) {
			TArray<FString> Values;
			GConfig->GetArray(*Section, TEXT("GameplayCueNotifyPaths"), Values, GGameIni);
			Paths.Append(Values);
		}
	}

	// game feature actions that add cue folders (e.g. Lyra AddGameplayCuePath): their directory lists, a folder that
	// is not a package path is inside the plugin (UGameFeaturesSubsystem::FixPluginPackagePath)
	UClass* FeatureDataClass = FindObject<UClass>(nullptr, TEXT("/Script/GameFeatures.GameFeatureData"));
	TArray<FAssetData> FeatureDatas;
	if (FeatureDataClass) {
		FARFilter Filter;
		PjcShim::AddFilterClass(Filter, FeatureDataClass);
		Filter.bRecursiveClasses = true;
		GetModuleAssetRegistry().Get().GetAssets(Filter, FeatureDatas);
	}
	for (const auto& FeatureData : FeatureDatas) {
		const UObject* Data = FeatureData.GetAsset();
		const FArrayProperty* ActionsProperty = Data ? FindFProperty<FArrayProperty>(Data->GetClass(), TEXT("Actions")) : nullptr;
		const FObjectPropertyBase* ActionProperty = ActionsProperty ? CastField<FObjectPropertyBase>(ActionsProperty->Inner) : nullptr;
		if (!ActionProperty) continue;

		const FString PackageName = FeatureData.PackageName.ToString();
		const int32 RootEnd = PackageName.Find(TEXT("/"), ESearchCase::CaseSensitive, ESearchDir::FromStart, 1);
		const FString PluginRoot = RootEnd > 0 ? PackageName.Left(RootEnd) : PackageName;
		FScriptArrayHelper Actions {ActionsProperty, ActionsProperty->ContainerPtrToValuePtr<void>(Data)};
		for (int32 ActionIndex = 0; ActionIndex < Actions.Num(); ++ActionIndex) {
			const UObject* Action = ActionProperty->GetObjectPropertyValue(Actions.GetRawPtr(ActionIndex));
			if (!Action || !Action->GetClass()->GetName().Contains(TEXT("GameplayCue"))) continue;

			for (TFieldIterator<FArrayProperty> It {Action->GetClass()}; It; ++It) {
				const FStructProperty* DirectoryProperty = CastField<FStructProperty>(It->Inner);
				if (!DirectoryProperty || DirectoryProperty->Struct->GetFName() != FName {TEXT("DirectoryPath")}) continue;

				FScriptArrayHelper Directories {*It, It->ContainerPtrToValuePtr<void>(Action)};
				for (int32 DirectoryIndex = 0; DirectoryIndex < Directories.Num(); ++DirectoryIndex) {
					const FString& Path = reinterpret_cast<const FDirectoryPath*>(Directories.GetRawPtr(DirectoryIndex))->Path;
					Paths.Add(FPackageName::IsValidLongPackageName(Path) ? Path : PluginRoot / Path);
				}
			}
		}
	}

	if (Paths.Num() == 0) {
		Paths.Add(TEXT("/Game"));
	}
	for (auto& Path : Paths) {
		Path.RemoveFromEnd(TEXT("/"));
	}
}

bool UPjcSubsystem::PathIsInsideProject(const FString& InPath) {
	const TArray<FString> RootPaths = GetProjectRootPaths();
	for (const auto& RootPath : RootPaths) {
		// "/GameData" or "/MyPluginExtra" must not match "/Game" or "/MyPlugin"
		if (InPath.Equals(RootPath) || InPath.StartsWith(RootPath + TEXT("/"))) {
			return !PathIsLeftOut(InPath);
		}
	}
	return false;
}

bool UPjcSubsystem::PathIsEngineContent(const FString& InPath) {
	if (!InPath.StartsWith(TEXT("/"))) return false;

	int32 End = INDEX_NONE;
	const FString Rest = InPath.Mid(1);
	const FString Root = Rest.FindChar(TEXT('/'), End) ? Rest.Left(End) : Rest;
	if (Root == TEXT("Engine")) return true;

	const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(Root);
	return Plugin.IsValid() && Plugin->GetLoadedFrom() == EPluginLoadedFrom::Engine;
}

bool UPjcSubsystem::PathIsLeftOut(const FString& InPath) {
	if (GetDefault<UPjcScanSettings>()->bScanDevelopers) return false;

	const FString Developers = PjcConstants::PathDevelopers.ToString();
	return InPath.Equals(Developers) || InPath.StartsWith(Developers + TEXT("/"));
}

bool UPjcSubsystem::AssetIsInsideProject(const FAssetData& InAsset) {
	if (!InAsset.IsValid()) return false;

	const FString PackagePath = InAsset.PackagePath.ToString();
	return PathIsInsideProject(PackagePath);
}

bool UPjcSubsystem::FolderIsEmpty(const FString& InPath) {
	if (InPath.IsEmpty()) return false;

	const FName PathRel = FName {*PathConvertToRelative(InPath)};
	if (GetModuleAssetRegistry().Get().HasAssets(PathRel, true)) {
		return false;
	}

	const FString PathAbs = PathConvertToAbsolute(InPath);
	if (PathAbs.IsEmpty()) return false;

	TArray<FString> Files;
	IFileManager::Get().FindFilesRecursive(Files, *PathAbs, TEXT("*"), true, false);

	return Files.Num() == 0;
}

bool UPjcSubsystem::FolderIsExcluded(const FString& InPath) {
	const UPjcAssetExcludeSettings* EditorAssetExcludeSettings = GetDefault<UPjcAssetExcludeSettings>();
	if (!EditorAssetExcludeSettings) return false;

	const FString PathRel = PathConvertToRelative(InPath);
	if (PathRel.IsEmpty()) return false;

	for (const auto& ExcludedPath : EditorAssetExcludeSettings->ExcludedFolders) {
		const FString ExcludedPathRel = PathConvertToRelative(ExcludedPath.Path);
		if (ExcludedPathRel.IsEmpty()) continue;

		if (PathRel.Equals(ExcludedPathRel) || PathRel.StartsWith(ExcludedPathRel + TEXT("/"))) {
			return true;
		}
	}

	return false;
}

bool UPjcSubsystem::FolderIsEngineGenerated(const FString& InPath) {
	const FString PathDevelopers = FPaths::ConvertRelativePathToFull(FPaths::ProjectContentDir() / TEXT("Developers"));
	const FString PathCollections = FPaths::ConvertRelativePathToFull(FPaths::ProjectContentDir()) / TEXT("Collections");
	const FString PathCurrentDeveloper = PathDevelopers / FPaths::GameUserDeveloperFolderName();
	const FString PathCurrentDeveloperCollections = PathCurrentDeveloper / TEXT("Collections");

	TSet<FString> EngineGeneratedPaths;
	EngineGeneratedPaths.Emplace(PathDevelopers);
	EngineGeneratedPaths.Emplace(PathCollections);
	EngineGeneratedPaths.Emplace(PathCurrentDeveloper);
	EngineGeneratedPaths.Emplace(PathCurrentDeveloperCollections);

	return EngineGeneratedPaths.Contains(InPath);
}

FName UPjcSubsystem::GetExternalOwner(const FName External) {
	FString Path = External.ToString();
	for (const auto& Folder : {PjcShim::GetExternalActorsFolderName(), PjcShim::GetExternalObjectsFolderName()}) {
		const FString Segment = TEXT("/") + Folder + TEXT("/");
		const int32 At = Folder.IsEmpty() ? INDEX_NONE : Path.Find(Segment, ESearchCase::CaseSensitive);
		if (At == INDEX_NONE) continue;

		Path = Path.Left(At) + TEXT("/") + Path.Mid(At + Segment.Len());
		break;
	}

	// the file sits a few hashed folders below the path of its map: the longest part that is a package
	IAssetRegistry& Registry = GetModuleAssetRegistry().Get();
	TArray<FAssetData> Assets;
	for (int32 Step = 0; Step < 4; ++Step) {
		int32 Slash = INDEX_NONE;
		if (!Path.FindLastChar(TEXT('/'), Slash) || Slash <= 0) break;

		Path = Path.Left(Slash);
		Assets.Reset();
		Registry.GetAssetsByPackageName(FName {*Path}, Assets);
		if (Assets.Num() > 0) return FName {*Path};
	}
	return NAME_None;
}

bool UPjcSubsystem::FolderIsExternal(const FString& InPath) {
	// World Partition external actors/objects live directly under any content root: /Game/__ExternalActors__, /MyPlugin/__ExternalObjects__
	for (const auto& FolderName : {PjcShim::GetExternalActorsFolderName(), PjcShim::GetExternalObjectsFolderName()}) {
		if (FolderName.IsEmpty()) continue;

		const FString Segment = TEXT("/") + FolderName;
		if (InPath.Contains(Segment + TEXT("/")) || InPath.EndsWith(Segment)) {
			return true;
		}
	}

	return false;
}

void UPjcSubsystem::GetSourceAndConfigFiles(TSet<FString>& Files) {
	const FString DirSrc = FPaths::ConvertRelativePathToFull(FPaths::GameSourceDir());
	const FString DirCfg = FPaths::ConvertRelativePathToFull(FPaths::ProjectConfigDir());
	const FString DirPlg = FPaths::ConvertRelativePathToFull(FPaths::ProjectPluginsDir());

	TArray<FString> SourceFiles;
	TArray<FString> ConfigFiles;

	GetFilesByExt(DirSrc, true, false, PjcConstants::SourceFileExtensions, SourceFiles);
	GetFilesByExt(DirCfg, true, false, PjcConstants::ConfigFileExtensions, ConfigFiles);

	// platform extensions (Platforms/<Platform>/Config, /Source) and editor Python scripts (Content/Python, e.g. init_unreal.py)
	const auto AddPlatformAndPythonFiles = [&SourceFiles, &ConfigFiles](const FString& Root) {
		TArray<FString> Found;
		GetFilesByExt(Root / TEXT("Platforms"), true, false, PjcConstants::SourceFileExtensions, Found);
		SourceFiles.Append(Found);
		GetFilesByExt(Root / TEXT("Platforms"), true, false, PjcConstants::ConfigFileExtensions, Found);
		ConfigFiles.Append(Found);
		GetFilesByExt(Root / TEXT("Content/Python"), true, false, PjcConstants::PythonFileExtensions, Found);
		SourceFiles.Append(Found);
	};
	AddPlatformAndPythonFiles(FPaths::ConvertRelativePathToFull(FPaths::ProjectDir()));

	// every plugin in project Plugins folder, nested ones too (e.g. Plugins/GameFeatures/ShooterCore),
	// enabled or not: assets mentioned by them are kept even when their content is not scanned
	TArray<FString> PluginDescriptors;
	IFileManager::Get().FindFilesRecursive(PluginDescriptors, *DirPlg, TEXT("*.uplugin"), true, false);

	TArray<FString> PluginFiles;
	for (const auto& PluginDescriptor : PluginDescriptors) {
		if (FPaths::GetBaseFilename(PluginDescriptor).Equals(PjcConstants::ModulePjcName.ToString())) continue;

		const FString InstalledPlugin = FPaths::GetPath(PluginDescriptor);

		GetFilesByExt(InstalledPlugin / TEXT("Source"), true, false, PjcConstants::SourceFileExtensions, PluginFiles);
		SourceFiles.Append(PluginFiles);

		PluginFiles.Reset();

		GetFilesByExt(InstalledPlugin / TEXT("Config"), true, false, PjcConstants::ConfigFileExtensions, PluginFiles);
		ConfigFiles.Append(PluginFiles);

		PluginFiles.Reset();

		AddPlatformAndPythonFiles(InstalledPlugin);
	}

	Files.Reset();
	Files.Append(SourceFiles);
	Files.Append(ConfigFiles);
}

void UPjcSubsystem::GetFolderLabels(
	const TArray<FAssetData>& AssetsAll,
	const TMap<FName, FPjcAssetUsage>& Usage,
	TSet<FName>& OutFolderLabels,
	TSet<FName>& OutFolderLabelsPackaged,
	TMap<FName, FName>& OutLabelAssets
) {
	// "Label Assets In My Directory" saves a reference to every asset in label folder. That is a cook rule, not usage:
	// label stays used, only its explicit assets are followed instead of registry dependencies
	for (const auto& Asset : AssetsAll) {
		const UClass* AssetClass = Asset.GetClass();
		if (!AssetClass || !AssetClass->IsChildOf(UPrimaryAssetLabel::StaticClass()) || !Usage.Contains(Asset.PackageName)) continue;

		const UPrimaryAssetLabel* Label = Cast<UPrimaryAssetLabel>(Asset.GetAsset());
		if (!Label || !Label->bLabelAssetsInMyDirectory) continue;

		OutFolderLabels.Add(Asset.PackageName);
		if (FolderLabelIsPackaged(*Label)) {
			OutFolderLabelsPackaged.Add(Asset.PackageName);
		}

		TArray<FSoftObjectPath> ExplicitPaths;
		for (const auto& ExplicitAsset : Label->ExplicitAssets) {
			ExplicitPaths.Add(ExplicitAsset.ToSoftObjectPath());
		}
		for (const auto& ExplicitBlueprint : Label->ExplicitBlueprints) {
			ExplicitPaths.Add(ExplicitBlueprint.ToSoftObjectPath());
		}

		for (const auto& ExplicitPath : ExplicitPaths) {
			const FName ExplicitPackage {*ExplicitPath.GetLongPackageName()};
			TArray<FAssetData> ExplicitAssets;
			GetModuleAssetRegistry().Get().GetAssetsByPackageName(ExplicitPackage, ExplicitAssets);
			if (ExplicitAssets.Num() > 0 && !OutLabelAssets.Contains(ExplicitPackage)) {
				OutLabelAssets.Add(ExplicitPackage, Asset.PackageName);
			}
		}
	}
}

void UPjcSubsystem::GetAssetsDependencies(TSet<FAssetData>& Assets, const TSet<FName>& PackagesNotFollowed) {
	TSet<FName> UsedAssetsDeps;
	TArray<FName> Stack;
	for (const auto& Asset : Assets) {
		UsedAssetsDeps.Add(Asset.PackageName);
		Stack.Add(Asset.PackageName);

		TArray<FName> Deps;
		while (Stack.Num() > 0) {
			const auto CurrentPackageName = PjcShim::PopArray(Stack);
			if (PackagesNotFollowed.Contains(CurrentPackageName)) continue;

			Deps.Reset();

			GetModuleAssetRegistry().Get().GetDependencies(CurrentPackageName, Deps);

			PjcShim::RemoveAllSwapArray(Deps, [&](const FName& Dep) {
				return !PathIsInsideProject(Dep.ToString());
			});

			for (const auto& Dep : Deps) {
				bool bIsAlreadyInSet = false;
				UsedAssetsDeps.Add(Dep, &bIsAlreadyInSet);
				if (!bIsAlreadyInSet) {
					Stack.Add(Dep);
				}
			}
		}
	}

	// empty filter would return every asset in registry and make whole project used
	if (UsedAssetsDeps.Num() == 0) return;

	FARFilter Filter;

	for (const auto& Dep : UsedAssetsDeps) {
		Filter.PackageNames.Add(Dep);
	}

	TArray<FAssetData> TempContainer;
	GetModuleAssetRegistry().Get().GetAssets(Filter, TempContainer);

	Assets.Append(TempContainer);
}

bool UPjcSubsystem::ProjectHasVersionControl() {
	if (ISourceControlModule::Get().IsEnabled()) return true;

	// repository root can be above project folder
	FString Dir = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir());
	FPaths::NormalizeDirectoryName(Dir);
	while (!Dir.IsEmpty()) {
		for (const TCHAR* Marker : {TEXT(".git"), TEXT(".svn"), TEXT(".hg"), TEXT(".plastic"), TEXT(".p4config"), TEXT("p4config.txt")}) {
			if (IFileManager::Get().FileExists(*(Dir / Marker)) || IFileManager::Get().DirectoryExists(*(Dir / Marker))) return true;
		}

		const FString Parent = FPaths::GetPath(Dir);
		if (Parent.IsEmpty() || Parent == Dir) break;
		Dir = Parent;
	}

	return false;
}

FString UPjcSubsystem::GetDeleteWarning() {
	FString Warning
		= TEXT("Project Cleaner cannot restore deleted files. ") TEXT("Use version control (Git, Perforce, ...) or back up the project folder.");

	if (!ProjectHasVersionControl()) {
		Warning += TEXT("\n\nNo version control found for this project. Back up the project folder first.");
	}

	return Warning;
}

void UPjcSubsystem::ShowNotification(const FString& Msg, const SNotificationItem::ECompletionState State, const float Duration) {
	FNotificationInfo Info {FText::FromString(Msg)};
	Info.Text = FText::FromString(Msg);
	Info.ExpireDuration = Duration;

	const auto NotificationPtr = FSlateNotificationManager::Get().AddNotification(Info);
	if (!NotificationPtr.IsValid()) return;

	NotificationPtr.Get()->SetCompletionState(State);
}

void UPjcSubsystem::ShowNotificationWithOutputLog(const FString& Msg, const SNotificationItem::ECompletionState State, const float Duration) {
	FNotificationInfo Info {FText::FromString(Msg)};
	Info.Text = FText::FromString(Msg);
	Info.ExpireDuration = Duration;
	Info.Hyperlink = FSimpleDelegate::CreateLambda([]() {
		FGlobalTabmanager::Get()->TryInvokeTab(FName {TEXT("OutputLog")});
	});
	Info.HyperlinkText = FText::FromString(TEXT("Show Output Log..."));

	const auto NotificationPtr = FSlateNotificationManager::Get().AddNotification(Info);
	if (!NotificationPtr.IsValid()) return;

	NotificationPtr.Get()->SetCompletionState(State);
}

void UPjcSubsystem::ShaderCompilationEnable() {
	if (!GShaderCompilingManager) return;

	GShaderCompilingManager->SkipShaderCompilation(false);
}

void UPjcSubsystem::ShaderCompilationDisable() {
	if (!GShaderCompilingManager) return;

	GShaderCompilingManager->SkipShaderCompilation(true);
}

void UPjcSubsystem::OpenPathInFileExplorer(const FString& InPath) {
	if (InPath.IsEmpty()) return;

	FPlatformProcess::ExploreFolder(*InPath);
}

void UPjcSubsystem::OpenAssetEditor(const FAssetData& InAsset) {
	PjcShim::OpenAssetEditor(InAsset);
}

void UPjcSubsystem::OpenSizeMapViewer(const TArray<FAssetData>& InAssets) {
	if (InAssets.Num() == 0) return;

	TArray<FName> PackageNames;
	PackageNames.Reserve(InAssets.Num());

	for (const auto& Asset : InAssets) {
		PackageNames.Emplace(Asset.PackageName);
	}

	IAssetManagerEditorModule::Get().OpenSizeMapUI(PackageNames);
}

void UPjcSubsystem::OpenReferenceViewer(const TArray<FAssetData>& InAssets) {
	if (InAssets.Num() == 0) return;

	TArray<FName> PackageNames;
	PackageNames.Reserve(InAssets.Num());

	for (const auto& Asset : InAssets) {
		PackageNames.Emplace(Asset.PackageName);
	}

	IAssetManagerEditorModule::Get().OpenReferenceViewerUI(PackageNames);
}

void UPjcSubsystem::OpenAssetAuditViewer(const TArray<FAssetData>& InAssets) {
	if (InAssets.Num() == 0) return;

	TArray<FName> PackageNames;
	PackageNames.Reserve(InAssets.Num());

	for (const auto& Asset : InAssets) {
		PackageNames.Emplace(Asset.PackageName);
	}

	IAssetManagerEditorModule::Get().OpenAssetAuditUI(PackageNames);
}

void UPjcSubsystem::TryOpenFile(const FString& InPath) {
	if (InPath.IsEmpty()) return;
	if (!FPaths::FileExists(InPath)) return;

	FPlatformProcess::LaunchFileInDefaultExternalApplication(*InPath);
}

FString UPjcSubsystem::GetPathExternalActors() {
	return PjcShim::GetPathExternalActors();
}
FString UPjcSubsystem::GetPathExternalObjects() {
	return PjcShim::GetPathExternalObjects();
}

FAssetRegistryModule& UPjcSubsystem::GetModuleAssetRegistry() {
	return FModuleManager::LoadModuleChecked<FAssetRegistryModule>(PjcConstants::ModuleAssetRegistry);
}

FAssetToolsModule& UPjcSubsystem::GetModuleAssetTools() {
	return FModuleManager::LoadModuleChecked<FAssetToolsModule>(PjcConstants::ModuleAssetTools);
}

FContentBrowserModule& UPjcSubsystem::GetModuleContentBrowser() {
	return FModuleManager::LoadModuleChecked<FContentBrowserModule>(PjcConstants::ModuleContentBrowser);
}

FPropertyEditorModule& UPjcSubsystem::GetModulePropertyEditor() {
	return FModuleManager::LoadModuleChecked<FPropertyEditorModule>(PjcConstants::ModulePropertyEditor);
}

// The assets of a batch are in memory together
static TAutoConsoleVariable<int32> CVarPjcBatchMaxSize(
	TEXT("ProjectCleaner.BatchMaxSize"),
	500,
	TEXT("A delete batch ends at this size of its assets on disk, in MB"),
	ECVF_Default
);
static TAutoConsoleVariable<int32> CVarPjcMinFreeMemory(
	TEXT("ProjectCleaner.MinFreeMemory"),
	0,
	TEXT("A delete batch loads no more assets when less memory is free, in MB. 0: a tenth of the memory, 2 to 8 GB"),
	ECVF_Default
);

static bool IsMemoryLow() {
	constexpr uint64 Megabyte = 1024 * 1024;
	const FPlatformMemoryStats Stats = FPlatformMemory::GetStats();
	const int32 Wanted = CVarPjcMinFreeMemory.GetValueOnGameThread();
	const uint64 MinFree = Wanted > 0 ? Wanted * Megabyte : FMath::Clamp<uint64>(Stats.TotalPhysical / 10, 2048 * Megabyte, 8192 * Megabyte);
	return Stats.AvailablePhysical < MinFree;
}

bool UPjcSubsystem::BucketFill(TArray<FAssetData>& AssetsUnused, TArray<FAssetData>& Bucket, const int32 BucketSize) {
	// only a referencer that is still on the list matters here. Others (a folder label, a kept asset) never go
	TSet<FName> Waiting;
	for (const auto& Asset : AssetsUnused) {
		Waiting.Add(Asset.PackageName);
	}

	// Searching Root assets (assets without such referencers)
	int32 Index = 0;
	TArray<FName> Refs;
	// very small batches are slow: the engine checks the memory after each
	constexpr int32 NumMin = 10;
	const int64 SizeMax = static_cast<int64>(CVarPjcBatchMaxSize.GetValueOnGameThread()) * 1024 * 1024;
	int64 Size = 0;
	while (Bucket.Num() < BucketSize && (Bucket.Num() < NumMin || Size < SizeMax) && AssetsUnused.IsValidIndex(Index)) {
		const FAssetData CurrentAsset = AssetsUnused[Index];
		GetModuleAssetRegistry().Get().GetReferencers(CurrentAsset.PackageName, Refs);
		PjcShim::RemoveAllSwapArray(Refs, [&](const FName& Ref) {
			return !Waiting.Contains(Ref) || Ref.IsEqual(CurrentAsset.PackageName);
		});
		Refs.Shrink();

		if (Refs.Num() == 0) {
			Bucket.AddUnique(CurrentAsset);
			FString Filename;
			if (PjcShim::DoesPackageExist(CurrentAsset.PackageName.ToString(), &Filename)) {
				Size += FMath::Max<int64>(0, IFileManager::Get().FileSize(*Filename));
			}
			Waiting.Remove(CurrentAsset.PackageName);
			AssetsUnused.RemoveAt(Index);
		}
		else {
			++Index;
		}

		Refs.Reset();
	}

	if (Bucket.Num() > 0) {
		return true;
	}

	// if root assets not found, we are deleting assets single by finding its referencers
	if (AssetsUnused.Num() == 0) {
		return true;
	}

	TArray<FAssetData> Stack;
	Stack.Add(AssetsUnused[0]);

	while (Stack.Num() > 0) {
		const FAssetData Current = PjcShim::PopArray(Stack);
		Bucket.AddUnique(Current);
		AssetsUnused.Remove(Current);

		GetModuleAssetRegistry().Get().GetReferencers(Current.PackageName, Refs);

		PjcShim::RemoveAllSwapArray(Refs, [&](const FName& Ref) {
			return !PathIsInsideProject(Ref.ToString()) || Ref.IsEqual(Current.PackageName);
		});
		Refs.Shrink();

		for (const auto& Ref : Refs) {
			// only unused referencers go with it, a used one (e.g. folder label) must never be deleted. And only those
			// not tried yet: one a batch before could not delete is held in memory, trying it again in
			// every later batch only costs time (and counted it twice)
			if (!Waiting.Contains(Ref)) continue;

			const FString ObjectPath = Ref.ToString() + TEXT(".") + FPaths::GetBaseFilename(*Ref.ToString());
			const FAssetData AssetData = PjcShim::GetAssetByObjectPath(ObjectPath);
			if (AssetData.IsValid() && AssetsUnused.Contains(AssetData)) {
				if (!Bucket.Contains(AssetData)) {
					Stack.Add(AssetData);
				}

				Bucket.AddUnique(AssetData);
				AssetsUnused.Remove(AssetData);
			}
		}

		Refs.Reset();
	}
	return false;
}

int32 UPjcSubsystem::DeleteAssetsReferencedByFolderLabels(const TArray<FAssetData>& Assets) {
	// engine never deletes assets with referencers on disk. Folder labels reference every asset in their folder (cook
	// rule, not usage), so unused assets there are left over. Delete those whose only referencers are folder labels or
	// other assets deleted together. The labels are not saved: saving one makes its list again from every asset in its
	// folder, and UE 5.7 writes entries there that its cook cannot read (a sequence director class). A label lists a
	// deleted asset until it is saved next.
	TMap<FName, FAssetData> Candidates;
	for (const auto& Asset : Assets) {
		if (FPackageName::DoesPackageExist(Asset.PackageName.ToString())) {
			Candidates.Add(Asset.PackageName, Asset);
		}
	}

	TMap<FName, TArray<FName>> Referencers;
	for (const auto& Pair : Candidates) {
		GetModuleAssetRegistry().Get().GetReferencers(Pair.Key, Referencers.Add(Pair.Key));
	}

	TMap<FName, bool> LabelCache;
	auto IsFolderLabel = [&](const FName& PackageName) {
		if (const bool* bCached = LabelCache.Find(PackageName)) return *bCached;
		return LabelCache.Add(PackageName, GetFolderLabel(PackageName) != nullptr);
	};

	// assets referenced by anything that stays (on disk) are not deleted, repeat until nothing changes
	TSet<FName> Labels;
	bool bChanged = true;
	while (bChanged) {
		bChanged = false;
		Labels.Reset();
		for (auto It = Candidates.CreateIterator(); It; ++It) {
			bool bKeep = false;
			for (const auto& Ref : Referencers[It.Key()]) {
				if (Ref == It.Key() || Candidates.Contains(Ref) || !PathIsInsideProject(Ref.ToString())) continue;
				if (IsFolderLabel(Ref)) {
					Labels.Add(Ref);
					continue;
				}
				bKeep = true;
				break;
			}
			if (bKeep) {
				It.RemoveCurrent();
				bChanged = true;
			}
		}
	}

	if (Candidates.Num() == 0 || Labels.Num() == 0) return 0;

	TArray<FString> ObjectPaths;
	for (const auto& Pair : Candidates) {
		ObjectPaths.Add(PjcShim::GetObjectPathString(Pair.Value));
	}

	TArray<UObject*> LoadedAssets;
	PjcShim::LoadAssetsIfNeeded(ObjectPaths, LoadedAssets, false, false);
	PjcShim::FinishAssetCompilation();
	PjcShim::ReleaseEditorHelpers(LoadedAssets);
	CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);

	// editor systems drop their references first, same as engine delete: the blueprint menu holds every loaded blueprint
	FEditorDelegates::OnAssetsPreDelete.Broadcast(LoadedAssets);

	// something live outside this set uses the asset, keep it. One that stays (or did not load) keeps what it references on
	// disk too: repeat both until nothing changes
	const auto CanIgnore = [&IsFolderLabel](const FName Referencer) {
		return !PathIsInsideProject(Referencer.ToString()) || IsFolderLabel(Referencer);
	};
	int32 NumBefore = 0;
	do {
		NumBefore = LoadedAssets.Num();
		RemoveAssetsHeldOutside(LoadedAssets);
		RemoveAssetsHeldOnDisk(LoadedAssets, CanIgnore);
	} while (LoadedAssets.Num() > 0 && LoadedAssets.Num() < NumBefore);

	if (LoadedAssets.Num() == 0) return 0;

	// nothing outside the set references them: no reference replacing (force delete edits referencers, can crash)
	const int32 NumDeleted = ObjectTools::DeleteObjectsUnchecked(LoadedAssets);

	UE_LOG(LogProjectCleaner, Display, TEXT("Deleted %d asset(s) referenced only by %d folder label(s)"), NumDeleted, Labels.Num());
	return NumDeleted;
}

void UPjcSubsystem::GetExternalActorsDependencies(TSet<FName>& OutPackages, TMap<FName, TArray<FName>>* OutActorFiles) {
	OutPackages.Reset();
	if (OutActorFiles) {
		OutActorFiles->Reset();
	}

#if ENGINE_MAJOR_VERSION < 5
	// UE4 asset registry does not read one file per actor packages (levels with external actors, 4.26+), so assets
	// placed only there have no referencers. Read imports of those packages directly, only file tables are loaded.
	for (const auto& ContentDir : GetProjectContentDirs()) {
		const FString Dir = ContentDir / PjcShim::GetExternalActorsFolderName();
		if (!IFileManager::Get().DirectoryExists(*Dir)) continue;

		TArray<FString> Files;
		IFileManager::Get().FindFilesRecursive(Files, *Dir, *(TEXT("*") + FPackageName::GetAssetPackageExtension()), true, false);

		for (const auto& File : Files) {
			FString PackageName;
			if (!FPackageName::TryConvertFilenameToLongPackageName(File, PackageName)) continue;

			const bool bWasLoaded = FindPackage(nullptr, *PackageName) != nullptr;
			const auto OnLinker = [&](FLinkerLoad* LoadedLinker) {
				if (!LoadedLinker) return;

				const auto Add = [&](const FName Dependency) {
					OutPackages.Add(Dependency);
					if (OutActorFiles) {
						OutActorFiles->FindOrAdd(Dependency).AddUnique(FName {*PackageName});
					}
				};
				for (const FObjectImport& Import : LoadedLinker->ImportMap) {
					if (Import.OuterIndex.IsNull() && Import.ClassName == NAME_Package) Add(Import.ObjectName);
				}
				// soft references are a list of their own, which the linker does not read
				const FPackageFileSummary& Summary = LoadedLinker->Summary;
				if (Summary.SoftPackageReferencesOffset <= 0 || Summary.GetFileVersionUE4() < VER_UE4_ADDED_SOFT_OBJECT_PATH) return;

				FArchive& Reader = *LoadedLinker;
				const int64 Position = Reader.Tell();
				Reader.Seek(Summary.SoftPackageReferencesOffset);
				for (int32 Index = 0; Index < Summary.SoftPackageReferencesCount && !Reader.IsError(); ++Index) {
					FName Dependency;
					Reader << Dependency;
					if (!Dependency.IsNone()) Add(Dependency);
				}
				Reader.Seek(Position);
			};
			const uint32 LoadFlags = LOAD_NoVerify | LOAD_Quiet | LOAD_NoWarn;
			FLinkerLoad* Linker = LoadPackageLinker(nullptr, *PackageName, LoadFlags, nullptr, nullptr, nullptr, OnLinker);

			// release file handles of packages opened only for this
			if (Linker && Linker->LinkerRoot && !bWasLoaded) {
				ResetLoaders(Linker->LinkerRoot);
			}
		}
	}
#endif
}

int32 UPjcSubsystem::DeleteAssetsHeldByEachOther(const TArray<FAssetData>& Assets, FPjcDeleteProgress* Progress) {
	// unused assets can hold each other in memory without registry knowing (e.g. montage and its sequence through
	// notifies), deleting them one by one never works and engine deletes all or nothing: delete those together
	TArray<FString> ObjectPaths;
	for (const auto& Asset : Assets) {
		if (FPackageName::DoesPackageExist(Asset.PackageName.ToString())) {
			ObjectPaths.Add(PjcShim::GetObjectPathString(Asset));
		}
	}
	if (ObjectPaths.Num() < 2) return 0;

	TArray<UObject*> LoadedAssets;
	PjcShim::LoadAssetsIfNeeded(ObjectPaths, LoadedAssets, false, false);
	PjcShim::FinishAssetCompilation();
	PjcShim::ReleaseEditorHelpers(LoadedAssets);
	CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);

	FEditorDelegates::OnAssetsPreDelete.Broadcast(LoadedAssets);
	RemoveAssetsHeldOutside(LoadedAssets);
	if (LoadedAssets.Num() == 0) return 0;

	// groups of assets referencing each other, so one asset engine refuses does not block all others. A deleted group can
	// take objects of the next ones with it
	TMap<FName, TWeakObjectPtr<UObject>> ByPackage;
	for (UObject* Asset : LoadedAssets) {
		ByPackage.Add(Asset->GetOutermost()->GetFName(), Asset);
	}
	// the registry does not know the references in memory
	TMap<FName, TSet<FName>> LinksInMemory;
	for (UObject* Asset : LoadedAssets) {
		const FName Package = Asset->GetOutermost()->GetFName();
		TArray<UObject*> Own;
		GetObjectsWithOuter(Asset->GetOutermost(), Own);
		const TSet<UObject*> OwnSet {Own};
		for (const UObject* Holder : PjcShim::GetDeleteBlockers(Own, &OwnSet)) {
			const FName Other = IsValid(Holder) ? Holder->GetOutermost()->GetFName() : NAME_None;
			if (Other == Package || !ByPackage.Contains(Other)) continue;

			LinksInMemory.FindOrAdd(Package).Add(Other);
			LinksInMemory.FindOrAdd(Other).Add(Package);
		}
	}

	int32 NumDeleted = 0;
	TSet<FName> Visited;
	for (const auto& Pair : ByPackage) {
		if (Visited.Contains(Pair.Key)) continue;

		if (Progress && Progress->OnLeft) Progress->OnLeft();
		if (Progress && Progress->bStopRequested) break;

		TArray<UObject*> Group;
		TArray<FName> Stack {Pair.Key};
		Visited.Add(Pair.Key);
		while (Stack.Num() > 0) {
			const FName Current = PjcShim::PopArray(Stack);
			if (UObject* Asset = ByPackage[Current].Get()) Group.Add(Asset);

			TArray<FName> Linked;
			GetModuleAssetRegistry().Get().GetDependencies(Current, Linked);
			TArray<FName> Referencers;
			GetModuleAssetRegistry().Get().GetReferencers(Current, Referencers);
			Linked.Append(Referencers);
			if (const TSet<FName>* InMemory = LinksInMemory.Find(Current)) Linked.Append(InMemory->Array());

			for (const auto& Other : Linked) {
				if (ByPackage.Contains(Other) && !Visited.Contains(Other)) {
					Visited.Add(Other);
					Stack.Add(Other);
				}
			}
		}

		if (Group.Num() == 0) continue;

		// regular delete, all or none: a kept asset that references one of them on disk keeps them all
		TArray<UObject*> Free = Group;
		RemoveAssetsHeldOnDisk(Free);
		if (Free.Num() < Group.Num()) continue;

		NumDeleted += ObjectTools::DeleteObjects(Group, false);
	}

	return NumDeleted;
}

FPjcKept UPjcSubsystem::GetKeptReason(const FName& PackageName) {
	// nothing live holds it: a saved asset that stays references it
	TArray<FName> Referencers;
	GetModuleAssetRegistry().Get().GetReferencers(PackageName, Referencers);
	for (const auto& Referencer : Referencers) {
		if (Referencer == PackageName || !PathIsInsideProject(Referencer.ToString())) continue;
		if (!FPackageName::DoesPackageExist(Referencer.ToString())) continue;

		return FPjcKept {EPjcKeptCause::Referenced, Referencer.ToString()};
	}
	return FPjcKept {EPjcKeptCause::Unknown};
}

void UPjcSubsystem::RemoveAssetsHeldOutside(TArray<UObject*>& Assets, TMap<FString, FString>* OutHolders) {
	// objects of other assets in the set (and own subobjects) do not count, repeat until nothing changes
	bool bChanged = true;
	while (bChanged && Assets.Num() > 0) {
		bChanged = false;

		TSet<UObject*> ObjectsInSet;
		for (const UObject* Asset : Assets) {
			TArray<UObject*> Inner;
			GetObjectsWithOuter(Asset->GetOutermost(), Inner);
			ObjectsInSet.Append(Inner);
			ObjectsInSet.Add(Asset->GetOutermost());
		}

		for (int32 i = Assets.Num() - 1; i >= 0; --i) {
			// engine refuses delete when anything outside holds asset or any of its subobjects (e.g. montage notifies), or
			// a blueprint's generated class. Weak caches do not hold it (a macro library's or parent's dependents)
			TArray<UObject*> Referencees;
			GetObjectsWithOuter(Assets[i], Referencees);
			Referencees.Add(Assets[i]);
			const UBlueprint* Blueprint = Cast<UBlueprint>(Assets[i]);
			if (Blueprint && Blueprint->GeneratedClass) {
				Referencees.Add(Blueprint->GeneratedClass);
			}

			TArray<UObject*> Holders = PjcShim::GetDeleteBlockers(Referencees, &ObjectsInSet);
			Holders.RemoveAll([](const UObject* Holder) {
				return !IsValid(Holder);
			});
			if (Holders.Num() == 0) continue;

			if (OutHolders) {
				OutHolders->Add(Assets[i]->GetPathName(), Holders[0]->GetFullName());
			}
			Assets.RemoveAt(i);
			bChanged = true;
		}
	}
}

const UPrimaryAssetLabel* UPjcSubsystem::GetFolderLabel(const FName& PackageName) {
	TArray<FAssetData> Assets;
	GetModuleAssetRegistry().Get().GetAssetsByPackageName(PackageName, Assets);

	for (const auto& Asset : Assets) {
		const UClass* AssetClass = Asset.GetClass();
		if (!AssetClass || !AssetClass->IsChildOf(UPrimaryAssetLabel::StaticClass())) continue;

		const UPrimaryAssetLabel* Label = Cast<UPrimaryAssetLabel>(Asset.GetAsset());
		if (Label && Label->bLabelAssetsInMyDirectory) return Label;
	}

	return nullptr;
}

bool UPjcSubsystem::FolderLabelIsPackaged(const UPrimaryAssetLabel& Label) {
	// UAssetManager::ModifyCook cooks the bundles of a registered label, its folder among them, when the label type is
	// not editor only and the label's rule is Always Cook or a Development Always rule. The engine default label type is
	// editor only: such labels only sort assets into chunks
	if (!PjcShim::IsAssetManagerValid()) return false;

	const UAssetManager& AssetManager = UAssetManager::Get();
	const FPrimaryAssetId LabelId = Label.GetPrimaryAssetId();
	FPrimaryAssetTypeInfo TypeInfo;
	FAssetData LabelData;
	if (!LabelId.IsValid() || !AssetManager.GetPrimaryAssetTypeInfo(LabelId.PrimaryAssetType, TypeInfo) || TypeInfo.bIsEditorOnly) return false;
	if (!AssetManager.GetPrimaryAssetData(LabelId, LabelData)) return false;

	// a loaded label sets its own rule over its type's rule, unless it leaves it Unknown
	const EPrimaryAssetCookRule LabelRule = Label.Rules.CookRule;
	const EPrimaryAssetCookRule TypeRule = AssetManager.GetPrimaryAssetRules(LabelId).CookRule;
	return PjcShim::IsCookRuleAlways(LabelRule != EPrimaryAssetCookRule::Unknown ? LabelRule : TypeRule);
}

bool UPjcSubsystem::BucketPrepare(
	TArray<FAssetData>& Bucket,
	const bool bCanSplit,
	TArray<FAssetData>& OutRest,
	TArray<UObject*>& LoadedAssets,
	bool& bOutCanceled,
	const TFunction<bool(int32 NumLoaded, const FString& Current)>& OnLoad
) {
	bOutCanceled = false;
	TArray<FString> ObjectPaths;
	ObjectPaths.Reserve(Bucket.Num());
	// where each path is in the batch
	TArray<int32> Places;

	for (int32 Place = 0; Place < Bucket.Num(); ++Place) {
		const FAssetData& Asset = Bucket[Place];
		// package could be gone already, deleted together with assets of previous bucket
		if (!FPackageName::DoesPackageExist(Asset.PackageName.ToString())) continue;

		ObjectPaths.Add(PjcShim::GetObjectPathString(Asset));
		Places.Add(Place);
	}

	if (ObjectPaths.Num() == 0) return true;

	// the engine (UE 5.8) loads each asset by its package name too, which fails when the asset is named unlike its
	// package (Line271_1 holds Line271): loaded first by object path, the engine takes it as it is
	const auto LoadNamedOther = [](const TArray<FString>& Paths) {
		for (const auto& Path : Paths) {
			if (FPackageName::ObjectPathToObjectName(Path) == FPackageName::GetShortName(FPackageName::ObjectPathToPackageName(Path))) continue;

			LoadObject<UObject>(nullptr, *Path, nullptr, LOAD_NoRedirects);
		}
	};

	// unused redirector must delete itself, following it would load (and delete) its target
	bool bLoaded = true;
	if (OnLoad || IsRunningCommandlet()) {
		// a few at a time: the window follows, and the free memory is known before the next ones
		constexpr int32 NumAtOnce = 5;
		for (int32 Start = 0; Start < ObjectPaths.Num(); Start += NumAtOnce) {
			const int32 Num = FMath::Min(NumAtOnce, ObjectPaths.Num() - Start);
			const TArray<FString> Part {ObjectPaths.GetData() + Start, Num};
			TArray<UObject*> LoadedPart;
			LoadNamedOther(Part);
			bLoaded &= PjcShim::LoadAssetsIfNeeded(Part, LoadedPart, false, false, &bOutCanceled);
			LoadedAssets.Append(LoadedPart);
			if (OnLoad && !OnLoad(Start + Num, FPackageName::ObjectPathToObjectName(Part.Last()))) bOutCanceled = true;
			if (bOutCanceled) return false;

			const int32 Next = Start + Num;
			if (bCanSplit && Next < ObjectPaths.Num() && IsMemoryLow()) {
				OutRest.Append(Bucket.GetData() + Places[Next], Bucket.Num() - Places[Next]);
				Bucket.SetNum(Places[Next]);
				break;
			}
		}
	}
	else {
		LoadNamedOther(ObjectPaths);
		bLoaded = PjcShim::LoadAssetsIfNeeded(ObjectPaths, LoadedAssets, false, false, &bOutCanceled);
	}

	// async compilation started by loading (meshes, textures, animations, Niagara) holds assets, engine refuses to delete them
	PjcShim::FinishAssetCompilation();

	// same for helpers assets keep for themselves (animation data controllers), engine counts them as outside references
	if (PjcShim::ReleaseEditorHelpers(LoadedAssets)) {
		CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
	}

	return bLoaded;
}

void UPjcSubsystem::RemoveAssetsHeldOnDisk(TArray<UObject*>& Assets, const TFunction<bool(FName)>& CanIgnore) {
	TSet<FName> Packages;
	for (const UObject* Asset : Assets) {
		Packages.Add(Asset->GetOutermost()->GetFName());
	}

	// one that stays keeps what it references: repeat until nothing changes
	bool bChanged = true;
	while (bChanged) {
		bChanged = false;
		for (int32 Index = Assets.Num() - 1; Index >= 0; --Index) {
			const FName Package = Assets[Index]->GetOutermost()->GetFName();
			TArray<FName> Referencers;
			GetModuleAssetRegistry().Get().GetReferencers(Package, Referencers);
			const bool bHeld = Referencers.ContainsByPredicate([&Packages, &CanIgnore, Package](const FName Referencer) {
				return Referencer != Package && !Packages.Contains(Referencer) && !(CanIgnore && CanIgnore(Referencer));
			});
			if (!bHeld) continue;

			Packages.Remove(Package);
			Assets.RemoveAt(Index);
			bChanged = true;
		}
	}
}

int32 UPjcSubsystem::BucketDelete(const TArray<UObject*>& LoadedAssets) {
	// the engine refuses the others, each with a warning. The ones only folder labels reference are deleted later
	TArray<UObject*> Free = LoadedAssets;
	RemoveAssetsHeldOnDisk(Free);
	if (Free.Num() == 0) return 0;

	const int32 NumDeleted = ObjectTools::DeleteObjects(Free, false);
	if (NumDeleted > 0 || Free.Num() < 2) return NumDeleted;

	// engine deletes all or nothing: one asset still referenced in memory blocks the whole bucket. Retry one by one,
	// never force delete, a live reference means something uses that asset even when no saved asset does
	TArray<TWeakObjectPtr<UObject>> Remaining;
	for (UObject* Asset : Free) {
		Remaining.Add(Asset);
	}

	// leftovers of assets deleted before (and their finished async jobs) must not count as references
	CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);

	int32 NumDeletedSingle = 0;
	bool bProgress = true;
	while (bProgress && Remaining.Num() > 0) {
		bProgress = false;
		for (int32 i = Remaining.Num() - 1; i >= 0; --i) {
			UObject* Asset = Remaining[i].Get();
			if (Asset) {
				TArray<UObject*> Single {Asset};
				RemoveAssetsHeldOnDisk(Single);
				if (Single.Num() == 0 || ObjectTools::DeleteObjects(Single, false) == 0) continue;
			}

			// deleted, or gone together with an asset deleted before
			Remaining.RemoveAt(i);
			NumDeletedSingle += Asset ? 1 : 0;
			bProgress = true;
		}
	}

	return NumDeletedSingle;
}
