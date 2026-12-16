// Copyright Diamond Era Games. Licensed under the GNU General Public License v3.0 or later (see LICENSE).

#pragma once

#include "CoreMinimal.h"

namespace TriaxisArmoryFileDialog
{
	/**
	 * The file explorer for picking a .blend: an existing file (the import goes into it) or a new name (Blender makes the
	 * file). Its button says "Import Here" and it never asks to replace an existing file, because nothing is replaced.
	 * Returns false when the user cancels.
	 */
	bool PickBlendFile(const FString& Title, const FString& DefaultFile, FString& OutPath);
}
