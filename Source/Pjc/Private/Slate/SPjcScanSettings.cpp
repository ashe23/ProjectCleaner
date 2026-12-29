// Copyright Ashot Barkhudaryan. All Rights Reserved.

#include "Slate/SPjcScanSettings.h"
#include "Slate/PjcWidgets.h"
#include "Slate/SPjcWindow.h"
#include "Slate/SPjcScanBar.h"
#include "PjcConstants.h"
#include "PjcFormat.h"
#include "PjcShim.h"
#include "PjcUnused.h"
#include "Slate/PjcTabs.h"
#include "PjcStyles.h"
#include "PjcSubsystem.h"
// Engine Headers
#include "Framework/Application/SlateApplication.h"
#include "HAL/FileManager.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/Paths.h"
#include "Styling/CoreStyle.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Input/SHyperlink.h"
#include "Widgets/Input/SMenuAnchor.h"
#include "Widgets/Input/SSearchBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SToolTip.h"
#include "Widgets/Text/STextBlock.h"

namespace
{
	// where a folded panel is remembered
	const TCHAR* PjcSettingsFoldSection = TEXT("ProjectCleaner.ScanSettings");

	// a list with more entries has a search, and shows this many at most
	constexpr int32 PjcSettingsMinSearch = 11;
	constexpr int32 PjcSettingsMaxEntries = 100;
	// place of the arrow before a label
	constexpr float PjcSettingsArrowWidth = 14.0f;
}	// namespace

void SPjcScanSettings::Construct(const FArguments& InArgs) {
	OnClose = InArgs._OnClose;
	FoldKey = InArgs._FoldKey;
	bFolded = !FoldKey.IsNone();
	if (bFolded && GConfig) {
		GConfig->GetBool(PjcSettingsFoldSection, *FoldKey.ToString(), bFolded, GEditorPerProjectIni);
	}
	ScanFinishedHandle = UPjcSubsystem::OnScanFinished().AddSP(this, &SPjcScanSettings::OnScanFinished);
	DraftEditedHandle = FPjcScanDraft::OnEdited().AddSP(this, &SPjcScanSettings::RequestRebuild);

	// clang-format off
	ChildSlot
	[
		SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight()
		[
			SAssignNew(Head, SBox).Padding(FMargin {6.0f, 6.0f, 6.0f, 6.0f})
		]
		+ SVerticalBox::Slot().FillHeight(1.0f)
		[
			SNew(SScrollBox)
			.Visibility_Lambda([this]() { return bFolded ? EVisibility::Collapsed : EVisibility::Visible; })
			+ SScrollBox::Slot()
			[
				SAssignNew(Body, SBox)
			]
		]
	];
	// clang-format on
	OnScanFinished();
}

SPjcScanSettings::~SPjcScanSettings() {
	UPjcSubsystem::OnScanFinished().Remove(ScanFinishedHandle);
	FPjcScanDraft::OnEdited().Remove(DraftEditedHandle);
}

void SPjcScanSettings::OnScanFinished() {
	const FPjcScanResult& Result = UPjcSubsystem::GetScanResult();

	// assets that start chains, by their own reason
	NumRoots.Reset();
	NumLocalized = 0;
	NumFolderLabelOnly = 0;
	NumFolderLabelUnused = Result.FolderLabelUnused.Num();
	SizeFolderLabelUnused = 0;
	for (const auto& Package : Result.FolderLabelUnused) {
		SizeFolderLabelUnused += Result.GetSize(Package);
	}
	for (const auto& Asset : Result.Assets) {
		const FPjcAssetUsage* Usage = Result.Usage.Find(Asset.PackageName);
		if (!Usage) continue;

		NumFolderLabelOnly += Usage->bFolderLabelOnly ? 1 : 0;
		if (Usage->Reason == EPjcUsageReason::Localized && Usage->bUsed) {
			++NumLocalized;
		}
		if (Usage->bUsed && Usage->Parent.IsNone()) {
			NumRoots.FindOrAdd(Usage->Reason)++;
		}
	}

	NumProjectPlugins = 0;
	for (const auto& Plugin : IPluginManager::Get().GetEnabledPluginsWithContent()) {
		const bool bOwn = Plugin->GetName().Equals(PjcConstants::ModulePjcName.ToString());
		NumProjectPlugins += Plugin->GetLoadedFrom() == EPluginLoadedFrom::Project && !bOwn ? 1 : 0;
	}

	// Content/Developers/<name>: one folder per developer
	TArray<FString> DeveloperFolders;
	IFileManager::Get().FindFiles(DeveloperFolders, *(FPaths::ProjectContentDir() / TEXT("Developers") / TEXT("*")), false, true);
	NumDeveloperFolders = DeveloperFolders.Num();

	Rebuild();
}

void SPjcScanSettings::RequestRebuild() {
	// next tick: the widget whose event asks for it is still running
	if (bRebuildPending) return;

	bRebuildPending = true;
	RegisterActiveTimer(0.0f, FWidgetActiveTimerDelegate::CreateLambda([this](double, float) {
							bRebuildPending = false;
							Rebuild();
							return EActiveTimerReturnType::Stop;
						}));
}

