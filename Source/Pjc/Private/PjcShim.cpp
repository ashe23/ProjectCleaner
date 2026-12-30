// Copyright Ashot Barkhudaryan. All Rights Reserved.

#include "PjcShim.h"
#include "PjcConstants.h"
#include "PjcSettings.h"
#include "PjcStyles.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/ARFilter.h"
#include "AssetRegistry/AssetData.h"
#include "AssetThumbnail.h"
#include "Application/ThrottleManager.h"
#include "HAL/IConsoleManager.h"
#include "Framework/Docking/TabManager.h"
#include "Framework/MultiBox/MultiBox.h"
#include "Engine/AssetManager.h"
#include "CollectionManagerModule.h"
#include "ICollectionManager.h"
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 6
#include "ICollectionContainer.h"
#endif
#include "Misc/MessageDialog.h"
#include "HAL/FileManager.h"
#if ENGINE_MAJOR_VERSION >= 5
#include "HAL/PlatformFileManager.h"
#else
#include "HAL/PlatformFilemanager.h"
#endif
#include "ISourceControlModule.h"
#include "SourceControlHelpers.h"
#include "Misc/PackageName.h"
#include "Misc/RedirectCollector.h"
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 1
#include "LevelInstance/LevelInstanceSubsystem.h"
#endif
#include "Styling/SlateTypes.h"
#include "ShaderCompiler.h"
#include "UObject/ReferencerFinder.h"
#if ENGINE_MAJOR_VERSION >= 5
#include "AssetCompilingManager.h"
#include "Animation/AnimSequenceBase.h"
#endif
#include "AssetViewUtils.h"
#include "Editor.h"
#include "Subsystems/AssetEditorSubsystem.h"

namespace PjcShim
{
	const ISlateStyle& GetStyle() {
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 1
		return FAppStyle::Get();
#else
		return FEditorStyle::Get();
#endif
	}

	const FSlateBrush* GetBrush(const FName PropertyName, const ANSICHAR* Specifier) {
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 1
		return FAppStyle::GetBrush(PropertyName, Specifier);
#else
#if ENGINE_MAJOR_VERSION < 5
		// panels in the colors UE5 draws them
		static const TMap<FName, FName> PanelBrushes {
		  {	   TEXT("ToolPanel.GroupBorder"),	  TEXT("ProjectCleaner.Panel")},
		  {TEXT("ToolPanel.DarkGroupBorder"), TEXT("ProjectCleaner.PanelDark")},
		  {	 TEXT("DetailsView.CategoryTop"),	 TEXT("ProjectCleaner.Header")},
		};
		if (const FName* PanelBrush = Specifier ? nullptr : PanelBrushes.Find(PropertyName)) {
			return FPjcStyles::Get().GetBrush(*PanelBrush);
		}
#endif
		return FEditorStyle::GetBrush(PropertyName, Specifier);
#endif
	}

	const FSlateBrush* GetIconBack() {
		return FPjcStyles::Get().GetBrush("ProjectCleaner.Icon.Back");
	}

	const FSlateBrush* GetIconForward() {
		return FPjcStyles::Get().GetBrush("ProjectCleaner.Icon.Forward");
	}

	const FSlateBrush* GetIconLock() {
		return FPjcStyles::Get().GetBrush("ProjectCleaner.Icon.Lock");
	}

	const FSlateBrush* GetBrushCard() {
#if ENGINE_MAJOR_VERSION >= 5
		return FPjcStyles::Get().GetBrush("ProjectCleaner.Card");
#else
		return GetBrush(TEXT("ToolPanel.GroupBorder"));
#endif
	}

	const FSlateBrush* GetBrushPage() {
		return FPjcStyles::Get().GetBrush("ProjectCleaner.Page");
	}

	const FSlateBrush* GetIconSettings() {
		return FPjcStyles::Get().GetBrush("ProjectCleaner.Icon.Settings");
	}

	FSlateIcon GetEditorIcon(const TCHAR* Name, const TCHAR* Name427) {
#if ENGINE_MAJOR_VERSION == 5
		const FName IconName {Name};
#else
		const FName IconName {Name427};
#endif
		return IconName.IsNone() ? FSlateIcon {} : FSlateIcon {GetStyle().GetStyleSetName(), IconName};
	}

