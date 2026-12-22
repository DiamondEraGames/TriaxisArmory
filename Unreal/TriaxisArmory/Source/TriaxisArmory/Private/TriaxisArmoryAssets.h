// Copyright Diamond Era Games. Licensed under the GNU General Public License v3.0 or later (see LICENSE).

#pragma once

#include "CoreMinimal.h"
#include "TriaxisArmorySend.h"

class UAnimSequence;
class UMaterialInterface;
class USkeletalMesh;
class USkeleton;
class UTexture2D;
struct FTriaxisMeshData;

/**
 * Makes the assets of one send: the character's textures, materials, skeleton and mesh, and the animations, in folders
 * next to the Blueprint (Character, Character/Materials, Character/Textures, Animations). Sending again updates what
 * changed in Blender and leaves the rest alone: a material that exists already is never rewritten.
 */
class FTriaxisArmoryAssets
{
public:
	explicit FTriaxisArmoryAssets(const FTriaxisSend& InSend) : Send(InSend) {}

	/** The character's skeletal mesh; null (with a message) when it cannot be made. */
	USkeletalMesh* BuildCharacter(FString& OutError);

	/** One .ckanim of the send as an animation of Mesh's skeleton; null (with a message) when it cannot be made. */
	UAnimSequence* BuildAnimation(const FString& File, const FString& Name, USkeletalMesh* Mesh);

	/** Every package made or changed. */
	const TArray<UPackage*>& GetPackages() const { return Packages; }
	const TArray<FString>& GetMessages() const { return Messages; }
	void AddPackage(UPackage* Package) { Packages.AddUnique(Package); }

	/** The asset Name in Folder, made when it does not exist. A different kind of asset there: "Name_1" and so on. */
	template <typename AssetClass>
	AssetClass* FindOrCreate(const FString& Folder, const FString& Name, bool& bOutCreated)
	{
		return static_cast<AssetClass*>(FindOrCreateAsset(Folder, Name, AssetClass::StaticClass(), bOutCreated));
	}

	/** A name that is valid for an asset, with the prefix unless it has it already. */
	static FString AssetName(const TCHAR* Prefix, const FString& Name);

private:
	UObject* FindOrCreateAsset(const FString& Folder, const FString& Name, UClass* Class, bool& bOutCreated);
	UTexture2D* BuildTexture(const FTriaxisSendTexture& Texture, const FString& Kind);
	UMaterialInterface* BuildMaterial(const FTriaxisSendMaterial& Material);
	bool BuildMesh(USkeletalMesh* Mesh, bool bCreated, const FTriaxisMeshData& Data, const TArray<UMaterialInterface*>& Materials, FString& OutError);

	const FTriaxisSend& Send;
	TMap<FString, UTexture2D*> Textures;
	TArray<UPackage*> Packages;
	TArray<FString> Messages;
};
