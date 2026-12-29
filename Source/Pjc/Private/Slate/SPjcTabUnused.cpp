// Copyright Ashot Barkhudaryan. All Rights Reserved.

#include "Slate/SPjcTabUnused.h"
#include "Slate/PjcActions.h"
#include "Slate/PjcTabs.h"
#include "Slate/PjcWidgets.h"
#include "Slate/SPjcClassBar.h"
#include "AssetThumbnail.h"
#include "Slate/SPjcScanBar.h"
#include "Slate/SPjcSizeMap.h"
#include "Slate/SPjcTabIssues.h"
#include "Slate/SPjcOverviewPanel.h"
#include "Slate/SPjcToolFrame.h"
#include "PjcFormat.h"
#include "PjcSettings.h"
#include "PjcShim.h"
#include "PjcStyles.h"
#include "PjcSubsystem.h"
// Engine Headers
#include "ContentBrowserModule.h"
#include "IContentBrowserSingleton.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Input/DragAndDrop.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "HAL/PlatformProcess.h"
#include "SourceCodeNavigation.h"
#include "Styling/CoreStyle.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Input/SHyperlink.h"
#include "Widgets/Input/SMenuAnchor.h"
#include "Widgets/Input/SSearchBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SWrapBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Layout/SSplitter.h"
#include "Widgets/SLeafWidget.h"
#include "Widgets/SOverlay.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Views/SExpanderArrow.h"
#include "Widgets/Views/SHeaderRow.h"
#include "Widgets/Views/STableRow.h"
#include "Styling/SlateIconFinder.h"

namespace
{
	// unity builds join files: names unique to this file
	const TCHAR* PjcUnusedSection = TEXT("ProjectCleaner.AssetsUnused");
	const FName PjcUnusedColFolder {TEXT("Folder")};
	const FName PjcUnusedColShare {TEXT("Unused")};
	const FName PjcUnusedColSize {TEXT("Size")};
	const FName PjcUnusedColAssets {TEXT("Assets")};

	// tree indent and the middle of the arrow: where a folder's guide runs
	constexpr float PjcUnusedIndent = 14.0f;
	constexpr float PjcUnusedArrowMiddle = 5.0f;

	// Folder guides (View): a thin line under the arrow of every folder above, down through its subfolders. Drawn by the
	// plugin: the engine's tree wires look different in UE 4.27 and UE5
	class SPjcTreeGuides final : public SLeafWidget
	{
	  public:

		SLATE_BEGIN_ARGS(SPjcTreeGuides) {}
		SLATE_ATTRIBUTE(int32, Depth)
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs) {
			Depth = InArgs._Depth;
		}

		virtual FVector2D ComputeDesiredSize(float) const override {
			return FVector2D {0.0f, 0.0f};
		}

		virtual int32 OnPaint(
			const FPaintArgs&,
			const FGeometry& AllottedGeometry,
			const FSlateRect&,
			FSlateWindowElementList& OutDrawElements,
			int32 LayerId,
			const FWidgetStyle&,
			bool
		) const override {
			const FSlateBrush* Brush = FCoreStyle::Get().GetBrush("WhiteBrush");
			const FLinearColor Color = PjcWidgets::GetColor("ProjectCleaner.Color.Line");
			const FVector2D Size {1.0f, AllottedGeometry.GetLocalSize().Y};
			const int32 Levels = Depth.Get(0);
			for (int32 Level = 0; Level < Levels; ++Level) {
				const FVector2D Position {PjcUnusedIndent * Level + PjcUnusedArrowMiddle, 0.0f};
				const FPaintGeometry Line = AllottedGeometry.ToPaintGeometry(Size, FSlateLayoutTransform {Position});
				FSlateDrawElement::MakeBox(OutDrawElements, LayerId, Line, Brush, ESlateDrawEffect::None, Color);
			}
			return LayerId;
		}

	  private:

		TAttribute<int32> Depth;
	};

	// Folder tree row: name, share bar of the list, its size, listed / all assets
	class SPjcUnusedFolderRow final : public SMultiColumnTableRow<TSharedPtr<FPjcUnusedFolder>>
	{
	  public:

		SLATE_BEGIN_ARGS(SPjcUnusedFolderRow) {}
		SLATE_ARGUMENT(TSharedPtr<FPjcUnusedFolder>, Folder)
		SLATE_ARGUMENT(EPjcAssetSet, Set)
		SLATE_ATTRIBUTE(FText, HighlightText)
		SLATE_ATTRIBUTE(bool, ShowGuides)
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs, const TSharedRef<STableViewBase>& InTable) {
			Folder = InArgs._Folder;
			Set = InArgs._Set;
			HighlightText = InArgs._HighlightText;
			ShowGuides = InArgs._ShowGuides;
			SMultiColumnTableRow::FArguments RowArgs;
#if ENGINE_MAJOR_VERSION < 5
			RowArgs.Style(&PjcShim::GetRowStyle427());
#endif
			// no gap between rows: the folder guides run through (the name column keeps the row height)
			SMultiColumnTableRow::Construct(RowArgs.Padding(FMargin {0.0f}), InTable);
		}

		virtual TSharedRef<SWidget> GenerateWidgetForColumn(const FName& Column) override {
			const FSlateColor Muted = FSlateColor::UseSubduedForeground();
			const bool bAnyListed = Folder->Listed.Num > 0;

			if (Column == PjcUnusedColFolder) {
				// folder icon: gold, red when all of it is unused, gray when empty
				const bool bAllUnused = Set == EPjcAssetSet::Unused && Folder->IsAllListed();
				const FName Tint
					= Folder->bEmpty ? "ProjectCleaner.Color.Muted" : (bAllUnused ? "ProjectCleaner.Color.Red" : "ProjectCleaner.Color.FolderTint");
				FString ToolTip = Folder->Path;
				if (Folder->bEmpty) {
					ToolTip += TEXT("\nNo assets or files in it. Clean project deletes it.");
				}
				else if (bAllUnused) {
					ToolTip += TEXT("\nAll assets are unused. Clean project deletes the whole folder.");
				}
				// clang-format off
				const TSharedRef<SHorizontalBox> NameBox = SNew(SHorizontalBox)
					.Clipping(EWidgetClipping::ClipToBounds)
					.ToolTip(PjcWidgets::MakeToolTip(FText::FromString(ToolTip)));
				NameBox->AddSlot().AutoWidth().VAlign(VAlign_Center)
				[
					SNew(SExpanderArrow, SharedThis(this)).StyleSet(&FPjcStyles::Get()).IndentAmount(PjcUnusedIndent).ShouldDrawWires(false)
				];
				NameBox->AddSlot().AutoWidth().VAlign(VAlign_Center).Padding(FMargin {0.0f, 0.0f, 5.0f, 0.0f})
				[
					SNew(SImage)
					.Image_Lambda([this]() {
						return FPjcStyles::Get().GetBrush(IsItemExpanded() ? "ProjectCleaner.Icon.FolderOpen" : "ProjectCleaner.Icon.Folder");
					})
					.ColorAndOpacity(PjcWidgets::GetColor(Tint))
				];
				NameBox->AddSlot().AutoWidth().VAlign(VAlign_Center)
				[
					SNew(STextBlock).Text(FText::FromString(Folder->IsRoot() ? Folder->Path.Mid(1) : Folder->Name)).HighlightText(HighlightText)
				];
				return SNew(SOverlay)
					+ SOverlay::Slot()
					[
						SNew(SPjcTreeGuides)
						.Visibility_Lambda([this]() { return ShowGuides.Get(true) ? EVisibility::HitTestInvisible : EVisibility::Collapsed; })
						.Depth_Lambda([this]() { return GetIndentLevel(); })
					]
					+ SOverlay::Slot()
					[
						SNew(SBox).Padding(FMargin {0.0f, 1.0f})
						[
							NameBox
						]
					];
				// clang-format on
			}

			if (Column == PjcUnusedColShare) {
				PjcWidgets::FBarSegment Segment;
				Segment.Value = static_cast<double>(Folder->Listed.Size);
				Segment.Color = PjcWidgets::GetSetColors(Set).Bar;

				// clang-format off
				return SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center).Padding(FMargin {6.0f, 0.0f, 4.0f, 0.0f})
					[
						PjcWidgets::MakeBar({Segment}, 6.0f, static_cast<double>(Folder->All.Size))
					]
					+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
					[
						SNew(SBox).WidthOverride(34.0f)
						[
							SNew(STextBlock)
							.Text(FText::FromString(bAnyListed ? PjcFormat::Percent(Folder->Listed.Size, Folder->All.Size) : FString {}))
							.Font(PjcWidgets::GetFontMono(8))
							.ColorAndOpacity(Muted)
							.Justification(ETextJustify::Right)
						]
					];
				// clang-format on
			}

			if (Column == PjcUnusedColSize) {
				// clang-format off
				return SNew(SBox).HAlign(HAlign_Right).VAlign(VAlign_Center).Padding(FMargin {0.0f, 0.0f, 8.0f, 0.0f})
					[
						SNew(STextBlock)
						.Text(FText::FromString(bAnyListed ? PjcFormat::Size(Folder->Listed.Size) : TEXT("\u2014")))
						.Font(PjcWidgets::GetFontMono(9))
						.ColorAndOpacity(bAnyListed ? FSlateColor::UseForeground() : Muted)
					];
				// clang-format on
			}

			if (Column == PjcUnusedColAssets) {
				const FString AllText = PjcFormat::Count(Folder->All.Num);
				const FString Text = bAnyListed ? PjcFormat::Count(Folder->Listed.Num) + TEXT(" / ") + AllText : AllText;
				// clang-format off
				return SNew(SBox).HAlign(HAlign_Right).VAlign(VAlign_Center).Padding(FMargin {0.0f, 0.0f, 8.0f, 0.0f})
					[
						SNew(STextBlock).Text(FText::FromString(Text)).Font(PjcWidgets::GetFontMono(9)).ColorAndOpacity(Muted)
					];
				// clang-format on
			}

			return SNullWidget::NullWidget;
		}

	  private:

		TSharedPtr<FPjcUnusedFolder> Folder;
		EPjcAssetSet Set = EPjcAssetSet::Unused;
		TAttribute<FText> HighlightText;
		TAttribute<bool> ShowGuides;
	};

	const FName PjcUnusedColName {TEXT("Name")};
	const FName PjcUnusedColReason {TEXT("Reason")};
	const FName PjcUnusedColClass {TEXT("Class")};
	const FName PjcUnusedColAssetSize {TEXT("AssetSize")};
	const FName PjcUnusedColPath {TEXT("Path")};
	// Source & config rows: where the asset is named
	const FName PjcUnusedColNamedIn {TEXT("NamedIn")};
	const FName PjcUnusedColCheck {TEXT("Check")};
	const FName PjcUnusedColLine {TEXT("Line")};

	// grid tiles: the width of each size, and what is under the square thumbnail (strip, name on two lines, class and size)
	const float PjcUnusedTileWidths[] = {84.0f, 112.0f, 148.0f, 200.0f};
	const TCHAR* PjcUnusedTileNames[] = {TEXT("Small tiles"), TEXT("Medium tiles"), TEXT("Large tiles"), TEXT("Huge tiles")};
	// a list narrower than this needs the width of its filters
	constexpr float PjcUnusedNarrowPane = 760.0f;
	constexpr float PjcUnusedTileText = 62.0f;
	constexpr float PjcUnusedTileGap = 8.0f;
	// room the grid's scrollbar takes from the line
	constexpr float PjcUnusedTileScrollbar = 18.0f;

	// Opens a file of the project at a line: in the code editor, or the program the system opens it with
	void PjcUnusedOpenFile(const FString& File, const int32 Line) {
		const FString Path = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir() / File);
		if (!FPaths::FileExists(Path)) return;
		if (FSourceCodeNavigation::OpenSourceFile(Path, FMath::Max(Line, 1), 0)) return;

		FPlatformProcess::LaunchFileInDefaultExternalApplication(*Path);
	}

	// A column header being dragged to another place
	class FPjcColumnDrag final : public FDragDropOperation
	{
	  public:

		DRAG_DROP_OPERATOR_TYPE(FPjcColumnDrag, FDragDropOperation)

		FName Column;
		FString Label;

		static TSharedRef<FPjcColumnDrag> New(const FName InColumn, const FString& InLabel) {
			const TSharedRef<FPjcColumnDrag> Operation = MakeShared<FPjcColumnDrag>();
			Operation->Column = InColumn;
			Operation->Label = InLabel;
			Operation->Construct();
			return Operation;
		}

		virtual TSharedPtr<SWidget> GetDefaultDecorator() const override {
			// clang-format off
			return SNew(SBorder).BorderImage(PjcShim::GetBrush(TEXT("Menu.Background"))).Padding(FMargin {8.0f, 3.0f})
				[
					SNew(STextBlock).Text(FText::FromString(Label))
				];
			// clang-format on
		}
	};

	DECLARE_DELEGATE_TwoParams(FPjcOnColumnMoved, const FName /* Column */, const FName /* Before */);

	// Header label: a click sorts, a drag onto another header moves the column there
	class SPjcColumnLabel final : public SCompoundWidget
	{
	  public:

		SLATE_BEGIN_ARGS(SPjcColumnLabel) {}
		SLATE_ARGUMENT(FName, Column)
		SLATE_ARGUMENT(FString, Label)
		SLATE_ARGUMENT(EHorizontalAlignment, HAlign)
		SLATE_EVENT(FPjcOnColumnMoved, OnMoved)
		SLATE_EVENT(FSimpleDelegate, OnClicked)
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs) {
			Column = InArgs._Column;
			Label = InArgs._Label;
			OnMoved = InArgs._OnMoved;
			OnClicked = InArgs._OnClicked;
			// clang-format off
			ChildSlot
			.HAlign(InArgs._HAlign)
			[
				SNew(SBorder)
				.BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush"))
				.BorderBackgroundColor_Lambda([this]() { return bDropTarget ? FLinearColor {1.0f, 1.0f, 1.0f, 0.12f} : FLinearColor::Transparent; })
				.Padding(FMargin {0.0f})
				[
					SNew(STextBlock).Text(FText::FromString(Label))
				]
			];
			// clang-format on
		}

		virtual FReply OnMouseButtonDown(const FGeometry& Geometry, const FPointerEvent& Event) override {
			if (Event.GetEffectingButton() != EKeys::LeftMouseButton) return FReply::Unhandled();

			return FReply::Handled().DetectDrag(SharedThis(this), EKeys::LeftMouseButton);
		}

		virtual FReply OnMouseButtonUp(const FGeometry& Geometry, const FPointerEvent& Event) override {
			if (Event.GetEffectingButton() != EKeys::LeftMouseButton) return FReply::Unhandled();

			OnClicked.ExecuteIfBound();
			return FReply::Handled();
		}

		virtual FReply OnDragDetected(const FGeometry& Geometry, const FPointerEvent& Event) override {
			return FReply::Handled().BeginDragDrop(FPjcColumnDrag::New(Column, Label));
		}

		virtual void OnDragEnter(const FGeometry& Geometry, const FDragDropEvent& Event) override {
			const TSharedPtr<FPjcColumnDrag> Drag = Event.GetOperationAs<FPjcColumnDrag>();
			bDropTarget = Drag.IsValid() && Drag->Column != Column;
		}

		virtual void OnDragLeave(const FDragDropEvent& Event) override {
			bDropTarget = false;
		}

		virtual FReply OnDrop(const FGeometry& Geometry, const FDragDropEvent& Event) override {
			bDropTarget = false;
			const TSharedPtr<FPjcColumnDrag> Drag = Event.GetOperationAs<FPjcColumnDrag>();
			if (!Drag.IsValid() || Drag->Column == Column) return FReply::Unhandled();

			OnMoved.ExecuteIfBound(Drag->Column, Column);
			return FReply::Handled();
		}

	  private:

		FName Column;
		FString Label;
		FPjcOnColumnMoved OnMoved;
		FSimpleDelegate OnClicked;
		bool bDropTarget = false;
	};

	// Asset row: type color and icon, name with tags, reason, class, size, folder
	class SPjcUnusedAssetRow final : public SMultiColumnTableRow<TSharedPtr<FPjcUnusedAssetRow>>
	{
	  public:

		SLATE_BEGIN_ARGS(SPjcUnusedAssetRow) {}
		SLATE_ARGUMENT(TSharedPtr<FPjcUnusedAssetRow>, Row)
		SLATE_ATTRIBUTE(FText, HighlightText)
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs, const TSharedRef<STableViewBase>& InTable) {
			Row = InArgs._Row;
			HighlightText = InArgs._HighlightText;
			SMultiColumnTableRow::FArguments RowArgs;
#if ENGINE_MAJOR_VERSION < 5
			RowArgs.Style(&PjcShim::GetRowStyle427());
#endif
			SMultiColumnTableRow::Construct(RowArgs.Padding(FMargin {0.0f, 1.0f}), InTable);
		}

		virtual TSharedRef<SWidget> GenerateWidgetForColumn(const FName& Column) override {
			const FSlateColor Muted = FSlateColor::UseSubduedForeground();

			if (Column == PjcUnusedColCheck) {
				// a click adds the row to the selection or takes it off, the others stay
				// clang-format off
				return SNew(SBox).HAlign(HAlign_Center).VAlign(VAlign_Center)
					[
						SNew(SCheckBox)
						.Style(&PjcShim::GetCheckBoxStyle())
						.IsChecked_Lambda([this]() { return IsSelected() ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
						.OnCheckStateChanged_Lambda([this](ECheckBoxState) {
							const TSharedPtr<ITypedTableView<TSharedPtr<FPjcUnusedAssetRow>>> Table = OwnerTablePtr.Pin();
							if (!Table.IsValid()) return;
							Table->Private_SetItemSelection(Row, !IsSelected(), true);
							Table->Private_SignalSelectionChanged(ESelectInfo::OnMouseClick);
						})
					];
				// clang-format on
			}

			if (Column == PjcUnusedColName) {
				const TSharedRef<SHorizontalBox> NameBox = SNew(SHorizontalBox).Clipping(EWidgetClipping::ClipToBounds);
				// clang-format off
				NameBox->AddSlot().AutoWidth().VAlign(VAlign_Center).Padding(FMargin {4.0f, 0.0f, 6.0f, 0.0f})
				[
					SNew(SBox).WidthOverride(3.0f).HeightOverride(16.0f)
					[
						SNew(SImage).Image(FCoreStyle::Get().GetBrush("WhiteBrush")).ColorAndOpacity(Row->Color)
					]
				];
				NameBox->AddSlot().AutoWidth().VAlign(VAlign_Center).Padding(FMargin {0.0f, 0.0f, 6.0f, 0.0f})
				[
					SNew(SBox).WidthOverride(16.0f).HeightOverride(16.0f)
					[
						SNew(SImage).Image(Row->Icon)
					]
				];
				NameBox->AddSlot().FillWidth(1.0f).VAlign(VAlign_Center)
				[
					SNew(STextBlock).Text(FText::FromString(Row->Name)).HighlightText(HighlightText)
				];
				// clang-format on
				if (Row->bLabel) {
					// clang-format off
					NameBox->AddSlot().AutoWidth().VAlign(VAlign_Center).Padding(FMargin {6.0f, 0.0f, 4.0f, 0.0f})
					[
						SNew(SBorder)
						.BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush"))
						.BorderBackgroundColor(PjcWidgets::GetColor("ProjectCleaner.Color.ReviewQuiet"))
						.Padding(FMargin {4.0f, 0.0f})
						.ToolTip(PjcWidgets::MakeToolTip(FText::FromString(
							TEXT("Its folder has a Primary Asset Label, but the cook rule does not package it. Used only when referenced")
						)))
						[
							SNew(STextBlock)
							.Text(FText::FromString(TEXT("LABEL")))
							.Font(PjcWidgets::GetFontMono(7))
							.ColorAndOpacity(PjcWidgets::GetColor("ProjectCleaner.Color.Yellow"))
						]
					];
					// clang-format on
				}
				return NameBox;
			}

			if (Column == PjcUnusedColClass) {
				// clang-format off
				return SNew(SBox).VAlign(VAlign_Center).ToolTip(PjcWidgets::MakeToolTip(FText::FromName(Row->ClassName)))
					[
						SNew(STextBlock).Text(FText::FromString(Row->ClassLabel)).ColorAndOpacity(Muted)
					];
				// clang-format on
			}

			if (Column == PjcUnusedColAssetSize) {
				// clang-format off
				return SNew(SBox).HAlign(HAlign_Right).VAlign(VAlign_Center).Padding(FMargin {0.0f, 0.0f, 8.0f, 0.0f})
					[
						SNew(STextBlock).Text(FText::FromString(PjcFormat::Size(Row->Size))).Font(PjcWidgets::GetFontMono(9))
					];
				// clang-format on
			}

			if (Column == PjcUnusedColPath) {
				// clang-format off
				return SNew(SBox).VAlign(VAlign_Center)
					[
						SNew(STextBlock).Text(FText::FromString(Row->Folder.IsEmpty() ? TEXT("\u00B7") : Row->Folder)).ColorAndOpacity(Muted)
					];
				// clang-format on
			}

			if (Column == PjcUnusedColNamedIn) {
				const FString File = Row->RefFile;
				const int32 Line = Row->RefLine;
				const bool bFile = Line > 0;
				const FString Tip = bFile ? FString::Printf(TEXT("%s, line %d\nClick to open it at the line"), *File, Line) : File;
				// clang-format off
				return SNew(SBox).VAlign(VAlign_Center).Padding(FMargin {0.0f, 0.0f, 8.0f, 0.0f}).Clipping(EWidgetClipping::ClipToBounds)
					[
						SNew(SButton)
						.ButtonStyle(&PjcShim::GetStyle().GetWidgetStyle<FButtonStyle>(TEXT("NoBorder")))
#if ENGINE_MAJOR_VERSION < 5
						.ForegroundColor(FSlateColor::UseForeground())
#endif
						.ContentPadding(FMargin {0.0f})
						.IsEnabled(bFile)
						.ToolTip(PjcWidgets::MakeToolTip(FText::FromString(Tip)))
						.Cursor(bFile ? EMouseCursor::Hand : EMouseCursor::Default)
						.OnClicked_Lambda([File, Line]() {
							PjcUnusedOpenFile(File, Line);
							return FReply::Handled();
						})
						[
							SNew(STextBlock)
							.Text(FText::FromString(File))
							.HighlightText(HighlightText)
							.ColorAndOpacity(bFile ? FSlateColor {PjcWidgets::GetColor("ProjectCleaner.Color.Link")} : Muted)
						]
					];
				// clang-format on
			}

			if (Column == PjcUnusedColLine) {
				// clang-format off
				return SNew(SBox).HAlign(HAlign_Right).VAlign(VAlign_Center).Padding(FMargin {0.0f, 0.0f, 8.0f, 0.0f})
					[
						SNew(STextBlock).Text(FText::FromString(Row->RefLine > 0 ? FString::FromInt(Row->RefLine) : TEXT("\u2014"))).Font(PjcWidgets::GetFontMono(9)).ColorAndOpacity(Muted)
					];
				// clang-format on
			}

			if (Column == PjcUnusedColReason) {
				const FSlateColor ReasonColor = Row->bReasonWarn ? FSlateColor {PjcWidgets::GetColor("ProjectCleaner.Color.Yellow")} : Muted;
				// clang-format off
				return SNew(SBox)
					.VAlign(VAlign_Center)
					.Padding(FMargin {0.0f, 0.0f, 8.0f, 0.0f})
					.ToolTip(PjcWidgets::MakeToolTip(FText::FromString(Row->ReasonTip)))
					[
						SNew(STextBlock).Text(FText::FromString(Row->Reason)).ColorAndOpacity(ReasonColor)
					];
				// clang-format on
			}

			return SNullWidget::NullWidget;
		}

	  private:

		TSharedPtr<FPjcUnusedAssetRow> Row;
		TAttribute<FText> HighlightText;
	};
}	// namespace

