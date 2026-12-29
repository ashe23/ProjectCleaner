// Copyright Ashot Barkhudaryan. All Rights Reserved.

#include "Slate/SPjcOverviewPanel.h"
#include "Slate/PjcTabs.h"
#include "Slate/PjcWidgets.h"
#include "Slate/SPjcTabIssues.h"
#include "PjcCookInfo.h"
#include "PjcFormat.h"
#include "PjcShim.h"
#include "PjcStyles.h"
#include "PjcSubsystem.h"
#include "PjcUnused.h"
#include "Runtime/Launch/Resources/Version.h"
// Engine Headers
#include "Framework/Docking/TabManager.h"
#include "Misc/Paths.h"
#include "Styling/CoreStyle.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SToolTip.h"
#include "Widgets/Text/STextBlock.h"

namespace
{
	// unity builds join files: names unique to this file
	FLinearColor PjcOverviewMarked() {
		return PjcWidgets::GetColor("ProjectCleaner.Color.Marked");
	}

	// columns of the rows: the arrow before the name, the size at the end
	constexpr float PjcOverviewArrowWidth = 16.0f;
	constexpr float PjcOverviewSizeWidth = 64.0f;
}	// namespace

void SPjcOverviewPanel::Construct(const FArguments& InArgs) {
	TabManager = InArgs._TabManager;
	OnShowSet = InArgs._OnShowSet;
	IsSetShown = InArgs._IsSetShown;
	ScanFinishedHandle = UPjcSubsystem::OnScanFinished().AddSP(this, &SPjcOverviewPanel::OnScanFinished);

	// clang-format off
	ChildSlot
	[
		SAssignNew(Body, SBox)
	];
	// clang-format on

	OnScanFinished();
}

SPjcOverviewPanel::~SPjcOverviewPanel() {
	UPjcSubsystem::OnScanFinished().Remove(ScanFinishedHandle);
}

void SPjcOverviewPanel::OnScanFinished() {
	const FPjcScanResult& Result = UPjcSubsystem::GetScanResult();
	Overview = FPjcOverview::Make(Result);

	// what each platform's last cook shipped; only the numbers are kept, not the package lists
	Cooks.Reset();
	if (Result.IsValid()) {
		for (const FPjcCookInfo* Info : FPjcCookInfo::GetAll()) {
			FCook& Cook = Cooks.AddDefaulted_GetRef();
			Cook.Platform = Info->Platform;
			Cook.File = Info->File;
			Cook.Time = Info->Time;
			if (Info->IsValid()) {
				Cook.Shipped = FPjcOverview::MakeShipped(Result, *Info);
			}
		}
	}
	SelectedCook = FMath::Clamp(SelectedCook, 0, FMath::Max(0, Cooks.Num() - 1));

	Rebuild();
}

void SPjcOverviewPanel::Rebuild() {
	if (!UPjcSubsystem::GetScanResult().IsValid()) {
		Body->SetContent(SNullWidget::NullWidget);
		return;
	}

	const TSharedRef<SVerticalBox> Cards = SNew(SVerticalBox);
	bool bFirst = true;
	for (const TSharedRef<SWidget>& Card : {MakeStatus(), MakeIssues(), MakeShipped()}) {
		if (Card == SNullWidget::NullWidget) continue;

		// clang-format off
		Cards->AddSlot().AutoHeight()
		[
			PjcWidgets::MakeSection(Card, FMargin {4.0f, bFirst ? 2.0f : 12.0f, 4.0f, 14.0f}, !bFirst)
		];
		// clang-format on
		bFirst = false;
	}
	Body->SetContent(Cards);
}

