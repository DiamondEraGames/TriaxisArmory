// Copyright Diamond Era Games. Licensed under the GNU General Public License v3.0 or later (see LICENSE).

#include "TriaxisArmoryMenus.h"

#include "TriaxisArmoryBridge.h"
#include "TriaxisArmoryExporter.h"
#include "TriaxisArmoryStyle.h"
#include "ContentBrowserMenuContexts.h"
#include "ISettingsModule.h"
#include "Modules/ModuleManager.h"
#include "Styling/AppStyle.h"
#include "ToolMenus.h"

#define LOCTEXT_NAMESPACE "TriaxisArmory"

const FName TriaxisArmoryMenus::AssetContextMenu(TEXT("ContentBrowser.AssetContextMenu"));
const FName TriaxisArmoryMenus::SectionName(TEXT("TriaxisArmory"));
const FName TriaxisArmoryMenus::SubMenuName(TEXT("TriaxisArmory"));

namespace TriaxisArmoryMenusLocals
{
	bool AnyExportable(const TArray<FAssetData>& Assets)
	{
		return Assets.ContainsByPredicate([](const FAssetData& Asset) { return FTriaxisArmoryExporter::IsExportable(Asset); });
	}

	void AddExportEntry(FToolMenuSection& Section, ETriaxisArmoryCategory Category, const TArray<FAssetData>& Assets)
	{
		const FName Name(*FString::Printf(TEXT("TriaxisArmory_Export_%s"), *TriaxisArmoryCategory::Id(Category)));
		const FSlateIcon Icon(FAppStyle::GetAppStyleSetName(), Category == ETriaxisArmoryCategory::Weapons ? "ClassIcon.SkeletalMesh" : "ClassIcon.StaticMesh");
		Section.AddMenuEntry(Name, TriaxisArmoryCategory::MenuLabel(Category), TriaxisArmoryCategory::Tooltip(Category), Icon,
			FUIAction(FExecuteAction::CreateLambda([Assets, Category]()
			{
				FTriaxisArmoryBridge::Get().ExportSelection(Assets, Category);
			})));
	}

	/** The TriaxisArmory submenu: weapons, the seven attachment kinds, settings. */
	void FillSubMenu(UToolMenu* Menu, const TArray<FAssetData>& Assets)
	{
		FToolMenuSection& Weapons = Menu->AddSection(TEXT("TriaxisArmoryWeapons"), LOCTEXT("WeaponsSection", "Weapons"));
		AddExportEntry(Weapons, ETriaxisArmoryCategory::Weapons, Assets);
		FToolMenuSection& Attachments = Menu->AddSection(TEXT("TriaxisArmoryAttachments"), LOCTEXT("AttachmentsSection", "Attachments"));
		for (const ETriaxisArmoryCategory Category : { ETriaxisArmoryCategory::Scopes, ETriaxisArmoryCategory::LasersLights, ETriaxisArmoryCategory::Underbarrels,
			ETriaxisArmoryCategory::Stocks, ETriaxisArmoryCategory::Grips, ETriaxisArmoryCategory::Muzzles, ETriaxisArmoryCategory::Other })
		{
			AddExportEntry(Attachments, Category, Assets);
		}
		FToolMenuSection& Help = Menu->AddSection(TEXT("TriaxisArmoryHelp"), LOCTEXT("OptionsSection", "Options"));
		Help.AddMenuEntry(TEXT("TriaxisArmory_Settings"), LOCTEXT("Settings", "Settings..."),
			LOCTEXT("SettingsTip", "Which Blender to use, whether Blender opens after an export, textures, and which way your weapons and attachments point."),
			FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.Settings"),
			FUIAction(FExecuteAction::CreateLambda([]()
			{
				if (ISettingsModule* Settings = FModuleManager::GetModulePtr<ISettingsModule>(TEXT("Settings")))
				{
					Settings->ShowViewer(TEXT("Editor"), TEXT("Plugins"), TEXT("TriaxisArmory"));
				}
			})));
	}
}

void TriaxisArmoryMenus::AddSection(UToolMenu* Menu)
{
	using namespace TriaxisArmoryMenusLocals;
	if (!Menu)
	{
		return;
	}
	// No heading: the submenu entry itself says TriaxisArmory.
	FToolMenuSection& Section = Menu->FindOrAddSection(SectionName, FText::GetEmpty(),
		FToolMenuInsert(TEXT("GetAssetActions"), EToolMenuInsertType::After));
	Section.AddDynamicEntry(TEXT("TriaxisArmoryDynamic"), FNewToolMenuSectionDelegate::CreateLambda([](FToolMenuSection& InSection)
	{
		const UContentBrowserAssetContextMenuContext* Context = InSection.FindContext<UContentBrowserAssetContextMenuContext>();
		if (!Context || !AnyExportable(Context->SelectedAssets))
		{
			return;
		}
		const TArray<FAssetData> Assets = Context->SelectedAssets;
		InSection.AddSubMenu(SubMenuName, LOCTEXT("SubMenu", "TriaxisArmory"),
			LOCTEXT("SubMenuTip", "Send the selected meshes to Blender for animation: as weapons, or as attachments that every weapon in the .blend gets."),
			FNewToolMenuDelegate::CreateLambda([Assets](UToolMenu* SubMenu) { FillSubMenu(SubMenu, Assets); }),
			false, FSlateIcon(FTriaxisArmoryStyle::GetStyleSetName(), FTriaxisArmoryStyle::IconName));
	}));
}

#undef LOCTEXT_NAMESPACE
