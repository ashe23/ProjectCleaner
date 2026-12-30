// Copyright Ashot Barkhudaryan. All Rights Reserved.

#include "Slate/SPjcWindow.h"
#include "Slate/PjcWidgets.h"
#include "Slate/SPjcTable.h"
#include "PjcFormat.h"
#include "PjcShim.h"
#include "PjcStyles.h"
#include "PjcSubsystem.h"
// Engine Headers
#include "AssetThumbnail.h"
#include "Editor.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "TimerManager.h"
#include "Framework/Application/SlateApplication.h"
#include "Styling/CoreStyle.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SSearchBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SWindow.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Views/STableRow.h"

namespace
{
	// unity builds join files: names unique to this file
	constexpr float PjcWindowPadding = 16.0f;
	constexpr float PjcWindowMaxHeight = 680.0f;
	constexpr float PjcWindowMinWidth = 380.0f;
	constexpr float PjcWindowMinHeight = 110.0f;
	constexpr float PjcAssetListRow = 48.0f;
	// longer lists have a search box
	constexpr int32 PjcAssetListSearch = 10;
	constexpr float PjcAssetListPreview = 40.0f;

	// the window that is open: a modal window can open another one
	TWeakPtr<SPjcWindow> PjcWindowOpen;

	FLinearColor PjcWindowColor(const FName Name) {
		return PjcWidgets::GetColor(FName {*(TEXT("ProjectCleaner.Color.") + Name.ToString())});
	}

	TSharedRef<SWidget> PjcWindowIcon(const FName Icon, const FName Color, const float Size) {
		const FSlateBrush* Brush = FPjcStyles::Get().GetBrush(FName {*(TEXT("ProjectCleaner.Icon.") + Icon.ToString())});
		// clang-format off
		return SNew(SBox).WidthOverride(Size).HeightOverride(Size)
			[
				SNew(SImage).Image(Brush).ColorAndOpacity(PjcWindowColor(Color))
			];
		// clang-format on
	}
}	// namespace

void FPjcWindowView::SetRestoreFooter() {
	const bool bVersionControl = UPjcSubsystem::ProjectHasVersionControl();
	FooterIcon = bVersionControl ? TEXT("Reset") : TEXT("Issues");
	FooterColor = bVersionControl ? TEXT("Ok") : TEXT("Red");
	FooterText = bVersionControl ? TEXT("Checked-in files can be restored") : TEXT("No version control: cannot be undone");
	FooterToolTip = bVersionControl ? TEXT("From version control. Changes that are not checked in are lost")
									: TEXT("Copy the project folder first if you are not sure");
}

void SPjcWindow::Construct(const FArguments& InArgs) {
	SetView(InArgs._View);
}