TSharedRef<SWidget> SPjcOverviewPanel::MakeStatus() {
	const FPjcOverview::FTotal& All = Overview.All;
	const FLinearColor ColorUsed = PjcWidgets::GetColor("ProjectCleaner.Color.UsedFill");
	const FLinearColor ColorReview = PjcWidgets::GetColor("ProjectCleaner.Color.ReviewFill");
	const FLinearColor ColorUnused = PjcWidgets::GetColor("ProjectCleaner.Color.UnusedFill");

	const TSharedRef<SVerticalBox> Rows = SNew(SVerticalBox);
	const auto MakeStatusRow = [this, &All](
								   const FString& Name,
								   const FLinearColor& Swatch,
								   const FPjcOverview::FTotal& Total,
								   const FString& ToolTip,
								   const EPjcAssetSet Set,
								   const TCHAR* ClickTip
							   ) {
		FRow Row;
		Row.Name = Name;
		Row.Swatch = Swatch;
		Row.Number = PjcFormat::Count(Total.Num);
		Row.Size = PjcFormat::Size(Total.Size);
		Row.ToolTip = PjcWidgets::MakeToolTip(Name, ToolTip, PjcFormat::Percent(Total.Size, All.Size) + TEXT(" of the size\n") + ClickTip);
		Row.OnClick = FSimpleDelegate::CreateLambda([this, Set]() {
			OnShowSet.ExecuteIfBound(Set, EPjcUsageReason::None);
		});
		Row.IsOn = TAttribute<bool>::Create([this, Set]() {
			return IsSetShown.IsBound() && IsSetShown.Execute(Set, EPjcUsageReason::None);
		});
		return Row;
	};
	const TCHAR* ListTip = TEXT("Click to list them on the right");

	FRow Unused
		= MakeStatusRow(TEXT("Unused"), ColorUnused, Overview.Unused, TEXT("Not used. Clean project deletes them."), EPjcAssetSet::Unused, ListTip);
	if (Overview.Unused.Num > 0) {
		Unused.NumberColor = PjcWidgets::GetColor("ProjectCleaner.Color.Red");
	}
	AddRow(Rows, Unused);

	if (Overview.Review.Num > 0) {
		FRow Review = MakeStatusRow(
			TEXT("Review"),
			ColorReview,
			Overview.Review,
			TEXT("Possibly used. Clean project keeps them."),
			EPjcAssetSet::Review,
			TEXT("Click to open them in Issues")
		);
		Review.Name += TEXT(" \u203A");
		Review.NumberColor = PjcWidgets::GetColor("ProjectCleaner.Color.Review");
		AddRow(Rows, Review);
	}

	// Editor only is part of Used: its assets show under Editor assets and as Used, not shipped
	FPjcOverview::FTotal UsedTotal = Overview.Used;
	UsedTotal.Num += Overview.EditorOnly.Num;
	UsedTotal.Size += Overview.EditorOnly.Size;
	const FString EditorOnly
		= Overview.EditorOnly.Num > 0 ? FString::Printf(TEXT(" Editor only: %s."), *PjcFormat::Count(Overview.EditorOnly.Num)) : FString {};
	FRow Used = MakeStatusRow(TEXT("Used"), ColorUsed, UsedTotal, TEXT("Used by the game or the editor.") + EditorOnly, EPjcAssetSet::Used, ListTip);
	// a listed reason whose own row is hidden marks Used
	Used.IsOn = TAttribute<bool>::Create([this]() {
		if (!IsSetShown.IsBound()) return false;
		if (IsSetShown.Execute(EPjcAssetSet::Used, EPjcUsageReason::None)) return true;

		return !bReasonsOpen && Overview.Reasons.ContainsByPredicate([this](const FPjcOverview::FReason& Reason) {
			return Reason.Reason != EPjcUsageReason::None && IsSetShown.Execute(EPjcAssetSet::Used, Reason.Reason);
		});
	});
	Used.bOpen = bReasonsOpen;
	if (Overview.Reasons.Num() > 0) {
		Used.OnFold = FSimpleDelegate::CreateLambda([this]() {
			bReasonsOpen = !bReasonsOpen;
			Rebuild();
		});
	}
	AddRow(Rows, Used);
	if (bReasonsOpen) AddReasonRows(Rows);

	// storage by size
	TArray<PjcWidgets::FBarSegment> Segments;
	const auto AddSegment = [&Segments, &All](const FString& Label, const FPjcOverview::FTotal& Total, const FLinearColor& Color) {
		PjcWidgets::FBarSegment& Segment = Segments.AddDefaulted_GetRef();
		Segment.Value = static_cast<double>(Total.Size);
		Segment.Color = Color;
		const FString Sizes = FString::Printf(TEXT("%s \u00B7 %s"), *PjcFormat::Size(Total.Size), *PjcFormat::Percent(Total.Size, All.Size));
		Segment.ToolTip = PjcWidgets::MakeToolTip(Label, Sizes + TEXT(" \u00B7 ") + PjcFormat::Plural(Total.Num, TEXT("asset")));
	};
	AddSegment(TEXT("Used"), UsedTotal, ColorUsed);
	AddSegment(TEXT("Review"), Overview.Review, ColorReview);
	AddSegment(TEXT("Unused"), Overview.Unused, ColorUnused);

	// clang-format off
	return MakeCard(
		TEXT("Assets"),
		SNew(SHorizontalBox)
		.ToolTip(PjcWidgets::MakeToolTip(TEXT("Assets"), TEXT("All scanned assets and their size on disk. Redirectors are not counted.")))
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
		[
			SNew(STextBlock).Text(FText::FromString(TEXT("Total"))).ColorAndOpacity(FSlateColor::UseSubduedForeground())
		]
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(FMargin {8.0f, 0.0f, 0.0f, 0.0f})
		[
			SNew(STextBlock).Text(FText::FromString(PjcFormat::Count(All.Num))).Font(PjcWidgets::GetFontMono(9))
		]
		// over the sizes of the rows
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(FMargin {8.0f, 0.0f, 6.0f, 0.0f})
		[
			SNew(SBox).WidthOverride(PjcOverviewSizeWidth).HAlign(HAlign_Right)
			[
				SNew(STextBlock).Text(FText::FromString(PjcFormat::Size(All.Size))).Font(PjcWidgets::GetFontMono(9))
			]
		],
		SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight().Padding(FMargin {0.0f, 0.0f, 0.0f, 6.0f})
		[
			PjcWidgets::MakeBar(Segments, 6.0f)
		]
		+ SVerticalBox::Slot().AutoHeight()
		[
			Rows
		]
	);
	// clang-format on
}

