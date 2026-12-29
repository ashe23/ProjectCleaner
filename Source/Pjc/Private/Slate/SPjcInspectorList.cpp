// Copyright Ashot Barkhudaryan. All Rights Reserved.

#include "Slate/SPjcInspectorList.h"
#include "Slate/PjcProblems.h"
#include "Slate/PjcTabs.h"
#include "Slate/PjcWidgets.h"
#include "Slate/SPjcTable.h"
#include "Slate/SPjcWindow.h"
#include "PjcFormat.h"
#include "PjcShim.h"
#include "PjcStyles.h"
#include "PjcSubsystem.h"
// Engine Headers
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Styling/CoreStyle.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SSearchBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBar.h"
#include "Widgets/Notifications/SNotificationList.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Views/STableRow.h"

namespace
{
	// a longer list has a search and groups
	constexpr int32 PjcListGroupAbove = 10;
	// in a longer list only the first group opens
	constexpr int32 PjcListOpenUpTo = 100;

	const TCHAR* PjcListNotRead = TEXT("Not read yet");
}	// namespace

void SPjcInspectorList::Construct(const FArguments& InArgs) {
	Context = InArgs._Context;
	bNeeds = InArgs._Needs;

	const FPjcInspectorModel& Model = Context->Model;
	Links = (bNeeds ? Model.Uses : Model.UsedBy)[Context->Node];
	TMap<int32, FString> Classes;
	TMap<int32, FString> Names;
	TSet<FString> Known;
	for (const FPjcModelLink& Link : Links) {
		const FString& Label = PjcWidgets::GetAssetType(Model.Assets[Link.Other]).Label;
		Classes.Add(Link.Other, Label);
		Names.Add(Link.Other, PjcInspectorUi::GetName(Model.Packages[Link.Other]));
		Known.Add(Label);
		++NumKinds[static_cast<int32>(Link.Kind)];
	}
	NumClasses = Known.Num();
	Links.Sort([&Classes, &Names](const FPjcModelLink& A, const FPjcModelLink& B) {
		const int32 ByClass = Classes[A.Other].Compare(Classes[B.Other], ESearchCase::IgnoreCase);
		return ByClass != 0 ? ByClass < 0 : Names[A.Other].Compare(Names[B.Other], ESearchCase::IgnoreCase) < 0;
	});

	const TSharedRef<SScrollBar> Bar = SNew(SScrollBar);
	// clang-format off
	ChildSlot
	[
		SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight()
		[
			MakeToolbar()
		]
		+ SVerticalBox::Slot().FillHeight(1.0f)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(1.0f)
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight()
				[
					SAssignNew(HeaderBox, SBox)
				]
				+ SVerticalBox::Slot().FillHeight(1.0f)
				[
					SNew(SOverlay)
					+ SOverlay::Slot()
					[
						SAssignNew(List, SListView<FItemPtr>)
						.ListItemsSource(&Rows)
						.SelectionMode(ESelectionMode::Single)
						.ExternalScrollbar(Bar)
						.OnGenerateRow(this, &SPjcInspectorList::OnGenerateRow)
						.OnContextMenuOpening(this, &SPjcInspectorList::OnContextMenu)
						.OnKeyDownHandler(this, &SPjcInspectorList::OnListKeyDown)
						.OnSelectionChanged_Lambda([this](FItemPtr Item, ESelectInfo::Type) {
							const bool bAsset = Item.IsValid() && Item->Kind == FPjcInspectorItem::EKind::Asset;
							Context->Picked = bAsset ? Links[Item->Link].Other : INDEX_NONE;
						})
						.OnMouseButtonClick_Lambda([this](FItemPtr Item) {
							if (Item->Kind == FPjcInspectorItem::EKind::Group) Toggle(Item);
						})
						.OnMouseButtonDoubleClick_Lambda([this](FItemPtr Item) {
							if (Item->Kind == FPjcInspectorItem::EKind::Group) Toggle(Item);
							else if (Item->Kind == FPjcInspectorItem::EKind::Asset) Context->Inspect(Context->Model.Packages[Links[Item->Link].Other]);
						})
					]
					+ SOverlay::Slot().HAlign(HAlign_Center).VAlign(VAlign_Top).Padding(FMargin {0.0f, 24.0f})
					[
						SNew(STextBlock)
						.Visibility_Lambda([this]() { return Rows.Num() == 0 ? EVisibility::HitTestInvisible : EVisibility::Collapsed; })
						.Text(FText::FromString(TEXT("Nothing found")))
						.ColorAndOpacity(FSlateColor::UseSubduedForeground())
					]
				]
			]
			+ SHorizontalBox::Slot().AutoWidth()
			[
				Bar
			]
		]
	];
	// clang-format on
	Rebuild();
}

// where

const PjcInspectorUi::FWhere& SPjcInspectorList::GetWhere(const int32 Index) const {
	if (const PjcInspectorUi::FWhere* Known = Places.Find(Index)) return *Known;

	return Places.Add(Index, PjcInspectorUi::FindWhere(*Context, HolderOf(Index), TargetOf(Index), Links[Index]));
}