	const FSlateBrush* GetIconClose() {
		return FPjcStyles::Get().GetBrush("ProjectCleaner.Icon.Close");
	}

	const FButtonStyle& GetPrimaryButtonStyle() {
#if ENGINE_MAJOR_VERSION == 5
		return GetStyle().GetWidgetStyle<FButtonStyle>(TEXT("PrimaryButton"));
#else
		return FPjcStyles::Get().GetWidgetStyle<FButtonStyle>("ProjectCleaner.Button.Primary");
#endif
	}

	const FButtonStyle& GetDangerButtonStyle() {
#if ENGINE_MAJOR_VERSION == 5
		return GetStyle().GetWidgetStyle<FButtonStyle>(TEXT("FlatButton.Danger"));
#else
		return FPjcStyles::Get().GetWidgetStyle<FButtonStyle>("ProjectCleaner.Button.Danger");
#endif
	}

	const FButtonStyle& GetDangerQuietButtonStyle() {
		return FPjcStyles::Get().GetWidgetStyle<FButtonStyle>("ProjectCleaner.Button.DangerQuiet");
	}

	const FSearchBoxStyle& GetSearchBoxStyle() {
		return FPjcStyles::Get().GetWidgetStyle<FSearchBoxStyle>("ProjectCleaner.SearchBox");
	}

	const FComboButtonStyle& GetComboButtonStyle() {
		return FPjcStyles::Get().GetWidgetStyle<FComboButtonStyle>("ProjectCleaner.ComboButton");
	}

	const FCheckBoxStyle& GetCheckBoxStyle() {
		return FPjcStyles::Get().GetWidgetStyle<FCheckBoxStyle>("ProjectCleaner.CheckBox");
	}

	const FCheckBoxStyle& GetToggleStyle() {
		// the plugin's own, so UE 4.27 and UE5 look the same
		return FPjcStyles::Get().GetWidgetStyle<FCheckBoxStyle>("ProjectCleaner.Toggle");
	}

#if ENGINE_MAJOR_VERSION < 5
	const FButtonStyle& GetButtonStyle427(const bool bColored) {
		return FPjcStyles::Get().GetWidgetStyle<FButtonStyle>(bColored ? "ProjectCleaner.Button.Colored" : "ProjectCleaner.Button");
	}

	const FEditableTextBoxStyle& GetTextBoxStyle427() {
		return FPjcStyles::Get().GetWidgetStyle<FEditableTextBoxStyle>("ProjectCleaner.TextBox");
	}

	const FTableRowStyle& GetRowStyle427() {
		return FPjcStyles::Get().GetWidgetStyle<FTableRowStyle>("ProjectCleaner.Row");
	}

	const FProgressBarStyle& GetProgressStyle427() {
		return FPjcStyles::Get().GetWidgetStyle<FProgressBarStyle>("ProjectCleaner.Progress");
	}
#endif

	FSlateColor GetSlateColor(const FName PropertyName, const ANSICHAR* Specifier) {
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 1
		return FAppStyle::GetSlateColor(PropertyName, Specifier);
#else
		return FEditorStyle::GetSlateColor(PropertyName, Specifier);
#endif
	}

	FName GetLevelEditorToolBarName(const EPjcToolbarLocation Location) {
#if ENGINE_MAJOR_VERSION == 5
		switch (Location) {
			case EPjcToolbarLocation::AssetsToolbar : return TEXT("LevelEditor.LevelEditorToolBar.AssetsToolBar");
			case EPjcToolbarLocation::UserToolbar :	  return TEXT("LevelEditor.LevelEditorToolBar.User");
			default :								  return TEXT("LevelEditor.LevelEditorToolBar.PlayToolBar");
		}
#else
		// UE4 has single level editor toolbar
		return TEXT("LevelEditor.LevelEditorToolBar");
#endif
	}

	TSet<FName> GetCachedEmptyPackages() {
		const FAssetRegistryModule& AssetRegistryModule = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(PjcConstants::ModuleAssetRegistry);

#if ENGINE_MAJOR_VERSION == 5
		return AssetRegistryModule.Get().GetCachedEmptyPackagesCopy();
#else
		return AssetRegistryModule.Get().GetCachedEmptyPackages();
#endif
	}

