// Copyright Ashot Barkhudaryan. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

namespace PjcConstants
{
	// modules
	static const FName ModulePjcName {TEXT("ProjectCleaner")};
	static const FName ModulePjcStylesName {TEXT("ProjectCleanerStyles")};
	static const FName ModulePjcTitle {TEXT("Project Cleaner")};
	static const FName ModuleAssetRegistry {TEXT("AssetRegistry")};
	static const FName ModuleAssetTools {TEXT("AssetTools")};
	static const FName ModuleContentBrowser {TEXT("ContentBrowser")};
	static const FName ModulePropertyEditor {TEXT("PropertyEditor")};

	// paths
	static FName PathDevelopers {TEXT("/Game/Developers")};
	static FName PathCollections {TEXT("/Game/Collections")};
	static FName PathMSPresets {TEXT("/Game/MSPresets")};

	// tabs
	static const FName TabProjectCleaner {TEXT("TabProjectCleaner")};
	static const FName TabAssetsUnused {TEXT("TabAssetsUnused")};
	static const FName TabInspector {TEXT("TabInspector")};
	static const FName TabIssues {TEXT("TabIssues")};

	// widget index
	static int32 WidgetIndexIdle = 0;
	static int32 WidgetIndexWorking = 1;

	// misc
	// assets loaded at the same time for a delete: a group is deleted and freed before the next one loads
	static constexpr int32 BucketSize = 100;
	static const FName EmptyTagName {TEXT("PjcEmptyTag")};
	static const TSet<FString> AssetFileExtensions {TEXT("umap"), TEXT("uasset")};

	// files of the engine in a content folder: assets, their data files, collections
	static const TSet<FString>
		EngineFileExtensions {TEXT("umap"), TEXT("uasset"), TEXT("uexp"), TEXT("ubulk"), TEXT("uptnl"), TEXT("upayload"), TEXT("collection")};
	static const TSet<FString> SourceFileExtensions {
	  TEXT("cpp"),
	  TEXT("cc"),
	  TEXT("cxx"),
	  TEXT("c"),
	  TEXT("ixx"),
	  TEXT("mm"),
	  TEXT("m"),
	  TEXT("h"),
	  TEXT("hh"),
	  TEXT("hpp"),
	  TEXT("hxx"),
	  TEXT("inl"),
	  TEXT("cs")
	};
	static const TSet<FString> ConfigFileExtensions {TEXT("ini")};
	static const TSet<FString> PythonFileExtensions {TEXT("py")};
	static const FString UrlGithub {TEXT("https://github.com/ashe23/ProjectCleaner")};
	static const FString UrlDocs {TEXT("https://github.com/ashe23/ProjectCleaner/wiki")};
	static const FString UrlIssueTracker {TEXT("https://github.com/ashe23/ProjectCleaner/issues")};
	static const FString UrlAuthor {TEXT("https://github.com/ashe23")};
	static const FString UrlFab {TEXT("https://www.unrealengine.com/marketplace/en-US/product/4d7f5dc837fc4b009bb91e678adf9fd0")};
}	// namespace PjcConstants
