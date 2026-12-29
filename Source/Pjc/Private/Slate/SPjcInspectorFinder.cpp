// Copyright Ashot Barkhudaryan. All Rights Reserved.

#include "Slate/SPjcInspectorFinder.h"
#include "Slate/PjcInspectorWidgets.h"
#include "Slate/PjcWidgets.h"
#include "Slate/SPjcClassBar.h"
#include "Slate/SPjcFilterPills.h"
#include "PjcFormat.h"
#include "PjcShim.h"
#include "PjcStyles.h"
#include "PjcSubsystem.h"
// Engine Headers
#include "Styling/CoreStyle.h"
#include "Widgets/Input/SSearchBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Views/STableRow.h"

void SPjcInspectorFinder::Construct(const FArguments& InArgs) {
	Context = InArgs._Context;
	OnUnloadAll = InArgs._OnUnloadAll;
	// clang-format off
	ChildSlot
	[
		SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().AutoWidth()
		[
			SNew(SBox).WidthOverride(196.0f)
			[
				MakeFilters()
			]
		]
		+ SHorizontalBox::Slot().FillWidth(1.0f)
		[
			MakeList()
		]
	];
	// clang-format on
}

TSharedRef<SWidget> SPjcInspectorFinder::MakeFilters() {
	// clang-format off
	return SNew(SBorder).BorderImage(PjcShim::GetBrush(TEXT("ToolPanel.DarkGroupBorder"))).Padding(FMargin {0.0f, 4.0f})
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight()
			[
				SAssignNew(Pills, SPjcFilterPills)
			]
			+ SVerticalBox::Slot().FillHeight(1.0f)
			[
				SAssignNew(Classes, SPjcClassBar).OnChanged(FSimpleDelegate::CreateSP(this, &SPjcInspectorFinder::FilterClasses))
			]
		];
	// clang-format on
}

TSharedRef<SWidget> SPjcInspectorFinder::MakeList() {
	const auto ShowUnload = [this]() {
		return Status == EStatusFilter::Loaded ? EVisibility::Visible : EVisibility::Collapsed;
	};
	// clang-format off
	return SNew(SBorder).BorderImage(PjcShim::GetBrush(TEXT("ToolPanel.GroupBorder"))).Padding(0.0f)
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight().Padding(FMargin {8.0f, 8.0f, 8.0f, 6.0f})
			[
				SAssignNew(SearchBox, SSearchBox)
				.Style(&PjcShim::GetSearchBoxStyle())
				.HintText(FText::FromString(TEXT("Search assets")))
				.OnTextChanged_Lambda([this](const FText& Text) {
					// a name is drawn in another way while a search marks a part of it
					const bool bRedraw = Search.IsEmpty() != Text.IsEmpty();
					Search = Text.ToString();
					ApplyFilter();
					if (bRedraw) List->RebuildList();
				})
			]
			+ SVerticalBox::Slot().AutoHeight()
			[
				SNew(SBorder)
				.BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush"))
				.BorderBackgroundColor(PjcWidgets::GetColor("ProjectCleaner.Color.Header"))
				.Padding(FMargin {10.0f, 0.0f})
				[
					SNew(SBox).HeightOverride(PjcInspectorUi::RowHeight)
					[
						SNew(SHorizontalBox)
						+ SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center)
						[
							PjcInspectorUi::MakeText(TEXT("Name"), "Muted")
						]
						+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(FMargin {0.0f, 0.0f, 8.0f, 0.0f})
						[
							SNew(SBox).Visibility_Lambda(ShowUnload)
							[
								PjcInspectorUi::MakeLink(TEXT("Unload all"), TEXT("Frees the memory. The places that were found stay"), "Text", [this]() {
									OnUnloadAll.ExecuteIfBound();
								})
							]
						]
						+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
						[
							SNew(STextBlock)
							.Text_Lambda([this]() { return FText::FromString(PjcFormat::Count(Rows.Num())); })
							.ToolTip(PjcWidgets::MakeToolTip(FText::FromString(TEXT("Assets listed"))))
							.Font(PjcWidgets::GetFontMono(8))
							.ColorAndOpacity(FSlateColor::UseSubduedForeground())
						]
					]
				]
			]
			+ SVerticalBox::Slot().FillHeight(1.0f)
			[
				SNew(SOverlay)
				+ SOverlay::Slot()
				[
					SAssignNew(List, SListView<FRowPtr>)
					.ListItemsSource(&Rows)
					.SelectionMode(ESelectionMode::Single)
					.OnGenerateRow(this, &SPjcInspectorFinder::OnGenerateRow)
					.OnContextMenuOpening(this, &SPjcInspectorFinder::OnContextMenu)
					.OnSelectionChanged_Lambda([this](FRowPtr Row, ESelectInfo::Type Info) {
						if (Row.IsValid() && Info != ESelectInfo::Direct && Row->Asset.PackageName != Context->Focus) {
							Context->Inspect(Row->Asset.PackageName);
						}
					})
				]
				+ SOverlay::Slot().HAlign(HAlign_Center).VAlign(VAlign_Center)
				[
					SNew(SBox)
					.Visibility_Lambda([this]() { return All.Num() > 0 && Rows.Num() == 0 ? EVisibility::Visible : EVisibility::Collapsed; })
					[
						PjcWidgets::MakeFilteredOut(TAttribute<FText>::Create(TAttribute<FText>::FGetter::CreateLambda([this]() {
							return FText::FromString(FString::Printf(TEXT("0 of %s shown"), *PjcFormat::Count(All.Num())));
						})), [this]() { ClearFilters(); })
					]
				]
			]
		];
	// clang-format on
}

