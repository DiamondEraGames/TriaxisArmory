// Copyright Diamond Era Games. Licensed under the GNU General Public License v3.0 or later (see LICENSE).

#pragma once

#include "CoreMinimal.h"
#include "TriaxisArmorySend.h"

class UBlueprint;
class UPrimitiveComponent;

struct FTriaxisBuildResult
{
	bool bOk = false;
	/** One line for the user; what went differently than asked, line by line. */
	FString Summary;
	TArray<FString> Messages;
	UBlueprint* Blueprint = nullptr;
	TArray<UPackage*> Packages;
};

/**
 * Turns one send from Blender into a Character Blueprint with everything at the place it has in Blender's game view:
 *   First Person   capsule > camera > arms > weapon in the hand > attachments
 *   Full Body      capsule > mesh > weapon in the hand > attachments, and capsule > camera
 *   (no character) capsule > camera > weapon > attachments
 * and the Weapon Aim component. Plain engine components and Blueprint nodes: nothing in it needs this plugin. Sending
 * again updates it; what the user added stays.
 */
namespace TriaxisArmoryBlueprint
{
	/** Builds the assets and the Blueprint of the send in Dir. bSave: saves them. bOpen: opens the Blueprint. */
	FTriaxisBuildResult Build(const FString& Dir, bool bSave, bool bOpen);

	/** The mesh of a static or skeletal mesh component, and setting it. */
	UObject* MeshOf(const UActorComponent* Component);
	void SetMesh(UActorComponent* Component, UObject* Mesh);
	/** Plays Animation in a loop from the start of play (None: the mesh's rest pose). */
	void SetAnimation(UActorComponent* Component, UObject* Animation);
	/** Only the player who plays the character sees it, without a shadow: first-person arms and what they hold. */
	void SetOnlyOwnerSees(UPrimitiveComponent* Component);

	/** Saves packages; a source-controlled project checks them out. */
	bool Save(const TArray<UPackage*>& Packages);
}
