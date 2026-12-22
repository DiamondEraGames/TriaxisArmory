// Copyright Diamond Era Games. Licensed under the GNU General Public License v3.0 or later (see LICENSE).

#include "TriaxisArmoryBlueprint.h"

#include "TriaxisArmoryAim.h"
#include "TriaxisArmoryAssets.h"
#include "TriaxisArmoryBridge.h"
#include "TriaxisArmoryParts.h"
#include "TriaxisArmoryTransfer.h"
#include "Animation/AnimSequence.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Camera/CameraComponent.h"
#include "Components/CapsuleComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Editor.h"
#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "FileHelpers.h"
#include "GameFramework/Character.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/PackageName.h"
#include "Misc/ScopedSlowTask.h"
#include "ObjectTools.h"
#include "Subsystems/AssetEditorSubsystem.h"

#define LOCTEXT_NAMESPACE "TriaxisArmory"

namespace TriaxisArmoryBlueprintLocals
{
	/** The class of component that shows Mesh. */
	UClass* ComponentClassFor(const UObject* Mesh)
	{
		return Mesh && Mesh->IsA<USkeletalMesh>() ? USkeletalMeshComponent::StaticClass() : UStaticMeshComponent::StaticClass();
	}

	/** The bone everything on a weapon hangs on (its root bone), and the way from the weapon's space to that bone's. */
	void OnWeapon(const UObject* Mesh, const FTransform& InWeapon, FName& OutBone, FTransform& OutPlace)
	{
		OutBone = NAME_None;
		OutPlace = InWeapon;
		const USkeletalMesh* Skeletal = Cast<USkeletalMesh>(Mesh);
		if (Skeletal && Skeletal->GetRefSkeleton().GetRawBoneNum() > 0)
		{
			OutBone = Skeletal->GetRefSkeleton().GetBoneName(0);
			OutPlace = InWeapon.GetRelativeTransform(Skeletal->GetRefSkeleton().GetRawRefBonePose()[0]);
		}
	}

	/** Builds one Blueprint out of a send. */
	class FBuilder
	{
	public:
		FBuilder(const FTriaxisSend& InSend, FTriaxisArmoryAssets& InAssets, UBlueprint* Blueprint, FTriaxisBuildResult& InResult)
			: Parts(Blueprint), Send(InSend), Assets(InAssets), Result(InResult)
		{
		}

		bool Run(USkeletalMesh* InCharacter, UClass* AimClass)
		{
			Character = InCharacter;
			const ACharacter* Default = CastChecked<ACharacter>(Parts.GetBlueprint()->GeneratedClass->GetDefaultObject());
			const UCapsuleComponent* Capsule = Default->GetCapsuleComponent();
			CapsuleName = Capsule->GetFName();
			BodyName = Default->GetMesh()->GetFName();
			FloorToCapsule = FTransform(FVector(0.0, 0.0, -Capsule->GetUnscaledCapsuleHalfHeight()));
			bFullBody = Character && !Send.bFirstPerson;

			PutCamera();
			if (Character)
			{
				PutCharacter();
			}
			int32 Shown = 0;
			for (int32 Index = 0; Index < Send.Weapons.Num(); ++Index)
			{
				Shown += PutWeapon(Send.Weapons[Index], Shown == 0) ? 1 : 0;
			}
			if (Shown == 0)
			{
				return false;
			}
			if (AimClass)
			{
				PutAim(AimClass);
			}
			Parts.RemoveOthers([](const FTriaxisComponent&) { return true; });
			return true;
		}

		FTriaxisArmoryParts Parts;
		int32 NumWeapons = 0;
		int32 NumAttachments = 0;

