// Copyright Ashot Barkhudaryan. All Rights Reserved.

#include "Tests/PjcTestFixture.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Runtime/Launch/Resources/Version.h"
#include "PjcInspector.h"
#include "PjcIssues.h"
#include "PjcLocations.h"
#include "PjcClean.h"
#include "Slate/SPjcScanSettings.h"
#include "PjcCookInfo.h"
#include "PjcFormat.h"
#include "PjcOverview.h"
#include "PjcScanDraft.h"
#include "PjcSettings.h"
#include "PjcShim.h"
#include "PjcSubsystem.h"
#include "PjcTypes.h"
#include "PjcUnused.h"
#include "AssetRegistry/AssetRegistryState.h"
#include "Curves/CurveFloat.h"
#include "Engine/ObjectLibrary.h"
#include "Engine/PrimaryAssetLabel.h"
#include "Engine/AssetManager.h"
#include "Framework/Application/SlateApplication.h"
#include "GenericPlatform/GenericWindow.h"
#include "GenericPlatform/GenericWindowDefinition.h"
#include "Widgets/SWindow.h"
#include "Slate/PjcActions.h"
#include "Slate/SPjcClassBar.h"
#include "Slate/SPjcFilterPills.h"
#include "Slate/SPjcTabIssues.h"
#include "Slate/SPjcTabUnused.h"
#include "Slate/SPjcInspectorList.h"
#include "Slate/SPjcTabInspector.h"
#include "Slate/SPjcOverviewPanel.h"
#include "Slate/SPjcHelpWindow.h"
#include "Slate/SPjcWindow.h"
#include "Slate/PjcProblems.h"
#include "Slate/PjcWidgets.h"
#include "Pjc.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#if ENGINE_MAJOR_VERSION >= 5
#include "HAL/PlatformFileManager.h"
#else
#include "HAL/PlatformFilemanager.h"
#endif
#include "HAL/PlatformOutputDevices.h"
#include "Misc/EngineVersion.h"
#include "Misc/App.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Misc/RedirectCollector.h"
#include "Misc/ScopeExit.h"
#include "FileHelpers.h"
#include "ObjectTools.h"
#include "PackageTools.h"
#include "Serialization/MemoryWriter.h"
#include "UObject/ObjectRedirector.h"
#include "Internationalization/StringTable.h"
#include "Engine/Blueprint.h"
#include "Misc/ConfigCacheIni.h"
#include "Editor.h"
#include "Subsystems/AssetEditorSubsystem.h"

namespace
{
	TSet<FString> ToObjectPaths(const TArray<FAssetData>& Assets) {
		TSet<FString> Paths;
		for (const auto& Asset : Assets) {
			Paths.Add(PjcShim::GetObjectPathString(Asset));
		}
		return Paths;
	}

	bool IsFixturePath(const FString& Path) {
		const TArray<FString> Roots {FPjcTestFixture::RootPath(), FPjcTestFixture::LocalizedRootPath(), FPjcTestFixture::PluginRootPath()};
		const bool bInRoot = Roots.ContainsByPredicate([&Path](const FString& Root) {
			return Path.StartsWith(Root + TEXT("/"));
		});
		// the splash, the preset and the engine-named asset live in folders of the project outside the fixture root
		return bInRoot || Path.StartsWith(FPjcTestFixture::SplashPackage() + TEXT("."))
			|| Path.StartsWith(FPjcTestFixture::PresetPackage() + TEXT(".")) || Path.StartsWith(FPjcTestFixture::EngineNamedPackage() + TEXT("."));
	}

	TSet<FString> FixtureAssets(const TArray<FAssetData>& Assets) {
		TSet<FString> Paths;
		for (const auto& Path : ToObjectPaths(Assets)) {
			if (IsFixturePath(Path)) {
				Paths.Add(Path);
			}
		}
		return Paths;
	}

	TSet<FString> FixtureFiles(const TArray<FString>& Files) {
		const FString Root = UPjcSubsystem::PathNormalize(FPaths::ConvertRelativePathToFull(FPaths::ProjectContentDir() / TEXT("PjcTests")));
		TSet<FString> Result;
		for (const auto& File : Files) {
			const FString Normalized = UPjcSubsystem::PathNormalize(File);
			if (Normalized.StartsWith(Root)) {
				Result.Add(Normalized);
			}
		}
		return Result;
	}

	TSet<FString> Normalized(const TArray<FString>& Files) {
		TSet<FString> Result;
		for (const auto& File : Files) {
			Result.Add(UPjcSubsystem::PathNormalize(File));
		}
		return Result;
	}

	TSet<FString> ObjectPaths(const FPjcTestFixture& Fixture, const TArray<FString>& Names) {
		TSet<FString> Result;
		for (const auto& Name : Names) {
			Result.Add(Fixture.ObjectPath(Name));
		}
		return Result;
	}

	void TestSetEqual(FAutomationTestBase& Test, const FString& What, const TSet<FString>& Actual, const TSet<FString>& Expected) {
		for (const auto& Item : Expected.Difference(Actual)) {
			Test.AddError(FString::Printf(TEXT("%s: missing %s"), *What, *Item));
		}
		for (const auto& Item : Actual.Difference(Expected)) {
			Test.AddError(FString::Printf(TEXT("%s: unexpected %s"), *What, *Item));
		}
	}

	// Changes scan settings for one test, restores them on destruction
	struct FPjcScopedScanSettings
	{
		UPjcScanSettings* Settings;
		bool bScanProjectPlugins;
		TArray<FString> IgnoredPlugins;
		bool bUnregisteredPrimaryUsed;
		bool bCinematicAssetsUsed;
		TArray<TSoftClassPtr<UObject>> UsedClasses;

		explicit FPjcScopedScanSettings(const bool bInScanProjectPlugins) : Settings(GetMutableDefault<UPjcScanSettings>()) {
			bScanProjectPlugins = Settings->bScanProjectPlugins;
			IgnoredPlugins = Settings->IgnoredPlugins;
			bUnregisteredPrimaryUsed = Settings->bUnregisteredPrimaryUsed;
			bCinematicAssetsUsed = Settings->bCinematicAssetsUsed;
			UsedClasses = Settings->UsedClasses;

			// known state, fixture expectations are written for defaults
			Settings->bScanProjectPlugins = bInScanProjectPlugins;
			Settings->IgnoredPlugins.Reset();
			Settings->bUnregisteredPrimaryUsed = true;
			Settings->bCinematicAssetsUsed = true;
			Settings->UsedClasses.Reset();
		}

		~FPjcScopedScanSettings() {
			Settings->bScanProjectPlugins = bScanProjectPlugins;
			Settings->IgnoredPlugins = IgnoredPlugins;
			Settings->bUnregisteredPrimaryUsed = bUnregisteredPrimaryUsed;
			Settings->bCinematicAssetsUsed = bCinematicAssetsUsed;
			Settings->UsedClasses = UsedClasses;
		}
	};

	FName PackageOf(const FPjcTestFixture& Fixture, const TCHAR* Name) {
		return FName {*FPackageName::ObjectPathToPackageName(Fixture.ObjectPath(Name))};
	}

	// BP_Placed is used only by the actor file of L_Feature, a level of the PjcFeature plugin. It counts as a dependency of
	// L_Feature when that level is scanned, as an outside reference when it is not; used either way. Scans the project
	// with plugins and again without, so the scan is as before for the rest of the test
	void TestActorFileReason(FAutomationTestBase& Test, const FPjcTestFixture& Fixture) {
		const FName Level = PackageOf(Fixture, TEXT("L_Feature"));
		const FName Placed = PackageOf(Fixture, TEXT("BP_Placed"));
		const auto Check = [&Test, Placed](const TCHAR* When, const EPjcUsageReason Reason, const FName Parent) {
			const FPjcAssetUsage* Usage = UPjcSubsystem::GetScanResult().Usage.Find(Placed);
			if (!Test.TestNotNull(*FString::Printf(TEXT("%s: blueprint scanned"), When), Usage)) return;

			Test.TestTrue(*FString::Printf(TEXT("%s: blueprint used"), When), Usage->bUsed);
			Test.TestEqual(*FString::Printf(TEXT("%s: blueprint reason"), When), static_cast<int32>(Usage->Reason), static_cast<int32>(Reason));
			Test.TestEqual(*FString::Printf(TEXT("%s: blueprint parent"), When), Usage->Parent, Parent);
		};

		// the level is in a plugin left out of the scan: an outside reference (UE4 reads actor files of scanned content only)
#if ENGINE_MAJOR_VERSION >= 5
		Check(TEXT("level not scanned"), EPjcUsageReason::EngineReferenced, NAME_None);
#else
		const FPjcAssetUsage* NotScanned = UPjcSubsystem::GetScanResult().Usage.Find(Placed);
		Test.TestTrue(TEXT("level not scanned: blueprint used"), NotScanned && NotScanned->bUsed);
#endif

		// an actor file of a map that does not exist belongs to no map: never relabeled
		const FString Missing = TEXT("/Game/") + PjcShim::GetExternalActorsFolderName() + TEXT("/Maps/PjcNoSuchMap/A/BC/PjcNoSuchActor");
		Test.TestTrue(TEXT("actor file of a deleted map has no owner"), UPjcSubsystem::GetExternalOwner(FName {*Missing}).IsNone());

		UPjcScanSettings* Settings = GetMutableDefault<UPjcScanSettings>();
		Settings->bScanProjectPlugins = true;
		if (Test.TestTrue(TEXT("scanned with plugins"), UPjcSubsystem::Scan(false))) {
#if ENGINE_MAJOR_VERSION >= 5
			Check(TEXT("level scanned"), EPjcUsageReason::Dependency, Level);
			const FPjcAssetUsage* Usage = UPjcSubsystem::GetScanResult().Usage.Find(Placed);
			Test.TestTrue(TEXT("placed in the level"), Usage && UPjcSubsystem::GetUsageReasonText(*Usage).StartsWith(TEXT("Placed in")));
			// the level does not reference its actor files, the cook takes them with it: what they use ships
			Test.TestEqual(
				TEXT("placed in a level: ships with it"),
				static_cast<int32>(UPjcSubsystem::GetScanResult().GetStatus(Placed)),
				static_cast<int32>(EPjcAssetStatus::Used)
			);
#else
			const FPjcAssetUsage* Usage = UPjcSubsystem::GetScanResult().Usage.Find(Placed);
			Test.TestTrue(TEXT("level scanned: blueprint used"), Usage && Usage->bUsed);
#endif
		}
		Settings->bScanProjectPlugins = false;
		Test.TestTrue(TEXT("scanned without plugins again"), UPjcSubsystem::Scan(false));
	}

	// Inspector lists of L_Feature, a level that saves its actor (a BP_Placed) in its own file: the lists leave the file out
	// and go through it. Runs inside the one test that builds the Lyra layout: a second build of it in one editor session
	// crashes UE 4.27 (Find in Blueprints index) and UE 5.3 on Linux (World Partition keeps the actors of the first level)
	void TestInspectorActorFiles(FAutomationTestBase& Test, const FPjcTestFixture& Fixture) {
#if ENGINE_MAJOR_VERSION >= 5
		const FName Level = PackageOf(Fixture, TEXT("L_Feature"));
		const FName Placed = PackageOf(Fixture, TEXT("BP_Placed"));
		const auto IsActorFile = [](const FPjcInspectorLink& Link) {
			return FPjcInspectorModel::IsExternal(Link.Package);
		};

		TArray<FPjcInspectorLink> Links;
		int32 Through = 0;
		FPjcInspectorModel::GetLinks(Level, false, Links, Through);
		Test.TestTrue(TEXT("level uses: went through its actor file"), Through > 0);
		Test.TestFalse(TEXT("level uses: no actor file listed"), Links.ContainsByPredicate(IsActorFile));
		const FPjcInspectorLink* Used = Links.FindByPredicate([Placed](const FPjcInspectorLink& Link) {
			return Link.Package == Placed;
		});
		if (Test.TestNotNull(TEXT("level uses the blueprint of its actor"), Used)) {
			Test.TestTrue(TEXT("through the actor file"), Used->bThrough);
		}

		FPjcInspectorModel::GetLinks(Placed, true, Links, Through);
		Test.TestTrue(TEXT("blueprint used by: went through the actor file"), Through > 0);
		Test.TestFalse(TEXT("blueprint used by: no actor file listed"), Links.ContainsByPredicate(IsActorFile));
		Test.TestTrue(TEXT("blueprint is used by the level"), Links.ContainsByPredicate([Level](const FPjcInspectorLink& Link) {
			return Link.Package == Level && Link.bThrough;
		}));

		FPjcInspectorModel::GetLinks(Level, true, Links, Through);
		Test.TestFalse(TEXT("level used by: its own actor file is not listed"), Links.ContainsByPredicate(IsActorFile));
		Test.TestEqual(TEXT("level used by: its own actor file is not counted"), Through, 0);
		FPjcTestFixture::Case(Test, TEXT("inspector through actor files"));
#else
		FPjcTestFixture::Case(Test, TEXT("inspector through actor files"), TEXT("the UE 4 fixture level keeps its actor in the level file"));
#endif
	}

	TSet<FString> UnusedFixtureAssets() {
		TArray<FAssetData> Assets;
		UPjcSubsystem::GetAssetsUnused(Assets, false);
		return FixtureAssets(Assets);
	}

	FString RelativeToProject(const FString& Path) {
		FString Result = UPjcSubsystem::PathNormalize(Path);
		FPaths::MakePathRelativeTo(Result, *(UPjcSubsystem::PathNormalize(FPaths::ConvertRelativePathToFull(FPaths::ProjectDir())) + TEXT("/")));
		return Result;
	}

	// Same keys as the dev tool parses from commandlet output
	FString JsonStats(const int32 All, const int32 Used, const int32 Unused, const int32 External, const int32 Corrupted, const int32 FoldersEmpty) {
		TArray<FString> Items;
		Items.Add(FString::Printf(TEXT("\"assets_all\": %d"), All));
		Items.Add(FString::Printf(TEXT("\"assets_used\": %d"), Used));
		Items.Add(FString::Printf(TEXT("\"assets_unused\": %d"), Unused));
		Items.Add(FString::Printf(TEXT("\"files_external\": %d"), External));
		Items.Add(FString::Printf(TEXT("\"files_corrupted\": %d"), Corrupted));
		Items.Add(FString::Printf(TEXT("\"folders_empty\": %d"), FoldersEmpty));
		return FString::Printf(TEXT("{%s}"), *FString::Join(Items, TEXT(", ")));
	}

	FString JsonList(const TArray<FString>& Items) {
		TArray<FString> Quoted;
		for (const auto& Item : Items) {
			Quoted.Add(FString::Printf(TEXT("\"%s\""), *Item.Replace(TEXT("\\"), TEXT("/"))));
		}
		return FString::Printf(TEXT("[%s]"), *FString::Join(Quoted, TEXT(", ")));
	}
}	// namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPjcTestPaths, "ProjectCleaner.Paths", PJC_TEST_FLAGS)

bool FPjcTestPaths::RunTest(const FString& Parameters) {
	const FString ContentDir = UPjcSubsystem::PathNormalize(FPaths::ConvertRelativePathToFull(FPaths::ProjectContentDir()));

	TestEqual(TEXT("normalize empty"), UPjcSubsystem::PathNormalize(TEXT("")), FString {});
	TestEqual(TEXT("normalize trailing slash"), UPjcSubsystem::PathNormalize(TEXT("/Game/Foo/")), FString {TEXT("/Game/Foo")});
	TestEqual(TEXT("normalize duplicate slashes"), UPjcSubsystem::PathNormalize(TEXT("/Game//Foo///Bar")), FString {TEXT("/Game/Foo/Bar")});
	TestEqual(TEXT("normalize parent dirs"), UPjcSubsystem::PathNormalize(TEXT("/Game/Foo/../Bar")), FString {TEXT("/Game/Bar")});
	TestEqual(TEXT("normalize backslashes"), UPjcSubsystem::PathNormalize(ContentDir.Replace(TEXT("/"), TEXT("\\")) + TEXT("\\")), ContentDir);

	TestEqual(TEXT("absolute of /Game"), UPjcSubsystem::PathConvertToAbsolute(TEXT("/Game")), ContentDir);
	TestEqual(TEXT("absolute of /Game/Foo"), UPjcSubsystem::PathConvertToAbsolute(TEXT("/Game/Foo")), ContentDir / TEXT("Foo"));
	TestEqual(TEXT("relative of content dir"), UPjcSubsystem::PathConvertToRelative(ContentDir), FString {TEXT("/Game")});
	const FString RelativeSubdir = UPjcSubsystem::PathConvertToRelative(ContentDir / TEXT("Foo/Bar"));
	TestEqual(TEXT("relative of content subdir"), RelativeSubdir, FString {TEXT("/Game/Foo/Bar")});

	TestEqual(TEXT("object path"), UPjcSubsystem::PathConvertToObjectPath(TEXT("/Game/Foo/Bar.Bar")), FString {TEXT("/Game/Foo/Bar.Bar")});
	TestEqual(TEXT("object path of class"), UPjcSubsystem::PathConvertToObjectPath(TEXT("/Game/Foo/BP.BP_C")), FString {TEXT("/Game/Foo/BP.BP")});
	const FString ExportTextPath = UPjcSubsystem::PathConvertToObjectPath(TEXT("Blueprint'/Game/Foo/BP.BP'"));
	TestEqual(TEXT("object path of export text"), ExportTextPath, FString {TEXT("/Game/Foo/BP.BP")});
	TestEqual(TEXT("object path of package"), UPjcSubsystem::PathConvertToObjectPath(TEXT("/Game/Foo/Bar")), FString {});
	TestEqual(TEXT("object path outside project"), UPjcSubsystem::PathConvertToObjectPath(TEXT("/Engine/Foo/Bar.Bar")), FString {});

	TestTrue(TEXT("/Game is inside project"), UPjcSubsystem::PathIsInsideProject(TEXT("/Game")));
	TestTrue(TEXT("/Game/Foo is inside project"), UPjcSubsystem::PathIsInsideProject(TEXT("/Game/Foo")));
	TestFalse(TEXT("/GameData/Foo is not inside project"), UPjcSubsystem::PathIsInsideProject(TEXT("/GameData/Foo")));
	TestFalse(TEXT("/Engine/Foo is not inside project"), UPjcSubsystem::PathIsInsideProject(TEXT("/Engine/Foo")));
	TestFalse(TEXT("/Script/Engine is not inside project"), UPjcSubsystem::PathIsInsideProject(TEXT("/Script/Engine")));

#if ENGINE_MAJOR_VERSION >= 5
	TestTrue(TEXT("external actors folder"), UPjcSubsystem::FolderIsExternal(TEXT("/Game/__ExternalActors__/Maps/Main")));
	TestTrue(TEXT("external objects folder"), UPjcSubsystem::FolderIsExternal(TEXT("/Game/__ExternalObjects__/Maps/Main")));
	FPjcTestFixture::Case(*this, TEXT("external actor folders"));
#else
	FPjcTestFixture::Case(*this, TEXT("external actor folders"), TEXT("UE 4 has no external actors"));
#endif
	TestFalse(TEXT("regular folder is not external"), UPjcSubsystem::FolderIsExternal(TEXT("/Game/Maps")));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPjcTestFormat, "ProjectCleaner.Format", PJC_TEST_FLAGS)

bool FPjcTestFormat::RunTest(const FString& Parameters) {
	TestEqual(TEXT("one"), PjcFormat::Plural(1, TEXT("Skeletal Mesh")), FString {TEXT("1 Skeletal Mesh")});
	TestEqual(TEXT("none"), PjcFormat::Plural(0, TEXT("asset")), FString {TEXT("0 assets")});
	TestEqual(TEXT("ends in sh"), PjcFormat::Plural(2, TEXT("Skeletal Mesh")), FString {TEXT("2 Skeletal Meshes")});
	TestEqual(TEXT("ends in ch"), PjcFormat::Plural(2, TEXT("match")), FString {TEXT("2 matches")});
	TestEqual(TEXT("ends in s"), PjcFormat::Plural(2, TEXT("Blueprint Class")), FString {TEXT("2 Blueprint Classes")});
	TestEqual(TEXT("ends in y"), PjcFormat::Plural(2, TEXT("Object Library")), FString {TEXT("2 Object Libraries")});
	TestEqual(TEXT("ends in a vowel and y"), PjcFormat::Plural(2, TEXT("key")), FString {TEXT("2 keys")});
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPjcTestPrimaryTypes, "ProjectCleaner.Scan.PrimaryTypes", PJC_TEST_FLAGS)

bool FPjcTestPrimaryTypes::RunTest(const FString& Parameters) {
	if (!PjcShim::IsAssetManagerValid()) {
		AddError(TEXT("AssetManager is not initialized"));
		return false;
	}

	// logged so reports show what a project registers (Lyra like setups, see #58, #64)
	TArray<FPrimaryAssetTypeInfo> TypeInfos;
	UAssetManager::Get().GetPrimaryAssetTypeInfoList(TypeInfos);
	for (const auto& TypeInfo : TypeInfos) {
		const UClass* BaseClass = TypeInfo.AssetBaseClassLoaded;
		const FString BaseName = BaseClass ? BaseClass->GetPathName() : FString {TEXT("none")};
		AddInfo(FString::Printf(TEXT("primary type %s, base class %s"), *TypeInfo.PrimaryAssetType.ToString(), *BaseName));
	}

	TSet<FName> ClassNames;
	UPjcSubsystem::GetClassNamesPrimary(ClassNames);
	TestFalse(TEXT("UObject must never be primary base class"), ClassNames.Contains(PjcShim::GetClassName(UObject::StaticClass())));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPjcTestScanClassification, "ProjectCleaner.Scan.Classification", PJC_TEST_FLAGS)

bool FPjcTestScanClassification::RunTest(const FString& Parameters) {
	if (!FPjcTestFixture::IsTestHost()) {
		AddInfo(TEXT("Skipped, fixture tests run only in test host projects"));
		return true;
	}

	FPjcTestFixture Fixture;
	if (!Fixture.Build(*this)) return false;

	TArray<FAssetData> Assets;

	for (const bool bPlugins : {false, true}) {
		FPjcScopedScanSettings ScopedSettings {bPlugins};
		const FString Mode = bPlugins ? TEXT("plugins scanned") : TEXT("plugins not scanned");
		const TSet<FString> ExpectedUsed = ObjectPaths(Fixture, Fixture.UsedNames(bPlugins));
		const TSet<FString> ExpectedUnused = ObjectPaths(Fixture, Fixture.UnusedNames(bPlugins));

		UPjcSubsystem::GetAssetsAll(Assets);
		TestSetEqual(*this, Mode + TEXT(", all"), FixtureAssets(Assets), ExpectedUsed.Union(ExpectedUnused));

		UPjcSubsystem::GetAssetsUsed(Assets, false);
		TestSetEqual(*this, Mode + TEXT(", used"), FixtureAssets(Assets), ExpectedUsed);

		UPjcSubsystem::GetAssetsUnused(Assets, false);
		TestSetEqual(*this, Mode + TEXT(", unused"), FixtureAssets(Assets), ExpectedUnused);

		UPjcSubsystem::GetAssetsEngineReferenced(Assets, false);
		TArray<FString> ExternallyReferenced = bPlugins ? TArray<FString> {} : TArray<FString> {TEXT("C_RefByPlugin")};
		// the list holds every asset with a referencer outside the scan, engine content too
		if (FPjcTestFixture::HasEngineNamed()) {
			ExternallyReferenced.Add(TEXT("C_EngineNamed"));
		}
		TestSetEqual(*this, Mode + TEXT(", externally referenced"), FixtureAssets(Assets), ObjectPaths(Fixture, ExternallyReferenced));
	}

	FPjcScopedScanSettings ScopedSettings {false};

	UPjcSubsystem::GetAssetsPrimary(Assets, false);
	TestSetEqual(*this, TEXT("primary"), FixtureAssets(Assets), ObjectPaths(Fixture, Fixture.PrimaryNames()));

	UPjcSubsystem::GetAssetsEditor(Assets, false);
	TArray<FString> EditorNames {TEXT("EUB_Tool"), TEXT("BP_AnimModifier")};
	if (FPjcTestFixture::ValidatorBaseClass()) {
		EditorNames.Add(TEXT("BP_Validator"));
	}
	TestSetEqual(*this, TEXT("editor"), FixtureAssets(Assets), ObjectPaths(Fixture, EditorNames));

	UPjcSubsystem::GetAssetsExcluded(Assets, false);
	TestSetEqual(*this, TEXT("excluded"), FixtureAssets(Assets), ObjectPaths(Fixture, Fixture.ExcludedNames()));

	// the report splits them by rule: no always used classes here, cinematic assets apart from the user's exclusions
	TArray<FAssetData> ByUser;
	TArray<FAssetData> AlwaysUsed;
	TArray<FAssetData> Cinematic;
	UPjcSubsystem::SplitAssetsExcluded(Assets, ByUser, AlwaysUsed, Cinematic);
	TestSetEqual(
		*this, TEXT("excluded by user"), FixtureAssets(ByUser), ObjectPaths(Fixture, {TEXT("C_ByFolder"), TEXT("CLC_ByClass"), TEXT("C_ByAsset")})
	);
	TestSetEqual(*this, TEXT("excluded always used"), FixtureAssets(AlwaysUsed), {});
	TestSetEqual(*this, TEXT("excluded cinematic"), FixtureAssets(Cinematic), ObjectPaths(Fixture, {TEXT("LS_Cinematic")}));

	UPjcSubsystem::GetAssetsCircular(Assets, false);
	TestSetEqual(*this, TEXT("circular"), FixtureAssets(Assets), ObjectPaths(Fixture, {TEXT("OL_CircA"), TEXT("OL_CircB")}));

	TArray<FPjcAssetIndirectInfo> IndirectInfos;
	UPjcSubsystem::GetAssetsIndirect(Assets, IndirectInfos, false);
	const TArray<FString> IndirectNames {
	  TEXT("C_Indirect"),
	  TEXT("C_IndirectPackage"),
	  TEXT("C_IndirectFile"),
	  TEXT("C_InPython"),
	  TEXT("C_InPlatformConfig"),
	  TEXT("C_InEditorCode"),
	  TEXT("C_InEditorConfig"),
	  TEXT("C_CodeFull"),
	  TEXT("BP_CodeClass"),
	  TEXT("BP_CodeDoor"),
	  TEXT("C_CodeMacro"),
	  TEXT("C_CodeSplit"),
	  TEXT("C_CodeCase"),
	  TEXT("C_CodeTwin"),
	  TEXT("C_CodeTwinB"),
	  TEXT("C_CodePython"),
	  TEXT("C_PluginMacro"),
	  TEXT("C_PluginConfig")
	};
	const TSet<FString> Indirect = ObjectPaths(Fixture, IndirectNames);
	TestSetEqual(*this, TEXT("indirect"), FixtureAssets(Assets), Indirect);

	const FPjcAssetIndirectInfo* IndirectInfo = IndirectInfos.FindByPredicate([&](const FPjcAssetIndirectInfo& Info) {
		return PjcShim::GetObjectPathString(Info.Asset).Equals(Fixture.ObjectPath(TEXT("C_Indirect")));
	});
	if (TestNotNull(TEXT("indirect info"), IndirectInfo)) {
		const FString InfoFile = UPjcSubsystem::PathNormalize(IndirectInfo->FilePath);
		const FString ConfigFile = UPjcSubsystem::PathNormalize(FPjcTestFixture::IndirectConfigFile());
		TestEqual(TEXT("indirect info file"), InfoFile, ConfigFile);
		TestEqual(TEXT("indirect info line"), IndirectInfo->FileNum, 2);
	}

	TArray<FString> Files;

	UPjcSubsystem::GetFoldersEmpty(Files);
	TestSetEqual(*this, TEXT("empty folders"), FixtureFiles(Files), Normalized(Fixture.EmptyFolders()));

	UPjcSubsystem::GetFilesExternalFiltered(Files, false);
	TestSetEqual(*this, TEXT("external files"), FixtureFiles(Files), Normalized({Fixture.ExternalFile()}));

	UPjcSubsystem::GetFilesExternalExcluded(Files, false);
	TestSetEqual(*this, TEXT("external excluded files"), FixtureFiles(Files), Normalized({Fixture.ExternalExcludedFile()}));

	UPjcSubsystem::GetFilesCorrupted(Files, false);
	TestSetEqual(*this, TEXT("corrupted files"), FixtureFiles(Files), Normalized({Fixture.CorruptedFile()}));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPjcTestScanCleanup, "ProjectCleaner.Scan.Cleanup", PJC_TEST_FLAGS)