void SPjcScanSettings::Rebuild() {
	Head->SetContent(MakeHeader());
	if (bFolded) {
		Body->SetContent(SNullWidget::NullWidget);
		return;
	}

	const FPjcScanDraft& Edited = FPjcScanDraft::Get();
	const auto Roots = [this](const EPjcUsageReason Reason) {
		const int32* Num = NumRoots.Find(Reason);
		return Num ? *Num : 0;
	};
	const FString UnregisteredKeep = Edited.bUnregisteredPrimaryUsed ? TEXT("Keeps") : TEXT("Would keep");

	const TSharedRef<SVerticalBox> Scope = SNew(SVerticalBox);
	const TCHAR* PluginsText = TEXT("Scans content of project plugins too, not only /Game.");
	if (NumProjectPlugins == 0) {
		// clang-format off
		Scope->AddSlot().AutoHeight()
		[
			MakeNoteRow(TEXT("Project plugins"), TEXT("No plugins"), PluginsText, TEXT("Project has no plugins with content in its Plugins folder"))
		];
		// clang-format on
	}
	else {
		// clang-format off
		Scope->AddSlot().AutoHeight()
		[
			MakeSwitchRow(
				TEXT("Project plugins"),
				&FPjcScanDraft::bScanProjectPlugins,
				Edited.bScanProjectPlugins ? NumProjectPlugins : -1,
				PluginsText,
				Edited.bScanProjectPlugins ? FString::Printf(TEXT("%s project plugins with content"), *PjcFormat::Count(NumProjectPlugins)) : FString {}
			)
		];
		// clang-format on
	}
	if (Edited.bScanProjectPlugins && NumProjectPlugins > 0) {
		// clang-format off
		Scope->AddSlot().AutoHeight()
		[
			MakeListRows(
				TEXT("IgnoredPlugins"),
				TEXT("Ignored plugins"),
				&FPjcScanDraft::IgnoredPlugins,
				TEXT("Plugin name\u2026"),
				TEXT("These plugins are not scanned.")
			)
		];
		// clang-format on
	}

	const TCHAR* DevelopersText = TEXT("Scans Content/Developers, the test folders of each developer. When off, their assets are not listed ")
		TEXT("or deleted, and assets they use count as used.");
	if (NumDeveloperFolders == 0) {
		// clang-format off
		Scope->AddSlot().AutoHeight()
		[
			MakeNoteRow(TEXT("Developers folders"), TEXT("No Developers folder"), DevelopersText, TEXT("Project has no Content/Developers folder"))
		];
		// clang-format on
	}
	else {
		const FString Folders = PjcFormat::Count(NumDeveloperFolders);
		const FString DevelopersMore = Edited.bScanDevelopers
			? FString::Printf(TEXT("%s developer folders. Their unused assets are listed, and Clean project deletes them"), *Folders)
			: FString::Printf(TEXT("%s developer folders left out"), *Folders);
		// clang-format off
		Scope->AddSlot().AutoHeight()
		[
			MakeSwitchRow(
				TEXT("Developers folders"),
				&FPjcScanDraft::bScanDevelopers,
				Edited.bScanDevelopers ? NumDeveloperFolders : -1,
				DevelopersText,
				DevelopersMore
			)
		];
		// clang-format on
	}

	const int32 NumUnregistered = Roots(EPjcUsageReason::PrimaryClass);
	const FString UnregisteredUsed = FString::Printf(TEXT("%s %s used"), *UnregisteredKeep, *PjcFormat::Plural(NumUnregistered, TEXT("asset")));
	const FString UnregisteredMore = NumUnregistered > 0 ? UnregisteredUsed : TEXT("None in last scan");
	const FString LabelCount = PjcFormat::Plural(NumFolderLabelUnused, TEXT("asset"));
	const FString LabelSize = PjcFormat::Size(SizeFolderLabelUnused);
	const FString LabelText = FString::Printf(TEXT("%s in label folders (%s): used only when referenced"), *LabelCount, *LabelSize);
	const FString LabelUnused = NumFolderLabelUnused > 0 ? LabelText : FString {};
	const TSharedRef<SVerticalBox> Used = SNew(SVerticalBox);
	const TSharedRef<SVerticalBox> Rules = SNew(SVerticalBox);
	// clang-format off
	Used->AddSlot().AutoHeight()
	[
		MakeSwitchRow(
			TEXT("Unregistered primary classes"),
			&FPjcScanDraft::bUnregisteredPrimaryUsed,
			NumUnregistered,
			TEXT("Assets of a primary asset class that Asset Manager did not register count as used. For example, assets ")
				TEXT("outside its folders, or in a game feature plugin that is not registered yet."),
			UnregisteredMore
		)
	];
	Used->AddSlot().AutoHeight()
	[
		MakeSwitchRow(
			TEXT("Cinematics"),
			&FPjcScanDraft::bCinematicAssetsUsed,
			-1,
			TEXT("Level Sequences, Template Sequences and Movie Render configs count as used."),
			FString {}
		)
	];
	Rules->AddSlot().AutoHeight()
	[
		MakeFixedRow(
			TEXT("Primary assets"),
			Roots(EPjcUsageReason::Primary),
			TEXT("primary assets"),
			TEXT("Maps and assets that Asset Manager registers count as used. Assets and collections that Primary Asset ")
				TEXT("Labels list count as used too. Reference chains start from them.")
		)
	];
	Rules->AddSlot().AutoHeight()
	[
		MakeFixedRow(
			TEXT("Editor assets"),
			Roots(EPjcUsageReason::Editor),
			TEXT("editor assets"),
			TEXT("Editor utilities, validators, scriptable tools and tool data (bookmarks, presets, poses) count as used. ")
				TEXT("They show as Editor only.")
		)
	];
	Rules->AddSlot().AutoHeight()
	[
		MakeFixedRow(
			TEXT("Splash content"),
			Roots(EPjcUsageReason::Splash),
			TEXT("splash assets"),
			TEXT("Assets in Content/Splash count as used and show as Editor only. The editor imports splash images there ")
				TEXT("as textures. If you delete them, the editor imports them again.")
		)
	];
	Rules->AddSlot().AutoHeight()
	[
		MakeFixedRow(
			TEXT("Editor code"),
			Roots(EPjcUsageReason::EditorSource),
			TEXT("assets named in editor code"),
			TEXT("Assets named only in editor modules (module type Editor or UncookedOnly), Python scripts or editor config ")
				TEXT("files (DefaultEditor*.ini) count as used. They show as Editor only.")
		)
	];
	Rules->AddSlot().AutoHeight()
	[
		MakeFixedRow(
			TEXT("Source & config"),
			Roots(EPjcUsageReason::Indirect) + Roots(EPjcUsageReason::ConfigFolder),
			TEXT("assets named or in config folders"),
			TEXT("Assets named in game C++, C# and .ini files count as used, platform configs included. All assets in folders ")
				TEXT("that config always cooks count as used too (Additional Asset Directories to Cook, Data Registry scan folders).")
		)
	];
	Rules->AddSlot().AutoHeight()
	[
		MakeFixedRow(
			TEXT("Localized assets"),
			NumLocalized,
			TEXT("localized assets"),
			TEXT("Language copies in L10N folders count as used when their original is used.")
		)
	];
	Rules->AddSlot().AutoHeight()
	[
		MakeFixedRow(
			TEXT("Folder labels"),
			NumFolderLabelOnly,
			TEXT("assets in packaged label folders"),
			TEXT("Primary Asset Labels with Label Assets In My Directory count the assets in their folder as used when ")
				TEXT("the label's cook rule packages them. The rule must be Always Cook or a Development Always rule, ")
				TEXT("on a label type that is not editor only. Other labels only sort assets into chunks. ")
				TEXT("Their assets count as used only when referenced."),
			LabelUnused
		)
	];
	// clang-format on
	FRow Always;
	Always.Label = TEXT("Always on");
	Always.Value = PjcFormat::Plural(Rules->NumSlots(), TEXT("rule"));
	Always.bDim = true;
	Always.ToolTip = PjcWidgets::MakeToolTip(FText::FromString(TEXT("Rules that are always on")));
	Always.bOpen = bRulesOpen;
	Always.OnFold = FSimpleDelegate::CreateLambda([this]() {
		bRulesOpen = !bRulesOpen;
		RequestRebuild();
	});
	// clang-format off
	Used->AddSlot().AutoHeight()
	[
		MakeRow(Always)
	];
	// clang-format on
	if (bRulesOpen) {
		// clang-format off
		Used->AddSlot().AutoHeight()
		[
			Rules
		];
		// clang-format on
	}

	const TSharedRef<SVerticalBox> Exclusions = SNew(SVerticalBox);
	// clang-format off
	Exclusions->AddSlot().AutoHeight()
	[
		MakeListRows(
			TEXT("ExcludedFolders"),
			TEXT("Folders"),
			&FPjcScanDraft::ExcludedFolders,
			TEXT("Folder, e.g. /Game/Keep"),
			TEXT("Every asset in these folders is kept.")
		)
	];
	Exclusions->AddSlot().AutoHeight()
	[
		MakeListRows(
			TEXT("ExcludedClasses"),
			TEXT("Classes"),
			&FPjcScanDraft::ExcludedClasses,
			TEXT("Class path, e.g. /Script/Engine.Texture2D"),
			TEXT("Assets of these classes and their subclasses are kept. Assets they reference are kept too.")
		)
	];
	Exclusions->AddSlot().AutoHeight()
	[
		MakeListRows(
			TEXT("ExcludedAssets"),
			TEXT("Assets"),
			&FPjcScanDraft::ExcludedAssets,
			TEXT("Asset path, e.g. /Game/Maps/L_Main.L_Main"),
			TEXT("These assets count as used and are never deleted.")
		)
	];

	Body->SetContent(
		SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight()
		[
			MakeSection(TEXT("Scan"), TEXT("What is scanned"), Scope)
		]
		+ SVerticalBox::Slot().AutoHeight()
		[
			MakeSection(TEXT("Count as used"), TEXT("Rules that keep assets used. Locked rules are always on."), Used)
		]
		+ SVerticalBox::Slot().AutoHeight()
		[
			MakeSection(TEXT("Never delete"), TEXT("Always kept, never deleted"), Exclusions)
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(FMargin {8.0f, 2.0f, 8.0f, 8.0f})
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Text(FText::FromString(TEXT("Shared with the team")))
				.ToolTip(PjcWidgets::MakeToolTip(FText::FromString(TEXT("Settings are saved in Config/DefaultEditor.ini. Your team shares them through version control"))))
				.ColorAndOpacity(FSlateColor::UseSubduedForeground())
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
			[
				SNew(SHyperlink)
				.Text(FText::FromString(TEXT("Reset to defaults")))
				.ToolTip(PjcWidgets::MakeToolTip(FText::FromString(TEXT("Sets all scan settings to plugin defaults and scans again. Asks first."))))
				.Visibility_Lambda([]() { return FPjcScanDraft::Get().GetNumChanged() > 0 ? EVisibility::Visible : EVisibility::Collapsed; })
				.OnNavigate_Lambda([]() { ConfirmReset(); })
			]
		]
	);
	// clang-format on
}