void SPjcTabUnused::Construct(const FArguments& InArgs) {
	TabManager = InArgs._TabManager;
	ScanFinishedHandle = UPjcSubsystem::OnScanFinished().AddSP(this, &SPjcTabUnused::OnScanFinished);

	if (GConfig) {
		FString SortColumn;
		bool bSortDescending = true;
		GConfig->GetBool(PjcUnusedSection, TEXT("OnlyFoldersWithUnused"), bOnlyUnused, GEditorPerProjectIni);
		GConfig->GetBool(PjcUnusedSection, TEXT("FolderGuides"), bFolderGuides, GEditorPerProjectIni);
		if (GConfig->GetString(PjcUnusedSection, TEXT("FolderSort"), SortColumn, GEditorPerProjectIni) && !SortColumn.IsEmpty()) {
			FolderSortColumn = FName {*SortColumn};
		}
		if (GConfig->GetBool(PjcUnusedSection, TEXT("FolderSortDescending"), bSortDescending, GEditorPerProjectIni)) {
			FolderSortMode = bSortDescending ? EColumnSortMode::Descending : EColumnSortMode::Ascending;
		}
		GConfig->GetBool(PjcUnusedSection, TEXT("IncludeSubfolders"), bSubfolders, GEditorPerProjectIni);
		GConfig->GetBool(PjcUnusedSection, TEXT("GridView"), bGridView, GEditorPerProjectIni);
		GConfig->GetInt(PjcUnusedSection, TEXT("TileSize"), TileSize, GEditorPerProjectIni);
		TileSize = FMath::Clamp(TileSize, 0, 3);
		GConfig->GetBool(PjcUnusedSection, TEXT("Thumbnails"), bThumbnails, GEditorPerProjectIni);
		GConfig->GetBool(PjcUnusedSection, TEXT("SizeMapAll"), bMapAll, GEditorPerProjectIni);
		if (GConfig->GetString(PjcUnusedSection, TEXT("AssetSort"), SortColumn, GEditorPerProjectIni) && !SortColumn.IsEmpty()) {
			AssetSortColumn = FName {*SortColumn};
		}
		if (GConfig->GetBool(PjcUnusedSection, TEXT("AssetSortDescending"), bSortDescending, GEditorPerProjectIni)) {
			AssetSortMode = bSortDescending ? EColumnSortMode::Descending : EColumnSortMode::Ascending;
		}
	}

	// the saved column order, when it still has every column once
	ColumnOrder = GetDefaultColumns();
	FString Columns;
	if (GConfig && GConfig->GetString(PjcUnusedSection, TEXT("Columns"), Columns, GEditorPerProjectIni)) {
		TArray<FString> Parts;
		Columns.ParseIntoArray(Parts, TEXT(","));
		TArray<FName> Saved;
		for (const auto& Part : Parts) {
			Saved.AddUnique(FName {*Part});
		}
		const bool bComplete = Saved.Num() == ColumnOrder.Num() && !ColumnOrder.ContainsByPredicate([&Saved](const FName Column) {
			return !Saved.Contains(Column);
		});
		if (bComplete) {
			ColumnOrder = Saved;
		}
	}

	// clang-format off
	ChildSlot
	[
		SNew(SPjcToolFrame).PageName(TEXT("AssetsUnused"))
		.Side()
		[
			SNew(SPjcOverviewPanel)
			.TabManager(TabManager.Pin())
			.OnShowSet_Lambda([this](const EPjcAssetSet InSet, const EPjcUsageReason Reason) {
				ShowSet(InSet, Reason);
			})
			.IsSetShown_Lambda([this](const EPjcAssetSet InSet, const EPjcUsageReason Reason) {
				const bool bReason = Reason == EPjcUsageReason::None ? ReasonFilters.Num() == 0 : ReasonFilters.Num() == 1 && ReasonFilters.Contains(Reason);
				return Set == InSet && bReason;
			})
		]
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight()
			[
				MakeTabsRow()
			]
			+ SVerticalBox::Slot().FillHeight(1.0f)
			[
				SNew(SSplitter)
				.Style(&FPjcStyles::Get().GetWidgetStyle<FSplitterStyle>("ProjectCleaner.Splitter"))
				.PhysicalSplitterHandleSize(12.0f)
				.HitDetectionSplitterHandleSize(12.0f)
				+ SSplitter::Slot().Value(0.3f)
				[
					MakeFolderPane()
				]
				+ SSplitter::Slot().Value(0.7f)
				[
					MakeAssetPane()
				]
			]
		]
	];
	// clang-format on

	OnScanFinished();
}

SPjcTabUnused::~SPjcTabUnused() {
	UPjcSubsystem::OnScanFinished().Remove(ScanFinishedHandle);
}

void SPjcTabUnused::SelectFolder(const FString& Path) {
	const FFolderPtr Folder = Tree.Find(Path);
	if (!Folder.IsValid()) return;

	for (FFolderPtr Parent = Folder->Parent.Pin(); Parent.IsValid(); Parent = Parent->Parent.Pin()) {
		ExpandedFolders.Add(Parent->Path);
		TreeView->SetItemExpansion(Parent, true);
	}
	if (!Path.Equals(SelectedFolder)) {
		SelectedFolder = Path;
		ClassBar->Reset();
		RefreshTree();
		RefreshAssets();
	}
	TreeView->SetSelection(Folder, ESelectInfo::Direct);
	TreeView->RequestScrollIntoView(Folder);
}

void SPjcTabUnused::ShowSet(const EPjcAssetSet InSet, const EPjcUsageReason Reason) {
	// two lists: excluded assets are used ones kept by a rule, assets to review are in Issues
	if (InSet == EPjcAssetSet::Excluded) {
		ShowSet(EPjcAssetSet::Used, EPjcUsageReason::Excluded);
		return;
	}
	if (InSet == EPjcAssetSet::Review) {
		PjcTabs::ShowIssues(TabManager, static_cast<uint8>(EPjcIssueCategory::Review), Reason);
		return;
	}
	if (InSet == Set) {
		ReasonFilters.Reset();
		if (Reason != EPjcUsageReason::None) ReasonFilters.Add(Reason);
		RebuildChips();
		ApplyAssetFilter();
		return;
	}

	Set = InSet;
	ClassBar->Reset();
	ReasonFilters.Reset();
	RebuildTree();
	OnFolderSearchChanged(FText::FromString(FolderSearch));
	RefreshAssets();
	if (Reason != EPjcUsageReason::None) {
		ReasonFilters.Add(Reason);
		RebuildChips();
	}
	ApplyAssetFilter();
}

void SPjcTabUnused::OnScanFinished() {
	const FPjcScanResult& Result = UPjcSubsystem::GetScanResult();
	SetCounts.Reset();
	for (const auto& Asset : Result.Assets) {
		for (const EPjcAssetSet Each : {EPjcAssetSet::Unused, EPjcAssetSet::Used}) {
			SetCounts.FindOrAdd(Each) += FPjcUnusedTree::IsInSet(Result, Asset.PackageName, Each) ? 1 : 0;
		}
	}

	RebuildTree();
	GroupSizes.Reset();

	RefreshTree();
	RefreshAssets();
}

void SPjcTabUnused::RebuildTree() {
	Tree = FPjcUnusedTree::Make(UPjcSubsystem::GetScanResult(), Set);

	// first scan: roots open one level. A tree built before any scan has no roots, so it does not count as the first one
	if (!bExpansionSynced && Tree.Roots.Num() > 0) {
		for (const auto& Root : Tree.Roots) {
			ExpandedFolders.Add(Root->Path);
		}
		bExpansionSynced = true;
	}
	if (!Tree.Find(SelectedFolder).IsValid() && Tree.Roots.Num() > 0) {
		SelectedFolder = Tree.Roots[0]->Path;
	}
}

TSharedRef<SWidget> SPjcTabUnused::MakeTabsRow() {
	// clang-format off
	return SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight()
		[
			SNew(SBox).HeightOverride(36.0f)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth()
				[
					MakeSetSwitch()
				]
				// the folder and what its list holds
				+ SHorizontalBox::Slot().FillWidth(1.0f).HAlign(HAlign_Right).VAlign(VAlign_Center).Padding(FMargin {16.0f, 0.0f, 6.0f, 0.0f})
				[
					SNew(SBox).Clipping(EWidgetClipping::ClipToBounds)
					[
						SNew(SHorizontalBox)
						+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
						[
							SNew(STextBlock).Text(this, &SPjcTabUnused::GetWhereText).Font(FPjcStyles::GetFont("Bold", 9))
						]
						+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(FMargin {6.0f, 0.0f, 0.0f, 0.0f})
						[
							SNew(STextBlock).Text_Lambda([this]() { return FText::FromString(ListSummary); }).ColorAndOpacity(FSlateColor::UseSubduedForeground())
						]
					]
				]
			]
		]
		+ SVerticalBox::Slot().AutoHeight()
		[
			SNew(SBox).HeightOverride(1.0f)
			[
				SNew(SImage).Image(FCoreStyle::Get().GetBrush("WhiteBrush")).ColorAndOpacity(PjcWidgets::GetColor("ProjectCleaner.Color.Line"))
			]
		];
	// clang-format on
}

TSharedRef<SWidget> SPjcTabUnused::MakeSetSwitch() {
	const TSharedRef<SHorizontalBox> Switch = SNew(SHorizontalBox);
	const auto AddSet = [this, &Switch](const EPjcAssetSet Each, const FName ColorName, const FName QuietName, const FString& ToolTip) {
		const FLinearColor Color = PjcWidgets::GetColor(ColorName);
		const FLinearColor Quiet = PjcWidgets::GetColor(QuietName);
		// clang-format off
		Switch->AddSlot().AutoWidth().Padding(FMargin {0.0f, 0.0f, 2.0f, 0.0f})
		[
			SNew(SButton)
#if ENGINE_MAJOR_VERSION < 5
			.ForegroundColor(FSlateColor::UseForeground())
#endif
			.ButtonStyle(&PjcShim::GetStyle().GetWidgetStyle<FButtonStyle>(TEXT("NoBorder")))
			.ContentPadding(FMargin {10.0f, 0.0f})
			.VAlign(VAlign_Fill)
			.ToolTip(PjcWidgets::MakeToolTip(PjcWidgets::GetSetLabel(Each), ToolTip))
			.OnClicked_Lambda([this, Each]() {
				ShowSet(Each);
				return FReply::Handled();
			})
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot().FillHeight(1.0f).VAlign(VAlign_Center)
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
					[
						SNew(STextBlock)
						.Text(FText::FromString(PjcWidgets::GetSetLabel(Each)))
						.Font_Lambda([this, Each]() { return FPjcStyles::GetFont(Set == Each ? TEXT("Bold") : TEXT("Regular"), 9); })
						.ColorAndOpacity_Lambda([this, Each]() { return Set == Each ? FSlateColor {FLinearColor::White} : FSlateColor::UseSubduedForeground(); })
					]
					+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(FMargin {7.0f, 0.0f, 0.0f, 0.0f})
					[
						SNew(SBorder)
						.BorderImage(FPjcStyles::Get().GetBrush("ProjectCleaner.Pill"))
						.BorderBackgroundColor_Lambda([this, Each, Quiet]() {
							return FSlateColor {Set == Each ? Quiet : PjcWidgets::GetColor("ProjectCleaner.Color.Track")};
						})
						.Padding(FMargin {6.0f, 1.0f})
						[
							SNew(STextBlock)
							.Text_Lambda([this, Each]() { return FText::FromString(PjcFormat::Count(SetCounts.FindRef(Each))); })
							.Font(PjcWidgets::GetFontMono(8))
							.ColorAndOpacity_Lambda([this, Each, Color]() { return Set == Each ? FSlateColor {Color} : FSlateColor::UseSubduedForeground(); })
						]
					]
				]
				+ SVerticalBox::Slot().AutoHeight()
				[
					SNew(SBox).HeightOverride(2.0f)
					[
						SNew(SImage)
						.Image(FCoreStyle::Get().GetBrush("WhiteBrush"))
						.ColorAndOpacity_Lambda([this, Each, Color]() { return FSlateColor {Set == Each ? Color : FLinearColor::Transparent}; })
					]
				]
			]
		];
		// clang-format on
	};
	AddSet(EPjcAssetSet::Unused, "ProjectCleaner.Color.Red", "ProjectCleaner.Color.DangerQuiet", TEXT("Not used. Clean project deletes them."));
	AddSet(
		EPjcAssetSet::Used,
		"ProjectCleaner.Color.Ok",
		"ProjectCleaner.Color.UsedQuiet",
		TEXT("Used assets with the reason, taken from the first asset of the reference chain. ") TEXT("Includes editor only assets.")
	);
	return Switch;
}