bool SPjcInspectorList::CanExpand(const int32 Index) const {
	const PjcInspectorUi::FWhere& Where = GetWhere(Index);
	return Where.bUnread || Where.Places.Num() > 0;
}

TArray<FName> SPjcInspectorList::GetUnread(const TArray<int32>& Indices) const {
	TArray<FName> Out;
	TSet<FName> Seen;
	for (const int32 Index : Indices) {
		if (!GetWhere(Index).bUnread) continue;

		const FName Holder = Context->Model.Packages[HolderOf(Index)];
		bool bKnown = false;
		Seen.Add(Holder, &bKnown);
		if (!bKnown) Out.Add(Holder);
	}
	return Out;
}

TArray<FName> SPjcInspectorList::GetUnread() const {
	TArray<int32> Shown;
	for (int32 Index = 0; Index < Links.Num(); ++Index) {
		if (IsMatch(Index)) Shown.Add(Index);
	}
	return GetUnread(Shown);
}

bool SPjcInspectorList::IsPlaceMatch(const FPjcPlace& Place) const {
	if (Place.GetText().Contains(Search)) return true;

	return Place.Full.ContainsByPredicate([this](const FString& Full) {
		return Full.Contains(Search);
	});
}

bool SPjcInspectorList::IsMatch(const int32 Index) const {
	const FPjcModelLink& Link = Links[Index];
	if (Kind != INDEX_NONE && static_cast<int32>(Link.Kind) != Kind) return false;
	if (Search.IsEmpty() || PjcInspectorUi::GetName(Context->Model.Packages[Link.Other]).Contains(Search)) return true;

	return GetWhere(Index).Places.ContainsByPredicate([this](const FPjcPlace& Place) {
		return IsPlaceMatch(Place);
	});
}

// rows

FString SPjcInspectorList::GetOpenKey(const int32 Index) const {
	return FString::Printf(TEXT("%s|%d|%s"), *Context->Focus.ToString(), bNeeds, *Context->Model.Packages[Links[Index].Other].ToString());
}

void SPjcInspectorList::Refresh() {
	Places.Reset();
	Rebuild();
}

void SPjcInspectorList::SetSearch(const FString& InSearch) {
	if (Search == InSearch) return;

	Search = InSearch;
	if (SearchBox.IsValid() && SearchBox->GetText().ToString().TrimStartAndEnd() != Search) SearchBox->SetText(FText::FromString(Search));
	Rebuild();
}

void SPjcInspectorList::SetByProperty(const bool bByProperty) {
	Context->bByProperty = bByProperty;
	Rebuild();
}

void SPjcInspectorList::Rebuild() {
	const FItemPtr Before = List->GetNumItemsSelected() > 0 ? List->GetSelectedItems()[0] : nullptr;

	Rows.Reset();
	Groups.Reset();
	NumListed = 0;
	TArray<int32> Shown;
	for (int32 Index = 0; Index < Links.Num(); ++Index) {
		if (Kind == INDEX_NONE || static_cast<int32>(Links[Index].Kind) == Kind) ++NumListed;
		if (IsMatch(Index)) Shown.Add(Index);
	}
	bAnyRead = false;
	for (int32 Index = 0; Index < Links.Num() && !bAnyRead; ++Index) {
		bAnyRead = GetWhere(Index).Places.Num() > 0;
	}
	bPropertyGroups = !bNeeds && Context->bByProperty && bAnyRead && NumListed > PjcListGroupAbove;
	bGrouped = NumListed > PjcListGroupAbove && (bPropertyGroups || NumClasses > 1);
	if (bGrouped) {
		AddGroups(Shown);
	}
	else {
		for (const int32 Index : Shown) {
			AddAsset(Index, FString {}, false);
		}
	}
	RebuildHeader();
	List->RequestListRefresh();

	// the same row stays selected
	const FItemPtr* After = Before.IsValid() ? Rows.FindByPredicate([&Before](const FItemPtr& Each) {
		return Each->Key == Before->Key;
	})
											 : nullptr;
	if (After)
		List->SetSelection(*After, ESelectInfo::Direct);
	else
		List->ClearSelection();
}

void SPjcInspectorList::AddAsset(const int32 Index, const FString& Property, const bool bInGroup) {
	const FItemPtr Item = MakeShared<FPjcInspectorItem>();
	Item->Link = Index;
	Item->Property = Property;
	Item->bInGroup = bInGroup;
	Item->Key = GetOpenKey(Index) + TEXT("|") + Property;
	const PjcInspectorUi::FWhere& Where = GetWhere(Index);
	Item->bOpen = Where.Places.Num() > 0 && Context->Opened.Contains(GetOpenKey(Index));
	Rows.Add(Item);
	if (!Item->bOpen) return;

	for (int32 Place = 0; Place < Where.Places.Num(); ++Place) {
		const FItemPtr Child = MakeShared<FPjcInspectorItem>();
		Child->Kind = FPjcInspectorItem::EKind::Place;
		Child->Link = Index;
		Child->Place = Place;
		Child->bInGroup = bInGroup;
		Child->Key = FString::Printf(TEXT("%s|%d"), *Item->Key, Place);
		Rows.Add(Child);
	}
}