void SPjcOverviewPanel::AddReasonRows(const TSharedRef<SVerticalBox>& Rows) {
	// why used: the assets where a chain starts by their reason, then everything they reference as Dependencies, Other last
	TArray<FPjcOverview::FReason> Sorted = Overview.Reasons;
	Sorted.Sort([](const FPjcOverview::FReason& A, const FPjcOverview::FReason& B) {
		const int32 RankA = GetReasonRank(A.Reason);
		const int32 RankB = GetReasonRank(B.Reason);
		return RankA != RankB ? RankA < RankB : A.Total.Num > B.Total.Num;
	});

	for (const FPjcOverview::FReason& Each : Sorted) {
		if (Each.Total.Num == 0) continue;

		FString Name;
		FString Description;
		FLinearColor Color;
		GetReasonInfo(Each.Reason, Name, Description, Color);
		FString More = PjcFormat::Percent(Each.Total.Size, Overview.All.Size) + TEXT(" of the size\n");
		// Dependencies: which chains they belong to
		if (Each.Reason == EPjcUsageReason::Dependency) {
			TArray<FString> Parts;
			for (const FPjcOverview::FReason& Chain : Overview.DependencyChains) {
				FString ChainName;
				FString ChainTip;
				FLinearColor ChainColor;
				GetReasonInfo(Chain.Reason, ChainName, ChainTip, ChainColor);
				Parts.Add(ChainName.ToLower() + TEXT(" ") + PjcFormat::Count(Chain.Total.Num));
			}
			More += TEXT("Through ") + FString::Join(Parts, TEXT(" \u00B7 ")) + TEXT("\n");
		}

		const EPjcUsageReason Reason = Each.Reason;
		FRow Row;
		Row.bInner = true;
		Row.Name = Name;
		Row.Swatch = Color;
		Row.Number = PjcFormat::Count(Each.Total.Num);
		Row.NumberColor = FSlateColor::UseSubduedForeground();
		Row.Size = PjcFormat::Size(Each.Total.Size);
		Row.ToolTip = PjcWidgets::MakeToolTip(Name, Description, More + TEXT("Click to list them on the right"));
		Row.OnClick = FSimpleDelegate::CreateLambda([this, Reason]() {
			OnShowSet.ExecuteIfBound(EPjcAssetSet::Used, Reason);
		});
		Row.IsOn = TAttribute<bool>::Create([this, Reason]() {
			return IsSetShown.IsBound() && IsSetShown.Execute(EPjcAssetSet::Used, Reason);
		});
		AddRow(Rows, Row);
	}
}

TSharedRef<SWidget> SPjcOverviewPanel::MakeIssues() {
	const FPjcScanResult& Result = UPjcSubsystem::GetScanResult();

	struct FIssue
	{
		FString Title;
		int32 Num;
		FString ToolTip;
		EPjcIssueCategory Category;
	};
	const FString ExternalExample = Result.FilesExternal.Num() > 0 ? TEXT(", e.g. ") + FPaths::GetCleanFilename(Result.FilesExternal[0]) : FString {};
	const FString KeptText = PjcFormat::Count(Result.FilesExternalKept.Num());
	const FString ExternalKept = FString::Printf(TEXT(" %s more are kept. The project uses them, or settings exclude them."), *KeptText);
	const FString ExternalTip = TEXT("Files in content folders that the engine does not use") + ExternalExample + TEXT(".") + ExternalKept;
	// clang-format off
	const TCHAR* RedirectorsTip = TEXT("Left after assets are renamed or moved. ")
		TEXT("Fix resaves assets that use the old path and deletes the redirectors.");
	const TCHAR* CorruptedTip = TEXT("Asset files the engine cannot read.");
	const TCHAR* CorruptedKeptTip = TEXT("Asset files that are not broken, but this editor cannot read them. Clean project keeps them.");
	const TCHAR* EmptyTip = TEXT("Folders without assets or files.");
	const TCHAR* FailedTip = TEXT("Unused assets that the last cleanup could not delete.");
	// the assets to review are in the part above
	const TArray<FIssue> Issues {
		{TEXT("Delete failed"), UPjcSubsystem::GetLastCleanupKept().Num(), FailedTip, EPjcIssueCategory::Failed},
		{TEXT("Corrupted files"), Result.FilesCorrupted.Num(), CorruptedTip, EPjcIssueCategory::Corrupted},
		{TEXT("Unreadable files"), Result.FilesCorruptedKept.Num(), CorruptedKeptTip, EPjcIssueCategory::Corrupted},
		{TEXT("Redirectors"), Result.Redirectors.Num(), RedirectorsTip, EPjcIssueCategory::Redirectors},
		{TEXT("External files"), Result.FilesExternal.Num(), ExternalTip, EPjcIssueCategory::External},
		{TEXT("Empty folders"), Result.FoldersEmpty.Num(), EmptyTip, EPjcIssueCategory::Empty},
	};
	// clang-format on

	const TSharedRef<SVerticalBox> Rows = SNew(SVerticalBox);
	for (const auto& Issue : Issues) {
		if (Issue.Num == 0) continue;

		const EPjcIssueCategory Category = Issue.Category;
		FRow Row;
		Row.Name = Issue.Title;
		Row.Number = PjcFormat::Count(Issue.Num);
		Row.NumberColor = PjcWidgets::GetColor("ProjectCleaner.Color.Yellow");
		Row.bLink = true;
		Row.ToolTip = PjcWidgets::MakeToolTip(Issue.Title, Issue.ToolTip, TEXT("Click to open them in Issues"));
		Row.OnClick = FSimpleDelegate::CreateLambda([this, Category]() {
			PjcTabs::ShowIssues(TabManager, static_cast<uint8>(Category));
		});
		AddRow(Rows, Row);
	}
	const bool bNone = Rows->NumSlots() == 0;

	// clang-format off
	return MakeCard(
		TEXT("Issues"),
		SNew(STextBlock)
		.Text(FText::FromString(bNone ? TEXT("None") : TEXT("")))
		.ColorAndOpacity(PjcWidgets::GetColor("ProjectCleaner.Color.Ok")),
		bNone ? SNullWidget::NullWidget : StaticCastSharedRef<SWidget>(Rows)
	);
	// clang-format on
}

