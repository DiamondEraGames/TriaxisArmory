// Copyright Diamond Era Games. Licensed under the GNU General Public License v3.0 or later (see LICENSE).

#include "TriaxisArmoryAssets.h"

#include "TriaxisArmoryBridge.h"
#include "TriaxisArmoryMeshFile.h"
#include "Animation/AnimData/IAnimationDataController.h"
#include "Animation/AnimSequence.h"
#include "Animation/Skeleton.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Components/SkinnedMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/SkeletalMeshSocket.h"
#include "Engine/Texture2D.h"
#include "ImageCore.h"
#include "ImageUtils.h"
#include "MaterialEditingLibrary.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionConstant.h"
#include "Materials/MaterialExpressionMultiply.h"
#include "Materials/MaterialExpressionOneMinus.h"
#include "Materials/MaterialExpressionScalarParameter.h"
#include "Materials/MaterialExpressionTextureSampleParameter2D.h"
#include "Materials/MaterialExpressionVectorParameter.h"
#include "MeshDescription.h"
#include "Misc/EngineVersionComparison.h"
#include "Misc/SecureHash.h"
#include "ObjectTools.h"
#include "PhysicsAssetUtils.h"
#include "PhysicsEngine/PhysicsAsset.h"
#include "ReferenceSkeleton.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "StaticToSkeletalMeshConverter.h"
#include "UObject/MetaData.h"
#include "UObject/Package.h"

#define LOCTEXT_NAMESPACE "TriaxisArmory"

namespace TriaxisArmoryAssetsLocals
{
	/** What an asset was made from: a send with the same data leaves it alone. */
	const FName SourceHashKey(TEXT("TriaxisArmorySource"));

	FString SourceHash(UObject* Asset)
	{
#if UE_VERSION_OLDER_THAN(5, 6, 0)
		return Asset->GetPackage()->GetMetaData()->GetValue(Asset, SourceHashKey);
#else
		return Asset->GetPackage()->GetMetaData().GetValue(Asset, SourceHashKey);
#endif
	}

	void SetSourceHash(UObject* Asset, const FString& Hash)
	{
#if UE_VERSION_OLDER_THAN(5, 6, 0)
		Asset->GetPackage()->GetMetaData()->SetValue(Asset, SourceHashKey, *Hash);
#else
		Asset->GetPackage()->GetMetaData().SetValue(Asset, SourceHashKey, *Hash);
#endif
	}

	/**
	 * Unreal only animates the bones that move skin (and those above them). A bone without any that carries a weapon needs
	 * a socket, or the weapon stays at the mesh's origin.
	 */
	void KeepAnimated(USkeletalMesh* Mesh, FName Bone)
	{
		const int32 Index = Mesh->GetRefSkeleton().FindBoneIndex(Bone);
		const FSkeletalMeshRenderData* Data = Mesh->GetResourceForRendering();
		if (Index == INDEX_NONE || !Data || Data->LODRenderData.Num() == 0 || Data->LODRenderData[0].RequiredBones.Contains(FBoneIndexType(Index)))
		{
			return;
		}
		for (int32 Socket = 0; Socket < Mesh->NumSockets(); ++Socket)
		{
			if (const USkeletalMeshSocket* Existing = Mesh->GetSocketByIndex(Socket); Existing && Existing->BoneName == Bone && Existing->bForceAlwaysAnimated)
			{
				return;
			}
		}
		USkeletalMeshSocket* Socket = NewObject<USkeletalMeshSocket>(Mesh);
		Socket->SocketName = FName(*(Bone.ToString() + TEXT("_Socket")));
		Socket->BoneName = Bone;
		Socket->bForceAlwaysAnimated = true;
		Mesh->AddSocket(Socket, false);
		Mesh->RebuildSocketMap();
	}

	FString FileHash(const FString& Path)
	{
		const FMD5Hash Hash = FMD5Hash::HashFile(*Path);
		return Hash.IsValid() ? LexToString(Hash) : FString();
	}

