// Copyright Diamond Era Games. Licensed under the GNU General Public License v3.0 or later (see LICENSE).

#include "TriaxisArmoryTransfer.h"

#include "TriaxisArmoryAim.h"
#include "TriaxisArmoryBlueprint.h"
#include "TriaxisArmoryBridge.h"
#include "TriaxisArmoryParts.h"
#include "Animation/AnimData/IAnimationDataModel.h"
#include "Animation/AnimSequence.h"
#include "AssetRegistry/AssetData.h"
#include "Camera/CameraComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Editor.h"
#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Engine/Engine.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/SkeletalMeshSocket.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshSocket.h"
#include "GameFramework/Character.h"
#include "GameFramework/SpringArmComponent.h"
#include "Internationalization/Regex.h"
#include "Misc/EngineVersionComparison.h"
#include "ScopedTransaction.h"
#include "UObject/MetaData.h"
#include "UObject/Package.h"

#define LOCTEXT_NAMESPACE "TriaxisArmory"

const FName TriaxisArmoryTransfer::FromBlenderTag(TEXT("TriaxisArmoryFromBlender"));

namespace TriaxisArmoryTransferLocals
{
	/** The tag of a character's own mesh that Apply hid, with how. */
	const FName HiddenTag(TEXT("TA_Hidden"));
	const FName HiddenFromOwnerTag(TEXT("TA_HiddenFromOwner"));
	const FName RefreshTag(TEXT("TA_KeepsPose"));

	/** "mixamorig:RightHand" -> mixamorig, right, hand; "hand_r", "R_Hand", "Bip001 R Hand" -> .., r, hand */
	TArray<FString> Words(const FString& Name)
	{
		TArray<FString> Result;
		FString Word;
		auto Flush = [&]()
		{
			if (!Word.IsEmpty())
			{
				Result.Add(Word.ToLower());
				Word.Reset();
			}
		};
		for (int32 Index = 0; Index < Name.Len(); ++Index)
		{
			const TCHAR Char = Name[Index];
			if (!FChar::IsAlnum(Char))
			{
				Flush();
				continue;
			}
			const bool bUpper = FChar::IsUpper(Char);
			if (bUpper && Index > 0 && (FChar::IsLower(Name[Index - 1]) || FChar::IsDigit(Name[Index - 1])
				|| (FChar::IsUpper(Name[Index - 1]) && Index + 1 < Name.Len() && FChar::IsLower(Name[Index + 1]))))
			{
				Flush();
			}
			Word += Char;
		}
		Flush();
		return Result;
	}

	bool StartsWithAny(const FString& Word, std::initializer_list<const TCHAR*> Starts)
	{
		for (const TCHAR* Start : Starts)
		{
			if (Word.StartsWith(Start))
			{
				return true;
			}
		}
		return false;
	}

	/** The hand as a frame of its own: X from the wrist to the knuckles, Y from the index to the little finger. */
	struct FHand
	{
		/** Relative to the hand bone. */
		FTransform Frame;
		/** Wrist to knuckles, cm. */
		double Length = 0.0;
	};

	TArray<FTransform> RestPose(const FReferenceSkeleton& Skeleton)
	{
		TArray<FTransform> Result;
		for (int32 Bone = 0; Bone < Skeleton.GetRawBoneNum(); ++Bone)
		{
			const int32 Parent = Skeleton.GetRawParentIndex(Bone);
			Result.Add(Parent != INDEX_NONE ? Skeleton.GetRawRefBonePose()[Bone] * Result[Parent] : Skeleton.GetRawRefBonePose()[Bone]);
		}
		return Result;
	}

	bool MeasureHand(const FReferenceSkeleton& Skeleton, FName HandBone, FHand& Out)
	{
		const int32 Hand = Skeleton.FindRawBoneIndex(HandBone);
		if (Hand == INDEX_NONE)
		{
			return false;
		}
		const TArray<FTransform> Pose = RestPose(Skeleton);
		const FVector Wrist = Pose[Hand].GetLocation();
		static const FRegexPattern Knuckle(TEXT("(index|middle|ring|pinky|little)[^a-z0-9]*0?1(?![0-9])"));
		TMap<FString, FVector> Fingers;
		TArray<FVector> Unnamed;
		for (int32 Bone = Hand + 1; Bone < Skeleton.GetRawBoneNum(); ++Bone)
		{
			int32 Up = Skeleton.GetRawParentIndex(Bone);
			const bool bChild = Up == Hand;
			while (Up != INDEX_NONE && Up != Hand)
			{
				Up = Skeleton.GetRawParentIndex(Up);
			}
			if (Up != Hand)
			{
				continue;   // not under this hand
			}
			const FString Name = Skeleton.GetBoneName(Bone).ToString().ToLower().Replace(TEXT("righthand"), TEXT("")).Replace(TEXT("lefthand"), TEXT(""));
			const FVector At = Pose[Bone].GetLocation();
			if (Name.Contains(TEXT("base")) || Name.Contains(TEXT("meta")) || Name.Contains(TEXT("palm")) || Name.Contains(TEXT("carpal")) || Name.Contains(TEXT("offset")))
			{
				continue;
			}
			FRegexMatcher Matcher(Knuckle, Name);
			if (Matcher.FindNext())
			{
				const FString Finger = Matcher.GetCaptureGroup(1);
				if (!Fingers.Contains(Finger))
				{
					Fingers.Add(Finger, At);
				}
			}
			else if (bChild)
			{
				const TArray<FString> Parts = Words(Skeleton.GetBoneName(Bone).ToString());
				const bool bHelper = Parts.ContainsByPredicate([](const FString& Word)
				{
					return StartsWithAny(Word, { TEXT("thumb"), TEXT("twist"), TEXT("ik"), TEXT("weapon"), TEXT("gun"), TEXT("prop"), TEXT("socket"), TEXT("attach"), TEXT("grip"), TEXT("hold") });
				});
				if (!bHelper)
				{
					Unnamed.Add(At);
				}
			}
		}
		FVector First;
		FVector Last;
		FVector Mean = FVector::ZeroVector;
		if (Fingers.Num() >= 2)
		{
			const TCHAR* const Order[] = { TEXT("index"), TEXT("middle"), TEXT("ring"), TEXT("pinky"), TEXT("little") };
			bool bFirst = true;
			for (const TCHAR* Finger : Order)
			{
				if (const FVector* At = Fingers.Find(Finger))
				{
					First = bFirst ? *At : First;
					Last = *At;
					bFirst = false;
					Mean += *At / Fingers.Num();
				}
			}
		}
		else if (Unnamed.Num() >= 3)
		{
			First = Unnamed[0];
			Last = Unnamed.Last();
			for (const FVector& At : Unnamed)
			{
				Mean += At / Unnamed.Num();
			}
		}
		else
		{
			return false;
		}
		const FVector Along = Mean - Wrist;
		Out.Length = Along.Size();
		const FVector X = Along.GetSafeNormal();
		const FVector Across = (Last - First) - X * FVector::DotProduct(Last - First, X);
		if (Out.Length < 0.5 || Across.Size() < 0.5)
		{
			return false;
		}
		const FTransform Frame(FRotationMatrix::MakeFromXY(X, Across).ToQuat(), Wrist);
		Out.Frame = Frame.GetRelativeTransform(Pose[Hand]);
		Out.Frame.SetScale3D(FVector::OneVector);
		return true;
	}

