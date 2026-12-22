// Copyright Diamond Era Games. Licensed under the GNU General Public License v3.0 or later (see LICENSE).

#pragma once

#include "CoreMinimal.h"

class UBlueprint;

/**
 * The Weapon Aim component: an ordinary Actor Component Blueprint made in the project (no C++ and no plugin needed to
 * play it). It aims the weapon its character holds: the weapon's sight comes to the camera (or the camera to the sight on
 * a full body) while the right mouse button is held, or on its Aim In / Aim Out functions.
 *
 * It finds its parts by itself: the camera by name (Camera Name), and the Aimed View of the weapon that shows, a camera
 * component on the weapon with the tag TA_AimedView, whose place and field of view are the aimed-in picture.
 */
namespace TriaxisArmoryAim
{
	extern const FName AssetName;

	/** Component tags the Blueprint reads. */
	extern const FName WeaponTag;
	extern const FName AimedViewTag;

	/** Its variables that a character's Blueprint sets. */
	extern const FName CameraNameVariable;
	extern const FName MoveCameraVariable;
	extern const FName ZoomOnlyVariable;
	extern const FName AnimationsVariable;
	extern const FName PlacesVariable;

	/** The component Blueprint in Folder, made when it is not there yet. */
	UBlueprint* FindOrCreate(const FString& Folder, bool& bOutCreated, FString& OutError);

	/**
	 * A Weapon Aim that 1.3.0 to 1.3.2 made: writes the sight's part of it anew (it never ran, so Sight Follow did
	 * nothing). Everything else in it, and a sight's part somebody wrote themselves, stays. True when it changed.
	 */
	bool Repair(UBlueprint* Blueprint);

	/** Sets a variable of a component made from the Blueprint (its template in a character's Blueprint). */
	void SetString(UObject* Component, FName Variable, const FString& Value);
	void SetBool(UObject* Component, FName Variable, bool bValue);
	bool GetBool(const UObject* Component, FName Variable);
	/** The two maps by weapon component name: what the arms play, and where they hang, while that weapon shows. */
	void SetWeapons(UObject* Component, const TMap<FString, UObject*>& Animations, const TMap<FString, FTransform>& Places);

	void GetWeapons(const UObject* Component, TMap<FString, UObject*>& OutAnimations, TMap<FString, FTransform>& OutPlaces);

	/** Component is a Weapon Aim component (also one renamed or edited in the project). */
	bool IsAimComponent(const UObject* Component);
}