	private:
		/** The camera's place on the capsule: the eye's height, looking straight ahead. The arms make up for the rest. */
		void PutCamera()
		{
			const FTriaxisSendWeapon& First = Send.Weapons[0];
			if (bFullBody)
			{
				// A full body stands in the capsule as in Blender, and the camera is where it is on it.
				const FTransform BodyOnCapsule = FTransform(FRotator(0.0, -90.0, 0.0)) * FloorToCapsule;
				CameraPlace = First.HipView * BodyOnCapsule;
			}
			else
			{
				const double Eye = First.HipView.GetTranslation().Z;
				const double Height = Eye > 120.0 && Eye < 220.0 ? Eye + FloorToCapsule.GetTranslation().Z : 64.0;
				CameraPlace = FTransform(FVector(0.0, 0.0, FMath::RoundToDouble(Height * 10.0) / 10.0));
			}
			FTriaxisPart Part;
			Part.Name = bFullBody ? TEXT("PlayerCamera") : TEXT("FirstPersonCamera");
			Part.Role = TriaxisArmoryRole::Camera;
			Part.Key = TEXT("Camera");
			Part.Class = UCameraComponent::StaticClass();
			Part.Parent = CapsuleName;
			Part.Place = CameraPlace;
			Part.Setup = [&First](UActorComponent* Component)
			{
				UCameraComponent* Camera = CastChecked<UCameraComponent>(Component);
				Camera->bUsePawnControlRotation = true;
				Camera->FieldOfView = First.HipFOV;
			};
			CameraName = Parts.Put(Part);
			if (ACharacter* Default = Cast<ACharacter>(Parts.GetBlueprint()->GeneratedClass->GetDefaultObject()))
			{
				Default->BaseEyeHeight = float(CameraPlace.GetTranslation().Z);
			}
		}

		/** The animation of a weapon that the arms play: the first one of the send that has the character's bones. */
		UAnimSequence* FirstAnimation(const FTriaxisSendWeapon& Weapon, bool bWeaponBones)
		{
			for (const FTriaxisSendAnimation& Animation : Weapon.Animations)
			{
				const FString& File = bWeaponBones ? Animation.WeaponFile : Animation.File;
				if (UAnimSequence** Found = File.IsEmpty() ? nullptr : Built.Find(File))
				{
					return *Found;
				}
			}
			return nullptr;
		}

		void BuildAnimations(const FTriaxisSendWeapon& Weapon, UObject* WeaponMesh)
		{
			for (const FTriaxisSendAnimation& Animation : Weapon.Animations)
			{
				if (Character && !Animation.File.IsEmpty())
				{
					Built.Add(Animation.File, Assets.BuildAnimation(Animation.File, Animation.Name, Character));
				}
				USkeletalMesh* Skeletal = Cast<USkeletalMesh>(WeaponMesh);
				if (Skeletal && !Animation.WeaponFile.IsEmpty())
				{
					Built.Add(Animation.WeaponFile, Assets.BuildAnimation(Animation.WeaponFile, Animation.Name + TEXT("_Weapon"), Skeletal));
				}
			}
		}

		FTransform ArmsPlace(const FTriaxisSendWeapon& Weapon) const
		{
			// The character's space (floor, looking along +Y) as the camera sees it.
			return Weapon.HipView.Inverse();
		}

		void PutCharacter()
		{
			BuildAnimations(Send.Weapons[0], nullptr);
			UAnimSequence* Animation = FirstAnimation(Send.Weapons[0], false);
			if (bFullBody)
			{
				if (USkeletalMeshComponent* Body = Cast<USkeletalMeshComponent>(Parts.Edit(BodyName)))
				{
					TriaxisArmoryBlueprint::SetMesh(Body, Character);
					TriaxisArmoryBlueprint::SetAnimation(Body, Animation);
					Body->SetRelativeTransform_Direct(FTransform(FRotator(0.0, -90.0, 0.0)) * FloorToCapsule);
				}
				HoldingName = BodyName;
				return;
			}
			FTriaxisPart Part;
			Part.Name = TEXT("Arms");
			Part.Role = TriaxisArmoryRole::Arms;
			Part.Key = TEXT("Arms");
			Part.Class = USkeletalMeshComponent::StaticClass();
			Part.Parent = CameraName;
			Part.Place = ArmsPlace(Send.Weapons[0]);
			Part.Setup = [this, Animation](UActorComponent* Component)
			{
				TriaxisArmoryBlueprint::SetMesh(Component, Character);
				TriaxisArmoryBlueprint::SetAnimation(Component, Animation);
				TriaxisArmoryBlueprint::SetOnlyOwnerSees(CastChecked<UPrimitiveComponent>(Component));
			};
			HoldingName = Parts.Put(Part);
		}

