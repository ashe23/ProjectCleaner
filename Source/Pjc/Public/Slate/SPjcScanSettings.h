// Copyright Ashot Barkhudaryan. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "PjcScanDraft.h"
#include "PjcTypes.h"
#include "Widgets/SCompoundWidget.h"
#include "Slate/SPjcListPicker.h"

class SBox;
class SToolTip;
class SVerticalBox;

/**
 * Scan settings panel shown by every tool: one line per setting (name, number from the last scan, control), what it
 * does in its tooltip. Lists and the rules that are always on open with their arrow. Edits the shared draft
 * (FPjcScanDraft), Rescan in the scan bar applies it.
 */
class SPjcScanSettings final : public SCompoundWidget
{
  public:

	SLATE_BEGIN_ARGS(SPjcScanSettings) {}
	SLATE_EVENT(FSimpleDelegate, OnClose)
	// set where the settings sit in a column (Assets): they fold up and down, remembered under this name
	SLATE_ARGUMENT(FName, FoldKey)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	virtual ~SPjcScanSettings() override;

	// What a list can hold (IgnoredPlugins, UsedClasses, ExcludedClasses, ExcludedFolders, ExcludedAssets), from the
	// last scan and the plugin manager, with what each item is
	static void GetPickerItems(const FName Id, TArray<FPjcPickerItem>& OutItems);

	// An entry of a list as it is shown: the name, and where it is
	static void SplitEntry(const FString& Entry, FString& OutName, FString& OutWhere);

  private:

	using FDraftFlag = bool FPjcScanDraft::*;
	using FDraftList = TArray<FString> FPjcScanDraft::*;

	void Rebuild();

	void RequestRebuild();

	void OnScanFinished();

	TSharedRef<SWidget> MakeHeader();

	// Asks, then sets every setting to the plugin default, saves and scans
	static void ConfirmReset();

	// A row with words in place of a control, e.g. No plugins
	TSharedRef<SWidget> MakeNoteRow(const FString& Label, const FString& Note, const FString& Description, const FString& More) const;
	struct FRow
	{
		FString Label;
		FString Value;
		TSharedPtr<SWidget> Control;

		// Before the value
		TSharedPtr<SWidget> Extra;
		TSharedPtr<SToolTip> ToolTip;

		// Edited, not scanned yet: marked
		bool bEdited = false;
		bool bDim = false;
		float Indent = 0.0f;

		// Shows or hides the rows under it, with an arrow before the label
		FSimpleDelegate OnFold;
		bool bOpen = false;
	};
	static TSharedRef<SWidget> MakeRow(const FRow& Row);

	static TSharedRef<SWidget> MakeSection(const FString& Title, const FString& ToolTip, const TSharedRef<SWidget>& Content);

	TSharedRef<SWidget>
	MakeFixedRow(const FString& Label, const int32 Num, const FString& What, const FString& Description, const FString& Extra = FString {}) const;

	TSharedRef<SWidget> MakeSwitchRow(const FString& Label, FDraftFlag Flag, const int32 Num, const FString& Description, const FString& More);

	TSharedRef<SWidget> MakeListRows(const FName Id, const FString& Label, FDraftList List, const FString& Placeholder, const FString& Description);

	// Entries of an open list that match its search
	void FillEntries(const FName Id, FDraftList List, const TSharedRef<SVerticalBox>& Rows);

	FSimpleDelegate OnClose;
	FName FoldKey;
	bool bFolded = false;
	TSharedPtr<SBox> Head;
	TSharedPtr<SBox> Body;
	bool bRulesOpen = false;
	TSet<FName> OpenLists;
	TMap<FName, FString> ListSearch;
	FDelegateHandle ScanFinishedHandle;
	FDelegateHandle DraftEditedHandle;

	bool bRebuildPending = false;

	// List whose picker is open, and its search text: the picker opens again after the panel is rebuilt
	FName AddingList;
	FString PickerQuery;
	TWeakPtr<class SPjcListPicker> Picker;

	// numbers from the last scan
	TMap<EPjcUsageReason, int32> NumRoots;
	int32 NumLocalized = 0;
	int32 NumFolderLabelOnly = 0;
	int32 NumFolderLabelUnused = 0;
	int64 SizeFolderLabelUnused = 0;
	int32 NumProjectPlugins = 0;
	int32 NumDeveloperFolders = 0;
};