TSharedRef<SWidget> SPjcScanSettings::MakeHeader() {
	TSharedRef<SWidget> Title = SNew(STextBlock).Text(FText::FromString(TEXT("Scan settings")));
	// in a column (Assets): the title folds the settings
	if (!FoldKey.IsNone()) {
		// clang-format off
		Title = SNew(SButton)
#if ENGINE_MAJOR_VERSION < 5
			.ForegroundColor(FSlateColor::UseForeground())
#endif
			.ButtonStyle(&PjcShim::GetStyle().GetWidgetStyle<FButtonStyle>(TEXT("NoBorder")))
			.ContentPadding(FMargin {0.0f, 3.0f})
			.Cursor(EMouseCursor::Hand)
			.ToolTip(PjcWidgets::MakeToolTip(FText::FromString(bFolded ? TEXT("Expand scan settings") : TEXT("Collapse scan settings"))))
			.OnClicked_Lambda([this]() {
				bFolded = !bFolded;
				if (GConfig) {
					GConfig->SetBool(PjcSettingsFoldSection, *FoldKey.ToString(), bFolded, GEditorPerProjectIni);
				}
				RequestRebuild();
				return FReply::Handled();
			})
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
				[
					SNew(SBox).WidthOverride(PjcSettingsArrowWidth).HAlign(HAlign_Left).VAlign(VAlign_Center)
					[
						SNew(SImage).Image(FPjcStyles::Get().GetBrush(bFolded ? "TreeArrow_Collapsed" : "TreeArrow_Expanded"))
					]
				]
				+ SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center)
				[
					Title
				]
			];
		// clang-format on
	}

	// clang-format off
	return SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center)
		[
			Title
		]
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(FMargin {8.0f, 0.0f, 2.0f, 0.0f})
		[
			SNew(STextBlock)
			.Text_Lambda([]() {
				const int32 Num = FPjcScanDraft::Get().GetNumChanged();
				return FText::FromString(Num > 0 ? PjcFormat::Count(Num) + TEXT(" changed") : FString {TEXT("Defaults")});
			})
			// not scanned yet
			.ColorAndOpacity_Lambda([]() {
				return FPjcScanDraft::IsChanged() ? FSlateColor {PjcWidgets::GetColor("ProjectCleaner.Color.Yellow")} : FSlateColor::UseSubduedForeground();
			})
		]
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(FMargin {6.0f, 0.0f, 2.0f, 0.0f})
		[
			SNew(SHyperlink)
			.Text(FText::FromString(TEXT("Undo")))
			.ToolTip(PjcWidgets::MakeToolTip(FText::FromString(TEXT("Restores settings of last scan"))))
			.Visibility_Lambda([]() { return FPjcScanDraft::IsChanged() ? EVisibility::Visible : EVisibility::Collapsed; })
			.OnNavigate_Lambda([]() { FPjcScanDraft::Revert(); })
		]
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
		[
			SNew(SButton)
#if ENGINE_MAJOR_VERSION < 5
			.ForegroundColor(FSlateColor::UseForeground())
#endif
			.ButtonStyle(&PjcShim::GetStyle().GetWidgetStyle<FButtonStyle>(TEXT("NoBorder")))
			.ContentPadding(FMargin {4.0f, 0.0f})
			.Cursor(EMouseCursor::Hand)
			.ToolTip(PjcWidgets::MakeToolTip(FText::FromString(TEXT("Hide scan settings"))))
			// in the side column of Assets the settings stay: no hide
			.Visibility(OnClose.IsBound() ? EVisibility::Visible : EVisibility::Collapsed)
			.OnClicked_Lambda([this]() {
				OnClose.ExecuteIfBound();
				return FReply::Handled();
			})
			[
				SNew(STextBlock).Text(FText::FromString(TEXT("\u00AB"))).ColorAndOpacity(FSlateColor::UseSubduedForeground())
			]
		];
	// clang-format on
}

