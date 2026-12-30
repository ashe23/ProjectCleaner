// Copyright Ashot Barkhudaryan. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"

class SVerticalBox;

// Assets of one class in the list
struct FPjcClassBarItem
{
	FName ClassName;
	FString Label;
	FLinearColor Color = FLinearColor::Gray;
	int32 Num = 0;
};

/**
 * Asset filters of a list, next to it (Assets, Inspector): every class with its color and count, by name. Classes with
 * the same name are one row. A click turns one row on or off, no modifier key. A class in its color is listed, a grey
 * one is not; with nothing picked every class is listed. "All classes" on top: a click turns every class on, the next
 * one turns every class off. The search only makes the rows fewer, it does not filter the assets.
 */
class SPjcClassBar final : public SCompoundWidget
{
  public:

	// Classes with one name
	struct FRow
	{
		FString Label;
		FLinearColor Color = FLinearColor::Gray;
		int32 Num = 0;
		TArray<FName> ClassNames;
	};

	SLATE_BEGIN_ARGS(SPjcClassBar) {}
	SLATE_EVENT(FSimpleDelegate, OnChanged)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	// Classes of the list. Picks of classes that are gone are dropped
	void SetItems(const TArray<FPjcClassBarItem>& Items);

	// Whether assets of the class are listed
	bool IsShown(const FName ClassName) const;

	// Every class on again, without telling the owner
	void Reset();

	// A click on a row, or on "All classes" for an empty label
	void Toggle(const FString& Label);

	void SetSearch(const FString& InSearch);

	// Rows that match the search
	TArray<FRow> GetRows() const;

  private:

	bool IsRowOn(const FString& Label) const {
		return !bNone && (Picked.Num() == 0 || Picked.Contains(Label));
	}

	void RebuildRows();

	TSharedRef<SWidget> MakeRow(const FRow& Row);

	FSimpleDelegate OnChanged;

	// By name
	TArray<FRow> Rows;
	TMap<FName, FString> Labels;
	int32 NumAssets = 0;
	FString Search;
	TSharedPtr<SVerticalBox> RowsBox;

	// Rows turned on; empty with bNone false: every class is on
	TSet<FString> Picked;

	// Every class turned off
	bool bNone = false;
};