	USkeletalMesh* SkeletalOf(const FTriaxisComponent& Entry)
	{
		const USkeletalMeshComponent* Component = Cast<USkeletalMeshComponent>(Entry.Template);
		return Component ? Component->GetSkeletalMeshAsset() : nullptr;
	}

	bool IsFirstPersonPrimitive(const UPrimitiveComponent* Component)
	{
#if UE_VERSION_OLDER_THAN(5, 6, 0)
		return Component && Component->bOnlyOwnerSee;
#else
		return Component && (Component->bOnlyOwnerSee || Component->FirstPersonPrimitiveType == EFirstPersonPrimitiveType::FirstPerson);
#endif
	}

	/** The camera is at the character's eyes, not behind it. */
	bool IsAtTheEyes(const FTriaxisArmoryParts& Parts, FName Camera)
	{
		for (const FTriaxisComponent& Entry : Parts.All())
		{
			if (Entry.Template->IsA<USpringArmComponent>() && Parts.IsUnder(Camera, Entry.Name))
			{
				return false;
			}
		}
		const FVector At = Parts.PlaceOf(Camera).GetLocation();
		return FVector2D(At.X, At.Y).Size() < 60.0;
	}

	/** Who sees a mesh, and its shadow. */
	void CopyLook(const UPrimitiveComponent* From, UPrimitiveComponent* To)
	{
		To->bOnlyOwnerSee = From->bOnlyOwnerSee;
		To->bOwnerNoSee = From->bOwnerNoSee;
		To->CastShadow = From->CastShadow;
		To->bCastDynamicShadow = From->bCastDynamicShadow;
		To->bCastHiddenShadow = From->bCastHiddenShadow;
#if !UE_VERSION_OLDER_THAN(5, 6, 0)
		To->FirstPersonPrimitiveType = From->FirstPersonPrimitiveType;
#endif
	}

	/** A field of view that zooms Own as much as Aimed zooms Hip. */
	float Zoomed(float Own, float Hip, float Aimed)
	{
		auto Tan = [](float Degrees) { return FMath::Tan(FMath::DegreesToRadians(FMath::Clamp(Degrees, 1.0f, 170.0f) * 0.5f)); };
		return FMath::RadiansToDegrees(FMath::Atan(Tan(Own) * Tan(Aimed) / Tan(Hip))) * 2.0f;
	}

	/** A bone's place in its mesh at the start of the animation the component plays (else in the rest pose). */
	FTransform BoneAtStart(const USkeletalMeshComponent* Component, FName Bone)
	{
		const USkeletalMesh* Mesh = Component->GetSkeletalMeshAsset();
		const FReferenceSkeleton& Skeleton = Mesh->GetRefSkeleton();
		const UAnimSequence* Animation = Component->GetAnimationMode() == EAnimationMode::AnimationSingleNode ? Cast<UAnimSequence>(Component->AnimationData.AnimToPlay) : nullptr;
		const IAnimationDataModel* Model = Animation ? Animation->GetDataModel() : nullptr;
		FTransform Result = FTransform::Identity;
		for (int32 Index = Skeleton.FindRawBoneIndex(Bone); Index != INDEX_NONE; Index = Skeleton.GetRawParentIndex(Index))
		{
			const FName Name = Skeleton.GetBoneName(Index);
			const bool bTrack = Model && Model->IsValidBoneTrackName(Name);
			Result = Result * (bTrack ? Model->GetBoneTrackTransform(Name, FFrameNumber(0)) : Skeleton.GetRawRefBonePose()[Index]);
		}
		return Result;
	}

