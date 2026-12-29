// Copyright Ashot Barkhudaryan. All Rights Reserved.

#include "Slate/PjcInspectorWidgets.h"
#include "Slate/PjcWidgets.h"
#include "Slate/SPjcTable.h"
#include "PjcFormat.h"
#include "PjcShim.h"
#include "PjcStyles.h"
#include "PjcSubsystem.h"
// Engine Headers
#include "ContentBrowserModule.h"
#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "HAL/PlatformApplicationMisc.h"
#include "IContentBrowserSingleton.h"
#include "Misc/PackageName.h"
#include "Styling/CoreStyle.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Notifications/SNotificationList.h"
#include "Widgets/Text/STextBlock.h"

TArray<FName> FPjcInspectorContext::GetUnread(const TArray<FName>& Holders) const {
	TArray<FName> Out;
	TSet<FName> Seen;
	for (const FName Holder : Holders) {
		bool bKnown = false;
		Seen.Add(Holder, &bKnown);
		if (!bKnown && !Locations.IsRead(Holder) && FPjcLocationReader::CanRead(Holder)) Out.Add(Holder);
	}
	return Out;
}

namespace PjcInspectorUi
{
	FSlateFontInfo GetTextFont() {
		return FCoreStyle::Get().GetWidgetStyle<FTextBlockStyle>("NormalText").Font;
	}

	FString GetName(const FName Package) {
		return FPackageName::GetShortName(Package);
	}

	const TCHAR* GetStatusText(const EPjcAssetStatus Status, const bool bScanned) {
		if (!bScanned) return TEXT("Not scanned");
		switch (Status) {
			case EPjcAssetStatus::Unused :	   return TEXT("Unused");
			case EPjcAssetStatus::EditorOnly : return TEXT("Editor only");
			case EPjcAssetStatus::Review :	   return TEXT("Review");
			default :						   return TEXT("Used");
		}
	}

	FLinearColor GetStatusColor(const EPjcAssetStatus Status, const bool bScanned) {
		if (!bScanned) return PjcWidgets::GetColor("ProjectCleaner.Color.Muted");
		switch (Status) {
			case EPjcAssetStatus::Unused :	   return PjcWidgets::GetColor("ProjectCleaner.Color.Red");
			case EPjcAssetStatus::EditorOnly : return PjcWidgets::GetColor("ProjectCleaner.Color.Editor");
			case EPjcAssetStatus::Review :	   return PjcWidgets::GetColor("ProjectCleaner.Color.Review");
			default :						   return PjcWidgets::GetColor("ProjectCleaner.Color.Ok");
		}
	}

	const TCHAR* GetKindText(const EPjcLinkKind Kind) {
		switch (Kind) {
			case EPjcLinkKind::Soft :		return TEXT("Soft");
			case EPjcLinkKind::EditorOnly : return TEXT("Editor only");
			default :						return TEXT("Hard");
		}
	}

	const TCHAR* GetKindToolTip(const EPjcLinkKind Kind) {
		switch (Kind) {
			case EPjcLinkKind::Soft :		return TEXT("Loads on demand, by path");
			case EPjcLinkKind::EditorOnly : return TEXT("Only the editor needs it. It does not bring the asset into the game");
			default :						return TEXT("Loads together with the asset");
		}
	}

	TSharedRef<SWidget> MakeKind(const EPjcLinkKind Kind) {
		const FName Color = Kind == EPjcLinkKind::Soft ? TEXT("SoftLink") : Kind == EPjcLinkKind::EditorOnly ? TEXT("EditorLink") : TEXT("Muted");
		return MakeText(GetKindText(Kind), Color, GetKindToolTip(Kind));
	}

