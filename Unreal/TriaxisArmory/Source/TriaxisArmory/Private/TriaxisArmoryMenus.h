// Copyright Diamond Era Games. Licensed under the GNU General Public License v3.0 or later (see LICENSE).

#pragma once

#include "CoreMinimal.h"

class UToolMenu;

namespace TriaxisArmoryMenus
{
	/** The Content Browser asset context menu TriaxisArmory extends. */
	extern const FName AssetContextMenu;
	/** Its section and the submenu entry in it. */
	extern const FName SectionName;
	extern const FName SubMenuName;

	/**
	 * Adds the TriaxisArmory section to an asset context menu: on a selection with static or skeletal meshes, a
	 * "TriaxisArmory" submenu with Export Weapons to Blender, the seven attachment kinds and Settings. On an actor's
	 * Blueprint the submenu brings the weapons sent from Blender into it (TriaxisArmoryTransfer).
	 */
	void AddSection(UToolMenu* Menu);
}
