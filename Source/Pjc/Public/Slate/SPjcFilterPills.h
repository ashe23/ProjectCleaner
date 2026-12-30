// Copyright Ashot Barkhudaryan. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"

class SVerticalBox;

// One filter of a list
struct FPjcFilterPill
{
	FString Label;
	FString ToolTip;

	// What a click does, the last line of the tooltip
	FString More;
	FLinearColor Color = FLinearColor::Gray;
	int32 Num = 0;

	// The filter that lists everything: no dot, and the others are grey while it is off
	bool bAll = false;
	bool bEnabled = true;
	TFunction<bool()> IsOn;
	TFunction<void()> OnClick;
};

/**
 * Filters of a list as pills, one above the other, in groups with a heading: usage in Assets, status in the Inspector,
 * reason, cause, status and kept by in Issues. The tab counts and keeps what is picked, the widget shows it.
 */
class SPjcFilterPills final : public SCompoundWidget
{
  public:

	SLATE_BEGIN_ARGS(SPjcFilterPills) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	void Clear();

	// Starts a group: the pills after it belong together
	void AddHeading(const FString& Text, const FString& ToolTip);

	void AddPill(const FPjcFilterPill& Pill);

	// A thin line inside a group
	void AddLine();

	bool IsEmpty() const {
		return NumPills == 0;
	}

	// A click on a value: added to the picked ones or taken off. Every value picked is the same as none: all are listed
	template<typename T>
	static void Toggle(TSet<T>& Picked, const T& Key, const TSet<T>& Keys) {
		if (Picked.Remove(Key) == 0) {
			Picked.Add(Key);
		}
		if (Keys.Num() > 0 && Keys.Difference(Picked).Num() == 0) {
			Picked.Reset();
		}
	}

  private:

	TSharedPtr<SVerticalBox> Box;

	// Whether everything is listed, of the group that is being added
	TFunction<bool()> IsAllOn;
	int32 NumPills = 0;
};