void SPjcTabUnused::MakeRowReason(const FPjcScanResult& Result, FPjcUnusedAssetRow& Row) {
	const FPjcAssetUsage* Usage = Result.Usage.Find(Row.Package);

	if (Set == EPjcAssetSet::Unused && Result.MarkedUnusedRoots.Contains(Row.Package)) {
		Row.Reason = TEXT("Marked unused");
		Row.ReasonTip
			= TEXT("Marked unused by hand. Listed in Issues \u203A Assets to review \u203A Marked unused. ") TEXT("Remove mark returns it to Review");
		return;
	}
	if (Set == EPjcAssetSet::Unused) {
		const FString Only = TEXT("Used only by unused");
		Row.Reason = Row.Group == 0 ? TEXT("Nothing uses it") : (Row.Group > 0 ? Only + TEXT(" \u00B7 +") + PjcFormat::Count(Row.Group) : Only);
		const FString Deleted = TEXT("Deleted with it: ") + PjcFormat::Plural(Row.Group, TEXT("unused asset")) + TEXT(" that reference it");
		Row.ReasonTip = Row.Group == 0 ? TEXT("Nothing references it") : Deleted;
		return;
	}

	// the asset its chain starts at
	FName Root = Row.Package;
	const FPjcAssetUsage* RootUsage = Usage;
	for (int32 NumSteps = 0; RootUsage && RootUsage->Reason == EPjcUsageReason::Dependency && NumSteps < 1024; ++NumSteps) {
		Root = RootUsage->Parent;
		RootUsage = Result.Usage.Find(Root);
	}
	const EPjcUsageReason ChainReason = RootUsage ? RootUsage->Reason : EPjcUsageReason::None;

	// used: named like the Overview rows. Where a chain starts its reason, else what uses it (a Dependency)
	FString Name;
	FString ToolTip;
	FLinearColor Color;
	Row.ReasonKey = FPjcOverview::GetGroupReason(Result, Row.Package);
	SPjcOverviewPanel::GetReasonInfo(Row.ReasonKey, Name, ToolTip, Color);
	Row.ReasonColor = Color;
	if (Usage && Usage->Reason == EPjcUsageReason::Dependency && !Usage->Parent.IsNone()) {
		const FString ParentName = FPackageName::GetShortName(Usage->Parent);
		Row.Reason = TEXT("Used by ") + ParentName;
		Row.ReasonTip = ParentName + TEXT(" uses it");
	}
	else {
		Row.Reason = Name;
		Row.ReasonTip = ToolTip;
	}
	if (Root != Row.Package) {
		Row.ReasonTip += TEXT("\nChain starts at ") + FPackageName::GetShortName(Root);
	}

	// excluded: the rule that keeps it, and what it would be without it
	const FPjcExclusion* Exclusion = Row.ReasonKey == EPjcUsageReason::Excluded ? Result.Excluded.Find(Row.Package) : nullptr;
	if (Exclusion) {
		FString Rule;
		if (Exclusion->Kind == EPjcExclusionKind::Folder) {
			Rule = TEXT("Folder ") + FPaths::GetCleanFilename(Exclusion->Value);
		}
		else if (Exclusion->Kind == EPjcExclusionKind::Class) {
			Rule = TEXT("Class ") + FSoftObjectPath {Exclusion->Value}.GetAssetName();
		}
		else {
			Rule = TEXT("Excluded");
		}
		const TCHAR* Without = Exclusion->bUsedAnyway ? TEXT("used anyway") : TEXT("unused without it");
		const TCHAR* WithoutTip
			= Exclusion->bUsedAnyway ? TEXT("Used even without this rule") : TEXT("Without the rule, Clean project would delete it");
		Row.Reason = Rule + TEXT(" \u00B7 ") + Without;
		Row.ReasonTip = Exclusion->Value + TEXT("\n") + WithoutTip;
		Row.bReasonWarn = !Exclusion->bUsedAnyway;
	}

	// source and config: the file and the line that names it (the asset itself, or the one its chain starts at)
	if ((ChainReason == EPjcUsageReason::Indirect || ChainReason == EPjcUsageReason::EditorSource) && RootUsage && !RootUsage->Detail.IsEmpty()) {
		FString File;
		FString Line;
		if (RootUsage->Detail.Split(TEXT(", line "), &File, &Line, ESearchCase::CaseSensitive, ESearchDir::FromEnd)) {
			if (Root == Row.Package) {
				Row.Reason = FPaths::GetCleanFilename(File) + TEXT(":") + Line;
			}
		}
		Row.ReasonTip += (Root == Row.Package ? TEXT("\nNamed in ") : TEXT("\nFirst asset of the chain is named in ")) + RootUsage->Detail;
	}
}

TSharedRef<SWidget> SPjcTabUnused::MakeViewIcon(const FName Brush) {
	// clang-format off
	return SNew(SBox).WidthOverride(16.0f).HeightOverride(16.0f)
		[
			SNew(SImage).Image(FPjcStyles::Get().GetBrush(Brush)).ColorAndOpacity(FSlateColor::UseForeground())
		];
	// clang-format on
}

