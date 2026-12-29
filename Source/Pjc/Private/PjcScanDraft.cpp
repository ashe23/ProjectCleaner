// Copyright Ashot Barkhudaryan. All Rights Reserved.

#include "PjcScanDraft.h"
#include "PjcSettings.h"
#include "PjcShim.h"
#include "PjcTypes.h"

namespace
{
	// unity builds join files: names unique to this file
	TOptional<FPjcScanDraft> PjcSharedDraft;
	FSimpleMulticastDelegate PjcDraftEdited;

	// the settings the draft started from. What a panel did not edit follows the settings when they change elsewhere
	// (e.g. Project Settings)
	FPjcScanDraft PjcDraftBase;

	template<typename T>
	void PjcFollow(T& Draft, const T& Base, const T& Settings) {
		if (Draft == Base) Draft = Settings;
	}
}	// namespace

FPjcScanDraft FPjcScanDraft::FromSettings() {
	const UPjcScanSettings* Settings = GetDefault<UPjcScanSettings>();
	const UPjcAssetExcludeSettings* Exclusions = GetDefault<UPjcAssetExcludeSettings>();

	FPjcScanDraft Result;
	Result.bScanProjectPlugins = Settings->bScanProjectPlugins;
	Result.IgnoredPlugins = Settings->IgnoredPlugins;
	Result.bScanDevelopers = Settings->bScanDevelopers;
	Result.bUnregisteredPrimaryUsed = Settings->bUnregisteredPrimaryUsed;
	Result.bCinematicAssetsUsed = Settings->bCinematicAssetsUsed;
	for (const auto& Folder : Exclusions->ExcludedFolders) {
		if (!Folder.Path.IsEmpty()) {
			Result.ExcludedFolders.Add(Folder.Path);
		}
	}
	for (const auto& Class : Exclusions->ExcludedClasses) {
		if (!Class.IsNull()) {
			Result.ExcludedClasses.Add(Class.ToSoftObjectPath().ToString());
		}
	}
	for (const auto& Asset : Exclusions->ExcludedAssets) {
		if (!Asset.IsNull()) {
			Result.ExcludedAssets.Add(Asset.ToSoftObjectPath().ToString());
		}
	}
	return Result;
}

void FPjcScanDraft::ApplyToSettings() const {
	UPjcScanSettings* Settings = GetMutableDefault<UPjcScanSettings>();
	Settings->bScanProjectPlugins = bScanProjectPlugins;
	Settings->IgnoredPlugins = IgnoredPlugins;
	Settings->bScanDevelopers = bScanDevelopers;
	Settings->bUnregisteredPrimaryUsed = bUnregisteredPrimaryUsed;
	Settings->bCinematicAssetsUsed = bCinematicAssetsUsed;
	PjcShim::UpdateDefaultConfigFile(Settings);

	UPjcAssetExcludeSettings* Exclusions = GetMutableDefault<UPjcAssetExcludeSettings>();
	Exclusions->ExcludedFolders.Reset();
	for (const auto& Folder : ExcludedFolders) {
		Exclusions->ExcludedFolders.Add(FDirectoryPath {Folder});
	}
	Exclusions->ExcludedClasses.Reset();
	for (const auto& ClassPath : ExcludedClasses) {
		Exclusions->ExcludedClasses.Add(TSoftClassPtr<UObject> {FSoftObjectPath {ClassPath}});
	}
	Exclusions->ExcludedAssets.Reset();
	for (const auto& AssetPath : ExcludedAssets) {
		Exclusions->ExcludedAssets.Add(TSoftObjectPtr<UObject> {FSoftObjectPath {AssetPath}});
	}
	PjcShim::UpdateDefaultConfigFile(Exclusions);

	PjcDraftBase = FromSettings();
}

bool FPjcScanDraft::operator==(const FPjcScanDraft& Other) const {
	const bool bScope
		= bScanProjectPlugins == Other.bScanProjectPlugins && IgnoredPlugins == Other.IgnoredPlugins && bScanDevelopers == Other.bScanDevelopers;
	const bool bRules = bUnregisteredPrimaryUsed == Other.bUnregisteredPrimaryUsed && bCinematicAssetsUsed == Other.bCinematicAssetsUsed;
	const bool bExcluded = ExcludedFolders == Other.ExcludedFolders && ExcludedClasses == Other.ExcludedClasses;
	return bScope && bRules && bExcluded && ExcludedAssets == Other.ExcludedAssets;
}

int32 FPjcScanDraft::GetNumChanged() const {
	const FPjcScanDraft Defaults;
	int32 Num = 0;
	for (const auto Flag :
		 {&FPjcScanDraft::bScanProjectPlugins,
		  &FPjcScanDraft::bScanDevelopers,
		  &FPjcScanDraft::bUnregisteredPrimaryUsed,
		  &FPjcScanDraft::bCinematicAssetsUsed}) {
		Num += this->*Flag != Defaults.*Flag ? 1 : 0;
	}
	return Num + IgnoredPlugins.Num() + ExcludedFolders.Num() + ExcludedClasses.Num() + ExcludedAssets.Num();
}

FPjcScanDraft& FPjcScanDraft::Get() {
	if (!PjcSharedDraft.IsSet()) {
		PjcSharedDraft = FromSettings();
		PjcDraftBase = PjcSharedDraft.GetValue();
	}
	else {
		const FPjcScanDraft Settings = FromSettings();
		if (Settings != PjcDraftBase) {
			FPjcScanDraft& Draft = PjcSharedDraft.GetValue();
			PjcFollow(Draft.bScanProjectPlugins, PjcDraftBase.bScanProjectPlugins, Settings.bScanProjectPlugins);
			PjcFollow(Draft.IgnoredPlugins, PjcDraftBase.IgnoredPlugins, Settings.IgnoredPlugins);
			PjcFollow(Draft.bScanDevelopers, PjcDraftBase.bScanDevelopers, Settings.bScanDevelopers);
			PjcFollow(Draft.bUnregisteredPrimaryUsed, PjcDraftBase.bUnregisteredPrimaryUsed, Settings.bUnregisteredPrimaryUsed);
			PjcFollow(Draft.bCinematicAssetsUsed, PjcDraftBase.bCinematicAssetsUsed, Settings.bCinematicAssetsUsed);
			PjcFollow(Draft.ExcludedFolders, PjcDraftBase.ExcludedFolders, Settings.ExcludedFolders);
			PjcFollow(Draft.ExcludedClasses, PjcDraftBase.ExcludedClasses, Settings.ExcludedClasses);
			PjcFollow(Draft.ExcludedAssets, PjcDraftBase.ExcludedAssets, Settings.ExcludedAssets);
			PjcDraftBase = Settings;
		}
	}
	return PjcSharedDraft.GetValue();
}

bool FPjcScanDraft::IsChanged() {
	return Get() != FromSettings();
}

void FPjcScanDraft::NotifyEdited() {
	PjcDraftEdited.Broadcast();
}

void FPjcScanDraft::Revert() {
	PjcSharedDraft = FromSettings();
	PjcDraftBase = PjcSharedDraft.GetValue();
	PjcDraftEdited.Broadcast();
}

FSimpleMulticastDelegate& FPjcScanDraft::OnEdited() {
	return PjcDraftEdited;
}
