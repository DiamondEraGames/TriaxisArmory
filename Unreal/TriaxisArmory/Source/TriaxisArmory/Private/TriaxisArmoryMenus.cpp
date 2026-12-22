// Copyright Diamond Era Games. Licensed under the GNU General Public License v3.0 or later (see LICENSE).

#include "TriaxisArmoryMenus.h"

#include "TriaxisArmoryBridge.h"
#include "TriaxisArmoryExporter.h"
#include "TriaxisArmoryStyle.h"
#include "TriaxisArmoryTransfer.h"
#include "ContentBrowserMenuContexts.h"
#include "Engine/Blueprint.h"
#include "GameFramework/Actor.h"
#include "ISettingsModule.h"
#include "Misc/PackageName.h"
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

	/** The one selected Actor Blueprint, else nothing. */
	bool IsCharacter(const TArray<FAssetData>& Assets)
	{
		if (Assets.Num() != 1 || !Assets[0].IsInstanceOf<UBlueprint>())
		{
			return false;
		}
		FString Parent;
		Assets[0].GetTagValue(FBlueprintTags::NativeParentClassPath, Parent);
		const UClass* Class = FindObject<UClass>(nullptr, *FPackageName::ExportTextPathToObjectPath(Parent));
		return Class && Class->IsChildOf<AActor>();
	}

	/** On a Blueprint: weapons from Blender into a character, or out of it. */
	void FillCharacterMenu(UToolMenu* Menu, const FAssetData& Asset)
	{
		FToolMenuSection& Section = Menu->AddSection(TEXT("TriaxisArmoryCharacter"), LOCTEXT("CharacterSection", "Character"));
		const FSlateIcon AddIcon(FAppStyle::GetAppStyleSetName(), "Icons.PlusCircle");
		if (TriaxisArmoryTransfer::IsFromBlender(Asset))
		{
			Section.AddMenuEntry(TEXT("TriaxisArmory_ToCharacter"), LOCTEXT("ToCharacter", "Add to Character Blueprint..."),
				LOCTEXT("ToCharacterTip", "Brings the weapons, arms and aiming of this Blueprint into your own character's Blueprint."), AddIcon,
				FUIAction(FExecuteAction::CreateLambda([Asset]() { TriaxisArmoryTransfer::OpenWindow(Cast<UBlueprint>(Asset.GetAsset()), nullptr); })));
			return;
		}
		Section.AddMenuEntry(TEXT("TriaxisArmory_FromBlender"), LOCTEXT("FromBlender", "Add Weapons from Blender..."),
			LOCTEXT("FromBlenderTip", "Brings the weapons, arms and aiming that you sent from Blender into this Blueprint."), AddIcon,
			FUIAction(FExecuteAction::CreateLambda([Asset]() { TriaxisArmoryTransfer::OpenWindow(nullptr, Cast<UBlueprint>(Asset.GetAsset())); })));
		if (TriaxisArmoryTransfer::HasParts(Cast<UBlueprint>(Asset.GetAsset())))
		{
			Section.AddMenuEntry(TEXT("TriaxisArmory_RemoveParts"), LOCTEXT("RemoveParts", "Remove Weapons from Blender"),
				LOCTEXT("RemovePartsTip", "Takes everything TriaxisArmory added out of this Blueprint, and shows the character's own arms again."), FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.Delete"),
				FUIAction(FExecuteAction::CreateLambda([Asset]()
				{
					const FTriaxisTransferResult Result = TriaxisArmoryTransfer::Remove(Cast<UBlueprint>(Asset.GetAsset()));
					FTriaxisArmoryBridge::Get().Notify(Result.Summary, Result.bOk);
				})));
		}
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
		if (!Context)
		{
			return;
		}
		const TArray<FAssetData> Assets = Context->SelectedAssets;
		if (IsCharacter(Assets))
		{
			InSection.AddSubMenu(SubMenuName, LOCTEXT("SubMenu", "TriaxisArmory"),
				LOCTEXT("CharacterSubMenuTip", "Weapons from Blender in character Blueprints."),
				FNewToolMenuDelegate::CreateLambda([Assets](UToolMenu* SubMenu) { FillCharacterMenu(SubMenu, Assets[0]); }),
				false, FSlateIcon(FTriaxisArmoryStyle::GetStyleSetName(), FTriaxisArmoryStyle::IconName));
			return;
		}
		if (!AnyExportable(Assets))
		{
			return;
		}
		InSection.AddSubMenu(SubMenuName, LOCTEXT("SubMenu", "TriaxisArmory"),
			LOCTEXT("SubMenuTip", "Send the selected meshes to Blender for animation: as weapons, or as attachments that every weapon in the .blend gets."),
			FNewToolMenuDelegate::CreateLambda([Assets](UToolMenu* SubMenu) { FillSubMenu(SubMenu, Assets); }),
			false, FSlateIcon(FTriaxisArmoryStyle::GetStyleSetName(), FTriaxisArmoryStyle::IconName));
	}));
}

#undef LOCTEXT_NAMESPACE