bool FPjcTestScanCleanup::RunTest(const FString& Parameters) {
	if (!FPjcTestFixture::IsTestHost()) {
		AddInfo(TEXT("Skipped, fixture tests run only in test host projects"));
		return true;
	}

	// plugins scanned: deletion inside plugin content is covered too. Asset only a folder label that does not package
	// it references is deleted (engine refuses, label pass does it) and label is kept
	FPjcScopedScanSettings ScopedSettings {true};

	FPjcTestFixture Fixture;
	if (!Fixture.Build(*this)) return false;

	TestTrue(TEXT("DeleteAssetsUnused succeeded"), UPjcSubsystem::DeleteAssetsUnused(false, false));

	for (const auto& Name : Fixture.UnusedNames(true)) {
		TestFalse(FString::Printf(TEXT("unused %s deleted"), *Name), FPaths::FileExists(Fixture.PackageFile(Name)));
	}
	for (const auto& Name : Fixture.UsedNames(true)) {
		TestTrue(FString::Printf(TEXT("used %s kept"), *Name), FPaths::FileExists(Fixture.PackageFile(Name)));
	}

	TArray<FAssetData> Assets;
	UPjcSubsystem::GetAssetsUnused(Assets, false);
	TestSetEqual(*this, TEXT("unused after cleanup"), FixtureAssets(Assets), {});

	TestTrue(TEXT("DeleteFilesExternal succeeded"), UPjcSubsystem::DeleteFilesExternal(false, false));
	TestFalse(TEXT("external file deleted"), FPaths::FileExists(Fixture.ExternalFile()));
	TestTrue(TEXT("excluded external file kept"), FPaths::FileExists(Fixture.ExternalExcludedFile()));

	TestTrue(TEXT("DeleteFilesCorrupted succeeded"), UPjcSubsystem::DeleteFilesCorrupted(false, false));
	TestFalse(TEXT("corrupted file deleted"), FPaths::FileExists(Fixture.CorruptedFile()));
	TestTrue(TEXT("asset named unlike its file kept"), FPaths::FileExists(Fixture.PackageFile(TEXT("C_Renamed_1"))));

	TestTrue(TEXT("DeleteFoldersEmpty succeeded"), UPjcSubsystem::DeleteFoldersEmpty(false, false));
	for (const auto& Folder : Fixture.EmptyFolders()) {
		TestFalse(FString::Printf(TEXT("empty folder %s deleted"), *Folder), FPaths::DirectoryExists(Folder));
	}

	TArray<FString> Folders;
	UPjcSubsystem::GetFoldersEmpty(Folders);
	TestSetEqual(*this, TEXT("empty folders after cleanup"), FixtureFiles(Folders), {});

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPjcTestScanSettings, "ProjectCleaner.Scan.Settings", PJC_TEST_FLAGS)

bool FPjcTestScanSettings::RunTest(const FString& Parameters) {
	if (!FPjcTestFixture::IsTestHost()) {
		AddInfo(TEXT("Skipped, fixture tests run only in test host projects"));
		return true;
	}

	FPjcScopedScanSettings ScopedSettings {false};
	UPjcScanSettings* Settings = ScopedSettings.Settings;

	FPjcTestFixture Fixture;
	if (!Fixture.Build(*this)) return false;

	const TSet<FString> UnusedDefault = ObjectPaths(Fixture, Fixture.UnusedNames(false));
	TestSetEqual(*this, TEXT("defaults"), UnusedFixtureAssets(), UnusedDefault);

	Settings->bCinematicAssetsUsed = false;
	TestSetEqual(*this, TEXT("cinematics not used"), UnusedFixtureAssets(), UnusedDefault.Union(ObjectPaths(Fixture, {TEXT("LS_Cinematic")})));
	Settings->bCinematicAssetsUsed = true;

	// excluded classes keep their assets, subclasses too (the old Always used classes)
	UPjcAssetExcludeSettings* ClassExclusions = GetMutableDefault<UPjcAssetExcludeSettings>();
	const TArray<TSoftClassPtr<UObject>> ClassesBefore = ClassExclusions->ExcludedClasses;
	ClassExclusions->ExcludedClasses = {UCurveBase::StaticClass()};
	TArray<FString> NotCurves;
	for (const auto& Name : Fixture.UnusedNames(false)) {
		if (!Name.StartsWith(TEXT("C_"))) {
			NotCurves.Add(Name);
		}
	}
	TestSetEqual(*this, TEXT("curves kept by their base class"), UnusedFixtureAssets(), ObjectPaths(Fixture, NotCurves));
	// the Excluded filter names the rule of a subclass asset too
	{
		const TArray<FString> Names = Fixture.UnusedNames(false);
		const FString* CurveName = Names.FindByPredicate([](const FString& Name) {
			return Name.StartsWith(TEXT("C_"));
		});
		if (TestNotNull(TEXT("a curve in the fixture"), CurveName)) {
			UPjcSubsystem::Scan(false);
			const FPjcExclusion* Exclusion = UPjcSubsystem::GetScanResult().Excluded.Find(PackageOf(Fixture, **CurveName));
			if (TestNotNull(TEXT("subclass asset has its exclusion"), Exclusion)) {
				TestEqual(TEXT("excluded by the base class"), Exclusion->Value, UCurveBase::StaticClass()->GetPathName());
			}
		}
	}
	ClassExclusions->ExcludedClasses = ClassesBefore;

	Settings->bUnregisteredPrimaryUsed = false;
	const TSet<FString> WithOutside = UnusedDefault.Union(ObjectPaths(Fixture, {TEXT("BP_PrimaryOutside")}));
	TestSetEqual(*this, TEXT("unregistered primary classes not used"), UnusedFixtureAssets(), WithOutside);
	Settings->bUnregisteredPrimaryUsed = true;

	TArray<FAssetData> LabelOnly;
	UPjcSubsystem::GetAssetsFolderLabelOnly(LabelOnly, false);
	TestSetEqual(*this, TEXT("kept only by packaged folder labels"), FixtureAssets(LabelOnly), ObjectPaths(Fixture, {TEXT("C_Packaged")}));

	Settings->bScanProjectPlugins = true;
	Settings->IgnoredPlugins.Add(TEXT("PjcTestContent"));
	TestSetEqual(*this, TEXT("ignored plugin"), UnusedFixtureAssets(), UnusedDefault);
	TestFalse(TEXT("ignored plugin is not scan root"), UPjcSubsystem::GetProjectRootPaths().Contains(FPjcTestFixture::PluginRootPath()));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPjcTestScanUsage, "ProjectCleaner.Scan.Usage", PJC_TEST_FLAGS)

