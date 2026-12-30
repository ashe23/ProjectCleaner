// Copyright Ashot Barkhudaryan. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "PjcInspector.h"
#include "PjcLocations.h"
#include "Slate/PjcInspectorWidgets.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/Views/SListView.h"

class SBox;
class SSearchBox;

// Row of the list: a group of assets, an asset, or a place where the asset above sets the reference
struct FPjcInspectorItem
{
	enum class EKind : uint8
	{
		Group,
		Asset,
		Place,
	};
	EKind Kind = EKind::Asset;

	// Keeps it open and selected when the list is built again
	FString Key;
	bool bOpen = false;

	// Group: its assets as indices of the list
	FString Label;
	FLinearColor Color = FLinearColor::Transparent;
	TArray<int32> Members;

	// Asset and Place: the index of the asset. Property: the group it is in, by property
	int32 Link = INDEX_NONE;
	FString Property;
	bool bInGroup = false;

	// Place: its index, INDEX_NONE for the text why there is none
	int32 Place = INDEX_NONE;
};

/**
 * Used by and Needs: the assets that use the asset, or that it uses, with where the reference is set. More than 10 are in groups
 * by class or by property.
 */
class SPjcInspectorList final : public SCompoundWidget
{
  public:

	using FItemPtr = TSharedPtr<FPjcInspectorItem>;

	SLATE_BEGIN_ARGS(SPjcInspectorList) : _Needs(false) {}
	SLATE_ARGUMENT(TSharedPtr<FPjcInspectorContext>, Context)
	// what the asset uses, not what uses it
	SLATE_ARGUMENT(bool, Needs)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	// Reading found places
	void Refresh();

	void SetSearch(const FString& InSearch);

	void SetByProperty(const bool bByProperty);

	void Toggle(const FItemPtr& Item);

	// The rows as shown, groups that are closed without their assets
	const TArray<FItemPtr>& GetRows() const {
		return Rows;
	}

	TSharedRef<SWidget> MakeRowMenu(const FItemPtr& Item);

	// The assets that hold the references and were not read
	TArray<FName> GetUnread(const TArray<int32>& Indices) const;

	TArray<FName> GetUnread() const;

  private:

	int32 HolderOf(const int32 Index) const {
		return bNeeds ? Context->Node : Links[Index].Other;
	}

	int32 TargetOf(const int32 Index) const {
		return bNeeds ? Links[Index].Other : Context->Node;
	}

	// Cached until something is read
	const PjcInspectorUi::FWhere& GetWhere(const int32 Index) const;

	bool CanExpand(const int32 Index) const;

	bool IsMatch(const int32 Index) const;

	bool IsPlaceMatch(const FPjcPlace& Place) const;

	FString GetOpenKey(const int32 Index) const;

	void Rebuild();

	void AddAsset(const int32 Index, const FString& Property, const bool bInGroup);

	void AddGroups(const TArray<int32>& Shown);

	void RebuildHeader();

	TSharedRef<SWidget> MakeToolbar();

	void SetAllOpen(const bool bOpen);

	void ShowPlaces(const FItemPtr& Item);

	// Which assets keep the assets of a group used, in a window
	void ShowKeepers(const FItemPtr& Group) const;

	TArray<float> GetColumns() const;

	TSharedRef<ITableRow> OnGenerateRow(FItemPtr Item, const TSharedRef<STableViewBase>& Table);

	TSharedRef<SWidget> MakeGroupRow(const FItemPtr& Item);

	TSharedRef<SWidget> MakeAssetRow(const FItemPtr& Item);

	TSharedRef<SWidget> MakePlaceRow(const FItemPtr& Item);

	TSharedRef<SWidget> MakeArrow(const FItemPtr& Item);

	void AddWhereMenu(FMenuBuilder& Menu, const FItemPtr& Item);

	TSharedPtr<SWidget> OnContextMenu();

	FReply OnListKeyDown(const FGeometry& Geometry, const FKeyEvent& KeyEvent);

	FItemPtr GetSelected() const;

	TSharedPtr<FPjcInspectorContext> Context;
	bool bNeeds = false;

	// By class, then by name
	TArray<FPjcModelLink> Links;
	int32 NumClasses = 0;

	// How many references of each kind
	int32 NumKinds[3] = {0, 0, 0};

	// The kind that is listed, INDEX_NONE for all
	int32 Kind = INDEX_NONE;
	FString Search;
	mutable TMap<int32, PjcInspectorUi::FWhere> Places;

	bool bGrouped = false;
	bool bPropertyGroups = false;

	// Some places are known
	bool bAnyRead = false;
	int32 NumListed = 0;
	TArray<FItemPtr> Rows;
	TArray<FItemPtr> Groups;
	TSharedPtr<SListView<FItemPtr>> List;
	TSharedPtr<SSearchBox> SearchBox;
	TSharedPtr<SBox> ToolsBox;
	TSharedPtr<SBox> HeaderBox;
};