void SPjcWindow::SetView(const FPjcWindowView& View) {
	Width = View.Width;

	const TSharedRef<SHorizontalBox> Heading = SNew(SHorizontalBox);
	// clang-format off
	Heading->AddSlot().AutoWidth()
	[
		SNew(STextBlock).Text(FText::FromString(View.Heading)).Font(FCoreStyle::GetDefaultFontStyle("Bold", 12)).ColorAndOpacity(PjcWindowColor(TEXT("Strong")))
	];
	if (!View.HeadingMore.IsEmpty()) {
		Heading->AddSlot().AutoWidth().Padding(FMargin {5.0f, 0.0f, 0.0f, 0.0f})
		[
			SNew(STextBlock).Text(FText::FromString(View.HeadingMore)).Font(FCoreStyle::GetDefaultFontStyle("Bold", 12)).ColorAndOpacity(PjcWindowColor(TEXT("Yellow")))
		];
	}
	const TSharedRef<SVerticalBox> Head = SNew(SVerticalBox);
	Head->AddSlot().AutoHeight()
	[
		Heading
	];
	if (!View.Text.IsEmpty()) {
		Head->AddSlot().AutoHeight().Padding(FMargin {0.0f, 3.0f, 0.0f, 0.0f})
		[
			MakeText(View.Text, FSlateColor::UseSubduedForeground(), 40.0f)
		];
	}
	const TSharedRef<SVerticalBox> Body = SNew(SVerticalBox);
	Body->AddSlot().AutoHeight()
	[
		SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(FMargin {0.0f, 0.0f, 12.0f, 0.0f})
		[
			PjcWindowIcon(View.Icon, View.Color, View.Text.IsEmpty() ? 20.0f : 28.0f)
		]
		+ SHorizontalBox::Slot().FillWidth(1.0f)
		[
			Head
		]
	];
	// clang-format on
	bool bFills = false;
	for (const auto& Part : View.Parts) {
		const FMargin Padding {0.0f, 12.0f, 0.0f, 0.0f};
		if (Part.bFill) {
			bFills = true;
			Body->AddSlot().FillHeight(1.0f).Padding(Padding)[Part.Widget];
		}
		else {
			Body->AddSlot().AutoHeight().Padding(Padding)[Part.Widget];
		}
	}

	const TSharedRef<SHorizontalBox> Footer = SNew(SHorizontalBox);
	// clang-format off
	if (!View.FooterIcon.IsNone()) {
		Footer->AddSlot().AutoWidth().VAlign(VAlign_Center).Padding(FMargin {0.0f, 0.0f, 6.0f, 0.0f})
		[
			PjcWindowIcon(View.FooterIcon, View.FooterColor, 14.0f)
		];
	}
	Footer->AddSlot().FillWidth(1.0f).VAlign(VAlign_Center)
	[
		SNew(SPjcFitText)
		.Text(View.FooterText)
		.ColorAndOpacity(PjcWindowColor(View.FooterColor))
		.ToolTip(PjcWidgets::MakeToolTip(FText::FromString(View.FooterToolTip)))
	];
	for (int32 Index = 0; Index < View.Buttons.Num(); ++Index) {
		Footer->AddSlot().AutoWidth().Padding(FMargin {8.0f, 0.0f, 0.0f, 0.0f})
		[
			MakeButton(View.Buttons[Index], Index)
		];
	}

	ChildSlot
	[
		SNew(SBorder).BorderImage(PjcShim::GetBrush(TEXT("ToolPanel.GroupBorder"))).Padding(0.0f)
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot().FillHeight(1.0f).VAlign(bFills ? VAlign_Fill : VAlign_Top).Padding(FMargin {PjcWindowPadding, 14.0f})
			[
				Body
			]
			+ SVerticalBox::Slot().AutoHeight()
			[
				SNew(SBox).HeightOverride(1.0f)
				[
					SNew(SImage).Image(FCoreStyle::Get().GetBrush("WhiteBrush")).ColorAndOpacity(PjcWindowColor(TEXT("Line")))
				]
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(FMargin {PjcWindowPadding, 10.0f})
			[
				Footer
			]
		]
	];
	// clang-format on
}

TSharedRef<SWidget> SPjcWindow::MakeText(const FString& Text, const FSlateColor& Color, const float Indent) {
	// before the first frame the window has no size: the text must already know where it wraps, the height comes from it
	const auto GetWrap = [this, Indent]() {
		const float Now = GetCachedGeometry().GetLocalSize().X;
		return FMath::Max(100.0f, (Now > 1.0f ? Now : Width) - 2.0f * PjcWindowPadding - Indent);
	};
	return SNew(STextBlock).Text(FText::FromString(Text)).ColorAndOpacity(Color).WrapTextAt_Lambda(GetWrap);
}