void SPjcInspectorList::AddGroups(const TArray<int32>& Shown) {
	TMap<FString, FItemPtr> Found;
	const auto AddTo = [this, &Found](const FString& Label, const int32 Index, const FLinearColor& Color) {
		FItemPtr& Group = Found.FindOrAdd(Label);
		if (!Group.IsValid()) {
			Group = MakeShared<FPjcInspectorItem>();
			Group->Kind = FPjcInspectorItem::EKind::Group;
			Group->Label = Label;
			Group->Color = Color;
			Group->Key = FString::Printf(TEXT("%s|%d|%d|%s"), *Context->Focus.ToString(), bNeeds, bPropertyGroups, *Label);
			Groups.Add(Group);
		}
		Group->Members.AddUnique(Index);
	};
	// what has no property comes after the properties, what was not read comes last
	TSet<FString> Plain;
	for (const int32 Index : Shown) {
		if (!bPropertyGroups) {
			const PjcWidgets::FAssetType& Type = PjcWidgets::GetAssetType(Context->Model.Assets[Links[Index].Other]);
			AddTo(Type.Label, Index, Type.Color);
			continue;
		}
		const PjcInspectorUi::FWhere& Where = GetWhere(Index);
		if (Where.Places.Num() == 0) {
			const FString Label = Where.bUnread ? FString {PjcListNotRead} : Where.Text;
			Plain.Add(Label);
			AddTo(Label, Index, FLinearColor::Transparent);
			continue;
		}
		// one asset can be in several groups. A search for a property leaves only the groups that match
		const bool bAnyHit = !Search.IsEmpty() && Where.Places.ContainsByPredicate([this](const FPjcPlace& Place) {
			return Place.GetGroup().Contains(Search);
		});
		for (const FPjcPlace& Place : Where.Places) {
			if (!bAnyHit || Place.GetGroup().Contains(Search)) AddTo(Place.GetGroup(), Index, FLinearColor::Transparent);
		}
	}
	const auto GetRank = [&Plain](const FString& Label) {
		return Label == PjcListNotRead ? 2 : Plain.Contains(Label) ? 1 : 0;
	};
	Groups.Sort([&GetRank](const FItemPtr& A, const FItemPtr& B) {
		const int32 RankA = GetRank(A->Label);
		const int32 RankB = GetRank(B->Label);
		if (RankA != RankB) return RankA < RankB;
		if (A->Members.Num() != B->Members.Num()) return A->Members.Num() > B->Members.Num();
		return A->Label < B->Label;
	});
	for (int32 Index = 0; Index < Groups.Num(); ++Index) {
		const FItemPtr& Group = Groups[Index];
		const bool* Fold = Context->Folds.Find(Group->Key);
		const bool bDefault = Groups.Num() == 1 || (!bPropertyGroups && (Links.Num() <= PjcListOpenUpTo || Index == 0));
		Group->bOpen = !Search.IsEmpty() || (Fold ? *Fold : bDefault);
		Rows.Add(Group);
		if (!Group->bOpen) continue;

		for (const int32 Member : Group->Members) {
			AddAsset(Member, bPropertyGroups && GetWhere(Member).Places.Num() > 0 ? Group->Label : FString {}, true);
		}
	}
}

void SPjcInspectorList::Toggle(const FItemPtr& Item) {
	if (Item->Kind == FPjcInspectorItem::EKind::Group) {
		// a search keeps every group open
		if (!Search.IsEmpty()) return;

		Context->Folds.Add(Item->Key, !Item->bOpen);
		Rebuild();
	}
	else if (Item->Kind == FPjcInspectorItem::EKind::Asset) {
		if (!CanExpand(Item->Link)) return;
		if (Item->bOpen) {
			Context->Opened.Remove(GetOpenKey(Item->Link));
			Rebuild();
			return;
		}
		ShowPlaces(Item);
	}
}

void SPjcInspectorList::ShowPlaces(const FItemPtr& Item) {
	Context->Opened.Add(GetOpenKey(Item->Link));
	// reading builds the list again
	if (GetWhere(Item->Link).bUnread)
		Context->Read({Context->Model.Packages[HolderOf(Item->Link)]});
	else
		Rebuild();
}

void SPjcInspectorList::SetAllOpen(const bool bOpen) {
	for (const FItemPtr& Group : Groups) {
		Context->Folds.Add(Group->Key, bOpen);
	}
	Rebuild();
}

// toolbar and header

TSharedRef<SWidget> SPjcInspectorList::MakeToolbar() {
	const TSharedRef<SHorizontalBox> Row = SNew(SHorizontalBox);
	// clang-format off
	if (Links.Num() > PjcListGroupAbove) {
		Row->AddSlot().AutoWidth().VAlign(VAlign_Center).Padding(FMargin {0.0f, 0.0f, 10.0f, 0.0f})
		[
			SNew(SBox).WidthOverride(210.0f)
			[
				SAssignNew(SearchBox, SSearchBox)
				.Style(&PjcShim::GetSearchBoxStyle())
				.HintText_Lambda([this]() { return FText::FromString(bAnyRead ? TEXT("Search name or property") : TEXT("Search")); })
				.OnTextChanged_Lambda([this](const FText& Text) { SetSearch(Text.ToString().TrimStartAndEnd()); })
			]
		];
	}
	Row->AddSlot().FillWidth(1.0f).VAlign(VAlign_Center)
	[
		SAssignNew(ToolsBox, SBox)
	];
	return SNew(SBox).Padding(FMargin {10.0f, 7.0f}).MinDesiredHeight(38.0f)
		[
			Row
		];
	// clang-format on
}

