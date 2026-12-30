// Copyright Ashot Barkhudaryan. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "PjcInspector.h"
#include "PjcLocations.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"

class FAssetThumbnailPool;
class SWidget;

/**
 * What the parts of the Inspector share: the asset it shows, the references of the last scan, and what was read.
 * The tab owns it and sets the actions.
 */
struct FPjcInspectorContext
{
	FPjcInspectorModel Model;
	FPjcLocationStore Locations;
	TSharedPtr<FAssetThumbnailPool> Pool;

	FName Focus;

	// its node, INDEX_NONE before a scan
	int32 Node = INDEX_NONE;

	// the row that menus and keys act on, INDEX_NONE for the asset itself
	int32 Picked = INDEX_NONE;

	// Used by is grouped by property, not by class
	bool bByProperty = false;

	// Groups the user opened or closed, and rows that show their places
	TMap<FString, bool> Folds;
	TSet<FString> Opened;

	// Shows another asset
	TFunction<void(const FName Package)> Inspect;

	// Loads the assets and reads where they set their references
	TFunction<void(const TArray<FName>& Holders)> Read;
	TFunction<void(const TArray<FName>& Packages)> SelectInAssets;

	// The right-click menu of an asset. AddWhere adds the entries of a reference after the first group
	TFunction<TSharedRef<SWidget>(const int32 Node, const TFunction<void(FMenuBuilder& Menu)>& AddWhere)> MakeMenu;

	// The packages that can be read and were not, each once
	TArray<FName> GetUnread(const TArray<FName>& Holders) const;
};

// Small widgets of the Inspector
namespace PjcInspectorUi
{
	constexpr float RowHeight = 24.0f;

	// The font of a text block, for texts that end with an ellipsis
	FSlateFontInfo GetTextFont();

	FString GetName(const FName Package);

	const TCHAR* GetStatusText(const EPjcAssetStatus Status, const bool bScanned);

	FLinearColor GetStatusColor(const EPjcAssetStatus Status, const bool bScanned);

	const TCHAR* GetKindText(const EPjcLinkKind Kind);

	const TCHAR* GetKindToolTip(const EPjcLinkKind Kind);

	TSharedRef<SWidget> MakeKind(const EPjcLinkKind Kind);

	// Class stripe, preview and name. It takes the width it gets
	TSharedRef<SWidget> MakeAsset(
		const FAssetData& Asset,
		const FName Package,
		const TSharedPtr<FAssetThumbnailPool>& Pool,
		const TAttribute<FText>& Highlight = FText::GetEmpty()
	);

	// Text in a style color (Muted, Strong), e.g. a cell
	TSharedRef<SWidget> MakeText(const FString& Text, const FName Color = NAME_None, const FString& ToolTip = FString {});

	// A word that acts as a link
	TSharedRef<SWidget> MakeLink(const FString& Text, const FString& ToolTip, const FName Color, TFunction<void()> OnClick);

	enum class EButton : uint8
	{
		Plain,
		Main,
		Danger,
	};

	TSharedRef<SWidget>
	MakeButton(const FString& Label, const FString& ToolTip, const EButton Look, TFunction<void()> OnClick, const bool bEnabled = true);

	// One of several choices next to each other
	TSharedRef<SWidget> MakeChoice(
		const FString& Label,
		const int32 Num,
		const FString& ToolTip,
		TFunction<bool()> IsOn,
		TFunction<void()> OnClick,
		const bool bEnabled = true
	);

	bool IsMap(const FAssetData& Asset);

	EPjcAssetStatus GetStatus(const FName Package);

	// Where a reference is set
	struct FWhere
	{
		// The asset that holds it can be read and was not
		bool bUnread = false;

		// Why there is no place: it is in a level, or it is not a reference
		FString Text;
		FString ToolTip;
		TArray<FPjcPlace> Places;
	};
	// Target: the asset that Holder uses. Link: the reference, from either side
	FWhere FindWhere(const FPjcInspectorContext& Context, const int32 Holder, const int32 Target, const FPjcModelLink& Link);

	// A path in one line: a long one is cut before its last part, so the property always shows. Note: a word after it
	TSharedRef<SWidget> MakePath(const FString& Path, const FString& Property, const FString& Note);

	// Cell of the column Where: the first place and how many more, the text, or a link that reads it
	TSharedRef<SWidget> MakeWhere(const FWhere& Where, const FString& HolderName, TFunction<void()> OnShow);

	// Cells of a table row or its header. The columns: a share of the free width, or a fixed width when negative
	TSharedRef<SWidget> MakeCells(const TArray<float>& Columns, const TArray<TSharedRef<SWidget>>& Cells);

	TSharedRef<SWidget> MakeHeader(const TArray<float>& Columns, const TArray<FString>& Labels, const TArray<FString>& ToolTips, const float Indent);

	const FTableRowStyle& GetRowStyle();

	// Without the search box of the engine
	FMenuBuilder MakeMenuBuilder();

	// Menu entry with its key, or what it does, on the right
	void AddMenuEntry(
		FMenuBuilder& Menu,
		const FString& Label,
		const FString& Hint,
		const FString& ToolTip,
		TFunction<void()> OnClick,
		const bool bEnabled = true,
		const FName Color = NAME_None
	);

	void Copy(const FString& Text, const FString& What);

	void Browse(const TArray<FAssetData>& Assets);
}	// namespace PjcInspectorUi