	/** The frame rate as Unreal keeps it: 23.976 is 24000/1001. */
	FFrameRate FrameRateOf(double Fps)
	{
		const double Whole = FMath::RoundToDouble(Fps);
		if (FMath::Abs(Fps - Whole) < 1.0e-3)
		{
			return FFrameRate(uint32(FMath::Max(1.0, Whole)), 1);
		}
		const double Ntsc = FMath::CeilToDouble(Fps);
		if (FMath::Abs(Fps - Ntsc * 1000.0 / 1001.0) < 1.0e-2)
		{
			return FFrameRate(uint32(Ntsc) * 1000, 1001);
		}
		return FFrameRate(uint32(FMath::RoundToDouble(Fps * 1000.0)), 1000);
	}

	/** The one project material with this exact name. Names Blender hands out by itself ("Material.001") never count. */
	UMaterialInterface* ProjectMaterial(const FString& Name, const FString& OwnFolder)
	{
		if (Name.IsEmpty() || Name.StartsWith(TEXT("Material")))
		{
			return nullptr;
		}
		TArray<FAssetData> Found;
		FARFilter Filter;
		Filter.ClassPaths.Add(UMaterialInterface::StaticClass()->GetClassPathName());
		Filter.bRecursiveClasses = true;
		Filter.PackagePaths.Add(TEXT("/Game"));
		Filter.bRecursivePaths = true;
		FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get().GetAssets(Filter, Found);
		Found.RemoveAll([&](const FAssetData& Asset)
		{
			return Asset.AssetName.ToString() != Name || Asset.PackagePath.ToString().StartsWith(OwnFolder);
		});
		return Found.Num() == 1 ? Cast<UMaterialInterface>(Found[0].GetAsset()) : nullptr;
	}
}

FString FTriaxisArmoryAssets::AssetName(const TCHAR* Prefix, const FString& Name)
{
	FString Result = ObjectTools::SanitizeObjectName(Name);
	Result.ReplaceInline(TEXT("."), TEXT("_"));
	Result.ReplaceInline(TEXT(" "), TEXT("_"));
	if (Result.IsEmpty())
	{
		Result = TEXT("Item");
	}
	for (const TCHAR* Other : { TEXT("MI_"), TEXT("M_"), TEXT("SKM_"), TEXT("SK_"), TEXT("SM_"), TEXT("T_") })
	{
		if (Result.StartsWith(Other) && Result.Len() > FCString::Strlen(Other))   // MI_Gloves is M_Gloves, not M_MI_Gloves
		{
			Result.RightChopInline(FCString::Strlen(Other));
			break;
		}
	}
	return Prefix + Result;
}

UObject* FTriaxisArmoryAssets::FindOrCreateAsset(const FString& Folder, const FString& Name, UClass* Class, bool& bOutCreated)
{
	bOutCreated = false;
	for (int32 Try = 0; Try < 100; ++Try)
	{
		const FString TryName = Try == 0 ? Name : FString::Printf(TEXT("%s_%d"), *Name, Try);
		const FString PackageName = Folder / TryName;
		UObject* Existing = StaticLoadObject(UObject::StaticClass(), nullptr, *(PackageName + TEXT(".") + TryName), nullptr, LOAD_NoWarn | LOAD_Quiet);
		if (Existing && !Existing->IsA(Class))
		{
			continue;   // something else has this name
		}
		if (Existing)
		{
			Packages.AddUnique(Existing->GetPackage());
			return Existing;
		}
		UPackage* Package = CreatePackage(*PackageName);
		Package->FullyLoad();
		UObject* Asset = NewObject<UObject>(Package, Class, FName(*TryName), RF_Public | RF_Standalone | RF_Transactional);
		FAssetRegistryModule::AssetCreated(Asset);
		Package->MarkPackageDirty();
		Packages.AddUnique(Package);
		bOutCreated = true;
		return Asset;
	}
	return nullptr;
}