TSharedRef<SWidget> SPjcTabUnused::MakeFolderPane() {
	// clang-format off
	SAssignNew(FolderSearchBox, SSearchBox)
	.Style(&PjcShim::GetSearchBoxStyle())
	.HintText(FText::FromString(TEXT("Search folders")))
	.OnTextChanged(this, &SPjcTabUnused::OnFolderSearchChanged);

	const TSharedRef<SHeaderRow> Header = SNew(SHeaderRow)
		+ SHeaderRow::Column(PjcUnusedColFolder)
		.DefaultLabel(FText::FromString(TEXT("Folder")))
		.FillWidth(1.0f)
		.SortMode(this, &SPjcTabUnused::GetFolderSortMode, PjcUnusedColFolder)
		.OnSort(this, &SPjcTabUnused::OnFolderSort)
		+ PjcWidgets::MakeColumn(SHeaderRow::Column(PjcUnusedColShare).DefaultLabel_Lambda([this]() { return FText::FromString(PjcWidgets::GetSetLabel(Set)); }),
			TAttribute<FText>::Create(TAttribute<FText>::FGetter::CreateLambda([this]() { return FText::FromString(TEXT("Share of folder size that is ") + PjcWidgets::GetSetWord(Set)); })))
		.FixedWidth(128.0f)
		.ShouldGenerateWidget_Lambda([this]() { return !bNarrow; })
		.SortMode(this, &SPjcTabUnused::GetFolderSortMode, PjcUnusedColShare)
		.OnSort(this, &SPjcTabUnused::OnFolderSort)
		+ PjcWidgets::MakeColumn(SHeaderRow::Column(PjcUnusedColSize).DefaultLabel(FText::FromString(TEXT("Size"))),
			TAttribute<FText>::Create(TAttribute<FText>::FGetter::CreateLambda([this]() { return FText::FromString(TEXT("Size of assets ") + PjcWidgets::GetSetWord(Set) + TEXT(", including subfolders")); })))
		.FixedWidth(80.0f)
		.HAlignHeader(HAlign_Right)
		.SortMode(this, &SPjcTabUnused::GetFolderSortMode, PjcUnusedColSize)
		.OnSort(this, &SPjcTabUnused::OnFolderSort)
		+ PjcWidgets::MakeColumn(SHeaderRow::Column(PjcUnusedColAssets).DefaultLabel(FText::FromString(TEXT("Assets"))),
			TAttribute<FText>::Create(TAttribute<FText>::FGetter::CreateLambda([this]() { return FText::FromString(TEXT("Assets ") + PjcWidgets::GetSetWord(Set) + TEXT(" / all assets, including subfolders")); })))
		.FixedWidth(100.0f)
		.ShouldGenerateWidget_Lambda([this]() { return !bNarrow; })
		.HAlignHeader(HAlign_Right)
		.SortMode(this, &SPjcTabUnused::GetFolderSortMode, PjcUnusedColAssets)
		.OnSort(this, &SPjcTabUnused::OnFolderSort);

	SAssignNew(TreeView, STreeView<FFolderPtr>)
	.TreeItemsSource(&TreeRoots)
	.SelectionMode(ESelectionMode::Single)
	.HeaderRow(Header)
	.OnGenerateRow(this, &SPjcTabUnused::OnGenerateFolderRow)
	.OnGetChildren(this, &SPjcTabUnused::OnGetFolderChildren)
	.OnSelectionChanged(this, &SPjcTabUnused::OnFolderSelectionChanged)
	.OnExpansionChanged(this, &SPjcTabUnused::OnFolderExpansionChanged)
	.OnContextMenuOpening(this, &SPjcTabUnused::OnFolderContextMenu)
	.OnMouseButtonDoubleClick_Lambda([this](FFolderPtr Folder) {
		if (Folder.IsValid()) {
			TreeView->SetItemExpansion(Folder, !TreeView->IsItemExpanded(Folder));
		}
	});

	return SNew(SBorder).BorderImage(PjcShim::GetBrush(TEXT("ToolPanel.GroupBorder"))).Padding(0.0f)
		[
			SNew(SVerticalBox)
			// one height in both views: the search box and View are hidden in the size map
			+ SVerticalBox::Slot().AutoHeight().Padding(FMargin {8.0f, 6.0f})
			[
				SNew(SBox).HeightOverride(28.0f)
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(FMargin {0.0f, 0.0f, 8.0f, 0.0f})
					[
						SNew(SHorizontalBox)
						+ SHorizontalBox::Slot().AutoWidth()
						[
							SNew(SCheckBox)
							.Style(&PjcShim::GetToggleStyle())
							.ToolTip(PjcWidgets::MakeToolTip(TEXT("Tree"), TEXT("Folders with list totals")))
							.IsChecked_Lambda([this]() { return bMapView ? ECheckBoxState::Unchecked : ECheckBoxState::Checked; })
							.OnCheckStateChanged_Lambda([this](ECheckBoxState) { SetMapView(false); })
							[
								MakeViewIcon(TEXT("ProjectCleaner.Icon.Tree"))
							]
						]
						+ SHorizontalBox::Slot().AutoWidth().Padding(FMargin {2.0f, 0.0f, 0.0f, 0.0f})
						[
							SNew(SCheckBox)
							.Style(&PjcShim::GetToggleStyle())
							.ToolTip(PjcWidgets::MakeToolTip(TEXT("Size map"), TEXT("Box size shows the size of listed assets. Click a folder to open it")))
							.IsChecked_Lambda([this]() { return bMapView ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
							.OnCheckStateChanged_Lambda([this](ECheckBoxState) { SetMapView(true); })
							[
								MakeViewIcon(TEXT("ProjectCleaner.Icon.SizeMap"))
							]
						]
					]
					+ SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center)
					[
						SAssignNew(FolderSearchWide, SBox)
						.Visibility_Lambda([this]() { return bMapView ? EVisibility::Collapsed : EVisibility::Visible; })
						[
							FolderSearchBox.ToSharedRef()
						]
					]
					+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(FMargin {6.0f, 0.0f, 0.0f, 0.0f})
					[
						SNew(SComboButton)
						.ComboButtonStyle(&PjcShim::GetComboButtonStyle())
#if ENGINE_MAJOR_VERSION < 5
						.ForegroundColor(FSlateColor::UseForeground())
#endif
						.Visibility_Lambda([this]() { return bMapView ? EVisibility::Collapsed : EVisibility::Visible; })
						.ToolTip(PjcWidgets::MakeToolTip(FText::FromString(TEXT("View options"))))
						.OnGetMenuContent(this, &SPjcTabUnused::MakeViewMenu)
						.ButtonContent()
						[
							SNew(STextBlock).Text(FText::FromString(TEXT("View")))
						]
					]
				]
			]
			+ SVerticalBox::Slot().AutoHeight()
			[
				SAssignNew(FolderSearchNarrow, SBox).Padding(FMargin {8.0f, 0.0f, 8.0f, 6.0f})
				.Visibility_Lambda([this]() { return bNarrow && !bMapView ? EVisibility::Visible : EVisibility::Collapsed; })
			]
			+ SVerticalBox::Slot().FillHeight(1.0f)
			[
				SNew(SBox).Visibility_Lambda([this]() { return bMapView ? EVisibility::Collapsed : EVisibility::Visible; })
				[
					TreeView.ToSharedRef()
				]
			]
			+ SVerticalBox::Slot().AutoHeight()
			[
				MakeMapBar()
			]
			+ SVerticalBox::Slot().FillHeight(1.0f).Padding(FMargin {6.0f})
			[
				SNew(SBox).Visibility_Lambda([this]() { return bMapView ? EVisibility::Visible : EVisibility::Collapsed; })
				[
					SAssignNew(SizeMap, SPjcSizeMap)
					.OnFolderClicked_Lambda([this](const FString& Path) { SelectFolder(Path); })
					.OnAssetClicked(this, &SPjcTabUnused::OnMapAssetClicked)
				]
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(FMargin {10.0f, 0.0f, 10.0f, 6.0f})
			[
				MakeMapLegend()
			]
		];
	// clang-format on
}

void SPjcTabUnused::RefreshTree() {
	TreeRoots.Reset();
	for (const auto& Root : Tree.Roots) {
		if (IsFolderShown(*Root)) {
			TreeRoots.Add(Root);
		}
	}
	SortFolders(TreeRoots);

	// folders keep their expansion and selection over scans: items are new objects every scan
	TreeView->ClearExpandedItems();
	for (const auto& Pair : Tree.Folders) {
		if (!FolderSearch.IsEmpty() ? SearchMatches.Contains(Pair.Key) : ExpandedFolders.Contains(Pair.Key)) {
			TreeView->SetItemExpansion(Pair.Value, true);
		}
	}
	TreeView->RequestTreeRefresh();

	if (const FFolderPtr Selected = Tree.Find(SelectedFolder)) {
		TreeView->SetSelection(Selected, ESelectInfo::Direct);
	}
}

bool SPjcTabUnused::IsFolderShown(const FPjcUnusedFolder& Folder) const {
	if (!FolderSearch.IsEmpty() && !SearchMatches.Contains(Folder.Path)) return false;

	return !bOnlyUnused || Folder.Listed.Num > 0 || (bShowEmpty && Folder.bEmpty) || Folder.Path.Equals(SelectedFolder);
}

void SPjcTabUnused::SortFolders(TArray<FFolderPtr>& Folders) const {
	const bool bAscending = FolderSortMode == EColumnSortMode::Ascending;
	const FName Column = FolderSortColumn;
	Folders.Sort([bAscending, Column](const FFolderPtr& A, const FFolderPtr& B) {
		double KeyA = 0.0;
		double KeyB = 0.0;
		if (Column == PjcUnusedColFolder) {
			const int32 Compare = A->Name.Compare(B->Name, ESearchCase::IgnoreCase);
			return bAscending ? Compare < 0 : Compare > 0;
		}
		if (Column == PjcUnusedColShare) {
			KeyA = A->All.Size > 0 ? static_cast<double>(A->Listed.Size) / static_cast<double>(A->All.Size) : 0.0;
			KeyB = B->All.Size > 0 ? static_cast<double>(B->Listed.Size) / static_cast<double>(B->All.Size) : 0.0;
		}
		else if (Column == PjcUnusedColAssets) {
			KeyA = A->Listed.Num;
			KeyB = B->Listed.Num;
		}
		else {
			KeyA = static_cast<double>(A->Listed.Size);
			KeyB = static_cast<double>(B->Listed.Size);
		}
		if (KeyA == KeyB) return A->Name.Compare(B->Name, ESearchCase::IgnoreCase) < 0;
		return bAscending ? KeyA < KeyB : KeyA > KeyB;
	});
}

void SPjcTabUnused::SetExpansionRecursive(const FFolderPtr& Folder, const bool bExpanded) {
	TreeView->SetItemExpansion(Folder, bExpanded);
	for (const auto& Child : Folder->Children) {
		SetExpansionRecursive(Child, bExpanded);
	}
}

TSharedRef<ITableRow> SPjcTabUnused::OnGenerateFolderRow(FFolderPtr Folder, const TSharedRef<STableViewBase>& Table) {
	// clang-format off
	return SNew(SPjcUnusedFolderRow, Table)
		.Folder(Folder)
		.Set(Set)
		.HighlightText_Lambda([this]() {
			return FText::FromString(FolderSearch);
		})
		.ShowGuides_Lambda([this]() {
			return bFolderGuides;
		});
	// clang-format on
}

void SPjcTabUnused::OnGetFolderChildren(FFolderPtr Folder, TArray<FFolderPtr>& OutChildren) {
	for (const auto& Child : Folder->Children) {
		if (IsFolderShown(*Child)) {
			OutChildren.Add(Child);
		}
	}
	SortFolders(OutChildren);
}

void SPjcTabUnused::OnFolderSelectionChanged(FFolderPtr Folder, ESelectInfo::Type SelectInfo) {
	if (!Folder.IsValid() || Folder->Path.Equals(SelectedFolder)) return;

	SelectedFolder = Folder->Path;
	ClassBar->Reset();
	RefreshAssets();
}

void SPjcTabUnused::OnFolderExpansionChanged(FFolderPtr Folder, bool bExpanded) {
	if (!Folder.IsValid() || !FolderSearch.IsEmpty()) return;

	if (bExpanded) {
		ExpandedFolders.Add(Folder->Path);
	}
	else {
		ExpandedFolders.Remove(Folder->Path);
	}
}

void SPjcTabUnused::OnFolderSort(EColumnSortPriority::Type Priority, const FName& Column, EColumnSortMode::Type Mode) {
	// a new column starts with the biggest (names a to z)
	if (Column != FolderSortColumn) {
		Mode = Column == PjcUnusedColFolder ? EColumnSortMode::Ascending : EColumnSortMode::Descending;
	}
	FolderSortColumn = Column;
	FolderSortMode = Mode;
	SaveViewState();
	RefreshTree();
}

EColumnSortMode::Type SPjcTabUnused::GetFolderSortMode(const FName Column) const {
	return Column == FolderSortColumn ? FolderSortMode : EColumnSortMode::None;
}

void SPjcTabUnused::OnFolderSearchChanged(const FText& Text) {
	FolderSearch = Text.ToString().TrimStartAndEnd();
	SearchMatches.Reset();
	if (!FolderSearch.IsEmpty()) {
		for (const auto& Pair : Tree.Folders) {
			const FPjcUnusedFolder& Folder = *Pair.Value;
			const bool bShown = !bOnlyUnused || Folder.Listed.Num > 0 || (bShowEmpty && Folder.bEmpty);
			if (!bShown || !Folder.Path.Contains(FolderSearch)) continue;

			for (FFolderPtr Shown = Pair.Value; Shown.IsValid(); Shown = Shown->Parent.Pin()) {
				SearchMatches.Add(Shown->Path);
			}
		}
	}
	RefreshTree();
}

TSharedPtr<SWidget> SPjcTabUnused::OnFolderContextMenu() {
	const TArray<FFolderPtr> Selection = TreeView->GetSelectedItems();
	if (Selection.Num() == 0) return nullptr;

	const FFolderPtr Folder = Selection[0];
	FMenuBuilder Menu {true, nullptr};
	if (Set == EPjcAssetSet::Unused) {
		const FString DeleteLabel = FString::Printf(TEXT("Delete unused\u2026 (%s)"), *PjcFormat::Count(Folder->Listed.Num));
		const FString DeleteTip
			= TEXT("Deletes unused assets in the folder and its subfolders. ") TEXT("Unused assets that reference them are deleted too");
		PjcWidgets::AddMenuEntry(Menu, EPjcMenuIcon::Delete, DeleteLabel, DeleteTip, Folder->Listed.Num > 0, [this, Folder]() {
			TArray<FName> Packages;
			GetFolderUnused(Folder->Path, Packages);
			PjcActions::DeleteWithGroup(Packages);
		});
	}
	if (Set == EPjcAssetSet::Unused) {
		const FString ExcludeTip = TEXT("Excludes all assets in the folder. Saved to Config/DefaultEditor.ini");
		PjcWidgets::AddMenuEntry(Menu, EPjcMenuIcon::Exclude, TEXT("Exclude folder"), ExcludeTip, [this, Folder]() {
			ExcludeFolder(Folder->Path);
		});
		Menu.AddSeparator();
	}
	PjcWidgets::AddMenuEntry(Menu, EPjcMenuIcon::SizeMap, TEXT("Size map here"), TEXT("Shows the folder as a size map"), [this]() {
		SetMapView(true);
	});
	PjcWidgets::AddMenuEntry(Menu, EPjcMenuIcon::Expand, TEXT("Expand all"), TEXT("Opens every subfolder"), [this, Folder]() {
		SetExpansionRecursive(Folder, true);
	});
	PjcWidgets::AddMenuEntry(Menu, EPjcMenuIcon::Collapse, TEXT("Collapse all"), TEXT("Closes every subfolder"), [this, Folder]() {
		SetExpansionRecursive(Folder, false);
	});
	Menu.AddSeparator();
	PjcWidgets::AddMenuEntry(Menu, EPjcMenuIcon::Explorer, TEXT("Show in Explorer"), TEXT("Opens the folder in the file explorer"), [Folder]() {
		UPjcSubsystem::OpenPathInFileExplorer(UPjcSubsystem::PathConvertToAbsolute(Folder->Path));
	});
	return Menu.MakeWidget();
}

TSharedRef<SWidget> SPjcTabUnused::MakeViewMenu() {
	int32 NumEmpty = 0;
	for (const auto& Pair : Tree.Folders) {
		NumEmpty += Pair.Value->bEmpty ? 1 : 0;
	}

	FMenuBuilder Menu {true, nullptr};
	const FString OnlyLabel = TEXT("Only folders with ") + PjcWidgets::GetSetWord(Set);
	const FString OnlyTip = TEXT("Hides folders without assets ") + PjcWidgets::GetSetWord(Set);
	PjcWidgets::AddMenuToggle(Menu, OnlyLabel, OnlyTip, &bOnlyUnused, [this]() {
		bOnlyUnused = !bOnlyUnused;
		SaveViewState();
		OnFolderSearchChanged(FText::FromString(FolderSearch));
	});
	const FString EmptyLabel = FString::Printf(TEXT("Empty folders (%s)"), *PjcFormat::Count(NumEmpty));
	PjcWidgets::AddMenuToggle(Menu, EmptyLabel, TEXT("Shows empty folders. Clean project deletes them"), &bShowEmpty, [this]() {
		bShowEmpty = !bShowEmpty;
		OnFolderSearchChanged(FText::FromString(FolderSearch));
	});
	PjcWidgets::AddMenuToggle(Menu, TEXT("Folder guides"), TEXT("A thin line down the tree under each open folder"), &bFolderGuides, [this]() {
		bFolderGuides = !bFolderGuides;
		SaveViewState();
	});
	Menu.AddSeparator();
	// what a folder lists
	PjcWidgets::AddMenuToggle(Menu, TEXT("Include subfolders"), TEXT("The list also shows assets in subfolders"), &bSubfolders, [this]() {
		bSubfolders = !bSubfolders;
		SaveViewState();
		RefreshAssets();
	});
	Menu.AddSeparator();
	Menu.AddMenuEntry(
		FText::FromString(TEXT("Expand all")),
		FText::GetEmpty(),
		PjcWidgets::GetMenuIcon(EPjcMenuIcon::Expand),
		FUIAction {FExecuteAction::CreateLambda([this]() {
			for (const auto& Root : TreeRoots) {
				SetExpansionRecursive(Root, true);
			}
		})}
	);
	Menu.AddMenuEntry(
		FText::FromString(TEXT("Collapse all")),
		FText::GetEmpty(),
		PjcWidgets::GetMenuIcon(EPjcMenuIcon::Collapse),
		FUIAction {FExecuteAction::CreateLambda([this]() {
			for (const auto& Root : TreeRoots) {
				SetExpansionRecursive(Root, false);
				TreeView->SetItemExpansion(Root, true);
			}
		})}
	);
	return Menu.MakeWidget();
}

TSharedRef<SWidget> SPjcTabUnused::MakeAssetPane() {
	SAssignNew(AssetHeader, SHeaderRow);
	RebuildHeader();

	// clang-format off
	SAssignNew(ListView, SListView<FAssetRowPtr>)
	.ListItemsSource(&ListRows)
	.SelectionMode(ESelectionMode::Multi)
	.HeaderRow(AssetHeader)
	.OnGenerateRow(this, &SPjcTabUnused::OnGenerateAssetRow)
	.OnContextMenuOpening(this, &SPjcTabUnused::OnAssetContextMenu)
	.OnSelectionChanged(this, &SPjcTabUnused::OnAssetSelectionChanged)
	.OnMouseButtonDoubleClick_Lambda([this](FAssetRowPtr Row) {
		if (Row.IsValid()) {
			PjcTabs::Inspect(TabManager, Row->Package);
		}
	})
	.OnKeyDownHandler(this, &SPjcTabUnused::OnAssetKeyDown);

	SAssignNew(TileView, STileView<FAssetRowPtr>)
	.ListItemsSource(&ListRows)
	.SelectionMode(ESelectionMode::Multi)
	.ItemWidth_Lambda([this]() { return GetTileWidth() + PjcUnusedTileGap; })
	.ItemHeight_Lambda([this]() { return GetTileWidth() + PjcUnusedTileText + PjcUnusedTileGap; })
	.ItemAlignment(EListItemAlignment::LeftAligned)
	.OnGenerateTile(this, &SPjcTabUnused::OnGenerateAssetTile)
	.OnContextMenuOpening(this, &SPjcTabUnused::OnAssetContextMenu)
	.OnSelectionChanged(this, &SPjcTabUnused::OnAssetSelectionChanged)
	.OnMouseButtonDoubleClick_Lambda([this](FAssetRowPtr Row) {
		if (Row.IsValid()) {
			PjcTabs::Inspect(TabManager, Row->Package);
		}
	});

	return SAssignNew(AssetPane, SBorder)
		.BorderImage(PjcShim::GetBrush(TEXT("ToolPanel.GroupBorder")))
		.Padding(0.0f)
		[
			SNew(SVerticalBox)
			// one height with the folder pane's toolbar, so they line up under the tabs
			+ SVerticalBox::Slot().AutoHeight().Padding(FMargin {8.0f, 6.0f})
			[
				MakeToolbar()
			]
			+ SVerticalBox::Slot().FillHeight(1.0f)
			[
				SNew(SHorizontalBox)
				// the class bar next to the list: a class in its color is listed. In a narrow pane Filters shows it
				+ SHorizontalBox::Slot().AutoWidth()
				[
					SNew(SBox).WidthOverride(196.0f)
					.Visibility_Lambda([this]() { return !bNarrow || bFiltersOpen ? EVisibility::Visible : EVisibility::Collapsed; })
					[
						SNew(SBorder).BorderImage(PjcShim::GetBrush(TEXT("ToolPanel.DarkGroupBorder"))).Padding(FMargin {0.0f, 4.0f})
						[
							SNew(SVerticalBox)
							+ SVerticalBox::Slot().AutoHeight()
							[
								SNew(SVerticalBox)
								.Visibility_Lambda([this]() { return bHasPills ? EVisibility::Visible : EVisibility::Collapsed; })
								+ SVerticalBox::Slot().AutoHeight().Padding(FMargin {10.0f, 2.0f, 10.0f, 5.0f})
								[
									SNew(STextBlock)
									.Text_Lambda([this]() { return FText::FromString(Set == EPjcAssetSet::Used ? TEXT("USAGE FILTERS") : TEXT("STATUS FILTERS")); })
									.ToolTip(PjcWidgets::MakeToolTip(TAttribute<FText>::Create(TAttribute<FText>::FGetter::CreateLambda([this]() {
										const TCHAR* Used = TEXT("Why assets are used, as in the Reason column. You can pick more than one.");
										return FText::FromString(Set == EPjcAssetSet::Used ? Used : TEXT("Assets the last delete could not remove"));
									}))))
									.Font(FPjcStyles::GetFont("Bold", 8))
									.ColorAndOpacity(FSlateColor::UseSubduedForeground())
								]
								+ SVerticalBox::Slot().AutoHeight()
								[
									SAssignNew(PillsBox, SVerticalBox)
								]
								+ SVerticalBox::Slot().AutoHeight().Padding(FMargin {6.0f, 2.0f, 6.0f, 6.0f})
								[
									SNew(SBox).HeightOverride(1.0f)
									[
										SNew(SImage).Image(FCoreStyle::Get().GetBrush("WhiteBrush")).ColorAndOpacity(PjcWidgets::GetColor("ProjectCleaner.Color.Line"))
									]
								]
							]
							+ SVerticalBox::Slot().AutoHeight().Padding(FMargin {10.0f, 2.0f, 10.0f, 5.0f})
							[
								SNew(STextBlock)
								.Text(FText::FromString(TEXT("ASSET FILTERS")))
								.ToolTip(PjcWidgets::MakeToolTip(FText::FromString(TEXT("Filter by asset class. Classes in color are listed"))))
								.Font(FPjcStyles::GetFont("Bold", 8))
								.ColorAndOpacity(FSlateColor::UseSubduedForeground())
							]
							+ SVerticalBox::Slot().FillHeight(1.0f)
							[
								SAssignNew(ClassBar, SPjcClassBar).OnChanged(FSimpleDelegate::CreateSP(this, &SPjcTabUnused::ApplyAssetFilter))
							]
						]
					]
				]
				+ SHorizontalBox::Slot().FillWidth(1.0f)
				[
					SNew(SVerticalBox)
					+ SVerticalBox::Slot().FillHeight(1.0f)
					[
						SNew(SOverlay)
						+ SOverlay::Slot()
						[
							SNew(SBox).Visibility_Lambda([this]() { return bGridView ? EVisibility::Collapsed : EVisibility::Visible; })
							[
								ListView.ToSharedRef()
							]
						]
						+ SOverlay::Slot().Padding(FMargin {6.0f, 6.0f, 0.0f, 0.0f})
						[
							SAssignNew(TileBox, SBox).Visibility_Lambda([this]() { return bGridView ? EVisibility::Visible : EVisibility::Collapsed; })
							[
								TileView.ToSharedRef()
							]
						]
						+ SOverlay::Slot().HAlign(HAlign_Center).VAlign(VAlign_Center).Padding(FMargin {16.0f})
						[
							SNew(STextBlock)
							.Text(this, &SPjcTabUnused::GetEmptyText)
							.Visibility_Lambda([this]() { return FolderRows.Num() == 0 ? EVisibility::HitTestInvisible : EVisibility::Collapsed; })
							.ColorAndOpacity(FSlateColor::UseSubduedForeground())
							.AutoWrapText(true)
							.Justification(ETextJustify::Center)
						]
						+ SOverlay::Slot().HAlign(HAlign_Center).VAlign(VAlign_Center).Padding(FMargin {16.0f})
						[
							SNew(SBox)
							.Visibility_Lambda([this]() { return FolderRows.Num() > 0 && ListRows.Num() == 0 ? EVisibility::Visible : EVisibility::Collapsed; })
							[
								PjcWidgets::MakeFilteredOut(TAttribute<FText>::Create(TAttribute<FText>::FGetter::CreateLambda([this]() {
									return FText::FromString(FString::Printf(TEXT("0 of %s shown"), *PjcFormat::Count(FolderRows.Num())));
								})), [this]() { ClearFilters(); })
							]
						]
					]
				]
			]
		];
	// clang-format on
}

void SPjcTabUnused::RefreshAssets() {
	const FPjcScanResult& Result = UPjcSubsystem::GetScanResult();
	TArray<int32> Indices;
	Tree.GetListed(Result, SelectedFolder, bSubfolders, Indices);
	const bool bGroups = Set == EPjcAssetSet::Unused;

	FolderRows.Reset(Indices.Num());
	for (const int32 Index : Indices) {
		const FAssetData& Asset = Result.Assets[Index];
		const PjcWidgets::FAssetType& Type = PjcWidgets::GetAssetType(Asset);
		const FString Path = Asset.PackagePath.ToString();

		const FAssetRowPtr Row = MakeShared<FPjcUnusedAssetRow>();
		Row->Index = Index;
		Row->Package = Asset.PackageName;
		Row->Name = Asset.AssetName.ToString();
		Row->ClassName = PjcShim::GetAssetClassName(Asset);
		Row->ClassLabel = Type.Label;
		Row->Color = Type.Color;
		Row->Icon = Type.Icon;
		const FSlateBrush* Thumb = FSlateIconFinder::FindCustomIconBrushForClass(Asset.GetClass(), TEXT("ClassThumbnail"));
		Row->Thumb = Thumb ? Thumb : Type.Icon;
		Row->Size = Result.GetSize(Asset.PackageName);
		Row->Folder = Path.Len() > SelectedFolder.Len() ? Path.Mid(SelectedFolder.Len() + 1) : FString {};
		Row->bLabel = Result.FolderLabelUnused.Contains(Asset.PackageName);
		Row->Holder = UPjcSubsystem::GetLastCleanupKept().FindRef(Asset.PackageName);
		if (!bGroups) {
			Row->Group = 0;
		}
		else if (const int32* Group = GroupSizes.Find(Asset.PackageName)) {
			Row->Group = *Group;
		}
		else {
			// counted when its row shows: a long chain of unused assets has a group per asset
			Row->Group = FPjcUnusedTree::HasDeleteGroup(Result, Asset.PackageName) ? INDEX_NONE : 0;
		}
		MakeRowReason(Result, *Row);
		FolderRows.Add(Row);
	}

	// filters of classes and reasons no longer here go
	TSet<EPjcUsageReason> Reasons;
	for (const auto& Row : FolderRows) {
		Reasons.Add(Row->ReasonKey);
	}
	for (auto It = ReasonFilters.CreateIterator(); It; ++It) {
		if (!Reasons.Contains(*It)) It.RemoveCurrent();
	}

	RebuildChips();
	ApplyAssetFilter();
	RefreshMap();
}

void SPjcTabUnused::ApplyAssetFilter() {
	// selection stays over refreshes
	TSet<FName> Selected;
	for (const auto& Row : GetView()->GetSelectedItems()) {
		Selected.Add(Row->Package);
	}

	// only Source & config picked: a row for every place a file names the asset
	const bool bSource = Set == EPjcAssetSet::Used && ReasonFilters.Num() == 1 && ReasonFilters.Contains(EPjcUsageReason::Indirect) && !bGridView;
	if (bSource != bSourceRows) {
		bSourceRows = bSource;
		RebuildHeader();
	}
	const FPjcScanResult& Result = UPjcSubsystem::GetScanResult();
	ListRows.Reset();
	int32 NumAssets = 0;
	for (const auto& Row : FolderRows) {
		if (!ClassBar->IsShown(Row->ClassName)) continue;
		if (ReasonFilters.Num() > 0 && !ReasonFilters.Contains(Row->ReasonKey)) continue;

		const TArray<FPjcSourceRef>* Refs = bSource ? Result.SourceRefs.Find(Row->Package) : nullptr;
		const bool bFileMatch = Refs && Refs->ContainsByPredicate([this](const FPjcSourceRef& Ref) {
			return Ref.File.Contains(AssetSearch);
		});
		if (!AssetSearch.IsEmpty() && !Row->Name.Contains(AssetSearch) && !Row->ClassLabel.Contains(AssetSearch) && !bFileMatch) continue;

		++NumAssets;
		if (!bSource) {
			ListRows.Add(Row);
			continue;
		}
		if (!Refs || Refs->Num() == 0) {
			// named by a folder the config always cooks, or no line known
			const FPjcAssetUsage* Usage = Result.Usage.Find(Row->Package);
			const FAssetRowPtr Place = MakeShared<FPjcUnusedAssetRow>(*Row);
			Place->RefFile = Usage && !Usage->Detail.IsEmpty() ? UPjcSubsystem::GetUsageReasonText(*Usage) : Row->Reason;
			Place->RefLine = 0;
			ListRows.Add(Place);
			continue;
		}
		for (const auto& Ref : *Refs) {
			const FAssetRowPtr Place = MakeShared<FPjcUnusedAssetRow>(*Row);
			Place->RefFile = Ref.File;
			Place->RefLine = Ref.Line;
			ListRows.Add(Place);
		}
	}

	// what the line above the list says about it
	int64 ListSize = 0;
	for (const auto& Row : ListRows) {
		ListSize += Row->Size;
	}
	const FString InFolder = PjcFormat::Plural(FolderRows.Num(), TEXT("asset"));
	const FString Count = NumAssets == FolderRows.Num() ? InFolder : PjcFormat::Count(NumAssets) + TEXT(" of ") + InFolder;
	ListSummary = FString::Printf(TEXT("\u00B7 %s \u00B7 %s"), *Count, *PjcFormat::Size(ListSize));
	if (bSource) {
		ListSummary = FString::Printf(TEXT("\u00B7 %s \u00B7 %s"), *Count, *PjcFormat::Plural(ListRows.Num(), TEXT("place")));
	}

	const bool bAscending = AssetSortMode == EColumnSortMode::Ascending;
	const FName Column = AssetSortColumn;
	ListRows.Sort([bAscending, Column](const FAssetRowPtr& A, const FAssetRowPtr& B) {
		int32 Compare = 0;
		if (Column == PjcUnusedColName) {
			Compare = A->Name.Compare(B->Name, ESearchCase::IgnoreCase);
		}
		else if (Column == PjcUnusedColClass) {
			Compare = A->ClassLabel.Compare(B->ClassLabel, ESearchCase::IgnoreCase);
		}
		else if (Column == PjcUnusedColReason) {
			Compare = A->Reason.Compare(B->Reason, ESearchCase::IgnoreCase);
		}
		else if (Column == PjcUnusedColPath) {
			Compare = A->Folder.Compare(B->Folder, ESearchCase::IgnoreCase);
		}
		else if (Column == PjcUnusedColNamedIn) {
			Compare = A->RefFile.Compare(B->RefFile, ESearchCase::IgnoreCase);
			Compare = Compare != 0 ? Compare : (A->RefLine < B->RefLine ? -1 : (A->RefLine > B->RefLine ? 1 : 0));
		}
		else if (Column == PjcUnusedColLine) {
			Compare = A->RefLine < B->RefLine ? -1 : (A->RefLine > B->RefLine ? 1 : 0);
		}
		else {
			Compare = A->Size < B->Size ? -1 : (A->Size > B->Size ? 1 : 0);
		}
		if (Compare == 0) return A->Size != B->Size ? A->Size > B->Size : A->Name < B->Name;
		return bAscending ? Compare < 0 : Compare > 0;
	});

	SelectPackages(Selected);
	ListView->RequestListRefresh();
	TileView->RequestListRefresh();
}

void SPjcTabUnused::RebuildChips() {
	struct FChip
	{
		FName ClassName;
		PjcWidgets::FAssetType Type;
		int32 Num = 0;
		int64 Size = 0;
	};
	TMap<FName, FChip> Chips;
	for (const auto& Row : FolderRows) {
		FChip& Chip = Chips.FindOrAdd(Row->ClassName);
		Chip.ClassName = Row->ClassName;
		Chip.Type = PjcWidgets::FAssetType {Row->ClassLabel, Row->Color, Row->Icon};
		++Chip.Num;
		Chip.Size += Row->Size;
	}
	TArray<FChip> Sorted;
	Chips.GenerateValueArray(Sorted);
	Sorted.Sort([](const FChip& A, const FChip& B) {
		return A.Size != B.Size ? A.Size > B.Size : A.Type.Label < B.Type.Label;
	});

	// the filter pills: All, then what keeps the assets in the list (Used), Delete failed (Unused). Picked ones are in their
	// color, the others grey while one is picked
	struct FPill
	{
		EPjcUsageReason Key = EPjcUsageReason::None;
		FString Label;
		FString ToolTip;
		FLinearColor Color;
		int32 Num = 0;
		int64 Size = 0;
	};
	TMap<EPjcUsageReason, FPill> Pills;
	for (const auto& Row : FolderRows) {
		if (Set != EPjcAssetSet::Used || Row->ReasonKey == EPjcUsageReason::None) continue;

		FPill& Pill = Pills.FindOrAdd(Row->ReasonKey);
		Pill.Key = Row->ReasonKey;
		++Pill.Num;
		Pill.Size += Row->Size;
	}
	// a picked filter this folder has none of stays, so it can be taken off
	for (const EPjcUsageReason Key : ReasonFilters) {
		FPill& Pill = Pills.FindOrAdd(Key);
		Pill.Key = Key;
	}
	TArray<FPill> PillsSorted;
	Pills.GenerateValueArray(PillsSorted);
	for (auto& Pill : PillsSorted) {
		FString Description;
		SPjcOverviewPanel::GetReasonInfo(Pill.Key, Pill.Label, Description, Pill.Color);
		Pill.ToolTip = FString::Printf(TEXT("%s \u00B7 %s"), *PjcFormat::Plural(Pill.Num, TEXT("asset")), *PjcFormat::Size(Pill.Size));
		if (Pill.Num == 0) {
			Pill.Color = PjcWidgets::GetColor("ProjectCleaner.Color.Muted");
		}
	}
	// as the Overview: most assets first, Dependencies and Other last
	PillsSorted.Sort([](const FPill& A, const FPill& B) {
		const int32 RankA = SPjcOverviewPanel::GetReasonRank(A.Key);
		const int32 RankB = SPjcOverviewPanel::GetReasonRank(B.Key);
		return RankA != RankB ? RankA < RankB : (A.Num != B.Num ? A.Num > B.Num : A.Label < B.Label);
	});

	PillsBox->ClearChildren();
	bHasPills = PillsSorted.Num() > 0;
	const auto AddPill = [this](const EPjcUsageReason Key, const FString& Label, const FString& ToolTip, const FLinearColor& Color, const int32 Num) {
		const auto IsOn = [this, Key]() {
			return Key == EPjcUsageReason::None ? ReasonFilters.Num() == 0 : ReasonFilters.Contains(Key);
		};
		const auto IsGrey = [this, Key, IsOn]() {
			return Key != EPjcUsageReason::None && !IsOn() && ReasonFilters.Num() > 0;
		};
		const FString More = Key == EPjcUsageReason::None ? TEXT("Click to show all assets of the list")
														  : TEXT("Click to show them. Click other filters to add them");
		// clang-format off
		PillsBox->AddSlot().AutoHeight().Padding(FMargin {6.0f, 0.0f, 6.0f, 4.0f})
		[
			PjcWidgets::MakeFilterPill(Label, ToolTip, More, Color, Num, Key != EPjcUsageReason::None, IsOn, IsGrey, [this, Key]() { OnReasonChipClicked(Key); })
		];
		// clang-format on
	};
	if (bHasPills) {
		AddPill(
			EPjcUsageReason::None,
			TEXT("All"),
			TEXT("All listed assets in this folder"),
			PjcWidgets::GetColor("ProjectCleaner.Color.Accent"),
			FolderRows.Num()
		);
		for (const auto& Pill : PillsSorted) {
			AddPill(Pill.Key, Pill.Label, Pill.ToolTip, Pill.Color, Pill.Num);
		}
	}

	TArray<FPjcClassBarItem> Items;
	for (const auto& Chip : Sorted) {
		FPjcClassBarItem& Item = Items.AddDefaulted_GetRef();
		Item.ClassName = Chip.ClassName;
		Item.Label = Chip.Type.Label;
		Item.Color = Chip.Type.Color;
		Item.Num = Chip.Num;
		Item.ToolTip = FString::Printf(TEXT("%s \u00B7 %s"), *Chip.ClassName.ToString(), *PjcFormat::Size(Chip.Size));
	}
	ClassBar->SetItems(Items);
}

void SPjcTabUnused::CountGroup(FPjcUnusedAssetRow& Row) {
	if (Row.Group != INDEX_NONE) return;

	const FPjcScanResult& Result = UPjcSubsystem::GetScanResult();
	TArray<FName> With;
	FPjcUnusedTree::GetDeleteGroup(Result, {Row.Package}, With);
	Row.Group = GroupSizes.Add(Row.Package, With.Num());
	MakeRowReason(Result, Row);
}

TSharedRef<ITableRow> SPjcTabUnused::OnGenerateAssetRow(FAssetRowPtr Row, const TSharedRef<STableViewBase>& Table) {
	CountGroup(*Row);
	// clang-format off
	return SNew(SPjcUnusedAssetRow, Table)
		.Row(Row)
		.HighlightText_Lambda([this]() {
			return FText::FromString(AssetSearch);
		});
	// clang-format on
}

void SPjcTabUnused::OnAssetSort(EColumnSortPriority::Type Priority, const FName& Column, EColumnSortMode::Type Mode) {
	// a new column starts with the biggest (names a to z)
	if (Column != AssetSortColumn) {
		Mode = Column == PjcUnusedColAssetSize ? EColumnSortMode::Descending : EColumnSortMode::Ascending;
	}
	AssetSortColumn = Column;
	AssetSortMode = Mode;
	SaveViewState();
	ApplyAssetFilter();
}

EColumnSortMode::Type SPjcTabUnused::GetAssetSortMode(const FName Column) const {
	return Column == AssetSortColumn ? AssetSortMode : EColumnSortMode::None;
}

void SPjcTabUnused::OnAssetSearchChanged(const FText& Text) {
	const FString Search = Text.ToString().TrimStartAndEnd();
	if (Search.Equals(AssetSearch)) return;

	AssetSearch = Search;
	ApplyAssetFilter();
}

void SPjcTabUnused::ClearFilters() {
	ClassBar->Reset();
	ReasonFilters.Reset();
	AssetSearch.Reset();
	if (AssetSearchBox.IsValid()) AssetSearchBox->SetText(FText::GetEmpty());
	RebuildChips();
	ApplyAssetFilter();
}

void SPjcTabUnused::Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime) {
	SCompoundWidget::Tick(AllottedGeometry, InCurrentTime, InDeltaTime);

	const float Width = AssetPane.IsValid() ? AssetPane->GetCachedGeometry().GetLocalSize().X : 0.0f;
	if (Width > 0.0f && (Width < PjcUnusedNarrowPane) != bNarrow) SetNarrow(!bNarrow);
}

