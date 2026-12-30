// Copyright Ashot Barkhudaryan. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Engine/DeveloperSettings.h"
#include "Engine/EngineTypes.h"
#include "PjcSettings.generated.h"

UENUM()
enum class EPjcToolbarLocation : uint8
{
	Hidden UMETA(DisplayName = "Hidden"),
	PlayToolbar UMETA(DisplayName = "Play Toolbar", ToolTip = "Next to Play buttons (UE4: main level editor toolbar)"),
	AssetsToolbar UMETA(DisplayName = "Assets Toolbar", ToolTip = "Next to Content and Blueprint buttons (UE5 only)"),
	UserToolbar UMETA(DisplayName = "User Toolbar", ToolTip = "Right side of toolbar (UE5 only)"),
};

/**
 * Project wide scanning rules. Saved to DefaultEditor.ini, so whole team shares them.
 * Project Settings > Plugins > Project Cleaner
 */
UCLASS(Config = Editor, DefaultConfig, meta = (DisplayName = "Project Cleaner"))
class UPjcScanSettings final : public UDeveloperSettings
{
	GENERATED_BODY()

  public:

	UPjcScanSettings();

	virtual FName GetCategoryName() const override;
#if WITH_EDITOR
	virtual FText GetSectionText() const override;

	virtual FText GetSectionDescription() const override;
#endif

	// Scan content of project plugins too, not only /Game.
	// Needed for plugin based projects (e.g. Lyra GameFeatures). Plugin assets used only by unused assets become unused.
	// When off, references from project plugins still keep /Game assets used.
	UPROPERTY(EditAnywhere, Config, Category = "Scan Roots")
	bool bScanProjectPlugins = false;

	// Project plugins that are never scanned (plugin names). Their assets are never deleted.
	UPROPERTY(EditAnywhere, Config, Category = "Scan Roots", meta = (EditCondition = "bScanProjectPlugins"))
	TArray<FString> IgnoredPlugins;

	// Scan Content/Developers too. It holds test assets of each developer. Off by default.
	// When off, the scan skips the folder like an ignored plugin. Nothing in it is listed or deleted, and assets it uses stay used.
	UPROPERTY(EditAnywhere, Config, Category = "Scan Roots")
	bool bScanDevelopers = false;

	// always used, not settings: primary assets (every map and what the Asset Manager registers), editor assets,
	// assets named in source and config files, assets in the folder of a Primary Asset Label whose cook rule packages it

	// Assets of a primary asset class that Asset Manager did not register count as used. For example, assets outside
	// the folders of their type, or in a game feature plugin that is not registered yet. On by default, because the game
	// can still load them. Turn off when a type has a very broad base class and too many assets stay used.
	UPROPERTY(EditAnywhere, Config, Category = "Used Assets", meta = (DisplayName = "Unregistered Primary Classes Used"))
	bool bUnregisteredPrimaryUsed = true;

	// Cinematic assets count as used: Level Sequences, Template Sequences, Movie Render Queue and Movie Render Graph configs.
	// They are usually rendered or played without being referenced by any level.
	UPROPERTY(EditAnywhere, Config, Category = "Used Assets")
	bool bCinematicAssetsUsed = true;

	// Old place of the excluded classes (Always used classes): moved into the exclusions once at startup, then empty
	UPROPERTY(Config)
	TArray<TSoftClassPtr<UObject>> UsedClasses;

	// Metadata folder of a cook from another machine, e.g. a build machine (Saved/Cooked/<Platform>/<Project>/Metadata,
	// with DevelopmentAssetRegistry.bin). The cook check reads it together with the cooks in this project folder.
	// Project Cleaner never cooks by itself.
	UPROPERTY(EditAnywhere, Config, Category = "Cook Check", meta = (DisplayName = "Build Machine Cook Metadata"))
	FDirectoryPath CookMetadataFolder;

	// Classes that are cinematic assets, resolved for current engine version
	static TArray<FString> GetCinematicClassPaths();

	// Editor tools and editor tool data from engine plugins (with derived classes), resolved for current engine version
	static TArray<FString> GetEditorClassPaths();
};

/**
 * Per user editor preferences.
 * Editor Preferences > Plugins > Project Cleaner
 */
UCLASS(Config = EditorPerProjectUserSettings, meta = (DisplayName = "Project Cleaner"))
class UPjcEditorSettings final : public UDeveloperSettings
{
	GENERATED_BODY()

  public:

	virtual FName GetContainerName() const override;

	virtual FName GetCategoryName() const override;
#if WITH_EDITOR
	virtual FText GetSectionText() const override;

	virtual FText GetSectionDescription() const override;

	virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
#endif

	// Where Project Cleaner button is shown in level editor toolbar. Window menu entry is always available.
	UPROPERTY(EditAnywhere, Config, Category = "Interface")
	EPjcToolbarLocation ToolbarLocation = EPjcToolbarLocation::PlayToolbar;

	// Skip engine "About to load N assets" question while Project Cleaner deletes assets (UE 5.4+).
	// Project Cleaner already asks for confirmation before deleting. Always skipped in commandlets.
	UPROPERTY(EditAnywhere, Config, Category = "Deletion")
	bool bSkipAssetLoadWarning = true;

	DECLARE_MULTICAST_DELEGATE(FPjcDelegateSettingsChanged);

	FPjcDelegateSettingsChanged OnChanged;
};