	FAssetPackageData GetAssetPackageData(const FName PackageName) {
		const FAssetRegistryModule& AssetRegistryModule = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(PjcConstants::ModuleAssetRegistry);

#if ENGINE_MAJOR_VERSION == 5
		// none for an asset made in memory and not yet read from a file (a new, unsaved one)
		return AssetRegistryModule.Get().GetAssetPackageDataCopy(PackageName).Get(FAssetPackageData {});
#else
		const FAssetPackageData* Data = AssetRegistryModule.Get().GetAssetPackageData(PackageName);
		return Data ? *Data : FAssetPackageData {};
#endif
	}

	void RegisterRedirection(const UObject* Redirector, const FString& TargetObjectPath) {
		if (!Redirector || TargetObjectPath.IsEmpty()) return;

#if ENGINE_MAJOR_VERSION < 5 || (ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION == 0)
		const FName Path {*Redirector->GetPathName()};
		if (GRedirectCollector.GetAssetPathRedirection(Path).IsNone()) {
			GRedirectCollector.AddAssetPathRedirection(Path, FName {*TargetObjectPath});
		}
#elif ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION < 5
		const FSoftObjectPath Path {Redirector};
		if (GRedirectCollector.GetAssetPathRedirection(Path).IsNull()) {
			GRedirectCollector.AddAssetPathRedirection(Path, FSoftObjectPath {TargetObjectPath});
		}
#endif
	}

	uint32 GetPackageSavedDigest(const FAssetPackageData& PackageData) {
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 4
		const FIoHash Hash = PackageData.GetPackageSavedHash();
		return Hash.IsZero() ? 0 : GetTypeHash(Hash);
#else
		PRAGMA_DISABLE_DEPRECATION_WARNINGS
		return PackageData.PackageGuid.IsValid() ? GetTypeHash(PackageData.PackageGuid) : 0;
		PRAGMA_ENABLE_DEPRECATION_WARNINGS
#endif
	}

	uint32 GetPackageSavedDigest(const FName PackageName) {
		const IAssetRegistry& AssetRegistry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(PjcConstants::ModuleAssetRegistry).Get();
#if ENGINE_MAJOR_VERSION == 5
		const TOptional<FAssetPackageData> Data = AssetRegistry.GetAssetPackageDataCopy(PackageName);
		return Data.IsSet() ? GetPackageSavedDigest(Data.GetValue()) : 0;
#else
		const FAssetPackageData* Data = AssetRegistry.GetAssetPackageData(PackageName);
		return Data ? GetPackageSavedDigest(*Data) : 0;
#endif
	}

	FString GetPathExternalActors() {
		return TEXT("/Game/") + GetExternalActorsFolderName();
	}

	FString GetPathExternalObjects() {
		return TEXT("/Game/") + GetExternalObjectsFolderName();
	}

	FString GetExternalActorsFolderName() {
#if ENGINE_MAJOR_VERSION == 5
		return FPackagePath::GetExternalActorsFolderName();
#else
		// one file per actor levels exist since 4.26, folder name is not exposed there (see ULevel::GetExternalActorsPath)
		return TEXT("__ExternalActors__");
#endif
	}

	FString GetExternalObjectsFolderName() {
#if ENGINE_MAJOR_VERSION == 5
		return FPackagePath::GetExternalObjectsFolderName();
#else
		return TEXT("__ExternalObjects__");
#endif
	}

	void SetTabManagerMenuMultiBox(const TSharedPtr<FTabManager>& InTabManager, const TSharedRef<FMultiBox>& InMultiBox) {
		if (!InTabManager.IsValid()) return;

#if ENGINE_MAJOR_VERSION == 5
		InTabManager->SetMenuMultiBox(InMultiBox, nullptr);
#else
		InTabManager->SetMenuMultiBox(InMultiBox);
#endif
	}

	void AddFilterClass(FARFilter& InFilter, const UClass* InClass) {
		if (!InClass) return;

#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 1
		InFilter.ClassPaths.Emplace(InClass->GetClassPathName());
#else
		InFilter.ClassNames.Emplace(InClass->GetFName());
#endif
	}