void SPjcInspectorFinder::RebuildPills(const TMap<EStatusFilter, int32>& Counts) {
	struct FPill
	{
		EStatusFilter Filter;
		const TCHAR* Label;
		const TCHAR* ToolTip;
		const TCHAR* Color;
	};
	// clang-format off
	const FPill Each[] = {
		{EStatusFilter::All, TEXT("All"), TEXT("Every scanned asset"), TEXT("ProjectCleaner.Color.Accent")},
		{EStatusFilter::Used, TEXT("Used"), TEXT("Used by the game or the editor"), TEXT("ProjectCleaner.Color.UsedFill")},
		{EStatusFilter::EditorOnly, TEXT("Editor only"), TEXT("Part of Used: only the editor needs it. Clean project keeps it."), TEXT("ProjectCleaner.Color.EditorFill")},
		{EStatusFilter::Unused, TEXT("Unused"), TEXT("Nothing uses it. Clean project deletes it."), TEXT("ProjectCleaner.Color.UnusedFill")},
		{EStatusFilter::Review, TEXT("Review"), TEXT("Possibly used. Clean project keeps it."), TEXT("ProjectCleaner.Color.ReviewFill")},
		{EStatusFilter::Loaded, TEXT("Loaded"), TEXT("Assets that Show where loaded. They stay in memory until you unload them or scan again."), TEXT("ProjectCleaner.Color.Yellow")},
	};
	// clang-format on
	Pills->Clear();
	Pills->AddHeading(TEXT("STATUS FILTERS"), TEXT("Filters the list by asset status"));
	for (const FPill& Next : Each) {
		const EStatusFilter Filter = Next.Filter;
		FPjcFilterPill Pill;
		Pill.Label = Next.Label;
		Pill.ToolTip = Next.ToolTip;
		Pill.Color = PjcWidgets::GetColor(Next.Color);
		Pill.Num = Counts.FindRef(Filter);
		Pill.bAll = Filter == EStatusFilter::All;
		Pill.bEnabled = Filter != EStatusFilter::Loaded || Pill.Num > 0;
		Pill.IsOn = [this, Filter]() {
			return Status == Filter;
		};
		Pill.OnClick = [this, Filter]() {
			Status = Filter;
			ApplyFilter();
		};
		if (Filter == EStatusFilter::Loaded) Pills->AddLine();
		Pills->AddPill(Pill);
	}
	Pills->AddLine();
}