		bool PutWeapon(const FTriaxisSendWeapon& Weapon, bool bShow)
		{
			UObject* Mesh = StaticLoadObject(UObject::StaticClass(), nullptr, *Weapon.Asset, nullptr, LOAD_NoWarn | LOAD_Quiet);
			if (!Mesh || !(Mesh->IsA<USkeletalMesh>() || Mesh->IsA<UStaticMesh>()))
			{
				Result.Messages.Add(FString::Printf(TEXT("%s is not in this project (%s): send it to the project it came from, or move that asset here."), *Weapon.Name, *FPackageName::ObjectPathToPackageName(Weapon.Asset)));
				return false;
			}
			BuildAnimations(Weapon, Mesh);
			const bool bOwnerOnly = !bFullBody;
			FTriaxisPart Part;
			Part.Name = Weapon.Name;
			Part.Role = TriaxisArmoryRole::Weapon;
			Part.Key = Weapon.Name;
			Part.Class = ComponentClassFor(Mesh);
			if (Character)
			{
				Part.Parent = HoldingName;
				Part.Bone = Weapon.bMovesInHand ? TriaxisArmorySend::WeaponBone : Weapon.Hand;
				Part.Place = Weapon.bMovesInHand ? FTransform(FQuat::Identity, FVector::ZeroVector, Weapon.Place.GetScale3D()) : Weapon.InHand;
				if (Part.Bone.IsNone())
				{
					Part.Place = Weapon.Place;
				}
			}
			else
			{
				Part.Parent = CameraName;
				Part.Place = Weapon.Place.GetRelativeTransform(Weapon.HipView);
			}
			UAnimSequence* WeaponAnimation = FirstAnimation(Weapon, true);
			Part.Setup = [Mesh, WeaponAnimation, bOwnerOnly, bShow](UActorComponent* Component)
			{
				TriaxisArmoryBlueprint::SetMesh(Component, Mesh);
				if (WeaponAnimation)
				{
					TriaxisArmoryBlueprint::SetAnimation(Component, WeaponAnimation);
				}
				Show(Component, bOwnerOnly, bShow);
			};
			const FName WeaponName = Parts.Put(Part);
			if (WeaponName.IsNone())
			{
				return false;
			}
			++NumWeapons;

			for (const FString& PartPath : Weapon.Parts)
			{
				PutOnWeapon(Weapon, WeaponName, Mesh, PartPath, FPackageName::ObjectPathToObjectName(PartPath), FTransform::Identity, bOwnerOnly, bShow, false);
			}
			TMap<FString, int32> Count;
			for (const FTriaxisSendAttachment& Attachment : Weapon.Attachments)
			{
				const int32 Number = Count.FindOrAdd(Attachment.Name)++;
				const FString Name = Number > 0 ? FString::Printf(TEXT("%s_%d"), *Attachment.Name, Number + 1) : Attachment.Name;
				if (PutOnWeapon(Weapon, WeaponName, Mesh, Attachment.Asset, Name, Attachment.Place, bOwnerOnly, bShow, true))
				{
					++NumAttachments;
				}
			}
			if (Weapon.bHasAim)
			{
				FTriaxisPart View;
				View.Name = WeaponName.ToString() + TEXT("_AimedView");
				View.Role = TriaxisArmoryRole::AimedView;
				View.Key = Weapon.Name + TEXT("/AimedView");
				View.Class = UCameraComponent::StaticClass();
				View.Parent = WeaponName;
				OnWeapon(Mesh, Weapon.AimedView.GetRelativeTransform(Weapon.Place), View.Bone, View.Place);
				View.Setup = [&Weapon](UActorComponent* Component)
				{
					UCameraComponent* Camera = CastChecked<UCameraComponent>(Component);
					Camera->bAutoActivate = false;   // it marks the aimed-in view, it never becomes the player's camera
					Camera->FieldOfView = Weapon.AimedFOV;
					Camera->bUsePawnControlRotation = false;
				};
				Parts.Put(View);
				bAnyAim = true;
			}
			else
			{
				Result.Messages.Add(FString::Printf(TEXT("%s has no sight to aim through, so it only has its hip view."), *Weapon.Name));
			}
			if (Character && !bFullBody)
			{
				Places.Add(WeaponName.ToString(), ArmsPlace(Weapon));
			}
			if (UAnimSequence* Animation = FirstAnimation(Weapon, false))
			{
				Animations.Add(WeaponName.ToString(), Animation);
			}
			return true;
		}