	void AddFilterObjectPath(FARFilter& InFilter, const FAssetData& InAssetData) {
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 1
		InFilter.SoftObjectPaths.Emplace(InAssetData.GetSoftObjectPath());
#else
		InFilter.ObjectPaths.Emplace(InAssetData.ToSoftObjectPath().GetAssetPathName());
#endif
	}

	void ReserveFilterObjectPaths(FARFilter& InFilter, const int32 InNum) {
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 1
		InFilter.SoftObjectPaths.Reserve(InNum);
#else
		InFilter.ObjectPaths.Reserve(InNum);
#endif
	}

	bool HasFilterObjectPaths(const FARFilter& InFilter) {
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 1
		return InFilter.SoftObjectPaths.Num() > 0;
#else
		return InFilter.ObjectPaths.Num() > 0;
#endif
	}

	FName GetAssetClassName(const FAssetData& InAssetData) {
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 1
		return FName {*InAssetData.AssetClassPath.ToString()};
#else
		return InAssetData.AssetClass;
#endif
	}

	FName GetClassName(const UClass* InClass) {
		if (!InClass) return NAME_None;

#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 1
		return FName {*InClass->GetClassPathName().ToString()};
#else
		return InClass->GetFName();
#endif
	}

	FName GetClassNameFromObjectPath(const FString& InClassObjectPath) {
		if (InClassObjectPath.IsEmpty()) return NAME_None;

		// must match GetClassName format: full path since 5.1, short name before
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 1
		return FName {*InClassObjectPath};
#else
		return FName {*FPackageName::ObjectPathToObjectName(InClassObjectPath)};
#endif
	}

	FAssetData GetAssetByObjectPath(const FString& InObjectPath) {
		const FAssetRegistryModule& AssetRegistryModule = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(PjcConstants::ModuleAssetRegistry);
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 1
		return AssetRegistryModule.Get().GetAssetByObjectPath(FSoftObjectPath {InObjectPath});
#else
		return AssetRegistryModule.Get().GetAssetByObjectPath(FName {*InObjectPath});
#endif
	}

	void GetDerivedClassNames(const TArray<FName>& ClassNames, const TSet<FName>& ExcludedClassNames, TSet<FName>& OutDerivedClassNames) {
		const FAssetRegistryModule& AssetRegistryModule = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(PjcConstants::ModuleAssetRegistry);
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 1
		TArray<FTopLevelAssetPath> ClassPaths;
		ClassPaths.Reserve(ClassNames.Num());
		for (const auto& ClassName : ClassNames) {
			ClassPaths.Emplace(ClassName.ToString());
		}

		TSet<FTopLevelAssetPath> ExcludedClassPaths;
		ExcludedClassPaths.Reserve(ExcludedClassNames.Num());
		for (const auto& ExcludedClassName : ExcludedClassNames) {
			ExcludedClassPaths.Emplace(ExcludedClassName.ToString());
		}

		TSet<FTopLevelAssetPath> OutDerivedClassPaths;
		AssetRegistryModule.Get().GetDerivedClassNames(ClassPaths, ExcludedClassPaths, OutDerivedClassPaths);

		OutDerivedClassNames.Reserve(OutDerivedClassPaths.Num());
		for (const auto& OutDerivedClassPath : OutDerivedClassPaths) {
			OutDerivedClassNames.Emplace(OutDerivedClassPath.ToString());
		}
#else
		AssetRegistryModule.Get().GetDerivedClassNames(ClassNames, ExcludedClassNames, OutDerivedClassNames);
#endif
	}

	void OpenAssetEditor(const FAssetData& InAssetData) {
		if (!InAssetData.IsValid() || !GEditor) return;

#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 1
		TArray<FSoftObjectPath> AssetPaths;
		AssetPaths.Add(InAssetData.GetSoftObjectPath());
		GEditor->GetEditorSubsystem<UAssetEditorSubsystem>()->OpenEditorsForAssets(AssetPaths);
#else
		TArray<FName> AssetNames;
		AssetNames.Add(InAssetData.ToSoftObjectPath().GetAssetPathName());
		GEditor->GetEditorSubsystem<UAssetEditorSubsystem>()->OpenEditorsForAssets(AssetNames);
#endif
	}

