// Copyright Ashot Barkhudaryan. All Rights Reserved.

#include "Slate/SPjcClassBar.h"
#include "Slate/PjcWidgets.h"
#include "PjcFormat.h"
#include "PjcShim.h"
#include "PjcStyles.h"
// Engine Headers
#include "Runtime/Launch/Resources/Version.h"
#include "Styling/CoreStyle.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SSearchBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

namespace
{
	// unity builds join files: names unique to this file
	const FLinearColor PjcClassBarOff {0.05f, 0.05f, 0.05f, 1.0f};
	const FLinearColor PjcClassBarOffText {0.13f, 0.13f, 0.13f, 1.0f};
}	// namespace

void SPjcClassBar::Construct(const FArguments& InArgs) {
	OnChanged = InArgs._OnChanged;

	// clang-format off
	ChildSlot
	[
		SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight().Padding(FMargin {10.0f, 2.0f, 10.0f, 5.0f})
		[
			PjcWidgets::MakeFilterHeading(FText::FromString(TEXT("ASSET FILTERS")), FText::FromString(TEXT("Filters by asset class. Classes in color are listed")))
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(FMargin {6.0f, 0.0f, 6.0f, 2.0f})
		[
			SNew(SSearchBox)
			.Style(&PjcShim::GetSearchBoxStyle())
			.HintText(FText::FromString(TEXT("Search classes")))
			.OnTextChanged_Lambda([this](const FText& Text) { SetSearch(Text.ToString()); })
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(FMargin {6.0f, 4.0f, 6.0f, 2.0f})
		[
			SNew(SCheckBox)
			.Style(&PjcShim::GetCheckBoxStyle())
			.Cursor(EMouseCursor::Hand)
			.ToolTip(PjcWidgets::MakeToolTip(FText::FromString(TEXT("Click to turn on all classes. Click again to turn them off"))))
			.IsChecked_Lambda([this]() {
				if (bNone) return ECheckBoxState::Unchecked;

				return Picked.Num() == 0 ? ECheckBoxState::Checked : ECheckBoxState::Undetermined;
			})
			.OnCheckStateChanged_Lambda([this](ECheckBoxState) { Toggle(FString {}); })
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center).Padding(FMargin {4.0f, 0.0f, 0.0f, 0.0f})
				[
					SNew(STextBlock).Text(FText::FromString(TEXT("All classes")))
				]
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(FMargin {8.0f, 0.0f, 0.0f, 0.0f})
				[
					SNew(STextBlock)
					.Text_Lambda([this]() { return FText::FromString(PjcFormat::Count(NumAssets)); })
					.Font(PjcWidgets::GetFontMono(8))
					.ColorAndOpacity(FSlateColor::UseSubduedForeground())
				]
			]
		]
		+ SVerticalBox::Slot().FillHeight(1.0f)
		[
			SNew(SScrollBox)
			+ SScrollBox::Slot()
			[
				SAssignNew(RowsBox, SVerticalBox)
			]
		]
	];
	// clang-format on
}

void SPjcClassBar::SetItems(const TArray<FPjcClassBarItem>& Items) {
	Rows.Reset();
	Labels.Reset();
	NumAssets = 0;
	TSet<FString> Names;
	TMap<FString, int32> RowOfLabel;
	for (const auto& Item : Items) {
		const int32* Known = RowOfLabel.Find(Item.Label);
		const int32 Index = Known ? *Known : RowOfLabel.Add(Item.Label, Rows.AddDefaulted());
		FRow& Row = Rows[Index];
		if (!Known) {
			Row.Label = Item.Label;
			Row.Color = Item.Color;
		}
		Row.Num += Item.Num;
		Row.ClassNames.Add(Item.ClassName);
		Labels.Add(Item.ClassName, Item.Label);
		Names.Add(Item.Label);
		NumAssets += Item.Num;
	}
	Rows.Sort([](const FRow& A, const FRow& B) {
		return A.Label.Compare(B.Label, ESearchCase::IgnoreCase) < 0;
	});
	Picked = Picked.Intersect(Names);
	RebuildRows();
}

bool SPjcClassBar::IsShown(const FName ClassName) const {
	const FString* Label = Labels.Find(ClassName);
	return IsRowOn(Label ? *Label : FString {});
}