bool FPjcTestScanUsage::RunTest(const FString& Parameters) {
	if (!FPjcTestFixture::IsTestHost()) {
		AddInfo(TEXT("Skipped, fixture tests run only in test host projects"));
		return true;
	}

	FPjcScopedScanSettings ScopedSettings {false};

	FPjcTestFixture Fixture;
	if (!Fixture.Build(*this)) return false;

	TArray<FAssetData> AssetsAll;
	TArray<FAssetData> AssetsUsed;
	TMap<FName, FPjcAssetUsage> Usage;
	UPjcSubsystem::GetAssetsAll(AssetsAll);
	UPjcSubsystem::GetAssetsUsed(AssetsUsed, false);
	UPjcSubsystem::GetAssetsUsage(Usage, false);

	// same verdict as used list, and every used asset leads to an asset used for its own reason
	TestEqual(TEXT("usage of every scanned asset"), Usage.Num(), AssetsAll.Num());
	const TSet<FAssetData> UsedSet {AssetsUsed};
	for (const auto& Asset : AssetsAll) {
		const FPjcAssetUsage* AssetUsage = Usage.Find(Asset.PackageName);
		if (!TestNotNull(*FString::Printf(TEXT("usage of %s"), *Asset.PackageName.ToString()), AssetUsage)) continue;

		TestEqual(*FString::Printf(TEXT("%s used"), *Asset.PackageName.ToString()), AssetUsage->bUsed, UsedSet.Contains(Asset));
		if (!AssetUsage->bUsed || !IsFixturePath(Asset.PackageName.ToString())) continue;

		const FPjcAssetUsage* Step = AssetUsage;
		int32 NumSteps = 0;
		while (Step && !Step->Parent.IsNone() && NumSteps < 32) {
			Step = Usage.Find(Step->Parent);
			++NumSteps;
		}
		const bool bRootReason = Step && Step->Reason != EPjcUsageReason::None && Step->Reason != EPjcUsageReason::Dependency;
		const bool bReachesRoot = bRootReason && Step->Parent.IsNone() && Step->Reason != EPjcUsageReason::FolderLabel;
		TestTrue(*FString::Printf(TEXT("%s chain reaches asset used for its own reason"), *Asset.PackageName.ToString()), bReachesRoot);
	}

	const auto TestReason = [&](const TCHAR* Name, const EPjcUsageReason Reason, const TCHAR* Parent, const TCHAR* DetailPart) {
		const FPjcAssetUsage* AssetUsage = Usage.Find(PackageOf(Fixture, Name));
		if (!TestNotNull(*FString::Printf(TEXT("usage of %s"), Name), AssetUsage)) return;

		TestEqual(*FString::Printf(TEXT("%s reason"), Name), static_cast<int32>(AssetUsage->Reason), static_cast<int32>(Reason));
		TestEqual(*FString::Printf(TEXT("%s parent"), Name), AssetUsage->Parent, Parent ? PackageOf(Fixture, Parent) : FName {NAME_None});
		if (DetailPart) {
			const FString DetailCheck = FString::Printf(TEXT("%s detail '%s' has '%s'"), Name, *AssetUsage->Detail, DetailPart);
			TestTrue(*DetailCheck, AssetUsage->Detail.Contains(DetailPart));
		}
	};

	TestReason(TEXT("PAL_Root"), EPjcUsageReason::Primary, nullptr, nullptr);
	TestReason(TEXT("OL_Chain"), EPjcUsageReason::Dependency, TEXT("PAL_Root"), nullptr);
	TestReason(TEXT("C_ChainLeaf"), EPjcUsageReason::Dependency, TEXT("OL_Chain"), nullptr);
	TestReason(TEXT("BP_Primary"), EPjcUsageReason::Primary, nullptr, nullptr);
	TestReason(TEXT("BP_PrimaryOutside"), EPjcUsageReason::PrimaryClass, nullptr, nullptr);
	TestReason(TEXT("C_Indirect"), EPjcUsageReason::Indirect, nullptr, TEXT("PjcTests.ini, line 2"));
	TestReason(TEXT("C_RefByPlugin"), EPjcUsageReason::EngineReferenced, nullptr, TEXT("/PjcTestContent/"));
	TestReason(TEXT("EUB_Tool"), EPjcUsageReason::Editor, nullptr, nullptr);
	TestReason(TEXT("BP_AnimModifier"), EPjcUsageReason::Editor, nullptr, nullptr);
	if (FPjcTestFixture::ValidatorBaseClass()) {
		TestReason(TEXT("BP_Validator"), EPjcUsageReason::Editor, nullptr, nullptr);
		FPjcTestFixture::Case(*this, TEXT("validator blueprint"));
	}
	else {
		FPjcTestFixture::Case(*this, TEXT("validator blueprint"), TEXT("DataValidation plugin not loaded"));
	}
	TestReason(TEXT("C_ByAsset"), EPjcUsageReason::Excluded, nullptr, TEXT("Excluded asset"));
	TestReason(TEXT("C_ByFolder"), EPjcUsageReason::Excluded, nullptr, TEXT("In excluded folder"));
	TestReason(TEXT("CLC_ByClass"), EPjcUsageReason::Excluded, nullptr, TEXT("Excluded class"));
	TestReason(TEXT("LS_Cinematic"), EPjcUsageReason::Cinematic, nullptr, TEXT("Cinematic"));
	TestReason(TEXT("C_PjcSplash"), EPjcUsageReason::Splash, nullptr, nullptr);
	TestReason(TEXT("C_PjcPreset"), EPjcUsageReason::Megascans, nullptr, nullptr);
	if (FPjcTestFixture::HasEngineNamed()) {
		TestReason(TEXT("C_EngineNamed"), EPjcUsageReason::EngineContentOnly, nullptr, TEXT("/"));
		FPjcTestFixture::Case(*this, TEXT("referenced only by engine content"));
	}
	else {
		TestReason(TEXT("C_EngineNamed"), EPjcUsageReason::None, nullptr, nullptr);
		FPjcTestFixture::Case(*this, TEXT("referenced only by engine content"), TEXT("no engine content names the path"));
	}
	TestReason(TEXT("C_Labeled"), EPjcUsageReason::None, nullptr, nullptr);
	TestReason(TEXT("C_Packaged"), EPjcUsageReason::FolderLabel, TEXT("PAL_Packaged"), nullptr);
	TestReason(TEXT("C_UnusedLeaf"), EPjcUsageReason::None, nullptr, nullptr);
	TestReason(TEXT("C_Indirect_fr"), EPjcUsageReason::Localized, TEXT("C_Indirect"), nullptr);
	TestReason(TEXT("C_AlwaysCooked"), EPjcUsageReason::ConfigFolder, nullptr, TEXT("/Game/PjcTests/AlwaysCook"));
	TestReason(TEXT("C_InPython"), EPjcUsageReason::EditorSource, nullptr, TEXT("PjcTests.py"));
	TestReason(TEXT("C_InEditorCode"), EPjcUsageReason::EditorSource, nullptr, TEXT("PjcTestEditorCode.cpp"));
	TestReason(TEXT("C_InEditorConfig"), EPjcUsageReason::EditorSource, nullptr, TEXT("DefaultEditorPjcTests.ini"));
	TestReason(TEXT("PAL_Collection"), EPjcUsageReason::Primary, nullptr, nullptr);
	TestReason(TEXT("C_InCollection"), EPjcUsageReason::Dependency, TEXT("PAL_Collection"), TEXT("PjcTestCollection"));
	TestReason(TEXT("C_InPlatformConfig"), EPjcUsageReason::Indirect, nullptr, TEXT("PjcPlatformTests.ini"));
	TestReason(TEXT("C_RegistryData"), EPjcUsageReason::ConfigFolder, nullptr, TEXT("/Game/PjcTests/Registry"));
	TestReason(TEXT("C_Unused_fr"), EPjcUsageReason::None, nullptr, nullptr);

	// named in code: the host game module, a project plugin's source and config, the Python script
	const TCHAR* GameCode = TEXT("/PjcTestCode.cpp, line ");
	TestReason(TEXT("C_CodeFull"), EPjcUsageReason::Indirect, nullptr, GameCode);
	TestReason(TEXT("BP_CodeClass"), EPjcUsageReason::Indirect, nullptr, GameCode);
	TestReason(TEXT("BP_CodeDoor"), EPjcUsageReason::Indirect, nullptr, TEXT("/PjcTestCode.cpp, line 17"));
	TestReason(TEXT("C_CodeMacro"), EPjcUsageReason::Indirect, nullptr, TEXT("/PjcTestCode.cpp, line 6"));
	TestReason(TEXT("C_CodeMacroOther"), EPjcUsageReason::FolderInCode, nullptr, TEXT("/PjcTestCode.cpp, line 5"));
	TestReason(TEXT("C_CodeSplit"), EPjcUsageReason::Indirect, nullptr, TEXT("/PjcTestCode.cpp, line 9"));
	TestReason(TEXT("C_CodeSplitOther"), EPjcUsageReason::FolderInCode, nullptr, TEXT("/PjcTestCode.cpp, line 8"));
	TestReason(TEXT("C_CodeBuilt"), EPjcUsageReason::FolderInCode, nullptr, TEXT("/PjcTestCode.cpp, line 10"));
	TestReason(TEXT("C_CodeBuiltSub"), EPjcUsageReason::None, nullptr, nullptr);
	TestReason(TEXT("C_CodeFormat"), EPjcUsageReason::FolderInCode, nullptr, TEXT("/PjcTestCode.cpp, line 11"));
	TestReason(TEXT("C_CodeCase"), EPjcUsageReason::Indirect, nullptr, TEXT("/PjcTestCode.cpp, line 12"));
	TestReason(TEXT("C_CodeTwin"), EPjcUsageReason::Indirect, nullptr, TEXT("/PjcTestCode.cpp, line 13"));
	TestReason(TEXT("C_CodeTwinB"), EPjcUsageReason::Indirect, nullptr, TEXT("/PjcTestCode.cpp, line 13"));
	TestReason(TEXT("C_CodeWord"), EPjcUsageReason::None, nullptr, nullptr);
	TestReason(TEXT("C_CodeLonger"), EPjcUsageReason::None, nullptr, nullptr);
	TestReason(TEXT("C_CodePython"), EPjcUsageReason::EditorSource, nullptr, TEXT("PjcTests.py, line 5"));
	TestReason(
		TEXT("C_PluginMacro"),
		EPjcUsageReason::Indirect,
		nullptr,
		TEXT("Plugins/PjcTestGameCode/Source/PjcTestGameCode/Private/PjcTestGameCode.cpp, line 3")
	);
	TestReason(TEXT("C_PluginMacroOther"), EPjcUsageReason::FolderInCode, nullptr, TEXT("PjcTestGameCode.cpp, line 2"));
	TestReason(TEXT("C_PluginConfig"), EPjcUsageReason::Indirect, nullptr, TEXT("DefaultPjcTestGameCode.ini, line 2"));
	const FPjcAssetUsage* FolderUsage = Usage.Find(PackageOf(Fixture, TEXT("C_CodeBuilt")));
	TestTrue(
		TEXT("folder in code: reason text"),
		FolderUsage && UPjcSubsystem::GetUsageReasonText(*FolderUsage).StartsWith(TEXT("Folder named in Source/"))
	);

	if (Fixture.HasCues()) {
		TestReason(TEXT("GC_PjcTest_Fired"), EPjcUsageReason::GameplayCue, nullptr, TEXT("fired by BP_CueUser"));
		TestReason(TEXT("GC_PjcTest_Parent"), EPjcUsageReason::GameplayCue, nullptr, TEXT("GameplayCue.PjcTest.Parent.Child"));
		TestReason(TEXT("GC_PjcTest_Native"), EPjcUsageReason::GameplayCue, nullptr, TEXT("named in source or config"));
		TestReason(TEXT("GC_PjcTest_Unfired"), EPjcUsageReason::GameplayCueNotFired, nullptr, TEXT("GameplayCue.PjcTest.Unfired"));
		TestReason(TEXT("GC_PjcTest_ByUnused"), EPjcUsageReason::GameplayCueNotFired, nullptr, nullptr);
		TestReason(TEXT("GC_PjcTest_Outside"), EPjcUsageReason::GameplayCueNotFired, nullptr, nullptr);
		const FPjcAssetUsage* CueOutside = Usage.Find(PackageOf(Fixture, TEXT("GC_PjcTest_Outside")));
		const FPjcAssetUsage* CueInside = Usage.Find(PackageOf(Fixture, TEXT("GC_PjcTest_Unfired")));
		TestTrue(TEXT("cue outside the notify paths"), CueOutside && CueOutside->bOutsideCuePaths);
		TestFalse(TEXT("cue inside the notify paths"), CueInside && CueInside->bOutsideCuePaths);
		FPjcTestFixture::Case(*this, TEXT("GameplayCue reasons"));
	}
	else {
		FPjcTestFixture::Case(*this, TEXT("GameplayCue reasons"), TEXT("GameplayAbilities plugin not loaded"));
	}

	const FPjcAssetUsage* Packaged = Usage.Find(PackageOf(Fixture, TEXT("C_Packaged")));
	if (TestNotNull(TEXT("usage of C_Packaged"), Packaged)) {
		TestTrue(TEXT("C_Packaged kept only by folder label"), Packaged->bFolderLabelOnly && Packaged->bUsed);
	}
	const FPjcAssetUsage* Labeled = Usage.Find(PackageOf(Fixture, TEXT("C_Labeled")));
	if (TestNotNull(TEXT("usage of C_Labeled"), Labeled)) {
		TestFalse(TEXT("C_Labeled unused, its label does not package it"), Labeled->bUsed || Labeled->bFolderLabelOnly);
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPjcTestScanResult, "ProjectCleaner.Scan.Result", PJC_TEST_FLAGS)

bool FPjcTestScanResult::RunTest(const FString& Parameters) {
	if (!FPjcTestFixture::IsTestHost()) {
		AddInfo(TEXT("Skipped, fixture tests run only in test host projects"));
		return true;
	}

	FPjcScopedScanSettings ScopedSettings {false};

	FPjcTestFixture Fixture;
	if (!Fixture.Build(*this)) return false;

	// unused redirector, like the engine leaves behind after a move (the fixture has saved ones only in its Lyra layout).
	// Kept in memory and taken out of the registry at the end, the engine deletes redirectors only when loaded from disk.
	const FString RedirectorPackageName = FPjcTestFixture::RootPath() / TEXT("Redirectors/R_Test");
	UObjectRedirector* Redirector = NewObject<UObjectRedirector>(CreatePackage(*RedirectorPackageName), TEXT("R_Test"), RF_Public | RF_Standalone);
	Redirector->DestinationObject = FSoftObjectPath {Fixture.ObjectPath(TEXT("C_UnusedLeaf"))}.ResolveObject();
	FAssetRegistryModule::AssetCreated(Redirector);
	// registry before 5.5 unregisters the redirection on delete but does not register it on create (ensure)
#if ENGINE_MAJOR_VERSION < 5 || (ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION == 0)
	GRedirectCollector.AddAssetPathRedirection(FName {*Redirector->GetPathName()}, FName {*Fixture.ObjectPath(TEXT("C_UnusedLeaf"))});
#elif ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION < 5
	GRedirectCollector.AddAssetPathRedirection(FSoftObjectPath {Redirector}, FSoftObjectPath {Fixture.ObjectPath(TEXT("C_UnusedLeaf"))});
#endif
	ON_SCOPE_EXIT {
		// garbage collection frees it
		FAssetRegistryModule::AssetDeleted(Redirector);
		Redirector->DestinationObject = nullptr;
		Redirector->ClearFlags(RF_Public | RF_Standalone);
	};

	int32 NumBroadcasts = 0;
	const FDelegateHandle Handle = UPjcSubsystem::OnScanFinished().AddLambda([&NumBroadcasts]() {
		++NumBroadcasts;
	});
	const bool bScanned = UPjcSubsystem::Scan(false);
	UPjcSubsystem::OnScanFinished().Remove(Handle);

	TestTrue(TEXT("scan made a result"), bScanned);
	TestEqual(TEXT("scan finished broadcast once"), NumBroadcasts, 1);

	const FPjcScanResult& Result = UPjcSubsystem::GetScanResult();
	TestTrue(TEXT("result is valid"), Result.IsValid());

	// every place a file names an asset, for the Source & config list of Assets: the fixture config names C_Indirect on line 2
	const TArray<FPjcSourceRef>* SourceRefs = Result.SourceRefs.Find(PackageOf(Fixture, TEXT("C_Indirect")));
	if (TestNotNull(TEXT("source places of C_Indirect"), SourceRefs)) {
		const bool bConfigLine = SourceRefs->ContainsByPredicate([](const FPjcSourceRef& Ref) {
			return Ref.File.EndsWith(TEXT("PjcTests.ini")) && Ref.Line == 2 && FPaths::IsRelative(Ref.File);
		});
		TestTrue(TEXT("C_Indirect named in PjcTests.ini on line 2, relative to the project"), bConfigLine);
	}

	// same answers as the separate queries
	TArray<FAssetData> AssetsAll;
	TArray<FAssetData> AssetsUsed;
	TArray<FAssetData> AssetsUnused;
	UPjcSubsystem::GetAssetsAll(AssetsAll);
	UPjcSubsystem::GetAssetsUsed(AssetsUsed, false);
	UPjcSubsystem::GetAssetsUnused(AssetsUnused, false);
	// redirectors are not content: own list, and out of every other list
	const TSet<FString> Redirectors = ToObjectPaths(Result.Redirectors);
	const auto WithoutRedirectors = [&Redirectors](const TArray<FAssetData>& Assets) {
		return ToObjectPaths(Assets).Difference(Redirectors);
	};
	const FName RedirectorPackage {*RedirectorPackageName};
	const auto IsRedirectorPackage = [&RedirectorPackage](const FAssetData& Asset) {
		return Asset.PackageName == RedirectorPackage;
	};
	TestTrue(TEXT("R_Test in redirectors"), Result.Redirectors.ContainsByPredicate(IsRedirectorPackage));
	TestFalse(TEXT("R_Test not in assets"), Result.Assets.ContainsByPredicate(IsRedirectorPackage));
	TestFalse(TEXT("R_Test not in unused"), Result.Unused.ContainsByPredicate(IsRedirectorPackage));
	TestFalse(TEXT("R_Test has no size"), Result.Sizes.Contains(RedirectorPackage));
	TestTrue(TEXT("R_Test keeps its usage"), Result.Usage.Contains(RedirectorPackage));
	TestFalse(TEXT("R_Test is no unused asset"), AssetsUnused.ContainsByPredicate(IsRedirectorPackage));
	TestFalse(TEXT("R_Test is no asset"), AssetsAll.ContainsByPredicate(IsRedirectorPackage));
	TestTrue(TEXT("redirectors are not in assets"), ToObjectPaths(Result.Assets).Intersect(Redirectors).Num() == 0);
	TestEqual(TEXT("result assets"), ToObjectPaths(Result.Assets).Num(), WithoutRedirectors(AssetsAll).Num());
	TestTrue(TEXT("result used assets"), ToObjectPaths(Result.Used).Difference(ToObjectPaths(AssetsUsed)).Num() == 0);
	TestTrue(TEXT("result unused assets"), ToObjectPaths(Result.Unused).Difference(ToObjectPaths(AssetsUnused)).Num() == 0);
	TestEqual(TEXT("result unused count"), Result.Unused.Num(), WithoutRedirectors(AssetsUnused).Num());

	// every scanned asset is used or unused, has usage and a size; chains keep their redirectors
	TestEqual(TEXT("used and unused cover every asset"), Result.Used.Num() + Result.Unused.Num(), Result.Assets.Num());
	TestEqual(TEXT("usage of every asset and redirector"), Result.Usage.Num(), Result.Assets.Num() + Result.Redirectors.Num());
	TestEqual(TEXT("size of every asset"), Result.Sizes.Num(), Result.Assets.Num());
	for (const auto& Asset : Result.Unused) {
		TestFalse(*FString::Printf(TEXT("%s unused in usage"), *Asset.PackageName.ToString()), Result.IsUsed(Asset.PackageName));
	}

	const FName UnusedLeaf = PackageOf(Fixture, TEXT("C_UnusedLeaf"));
	TestFalse(TEXT("C_UnusedLeaf unused"), Result.IsUsed(UnusedLeaf));
	TestTrue(TEXT("C_UnusedLeaf has a size"), Result.GetSize(UnusedLeaf) > 0);
	TestTrue(TEXT("PAL_Root used"), Result.IsUsed(PackageOf(Fixture, TEXT("PAL_Root"))));

	// status: game use, editor only use, unused
	TestEqual(TEXT("status of every asset"), Result.Status.Num(), Result.Assets.Num());
	int32 NumUnusedStatus = 0;
	for (const auto& Pair : Result.Status) {
		NumUnusedStatus += Pair.Value == EPjcAssetStatus::Unused ? 1 : 0;
	}
	TestEqual(TEXT("unused status of every unused asset"), NumUnusedStatus, Result.Unused.Num());
	const auto TestStatus = [&](const TCHAR* Name, const EPjcAssetStatus Status, const EPjcUsageReason ChainReason) {
		const FName Package = PackageOf(Fixture, Name);
		TestEqual(*FString::Printf(TEXT("%s status"), Name), static_cast<int32>(Result.GetStatus(Package)), static_cast<int32>(Status));
		const int32 ChainActual = static_cast<int32>(Result.GetChainReason(Package));
		TestEqual(*FString::Printf(TEXT("%s chain reason"), Name), ChainActual, static_cast<int32>(ChainReason));
	};
	// labels cook nothing themselves; without cook rules what they list or keep ships only through other references
	TestStatus(TEXT("PAL_Root"), EPjcAssetStatus::EditorOnly, EPjcUsageReason::Primary);
	TestStatus(TEXT("OL_Chain"), EPjcAssetStatus::EditorOnly, EPjcUsageReason::Primary);
	TestStatus(TEXT("C_ChainLeaf"), EPjcAssetStatus::EditorOnly, EPjcUsageReason::Primary);
	TestStatus(TEXT("C_Labeled"), EPjcAssetStatus::Unused, EPjcUsageReason::None);
	TestStatus(TEXT("C_PjcSplash"), EPjcAssetStatus::EditorOnly, EPjcUsageReason::Splash);
	TestStatus(TEXT("C_PjcPreset"), EPjcAssetStatus::EditorOnly, EPjcUsageReason::Megascans);
	if (FPjcTestFixture::HasEngineNamed()) {
		TestStatus(TEXT("C_EngineNamed"), EPjcAssetStatus::Review, EPjcUsageReason::EngineContentOnly);
	}
	else {
		TestStatus(TEXT("C_EngineNamed"), EPjcAssetStatus::Unused, EPjcUsageReason::None);
	}
	TestStatus(TEXT("C_Packaged"), EPjcAssetStatus::Used, EPjcUsageReason::FolderLabel);
	TestStatus(TEXT("PAL_Packaged"), EPjcAssetStatus::EditorOnly, EPjcUsageReason::Primary);
	TestStatus(TEXT("PAL_Explicit"), EPjcAssetStatus::EditorOnly, EPjcUsageReason::Primary);
	TestStatus(TEXT("C_Explicit"), EPjcAssetStatus::Used, EPjcUsageReason::Primary);
	TestTrue(TEXT("C_Labeled listed by its folder label"), Result.FolderLabelUnused.Contains(PackageOf(Fixture, TEXT("C_Labeled"))));
	TestEqual(TEXT("unused assets folder labels list: C_Labeled, BP_Labeled"), Result.FolderLabelUnused.Num(), 2);
	TestStatus(TEXT("BP_Primary"), EPjcAssetStatus::Used, EPjcUsageReason::Primary);
	TestStatus(TEXT("C_Indirect"), EPjcAssetStatus::Used, EPjcUsageReason::Indirect);
	TestStatus(TEXT("C_Indirect_fr"), EPjcAssetStatus::Used, EPjcUsageReason::Localized);
	TestStatus(TEXT("C_AlwaysCooked"), EPjcAssetStatus::Used, EPjcUsageReason::ConfigFolder);
	TestStatus(TEXT("C_Unused_fr"), EPjcAssetStatus::Unused, EPjcUsageReason::None);
	TestStatus(TEXT("EUB_Tool"), EPjcAssetStatus::EditorOnly, EPjcUsageReason::Editor);
	// named only in files the editor reads
	TestStatus(TEXT("C_InPython"), EPjcAssetStatus::EditorOnly, EPjcUsageReason::EditorSource);
	TestStatus(TEXT("C_InEditorCode"), EPjcAssetStatus::EditorOnly, EPjcUsageReason::EditorSource);
	TestStatus(TEXT("C_InEditorConfig"), EPjcAssetStatus::EditorOnly, EPjcUsageReason::EditorSource);
	TestStatus(TEXT("C_InPlatformConfig"), EPjcAssetStatus::Used, EPjcUsageReason::Indirect);
	TestStatus(TEXT("C_UnusedLeaf"), EPjcAssetStatus::Unused, EPjcUsageReason::None);
	// named in code
	for (const TCHAR* Name :
		 {TEXT("C_CodeFull"),
		  TEXT("BP_CodeClass"),
		  TEXT("BP_CodeDoor"),
		  TEXT("C_CodeMacro"),
		  TEXT("C_CodeSplit"),
		  TEXT("C_CodeCase"),
		  TEXT("C_CodeTwin"),
		  TEXT("C_CodeTwinB"),
		  TEXT("C_PluginMacro"),
		  TEXT("C_PluginConfig")}) {
		TestStatus(Name, EPjcAssetStatus::Used, EPjcUsageReason::Indirect);
	}
	TestStatus(TEXT("C_CodePython"), EPjcAssetStatus::EditorOnly, EPjcUsageReason::EditorSource);
	for (const TCHAR* Name :
		 {TEXT("C_CodeMacroOther"), TEXT("C_CodeSplitOther"), TEXT("C_CodeBuilt"), TEXT("C_CodeFormat"), TEXT("C_PluginMacroOther")}) {
		TestStatus(Name, EPjcAssetStatus::Review, EPjcUsageReason::FolderInCode);
	}
	for (const TCHAR* Name : {TEXT("C_CodeBuiltSub"), TEXT("C_CodeWord"), TEXT("C_CodeLonger")}) {
		TestStatus(Name, EPjcAssetStatus::Unused, EPjcUsageReason::None);
	}
	// Source & config lists every asset of a shared name, with the line
	const TArray<FPjcSourceRef>* TwinRefs = Result.SourceRefs.Find(PackageOf(Fixture, TEXT("C_CodeTwinB")));
	TestTrue(TEXT("C_CodeTwinB listed in Source & config"), TwinRefs && TwinRefs->ContainsByPredicate([](const FPjcSourceRef& Ref) {
		return Ref.File.EndsWith(TEXT("PjcTestCode.cpp")) && Ref.Line == 13;
	}));
	if (Fixture.HasCues()) {
		TestStatus(TEXT("GC_PjcTest_Fired"), EPjcAssetStatus::Used, EPjcUsageReason::GameplayCue);
		for (const auto& Name : Fixture.ReviewNames()) {
			if (!Name.StartsWith(TEXT("GC_"))) continue;
			TestStatus(*Name, EPjcAssetStatus::Review, EPjcUsageReason::GameplayCueNotFired);
		}
		TestStatus(TEXT("BP_CueUnused"), EPjcAssetStatus::Unused, EPjcUsageReason::None);

		// marked unused (Issues): no review reason keeps it, so it is unused; without the mark it is to review again
		UPjcAssetExcludeSettings* Exclusions = GetMutableDefault<UPjcAssetExcludeSettings>();
		const TArray<TSoftObjectPtr<UObject>> MarksBefore = Exclusions->MarkedUnusedAssets;
		const FName Unfired = PackageOf(Fixture, TEXT("GC_PjcTest_Unfired"));
		const FString UnfiredPath = Unfired.ToString() + TEXT(".") + FPackageName::GetShortName(Unfired);
		// a mark of an asset that is gone comes off at the next scan
		Exclusions->MarkedUnusedAssets = {
		  TSoftObjectPtr<UObject> {FSoftObjectPath {UnfiredPath}}, TSoftObjectPtr<UObject> {FSoftObjectPath {TEXT("/Game/PjcGone/C_Gone.C_Gone")}}
		};
		UPjcSubsystem::Scan(false);
		TestEqual(TEXT("mark of a deleted asset removed"), Exclusions->MarkedUnusedAssets.Num(), 1);
		TestStatus(TEXT("GC_PjcTest_Unfired"), EPjcAssetStatus::Unused, EPjcUsageReason::None);
		TestTrue(TEXT("marked unused listed as a mark"), Result.MarkedUnusedRoots.Contains(Unfired));
		TestStatus(TEXT("GC_PjcTest_Outside"), EPjcAssetStatus::Review, EPjcUsageReason::GameplayCueNotFired);
		Exclusions->MarkedUnusedAssets = MarksBefore;
		UPjcSubsystem::Scan(false);
		TestStatus(TEXT("GC_PjcTest_Unfired"), EPjcAssetStatus::Review, EPjcUsageReason::GameplayCueNotFired);
		TestFalse(TEXT("no mark after it is removed"), Result.MarkedUnusedRoots.Contains(Unfired));
	}

	// overview: every asset counted once by status, by reason and by class
	const FPjcOverview Overview = FPjcOverview::Make(Result);
	TestEqual(TEXT("overview all"), Overview.All.Num, Result.Assets.Num());
	const int32 NumByStatus = Overview.Used.Num + Overview.EditorOnly.Num + Overview.Review.Num + Overview.Unused.Num;
	TestEqual(TEXT("overview by status"), NumByStatus, Overview.All.Num);
	TestEqual(TEXT("overview unused"), Overview.Unused.Num, Result.Unused.Num());
	int32 NumByReason = 0;
	int64 SizeByReason = 0;
	const FPjcOverview::FReason* Unreferenced = nullptr;
	const FPjcOverview::FReason* Indirect = nullptr;
	for (const auto& Row : Overview.Reasons) {
		NumByReason += Row.Total.Num;
		SizeByReason += Row.Total.Size;
		Unreferenced = Row.Reason == EPjcUsageReason::None ? &Row : Unreferenced;
		Indirect = Row.Reason == EPjcUsageReason::Indirect ? &Row : Indirect;
	}
	// reasons tell why assets are used: unused and review ones are not counted
	TestEqual(TEXT("overview by reason"), NumByReason, Overview.Used.Num + Overview.EditorOnly.Num);
	TestEqual(TEXT("overview size by reason"), SizeByReason, Overview.Used.Size + Overview.EditorOnly.Size);
	TestTrue(TEXT("overview has no unused reason"), Unreferenced == nullptr);
	TestTrue(TEXT("overview source and config reason"), Indirect && Indirect->Total.Num > 0);
	int32 NumByClass = 0;
	for (int32 Index = 0; Index < Overview.Classes.Num(); ++Index) {
		const FPjcOverview::FClass& Class = Overview.Classes[Index];
		NumByClass += Class.Total.Num;
		const int64 SizeSum = Class.SizeUsed + Class.SizeEditorOnly + Class.SizeReview + Class.SizeUnused;
		TestEqual(*FString::Printf(TEXT("%s size by status"), *Class.Name.ToString()), SizeSum, Class.Total.Size);
		TestTrue(TEXT("classes biggest first"), Index == 0 || Overview.Classes[Index - 1].Total.Size >= Class.Total.Size);
	}
	TestEqual(TEXT("overview by class"), NumByClass, Overview.All.Num);
	const int32 MaxLargest = FMath::Min(Result.Unused.Num(), static_cast<int32>(FPjcOverview::MaxLargestUnused));
	TestEqual(TEXT("largest unused"), Overview.LargestUnused.Num(), MaxLargest);
	for (int32 Index = 1; Index < Overview.LargestUnused.Num(); ++Index) {
		TestTrue(TEXT("largest unused biggest first"), Overview.LargestUnused[Index - 1].Size >= Overview.LargestUnused[Index].Size);
	}
	TestTrue(TEXT("unused folders found"), Overview.UnusedFolders.Num() > 0);
	for (const auto& Folder : Overview.UnusedFolders) {
		TestTrue(*FString::Printf(TEXT("%s mostly unused"), *Folder.Path), Folder.Unused.Size * 2 >= Folder.All.Size && Folder.Unused.Num > 0);
		const bool bParentListed = Overview.UnusedFolders.ContainsByPredicate([&Folder](const FPjcOverview::FFolder& Other) {
			return Folder.Path.StartsWith(Other.Path + TEXT("/"));
		});
		TestFalse(*FString::Printf(TEXT("%s parent not listed"), *Folder.Path), bParentListed);
	}

	// issues: same answers as the separate queries
	TestSetEqual(*this, TEXT("result external files"), FixtureFiles(Result.FilesExternal), Normalized({Fixture.ExternalFile()}));
	TestSetEqual(*this, TEXT("result kept external files"), FixtureFiles(Result.FilesExternalKept), Normalized({Fixture.ExternalExcludedFile()}));
	TestSetEqual(*this, TEXT("result corrupted files"), FixtureFiles(Result.FilesCorrupted), Normalized({Fixture.CorruptedFile()}));
	TestSetEqual(*this, TEXT("result empty folders"), FixtureFiles(Result.FoldersEmpty), Normalized(Fixture.EmptyFolders()));

	// project changes after the scan: an asset added and removed outside Project Cleaner, a new scan starts over
	TestEqual(TEXT("no change right after the scan"), UPjcSubsystem::GetChangesSinceScan().Num(), 0);
	const FString ChangedPackageName = FPjcTestFixture::RootPath() / TEXT("Misc/C_Changed");
	UCurveFloat* Changed = NewObject<UCurveFloat>(CreatePackage(*ChangedPackageName), TEXT("C_Changed"), RF_Public | RF_Standalone);
	FAssetRegistryModule::AssetCreated(Changed);
	TestEqual(TEXT("added asset counted"), UPjcSubsystem::GetChangesSinceScan().NumAdded, 1);
	FAssetRegistryModule::AssetDeleted(Changed);
	Changed->ClearFlags(RF_Public | RF_Standalone);
	TestEqual(TEXT("removed asset counted"), UPjcSubsystem::GetChangesSinceScan().NumRemoved, 1);
	const bool bRecent = UPjcSubsystem::GetChangesSinceScan().Recent.Contains(FName {*ChangedPackageName});
	TestTrue(TEXT("changed package listed"), bRecent);
	TestTrue(TEXT("scanned again"), UPjcSubsystem::Scan(false));
	TestEqual(TEXT("no change after the new scan"), UPjcSubsystem::GetChangesSinceScan().Num(), 0);

	// what the Scan settings pickers offer
	TArray<FPjcPickerItem> Picked;
	SPjcScanSettings::GetPickerItems(FName {TEXT("ExcludedClasses")}, Picked);
	const FPjcPickerItem* CurveClass = Picked.FindByPredicate([](const FPjcPickerItem& Item) {
		return Item.Value == UCurveFloat::StaticClass()->GetPathName();
	});
	TestTrue(TEXT("picker classes with their assets"), CurveClass && CurveClass->Sort > 0 && CurveClass->Label == TEXT("CurveFloat"));
	SPjcScanSettings::GetPickerItems(FName {TEXT("ExcludedFolders")}, Picked);
	const bool bFolder = Picked.ContainsByPredicate([](const FPjcPickerItem& Item) {
		return Item.Value == FPjcTestFixture::RootPath() / TEXT("Unused");
	});
	TestTrue(TEXT("picker folders"), bFolder);
	SPjcScanSettings::GetPickerItems(FName {TEXT("ExcludedAssets")}, Picked);
	TestEqual(TEXT("picker assets"), Picked.Num(), UPjcSubsystem::GetScanResult().Assets.Num());

	// a window follows the scan step by step; a cancel keeps the last result
	TSet<int32> StepsFound;
	FPjcScanProgress Progress;
	Progress.OnFound = [&StepsFound](const EPjcScanStep Step, const FString& Found) {
		StepsFound.Add(static_cast<int32>(Step));
	};
	TestTrue(TEXT("scanned with progress"), UPjcSubsystem::Scan(false, &Progress));
	// every step up to Files (Cook check only with a cook)
	for (int32 Step = 0; Step <= static_cast<int32>(EPjcScanStep::Files); ++Step) {
		TestTrue(*FString::Printf(TEXT("step %d found"), Step), StepsFound.Contains(Step));
	}
	const FDateTime LastTime = UPjcSubsystem::GetScanResult().Time;
	FPjcScanProgress Cancel;
	Cancel.bCancelRequested = true;
	TestFalse(TEXT("canceled scan"), UPjcSubsystem::Scan(false, &Cancel));
	TestTrue(TEXT("cancel told"), Cancel.bCanceled);
	TestEqual(TEXT("last result stays"), UPjcSubsystem::GetScanResult().Time, LastTime);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPjcTestScanDraft, "ProjectCleaner.Scan.Draft", PJC_TEST_FLAGS)

bool FPjcTestScanDraft::RunTest(const FString& Parameters) {
	if (!FPjcTestFixture::IsTestHost()) {
		AddInfo(TEXT("Skipped, writes DefaultEditor.ini, runs only in test host projects"));
		return true;
	}

	FPjcScopedScanSettings ScopedSettings {false};
	FPjcScanDraft::Revert();
	TestFalse(TEXT("draft starts as the settings"), FPjcScanDraft::IsChanged());

	// not edited yet: follows the settings when they change elsewhere
	ScopedSettings.Settings->bUnregisteredPrimaryUsed = false;
	TestFalse(TEXT("draft follows settings until edited"), FPjcScanDraft::Get().bUnregisteredPrimaryUsed || FPjcScanDraft::IsChanged());
	ScopedSettings.Settings->bUnregisteredPrimaryUsed = true;

	// editing the draft leaves the settings alone until applied
	FPjcScanDraft::Get().bUnregisteredPrimaryUsed = false;
	FPjcScanDraft::NotifyEdited();
	TestTrue(TEXT("edited draft is changed"), FPjcScanDraft::IsChanged());
	TestTrue(TEXT("settings untouched by the draft"), ScopedSettings.Settings->bUnregisteredPrimaryUsed);
	FPjcScanDraft::Revert();
	TestFalse(TEXT("undo back to the settings"), FPjcScanDraft::IsChanged());
	TestTrue(TEXT("undo restores the value"), FPjcScanDraft::Get().bUnregisteredPrimaryUsed);

	FPjcScanDraft::Get().bCinematicAssetsUsed = false;
	UPjcAssetExcludeSettings* Exclusions = GetMutableDefault<UPjcAssetExcludeSettings>();
	const TArray<TSoftClassPtr<UObject>> ClassesBefore = Exclusions->ExcludedClasses;
	FPjcScanDraft::Get().ExcludedClasses.Add(UCurveFloat::StaticClass()->GetPathName());
	FPjcScanDraft::NotifyEdited();
	FPjcScanDraft::Get().ApplyToSettings();
	TestFalse(TEXT("applied draft is not changed"), FPjcScanDraft::IsChanged());
	TestFalse(TEXT("applied to settings"), ScopedSettings.Settings->bCinematicAssetsUsed);
	TestTrue(TEXT("excluded class applied"), Exclusions->ExcludedClasses.Contains(TSoftClassPtr<UObject> {UCurveFloat::StaticClass()}));

	// the old Always used classes move into the excluded classes once
	Exclusions->ExcludedClasses = ClassesBefore;
	ScopedSettings.Settings->UsedClasses = {UCurveFloat::StaticClass()};
	TestEqual(
		TEXT("always used classes moved"), UPjcSubsystem::MoveUsedClassesToExclusions(), ClassesBefore.Contains(UCurveFloat::StaticClass()) ? 0 : 1
	);
	TestEqual(TEXT("always used classes empty after the move"), ScopedSettings.Settings->UsedClasses.Num(), 0);
	TestTrue(TEXT("moved into the excluded classes"), Exclusions->ExcludedClasses.Contains(TSoftClassPtr<UObject> {UCurveFloat::StaticClass()}));
	Exclusions->ExcludedClasses = ClassesBefore;
	PjcShim::UpdateDefaultConfigFile(Exclusions);

	TestTrue(TEXT("plugin defaults"), FPjcScanDraft {}.bUnregisteredPrimaryUsed && FPjcScanDraft {}.bCinematicAssetsUsed);

	// DefaultEditor.ini back to what it was
	ScopedSettings.Settings->bCinematicAssetsUsed = true;
	ScopedSettings.Settings->UsedClasses.Reset();
	PjcShim::UpdateDefaultConfigFile(ScopedSettings.Settings);
	FPjcScanDraft::Revert();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPjcTestExclusionsMoved, "ProjectCleaner.Settings.ExclusionsMoved", PJC_TEST_FLAGS)

bool FPjcTestExclusionsMoved::RunTest(const FString& Parameters) {
	if (!FPjcTestFixture::IsTestHost()) {
		AddInfo(TEXT("Skipped, writes DefaultEditor.ini, runs only in test host projects"));
		return true;
	}

	UPjcAssetExcludeSettings* Settings = GetMutableDefault<UPjcAssetExcludeSettings>();
	const TArray<FDirectoryPath> SavedFolders = Settings->ExcludedFolders;
	const TArray<TSoftClassPtr<UObject>> SavedClasses = Settings->ExcludedClasses;
	const TArray<TSoftObjectPtr<UObject>> SavedAssets = Settings->ExcludedAssets;
	Settings->ExcludedFolders = {FDirectoryPath {TEXT("/Game/PjcKept")}};
	Settings->ExcludedClasses.Reset();
	Settings->ExcludedAssets.Reset();

	// what versions before 3.1 saved per user
	const FString Section = UPjcAssetExcludeSettings::StaticClass()->GetPathName();
	GConfig->SetArray(*Section, TEXT("ExcludedFolders"), {TEXT("(Path=\"/Game/PjcMoved\")"), TEXT("(Path=\"/Game/PjcKept\")")}, GEditorPerProjectIni);
	GConfig->SetArray(*Section, TEXT("ExcludedClasses"), {TEXT("/Script/Engine.CurveFloat")}, GEditorPerProjectIni);
	GConfig->SetArray(*Section, TEXT("ExcludedAssets"), {TEXT("/Game/PjcMoved/C_Moved.C_Moved")}, GEditorPerProjectIni);

	TestEqual(TEXT("moved entries, the one already shared is not doubled"), UPjcSubsystem::MoveExclusionsToProject(), 3);
	TestEqual(TEXT("folders"), Settings->ExcludedFolders.Num(), 2);
	TestTrue(TEXT("moved folder"), Settings->ExcludedFolders.ContainsByPredicate([](const FDirectoryPath& Dir) {
		return Dir.Path == TEXT("/Game/PjcMoved");
	}));
	const FString MovedClass = Settings->ExcludedClasses.Num() == 1 ? Settings->ExcludedClasses[0].ToSoftObjectPath().ToString() : FString {};
	const FString MovedAsset = Settings->ExcludedAssets.Num() == 1 ? Settings->ExcludedAssets[0].ToSoftObjectPath().ToString() : FString {};
	TestEqual(TEXT("moved class"), MovedClass, FString {TEXT("/Script/Engine.CurveFloat")});
	TestEqual(TEXT("moved asset"), MovedAsset, FString {TEXT("/Game/PjcMoved/C_Moved.C_Moved")});

	TArray<FString> Left;
	GConfig->GetArray(*Section, TEXT("ExcludedFolders"), Left, GEditorPerProjectIni);
	TestEqual(TEXT("per user settings emptied"), Left.Num(), 0);
	TestEqual(TEXT("moves only once"), UPjcSubsystem::MoveExclusionsToProject(), 0);

	// file exclusions are shared too
	UPjcFileExcludeSettings* FileSettings = GetMutableDefault<UPjcFileExcludeSettings>();
	const TArray<FFilePath> SavedFiles = FileSettings->ExcludedFiles;
	const TArray<FString> SavedExtensions = FileSettings->ExcludedExtensions;
	FileSettings->ExcludedFiles.Reset();
	FileSettings->ExcludedExtensions = {TEXT("md")};
	const FString FileSection = UPjcFileExcludeSettings::StaticClass()->GetPathName();
	GConfig->SetArray(*FileSection, TEXT("ExcludedFiles"), {TEXT("(FilePath=\"Content/PjcMoved/notes.txt\")")}, GEditorPerProjectIni);
	GConfig->SetArray(*FileSection, TEXT("ExcludedExtensions"), {TEXT("md"), TEXT("zip")}, GEditorPerProjectIni);
	TestEqual(TEXT("moved file exclusions, the shared extension is not doubled"), UPjcSubsystem::MoveExclusionsToProject(), 2);
	const FString MovedFile = FileSettings->ExcludedFiles.Num() == 1 ? FileSettings->ExcludedFiles[0].FilePath : FString {};
	TestEqual(TEXT("moved file"), MovedFile, FString {TEXT("Content/PjcMoved/notes.txt")});
	TestTrue(TEXT("moved extension"), FileSettings->ExcludedExtensions.Contains(TEXT("zip")) && FileSettings->ExcludedExtensions.Num() == 2);
	GConfig->GetArray(*FileSection, TEXT("ExcludedExtensions"), Left, GEditorPerProjectIni);
	TestEqual(TEXT("per user file settings emptied"), Left.Num(), 0);
	FileSettings->ExcludedFiles = SavedFiles;
	FileSettings->ExcludedExtensions = SavedExtensions;
	PjcShim::UpdateDefaultConfigFile(FileSettings);

	Settings->ExcludedFolders = SavedFolders;
	Settings->ExcludedClasses = SavedClasses;
	Settings->ExcludedAssets = SavedAssets;
	PjcShim::UpdateDefaultConfigFile(Settings);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPjcTestCookShipped, "ProjectCleaner.Cook.Shipped", PJC_TEST_FLAGS)

bool FPjcTestCookShipped::RunTest(const FString& Parameters) {
	if (!FPjcTestFixture::IsTestHost()) {
		AddInfo(TEXT("Skipped, writes a cook into Saved/Cooked, runs only in test host projects"));
		return true;
	}

	FPjcScopedScanSettings ScopedSettings {false};
	FPjcTestFixture Fixture;
	if (!Fixture.Build(*this)) return false;
	if (!TestTrue(TEXT("scanned"), UPjcSubsystem::Scan(false))) return false;
	const FPjcScanResult& Result = UPjcSubsystem::GetScanResult();

	// a cook as the cooker leaves it: a development asset registry, negative size for what it did not cook
	const FString PlatformDir = FPjcCookInfo::GetCookedDir() / TEXT("PjcTestPlatform");
	const FString RegistryFile = PlatformDir / FApp::GetProjectName() / TEXT("Metadata") / TEXT("DevelopmentAssetRegistry.bin");
	// Saved/Cooked goes too when the test made it
	const bool bCookedDirExisted = IFileManager::Get().DirectoryExists(*FPjcCookInfo::GetCookedDir());
	ON_SCOPE_EXIT {
		IFileManager::Get().DeleteDirectory(*(bCookedDirExisted ? PlatformDir : FPjcCookInfo::GetCookedDir()), false, true);
	};
	{
		FAssetRegistryState State;
		const auto AddPackage = [&State](const FName Package, const int64 DiskSize) {
			State.CreateOrGetAssetPackageData(Package)->DiskSize = DiskSize;
		};
		// made from the editor package as it is now: same saved hash (guid before 5.4)
		const FName Primary = PackageOf(Fixture, TEXT("BP_Primary"));
		*State.CreateOrGetAssetPackageData(Primary) = PjcShim::GetAssetPackageData(Primary);
		AddPackage(PackageOf(Fixture, TEXT("BP_Primary")), 1000);
		AddPackage(FName {TEXT("/Script/Engine")}, 0);
		AddPackage(PackageOf(Fixture, TEXT("C_UnusedLeaf")), 77);
		AddPackage(PackageOf(Fixture, TEXT("OL_UnusedRoot")), 88);
		// editor only by its references (a label keeps it), but packaged
		AddPackage(PackageOf(Fixture, TEXT("C_ChainLeaf")), 55);
		AddPackage(PackageOf(Fixture, TEXT("EUB_Tool")), -1);
		AddPackage(FName {TEXT("/Engine/PjcTest/EngineThing")}, 500);
		AddPackage(FName {*(FPjcTestFixture::RootPath() / TEXT("_Generated_/Cell"))}, 10);
		AddPackage(FName {*(FPjcTestFixture::RootPath() / TEXT("DeletedSince"))}, 20);

		FAssetRegistrySerializationOptions Options;
		Options.bSerializeAssetRegistry = true;
		Options.bSerializePackageData = true;
		TArray<uint8> Bytes;
		FMemoryWriter Writer {Bytes};
		State.Serialize(Writer, Options);
		TestTrue(TEXT("cook written"), FFileHelper::SaveArrayToFile(Bytes, *RegistryFile));
	}

	const FPjcCookInfo& Cook = FPjcCookInfo::GetLast();
	TestTrue(TEXT("cook found"), Cook.IsValid());
	TestEqual(TEXT("cook platform"), Cook.Platform, FString {TEXT("PjcTestPlatform")});
	TestEqual(TEXT("cooked packages"), Cook.Cooked.Num(), 7);
	TestEqual(TEXT("cooked size"), Cook.Cooked.FindRef(PackageOf(Fixture, TEXT("BP_Primary"))), static_cast<int64>(1000));
	TestFalse(TEXT("not cooked is left out"), Cook.Cooked.Contains(PackageOf(Fixture, TEXT("EUB_Tool"))));

	// the scan made before the cook: its unused assets in the cook were saved before it, so the scan did not check them;
	// assets to review that were not cooked go with the unused ones
	int32 NumReview = 0;
	for (const auto& Pair : Result.Status) {
		NumReview += Pair.Value == EPjcAssetStatus::Review ? 1 : 0;
	}
	FPjcOverview::FShipped Shipped = FPjcOverview::MakeShipped(Result, Cook);
	TestEqual(TEXT("shipped"), Shipped.Shipped.Num, 2);
	TestEqual(TEXT("shipped cooked size"), Shipped.ShippedCooked, static_cast<int64>(1055));
	TestEqual(TEXT("unused shipped, nothing in review yet"), Shipped.UnusedShipped.Num, 0);
	TestEqual(TEXT("used, not shipped"), Shipped.UsedNotShipped.Num, Result.Used.Num() - 2 - NumReview);
	TestEqual(TEXT("unused, not shipped"), Shipped.Unused.Num, Result.Unused.Num() + NumReview);
	TestEqual(TEXT("outside the scan"), Shipped.NumOutside, 1);
	TestEqual(TEXT("outside size"), Shipped.SizeOutside, static_cast<int64>(500));
	TestTrue(TEXT("outside root"), Shipped.OutsideRoots.Num() == 1 && Shipped.OutsideRoots[0].Key == TEXT("/Engine"));
	TestEqual(TEXT("generated"), Shipped.NumGenerated, 1);
	TestEqual(TEXT("deleted since"), Shipped.NumDeleted, 1);
	TestEqual(TEXT("nothing changed since"), Shipped.NumChanged, 0);

	TestFalse(TEXT("script packages left out"), Cook.Cooked.Contains(FName {TEXT("/Script/Engine")}));
	TestTrue(TEXT("saved digest read"), Cook.SavedDigests.FindRef(PackageOf(Fixture, TEXT("BP_Primary"))) != 0);
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 4
	FPjcTestFixture::Case(*this, TEXT("cook saved hash"));
#else
	FPjcTestFixture::Case(*this, TEXT("cook saved hash"), TEXT("UE before 5.4 saves no package hash, the package guid is compared"));
#endif

	// files touched after the cook: changed only when what they were saved with differs, file time when that is not known
	FString PrimaryFile;
	FString LeafFile;
	const bool bPrimaryFile = PjcShim::DoesPackageExist(PackageOf(Fixture, TEXT("BP_Primary")).ToString(), &PrimaryFile);
	const bool bFiles = bPrimaryFile && PjcShim::DoesPackageExist(PackageOf(Fixture, TEXT("C_UnusedLeaf")).ToString(), &LeafFile);
	if (TestTrue(TEXT("asset files"), bFiles)) {
		IFileManager::Get().SetTimeStamp(*PrimaryFile, Cook.Time + FTimespan::FromMinutes(1.0));
		Shipped = FPjcOverview::MakeShipped(Result, Cook);
		TestEqual(TEXT("touched, same content"), Shipped.NumChanged, 0);

		IFileManager::Get().SetTimeStamp(*LeafFile, Cook.Time + FTimespan::FromMinutes(1.0));
		Shipped = FPjcOverview::MakeShipped(Result, Cook);
		TestEqual(TEXT("changed since"), Shipped.NumChanged, 1);
	}

	// not seen by the cook: counts only when the game uses it (new since the cook)
	FString UnusedFile;
	FString IndirectFile;
	const bool bUnusedFile = PjcShim::DoesPackageExist(PackageOf(Fixture, TEXT("C_Unused_fr")).ToString(), &UnusedFile);
	const bool bUnseenFiles = bUnusedFile && PjcShim::DoesPackageExist(PackageOf(Fixture, TEXT("C_Indirect")).ToString(), &IndirectFile);
	if (TestTrue(TEXT("unseen asset files"), bUnseenFiles)) {
		IFileManager::Get().SetTimeStamp(*UnusedFile, Cook.Time + FTimespan::FromMinutes(1.0));
		IFileManager::Get().SetTimeStamp(*IndirectFile, Cook.Time + FTimespan::FromMinutes(1.0));
		Shipped = FPjcOverview::MakeShipped(Result, Cook);
		TestEqual(TEXT("new used asset since"), Shipped.NumChanged, 2);
	}

	// cook check: an unused asset the cook packaged goes to Review with what it uses (C_UnusedLeaf, saved since the
	// cook, so not checked itself). Cleanup keeps both
	if (!TestTrue(TEXT("scanned with the cook"), UPjcSubsystem::Scan(false))) return false;
	const FPjcScanResult& Checked = UPjcSubsystem::GetScanResult();
	const FName UnusedRoot = PackageOf(Fixture, TEXT("OL_UnusedRoot"));
	const FName UnusedLeaf = PackageOf(Fixture, TEXT("C_UnusedLeaf"));
	const FPjcAssetUsage* RootUsage = Checked.Usage.Find(UnusedRoot);
	const bool bPackagedRoot = RootUsage && RootUsage->Reason == EPjcUsageReason::CookPackaged;
	TestTrue(TEXT("packaged by the last cook"), bPackagedRoot && RootUsage->Detail == TEXT("PjcTestPlatform"));
	const int32 ReviewStatus = static_cast<int32>(EPjcAssetStatus::Review);
	TestEqual(TEXT("packaged unused asset in review"), static_cast<int32>(Checked.GetStatus(UnusedRoot)), ReviewStatus);
	TestEqual(TEXT("what it uses in review"), static_cast<int32>(Checked.GetStatus(UnusedLeaf)), ReviewStatus);
	TestEqual(TEXT("cook check platforms"), Checked.CookCheck.Platforms, TArray<FString> {TEXT("PjcTestPlatform")});
	TestEqual(TEXT("cook check packaged"), Checked.CookCheck.NumPackaged, 1);
	// left out by the cook and not saved since: checked, like a real cook that never visits what nothing references.
	// C_Unused_fr was touched after the cook
	TestEqual(TEXT("cook check not checked"), Checked.CookCheck.NumNotChecked, 1);
	TestEqual(TEXT("cook check checked, with the packaged one"), Checked.CookCheck.NumChecked, Checked.Unused.Num() - 1 + 1);
	TArray<FAssetData> UnusedWithCook;
	UPjcSubsystem::GetAssetsUnused(UnusedWithCook, false);
	const auto IsReviewAsset = [&UnusedRoot, &UnusedLeaf](const FAssetData& Asset) {
		return Asset.PackageName == UnusedRoot || Asset.PackageName == UnusedLeaf;
	};
	TestFalse(TEXT("cleanup keeps review assets"), UnusedWithCook.ContainsByPredicate(IsReviewAsset));
	TestEqual(TEXT("packaged review assets are unused, shipped"), FPjcOverview::MakeShipped(Checked, Cook).UnusedShipped.Num, 2);
	// what the cook packaged is not editor only, whatever its references say; what it left out stays editor only
	const FName ChainLeaf = PackageOf(Fixture, TEXT("C_ChainLeaf"));
	TestEqual(TEXT("packaged: used"), static_cast<int32>(Checked.GetStatus(ChainLeaf)), static_cast<int32>(EPjcAssetStatus::Used));
	TestTrue(TEXT("used because the cook packaged it"), Checked.CookShipped.Contains(ChainLeaf));
	const FName Tool = PackageOf(Fixture, TEXT("EUB_Tool"));
	TestEqual(TEXT("left out: editor only"), static_cast<int32>(Checked.GetStatus(Tool)), static_cast<int32>(EPjcAssetStatus::EditorOnly));

	// a build machine's cook, from the setting: its platform from the path
	const FString MachineDir = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("PjcBuildMachine"));
	const FString MachineMetadata = MachineDir / TEXT("Cooked/PjcMachine") / FApp::GetProjectName() / TEXT("Metadata");
	IFileManager::Get().Copy(*(MachineMetadata / TEXT("DevelopmentAssetRegistry.bin")), *RegistryFile);
	UPjcScanSettings* ScanSettings = GetMutableDefault<UPjcScanSettings>();
	ScanSettings->CookMetadataFolder.Path = MachineMetadata;
	const bool bMachineCook = FPjcCookInfo::GetAll().ContainsByPredicate([](const FPjcCookInfo* Other) {
		return Other->Platform == TEXT("PjcMachine (build machine)") && Other->IsValid();
	});
	TestTrue(TEXT("build machine cook read"), bMachineCook);
	ScanSettings->CookMetadataFolder.Path.Reset();
	IFileManager::Get().DeleteDirectory(*MachineDir, false, true);

	IFileManager::Get().DeleteDirectory(*PlatformDir, false, true);
	TestFalse(TEXT("no cook"), FPjcCookInfo::GetLast().IsFound());
	UPjcSubsystem::GetAssetsUnused(UnusedWithCook, false);
	TestTrue(TEXT("unused again without the cook"), UnusedWithCook.ContainsByPredicate(IsReviewAsset));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPjcTestCookAll, "ProjectCleaner.Cook.All", PJC_TEST_FLAGS)