	/** Where the hand holds a weapon that no hand holds in the source: its Grip socket, its barrel along the hand. */
	FTransform GripInHand(const UObject* WeaponMesh, const FTransform& AimedInWeapon, const FHand& Hand)
	{
		FTransform Grip = FTransform::Identity;
		if (const USkeletalMesh* Skeletal = Cast<USkeletalMesh>(WeaponMesh))
		{
			for (int32 Index = 0; Index < Skeletal->NumSockets(); ++Index)
			{
				const USkeletalMeshSocket* Socket = Skeletal->GetSocketByIndex(Index);
				if (Socket && Socket->SocketName.ToString().StartsWith(TEXT("Grip")))
				{
					const int32 Bone = Skeletal->GetRefSkeleton().FindRawBoneIndex(Socket->BoneName);
					Grip = Socket->GetSocketLocalTransform() * (Bone != INDEX_NONE ? RestPose(Skeletal->GetRefSkeleton())[Bone] : FTransform::Identity);
				}
			}
		}
		else if (const UStaticMesh* Static = Cast<UStaticMesh>(WeaponMesh))
		{
			for (const UStaticMeshSocket* Socket : Static->Sockets)
			{
				if (Socket && Socket->SocketName.ToString().StartsWith(TEXT("Grip")))
				{
					Grip = FTransform(Socket->RelativeRotation, Socket->RelativeLocation);
				}
			}
		}
		// The weapon's own frame: X along the barrel, Z up. In the hand X goes to the knuckles and up to the index finger.
		const FTransform Weapon(AimedInWeapon.GetRotation(), Grip.GetLocation());
		const FTransform InHand = FTransform(FRotationMatrix::MakeFromXZ(FVector::XAxisVector, -FVector::YAxisVector).ToQuat(), FVector(Hand.Length * 0.5, 0.0, 0.0)) * Hand.Frame;
		return Weapon.Inverse() * InHand;
	}

	/** Takes back what Apply did to a mesh of the character. */
	void ShowAgain(FTriaxisArmoryParts& Parts, FName Name)
	{
		UPrimitiveComponent* Own = Cast<UPrimitiveComponent>(Parts.Edit(Name));
		if (!Own)
		{
			return;
		}
		if (Own->ComponentTags.Remove(HiddenTag) > 0)
		{
			Own->SetVisibleFlag(true);
		}
		if (Own->ComponentTags.Remove(HiddenFromOwnerTag) > 0)
		{
			Own->bOwnerNoSee = false;
		}
		if (USkinnedMeshComponent* Skinned = Cast<USkinnedMeshComponent>(Own); Skinned && Own->ComponentTags.Remove(RefreshTag) > 0)
		{
			Skinned->VisibilityBasedAnimTickOption = GetDefault<USkeletalMeshComponent>()->VisibilityBasedAnimTickOption;
		}
	}

	FString KeyOf(const UActorComponent* Template)
	{
		for (const FName Tag : Template->ComponentTags)
		{
			const FString Text = Tag.ToString();
			if (Text.StartsWith(TEXT("TA:")))
			{
				return Text.RightChop(3);
			}
		}
		return FString();
	}
}

bool TriaxisArmoryTransfer::HasParts(const UBlueprint* Blueprint)
{
	if (!FTriaxisArmoryParts::IsActorBlueprint(Blueprint))
	{
		return false;
	}
	return FTriaxisArmoryParts(const_cast<UBlueprint*>(Blueprint)).All().ContainsByPredicate([](const FTriaxisComponent& Entry)
	{
		return Entry.bOwn && TriaxisArmoryRole::Of(Entry.Template) == TriaxisArmoryRole::Weapon;
	});
}

bool TriaxisArmoryTransfer::IsFromBlender(const UBlueprint* Blueprint)
{
	using namespace TriaxisArmoryTransferLocals;
	if (!Blueprint)
	{
		return false;
	}
#if UE_VERSION_OLDER_THAN(5, 6, 0)
	return Blueprint->GetPackage()->GetMetaData()->HasValue(Blueprint, FromBlenderTag);
#else
	return Blueprint->GetPackage()->GetMetaData().HasValue(Blueprint, FromBlenderTag);
#endif
}

bool TriaxisArmoryTransfer::IsFromBlender(const FAssetData& Asset)
{
	const UBlueprint* Loaded = Cast<UBlueprint>(Asset.FastGetAsset(false));
	return Loaded ? IsFromBlender(Loaded) : Asset.TagsAndValues.Contains(FromBlenderTag);
}

void TriaxisArmoryTransfer::MarkFromBlender(UBlueprint* Blueprint)
{
	using namespace TriaxisArmoryTransferLocals;
#if UE_VERSION_OLDER_THAN(5, 6, 0)
	Blueprint->GetPackage()->GetMetaData()->SetValue(Blueprint, FromBlenderTag, TEXT("1"));
#else
	Blueprint->GetPackage()->GetMetaData().SetValue(Blueprint, FromBlenderTag, TEXT("1"));
#endif
}

FName TriaxisArmoryTransfer::FindHand(const FReferenceSkeleton& Skeleton, bool bRight)
{
	using namespace TriaxisArmoryTransferLocals;
	FName Best;
	int32 BestScore = MAX_int32;
	for (int32 Bone = 0; Bone < Skeleton.GetRawBoneNum(); ++Bone)
	{
		const FName Name = Skeleton.GetBoneName(Bone);
		const TArray<FString> Parts = Words(Name.ToString());
		const bool bSide = Parts.ContainsByPredicate([bRight](const FString& Word)
		{
			return bRight ? (Word == TEXT("r") || Word == TEXT("right") || Word == TEXT("rt")) : (Word == TEXT("l") || Word == TEXT("left") || Word == TEXT("lf") || Word == TEXT("lt"));
		});
		if (!bSide || !Parts.Contains(TEXT("hand")))
		{
			continue;
		}
		const bool bOther = Parts.ContainsByPredicate([](const FString& Word)
		{
			return StartsWithAny(Word, { TEXT("thumb"), TEXT("index"), TEXT("mid"), TEXT("ring"), TEXT("pinky"), TEXT("little"), TEXT("finger"), TEXT("meta"), TEXT("carpal"), TEXT("twist"), TEXT("ik"), TEXT("fk"),
				TEXT("pole"), TEXT("target"), TEXT("end"), TEXT("nub"), TEXT("tip"), TEXT("socket"), TEXT("attach"), TEXT("prop"), TEXT("weapon"), TEXT("gun"), TEXT("grip"), TEXT("ctrl"), TEXT("ref") });
		});
		const int32 Score = Parts.Num() * 100 + Name.GetStringLength();
		if (!bOther && Score < BestScore)
		{
			Best = Name;
			BestScore = Score;
		}
	}
	return Best;
}