UTexture2D* FTriaxisArmoryAssets::BuildTexture(const FTriaxisSendTexture& Texture, const FString& Kind)
{
	using namespace TriaxisArmoryAssetsLocals;
	const bool bNormal = Kind == TEXT("normal");
	const FString Key = FString::Printf(TEXT("%s|%d|%d"), *Texture.File, bNormal, Texture.bSRGB);
	if (UTexture2D** Known = Textures.Find(Key))
	{
		return *Known;
	}
	UTexture2D*& Result = Textures.Add(Key, nullptr);
	const FString Path = FPaths::Combine(Send.Dir, TEXT("textures"), Texture.File);
	const FString Hash = FileHash(Path);
	FImage Image;
	if (Hash.IsEmpty())
	{
		Messages.Add(FString::Printf(TEXT("The texture %s did not arrive."), *Texture.File));
		return nullptr;
	}
	bool bCreated = false;
	UTexture2D* Asset = FindOrCreate<UTexture2D>(Send.Folder / TEXT("Character/Textures"), AssetName(TEXT("T_"), FPaths::GetBaseFilename(Texture.File)), bCreated);
	if (!Asset)
	{
		return nullptr;
	}
	Result = Asset;
	if (!bCreated && SourceHash(Asset) == Hash)
	{
		return Asset;
	}
	if (!FImageUtils::LoadImage(*Path, Image))
	{
		Messages.Add(FString::Printf(TEXT("The texture %s could not be read."), *Texture.File));
		return Asset;
	}
	Asset->PreEditChange(nullptr);
	Asset->Source.Init(Image);
	Asset->Source.Compress();
	Asset->SRGB = Texture.bSRGB && !bNormal;
	Asset->bFlipGreenChannel = bNormal && !Texture.bDirectX;   // Blender's own normal maps have green up, Unreal's down
	Asset->CompressionSettings = bNormal ? TC_Normalmap : (Texture.bSRGB ? TC_Default : TC_Masks);
	if (Kind == TEXT("emissive") && Image.Format == ERawImageFormat::RGBA32F)
	{
		Asset->CompressionSettings = TC_HDR;
	}
	Asset->LODGroup = bNormal ? TEXTUREGROUP_CharacterNormalMap : (Texture.bSRGB ? TEXTUREGROUP_Character : TEXTUREGROUP_CharacterSpecular);
	SetSourceHash(Asset, Hash);
	Asset->PostEditChange();
	Asset->MarkPackageDirty();
	return Asset;
}