TSharedRef<SWidget> SPjcScanSettings::MakeSection(const FString& Title, const FString& ToolTip, const TSharedRef<SWidget>& Content) {
	// clang-format off
	return SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight().Padding(FMargin {8.0f, 4.0f, 8.0f, 3.0f})
		[
			SNew(SBox).ToolTip(PjcWidgets::MakeToolTip(FText::FromString(ToolTip)))
			[
				PjcWidgets::MakeCardTitle(Title)
			]
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(FMargin {0.0f, 0.0f, 0.0f, 6.0f})
		[
			Content
		];
	// clang-format on
}

TSharedRef<SWidget> SPjcScanSettings::MakeRow(const FRow& Row) {
	TSharedRef<SWidget> Label = SNew(STextBlock).Text(FText::FromString(Row.Label));
	if (Row.OnFold.IsBound()) {
		const FSimpleDelegate OnFold = Row.OnFold;
		// clang-format off
		Label = SNew(SButton)
#if ENGINE_MAJOR_VERSION < 5
			.ForegroundColor(FSlateColor::UseForeground())
#endif
			.ButtonStyle(&PjcShim::GetStyle().GetWidgetStyle<FButtonStyle>(TEXT("NoBorder")))
			.ContentPadding(FMargin {0.0f})
			.Cursor(EMouseCursor::Hand)
			.OnClicked_Lambda([OnFold]() {
				OnFold.ExecuteIfBound();
				return FReply::Handled();
			})
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
				[
					SNew(SBox).WidthOverride(PjcSettingsArrowWidth).HAlign(HAlign_Left).VAlign(VAlign_Center)
					[
						SNew(SImage).Image(FPjcStyles::Get().GetBrush(Row.bOpen ? "TreeArrow_Expanded" : "TreeArrow_Collapsed"))
					]
				]
				+ SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center)
				[
					Label
				]
			];
		// clang-format on
	}

	// clang-format off
	return SNew(SBorder)
		.BorderImage(FCoreStyle::Get().GetBrush("NoBrush"))
		.Padding(0.0f)
		.ToolTip(Row.ToolTip)
		[
			SNew(SBox).MinDesiredHeight(22.0f)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth()
				[
					SNew(SBox).WidthOverride(2.0f)
					[
						SNew(SImage)
						.Image(FCoreStyle::Get().GetBrush("WhiteBrush"))
						.ColorAndOpacity(Row.bEdited ? PjcWidgets::GetColor("ProjectCleaner.Color.Yellow") : FLinearColor::Transparent)
					]
				]
				+ SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center).Padding(FMargin {6.0f + Row.Indent, 1.0f, 6.0f, 1.0f})
				[
					Label
				]
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
				[
					Row.Extra.IsValid() ? Row.Extra.ToSharedRef() : SNullWidget::NullWidget
				]
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(FMargin {8.0f, 0.0f, Row.Control.IsValid() ? 4.0f : 10.0f, 0.0f})
				[
					SNew(STextBlock)
					.Text(FText::FromString(Row.Value))
					.Font(PjcWidgets::GetFontMono(9))
					.ColorAndOpacity(Row.bDim ? FSlateColor::UseSubduedForeground() : FSlateColor::UseForeground())
				]
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
				[
					SNew(SBox)
					.WidthOverride(28.0f)
					.HAlign(HAlign_Center)
					.VAlign(VAlign_Center)
					.Visibility(Row.Control.IsValid() ? EVisibility::Visible : EVisibility::Collapsed)
					[
						Row.Control.IsValid() ? Row.Control.ToSharedRef() : SNullWidget::NullWidget
					]
				]
			]
		];
	// clang-format on
}