TSharedRef<SWidget> SPjcOverviewPanel::MakeShipped() {
	if (Cooks.Num() == 0) return SNullWidget::NullWidget;

	// one platform: its name and age next to the heading; more: a row for each, the picked one with its numbers
	if (Cooks.Num() == 1) {
		const FCook& Cook = Cooks[0];
		FString State;
		FString StateTip;
		const bool bUpToDate = GetCookState(Cook, State, StateTip);
		const FString When = Cook.Platform + TEXT(" \u00B7 ") + FormatAgo(Cook.Time) + (bUpToDate ? FString {} : TEXT(" \u00B7 ") + State);
		const FString Title = Cook.Platform + TEXT(" \u00B7 last cook ") + FormatCookTime(Cook.Time, true);
		// clang-format off
		return MakeCard(
			TEXT("Last cook"),
			SNew(STextBlock)
			.Text(FText::FromString(When))
			.ToolTip(PjcWidgets::MakeToolTip(Title, StateTip, Cook.File))
			.ColorAndOpacity(bUpToDate ? FSlateColor::UseSubduedForeground() : FSlateColor {PjcWidgets::GetColor("ProjectCleaner.Color.Yellow")}),
			MakeCookNumbers(Cook)
		);
		// clang-format on
	}

	const TSharedRef<SVerticalBox> Platforms = SNew(SVerticalBox);
	for (int32 Index = 0; Index < Cooks.Num(); ++Index) {
		// clang-format off
		Platforms->AddSlot().AutoHeight()
		[
			MakeCookRow(Index)
		];
		// clang-format on
	}
	// clang-format off
	return MakeCard(
		TEXT("Last cook"),
		SNew(STextBlock)
		.Text(FText::FromString(PjcFormat::Count(Cooks.Num()) + TEXT(" platforms")))
		.ColorAndOpacity(FSlateColor::UseSubduedForeground()),
		SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight().Padding(FMargin {0.0f, 0.0f, 0.0f, 6.0f})
		[
			Platforms
		]
		+ SVerticalBox::Slot().AutoHeight()
		[
			MakeCookNumbers(Cooks[SelectedCook])
		]
	);
	// clang-format on
}

bool SPjcOverviewPanel::GetCookState(const FCook& Cook, FString& OutState, FString& OutToolTip) {
	if (!Cook.Shipped.IsSet()) {
		OutState = TEXT("not readable");
		OutToolTip = TEXT("Its asset registry could not be read. It may come from another engine version.");
		return false;
	}
	const int32 NumChanged = Cook.Shipped->NumChanged;
	const int32 NumDeleted = Cook.Shipped->NumDeleted;
	if (NumChanged == 0 && NumDeleted == 0) {
		OutState = TEXT("up to date");
		OutToolTip = TEXT("No scanned asset was saved, added or deleted since this cook.");
		return true;
	}
	TArray<FString> Since;
	if (NumChanged > 0) Since.Add(FString::Printf(TEXT("%s saved or added"), *PjcFormat::Count(NumChanged)));
	if (NumDeleted > 0) Since.Add(FString::Printf(TEXT("%s deleted"), *PjcFormat::Count(NumDeleted)));
	OutState = TEXT("out of date");
	OutToolTip = FString::Join(Since, TEXT(", ")) + TEXT(" since this cook. Its numbers can be out of date. Cook again for current numbers.");
	return false;
}