UMaterialInterface* FTriaxisArmoryAssets::BuildMaterial(const FTriaxisSendMaterial& Material)
{
	using namespace TriaxisArmoryAssetsLocals;
	if (!Material.UnrealPath.IsEmpty())
	{
		if (UMaterialInterface* Own = LoadObject<UMaterialInterface>(nullptr, *Material.UnrealPath, nullptr, LOAD_NoWarn | LOAD_Quiet))
		{
			return Own;
		}
	}
	const FString Folder = Send.Folder / TEXT("Character/Materials");
	if (UMaterialInterface* Same = ProjectMaterial(Material.Name, Send.Folder))
	{
		return Same;
	}
	bool bCreated = false;
	UMaterial* Asset = FindOrCreate<UMaterial>(Folder, AssetName(TEXT("M_"), Material.Name), bCreated);
	if (!Asset || !bCreated)
	{
		return Asset;   // yours by now: never rewritten
	}
	using Library = UMaterialEditingLibrary;
	int32 Row = 0;
	TMap<UTexture2D*, UMaterialExpressionTextureSampleParameter2D*> Samples;
	auto Sample = [&](const TCHAR* Kind, const TCHAR* Parameter) -> UMaterialExpressionTextureSampleParameter2D*
	{
		const FTriaxisSendTexture* Entry = Material.Textures.Find(Kind);
		UTexture2D* Texture = Entry ? BuildTexture(*Entry, Kind) : nullptr;
		if (!Texture)
		{
			return nullptr;
		}
		if (UMaterialExpressionTextureSampleParameter2D** Known = Samples.Find(Texture))
		{
			return *Known;
		}
		UMaterialExpressionTextureSampleParameter2D* Node = CastChecked<UMaterialExpressionTextureSampleParameter2D>(
			Library::CreateMaterialExpression(Asset, UMaterialExpressionTextureSampleParameter2D::StaticClass(), -700, Row++ * 260));
		Node->ParameterName = Parameter;
		Node->Texture = Texture;
		Node->AutoSetSampleType();
		Samples.Add(Texture, Node);
		return Node;
	};
	auto ChannelOutput = [&](const TCHAR* Kind) -> FString
	{
		const FString Channel = Material.Textures.FindChecked(Kind).Channel;
		return Channel.Len() == 1 ? Channel.ToUpper() : FString(TEXT("R"));
	};
	auto Scalar = [&](const TCHAR* Kind, const TCHAR* Map, const TCHAR* Parameter, float Value, EMaterialProperty Property)
	{
		if (UMaterialExpressionTextureSampleParameter2D* Node = Sample(Kind, Map))
		{
			const FString Output = ChannelOutput(Kind);
			if (Material.Textures.FindChecked(Kind).bInvert)
			{
				UMaterialExpression* Invert = Library::CreateMaterialExpression(Asset, UMaterialExpressionOneMinus::StaticClass(), -300, Node->MaterialExpressionEditorY + 80);
				Library::ConnectMaterialExpressions(Node, Output, Invert, FString());
				Library::ConnectMaterialProperty(Invert, FString(), Property);
				return;
			}
			Library::ConnectMaterialProperty(Node, Output, Property);
			return;
		}
		UMaterialExpressionScalarParameter* Node = CastChecked<UMaterialExpressionScalarParameter>(
			Library::CreateMaterialExpression(Asset, UMaterialExpressionScalarParameter::StaticClass(), -300, Row++ * 260));
		Node->ParameterName = Parameter;
		Node->DefaultValue = Value;
		Library::ConnectMaterialProperty(Node, FString(), Property);
	};
	auto Vector = [&](const TCHAR* Kind, const TCHAR* Map, const TCHAR* Parameter, const FLinearColor& Value, EMaterialProperty Property)
	{
		if (UMaterialExpressionTextureSampleParameter2D* Node = Sample(Kind, Map))
		{
			Library::ConnectMaterialProperty(Node, TEXT("RGB"), Property);
			return;
		}
		UMaterialExpressionVectorParameter* Node = CastChecked<UMaterialExpressionVectorParameter>(
			Library::CreateMaterialExpression(Asset, UMaterialExpressionVectorParameter::StaticClass(), -300, Row++ * 260));
		Node->ParameterName = Parameter;
		Node->DefaultValue = Value;
		Library::ConnectMaterialProperty(Node, FString(), Property);
	};
	Asset->CheckMaterialUsage(MATUSAGE_SkeletalMesh);
	Asset->TwoSided = Material.bTwoSided;
	Vector(TEXT("base_color"), TEXT("BaseColorMap"), TEXT("BaseColor"), Material.BaseColor, MP_BaseColor);
	Scalar(TEXT("roughness"), TEXT("RoughnessMap"), TEXT("Roughness"), Material.Roughness, MP_Roughness);
	Scalar(TEXT("metallic"), TEXT("MetallicMap"), TEXT("Metallic"), Material.Metallic, MP_Metallic);
	if (UMaterialExpressionTextureSampleParameter2D* Normal = Sample(TEXT("normal"), TEXT("NormalMap")))
	{
		Library::ConnectMaterialProperty(Normal, TEXT("RGB"), MP_Normal);
	}
	if (Material.Textures.Contains(TEXT("emissive")) || !Material.Emissive.IsAlmostBlack())
	{
		Vector(TEXT("emissive"), TEXT("EmissiveMap"), TEXT("Emissive"), Material.Emissive, MP_EmissiveColor);
	}
	if (Material.BlendMode == TEXT("masked"))
	{
		Asset->BlendMode = BLEND_Masked;
		Scalar(TEXT("alpha"), TEXT("AlphaMap"), TEXT("Alpha"), Material.Alpha, MP_OpacityMask);
	}
	else if (Material.BlendMode == TEXT("translucent"))
	{
		Asset->BlendMode = BLEND_Translucent;
		Asset->TranslucencyLightingMode = TLM_Surface;
		Scalar(TEXT("alpha"), TEXT("AlphaMap"), TEXT("Alpha"), Material.Alpha, MP_Opacity);
	}
	Library::RecompileMaterial(Asset);
	Asset->MarkPackageDirty();
	return Asset;
}