void SPjcClassBar::Reset() {
	Picked.Reset();
	bNone = false;
}

void SPjcClassBar::Toggle(const FString& Label) {
	if (Label.IsEmpty()) {
		// every class on; when they all are already: every class off
		const bool bAllOn = !bNone && Picked.Num() == 0;
		Picked.Reset();
		bNone = bAllOn;
	}
	else {
		bNone = false;
		if (Picked.Remove(Label) == 0) {
			Picked.Add(Label);
		}
	}
	OnChanged.ExecuteIfBound();
}

void SPjcClassBar::SetSearch(const FString& InSearch) {
	Search = InSearch.TrimStartAndEnd();
	RebuildRows();
}

TArray<SPjcClassBar::FRow> SPjcClassBar::GetRows() const {
	return Rows.FilterByPredicate([this](const FRow& Row) {
		return Search.IsEmpty() || Row.Label.Contains(Search);
	});
}

void SPjcClassBar::RebuildRows() {
	RowsBox->ClearChildren();
	const TArray<FRow> Shown = GetRows();
	for (const FRow& Row : Shown) {
		// clang-format off
		RowsBox->AddSlot().AutoHeight()
		[
			MakeRow(Row)
		];
		// clang-format on
	}
	if (Shown.Num() == 0 && Rows.Num() > 0) {
		// clang-format off
		RowsBox->AddSlot().AutoHeight().Padding(FMargin {10.0f, 8.0f})
		[
			SNew(STextBlock).Text(FText::FromString(TEXT("No class found"))).ColorAndOpacity(FSlateColor::UseSubduedForeground())
		];
		// clang-format on
	}
}

TSharedRef<SWidget> SPjcClassBar::MakeRow(const FRow& Row) {
	const FString Label = Row.Label;
	const FLinearColor Color = Row.Color;
	// with every class on they all show their color: a color means "listed"
	const auto IsOn = [this, Label]() {
		return IsRowOn(Label);
	};
	// one name for more than one class: the classes too
	const FString ClassNames = Row.ClassNames.Num() < 2 ? FString {}
														: FString::JoinBy(
															  Row.ClassNames,
															  TEXT("\n"),
															  [](const FName ClassName) {
																  return ClassName.ToString();
															  }
														  );

	// clang-format off
	return SNew(SButton)
#if ENGINE_MAJOR_VERSION < 5
		.ForegroundColor(FSlateColor::UseForeground())
#endif
		.ButtonStyle(&PjcShim::GetStyle().GetWidgetStyle<FButtonStyle>(TEXT("NoBorder")))
		.ContentPadding(FMargin {8.0f, 2.0f})
		.Cursor(EMouseCursor::Hand)
		.ToolTip(PjcWidgets::MakeToolTip(Label, PjcFormat::Plural(Row.Num, TEXT("asset")), ClassNames))
		.OnClicked_Lambda([this, Label]() {
			Toggle(Label);
			return FReply::Handled();
		})
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
			[
				SNew(SBox).WidthOverride(10.0f).HeightOverride(10.0f)
				[
					SNew(SImage)
					.Image(FCoreStyle::Get().GetBrush("WhiteBrush"))
					.ColorAndOpacity_Lambda([IsOn, Color]() { return FSlateColor {IsOn() ? Color : PjcClassBarOff}; })
				]
			]
			+ SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center).Padding(FMargin {7.0f, 0.0f, 0.0f, 0.0f})
			[
				SNew(STextBlock)
				.Text(FText::FromString(Label))
				.Clipping(EWidgetClipping::ClipToBounds)
				.ColorAndOpacity_Lambda([IsOn]() { return IsOn() ? FSlateColor::UseForeground() : FSlateColor {PjcClassBarOffText}; })
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(FMargin {8.0f, 0.0f, 0.0f, 0.0f})
			[
				SNew(STextBlock)
				.Text(FText::FromString(PjcFormat::Count(Row.Num)))
				.Font(PjcWidgets::GetFontMono(8))
				.ColorAndOpacity(FSlateColor::UseSubduedForeground())
			]
		];
	// clang-format on
}
