// Copyright Ashot Barkhudaryan. All Rights Reserved.

#include "Slate/SPjcInspectorWhy.h"
#include "Slate/PjcInspectorWidgets.h"
#include "Slate/PjcWidgets.h"
#include "PjcShim.h"
#include "PjcStyles.h"
// Engine Headers
#include "Styling/CoreStyle.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SSearchBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBar.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Views/STableRow.h"

namespace
{
	// a shorter list needs no search
	constexpr int32 PjcWhySearchAbove = 10;
	constexpr float PjcWhyIndent = 18.0f;

	const TArray<float>& PjcWhyColumns() {
		static const TArray<float> Columns {1.2f, 1.3f, -88.0f, -140.0f};
		return Columns;
	}

	// Corner of a line from the asset above
	TSharedRef<SWidget> PjcWhyElbow() {
		const FSlateBrush* White = FCoreStyle::Get().GetBrush("WhiteBrush");
		const FLinearColor Color = PjcWidgets::GetColor("ProjectCleaner.Color.Muted").CopyWithNewOpacity(0.6f);
		// clang-format off
		return SNew(SBox).WidthOverride(12.0f).HeightOverride(PjcInspectorUi::RowHeight)
			[
				SNew(SOverlay)
				+ SOverlay::Slot().HAlign(HAlign_Left).VAlign(VAlign_Top)
				[
					SNew(SBox).WidthOverride(1.0f).HeightOverride(PjcInspectorUi::RowHeight * 0.5f)
					[
						SNew(SImage).Image(White).ColorAndOpacity(Color)
					]
				]
				+ SOverlay::Slot().HAlign(HAlign_Left).VAlign(VAlign_Center)
				[
					SNew(SBox).WidthOverride(9.0f).HeightOverride(1.0f)
					[
						SNew(SImage).Image(White).ColorAndOpacity(Color)
					]
				]
			];
		// clang-format on
	}
}	// namespace

void SPjcInspectorWhy::Construct(const FArguments& InArgs) {
	Context = InArgs._Context;
	Sources = InArgs._Sources;

	const TSharedRef<SHorizontalBox> Content = SNew(SHorizontalBox);
	if (Sources.Num() > 1) {
		const TSharedRef<SVerticalBox> Left = SNew(SVerticalBox);
		// clang-format off
		if (Count(Sources) > PjcWhySearchAbove) {
			Left->AddSlot().AutoHeight().Padding(FMargin {8.0f, 8.0f, 8.0f, 4.0f})
			[
				SNew(SSearchBox)
				.Style(&PjcShim::GetSearchBoxStyle())
				.HintText(FText::FromString(TEXT("Search")))
				.OnTextChanged_Lambda([this](const FText& Text) {
					Search = Text.ToString().TrimStartAndEnd();
					RebuildRows();
				})
			];
		}
		Left->AddSlot().FillHeight(1.0f)
		[
			SAssignNew(List, SListView<FRowPtr>)
			.ListItemsSource(&Rows)
			.SelectionMode(ESelectionMode::Single)
			.OnGenerateRow(this, &SPjcInspectorWhy::OnGenerateRow)
			.OnContextMenuOpening(this, &SPjcInspectorWhy::OnRowMenu)
			.OnSelectionChanged_Lambda([this](FRowPtr Row, ESelectInfo::Type Info) {
				if (Row.IsValid() && Row->Source != INDEX_NONE && Info != ESelectInfo::Direct) ShowSource(Row->Source);
			})
			.OnMouseButtonDoubleClick_Lambda([this](FRowPtr Row) {
				if (Row->Source != INDEX_NONE) Context->Inspect(Context->Model.Packages[Sources[Row->Source].Node]);
			})
		];
		Content->AddSlot().AutoWidth()
		[
			SNew(SBox).WidthOverride(250.0f)
			[
				SNew(SBorder).BorderImage(PjcShim::GetBrush(TEXT("ToolPanel.DarkGroupBorder"))).Padding(0.0f)
				[
					Left
				]
			]
		];
		// clang-format on
	}
	// clang-format off
	Content->AddSlot().FillWidth(1.0f)
	[
		SAssignNew(PathBox, SBox).Padding(FMargin {14.0f, 10.0f, 10.0f, 10.0f})
	];
	ChildSlot
	[
		Content
	];
	// clang-format on
	RebuildRows();
	RebuildPath();
}

