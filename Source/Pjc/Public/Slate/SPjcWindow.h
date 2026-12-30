// Copyright Ashot Barkhudaryan. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "AssetRegistry/AssetData.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/Views/SListView.h"

class FAssetThumbnailPool;
class SVerticalBox;
class SWindow;

enum class EPjcWindowButton : uint8
{
	// Cancel, Output Log, Show in Issues
	Plain,
	// the action of the window
	Main,
	// the action, and it deletes
	Danger,
};

struct FPjcWindowButton
{
	FString Label;
	FString ToolTip;
	EPjcWindowButton Look = EPjcWindowButton::Plain;

	// always enabled when not set
	TFunction<bool()> IsEnabled;

	// runs and leaves the window open; closes the window when not set
	TFunction<void()> OnClick;
};

// What a window of the plugin shows, from top to bottom
struct FPjcWindowView
{
	// the bar of the window: the tool it belongs to (Assets, Issues, Clean project)
	FString Title;

	// ProjectCleaner.Icon.<Icon> in the color ProjectCleaner.Color.<Color>
	FName Icon;

	FName Color = TEXT("Link");

	// what happens or happened: "Delete 3 assets"
	FString Heading;

	// after the heading, in yellow: more than the user asked for
	FString HeadingMore;
	FString Text;

	struct FPart
	{
		TSharedRef<SWidget> Widget;

		// takes the height the window has left: a list
		bool bFill = false;
	};
	TArray<FPart> Parts;

	// left of the buttons
	FString FooterText;
	FString FooterToolTip;
	FName FooterIcon;

	FName FooterColor = TEXT("Muted");

	TArray<FPjcWindowButton> Buttons;

	// what the window opens with, the height comes from its content
	float Width = 560.0f;

	// Left of the buttons: whether version control can restore what the action deletes or changes
	void SetRestoreFooter();
};

/**
 * Frame of all windows of the plugin: a heading that says what happens, the parts, and a footer with the buttons. The user
 * can resize the window. Escape closes it as its Cancel does.
 */
class SPjcWindow final : public SCompoundWidget
{
  public:

	SLATE_BEGIN_ARGS(SPjcWindow) {}
	SLATE_ARGUMENT(FPjcWindowView, View)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	// Shows it modal. The index of the button that closed it, INDEX_NONE for Escape and the X
	static int32 Show(const FPjcWindowView& View);

	// The same for a window whose content depends on its options: Refresh shows what Build makes then
	static int32 ShowLive(const TFunction<FPjcWindowView()>& Build);

	// The open window is built again on its next tick
	static void Refresh();

	// Closes the open window, as its Cancel does
	static void Cancel();

	// Text of a window: wraps at the width that the window has now
	TSharedRef<SWidget> MakeText(const FString& Text, const FSlateColor& Color, const float Indent = 0.0f);

	// A note with an edge in a style color, e.g. ProjectCleaner.Color.Yellow
	// @param InWidth the width the window opens with
	static TSharedRef<SWidget> MakeNote(const FString& Text, const FName Color, const float InWidth);

	// A line that opens and closes what is under it. bOpen must outlive the window
	static TSharedRef<SWidget> MakeFold(const FString& Text, const FString& Side, const TSharedRef<SWidget>& Inner, bool& bOpen);

	// An option, the window is built again when it changes. Value must outlive the window
	static TSharedRef<SWidget> MakeCheck(const FString& Label, const FString& ToolTip, bool& Value);

	// One of several choices, the same way
	static TSharedRef<SWidget> MakeChoice(const FString& Label, const FString& ToolTip, int32& Choice, const int32 Index);

	virtual void Tick(const FGeometry& Geometry, const double Now, const float DeltaTime) override;

	virtual bool SupportsKeyboardFocus() const override {
		return true;
	}

	virtual FReply OnKeyDown(const FGeometry& Geometry, const FKeyEvent& KeyEvent) override;

  private:

	void SetView(const FPjcWindowView& View);

	// The window gets the height of its content, never smaller than the user made it
	void Fit();

	TSharedRef<SWidget> MakeButton(const FPjcWindowButton& Button, const int32 Index);

	void Close(const int32 Index);

	TFunction<FPjcWindowView()> Build;
	float Width = 0.0f;

	// height that Fit gave the window
	float FitHeight = 0.0f;
	int32 Clicked = INDEX_NONE;
	bool bRebuild = false;
	bool bFit = false;
};

// Row of a window that is not an asset: a redirector, a setting, an exclusion
struct FPjcWindowRow
{
	FString Name;

	// second line, in a color of the style (Red, Yellow)
	FString Detail;

	FName DetailColor = TEXT("Muted");

	// on the right: a text, or a button
	FString Side;
	FString Button;
	TFunction<void()> OnButton;
	FString ToolTip;
};

class SPjcRowList final : public SCompoundWidget
{
  public:

	using FRowPtr = TSharedPtr<FPjcWindowRow>;

	SLATE_BEGIN_ARGS(SPjcRowList) : _NumVisible(5) {}
	SLATE_ARGUMENT(TArray<FPjcWindowRow>, Rows)
	// rows the window opens with
	SLATE_ARGUMENT(int32, NumVisible)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

  private:

	TSharedRef<ITableRow> MakeRow(FRowPtr Row, const TSharedRef<STableViewBase>& Owner) const;

	TArray<FRowPtr> Rows;
	float RowHeight = 0.0f;
};

/**
 * Assets of a window with their previews: name, folder (or why it is listed), type and size. The largest are first, a long
 * list has a search box. More rows show when the window is larger. Previews are the ones saved in the files, no asset is loaded for them.
 */
class SPjcAssetList final : public SCompoundWidget
{
  public:

	struct FItem
	{
		FAssetData Asset;
		int64 Size = 0;

		// in yellow in the place of the folder: "Checked out by anna"
		FString Why;
	};
	using FItemPtr = TSharedPtr<FItem>;

	SLATE_BEGIN_ARGS(SPjcAssetList) : _NumVisible(5), _CanOpen(false) {}
	SLATE_ARGUMENT(TArray<FAssetData>, Assets)
	// one for each asset, or empty
	SLATE_ARGUMENT(TArray<FString>, Why)
	// rows the window opens with
	SLATE_ARGUMENT(int32, NumVisible)
	// a button that opens the asset, in the place of the size
	SLATE_ARGUMENT(bool, CanOpen)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	virtual void Tick(const FGeometry& Geometry, const double Now, const float DeltaTime) override;

	// The assets of packages, from Asset Registry
	static TArray<FAssetData> FindAssets(const TArray<FName>& Packages);

  private:

	TSharedRef<ITableRow> MakeRow(FItemPtr Item, const TSharedRef<STableViewBase>& Owner);

	TSharedRef<SWidget> MakeOpenButton(const FItemPtr& Item);

	void OnSearchChanged(const FText& Text);

	TArray<FItemPtr> Items;

	// the ones the search finds
	TArray<FItemPtr> Shown;
	TSharedPtr<SListView<FItemPtr>> List;
	TSharedPtr<FAssetThumbnailPool> Pool;
	bool bCanOpen = false;
};