bool FTriaxisArmoryAssets::BuildMesh(USkeletalMesh* Mesh, bool bCreated, const FTriaxisMeshData& Data, const TArray<UMaterialInterface*>& Materials, FString& OutError)
{
	FReferenceSkeleton RefSkeleton;
	{
		FReferenceSkeletonModifier Modifier(RefSkeleton, nullptr);
		TArray<FTransform> Places;
		for (const FTriaxisMeshBone& Bone : Data.Bones)
		{
			FTransform Place = TriaxisArmoryMesh::BoneTransformFromBlenderMatrix(Bone.Matrix);
			Place.SetScale3D(FVector::OneVector);
			Place.NormalizeRotation();
			Modifier.Add(FMeshBoneInfo(FName(*Bone.Name), Bone.Name, Bone.Parent), Places.IsValidIndex(Bone.Parent) ? Place.GetRelativeTransform(Places[Bone.Parent]) : Place);
			Places.Add(Place);
		}
	}
	FMeshDescription Description;
	TriaxisArmoryMesh::ToMeshDescription(Data, Description);
	TArray<FSkeletalMaterial> Slots;
	for (int32 Index = 0; Index < Data.Groups.Num(); ++Index)
	{
		const FName Slot = Data.Groups[Index].SlotName;
		Slots.Emplace(Materials.IsValidIndex(Index) ? Materials[Index] : nullptr, Slot, Slot);
	}
	if (bCreated)
	{
		const FMeshDescription* Descriptions[] = { &Description };
#if UE_VERSION_OLDER_THAN(5, 8, 0)
		const bool bBuilt = FStaticToSkeletalMeshConverter::InitializeSkeletalMeshFromMeshDescriptions(Mesh, Descriptions, Slots, RefSkeleton, false, true);
#else
		FStaticToSkeletalMeshConverter::FInitializationParams Params;
		Params.Materials = Slots;
		const bool bBuilt = FStaticToSkeletalMeshConverter::InitializeSkeletalMeshFromMeshDescriptions(Mesh, Descriptions, RefSkeleton, Params);
#endif
		if (!bBuilt)
		{
			OutError = FString::Printf(TEXT("Unreal could not build the character mesh %s."), *Mesh->GetName());
		}
		return bBuilt;
	}
	// An earlier send made it: the same asset gets the new shape, so everything that uses it stays connected.
	FScopedSkeletalMeshPostEditChange PostEditChange(Mesh);
	Mesh->PreEditChange(nullptr);
	for (const FSkeletalMaterial& Old : Mesh->GetMaterials())   // materials assigned by hand in Unreal stay
	{
		for (FSkeletalMaterial& Slot : Slots)
		{
			if (Slot.ImportedMaterialSlotName == Old.ImportedMaterialSlotName && Old.MaterialInterface)
			{
				Slot.MaterialInterface = Old.MaterialInterface;
			}
		}
	}
	Mesh->SetMaterials(Slots);
	Mesh->SetRefSkeleton(RefSkeleton);
	Mesh->GetRefBasesInvMatrix().Reset();
	Mesh->CalculateInvRefMatrices();
	const FBox Bounds = Description.ComputeBoundingBox();
	Mesh->SetImportedBounds(FBoxSphereBounds(Bounds));
	Mesh->CreateMeshDescription(0, MoveTemp(Description));
	Mesh->CommitMeshDescription(0);
	return true;
}