bool FPjcTestCookAll::RunTest(const FString& Parameters) {
	if (!FPjcTestFixture::IsTestHost()) {
		AddInfo(TEXT("Skipped, writes a cook into Saved/Cooked, runs only in test host projects"));
		return true;
	}

	FPjcScopedScanSettings ScopedSettings {false};
	FPjcTestFixture Fixture;
	if (!Fixture.Build(*this)) return false;
	if (!TestTrue(TEXT("scanned"), UPjcSubsystem::Scan(false))) return false;

	const TArray<FAssetData> Assets = UPjcSubsystem::GetScanResult().Assets;
	const int32 NumUnused = UPjcSubsystem::GetScanResult().Unused.Num();
	TestTrue(TEXT("enough unused assets to tell"), NumUnused >= 10);

	// a cook of everything: unused assets too
	const FString PlatformDir = FPjcCookInfo::GetCookedDir() / TEXT("PjcTestCookAll");
	const FString RegistryFile = PlatformDir / FApp::GetProjectName() / TEXT("Metadata") / TEXT("DevelopmentAssetRegistry.bin");
	const bool bCookedDirExisted = IFileManager::Get().DirectoryExists(*FPjcCookInfo::GetCookedDir());
	ON_SCOPE_EXIT {
		IFileManager::Get().DeleteDirectory(*(bCookedDirExisted ? PlatformDir : FPjcCookInfo::GetCookedDir()), false, true);
	};
	{
		FAssetRegistryState State;
		for (const auto& Asset : Assets) {
			State.CreateOrGetAssetPackageData(Asset.PackageName)->DiskSize = 100;
		}
		FAssetRegistrySerializationOptions Options;
		Options.bSerializeAssetRegistry = true;
		Options.bSerializePackageData = true;
		TArray<uint8> Bytes;
		FMemoryWriter Writer {Bytes};
		State.Serialize(Writer, Options);
		TestTrue(TEXT("cook written"), FFileHelper::SaveArrayToFile(Bytes, *RegistryFile));
	}

	// it says nothing about them: not in Review, and not counted as checked
	if (!TestTrue(TEXT("scanned with the cook"), UPjcSubsystem::Scan(false))) return false;
	const FPjcScanResult& Checked = UPjcSubsystem::GetScanResult();
	TestTrue(TEXT("cook of everything found"), Checked.CookCheck.IsCookAll());
	TestEqual(TEXT("its platform"), Checked.CookCheck.PlatformsCookAll, TArray<FString> {TEXT("PjcTestCookAll")});
	TestEqual(TEXT("nothing moved to review"), Checked.CookCheck.NumPackaged, 0);
	TestEqual(TEXT("unused stay unused"), Checked.Unused.Num(), NumUnused);
	TestEqual(TEXT("not counted as checked"), Checked.CookCheck.NumChecked, 0);
	TestEqual(TEXT("not counted as not checked"), Checked.CookCheck.NumNotChecked, 0);
	return true;
}

// Counts the log lines with a text, until it stops
class FPjcTestLogCount final : public FOutputDevice
{
  public:

	explicit FPjcTestLogCount(const FString& InText) : Text(InText) {
		GLog->AddOutputDevice(this);
	}

	virtual ~FPjcTestLogCount() override {
		Stop();
	}

	virtual void Serialize(const TCHAR* Line, ELogVerbosity::Type Verbosity, const FName& Category) override {
		Num += FCString::Stristr(Line, *Text) ? 1 : 0;
	}

	int32 Stop() {
		if (bOpen) {
			GLog->Flush();
			GLog->RemoveOutputDevice(this);
			bOpen = false;
		}
		return Num;
	}

  private:

	FString Text;
	int32 Num = 0;
	bool bOpen = true;
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPjcTestUnusedDelete, "ProjectCleaner.Unused.Delete", PJC_TEST_FLAGS)