int32 SPjcInspectorWhy::Count(const TArray<FPjcSource>& Sources) {
	int32 Primary = 0;
	for (const FPjcSource& Source : Sources) {
		if (!Source.Type.IsNone()) ++Primary;
	}
	return Primary > 0 ? Primary : Sources.Num();
}

FString SPjcInspectorWhy::GetLabel(const FPjcSource& Source) const {
	const FString Package = Context->Model.Packages[Source.Node].ToString();
	if (!Source.Type.IsNone() || Context->Model.bScanned[Source.Node]) {
		return Source.Node == Context->Node ? FString {TEXT("Loaded by the game")} : FPackageName::GetShortName(Package);
	}
	FString Root;
	Package.Mid(1).Split(TEXT("/"), &Root, nullptr);
	return Root == TEXT("Engine") ? FString {TEXT("Engine")} : TEXT("Plugin ") + Root;
}

void SPjcInspectorWhy::RebuildRows() {
	if (!List.IsValid()) return;

	Rows.Reset();
	FRowPtr Selected;
	FString Last;
	bool bFirst = true;
	for (int32 Index = 0; Index < Sources.Num(); ++Index) {
		const FPjcSource& Source = Sources[Index];
		if (!Search.IsEmpty() && !GetLabel(Source).Contains(Search)) continue;

		const FString Heading = Source.Type.IsNone() ? FString {TEXT("Other sources")} : FName::NameToDisplayString(Source.Type.ToString(), false);
		if (bFirst || Heading != Last) {
			const FRowPtr Title = MakeShared<FRow>();
			Title->Heading = Heading;
			Rows.Add(Title);
		}
		bFirst = false;
		Last = Heading;
		const FRowPtr Row = MakeShared<FRow>();
		Row->Source = Index;
		Rows.Add(Row);
		if (Index == Picked) Selected = Row;
	}
	List->RequestListRefresh();
	if (Selected.IsValid()) List->SetSelection(Selected, ESelectInfo::Direct);
}

void SPjcInspectorWhy::ShowSource(const int32 Index) {
	if (!Sources.IsValidIndex(Index) || Index == Picked) return;

	Picked = Index;
	Context->Picked = INDEX_NONE;
	RebuildPath();
}

TArray<FName> SPjcInspectorWhy::GetUnread() const {
	TArray<FName> Holders;
	if (Sources.IsValidIndex(Picked)) {
		const TArray<int32>& Path = Sources[Picked].Path;
		for (int32 Index = 0; Index < Path.Num() - 1; ++Index) {
			Holders.Add(Context->Model.Packages[Path[Index]]);
		}
	}
	return Context->GetUnread(Holders);
}