TSharedRef<SWidget> SPjcOverviewPanel::MakeCookRow(const int32 Index) {
	const FCook& Cook = Cooks[Index];
	FString State;
	FString StateTip;
	const bool bUpToDate = GetCookState(Cook, State, StateTip);
	const FLinearColor StateColor = PjcWidgets::GetColor(bUpToDate ? "ProjectCleaner.Color.Ok" : "ProjectCleaner.Color.Yellow");
	const FString Title = Cook.Platform + TEXT(" \u00B7 last cook ") + FormatCookTime(Cook.Time, true);
	const TSharedRef<SToolTip> Tip = PjcWidgets::MakeToolTip(Title, StateTip, Cook.File + TEXT("\nClick to show its numbers"));

	// clang-format off
	return SNew(SBorder)
		.BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush"))
		.BorderBackgroundColor(Index == SelectedCook ? PjcOverviewMarked() : FLinearColor::Transparent)
		.Padding(0.0f)
		[
			SNew(SButton)
#if ENGINE_MAJOR_VERSION < 5
			.ForegroundColor(FSlateColor::UseForeground())
#endif
			.ButtonStyle(&FPjcStyles::Get().GetWidgetStyle<FButtonStyle>("ProjectCleaner.Button.Row"))
			.ContentPadding(FMargin {0.0f})
			.Cursor(EMouseCursor::Hand)
			.ToolTip(Tip)
			.OnClicked_Lambda([this, Index]() {
				SelectedCook = Index;
				Rebuild();
				return FReply::Handled();
			})
			[
				// platform and state keep their width, the time is cut when the column is narrow
				SNew(SBox).Padding(FMargin {6.0f, 2.0f}).MinDesiredHeight(22.0f).VAlign(VAlign_Center)
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(FMargin {PjcOverviewArrowWidth, 0.0f, 0.0f, 0.0f})
					[
						SNew(STextBlock).Text(FText::FromString(Cook.Platform))
					]
					+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(FMargin {8.0f, 0.0f, 0.0f, 0.0f})
					[
						SNew(STextBlock).Text(FText::FromString(State)).ColorAndOpacity(StateColor)
					]
					+ SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center).HAlign(HAlign_Right).Padding(FMargin {8.0f, 0.0f, 0.0f, 0.0f})
					[
						SNew(SBox).Clipping(EWidgetClipping::ClipToBounds)
						[
							SNew(STextBlock).Text(FText::FromString(FormatAgo(Cook.Time))).ColorAndOpacity(FSlateColor::UseSubduedForeground())
						]
					]
				]
			]
		];
	// clang-format on
}