bool TriaxisArmoryTransfer::ToOtherHand(const FReferenceSkeleton& From, FName FromBone, const FReferenceSkeleton& To, FName ToBone, FTransform& InOutPlace)
{
	using namespace TriaxisArmoryTransferLocals;
	FHand Before;
	FHand After;
	if (!MeasureHand(From, FromBone, Before) || !MeasureHand(To, ToBone, After))
	{
		return FromBone == ToBone;   // no fingers to measure: only the same hand bone holds it the same way
	}
	FTransform InHand = InOutPlace.GetRelativeTransform(Before.Frame);
	InHand.SetTranslation(InHand.GetTranslation() * FMath::Clamp(After.Length / Before.Length, 0.4, 2.5));
	InOutPlace = InHand * After.Frame;
	return true;
}

FTriaxisTransferPlan TriaxisArmoryTransfer::Plan(UBlueprint* Source, UBlueprint* Target)
{
	return PlanWith(Source, Target, NAME_None);
}

FTriaxisTransferPlan TriaxisArmoryTransfer::PlanWith(UBlueprint* Source, UBlueprint* Target, FName Camera)
{
	using namespace TriaxisArmoryTransferLocals;
	FTriaxisTransferPlan Plan;
	Plan.Options.Source = Source;
	Plan.Options.Target = Target;
	if (!Source)
	{
		Plan.Problem = TEXT("Pick the Blueprint that came from Blender (Send to Unreal makes it).");
		return Plan;
	}
	if (!HasParts(Source))
	{
		Plan.Problem = FString::Printf(TEXT("%s has no weapons from Blender in it."), *Source->GetName());
		return Plan;
	}
	if (!Target)
	{
		Plan.Problem = TEXT("Pick your character's Blueprint.");
		return Plan;
	}
	if (Source == Target)
	{
		Plan.Problem = TEXT("Pick your own character's Blueprint: this is the one from Blender.");
		return Plan;
	}
	if (!FTriaxisArmoryParts::IsActorBlueprint(Target))
	{
		Plan.Problem = FString::Printf(TEXT("%s is not an actor: pick your character's Blueprint."), *Target->GetName());
		return Plan;
	}
	const FTriaxisArmoryParts From(Source);
	const FTriaxisArmoryParts To(Target);
	const bool bSourceArms = From.All().ContainsByPredicate([](const FTriaxisComponent& Entry) { return TriaxisArmoryRole::Of(Entry.Template) == TriaxisArmoryRole::Arms; });

	const TArray<FTriaxisComponent> Entries = To.All();
	FName AtTheEyes;
	for (const FTriaxisComponent& Entry : Entries)
	{
		if (Entry.Template->IsA<UCameraComponent>() && TriaxisArmoryRole::Of(Entry.Template).IsNone())
		{
			Plan.Cameras.Add(Entry.Name);
			AtTheEyes = AtTheEyes.IsNone() && IsAtTheEyes(To, Entry.Name) ? Entry.Name : AtTheEyes;
		}
	}
	Plan.Options.Camera = Plan.Cameras.Contains(Camera) ? Camera : (!AtTheEyes.IsNone() ? AtTheEyes : (Plan.Cameras.Num() > 0 ? Plan.Cameras[0] : NAME_None));
	const bool bFirstPerson = !Plan.Options.Camera.IsNone() && IsAtTheEyes(To, Plan.Options.Camera);

	FTriaxisHolder FirstPersonHands;
	FTriaxisHolder Body;
	for (const FTriaxisComponent& Entry : Entries)
	{
		const USkeletalMesh* Mesh = SkeletalOf(Entry);
		if (!Mesh || !TriaxisArmoryRole::Of(Entry.Template).IsNone())
		{
			continue;
		}
		FTriaxisHolder Holder;
		Holder.Kind = FTriaxisHolder::EKind::Hand;
		Holder.Component = Entry.Name;
		Holder.Bone = FindHand(Mesh->GetRefSkeleton(), true);
		if (Holder.Bone.IsNone())
		{
			continue;
		}
		const bool bFirstPersonMesh = IsFirstPersonPrimitive(Cast<UPrimitiveComponent>(Entry.Template)) || (!Plan.Options.Camera.IsNone() && To.IsUnder(Entry.Name, Plan.Options.Camera));
		FTriaxisHolder& Kept = bFirstPersonMesh ? FirstPersonHands : Body;
		if (Kept.Component.IsNone())
		{
			Kept = Holder;
		}
		Plan.Holders.Add(Holder);
	}
	if (!Plan.Options.Camera.IsNone())
	{
		if (bSourceArms)
		{
			Plan.Holders.Insert(FTriaxisHolder(), 0);
		}
		FTriaxisHolder OnCamera;
		OnCamera.Kind = FTriaxisHolder::EKind::Camera;
		Plan.Holders.Add(OnCamera);
	}
	if (Plan.Holders.Num() == 0)
	{
		Plan.Problem = FString::Printf(TEXT("%s has no camera and no skeletal mesh with a hand, so there is nothing that could hold a weapon."), *Target->GetName());
		return Plan;
	}
	// A character with its own hands behind the camera: into its hand. A first-person one: with the arms from Blender.
	if (bFirstPerson && bSourceArms)
	{
		Plan.Options.Holder = FTriaxisHolder();
	}
	else if (bFirstPerson && !FirstPersonHands.Component.IsNone())
	{
		Plan.Options.Holder = FirstPersonHands;
	}
	else if (!Body.Component.IsNone())
	{
		Plan.Options.Holder = Body;
	}
	else
	{
		Plan.Options.Holder = Plan.Holders[0];
	}
	FTriaxisComponent BodyEntry;
	if (!FirstPersonHands.Component.IsNone())
	{
		Plan.CanHide = FirstPersonHands.Component;
	}
	else if (To.Find(Body.Component, BodyEntry))
	{
		const UPrimitiveComponent* Primitive = Cast<UPrimitiveComponent>(BodyEntry.Template);
		const bool bHiddenAlready = Primitive && (Primitive->bOwnerNoSee || !Primitive->GetVisibleFlag()) && !Primitive->ComponentTags.Contains(HiddenFromOwnerTag);
		Plan.CanHide = bFirstPerson && !bHiddenAlready ? Body.Component : NAME_None;
	}
	Plan.Options.Hide = Plan.CanHide;
	Plan.Options.bAim = !Plan.Options.Camera.IsNone();
	Plan.Options.bFieldOfView = bFirstPerson;
	return Plan;
}