	FString GetObjectPathString(const FAssetData& InAssetData) {
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 1
		return InAssetData.GetObjectPathString();
#else
		return InAssetData.ObjectPath.ToString();
#endif
	}

	void GetPackagesInCollection(const FName CollectionName, TArray<FName>& OutPackages) {
		OutPackages.Reset();
		if (CollectionName.IsNone() || !FCollectionManagerModule::IsModuleAvailable()) return;

		ICollectionManager& CollectionManager = FCollectionManagerModule::GetModule().Get();
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 6
		TArray<FSoftObjectPath> ObjectPaths;
		const TSharedRef<ICollectionContainer>& Collections = CollectionManager.GetProjectCollectionContainer();
		Collections->GetAssetsInCollection(CollectionName, ECollectionShareType::CST_All, ObjectPaths, ECollectionRecursionFlags::SelfAndChildren);
		for (const auto& ObjectPath : ObjectPaths) {
			OutPackages.AddUnique(FName {*ObjectPath.GetLongPackageName()});
		}
#elif ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 1
		TArray<FSoftObjectPath> ObjectPaths;
		const auto Recursion = ECollectionRecursionFlags::SelfAndChildren;
		CollectionManager.GetAssetsInCollection(CollectionName, ECollectionShareType::CST_All, ObjectPaths, Recursion);
		for (const auto& ObjectPath : ObjectPaths) {
			OutPackages.AddUnique(FName {*ObjectPath.GetLongPackageName()});
		}
#else
		TArray<FName> ObjectPaths;
		const auto Recursion = ECollectionRecursionFlags::SelfAndChildren;
		CollectionManager.GetAssetsInCollection(CollectionName, ECollectionShareType::CST_All, ObjectPaths, Recursion);
		for (const auto& ObjectPath : ObjectPaths) {
			OutPackages.AddUnique(FName {*FPackageName::ObjectPathToPackageName(ObjectPath.ToString())});
		}
#endif
	}

	bool MakeCollection(const FString& BaseName, const TArray<FAssetData>& Assets, FName& OutName) {
		if (Assets.Num() == 0 || !FCollectionManagerModule::IsModuleAvailable()) return false;

		// the engine refuses spaces and most signs in the name of a collection, and long names do not fit in a file path
		FString ValidName = BaseName.Left(64);
		for (const TCHAR* Char = INVALID_OBJECTNAME_CHARACTERS INVALID_LONGPACKAGE_CHARACTERS; *Char; ++Char) {
			ValidName.ReplaceCharInline(*Char, TEXT('_'));
		}

		// local: only this user sees it, nothing goes to source control
		const ECollectionShareType::Type Share = ECollectionShareType::CST_Local;
		ICollectionManager& CollectionManager = FCollectionManagerModule::GetModule().Get();
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 6
		const TSharedRef<ICollectionContainer>& Collections = CollectionManager.GetProjectCollectionContainer();
		Collections->CreateUniqueCollectionName(FName {*ValidName}, Share, OutName);
		if (!Collections->CreateCollection(OutName, Share, ECollectionStorageMode::Static)) return false;

		TArray<FSoftObjectPath> ObjectPaths;
		for (const FAssetData& Asset : Assets) {
			ObjectPaths.Add(FSoftObjectPath {GetObjectPathString(Asset)});
		}
		return Collections->AddToCollection(OutName, Share, ObjectPaths);
#elif ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 1
		CollectionManager.CreateUniqueCollectionName(FName {*ValidName}, Share, OutName);
		if (!CollectionManager.CreateCollection(OutName, Share, ECollectionStorageMode::Static)) return false;

		TArray<FSoftObjectPath> ObjectPaths;
		for (const FAssetData& Asset : Assets) {
			ObjectPaths.Add(FSoftObjectPath {GetObjectPathString(Asset)});
		}
		return CollectionManager.AddToCollection(OutName, Share, ObjectPaths);
#else
		CollectionManager.CreateUniqueCollectionName(FName {*ValidName}, Share, OutName);
		if (!CollectionManager.CreateCollection(OutName, Share, ECollectionStorageMode::Static)) return false;

		TArray<FName> ObjectPaths;
		for (const FAssetData& Asset : Assets) {
			ObjectPaths.Add(FName {*GetObjectPathString(Asset)});
		}
		return CollectionManager.AddToCollection(OutName, Share, ObjectPaths);
#endif
	}