void SPjcInspectorFinder::Rebuild() {
	const FPjcScanResult& Result = UPjcSubsystem::GetScanResult();
	All.Reset(Result.Assets.Num());
	for (const FAssetData& Asset : Result.Assets) {
		const PjcWidgets::FAssetType& Type = PjcWidgets::GetAssetType(Asset);
		const FRowPtr Row = MakeShared<FPjcInspectorRow>();
		Row->Asset = Asset;
		Row->Name = Asset.AssetName.ToString();
		Row->Path = Asset.PackagePath.ToString();
		Row->ClassName = PjcShim::GetAssetClassName(Asset);
		Row->ClassLabel = Type.Label;
		Row->Color = Type.Color;
		Row->Status = Result.GetStatus(Asset.PackageName);
		All.Add(Row);
	}
	All.Sort([](const FRowPtr& A, const FRowPtr& B) {
		const int32 Compare = A->Name.Compare(B->Name, ESearchCase::IgnoreCase);
		return Compare != 0 ? Compare < 0 : A->Path < B->Path;
	});
	ApplyFilter();
}

void SPjcInspectorFinder::ApplyFilter() {
	// status and search first: the class filter counts what they leave
	Base.Reset();
	TMap<FName, FPjcClassBarItem> Items;
	TMap<EStatusFilter, int32> Counts;
	const TSet<FName>& Loaded = Context->Locations.GetLoaded();
	if (Status == EStatusFilter::Loaded && Loaded.Num() == 0) Status = EStatusFilter::All;
	for (const FRowPtr& Row : All) {
		if (!Search.IsEmpty() && !Row->Name.Contains(Search) && !Row->Path.Contains(Search) && !Row->ClassLabel.Contains(Search)) continue;

		const EStatusFilter RowStatus = Row->Status == EPjcAssetStatus::Used ? EStatusFilter::Used
			: Row->Status == EPjcAssetStatus::EditorOnly					 ? EStatusFilter::EditorOnly
			: Row->Status == EPjcAssetStatus::Review						 ? EStatusFilter::Review
																			 : EStatusFilter::Unused;
		const bool bLoaded = Loaded.Contains(Row->Asset.PackageName);
		// as in the Overview and in Assets: editor only is part of used
		const bool bUsedToo = RowStatus == EStatusFilter::EditorOnly;
		++Counts.FindOrAdd(EStatusFilter::All);
		++Counts.FindOrAdd(RowStatus);
		if (bUsedToo) ++Counts.FindOrAdd(EStatusFilter::Used);
		if (bLoaded) ++Counts.FindOrAdd(EStatusFilter::Loaded);
		const bool bStatus = Status == EStatusFilter::All || Status == RowStatus || (bUsedToo && Status == EStatusFilter::Used);
		if (Status == EStatusFilter::Loaded ? !bLoaded : !bStatus) continue;

		Base.Add(Row);
		FPjcClassBarItem& Item = Items.FindOrAdd(Row->ClassName);
		Item.ClassName = Row->ClassName;
		Item.Label = Row->ClassLabel;
		Item.Color = Row->Color;
		++Item.Num;
	}
	TArray<FPjcClassBarItem> ClassItems;
	Items.GenerateValueArray(ClassItems);
	Classes->SetItems(ClassItems);
	RebuildPills(Counts);
	FilterClasses();
}