bool FPjcTestUnusedDelete::RunTest(const FString& Parameters) {
	if (!FPjcTestFixture::IsTestHost()) {
		AddInfo(TEXT("Skipped, deletes fixture assets, runs only in test host projects"));
		return true;
	}

	FPjcScopedScanSettings ScopedSettings {false};
	FPjcTestFixture Fixture;
	if (!Fixture.Build(*this)) return false;
	if (!TestTrue(TEXT("scanned"), UPjcSubsystem::Scan(false))) return false;
	const FPjcScanResult& Result = UPjcSubsystem::GetScanResult();

	// folders with their unused totals
	const FPjcUnusedTree Tree = FPjcUnusedTree::Make(Result);
	const FString UnusedPath = FPjcTestFixture::RootPath() / TEXT("Unused");
	const TSharedPtr<FPjcUnusedFolder> Root = Tree.Find(TEXT("/Game"));
	const TSharedPtr<FPjcUnusedFolder> Unused = Tree.Find(UnusedPath);
	if (!TestTrue(TEXT("folders found"), Root.IsValid() && Unused.IsValid())) return false;
	TestTrue(TEXT("/Game is the first root"), Tree.Roots.Num() > 0 && Tree.Roots[0] == Root);
	TestTrue(TEXT("unused folder is all unused"), Unused->IsAllListed());
	TestTrue(TEXT("parent has the subfolder totals"), Tree.Find(FPjcTestFixture::RootPath())->Listed.Num >= Unused->Listed.Num);
	for (const auto& EmptyFolder : Fixture.EmptyFolders()) {
		const TSharedPtr<FPjcUnusedFolder> Folder = Tree.Find(UPjcSubsystem::PathConvertToRelative(EmptyFolder));
		TestTrue(*FString::Printf(TEXT("%s marked empty"), *EmptyFolder), Folder.IsValid() && Folder->bEmpty);
	}
	TArray<int32> Direct;
	TArray<int32> WithSubfolders;
	Tree.GetListed(Result, UnusedPath, false, Direct);
	Tree.GetListed(Result, UnusedPath, true, WithSubfolders);
	TestEqual(TEXT("unused with subfolders"), WithSubfolders.Num(), Unused->Listed.Num);
	TestTrue(TEXT("unused directly in the folder"), Direct.Num() > 0 && Direct.Num() < WithSubfolders.Num());

	// every list counts its own assets: unused, used, review and excluded
	const auto NumInSet = [&Result](const EPjcAssetSet Set) {
		int32 Num = 0;
		for (const auto& Asset : Result.Assets) {
			Num += FPjcUnusedTree::IsInSet(Result, Asset.PackageName, Set) ? 1 : 0;
		}
		return Num;
	};
	const int32 NumUsed = NumInSet(EPjcAssetSet::Used);
	const int32 NumReview = NumInSet(EPjcAssetSet::Review);
	TestEqual(TEXT("lists cover every asset"), NumInSet(EPjcAssetSet::Unused) + NumUsed + NumReview, Result.Assets.Num());
	TestEqual(TEXT("unused list"), NumInSet(EPjcAssetSet::Unused), Result.Unused.Num());
	TestEqual(TEXT("review list"), NumReview, Fixture.ReviewNames().Num());
	for (const EPjcAssetSet Set : {EPjcAssetSet::Used, EPjcAssetSet::Review, EPjcAssetSet::Excluded}) {
		const FPjcUnusedTree SetTree = FPjcUnusedTree::Make(Result, Set);
		int32 NumRoots = 0;
		for (const auto& SetRoot : SetTree.Roots) {
			NumRoots += SetRoot->Listed.Num;
		}
		TestEqual(*FString::Printf(TEXT("list %d totals"), static_cast<int32>(Set)), NumRoots, NumInSet(Set));
	}

	// exclusion rules: which one keeps each asset, and that only the rule keeps it
	const auto TestExclusion = [&](const TCHAR* Name, const EPjcExclusionKind Kind) {
		const FPjcExclusion* Exclusion = Result.Excluded.Find(PackageOf(Fixture, Name));
		if (!TestNotNull(*FString::Printf(TEXT("%s excluded"), Name), Exclusion)) return;

		TestEqual(*FString::Printf(TEXT("%s rule"), Name), static_cast<int32>(Exclusion->Kind), static_cast<int32>(Kind));
		TestFalse(*FString::Printf(TEXT("%s unused without its rule"), Name), Exclusion->bUsedAnyway);
	};
	TestExclusion(TEXT("C_ByAsset"), EPjcExclusionKind::Asset);
	TestExclusion(TEXT("C_ByFolder"), EPjcExclusionKind::Folder);
	TestExclusion(TEXT("CLC_ByClass"), EPjcExclusionKind::Class);
	TestEqual(TEXT("excluded list"), NumInSet(EPjcAssetSet::Excluded), Result.Excluded.Num());

	// a used asset that references the selection refuses the delete: it would break
	TArray<FName> Holders;
	FPjcUnusedTree::GetUsedHolders(Result, {PackageOf(Fixture, TEXT("C_ChainLeaf"))}, Holders);
	TestEqual(TEXT("used referencer holds a used asset"), Holders, TArray<FName> {PackageOf(Fixture, TEXT("OL_Chain"))});
	FPjcUnusedTree::GetUsedHolders(Result, {PackageOf(Fixture, TEXT("C_UnusedLeaf"))}, Holders);
	TestEqual(TEXT("nothing used holds an unused asset"), Holders.Num(), 0);

	// the unused asset that references the leaf goes with it
	const FName Leaf = PackageOf(Fixture, TEXT("C_UnusedLeaf"));
	const FName LeafRoot = PackageOf(Fixture, TEXT("OL_UnusedRoot"));
	TArray<FName> Group;
	FPjcUnusedTree::GetDeleteGroup(Result, {Leaf}, Group);
	TestEqual(TEXT("leaf goes with its unused referencer"), Group, TArray<FName> {LeafRoot});
	FPjcUnusedTree::GetDeleteGroup(Result, {LeafRoot}, Group);
	TestEqual(TEXT("nothing references the root"), Group.Num(), 0);

	// deletes exactly the given assets
	TArray<FAssetData> ToDelete;
	for (const auto& Asset : Result.Assets) {
		if (Asset.PackageName == Leaf || Asset.PackageName == LeafRoot) {
			ToDelete.Add(Asset);
		}
	}
	// what Clean project would delete and keep
	const FPjcCleanPlan Plan = FPjcCleanPlan::Make(Result);
	int64 UnusedSize = 0;
	for (const auto& Asset : Result.Unused) {
		UnusedSize += Result.GetSize(Asset.PackageName);
	}
	TestEqual(TEXT("plan deletes the unused assets"), Plan.Assets.Num(), Result.Unused.Num());
	TestEqual(TEXT("plan size"), Plan.Size, UnusedSize);
	TestEqual(TEXT("plan keeps review assets"), Plan.NumReview, Fixture.ReviewNames().Num());
	TestEqual(TEXT("plan keeps excluded assets"), Plan.NumExcluded, Result.Excluded.Num());
	TestTrue(TEXT("plan folders and classes"), Plan.Folders.Num() > 0 && Plan.Classes.Num() > 0);
	TestTrue(TEXT("unused folder left empty"), Plan.NumFoldersEmpty > Result.FoldersEmpty.Num());

	// held in memory by a live object (the engine ignores an asset's own root flag): kept with its holder, what it
	// uses stays (still referenced), each asset tried once
	TestEqual(TEXT("assets to delete"), ToDelete.Num(), 2);
	UObject* Held = FSoftObjectPath {Fixture.ObjectPath(TEXT("OL_UnusedRoot"))}.TryLoad();
	UObjectLibrary* Holder = NewObject<UObjectLibrary>(GetTransientPackage());
	if (TestNotNull(TEXT("held asset loaded"), Held)) {
		Holder->AddToRoot();
		TestTrue(TEXT("holder references the asset"), Holder->AddObject(Held));
		int32 MaxTried = 0;
		FPjcDeleteProgress HeldProgress;
		HeldProgress.OnBatch = [&MaxTried](const int32 NumTried, const int32 NumTotal, const FString& Current) {
			MaxTried = FMath::Max(MaxTried, NumTried);
		};
		UPjcSubsystem::DeleteAssets(ToDelete, false, false, &HeldProgress);
		Holder->RemoveObject(Held);
		Holder->RemoveFromRoot();
		TestTrue(TEXT("held asset kept"), UPjcSubsystem::GetLastCleanupKept().Contains(LeafRoot));
		TestTrue(TEXT("held asset file stays"), FPackageName::DoesPackageExist(LeafRoot.ToString()));
		TestTrue(TEXT("what it uses stays"), FPackageName::DoesPackageExist(Leaf.ToString()));
		TestEqual(TEXT("each asset tried once"), MaxTried, ToDelete.Num());
	}

	// a window follows the delete batch by batch
	int32 NumBatches = 0;
	FPjcDeleteProgress Progress;
	Progress.OnBatch = [&NumBatches](const int32 NumTried, const int32 NumTotal, const FString& Current) {
		++NumBatches;
	};
	// a stop while a group loads deletes nothing, and is no error
	FPjcDeleteProgress StopProgress;
	StopProgress.OnLoad = [&StopProgress](const int32 NumLoaded, const int32 NumTotal, const FString& Current) {
		StopProgress.bStopRequested = true;
	};
	TestTrue(TEXT("a stop is no error"), UPjcSubsystem::DeleteAssets(ToDelete, false, false, &StopProgress));
	TestTrue(TEXT("stopped before the first group"), StopProgress.bStopped && StopProgress.NumTried == 0);
	TestTrue(TEXT("nothing deleted by it"), FPackageName::DoesPackageExist(Leaf.ToString()) && FPackageName::DoesPackageExist(LeafRoot.ToString()));

	// the window shows the loading, the engine opens no window
	int32 NumLoadedMax = 0;
	int32 NumEngineWindows = 0;
	Progress.OnLoad = [&NumLoadedMax](const int32 NumLoaded, const int32 NumTotal, const FString& Current) {
		NumLoadedMax = FMath::Max(NumLoadedMax, NumLoaded);
	};
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 4
	const FDelegateHandle WindowHandle = GWarn->OnStartSlowTask().AddLambda([&NumEngineWindows](const FText&) {
		++NumEngineWindows;
	});
#endif
	TestTrue(TEXT("deleted"), UPjcSubsystem::DeleteAssets(ToDelete, false, false, &Progress));
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 4
	GWarn->OnStartSlowTask().Remove(WindowHandle);
#endif
	TestEqual(TEXT("loading told"), NumLoadedMax, ToDelete.Num());
	TestEqual(TEXT("no progress windows of the engine"), NumEngineWindows, 0);
	TestFalse(TEXT("the engine can open its windows again"), GIsSlowTask);
	TestTrue(TEXT("progress told"), NumBatches > 0 && Progress.NumTried == 2 && !Progress.bStopped);
	TestFalse(TEXT("leaf gone"), FPackageName::DoesPackageExist(Leaf.ToString()));
	TestFalse(TEXT("root gone"), FPackageName::DoesPackageExist(LeafRoot.ToString()));
	TestTrue(TEXT("other unused asset kept"), FPackageName::DoesPackageExist(PackageOf(Fixture, TEXT("C_Unused")).ToString()));
	TArray<FName> Broken;
	FPjcCleanPlan::GetBrokenReferencers({Leaf, LeafRoot}, Broken);
	TestEqual(TEXT("nothing kept references what was deleted"), Broken.Num(), 0);

	// a weak cache does not hold an asset: a used blueprint lists the unused one as its dependent, as compiling does
	// (macro libraries and parents in Lyra). The engine's delete ignores weak references, so must the folder label pass
	// this asset needs (its folder label references it on disk)
	const FName WeakHeld = PackageOf(Fixture, TEXT("BP_Labeled"));
	UBlueprint* Dependent = Cast<UBlueprint>(FSoftObjectPath {Fixture.ObjectPath(TEXT("BP_Labeled"))}.TryLoad());
	UBlueprint* Dependency = Cast<UBlueprint>(FSoftObjectPath {Fixture.ObjectPath(TEXT("BP_Primary"))}.TryLoad());
	if (TestTrue(TEXT("blueprints loaded"), Dependent && Dependency)) {
		Dependency->CachedDependents.Add(Dependent);
		const FAssetData WeakAsset = PjcShim::GetAssetByObjectPath(Fixture.ObjectPath(TEXT("BP_Labeled")));
		FPjcTestLogCount Refused {TEXT("Could not delete")};
		UPjcSubsystem::DeleteAssets({WeakAsset}, false, false);
		TestEqual(TEXT("the engine is not asked for an asset it refuses"), Refused.Stop(), 0);
		TestFalse(TEXT("blueprint only a weak cache lists is deleted"), FPackageName::DoesPackageExist(WeakHeld.ToString()));
		TestFalse(TEXT("not listed as kept"), UPjcSubsystem::GetLastCleanupKept().Contains(WeakHeld));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPjcTestIssuesRedirectors, "ProjectCleaner.Issues.Redirectors", PJC_TEST_FLAGS)

bool FPjcTestIssuesRedirectors::RunTest(const FString& Parameters) {
	if (!FPjcTestFixture::IsTestHost()) {
		AddInfo(TEXT("Skipped, fixes fixture redirectors, runs only in test host projects"));
		return true;
	}

	FPjcScopedScanSettings ScopedSettings {false};
	FPjcTestFixture Fixture;
	if (!Fixture.Build(*this, true, true, true)) return false;
	if (!TestTrue(TEXT("scanned"), UPjcSubsystem::Scan(false))) return false;
	TestInspectorActorFiles(*this, Fixture);
	TestActorFileReason(*this, Fixture);

	// why external files are kept
	const FPjcScanResult& ScanResult = UPjcSubsystem::GetScanResult();
	TestEqual(TEXT("a reason per kept file"), ScanResult.FilesExternalKeptReasons.Num(), ScanResult.FilesExternalKept.Num());
	const auto Reason = [&ScanResult](const FString& File) {
		const FString Wanted = UPjcSubsystem::PathNormalize(File);
		for (int32 Index = 0; Index < ScanResult.FilesExternalKept.Num(); ++Index) {
			if (UPjcSubsystem::PathNormalize(ScanResult.FilesExternalKept[Index]) == Wanted) return ScanResult.FilesExternalKeptReasons[Index];
		}
		return FString {TEXT("not kept")};
	};
	TArray<FString> KeptFiles = Fixture.LyraKeptFiles();
	// the external files of the scanned content (plugins not scanned, disabled plugins never touched)
	KeptFiles.RemoveAll([](const FString& File) {
		const bool bKeptFile = File.Contains(TEXT("/Content/Localization/PjcTests/")) || File.EndsWith(TEXT("/Staged/license.txt"));
		return !bKeptFile && !File.EndsWith(TEXT("/T_RawIcon.svg"));
	});
	TestEqual(TEXT("fixture kept files"), KeptFiles.Num(), 3);
	for (const auto& File : KeptFiles) {
		const TCHAR* OtherReason = File.Contains(TEXT("/Staged/")) ? TEXT("Staged folder") : TEXT("Named in source or config");
		const FString Expected = File.Contains(TEXT("/Localization/")) ? TEXT("Engine folder (Localization)") : OtherReason;
		TestEqual(*FString::Printf(TEXT("%s kept reason"), *FPaths::GetCleanFilename(File)), Reason(File), Expected);
	}
	TestEqual(TEXT("excluded file kept reason"), Reason(Fixture.ExternalExcludedFile()), FString {TEXT("Excluded in settings")});

	// states: used through, nothing points through it, target missing
	TArray<FPjcRedirectorInfo> Redirectors;
	PjcIssues::GetRedirectors(UPjcSubsystem::GetScanResult(), Redirectors);
	const auto Find = [&](const TCHAR* Name) {
		return Redirectors.FindByPredicate([&](const FPjcRedirectorInfo& Info) {
			return Info.Asset.PackageName == PackageOf(Fixture, Name);
		});
	};
	const FPjcRedirectorInfo* Moved = Find(TEXT("R_Moved"));
	const FPjcRedirectorInfo* Stale = Find(TEXT("R_Stale"));
	const FPjcRedirectorInfo* Dangling = Find(TEXT("R_Dangling"));
	const FPjcRedirectorInfo* ToUnused = Find(TEXT("R_ToUnused"));
	if (!TestTrue(TEXT("fixture redirectors found"), Moved && Stale && Dangling && ToUnused)) return false;
	TestEqual(TEXT("R_Moved in use"), static_cast<int32>(Moved->State), static_cast<int32>(EPjcRedirectorState::InUse));
	TestTrue(TEXT("R_Moved used by PAL_Root"), Moved->UsedBy.Contains(PackageOf(Fixture, TEXT("PAL_Root"))));
	TestEqual(TEXT("R_Moved points to C_Target"), Moved->Target, PackageOf(Fixture, TEXT("C_Target")));
	TestEqual(TEXT("R_Stale not referenced"), static_cast<int32>(Stale->State), static_cast<int32>(EPjcRedirectorState::NotReferenced));
	TestEqual(TEXT("R_Dangling broken"), static_cast<int32>(Dangling->State), static_cast<int32>(EPjcRedirectorState::Broken));
	TestTrue(TEXT("unused broken redirector can be fixed"), Dangling->CanFix());
	TestEqual(TEXT("R_ToUnused target unused"), static_cast<int32>(ToUnused->State), static_cast<int32>(EPjcRedirectorState::TargetUnused));

	// redirectors are not assets; a real asset with a redirector inside is an asset, not a redirector
	TestNull(TEXT("C_WithRedirector is no redirector"), Find(TEXT("C_WithRedirector")));
	TArray<FAssetData> AssetsAll;
	UPjcSubsystem::GetAssetsAll(AssetsAll);
	const TSet<FString> Assets = FixtureAssets(AssetsAll);
	TestTrue(TEXT("C_WithRedirector is an asset"), Assets.Contains(Fixture.ObjectPath(TEXT("C_WithRedirector"))));
	for (const auto& Name : Fixture.RedirectorNames()) {
		TestFalse(*FString::Printf(TEXT("%s is no asset"), *Name), Assets.Contains(Fixture.ObjectPath(Name)));
	}

	// fix: users resaved, every redirector deleted, targets kept
	const TArray<FAssetData> ToFix {Moved->Asset, Stale->Asset, Dangling->Asset, ToUnused->Asset};
	const FPjcRedirectorFixResult Result = UPjcSubsystem::FixRedirectorsWithReport(ToFix, false);
	TestEqual(TEXT("nothing kept"), Result.Kept.Num(), 0);
	TestEqual(TEXT("nothing failed to resave"), Result.NotResaved.Num(), 0);
	TestEqual(TEXT("redirectors deleted"), Result.Deleted.Num(), ToFix.Num());
	TestTrue(TEXT("user resaved"), Result.NumResaved >= 1);
	for (const auto& Name : Fixture.RedirectorNames()) {
		TestFalse(*FString::Printf(TEXT("%s gone"), *Name), FPackageName::DoesPackageExist(PackageOf(Fixture, *Name).ToString()));
	}
	TestTrue(TEXT("C_Target kept"), FPackageName::DoesPackageExist(PackageOf(Fixture, TEXT("C_Target")).ToString()));
	TestTrue(TEXT("C_ChainLeaf kept"), FPackageName::DoesPackageExist(PackageOf(Fixture, TEXT("C_ChainLeaf")).ToString()));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPjcTestIssuesRedirectorCases, "ProjectCleaner.Issues.RedirectorCases", PJC_TEST_FLAGS)

bool FPjcTestIssuesRedirectorCases::RunTest(const FString& Parameters) {
	if (!FPjcTestFixture::IsTestHost()) {
		AddInfo(TEXT("Skipped, writes redirects to the project config, runs only in test host projects"));
		return true;
	}

	FPjcScopedScanSettings ScopedSettings {false};
	FPjcTestFixture Fixture;
	if (!Fixture.Build(*this)) return false;

	// the fix writes redirects to the project's DefaultEngine.ini: restored afterwards
	const FString EngineIni = FPaths::ConvertRelativePathToFull(FPaths::ProjectConfigDir() / TEXT("DefaultEngine.ini"));
	const FString NamingIni = FPaths::ConvertRelativePathToFull(FPaths::ProjectConfigDir() / TEXT("PjcRedirectorTests.ini"));
	const bool bHadEngineIni = FPaths::FileExists(EngineIni);
	FString EngineIniText;
	FFileHelper::LoadFileToString(EngineIniText, *EngineIni);
	const FString Root = FPjcTestFixture::RootPath() / TEXT("RedirectorCases");
	ON_SCOPE_EXIT {
		if (bHadEngineIni) {
			FFileHelper::SaveStringToFile(EngineIniText, *EngineIni);
		}
		else {
			IFileManager::Get().Delete(*EngineIni, false, true, true);
		}
		IFileManager::Get().Delete(*NamingIni, false, true, true);
		TArray<UObject*> Left;
		for (const TCHAR* Name :
			 {TEXT("C_ChainEnd"),
			  TEXT("R_ChainA"),
			  TEXT("R_ChainB"),
			  TEXT("C_ByUnusedTarget"),
			  TEXT("R_ByUnused"),
			  TEXT("OL_ByUnused"),
			  TEXT("C_NamedTarget")}) {
			UObject* Object = FindObject<UObject>(nullptr, *FString::Printf(TEXT("%s/%s.%s"), *Root, Name, Name));
			if (IsValid(Object)) {
				Left.Add(Object);
			}
		}
		UObject* Named = FindObject<UObject>(nullptr, *(Root / TEXT("Named/R_Named.R_Named")));
		if (IsValid(Named)) {
			Left.Add(Named);
		}
		// before 5.5 the registry ensures when deleting a redirector whose redirection it never registered
		for (const UObject* Object : Left) {
			const UObjectRedirector* Redirector = Cast<UObjectRedirector>(Object);
			if (Redirector && Redirector->DestinationObject) {
				PjcShim::RegisterRedirection(Redirector, Redirector->DestinationObject->GetPathName());
			}
		}
		if (Left.Num() > 0) {
			ObjectTools::ForceDeleteObjects(Left, false);
		}
	};

	TArray<UPackage*> Packages;
	const auto NewPackage = [&Packages](const FString& PackageName) {
		UPackage* Package = CreatePackage(*PackageName);
		Package->MarkPackageDirty();
		Packages.Add(Package);
		return Package;
	};
	const auto NewCurve = [&](const FString& PackageName) {
		UCurveFloat* Curve
			= NewObject<UCurveFloat>(NewPackage(PackageName), FName {*FPackageName::GetShortName(PackageName)}, RF_Public | RF_Standalone);
		FAssetRegistryModule::AssetCreated(Curve);
		return Curve;
	};
	const auto NewRedirector = [&](const FString& PackageName, UObject* Destination) {
		const FName Name {*FPackageName::GetShortName(PackageName)};
		UObjectRedirector* Redirector = NewObject<UObjectRedirector>(NewPackage(PackageName), Name, RF_Public | RF_Standalone);
		Redirector->DestinationObject = Destination;
		FAssetRegistryModule::AssetCreated(Redirector);
		return Redirector;
	};

	// R_ChainA -> R_ChainB -> C_ChainEnd (unused)
	UCurveFloat* ChainEnd = NewCurve(Root / TEXT("C_ChainEnd"));
	UObjectRedirector* ChainB = NewRedirector(Root / TEXT("R_ChainB"), ChainEnd);
	NewRedirector(Root / TEXT("R_ChainA"), ChainB);
	// used only by an unused asset
	UCurveFloat* ByUnusedTarget = NewCurve(Root / TEXT("C_ByUnusedTarget"));
	UObjectRedirector* ByUnused = NewRedirector(Root / TEXT("R_ByUnused"), ByUnusedTarget);
	UObjectLibrary* Library = NewObject<UObjectLibrary>(NewPackage(Root / TEXT("OL_ByUnused")), TEXT("OL_ByUnused"), RF_Public | RF_Standalone);
	Library->ObjectBaseClass = UObject::StaticClass();
	Library->AddObject(ByUnused);
	FAssetRegistryModule::AssetCreated(Library);
	// named in a config file, alone in its folder
	UCurveFloat* NamedTarget = NewCurve(Root / TEXT("C_NamedTarget"));
	NewRedirector(Root / TEXT("Named/R_Named"), NamedTarget);
	const FString NamedPath = Root / TEXT("Named/R_Named");
	FFileHelper::SaveStringToFile(FString::Printf(TEXT("[PjcRedirectorTests]\nAsset=%s.R_Named\n"), *NamedPath), *NamingIni);

	if (!TestTrue(TEXT("cases saved"), UEditorLoadingAndSavingUtils::SavePackages(Packages, false))) return false;
	TArray<FString> Files;
	for (const UPackage* Package : Packages) {
		Files.Add(FPackageName::LongPackageNameToFilename(Package->GetName(), FPackageName::GetAssetPackageExtension()));
	}
	UPjcSubsystem::GetModuleAssetRegistry().Get().ScanFilesSynchronous(Files, true);
	// loaded from disk the library would hold the target, not the redirector
	Library->RemoveObject(ByUnused);
	Library->AddObject(ByUnusedTarget);

	if (!TestTrue(TEXT("scanned"), UPjcSubsystem::Scan(false))) return false;
	TArray<FPjcRedirectorInfo> Redirectors;
	PjcIssues::GetRedirectors(UPjcSubsystem::GetScanResult(), Redirectors);
	const auto Find = [&Redirectors](const FString& PackageName) {
		return Redirectors.FindByPredicate([&PackageName](const FPjcRedirectorInfo& Info) {
			return Info.Asset.PackageName == FName {*PackageName};
		});
	};
	const auto State = [](const FPjcRedirectorInfo* Info) {
		return Info ? static_cast<int32>(Info->State) : -1;
	};
	const FPjcRedirectorInfo* InfoA = Find(Root / TEXT("R_ChainA"));
	const FPjcRedirectorInfo* InfoB = Find(Root / TEXT("R_ChainB"));
	const FPjcRedirectorInfo* InfoByUnused = Find(Root / TEXT("R_ByUnused"));
	const FPjcRedirectorInfo* InfoNamed = Find(NamedPath);
	if (!TestTrue(TEXT("case redirectors found"), InfoA && InfoB && InfoByUnused && InfoNamed)) return false;

	const FName ChainEndPackage {*(Root / TEXT("C_ChainEnd"))};
	TestEqual(TEXT("chain A points to B"), InfoA->Target, FName {*(Root / TEXT("R_ChainB"))});
	TestEqual(TEXT("chain A ends at C_ChainEnd"), InfoA->FinalTarget, ChainEndPackage);
	TestEqual(TEXT("chain A goes through B"), InfoA->Via.Num(), 1);
	TestEqual(TEXT("chain B ends at C_ChainEnd"), InfoB->FinalTarget, ChainEndPackage);
	TestTrue(TEXT("chain end exists"), InfoA->bTargetExists);
	TestEqual(TEXT("chain A target unused"), State(InfoA), static_cast<int32>(EPjcRedirectorState::TargetUnused));
	TestEqual(TEXT("used only by unused"), State(InfoByUnused), static_cast<int32>(EPjcRedirectorState::UsedByUnused));
	TestEqual(TEXT("named in files"), State(InfoNamed), static_cast<int32>(EPjcRedirectorState::NamedInFiles));
	TestTrue(TEXT("named in files says where"), InfoNamed->KeptBy.Contains(TEXT("PjcRedirectorTests.ini")));
	TestTrue(TEXT("named in files can be fixed"), InfoNamed->CanFix());

	// stale after Clean project
	const auto StaleNames = [](const TSet<FName>& Deleted) {
		TArray<FAssetData> Stale;
		UPjcSubsystem::GetRedirectorsStale(Deleted, Stale);
		TSet<FString> Names;
		for (const auto& Asset : Stale) {
			Names.Add(FPackageName::GetShortName(Asset.PackageName));
		}
		return Names;
	};
	const TSet<FString> StaleChain = StaleNames({ChainEndPackage});
	TestTrue(TEXT("chain A stale"), StaleChain.Contains(TEXT("R_ChainA")));
	TestTrue(TEXT("chain B stale"), StaleChain.Contains(TEXT("R_ChainB")));
	const FName ByUnusedTargetPackage {*(Root / TEXT("C_ByUnusedTarget"))};
	const FName LibraryPackage {*(Root / TEXT("OL_ByUnused"))};
	TestTrue(TEXT("used only by deleted: stale"), StaleNames({ByUnusedTargetPackage, LibraryPackage}).Contains(TEXT("R_ByUnused")));
	TestFalse(TEXT("used by an asset that stays: not stale"), StaleNames({ByUnusedTargetPackage}).Contains(TEXT("R_ByUnused")));

	const auto FileExists = [](const FString& PackageName) {
		return FPaths::FileExists(FPackageName::LongPackageNameToFilename(PackageName, FPackageName::GetAssetPackageExtension()));
	};

	FPjcRedirectorFixOptions Options;
	FPjcRedirectorFixResult Result = UPjcSubsystem::FixRedirectorsWithReport({InfoNamed->Asset}, false, Options);
	TestTrue(TEXT("named kept without redirect"), Result.Kept.Contains(FName {*NamedPath}));
	TestTrue(TEXT("named still on disk"), FileExists(NamedPath));
	TestEqual(TEXT("no redirects added"), Result.NumRedirects, 0);

	Options.bAddRedirects = true;
	Options.bDeleteEmptyFolders = true;
	Result = UPjcSubsystem::FixRedirectorsWithReport({InfoNamed->Asset}, false, Options);
	TestEqual(TEXT("one redirect added"), Result.NumRedirects, 1);
	TestTrue(TEXT("named deleted"), Result.Deleted.Contains(FName {*NamedPath}));
	TestFalse(TEXT("named gone from disk"), FileExists(NamedPath));
	FString EngineIniNow;
	FFileHelper::LoadFileToString(EngineIniNow, *EngineIni);
	TestTrue(TEXT("redirect section"), EngineIniNow.Contains(TEXT("[CoreRedirects]")));
	const FString Redirect = FString::Printf(TEXT("+PackageRedirects=(OldName=\"%s\",NewName=\"%s\")"), *NamedPath, *(Root / TEXT("C_NamedTarget")));
	TestTrue(TEXT("package redirect written"), EngineIniNow.Contains(Redirect));
	TestEqual(TEXT("empty folder deleted"), Result.NumFoldersDeleted, 1);
	TestFalse(TEXT("folder gone"), IFileManager::Get().DirectoryExists(*UPjcSubsystem::PathConvertToAbsolute(Root / TEXT("Named"))));
	const int32 Lines = EngineIniNow.Len();
	TestEqual(TEXT("config unchanged without redirectors to redirect"), UPjcSubsystem::FixRedirectorsWithReport({}, false, Options).NumRedirects, 0);
	FFileHelper::LoadFileToString(EngineIniNow, *EngineIni);
	TestEqual(TEXT("config written once"), EngineIniNow.Len(), Lines);

	// fixing the middle of a chain re-points the first redirector to the real asset
	Result = UPjcSubsystem::FixRedirectorsWithReport({InfoB->Asset}, false, Options);
	TestTrue(TEXT("chain B deleted"), Result.Deleted.Contains(FName {*(Root / TEXT("R_ChainB"))}));
	TestEqual(TEXT("chain A resaved"), Result.NumResaved, 1);
	TArray<FName> Dependencies;
	UPjcSubsystem::GetModuleAssetRegistry().Get().GetDependencies(FName {*(Root / TEXT("R_ChainA"))}, Dependencies);
	TestTrue(TEXT("chain A points to the real asset"), Dependencies.Contains(ChainEndPackage));
	TestTrue(TEXT("chain end kept"), FileExists(ChainEndPackage.ToString()));

	Result = UPjcSubsystem::FixRedirectorsWithReport({InfoByUnused->Asset}, false, Options);
	TestTrue(TEXT("by unused deleted"), Result.Deleted.Contains(FName {*(Root / TEXT("R_ByUnused"))}));
	TestEqual(TEXT("library resaved"), Result.NumResaved, 1);
	TestTrue(TEXT("by unused target kept"), FileExists(ByUnusedTargetPackage.ToString()));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPjcTestIssuesRedirectorRepair, "ProjectCleaner.Issues.RedirectorRepair", PJC_TEST_FLAGS)

bool FPjcTestIssuesRedirectorRepair::RunTest(const FString& Parameters) {
	if (!FPjcTestFixture::IsTestHost()) {
		AddInfo(TEXT("Skipped, saves and deletes redirectors, runs only in test host projects"));
		return true;
	}

	FPjcScopedScanSettings ScopedSettings {false};
	FPjcTestFixture Fixture;
	if (!Fixture.Build(*this)) return false;

	IAssetRegistry& Registry = UPjcSubsystem::GetModuleAssetRegistry().Get();
	const FString Root = FPjcTestFixture::RootPath() / TEXT("RedirectorRepair");
	const FString ClearPath = Root / TEXT("R_Clear");
	const FString PointPath = Root / TEXT("R_Point");
	const FString NewTargetPath = Root / TEXT("C_NewTarget");
	const auto FileOf = [](const FString& Package) {
		return FPaths::ConvertRelativePathToFull(FPackageName::LongPackageNameToFilename(Package, FPackageName::GetAssetPackageExtension()));
	};
	ON_SCOPE_EXIT {
		TArray<UObject*> Left;
		for (const TCHAR* Name : {TEXT("R_Clear"), TEXT("R_Point"), TEXT("OL_ClearUser"), TEXT("OL_PointUser"), TEXT("C_NewTarget")}) {
			UObject* Object = FindObject<UObject>(nullptr, *FString::Printf(TEXT("%s/%s.%s"), *Root, Name, Name));
			if (!IsValid(Object)) continue;

			// before 5.5 the registry ensures when deleting a redirector whose redirection it never registered
			if (const UObjectRedirector* Redirector = Cast<UObjectRedirector>(Object)) {
				const FString Target
					= Redirector->DestinationObject ? Redirector->DestinationObject->GetPathName() : NewTargetPath + TEXT(".C_NewTarget");
				PjcShim::RegisterRedirection(Redirector, Target);
			}
			Left.Add(Object);
		}
		if (Left.Num() > 0) {
			ObjectTools::ForceDeleteObjects(Left, false);
		}
	};

	// assets at their old paths, each used by a library saved before the rename
	TArray<UPackage*> Packages;
	const auto NewPackage = [&Packages](const FString& PackageName) {
		UPackage* Package = CreatePackage(*PackageName);
		Package->MarkPackageDirty();
		Packages.Add(Package);
		return Package;
	};
	TMap<FString, UCurveFloat*> Olds;
	for (const auto& Pair :
		 {MakeTuple(FString {TEXT("R_Clear")}, FString {TEXT("OL_ClearUser")}),
		  MakeTuple(FString {TEXT("R_Point")}, FString {TEXT("OL_PointUser")})}) {
		UCurveFloat* Old = NewObject<UCurveFloat>(NewPackage(Root / Pair.Get<0>()), *Pair.Get<0>(), RF_Public | RF_Standalone);
		FAssetRegistryModule::AssetCreated(Old);
		UObjectLibrary* User = NewObject<UObjectLibrary>(NewPackage(Root / Pair.Get<1>()), *Pair.Get<1>(), RF_Public | RF_Standalone);
		User->ObjectBaseClass = UCurveFloat::StaticClass();
		User->AddObject(Old);
		FAssetRegistryModule::AssetCreated(User);
		Olds.Add(Pair.Get<0>(), Old);
	}
	UCurveFloat* NewTarget = NewObject<UCurveFloat>(NewPackage(NewTargetPath), TEXT("C_NewTarget"), RF_Public | RF_Standalone);
	FAssetRegistryModule::AssetCreated(NewTarget);
	if (!TestTrue(TEXT("saved"), UEditorLoadingAndSavingUtils::SavePackages(Packages, false))) return false;
	// dependencies are read from the saved files
	TArray<FString> SavedFiles;
	for (const UPackage* Package : Packages) {
		SavedFiles.Add(FileOf(Package->GetName()));
	}
	Registry.ScanFilesSynchronous(SavedFiles, true);

	// renamed, and the new copy never saved: a redirector to a missing asset stays at the old path
	TArray<UPackage*> Redirected;
	TArray<UCurveFloat*> Moved;
	TArray<FString> Files;
	for (const auto& Pair : Olds) {
		UCurveFloat* Old = Pair.Value;
		UPackage* Package = Old->GetOutermost();
		FAssetRegistryModule::AssetDeleted(Old);
		Old->ClearFlags(RF_Public | RF_Standalone);
		Old->Rename(nullptr, GetTransientPackage(), REN_DontCreateRedirectors | REN_NonTransactional);
		const FString MovedName = Pair.Key + TEXT("_Moved");
		UCurveFloat* Copy = NewObject<UCurveFloat>(CreatePackage(*(Root / MovedName)), *MovedName, RF_Public);
		UObjectRedirector* Redirector = NewObject<UObjectRedirector>(Package, *Pair.Key, RF_Public | RF_Standalone);
		Redirector->DestinationObject = Copy;
		Package->MarkPackageDirty();
		Redirected.Add(Package);
		Moved.Add(Copy);
		Files.Add(FileOf(Package->GetName()));
	}
	if (!TestTrue(TEXT("redirectors saved"), UEditorLoadingAndSavingUtils::SavePackages(Redirected, false))) return false;
	for (UCurveFloat* Copy : Moved) {
		Copy->Rename(nullptr, GetTransientPackage(), REN_DontCreateRedirectors | REN_NonTransactional);
	}
	Registry.ScanFilesSynchronous(Files, true);
	// loaded from disk again: the redirectors lead nowhere, the libraries load the reference empty
	TArray<UPackage*> Reload = Redirected;
	Reload.Add(FindPackage(nullptr, *(Root / TEXT("OL_ClearUser"))));
	Reload.Add(FindPackage(nullptr, *(Root / TEXT("OL_PointUser"))));
	AddExpectedError(TEXT("Failed import for CurveFloat"), EAutomationExpectedErrorFlags::Contains, 0);
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION <= 4
	// UE 5.0 to 5.4 also log the missing redirector targets as load errors (an expected error that does not come fails)
	AddExpectedError(TEXT("_Moved': Can't find file"), EAutomationExpectedErrorFlags::Contains, 0);
#endif
	FText ReloadError;
	if (!TestTrue(TEXT("reloaded"), UPackageTools::ReloadPackages(Reload, ReloadError, EReloadPackagesInteractionMode::AssumePositive))) return false;

	if (!TestTrue(TEXT("scanned"), UPjcSubsystem::Scan(false))) return false;
	TArray<FPjcRedirectorInfo> Infos;
	PjcIssues::GetRedirectors(UPjcSubsystem::GetScanResult(), Infos);
	const auto Find = [&Infos](const FString& PackageName) {
		return Infos.FindByPredicate([&PackageName](const FPjcRedirectorInfo& Info) {
			return Info.Asset.PackageName == FName {*PackageName};
		});
	};
	const FPjcRedirectorInfo* Clear = Find(ClearPath);
	const FPjcRedirectorInfo* Point = Find(PointPath);
	if (!TestTrue(TEXT("broken redirectors found"), Clear && Point)) return false;
	TestEqual(TEXT("broken"), static_cast<int32>(Clear->State), static_cast<int32>(EPjcRedirectorState::Broken));
	TestEqual(TEXT("used by its library"), Clear->UsedBy.Num(), 1);
	TestFalse(TEXT("broken and used: not fixable"), Clear->CanFix());
	TestTrue(TEXT("type of the missing asset"), UPjcSubsystem::GetRedirectorTargetClass(Point->Asset) == UCurveFloat::StaticClass());

	const FName ClearPackage {*ClearPath};
	FPjcRedirectorFixResult Result = UPjcSubsystem::FixRedirectorsWithReport({Clear->Asset}, false, FPjcRedirectorFixOptions {});
	TestTrue(TEXT("kept without a repair"), Result.Kept.Contains(ClearPackage));
	TestTrue(TEXT("the hint says repair"), Result.KeptHints.FindRef(ClearPackage).StartsWith(TEXT("Repair")));

	// clear: the library is resaved without the reference, the redirector goes
	FPjcRedirectorFixOptions ClearOptions;
	ClearOptions.bClearBroken = true;
	Result = UPjcSubsystem::FixRedirectorsWithReport({Clear->Asset}, false, ClearOptions);
	TestTrue(TEXT("cleared redirector deleted"), Result.Deleted.Contains(ClearPackage));
	TestEqual(TEXT("its library resaved"), Result.NumResaved, 1);
	TestFalse(TEXT("cleared redirector gone from disk"), FPaths::FileExists(FileOf(ClearPath)));
	TArray<FName> Dependencies;
	Registry.GetDependencies(FName {*(Root / TEXT("OL_ClearUser"))}, Dependencies);
	TestFalse(TEXT("library no longer uses it"), Dependencies.Contains(ClearPackage));

	// point: the redirector leads to C_NewTarget, the library loads it from there and is resaved, the redirector goes
	const FName PointPackage {*PointPath};
	TestEqual(TEXT("pointed"), UPjcSubsystem::RepointRedirector(Point->Asset, FAssetData {NewTarget}), FString {});
	Result = UPjcSubsystem::FixRedirectorsWithReport({Point->Asset}, false, FPjcRedirectorFixOptions {});
	TestTrue(TEXT("pointed redirector deleted"), Result.Deleted.Contains(PointPackage));
	TestEqual(TEXT("its library resaved"), Result.NumResaved, 1);
	Dependencies.Reset();
	Registry.GetDependencies(FName {*(Root / TEXT("OL_PointUser"))}, Dependencies);
	TestTrue(TEXT("library uses the new asset"), Dependencies.Contains(FName {*NewTargetPath}));
	TestFalse(TEXT("library no longer uses the redirector"), Dependencies.Contains(PointPackage));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPjcTestIssuesFiles, "ProjectCleaner.Issues.Files", PJC_TEST_FLAGS)

bool FPjcTestIssuesFiles::RunTest(const FString& Parameters) {
	if (!FPjcTestFixture::IsTestHost()) {
		AddInfo(TEXT("Skipped, deletes fixture files, runs only in test host projects"));
		return true;
	}

	FPjcScopedScanSettings ScopedSettings {false};
	FPjcTestFixture Fixture;
	if (!Fixture.Build(*this)) return false;

	// a folder exclusion keeps every file in it
	UPjcFileExcludeSettings* FileSettings = GetMutableDefault<UPjcFileExcludeSettings>();
	const FString ExternalFile = Fixture.ExternalFile();
	TestFalse(TEXT("external file to review"), UPjcSubsystem::FileIsExcluded(ExternalFile));
	FileSettings->ExcludedFolders = {FDirectoryPath {UPjcSubsystem::PathConvertToRelative(FPaths::GetPath(ExternalFile))}};
	TestTrue(TEXT("folder exclusion keeps it"), UPjcSubsystem::FileIsExcluded(ExternalFile));
	TestEqual(TEXT("kept reason"), UPjcSubsystem::GetFileKeptReason(ExternalFile), FString {TEXT("Excluded in settings")});
	FileSettings->ExcludedFolders.Reset();

	// deleting files and empty folders (subfolders go with their parent)
	TestEqual(TEXT("file deleted"), UPjcSubsystem::DeleteFiles({ExternalFile}), 1);
	TestFalse(TEXT("file gone"), FPaths::FileExists(ExternalFile));
	TArray<FString> Folders = Fixture.EmptyFolders();
	Folders.Sort([](const FString& A, const FString& B) {
		return A.Len() < B.Len();
	});
	TestEqual(TEXT("folders deleted"), UPjcSubsystem::DeleteFolders(Folders), Folders.Num());
	for (const auto& Folder : Folders) {
		TestFalse(*FString::Printf(TEXT("%s gone"), *Folder), IFileManager::Get().DirectoryExists(*Folder));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPjcTestInspectorModel, "ProjectCleaner.Inspector.Model", PJC_TEST_FLAGS)

bool FPjcTestInspectorModel::RunTest(const FString& Parameters) {
	// a graph by hand: two roots reach Focus through A and B, both through C; Focus alone keeps D, E is kept by R1 too
	enum
	{
		R1,
		R2,
		A,
		B,
		C,
		Focus,
		D,
		E,
		Num
	};
	FPjcInspectorModel Model;
	const TCHAR* Names[] = {
	  TEXT("/Game/R1"), TEXT("/Game/R2"), TEXT("/Game/A"), TEXT("/Game/B"), TEXT("/Game/C"), TEXT("/Game/Focus"), TEXT("/Game/D"), TEXT("/Game/E")
	};
	for (int32 Node = 0; Node < Num; ++Node) {
		Model.Packages.Add(FName {Names[Node]});
		Model.Assets.AddDefaulted();
		Model.Uses.AddDefaulted();
		Model.UsedBy.AddDefaulted();
		Model.Sizes.Add(100);
		Model.bScanned.Add(true);
		Model.bUsed.Add(true);
		Model.bRoot.Add(Node == R1 || Node == R2);
		Model.Reasons.Add(Node == R1 || Node == R2 ? EPjcUsageReason::Primary : EPjcUsageReason::Dependency);
	}
	const auto Link = [&Model](const int32 From, const int32 To, const EPjcLinkKind Kind) {
		Model.Uses[From].Add(FPjcModelLink {To, Kind});
		Model.UsedBy[To].Add(FPjcModelLink {From, Kind});
	};
	Link(R1, A, EPjcLinkKind::Hard);
	Link(R2, B, EPjcLinkKind::Soft);
	Link(A, C, EPjcLinkKind::Hard);
	Link(B, C, EPjcLinkKind::Hard);
	Link(C, Focus, EPjcLinkKind::Hard);
	Link(Focus, D, EPjcLinkKind::Hard);
	Link(D, E, EPjcLinkKind::Hard);
	Link(R1, E, EPjcLinkKind::EditorOnly);

	TestEqual(TEXT("C keeps it"), Model.GetKeeper(Focus), static_cast<int32>(C));
	TestEqual(TEXT("two roots keep C, no single asset"), Model.GetKeeper(C), FPjcInspectorModel::SeveralRoots);
	TestEqual(TEXT("a root has no keeper"), Model.GetKeeper(R1), static_cast<int32>(INDEX_NONE));
	TestEqual(TEXT("Focus keeps D"), Model.GetKeeper(D), static_cast<int32>(Focus));
	TestEqual(TEXT("R1 keeps E too, no single asset"), Model.GetKeeper(E), FPjcInspectorModel::SeveralRoots);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPjcTestInspectorPlaces, "ProjectCleaner.Inspector.Places", PJC_TEST_FLAGS)

bool FPjcTestInspectorPlaces::RunTest(const FString& Parameters) {
	struct FShort
	{
		TArray<FString> Parts;
		const TCHAR* Text;
	};
	const FShort Cases[] = {
	  {{TEXT("Components"), TEXT("CharacterMesh0"), TEXT("Skeletal Mesh Asset")}, TEXT("CharacterMesh0 | Skeletal Mesh Asset")},
	  { {TEXT("Class defaults"), TEXT("Mesh_GEN_VARIABLE"), TEXT("Static Mesh")},					TEXT("Mesh | Static Mesh")},
	  {		  {TEXT("Asset"), TEXT("Materials"), TEXT("[1] Material Interface")},						 TEXT("Materials [1]")},
	  {		 {TEXT("Material graph"), TEXT("TextureSample_12"), TEXT("Texture")},			   TEXT("TextureSample | Texture")},
	  {										   {TEXT("Asset"), TEXT("Skeleton")},							  TEXT("Skeleton")},
	  {	   {TEXT("One"), TEXT("Two"), TEXT("Three"), TEXT("Four"), TEXT("Five")},			TEXT("One | \u2026 | Four | Five")},
	};
	for (const FShort& Each : Cases) {
		TestEqual(FString {TEXT("short place")}, FString::Join(FPjcPlace::Shorten(Each.Parts), TEXT(" | ")), FString {Each.Text});
	}

	const FName Target {TEXT("/Game/Target")};
	FPjcLocations Read;
	Read.Places.Add(
		FPjcLocation {
		  Target, {TEXT("Asset"), TEXT("Materials")},
			TEXT("[0] Material Interface")
	}
	);
	Read.Places.Add(
		FPjcLocation {
		  Target, {TEXT("Asset"), TEXT("Materials")},
			TEXT("[1] Material Interface")
	}
	);
	Read.Places.Add(
		FPjcLocation {
		  Target, {TEXT("Class defaults"), TEXT("Key_1")},
			 TEXT("Value")
	}
	);
	Read.Places.Add(
		FPjcLocation {
		  Target, {TEXT("Class defaults"), TEXT("Key_2")},
			 TEXT("Value")
	}
	);
	Read.Places.Add(FPjcLocation {Target, {TEXT("Asset")}, TEXT("Asset Bundle Data")});
	Read.Places.Add(FPjcLocation {TEXT("/Game/Other"), {TEXT("Asset")}, TEXT("Other")});
	const TArray<FPjcPlace> Places = FPjcPlace::Find(Read, Target);
	if (TestEqual(TEXT("places of the target, alike ones are one"), Places.Num(), 3)) {
		TestEqual(TEXT("slots are in one group"), Places[0].GetGroup(), Places[1].GetGroup());
		TestEqual(TEXT("both full paths stay"), Places[2].Full.Num(), 2);
		FString Path;
		FString Property;
		Places[2].GetFullParts(Path, Property);
		TestEqual(TEXT("a row shows the full path"), Path, FString {TEXT("Class defaults \u203A Key_1")});
		TestEqual(TEXT("and its property"), Property, FString {TEXT("Value")});
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPjcTestInspectorSources, "ProjectCleaner.Inspector.Sources", PJC_TEST_FLAGS)

bool FPjcTestInspectorSources::RunTest(const FString& Parameters) {
	// a graph by hand. Mesh is used by three maps (hard, soft in fewer steps, only through a plugin that is not scanned),
	// by a data asset that the first map loads, by code, and by an unused asset
	enum
	{
		MapHard,
		MapSoft,
		MapPlugin,
		MapAbove,
		Data,
		Actor,
		PluginTop,
		PluginLow,
		Material,
		Unused,
		Mesh,
		OtherPlugin,
		Lonely,
		CircleA,
		CircleB,
		Num
	};
	const TCHAR* Names[] = {
	  TEXT("/Game/MapHard"),
	  TEXT("/Game/MapSoft"),
	  TEXT("/Game/MapPlugin"),
	  TEXT("/Game/MapAbove"),
	  TEXT("/Game/Data"),
	  TEXT("/Game/Actor"),
	  TEXT("/Plugin/Top"),
	  TEXT("/Plugin/Low"),
	  TEXT("/Game/Material"),
	  TEXT("/Game/Unused"),
	  TEXT("/Game/Mesh"),
	  TEXT("/Other/Asset"),
	  TEXT("/Game/Lonely"),
	  TEXT("/Circle/A"),
	  TEXT("/Circle/B")
	};
	const FName Map {TEXT("Map")};
	FPjcInspectorModel Model;
	for (int32 Node = 0; Node < Num; ++Node) {
		const bool bOutside = Node == PluginTop || Node == PluginLow || Node == OtherPlugin || Node == CircleA || Node == CircleB;
		const bool bMap = Node <= MapAbove;
		const bool bEngine = Node == Material || Node == Lonely;
		Model.Packages.Add(FName {Names[Node]});
		Model.Assets.AddDefaulted();
		Model.Uses.AddDefaulted();
		Model.UsedBy.AddDefaulted();
		Model.Sizes.Add(100);
		Model.bScanned.Add(!bOutside);
		Model.bUsed.Add(!bOutside && Node != Unused);
		Model.bGame.Add(!bOutside && Node != Unused);
		Model.bRoot.Add(bMap || Node == Data || Node == Actor || bEngine);
		Model.PrimaryTypes.Add(bMap ? Map : Node == Data ? FName {TEXT("GameData")} : FName {});
		Model.Reasons.Add(
			bMap || Node == Data ? EPjcUsageReason::Primary
				: Node == Actor	 ? EPjcUsageReason::Indirect
				: bEngine		 ? EPjcUsageReason::EngineReferenced
				: Node == Mesh	 ? EPjcUsageReason::Dependency
								 : EPjcUsageReason::None
		);
	}
	const auto Link = [&Model](const int32 From, const int32 To, const EPjcLinkKind Kind = EPjcLinkKind::Hard) {
		Model.Uses[From].Add(FPjcModelLink {To, Kind});
		Model.UsedBy[To].Add(FPjcModelLink {From, Kind});
	};
	Link(MapAbove, MapHard);
	Link(MapHard, Data);
	Link(Data, Actor);
	Link(Actor, Mesh);
	Link(MapSoft, Mesh, EPjcLinkKind::Soft);
	Link(MapHard, Mesh, EPjcLinkKind::Soft);
	Link(MapPlugin, PluginTop);
	Link(PluginTop, PluginLow);
	Link(PluginLow, Material);
	Link(Material, Mesh);
	Link(Unused, Mesh);
	Link(OtherPlugin, Lonely);
	Link(CircleA, CircleB);
	Link(CircleB, CircleA);

	const TArray<FPjcSource> Sources = Model.GetSources(Mesh);
	const auto Is = [&Sources](const int32 Index, const int32 Node, const EPjcLinkKind Kind, const TArray<int32>& Path) {
		return Sources.IsValidIndex(Index) && Sources[Index].Node == Node && Sources[Index].Kind == Kind && Sources[Index].Path == Path;
	};
	TestEqual(TEXT("three maps, the data asset and the asset that code names"), Sources.Num(), 5);
	TestTrue(TEXT("the hard path wins over the shorter soft one"), Is(0, MapHard, EPjcLinkKind::Hard, {MapHard, Data, Actor, Mesh}));
	TestTrue(
		TEXT("a path through a plugin outside the scan"), Is(1, MapPlugin, EPjcLinkKind::Hard, {MapPlugin, PluginTop, PluginLow, Material, Mesh})
	);
	TestTrue(TEXT("soft paths after the hard ones"), Is(2, MapSoft, EPjcLinkKind::Soft, {MapSoft, Mesh}));
	TestTrue(TEXT("other primary assets after the maps"), Is(3, Data, EPjcLinkKind::Hard, {Data, Actor, Mesh}));
	TestTrue(TEXT("other sources last"), Is(4, Actor, EPjcLinkKind::Hard, {Actor, Mesh}) && Sources[4].Type.IsNone());

	const TArray<FPjcSource> OfLonely = Model.GetSources(Lonely);
	TestTrue(TEXT("a plugin that nothing uses is the source"), OfLonely.Num() == 1 && OfLonely[0].Node == OtherPlugin);
	const TArray<FPjcSource> OfMap = Model.GetSources(MapAbove);
	TestTrue(TEXT("a map is its own source"), OfMap.Num() == 1 && OfMap[0].Node == MapAbove && OfMap[0].Path.Num() == 1 && OfMap[0].Type == Map);
	TestEqual(TEXT("an unused asset has no source"), Model.GetSources(Unused).Num(), 0);

	// a plugin asset in a circle, nothing else uses it
	Model.Uses[OtherPlugin].Reset();
	Model.UsedBy[Lonely].Reset();
	Link(CircleA, Lonely);
	const TArray<FPjcSource> OfCircle = Model.GetSources(Lonely);
	TestTrue(TEXT("a circle outside the scan still has an answer"), OfCircle.Num() == 1 && OfCircle[0].Node == Lonely);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPjcTestInspectorScan, "ProjectCleaner.Inspector.Scan", PJC_TEST_FLAGS)

bool FPjcTestInspectorScan::RunTest(const FString& Parameters) {
	if (!FPjcTestFixture::IsTestHost()) {
		AddInfo(TEXT("Skipped, fixture tests run only in test host projects"));
		return true;
	}

	FPjcScopedScanSettings ScopedSettings {false};
	FPjcTestFixture Fixture;
	if (!Fixture.Build(*this)) return false;
	if (!TestTrue(TEXT("scanned"), UPjcSubsystem::Scan(false))) return false;
	const FPjcScanResult& Result = UPjcSubsystem::GetScanResult();

	FPjcInspectorModel Model;
	Model.Build(Result);
	TestTrue(TEXT("model of this scan"), Model.IsBuiltFor(Result));
	const int32 Leaf = Model.Find(PackageOf(Fixture, TEXT("C_ChainLeaf")));
	const int32 Chain = Model.Find(PackageOf(Fixture, TEXT("OL_Chain")));
	const int32 Root = Model.Find(PackageOf(Fixture, TEXT("PAL_Root")));
	if (!TestTrue(TEXT("chain assets in the model"), Leaf != INDEX_NONE && Chain != INDEX_NONE && Root != INDEX_NONE)) return false;

	// used: the label keeps the library, the library the leaf
	TestTrue(TEXT("the label is a root"), Model.bRoot[Root]);
	TestEqual(TEXT("the library keeps the leaf"), Model.GetKeeper(Leaf), Chain);
	const FPjcModelLink* LabelLink = Model.Uses[Root].FindByPredicate([Chain](const FPjcModelLink& Each) {
		return Each.Other == Chain;
	});
	if (TestNotNull(TEXT("label references the library"), LabelLink)) {
		TestEqual(
			TEXT("labels reference editor only (labels do not ship)"),
			static_cast<int32>(LabelLink->Kind),
			static_cast<int32>(EPjcLinkKind::EditorOnly)
		);
	}
	const FPjcModelLink* LibraryLink = Model.Uses[Chain].FindByPredicate([Leaf](const FPjcModelLink& Each) {
		return Each.Other == Leaf;
	});
	if (TestNotNull(TEXT("library references the leaf"), LibraryLink)) {
		TestEqual(TEXT("object library references hard"), static_cast<int32>(LibraryLink->Kind), static_cast<int32>(EPjcLinkKind::Hard));
	}

	// paths to what brings it into the game: every step is a reference, an asset of a plugin outside the scan is a source
	const auto IsPath = [&Model](const FPjcSource& Source, const int32 To) {
		for (int32 Index = 1; Index < Source.Path.Num(); ++Index) {
			const int32 Next = Source.Path[Index];
			if (!Model.Uses[Source.Path[Index - 1]].ContainsByPredicate([Next](const FPjcModelLink& Each) {
					return Each.Other == Next;
				})) {
				return false;
			}
		}
		return Source.Path.Num() > 0 && Source.Path[0] == Source.Node && Source.Path.Last() == To;
	};
	const int32 ByPlugin = Model.Find(PackageOf(Fixture, TEXT("C_RefByPlugin")));
	if (TestTrue(TEXT("asset used by a plugin in the model"), ByPlugin != INDEX_NONE)) {
		const TArray<FPjcSource> Sources = Model.GetSources(ByPlugin);
		if (TestEqual(TEXT("the plugin asset is its source"), Sources.Num(), 1)) {
			TestEqual(TEXT("named"), Model.Packages[Sources[0].Node], PackageOf(Fixture, TEXT("OL_PluginLib")));
			TestTrue(TEXT("with a path of references"), IsPath(Sources[0], ByPlugin));
		}
	}
	int32 NumPaths = 0;
	for (int32 Node = 0; Node < Model.Num(); ++Node) {
		if (!Model.bGame[Node]) continue;

		const TArray<FPjcSource> Sources = Model.GetSources(Node);
		TestTrue(FString::Printf(TEXT("%s has a source"), *Model.Packages[Node].ToString()), Sources.Num() > 0);
		for (const FPjcSource& Source : Sources) {
			if (!IsPath(Source, Node))
				AddError(FString::Printf(TEXT("%s: a path has a step that is no reference"), *Model.Packages[Node].ToString()));
			++NumPaths;
		}
	}
	TestTrue(TEXT("paths checked"), NumPaths > 0);

	// unused: no root reaches it, nothing goes with it as used
	const int32 Unused = Model.Find(PackageOf(Fixture, TEXT("C_UnusedLeaf")));
	if (TestTrue(TEXT("unused leaf in the model"), Unused != INDEX_NONE)) {
		TestFalse(TEXT("unused"), Model.bUsed[Unused]);
		TestEqual(TEXT("nothing keeps an unused asset"), Model.GetKeeper(Unused), static_cast<int32>(INDEX_NONE));
		TestTrue(TEXT("its unused user is in the model"), Model.UsedBy[Unused].ContainsByPredicate([&Model, &Fixture](const FPjcModelLink& Each) {
			return Model.Packages[Each.Other] == PackageOf(Fixture, TEXT("OL_UnusedRoot"));
		}));
	}

	// folder labels: their list of the folder is a cook rule, not a user. A label that does not package its folder is
	// no user of what it lists; one that does keeps its folder, through it
	const int32 Labeled = Model.Find(PackageOf(Fixture, TEXT("C_Labeled")));
	const int32 FolderLabel = Model.Find(PackageOf(Fixture, TEXT("PAL_Folder")));
	const int32 Packaged = Model.Find(PackageOf(Fixture, TEXT("C_Packaged")));
	const int32 PackagedLabel = Model.Find(PackageOf(Fixture, TEXT("PAL_Packaged")));
	if (TestTrue(
			TEXT("folder label assets in the model"),
			Labeled != INDEX_NONE && FolderLabel != INDEX_NONE && Packaged != INDEX_NONE && PackagedLabel != INDEX_NONE
		)) {
		TestTrue(TEXT("the scan lists its folder labels"), Result.FolderLabels.Contains(Model.Packages[FolderLabel]));
		TestFalse(
			TEXT("a folder label that does not package it is no user"),
			Model.UsedBy[Labeled].ContainsByPredicate([FolderLabel](const FPjcModelLink& Each) {
				return Each.Other == FolderLabel;
			})
		);
		TestEqual(TEXT("so nothing keeps the listed asset"), Model.GetKeeper(Labeled), static_cast<int32>(INDEX_NONE));
		const FPjcModelLink* Keeps = Model.UsedBy[Packaged].FindByPredicate([PackagedLabel](const FPjcModelLink& Each) {
			return Each.Other == PackagedLabel;
		});
		if (TestNotNull(TEXT("a label that packages its folder keeps it"), Keeps)) {
			TestEqual(TEXT("through its cook rule"), static_cast<int32>(Keeps->Via), static_cast<int32>(EPjcUsageReason::FolderLabel));
		}
	}

	// reference locations: the asset is loaded and says which of its properties holds the asset it uses
	{
		const FName Library = PackageOf(Fixture, TEXT("OL_Chain"));
		const FName LeafPackage = PackageOf(Fixture, TEXT("C_ChainLeaf"));
		FPjcLocations Read;
		TestTrue(TEXT("an asset can be read"), FPjcLocationReader::CanRead(Library));
		if (TestTrue(TEXT("locations read"), FPjcLocationReader::Read(Library, Read))) {
			const FPjcLocation* Place = Read.Places.FindByPredicate([LeafPackage](const FPjcLocation& Existing) {
				return Existing.Target == LeafPackage;
			});
			if (TestNotNull(TEXT("the property that holds the used asset is found"), Place)) {
				TestFalse(TEXT("the place names a property"), Place->Property.IsEmpty());
				TestTrue(TEXT("the place names a part of the asset"), Place->Parts.Num() > 0);
			}
			TestFalse(TEXT("an asset found in a property is not listed as not found"), Read.NotFound.Contains(LeafPackage));
			TArray<FPjcInspectorLink> Uses;
			int32 Through = 0;
			FPjcInspectorModel::GetLinks(Library, false, Uses, Through);
			TSet<FName> Listed;
			for (const FPjcInspectorLink& Each : Uses) {
				Listed.Add(Each.Package);
				const bool bPlaced = Read.Places.ContainsByPredicate([&Each](const FPjcLocation& Existing) {
					return Existing.Target == Each.Package;
				});
				TestTrue(TEXT("every used asset has a place or is listed as not found"), bPlaced || Read.NotFound.Contains(Each.Package));
			}
			for (const FPjcLocation& Existing : Read.Places) {
				TestTrue(TEXT("every place is of an asset the lists show"), Listed.Contains(Existing.Target));
			}
		}

		// a stopped read keeps what it has, the next one reads the rest
		FPjcLocationStore Store;
		TArray<FName> Failed;
		const TArray<FName> Both {Library, LeafPackage};
		const bool bAll = Store.ReadAll(
			Both,
			[LeafPackage](const FName Each) {
				return Each != LeafPackage;
			},
			Failed
		);
		TestFalse(TEXT("the read was stopped"), bAll);
		TestTrue(TEXT("what was read stays"), Store.IsRead(Library) && !Store.IsRead(LeafPackage));
		int32 NumSteps = 0;
		TestTrue(
			TEXT("the next read ends"),
			Store.ReadAll(
				Both,
				[&NumSteps](const FName) {
					++NumSteps;
					return true;
				},
				Failed
			)
		);
		TestEqual(TEXT("and reads only the rest"), NumSteps, 1);
		TestEqual(TEXT("nothing failed"), Failed.Num(), 0);
		TestFalse(TEXT("nothing to read for no asset"), FPjcLocationReader::CanRead(TEXT("/Game/Pjc/NoSuchAsset")));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPjcTestInspectorLinks, "ProjectCleaner.Inspector.Links", PJC_TEST_FLAGS)

bool FPjcTestInspectorLinks::RunTest(const FString& Parameters) {
	if (!FPjcTestFixture::IsTestHost()) {
		AddInfo(TEXT("Skipped, fixture tests run only in test host projects"));
		return true;
	}

	TestTrue(TEXT("actor file"), FPjcInspectorModel::IsExternal(TEXT("/Game/__ExternalActors__/Maps/Main/A/BC/Hash")));
	TestTrue(TEXT("object file"), FPjcInspectorModel::IsExternal(TEXT("/Game/__ExternalObjects__/Maps/Main/A/BC/Hash")));
	TestFalse(TEXT("an asset is no actor file"), FPjcInspectorModel::IsExternal(TEXT("/Game/Maps/Main")));

	// every menu icon is one the editor style of this engine has
	const FSlateBrush* Missing = PjcShim::GetStyle().GetDefaultBrush();
	for (const EPjcMenuIcon Icon :
		 {EPjcMenuIcon::Inspect,
		  EPjcMenuIcon::Browse,
		  EPjcMenuIcon::Delete,
		  EPjcMenuIcon::Exclude,
		  EPjcMenuIcon::Include,
		  EPjcMenuIcon::Explorer,
		  EPjcMenuIcon::SizeMap,
		  EPjcMenuIcon::Expand,
		  EPjcMenuIcon::Collapse,
		  EPjcMenuIcon::Reset}) {
		const FSlateIcon SlateIcon = PjcWidgets::GetMenuIcon(Icon);
		if (!SlateIcon.IsSet()) continue;

		TestTrue(*FString::Printf(TEXT("menu icon %s exists"), *SlateIcon.GetStyleName().ToString()), SlateIcon.GetIcon() != Missing);
	}
	return true;
}

// Clickable widgets under the root without the hand cursor, on the widget itself or on one it is in. Lists make their
// rows first. Disabled widgets have the arrow, the parts of text boxes and headers belong to the engine
static TArray<FString> PjcTestFindNoHand(const TSharedRef<SWidget>& Root, int32& OutNum) {
	struct FEntry
	{
		TSharedRef<SWidget> Widget;
		bool bHand;
	};
	TArray<FString> Found;
	TArray<FEntry> Stack {
	  FEntry {Root, false}
	};
	while (Stack.Num() > 0) {
		FEntry Entry = PjcShim::PopArray(Stack);
		const FString Type = Entry.Widget->GetType().ToString();
		if (!Entry.Widget->IsEnabled() || Type.Contains(TEXT("SearchBox")) || Type.Contains(TEXT("EditableText"))) continue;

		const FCursorReply Reply = Entry.Widget->OnCursorQuery(FGeometry {}, FPointerEvent {});
		Entry.bHand |= Reply.IsEventHandled() && Reply.GetCursorType() == EMouseCursor::Hand;
		const bool bList = Type.StartsWith(TEXT("SListView")) || Type.StartsWith(TEXT("STreeView")) || Type.StartsWith(TEXT("STileView"));
		const bool bRow = !bList && (Type.Contains(TEXT("AssetRow")) || Type.Contains(TEXT("FolderRow")) || Type.Contains(TEXT("IssueRow")));
		if (bRow || Type == TEXT("SButton") || Type == TEXT("SCheckBox") || Type == TEXT("SComboButton") || Type == TEXT("SMenuEntryButton")) {
			++OutNum;
			if (!Entry.bHand) Found.AddUnique(Type + TEXT(" ") + Entry.Widget->GetReadableLocation());
		}
		if (bList) {
			Entry.Widget->SlatePrepass(1.0f);
			Entry.Widget->Tick(FGeometry::MakeRoot(FVector2D {800.0f, 600.0f}, FSlateLayoutTransform {}), 0.0, 0.0f);
		}
		if (Type == TEXT("STableColumnHeader")) continue;

		FChildren* Children = Entry.Widget->GetChildren();
		for (int32 Index = 0; Children && Index < Children->Num(); ++Index) Stack.Add(FEntry {Children->GetChildAt(Index), Entry.bHand});
	}
	return Found;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPjcTestUiTabs, "ProjectCleaner.UI.Tabs", PJC_TEST_FLAGS)

bool FPjcTestUiTabs::RunTest(const FString& Parameters) {
	if (!FSlateApplication::IsInitialized()) {
		AddInfo(TEXT("Skipped, Slate is not initialized"));
		return true;
	}

	// tab widgets with fixture content, Assets Unused scans when constructed. Built without window: headless editors
	// (-nullrhi) can not create one before UE 5.8
	FPjcTestFixture Fixture;
	if (FPjcTestFixture::IsTestHost() && !Fixture.Build(*this)) return false;

	// tabs never scan by themselves: they show "Not scanned yet" until a scan
	if (FPjcTestFixture::IsTestHost()) {
		TestTrue(TEXT("scanned"), UPjcSubsystem::Scan(false));
	}

	const TSharedRef<SPjcTabInspector> TabInspector = SNew(SPjcTabInspector);
	const TSharedRef<SPjcTabUnused> TabUnused = SNew(SPjcTabUnused);
	const TSharedRef<SPjcTabIssues> TabIssues = SNew(SPjcTabIssues);
	const TSharedRef<SWidget> Tabs[] = {SNew(SPjcOverviewPanel), TabUnused, TabIssues, TabInspector, SNew(SPjcHelpWindow)};
	for (const auto& Tab : Tabs) {
		TestTrue(FString::Printf(TEXT("%s has content"), *Tab->GetTypeAsString()), Tab->GetChildren()->Num() > 0);
	}

	// every Issues category lists
	for (const EPjcIssueCategory Category :
		 {EPjcIssueCategory::External, EPjcIssueCategory::Corrupted, EPjcIssueCategory::Empty, EPjcIssueCategory::Redirectors}) {
		TabIssues->ShowCategory(Category);
		TestEqual(TEXT("issues category shown"), static_cast<int32>(TabIssues->GetCategory()), static_cast<int32>(Category));
	}
	if (FPjcTestFixture::IsTestHost()) {
		TabIssues->ShowCategory(EPjcIssueCategory::External);
		TestTrue(TEXT("issues lists the fixture external file"), TabIssues->GetNumRows() > 0);
	}

	// a folder the Overview links to
	if (FPjcTestFixture::IsTestHost()) {
		TabUnused->SelectFolder(FPjcTestFixture::RootPath() / TEXT("Unused"));
		TestEqual(TEXT("folder shown in Assets Unused"), TabUnused->GetSelectedFolder(), FPjcTestFixture::RootPath() / TEXT("Unused"));
	}

	// used through chain, unused, kept by folder label and package outside scan
	if (FPjcTestFixture::IsTestHost()) {
		TestTrue(TEXT("inspector finder lists the scanned assets"), TabInspector->GetNumFinderRows() > 0);
		for (const TCHAR* Name : {TEXT("C_ChainLeaf"), TEXT("C_UnusedLeaf"), TEXT("C_Labeled"), TEXT("C_RefByPlugin")}) {
			const FName Package = PackageOf(Fixture, Name);
			TabInspector->Inspect(Package);
			TestEqual(FString::Printf(TEXT("inspector shows %s"), Name), TabInspector->GetFocus(), Package);
			TestTrue(FString::Printf(TEXT("inspector model has %s"), Name), TabInspector->GetModel().Find(Package) != INDEX_NONE);
		}
	}
	if (FPjcTestFixture::IsTestHost()) {
		TabInspector->Inspect(PackageOf(Fixture, TEXT("C_ChainLeaf")));
		TestTrue(TEXT("an asset that only the editor needs has no Why used"), TabInspector->GetView() == EPjcInspectorView::UsedBy);
		TabInspector->ShowView(EPjcInspectorView::UsedBy);
		if (TestTrue(TEXT("inspector lists what uses a used asset"), TabInspector->GetList().IsValid())) {
			TestEqual(TEXT("one user"), TabInspector->GetList()->GetRows().Num(), 1);
			// what is read shows as rows under the asset
			TabInspector->ShowWhere(false);
			TabInspector->GetList()->Toggle(TabInspector->GetList()->GetRows()[0]);
			TestTrue(TEXT("the places of the user"), TabInspector->GetList()->GetRows().Num() > 1);
			TestEqual(TEXT("nothing left to read"), TabInspector->GetList()->GetUnread().Num(), 0);
		}
		TabInspector->Inspect(PackageOf(Fixture, TEXT("OL_Chain")));
		TabInspector->ShowView(EPjcInspectorView::Needs);
		TestTrue(TEXT("inspector lists what an asset uses"), TabInspector->GetList().IsValid() && TabInspector->GetList()->GetRows().Num() > 0);
		TabInspector->Inspect(PackageOf(Fixture, TEXT("C_RefByPlugin")));
		TestTrue(TEXT("inspector shows why a used asset is used first"), TabInspector->GetWhy().IsValid());
		TestTrue(TEXT("with a source"), TabInspector->GetSources().Num() > 0);
		TabInspector->Inspect(PackageOf(Fixture, TEXT("C_UnusedLeaf")));
		TestFalse(TEXT("an unused asset has no Why used"), TabInspector->GetView() == EPjcInspectorView::WhyUsed);
	}
	const auto TestCursors = [this](const TCHAR* Name, const TSharedRef<SWidget>& Root) {
		int32 Num = 0;
		for (const FString& Type : PjcTestFindNoHand(Root, Num)) {
			AddError(FString::Printf(TEXT("%s: no hand cursor on %s"), Name, *Type));
		}
		AddInfo(FString::Printf(TEXT("%s: hand cursor on %d widgets"), Name, Num));
		TestTrue(FString::Printf(TEXT("%s: has clickable widgets"), Name), Num > 0);
	};
	TestCursors(TEXT("Assets"), TabUnused);
	TestCursors(TEXT("Issues"), TabIssues);
	TestCursors(TEXT("Inspector"), TabInspector);
	TestCursors(TEXT("menu of the Inspector"), TabInspector->MakeFocusMenu());

	const FName Outside {TEXT("/Engine/EngineMaterials/WorldGridMaterial")};
	TabInspector->Inspect(Outside);
	TestEqual(TEXT("inspector shows a package outside the scan"), TabInspector->GetFocus(), Outside);

	return true;
}

// Scan settings: number of changed settings, and how the entries of a list are shown
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPjcTestUiSettings, "ProjectCleaner.UI.Settings", PJC_TEST_FLAGS)

bool FPjcTestUiSettings::RunTest(const FString& Parameters) {
	FPjcScanDraft Draft;
	TestEqual(TEXT("defaults"), Draft.GetNumChanged(), 0);
	Draft.bCinematicAssetsUsed = false;
	Draft.ExcludedFolders = {TEXT("/Game/A"), TEXT("/Game/B")};
	TestEqual(TEXT("a switch and two entries"), Draft.GetNumChanged(), 3);

	const auto TestEntry = [this](const TCHAR* Entry, const TCHAR* Name, const TCHAR* Where) {
		FString OutName;
		FString OutWhere;
		SPjcScanSettings::SplitEntry(Entry, OutName, OutWhere);
		TestEqual(FString {TEXT("name of ")} + Entry, OutName, FString {Name});
		TestEqual(FString {TEXT("place of ")} + Entry, OutWhere, FString {Where});
	};
	TestEntry(TEXT("ShooterTests"), TEXT("ShooterTests"), TEXT(""));
	TestEntry(TEXT("/Game/Tools"), TEXT("Tools"), TEXT(""));
	TestEntry(TEXT("/Game/Audio/Sounds/Foley"), TEXT("Foley"), TEXT("Audio/Sounds"));
	TestEntry(TEXT("/Game/Maps/L_Main.L_Main"), TEXT("L_Main"), TEXT("Maps"));
	TestEntry(TEXT("/Script/Engine.Texture2D"), TEXT("Texture2D"), TEXT("Engine"));
	return true;
}

// Frame of the windows: all buttons are there with the hand cursor, and text wraps at the width before the first frame
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPjcTestUiWindow, "ProjectCleaner.UI.Window", PJC_TEST_FLAGS)

bool FPjcTestUiWindow::RunTest(const FString& Parameters) {
	if (!FSlateApplication::IsInitialized()) {
		AddInfo(TEXT("Skipped, needs the editor UI"));
		return true;
	}
	FPjcWindowView View;
	View.Icon = TEXT("Lock");
	View.Heading = TEXT("Heading");
	View.Text = FString::ChrN(120, TEXT('x')).Replace(TEXT("xxxxxxxx"), TEXT("xxxxxxx "))
		+ FString::ChrN(200, TEXT('y')).Replace(TEXT("yyyyyyyy"), TEXT("yyyyyyy "));
	View.Parts.Add({SPjcWindow::MakeNote(View.Text, TEXT("ProjectCleaner.Color.Yellow"), View.Width)});
	View.Buttons.SetNum(2);
	View.Buttons[0].Label = TEXT("Cancel");
	View.Buttons[1].Label = TEXT("Delete");
	View.Buttons[1].Look = EPjcWindowButton::Danger;
	View.Buttons[1].IsEnabled = []() {
		return false;
	};
	const TSharedRef<SWidget> Window = SNew(SPjcWindow).View(View);
	TestTrue(TEXT("long text does not make the window wider"), PjcWidgets::GetContentSize(Window).X <= View.Width);

	TArray<TSharedRef<SWidget>> Buttons;
	TArray<TSharedRef<SWidget>> Stack {Window};
	while (Stack.Num() > 0) {
		const TSharedRef<SWidget> Widget = PjcShim::PopArray(Stack);
		if (Widget->GetType() == TEXT("SButton")) Buttons.Add(Widget);
		FChildren* Children = Widget->GetChildren();
		for (int32 Index = 0; Children && Index < Children->Num(); ++Index) Stack.Add(Children->GetChildAt(Index));
	}
	if (!TestEqual(TEXT("buttons"), Buttons.Num(), 2)) return false;

	int32 NumEnabled = 0;
	for (const auto& Button : Buttons) {
		TestTrue(TEXT("hand cursor"), Button->OnCursorQuery(FGeometry {}, FPointerEvent {}).GetCursorType() == EMouseCursor::Hand);
		NumEnabled += Button->IsEnabled() ? 1 : 0;
	}
	TestEqual(TEXT("enabled buttons"), NumEnabled, 1);

	// a window that takes a new size keeps its center, and stays on the screen
	const FSlateRect Screen {0.0f, 0.0f, 1920.0f, 1080.0f};
	const FVector2D Kept = PjcWidgets::GetSameCenter(FSlateRect {760.0f, 440.0f, 1160.0f, 640.0f}, FVector2D {800.0f, 600.0f}, Screen);
	TestTrue(TEXT("same center"), Kept.Equals(FVector2D {560.0f, 240.0f}, 0.5f));
	const FVector2D Moved = PjcWidgets::GetSameCenter(FSlateRect {1500.0f, 860.0f, 1900.0f, 1060.0f}, FVector2D {800.0f, 600.0f}, Screen);
	TestTrue(TEXT("on the screen"), Moved.Equals(FVector2D {1120.0f, 480.0f}, 0.5f));
	return true;
}

// Asset filters: by name, classes with one name in one row, the search only hides rows
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPjcTestUiFilters, "ProjectCleaner.UI.Filters", PJC_TEST_FLAGS)

bool FPjcTestUiFilters::RunTest(const FString& Parameters) {
	if (!FSlateApplication::IsInitialized()) {
		AddInfo(TEXT("Skipped, needs the editor UI"));
		return true;
	}
	const FName Mesh {TEXT("StaticMesh")};
	const FName DataA {TEXT("DataA")};
	const FName DataB {TEXT("DataB")};
	const TSharedRef<SPjcClassBar> Bar = SNew(SPjcClassBar);
	const auto SetItems = [&Bar](const TArray<TPair<FName, FString>>& Classes) {
		TArray<FPjcClassBarItem> Items;
		for (const auto& Class : Classes) {
			FPjcClassBarItem& Item = Items.AddDefaulted_GetRef();
			Item.ClassName = Class.Key;
			Item.Label = Class.Value;
			Item.Num = 2;
		}
		Bar->SetItems(Items);
	};
	const TPair<FName, FString> ItemMesh {Mesh, TEXT("Static Mesh")};
	const TPair<FName, FString> ItemA {DataA, TEXT("Data Asset")};
	const TPair<FName, FString> ItemB {DataB, TEXT("Data Asset")};
	SetItems({ItemMesh, ItemA, ItemB});
	const TArray<SPjcClassBar::FRow> Rows = Bar->GetRows();
	if (!TestEqual(TEXT("one row for one name"), Rows.Num(), 2)) return false;
	TestEqual(TEXT("sorted by name"), Rows[0].Label, FString {TEXT("Data Asset")});
	TestEqual(TEXT("counts added up"), Rows[0].Num, 4);
	TestEqual(TEXT("keeps the classes"), Rows[0].ClassNames.Num(), 2);
	TestTrue(TEXT("all listed at first"), Bar->IsShown(Mesh) && Bar->IsShown(DataA) && Bar->IsShown(DataB));

	Bar->Toggle(TEXT("Data Asset"));
	TestTrue(TEXT("both classes of the row"), Bar->IsShown(DataA) && Bar->IsShown(DataB) && !Bar->IsShown(Mesh));
	Bar->SetSearch(TEXT(" mesh "));
	TestEqual(TEXT("search hides rows"), Bar->GetRows().Num(), 1);
	TestTrue(TEXT("search keeps the filter"), Bar->IsShown(DataA) && !Bar->IsShown(Mesh));
	Bar->SetSearch(TEXT("nothing has this name"));
	TestEqual(TEXT("no class found"), Bar->GetRows().Num(), 0);
	Bar->SetSearch(FString {});
	SetItems({ItemMesh});
	TestTrue(TEXT("a pick that is gone is dropped"), Bar->IsShown(Mesh));
	Bar->Toggle(FString {});
	TestFalse(TEXT("All classes turns them off"), Bar->IsShown(Mesh));
	Bar->Toggle(FString {});
	TestTrue(TEXT("All classes turns them on"), Bar->IsShown(Mesh));

	TSet<int32> Picked;
	const TSet<int32> Keys {1, 2};
	SPjcFilterPills::Toggle(Picked, 1, Keys);
	TestTrue(TEXT("picked"), Picked.Num() == 1 && Picked.Contains(1));
	SPjcFilterPills::Toggle(Picked, 2, Keys);
	TestEqual(TEXT("every value is All"), Picked.Num(), 0);
	SPjcFilterPills::Toggle(Picked, 1, Keys);
	SPjcFilterPills::Toggle(Picked, 1, Keys);
	TestEqual(TEXT("taken off"), Picked.Num(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPjcTestUiReport, "ProjectCleaner.UI.Report", PJC_TEST_FLAGS)

bool FPjcTestUiReport::RunTest(const FString& Parameters) {
	// system info: plugin, engine and OS
	const FString Info = SPjcHelpWindow::GetSystemInfo();
	TestFalse(TEXT("plugin version known"), SPjcHelpWindow::GetPluginVersion() == TEXT("?"));
	TestTrue(TEXT("system info has the plugin version"), Info.Contains(TEXT("Project Cleaner ") + SPjcHelpWindow::GetPluginVersion()));
	TestTrue(TEXT("system info has the engine version"), Info.Contains(FEngineVersion::Current().ToString()));
	TestTrue(TEXT("scan settings listed"), SPjcReportWindow::GetScanSettingsText().Contains(TEXT("excluded folders")));

	// private parts hidden
	const FString User = FPlatformProcess::UserName();
	const FString Machine = FPlatformProcess::ComputerName();
	const FString Private = FString::Printf(TEXT("C:/Users/%s/Proj on %s: /Game/Maps/L_Main.L_Main kept"), *User, *Machine);
	const FString Hidden = SPjcReportWindow::HidePrivate(Private, true, false);
	TestFalse(TEXT("user name hidden"), !User.IsEmpty() && Hidden.Contains(User));
	TestFalse(TEXT("machine name hidden"), !Machine.IsEmpty() && Hidden.Contains(Machine));
	TestTrue(TEXT("asset path kept"), Hidden.Contains(TEXT("/Game/Maps/L_Main.L_Main")));
	const FString NoPaths = SPjcReportWindow::HidePrivate(Private, false, true);
	TestTrue(TEXT("asset path hidden"), NoPaths.EndsWith(TEXT(": <asset> kept")));
	TestTrue(TEXT("user kept when not asked"), User.IsEmpty() || NoPaths.Contains(User));

	// own log lines only
	const FString Marker = FString::Printf(TEXT("PjcReportMarker %s"), *FGuid::NewGuid().ToString());
	UE_LOG(LogProjectCleaner, Display, TEXT("%s"), *Marker);
	if (IFileManager::Get().FileExists(*FPlatformOutputDevices::GetAbsoluteLogFilename())) {
		// the log file catches up on its own thread: UE 4.27 on Linux wrote the line a moment late (1 run in 6)
		FString LogText = SPjcReportWindow::GetLogText();
		for (int32 Try = 0; Try < 30 && !LogText.Contains(Marker); ++Try) {
			FPlatformProcess::Sleep(0.1f);
			LogText = SPjcReportWindow::GetLogText();
		}
		TestTrue(TEXT("log lines include the plugin line"), LogText.Contains(Marker));
		TestFalse(TEXT("log lines are only the plugin's"), LogText.Contains(TEXT("LogInit:")));
		FPjcTestFixture::Case(*this, TEXT("report log lines"));
	}
	else {
		FPjcTestFixture::Case(*this, TEXT("report log lines"), TEXT("this editor writes no log file"));
	}

	// the last crash, only with Project Cleaner in its call stack
	const FString CrashDir = FPaths::ProjectSavedDir() / TEXT("Crashes") / TEXT("PjcTestCrash");
	const FString CrashFile = CrashDir / TEXT("CrashContext.runtime-xml");
	ON_SCOPE_EXIT {
		IFileManager::Get().DeleteDirectory(*CrashDir, false, true);
	};
	FFileHelper::SaveStringToFile(TEXT("<Root><CallStack>UnrealEditor_Pjc!UPjcSubsystem::Scan()\nUnrealEditor_Core</CallStack></Root>"), *CrashFile);
	TestTrue(TEXT("crash with the plugin offered"), SPjcReportWindow::GetLastCrashText().Contains(TEXT("UPjcSubsystem::Scan")));
	FFileHelper::SaveStringToFile(TEXT("<Root><CallStack>UnrealEditor_Renderer!Draw()</CallStack></Root>"), *CrashFile);
	TestTrue(TEXT("crash without the plugin not offered"), SPjcReportWindow::GetLastCrashText().IsEmpty());

	if (!FSlateApplication::IsInitialized()) {
		FPjcTestFixture::Case(*this, TEXT("report window"), TEXT("Slate is not initialized"));
		return true;
	}

	// the report: what happened first, every chosen part, user hidden by default
	const TSharedRef<SPjcReportWindow> Report = SNew(SPjcReportWindow);
	const FString Text = Report->MakeReport();
	TestTrue(TEXT("report starts with what happened"), Text.StartsWith(TEXT("### What happened")));
	TestTrue(TEXT("report has system info"), Text.Contains(TEXT("### System info")));
	TestTrue(TEXT("report has scan settings"), Text.Contains(TEXT("### Scan settings")));
	TestFalse(TEXT("report hides the user"), !User.IsEmpty() && Text.Contains(User));
	FPjcTestFixture::Case(*this, TEXT("report window"));
	return true;
}

// Not part of ProjectCleaner.* tests. Leaves fixture content on disk and writes expected results,
// so the dev tool can verify the commandlet (-run=Pjc) in a separate process.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPjcFixtureBuild, "PjcFixture.Build", PJC_TEST_FLAGS)

bool FPjcFixtureBuild::RunTest(const FString& Parameters) {
	// commandlet must clean plugin content too
	UPjcScanSettings* ScanSettings = GetMutableDefault<UPjcScanSettings>();
	ScanSettings->bScanProjectPlugins = true;

	// Lyra like layout: game feature data registers its primary type when editor starts, only next process sees it
	FPjcTestFixture Fixture;
	if (!Fixture.Build(*this, true, false, true)) return false;

	// commandlet runs in another process, it must see same settings (host config files, removed by the dev tool)
	PjcShim::UpdateDefaultConfigFile(GetMutableDefault<UPjcAssetExcludeSettings>());
	PjcShim::UpdateDefaultConfigFile(GetMutableDefault<UPjcFileExcludeSettings>());
	PjcShim::UpdateDefaultConfigFile(ScanSettings);

	const TArray<FString> UsedNames = Fixture.UsedNames(true);
	const TArray<FString> UnusedNames = Fixture.UnusedNames(true);

	TArray<FString> KeptFiles;
	TArray<FString> DeletedFiles;
	for (const auto& Name : UsedNames) {
		KeptFiles.Add(RelativeToProject(Fixture.PackageFile(Name)));
	}
	for (const auto& Name : UnusedNames) {
		DeletedFiles.Add(RelativeToProject(Fixture.PackageFile(Name)));
	}
	// redirectors are not assets, only fixing them removes them; one to a deleted asset goes with it
	for (const auto& Name : Fixture.RedirectorNames()) {
		const FString File = RelativeToProject(Fixture.PackageFile(Name));
		(Name == TEXT("R_ToUnused") ? DeletedFiles : KeptFiles).Add(File);
	}
	KeptFiles.Add(RelativeToProject(Fixture.ExternalExcludedFile()));
	KeptFiles.Add(RelativeToProject(FPjcTestFixture::IndirectConfigFile()));
	KeptFiles.Add(RelativeToProject(FPjcTestFixture::PythonFile()));
	KeptFiles.Add(RelativeToProject(FPjcTestFixture::PlatformConfigFile()));
	KeptFiles.Add(RelativeToProject(FPjcTestFixture::FeatureConfigFile()));
	KeptFiles.Add(TEXT("Plugins/GameFeatures/PjcFeature/Content/__ExternalActors__"));
	for (const auto& File : Fixture.LyraKeptFiles()) {
		KeptFiles.Add(RelativeToProject(File));
	}
	DeletedFiles.Add(RelativeToProject(Fixture.ExternalFile()));
	DeletedFiles.Add(RelativeToProject(Fixture.CorruptedFile()));
	for (const auto& Folder : Fixture.EmptyFolders()) {
		DeletedFiles.Add(RelativeToProject(Folder));
	}

	TArray<FString> CleanupPaths {
	  TEXT("Content/PjcTests"),
	  TEXT("Content/L10N/fr/PjcTests"),
	  TEXT("Content/Python/PjcTests.py"),
	  TEXT("Saved/Collections/PjcTestCollection.collection"),
	  TEXT("Platforms/PjcPlatform"),
	  TEXT("Config/PjcTests.ini"),
	  TEXT("Plugins/PjcTestContent/Content/C_PluginUsed.uasset"),
	  TEXT("Plugins/PjcTestContent/Content/C_PluginUnused.uasset"),
	  TEXT("Plugins/PjcTestContent/Content/OL_PluginLib.uasset"),
	  TEXT("Plugins/PjcTestEditorCode"),
	  TEXT("Plugins/PjcTestGameCode"),
	  TEXT("Config/DefaultEditorPjcTests.ini"),
	};
	CleanupPaths.Add(RelativeToProject(FPjcTestFixture::GameCodeFile()));
	CleanupPaths.Append(Fixture.LyraCleanupPaths());

	const int32 NumUsed = UsedNames.Num();
	const int32 NumUnused = UnusedNames.Num();

	FString Json;
	Json += TEXT("{\n");
	Json += FString::Printf(TEXT("  \"scan\": %s,\n"), *JsonStats(NumUsed + NumUnused, NumUsed, NumUnused, 1, 1, Fixture.EmptyFolders().Num()));
	Json += FString::Printf(TEXT("  \"after_cleanup\": %s,\n"), *JsonStats(NumUsed, NumUsed, 0, 0, 0, 0));
	Json += FString::Printf(TEXT("  \"kept_files\": %s,\n"), *JsonList(KeptFiles));
	Json += FString::Printf(TEXT("  \"deleted_files\": %s,\n"), *JsonList(DeletedFiles));
	Json += FString::Printf(TEXT("  \"cleanup_paths\": %s,\n"), *JsonList(CleanupPaths));
	Json += FString::Printf(TEXT("  \"create_files\": {\"%s\": \"this is not an unreal package\"},\n"), *RelativeToProject(Fixture.CorruptedFile()));
	Json += TEXT("  \"cleanup_user_config\": true\n");
	Json += TEXT("}\n");

	const FString ExpectedFile = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("PjcFixture/expected.json"));
	if (!TestTrue(TEXT("expected.json written"), FFileHelper::SaveStringToFile(Json, *ExpectedFile))) return false;

	Fixture.Keep();
	return true;
}

// the engine keeps every string table asset alive (FStringTableEngineBridge): a normal delete keeps it, Force delete deletes it
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPjcTestForceDelete, "ProjectCleaner.Unused.ForceDelete", PJC_TEST_FLAGS)

bool FPjcTestForceDelete::RunTest(const FString& Parameters) {
	if (!FPjcTestFixture::IsTestHost()) {
		AddInfo(TEXT("Skipped, deletes a test asset, runs only in test host projects"));
		return true;
	}

	const FString Folder = TEXT("/Game/PjcForceDelete");
	const FString PackageName = Folder / TEXT("ST_Held");
	ON_SCOPE_EXIT {
		FPjcTestFixture::DeleteTestFolder(Folder);
	};
	UStringTable* Table = NewObject<UStringTable>(CreatePackage(*PackageName), TEXT("ST_Held"), RF_Public | RF_Standalone);
	FAssetRegistryModule::AssetCreated(Table);
	Table->MarkPackageDirty();
	if (!TestTrue(TEXT("saved"), UEditorLoadingAndSavingUtils::SavePackages({Table->GetOutermost()}, false))) return false;

	const FAssetData Asset {Table};
	Table = nullptr;
	UPjcSubsystem::DeleteAssets({Asset}, false, false);
	const bool bKept = FPackageName::DoesPackageExist(PackageName);
	AddInfo(FString::Printf(TEXT("normal delete: %s"), bKept ? TEXT("kept") : TEXT("deleted")));
	if (bKept) {
		TestTrue(TEXT("kept asset recorded"), UPjcSubsystem::GetLastCleanupKept().Contains(Asset.PackageName));
		TestEqual(TEXT("force delete deletes it"), UPjcSubsystem::ForceDeleteAssets({Asset.PackageName}), 1);
		TestFalse(TEXT("package gone"), FPackageName::DoesPackageExist(PackageName));
		TestFalse(TEXT("no longer recorded as kept"), UPjcSubsystem::GetLastCleanupKept().Contains(Asset.PackageName));
		// a scan after it does not list it. Before UE 5.7 the engine still holds a string table in memory: its file is gone,
		// the lists show it until the editor restarts
		UPjcSubsystem::Scan(false);
		const bool bListed = UPjcSubsystem::GetScanResult().Usage.Contains(Asset.PackageName);
#if ENGINE_MAJOR_VERSION > 5 || (ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 7)
		TestFalse(TEXT("scan does not list it"), bListed);
#else
		AddInfo(FString::Printf(TEXT("listed until a restart: %s"), bListed ? TEXT("yes") : TEXT("no")));
#endif
	}
	return true;
}

// an asset that stays keeps what it needs: held in memory with a folder label over both, a read-only file, a stop
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPjcTestKeepNeeded, "ProjectCleaner.Unused.KeepNeeded", PJC_TEST_FLAGS)