void SPjcInspectorList::RebuildHeader() {
	const TSharedRef<SHorizontalBox> Tools = SNew(SHorizontalBox);
	const auto Add = [&Tools](const TSharedRef<SWidget>& Widget, const float Right) {
		Tools->AddSlot().AutoWidth().VAlign(VAlign_Center).Padding(FMargin {0.0f, 0.0f, Right, 0.0f})[Widget];
	};
	if (!bNeeds && NumListed > PjcListGroupAbove) {
		Add(PjcInspectorUi::MakeText(TEXT("Group by"), "Muted"), 6.0f);
		const auto AddMode = [&](const TCHAR* Label, const FString& ToolTip, const bool bMode, const bool bEnabled, const float Right) {
			Add(PjcInspectorUi::MakeChoice(
					Label,
					INDEX_NONE,
					ToolTip,
					[bOn = bPropertyGroups == bMode]() {
						return bOn;
					},
					[this, bMode]() {
						SetByProperty(bMode);
					},
					bEnabled
				),
				Right);
		};
		AddMode(TEXT("Class"), TEXT("All assets of a class are together"), false, true, 2.0f);
		const TCHAR* Tip = bAnyRead ? TEXT("All assets that hold it in the same property are together") : TEXT("Click Show where first");
		AddMode(TEXT("Property"), Tip, true, bAnyRead, 12.0f);
	}
	const int32 KindsUsed = (NumKinds[0] > 0 ? 1 : 0) + (NumKinds[1] > 0 ? 1 : 0) + (NumKinds[2] > 0 ? 1 : 0);
	if (KindsUsed > 1) {
		Add(PjcInspectorUi::MakeText(TEXT("Reference"), "Muted"), 6.0f);
		for (int32 Index = INDEX_NONE; Index < 3; ++Index) {
			if (Index != INDEX_NONE && NumKinds[Index] == 0) continue;

			const bool bAll = Index == INDEX_NONE;
			const EPjcLinkKind Each = static_cast<EPjcLinkKind>(FMath::Max(Index, 0));
			Add(PjcInspectorUi::MakeChoice(
					bAll ? TEXT("All") : PjcInspectorUi::GetKindText(Each),
					bAll ? Links.Num() : NumKinds[Index],
					bAll ? TEXT("All references") : PjcInspectorUi::GetKindToolTip(Each),
					[this, Index]() {
						return Kind == Index;
					},
					[this, Index]() {
						Kind = Index;
						Rebuild();
					}
				),
				2.0f);
		}
	}
	Tools->AddSlot().FillWidth(1.0f)[SNullWidget::NullWidget];
	if (bGrouped && Search.IsEmpty() && Groups.Num() > 0) {
		const bool bAnyOpen = Groups.ContainsByPredicate([](const FItemPtr& Group) {
			return Group->bOpen;
		});
		Add(PjcInspectorUi::MakeButton(
				bAnyOpen ? TEXT("Collapse all") : TEXT("Expand all"),
				bAnyOpen ? TEXT("Closes all groups") : TEXT("Opens all groups"),
				PjcInspectorUi::EButton::Plain,
				[this, bAnyOpen]() {
					SetAllOpen(!bAnyOpen);
				}
			),
			0.0f);
	}
	const int32 NumUnread = GetUnread().Num();
	if (NumUnread > 0) {
		const FString Tip = FString::Printf(
			TEXT("Loads %s and reads the properties that hold the references. Levels are never loaded"), *PjcFormat::Plural(NumUnread, TEXT("asset"))
		);
		Tools->AddSlot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(FMargin {8.0f, 0.0f, 0.0f, 0.0f})[PjcInspectorUi::MakeButton(TEXT("Show where"), Tip, PjcInspectorUi::EButton::Main, [this]() {
				Context->Read(GetUnread());
			})];
	}
	ToolsBox->SetContent(Tools);

	TArray<FString> Labels {TEXT("Name"), TEXT("Where"), TEXT("Reference")};
	if (!bGrouped || bPropertyGroups) Labels.Add(TEXT("Class"));
	if (!bPropertyGroups) Labels.Add(TEXT("Status"));
	const FString WhereTip
		= bNeeds ? TEXT("The property of this asset that holds the reference") : TEXT("The property that holds the reference to this asset");
	HeaderBox->SetContent(PjcInspectorUi::MakeHeader(GetColumns(), Labels, {FString {}, WhereTip}, bGrouped ? 38.0f : 24.0f));
}

TArray<float> SPjcInspectorList::GetColumns() const {
	TArray<float> Columns {1.0f, 1.7f, -88.0f};
	if (!bGrouped || bPropertyGroups) Columns.Add(-140.0f);
	if (!bPropertyGroups) Columns.Add(-90.0f);
	return Columns;
}