void SPjcInspectorFinder::FilterClasses() {
	Rows.Reset();
	for (const FRowPtr& Row : Base) {
		if (Classes->IsShown(Row->ClassName)) Rows.Add(Row);
	}
	List->RequestListRefresh();
	const FRowPtr* Row = Rows.FindByPredicate([this](const FRowPtr& Each) {
		return Each->Asset.PackageName == Context->Focus;
	});
	if (Row) List->SetSelection(*Row, ESelectInfo::Direct);
}

void SPjcInspectorFinder::ClearFilters() {
	Status = EStatusFilter::All;
	Classes->Reset();
	Search.Reset();
	SearchBox->SetText(FText::GetEmpty());
	ApplyFilter();
}

void SPjcInspectorFinder::Reveal() {
	const FRowPtr* Row = Rows.FindByPredicate([this](const FRowPtr& Each) {
		return Each->Asset.PackageName == Context->Focus;
	});
	if (!Row) {
		List->ClearSelection();
		return;
	}
	List->SetSelection(*Row, ESelectInfo::Direct);
	List->RequestScrollIntoView(*Row);
}

TSharedPtr<SWidget> SPjcInspectorFinder::OnContextMenu() {
	const TArray<FRowPtr> Selected = List->GetSelectedItems();
	const int32 Node = Selected.Num() > 0 ? Context->Model.Find(Selected[0]->Asset.PackageName) : INDEX_NONE;
	if (Node == INDEX_NONE) return nullptr;

	return Context->MakeMenu(Node, nullptr);
}

TSharedRef<ITableRow> SPjcInspectorFinder::OnGenerateRow(FRowPtr Row, const TSharedRef<STableViewBase>& Table) {
	const FName Package = Row->Asset.PackageName;
	const FString Size = PjcFormat::Size(UPjcSubsystem::GetScanResult().GetSize(Package));
	const TCHAR* StatusText = PjcInspectorUi::GetStatusText(Row->Status, true);
	const FString More = Row->ClassLabel + TEXT(" \u00B7 ") + Size + TEXT(" \u00B7 ") + StatusText;
	TAttribute<FText> Highlight;
	if (!Search.IsEmpty()) {
		Highlight = TAttribute<FText>::Create(TAttribute<FText>::FGetter::CreateLambda([this]() {
			return FText::FromString(Search);
		}));
	}
	// clang-format off
	return SNew(STableRow<FRowPtr>, Table)
		.Style(&PjcInspectorUi::GetRowStyle())
		.Padding(FMargin {5.0f, 0.0f, 8.0f, 0.0f})
		.Cursor(EMouseCursor::Hand)
		.ToolTip(PjcWidgets::MakeToolTip(Row->Name, Package.ToString(), More))
		[
			SNew(SBox).HeightOverride(PjcInspectorUi::RowHeight)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center)
				[
					PjcInspectorUi::MakeAsset(Row->Asset, Package, Context->Pool, Highlight)
				]
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(FMargin {6.0f, 0.0f, 0.0f, 0.0f})
				[
					SNew(STextBlock)
					.Visibility_Lambda([this, Package]() {
						return Context->Locations.GetLoaded().Contains(Package) ? EVisibility::Visible : EVisibility::Collapsed;
					})
					.ToolTip(PjcWidgets::MakeToolTip(FText::FromString(TEXT("Loaded by Show where"))))
					.Text(FText::FromString(TEXT("\u25CF")))
					.Font(FPjcStyles::GetFont("Regular", 7))
					.ColorAndOpacity(PjcWidgets::GetColor("ProjectCleaner.Color.Yellow"))
				]
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(FMargin {6.0f, 0.0f, 0.0f, 0.0f})
				[
					SNew(STextBlock)
					.Visibility(Row->Status == EPjcAssetStatus::Used ? EVisibility::Collapsed : EVisibility::Visible)
					.Text(FText::FromString(StatusText))
					.Font(FPjcStyles::GetFont("Regular", 8))
					.ColorAndOpacity(PjcInspectorUi::GetStatusColor(Row->Status, true))
				]
			]
		];
	// clang-format on
}