TSharedRef<SWidget> SPjcScanSettings::MakeNoteRow(const FString& Label, const FString& Note, const FString& Description, const FString& More) const {
	// clang-format off
	return SNew(SBorder)
		.BorderImage(FCoreStyle::Get().GetBrush("NoBrush"))
		.Padding(0.0f)
		.ToolTip(PjcWidgets::MakeToolTip(Label, Description, More))
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center).Padding(FMargin {8.0f, 4.0f, 6.0f, 4.0f})
			[
				SNew(STextBlock).Text(FText::FromString(Label))
			]
			// on the right, where the controls end
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(FMargin {4.0f, 0.0f, 8.0f, 0.0f})
			[
				SNew(STextBlock).Text(FText::FromString(Note)).ColorAndOpacity(FSlateColor::UseSubduedForeground())
			]
		];
	// clang-format on
}

void SPjcScanSettings::ConfirmReset() {
	const FPjcScanDraft& Now = FPjcScanDraft::Get();
	const FPjcScanDraft Defaults;

	// what changes, as it is now and as it will be
	TArray<FPjcWindowRow> Rows;
	const auto Add = [&Rows](const TCHAR* Name, const FString& Change) {
		FPjcWindowRow& Row = Rows.AddDefaulted_GetRef();
		Row.Name = Name;
		Row.Side = Change;
	};
	const auto Flag = [&Add](const TCHAR* Name, const bool bNow, const bool bDefault) {
		if (bNow != bDefault) {
			Add(Name, FString::Printf(TEXT("%s \u2192 %s"), bNow ? TEXT("on") : TEXT("off"), bDefault ? TEXT("on") : TEXT("off")));
		}
	};
	const auto List = [&Add](const TCHAR* Name, const TArray<FString>& Items) {
		if (Items.Num() > 0) {
			Add(Name, FString::Printf(TEXT("%s \u2192 none"), *PjcFormat::Count(Items.Num())));
		}
	};
	Flag(TEXT("Project plugins"), Now.bScanProjectPlugins, Defaults.bScanProjectPlugins);
	List(TEXT("Ignored plugins"), Now.IgnoredPlugins);
	Flag(TEXT("Developers folders"), Now.bScanDevelopers, Defaults.bScanDevelopers);
	Flag(TEXT("Unregistered primary classes"), Now.bUnregisteredPrimaryUsed, Defaults.bUnregisteredPrimaryUsed);
	Flag(TEXT("Cinematics"), Now.bCinematicAssetsUsed, Defaults.bCinematicAssetsUsed);
	List(TEXT("Excluded folders"), Now.ExcludedFolders);
	List(TEXT("Excluded classes"), Now.ExcludedClasses);
	List(TEXT("Excluded assets"), Now.ExcludedAssets);

	FPjcWindowView View;
	View.Title = TEXT("Scan settings");
	View.Icon = TEXT("Reset");
	View.Heading = TEXT("Reset ") + PjcFormat::Plural(Rows.Num(), TEXT("scan setting"));
	View.Text = TEXT("Then the project is scanned again.");
	View.Parts.Add({SNew(SPjcRowList).Rows(Rows).NumVisible(8), true});
	View.FooterText = TEXT("Your team shares these settings");
	View.FooterToolTip = TEXT("Saved in Config/DefaultEditor.ini");
	View.Buttons.SetNum(2);
	View.Buttons[0].Label = TEXT("Cancel");
	View.Buttons[1].Label = TEXT("Reset and scan");
	View.Buttons[1].Look = EPjcWindowButton::Main;
	if (SPjcWindow::Show(View) != 1) return;

	FPjcScanDraft::Get() = Defaults;
	FPjcScanDraft::NotifyEdited();
	FPjcScanDraft::Get().ApplyToSettings();
	SPjcScanBar::ScanProject();
}

TSharedRef<SWidget>
SPjcScanSettings::MakeFixedRow(const FString& Label, const int32 Num, const FString& What, const FString& Description, const FString& Extra) const {
	const FString Found = Num > 0 ? FString::Printf(TEXT("%s %s"), *PjcFormat::Count(Num), *What) : TEXT("No ") + What;
	const FString ExtraLine = Extra.IsEmpty() ? FString {} : Extra + TEXT("\n");
	const FString More = Found + TEXT(" in last scan\n") + ExtraLine + TEXT("Always on");
	// clang-format off
	const TSharedRef<SWidget> Lock = SNew(SBox).WidthOverride(12.0f).HeightOverride(12.0f).ToolTip(PjcWidgets::MakeToolTip(FText::FromString(TEXT("Always on"))))
		[
			SNew(SImage).Image(PjcShim::GetIconLock()).ColorAndOpacity(FSlateColor::UseSubduedForeground())
		];
	// clang-format on

	FRow Row;
	Row.Label = Label;
	Row.Value = Num > 0 ? PjcFormat::Count(Num) : TEXT("\u2013");
	Row.Control = Lock;
	Row.ToolTip = PjcWidgets::MakeToolTip(Label, Description, More);
	Row.bDim = true;
	Row.Indent = PjcSettingsArrowWidth;
	return MakeRow(Row);
}