// draw

TSharedRef<ITableRow> SPjcInspectorList::OnGenerateRow(FItemPtr Item, const TSharedRef<STableViewBase>& Table) {
	const bool bPlace = Item->Kind == FPjcInspectorItem::EKind::Place;
	const TSharedRef<SWidget> Content = Item->Kind == FPjcInspectorItem::EKind::Group ? MakeGroupRow(Item)
		: bPlace																	  ? MakePlaceRow(Item)
																					  : MakeAssetRow(Item);
	// clang-format off
	return SNew(STableRow<FItemPtr>, Table)
		.Style(&PjcInspectorUi::GetRowStyle())
		.Cursor(EMouseCursor::Hand)
		[
			SNew(SBox).HeightOverride(PjcInspectorUi::RowHeight)
			[
				Content
			]
		];
	// clang-format on
}

TSharedRef<SWidget> SPjcInspectorList::MakeArrow(const FItemPtr& Item) {
	const bool bGroup = Item->Kind == FPjcInspectorItem::EKind::Group;
	const FSlateBrush* Brush = FPjcStyles::Get().GetBrush(Item->bOpen ? "TreeArrow_Expanded" : "TreeArrow_Collapsed");
	// clang-format off
	const TSharedRef<SWidget> Image = SNew(SBox).WidthOverride(16.0f).HAlign(HAlign_Center).VAlign(VAlign_Center)
		[
			SNew(SImage).Image(Brush)
		];
	// a click anywhere on a group opens it
	if (bGroup) return Image;
	if (!CanExpand(Item->Link)) return SNew(SBox).WidthOverride(16.0f);

	const FString Holder = PjcInspectorUi::GetName(Context->Model.Packages[HolderOf(Item->Link)]);
	const FString Tip = GetWhere(Item->Link).bUnread ? FString::Printf(TEXT("Loads %s and shows the places"), *Holder) : FString {TEXT("Shows the places")};
	return SNew(SButton)
		.ButtonStyle(&FPjcStyles::Get().GetWidgetStyle<FButtonStyle>("ProjectCleaner.Button.Row"))
		.ContentPadding(FMargin {0.0f})
		.Cursor(EMouseCursor::Hand)
		.VAlign(VAlign_Center)
		.ToolTip(PjcWidgets::MakeToolTip(FText::FromString(Tip)))
		.OnClicked_Lambda([this, Item]() {
			Toggle(Item);
			return FReply::Handled();
		})
		[
			Image
		];
	// clang-format on
}

TSharedRef<SWidget> SPjcInspectorList::MakeGroupRow(const FItemPtr& Item) {
	const TArray<FName> Unread = bNeeds ? TArray<FName> {} : GetUnread(Item->Members);
	const TSharedRef<SHorizontalBox> Row = SNew(SHorizontalBox);
	// clang-format off
	Row->AddSlot().AutoWidth().Padding(FMargin {4.0f, 0.0f, 4.0f, 0.0f})
	[
		MakeArrow(Item)
	];
	if (Item->Color.A > 0.0f) {
		Row->AddSlot().AutoWidth().VAlign(VAlign_Center).Padding(FMargin {0.0f, 0.0f, 8.0f, 0.0f})
		[
			PjcWidgets::MakeSwatch(Item->Color)
		];
	}
	Row->AddSlot().AutoWidth().VAlign(VAlign_Center).Padding(FMargin {0.0f, 0.0f, 8.0f, 0.0f})
	[
		PjcInspectorUi::MakeText(Item->Label, "Strong")
	];
	Row->AddSlot().FillWidth(1.0f).VAlign(VAlign_Center)
	[
		SNew(STextBlock)
		.Text(FText::FromString(PjcFormat::Count(Item->Members.Num())))
		.Font(PjcWidgets::GetFontMono(8))
		.ColorAndOpacity(FSlateColor::UseSubduedForeground())
	];
	const TSharedRef<SBorder> Border = SNew(SBorder)
		.BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush"))
		.BorderBackgroundColor(PjcWidgets::GetColor("ProjectCleaner.Color.Panel"))
		.Padding(FMargin {0.0f, 0.0f, 10.0f, 0.0f});
	if (Unread.Num() > 0) {
		const TWeakPtr<SWidget> Weak = Border;
		const FString Tip = FString::Printf(TEXT("Loads %s of this group"), *PjcFormat::Plural(Unread.Num(), TEXT("asset")));
		Row->AddSlot().AutoWidth().VAlign(VAlign_Center)
		[
			SNew(SBox)
			.Visibility_Lambda([Weak]() {
				const TSharedPtr<SWidget> Owner = Weak.Pin();
				return Owner.IsValid() && Owner->IsHovered() ? EVisibility::Visible : EVisibility::Hidden;
			})
			[
				PjcInspectorUi::MakeLink(TEXT("Show where"), Tip, "Link", [this, Unread]() { Context->Read(Unread); })
			]
		];
	}
	// clang-format on
	Border->SetContent(Row);
	return Border;
}