FText TriaxisArmoryTransfer::LabelOf(const FTriaxisHolder& Holder)
{
	switch (Holder.Kind)
	{
	case FTriaxisHolder::EKind::Arms:
		return LOCTEXT("HolderArms", "The arms from Blender, with their animation");
	case FTriaxisHolder::EKind::Camera:
		return LOCTEXT("HolderCamera", "No hands: straight on the camera");
	default:
		return FText::Format(LOCTEXT("HolderHand", "{0}: its {1}"), FText::FromName(Holder.Component), FText::FromName(Holder.Bone));
	}
}

TArray<FText> TriaxisArmoryTransfer::Describe(const FTriaxisTransferPlan& Plan, const FTriaxisTransferOptions& Options)
{
	using namespace TriaxisArmoryTransferLocals;
	TArray<FText> Lines;
	if (!Plan.Problem.IsEmpty() || !Options.Source || !Options.Target)
	{
		return Lines;
	}
	TArray<FString> Weapons;
	int32 Attachments = 0;
	for (const FTriaxisComponent& Entry : FTriaxisArmoryParts(Options.Source).All())
	{
		const FName Role = TriaxisArmoryRole::Of(Entry.Template);
		if (Role == TriaxisArmoryRole::Weapon)
		{
			Weapons.Add(Entry.Name.ToString());
		}
		Attachments += Role == TriaxisArmoryRole::Attachment ? 1 : 0;
	}
	const FText What = FText::Format(LOCTEXT("PlanWeapons", "{0} with {1} {1}|plural(one=attachment,other=attachments)"), FText::FromString(FString::Join(Weapons, TEXT(", "))), Attachments);
	const FText Camera = FText::FromName(Options.Camera);
	switch (Options.Holder.Kind)
	{
	case FTriaxisHolder::EKind::Arms:
		Lines.Add(FText::Format(LOCTEXT("PlanArms", "Adds the arms from Blender to {0}, holding {1}."), Camera, What));
		break;
	case FTriaxisHolder::EKind::Camera:
		Lines.Add(FText::Format(LOCTEXT("PlanCamera", "Adds {1} to {0}."), Camera, What));
		break;
	default:
		Lines.Add(FText::Format(LOCTEXT("PlanHand", "Puts {2} in the {1} of {0}, held as in Blender."), FText::FromName(Options.Holder.Component), FText::FromName(Options.Holder.Bone), What));
	}
	if (Options.Holder.Kind == FTriaxisHolder::EKind::Arms && !Options.Hide.IsNone())
	{
		Lines.Add(FText::Format(LOCTEXT("PlanHide", "The player no longer sees {0}; it stays in the Blueprint."), FText::FromName(Options.Hide)));
	}
	if (Options.bAim && !Options.Camera.IsNone())
	{
		const bool bEyes = IsAtTheEyes(FTriaxisArmoryParts(Options.Target), Options.Camera);
		Lines.Add(bEyes ? LOCTEXT("PlanAim", "Holding the right mouse button aims through the sight. Key and speed are on the Weapon Aim component.")
			: LOCTEXT("PlanZoom", "Holding the right mouse button zooms in; the camera is behind the character, so it does not move to the sight. Key and speed are on the Weapon Aim component."));
	}
	Lines.Add(LOCTEXT("PlanRest", "Nothing else in the Blueprint changes, and one Undo takes it back."));
	return Lines;
}