TSharedRef<SWidget>
SPjcScanSettings::MakeSwitchRow(const FString& Label, FDraftFlag Flag, const int32 Num, const FString& Description, const FString& More) {
	const bool bValue = FPjcScanDraft::Get().*Flag;
	const bool bDefault = FPjcScanDraft {}.*Flag;
	const bool bChanged = bValue != bDefault;
	const FString MoreLine = More.IsEmpty() ? FString {} : More + TEXT("\n");
	const FString DefaultText = FString::Printf(TEXT("Default: %s"), bDefault ? TEXT("on") : TEXT("off"));
	const FString Lines = MoreLine + DefaultText + (bChanged ? TEXT(" \u00B7 changed") : TEXT(""));

	// clang-format off
	const TSharedRef<SWidget> Switch = SNew(SCheckBox)
		.Style(&PjcShim::GetCheckBoxStyle())
		.Cursor(EMouseCursor::Hand)
		.IsChecked(bValue ? ECheckBoxState::Checked : ECheckBoxState::Unchecked)
		.OnCheckStateChanged_Lambda([this, Flag](const ECheckBoxState State) {
			FPjcScanDraft::Get().*Flag = State == ECheckBoxState::Checked;
			FPjcScanDraft::NotifyEdited();
		});
	// clang-format on

	FRow Row;
	Row.Label = Label;
	Row.Value = Num < 0 ? FString {} : (Num > 0 ? PjcFormat::Count(Num) : TEXT("\u2013"));
	Row.Control = Switch;
	Row.ToolTip = PjcWidgets::MakeToolTip(Label, Description, Lines);
	Row.bEdited = bValue != FPjcScanDraft::FromSettings().*Flag;
	Row.bDim = true;
	return MakeRow(Row);
}

TSharedRef<SWidget>
SPjcScanSettings::MakeListRows(const FName Id, const FString& Label, FDraftList List, const FString& Placeholder, const FString& Description) {
	const TArray<FString>& Items = FPjcScanDraft::Get().*List;
	const TSharedRef<SVerticalBox> Rows = SNew(SVerticalBox);

	// + opens the picker, floating over the rows below (above them when there is no room)
	const bool bTypedIsPath = Id == FName {TEXT("ExcludedFolders")} || Id == FName {TEXT("ExcludedAssets")};
	const bool bTypedAllowed = Id != FName {TEXT("IgnoredPlugins")};
	const int32 MaxBeforeTyping = Id == FName {TEXT("ExcludedAssets")} ? 20 : 0;
	const auto MakePicker = [this, Id, List, Placeholder, bTypedIsPath, bTypedAllowed, MaxBeforeTyping]() -> TSharedRef<SWidget> {
		TArray<FPjcPickerItem> PickerItems;
		GetPickerItems(Id, PickerItems);
		// clang-format off
		const TSharedRef<SPjcListPicker> NewPicker = SNew(SPjcListPicker)
			.Items(PickerItems)
			.Added(FPjcScanDraft::Get().*List)
			.Hint(Placeholder)
			.Query(PickerQuery)
			.MaxBeforeTyping(MaxBeforeTyping)
			.bAllowTyped(bTypedAllowed)
			.bTypedIsPath(bTypedIsPath)
			.OnPicked_Lambda([this, Id, List](const FString& Value) {
				// a class name typed by hand is stored as its path
				const bool bClassList = List == &FPjcScanDraft::ExcludedClasses;
				const UClass* TypedClass = bClassList && !Value.Contains(TEXT("/")) ? PjcShim::FindClass(Value) : nullptr;
				const TSharedPtr<SPjcListPicker> Open = Picker.Pin();
				PickerQuery = Open.IsValid() ? Open->GetQuery() : FString {};
				OpenLists.Add(Id);
				(FPjcScanDraft::Get().*List).AddUnique(TypedClass ? TypedClass->GetPathName() : Value);
				FPjcScanDraft::NotifyEdited();
			})
			.OnClose_Lambda([this]() {
				AddingList = NAME_None;
				PickerQuery.Reset();
				RequestRebuild();
			});
		// clang-format on
		Picker = NewPicker;
		return NewPicker;
	};
	TSharedPtr<SMenuAnchor> Anchor;
	// clang-format off
	SAssignNew(Anchor, SMenuAnchor)
		.Placement(MenuPlacement_BelowAnchor)
		.OnGetMenuContent_Lambda(MakePicker)
		.OnMenuOpenChanged_Lambda([this, Id](const bool bOpen) {
			if (!bOpen && AddingList == Id && !bRebuildPending) {
				AddingList = NAME_None;
				PickerQuery.Reset();
			}
		})
		[
			SNew(SButton)
#if ENGINE_MAJOR_VERSION < 5
			.ForegroundColor(FSlateColor::UseForeground())
#endif
			.ButtonStyle(&PjcShim::GetStyle().GetWidgetStyle<FButtonStyle>(TEXT("NoBorder")))
			.ContentPadding(FMargin {4.0f, 0.0f})
			.Cursor(EMouseCursor::Hand)
			.ToolTip(PjcWidgets::MakeToolTip(FText::FromString(TEXT("Add"))))
			.OnClicked_Lambda([this, Id]() {
				const bool bOpen = AddingList != Id;
				AddingList = bOpen ? Id : NAME_None;
				PickerQuery.Reset();
				RequestRebuild();
				return FReply::Handled();
			})
			[
				SNew(SBox).WidthOverride(12.0f).HeightOverride(12.0f)
				[
					SNew(SImage).Image(FPjcStyles::Get().GetBrush("ProjectCleaner.Icon.Add")).ColorAndOpacity(FSlateColor::UseForeground())
				]
			]
		];
	// clang-format on
	const TSharedRef<SWidget> Add = Anchor.ToSharedRef();
	if (AddingList == Id) {
		// open once the rebuilt panel is shown
		const TWeakPtr<SMenuAnchor> WeakAnchor = Anchor;
		const auto OpenPicker = [WeakAnchor](double, float) {
			if (const TSharedPtr<SMenuAnchor> Pinned = WeakAnchor.Pin()) {
				Pinned->SetIsOpen(true);
			}
			return EActiveTimerReturnType::Stop;
		};
		RegisterActiveTimer(0.0f, FWidgetActiveTimerDelegate::CreateLambda(OpenPicker));
	}
	const bool bOpen = Items.Num() > 0 && OpenLists.Contains(Id);
	FRow Heading;
	Heading.Label = Label;
	Heading.Value = Items.Num() > 0 ? PjcFormat::Count(Items.Num()) : FString {};
	Heading.Control = Add;
	Heading.ToolTip = PjcWidgets::MakeToolTip(Label, Description, FString {});
	Heading.bEdited = Items != FPjcScanDraft::FromSettings().*List;
	Heading.bOpen = bOpen;
	if (Items.Num() == 0) {
		Heading.Indent = PjcSettingsArrowWidth;
	}
	else {
		Heading.OnFold = FSimpleDelegate::CreateLambda([this, Id]() {
			if (OpenLists.Remove(Id) == 0) {
				OpenLists.Add(Id);
			}
			RequestRebuild();
		});
	}
	if (bOpen) {
		const FString ClearTip = FString::Printf(TEXT("Clears all %s entries of %s. You can undo it."), *PjcFormat::Count(Items.Num()), *Label);
		// clang-format off
		Heading.Extra = SNew(SHyperlink)
			.Text(FText::FromString(TEXT("Clear")))
			.ToolTip(PjcWidgets::MakeToolTip(FText::FromString(ClearTip)))
			.OnNavigate_Lambda([List]() {
				(FPjcScanDraft::Get().*List).Reset();
				FPjcScanDraft::NotifyEdited();
			});
		// clang-format on
	}
	// clang-format off
	Rows->AddSlot().AutoHeight()
	[
		MakeRow(Heading)
	];
	// clang-format on
	if (!bOpen) return Rows;

	const TSharedRef<SVerticalBox> Entries = SNew(SVerticalBox);
	if (Items.Num() >= PjcSettingsMinSearch) {
		const FString Hint = FString::Printf(TEXT("Search %s %s"), *PjcFormat::Count(Items.Num()), *Label.ToLower());
		// clang-format off
		Rows->AddSlot().AutoHeight().Padding(FMargin {8.0f + PjcSettingsArrowWidth, 2.0f, 8.0f, 4.0f})
		[
			SNew(SSearchBox)
			.Style(&PjcShim::GetSearchBoxStyle())
			.InitialText(FText::FromString(ListSearch.FindRef(Id)))
			.HintText(FText::FromString(Hint))
			.OnTextChanged_Lambda([this, Id, List, Entries](const FText& Text) {
				ListSearch.Add(Id, Text.ToString().TrimStartAndEnd());
				FillEntries(Id, List, Entries);
			})
		];
		// clang-format on
	}
	else {
		ListSearch.Remove(Id);
	}
	FillEntries(Id, List, Entries);
	// clang-format off
	Rows->AddSlot().AutoHeight().Padding(FMargin {0.0f, 0.0f, 0.0f, 4.0f})
	[
		Entries
	];
	// clang-format on
	return Rows;
}