USkeletalMesh* FTriaxisArmoryAssets::BuildCharacter(FString& OutError)
{
	using namespace TriaxisArmoryAssetsLocals;
	const FTriaxisSendCharacter& Character = Send.Character.GetValue();
	const FString MeshPath = FPaths::Combine(Send.Dir, Character.MeshFile);
	FTriaxisMeshData Data;
	if (!TriaxisArmoryMesh::Read(MeshPath, Data, OutError))
	{
		return nullptr;
	}
	if (!Data.IsSkinned() || Data.FaceSizes.Num() == 0)
	{
		OutError = TEXT("the character has no skinned mesh");
		return nullptr;
	}
	FString Hash = FileHash(MeshPath);
	if (const FTriaxisSendWeapon* Moving = Send.Weapons.FindByPredicate([](const FTriaxisSendWeapon& Weapon) { return Weapon.bMovesInHand; }))
	{
		// The bone a weapon rides on that moves in the hand.
		FTriaxisMeshBone& Bone = Data.Bones.AddDefaulted_GetRef();
		Bone.Name = TriaxisArmorySend::WeaponBone.ToString();
		Bone.Parent = 0;
		TriaxisArmoryMesh::BoneTransformToBlenderMatrix(Moving->Place, Bone.Matrix);
		Hash += TEXT("+weapon");
	}
	TArray<UMaterialInterface*> Materials;
	for (int32 Index = 0; Index < Data.Groups.Num(); ++Index)
	{
		const FTriaxisSendMaterial* Material = Character.Materials.IsValidIndex(Index) ? &Character.Materials[Index] : nullptr;
		Materials.Add(Material ? BuildMaterial(*Material) : nullptr);
	}

	const FString Folder = Send.Folder / TEXT("Character");
	bool bCreated = false;
	USkeletalMesh* Mesh = FindOrCreate<USkeletalMesh>(Folder, AssetName(TEXT("SK_"), Character.Name), bCreated);
	if (!Mesh)
	{
		OutError = FString::Printf(TEXT("cannot make the character mesh in %s"), *Folder);
		return nullptr;
	}
	if (!bCreated && SourceHash(Mesh) == Hash && Mesh->GetSkeleton())
	{
		return Mesh;
	}
	if (!BuildMesh(Mesh, bCreated, Data, Materials, OutError))
	{
		return nullptr;
	}
	bool bSkeletonCreated = false;
	USkeleton* Skeleton = Mesh->GetSkeleton();
	if (!Skeleton)
	{
		Skeleton = FindOrCreate<USkeleton>(Folder, Mesh->GetName() + TEXT("_Skeleton"), bSkeletonCreated);
	}
	if (!Skeleton)
	{
		OutError = FString::Printf(TEXT("cannot make the character's skeleton in %s"), *Folder);
		return nullptr;
	}
	if (!bSkeletonCreated)
	{
		Skeleton->Modify();
	}
	if (!Skeleton->MergeAllBonesToBoneTree(Mesh))
	{
		Skeleton->RecreateBoneTree(Mesh);   // another rig under the same name
	}
	Mesh->SetSkeleton(Skeleton);
	Skeleton->SetPreviewMesh(Mesh);
	Skeleton->MarkPackageDirty();
	Packages.AddUnique(Skeleton->GetPackage());
	// Its physics asset, as for every imported character: with it the mesh's bounds follow the posed bones. Without it
	// Unreal measures the rest pose, and raised arms vanish when only they are in the view.
	bool bPhysicsCreated = false;
	UPhysicsAsset* Physics = Mesh->GetPhysicsAsset();
	if (!Physics)
	{
		Physics = FindOrCreate<UPhysicsAsset>(Folder, Mesh->GetName() + TEXT("_PhysicsAsset"), bPhysicsCreated);
	}
	if (Physics && (bPhysicsCreated || !bCreated))
	{
		FPhysAssetCreateParams Params;
		FText PhysicsError;
		if (!FPhysicsAssetUtils::CreateFromSkeletalMesh(Physics, Mesh, Params, PhysicsError, true, false))
		{
			Messages.Add(FString::Printf(TEXT("%s has no physics asset (%s): its bounds stay those of the rest pose."), *Mesh->GetName(), *PhysicsError.ToString()));
		}
		Physics->MarkPackageDirty();
		Packages.AddUnique(Physics->GetPackage());
	}
	for (const FTriaxisSendWeapon& Weapon : Send.Weapons)
	{
		KeepAnimated(Mesh, Weapon.bMovesInHand ? TriaxisArmorySend::WeaponBone : Weapon.Hand);
	}
	SetSourceHash(Mesh, Hash);
	Mesh->MarkPackageDirty();
	return Mesh;
}