TSharedRef<SWidget> SPjcWindow::MakeNote(const FString& Text, const FName Color, const float InWidth) {
	const TSharedRef<STextBlock> Note = SNew(STextBlock).Text(FText::FromString(Text)).ColorAndOpacity(FSlateColor::UseSubduedForeground());
	// as in MakeText: the edge and the padding of the note go off too
	const TWeakPtr<STextBlock> WeakNote = Note;
	const float First = InWidth - 2.0f * PjcWindowPadding - 24.0f;
	Note->SetWrapTextAt(TAttribute<float>::Create(TAttribute<float>::FGetter::CreateLambda([WeakNote, First]() {
		const TSharedPtr<STextBlock> Pinned = WeakNote.Pin();
		const float Now = Pinned.IsValid() ? Pinned->GetCachedGeometry().GetLocalSize().X : 0.0f;
		return FMath::Max(100.0f, Now > 1.0f ? Now : First);
	})));
	// clang-format off
	return SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().AutoWidth()
		[
			SNew(SBox).WidthOverride(3.0f)
			[
				SNew(SImage).Image(FCoreStyle::Get().GetBrush("WhiteBrush")).ColorAndOpacity(PjcWidgets::GetColor(Color))
			]
		]
		+ SHorizontalBox::Slot().FillWidth(1.0f)
		[
			SNew(SBorder).BorderImage(PjcShim::GetBrush(TEXT("ToolPanel.DarkGroupBorder"))).Padding(FMargin {10.0f, 6.0f})
			[
				Note
			]
		];
	// clang-format on
}

TSharedRef<SWidget> SPjcWindow::MakeButton(const FPjcWindowButton& Button, const int32 Index) {
	const TFunction<bool()> IsEnabled = Button.IsEnabled;
	const TFunction<void()> OnClick = Button.OnClick;
	const bool bPlain = Button.Look == EPjcWindowButton::Plain;
#if ENGINE_MAJOR_VERSION < 5
	const FButtonStyle* Style = &PjcShim::GetButtonStyle427(false);
#else
	const FButtonStyle* Style = &FCoreStyle::Get().GetWidgetStyle<FButtonStyle>("Button");
#endif
	if (Button.Look == EPjcWindowButton::Main) Style = &PjcShim::GetPrimaryButtonStyle();
	if (Button.Look == EPjcWindowButton::Danger) Style = &PjcShim::GetDangerButtonStyle();
	// clang-format off
	return SNew(SButton)
		.ButtonStyle(Style)
#if ENGINE_MAJOR_VERSION < 5
		.ForegroundColor(FSlateColor::UseForeground())
#endif
		.ContentPadding(FMargin {14.0f, 3.0f})
		.Cursor(EMouseCursor::Hand)
		.ToolTip(PjcWidgets::MakeToolTip(FText::FromString(Button.ToolTip)))
		.IsEnabled_Lambda([IsEnabled]() { return !IsEnabled || IsEnabled(); })
		.OnClicked_Lambda([this, OnClick, Index]() {
			if (OnClick) {
				OnClick();
			}
			else {
				Close(Index);
			}
			return FReply::Handled();
		})
		[
			SNew(STextBlock).Text(FText::FromString(Button.Label)).ColorAndOpacity(bPlain ? FSlateColor::UseForeground() : FSlateColor {FLinearColor::White})
		];
	// clang-format on
}

void SPjcWindow::Close(const int32 Index) {
	Clicked = Index;
	if (const TSharedPtr<SWindow> Owner = FSlateApplication::Get().FindWidgetWindow(AsShared())) Owner->RequestDestroyWindow();
}

FReply SPjcWindow::OnKeyDown(const FGeometry& Geometry, const FKeyEvent& KeyEvent) {
	if (KeyEvent.GetKey() != EKeys::Escape) return SCompoundWidget::OnKeyDown(Geometry, KeyEvent);

	Close(INDEX_NONE);
	return FReply::Handled();
}

void SPjcWindow::Tick(const FGeometry& Geometry, const double Now, const float DeltaTime) {
	SCompoundWidget::Tick(Geometry, Now, DeltaTime);
	// here and not in the click: a picker calls back from inside its own menu
	if (bRebuild && Build) SetView(Build());
	if (bRebuild || bFit) Fit();
	bRebuild = false;
	bFit = false;
}

void SPjcWindow::Fit() {
	const TSharedPtr<SWindow> Owner = FSlateApplication::Get().FindWidgetWindow(AsShared());
	if (!Owner.IsValid()) return;

	const FVector2D Now {GetCachedGeometry().GetLocalSize()};
	const float Needed = FMath::Clamp(static_cast<float>(PjcWidgets::GetContentSize(AsShared()).Y), PjcWindowMinHeight, PjcWindowMaxHeight);
	const bool bByUser = FMath::Abs(static_cast<float>(Now.Y) - FitHeight) > 2.0f;
	const float Height = bByUser ? FMath::Max(Needed, static_cast<float>(Now.Y)) : Needed;
	if (!bByUser) FitHeight = Needed;
	const FVector2D Size {static_cast<float>(Now.X), Height};
	Owner->Resize(SWindow::ComputeWindowSizeForContent(Size) * FSlateApplication::Get().GetApplicationScale() * Owner->GetDPIScaleFactor());
}