void SPjcScanSettings::FillEntries(const FName Id, FDraftList List, const TSharedRef<SVerticalBox>& Rows) {
	Rows->ClearChildren();
	const FString Search = ListSearch.FindRef(Id);
	const TArray<FString> Found = (FPjcScanDraft::Get().*List).FilterByPredicate([&Search](const FString& Entry) {
		return Search.IsEmpty() || Entry.Contains(Search);
	});
	const FMargin Padding {8.0f + PjcSettingsArrowWidth, 0.0f, 8.0f, 0.0f};
	const FSlateFontInfo Font = FPjcStyles::GetFont("Regular", 9);
	for (int32 Index = 0; Index < Found.Num() && Index < PjcSettingsMaxEntries; ++Index) {
		const FString Entry = Found[Index];
		FString Name;
		FString Where;
		SplitEntry(Entry, Name, Where);
		// clang-format off
		Rows->AddSlot().AutoHeight().Padding(Padding)
		[
			SNew(SBox).MinDesiredHeight(20.0f).ToolTip(PjcWidgets::MakeToolTip(FText::FromString(Entry)))
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center)
				[
					SNew(SBox).Clipping(EWidgetClipping::ClipToBounds)
					[
						SNew(SHorizontalBox)
						+ SHorizontalBox::Slot().AutoWidth()
						[
							SNew(STextBlock).Text(FText::FromString(Name)).Font(Font)
						]
						+ SHorizontalBox::Slot().AutoWidth().Padding(FMargin {8.0f, 0.0f, 0.0f, 0.0f})
						[
							SNew(STextBlock).Text(FText::FromString(Where)).Font(Font).ColorAndOpacity(FSlateColor::UseSubduedForeground())
						]
					]
				]
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
				[
					SNew(SButton)
#if ENGINE_MAJOR_VERSION < 5
					.ForegroundColor(FSlateColor::UseForeground())
#endif
					.ButtonStyle(&PjcShim::GetStyle().GetWidgetStyle<FButtonStyle>(TEXT("NoBorder")))
					.ContentPadding(FMargin {4.0f, 2.0f})
					.Cursor(EMouseCursor::Hand)
					.ToolTip(PjcWidgets::MakeToolTip(FText::FromString(TEXT("Remove"))))
					.OnClicked_Lambda([List, Entry]() {
						(FPjcScanDraft::Get().*List).Remove(Entry);
						FPjcScanDraft::NotifyEdited();
						return FReply::Handled();
					})
					[
						SNew(SBox).WidthOverride(10.0f).HeightOverride(10.0f)
						[
							SNew(SImage).Image(FPjcStyles::Get().GetBrush("ProjectCleaner.Icon.Close")).ColorAndOpacity(FSlateColor::UseSubduedForeground())
						]
					]
				]
			]
		];
		// clang-format on
	}
	if (Found.Num() == 0) {
		// clang-format off
		Rows->AddSlot().AutoHeight().Padding(Padding)
		[
			SNew(STextBlock).Text(FText::FromString(TEXT("No match"))).Font(Font).ColorAndOpacity(FSlateColor::UseSubduedForeground())
		];
		// clang-format on
	}
	const int32 NumMore = Found.Num() - PjcSettingsMaxEntries;
	if (NumMore <= 0) return;

	// Assets lists every excluded asset, with search and sort
	if (Id == FName {TEXT("ExcludedAssets")}) {
		// clang-format off
		Rows->AddSlot().AutoHeight().HAlign(HAlign_Left).Padding(Padding)
		[
			SNew(SHyperlink)
			.Text(FText::FromString(FString::Printf(TEXT("and %s more \u00B7 Show in Assets"), *PjcFormat::Count(NumMore))))
			.ToolTip(PjcWidgets::MakeToolTip(TEXT("Show in Assets"), TEXT("Opens Assets, Used, Excluded. Search, sort and remove exclusions there.")))
			.OnNavigate_Lambda([]() { PjcTabs::ShowSet(PjcTabs::GetMain(), EPjcAssetSet::Excluded); })
		];
		// clang-format on
		return;
	}
	// clang-format off
	Rows->AddSlot().AutoHeight().Padding(Padding)
	[
		SNew(STextBlock)
		.Text(FText::FromString(FString::Printf(TEXT("and %s more"), *PjcFormat::Count(NumMore))))
		.Font(Font)
		.ColorAndOpacity(FSlateColor::UseSubduedForeground())
	];
	// clang-format on
}