	TSharedRef<SWidget>
	MakeAsset(const FAssetData& Asset, const FName Package, const TSharedPtr<FAssetThumbnailPool>& Pool, const TAttribute<FText>& Highlight) {
		const PjcWidgets::FAssetType& Type = PjcWidgets::GetAssetType(Asset);
		// the text that marks a search cannot end with an ellipsis
		TSharedRef<SWidget> Name = SNew(SPjcFitText).Text(GetName(Package)).Font(GetTextFont());
		if (Highlight.IsBound()) {
			Name = SNew(STextBlock).Text(FText::FromString(GetName(Package))).HighlightText(Highlight).Clipping(EWidgetClipping::ClipToBounds);
		}
		// clang-format off
		return SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(FMargin {0.0f, 0.0f, 6.0f, 0.0f})
			[
				SNew(SBox).WidthOverride(3.0f).HeightOverride(18.0f)
				[
					SNew(SImage).Image(FCoreStyle::Get().GetBrush("WhiteBrush")).ColorAndOpacity(Type.Color)
				]
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(FMargin {0.0f, 0.0f, 7.0f, 0.0f})
			[
				SNew(SBox).WidthOverride(18.0f).HeightOverride(18.0f)
				[
					Asset.IsValid() ? PjcWidgets::MakeThumbnail(Asset, Pool) : SNullWidget::NullWidget
				]
			]
			+ SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center)
			[
				Name
			];
		// clang-format on
	}

	TSharedRef<SWidget> MakeText(const FString& Text, const FName Color, const FString& ToolTip) {
		const FName Key {*(TEXT("ProjectCleaner.Color.") + Color.ToString())};
		// clang-format off
		return SNew(STextBlock)
			.Text(FText::FromString(Text))
			.ToolTip(PjcWidgets::MakeToolTip(FText::FromString(ToolTip)))
			.ColorAndOpacity(Color.IsNone() ? FSlateColor::UseForeground() : FSlateColor {PjcWidgets::GetColor(Key)});
		// clang-format on
	}

	TSharedRef<SWidget> MakeLink(const FString& Text, const FString& ToolTip, const FName Color, TFunction<void()> OnClick) {
		const FLinearColor Normal = PjcWidgets::GetColor(FName {*(TEXT("ProjectCleaner.Color.") + Color.ToString())});
		const FLinearColor Lit = PjcWidgets::GetColor("ProjectCleaner.Color.Link");
		// clang-format off
		const TSharedRef<SButton> Button = SNew(SButton)
			.ButtonStyle(&PjcShim::GetStyle().GetWidgetStyle<FButtonStyle>(TEXT("NoBorder")))
			.ContentPadding(FMargin {0.0f})
			.Cursor(EMouseCursor::Hand)
			.ToolTip(PjcWidgets::MakeToolTip(FText::FromString(ToolTip)))
			.OnClicked_Lambda([OnClick]() {
				OnClick();
				return FReply::Handled();
			});
		const TWeakPtr<SButton> Weak = Button;
		Button->SetContent(
			SNew(STextBlock)
			.Text(FText::FromString(Text))
			.ColorAndOpacity_Lambda([Weak, Normal, Lit]() {
				const TSharedPtr<SButton> Owner = Weak.Pin();
				return FSlateColor {Owner.IsValid() && Owner->IsHovered() ? Lit : Normal};
			})
		);
		// clang-format on
		return Button;
	}