void SPjcInspectorWhy::RebuildPath() {
	if (!Sources.IsValidIndex(Picked)) return;

	const FPjcSource& Source = Sources[Picked];
	Steps.Reset();
	for (int32 Index = 0; Index < Source.Path.Num(); ++Index) {
		Steps.Add(MakeShared<int32>(Index));
	}
	const FString Heading = Source.Path.Num() == 1 ? FString {TEXT("The game loads it by itself")} : TEXT("Path from ") + GetLabel(Source);
	const TSharedRef<SScrollBar> Bar = SNew(SScrollBar);
	TSharedRef<SWidget> Button = SNullWidget::NullWidget;
	if (GetUnread().Num() > 0) {
		Button = PjcInspectorUi::MakeButton(
			TEXT("Show where"),
			TEXT("Loads the assets of this path and reads the properties. Levels are never loaded"),
			PjcInspectorUi::EButton::Main,
			[this]() {
				Context->Read(GetUnread());
			}
		);
	}
	// clang-format off
	PathBox->SetContent(
		SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight().Padding(FMargin {0.0f, 0.0f, 0.0f, 6.0f})
		[
			SNew(SBox).HeightOverride(26.0f)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(FMargin {0.0f, 0.0f, 14.0f, 0.0f})
				[
					SNew(STextBlock)
					.Text(FText::FromString(Heading))
					.Font(FPjcStyles::GetFont("Bold", 10))
					.ColorAndOpacity(PjcWidgets::GetColor("ProjectCleaner.Color.Strong"))
				]
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
				[
					Button
				]
			]
		]
		+ SVerticalBox::Slot().FillHeight(1.0f)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(1.0f)
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight()
				[
					PjcInspectorUi::MakeHeader(PjcWhyColumns(), {TEXT("Name"), TEXT("Where"), TEXT("Reference"), TEXT("Class")},
						{FString {}, TEXT("The property that holds the next asset"), TEXT("How this asset holds the next one"), FString {}}, 9.0f)
				]
				+ SVerticalBox::Slot().FillHeight(1.0f)
				[
					SAssignNew(StepList, SListView<FStepPtr>)
					.ListItemsSource(&Steps)
					.SelectionMode(ESelectionMode::Single)
					.ExternalScrollbar(Bar)
					.OnGenerateRow(this, &SPjcInspectorWhy::OnGenerateStep)
					.OnContextMenuOpening(this, &SPjcInspectorWhy::OnStepMenu)
					.OnSelectionChanged_Lambda([this](FStepPtr Step, ESelectInfo::Type) {
						Context->Picked = Step.IsValid() ? Sources[Picked].Path[*Step] : INDEX_NONE;
					})
					.OnMouseButtonDoubleClick_Lambda([this](FStepPtr Step) {
						Context->Inspect(Context->Model.Packages[Sources[Picked].Path[*Step]]);
					})
				]
			]
			+ SHorizontalBox::Slot().AutoWidth()
			[
				Bar
			]
		]
	);
	// clang-format on
}

TSharedPtr<SWidget> SPjcInspectorWhy::OnRowMenu() {
	const TArray<FRowPtr> Selected = List->GetSelectedItems();
	if (Selected.Num() == 0 || Selected[0]->Source == INDEX_NONE) return nullptr;

	return Context->MakeMenu(Sources[Selected[0]->Source].Node, nullptr);
}

TSharedPtr<SWidget> SPjcInspectorWhy::OnStepMenu() {
	const TArray<FStepPtr> Selected = StepList->GetSelectedItems();
	if (Selected.Num() == 0) return nullptr;

	return Context->MakeMenu(Sources[Picked].Path[*Selected[0]], nullptr);
}

TSharedRef<ITableRow> SPjcInspectorWhy::OnGenerateRow(FRowPtr Row, const TSharedRef<STableViewBase>& Table) {
	if (Row->Source == INDEX_NONE) {
		// clang-format off
		return SNew(STableRow<FRowPtr>, Table).ShowSelection(false).Padding(FMargin {10.0f, 8.0f, 10.0f, 4.0f})
			[
				PjcInspectorUi::MakeText(Row->Heading, "Muted")
			];
		// clang-format on
	}
	const FPjcSource& Source = Sources[Row->Source];
	const FName Package = Context->Model.Packages[Source.Node];
	const FAssetData& Asset = Context->Model.Assets[Source.Node];
	const FString Label = GetLabel(Source);
	TSharedRef<SWidget> Kind = SNullWidget::NullWidget;
	if (Source.Kind == EPjcLinkKind::Soft) {
		Kind = PjcInspectorUi::MakeText(TEXT("Soft"), "SoftLink", TEXT("The path to it has a soft reference: it loads on demand"));
	}
	else if (Source.Kind == EPjcLinkKind::EditorOnly) {
		Kind = PjcInspectorUi::MakeText(TEXT("Editor only"), "EditorLink", TEXT("Only through a reference that the editor needs"));
	}
	// clang-format off
	return SNew(STableRow<FRowPtr>, Table)
		.Style(&PjcInspectorUi::GetRowStyle())
		.Padding(FMargin {5.0f, 0.0f, 8.0f, 0.0f})
		.Cursor(EMouseCursor::Hand)
		.ToolTip(PjcWidgets::MakeToolTip(Label, Package.ToString(), TEXT("Click: show the path. Double-click: inspect")))
		[
			SNew(SBox).HeightOverride(PjcInspectorUi::RowHeight)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center)
				[
					PjcInspectorUi::MakeAsset(Asset, FName {*Label}, Context->Pool)
				]
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(FMargin {6.0f, 0.0f, 0.0f, 0.0f})
				[
					Kind
				]
			]
		];
	// clang-format on
}

