// Copyright Diamond Era Games. Licensed under the GNU General Public License v3.0 or later (see LICENSE).

#pragma once

#include "CoreMinimal.h"

class FSlateStyleSet;

/** TriaxisArmory's Slate style: its icon (Resources/Icon128.png) for the right-click menu. */
class FTriaxisArmoryStyle
{
public:
	static void Initialize();
	static void Shutdown();
	static FName GetStyleSetName();
	/** "TriaxisArmory.Icon": the plugin's emblem at menu size. */
	static const FName IconName;

private:
	static TSharedPtr<FSlateStyleSet> StyleSet;
};