void SPjcWindow::Refresh() {
	if (const TSharedPtr<SPjcWindow> Open = PjcWindowOpen.Pin()) Open->bRebuild = true;
}

void SPjcWindow::Cancel() {
	if (const TSharedPtr<SPjcWindow> Open = PjcWindowOpen.Pin()) Open->Close(INDEX_NONE);
}

TSharedRef<SWidget> SPjcWindow::MakeFold(const FString& Text, const FString& Side, const TSharedRef<SWidget>& Inner, bool& bOpen) {
	bool* Open = &bOpen;
	// clang-format off
	return SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight()
		[
			SNew(SButton)
			.ButtonStyle(&PjcShim::GetStyle().GetWidgetStyle<FButtonStyle>(TEXT("NoBorder")))
#if ENGINE_MAJOR_VERSION < 5
			.ForegroundColor(FSlateColor::UseForeground())
#endif
			.ContentPadding(FMargin {0.0f, 3.0f})
			.Cursor(EMouseCursor::Hand)
			.OnClicked_Lambda([Open]() {
				*Open = !*Open;
				if (const TSharedPtr<SPjcWindow> Window = PjcWindowOpen.Pin()) Window->bFit = true;
				return FReply::Handled();
			})
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(FMargin {0.0f, 0.0f, 6.0f, 0.0f})
				[
					SNew(SBox).WidthOverride(12.0f).HeightOverride(12.0f)
					[
						SNew(SImage).ColorAndOpacity(FSlateColor::UseSubduedForeground()).Image_Lambda([Open]() {
							return FPjcStyles::Get().GetBrush(*Open ? "ProjectCleaner.Icon.CaretDown" : "ProjectCleaner.Icon.CaretRight");
						})
					]
				]
				+ SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center)
				[
					SNew(STextBlock).Text(FText::FromString(Text))
				]
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
				[
					SNew(STextBlock).Text(FText::FromString(Side)).ColorAndOpacity(FSlateColor::UseSubduedForeground())
				]
			]
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(FMargin {0.0f, 4.0f, 0.0f, 0.0f})
		[
			SNew(SBox).Visibility_Lambda([Open]() { return *Open ? EVisibility::Visible : EVisibility::Collapsed; })
			[
				Inner
			]
		];
	// clang-format on
}