TSharedRef<SWidget> SPjcOverviewPanel::MakeCookNumbers(const FCook& Cook) const {
	if (!Cook.Shipped.IsSet()) {
		const FString Message = TEXT("The cook for ") + Cook.Platform + TEXT(" could not be read. It may come from another engine version.");
		// clang-format off
		return SNew(STextBlock)
			.Text(FText::FromString(Message))
			.AutoWrapText(true)
			.ColorAndOpacity(FSlateColor::UseSubduedForeground())
			.ToolTip(PjcWidgets::MakeToolTip(TEXT("Last cook"), Cook.File));
		// clang-format on
	}

	const FPjcOverview::FShipped& Ship = Cook.Shipped.GetValue();
	const FSlateColor Muted = FSlateColor::UseSubduedForeground();
	const TSharedRef<SVerticalBox> Rows = SNew(SVerticalBox);

	// shipped: cooked size and what else the cook packaged in the tooltip
	const int64 SizeShippedEditor = Ship.Shipped.Size + Ship.UnusedShipped.Size;
	const FString ShipCooked = PjcFormat::Size(Ship.ShippedCooked + Ship.UnusedShippedCooked);
	const FString ShipWhere = FString::Printf(TEXT("Included in the game for %s. %s cooked, "), *Cook.Platform, *ShipCooked);
	const FString ShipTip = ShipWhere + PjcFormat::Size(SizeShippedEditor) + TEXT(" in the editor. Cooked size is before pak compression.");
	const FString OutsideCount = PjcFormat::Count(Ship.NumOutside);
	FString Also = FString::Printf(TEXT("Also shipped: %s engine and plugin packages, %s cooked"), *OutsideCount, *PjcFormat::Size(Ship.SizeOutside));
	if (Ship.NumGenerated > 0) {
		Also += FString::Printf(TEXT("\n%s generated packages (World Partition cells and others)"), *PjcFormat::Count(Ship.NumGenerated));
	}
	for (int32 Index = 0; Index < Ship.OutsideRoots.Num() && Index < 8; ++Index) {
		Also += FString::Printf(TEXT("\n%s: %s"), *Ship.OutsideRoots[Index].Key, *PjcFormat::Count(Ship.OutsideRoots[Index].Value));
	}
	FRow Shipped;
	Shipped.Name = TEXT("Shipped");
	Shipped.Number = PjcFormat::Count(Ship.Shipped.Num + Ship.UnusedShipped.Num);
	Shipped.Size = PjcFormat::Size(SizeShippedEditor);
	Shipped.ToolTip = PjcWidgets::MakeToolTip(Shipped.Name, ShipTip, Also);
	AddRow(Rows, Shipped);

	// used, not shipped: by chain start in the tooltip
	TArray<FString> ReasonLines;
	for (const auto& Reason : Ship.UsedNotShippedReasons) {
		FString Name;
		FString ReasonTip;
		FLinearColor Color;
		GetReasonInfo(Reason.Reason, Name, ReasonTip, Color);
		ReasonLines.Add(FString::Printf(TEXT("%s: %s"), *Name, *PjcFormat::Count(Reason.Total.Num)));
	}
	const FString NotCooked = TEXT("Used in the editor, or only by content that is not cooked. ");
	const FString LeftOut = TEXT("For example, editor-only references, or maps and tools that are not cooked.");
	FRow NotShipped;
	NotShipped.Name = TEXT("Used, not shipped");
	NotShipped.Number = PjcFormat::Count(Ship.UsedNotShipped.Num);
	NotShipped.Size = PjcFormat::Size(Ship.UsedNotShipped.Size);
	NotShipped.ToolTip = PjcWidgets::MakeToolTip(NotShipped.Name, NotCooked + LeftOut, FString::Join(ReasonLines, TEXT("\n")));
	AddRow(Rows, NotShipped);

	// unused, shipped: the cook check of this platform
	FRow Check;
	Check.Name = TEXT("Unused, shipped");
	if (UPjcSubsystem::GetScanResult().CookCheck.PlatformsCookAll.Contains(Cook.Platform)) {
		// clang-format off
		const TCHAR* CookAllTip = TEXT("This cook includes almost all project assets, also unused ones. It cannot show which assets ")
			TEXT("the game needs.");
		const TCHAR* CookAllHowTo = TEXT("Open Project Settings > Packaging. Add your game maps to List of maps to include in a ")
			TEXT("packaged build. Turn off Cook everything in the project content directory. Cook again. Without a map list, all maps ")
			TEXT("are cooked, including template maps (Starter Content).");
		// clang-format on
		Check.Number = TEXT("\u2013");
		Check.NumberColor = Muted;
		Check.Size = TEXT("not checked");
		Check.ToolTip = PjcWidgets::MakeToolTip(TEXT("Unused, shipped: not checked"), CookAllTip, CookAllHowTo);
	}
	else if (Ship.UnusedShipped.Num > 0) {
		// clang-format off
		const TCHAR* CheckTip = TEXT("Packaged by this cook, but no references were found. The game may load them at runtime. ")
			TEXT("Clean project keeps them until you review them.");
		// clang-format on
		Check.Number = PjcFormat::Count(Ship.UnusedShipped.Num);
		Check.NumberColor = PjcWidgets::GetColor("ProjectCleaner.Color.Yellow");
		Check.Size = PjcFormat::Size(Ship.UnusedShipped.Size);
		Check.ToolTip = PjcWidgets::MakeToolTip(Check.Name, CheckTip, TEXT("Click to open them in Issues"));
		Check.OnClick = FSimpleDelegate::CreateLambda([this]() {
			OnShowSet.ExecuteIfBound(EPjcAssetSet::Review, EPjcUsageReason::CookPackaged);
		});
	}
	else {
		const int32 NumNotChecked = UPjcSubsystem::GetScanResult().CookCheck.NumNotChecked;
		const FString NotCheckedTip = TEXT("Unused assets with a newer file date than this cook are not checked: ") + PjcFormat::Count(NumNotChecked)
			+ TEXT(". Cook the project again to check them.");
		Check.Number = TEXT("0");
		Check.NumberColor = Muted;
		Check.ToolTip = PjcWidgets::MakeToolTip(
			Check.Name, TEXT("No unused assets in this cook. Only content of this cook is checked."), NumNotChecked > 0 ? NotCheckedTip : FString {}
		);
	}
	AddRow(Rows, Check);
	return Rows;
}

TSharedRef<SWidget> SPjcOverviewPanel::MakeCard(const FString& Title, const TSharedRef<SWidget>& Value, const TSharedRef<SWidget>& Content) {
	const bool bContent = Content != SNullWidget::NullWidget;
	// clang-format off
	return SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight().Padding(FMargin {0.0f, 0.0f, 0.0f, bContent ? 6.0f : 0.0f})
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center)
			[
				PjcWidgets::MakeCardTitle(Title)
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(FMargin {8.0f, 0.0f, 0.0f, 0.0f})
			[
				Value
			]
		]
		+ SVerticalBox::Slot().AutoHeight()
		[
			Content
		];
	// clang-format on
}

void SPjcOverviewPanel::AddRow(const TSharedRef<SVerticalBox>& Rows, const FRow& Row) {
	// clang-format off
	Rows->AddSlot().AutoHeight()
	[
		MakeRow(Row)
	];
	// clang-format on
}

