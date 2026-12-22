// Copyright Diamond Era Games. Licensed under the GNU General Public License v3.0 or later (see LICENSE).

#include "TriaxisArmoryBridge.h"
#include "TriaxisArmoryMenus.h"
#include "TriaxisArmoryStyle.h"
#include "TriaxisArmoryTransfer.h"
#include "Modules/ModuleManager.h"
#include "ToolMenus.h"

/**
 * TriaxisArmory: Content Browser > right-click on meshes > TriaxisArmory.
 * The bridge's ticker turns Blender's answers into notifications. Nothing runs in commandlets.
 */
class FTriaxisArmoryModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		if (IsRunningCommandlet())
		{
			return;
		}
		bStarted = true;
		FTriaxisArmoryStyle::Initialize();
		FTriaxisArmoryBridge::Get().Startup();
		UObject::GetMetaDataTagsForAssetRegistry().Add(TriaxisArmoryTransfer::FromBlenderTag);   // the pickers and menus know them unloaded
		UToolMenus::RegisterStartupCallback(FSimpleMulticastDelegate::FDelegate::CreateRaw(this, &FTriaxisArmoryModule::RegisterMenus));
	}

	virtual void ShutdownModule() override
	{
		if (!bStarted)
		{
			return;
		}
		UToolMenus::UnRegisterStartupCallback(this);
		UToolMenus::UnregisterOwner(this);
		FTriaxisArmoryBridge::Get().Shutdown();
		FTriaxisArmoryStyle::Shutdown();
	}

private:
	void RegisterMenus()
	{
		FToolMenuOwnerScoped OwnerScoped(this);
		TriaxisArmoryMenus::AddSection(UToolMenus::Get()->ExtendMenu(TriaxisArmoryMenus::AssetContextMenu));
	}

	bool bStarted = false;
};

IMPLEMENT_MODULE(FTriaxisArmoryModule, TriaxisArmory)