TSharedRef<SWidget> SPjcWindow::MakeCheck(const FString& Label, const FString& ToolTip, bool& Value) {
	bool* Now = &Value;
	// clang-format off
	return SNew(SCheckBox)
		.Style(&PjcShim::GetCheckBoxStyle())
		.Cursor(EMouseCursor::Hand)
		.ToolTip(PjcWidgets::MakeToolTip(FText::FromString(ToolTip)))
		.IsChecked_Lambda([Now]() { return *Now ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
		.OnCheckStateChanged_Lambda([Now](const ECheckBoxState State) {
			*Now = State == ECheckBoxState::Checked;
			Refresh();
		})
		[
			SNew(STextBlock).Text(FText::FromString(Label))
		];
	// clang-format on
}

TSharedRef<SWidget> SPjcWindow::MakeChoice(const FString& Label, const FString& ToolTip, int32& Choice, const int32 Index) {
	int32* Now = &Choice;
	// clang-format off
	return SNew(SCheckBox)
		.Style(&FCoreStyle::Get().GetWidgetStyle<FCheckBoxStyle>("RadioButton"))
		.Cursor(EMouseCursor::Hand)
		.ToolTip(PjcWidgets::MakeToolTip(FText::FromString(ToolTip)))
		.IsChecked_Lambda([Now, Index]() { return *Now == Index ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
		.OnCheckStateChanged_Lambda([Now, Index](const ECheckBoxState) {
			*Now = Index;
			Refresh();
		})
		[
			SNew(STextBlock).Text(FText::FromString(Label))
		];
	// clang-format on
}

int32 SPjcWindow::Show(const FPjcWindowView& View) {
	return ShowLive([View]() {
		return View;
	});
}

int32 SPjcWindow::ShowLive(const TFunction<FPjcWindowView()>& Build) {
	const FPjcWindowView View = Build();
	const TSharedRef<SPjcWindow> Content = SNew(SPjcWindow).View(View);
	Content->Build = Build;
	const FVector2D Desired = PjcWidgets::GetContentSize(Content);
	const FVector2D Size {
	  FMath::Max(View.Width, static_cast<float>(Desired.X)),
	  FMath::Clamp(static_cast<float>(Desired.Y), PjcWindowMinHeight, PjcWindowMaxHeight),
	};
	// clang-format off
	const TSharedRef<SWindow> Shown = SNew(SWindow)
		.Title(FText::FromString(View.Title))
		.ClientSize(Size)
		.MinWidth(PjcWindowMinWidth)
		.MinHeight(PjcWindowMinHeight)
		.SupportsMaximize(false)
		.SupportsMinimize(false)
		.SizingRule(ESizingRule::UserSized);
	// clang-format on
	Shown->SetContent(Content);
	Shown->SetWidgetToFocusOnActivate(Content);
	Content->FitHeight = Size.Y;

	const TWeakPtr<SPjcWindow> Before = PjcWindowOpen;
	PjcWindowOpen = Content;
	PjcWidgets::ShowModal(Shown);
	PjcWindowOpen = Before;
	return Content->Clicked;
}

void SPjcRowList::Construct(const FArguments& InArgs) {
	bool bDetails = false;
	for (const auto& Row : InArgs._Rows) {
		Rows.Add(MakeShared<FPjcWindowRow>(Row));
		bDetails |= !Row.Detail.IsEmpty();
	}
	RowHeight = bDetails ? 42.0f : 26.0f;
	const float Height = FMath::Clamp(Rows.Num(), 1, InArgs._NumVisible) * RowHeight + 2.0f;
	// clang-format off
	ChildSlot
	[
		SNew(SBox).MinDesiredHeight(Height).MaxDesiredHeight(Height)
		[
			SNew(SBorder).BorderImage(PjcShim::GetBrush(TEXT("ToolPanel.DarkGroupBorder"))).Padding(1.0f)
			[
				SNew(SListView<FRowPtr>)
				.ListItemsSource(&Rows)
				.SelectionMode(ESelectionMode::None)
				.OnGenerateRow(this, &SPjcRowList::MakeRow)
			]
		]
	];
	// clang-format on
}

TSharedRef<ITableRow> SPjcRowList::MakeRow(FRowPtr Row, const TSharedRef<STableViewBase>& Owner) const {
	const TSharedRef<SVerticalBox> Lines = SNew(SVerticalBox);
	// clang-format off
	Lines->AddSlot().AutoHeight()
	[
		SNew(SPjcFitText).Text(Row->Name)
	];
	if (!Row->Detail.IsEmpty()) {
		Lines->AddSlot().AutoHeight().Padding(FMargin {0.0f, 2.0f, 0.0f, 0.0f})
		[
			SNew(SPjcFitText).Text(Row->Detail).Font(FCoreStyle::GetDefaultFontStyle("Regular", 8)).ColorAndOpacity(PjcWindowColor(Row->DetailColor))
		];
	}
	TSharedRef<SWidget> Right = SNew(STextBlock).Text(FText::FromString(Row->Side)).ColorAndOpacity(FSlateColor::UseSubduedForeground());
	if (Row->OnButton) {
		const TFunction<void()> OnButton = Row->OnButton;
		Right = SNew(SButton)
#if ENGINE_MAJOR_VERSION < 5
			.ButtonStyle(&PjcShim::GetButtonStyle427(false))
			.ForegroundColor(FSlateColor::UseForeground())
#endif
			.ContentPadding(FMargin {10.0f, 2.0f})
			.Cursor(EMouseCursor::Hand)
			.OnClicked_Lambda([OnButton]() {
				OnButton();
				return FReply::Handled();
			})
			[
				SNew(STextBlock).Text(FText::FromString(Row->Button))
			];
	}
	return SNew(STableRow<FRowPtr>, Owner)
		.Style(&FPjcStyles::Get().GetWidgetStyle<FTableRowStyle>("ProjectCleaner.TableRow"))
		[
			SNew(SBox).HeightOverride(RowHeight).ToolTip(PjcWidgets::MakeToolTip(Row->Name, Row->Detail, Row->ToolTip))
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center).Padding(FMargin {10.0f, 0.0f})
				[
					Lines
				]
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(FMargin {0.0f, 0.0f, 12.0f, 0.0f})
				[
					Right
				]
			]
		];
	// clang-format on
}

TArray<FAssetData> SPjcAssetList::FindAssets(const TArray<FName>& Packages) {
	TArray<FAssetData> Assets;
	for (const FName Package : Packages) {
		TArray<FAssetData> InPackage;
		UPjcSubsystem::GetModuleAssetRegistry().Get().GetAssetsByPackageName(Package, InPackage, true);
		if (InPackage.Num() > 0) Assets.Add(InPackage[0]);
	}
	return Assets;
}

void SPjcAssetList::Construct(const FArguments& InArgs) {
	Pool = PjcWidgets::MakeThumbnailPool();
	bCanOpen = InArgs._CanOpen;
	for (int32 Index = 0; Index < InArgs._Assets.Num(); ++Index) {
		const FItemPtr Item = MakeShared<FItem>();
		Item->Asset = InArgs._Assets[Index];
		Item->Size = UPjcSubsystem::GetAssetSize(Item->Asset);
		if (InArgs._Why.IsValidIndex(Index)) Item->Why = InArgs._Why[Index];
		Items.Add(Item);
	}
	Items.Sort([](const FItemPtr& A, const FItemPtr& B) {
		return A->Size > B->Size;
	});
	Shown = Items;

	const float Height = FMath::Clamp(Items.Num(), 1, InArgs._NumVisible) * PjcAssetListRow + 2.0f;
	const TSharedRef<SVerticalBox> Rows = SNew(SVerticalBox);
	// clang-format off
	if (Items.Num() > PjcAssetListSearch) {
		Rows->AddSlot().AutoHeight().Padding(FMargin {0.0f, 0.0f, 0.0f, 6.0f})
		[
			SNew(SSearchBox)
			.Style(&PjcShim::GetSearchBoxStyle())
			.HintText(FText::FromString(FString::Printf(TEXT("Search %s assets"), *PjcFormat::Count(Items.Num()))))
			.OnTextChanged(this, &SPjcAssetList::OnSearchChanged)
		];
	}
	Rows->AddSlot().FillHeight(1.0f)
	[
		SNew(SBox).MinDesiredHeight(Height).MaxDesiredHeight(Height)
		[
			SNew(SBorder).BorderImage(PjcShim::GetBrush(TEXT("ToolPanel.DarkGroupBorder"))).Padding(1.0f)
			[
				SAssignNew(List, SListView<FItemPtr>)
				.ListItemsSource(&Shown)
				.SelectionMode(ESelectionMode::None)
				.OnGenerateRow(this, &SPjcAssetList::MakeRow)
			]
		]
	];
	ChildSlot
	[
		Rows
	];
	// clang-format on
}

void SPjcAssetList::OnSearchChanged(const FText& Text) {
	const FString Search = Text.ToString().TrimStartAndEnd();
	Shown = Items.FilterByPredicate([&Search](const FItemPtr& Item) {
		return Search.IsEmpty() || Item->Asset.PackageName.ToString().Contains(Search);
	});
	List->RequestListRefresh();
}

void SPjcAssetList::Tick(const FGeometry& Geometry, const double Now, const float DeltaTime) {
	SCompoundWidget::Tick(Geometry, Now, DeltaTime);
	// the engine loads previews in the tick of the editor, which stops while a modal window is open. It also finishes loaded
	// textures there, and a texture that is not finished has a black preview
	PjcShim::TickAssetCompilation();
	PjcShim::TickThumbnails(*Pool, DeltaTime);
}

TSharedRef<SWidget> SPjcAssetList::MakeOpenButton(const FItemPtr& Item) {
	const FSoftObjectPath Path {PjcShim::GetObjectPathString(Item->Asset)};
	// clang-format off
	return SNew(SButton)
#if ENGINE_MAJOR_VERSION < 5
		.ButtonStyle(&PjcShim::GetButtonStyle427(false))
		.ForegroundColor(FSlateColor::UseForeground())
#endif
		.ContentPadding(FMargin {10.0f, 2.0f})
		.Cursor(EMouseCursor::Hand)
		.ToolTip(PjcWidgets::MakeToolTip(FText::FromString(TEXT("Closes this window and opens the asset"))))
		.OnClicked_Lambda([this, Path]() {
			if (const TSharedPtr<SWindow> Owner = FSlateApplication::Get().FindWidgetWindow(AsShared())) Owner->RequestDestroyWindow();
			// an asset editor cannot open behind a modal window
			if (GEditor) {
				GEditor->GetTimerManager()->SetTimerForNextTick([Path]() {
					if (UObject* Asset = Path.TryLoad()) GEditor->GetEditorSubsystem<UAssetEditorSubsystem>()->OpenEditorForAsset(Asset);
				});
			}
			return FReply::Handled();
		})
		[
			SNew(STextBlock).Text(FText::FromString(TEXT("Open")))
		];
	// clang-format on
}

TSharedRef<ITableRow> SPjcAssetList::MakeRow(FItemPtr Item, const TSharedRef<STableViewBase>& Owner) {
	const PjcWidgets::FAssetType& Type = PjcWidgets::GetAssetType(Item->Asset);
	const FSlateColor Muted = FSlateColor::UseSubduedForeground();
	const FString Name = Item->Asset.AssetName.ToString();
	const FString Folder = Item->Asset.PackagePath.ToString().Mid(1);
	const bool bWhy = !Item->Why.IsEmpty();
	// clang-format off
	return SNew(STableRow<FItemPtr>, Owner)
		.Style(&FPjcStyles::Get().GetWidgetStyle<FTableRowStyle>("ProjectCleaner.TableRow"))
		[
			SNew(SBox)
			.HeightOverride(PjcAssetListRow)
			.ToolTip(PjcWidgets::MakeToolTip(Name, Item->Asset.PackageName.ToString(), Item->Why))
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(FMargin {6.0f, 0.0f, 10.0f, 0.0f})
				[
					SNew(SBox).WidthOverride(PjcAssetListPreview).HeightOverride(PjcAssetListPreview)
					[
						PjcWidgets::MakeThumbnail(Item->Asset, Pool)
					]
				]
				+ SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center)
				[
					SNew(SVerticalBox)
					+ SVerticalBox::Slot().AutoHeight()
					[
						SNew(SPjcFitText).Text(Name)
					]
					+ SVerticalBox::Slot().AutoHeight().Padding(FMargin {0.0f, 2.0f, 0.0f, 0.0f})
					[
						SNew(SPjcFitText)
						.Text(bWhy ? Item->Why : Folder)
						.Font(FCoreStyle::GetDefaultFontStyle("Regular", 8))
						.ColorAndOpacity(bWhy ? FSlateColor {PjcWindowColor(TEXT("Yellow"))} : Muted)
						.TrimStart(!bWhy)
					]
				]
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(FMargin {10.0f, 0.0f})
				[
					SNew(STextBlock).Text(FText::FromString(Type.Label)).ColorAndOpacity(Muted)
				]
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(FMargin {0.0f, 0.0f, 12.0f, 0.0f})
				[
					bCanOpen ? MakeOpenButton(Item) : SNew(SBox).MinDesiredWidth(66.0f).HAlign(HAlign_Right)
					[
						SNew(STextBlock).Text(FText::FromString(PjcFormat::Size(Item->Size))).Font(PjcWidgets::GetFontMono(9))
					]
				]
			]
		];
	// clang-format on
}