TSharedRef<SWidget> SPjcOverviewPanel::MakeRow(const FRow& Row) {
	const FSlateColor Muted = FSlateColor::UseSubduedForeground();
	const TSharedRef<SHorizontalBox> Line = SNew(SHorizontalBox);

	// the arrow of the rows under it, or its empty place: names and swatches stay in one line
	TSharedRef<SWidget> Arrow = SNullWidget::NullWidget;
	if (Row.OnFold.IsBound()) {
		const FSimpleDelegate OnFold = Row.OnFold;
		// clang-format off
		Arrow = SNew(SButton)
			.ButtonStyle(&PjcShim::GetStyle().GetWidgetStyle<FButtonStyle>(TEXT("NoBorder")))
			.ContentPadding(FMargin {0.0f, 2.0f})
			.Cursor(EMouseCursor::Hand)
			.ToolTip(PjcWidgets::MakeToolTip(FText::FromString(TEXT("Shows why they are used"))))
			.OnClicked_Lambda([OnFold]() {
				OnFold.ExecuteIfBound();
				return FReply::Handled();
			})
			[
				SNew(SImage).Image(FPjcStyles::Get().GetBrush(Row.bOpen ? "TreeArrow_Expanded" : "TreeArrow_Collapsed"))
			];
		// clang-format on
	}
	// clang-format off
	Line->AddSlot().AutoWidth().VAlign(VAlign_Center)
	[
		SNew(SBox).WidthOverride(Row.bInner ? PjcOverviewArrowWidth * 2.0f : PjcOverviewArrowWidth).HAlign(HAlign_Left).VAlign(VAlign_Center)
		[
			Arrow
		]
	];
	// clang-format on
	if (Row.Swatch.IsSet()) {
		// clang-format off
		Line->AddSlot().AutoWidth().VAlign(VAlign_Center).Padding(FMargin {0.0f, 0.0f, 7.0f, 0.0f})
		[
			PjcWidgets::MakeSwatch(Row.Swatch.GetValue(), Row.bInner ? 6.0f : 9.0f)
		];
		// clang-format on
	}
	// clang-format off
	Line->AddSlot().FillWidth(1.0f).VAlign(VAlign_Center)
	[
		SNew(SBox).Clipping(EWidgetClipping::ClipToBounds)
		[
			SNew(STextBlock)
			.Text(FText::FromString(Row.Name))
			.Font(FPjcStyles::GetFont("Regular", Row.bInner ? 9 : 10))
			.ColorAndOpacity(Row.bInner ? Muted : FSlateColor::UseForeground())
		]
	];
	Line->AddSlot().AutoWidth().VAlign(VAlign_Center).Padding(FMargin {8.0f, 0.0f, 0.0f, 0.0f})
	[
		SNew(STextBlock).Text(FText::FromString(Row.Number)).Font(PjcWidgets::GetFontMono(9)).ColorAndOpacity(Row.NumberColor)
	];
	Line->AddSlot().AutoWidth().VAlign(VAlign_Center).Padding(FMargin {8.0f, 0.0f, 0.0f, 0.0f})
	[
		SNew(SBox).MinDesiredWidth(Row.bLink ? 0.0f : PjcOverviewSizeWidth).HAlign(HAlign_Right)
		[
			SNew(STextBlock)
			.Text(FText::FromString(Row.bLink ? TEXT("\u203A") : Row.Size))
			.Font(PjcWidgets::GetFontMono(Row.bLink ? 11 : 8))
			.ColorAndOpacity(Row.bLink ? FSlateColor {PjcWidgets::GetColor("ProjectCleaner.Color.Link")} : Muted)
		]
	];
	const TSharedRef<SWidget> Content = SNew(SBox).Padding(FMargin {6.0f, 1.0f}).MinDesiredHeight(Row.bInner ? 20.0f : 22.0f).VAlign(VAlign_Center)
		[
			Line
		];
	// clang-format on

	if (!Row.OnClick.IsBound()) {
		// clang-format off
		return SNew(SBox).ToolTip(Row.ToolTip)
			[
				Content
			];
		// clang-format on
	}

	const FSimpleDelegate OnClick = Row.OnClick;
	const TAttribute<bool> IsOn = Row.IsOn;
	// clang-format off
	return SNew(SBorder)
		.BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush"))
		.BorderBackgroundColor_Lambda([IsOn]() { return IsOn.Get() ? PjcOverviewMarked() : FLinearColor::Transparent; })
		.Padding(0.0f)
		[
			SNew(SButton)
#if ENGINE_MAJOR_VERSION < 5
			.ForegroundColor(FSlateColor::UseForeground())
#endif
			.ButtonStyle(&FPjcStyles::Get().GetWidgetStyle<FButtonStyle>("ProjectCleaner.Button.Row"))
			.ContentPadding(FMargin {0.0f})
			.Cursor(EMouseCursor::Hand)
			.ToolTip(Row.ToolTip)
			.OnClicked_Lambda([OnClick]() {
				OnClick.ExecuteIfBound();
				return FReply::Handled();
			})
			[
				Content
			]
		];
	// clang-format on
}

FString SPjcOverviewPanel::FormatCookTime(const FDateTime& UtcTime, const bool bWithYear) {
	return PjcFormat::DateTime(UtcTime, bWithYear);
}

FString SPjcOverviewPanel::FormatAgo(const FDateTime& UtcTime) {
	const int32 Minutes = FMath::FloorToInt((FDateTime::UtcNow() - UtcTime).GetTotalMinutes());
	if (Minutes < 1) return TEXT("just now");
	if (Minutes < 60) return FString::Printf(TEXT("%d min ago"), Minutes);
	if (Minutes < 60 * 24) return FString::Printf(TEXT("%d h ago"), Minutes / 60);
	const int32 Days = Minutes / (60 * 24);
	return FString::Printf(TEXT("%d day%s ago"), Days, Days == 1 ? TEXT("") : TEXT("s"));
}

