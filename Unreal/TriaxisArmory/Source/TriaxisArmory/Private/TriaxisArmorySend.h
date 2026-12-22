// Copyright Diamond Era Games. Licensed under the GNU General Public License v3.0 or later (see LICENSE).

#pragma once

#include "CoreMinimal.h"

/**
 * What Blender sends back (Resources/Blender/triaxis_armory/sender.py):
 *   Sends/<id>/scene.json         the character, the weapons with their attachments, and the views; read into FTriaxisSend
 *   Sends/<id>/character.ckmesh   the character in its rest pose (TriaxisArmoryMeshFile.h)
 *   Sends/<id>/textures/...       its images
 *   Sends/<id>/anim_<n>.ckanim    one animation: every bone's matrix on every frame
 * All places are read into Unreal's axes and centimetres, in the character's own space: the ground at the origin, looking
 * along +Y (as Unreal's skeletal meshes do).
 */

struct FTriaxisSendTexture
{
	/** File name in the send's textures folder. */
	FString File;
	bool bSRGB = false;
	/** "rgb", or the one channel that holds the value: "r", "g", "b" or "a". */
	FString Channel;
	bool bInvert = false;
	/** Normal maps: green points down (DirectX, Unreal's own); false: up (OpenGL, Blender's own). */
	bool bDirectX = false;
};

struct FTriaxisSendMaterial
{
	FString Name;
	/** The project's own material this one came from, when it came from Unreal. */
	FString UnrealPath;
	FLinearColor BaseColor = FLinearColor(0.8f, 0.8f, 0.8f);
	float Roughness = 0.6f;
	float Metallic = 0.0f;
	float Alpha = 1.0f;
	FLinearColor Emissive = FLinearColor::Black;
	/** base_color, roughness, metallic, normal, alpha, emissive */
	TMap<FString, FTriaxisSendTexture> Textures;
	/** opaque, masked, translucent */
	FString BlendMode;
	bool bTwoSided = false;
};

struct FTriaxisSendCharacter
{
	FString Name;
	FString MeshFile;
	FString RigType;
	TArray<FTriaxisSendMaterial> Materials;
	FName HandRight;
	FName HandLeft;
	FName Head;
};

struct FTriaxisSendAttachment
{
	FString Asset;
	FString Name;
	FString Category;
	/** In the weapon's own (rest) space. */
	FTransform Place;
};

struct FTriaxisSendAnimation
{
	FString Name;
	int32 Frames = 1;
	/** The character's bones. */
	FString File;
	/** The weapon's own bones (its bolt, magazine...). */
	FString WeaponFile;
};

struct FTriaxisSendWeapon
{
	FString Asset;
	FString Name;
	/** In the character's space. */
	FTransform Place;
	/** The bone that holds it, and the weapon's place relative to it. None: no character. */
	FName Hand;
	FTransform InHand;
	FVector Forward = FVector(0.0, 1.0, 0.0);
	FVector Up = FVector::UpVector;
	/** Where the hand holds it, in the weapon's space. */
	FVector Grip = FVector::ZeroVector;
	TArray<FString> Parts;
	TArray<FTriaxisSendAttachment> Attachments;
	/** The game view: X along the view, Z up. */
	FTransform HipView;
	float HipFOV = 90.0f;
	bool bHasAim = false;
	FTransform AimedView;
	float AimedFOV = 90.0f;
	/** The sight it aims through, for messages. */
	FString Sight;
	/** The animations move the weapon in the hand: it rides on the extra bone TA_Weapon. */
	bool bMovesInHand = false;
	TArray<FTriaxisSendAnimation> Animations;
};

struct FTriaxisSend
{
	/** The folder it was read from. */
	FString Dir;
	/** The Blueprint's name and content folder ("/Game/TriaxisArmory"). */
	FString Name;
	FString Folder;
	bool bFirstPerson = true;
	double FrameRate = 30.0;
	TOptional<FTriaxisSendCharacter> Character;
	TArray<FTriaxisSendWeapon> Weapons;
};

/** One .ckanim: every bone's component-space place on every frame. */
struct FTriaxisAnimation
{
	double FrameRate = 30.0;
	int32 NumFrames = 0;
	TArray<FName> Bones;
	/** NumFrames * Bones.Num(), frame after frame. */
	TArray<FTransform> Places;

	const FTransform& Place(int32 Frame, int32 Bone) const { return Places[Frame * Bones.Num() + Bone]; }
};

namespace TriaxisArmorySend
{
	/** The bone a weapon that moves in the hand rides on (sender.py adds it to the animation, Unreal to the skeleton). */
	extern const FName WeaponBone;

	bool Load(const FString& Dir, FTriaxisSend& Out, FString& OutError);
	bool ReadAnimation(const FString& Path, FTriaxisAnimation& Out, FString& OutError);
}