bool FPjcTestKeepNeeded::RunTest(const FString& Parameters) {
	if (!FPjcTestFixture::IsTestHost()) {
		AddInfo(TEXT("Skipped, deletes test assets, runs only in test host projects"));
		return true;
	}

	const FString Root = TEXT("/Game/PjcKeepNeeded");
	const auto FileOf = [](const FName Package) {
		return FPaths::ConvertRelativePathToFull(
			FPackageName::LongPackageNameToFilename(Package.ToString(), FPackageName::GetAssetPackageExtension())
		);
	};
	const auto Exists = [](const FName Package) {
		return FPackageName::DoesPackageExist(Package.ToString());
	};
	const FName User {*(Root / TEXT("PAL_User"))};
	const FName Needed {*(Root / TEXT("C_Needed"))};
	const FName Label {*(Root / TEXT("PAL_Folder"))};
	const FName ReadOnlyUser {*(Root / TEXT("ReadOnly/OL_ReadOnly"))};
	const FName ReadOnlyMiddle {*(Root / TEXT("ReadOnly/OL_Middle"))};
	const FName ReadOnlyNeeded {*(Root / TEXT("ReadOnly/C_ReadOnly"))};
	const FName Late {*(Root / TEXT("C_Late"))};
	// no folder label over these: its step would take them together
	const FString RootCircle = TEXT("/Game/PjcKeepCircle");
	const FName CircleA {*(RootCircle / TEXT("OL_CircleA"))};
	const FName CircleB {*(RootCircle / TEXT("OL_CircleB"))};
	const FName CircleHeld {*(RootCircle / TEXT("C_Held"))};
	ON_SCOPE_EXIT {
		FPlatformFileManager::Get().GetPlatformFile().SetReadOnly(*FileOf(ReadOnlyUser), false);
		TArray<UObject*> Left;
		for (const FName Package : {User, Needed, Label, ReadOnlyUser, ReadOnlyMiddle, ReadOnlyNeeded, Late, CircleA, CircleB, CircleHeld}) {
			const FString Path = Package.ToString();
			if (UObject* Object = FindObject<UObject>(nullptr, *(Path + TEXT(".") + FPackageName::GetShortName(Path)))) Left.Add(Object);
		}
		if (Left.Num() > 0) ObjectTools::ForceDeleteObjects(Left, false);
		FPjcTestFixture::DeleteTestFolder(Root);
		FPjcTestFixture::DeleteTestFolder(RootCircle);
	};

	TArray<UPackage*> Packages;
	const auto Create = [&Packages](UClass* Class, const FName Package) {
		const FString Path = Package.ToString();
		UObject* Object = NewObject<UObject>(CreatePackage(*Path), Class, *FPackageName::GetShortName(Path), RF_Public | RF_Standalone);
		FAssetRegistryModule::AssetCreated(Object);
		Object->MarkPackageDirty();
		Packages.Add(Object->GetOutermost());
		return Object;
	};
	UObject* NeededCurve = Create(UCurveFloat::StaticClass(), Needed);
	Create(UCurveFloat::StaticClass(), Late);
	UObjectLibrary* InCircleA = CastChecked<UObjectLibrary>(Create(UObjectLibrary::StaticClass(), CircleA));
	UObjectLibrary* InCircleB = CastChecked<UObjectLibrary>(Create(UObjectLibrary::StaticClass(), CircleB));
	Create(UCurveFloat::StaticClass(), CircleHeld);
	UPrimaryAssetLabel* UserLabel = CastChecked<UPrimaryAssetLabel>(Create(UPrimaryAssetLabel::StaticClass(), User));
	UserLabel->ExplicitAssets.Add(TSoftObjectPtr<UObject> {NeededCurve});
	UObjectLibrary* Library = CastChecked<UObjectLibrary>(Create(UObjectLibrary::StaticClass(), ReadOnlyUser));
	Library->ObjectBaseClass = UObjectLibrary::StaticClass();
	UObjectLibrary* Middle = CastChecked<UObjectLibrary>(Create(UObjectLibrary::StaticClass(), ReadOnlyMiddle));
	Middle->ObjectBaseClass = UCurveFloat::StaticClass();
	Middle->AddObject(Create(UCurveFloat::StaticClass(), ReadOnlyNeeded));
	Library->AddObject(Middle);
	const auto SaveAndRead = [this, &FileOf](const TArray<UPackage*>& ToSave) {
		if (!TestTrue(TEXT("saved"), UEditorLoadingAndSavingUtils::SavePackages(ToSave, false))) return false;

		TArray<FString> Files;
		for (const UPackage* Package : ToSave) Files.Add(FileOf(Package->GetFName()));
		UPjcSubsystem::GetModuleAssetRegistry().Get().ScanFilesSynchronous(Files, true);
		return true;
	};
	if (!SaveAndRead(Packages)) return false;

	// saved last: a folder label lists what its folder holds at the save
	Packages.Reset();
	UPrimaryAssetLabel* FolderLabel = CastChecked<UPrimaryAssetLabel>(Create(UPrimaryAssetLabel::StaticClass(), Label));
	FolderLabel->bLabelAssetsInMyDirectory = true;
	if (!SaveAndRead(Packages)) return false;

	IAssetRegistry& Registry = UPjcSubsystem::GetModuleAssetRegistry().Get();
	const auto Find = [&Registry](const TArray<FName>& Names) {
		TArray<FAssetData> Assets;
		for (const FName Name : Names) Registry.GetAssetsByPackageName(Name, Assets);
		return Assets;
	};
	TArray<FName> Referencers;
	Registry.GetReferencers(Needed, Referencers);
	if (!TestTrue(TEXT("the label and the user reference it"), Referencers.Contains(Label) && Referencers.Contains(User))) return false;

	UObjectLibrary* Holder = NewObject<UObjectLibrary>(GetTransientPackage());
	Holder->AddToRoot();
	ON_SCOPE_EXIT {
		Holder->RemoveFromRoot();
	};
	const TMap<FName, FPjcKept>& Kept = UPjcSubsystem::GetLastCleanupKept();

	// the editor holds the user, only on disk it needs the other one
	Holder->AddObject(UserLabel);
	UPjcSubsystem::DeleteAssets(Find({User, Needed}), false, false);
	TestTrue(TEXT("held asset stays"), Exists(User));
	TestTrue(TEXT("what the held asset needs stays"), Exists(Needed));
	TestTrue(TEXT("both with a reason"), Kept.Contains(User) && Kept.Contains(Needed));

	// a stop after the last batch: nothing more is deleted, also when it could be by now
	FPjcDeleteProgress StopProgress;
	Holder->AddObject(FSoftObjectPath {Late.ToString() + TEXT(".C_Late")}.TryLoad());
	StopProgress.OnBatch = [&StopProgress, Holder](int32, int32, const FString&) {
		StopProgress.bStopRequested = true;
		Holder->ClearLoaded();
	};
	UPjcSubsystem::DeleteAssets(Find({Late}), false, false, &StopProgress);
	TestTrue(TEXT("nothing is deleted after a stop"), Exists(Late));
	TestTrue(TEXT("stopped after the last batch"), StopProgress.bStopped);

	// two assets that hold each other only in memory go together, also when the editor holds another one of their batch
	Holder->AddObject(FSoftObjectPath {CircleHeld.ToString() + TEXT(".C_Held")}.TryLoad());
	InCircleA->AddObject(InCircleB);
	InCircleB->AddObject(InCircleA);
	InCircleA->GetOutermost()->SetDirtyFlag(false);
	InCircleB->GetOutermost()->SetDirtyFlag(false);
	Referencers.Reset();
	Registry.GetReferencers(CircleA, Referencers);
	TestFalse(TEXT("the registry does not know the circle"), Referencers.Contains(CircleB));
	UPjcSubsystem::DeleteAssets(Find({CircleA, CircleB, CircleHeld}), false, false);
	TestFalse(TEXT("the circle goes"), Exists(CircleA) || Exists(CircleB));
	TestTrue(TEXT("the held asset of the batch stays"), Exists(CircleHeld));

	// free again: both go, the label stays
	Holder->ClearLoaded();
	UPjcSubsystem::DeleteAssets(Find({User, Needed, Late, CircleHeld}), false, false);
	TestFalse(TEXT("free assets go"), Exists(User) || Exists(Needed) || Exists(Late) || Exists(CircleHeld));
	TestTrue(TEXT("the folder label stays"), Exists(Label));

	// a read-only file, no version control
	FPlatformFileManager::Get().GetPlatformFile().SetReadOnly(*FileOf(ReadOnlyUser), true);
	UPjcSubsystem::DeleteAssets(Find({ReadOnlyUser, ReadOnlyMiddle, ReadOnlyNeeded}), false, false);
	TestTrue(TEXT("read-only file stays"), Exists(ReadOnlyUser));
	TestTrue(TEXT("what the read-only file needs stays"), Exists(ReadOnlyMiddle) && Exists(ReadOnlyNeeded));
	TestEqual(TEXT("the holder is the read-only file"), Kept.FindRef(ReadOnlyNeeded).Holder, ReadOnlyUser.ToString());
	TestTrue(TEXT("both read-only assets with a reason"), Kept.Contains(ReadOnlyUser) && Kept.Contains(ReadOnlyNeeded));
	TestEqual(TEXT("the reason names the file"), Kept.FindRef(ReadOnlyUser).GetLogText(), FString {TEXT("file is read-only")});
	TestEqual(TEXT("force delete deletes none"), UPjcSubsystem::ForceDeleteAssets({ReadOnlyUser, ReadOnlyNeeded}), 0);
	TestTrue(TEXT("both still on disk"), Exists(ReadOnlyUser) && Exists(ReadOnlyNeeded));

	FPlatformFileManager::Get().GetPlatformFile().SetReadOnly(*FileOf(ReadOnlyUser), false);
	UPjcSubsystem::DeleteAssets(Find({ReadOnlyUser, ReadOnlyMiddle, ReadOnlyNeeded}), false, false);
	TestFalse(TEXT("writable files go"), Exists(ReadOnlyUser) || Exists(ReadOnlyMiddle) || Exists(ReadOnlyNeeded));
	return true;
}