void SPjcTabUnused::SetNarrow(const bool bInNarrow) {
	bNarrow = bInNarrow;
	// the folder search gets a row of its own, and the folder names the width of the other columns
	(bNarrow ? FolderSearchWide : FolderSearchNarrow)->SetContent(SNullWidget::NullWidget);
	(bNarrow ? FolderSearchNarrow : FolderSearchWide)->SetContent(FolderSearchBox.ToSharedRef());
	if (TreeView->GetHeaderRow().IsValid()) TreeView->GetHeaderRow()->RefreshColumns();
	TreeView->RebuildList();
}

TArray<FName> SPjcTabUnused::GetDefaultColumns() {
	return {PjcUnusedColName, PjcUnusedColReason, PjcUnusedColClass, PjcUnusedColAssetSize, PjcUnusedColPath};
}

void SPjcTabUnused::RebuildHeader() {
	AssetHeader->ClearColumns();
	// select all, or none when all are selected
	// clang-format off
	AssetHeader->AddColumn(
		SHeaderRow::Column(PjcUnusedColCheck)
		.FixedWidth(30.0f)
		.HAlignHeader(HAlign_Center)
		.HAlignCell(HAlign_Center)
		[
			SNew(SCheckBox)
			.Style(&PjcShim::GetCheckBoxStyle())
			.ToolTip(PjcWidgets::MakeToolTip(FText::FromString(TEXT("Select all, or none"))))
			.IsChecked_Lambda([this]() {
				const int32 NumSelected = ListView.IsValid() ? ListView->GetNumItemsSelected() : 0;
				if (NumSelected == 0) return ECheckBoxState::Unchecked;
				return NumSelected >= ListRows.Num() ? ECheckBoxState::Checked : ECheckBoxState::Undetermined;
			})
			.OnCheckStateChanged_Lambda([this](ECheckBoxState) {
				if (!ListView.IsValid()) return;
				const bool bAll = ListRows.Num() > 0 && ListView->GetNumItemsSelected() >= ListRows.Num();
				ListView->ClearSelection();
				if (!bAll) {
					for (const auto& Row : ListRows) {
						ListView->Private_SetItemSelection(Row, true, false);
					}
				}
				ListView->Private_SignalSelectionChanged(ESelectInfo::OnMouseClick);
			})
		]
	);
	// clang-format on
	if (bSourceRows) {
		// one row per place: name, the file and the line, class, size
		struct FSourceColumn
		{
			FName Id;
			const TCHAR* Label;
			const TCHAR* ToolTip;
			float Width;
			float Fill;
			bool bRight;
		};
		const FSourceColumn Columns[] = {
		  {		PjcUnusedColName,	  TEXT("Name"),														TEXT(""),	0.0f, 1.0f, false},
		  {	 PjcUnusedColNamedIn, TEXT("Named in"), TEXT("File that names the asset. Click to open at the line"),	0.0f, 0.9f, false},
		  {		PjcUnusedColLine,	  TEXT("Line"),														TEXT(""),  60.0f, 0.0f,	 true},
		  {	   PjcUnusedColClass,	 TEXT("Class"),														TEXT(""), 150.0f, 0.0f, false},
		  {PjcUnusedColAssetSize,	  TEXT("Size"),														TEXT(""),  84.0f, 0.0f,	 true},
		};
		for (const auto& Each : Columns) {
			const FName Column = Each.Id;
			// clang-format off
			SHeaderRow::FColumn::FArguments Args = PjcWidgets::MakeColumn(SHeaderRow::Column(Column), FText::FromString(Each.ToolTip))
				.SortMode(this, &SPjcTabUnused::GetAssetSortMode, Column)
				.OnSort(this, &SPjcTabUnused::OnAssetSort)
				.HAlignHeader(Each.bRight ? HAlign_Right : HAlign_Fill)
				[
					SNew(SBox).HAlign(Each.bRight ? HAlign_Right : HAlign_Left)
					[
						SNew(STextBlock).Text(FText::FromString(Each.Label))
					]
				];
			// clang-format on
			if (Each.Width > 0.0f) {
				Args.FixedWidth(Each.Width);
			}
			else {
				Args.FillWidth(Each.Fill);
			}
			AssetHeader->AddColumn(Args);
		}
		if (ListView.IsValid()) {
			ListView->RebuildList();
		}
		return;
	}
	for (const FName Column : ColumnOrder) {
		FString Label = TEXT("Name");
		FString ToolTip;
		Label = Column == PjcUnusedColReason ? TEXT("Reason") : Label;
		Label = Column == PjcUnusedColClass ? TEXT("Class") : Label;
		Label = Column == PjcUnusedColAssetSize ? TEXT("Size") : Label;
		Label = Column == PjcUnusedColPath ? TEXT("Folder") : Label;
		ToolTip = Column == PjcUnusedColReason ? TEXT("Why it is in the list") : ToolTip;
		ToolTip = Column == PjcUnusedColPath ? TEXT("Subfolder of the selected folder") : ToolTip;
		const bool bSize = Column == PjcUnusedColAssetSize;

		// clang-format off
		SHeaderRow::FColumn::FArguments Args = PjcWidgets::MakeColumn(SHeaderRow::Column(Column), FText::FromString(ToolTip + (ToolTip.IsEmpty() ? TEXT("") : TEXT("\n")) + TEXT("Drag onto another header to move it")))
			.SortMode(this, &SPjcTabUnused::GetAssetSortMode, Column)
			.OnSort(this, &SPjcTabUnused::OnAssetSort)
			.HAlignHeader(bSize ? HAlign_Right : HAlign_Fill)
			[
				SNew(SPjcColumnLabel)
				.Column(Column)
				.Label(Label)
				.HAlign(bSize ? HAlign_Right : HAlign_Left)
				.OnMoved(this, &SPjcTabUnused::MoveColumn)
				.OnClicked_Lambda([this, Column]() { SortByColumn(Column); })
			];
		// clang-format on
		if (Column == PjcUnusedColClass) {
			Args.FixedWidth(150.0f);
		}
		else if (bSize) {
			Args.FixedWidth(84.0f);
		}
		else {
			Args.FillWidth(Column == PjcUnusedColName ? 1.0f : (Column == PjcUnusedColReason ? 0.8f : 0.5f));
		}
		AssetHeader->AddColumn(Args);
	}
	if (ListView.IsValid()) {
		ListView->RebuildList();
	}
}