		bool PutOnWeapon(const FTriaxisSendWeapon& Weapon, FName WeaponName, const UObject* WeaponMesh, const FString& Asset, const FString& Name, const FTransform& Place, bool bOwnerOnly, bool bShow, bool bTell)
		{
			UObject* Mesh = StaticLoadObject(UObject::StaticClass(), nullptr, *Asset, nullptr, LOAD_NoWarn | LOAD_Quiet);
			if (!Mesh || !(Mesh->IsA<USkeletalMesh>() || Mesh->IsA<UStaticMesh>()))
			{
				if (bTell)
				{
					Result.Messages.Add(FString::Printf(TEXT("%s is not in this project (%s), so it is not on %s."), *Name, *FPackageName::ObjectPathToPackageName(Asset), *Weapon.Name));
				}
				return false;
			}
			FTriaxisPart Part;
			Part.Name = Name;
			Part.Role = TriaxisArmoryRole::Attachment;
			Part.Key = Weapon.Name + TEXT("/") + Name;
			Part.Class = ComponentClassFor(Mesh);
			Part.Parent = WeaponName;
			OnWeapon(WeaponMesh, Place, Part.Bone, Part.Place);
			Part.Setup = [Mesh, bOwnerOnly, bShow](UActorComponent* Component)
			{
				TriaxisArmoryBlueprint::SetMesh(Component, Mesh);
				Show(Component, bOwnerOnly, bShow);
			};
			return !Parts.Put(Part).IsNone();
		}

		static void Show(UActorComponent* Component, bool bOwnerOnly, bool bShow)
		{
			UPrimitiveComponent* Primitive = CastChecked<UPrimitiveComponent>(Component);
			Primitive->SetVisibleFlag(bShow);
			if (bOwnerOnly)
			{
				TriaxisArmoryBlueprint::SetOnlyOwnerSees(Primitive);
			}
		}

		void PutAim(UClass* AimClass)
		{
			if (!bAnyAim && NumWeapons < 2)
			{
				return;
			}
			FTriaxisPart Part;
			Part.Name = TEXT("WeaponAim");
			Part.Role = TriaxisArmoryRole::Aim;
			Part.Key = TEXT("Aim");
			Part.Class = AimClass;
			Part.Setup = [this](UActorComponent* Component)
			{
				TriaxisArmoryAim::SetString(Component, TriaxisArmoryAim::CameraNameVariable, CameraName.ToString());
				TriaxisArmoryAim::SetBool(Component, TriaxisArmoryAim::MoveCameraVariable, bFullBody);
				TriaxisArmoryAim::SetWeapons(Component, Animations, Places);
			};
			Parts.Put(Part);
		}

		const FTriaxisSend& Send;
		FTriaxisArmoryAssets& Assets;
		FTriaxisBuildResult& Result;
		USkeletalMesh* Character = nullptr;
		FName CapsuleName;
		FName BodyName;
		FName CameraName;
		/** The component that holds the weapons. */
		FName HoldingName;
		FTransform FloorToCapsule;
		FTransform CameraPlace;
		bool bFullBody = false;
		bool bAnyAim = false;
		TMap<FString, UAnimSequence*> Built;
		TMap<FString, UObject*> Animations;
		TMap<FString, FTransform> Places;
	};