FTriaxisTransferResult TriaxisArmoryTransfer::Apply(const FTriaxisTransferOptions& Options)
{
	using namespace TriaxisArmoryTransferLocals;
	FTriaxisTransferResult Result;
	const FTriaxisTransferPlan Plan = PlanWith(Options.Source, Options.Target, Options.Camera);
	auto Fail = [&Result](const FString& Why)
	{
		Result.bOk = false;
		Result.Summary = Why;
		return Result;
	};
	if (!Plan.Problem.IsEmpty())
	{
		return Fail(Plan.Problem);
	}
	if (GEditor && GEditor->PlayWorld)
	{
		return Fail(TEXT("A game is playing in the editor: stop it first."));
	}
	const FScopedTransaction Transaction(FText::Format(LOCTEXT("TransferTransaction", "TriaxisArmory: add weapons to {0}"), FText::FromString(Options.Target->GetName())));
	const FTriaxisArmoryParts From(Options.Source);
	FTriaxisArmoryParts To(Options.Target);
	const TArray<FTriaxisComponent> Parts = From.All();
	const bool bArms = Options.Holder.Kind == FTriaxisHolder::EKind::Arms;
	const bool bHand = Options.Holder.Kind == FTriaxisHolder::EKind::Hand;

	auto OfRole = [&Parts](FName Role) { return Parts.FindByPredicate([Role](const FTriaxisComponent& Entry) { return TriaxisArmoryRole::Of(Entry.Template) == Role; }); };
	auto ByName = [&Parts](FName Name) { return Parts.FindByPredicate([Name](const FTriaxisComponent& Entry) { return Entry.Name == Name; }); };

	// What the new parts look like to the player and to others: as the mesh of the character they replace or sit on.
	FTriaxisComponent LookEntry;
	const FName LookName = bHand ? Options.Holder.Component : (Plan.CanHide.IsNone() ? NAME_None : Plan.CanHide);
	const UPrimitiveComponent* Look = To.Find(LookName, LookEntry) ? Cast<UPrimitiveComponent>(LookEntry.Template) : nullptr;
	if (!bHand && Look && !IsFirstPersonPrimitive(Look))
	{
		Look = nullptr;   // its body: the arms keep their own look (only the owner sees them)
	}

	// The camera and the fields of view.
	FTriaxisComponent CameraEntry;
	To.Find(Options.Camera, CameraEntry);
	UCameraComponent* Camera = Cast<UCameraComponent>(CameraEntry.Template);
	const FTriaxisComponent* SourceCameraEntry = OfRole(TriaxisArmoryRole::Camera);
	const UCameraComponent* SourceCamera = SourceCameraEntry ? Cast<UCameraComponent>(SourceCameraEntry->Template) : nullptr;
	const float BlenderHip = SourceCamera ? SourceCamera->FieldOfView : 90.0f;
	const bool bEyes = Camera && IsAtTheEyes(To, Options.Camera);
	bool bGunFieldOfView = false;
#if !UE_VERSION_OLDER_THAN(5, 6, 0)
	bGunFieldOfView = Camera && Camera->bEnableFirstPersonFieldOfView && Look && Look->FirstPersonPrimitiveType == EFirstPersonPrimitiveType::FirstPerson;
#endif
	if (Options.bFieldOfView && Camera && SourceCamera)
	{
		if (UCameraComponent* Edited = Cast<UCameraComponent>(To.Edit(Options.Camera)))
		{
#if !UE_VERSION_OLDER_THAN(5, 6, 0)
			if (bGunFieldOfView)
			{
				Edited->FirstPersonFieldOfView = BlenderHip;   // the arms and weapons alone: the world keeps its own
			}
			else
#endif
			{
				Edited->FieldOfView = BlenderHip;
			}
			Camera = Edited;
		}
	}

	TMap<FName, FName> NewNames;   // source component -> its copy
	auto Copy = [&](const FTriaxisComponent& Entry, FName Role, const FString& Key, FName Parent, FName Bone, const FTransform& Place, TFunction<void(UActorComponent*)> Also)
	{
		FTriaxisPart Part;
		Part.Name = Entry.Name.ToString();
		Part.Role = Role;
		Part.Key = Key;
		Part.Class = Entry.Template->GetClass();
		Part.Parent = Parent;
		Part.Bone = Bone;
		Part.Place = Place;
		Part.Setup = [&Entry, Look, Also](UActorComponent* Component)
		{
			UEngine::FCopyPropertiesForUnrelatedObjectsParams Params;
			Params.bDoDelta = false;
			UEngine::CopyPropertiesForUnrelatedObjects(Entry.Template, Component, Params);
			UPrimitiveComponent* Primitive = Cast<UPrimitiveComponent>(Component);
			if (Primitive && Look)
			{
				CopyLook(Look, Primitive);
			}
			if (Also)
			{
				Also(Component);
			}
		};
		const FName Name = To.Put(Part);
		NewNames.Add(Entry.Name, Name);
		return Name;
	};

	// The arms.
	FName Holding = bHand ? Options.Holder.Component : Options.Camera;
	const FTriaxisComponent* SourceArms = OfRole(TriaxisArmoryRole::Arms);
	if (bArms && SourceArms)
	{
		Holding = Copy(*SourceArms, TriaxisArmoryRole::Arms, KeyOf(SourceArms->Template), Options.Camera, NAME_None, SourceArms->Scene()->GetRelativeTransform(), nullptr);
	}

	// The weapons, each with everything that hangs on it.
	int32 NumWeapons = 0;
	int32 NumAttachments = 0;
	TSet<FString> WeaponKeys;
	FName ShownWeapon;
	for (const FTriaxisComponent& Entry : Parts)
	{
		if (TriaxisArmoryRole::Of(Entry.Template) != TriaxisArmoryRole::Weapon)
		{
			continue;
		}
		FTransform Place = Entry.Scene()->GetRelativeTransform();
		FName Bone = Entry.Socket;
		const FTriaxisComponent* Holder = ByName(Entry.Parent);
		const USkeletalMeshComponent* HolderMesh = Holder ? Cast<USkeletalMeshComponent>(Holder->Template) : nullptr;
		if (!bArms)
		{
			// The weapon as the camera sees it and as the hand holds it, whatever the source's skeleton.
			const FTriaxisComponent* View = Parts.FindByPredicate([&Entry](const FTriaxisComponent& One)
			{
				return TriaxisArmoryRole::Of(One.Template) == TriaxisArmoryRole::AimedView && One.Parent == Entry.Name;
			});
			FTransform ViewInWeapon = View ? View->Scene()->GetRelativeTransform() : FTransform::Identity;
			if (const USkeletalMesh* WeaponMesh = SkeletalOf(Entry); WeaponMesh && View && !View->Socket.IsNone())
			{
				ViewInWeapon = ViewInWeapon * RestPose(WeaponMesh->GetRefSkeleton())[FMath::Max(0, WeaponMesh->GetRefSkeleton().FindRawBoneIndex(View->Socket))];
			}
			const bool bHeld = HolderMesh && HolderMesh->GetSkeletalMeshAsset() && !Entry.Socket.IsNone();
			if (bHand)
			{
				FTriaxisComponent TargetHolder;
				To.Find(Options.Holder.Component, TargetHolder);
				const USkeletalMesh* TargetMesh = SkeletalOf(TargetHolder);
				Bone = Options.Holder.Bone;
				bool bMeasured = false;
				if (bHeld)
				{
					const FReferenceSkeleton& SourceSkeleton = HolderMesh->GetSkeletalMeshAsset()->GetRefSkeleton();
					FName SourceBone = Entry.Socket;
					if (SourceBone == TEXT("TA_Weapon"))   // it moves in the hand: as it is held at the start
					{
						SourceBone = FindHand(SourceSkeleton, true);
						Place = (Place * BoneAtStart(HolderMesh, Entry.Socket)).GetRelativeTransform(BoneAtStart(HolderMesh, SourceBone));
					}
					bMeasured = TargetMesh && ToOtherHand(SourceSkeleton, SourceBone, TargetMesh->GetRefSkeleton(), Bone, Place);
				}
				else
				{
					FHand Hand;
					bMeasured = TargetMesh && MeasureHand(TargetMesh->GetRefSkeleton(), Bone, Hand);
					if (bMeasured)
					{
						const FVector Scale = Place.GetScale3D();
						Place = GripInHand(TriaxisArmoryBlueprint::MeshOf(Entry.Template), ViewInWeapon, Hand);
						Place.SetScale3D(Scale);
					}
				}
				if (!bMeasured)
				{
					Result.Messages.Add(FString::Printf(TEXT("The fingers of %s are not known by their names: check how %s sits in the hand, and move it in the Blueprint if it is off."), *Options.Holder.Component.ToString(), *Entry.Name.ToString()));
				}
			}
			else if (bHeld)
			{
				// On the camera, where the arms held it.
				Place = Place * BoneAtStart(HolderMesh, Entry.Socket) * Holder->Scene()->GetRelativeTransform();
				if (SourceCamera && Holder->Parent != SourceCameraEntry->Name)
				{
					Place = Place.GetRelativeTransform(SourceCamera->GetRelativeTransform());   // a full body: both hang on the capsule
				}
				Bone = NAME_None;
			}
		}
		const FString Key = KeyOf(Entry.Template);
		const FName Weapon = Copy(Entry, TriaxisArmoryRole::Weapon, Key, Holding, Bone, Place, nullptr);
		if (Weapon.IsNone())
		{
			continue;
		}
		++NumWeapons;
		WeaponKeys.Add(Key);
		if (Entry.Scene()->GetVisibleFlag() && ShownWeapon.IsNone())
		{
			ShownWeapon = Weapon;
		}
		// Parents come before their children in All().
		for (const FTriaxisComponent& Child : Parts)
		{
			const FName* Parent = NewNames.Find(Child.Parent);
			if (!Parent || !Child.Scene() || NewNames.Contains(Child.Name) || !From.IsUnder(Child.Name, Entry.Name))
			{
				continue;
			}
			const FName Role = TriaxisArmoryRole::Of(Child.Template);
			if (Role == TriaxisArmoryRole::AimedView)
			{
				if (!Options.bAim)
				{
					continue;
				}
				Copy(Child, Role, KeyOf(Child.Template), *Parent, Child.Socket, Child.Scene()->GetRelativeTransform(), [&](UActorComponent* Component)
				{
					UCameraComponent* View = Cast<UCameraComponent>(Component);
					if (View && Camera)
					{
						const float Aimed = View->FieldOfView;
						const bool bBlender = Options.bFieldOfView && !bGunFieldOfView;
						View->FieldOfView = bBlender ? Aimed : Zoomed(Camera->FieldOfView, BlenderHip, Aimed);
#if !UE_VERSION_OLDER_THAN(5, 6, 0)
						View->FirstPersonFieldOfView = Zoomed(Camera->FirstPersonFieldOfView, BlenderHip, Aimed);
#endif
					}
				});
				continue;
			}
			// What the user hung on the weapon in the Blueprint from Blender (a light, an effect) comes along too.
			const FString ChildKey = Role.IsNone() ? Key + TEXT("/") + Child.Name.ToString() : KeyOf(Child.Template);
			Copy(Child, TriaxisArmoryRole::Attachment, ChildKey, *Parent, Child.Socket, Child.Scene()->GetRelativeTransform(), nullptr);
			NumAttachments += Role == TriaxisArmoryRole::Attachment ? 1 : 0;
		}
	}
	if (NumWeapons == 0)
	{
		return Fail(TEXT("No weapon could be added."));
	}

	// Attachments that are gone in Blender, and the arms of an earlier transfer that now uses the character's own hands.
	To.RemoveOthers([&](const FTriaxisComponent& Entry)
	{
		const FString Key = KeyOf(Entry.Template);
		FString WeaponKey;
		if (Key.Split(TEXT("/"), &WeaponKey, nullptr))
		{
			return WeaponKeys.Contains(WeaponKey);
		}
		return TriaxisArmoryRole::Of(Entry.Template) == TriaxisArmoryRole::Arms && !bArms
			&& !To.All().ContainsByPredicate([&Entry](const FTriaxisComponent& One) { return One.Parent == Entry.Name; });
	});
	// Weapons of an earlier transfer step back: the new one shows.
	for (const FTriaxisComponent& Entry : To.All())
	{
		if (Entry.bOwn && !TriaxisArmoryRole::Of(Entry.Template).IsNone() && Entry.Template->IsA<UPrimitiveComponent>() && !To.GetPut().Contains(Entry.Name)
			&& TriaxisArmoryRole::Of(Entry.Template) != TriaxisArmoryRole::Arms)
		{
			Entry.Template->Modify();
			Entry.Scene()->SetVisibleFlag(false);
		}
	}

	// The aim component.
	if (Options.bAim && Camera)
	{
		const FTriaxisComponent* SourceAim = OfRole(TriaxisArmoryRole::Aim);
		UClass* AimClass = SourceAim ? SourceAim->Template->GetClass() : nullptr;
		if (AimClass)
		{
			TMap<FString, UObject*> Animations;
			TMap<FString, FTransform> Places;
			if (bArms)
			{
				if (const FTriaxisComponent* Old = To.All().FindByPredicate([](const FTriaxisComponent& Entry) { return Entry.bOwn && TriaxisArmoryRole::Of(Entry.Template) == TriaxisArmoryRole::Aim; }))
				{
					TriaxisArmoryAim::GetWeapons(Old->Template, Animations, Places);   // weapons of earlier transfers
				}
				TMap<FString, UObject*> NewAnimations;
				TMap<FString, FTransform> NewPlaces;
				TriaxisArmoryAim::GetWeapons(SourceAim->Template, NewAnimations, NewPlaces);
				for (const TPair<FName, FName>& Pair : NewNames)
				{
					if (UObject** Animation = NewAnimations.Find(Pair.Key.ToString()))
					{
						Animations.Add(Pair.Value.ToString(), *Animation);
					}
					if (const FTransform* NewPlace = NewPlaces.Find(Pair.Key.ToString()))
					{
						Places.Add(Pair.Value.ToString(), *NewPlace);
					}
				}
			}
			const bool bFirstPersonHands = bArms || !bHand || (Look && IsFirstPersonPrimitive(Look)) || To.IsUnder(Options.Holder.Component, Options.Camera);
			FTriaxisPart Part;
			Part.Name = SourceAim->Name.ToString();
			Part.Role = TriaxisArmoryRole::Aim;
			Part.Key = TEXT("Aim");
			Part.Class = AimClass;
			Part.Setup = [&](UActorComponent* Component)
			{
				TriaxisArmoryAim::SetString(Component, TriaxisArmoryAim::CameraNameVariable, Options.Camera.ToString());
				TriaxisArmoryAim::SetBool(Component, TriaxisArmoryAim::ZoomOnlyVariable, !bEyes);
				TriaxisArmoryAim::SetBool(Component, TriaxisArmoryAim::MoveCameraVariable, bEyes && !bFirstPersonHands);
				TriaxisArmoryAim::SetWeapons(Component, Animations, Places);
			};
			To.Put(Part);
		}
	}

	// The character's own arms.
	const FName Hide = bArms ? Options.Hide : NAME_None;
	for (const FTriaxisComponent& Entry : To.All())
	{
		const bool bHidden = Entry.Template->ComponentTags.Contains(HiddenTag) || Entry.Template->ComponentTags.Contains(HiddenFromOwnerTag);
		if (Entry.Name != Hide && bHidden)
		{
			ShowAgain(To, Entry.Name);
		}
		else if (Entry.Name == Hide && !bHidden)
		{
			if (UPrimitiveComponent* Own = Cast<UPrimitiveComponent>(To.Edit(Entry.Name)))
			{
				const bool bOnlyPlayerSaw = IsFirstPersonPrimitive(Own);
				Own->ComponentTags.AddUnique(bOnlyPlayerSaw ? HiddenTag : HiddenFromOwnerTag);
				if (bOnlyPlayerSaw)
				{
					Own->SetVisibleFlag(false);
				}
				else
				{
					Own->bOwnerNoSee = true;   // other players still see the body
				}
				USkinnedMeshComponent* Skinned = Cast<USkinnedMeshComponent>(Own);
				if (Skinned && bOnlyPlayerSaw && To.IsUnder(Options.Camera, Entry.Name) && Skinned->VisibilityBasedAnimTickOption != EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones)
				{
					// The camera hangs on it: it keeps moving with the head while nobody sees the mesh.
					Skinned->VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;
					Own->ComponentTags.AddUnique(RefreshTag);
				}
			}
		}
	}

	FString Error;
	if (!To.Compile(Error))
	{
		return Fail(FString::Printf(TEXT("%s does not compile any more (%s). Undo (Ctrl+Z) takes the change back."), *Options.Target->GetName(), *Error));
	}
	Options.Target->MarkPackageDirty();
	Result.bOk = true;
	Result.Summary = FString::Printf(TEXT("%s has %s%d weapon%s and %d attachment%s from Blender now. Save it to keep them."), *Options.Target->GetName(), bArms ? TEXT("the arms, ") : TEXT(""),
		NumWeapons, NumWeapons == 1 ? TEXT("") : TEXT("s"), NumAttachments, NumAttachments == 1 ? TEXT("") : TEXT("s"));
	return Result;
}