	TSharedRef<SWidget> MakeButton(const FString& Label, const FString& ToolTip, const EButton Look, TFunction<void()> OnClick, const bool bEnabled) {
#if ENGINE_MAJOR_VERSION < 5
		const FButtonStyle& Plain = PjcShim::GetButtonStyle427(false);
#else
		const FButtonStyle& Plain = FCoreStyle::Get().GetWidgetStyle<FButtonStyle>("Button");
#endif
		const FButtonStyle& Style = Look == EButton::Main ? PjcShim::GetPrimaryButtonStyle()
			: Look == EButton::Danger					  ? PjcShim::GetDangerQuietButtonStyle()
														  : Plain;
		const FSlateColor Color = Look == EButton::Main ? FSlateColor {FLinearColor::White}
			: Look == EButton::Danger					? FSlateColor {PjcWidgets::GetColor("ProjectCleaner.Color.DangerText")}
														: FSlateColor::UseForeground();
		// clang-format off
		return SNew(SButton)
			.ButtonStyle(&Style)
#if ENGINE_MAJOR_VERSION < 5
			.ForegroundColor(FSlateColor::UseForeground())
#endif
			.ContentPadding(FMargin {10.0f, 2.0f})
			.VAlign(VAlign_Center)
			.Cursor(bEnabled ? EMouseCursor::Hand : EMouseCursor::Default)
			.IsEnabled(bEnabled)
			.ToolTip(PjcWidgets::MakeToolTip(FText::FromString(ToolTip)))
			.OnClicked_Lambda([OnClick]() {
				OnClick();
				return FReply::Handled();
			})
			[
				SNew(STextBlock).Text(FText::FromString(Label)).ColorAndOpacity(Color)
			];
		// clang-format on
	}

