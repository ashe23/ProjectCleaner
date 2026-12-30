// Copyright Ashot Barkhudaryan. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

// One place inside an asset that holds a reference to another asset
struct FPjcLocation
{
	// The asset that is set there
	FName Target;

	// Where: the parts of the asset from the outside in ("Components", "Mesh"), then the property that holds it
	TArray<FString> Parts;
	FString Property;
};

// The places of one asset
struct FPjcLocations
{
	TArray<FPjcLocation> Places;

	// Assets the asset registry says it uses, but no property of the loaded asset holds
	TArray<FName> NotFound;

	// The package was not in memory before: Unload lets it go again
	bool bLoadedHere = false;
};

/**
 * Where inside an asset each asset it uses is set. The asset registry knows which assets a package uses, not where:
 * for that the package is loaded and every object in it is walked, property by property. Nothing is loaded unless
 * asked for (the Inspector asks on a button), maps never.
 */
class FPjcLocationReader
{
  public:

	// Whether the package may be read: an asset of the scanned kind, not a map
	static bool CanRead(const FName Package);

	// Size on disk of the packages and of what they load with them that is not in memory yet, each package once
	static int64 GetLoadSize(const TArray<FName>& Packages);

	// Loads the package and reads it. False when it cannot be loaded
	static bool Read(const FName Package, FPjcLocations& Out);

	// Lets the packages go that Read loaded. What the editor still holds stays in memory; returns how many went
	static int32 Unload(const TArray<FName>& Packages);

	static bool IsLoaded(const FName Package);
};

/**
 * What the Inspector read: the places of each asset, and which assets it loaded for that. The places stay when the assets
 * are unloaded, until the next scan.
 */
class FPjcLocationStore
{
  public:

	const FPjcLocations* Find(const FName Package) const {
		return Read.Find(Package);
	}

	bool IsRead(const FName Package) const {
		return Read.Contains(Package);
	}

	const TMap<FName, FPjcLocations>& GetRead() const {
		return Read;
	}

	// Assets loaded here and not unloaded since
	const TSet<FName>& GetLoaded() const {
		return Loaded;
	}

	// Reads the packages that were not read. OnStep runs before each one, false stops: what is read stays.
	// Returns false when it was stopped
	bool ReadAll(const TArray<FName>& Packages, TFunctionRef<bool(const FName Package)> OnStep, TArray<FName>& OutFailed);

	// Returns how many went, the editor can still use the others
	int32 Unload(const TArray<FName>& Packages);

	// A new scan: the places can be old. What was loaded stays known, to unload it
	void ResetRead() {
		Read.Reset();
	}

  private:

	TMap<FName, FPjcLocations> Read;
	TSet<FName> Loaded;
};

/**
 * A place as the Inspector shows it: without the inner parts of the engine and without generated numbers. A slot number stays
 * with its list: "Materials [1]". Places that look the same are one, with all full paths.
 */
struct FPjcPlace
{
	// The part of the asset that holds it ("CharacterMesh0"), empty for the asset itself
	FString Object;
	FString Property;

	// What kind of part it is, in words of the editor: "Component", "Material slot"
	FString Kind;
	TArray<FString> Full;

	// "CharacterMesh0 > Skeletal Mesh Asset"
	FString GetText() const;

	// The first full path in two parts: all before the property, and the property
	void GetFullParts(FString& OutPath, FString& OutProperty) const;

	// The property without its slot number, to group by it
	FString GetGroup() const;

	// Where Target is set in the asset that was read
	static TArray<FPjcPlace> Find(const FPjcLocations& Read, const FName Target);

	// The parts of a full path that say something, the property last
	static TArray<FString> Shorten(const TArray<FString>& Parts);
};