void SPjcTabUnused::MoveColumn(const FName Column, const FName Target) {
	// takes the place of the target: before it when moved to the left, after it when moved to the right
	const int32 Index = ColumnOrder.IndexOfByKey(Target);
	if (Index == INDEX_NONE || Column == Target) return;

	ColumnOrder.Remove(Column);
	ColumnOrder.Insert(Column, Index);
	SaveViewState();
	RebuildHeader();
}

void SPjcTabUnused::SortByColumn(const FName Column) {
	// same column again: the other way round
	const bool bSame = Column == AssetSortColumn;
	const EColumnSortMode::Type Flipped = AssetSortMode == EColumnSortMode::Ascending ? EColumnSortMode::Descending : EColumnSortMode::Ascending;
	OnAssetSort(EColumnSortPriority::Primary, Column, bSame ? Flipped : EColumnSortMode::Ascending);
}

void SPjcTabUnused::OnReasonChipClicked(const EPjcUsageReason Key) {
	// All: every asset; a reason: added to the picked ones, or taken off
	if (Key == EPjcUsageReason::None) {
		ReasonFilters.Reset();
	}
	else {
		if (ReasonFilters.Contains(Key)) {
			ReasonFilters.Remove(Key);
		}
		else {
			ReasonFilters.Add(Key);
		}
		// every filter picked is all of them: All again
		const TSet<EPjcUsageReason> Keys = GetReasonKeys();
		if (Keys.Num() > 0 && Keys.Difference(ReasonFilters).Num() == 0) {
			ReasonFilters.Reset();
		}
	}
	ApplyAssetFilter();
}

TSet<EPjcUsageReason> SPjcTabUnused::GetReasonKeys() const {
	TSet<EPjcUsageReason> Keys;
	if (Set != EPjcAssetSet::Used) return Keys;

	for (const auto& Row : FolderRows) {
		if (Row->ReasonKey != EPjcUsageReason::None) Keys.Add(Row->ReasonKey);
	}
	return Keys;
}

FText SPjcTabUnused::GetWhereText() const {
	return FText::FromString(SelectedFolder.Mid(1) + (bSubfolders ? TEXT("") : TEXT(" (this folder only)")));
}

FText SPjcTabUnused::GetEmptyText() const {
	if (SetCounts.FindRef(Set) > 0) {
		return FText::FromString(TEXT("No assets ") + PjcWidgets::GetSetWord(Set) + TEXT(" here"));
	}
	return FText::FromString(Set == EPjcAssetSet::Used ? TEXT("No used assets.") : TEXT("No unused assets."));
}

void SPjcTabUnused::SaveViewState() const {
	if (!GConfig) return;

	GConfig->SetBool(PjcUnusedSection, TEXT("OnlyFoldersWithUnused"), bOnlyUnused, GEditorPerProjectIni);
	GConfig->SetBool(PjcUnusedSection, TEXT("FolderGuides"), bFolderGuides, GEditorPerProjectIni);
	GConfig->SetString(PjcUnusedSection, TEXT("FolderSort"), *FolderSortColumn.ToString(), GEditorPerProjectIni);
	GConfig->SetBool(PjcUnusedSection, TEXT("FolderSortDescending"), FolderSortMode == EColumnSortMode::Descending, GEditorPerProjectIni);
	GConfig->SetBool(PjcUnusedSection, TEXT("IncludeSubfolders"), bSubfolders, GEditorPerProjectIni);
	GConfig->SetBool(PjcUnusedSection, TEXT("GridView"), bGridView, GEditorPerProjectIni);
	GConfig->SetInt(PjcUnusedSection, TEXT("TileSize"), TileSize, GEditorPerProjectIni);
	GConfig->SetBool(PjcUnusedSection, TEXT("Thumbnails"), bThumbnails, GEditorPerProjectIni);
	GConfig->SetBool(PjcUnusedSection, TEXT("SizeMapAll"), bMapAll, GEditorPerProjectIni);
	GConfig->SetString(PjcUnusedSection, TEXT("AssetSort"), *AssetSortColumn.ToString(), GEditorPerProjectIni);
	GConfig->SetBool(PjcUnusedSection, TEXT("AssetSortDescending"), AssetSortMode == EColumnSortMode::Descending, GEditorPerProjectIni);
	TArray<FString> Columns;
	for (const FName Column : ColumnOrder) {
		Columns.Add(Column.ToString());
	}
	GConfig->SetString(PjcUnusedSection, TEXT("Columns"), *FString::Join(Columns, TEXT(",")), GEditorPerProjectIni);
}

TSharedPtr<SWidget> SPjcTabUnused::OnAssetContextMenu() {
	const TArray<FName> Packages = GetSelectedPackages();
	if (Packages.Num() == 0) return nullptr;

	FMenuBuilder Menu {true, nullptr};
	if (Set == EPjcAssetSet::Unused) {
		const FString DeleteLabel = FString::Printf(TEXT("Delete\u2026 (%s)"), *PjcFormat::Count(Packages.Num()));
		PjcWidgets::AddMenuEntry(
			Menu, EPjcMenuIcon::Delete, DeleteLabel, TEXT("Deletes the selection and unused assets that reference it"), [Packages]() {
				PjcActions::DeleteWithGroup(Packages);
			}
		);
		Menu.AddSeparator();
		AddExcludeEntries(Menu);
		Menu.AddSeparator();
	}
	if (Set == EPjcAssetSet::Unused && HasSelectedMarks()) {
		PjcWidgets::AddMenuEntry(Menu, EPjcMenuIcon::Include, TEXT("Remove mark"), TEXT("Removes the mark and returns them to Review"), [this]() {
			RemoveSelectedMarks();
		});
		Menu.AddSeparator();
	}
	if (Set == EPjcAssetSet::Used && HasSelectedExclusions()) {
		PjcWidgets::AddMenuEntry(Menu, EPjcMenuIcon::Include, TEXT("Remove exclusion"), TEXT("Removes the rules that keep the selection"), [this]() {
			RemoveSelectedExclusions();
		});
		Menu.AddSeparator();
	}
	PjcWidgets::AddMenuEntry(
		Menu, EPjcMenuIcon::Inspect, TEXT("Inspect"), TEXT("Shows in the Inspector why it is in the list"), Packages.Num() == 1, [this]() {
			InspectSelected();
		}
	);
	PjcWidgets::AddMenuEntry(Menu, EPjcMenuIcon::Browse, TEXT("Browse"), TEXT("Shows the selection in the Content Browser"), [this]() {
		BrowseSelected();
	});
	return Menu.MakeWidget();
}

FReply SPjcTabUnused::OnAssetKeyDown(const FGeometry& Geometry, const FKeyEvent& KeyEvent) {
	const bool bDeletable = Set == EPjcAssetSet::Unused;
	if (bDeletable && KeyEvent.GetKey() == EKeys::Delete && GetView()->GetNumItemsSelected() > 0) {
		PjcActions::DeleteWithGroup(GetSelectedPackages());
		return FReply::Handled();
	}
	return FReply::Unhandled();
}

TArray<FName> SPjcTabUnused::GetSelectedPackages() const {
	return SelectedPackages;
}

void SPjcTabUnused::GetFolderUnused(const FString& Path, TArray<FName>& OutPackages) const {
	const FPjcScanResult& Result = UPjcSubsystem::GetScanResult();
	TArray<int32> Indices;
	Tree.GetListed(Result, Path, true, Indices);
	OutPackages.Reset(Indices.Num());
	for (const int32 Index : Indices) {
		OutPackages.Add(Result.Assets[Index].PackageName);
	}
}

void SPjcTabUnused::OnAssetSelectionChanged(FAssetRowPtr Row, ESelectInfo::Type SelectInfo) {
	// read by the toolbar in every frame: made here once, in the order of the list
	const TArray<FAssetRowPtr> SelectedItems = GetView()->GetSelectedItems();
	const TSet<FAssetRowPtr> SelectedRows {SelectedItems};
	SelectedPackages.Reset();
	SelectedOne.Reset();
	SelectedNum = 0;
	SelectedSize = 0;
	TSet<FName> Seen;
	TSet<int32> Indices;
	for (const auto& Each : ListRows) {
		if (SelectedRows.Num() == 0) break;
		if (!SelectedRows.Contains(Each)) continue;

		++SelectedNum;
		SelectedSize += Each->Size;
		SelectedOne = Each;
		Indices.Add(Each->Index);
		if (Seen.Contains(Each->Package)) continue;

		Seen.Add(Each->Package);
		SelectedPackages.Add(Each->Package);
	}

	TArray<FName> Group;
	if (SelectedPackages.Num() > 0 && Set == EPjcAssetSet::Unused) {
		FPjcUnusedTree::GetDeleteGroup(UPjcSubsystem::GetScanResult(), SelectedPackages, Group);
	}
	NumSelectionGroup = Group.Num();
	SizeMap->SetSelected(Indices);
}