	/** The Character Blueprint to fill: the one an earlier send made, or a new one. */
	UBlueprint* FindOrCreateBlueprint(const FTriaxisSend& Send, bool& bOutCreated, FString& OutError)
	{
		bOutCreated = false;
		const FString Base = ObjectTools::SanitizeObjectName(Send.Name.IsEmpty() ? FString(TEXT("BP_Weapons")) : Send.Name);
		for (int32 Try = 0; Try < 100; ++Try)
		{
			const FString Name = Try == 0 ? Base : FString::Printf(TEXT("%s_%d"), *Base, Try);
			const FString PackageName = Send.Folder / Name;
			UObject* Existing = StaticLoadObject(UObject::StaticClass(), nullptr, *(PackageName + TEXT(".") + Name), nullptr, LOAD_NoWarn | LOAD_Quiet);
			if (UBlueprint* Blueprint = Cast<UBlueprint>(Existing))
			{
				if (FTriaxisArmoryParts::IsActorBlueprint(Blueprint) && Blueprint->GeneratedClass->IsChildOf<ACharacter>())
				{
					return Blueprint;
				}
			}
			if (Existing)
			{
				continue;
			}
			UPackage* Package = CreatePackage(*PackageName);
			Package->FullyLoad();
			UBlueprint* Blueprint = FKismetEditorUtilities::CreateBlueprint(ACharacter::StaticClass(), Package, FName(*Name), BPTYPE_Normal,
				UBlueprint::StaticClass(), UBlueprintGeneratedClass::StaticClass(), TEXT("TriaxisArmory"));
			if (Blueprint)
			{
				FAssetRegistryModule::AssetCreated(Blueprint);
				Package->MarkPackageDirty();
				bOutCreated = true;
			}
			else
			{
				OutError = FString::Printf(TEXT("cannot make the Blueprint %s"), *PackageName);
			}
			return Blueprint;
		}
		OutError = FString::Printf(TEXT("every name like %s is taken in %s"), *Base, *Send.Folder);
		return nullptr;
	}
}

UObject* TriaxisArmoryBlueprint::MeshOf(const UActorComponent* Component)
{
	if (const USkeletalMeshComponent* Skeletal = Cast<USkeletalMeshComponent>(Component))
	{
		return Skeletal->GetSkeletalMeshAsset();
	}
	const UStaticMeshComponent* Static = Cast<UStaticMeshComponent>(Component);
	return Static ? Static->GetStaticMesh() : nullptr;
}

void TriaxisArmoryBlueprint::SetMesh(UActorComponent* Component, UObject* Mesh)
{
	if (USkeletalMeshComponent* Skeletal = Cast<USkeletalMeshComponent>(Component))
	{
		Skeletal->SetSkeletalMeshAsset(Cast<USkeletalMesh>(Mesh));
	}
	else if (UStaticMeshComponent* Static = Cast<UStaticMeshComponent>(Component))
	{
		Static->SetStaticMesh(Cast<UStaticMesh>(Mesh));
	}
}

void TriaxisArmoryBlueprint::SetAnimation(UActorComponent* Component, UObject* Animation)
{
	if (USkeletalMeshComponent* Skeletal = Cast<USkeletalMeshComponent>(Component))
	{
		Skeletal->SetAnimationMode(EAnimationMode::AnimationSingleNode);
		Skeletal->AnimationData.AnimToPlay = Cast<UAnimationAsset>(Animation);
		Skeletal->AnimationData.bSavedLooping = true;
		Skeletal->AnimationData.bSavedPlaying = true;
		Skeletal->AnimationData.SavedPosition = 0.0f;
		Skeletal->AnimationData.SavedPlayRate = 1.0f;
	}
}

void TriaxisArmoryBlueprint::SetOnlyOwnerSees(UPrimitiveComponent* Component)
{
	Component->bOnlyOwnerSee = true;
	Component->CastShadow = false;
	Component->bCastDynamicShadow = false;
}

bool TriaxisArmoryBlueprint::Save(const TArray<UPackage*>& Packages)
{
	TArray<UPackage*> ToSave;
	for (UPackage* Package : Packages)
	{
		if (Package && Package->IsDirty())
		{
			ToSave.AddUnique(Package);
		}
	}
	return ToSave.Num() == 0 || UEditorLoadingAndSavingUtils::SavePackages(ToSave, false);
}

