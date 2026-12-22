// Copyright Diamond Era Games. Licensed under the GNU General Public License v3.0 or later (see LICENSE).

#pragma once

#include "CoreMinimal.h"

class UBlueprint;
class USkeletalMesh;
struct FAssetData;
struct FReferenceSkeleton;

/** What holds the weapons in the character that gets them. */
struct FTriaxisHolder
{
	enum class EKind : uint8
	{
		/** The arms from Blender, with their animation, on the character's camera. */
		Arms,
		/** A skeletal mesh of the character, in its hand. */
		Hand,
		/** The camera itself: weapons without hands. */
		Camera,
	};
	EKind Kind = EKind::Arms;
	/** Hand: the mesh component and its hand bone. */
	FName Component;
	FName Bone;

	bool operator==(const FTriaxisHolder& Other) const { return Kind == Other.Kind && Component == Other.Component; }
};

/** Everything the user can choose. Plan() fills in what fits the two Blueprints. */
struct FTriaxisTransferOptions
{
	UBlueprint* Source = nullptr;
	UBlueprint* Target = nullptr;
	FTriaxisHolder Holder;
	/** The character's camera component. */
	FName Camera;
	/** The character's own mesh the player no longer sees (with the arms from Blender). None: all stay. */
	FName Hide;
	bool bAim = true;
	/** The camera gets the field of view of Blender's game view. */
	bool bFieldOfView = true;
};

struct FTriaxisTransferPlan
{
	/** Empty when the transfer can be done, else why not. */
	FString Problem;
	FTriaxisTransferOptions Options;
	/** What the user can pick from. */
	TArray<FTriaxisHolder> Holders;
	TArray<FName> Cameras;
	/** The character's own first-person mesh, or its body when the player sees it: what Hide can be. */
	FName CanHide;
};

struct FTriaxisTransferResult
{
	bool bOk = false;
	FString Summary;
	TArray<FString> Messages;
};

/**
 * Add to Character Blueprint: brings the camera view, arms, weapons and attachments of a Blueprint that Send to Unreal
 * made into any existing Actor or Character Blueprint. It only adds components (and hides the character's own arms when
 * asked): graphs, variables, input and animations of the character stay as they are. Running it again updates what it
 * added; one Undo takes it back, and Remove() takes everything out again.
 */
namespace TriaxisArmoryTransfer
{
	/** Package metadata (and asset registry tag) of the Blueprints that Send to Unreal made. */
	extern const FName FromBlenderTag;

	/** Blueprint has weapons from Blender in it. */
	bool HasParts(const UBlueprint* Blueprint);
	/** Blueprint is one that Send to Unreal made (not a character that got its parts). */
	bool IsFromBlender(const UBlueprint* Blueprint);
	/** The same without loading it. */
	bool IsFromBlender(const FAssetData& Asset);
	void MarkFromBlender(UBlueprint* Blueprint);

	/** What fits the two Blueprints best. */
	FTriaxisTransferPlan Plan(UBlueprint* Source, UBlueprint* Target);
	/** The camera choice changed: the rest of the plan for it. */
	FTriaxisTransferPlan PlanWith(UBlueprint* Source, UBlueprint* Target, FName Camera);
	FTriaxisTransferResult Apply(const FTriaxisTransferOptions& Options);
	/** Takes everything Apply added out of a Blueprint, and shows again what it hid. */
	FTriaxisTransferResult Remove(UBlueprint* Target);

	/** "The arms from Blender, with their animation", "FirstPersonMesh: its hand_r". */
	FText LabelOf(const FTriaxisHolder& Holder);
	/** What Apply is going to do, line by line. */
	TArray<FText> Describe(const FTriaxisTransferPlan& Plan, const FTriaxisTransferOptions& Options);

	/** The right (or left) hand bone by its name, on any skeleton; None when there is none. */
	FName FindHand(const FReferenceSkeleton& Skeleton, bool bRight);
	/** A thing held in one skeleton's hand (relative to its hand bone) put the same way into another skeleton's hand. */
	bool ToOtherHand(const FReferenceSkeleton& From, FName FromBone, const FReferenceSkeleton& To, FName ToBone, FTransform& InOutPlace);

	/** Opens the window. Either may be null: the last Blueprint from Blender, and the project's default character. */
	void OpenWindow(UBlueprint* Source, UBlueprint* Target);
	/** The window's content (tests draw it). */
	TSharedRef<class SWidget> MakeContent(UBlueprint* Source, UBlueprint* Target, FSimpleDelegate OnClose);
}
