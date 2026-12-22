// Copyright Diamond Era Games. Licensed under the GNU General Public License v3.0 or later (see LICENSE).

#pragma once

#include "CoreMinimal.h"

class UActorComponent;
class UBlueprint;
class USceneComponent;
class USCS_Node;

/** What a component TriaxisArmory put in a Blueprint is, kept as its first component tag (weapons: TriaxisArmoryAim's). */
namespace TriaxisArmoryRole
{
	extern const FName Camera;
	extern const FName Arms;
	extern const FName Weapon;
	extern const FName Attachment;
	extern const FName AimedView;
	extern const FName Aim;

	/** The role of a component, None for one that is not ours. */
	FName Of(const UActorComponent* Template);
}

/** A component of a Blueprint, wherever it comes from: C++, a parent Blueprint or the Blueprint itself. */
struct FTriaxisComponent
{
	/** Its variable name (C++: the component's own name). */
	FName Name;
	/** Its values in this Blueprint. */
	UActorComponent* Template = nullptr;
	/** Null for a component from C++. */
	USCS_Node* Node = nullptr;
	/** Made in this Blueprint itself. */
	bool bOwn = false;
	/** What it hangs on, None for the root. */
	FName Parent;
	FName Socket;

	USceneComponent* Scene() const;
};

/** One component to put in a Blueprint. */
struct FTriaxisPart
{
	/** Its variable name, when that is free. */
	FString Name;
	FName Role;
	/** What makes it the same part next time ("FGP_Dmr1/eotech_exps3"): it is updated then, not added again. */
	FString Key;
	UClass* Class = nullptr;
	/** The component it hangs on (None: the root) and the bone or socket there. */
	FName Parent;
	FName Bone;
	FTransform Place;
	/** Its other values, on the component's template. */
	TFunction<void(UActorComponent*)> Setup;
};

/** Reads and changes the components of one Actor Blueprint. The changes can be undone. */
class FTriaxisArmoryParts
{
public:
	explicit FTriaxisArmoryParts(UBlueprint* InBlueprint) : Blueprint(InBlueprint) {}

	static bool IsActorBlueprint(const UBlueprint* Blueprint);

	/** Every component, parents before children where the Blueprint knows them so. */
	TArray<FTriaxisComponent> All() const;
	bool Find(FName Name, FTriaxisComponent& Out) const;
	/** Its component-space chain up to the root: Child hangs somewhere under Ancestor. */
	bool IsUnder(FName Child, FName Ancestor) const;
	/** The place of a component relative to the root, as the Blueprint viewport shows it (bones in their rest pose). */
	FTransform PlaceOf(FName Name) const;

	/** Adds the part, or updates the one with the same key. Returns its variable name, None when that failed. */
	FName Put(const FTriaxisPart& Part);
	/** Removes our parts that were not Put since this object was made. What the user hung on them moves up to their parent. */
	int32 RemoveOthers(TFunctionRef<bool(const FTriaxisComponent&)> Which);

	/** The component's template to change (an inherited component gets its own values in this Blueprint). */
	UActorComponent* Edit(FName Name);

	/** Rebuilds the Blueprint; false with the first error when it does not compile. */
	bool Compile(FString& OutError);

	UBlueprint* GetBlueprint() const { return Blueprint; }
	const TSet<FName>& GetPut() const { return Done; }

private:
	bool IsFree(const FString& Name) const;
	void Attach(USCS_Node* Node, FName Parent);
	void Detach(USCS_Node* Node);

	UBlueprint* Blueprint;
	TSet<FName> Done;
};