TSharedRef<SWidget> SPjcInspectorList::MakeAssetRow(const FItemPtr& Item) {
	const FPjcModelLink& Link = Links[Item->Link];
	const FName Package = Context->Model.Packages[Link.Other];
	const FAssetData& Asset = Context->Model.Assets[Link.Other];
	const FString Name = PjcInspectorUi::GetName(Package);
	TAttribute<FText> Highlight;
	if (!Search.IsEmpty()) {
		Highlight = TAttribute<FText>::Create(TAttribute<FText>::FGetter::CreateLambda([this]() {
			return FText::FromString(Search);
		}));
	}
	// clang-format off
	const TSharedRef<SWidget> NameCell = SNew(SHorizontalBox)
		.ToolTip(PjcWidgets::MakeToolTip(Name, Package.ToString(), TEXT("Double-click: inspect. Right-click: menu")))
		+ SHorizontalBox::Slot().AutoWidth().Padding(FMargin {Item->bInGroup ? 18.0f : 4.0f, 0.0f, 4.0f, 0.0f})
		[
			MakeArrow(Item)
		]
		+ SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center)
		[
			PjcInspectorUi::MakeAsset(Asset, Package, Context->Pool, Highlight)
		];
	// clang-format on

	// the places of the group, and the ones a search is about first
	PjcInspectorUi::FWhere Where = GetWhere(Item->Link);
	if (!Item->Property.IsEmpty()) {
		Where.Places.RemoveAll([&Item](const FPjcPlace& Place) {
			return Place.GetGroup() != Item->Property;
		});
	}
	if (!Search.IsEmpty()) {
		Where.Places.StableSort([this](const FPjcPlace& A, const FPjcPlace& B) {
			return IsPlaceMatch(A) && !IsPlaceMatch(B);
		});
	}
	const TSharedRef<SWidget> WhereCell = Item->bOpen
		? PjcInspectorUi::MakeText(PjcFormat::Plural(GetWhere(Item->Link).Places.Num(), TEXT("place")), "Muted")
		: PjcInspectorUi::MakeWhere(Where, PjcInspectorUi::GetName(Context->Model.Packages[HolderOf(Item->Link)]), [this, Item]() {
			  Context->Read({Context->Model.Packages[HolderOf(Item->Link)]});
		  });

	TArray<TSharedRef<SWidget>> Cells {NameCell, WhereCell, PjcInspectorUi::MakeKind(Link.Kind)};
	if (!bGrouped || bPropertyGroups) Cells.Add(PjcInspectorUi::MakeText(PjcWidgets::GetAssetType(Asset).Label, "Muted"));
	if (!bPropertyGroups) {
		const bool bScanned = Context->Model.bScanned[Link.Other];
		const EPjcAssetStatus Status = PjcInspectorUi::GetStatus(Package);
		// clang-format off
		Cells.Add(SNew(STextBlock)
			.Text(FText::FromString(PjcInspectorUi::GetStatusText(Status, bScanned)))
			.ColorAndOpacity(PjcInspectorUi::GetStatusColor(Status, bScanned)));
		// clang-format on
	}
	return PjcInspectorUi::MakeCells(GetColumns(), Cells);
}

TSharedRef<SWidget> SPjcInspectorList::MakePlaceRow(const FItemPtr& Item) {
	const FPjcPlace& Place = GetWhere(Item->Link).Places[Item->Place];
	const TSharedRef<SHorizontalBox> Property = SNew(SHorizontalBox);
	// clang-format off
	Property->AddSlot().AutoWidth().VAlign(VAlign_Center)
	[
		PjcInspectorUi::MakeText(Place.Property, "Strong")
	];
	if (Place.Full.Num() > 1) {
		Property->AddSlot().AutoWidth().VAlign(VAlign_Center).Padding(FMargin {6.0f, 0.0f, 0.0f, 0.0f})
		[
			PjcInspectorUi::MakeText(FString::Printf(TEXT("%d times"), Place.Full.Num()), "Muted")
		];
	}
	const TSharedRef<SWidget> Name = SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(FMargin {Item->bInGroup ? 66.0f : 52.0f, 0.0f, 8.0f, 0.0f})
		[
			PjcInspectorUi::MakeText(Place.Kind, "Muted")
		]
		+ SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center)
		[
			SNew(SPjcFitText).Text(Place.Object).Font(PjcInspectorUi::GetTextFont())
		];
	return SNew(SBorder)
		.BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush"))
		.BorderBackgroundColor(PjcWidgets::GetColor("ProjectCleaner.Color.Marked").CopyWithNewOpacity(0.55f))
		.Padding(0.0f)
		.ToolTip(PjcWidgets::MakeToolTip(FText::FromString(FString::Join(Place.Full, TEXT("\n")))))
		[
			PjcInspectorUi::MakeCells(GetColumns(), {Name, Property})
		];
	// clang-format on
}

// menus and keys

SPjcInspectorList::FItemPtr SPjcInspectorList::GetSelected() const {
	const TArray<FItemPtr> Selected = List->GetSelectedItems();
	return Selected.Num() > 0 ? Selected[0] : nullptr;
}

