// Copyright Ashot Barkhudaryan. All Rights Reserved.

#include "Slate/SPjcFilterPills.h"
#include "Slate/PjcWidgets.h"
// Engine Headers
#include "Styling/CoreStyle.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"

void SPjcFilterPills::Construct(const FArguments& InArgs) {
	// clang-format off
	ChildSlot
	[
		SAssignNew(Box, SVerticalBox)
	];
	// clang-format on
}

void SPjcFilterPills::Clear() {
	Box->ClearChildren();
	IsAllOn = nullptr;
	NumPills = 0;
}

void SPjcFilterPills::AddHeading(const FString& Text, const FString& ToolTip) {
	IsAllOn = nullptr;
	// clang-format off
	Box->AddSlot().AutoHeight().Padding(FMargin {10.0f, NumPills == 0 ? 2.0f : 6.0f, 10.0f, 5.0f})
	[
		PjcWidgets::MakeFilterHeading(FText::FromString(Text), FText::FromString(ToolTip))
	];
	// clang-format on
}

void SPjcFilterPills::AddPill(const FPjcFilterPill& Pill) {
	if (Pill.bAll) {
		IsAllOn = Pill.IsOn;
	}
	const auto IsGrey = [bAll = Pill.bAll, IsOn = Pill.IsOn, IsAll = IsAllOn]() {
		return !bAll && IsAll && !IsAll() && !IsOn();
	};
	++NumPills;
	// clang-format off
	Box->AddSlot().AutoHeight().Padding(FMargin {6.0f, 0.0f, 6.0f, 4.0f})
	[
		SNew(SBox).IsEnabled(Pill.bEnabled)
		[
			PjcWidgets::MakeFilterPill(Pill.Label, Pill.ToolTip, Pill.More, Pill.Color, Pill.Num, !Pill.bAll, Pill.IsOn, IsGrey, Pill.OnClick)
		]
	];
	// clang-format on
}

void SPjcFilterPills::AddLine() {
	// clang-format off
	Box->AddSlot().AutoHeight().Padding(FMargin {8.0f, 2.0f, 8.0f, 6.0f})
	[
		SNew(SBox).HeightOverride(1.0f)
		[
			SNew(SImage).Image(FCoreStyle::Get().GetBrush("WhiteBrush")).ColorAndOpacity(PjcWidgets::GetColor("ProjectCleaner.Color.Line"))
		]
	];
	// clang-format on
}
