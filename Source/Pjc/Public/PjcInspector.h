// Copyright Ashot Barkhudaryan. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "AssetRegistry/AssetData.h"
#include "PjcScanResult.h"

// What a reference is, from the asset registry dependency properties
enum class EPjcLinkKind : uint8
{
	// loads together with the asset
	Hard,
	// loaded on demand by path
	Soft,
	// kept in the editor, does not ship with the game
	EditorOnly,
};

// One row of an asset's "Used by" or "Uses" list
struct FPjcInspectorLink
{
	FName Package;
	EPjcLinkKind Kind = EPjcLinkKind::Hard;

	// Not a reference of its own: it goes through an actor or object the map saves in its own file
	bool bThrough = false;
};

// What the Inspector read from the asset registry, kept so the next asset opens fast: a map with thousands of actor
// files takes seconds to read. Its owner empties it when the project is scanned again
struct FPjcInspectorCache
{
	struct FLinks
	{
		TArray<FPjcInspectorLink> Links;
		int32 Through = 0;
	};

	TMap<FName, FLinks> UsedBy;
	TMap<FName, FLinks> Uses;

	// actor or object file -> its map, None when it has none
	TMap<FName, FName> Owners;

	void Reset() {
		UsedBy.Reset();
		Uses.Reset();
		Owners.Reset();
	}
};

// A reference between two assets of the model
struct FPjcModelLink
{
	int32 Other = INDEX_NONE;
	EPjcLinkKind Kind = EPjcLinkKind::Hard;

	// Not a reference: the scan keeps the asset for this one (a localized copy, an asset in the folder of a label)
	EPjcUsageReason Via = EPjcUsageReason::None;
	bool bThrough = false;
};

// What brings an asset into the game: a primary asset, or an asset used for another reason (code, settings, a plugin)
struct FPjcSource
{
	int32 Node = INDEX_NONE;

	// Primary asset type ("Map"), None for another source
	FName Type;

	// The weakest reference on the way
	EPjcLinkKind Kind = EPjcLinkKind::Hard;

	// From the source down to the asset. Only the asset when the game loads it by itself
	TArray<int32> Path;
};

/**
 * Every reference between the scanned assets, read once per scan for the Inspector. It tells what uses an
 * asset, what it uses, what brings it into the game and what keeps it used. Of the content outside the scan (engine, ignored plugins) it has what
 * scanned assets use, and what uses scanned assets, directly or through other content outside the scan.
 */
struct FPjcInspectorModel
{
	// The scan it was read for
	FDateTime Time {0};
	TArray<FName> Packages;
	TArray<FAssetData> Assets;
	TArray<TArray<FPjcModelLink>> Uses;
	TArray<TArray<FPjcModelLink>> UsedBy;
	TArray<int64> Sizes;

	// Scanned: in the scan result. Used: kept by the scan (Review too). Root: kept for its own reason, not through another asset
	TArray<bool> bScanned;
	TArray<bool> bUsed;
	TArray<bool> bRoot;
	TArray<EPjcUsageReason> Reasons;

	// The game uses it (status Used)
	TArray<bool> bGame;

	// Primary asset type, None when it is not a primary asset
	TArray<FName> PrimaryTypes;

	// Reads every reference of the scanned assets (a progress window when it takes long)
	void Build(const FPjcScanResult& Result, FPjcInspectorCache* Cache = nullptr);

	bool IsBuiltFor(const FPjcScanResult& Result) const {
		return Result.IsValid() && Time == Result.Time;
	}

	int32 Find(const FName Package) const;

	int32 Num() const {
		return Packages.Num();
	}

	// The asset that keeps it used: every way from a root to it goes through this one. SeveralRoots when there is no such
	// asset, INDEX_NONE for a root and for an asset that no root reaches
	int32 GetKeeper(const int32 Node) const;

	static constexpr int32 SeveralRoots = -2;

	// What brings it into the game, each with its shortest path: maps, the other primary assets, then other sources. A path of
	// hard references comes before a shorter one with a soft reference. What loads a map is not followed: the map is the answer
	TArray<FPjcSource> GetSources(const int32 Node) const;

	// What uses the package (bUsedBy) or what it uses. Actors and objects a World Partition map saves in their own
	// files are part of their map, not assets: they are left out and the list goes on through them, so a map lists
	// the meshes its actors use and a mesh lists the maps. OutThrough: how many of those files the list went through
	static void
	GetLinks(const FName Package, const bool bUsedBy, TArray<FPjcInspectorLink>& Out, int32& OutThrough, FPjcInspectorCache* Cache = nullptr);

	// Package of an actor or object saved in its own file ('__ExternalActors__', '__ExternalObjects__')
	static bool IsExternal(const FName Package);

  private:

	// The asset that every way from a root passes last before each node: SeveralRoots when there is none, INDEX_NONE when no
	// root reaches it. Made on the first question
	const TArray<int32>& GetDominators() const;

	mutable TArray<int32> Dominators;

	TMap<FName, int32> IndexOf;

	// Adds a package once. Returns its node
	int32 AddNode(const FName Package, const FPjcScanResult& Result, const TMap<FName, const FAssetData*>& Known);

	// Adds the content outside the scan that uses the first NumScanned nodes, over all levels
	void ReadOutside(const int32 NumScanned, const FPjcScanResult& Result, FPjcInspectorCache& Cache);

	static void ReadLinks(const FName Package, const bool bUsedBy, TArray<FPjcInspectorLink>& Out, int32& OutThrough, FPjcInspectorCache* Cache);
};