TSharedPtr<SWidget> SPjcInspectorList::OnContextMenu() {
	const FItemPtr Item = GetSelected();
	return Item.IsValid() ? TSharedPtr<SWidget> {MakeRowMenu(Item)} : nullptr;
}

void SPjcInspectorList::AddWhereMenu(FMenuBuilder& Menu, const FItemPtr& Item) {
	if (!CanExpand(Item->Link)) return;

	Menu.AddMenuSeparator();
	const PjcInspectorUi::FWhere& Where = GetWhere(Item->Link);
	if (Where.bUnread) {
		const FString Holder = PjcInspectorUi::GetName(Context->Model.Packages[HolderOf(Item->Link)]);
		PjcInspectorUi::AddMenuEntry(
			Menu, TEXT("Show where"), TEXT("loads ") + Holder, TEXT("Reads the property that holds the reference"), [this, Item]() {
				ShowPlaces(Item);
			}
		);
		return;
	}
	PjcInspectorUi::AddMenuEntry(Menu, Item->bOpen ? TEXT("Collapse places") : TEXT("Expand places"), FString {}, FString {}, [this, Item]() {
		Toggle(Item);
	});
	TArray<FString> Texts;
	for (const FPjcPlace& Place : Where.Places) {
		Texts.Add(Place.GetText());
	}
	PjcInspectorUi::AddMenuEntry(Menu, TEXT("Copy where"), FString {}, FString {}, [Texts]() {
		PjcInspectorUi::Copy(FString::Join(Texts, TEXT("\n")), PjcFormat::Plural(Texts.Num(), TEXT("place")));
	});
}

TSharedRef<SWidget> SPjcInspectorList::MakeRowMenu(const FItemPtr& Item) {
	const FPjcInspectorModel& Model = Context->Model;
	if (Item->Kind == FPjcInspectorItem::EKind::Asset) {
		return Context->MakeMenu(Links[Item->Link].Other, [this, Item](FMenuBuilder& Menu) {
			AddWhereMenu(Menu, Item);
		});
	}

	FMenuBuilder Menu = PjcInspectorUi::MakeMenuBuilder();
	if (Item->Kind == FPjcInspectorItem::EKind::Place) {
		const FPjcPlace Place = GetWhere(Item->Link).Places[Item->Place];
		const FName Holder = Model.Packages[HolderOf(Item->Link)];
		const FAssetData Asset = Model.Assets[HolderOf(Item->Link)];
		PjcInspectorUi::AddMenuEntry(Menu, TEXT("Open ") + PjcInspectorUi::GetName(Holder), FString {}, TEXT("Opens it in its editor"), [Asset]() {
			UPjcSubsystem::OpenAssetEditor(Asset);
		});
		if (!bNeeds && Links.Num() > PjcListGroupAbove) {
			const TCHAR* Tip = TEXT("Groups the list by property and shows this one");
			PjcInspectorUi::AddMenuEntry(Menu, TEXT("Find same property"), FString {}, Tip, [this, Place]() {
				Context->bByProperty = true;
				SetSearch(Place.GetGroup());
				Rebuild();
			});
		}
		Menu.AddMenuSeparator();
		PjcInspectorUi::AddMenuEntry(Menu, TEXT("Copy property name"), FString {}, FString {}, [Place]() {
			PjcInspectorUi::Copy(Place.Property, TEXT("the property name"));
		});
		PjcInspectorUi::AddMenuEntry(Menu, TEXT("Copy where"), FString {}, FString {}, [Place]() {
			PjcInspectorUi::Copy(Place.GetText(), TEXT("the place"));
		});
		PjcInspectorUi::AddMenuEntry(Menu, TEXT("Copy full path"), FString {}, FString {}, [Place]() {
			PjcInspectorUi::Copy(FString::Join(Place.Full, TEXT("\n")), TEXT("the full path"));
		});
		return PjcWidgets::MakeMenu(Menu);
	}

	TArray<FAssetData> Assets;
	TArray<FString> Paths;
	TArray<FName> Packages;
	for (const int32 Member : Item->Members) {
		const int32 Node = Links[Member].Other;
		Assets.Add(Model.Assets[Node]);
		Packages.Add(Model.Packages[Node]);
		Paths.Add(Model.Packages[Node].ToString());
	}
	const FString Num = PjcFormat::Count(Packages.Num());
	PjcInspectorUi::AddMenuEntry(
		Menu,
		Item->bOpen ? TEXT("Collapse") : TEXT("Expand"),
		FString {},
		FString {},
		[this, Item]() {
			Toggle(Item);
		},
		Search.IsEmpty()
	);
	const TArray<FName> Unread = bNeeds ? TArray<FName> {} : GetUnread(Item->Members);
	if (Unread.Num() > 0) {
		const FString Hint = TEXT("loads ") + PjcFormat::Plural(Unread.Num(), TEXT("asset"));
		PjcInspectorUi::AddMenuEntry(Menu, TEXT("Show where"), Hint, TEXT("Reads the properties that hold the references"), [this, Unread]() {
			Context->Read(Unread);
		});
	}
	Menu.AddMenuSeparator();
	const TFunction<void(const TArray<FName>&)> Select = Context->SelectInAssets;
	PjcInspectorUi::AddMenuEntry(
		Menu, FString::Printf(TEXT("Select in Assets (%s)"), *Num), FString {}, TEXT("Shows them selected in the Assets tab"), [Select, Packages]() {
			Select(Packages);
		}
	);
	PjcInspectorUi::AddMenuEntry(
		Menu, FString::Printf(TEXT("Browse to these %s"), *Num), FString {}, TEXT("Selects them in the Content Browser"), [Assets]() {
			PjcInspectorUi::Browse(Assets);
		}
	);
	const FString Collection = TEXT("PJC ") + Item->Label;
	PjcInspectorUi::AddMenuEntry(
		Menu, TEXT("Make collection"), FString {}, TEXT("Makes a local collection of them in the Content Browser"), [Assets, Collection]() {
			FName Made;
			if (!PjcShim::MakeCollection(Collection, Assets, Made)) {
				PjcProblems::Show(PjcProblems::MakeNoCollection());
				return;
			}
			const FString Text
				= FString::Printf(TEXT("Collection %s made with %s"), *Made.ToString(), *PjcFormat::Plural(Assets.Num(), TEXT("asset")));
			UPjcSubsystem::ShowNotification(Text, SNotificationItem::CS_Success, 4.0f);
		}
	);
	PjcInspectorUi::AddMenuEntry(Menu, TEXT("Copy list"), FString {}, TEXT("Copies their paths"), [Paths]() {
		PjcInspectorUi::Copy(FString::Join(Paths, TEXT("\n")), PjcFormat::Plural(Paths.Num(), TEXT("path")));
	});
	if (!bNeeds) {
		PjcInspectorUi::AddMenuEntry(
			Menu, TEXT("Find what keeps these used"), FString {}, TEXT("Lists the assets that keep them used"), [this, Item]() {
				ShowKeepers(Item);
			}
		);
	}
	return PjcWidgets::MakeMenu(Menu);
}