TSharedRef<ITableRow> SPjcInspectorWhy::OnGenerateStep(FStepPtr Step, const TSharedRef<STableViewBase>& Table) {
	const FPjcInspectorModel& Model = Context->Model;
	const TArray<int32>& Path = Sources[Picked].Path;
	const int32 Index = *Step;
	const int32 Node = Path[Index];
	const bool bLast = Index == Path.Num() - 1;
	const FName Package = Model.Packages[Node];

	TSharedRef<SWidget> Where = PjcInspectorUi::MakeText(TEXT("Selected asset"), "Muted");
	TSharedRef<SWidget> Kind = SNullWidget::NullWidget;
	const FPjcModelLink* Link = bLast ? nullptr : Model.Uses[Node].FindByPredicate([&Path, Index](const FPjcModelLink& Each) {
		return Each.Other == Path[Index + 1];
	});
	if (Link) {
		const PjcInspectorUi::FWhere Found = PjcInspectorUi::FindWhere(*Context, Node, Path[Index + 1], *Link);
		Where = PjcInspectorUi::MakeWhere(Found, PjcInspectorUi::GetName(Package), [this, Package]() {
			Context->Read({Package});
		});
		Kind = PjcInspectorUi::MakeKind(Link->Kind);
	}
	else if (!bLast) {
		Where = SNullWidget::NullWidget;
	}

	const TSharedRef<SHorizontalBox> Name = SNew(SHorizontalBox);
	// clang-format off
	if (Index > 0) {
		Name->AddSlot().AutoWidth().Padding(FMargin {Index * PjcWhyIndent - 8.0f, 0.0f, 0.0f, 0.0f})
		[
			PjcWhyElbow()
		];
	}
	Name->AddSlot().FillWidth(1.0f).VAlign(VAlign_Center)
	[
		PjcInspectorUi::MakeAsset(Model.Assets[Node], Package, Context->Pool)
	];
	const TArray<TSharedRef<SWidget>> Cells {Name, Where, Kind, PjcInspectorUi::MakeText(PjcWidgets::GetAssetType(Model.Assets[Node]).Label, "Muted")};
	const FLinearColor Edge = bLast ? PjcWidgets::GetColor("ProjectCleaner.Color.Accent") : FLinearColor::Transparent;
	const FLinearColor Back = bLast ? PjcWidgets::GetColor("ProjectCleaner.Color.Marked") : FLinearColor::Transparent;
	const FSlateBrush* White = FCoreStyle::Get().GetBrush("WhiteBrush");
	return SNew(STableRow<FStepPtr>, Table)
		.Style(&PjcInspectorUi::GetRowStyle())
		.Cursor(EMouseCursor::Hand)
		.ToolTip(PjcWidgets::MakeToolTip(PjcInspectorUi::GetName(Package), Package.ToString(), TEXT("Double-click: inspect. Right-click: menu")))
		[
			SNew(SBox).HeightOverride(PjcInspectorUi::RowHeight + 4.0f)
			[
				SNew(SBorder).BorderImage(White).BorderBackgroundColor(Edge).Padding(FMargin {3.0f, 0.0f, 0.0f, 0.0f})
				[
					SNew(SBorder).BorderImage(White).BorderBackgroundColor(Back).Padding(FMargin {6.0f, 0.0f, 0.0f, 0.0f})
					[
						PjcInspectorUi::MakeCells(PjcWhyColumns(), Cells)
					]
				]
			]
		];
	// clang-format on
}