FTriaxisBuildResult TriaxisArmoryBlueprint::Build(const FString& Dir, bool bSave, bool bOpen)
{
	using namespace TriaxisArmoryBlueprintLocals;
	FTriaxisBuildResult Result;
	FTriaxisSend Send;
	FString Error;
	auto Fail = [&Result](const FString& Why)
	{
		Result.bOk = false;
		Result.Summary = TEXT("Unreal could not build the Blueprint: ") + Why;
		return Result;
	};
	if (!TriaxisArmorySend::Load(Dir, Send, Error))
	{
		return Fail(Error);
	}
	if (GEditor && GEditor->PlayWorld)
	{
		return Fail(TEXT("a game is playing in the editor. Stop it and send again."));
	}
	FText Reason;
	if (!FPackageName::IsValidLongPackageName(Send.Folder / TEXT("A"), false, &Reason))
	{
		return Fail(FString::Printf(TEXT("%s is no content folder (%s)"), *Send.Folder, *Reason.ToString()));
	}
	FScopedSlowTask Progress(4.0f, LOCTEXT("Building", "TriaxisArmory: building the Blueprint from Blender..."));
	Progress.MakeDialogDelayed(0.5f);

	FTriaxisArmoryAssets Assets(Send);
	USkeletalMesh* Character = nullptr;
	Progress.EnterProgressFrame(2.0f);
	if (Send.Character.IsSet())
	{
		Character = Assets.BuildCharacter(Error);
		if (!Character)
		{
			return Fail(Error);
		}
	}
	Progress.EnterProgressFrame(1.0f);
	bool bAimCreated = false;
	UBlueprint* Aim = TriaxisArmoryAim::FindOrCreate(Send.Folder, bAimCreated, Error);
	if (Aim)
	{
		if (!bAimCreated && TriaxisArmoryAim::Repair(Aim))
		{
			Result.Messages.Add(TEXT("Weapon Aim is up to date now: the sight stays in the middle while the arms move (its setting Sight Follow)."));
		}
		Assets.AddPackage(Aim->GetPackage());
	}
	else
	{
		Result.Messages.Add(FString::Printf(TEXT("The Blueprint has no Weapon Aim component: %s."), *Error));
	}
	bool bCreated = false;
	UBlueprint* Blueprint = FindOrCreateBlueprint(Send, bCreated, Error);
	if (!Blueprint)
	{
		return Fail(Error);
	}
	Assets.AddPackage(Blueprint->GetPackage());
	Progress.EnterProgressFrame(1.0f);
	FBuilder Builder(Send, Assets, Blueprint, Result);
	const bool bBuilt = Builder.Run(Character, Aim ? Aim->GeneratedClass.Get() : nullptr);
	const bool bCompiled = Builder.Parts.Compile(Error);
	Result.Blueprint = Blueprint;
	Result.Packages = Assets.GetPackages();
	Result.Messages.Append(Assets.GetMessages());
	if (!bBuilt)
	{
		return Fail(Result.Messages.Num() > 0 ? Result.Messages[0] : FString(TEXT("none of its weapons is in this project")));
	}
	if (!bCompiled)
	{
		return Fail(FString::Printf(TEXT("%s does not compile (%s)"), *Blueprint->GetName(), *Error));
	}
	TriaxisArmoryTransfer::MarkFromBlender(Blueprint);
	Blueprint->MarkPackageDirty();
	if (bSave && !Save(Result.Packages))
	{
		Result.Messages.Add(TEXT("Some of the new assets are not saved yet: File > Save All."));
	}
	Result.bOk = true;
	Result.Summary = FString::Printf(TEXT("%s %s in %s: %s%d weapon%s, %d attachment%s."), bCreated ? TEXT("Made") : TEXT("Updated"), *Blueprint->GetName(), *Send.Folder,
		Character ? TEXT("the character, ") : TEXT(""), Builder.NumWeapons, Builder.NumWeapons == 1 ? TEXT("") : TEXT("s"), Builder.NumAttachments, Builder.NumAttachments == 1 ? TEXT("") : TEXT("s"));
	if (bOpen && GEditor)
	{
		if (UAssetEditorSubsystem* Editors = GEditor->GetEditorSubsystem<UAssetEditorSubsystem>())
		{
			Editors->OpenEditorForAsset(Blueprint);
		}
		TArray<UObject*> Show = { Blueprint };
		GEditor->SyncBrowserToObjects(Show);
	}
	return Result;
}

#undef LOCTEXT_NAMESPACE