void SPjcInspectorList::ShowKeepers(const FItemPtr& Group) const {
	const FPjcInspectorModel& Model = Context->Model;
	TMap<int32, int32> Counts;
	int32 NumItself = 0;
	int32 NumSeveral = 0;
	int32 NumUnused = 0;
	for (const int32 Member : Group->Members) {
		const int32 Node = Links[Member].Other;
		const int32 Keeper = Model.GetKeeper(Node);
		if (Model.bRoot[Node])
			++NumItself;
		else if (Keeper == FPjcInspectorModel::SeveralRoots)
			++NumSeveral;
		else if (Keeper == INDEX_NONE)
			++NumUnused;
		else
			++Counts.FindOrAdd(Keeper);
	}
	Counts.ValueSort([](const int32 A, const int32 B) {
		return A > B;
	});
	TArray<FAssetData> Assets;
	TArray<FString> Why;
	for (const auto& Pair : Counts) {
		Assets.Add(Model.Assets[Pair.Key]);
		Why.Add(FString::Printf(TEXT("Keeps %s used"), *PjcFormat::Plural(Pair.Value, TEXT("asset"))));
	}
	TArray<FString> Lines;
	const auto AddLine = [&Lines](const int32 Num, const TCHAR* Text) {
		if (Num > 0) Lines.Add(FString::Printf(TEXT("%s: %s"), Text, *PjcFormat::Count(Num)));
	};
	AddLine(NumItself, TEXT("Used for their own reason"));
	AddLine(NumSeveral, TEXT("Kept by more than one asset"));
	AddLine(NumUnused, TEXT("Not used"));

	FPjcWindowView View;
	View.Title = TEXT("Inspector");
	View.Icon = TEXT("Inspector");
	View.Heading = FString::Printf(TEXT("What keeps %s used"), *PjcFormat::Plural(Group->Members.Num(), TEXT("asset")));
	View.Text = FString::Join(Lines, TEXT("\n"));
	if (Assets.Num() > 0) View.Parts.Add({SNew(SPjcAssetList).Assets(Assets).Why(Why), true});
	View.Buttons.SetNum(1);
	View.Buttons[0].Label = TEXT("Close");
	View.Buttons[0].Look = EPjcWindowButton::Main;
	SPjcWindow::Show(View);
}

FReply SPjcInspectorList::OnListKeyDown(const FGeometry& Geometry, const FKeyEvent& KeyEvent) {
	const FItemPtr Item = GetSelected();
	if (!Item.IsValid() || KeyEvent.IsAltDown()) return FReply::Unhandled();

	const FKey Key = KeyEvent.GetKey();
	const bool bAsset = Item->Kind == FPjcInspectorItem::EKind::Asset;
	if (Key == EKeys::Enter) {
		if (bAsset)
			Context->Inspect(Context->Model.Packages[Links[Item->Link].Other]);
		else
			Toggle(Item);
		return FReply::Handled();
	}
	if (Key == EKeys::Left || Key == EKeys::Right) {
		if (Item->Kind != FPjcInspectorItem::EKind::Place && Item->bOpen == (Key == EKeys::Left)) Toggle(Item);
		return FReply::Handled();
	}
	return FReply::Unhandled();
}