	bool HandleCollectionRedirectorDeleted(const UObject* Redirector) {
		if (!Redirector || !FCollectionManagerModule::IsModuleAvailable()) return true;

		ICollectionManager& CollectionManager = FCollectionManagerModule::GetModule().Get();
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 1
		return CollectionManager.HandleRedirectorDeleted(FSoftObjectPath {Redirector});
#else
		return CollectionManager.HandleRedirectorDeleted(FName {*Redirector->GetPathName()});
#endif
	}

	void ResetLoadersForWorld(const FString& WorldPackage) {
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 1
		ULevelInstanceSubsystem::ResetLoadersForWorldAsset(WorldPackage);
#endif
	}

	bool IsAssetManagerValid() {
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 3
		return UAssetManager::IsInitialized();
#else
		return UAssetManager::Get().IsValid();
#endif
	}

	UClass* FindClass(const FString& Name) {
		if (Name.Contains(TEXT("/"))) {
			return FSoftClassPath {Name}.ResolveClass();
		}
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 1
		return FindFirstObject<UClass>(*Name, EFindFirstObjectOptions::None);
#else
		return FindObject<UClass>(ANY_PACKAGE, *Name);
#endif
	}

	bool IsCookRuleAlways(const EPrimaryAssetCookRule CookRule) {
		const bool bAlways = CookRule == EPrimaryAssetCookRule::AlwaysCook || CookRule == EPrimaryAssetCookRule::DevelopmentAlwaysCook;
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 2
		return bAlways || CookRule == EPrimaryAssetCookRule::DevelopmentAlwaysProductionUnknownCook;
#else
		return bAlways;
#endif
	}

	void GetBundlePackages(const FAssetBundleEntry& Entry, TArray<FName>& OutPackages) {
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 1
		for (const auto& AssetPath : Entry.AssetPaths) {
			OutPackages.Add(AssetPath.GetPackageName());
		}
#else
		for (const auto& AssetPath : Entry.BundleAssets) {
			OutPackages.Add(FName {*AssetPath.GetLongPackageName()});
		}
#endif
	}

	void UpdateDefaultConfigFile(UObject* InObject) {
		if (!InObject) return;

		// under revision control the file is read-only until checked out, the engine then skips the write with only a log line
		const FString File = FPaths::ConvertRelativePathToFull(InObject->GetDefaultConfigFilename());
		if (FPaths::FileExists(File)) {
			if (ISourceControlModule::Get().IsEnabled()) {
				USourceControlHelpers::CheckOutOrAddFile(File, true);
			}
			if (IFileManager::Get().IsReadOnly(*File)) {
				FPlatformFileManager::Get().GetPlatformFile().SetReadOnly(*File, false);
			}
		}

#if ENGINE_MAJOR_VERSION == 5
		InObject->TryUpdateDefaultConfigFile();
#else
		InObject->UpdateDefaultConfigFile();
#endif
	}

	bool DoesPackageExist(const FString& InPackageName, FString* OutFilename) {
#if ENGINE_MAJOR_VERSION >= 5
		return FPackageName::DoesPackageExist(InPackageName, OutFilename);
#else
		return FPackageName::DoesPackageExist(InPackageName, nullptr, OutFilename);
#endif
	}

	bool IsPackageFileNewer(const FString& InFile) {
		const TUniquePtr<FArchive> Reader {IFileManager::Get().CreateFileReader(*InFile, FILEREAD_Silent)};
		// tag, layout of the header (negative), UE3, UE4 and from layout -8 on UE5 version
		int32 Header[5] = {};
		if (!Reader || Reader->TotalSize() < static_cast<int64>(sizeof(Header))) return false;

		Reader->Serialize(Header, sizeof(Header));
		const bool bPackage = static_cast<uint32>(Header[0]) == PACKAGE_FILE_TAG && Header[1] <= -5 && Header[1] >= -32;
		if (!bPackage) return false;

		const int32 VersionUE5 = Header[1] <= -8 ? Header[4] : 0;
#if ENGINE_MAJOR_VERSION >= 5
		return Header[3] > GPackageFileUEVersion.FileVersionUE4 || VersionUE5 > GPackageFileUEVersion.FileVersionUE5;
#else
		return Header[3] > GPackageFileUE4Version || VersionUE5 > 0;
#endif
	}