	TSharedRef<SWidget> MakeChoice(
		const FString& Label,
		const int32 Num,
		const FString& ToolTip,
		TFunction<bool()> IsOn,
		TFunction<void()> OnClick,
		const bool bEnabled
	) {
		const FString Text = Num == INDEX_NONE ? Label : Label + TEXT(" ") + PjcFormat::Count(Num);
		// clang-format off
		return SNew(SCheckBox)
			.Style(&PjcShim::GetToggleStyle())
			.Padding(FMargin {9.0f, 3.0f})
			.Cursor(bEnabled ? EMouseCursor::Hand : EMouseCursor::Default)
			.IsEnabled(bEnabled)
			.ToolTip(PjcWidgets::MakeToolTip(FText::FromString(ToolTip)))
			.IsChecked_Lambda([IsOn]() { return IsOn() ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
			.OnCheckStateChanged_Lambda([OnClick](ECheckBoxState) { OnClick(); })
			[
				SNew(STextBlock).Text(FText::FromString(Text))
			];
		// clang-format on
	}

	bool IsMap(const FAssetData& Asset) {
		const FString ClassName = PjcShim::GetAssetClassName(Asset).ToString();
		return ClassName == TEXT("World") || ClassName.EndsWith(TEXT(".World"));
	}

	EPjcAssetStatus GetStatus(const FName Package) {
		return UPjcSubsystem::GetScanResult().GetStatus(Package);
	}

	FWhere FindWhere(const FPjcInspectorContext& Context, const int32 Holder, const int32 Target, const FPjcModelLink& Link) {
		FWhere Out;
		const FName HolderName = Context.Model.Packages[Holder];
		const FName TargetName = Context.Model.Packages[Target];
		if (Link.Via != EPjcUsageReason::None) {
			const FPjcAssetUsage* Usage = UPjcSubsystem::GetScanResult().Usage.Find(TargetName);
			Out.ToolTip = Usage ? UPjcSubsystem::GetUsageReasonText(*Usage) : FString {};
			switch (Link.Via) {
				case EPjcUsageReason::Localized :		 Out.Text = TEXT("Localized copy"); break;
				case EPjcUsageReason::FolderLabelAsset : Out.Text = TEXT("Listed by the label"); break;
				case EPjcUsageReason::FolderLabel :		 Out.Text = TEXT("In the folder of the label"); break;
				case EPjcUsageReason::GameplayCue :		 Out.Text = TEXT("Triggers the cue"); break;
				default :								 Out.Text = TEXT("Not a reference"); break;
			}
			return Out;
		}
		if (Link.bThrough || !FPjcLocationReader::CanRead(HolderName)) {
			Out.Text = TEXT("In the level");
			Out.ToolTip = TEXT("Levels are not loaded, so the exact actor is not known");
			return Out;
		}
		const FPjcLocations* Read = Context.Locations.Find(HolderName);
		if (!Read) {
			Out.bUnread = true;
			return Out;
		}
		Out.Places = FPjcPlace::Find(*Read, TargetName);
		if (Out.Places.Num() == 0) {
			Out.Text = TEXT("Not in a property");
			Out.ToolTip = TEXT("The asset uses it in its own data, not in a property");
		}
		return Out;
	}

	TSharedRef<SWidget> MakePath(const FString& Path, const FString& Property, const FString& Note) {
		const TSharedRef<SHorizontalBox> Row = SNew(SHorizontalBox);
		// clang-format off
		if (!Path.IsEmpty()) {
			// as wide as its text, and the first part that gets smaller
			const TSharedRef<FSlateFontMeasure> Measure = FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
			const float Width = static_cast<float>(Measure->Measure(Path, GetTextFont()).X) + 2.0f;
			Row->AddSlot().FillWidth(1.0f).MaxWidth(Width).VAlign(VAlign_Center)
			[
				SNew(SPjcFitText).Text(Path).Font(GetTextFont()).ColorAndOpacity(FSlateColor::UseSubduedForeground())
			];
			Row->AddSlot().AutoWidth().VAlign(VAlign_Center)
			[
				SNew(STextBlock).Text(FText::FromString(TEXT(" \u203A "))).ColorAndOpacity(FSlateColor::UseSubduedForeground())
			];
		}
		Row->AddSlot().AutoWidth().VAlign(VAlign_Center)
		[
			MakeText(Property, "Strong")
		];
		if (!Note.IsEmpty()) {
			Row->AddSlot().AutoWidth().VAlign(VAlign_Center).Padding(FMargin {6.0f, 0.0f, 0.0f, 0.0f})
			[
				MakeText(Note, "Muted")
			];
		}
		// clang-format on
		return Row;
	}

	TSharedRef<SWidget> MakeWhere(const FWhere& Where, const FString& HolderName, TFunction<void()> OnShow) {
		if (Where.bUnread) {
			const TSharedRef<SWidget> Link
				= MakeLink(TEXT("Show"), FString::Printf(TEXT("Loads %s and reads where the reference is set"), *HolderName), "Muted", OnShow);
			// only the word is the link, not the free space after it
			return SNew(SBox).HAlign(HAlign_Left)[Link];
		}
		if (Where.Places.Num() == 0) return MakeText(Where.Text, "Muted", Where.ToolTip);

		TArray<FString> Full;
		for (const FPjcPlace& Place : Where.Places) {
			Full.Append(Place.Full);
		}
		constexpr int32 MaxLines = 12;
		const int32 NumFull = Full.Num();
		if (NumFull > MaxLines) {
			Full.SetNum(MaxLines);
			Full.Add(FString::Printf(TEXT("and %d more"), NumFull - MaxLines));
		}
		const FPjcPlace& First = Where.Places[0];
		const FString Note = Where.Places.Num() > 1 ? FString::Printf(TEXT("+%d"), Where.Places.Num() - 1) : FString {};
		const TSharedRef<SWidget> Row = MakePath(First.Object, First.Property, Note);
		Row->SetToolTip(PjcWidgets::MakeToolTip(FText::FromString(FString::Join(Full, TEXT("\n")))));
		return Row;
	}

	TSharedRef<SWidget> MakeCells(const TArray<float>& Columns, const TArray<TSharedRef<SWidget>>& Cells) {
		const TSharedRef<SHorizontalBox> Row = SNew(SHorizontalBox);
		for (int32 Index = 0; Index < Columns.Num(); ++Index) {
			// clang-format off
			const TSharedRef<SWidget> Cell = SNew(SBox)
				.Padding(FMargin {0.0f, 0.0f, 10.0f, 0.0f})
				.VAlign(VAlign_Center)
				.Clipping(EWidgetClipping::ClipToBounds)
				[
					Cells.IsValidIndex(Index) ? Cells[Index] : SNullWidget::NullWidget
				];
			if (Columns[Index] > 0.0f) {
				Row->AddSlot().FillWidth(Columns[Index])
				[
					Cell
				];
			}
			else {
				Row->AddSlot().AutoWidth()
				[
					SNew(SBox).WidthOverride(-Columns[Index])
					[
						Cell
					]
				];
			}
			// clang-format on
		}
		return Row;
	}

	TSharedRef<SWidget> MakeHeader(const TArray<float>& Columns, const TArray<FString>& Labels, const TArray<FString>& ToolTips, const float Indent) {
		TArray<TSharedRef<SWidget>> Cells;
		for (int32 Index = 0; Index < Labels.Num(); ++Index) {
			const TSharedRef<SWidget> Label = MakeText(Labels[Index], "Muted", ToolTips.IsValidIndex(Index) ? ToolTips[Index] : FString {});
			Cells.Add(SNew(SBox).Padding(FMargin {Index == 0 ? Indent : 0.0f, 0.0f, 0.0f, 0.0f})[Label]);
		}
		// clang-format off
		return SNew(SBox).HeightOverride(RowHeight)
			[
				SNew(SBorder)
				.BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush"))
				.BorderBackgroundColor(PjcWidgets::GetColor("ProjectCleaner.Color.Header"))
				.Padding(0.0f)
				[
					MakeCells(Columns, Cells)
				]
			];
		// clang-format on
	}

	const FTableRowStyle& GetRowStyle() {
#if ENGINE_MAJOR_VERSION < 5
		return PjcShim::GetRowStyle427();
#else
		return FPjcStyles::Get().GetWidgetStyle<FTableRowStyle>("ProjectCleaner.TableRow");
#endif
	}

	FMenuBuilder MakeMenuBuilder() {
		return FMenuBuilder {true, nullptr, TSharedPtr<FExtender> {}, false, &FCoreStyle::Get(), false};
	}

	void AddMenuEntry(
		FMenuBuilder& Menu,
		const FString& Label,
		const FString& Hint,
		const FString& ToolTip,
		TFunction<void()> OnClick,
		const bool bEnabled,
		const FName Color
	) {
		const FUIAction Action {
		  FExecuteAction::CreateLambda([OnClick]() {
			  OnClick();
		  }),
		  FCanExecuteAction::CreateLambda([bEnabled]() {
			  return bEnabled;
		  })
		};
		const FSlateColor TextColor = Color.IsNone()
			? FSlateColor::UseForeground()
			: FSlateColor {PjcWidgets::GetColor(FName {*(TEXT("ProjectCleaner.Color.") + Color.ToString())})};
		// clang-format off
		const TSharedRef<SWidget> Content = SNew(SBox).MinDesiredWidth(230.0f)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center).Padding(FMargin {2.0f, 1.0f, 28.0f, 1.0f})
				[
					SNew(STextBlock).Text(FText::FromString(Label)).ColorAndOpacity(TextColor)
				]
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
				[
					SNew(STextBlock).Text(FText::FromString(Hint)).ColorAndOpacity(FSlateColor::UseSubduedForeground())
				]
			];
		// clang-format on
		Menu.AddMenuEntry(Action, Content, NAME_None, FText::FromString(ToolTip));
	}

	void Copy(const FString& Text, const FString& What) {
		FPlatformApplicationMisc::ClipboardCopy(*Text);
		UPjcSubsystem::ShowNotification(TEXT("Copied ") + What, SNotificationItem::CS_None, 2.0f);
	}

	void Browse(const TArray<FAssetData>& Assets) {
		const TArray<FAssetData> Valid = Assets.FilterByPredicate([](const FAssetData& Asset) {
			return Asset.IsValid();
		});
		if (Valid.Num() > 0) UPjcSubsystem::GetModuleContentBrowser().Get().SyncBrowserToAssets(Valid);
	}
}	// namespace PjcInspectorUi