void SPjcScanSettings::SplitEntry(const FString& Entry, FString& OutName, FString& OutWhere) {
	OutName = Entry;
	OutWhere.Reset();
	// asset and class paths: the object after the dot, its package before it
	FString Path = Entry;
	FString Object;
	const bool bObject = Entry.StartsWith(TEXT("/")) && Entry.Split(TEXT("."), &Path, &Object, ESearchCase::CaseSensitive, ESearchDir::FromEnd);
	const bool bClass = Entry.StartsWith(TEXT("/Script/"));
	int32 Slash = INDEX_NONE;
	if (bObject && bClass) {
		OutName = Object;
		OutWhere = Path.Mid(8);
		return;
	}
	if (!Path.FindLastChar(TEXT('/'), Slash)) return;

	OutName = bObject ? Object : Path.Mid(Slash + 1);
	OutWhere = Path.Left(Slash);
	OutWhere.RemoveFromStart(TEXT("/Game"));
	OutWhere.RemoveFromStart(TEXT("/"));
}

void SPjcScanSettings::GetPickerItems(const FName Id, TArray<FPjcPickerItem>& OutItems) {
	OutItems.Reset();
	const FPjcScanResult& Result = UPjcSubsystem::GetScanResult();

	// project plugins with content, with their assets
	if (Id == FName {TEXT("IgnoredPlugins")}) {
		for (const auto& Plugin : IPluginManager::Get().GetEnabledPluginsWithContent()) {
			if (Plugin->GetLoadedFrom() != EPluginLoadedFrom::Project) continue;

			TArray<FAssetData> PluginAssets;
			UPjcSubsystem::GetModuleAssetRegistry().Get().GetAssetsByPath(FName {*(TEXT("/") + Plugin->GetName())}, PluginAssets, true);
			FPjcPickerItem& Item = OutItems.AddDefaulted_GetRef();
			Item.Value = Plugin->GetName();
			Item.Meta = PjcFormat::Plural(PluginAssets.Num(), TEXT("asset"));
			Item.Sort = PluginAssets.Num();
		}
		return;
	}

	// classes with assets in the project, most assets first
	if (Id == FName {TEXT("ExcludedClasses")}) {
		TMap<FName, TPair<FString, int32>> Classes;
		for (const auto& Asset : Result.Assets) {
			const FName ClassName = PjcShim::GetAssetClassName(Asset);
			TPair<FString, int32>* Found = Classes.Find(ClassName);
			if (!Found) {
				const UClass* AssetClass = Asset.GetClass();
				Found = &Classes.Add(ClassName, TPair<FString, int32> {AssetClass ? AssetClass->GetPathName() : ClassName.ToString(), 0});
			}
			++Found->Value;
		}
		for (const auto& Pair : Classes) {
			FPjcPickerItem& Item = OutItems.AddDefaulted_GetRef();
			Item.Value = Pair.Value.Key;
			Item.Label = FSoftObjectPath {Pair.Value.Key}.GetAssetName();
			Item.Meta = PjcFormat::Plural(Pair.Value.Value, TEXT("asset"));
			Item.Sort = Pair.Value.Value;
		}
		OutItems.Sort([](const FPjcPickerItem& A, const FPjcPickerItem& B) {
			return A.Sort > B.Sort;
		});
		return;
	}

	// every folder with its assets, by path
	if (Id == FName {TEXT("ExcludedFolders")}) {
		TMap<FString, int32> Folders;
		for (const auto& Asset : Result.Assets) {
			FString Path = Asset.PackagePath.ToString();
			while (!Path.IsEmpty()) {
				++Folders.FindOrAdd(Path);
				int32 Slash = INDEX_NONE;
				if (!Path.FindLastChar(TEXT('/'), Slash) || Slash == 0) break;
				Path.LeftInline(Slash);
			}
		}
		Folders.KeySort([](const FString& A, const FString& B) {
			return A < B;
		});
		for (const auto& Pair : Folders) {
			FPjcPickerItem& Item = OutItems.AddDefaulted_GetRef();
			Item.Value = Pair.Key;
			Item.Meta = PjcFormat::Plural(Pair.Value, TEXT("asset"));
			Item.Sort = Pair.Value;
		}
		return;
	}

	// assets by name, with their class and size
	for (const auto& Asset : Result.Assets) {
		const int64 Size = Result.GetSize(Asset.PackageName);
		FPjcPickerItem& Item = OutItems.AddDefaulted_GetRef();
		Item.Value = PjcShim::GetObjectPathString(Asset);
		Item.Label = Asset.AssetName.ToString();
		Item.Meta = FString::Printf(TEXT("%s \u00B7 %s"), *PjcWidgets::GetAssetType(Asset).Label, *PjcFormat::Size(Size));
		Item.Sort = Size;
	}
}