	void FinishAssetCompilation() {
#if ENGINE_MAJOR_VERSION >= 5
		FAssetCompilingManager::Get().FinishAllCompilation();
#endif
		if (GShaderCompilingManager) {
			GShaderCompilingManager->FinishAllCompilation();
		}
		FlushAsyncLoading();
	}

	void TickAssetCompilation() {
#if ENGINE_MAJOR_VERSION >= 5
		FAssetCompilingManager::Get().ProcessAsyncTasks(true);
#endif
	}

	void TickThumbnails(FAssetThumbnailPool& Pool, const float DeltaTime) {
		FSlateThrottleManager& Throttle = FSlateThrottleManager::Get();
		if (Throttle.IsAllowingExpensiveTasks()) {
			Pool.Tick(DeltaTime);
			return;
		}
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 1
		Throttle.DisableThrottle(true);
		Pool.Tick(DeltaTime);
		Throttle.DisableThrottle(false);
#else
		IConsoleVariable* Allow = IConsoleManager::Get().FindConsoleVariable(TEXT("Slate.bAllowThrottling"));
		if (!Allow) return;

		const int32 Before = Allow->GetInt();
		const EConsoleVariableFlags SetBy = static_cast<EConsoleVariableFlags>(Allow->GetFlags() & ECVF_SetByMask);
		Allow->Set(0, SetBy);
		Pool.Tick(DeltaTime);
		Allow->Set(Before, SetBy);
#endif
	}

	TArray<UObject*> GetDeleteBlockers(const TArray<UObject*>& Referencees, const TSet<UObject*>* Ignore) {
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 1
		return FReferencerFinder::GetAllReferencers(Referencees, Ignore, EReferencerFinderFlags::SkipWeakReferences);
#else
		return FReferencerFinder::GetAllReferencers(Referencees, Ignore);
#endif
	}

	bool ReleaseEditorHelpers(const TArray<UObject*>& Assets) {
#if ENGINE_MAJOR_VERSION >= 5
		// UAnimSequenceBase::Controller is transient, GetController() creates it on demand. It is protected, so reflection
		const FInterfaceProperty* ControllerProperty = FindFProperty<FInterfaceProperty>(UAnimSequenceBase::StaticClass(), TEXT("Controller"));
		if (!ControllerProperty) return false;

		bool bReleased = false;
		for (UObject* Asset : Assets) {
			if (!Asset || !Asset->IsA<UAnimSequenceBase>()) continue;

			void* Value = ControllerProperty->ContainerPtrToValuePtr<void>(Asset);
			if (!ControllerProperty->GetPropertyValue(Value).GetObject()) continue;

			ControllerProperty->SetPropertyValue(Value, FScriptInterface {});
			bReleased = true;
		}

		return bReleased;
#else
		return false;
#endif
	}

	bool LoadAssetsIfNeeded(
		const TArray<FString>& ObjectPaths,
		TArray<UObject*>& LoadedObjects,
		bool bAllowedToPromptToLoad,
		bool bLoadRedirects,
		bool* bOutCanceled
	) {
		if (bOutCanceled) *bOutCanceled = false;
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 4
		AssetViewUtils::FLoadAssetsSettings Settings;
		Settings.bAlwaysPromptBeforeLoading = bAllowedToPromptToLoad;
		Settings.bFollowRedirectors = bLoadRedirects;
		const AssetViewUtils::ELoadAssetsResult Result = AssetViewUtils::LoadAssetsIfNeeded(ObjectPaths, LoadedObjects, Settings);
		if (bOutCanceled) *bOutCanceled = Result == AssetViewUtils::ELoadAssetsResult::Cancelled;
		return Result == AssetViewUtils::ELoadAssetsResult::Success;
#else
		return AssetViewUtils::LoadAssetsIfNeeded(ObjectPaths, LoadedObjects, bAllowedToPromptToLoad, bLoadRedirects);
#endif
	}

}	// namespace PjcShim