int32 SPjcOverviewPanel::GetReasonRank(const EPjcUsageReason Reason) {
	switch (Reason) {
		case EPjcUsageReason::Dependency :			return 1;
		// no name of their own: Other
		case EPjcUsageReason::FolderLabelAsset :
		case EPjcUsageReason::CookPackaged :
		case EPjcUsageReason::GameplayCueNotFired :
		case EPjcUsageReason::EngineContentOnly :
		case EPjcUsageReason::FolderInCode :		return 2;
		default :									return 0;
	}
}

void SPjcOverviewPanel::GetReasonInfo(const EPjcUsageReason Reason, FString& OutName, FString& OutToolTip, FLinearColor& OutColor) {
	FName Color {"ProjectCleaner.Color.Reason.Other"};
	switch (Reason) {
		case EPjcUsageReason::None :
			OutName = TEXT("Nothing uses it");
			OutToolTip = TEXT("Not used. Clean project deletes them.");
			Color = "ProjectCleaner.Color.Red";
			break;
		case EPjcUsageReason::Primary :
			OutName = TEXT("Primary assets");
			OutToolTip = TEXT("Maps, and assets that Asset Manager registers or Primary Asset Labels list.");
			Color = "ProjectCleaner.Color.Reason.Primary";
			break;
		case EPjcUsageReason::PrimaryClass :
			OutName = TEXT("Unregistered primary classes");
			OutToolTip = TEXT("Assets of a primary asset class that Asset Manager did not register.");
			Color = "ProjectCleaner.Color.Reason.PrimaryClass";
			break;
		case EPjcUsageReason::EngineReferenced :
			OutName = TEXT("Used by engine or plugins");
			OutToolTip = TEXT("Referenced from outside the scan. For example, by engine content, a plugin or Developers folder ")
				TEXT("that is not scanned, or an actor file of a level outside the scan.");
			Color = "ProjectCleaner.Color.Reason.Outside";
			break;
		case EPjcUsageReason::Indirect :
			OutName = TEXT("Source & config");
			OutToolTip = TEXT("Game C++, C# and .ini files name them by path, or they are in a folder the config always cooks.");
			Color = "ProjectCleaner.Color.Reason.Source";
			break;
		case EPjcUsageReason::ConfigFolder :
			OutName = TEXT("Config folders");
			OutToolTip = TEXT("Inside folders set to always cook or scanned for Data Registries.");
			Color = "ProjectCleaner.Color.Reason.ConfigFolder";
			break;
		case EPjcUsageReason::Localized :
			OutName = TEXT("Localized assets");
			OutToolTip = TEXT("Language copies of used assets in L10N folders.");
			Color = "ProjectCleaner.Color.Reason.Localized";
			break;
		case EPjcUsageReason::Editor :
			OutName = TEXT("Editor assets");
			OutToolTip = TEXT("Editor utilities, validators, scriptable tools and editor tool data.");
			Color = "ProjectCleaner.Color.Editor";
			break;
		case EPjcUsageReason::EditorSource :
			OutName = TEXT("Editor code");
			OutToolTip
				= TEXT("Only editor modules, Python scripts or editor config files name them by path. The editor uses them, the game does not.");
			Color = "ProjectCleaner.Color.Editor";
			break;
		case EPjcUsageReason::Excluded :
			OutName = TEXT("Excluded");
			OutToolTip = TEXT("Kept by your exclusions (Scan settings).");
			Color = "ProjectCleaner.Color.Muted";
			break;
		case EPjcUsageReason::Cinematic :
			OutName = TEXT("Cinematics");
			OutToolTip = TEXT("Level Sequences, Template Sequences and Movie Render configs.");
			Color = "ProjectCleaner.Color.Reason.Cinematic";
			break;
		case EPjcUsageReason::GameplayCue :
			OutName = TEXT("GameplayCue notifies");
			OutToolTip = TEXT("GameplayCue manager loads them by their tag.");
			Color = "ProjectCleaner.Color.Reason.GameplayCue";
			break;
		case EPjcUsageReason::FolderLabel :
			OutName = TEXT("Folder labels");
			OutToolTip = TEXT("In the folder of a Primary Asset Label with Label Assets In My Directory.");
			Color = "ProjectCleaner.Color.Yellow";
			break;
		case EPjcUsageReason::Megascans :
			OutName = TEXT("Megascans presets");
			OutToolTip = TEXT("Presets in MSPresets. The Megascans plugin loads them on import.");
			break;
		case EPjcUsageReason::Splash :
			OutName = TEXT("Splash content");
			OutToolTip = TEXT("Texture copies of splash images in Content/Splash. If you delete them, the editor imports them again.");
			Color = "ProjectCleaner.Color.Reason.Splash";
			break;
		case EPjcUsageReason::Dependency :
			OutName = TEXT("Dependencies");
			OutToolTip = TEXT("Used because a used asset references them.");
			Color = "ProjectCleaner.Color.UsedFill";
			break;
		default :
			OutName = TEXT("Other");
			OutToolTip = TEXT("Used for other reasons.");
			break;
	}
	OutColor = PjcWidgets::GetColor(Color);
}