// a batch ends at its size on disk and when little memory is free, a circle stays in one batch
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPjcTestBatchLimits, "ProjectCleaner.Unused.BatchLimits", PJC_TEST_FLAGS)

bool FPjcTestBatchLimits::RunTest(const FString& Parameters) {
	if (!FPjcTestFixture::IsTestHost()) {
		AddInfo(TEXT("Skipped, deletes test assets, runs only in test host projects"));
		return true;
	}

	const FString Root = TEXT("/Game/PjcBatchLimits");
	IConsoleVariable* MaxSize = IConsoleManager::Get().FindConsoleVariable(TEXT("ProjectCleaner.BatchMaxSize"));
	IConsoleVariable* MinFree = IConsoleManager::Get().FindConsoleVariable(TEXT("ProjectCleaner.MinFreeMemory"));
	if (!TestTrue(TEXT("console variables found"), MaxSize && MinFree)) return false;
	const int32 MaxSizeBefore = MaxSize->GetInt();
	const int32 MinFreeBefore = MinFree->GetInt();
	ON_SCOPE_EXIT {
		MaxSize->Set(MaxSizeBefore);
		MinFree->Set(MinFreeBefore);
		FPjcTestFixture::DeleteTestFolder(Root);
	};

	// @return the size of each batch
	const auto Delete = [this, &Root](const TCHAR* Folder, const int32 Num, const bool bCircle) {
		TArray<UPackage*> Packages;
		TArray<UObjectLibrary*> Libraries;
		for (int32 Index = 0; Index < Num; ++Index) {
			const FString Name = FString::Printf(TEXT("OL_%s_%02d"), Folder, Index);
			UPackage* Package = CreatePackage(*(Root / Folder / Name));
			UObjectLibrary* Library = NewObject<UObjectLibrary>(Package, *Name, RF_Public | RF_Standalone);
			FAssetRegistryModule::AssetCreated(Library);
			Library->MarkPackageDirty();
			Libraries.Add(Library);
			Packages.Add(Package);
		}
		for (int32 Index = 0; bCircle && Index < Num; ++Index) Libraries[Index]->AddObject(Libraries[(Index + 1) % Num]);
		TestTrue(TEXT("saved"), UEditorLoadingAndSavingUtils::SavePackages(Packages, false));
		TArray<FString> Files;
		TArray<FAssetData> Assets;
		for (const UPackage* Package : Packages) {
			const FString File = FPackageName::LongPackageNameToFilename(Package->GetName(), FPackageName::GetAssetPackageExtension());
			Files.Add(FPaths::ConvertRelativePathToFull(File));
		}
		IAssetRegistry& Registry = UPjcSubsystem::GetModuleAssetRegistry().Get();
		Registry.ScanFilesSynchronous(Files, true);
		Registry.GetAssetsByPath(FName {*(Root / Folder)}, Assets);
		TestEqual(TEXT("assets"), Assets.Num(), Num);

		TArray<int32> Sizes;
		int32 NumBefore = 0;
		FPjcDeleteProgress Progress;
		Progress.OnLoad = [](int32, int32, const FString&) {};
		Progress.OnBatch = [&Sizes, &NumBefore](const int32 NumTried, int32, const FString&) {
			Sizes.Add(NumTried - NumBefore);
			NumBefore = NumTried;
		};
		UPjcSubsystem::DeleteAssets(Assets, false, false, &Progress);
		for (const auto& Asset : Assets) {
			TestFalse(*(Asset.AssetName.ToString() + TEXT(" gone")), FPackageName::DoesPackageExist(Asset.PackageName.ToString()));
		}
		return Sizes;
	};

	TestEqual(TEXT("small assets in one batch"), Delete(TEXT("Small"), 23, false), TArray<int32> {23});
	MaxSize->Set(0);
	TestEqual(TEXT("large assets in batches of 10"), Delete(TEXT("Large"), 23, false), TArray<int32> {10, 10, 3});
	MaxSize->Set(MaxSizeBefore);
	MinFree->Set(MAX_int32);
	TestEqual(TEXT("little memory: what the first load step took"), Delete(TEXT("Low"), 12, false), TArray<int32> {5, 5, 2});
	TestEqual(TEXT("a circle stays together"), Delete(TEXT("Circle"), 12, true), TArray<int32> {12});
	return true;
}