TSharedRef<SWidget> SPjcTabUnused::MakeToolbar() {
	// weak: the button in the anchor holds it
	const TSharedRef<TWeakPtr<SMenuAnchor>> ExcludeMenu = MakeShared<TWeakPtr<SMenuAnchor>>();
	const auto HasSelection = [this]() {
		return ListView.IsValid() && GetView()->GetNumItemsSelected() > 0;
	};
	const auto HasOne = [this]() {
		return ListView.IsValid() && GetView()->GetNumItemsSelected() == 1;
	};
	const auto ShownFor = [this](const bool bUnused, const bool bExcluded) {
		return [this, bUnused, bExcluded]() {
			const bool bExcludedShown = Set == EPjcAssetSet::Used && ReasonFilters.Contains(EPjcUsageReason::Excluded);
			const bool bShown = (Set == EPjcAssetSet::Unused && bUnused) || (bExcludedShown && bExcluded);
			return bShown ? EVisibility::Visible : EVisibility::Collapsed;
		};
	};
	// an action: its icon (as in the menus) and its name
	const auto Label = [](const FName Brush, const TAttribute<FText>& Text, const FSlateColor& TextColor) -> TSharedRef<SWidget> {
		// clang-format off
		return SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(FMargin {0.0f, 0.0f, 6.0f, 0.0f})
			[
				SNew(SBox).WidthOverride(14.0f).HeightOverride(14.0f)
				[
					SNew(SImage).Image(FPjcStyles::Get().GetBrush(Brush))
				]
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
			[
				SNew(STextBlock).Text(Text).ColorAndOpacity(TextColor)
			];
		// clang-format on
	};
	const auto Static = [](const TCHAR* Text) {
		return TAttribute<FText> {FText::FromString(Text)};
	};

	// clang-format off
	// the search and the actions wrap to a second line when the pane is narrow; View stays at the right
	return SNew(SBox).MinDesiredHeight(28.0f)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center)
			[
				SNew(SWrapBox).UseAllottedSize(true).InnerSlotPadding(FVector2D {6.0f, 4.0f})
				+ SWrapBox::Slot().VAlign(VAlign_Center).Padding(FMargin {0.0f, 0.0f, 2.0f, 0.0f})
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().AutoWidth()
					[
						SNew(SCheckBox)
						.Style(&PjcShim::GetToggleStyle())
						.ToolTip(PjcWidgets::MakeToolTip(TEXT("List"), TEXT("One row per asset, with columns")))
						.IsChecked_Lambda([this]() { return bGridView ? ECheckBoxState::Unchecked : ECheckBoxState::Checked; })
						.OnCheckStateChanged_Lambda([this](ECheckBoxState) { SetGridView(false); })
						[
							MakeViewIcon(TEXT("ProjectCleaner.Icon.List"))
						]
					]
					+ SHorizontalBox::Slot().AutoWidth().Padding(FMargin {2.0f, 0.0f, 0.0f, 0.0f})
					[
						SNew(SCheckBox)
						.Style(&PjcShim::GetToggleStyle())
						.ToolTip(PjcWidgets::MakeToolTip(TEXT("Grid"), TEXT("Tiles with class icons. Set their size and order in View")))
						.IsChecked_Lambda([this]() { return bGridView ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
						.OnCheckStateChanged_Lambda([this](ECheckBoxState) { SetGridView(true); })
						[
							MakeViewIcon(TEXT("ProjectCleaner.Icon.Grid"))
						]
					]
				]
				+ SWrapBox::Slot().VAlign(VAlign_Center)
				[
					SNew(SCheckBox)
					.Style(&PjcShim::GetToggleStyle())
					.ToolTip(PjcWidgets::MakeToolTip(TEXT("Filters"), TEXT("Shows the filters next to the list")))
					.Visibility_Lambda([this]() { return bNarrow ? EVisibility::Visible : EVisibility::Collapsed; })
					.IsChecked_Lambda([this]() { return bFiltersOpen ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
					.OnCheckStateChanged_Lambda([this](const ECheckBoxState State) { bFiltersOpen = State == ECheckBoxState::Checked; })
					[
						SNew(SBox).Padding(FMargin {8.0f, 3.0f})
						[
							SNew(STextBlock).Text(FText::FromString(TEXT("Filters")))
						]
					]
				]
				+ SWrapBox::Slot().VAlign(VAlign_Center)
				[
					SNew(SBox).WidthOverride_Lambda([this]() { return FOptionalSize {bNarrow ? 170.0f : 240.0f}; })
					[
						SAssignNew(AssetSearchBox, SSearchBox)
						.Style(&PjcShim::GetSearchBoxStyle())
						.HintText_Lambda([this]() { return FText::FromString(TEXT("Search ") + PjcWidgets::GetSetWord(Set) + TEXT(" assets")); })
						.OnTextChanged(this, &SPjcTabUnused::OnAssetSearchChanged)
					]
				]
				+ SWrapBox::Slot().VAlign(VAlign_Center).Padding(FMargin {2.0f, 0.0f})
				[
					SNew(SBox).WidthOverride(1.0f).HeightOverride(22.0f)
					[
						SNew(SImage).Image(FCoreStyle::Get().GetBrush("WhiteBrush")).ColorAndOpacity(PjcWidgets::GetColor("ProjectCleaner.Color.Line"))
					]
				]
				+ SWrapBox::Slot().VAlign(VAlign_Center)
				[
					SNew(SButton)
					.ButtonStyle(&FPjcStyles::Get().GetWidgetStyle<FButtonStyle>("ProjectCleaner.Button.DangerQuiet"))
#if ENGINE_MAJOR_VERSION < 5
					.ForegroundColor(FSlateColor::UseForeground())
#endif
					.ContentPadding(FMargin {8.0f, 1.0f, 10.0f, 1.0f})
					.ToolTip(PjcWidgets::MakeActionToolTip(TEXT("Deletes the selection and unused assets that reference it (Delete)"), HasSelection, TEXT("Select assets first")))
					.Visibility_Lambda(ShownFor(true, false))
					.IsEnabled_Lambda(HasSelection)
					.OnClicked_Lambda([this]() {
						PjcActions::DeleteWithGroup(GetSelectedPackages());
						return FReply::Handled();
					})
					[
						Label("ProjectCleaner.Menu.Delete", Static(TEXT("Delete\u2026")), PjcWidgets::GetColor("ProjectCleaner.Color.DangerText"))
					]
				]
				+ SWrapBox::Slot().VAlign(VAlign_Center)
				[
					// the same button as Delete next to it, opening the menu (as in the Inspector)
					SAssignNew(*ExcludeMenu, SMenuAnchor)
					.Placement(MenuPlacement_BelowAnchor)
					.Visibility_Lambda(ShownFor(true, false))
					.OnGetMenuContent(this, &SPjcTabUnused::MakeExcludeMenu)
					[
						SNew(SButton)
#if ENGINE_MAJOR_VERSION < 5
						.ButtonStyle(&PjcShim::GetButtonStyle427(false))
						.ForegroundColor(FSlateColor::UseForeground())
#endif
						.ContentPadding(FMargin {8.0f, 1.0f, 10.0f, 1.0f})
						.ToolTip(PjcWidgets::MakeActionToolTip(TEXT("Excludes the selection, its folder or its class. Clean project never deletes them"), HasSelection, TEXT("Select assets first")))
						.IsEnabled_Lambda(HasSelection)
						.OnClicked_Lambda([ExcludeMenu]() {
							if (const TSharedPtr<SMenuAnchor> Anchor = ExcludeMenu->Pin()) Anchor->SetIsOpen(!Anchor->IsOpen());
							return FReply::Handled();
						})
						[
							SNew(SHorizontalBox)
							+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
							[
								Label("ProjectCleaner.Menu.Exclude", Static(TEXT("Exclude")), FSlateColor::UseForeground())
							]
							+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(FMargin {6.0f, 0.0f, 0.0f, 0.0f})
							[
								SNew(SBox).WidthOverride(10.0f).HeightOverride(10.0f)
								[
									SNew(SImage).Image(FPjcStyles::Get().GetBrush("TreeArrow_Expanded"))
								]
							]
						]
					]
				]
				+ SWrapBox::Slot().VAlign(VAlign_Center)
				[
					SNew(SButton)
#if ENGINE_MAJOR_VERSION < 5
					.ButtonStyle(&PjcShim::GetButtonStyle427(false))
					.ForegroundColor(FSlateColor::UseForeground())
#endif
					.ContentPadding(FMargin {8.0f, 1.0f, 10.0f, 1.0f})
					.ToolTip(PjcWidgets::MakeActionToolTip(TEXT("Removes the rules that keep the selection. Next scan shows their status without the rules"), HasSelection, TEXT("Select assets first")))
					.Visibility_Lambda(ShownFor(false, true))
					.IsEnabled_Lambda(HasSelection)
					.OnClicked_Lambda([this]() {
						RemoveSelectedExclusions();
						return FReply::Handled();
					})
					[
						Label("ProjectCleaner.Menu.Include", Static(TEXT("Remove exclusion")), FSlateColor::UseForeground())
					]
				]
				// assets marked unused in Issues: the mark comes off, they are to review again
				+ SWrapBox::Slot().VAlign(VAlign_Center)
				[
					SNew(SButton)
#if ENGINE_MAJOR_VERSION < 5
					.ButtonStyle(&PjcShim::GetButtonStyle427(false))
					.ForegroundColor(FSlateColor::UseForeground())
#endif
					.ContentPadding(FMargin {8.0f, 1.0f, 10.0f, 1.0f})
					.ToolTip(PjcWidgets::MakeToolTip(FText::FromString(TEXT("Removes the mark and returns them to Review"))))
					.Visibility_Lambda([this]() { return Set == EPjcAssetSet::Unused && HasSelectedMarks() ? EVisibility::Visible : EVisibility::Collapsed; })
					.OnClicked_Lambda([this]() {
						RemoveSelectedMarks();
						return FReply::Handled();
					})
					[
						Label("ProjectCleaner.Menu.Include", Static(TEXT("Remove mark")), FSlateColor::UseForeground())
					]
				]
				+ SWrapBox::Slot().VAlign(VAlign_Center)
				[
					SNew(SButton)
#if ENGINE_MAJOR_VERSION < 5
					.ButtonStyle(&PjcShim::GetButtonStyle427(false))
					.ForegroundColor(FSlateColor::UseForeground())
#endif
					.ContentPadding(FMargin {8.0f, 1.0f, 10.0f, 1.0f})
					.ToolTip(PjcWidgets::MakeActionToolTip(TEXT("Shows in the Inspector why it is in the list"), HasOne, TEXT("Select one asset first")))
					.IsEnabled_Lambda(HasOne)
					.OnClicked_Lambda([this]() {
						InspectSelected();
						return FReply::Handled();
					})
					[
						Label("ProjectCleaner.Menu.Inspect", Static(TEXT("Inspect")), FSlateColor::UseForeground())
					]
				]
				+ SWrapBox::Slot().VAlign(VAlign_Center)
				[
					SNew(SButton)
#if ENGINE_MAJOR_VERSION < 5
					.ButtonStyle(&PjcShim::GetButtonStyle427(false))
					.ForegroundColor(FSlateColor::UseForeground())
#endif
					.ContentPadding(FMargin {8.0f, 1.0f, 10.0f, 1.0f})
					.ToolTip(PjcWidgets::MakeActionToolTip(TEXT("Shows the selection in the Content Browser"), HasSelection, TEXT("Select assets first")))
					.IsEnabled_Lambda(HasSelection)
					.OnClicked_Lambda([this]() {
						BrowseSelected();
						return FReply::Handled();
					})
					[
						Label("ProjectCleaner.Menu.Browse", Static(TEXT("Browse")), FSlateColor::UseForeground())
					]
				]
				// the selection, or what selecting is for
				+ SWrapBox::Slot().VAlign(VAlign_Center).Padding(FMargin {4.0f, 0.0f, 0.0f, 0.0f})
				[
					SNew(SBox)
					[
						SNew(SHorizontalBox)
						+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
						[
							SNew(STextBlock)
							.Text(this, &SPjcTabUnused::GetSelectionText)
							.ColorAndOpacity_Lambda([HasSelection]() { return HasSelection() ? FSlateColor::UseForeground() : FSlateColor::UseSubduedForeground(); })
						]
						+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
						[
							SNew(STextBlock)
							.Text(this, &SPjcTabUnused::GetSelectionGroupText)
							.ToolTip(PjcWidgets::MakeToolTip(FText::FromString(TEXT("Unused assets that reference the selection. Deleted with it"))))
							.ColorAndOpacity(PjcWidgets::GetColor("ProjectCleaner.Color.Yellow"))
						]
					]
				]
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Top).Padding(FMargin {6.0f, 0.0f, 0.0f, 0.0f})
			[
				SNew(SComboButton)
				.ComboButtonStyle(&PjcShim::GetComboButtonStyle())
#if ENGINE_MAJOR_VERSION < 5
				.ForegroundColor(FSlateColor::UseForeground())
#endif
				.ToolTip(PjcWidgets::MakeToolTip(FText::FromString(TEXT("View options of the list"))))
				.OnGetMenuContent(this, &SPjcTabUnused::MakeListViewMenu)
				.ButtonContent()
				[
					SNew(STextBlock).Text(FText::FromString(TEXT("View")))
				]
			]
		];
	// clang-format on
}

TSharedRef<SWidget> SPjcTabUnused::MakeListViewMenu() {
	FMenuBuilder Menu {true, nullptr};
	if (!bGridView) {
		PjcWidgets::AddMenuEntry(Menu, EPjcMenuIcon::Reset, TEXT("Reset columns"), TEXT("Puts asset list columns back in default order"), [this]() {
			ColumnOrder = GetDefaultColumns();
			SaveViewState();
			RebuildHeader();
		});
		return Menu.MakeWidget();
	}

	// the grid: the size of the tiles, then their order (the list's sort)
	for (int32 Size = 0; Size < 4; ++Size) {
		const FUIAction Action {
		  FExecuteAction::CreateLambda([this, Size]() {
			  TileSize = Size;
			  SaveViewState();
			  TileView->RequestListRefresh();
		  }),
		  FCanExecuteAction {},
		  FIsActionChecked::CreateLambda([this, Size]() {
			  return TileSize == Size;
		  })
		};
		Menu.AddMenuEntry(
			FText::FromString(PjcUnusedTileNames[Size]), FText::GetEmpty(), FSlateIcon {}, Action, NAME_None, EUserInterfaceActionType::RadioButton
		);
	}
	Menu.AddSeparator();
	{
		const FUIAction Action {
		  FExecuteAction::CreateLambda([this]() {
			  bThumbnails = !bThumbnails;
			  SaveViewState();
			  TileView->RebuildList();
		  }),
		  FCanExecuteAction {},
		  FIsActionChecked::CreateLambda([this]() {
			  return bThumbnails;
		  })
		};
		const TCHAR* TipText = TEXT("Shows the thumbnails saved in the asset files, as the Content Browser does. ")
			TEXT("Loaded assets show a live preview on hover. Other assets are not loaded.");
		const FText Tip = FText::FromString(TipText);
		Menu.AddMenuEntry(FText::FromString(TEXT("Thumbnails")), Tip, FSlateIcon {}, Action, NAME_None, EUserInterfaceActionType::ToggleButton);
	}
	Menu.AddSeparator();
	const FName OrderColumns[] = {PjcUnusedColName, PjcUnusedColReason, PjcUnusedColClass, PjcUnusedColAssetSize, PjcUnusedColPath};
	const TCHAR* OrderNames[] = {TEXT("Name"), TEXT("Reason"), TEXT("Class"), TEXT("Size"), TEXT("Folder")};
	for (int32 Order = 0; Order < UE_ARRAY_COUNT(OrderColumns); ++Order) {
		const FName Column = OrderColumns[Order];
		const bool bOn = AssetSortColumn == Column;
		const FString Direction = bOn ? (AssetSortMode == EColumnSortMode::Ascending ? TEXT(" \u25B2") : TEXT(" \u25BC")) : FString {};
		const FUIAction Action {
		  FExecuteAction::CreateLambda([this, Column]() {
			  SortByColumn(Column);
		  }),
		  FCanExecuteAction {},
		  FIsActionChecked::CreateLambda([this, Column]() {
			  return AssetSortColumn == Column;
		  })
		};
		const FText Label = FText::FromString(FString {TEXT("Sort by ")} + OrderNames[Order] + Direction);
		const FText Tip = FText::FromString(TEXT("Click again to reverse the order"));
		Menu.AddMenuEntry(Label, Tip, FSlateIcon {}, Action, NAME_None, EUserInterfaceActionType::RadioButton);
	}
	return Menu.MakeWidget();
}

TSharedPtr<SListView<SPjcTabUnused::FAssetRowPtr>> SPjcTabUnused::GetView() const {
	if (bGridView && TileView.IsValid()) return TileView;
	return ListView;
}

void SPjcTabUnused::SetGridView(const bool bGrid) {
	if (bGrid == bGridView) return;

	// the selection goes along
	TSet<FName> Selected;
	for (const auto& Row : GetView()->GetSelectedItems()) {
		Selected.Add(Row->Package);
	}
	bGridView = bGrid;
	SaveViewState();
	ApplyAssetFilter();
	SelectPackages(Selected);
}

void SPjcTabUnused::SelectPackages(const TSet<FName>& Packages) {
	TArray<FAssetRowPtr> Wanted;
	for (const auto& Row : ListRows) {
		if (Packages.Contains(Row->Package)) Wanted.Add(Row);
	}
	// at once: the view tells every change of its selection
	const TSharedPtr<SListView<FAssetRowPtr>> View = GetView();
	View->ClearSelection();
	if (Wanted.Num() > 0) View->SetItemSelection(Wanted, true, ESelectInfo::Direct);
}

float SPjcTabUnused::GetTileWidth() const {
	// the tiles fill the line: as many of the chosen size as fit, each grown to share what is left
	const float Size = PjcUnusedTileWidths[FMath::Clamp(TileSize, 0, 3)];
	const float Available = TileBox.IsValid() ? TileBox->GetCachedGeometry().GetLocalSize().X - PjcUnusedTileScrollbar : 0.0f;
	if (Available < 2.0f * (Size + PjcUnusedTileGap)) return Size;

	const int32 Columns = FMath::FloorToInt(Available / (Size + PjcUnusedTileGap));
	return FMath::Min(FMath::FloorToFloat(Available / Columns) - PjcUnusedTileGap, Size * 1.5f);
}

FReply SPjcTabUnused::OnKeyDown(const FGeometry& Geometry, const FKeyEvent& KeyEvent) {
	// the grid has no key handler of its own (Delete)
	return bGridView ? OnAssetKeyDown(Geometry, KeyEvent) : SCompoundWidget::OnKeyDown(Geometry, KeyEvent);
}

TSharedRef<SWidget> SPjcTabUnused::MakeTileImage(const FPjcUnusedAssetRow& Row) {
	const FPjcScanResult& Result = UPjcSubsystem::GetScanResult();
	if (bThumbnails && Result.Assets.IsValidIndex(Row.Index)) {
		if (!ThumbnailPool.IsValid()) {
#if ENGINE_MAJOR_VERSION < 5
			ThumbnailPool = MakeShared<FAssetThumbnailPool>(1024, true);
#else
			ThumbnailPool = MakeShared<FAssetThumbnailPool>(1024);
#endif
		}
		// the editor's thumbnail: saved in the asset file, live on hover for assets in memory
		const TSharedRef<FAssetThumbnail> Thumbnail = MakeShared<FAssetThumbnail>(Result.Assets[Row.Index], 256, 256, ThumbnailPool);
		FAssetThumbnailConfig Config;
		Config.bAllowFadeIn = false;
		Config.bAllowHintText = false;
		Config.ThumbnailLabel = EThumbnailLabel::NoLabel;
		// clang-format off
		return SNew(SBox)
			.WidthOverride_Lambda([this]() { return GetTileWidth() - 4.0f; })
			.HeightOverride_Lambda([this]() { return GetTileWidth() - 4.0f; })
			[
				Thumbnail->MakeThumbnailWidget(Config)
			];
		// clang-format on
	}
	// clang-format off
	return SNew(SBox)
		.WidthOverride_Lambda([this]() { return GetTileWidth() * 0.46f; })
		.HeightOverride_Lambda([this]() { return GetTileWidth() * 0.46f; })
		[
			SNew(SImage).Image(Row.Thumb ? Row.Thumb : Row.Icon)
		];
	// clang-format on
}

TSharedRef<ITableRow> SPjcTabUnused::OnGenerateAssetTile(FAssetRowPtr Row, const TSharedRef<STableViewBase>& Table) {
	CountGroup(*Row);
	// explicit colors: a selected table row turns the foreground dark
	const FSlateColor Muted {PjcWidgets::GetColor("ProjectCleaner.Color.Muted")};
	const FLinearColor ColorText = PjcWidgets::GetColor("ProjectCleaner.Color.Text");
	const FString Tip = FString::Printf(TEXT("%s\n%s \u00B7 %s\n%s"), *Row->Name, *Row->ClassLabel, *PjcFormat::Size(Row->Size), *Row->Reason);
	// clang-format off
	const TSharedRef<STableRow<FAssetRowPtr>> TileRow = SNew(STableRow<FAssetRowPtr>, Table)
		.Style(&FPjcStyles::Get().GetWidgetStyle<FTableRowStyle>("ProjectCleaner.TileRow"))
		.Padding(FMargin {0.0f, 0.0f, PjcUnusedTileGap, PjcUnusedTileGap})
		.ToolTip(PjcWidgets::MakeToolTip(FText::FromString(Tip)));
	// clang-format on

	const TWeakPtr<STableRow<FAssetRowPtr>> WeakRow = TileRow;
	const auto IsSelected = [WeakRow]() {
		const TSharedPtr<STableRow<FAssetRowPtr>> Pinned = WeakRow.Pin();
		return Pinned.IsValid() && Pinned->IsSelected();
	};
	const auto IsHovered = [WeakRow]() {
		const TSharedPtr<STableRow<FAssetRowPtr>> Pinned = WeakRow.Pin();
		return Pinned.IsValid() && Pinned->IsHovered();
	};
	const FLinearColor ColorAccent = PjcWidgets::GetColor("ProjectCleaner.Color.Accent");
	const FLinearColor ColorLine = PjcWidgets::GetColor("ProjectCleaner.Color.Line");
	const FLinearColor ColorHover = FLinearColor {FColor::FromHex(TEXT("#5A6068"))};
	const FLinearColor ColorCard = PjcWidgets::GetColor("ProjectCleaner.Color.Header");
	const FLinearColor ColorMarked = PjcWidgets::GetColor("ProjectCleaner.Color.Marked");
	// clang-format off
	TileRow->SetContent(
		SNew(SBorder)
		.BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush"))
		.BorderBackgroundColor_Lambda([IsSelected, IsHovered, ColorAccent, ColorLine, ColorHover]() {
			return FSlateColor {IsSelected() ? ColorAccent : (IsHovered() ? ColorHover : ColorLine)};
		})
		.Padding(FMargin {1.0f})
		[
			// a second line of the border: blue too when selected, so the selection reads at a glance (2 px)
			SNew(SBorder)
			.BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush"))
			.BorderBackgroundColor_Lambda([IsSelected, ColorAccent, ColorCard]() { return FSlateColor {IsSelected() ? ColorAccent : ColorCard}; })
			.Padding(FMargin {1.0f})
			[
			SNew(SBorder)
			.BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush"))
			.BorderBackgroundColor_Lambda([IsSelected, ColorCard, ColorMarked]() { return FSlateColor {IsSelected() ? ColorMarked : ColorCard}; })
			.Padding(FMargin {0.0f})
			[
				SNew(SVerticalBox)
				// the class icon on a square, the class color under it
				+ SVerticalBox::Slot().AutoHeight()
				[
					SNew(SBox)
					.HeightOverride_Lambda([this]() { return GetTileWidth() - 4.0f; })
					[
						SNew(SBorder)
						.BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush"))
						.BorderBackgroundColor(PjcWidgets::GetColor("ProjectCleaner.Color.Recess"))
						.HAlign(HAlign_Center)
						.VAlign(VAlign_Center)
						[
							MakeTileImage(*Row)
						]
					]
				]
				+ SVerticalBox::Slot().AutoHeight()
				[
					SNew(SBox).HeightOverride(3.0f)
					[
						SNew(SImage).Image(FCoreStyle::Get().GetBrush("WhiteBrush")).ColorAndOpacity(Row->Color)
					]
				]
				// the name on up to two lines, then class and size
				+ SVerticalBox::Slot().AutoHeight().Padding(FMargin {6.0f, 4.0f, 6.0f, 0.0f})
				[
					SNew(SBox).HeightOverride(30.0f).Clipping(EWidgetClipping::ClipToBounds)
					[
						SNew(STextBlock)
						.Text(FText::FromString(Row->Name))
						.HighlightText_Lambda([this]() { return FText::FromString(AssetSearch); })
						.AutoWrapText(true)
						.WrappingPolicy(ETextWrappingPolicy::AllowPerCharacterWrapping)
						.Font(FPjcStyles::GetFont("Regular", 9))
						.ColorAndOpacity_Lambda([IsSelected, ColorText]() { return FSlateColor {IsSelected() ? FLinearColor::White : ColorText}; })
					]
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(FMargin {6.0f, 2.0f, 6.0f, 5.0f})
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center)
					[
						SNew(SBox)
						.Clipping(EWidgetClipping::ClipToBounds)
						.Visibility_Lambda([this]() { return TileSize > 0 ? EVisibility::Visible : EVisibility::Collapsed; })
						[
							SNew(STextBlock).Text(FText::FromString(Row->ClassLabel)).Font(FPjcStyles::GetFont("Regular", 8)).ColorAndOpacity(Muted)
						]
					]
					+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(FMargin {6.0f, 0.0f, 0.0f, 0.0f})
					[
						SNew(STextBlock).Text(FText::FromString(PjcFormat::Size(Row->Size))).Font(PjcWidgets::GetFontMono(8)).ColorAndOpacity(Muted)
					]
				]
			]
			]
		]
	);
	// clang-format on
	return TileRow;
}

TSharedRef<SWidget> SPjcTabUnused::MakeExcludeMenu() {
	FMenuBuilder Menu {true, nullptr};
	AddExcludeEntries(Menu);
	return Menu.MakeWidget();
}

void SPjcTabUnused::AddExcludeEntries(FMenuBuilder& Menu) {
	TSet<FString> ClassLabels;
	int32 NumSelected = 0;
	for (const auto& Row : ListRows) {
		if (GetView()->IsItemSelected(Row)) {
			ClassLabels.Add(Row->ClassLabel);
			++NumSelected;
		}
	}
	const bool bOneClass = ClassLabels.Num() == 1;
	const FString ClassText = bOneClass ? TEXT("class ") + ClassLabels.Array()[0] : PjcFormat::Plural(ClassLabels.Num(), TEXT("class"));
	int32 Slash = INDEX_NONE;
	SelectedFolder.FindLastChar(TEXT('/'), Slash);
	const FString FolderName = SelectedFolder.Mid(Slash + 1);

	const FString Verb = TEXT("Exclude");
	const FString AssetsLabel = FString::Printf(TEXT("%s assets (%s)"), *Verb, *PjcFormat::Count(NumSelected));
	PjcWidgets::AddMenuEntry(
		Menu, EPjcMenuIcon::Exclude, AssetsLabel, TEXT("Counts them as used and never deletes them. Saved to Config/DefaultEditor.ini"), [this]() {
			ExcludeSelectedAssets();
		}
	);
	const FString FolderLabel = Verb + TEXT(" folder ") + FolderName;
	PjcWidgets::AddMenuEntry(
		Menu, EPjcMenuIcon::Exclude, FolderLabel, TEXT("Excludes all assets in the selected folder. Saved to Config/DefaultEditor.ini"), [this]() {
			ExcludeFolder(SelectedFolder);
		}
	);
	const FString ClassLabel = Verb + TEXT(" ") + ClassText;
	const TCHAR* ClassTip = bOneClass ? TEXT("Excludes all assets of the class. Saved to Config/DefaultEditor.ini")
									  : TEXT("Excludes all assets of the classes. Saved to Config/DefaultEditor.ini");
	PjcWidgets::AddMenuEntry(Menu, EPjcMenuIcon::Exclude, ClassLabel, ClassTip, [this]() {
		ExcludeSelectedClasses();
	});
}

void SPjcTabUnused::ExcludeSelectedAssets() {
	const FPjcScanResult& Result = UPjcSubsystem::GetScanResult();
	TArray<FString> Assets;
	for (const auto& Row : ListRows) {
		if (GetView()->IsItemSelected(Row)) {
			Assets.Add(PjcShim::GetObjectPathString(Result.Assets[Row->Index]));
		}
	}
	if (Assets.Num() == 0) return;

	const TCHAR* Plural = Assets.Num() == 1 ? TEXT("") : TEXT("s");
	const TCHAR* Done = TEXT("Excluded");
	PjcActions::Exclude({}, {}, Assets, FString::Printf(TEXT("%s %s asset%s"), Done, *PjcFormat::Count(Assets.Num()), Plural));
}

void SPjcTabUnused::ExcludeSelectedClasses() {
	const FPjcScanResult& Result = UPjcSubsystem::GetScanResult();
	TArray<FString> Classes;
	TArray<FString> Labels;
	for (const auto& Row : ListRows) {
		const UClass* AssetClass = GetView()->IsItemSelected(Row) ? Result.Assets[Row->Index].GetClass() : nullptr;
		if (AssetClass && !Classes.Contains(AssetClass->GetPathName())) {
			Classes.Add(AssetClass->GetPathName());
			Labels.Add(Row->ClassLabel);
		}
	}
	if (Classes.Num() == 0) return;

	PjcActions::Exclude({}, Classes, {}, TEXT("Excluded ") + FString::Join(Labels, TEXT(", ")));
}

void SPjcTabUnused::ExcludeFolder(const FString& Path) {
	const TCHAR* Done = TEXT("Excluded");
	PjcActions::Exclude({Path}, {}, {}, FString::Printf(TEXT("%s folder %s"), Done, *Path));
}

bool SPjcTabUnused::HasSelectedExclusions() const {
	const FPjcScanResult& Result = UPjcSubsystem::GetScanResult();
	for (const FName Package : GetSelectedPackages()) {
		if (Result.Excluded.Contains(Package)) return true;
	}
	return false;
}

void SPjcTabUnused::RemoveSelectedExclusions() {
	const FPjcScanResult& Result = UPjcSubsystem::GetScanResult();
	TArray<FString> Folders;
	TArray<FString> Classes;
	TArray<FString> Assets;
	for (const FName Package : GetSelectedPackages()) {
		const FPjcExclusion* Exclusion = Result.Excluded.Find(Package);
		if (!Exclusion) continue;

		TArray<FString>& RulesOfKind = Exclusion->Kind == EPjcExclusionKind::Class ? Classes : Assets;
		TArray<FString>& Rules = Exclusion->Kind == EPjcExclusionKind::Folder ? Folders : RulesOfKind;
		Rules.AddUnique(Exclusion->Value);
	}
	if (Folders.Num() + Classes.Num() + Assets.Num() == 0) return;

	// folder and class rules keep other assets too: they go only after a confirm
	if (Folders.Num() + Classes.Num() > 0) {
		TArray<FString> Rules = Folders;
		for (const auto& Class : Classes) {
			Rules.Add(FSoftObjectPath {Class}.GetAssetName());
		}
		const FString Message = TEXT("These rules keep other assets too:\n\n") + FString::Join(Rules, TEXT("\n")) + TEXT("\n\nRemove them?");
		const FText Title = FText::FromString(TEXT("Remove exclusion"));
		if (PjcShim::ShowDialog(Title, FText::FromString(Message), EAppMsgType::YesNo) != EAppReturnType::Yes) return;
	}

	const int32 NumRules = Folders.Num() + Classes.Num() + Assets.Num();
	const TCHAR* Plural = NumRules == 1 ? TEXT("") : TEXT("s");
	PjcActions::RemoveExclusions(Folders, Classes, Assets, FString::Printf(TEXT("Removed %s exclusion%s"), *PjcFormat::Count(NumRules), Plural));
}

void SPjcTabUnused::InspectSelected() const {
	const TArray<FName> Packages = GetSelectedPackages();
	if (Packages.Num() == 1) {
		PjcTabs::Inspect(TabManager, Packages[0]);
	}
}

void SPjcTabUnused::BrowseSelected() const {
	const FPjcScanResult& Result = UPjcSubsystem::GetScanResult();
	TArray<FAssetData> Assets;
	for (const auto& Row : ListRows) {
		if (GetView()->IsItemSelected(Row)) {
			Assets.Add(Result.Assets[Row->Index]);
		}
	}
	if (Assets.Num() > 0) {
		UPjcSubsystem::GetModuleContentBrowser().Get().SyncBrowserToAssets(Assets);
	}
}

FText SPjcTabUnused::GetSelectionText() const {
	if (!ListView.IsValid() || GetView()->GetNumItemsSelected() == 0) {
		if (Set == EPjcAssetSet::Used) {
			const bool bExcluded = ReasonFilters.Contains(EPjcUsageReason::Excluded);
			return FText::FromString(bExcluded ? TEXT("Select assets to remove their exclusion") : TEXT("Select an asset to inspect"));
		}
		return FText::FromString(TEXT("Select assets to delete, exclude or inspect"));
	}

	const FString Size = PjcFormat::Size(SelectedSize);
	if (SelectedNum == 1 && SelectedOne.IsValid()) {
		const FPjcUnusedAssetRow& One = *SelectedOne;
		const FString Held = One.Holder.IsEmpty() ? FString {} : TEXT(" \u00B7 delete failed: ") + One.Holder;
		return FText::FromString(FString::Printf(TEXT("%s \u00B7 %s \u00B7 %s%s"), *One.Name, *One.ClassLabel, *Size, *Held));
	}
	return FText::FromString(FString::Printf(TEXT("%s selected \u00B7 %s"), *PjcFormat::Count(SelectedNum), *Size));
}

FText SPjcTabUnused::GetSelectionGroupText() const {
	if (NumSelectionGroup == 0 || !ListView.IsValid() || GetView()->GetNumItemsSelected() == 0) return FText::GetEmpty();

	return FText::FromString(FString::Printf(TEXT("  \u00B7  +%s deleted with them"), *PjcFormat::Count(NumSelectionGroup)));
}

TSharedRef<SWidget> SPjcTabUnused::MakeMapBar() {
	const auto AreaToggle = [this](const FString& Label, const bool bAll, const FString& ToolTip) {
		// clang-format off
		return SNew(SCheckBox)
			.Style(&PjcShim::GetToggleStyle())
			.ToolTip(PjcWidgets::MakeToolTip(FText::FromString(ToolTip)))
			.IsChecked_Lambda([this, bAll]() { return bMapAll == bAll ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
			.OnCheckStateChanged_Lambda([this, bAll](ECheckBoxState) {
				bMapAll = bAll;
				SaveViewState();
				RefreshMap();
			})
			[
				SNew(SBox).Padding(FMargin {8.0f, 0.0f})
				[
					SNew(STextBlock).Text(FText::FromString(Label))
				]
			];
		// clang-format on
	};

	// clang-format off
	return SNew(SBox)
		.Visibility_Lambda([this]() { return bMapView ? EVisibility::Visible : EVisibility::Collapsed; })
		.Padding(FMargin {10.0f, 2.0f, 8.0f, 2.0f})
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center)
			[
				SAssignNew(Breadcrumb, SHorizontalBox)
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(FMargin {8.0f, 0.0f, 6.0f, 0.0f})
			[
				SNew(STextBlock).Text(FText::FromString(TEXT("Area:"))).ColorAndOpacity(PjcWidgets::GetColor("ProjectCleaner.Color.Muted"))
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
			[
				AreaToggle(TEXT("Listed"), false, TEXT("Only listed assets take space"))
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
			[
				AreaToggle(TEXT("All"), true, TEXT("All assets. Folder color shows the share of listed assets"))
			]
		];
	// clang-format on
}

TSharedRef<SWidget> SPjcTabUnused::MakeMapLegend() const {
	const auto Entry = [](const FLinearColor& Color, const FString& Label) {
		// clang-format off
		return SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(FMargin {0.0f, 0.0f, 5.0f, 0.0f})
			[
				PjcWidgets::MakeSwatch(Color)
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(FMargin {0.0f, 0.0f, 14.0f, 0.0f})
			[
				SNew(STextBlock).Text(FText::FromString(Label)).ColorAndOpacity(FSlateColor::UseSubduedForeground())
			];
		// clang-format on
	};

	// clang-format off
	return SNew(SBox).Visibility_Lambda([this]() { return bMapView ? EVisibility::Visible : EVisibility::Collapsed; })
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth()
			[
				SNew(SBox).Visibility_Lambda([this]() { return Set == EPjcAssetSet::Unused ? EVisibility::Visible : EVisibility::Collapsed; })
				[
					Entry(PjcWidgets::GetSetColors(EPjcAssetSet::Unused).Box, TEXT("Unused asset"))
				]
			]
			+ SHorizontalBox::Slot().AutoWidth()
			[
				SNew(SBox).Visibility_Lambda([this]() { return Set == EPjcAssetSet::Used ? EVisibility::Visible : EVisibility::Collapsed; })
				[
					Entry(PjcWidgets::GetSetColors(EPjcAssetSet::Used).Box, TEXT("Used asset"))
				]
			]
			+ SHorizontalBox::Slot().AutoWidth()
			[
				SNew(SBox).Visibility_Lambda([this]() { return bMapAll ? EVisibility::Visible : EVisibility::Collapsed; })
				[
					Entry(PjcWidgets::GetColor(Set == EPjcAssetSet::Unused ? FName {"ProjectCleaner.Color.UsedQuiet"} : FName {"ProjectCleaner.Color.Hover"}), TEXT("Other asset"))
				]
			]
			+ SHorizontalBox::Slot().AutoWidth()
			[
				SNew(STextBlock)
				.Text_Lambda([this]() {
					return FText::FromString(bMapAll ? TEXT("Folder color shows the share of listed assets") : TEXT("Folder size shows listed assets"));
				})
				.ColorAndOpacity(FSlateColor::UseSubduedForeground())
			]
		];
	// clang-format on
}

void SPjcTabUnused::SetMapView(const bool bMap) {
	bMapView = bMap;
	SaveViewState();
	RefreshMap();
}

void SPjcTabUnused::RefreshMap() {
	if (!SizeMap.IsValid()) return;

	SizeMap->SetFolder(&UPjcSubsystem::GetScanResult(), Tree.Find(SelectedFolder), bMapAll, Set);
	RebuildBreadcrumb();
}

void SPjcTabUnused::RebuildBreadcrumb() {
	if (!Breadcrumb.IsValid()) return;

	Breadcrumb->ClearChildren();
	TArray<TSharedPtr<FPjcUnusedFolder>> Chain;
	for (TSharedPtr<FPjcUnusedFolder> Folder = Tree.Find(SelectedFolder); Folder.IsValid(); Folder = Folder->Parent.Pin()) {
		Chain.Insert(Folder, 0);
	}
	for (int32 Index = 0; Index < Chain.Num(); ++Index) {
		const TSharedPtr<FPjcUnusedFolder> Folder = Chain[Index];
		const FText Name = FText::FromString(Folder->IsRoot() ? Folder->Path.Mid(1) : Folder->Name);
		if (Index == Chain.Num() - 1) {
			// clang-format off
			Breadcrumb->AddSlot().AutoWidth().VAlign(VAlign_Center)
			[
				SNew(STextBlock).Text(Name)
			];
			// clang-format on
			continue;
		}

		const FString Path = Folder->Path;
		// clang-format off
		Breadcrumb->AddSlot().AutoWidth().VAlign(VAlign_Center)
		[
			SNew(SHyperlink)
			.Text(Name)
			.OnNavigate_Lambda([this, Path]() {
				SelectFolder(Path);
			})
		];
		Breadcrumb->AddSlot().AutoWidth().VAlign(VAlign_Center).Padding(FMargin {4.0f, 0.0f})
		[
			SNew(STextBlock).Text(FText::FromString(TEXT("\u203A"))).ColorAndOpacity(FSlateColor::UseSubduedForeground())
		];
		// clang-format on
	}
}

void SPjcTabUnused::OnMapAssetClicked(int32 Index, bool bAdd) {
	const FPjcScanResult& Result = UPjcSubsystem::GetScanResult();
	if (!Result.Assets.IsValidIndex(Index)) return;

	const FName Package = Result.Assets[Index].PackageName;
	const auto FindRow = [this, Package]() {
		const FAssetRowPtr* Found = ListRows.FindByPredicate([Package](const FAssetRowPtr& Row) {
			return Row->Package == Package;
		});
		return Found ? *Found : FAssetRowPtr {};
	};
	if (!FindRow().IsValid()) {
		// assets of subfolders are listed only with Subfolders on; filters off, the selection stays
		TArray<FName> Kept;
		for (const auto& Row : GetView()->GetSelectedItems()) {
			Kept.Add(Row->Package);
		}
		if (!bSubfolders) {
			bSubfolders = true;
			SaveViewState();
			RefreshAssets();
		}
		ClearFilters();
		if (bAdd) SelectPackages(TSet<FName> {Kept});
	}

	const FAssetRowPtr Row = FindRow();
	if (!Row.IsValid()) return;

	if (bAdd) {
		// Ctrl or Shift click: as Ctrl click in the list
		GetView()->SetItemSelection(Row, !GetView()->IsItemSelected(Row), ESelectInfo::OnMouseClick);
	}
	else {
		GetView()->SetSelection(Row);
	}
	GetView()->RequestScrollIntoView(Row);
}

void SPjcTabUnused::SelectAssets(const TArray<FName>& Packages) {
	const FPjcScanResult& Result = UPjcSubsystem::GetScanResult();
	TArray<FName> Scanned;
	for (const FName Package : Packages) {
		if (Result.Usage.Contains(Package)) Scanned.Add(Package);
	}
	if (Scanned.Num() == 0) return;

	const bool bUnused = Scanned.ContainsByPredicate([&Result](const FName Package) {
		return !Result.IsUsed(Package);
	});
	ShowSet(bUnused ? EPjcAssetSet::Unused : EPjcAssetSet::Used);

	// the folder they all are in, with subfolders: the root of the first when they share none
	FString Common = FPackageName::GetLongPackagePath(Scanned[0].ToString());
	for (const FName Package : Scanned) {
		const FString Path = FPackageName::GetLongPackagePath(Package.ToString());
		while (!Common.IsEmpty() && Path != Common && !Path.StartsWith(Common + TEXT("/"))) {
			Common = FPackageName::GetLongPackagePath(Common);
		}
	}
	if (Common.IsEmpty()) {
		const FString First = FPackageName::GetLongPackagePath(Scanned[0].ToString());
		const int32 Slash = First.Find(TEXT("/"), ESearchCase::CaseSensitive, ESearchDir::FromStart, 1);
		Common = Slash > 0 ? First.Left(Slash) : First;
	}
	if (!bSubfolders) {
		bSubfolders = true;
		SaveViewState();
	}
	SelectFolder(Common);
	RefreshAssets();
	ClearFilters();

	const TSharedPtr<SListView<FAssetRowPtr>> View = GetView();
	if (!View.IsValid()) return;

	const TSet<FName> Wanted {Scanned};
	SelectPackages(Wanted);
	const FAssetRowPtr* First = ListRows.FindByPredicate([&Wanted](const FAssetRowPtr& Row) {
		return Wanted.Contains(Row->Package);
	});
	if (First) View->RequestScrollIntoView(*First);
}

bool SPjcTabUnused::HasSelectedMarks() const {
	const FPjcScanResult& Result = UPjcSubsystem::GetScanResult();
	return SelectedPackages.ContainsByPredicate([&Result](const FName Package) {
		return Result.MarkedUnusedRoots.Contains(Package);
	});
}

void SPjcTabUnused::RemoveSelectedMarks() {
	const FPjcScanResult& Result = UPjcSubsystem::GetScanResult();
	TArray<FName> Marked = GetSelectedPackages();
	Marked.RemoveAll([&Result](const FName Package) {
		return !Result.MarkedUnusedRoots.Contains(Package);
	});
	PjcActions::RemoveMarks(Marked);
}