FTriaxisTransferResult TriaxisArmoryTransfer::Remove(UBlueprint* Target)
{
	using namespace TriaxisArmoryTransferLocals;
	FTriaxisTransferResult Result;
	if (!FTriaxisArmoryParts::IsActorBlueprint(Target))
	{
		Result.Summary = TEXT("This is not an actor's Blueprint.");
		return Result;
	}
	const FScopedTransaction Transaction(FText::Format(LOCTEXT("RemoveTransaction", "TriaxisArmory: remove weapons from {0}"), FText::FromString(Target->GetName())));
	FTriaxisArmoryParts Parts(Target);
	const int32 Removed = Parts.RemoveOthers([](const FTriaxisComponent&) { return true; });
	for (const FTriaxisComponent& Entry : Parts.All())
	{
		if (Entry.Template->ComponentTags.Contains(HiddenTag) || Entry.Template->ComponentTags.Contains(HiddenFromOwnerTag))
		{
			ShowAgain(Parts, Entry.Name);
		}
	}
	FString Error;
	if (!Parts.Compile(Error))
	{
		Result.Summary = FString::Printf(TEXT("%s does not compile any more (%s): something in its graphs used a removed component. Undo (Ctrl+Z) takes it back."), *Target->GetName(), *Error);
		return Result;
	}
	Target->MarkPackageDirty();
	Result.bOk = true;
	Result.Summary = FString::Printf(TEXT("Removed %d component%s from Blender from %s."), Removed, Removed == 1 ? TEXT("") : TEXT("s"), *Target->GetName());
	return Result;
}

#undef LOCTEXT_NAMESPACE