// a save before a delete can make an unused asset used: the scan after the save leaves it out of the delete
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPjcTestSaveFirst, "ProjectCleaner.Unused.SaveFirst", PJC_TEST_FLAGS)

bool FPjcTestSaveFirst::RunTest(const FString& Parameters) {
	if (!FPjcTestFixture::IsTestHost()) {
		AddInfo(TEXT("Skipped, deletes test assets, runs only in test host projects"));
		return true;
	}

	FPjcScopedScanSettings ScopedSettings {false};
	const FString Root = TEXT("/Game/PjcSaveFirst");
	UPjcAssetExcludeSettings* Exclusions = GetMutableDefault<UPjcAssetExcludeSettings>();
	const TArray<TSoftObjectPtr<UObject>> AssetsBefore = Exclusions->ExcludedAssets;
	ON_SCOPE_EXIT {
		Exclusions->ExcludedAssets = AssetsBefore;
		TArray<UObject*> Left;
		for (const TCHAR* Name : {TEXT("C_Late"), TEXT("C_Alone"), TEXT("OL_Holder")}) {
			if (UObject* Object = FindObject<UObject>(nullptr, *(Root / Name + TEXT(".") + Name))) Left.Add(Object);
		}
		if (Left.Num() > 0) ObjectTools::ForceDeleteObjects(Left, false);
		FPjcTestFixture::DeleteTestFolder(Root);
		UPjcSubsystem::Scan(false);
	};

	// two unused curves and a library the exclusions keep, empty at first
	IAssetRegistry& Registry = UPjcSubsystem::GetModuleAssetRegistry().Get();
	TArray<UPackage*> Packages;
	const auto NewCurve = [&Root, &Packages](const TCHAR* Name) {
		UCurveFloat* Curve = NewObject<UCurveFloat>(CreatePackage(*(Root / Name)), Name, RF_Public | RF_Standalone);
		FAssetRegistryModule::AssetCreated(Curve);
		Curve->MarkPackageDirty();
		Packages.Add(Curve->GetOutermost());
		return Curve;
	};
	UCurveFloat* Late = NewCurve(TEXT("C_Late"));
	NewCurve(TEXT("C_Alone"));
	UObjectLibrary* Holder = NewObject<UObjectLibrary>(CreatePackage(*(Root / TEXT("OL_Holder"))), TEXT("OL_Holder"), RF_Public | RF_Standalone);
	Holder->ObjectBaseClass = UCurveFloat::StaticClass();
	FAssetRegistryModule::AssetCreated(Holder);
	Holder->MarkPackageDirty();
	Packages.Add(Holder->GetOutermost());
	const auto SaveAndRead = [this, &Registry](const TArray<UPackage*>& ToSave) {
		if (!TestTrue(TEXT("saved"), UEditorLoadingAndSavingUtils::SavePackages(ToSave, false))) return false;
		TArray<FString> Files;
		for (const UPackage* Package : ToSave) {
			Files.Add(
				FPaths::ConvertRelativePathToFull(
					FPackageName::LongPackageNameToFilename(Package->GetName(), FPackageName::GetAssetPackageExtension())
				)
			);
		}
		Registry.ScanFilesSynchronous(Files, true);
		return true;
	};
	if (!SaveAndRead(Packages)) return false;
	Exclusions->ExcludedAssets.Add(TSoftObjectPtr<UObject> {FSoftObjectPath {Root / TEXT("OL_Holder.OL_Holder")}});

	const FName LateName {*(Root / TEXT("C_Late"))};
	const FName AloneName {*(Root / TEXT("C_Alone"))};
	if (!TestTrue(TEXT("scanned"), UPjcSubsystem::Scan(false))) return false;
	if (!TestFalse(TEXT("C_Late unused"), UPjcSubsystem::GetScanResult().IsUsed(LateName))) return false;
	if (!TestFalse(TEXT("C_Alone unused"), UPjcSubsystem::GetScanResult().IsUsed(AloneName))) return false;
	TSet<FName> UsedBefore;
	for (const auto& Pair : UPjcSubsystem::GetScanResult().Usage) {
		if (Pair.Value.bUsed) UsedBefore.Add(Pair.Key);
	}

	// an unsaved change in the library uses C_Late: the save before the delete makes it used
	Holder->AddObject(Late);
	Holder->MarkPackageDirty();
	if (!SaveAndRead({Holder->GetOutermost()})) return false;
	if (!TestTrue(TEXT("scanned after the save"), UPjcSubsystem::Scan(false))) return false;

	TArray<FName> ToDelete {LateName, AloneName};
	const TArray<FName> UsedNow = PjcActions::LeaveOutNewlyUsed(UsedBefore, UPjcSubsystem::GetScanResult().Usage, ToDelete);
	TestEqual(TEXT("C_Late became used"), UsedNow, TArray<FName> {LateName});
	TestEqual(TEXT("only C_Alone is deleted"), ToDelete, TArray<FName> {AloneName});
	// an asset used before the save is not reported as made used by it
	TArray<FName> Already {FName {*(Root / TEXT("OL_Holder"))}};
	TestEqual(TEXT("used before: not reported"), PjcActions::LeaveOutNewlyUsed(UsedBefore, UPjcSubsystem::GetScanResult().Usage, Already).Num(), 0);
	TestEqual(TEXT("used before: stays in the list"), Already.Num(), 1);

	TArray<FAssetData> Assets;
	for (const auto& Asset : UPjcSubsystem::GetScanResult().Unused) {
		if (ToDelete.Contains(Asset.PackageName)) Assets.Add(Asset);
	}
	if (!TestEqual(TEXT("C_Alone in the unused list"), Assets.Num(), 1)) return false;
	UPjcSubsystem::DeleteAssets(Assets, false, false);
	TestFalse(TEXT("C_Alone deleted"), FPackageName::DoesPackageExist(AloneName.ToString()));
	TestTrue(TEXT("C_Late on disk"), FPackageName::DoesPackageExist(LateName.ToString()));
	return true;
}

// an exclusion taken in place by the last result gives the same unused assets as a full scan
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPjcTestExcludeInPlace, "ProjectCleaner.Scan.ExcludeInPlace", PJC_TEST_FLAGS)

bool FPjcTestExcludeInPlace::RunTest(const FString& Parameters) {
	FPjcScopedScanSettings ScopedSettings {false};
	FPjcTestFixture Fixture;
	if (!Fixture.Build(*this)) return false;
	if (!TestTrue(TEXT("scanned"), UPjcSubsystem::Scan(false))) return false;

	// an unused asset that references other unused assets: they become used with it
	const FPjcScanResult& Result = UPjcSubsystem::GetScanResult();
	IAssetRegistry& Registry = UPjcSubsystem::GetModuleAssetRegistry().Get();
	const FAssetData* Picked = nullptr;
	for (const auto& Asset : Result.Unused) {
		TArray<FName> Deps;
		Registry.GetDependencies(Asset.PackageName, Deps);
		if (Deps.ContainsByPredicate([&Result](const FName Dep) {
				return Result.Status.Contains(Dep) && !Result.IsUsed(Dep);
			})) {
			Picked = &Asset;
			break;
		}
	}
	if (!TestNotNull(TEXT("an unused asset with unused dependencies"), Picked)) return false;
	const FAssetData Asset = *Picked;

	UPjcAssetExcludeSettings* Exclusions = GetMutableDefault<UPjcAssetExcludeSettings>();
	const TArray<TSoftObjectPtr<UObject>> AssetsBefore = Exclusions->ExcludedAssets;
	Exclusions->ExcludedAssets.Add(TSoftObjectPtr<UObject> {FSoftObjectPath {PjcShim::GetObjectPathString(Asset)}});
	ON_SCOPE_EXIT {
		Exclusions->ExcludedAssets = AssetsBefore;
		UPjcSubsystem::Scan(false);
	};

	const int32 NumUnusedBefore = Result.Unused.Num();
	if (!TestTrue(TEXT("applied in place"), UPjcSubsystem::ApplyExclusionsInPlace())) return false;
	TSet<FName> InPlace;
	for (const auto& Each : Result.Unused) InPlace.Add(Each.PackageName);
	TestTrue(TEXT("the excluded asset is used"), Result.IsUsed(Asset.PackageName));
	TestTrue(TEXT("the excluded asset is in the Excluded list"), Result.Excluded.Contains(Asset.PackageName));
	TestTrue(TEXT("its unused dependencies are used too"), InPlace.Num() < NumUnusedBefore - 1);

	if (!TestTrue(TEXT("full scan"), UPjcSubsystem::Scan(false))) return false;
	TSet<FName> Full;
	for (const auto& Each : Result.Unused) Full.Add(Each.PackageName);
	TestEqual(TEXT("same unused count as a full scan"), InPlace.Num(), Full.Num());
	TestTrue(TEXT("same unused assets as a full scan"), InPlace.Difference(Full).Num() == 0 && Full.Difference(InPlace).Num() == 0);
	return true;
}

// Clean project waits for saved assets: HasUnsavedAssets follows the dirty state of each package (Clean gate, ed98b2a)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPjcTestCleanGate, "ProjectCleaner.Clean.Gate", PJC_TEST_FLAGS)

bool FPjcTestCleanGate::RunTest(const FString& Parameters) {
	if (!FPjcTestFixture::IsTestHost()) {
		AddInfo(TEXT("Skipped, saves a test asset, runs only in test host projects"));
		return true;
	}

	const FString Folder = TEXT("/Game/PjcCleanGate");
	ON_SCOPE_EXIT {
		FPjcTestFixture::DeleteTestFolder(Folder);
	};
	UCurveFloat* Curve = NewObject<UCurveFloat>(CreatePackage(*(Folder / TEXT("C_Gate"))), TEXT("C_Gate"), RF_Public | RF_Standalone);
	FAssetRegistryModule::AssetCreated(Curve);
	Curve->MarkPackageDirty();
	if (!TestTrue(TEXT("saved"), UEditorLoadingAndSavingUtils::SavePackages({Curve->GetOutermost()}, false))) return false;

	const bool bOthersDirty = UPjcSubsystem::HasUnsavedAssets();
	if (bOthersDirty) {
		AddInfo(TEXT("other packages are unsaved in this editor, only the dirty check runs"));
	}
	Curve->MarkPackageDirty();
	TestTrue(TEXT("unsaved after a change"), UPjcSubsystem::HasUnsavedAssets());
	if (!TestTrue(TEXT("saved again"), UEditorLoadingAndSavingUtils::SavePackages({Curve->GetOutermost()}, false))) return false;
	if (!bOthersDirty) {
		TestFalse(TEXT("nothing unsaved after the save"), UPjcSubsystem::HasUnsavedAssets());
	}

	ObjectTools::ForceDeleteObjects({Curve}, false);
	return true;
}

// A window without rendering. Before UE 5.8 the engine stops when it asks one for its size, and it does so when an asset
// editor closes and saves the layout; "no size" is a valid answer.
class FPjcTestWindow : public FGenericWindow
{
  public:

	explicit FPjcTestWindow(const TSharedPtr<FGenericWindow>& Window) {
		if (Window.IsValid() && Window->IsDefinitionValid()) Definition = MakeShared<FGenericWindowDefinition>(Window->GetDefinition());
	}

	virtual bool GetRestoredDimensions(int32& X, int32& Y, int32& Width, int32& Height) override {
		return false;
	}

	static void ReplaceAll(const TArray<TSharedRef<SWindow>>& Windows) {
		// SetNativeWindow works only once for a window: the member itself, which a derived class may name
		struct FAccess : SWindow
		{
			static TSharedPtr<FGenericWindow> SWindow::* Get() {
				return &FAccess::NativeWindow;
			}
		};
		for (const TSharedRef<SWindow>& Window : Windows) {
			Window.Get().*FAccess::Get() = MakeShared<FPjcTestWindow>(Window->GetNativeWindow());
			ReplaceAll(Window->GetChildWindows());
		}
	}
};

// Clean project closes the asset editors first; CloseAssetEditors says whether every one closed (6dbd7f4)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPjcTestCloseEditors, "ProjectCleaner.Clean.CloseEditors", PJC_TEST_FLAGS)

bool FPjcTestCloseEditors::RunTest(const FString& Parameters) {
	if (!FPjcTestFixture::IsTestHost()) {
		AddInfo(TEXT("Skipped, opens an asset editor, runs only in test host projects"));
		return true;
	}
	if (!GEditor || !FSlateApplication::IsInitialized()) {
		AddInfo(TEXT("Skipped, needs the editor UI"));
		return true;
	}

	const FString Folder = TEXT("/Game/PjcCloseEditors");
	ON_SCOPE_EXIT {
		FPjcTestFixture::DeleteTestFolder(Folder);
	};
	UCurveFloat* Curve = NewObject<UCurveFloat>(CreatePackage(*(Folder / TEXT("C_Edited"))), TEXT("C_Edited"), RF_Public | RF_Standalone);
	FAssetRegistryModule::AssetCreated(Curve);
	Curve->MarkPackageDirty();
	if (!TestTrue(TEXT("saved"), UEditorLoadingAndSavingUtils::SavePackages({Curve->GetOutermost()}, false))) return false;

	// a copy that an editor keeps for itself, as the material editor does
	UCurveFloat* Copy = NewObject<UCurveFloat>(GetTransientPackage(), NAME_None, RF_Public);
	const TArray<FAssetData> Edited = PjcProblems::GetEditedAssets({Curve, Copy, nullptr});
	TestTrue(TEXT("the window lists only real assets"), Edited.Num() == 1 && Edited[0].PackageName == Curve->GetOutermost()->GetFName());

	UAssetEditorSubsystem* Editors = GEditor->GetEditorSubsystem<UAssetEditorSubsystem>();
	Editors->OpenEditorForAsset(Curve);
	if (!Editors->GetAllEditedAssets().Contains(Curve)) {
		AddInfo(TEXT("Skipped, the asset editor did not open in this editor run"));
	}
	else {
		if (!FApp::CanEverRender()) FPjcTestWindow::ReplaceAll(FSlateApplication::Get().GetTopLevelWindows());
		TestTrue(TEXT("every editor closed"), UPjcSubsystem::CloseAssetEditors());
		TestEqual(TEXT("no edited assets"), Editors->GetAllEditedAssets().Num(), 0);
	}
	TestTrue(TEXT("nothing open: closed"), UPjcSubsystem::CloseAssetEditors());

	ObjectTools::ForceDeleteObjects({Curve}, false);
	return true;
}

#endif