UAnimSequence* FTriaxisArmoryAssets::BuildAnimation(const FString& File, const FString& Name, USkeletalMesh* Mesh)
{
	using namespace TriaxisArmoryAssetsLocals;
	const FString Path = FPaths::Combine(Send.Dir, File);
	FTriaxisAnimation Animation;
	FString Error;
	if (!TriaxisArmorySend::ReadAnimation(Path, Animation, Error))
	{
		Messages.Add(FString::Printf(TEXT("The animation %s could not be read: %s."), *Name, *Error));
		return nullptr;
	}
	USkeleton* Skeleton = Mesh ? Mesh->GetSkeleton() : nullptr;
	if (!Skeleton)
	{
		Messages.Add(FString::Printf(TEXT("The animation %s has no skeleton to play on."), *Name));
		return nullptr;
	}
	bool bCreated = false;
	UAnimSequence* Sequence = FindOrCreate<UAnimSequence>(Send.Folder / TEXT("Animations"), AssetName(TEXT("AS_"), Name), bCreated);
	if (!Sequence)
	{
		return nullptr;
	}
	const FReferenceSkeleton& RefSkeleton = Mesh->GetRefSkeleton();
	const FString Hash = FileHash(Path) + FString::Printf(TEXT("+%s+%d"), *Skeleton->GetGuid().ToString(), RefSkeleton.GetRawBoneNum());
	if (!bCreated && Sequence->GetSkeleton() == Skeleton && SourceHash(Sequence) == Hash)
	{
		return Sequence;
	}
	if (!bCreated)
	{
		Sequence->Modify();
	}
	Sequence->SetSkeleton(Skeleton);
	Sequence->SetPreviewMesh(Mesh);

	const int32 NumBones = RefSkeleton.GetRawBoneNum();
	TArray<int32> InFile;   // each skeleton bone's column in the file
	for (int32 Bone = 0; Bone < NumBones; ++Bone)
	{
		InFile.Add(Animation.Bones.IndexOfByKey(RefSkeleton.GetBoneName(Bone)));
	}
	const int32 NumKeys = FMath::Max(2, Animation.NumFrames);   // a pose is an animation of two equal keys
	TArray<TArray<FVector>> Positions;
	TArray<TArray<FQuat>> Rotations;
	TArray<TArray<FVector>> Scales;
	Positions.SetNum(NumBones);
	Rotations.SetNum(NumBones);
	Scales.SetNum(NumBones);
	TArray<FTransform> Component;
	Component.SetNum(NumBones);
	for (int32 Key = 0; Key < NumKeys; ++Key)
	{
		const int32 Frame = FMath::Min(Key, Animation.NumFrames - 1);
		for (int32 Bone = 0; Bone < NumBones; ++Bone)
		{
			const int32 Parent = RefSkeleton.GetRawParentIndex(Bone);
			const FTransform& Rest = RefSkeleton.GetRawRefBonePose()[Bone];
			FTransform Local = Rest;
			if (InFile[Bone] != INDEX_NONE)
			{
				Component[Bone] = Animation.Place(Frame, InFile[Bone]);
				Local = Parent != INDEX_NONE ? Component[Bone].GetRelativeTransform(Component[Parent]) : Component[Bone];
				Local.NormalizeRotation();
				FQuat Rotation = Local.GetRotation();
				if (Key > 0 && (Rotation | Rotations[Bone].Last()) < 0.0)
				{
					Rotation = -Rotation;   // the short way between two keys
				}
				Positions[Bone].Add(Local.GetTranslation());
				Rotations[Bone].Add(Rotation);
				Scales[Bone].Add(Local.GetScale3D());
			}
			else
			{
				Component[Bone] = Parent != INDEX_NONE ? Rest * Component[Parent] : Rest;
			}
		}
	}

	IAnimationDataController& Controller = Sequence->GetController();
	Controller.OpenBracket(LOCTEXT("SendAnimation", "TriaxisArmory animation"), false);
	if (bCreated)
	{
		Controller.InitializeModel();
	}
	Controller.RemoveAllBoneTracks(false);
	Controller.SetFrameRate(FrameRateOf(Animation.FrameRate), false);
	Controller.SetNumberOfFrames(FFrameNumber(NumKeys - 1), false);
	for (int32 Bone = 0; Bone < NumBones; ++Bone)
	{
		if (InFile[Bone] != INDEX_NONE)
		{
			const FName BoneName = RefSkeleton.GetBoneName(Bone);
			Controller.AddBoneCurve(BoneName, false);
			Controller.SetBoneTrackKeys(BoneName, Positions[Bone], Rotations[Bone], Scales[Bone], false);
		}
	}
	Controller.NotifyPopulated();
	Controller.CloseBracket(false);
	SetSourceHash(Sequence, Hash);
	Sequence->PostEditChange();
	Sequence->MarkPackageDirty();
	return Sequence;
}

#undef LOCTEXT_NAMESPACE
