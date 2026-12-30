// Copyright Ashot Barkhudaryan. All Rights Reserved.

#include "PjcSettings.h"
#include "PjcShim.h"
#include "PjcTypes.h"

UPjcScanSettings::UPjcScanSettings() {}

#if WITH_EDITOR
void UPjcAssetExcludeSettings::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) {
	Super::PostEditChangeProperty(PropertyChangedEvent);

	PjcShim::UpdateDefaultConfigFile(this);
}

void UPjcFileExcludeSettings::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) {
	Super::PostEditChangeProperty(PropertyChangedEvent);

	PjcShim::UpdateDefaultConfigFile(this);
}
#endif

FName UPjcScanSettings::GetCategoryName() const {
	return TEXT("Plugins");
}

#if WITH_EDITOR
FText UPjcScanSettings::GetSectionText() const {
	return FText::FromString(TEXT("Project Cleaner"));
}

FText UPjcScanSettings::GetSectionDescription() const {
	return FText::FromString(TEXT("Rules that decide which assets Project Cleaner counts as used. Your team shares them through DefaultEditor.ini."));
}
#endif

TArray<FString> UPjcScanSettings::GetCinematicClassPaths() {
	// classes from disabled plugins or other engine versions simply do not resolve and are skipped
	return {
	  TEXT("/Script/LevelSequence.LevelSequence"),
	  TEXT("/Script/TemplateSequence.TemplateSequence"),
	  TEXT("/Script/MovieRenderPipelineCore.MoviePipelineQueue"),
	  TEXT("/Script/MovieRenderPipelineCore.MoviePipelinePrimaryConfig"),
	  TEXT("/Script/MovieRenderPipelineCore.MoviePipelineMasterConfig"),
	  TEXT("/Script/MovieRenderPipelineCore.MovieGraphConfig"),
	};
}

TArray<FString> UPjcScanSettings::GetEditorClassPaths() {
	// the editor loads them by class (validators, scriptable tools) or they are tool data; classes of disabled plugins
	// or other engine versions do not resolve and are skipped
	return {
	  TEXT("/Script/DataValidation.EditorValidatorBase"),
	  TEXT("/Script/ScriptableToolsFramework.ScriptableInteractiveTool"),
	  TEXT("/Script/UserToolBoxCore.UTBEditorBlueprint"),
	  TEXT("/Script/ModelContextProtocolEditor.ModelContextProtocolEditorToolLibraryBlueprint"),
	  TEXT("/Script/VCamCoreEditor.EditorOnlyVCamModifierBlueprint"),
	  TEXT("/Script/NamingTokensEditor.EditorUtilityNamingTokens"),
	  TEXT("/Script/WorldBookmark.WorldBookmark"),
	  TEXT("/Script/ToolPresetAsset.InteractiveToolsPresetCollectionAsset"),
	  TEXT("/Script/ControlRig.ControlRigPoseAsset"),
	  TEXT("/Script/TakesCore.TakePreset"),
	  TEXT("/Script/LevelSnapshots.LevelSnapshot"),
	  TEXT("/Script/LevelSnapshotFilters.LevelSnapshotBlueprintFilter"),
	  TEXT("/Script/RemoteControl.RemoteControlPreset"),
	  // MetaHuman sources: nothing references them, and a character cannot be edited without them
	  TEXT("/Script/MetaHumanCharacter.MetaHumanCharacter"),
	  TEXT("/Script/MetaHumanCharacterPalette.MetaHumanCharacterPalette"),
	  TEXT("/Script/MetaHumanIdentity.MetaHumanIdentity"),
	  TEXT("/Script/MetaHumanPerformance.MetaHumanPerformance"),
	  TEXT("/Script/MetaHumanCaptureSource.MetaHumanCaptureSource"),
	  TEXT("/Script/MetaHumanCaptureSource.MetaHumanCaptureSourceSync"),
	  TEXT("/Script/MetaHumanFaceAnimationSolver.MetaHumanFaceAnimationSolver"),
	  TEXT("/Script/MetaHumanFaceContourTracker.MetaHumanFaceContourTrackerAsset"),
	  TEXT("/Script/MetaHumanFaceFittingSolver.MetaHumanFaceFittingSolver"),
	};
}

FName UPjcEditorSettings::GetContainerName() const {
	return TEXT("Editor");
}

FName UPjcEditorSettings::GetCategoryName() const {
	return TEXT("Plugins");
}

#if WITH_EDITOR
FText UPjcEditorSettings::GetSectionText() const {
	return FText::FromString(TEXT("Project Cleaner"));
}

FText UPjcEditorSettings::GetSectionDescription() const {
	return FText::FromString(TEXT("Project Cleaner interface preferences."));
}

void UPjcEditorSettings::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) {
	Super::PostEditChangeProperty(PropertyChangedEvent);

	OnChanged.Broadcast();
}
#endif
