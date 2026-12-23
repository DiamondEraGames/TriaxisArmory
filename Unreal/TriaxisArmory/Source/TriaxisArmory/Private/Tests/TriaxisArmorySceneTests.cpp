// Copyright Diamond Era Games. Licensed under the GNU General Public License v3.0 or later (see LICENSE).

/**
 * Send to Unreal, on a made-up character and engine meshes. Everything is made in /Game/TriaxisArmoryTest and never saved:
 *  - TriaxisArmory.Send.FirstPerson   the Blueprint of a first-person send: what hangs where, at which place, and what a
 *                                        second send updates, removes and leaves alone
 *  - TriaxisArmory.Send.FullBody      a full body, a weapon that moves in the hand, and weapons without a character
 *  - TriaxisArmory.Send.Aim           the Weapon Aim component while it plays: in, out, another weapon, a moved camera
 *  - TriaxisArmory.Send.Character     Add to Character Blueprint: a first-person and a third-person character, another
 *                                        skeleton's hand, twice, Undo and Remove
 *  - TriaxisArmory.Send.Hands         the hand bones of common skeletons by their names
 *  - TriaxisArmory.Send.Menus         what a Blueprint's right-click menu offers
 *  - TriaxisArmory.Send.Bridge        Blender finds this editor, and its request is built and answered
 */

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "TriaxisArmoryAim.h"
#include "TriaxisArmoryBlueprint.h"
#include "TriaxisArmoryBridge.h"
#include "TriaxisArmoryMenus.h"
#include "TriaxisArmoryMeshFile.h"
#include "TriaxisArmoryParts.h"
#include "TriaxisArmorySend.h"
#include "TriaxisArmoryTransfer.h"
#include "AssetCompilingManager.h"
#include "AssetToolsModule.h"
#include "Camera/CameraComponent.h"
#include "Components/CapsuleComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "ContentBrowserMenuContexts.h"
#include "Dom/JsonObject.h"
#include "EdGraph/EdGraph.h"
#include "EdGraph/EdGraphNode.h"
#include "EdGraph/EdGraphPin.h"
#include "EdGraphSchema_K2.h"
#include "Editor.h"
#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Engine/Engine.h"
#include "Engine/SCS_Node.h"
#include "Engine/SimpleConstructionScript.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "GameFramework/Character.h"
#include "GameFramework/SpringArmComponent.h"
#include "GameFramework/WorldSettings.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/EngineVersionComparison.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "ReferenceSkeleton.h"
#include "ToolMenus.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "UObject/Package.h"
#include "UObject/UObjectIterator.h"

#define TRIAXIS_SCENE_TEST_FLAGS (EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace TriaxisArmorySceneTests
{
	const TCHAR* const Cube = TEXT("/Engine/BasicShapes/Cube.Cube");
	const TCHAR* const Sphere = TEXT("/Engine/BasicShapes/Sphere.Sphere");
	const TCHAR* const Cylinder = TEXT("/Engine/BasicShapes/Cylinder.Cylinder");
	const TCHAR* const SkeletalCube = TEXT("/Engine/EngineMeshes/SkeletalCube.SkeletalCube");

	struct FTestBone
	{
		FName Name;
		int32 Parent = INDEX_NONE;
		FTransform Place;
	};

	/** A rest pose with X along each bone: arms forward (+Y), right hand at -X. */
	FTransform Along(const FVector& At, const FVector& X, const FVector& Z)
	{
		return FTransform(FRotationMatrix::MakeFromXZ(X, Z).ToQuat(), At);
	}

	/** A small character: Unreal's bone names, or Mixamo's with other axes and bigger hands. */
	TArray<FTestBone> Skeleton(bool bOther)
	{
		TArray<FTestBone> Bones;
		const FQuat Turn = bOther ? FQuat(FRotator(0.0, 0.0, 0.0)) * FQuat(FVector::ZAxisVector, -UE_HALF_PI) * FQuat(FVector::YAxisVector, 0.7) : FQuat::Identity;
		const double Size = bOther ? 1.25 : 1.0;
		auto Add = [&](const TCHAR* Name, const TCHAR* Other, int32 Parent, FTransform Place)
		{
			Place.SetRotation(Place.GetRotation() * Turn);
			return Bones.Add({ FName(bOther ? Other : Name), Parent, Place });
		};
		const int32 Root = Add(TEXT("root"), TEXT("Root"), INDEX_NONE, FTransform::Identity);
		const int32 Pelvis = Add(TEXT("pelvis"), TEXT("mixamorig:Hips"), Root, Along(FVector(0, 0, 95), FVector::UpVector, FVector::YAxisVector));
		const int32 Spine = Add(TEXT("spine_03"), TEXT("mixamorig:Spine2"), Pelvis, Along(FVector(0, 0, 130), FVector::UpVector, FVector::YAxisVector));
		Add(TEXT("head"), TEXT("mixamorig:Head"), Spine, Along(FVector(0, 5, 160), FVector::UpVector, FVector::YAxisVector));
		for (const bool bRight : { true, false })
		{
			const double S = bRight ? -1.0 : 1.0;
			auto Named = [bRight](const TCHAR* Text) { return FString(Text).Replace(TEXT("@"), bRight ? TEXT("r") : TEXT("l")).Replace(TEXT("#"), bRight ? TEXT("Right") : TEXT("Left")); };
			const FVector Palm(-S, 0.0, 0.0);
			const int32 Upper = Add(*Named(TEXT("upperarm_@")), *Named(TEXT("mixamorig:#Arm")), Spine, Along(FVector(S * 18, 0, 145), FVector(0, 1, -0.3), Palm));
			const int32 Lower = Add(*Named(TEXT("lowerarm_@")), *Named(TEXT("mixamorig:#ForeArm")), Upper, Along(FVector(S * 18, 25, 137), FVector(-S * 0.3, 1, 0), Palm));
			const FVector Wrist(S * 10, 50, 137);
			const int32 Hand = Add(*Named(TEXT("hand_@")), *Named(TEXT("mixamorig:#Hand")), Lower, Along(Wrist, FVector::YAxisVector, Palm));
			Add(*Named(TEXT("ik_hand_@")), *Named(TEXT("mixamorig:#HandEnd")), Hand, Along(Wrist, FVector::YAxisVector, Palm));
			const TCHAR* const Fingers[] = { TEXT("index"), TEXT("middle"), TEXT("ring"), TEXT("pinky") };
			const TCHAR* const OtherFingers[] = { TEXT("Index"), TEXT("Middle"), TEXT("Ring"), TEXT("Pinky") };
			for (int32 Finger = 0; Finger < 4; ++Finger)
			{
				const FVector At = Wrist + FVector(0.0, 9.0 - 0.4 * Finger, 3.0 - 2.0 * Finger) * Size;
				const int32 First = Add(*Named(*FString::Printf(TEXT("%s_01_@"), Fingers[Finger])), *Named(*FString::Printf(TEXT("mixamorig:#Hand%s1"), OtherFingers[Finger])), Hand, Along(At, FVector::YAxisVector, Palm));
				Add(*Named(*FString::Printf(TEXT("%s_02_@"), Fingers[Finger])), *Named(*FString::Printf(TEXT("mixamorig:#Hand%s2"), OtherFingers[Finger])), First, Along(At + FVector(0, 4, 0) * Size, FVector::YAxisVector, Palm));
			}
		}
		return Bones;
	}

	/** A little box on every bone. */
	FTriaxisMeshData MeshOn(const TArray<FTestBone>& Bones)
	{
		FTriaxisMeshData Data;
		Data.UVs.SetNum(1);
		Data.Groups.AddDefaulted_GetRef().SlotName = TEXT("Skin");
		static const int32 Faces[6][4] = { { 0, 2, 6, 4 }, { 1, 5, 7, 3 }, { 0, 4, 5, 1 }, { 2, 3, 7, 6 }, { 0, 1, 3, 2 }, { 4, 6, 7, 5 } };
		static const FVector3f Normals[6] = { { -1, 0, 0 }, { 1, 0, 0 }, { 0, -1, 0 }, { 0, 1, 0 }, { 0, 0, -1 }, { 0, 0, 1 } };
		for (int32 Index = 0; Index < Bones.Num(); ++Index)
		{
			FTriaxisMeshBone& Bone = Data.Bones.AddDefaulted_GetRef();
			Bone.Name = Bones[Index].Name.ToString();
			Bone.Parent = Bones[Index].Parent;
			TriaxisArmoryMesh::BoneTransformToBlenderMatrix(Bones[Index].Place, Bone.Matrix);
			if (Bone.Name.StartsWith(TEXT("ik_")) || Bone.Name.EndsWith(TEXT("End")))
			{
				continue;   // a helper bone without skin
			}
			const int32 First = Data.Positions.Num();
			for (int32 Corner = 0; Corner < 8; ++Corner)
			{
				const FVector3f Offset(Corner & 1 ? 1.0f : -1.0f, Corner & 2 ? 1.0f : -1.0f, Corner & 4 ? 1.0f : -1.0f);
				Data.Positions.Add(TriaxisArmoryMesh::ToBlenderPoint(FVector3f(Bones[Index].Place.GetLocation()) + Offset));
				Data.SkinCounts.Add(1);
				Data.SkinBones.Add(Index);
				Data.SkinWeights.Add(1.0f);
			}
			for (int32 Face = 0; Face < 6; ++Face)
			{
				Data.FaceSizes.Add(4);
				Data.FaceGroups.Add(0);
				for (int32 Corner = 0; Corner < 4; ++Corner)
				{
					Data.CornerVerts.Add(First + Faces[Face][Corner]);
					Data.Normals.Add(TriaxisArmoryMesh::ToBlenderVector(Normals[Face]));
					Data.UVs[0].Add(FVector2f(Corner & 1 ? 1.0f : 0.0f, Corner & 2 ? 1.0f : 0.0f));
				}
			}
		}
		return Data;
	}

	TArray<TSharedPtr<FJsonValue>> Numbers(TArrayView<const double> Values)
	{
		TArray<TSharedPtr<FJsonValue>> Result;
		for (const double Value : Values)
		{
			Result.Add(MakeShared<FJsonValueNumber>(Value));
		}
		return Result;
	}

	void SetPlace(FJsonObject& Object, const TCHAR* Field, FTransform Place)
	{
		double Matrix[16];
		Place.SetScale3D(FVector::OneVector);
		TriaxisArmoryMesh::TransformToBlenderMatrix(Place, Matrix);
		Object.SetArrayField(Field, Numbers(MakeArrayView(Matrix, 16)));
	}

	/** One scene as the add-on would send it. */
	struct FTestSend
	{
		FString Name = TEXT("BP_TestWeapons");
		FString Folder = TEXT("/Game/TriaxisArmoryTest");
		bool bFullBody = false;
		bool bCharacter = true;
		bool bOtherSkeleton = false;
		/** The weapon moves in the hand over the animation. */
		bool bMoves = false;
		struct FWeapon
		{
			FString Asset;
			FString Name;
			TArray<TPair<FString, FTransform>> Attachments;
			bool bAim = true;
		};
		TArray<FWeapon> Weapons;

		/** Everything in the character's space, looking along +Y: the weapon's barrel is its X. */
		FTransform WeaponPlace = FTransform(FRotator(0.0, 90.0, 0.0), FVector(-6.0, 62.0, 139.0), FVector(0.1));
		FTransform Hip = FTransform(FRotator(0.0, 90.0, 0.0), FVector(0.0, 5.0, 162.0));
		FTransform Aimed = FTransform(FRotator(0.0, 90.0, 0.0), FVector(-6.0, 30.0, 150.0));

		FString Write(const FString& Dir, FString& OutError) const
		{
			IFileManager::Get().DeleteDirectory(*Dir, false, true);
			IFileManager::Get().MakeDirectory(*Dir, true);
			const TArray<FTestBone> Bones = Skeleton(bOtherSkeleton);
			const int32 Hand = Bones.IndexOfByPredicate([this](const FTestBone& Bone) { return Bone.Name == (bOtherSkeleton ? TEXT("mixamorig:RightHand") : TEXT("hand_r")); });
			const TSharedRef<FJsonObject> Root = MakeShared<FJsonObject>();
			Root->SetStringField(TEXT("format"), TEXT("triaxis_armory_send"));
			Root->SetNumberField(TEXT("version"), 1);
			Root->SetStringField(TEXT("name"), Name);
			Root->SetStringField(TEXT("folder"), Folder);
			Root->SetStringField(TEXT("view"), bFullBody ? TEXT("full_body") : TEXT("first_person"));
			Root->SetNumberField(TEXT("fps"), 30.0);
			const int32 NumFrames = bMoves ? 31 : 1;
			if (bCharacter)
			{
				if (!TriaxisArmoryMesh::Write(FPaths::Combine(Dir, TEXT("character.ckmesh")), MeshOn(Bones), OutError))
				{
					return FString();
				}
				const TSharedRef<FJsonObject> Character = MakeShared<FJsonObject>();
				Character->SetStringField(TEXT("name"), TEXT("TestBody"));
				Character->SetStringField(TEXT("mesh_file"), TEXT("character.ckmesh"));
				Character->SetStringField(TEXT("hand_r"), Bones[Hand].Name.ToString());
				const TSharedRef<FJsonObject> Skin = MakeShared<FJsonObject>();
				Skin->SetStringField(TEXT("name"), TEXT("Skin"));
				Character->SetArrayField(TEXT("materials"), { MakeShared<FJsonValueObject>(Skin) });
				Root->SetObjectField(TEXT("character"), Character);
				// The rest pose, raised by 1 cm so that the animation is not the rest pose; the weapon's own bone after it.
				TArray<uint8> Bytes;
				FString Header = FString::Printf(TEXT("{\"fps\":30,\"frames\":%d,\"bones\":["), NumFrames);
				for (int32 Bone = 0; Bone < Bones.Num(); ++Bone)
				{
					Header += FString::Printf(TEXT("%s\"%s\""), Bone ? TEXT(",") : TEXT(""), *Bones[Bone].Name.ToString());
				}
				Header += bMoves ? TEXT(",\"TA_Weapon\"]}") : TEXT("]}");
				const FTCHARToUTF8 Utf8(*Header);
				const uint32 Version = 1;
				const uint32 Length = Utf8.Length();
				Bytes.Append(reinterpret_cast<const uint8*>("CKAN"), 4);
				Bytes.Append(reinterpret_cast<const uint8*>(&Version), 4);
				Bytes.Append(reinterpret_cast<const uint8*>(&Length), 4);
				Bytes.Append(reinterpret_cast<const uint8*>(Utf8.Get()), Length);
				auto AddMatrix = [&Bytes](const double Matrix[16])
				{
					for (int32 Index = 0; Index < 12; ++Index)
					{
						const float Value = float(Matrix[Index]);
						Bytes.Append(reinterpret_cast<const uint8*>(&Value), 4);
					}
				};
				for (int32 Frame = 0; Frame < NumFrames; ++Frame)
				{
					double Matrix[16];
					for (const FTestBone& Bone : Bones)
					{
						TriaxisArmoryMesh::BoneTransformToBlenderMatrix(Bone.Place, Matrix);
						AddMatrix(Matrix);
					}
					if (bMoves)
					{
						FTransform Moved = WeaponPlace;
						Moved.SetScale3D(FVector::OneVector);
						Moved.AddToTranslation(FVector(0.0, -2.0, 1.0) * FMath::Sin(UE_DOUBLE_PI * Frame / 30.0));
						TriaxisArmoryMesh::TransformToBlenderMatrix(Moved, Matrix);
						AddMatrix(Matrix);
					}
				}
				FFileHelper::SaveArrayToFile(Bytes, *FPaths::Combine(Dir, TEXT("anim_0.ckanim")));
			}
			TArray<TSharedPtr<FJsonValue>> WeaponValues;
			for (const FWeapon& Weapon : Weapons)
			{
				const TSharedRef<FJsonObject> Object = MakeShared<FJsonObject>();
				Object->SetStringField(TEXT("asset"), Weapon.Asset);
				Object->SetStringField(TEXT("name"), Weapon.Name);
				SetPlace(*Object, TEXT("matrix"), WeaponPlace);
				const FVector Scale = WeaponPlace.GetScale3D();
				Object->SetArrayField(TEXT("scale"), Numbers({ Scale.X, Scale.Y, Scale.Z }));
				Object->SetBoolField(TEXT("weapon_moves"), bMoves);
				if (bCharacter)
				{
					static const double Identity[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };
					Object->SetStringField(TEXT("hand"), Bones[Hand].Name.ToString());
					FTransform Rigid = WeaponPlace;
					Rigid.SetScale3D(FVector::OneVector);
					SetPlace(*Object, TEXT("hand_matrix"), Rigid.GetRelativeTransform(Bones[Hand].Place) * TriaxisArmoryMesh::BoneTransformFromBlenderMatrix(Identity));
					const TSharedRef<FJsonObject> Animation = MakeShared<FJsonObject>();
					Animation->SetStringField(TEXT("name"), Weapon.Name + TEXT("_Idle"));
					Animation->SetNumberField(TEXT("frames"), NumFrames);
					Animation->SetStringField(TEXT("file"), TEXT("anim_0.ckanim"));
					Object->SetArrayField(TEXT("animations"), { MakeShared<FJsonValueObject>(Animation) });
				}
				SetPlace(*Object, TEXT("hip_view"), Hip);
				Object->SetNumberField(TEXT("hip_fov"), 91.0);
				if (Weapon.bAim)
				{
					SetPlace(*Object, TEXT("aimed_view"), Aimed);
				}
				Object->SetNumberField(TEXT("aimed_fov"), 60.0);
				TArray<TSharedPtr<FJsonValue>> AttachmentValues;
				for (const TPair<FString, FTransform>& Attachment : Weapon.Attachments)
				{
					const TSharedRef<FJsonObject> Entry = MakeShared<FJsonObject>();
					Entry->SetStringField(TEXT("asset"), Attachment.Key);
					Entry->SetStringField(TEXT("name"), FPackageName::ObjectPathToObjectName(Attachment.Key));
					SetPlace(*Entry, TEXT("matrix"), Attachment.Value);
					AttachmentValues.Add(MakeShared<FJsonValueObject>(Entry));
				}
				Object->SetArrayField(TEXT("attachments"), AttachmentValues);
				WeaponValues.Add(MakeShared<FJsonValueObject>(Object));
			}
			Root->SetArrayField(TEXT("weapons"), WeaponValues);
			FString Text;
			FJsonSerializer::Serialize(Root, TJsonWriterFactory<>::Create(&Text));
			FFileHelper::SaveStringToFile(Text, *FPaths::Combine(Dir, TEXT("scene.json")), FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
			return Dir;
		}
	};

	FString TestDir(const TCHAR* Name)
	{
		return FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("TriaxisArmory"), TEXT("Test"), TEXT("Send"), Name));
	}

	FTestSend TwoWeapons(const TCHAR* Folder)
	{
		FTestSend Scene;
		Scene.Folder = FString(TEXT("/Game/TriaxisArmoryTest/")) + Folder;
		Scene.Weapons.Add({ SkeletalCube, TEXT("Rifle"), { { Sphere, FTransform(FVector(20, 0, 60)) }, { Cylinder, FTransform(FRotator(0, 90, 0), FVector(80, 0, 0)) } } });
		Scene.Weapons.Add({ Cube, TEXT("Pistol"), { { Sphere, FTransform(FVector(0, 0, 55)) } } });
		return Scene;
	}

	FTriaxisBuildResult Build(FAutomationTestBase& Test, const FTestSend& Scene, const TCHAR* Dir)
	{
		FString Error;
		const FString Written = Scene.Write(TestDir(Dir), Error);
		Test.TestFalse(FString::Printf(TEXT("scene written: %s"), *Error), Written.IsEmpty());
		const FTriaxisBuildResult Built = TriaxisArmoryBlueprint::Build(TestDir(Dir), false, false);
		Test.TestTrue(FString::Printf(TEXT("built: %s"), *Built.Summary), Built.bOk && Built.Blueprint);
		return Built;
	}

	void SameParent(FAutomationTestBase& Test, const FTriaxisArmoryParts& Parts, FName Name, FName Parent, FName Socket)
	{
		FTriaxisComponent Entry;
		if (Test.TestTrue(FString::Printf(TEXT("%s is there"), *Name.ToString()), Parts.Find(Name, Entry)))
		{
			Test.TestEqual(FString::Printf(TEXT("%s hangs on"), *Name.ToString()), Entry.Parent, Parent);
			Test.TestEqual(FString::Printf(TEXT("%s's bone"), *Name.ToString()), Entry.Socket, Socket);
		}
	}

	bool Near(const FTransform& A, const FTransform& B, double Distance = 0.01, double Angle = 0.05)
	{
		return FVector::Dist(A.GetLocation(), B.GetLocation()) < Distance && FMath::RadiansToDegrees(A.GetRotation().AngularDistance(B.GetRotation())) < Angle;
	}

	/** Its place as the player's camera sees it. */
	FTransform Seen(const FTriaxisArmoryParts& Parts, FName Name, FName Camera)
	{
		return Parts.PlaceOf(Name).GetRelativeTransform(Parts.PlaceOf(Camera));
	}

	int32 Count(const FTriaxisArmoryParts& Parts, FName Role)
	{
		int32 Result = 0;
		for (const FTriaxisComponent& Entry : Parts.All())
		{
			Result += TriaxisArmoryRole::Of(Entry.Template) == Role ? 1 : 0;
		}
		return Result;
	}

	UBlueprint* NewCharacter(const TCHAR* Path, TFunctionRef<void(UBlueprint*)> Fill, UClass* Parent = ACharacter::StaticClass())
	{
		UPackage* Package = CreatePackage(Path);
		UBlueprint* Blueprint = FKismetEditorUtilities::CreateBlueprint(Parent, Package, FName(*FPackageName::GetShortName(Path)), BPTYPE_Normal,
			UBlueprint::StaticClass(), UBlueprintGeneratedClass::StaticClass(), TEXT("TriaxisArmoryTest"));
		Fill(Blueprint);
		FKismetEditorUtilities::CompileBlueprint(Blueprint);
		return Blueprint;
	}

	template <typename T>
	T* AddComponent(UBlueprint* Blueprint, const TCHAR* Name, FName Parent, FName Socket, const FTransform& Place)
	{
		USimpleConstructionScript* Script = Blueprint->SimpleConstructionScript;
		USCS_Node* Node = Script->CreateNode(T::StaticClass(), Name);
		if (USCS_Node* Above = Parent.IsNone() ? nullptr : Script->FindSCSNode(Parent))
		{
			Above->AddChildNode(Node);
		}
		else
		{
			Script->AddNode(Node);
			if (!Parent.IsNone())
			{
				FTriaxisComponent Native;
				if (FTriaxisArmoryParts(Blueprint).Find(Parent, Native))
				{
					Node->SetParent(Native.Scene());
				}
			}
		}
		Node->AttachToName = Socket;
		T* Template = CastChecked<T>(Node->ComponentTemplate);
		Template->SetRelativeTransform_Direct(Place);
		return Template;
	}

	/** Everything of a Blueprint's components that a character must keep. */
	FString Listing(UBlueprint* Blueprint)
	{
		FString Result;
		const FTriaxisArmoryParts Parts(Blueprint);
		for (const FTriaxisComponent& Entry : Parts.All())
		{
			const UPrimitiveComponent* Primitive = Cast<UPrimitiveComponent>(Entry.Template);
			Result += FString::Printf(TEXT("%s %s %s.%s %s %d %d\n"), *Entry.Name.ToString(), *Entry.Template->GetClass()->GetName(), *Entry.Parent.ToString(), *Entry.Socket.ToString(),
				*Parts.PlaceOf(Entry.Name).ToString(), Primitive ? Primitive->GetVisibleFlag() : 0, Primitive ? Primitive->bOwnerNoSee : 0);
		}
		return Result;
	}

	/** The test's packages stay in memory: nothing asks to save them. */
	struct FCleanUp
	{
		~FCleanUp()
		{
			for (TObjectIterator<UPackage> Package; Package; ++Package)
			{
				if (Package->GetName().StartsWith(TEXT("/Game/TriaxisArmoryTest/")))
				{
					Package->SetDirtyFlag(false);
				}
			}
		}
	};

	/** A world that plays one character. */
	struct FTestPlay
	{
		UWorld* World = nullptr;
		ACharacter* Character = nullptr;
		const uint64 FirstFrame = GFrameCounter;

		explicit FTestPlay(UBlueprint* Blueprint)
		{
			FAssetCompilingManager::Get().FinishAllCompilation();   // a character does not move while its mesh compiles
			World = UWorld::CreateWorld(EWorldType::Game, false, TEXT("TriaxisArmoryTest"));
			GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
			World->InitializeActorsForPlay(FURL());
			FActorSpawnParameters Parameters;
			Parameters.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
			Character = World->SpawnActor<ACharacter>(Blueprint->GeneratedClass, FTransform(FRotator(0.0, 30.0, 0.0), FVector(100.0, 200.0, 300.0)), Parameters);
			World->GetWorldSettings()->NotifyBeginPlay();
			for (UActorComponent* Component : Character->GetComponents())
			{
				if (USkinnedMeshComponent* Mesh = Cast<USkinnedMeshComponent>(Component))
				{
					Mesh->VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;   // nothing renders here
				}
			}
		}

		~FTestPlay()
		{
			World->BeginTearingDown();
			World->EndPlay(EEndPlayReason::Quit);
			GFrameCounter = FirstFrame;
			GEngine->DestroyWorldContext(World);
			World->DestroyWorld(false);
			CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);   // nothing of it is left for the next material's update
		}

		void Tick(int32 Frames)
		{
			for (int32 Frame = 0; Frame < Frames; ++Frame)
			{
				World->Tick(LEVELTICK_All, 1.0f / 60.0f);
				++GFrameCounter;
			}
		}

		template <typename T>
		T* Find(const TCHAR* Name) const
		{
			for (UActorComponent* Component : Character->GetComponents())
			{
				if (Component->GetName() == Name && Component->IsA<T>())
				{
					return Cast<T>(Component);
				}
			}
			return nullptr;
		}

		void Call(UObject* Object, const TCHAR* Function, USceneComponent* Argument = nullptr) const
		{
			if (UFunction* Found = Object ? Object->FindFunction(Function) : nullptr)
			{
				struct { USceneComponent* Value; } Parameters{ Argument };
				Object->ProcessEvent(Found, Argument ? &Parameters : nullptr);
			}
		}
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTriaxisArmorySendFirstPersonTest, "TriaxisArmory.Send.FirstPerson", TRIAXIS_SCENE_TEST_FLAGS)
bool FTriaxisArmorySendFirstPersonTest::RunTest(const FString& Parameters)
{
	using namespace TriaxisArmorySceneTests;
	const FCleanUp CleanUp;
	FTestSend Scene = TwoWeapons(TEXT("FirstPerson"));
	Scene.Weapons.Add({ TEXT("/Game/NotThere/SK_Gone.SK_Gone"), TEXT("Gone"), {} });
	const FTriaxisBuildResult Built = Build(*this, Scene, TEXT("FirstPerson"));
	if (!Built.Blueprint)
	{
		return false;
	}
	TestTrue(TEXT("a weapon that is not in the project is named"), Built.Messages.ContainsByPredicate([](const FString& Message) { return Message.Contains(TEXT("Gone is not in this project")); }));
	TestTrue(TEXT("a Character"), Built.Blueprint->GeneratedClass->IsChildOf<ACharacter>());
	TestTrue(TEXT("known as from Blender"), TriaxisArmoryTransfer::IsFromBlender(Built.Blueprint));
	UObject* Mesh = nullptr;
	{
		const FTriaxisArmoryParts Parts(Built.Blueprint);
		SameParent(*this, Parts, TEXT("FirstPersonCamera"), TEXT("CollisionCylinder"), NAME_None);
		SameParent(*this, Parts, TEXT("Arms"), TEXT("FirstPersonCamera"), NAME_None);
		SameParent(*this, Parts, TEXT("Rifle"), TEXT("Arms"), TEXT("hand_r"));
		SameParent(*this, Parts, TEXT("Pistol"), TEXT("Arms"), TEXT("hand_r"));
		TestEqual(TEXT("weapons"), Count(Parts, TriaxisArmoryRole::Weapon), 2);
		TestEqual(TEXT("attachments"), Count(Parts, TriaxisArmoryRole::Attachment), 3);
		TestEqual(TEXT("aimed views"), Count(Parts, TriaxisArmoryRole::AimedView), 2);
		TestEqual(TEXT("one aim component"), Count(Parts, TriaxisArmoryRole::Aim), 1);
		// As the camera sees them, everything is where Blender's game view shows it.
		TestTrue(TEXT("weapon's place in the view"), Near(Seen(Parts, TEXT("Rifle"), TEXT("FirstPersonCamera")), Scene.WeaponPlace.GetRelativeTransform(Scene.Hip)));
		TestTrue(TEXT("aimed view's place"), Near(Seen(Parts, TEXT("Rifle_AimedView"), TEXT("FirstPersonCamera")), Scene.Aimed.GetRelativeTransform(Scene.Hip)));
		TestTrue(TEXT("attachment's place on the weapon"), Near(Parts.PlaceOf(TEXT("Cylinder")).GetRelativeTransform(Parts.PlaceOf(TEXT("Rifle"))), Scene.Weapons[0].Attachments[1].Value));
		FTriaxisComponent Rifle;
		FTriaxisComponent Pistol;
		FTriaxisComponent Camera;
		if (Parts.Find(TEXT("Rifle"), Rifle) && Parts.Find(TEXT("Pistol"), Pistol) && Parts.Find(TEXT("FirstPersonCamera"), Camera))
		{
			TestTrue(TEXT("the first weapon shows, the second waits"), CastChecked<UPrimitiveComponent>(Rifle.Template)->GetVisibleFlag() && !CastChecked<UPrimitiveComponent>(Pistol.Template)->GetVisibleFlag());
			TestTrue(TEXT("only its player sees it"), bool(CastChecked<UPrimitiveComponent>(Rifle.Template)->bOnlyOwnerSee));
			TestTrue(TEXT("it pushes nothing"), CastChecked<UPrimitiveComponent>(Rifle.Template)->BodyInstance.GetCollisionEnabled(false) == ECollisionEnabled::NoCollision);
			TestEqual(TEXT("field of view"), CastChecked<UCameraComponent>(Camera.Template)->FieldOfView, 91.0f);
			Mesh = TriaxisArmoryBlueprint::MeshOf(Rifle.Template);
			TestTrue(TEXT("the project's own asset"), Mesh && Mesh->GetPathName() == SkeletalCube);
		}
	}

	// The user hangs something on the weapon and changes the aim speed; then sends again without the cylinder, moved.
	AddComponent<UStaticMeshComponent>(Built.Blueprint, TEXT("MyLight"), TEXT("Rifle"), NAME_None, FTransform(FVector(1, 2, 3)));
	FKismetEditorUtilities::CompileBlueprint(Built.Blueprint);
	Scene.Weapons.SetNum(2);
	Scene.Weapons[0].Attachments.SetNum(1);
	Scene.WeaponPlace.AddToTranslation(FVector(0.0, 3.0, 0.0));
	const FTriaxisBuildResult Again = Build(*this, Scene, TEXT("FirstPerson"));
	TestTrue(TEXT("the same Blueprint"), Again.Blueprint == Built.Blueprint);
	TestTrue(TEXT("says updated"), Again.Summary.StartsWith(TEXT("Updated")));
	const FTriaxisArmoryParts Parts(Again.Blueprint);
	FTriaxisComponent Entry;
	TestFalse(TEXT("the attachment that is gone in Blender is gone here"), Parts.Find(TEXT("Cylinder"), Entry));
	SameParent(*this, Parts, TEXT("MyLight"), TEXT("Rifle"), NAME_None);
	TestTrue(TEXT("the weapon moved along"), Near(Seen(Parts, TEXT("Rifle"), TEXT("FirstPersonCamera")), Scene.WeaponPlace.GetRelativeTransform(Scene.Hip)));
	TestEqual(TEXT("still two weapons"), Count(Parts, TriaxisArmoryRole::Weapon), 2);
	TestEqual(TEXT("still two attachments"), Count(Parts, TriaxisArmoryRole::Attachment), 2);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTriaxisArmorySendFullBodyTest, "TriaxisArmory.Send.FullBody", TRIAXIS_SCENE_TEST_FLAGS)
bool FTriaxisArmorySendFullBodyTest::RunTest(const FString& Parameters)
{
	using namespace TriaxisArmorySceneTests;
	const FCleanUp CleanUp;
	FTestSend Scene = TwoWeapons(TEXT("FullBody"));
	Scene.bFullBody = true;
	Scene.bMoves = true;
	if (UBlueprint* Blueprint = Build(*this, Scene, TEXT("FullBody")).Blueprint)
	{
		const FTriaxisArmoryParts Parts(Blueprint);
		SameParent(*this, Parts, TEXT("Rifle"), TEXT("CharacterMesh0"), TEXT("TA_Weapon"));
		SameParent(*this, Parts, TEXT("PlayerCamera"), TEXT("CollisionCylinder"), NAME_None);
		TestEqual(TEXT("no arms beside the body"), Count(Parts, TriaxisArmoryRole::Arms), 0);
		TestTrue(TEXT("weapon's place in the view"), Near(Seen(Parts, TEXT("Rifle"), TEXT("PlayerCamera")), Scene.WeaponPlace.GetRelativeTransform(Scene.Hip)));
		// The bone without skin moves in play all the same.
		FTestPlay Play(Blueprint);
		const USceneComponent* Rifle = Play.Find<USceneComponent>(TEXT("Rifle"));
		if (TestNotNull(TEXT("rifle plays"), Rifle))
		{
			Play.Tick(2);
			const FVector Start = Rifle->GetComponentLocation();
			double Moved = 0.0;
			for (int32 Frame = 0; Frame < 60; ++Frame)
			{
				Play.Tick(1);
				Moved = FMath::Max(Moved, FVector::Dist(Start, Rifle->GetComponentLocation()));
			}
			TestTrue(FString::Printf(TEXT("the weapon moves in the hand as animated: %.2f cm"), Moved), Moved > 1.9 && Moved < 2.4);
		}
	}

	FTestSend Alone = TwoWeapons(TEXT("Alone"));
	Alone.bCharacter = false;
	Alone.Weapons[1].bAim = false;
	const FTriaxisBuildResult Built = Build(*this, Alone, TEXT("Alone"));
	if (Built.Blueprint)
	{
		const FTriaxisArmoryParts Parts(Built.Blueprint);
		SameParent(*this, Parts, TEXT("Rifle"), TEXT("FirstPersonCamera"), NAME_None);
		TestTrue(TEXT("place without a character"), Near(Seen(Parts, TEXT("Rifle"), TEXT("FirstPersonCamera")), Alone.WeaponPlace.GetRelativeTransform(Alone.Hip)));
		TestTrue(TEXT("a weapon without a sight is named"), Built.Messages.ContainsByPredicate([](const FString& Message) { return Message.Contains(TEXT("Pistol has no sight")); }));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTriaxisArmorySendAimTest, "TriaxisArmory.Send.Aim", TRIAXIS_SCENE_TEST_FLAGS)
bool FTriaxisArmorySendAimTest::RunTest(const FString& Parameters)
{
	using namespace TriaxisArmorySceneTests;
	const FCleanUp CleanUp;
	for (const bool bFullBody : { false, true })
	{
		FTestSend Scene = TwoWeapons(bFullBody ? TEXT("AimBody") : TEXT("AimArms"));
		Scene.bFullBody = bFullBody;
		UBlueprint* Blueprint = Build(*this, Scene, bFullBody ? TEXT("AimBody") : TEXT("AimArms")).Blueprint;
		if (!Blueprint)
		{
			return false;
		}
		FTestPlay Play(Blueprint);
		UActorComponent* Aim = Play.Find<UActorComponent>(TEXT("WeaponAim"));
		TArray<UEdGraph*> Graphs;
		if (const UBlueprint* Made = Aim ? Cast<UBlueprint>(Aim->GetClass()->ClassGeneratedBy) : nullptr)
		{
			Made->GetAllGraphs(Graphs);
		}
		TestTrue(TEXT("Weapon Aim's graphs"), Graphs.Num() > 10);
		for (const UEdGraph* Graph : Graphs)
		{
			for (const UEdGraphNode* Node : Graph->Nodes)
			{
				const UEdGraphPin* In = Node->FindPin(UEdGraphSchema_K2::PN_Execute, EGPD_Input);
				TestTrue(FString::Printf(TEXT("%s in %s runs"), *Node->GetNodeTitle(ENodeTitleType::ListView).ToString(), *Graph->GetName()), !In || In->LinkedTo.Num() > 0);
			}
		}
		UCameraComponent* Camera = Play.Find<UCameraComponent>(bFullBody ? TEXT("PlayerCamera") : TEXT("FirstPersonCamera"));
		USceneComponent* Rifle = Play.Find<USceneComponent>(TEXT("Rifle"));
		USceneComponent* Pistol = Play.Find<USceneComponent>(TEXT("Pistol"));
		USceneComponent* RifleView = Play.Find<USceneComponent>(TEXT("Rifle_AimedView"));
		const USceneComponent* PistolView = Play.Find<USceneComponent>(TEXT("Pistol_AimedView"));
		if (!TestTrue(TEXT("everything plays"), Aim && Camera && Rifle && Pistol && RifleView && PistolView))
		{
			return false;
		}
		const FString What = bFullBody ? TEXT("full body: ") : TEXT("arms: ");
		Play.Tick(5);
		const FTransform HipCamera = Camera->GetComponentTransform();
		const FTransform HipRifle = Rifle->GetComponentTransform();
		TestEqual(What + TEXT("hip field of view"), Camera->FieldOfView, 91.0f);
		Play.Call(Aim, TEXT("AimIn"));
		Play.Tick(5);
		TestTrue(What + TEXT("on the way"), Camera->FieldOfView < 90.9f && Camera->FieldOfView > 60.1f);
		Play.Tick(30);
		TestTrue(What + TEXT("aimed: the camera looks through the sight"), Near(RifleView->GetComponentTransform(), Camera->GetComponentTransform(), 0.02, 0.05));
		TestEqual(What + TEXT("aimed field of view"), Camera->FieldOfView, 60.0f, 0.01f);
		if (!bFullBody)
		{
			// A big move of the hand (a reload) shows; where the sight then stays is the middle, wherever aiming began.
			auto Off = [&]() { return FVector::Dist(RifleView->GetComponentLocation(), Camera->GetComponentLocation()); };
			const FVector Place = RifleView->GetRelativeLocation();
			const double Cm = 1.0 / Rifle->GetComponentScale().Z;
			RifleView->SetRelativeLocation(Place + FVector(0, 0, 2.0 * Cm));
			Play.Tick(2);
			TestTrue(FString::Printf(TEXT("a small move shows for a moment: %.2f cm"), Off()), Off() > 0.5);
			Play.Tick(60);
			TestTrue(FString::Printf(TEXT("and the sight follows it: %.3f cm"), Off()), Off() < 0.02);
			RifleView->SetRelativeLocation(Place + FVector(0, 0, 10.0 * Cm));
			Play.Tick(30);
			TestTrue(FString::Printf(TEXT("a big move shows: %.2f cm"), Off()), Off() > 8.0);
			Play.Tick(90);
			TestTrue(FString::Printf(TEXT("where the sight stays is the middle: %.3f cm"), Off()), Off() < 0.02);
			RifleView->SetRelativeLocation(Place);
			Play.Tick(120);
			TestTrue(FString::Printf(TEXT("and again: %.3f cm"), Off()), Off() < 0.02);
		}
		TestTrue(What + (bFullBody ? TEXT("the camera went to the sight") : TEXT("the camera stayed")), bFullBody == (FVector::Dist(HipCamera.GetLocation(), Camera->GetComponentLocation()) > 1.0));
		Play.Call(Aim, TEXT("AimOut"));
		Play.Tick(30);
		TestTrue(What + TEXT("back at the hip"), Near(Camera->GetComponentTransform(), HipCamera) && Near(Rifle->GetComponentTransform(), HipRifle));
		TestEqual(What + TEXT("hip field of view again"), Camera->FieldOfView, 91.0f, 0.01f);

		Play.Call(Aim, TEXT("AimIn"));
		Play.Tick(30);
		Play.Call(Aim, TEXT("AimOut"));
		Play.Call(Aim, TEXT("ShowWeapon"), Pistol);
		Play.Tick(2);
		TestTrue(What + TEXT("the other weapon shows, with its attachment"), Pistol->IsVisible() && !Rifle->IsVisible() && Play.Find<USceneComponent>(TEXT("Sphere_2"))->IsVisible() && !Play.Find<USceneComponent>(TEXT("Sphere"))->IsVisible());
		TestTrue(What + TEXT("and starts at the hip"), Near(Camera->GetComponentTransform(), HipCamera));
		Play.Call(Aim, TEXT("AimIn"));
		Play.Tick(30);
		TestTrue(What + TEXT("aims through its own sight"), Near(PistolView->GetComponentTransform(), Camera->GetComponentTransform(), 0.02, 0.05));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTriaxisArmorySendRepairAimTest, "TriaxisArmory.Send.RepairAim", TRIAXIS_SCENE_TEST_FLAGS)
bool FTriaxisArmorySendRepairAimTest::RunTest(const FString& Parameters)
{
	using namespace TriaxisArmorySceneTests;
	const FCleanUp CleanUp;
	auto GraphOf = [](UBlueprint* Blueprint, FName Name) -> UEdGraph*
	{
		TObjectPtr<UEdGraph>* Found = Blueprint->FunctionGraphs.FindByPredicate([&](const UEdGraph* Graph) { return Graph && Graph->GetFName() == Name; });
		return Found ? Found->Get() : nullptr;
	};
	auto SightRuns = [&](UBlueprint* Blueprint)
	{
		UEdGraph* Graph = GraphOf(Blueprint, TEXT("FollowSight"));
		int32 Lines = 0;
		for (const UEdGraphNode* Node : Graph ? Graph->Nodes : decltype(Graph->Nodes)())
		{
			const UEdGraphPin* In = Node->FindPin(UEdGraphSchema_K2::PN_Execute, EGPD_Input);
			if (In && In->LinkedTo.Num() == 0)
			{
				AddInfo(FString::Printf(TEXT("does not run: %s"), *Node->GetNodeTitle(ENodeTitleType::ListView).ToString()));
				return false;
			}
			Lines += In ? 1 : 0;
		}
		return Lines > 0;
	};
	bool bCreated = false;
	FString Error;
	const FString Real = FPlatformMisc::GetEnvironmentVariable(TEXT("TRIAXIS_OLD_AIM"));
	UBlueprint* Old = nullptr;
	if (!Real.IsEmpty())
	{
		UBlueprint* Source = LoadObject<UBlueprint>(nullptr, *Real);
		Old = Source ? Cast<UBlueprint>(FAssetToolsModule::GetModule().Get().DuplicateAsset(TEXT("BPC_WeaponAim"), TEXT("/Game/TriaxisArmoryTest/Repair"), Source)) : nullptr;
		AddInfo(FString::Printf(TEXT("a real one: %s"), *Real));
	}
	else
	{
		Old = TriaxisArmoryAim::FindOrCreate(TEXT("/Game/TriaxisArmoryTest/Repair"), bCreated, Error);
		if (Old)
		{
			TestFalse(TEXT("a new one needs no repair"), TriaxisArmoryAim::Repair(Old));
			FBlueprintEditorUtils::RemoveGraph(Old, GraphOf(Old, TEXT("FindSightHome")));
			for (UEdGraphNode* Node : TArray<UEdGraphNode*>(GraphOf(Old, TEXT("FollowSight"))->Nodes))
			{
				const UEdGraphPin* In = Node->FindPin(UEdGraphSchema_K2::PN_Execute, EGPD_Input);
				if (In && Node->GetNodeTitle(ENodeTitleType::ListView).ToString().Contains(TEXT("Find Sight Home")))
				{
					FBlueprintEditorUtils::RemoveNode(Old, Node, true);
				}
			}
			FBlueprintEditorUtils::RemoveMemberVariable(Old, TEXT("SightRest"));
			FBlueprintEditorUtils::RemoveMemberVariable(Old, TEXT("RestTime"));
		}
	}
	if (!TestNotNull(TEXT("an old Weapon Aim"), Old))
	{
		return false;
	}
	const int32 Graphs = Old->FunctionGraphs.Num(), Events = Old->UbergraphPages.Num() > 0 ? Old->UbergraphPages[0]->Nodes.Num() : 0;
	TestFalse(TEXT("its sight does not run"), SightRuns(Old));
	FBlueprintEditorUtils::AddMemberVariable(Old, TEXT("Mine"), FEdGraphPinType(UEdGraphSchema_K2::PC_Boolean, NAME_None, nullptr, EPinContainerType::None, false, FEdGraphTerminalType()));

	// The next send finds it, and mends it.
	const FTestSend Scene = TwoWeapons(TEXT("Repair"));
	const FTriaxisBuildResult Built = Build(*this, Scene, TEXT("Repair"));
	for (const FString& Message : Built.Messages)
	{
		AddInfo(Message);
	}
	TestTrue(TEXT("the message says so"), Built.Messages.ContainsByPredicate([](const FString& Message) { return Message.Contains(TEXT("Sight Follow")); }));
	TestTrue(TEXT("its sight runs"), SightRuns(Old));
	TestEqual(TEXT("one function more"), Old->FunctionGraphs.Num(), Graphs + 1);
	TestEqual(TEXT("the events are as they were"), Old->UbergraphPages.Num() > 0 ? Old->UbergraphPages[0]->Nodes.Num() : 0, Events);
	TestTrue(TEXT("what the user added is there"), FBlueprintEditorUtils::FindNewVariableIndex(Old, TEXT("Mine")) != INDEX_NONE);
	TestTrue(TEXT("it compiles"), Old->Status == BS_UpToDate || Old->Status == BS_UpToDateWithWarnings);
	TestFalse(TEXT("once is enough"), TriaxisArmoryAim::Repair(Old));
	if (Built.Blueprint)
	{
		FTestPlay Play(Built.Blueprint);
		USceneComponent* View = Play.Find<USceneComponent>(TEXT("Rifle_AimedView"));
		const USceneComponent* Camera = Play.Find<USceneComponent>(TEXT("FirstPersonCamera"));
		const USceneComponent* Rifle = Play.Find<USceneComponent>(TEXT("Rifle"));
		if (TestTrue(TEXT("it plays"), View && Camera && Rifle))
		{
			Play.Call(Play.Find<UActorComponent>(TEXT("WeaponAim")), TEXT("AimIn"));
			Play.Tick(40);
			View->SetRelativeLocation(View->GetRelativeLocation() + FVector(0, 0, 2.0 / Rifle->GetComponentScale().Z));
			Play.Tick(60);
			const double Off = FVector::Dist(View->GetComponentLocation(), Camera->GetComponentLocation());
			TestTrue(FString::Printf(TEXT("the sight follows: %.3f cm"), Off), Off < 0.02);
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTriaxisArmorySendCharacterTest, "TriaxisArmory.Send.Character", TRIAXIS_SCENE_TEST_FLAGS)
bool FTriaxisArmorySendCharacterTest::RunTest(const FString& Parameters)
{
	using namespace TriaxisArmorySceneTests;
	const FCleanUp CleanUp;
	const FTestSend Scene = TwoWeapons(TEXT("Source"));
	UBlueprint* Source = Build(*this, Scene, TEXT("Source")).Blueprint;
	FTestSend OtherScene = TwoWeapons(TEXT("Other"));
	OtherScene.bOtherSkeleton = true;
	UBlueprint* Other = Build(*this, OtherScene, TEXT("Other")).Blueprint;
	if (!Source || !Other)
	{
		return false;
	}
	auto ArmsMesh = [](UBlueprint* Blueprint)
	{
		FTriaxisComponent Arms;
		FTriaxisArmoryParts(Blueprint).Find(TEXT("Arms"), Arms);
		return Cast<USkeletalMesh>(TriaxisArmoryBlueprint::MeshOf(Arms.Template));
	};
	USkeletalMesh* Mesh = ArmsMesh(Source);
	USkeletalMesh* OtherMesh = ArmsMesh(Other);
	if (!TestTrue(TEXT("two skeletons"), Mesh && OtherMesh && Mesh->GetSkeleton() != OtherMesh->GetSkeleton()))
	{
		return false;
	}

	// A first-person character of somebody else: a camera at its eyes, its own arms on it, a body others see.
	UBlueprint* Shooter = NewCharacter(TEXT("/Game/TriaxisArmoryTest/BP_Shooter"), [&](UBlueprint* Blueprint)
	{
		UCameraComponent* Camera = AddComponent<UCameraComponent>(Blueprint, TEXT("Eyes"), TEXT("CollisionCylinder"), NAME_None, FTransform(FVector(10, 0, 64)));
		Camera->bUsePawnControlRotation = true;
		Camera->FieldOfView = 100.0f;
		USkeletalMeshComponent* Arms = AddComponent<USkeletalMeshComponent>(Blueprint, TEXT("OwnArms"), TEXT("Eyes"), NAME_None, FTransform(FRotator(0, -90, 0), FVector(-20, 0, -160)));
		Arms->SetSkeletalMeshAsset(OtherMesh);
		Arms->bOnlyOwnerSee = true;
	});
	const FString ShooterBefore = Listing(Shooter);
	FTriaxisTransferPlan Plan = TriaxisArmoryTransfer::Plan(Source, Shooter);
	TestEqual(TEXT("first person: no problem"), Plan.Problem, FString());
	TestTrue(TEXT("first person: the arms from Blender"), Plan.Options.Holder.Kind == FTriaxisHolder::EKind::Arms);
	TestEqual(TEXT("first person: its camera"), Plan.Options.Camera, FName(TEXT("Eyes")));
	TestEqual(TEXT("first person: hides its own arms"), Plan.Options.Hide, FName(TEXT("OwnArms")));
	for (int32 Pass = 0; Pass < 2; ++Pass)   // twice: updated, not added again
	{
		const FTriaxisTransferResult Done = TriaxisArmoryTransfer::Apply(TriaxisArmoryTransfer::Plan(Source, Shooter).Options);
		TestTrue(FString::Printf(TEXT("first person %d: %s"), Pass, *Done.Summary), Done.bOk);
		const FTriaxisArmoryParts Parts(Shooter);
		SameParent(*this, Parts, TEXT("Arms"), TEXT("Eyes"), NAME_None);
		SameParent(*this, Parts, TEXT("Rifle"), TEXT("Arms"), TEXT("hand_r"));
		TestTrue(TEXT("first person: weapon where Blender's game view has it"), Near(Seen(Parts, TEXT("Rifle"), TEXT("Eyes")), Scene.WeaponPlace.GetRelativeTransform(Scene.Hip)));
		TestEqual(TEXT("first person: weapons"), Count(Parts, TriaxisArmoryRole::Weapon), 2);
		TestEqual(TEXT("first person: attachments"), Count(Parts, TriaxisArmoryRole::Attachment), 3);
		TestEqual(TEXT("first person: aim"), Count(Parts, TriaxisArmoryRole::Aim), 1);
		FTriaxisComponent Entry;
		TestTrue(TEXT("first person: own arms hidden, not removed"), Parts.Find(TEXT("OwnArms"), Entry) && !CastChecked<UPrimitiveComponent>(Entry.Template)->GetVisibleFlag());
		TestTrue(TEXT("first person: Blender's field of view"), Parts.Find(TEXT("Eyes"), Entry) && FMath::IsNearlyEqual(CastChecked<UCameraComponent>(Entry.Template)->FieldOfView, 91.0f));
	}
	{
		FTestPlay Play(Shooter);
		UCameraComponent* Camera = Play.Find<UCameraComponent>(TEXT("Eyes"));
		const USceneComponent* View = Play.Find<USceneComponent>(TEXT("Rifle_AimedView"));
		Play.Tick(3);
		Play.Call(Play.Find<UActorComponent>(TEXT("WeaponAim")), TEXT("AimIn"));
		Play.Tick(30);
		TestTrue(TEXT("first person: aims in play"), Camera && View && Near(View->GetComponentTransform(), Camera->GetComponentTransform(), 0.02, 0.05));
	}
	const FTriaxisTransferResult Removed = TriaxisArmoryTransfer::Remove(Shooter);
	TestTrue(Removed.Summary, Removed.bOk);
	TestFalse(TEXT("nothing from Blender is left"), TriaxisArmoryTransfer::HasParts(Shooter));
	TestEqual(TEXT("the character is as it was"), Listing(Shooter), ShooterBefore);

	// A child Blueprint: camera and arms are its parent's, which stays as it is.
	{
		UBlueprint* Child = NewCharacter(TEXT("/Game/TriaxisArmoryTest/BP_ShooterChild"), [](UBlueprint*) {}, Shooter->GeneratedClass);
		const FString ChildBefore = Listing(Child);
		const FTriaxisTransferPlan ChildPlan = TriaxisArmoryTransfer::Plan(Source, Child);
		TestEqual(TEXT("child: its parent's camera"), ChildPlan.Options.Camera, FName(TEXT("Eyes")));
		const FTriaxisTransferResult Done = TriaxisArmoryTransfer::Apply(ChildPlan.Options);
		TestTrue(FString::Printf(TEXT("child: %s"), *Done.Summary), Done.bOk);
		{
			const FTriaxisArmoryParts Parts(Child);
			SameParent(*this, Parts, TEXT("Arms"), TEXT("Eyes"), NAME_None);
			TestTrue(TEXT("child: weapon where Blender's game view has it"), Near(Seen(Parts, TEXT("Rifle"), TEXT("Eyes")), Scene.WeaponPlace.GetRelativeTransform(Scene.Hip)));
			FTriaxisComponent Entry;
			TestTrue(TEXT("child: its own values for the parent's arms"), Parts.Find(TEXT("OwnArms"), Entry) && !CastChecked<UPrimitiveComponent>(Entry.Template)->GetVisibleFlag());
		}
		TestEqual(TEXT("child: the parent is untouched"), Listing(Shooter), ShooterBefore);
		{
			FTestPlay Play(Child);
			UCameraComponent* Camera = Play.Find<UCameraComponent>(TEXT("Eyes"));
			const USceneComponent* View = Play.Find<USceneComponent>(TEXT("Rifle_AimedView"));
			const USceneComponent* OwnArms = Play.Find<USceneComponent>(TEXT("OwnArms"));
			Play.Tick(3);
			Play.Call(Play.Find<UActorComponent>(TEXT("WeaponAim")), TEXT("AimIn"));
			Play.Tick(30);
			TestTrue(TEXT("child: aims in play"), Camera && View && Near(View->GetComponentTransform(), Camera->GetComponentTransform(), 0.02, 0.05));
			TestTrue(TEXT("child: the parent's arms are hidden in play"), OwnArms && !OwnArms->IsVisible());
		}
		TestTrue(TEXT("child: removed"), TriaxisArmoryTransfer::Remove(Child).bOk);
		TestEqual(TEXT("child: as it was"), Listing(Child), ChildBefore);
	}

	// Into its own hand, on another skeleton: the weapon sits the same way between wrist and knuckles.
	Plan = TriaxisArmoryTransfer::Plan(Source, Shooter);
	const FTriaxisHolder* Hand = Plan.Holders.FindByPredicate([](const FTriaxisHolder& Holder) { return Holder.Kind == FTriaxisHolder::EKind::Hand && Holder.Component == TEXT("OwnArms"); });
	if (TestNotNull(TEXT("its own hand is offered"), Hand))
	{
		TestEqual(TEXT("its hand bone"), Hand->Bone, FName(TEXT("mixamorig:RightHand")));
		Plan.Options.Holder = *Hand;
		const FTriaxisTransferResult Done = TriaxisArmoryTransfer::Apply(Plan.Options);
		TestTrue(Done.Summary, Done.bOk && Done.Messages.Num() == 0);
		const FTriaxisArmoryParts Parts(Shooter);
		SameParent(*this, Parts, TEXT("Rifle"), TEXT("OwnArms"), TEXT("mixamorig:RightHand"));
		// Both made-up hands stand the same way in their mesh; the other one is 1.25 times as long.
		const FVector Wrist(-10.0, 50.0, 137.0);
		const FTransform InMesh = Parts.PlaceOf(TEXT("Rifle")).GetRelativeTransform(Parts.PlaceOf(TEXT("OwnArms")));
		const FTransform Expected(Scene.WeaponPlace.GetRotation(), Wrist + (Scene.WeaponPlace.GetLocation() - Wrist) * 1.25);
		TestTrue(FString::Printf(TEXT("held the same way: %s, expected %s"), *InMesh.ToString(), *Expected.ToString()), Near(InMesh, Expected, 0.05, 0.2));
		TestEqual(TEXT("no arms from Blender"), Count(Parts, TriaxisArmoryRole::Arms), 0);
	}

	// Undo takes one transfer back.
	TriaxisArmoryTransfer::Remove(Shooter);
	if (GEditor && GEditor->CanTransact())
	{
		const FString Before = Listing(Shooter);
		TestTrue(TEXT("added once more"), TriaxisArmoryTransfer::Apply(TriaxisArmoryTransfer::Plan(Source, Shooter).Options).bOk);
		TestTrue(TEXT("it changed something"), Listing(Shooter) != Before);
		GEditor->UndoTransaction();
		FKismetEditorUtilities::CompileBlueprint(Shooter);
		TestEqual(TEXT("one Undo takes it back"), Listing(Shooter), Before);
		GEditor->RedoTransaction();
		FKismetEditorUtilities::CompileBlueprint(Shooter);
		TestTrue(TEXT("Redo brings it again"), TriaxisArmoryTransfer::HasParts(Shooter) && Shooter->Status != BS_Error);
	}
	else
	{
		AddWarning(TEXT("Undo was not tested: this editor keeps no undo steps"));
	}

	// A third-person character: into the hand of its body, zoom only.
	UBlueprint* Runner = NewCharacter(TEXT("/Game/TriaxisArmoryTest/BP_Runner"), [&](UBlueprint* Blueprint)
	{
		if (USkeletalMeshComponent* Body = Cast<USkeletalMeshComponent>(FTriaxisArmoryParts(Blueprint).Edit(TEXT("CharacterMesh0"))))
		{
			Body->SetSkeletalMeshAsset(Mesh);
			Body->SetRelativeTransform_Direct(FTransform(FRotator(0, -90, 0), FVector(0, 0, -88)));
		}
		AddComponent<USpringArmComponent>(Blueprint, TEXT("Boom"), TEXT("CollisionCylinder"), NAME_None, FTransform::Identity);
		AddComponent<UCameraComponent>(Blueprint, TEXT("Follow"), TEXT("Boom"), USpringArmComponent::SocketName, FTransform::Identity);
	});
	const FString RunnerBefore = Listing(Runner);
	Plan = TriaxisArmoryTransfer::Plan(Source, Runner);
	TestTrue(TEXT("third person: into the body's hand"), Plan.Options.Holder.Kind == FTriaxisHolder::EKind::Hand && Plan.Options.Holder.Component == TEXT("CharacterMesh0"));
	const FTriaxisTransferResult Done = TriaxisArmoryTransfer::Apply(Plan.Options);
	TestTrue(Done.Summary, Done.bOk);
	{
		const FTriaxisArmoryParts Parts(Runner);
		SameParent(*this, Parts, TEXT("Rifle"), TEXT("CharacterMesh0"), TEXT("hand_r"));
		TestTrue(TEXT("third person: held exactly as in Blender"), Near(Parts.PlaceOf(TEXT("Rifle")).GetRelativeTransform(Parts.PlaceOf(TEXT("CharacterMesh0"))), FTransform(Scene.WeaponPlace.GetRotation(), Scene.WeaponPlace.GetLocation())));
		FTriaxisComponent Entry;
		TestTrue(TEXT("third person: everybody sees it"), Parts.Find(TEXT("Rifle"), Entry) && !CastChecked<UPrimitiveComponent>(Entry.Template)->bOnlyOwnerSee);
		TestTrue(TEXT("third person: aiming zooms"), Parts.Find(TEXT("WeaponAim"), Entry) && TriaxisArmoryAim::GetBool(Entry.Template, TriaxisArmoryAim::ZoomOnlyVariable));
	}
	TestTrue(TEXT("third person: removed"), TriaxisArmoryTransfer::Remove(Runner).bOk);
	TestEqual(TEXT("third person: as it was"), Listing(Runner), RunnerBefore);

	// What cannot work says so.
	TestTrue(TEXT("without a source"), TriaxisArmoryTransfer::Plan(nullptr, Runner).Problem.Contains(TEXT("from Blender")));
	TestTrue(TEXT("without a character"), TriaxisArmoryTransfer::Plan(Source, nullptr).Problem.Contains(TEXT("your character")));
	TestTrue(TEXT("onto itself"), !TriaxisArmoryTransfer::Plan(Source, Source).Problem.IsEmpty());
	UBlueprint* Empty = NewCharacter(TEXT("/Game/TriaxisArmoryTest/BP_Empty"), [](UBlueprint*) {});
	TestTrue(TEXT("a character without a camera or a hand"), TriaxisArmoryTransfer::Plan(Source, Empty).Problem.Contains(TEXT("no camera and no skeletal mesh")));
	// The window opens on any pair.
	TriaxisArmoryTransfer::MakeContent(Source, Shooter, FSimpleDelegate());
	TriaxisArmoryTransfer::MakeContent(nullptr, nullptr, FSimpleDelegate());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTriaxisArmorySendHandsTest, "TriaxisArmory.Send.Hands", TRIAXIS_SCENE_TEST_FLAGS)
bool FTriaxisArmorySendHandsTest::RunTest(const FString& Parameters)
{
	auto Hands = [](std::initializer_list<const TCHAR*> Names)
	{
		FReferenceSkeleton Skeleton;
		{
			FReferenceSkeletonModifier Modifier(Skeleton, nullptr);
			int32 Index = 0;
			for (const TCHAR* Name : Names)
			{
				Modifier.Add(FMeshBoneInfo(FName(Name), Name, Index == 0 ? INDEX_NONE : 0), FTransform(FVector(Index, 0, 0)));
				++Index;
			}
		}
		return FString::Printf(TEXT("%s|%s"), *TriaxisArmoryTransfer::FindHand(Skeleton, true).ToString(), *TriaxisArmoryTransfer::FindHand(Skeleton, false).ToString());
	};
	TestEqual(TEXT("Unreal"), Hands({ TEXT("root"), TEXT("ik_hand_gun"), TEXT("ik_hand_r"), TEXT("ik_hand_l"), TEXT("hand_l"), TEXT("hand_r"), TEXT("index_01_r"), TEXT("weapon_hand_r") }), FString(TEXT("hand_r|hand_l")));
	TestEqual(TEXT("Mixamo"), Hands({ TEXT("mixamorig:Hips"), TEXT("mixamorig:LeftHand"), TEXT("mixamorig:LeftHandThumb1"), TEXT("mixamorig:RightHandIndex1"), TEXT("mixamorig:RightHand") }), FString(TEXT("mixamorig:RightHand|mixamorig:LeftHand")));
	TestEqual(TEXT("Biped"), Hands({ TEXT("Bip001"), TEXT("Bip001 L Hand"), TEXT("Bip001 R Hand"), TEXT("Bip001 R Finger0") }), FString(TEXT("Bip001 R Hand|Bip001 L Hand")));
	TestEqual(TEXT("side first"), Hands({ TEXT("Root"), TEXT("RightHandTwist"), TEXT("RightHand"), TEXT("LeftHand") }), FString(TEXT("RightHand|LeftHand")));
	TestEqual(TEXT("dots"), Hands({ TEXT("root"), TEXT("hand.L"), TEXT("hand.R"), TEXT("hand_ik.R") }), FString(TEXT("hand.R|hand.L")));
	TestEqual(TEXT("no hands"), Hands({ TEXT("root"), TEXT("wheel_r"), TEXT("handle_r") }), FString(TEXT("None|None")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTriaxisArmorySendMenusTest, "TriaxisArmory.Send.Menus", TRIAXIS_SCENE_TEST_FLAGS)
bool FTriaxisArmorySendMenusTest::RunTest(const FString& Parameters)
{
	using namespace TriaxisArmorySceneTests;
	const FCleanUp CleanUp;
	UToolMenus* Menus = UToolMenus::Get();
	UBlueprint* Source = Build(*this, TwoWeapons(TEXT("Menus")), TEXT("Menus")).Blueprint;
	if (!Menus || !Source)
	{
		return false;
	}
	UBlueprint* Character = NewCharacter(TEXT("/Game/TriaxisArmoryTest/BP_MenuCharacter"), [](UBlueprint* Blueprint)
	{
		AddComponent<UCameraComponent>(Blueprint, TEXT("Eyes"), TEXT("CollisionCylinder"), NAME_None, FTransform(FVector(0, 0, 64)));
	});
	const FName MenuName(TEXT("TriaxisArmory.Test.BlueprintContextMenu"));
	if (!Menus->IsMenuRegistered(MenuName))
	{
		UToolMenu* Menu = Menus->RegisterMenu(MenuName);
		Menu->AddSection(TEXT("GetAssetActions"));
		TriaxisArmoryMenus::AddSection(Menu);
	}
	auto Entries = [&](UObject* Asset)
	{
		UContentBrowserAssetContextMenuContext* Context = NewObject<UContentBrowserAssetContextMenuContext>();
		Context->SelectedAssets.Add(FAssetData(Asset));
		UToolMenu* Menu = Menus->GenerateMenu(MenuName, FToolMenuContext(Context));
		const FToolMenuSection* Section = Menu ? Menu->FindSection(TriaxisArmoryMenus::SectionName) : nullptr;
		UToolMenu* SubMenu = Section && Section->FindEntry(TriaxisArmoryMenus::SubMenuName) ? Menus->GenerateSubMenu(Menu, TriaxisArmoryMenus::SubMenuName) : nullptr;
		FString Result;
		for (const FToolMenuSection& Part : SubMenu ? SubMenu->Sections : TArray<FToolMenuSection>())
		{
			for (const FToolMenuEntry& Entry : Part.Blocks)
			{
				Result += (Result.IsEmpty() ? TEXT("") : TEXT(" | ")) + Entry.Label.Get().ToString();
			}
		}
		return Result;
	};
	TestEqual(TEXT("on a Blueprint from Blender"), Entries(Source), FString(TEXT("Add to Character Blueprint...")));
	TestEqual(TEXT("on a character"), Entries(Character), FString(TEXT("Add Weapons from Blender...")));
	TestTrue(TEXT("added"), TriaxisArmoryTransfer::Apply(TriaxisArmoryTransfer::Plan(Source, Character).Options).bOk);
	TestEqual(TEXT("on a character with weapons from Blender"), Entries(Character), FString(TEXT("Add Weapons from Blender... | Remove Weapons from Blender")));
	UBlueprint* Data = FKismetEditorUtilities::CreateBlueprint(UObject::StaticClass(), CreatePackage(TEXT("/Game/TriaxisArmoryTest/BP_NoActor")), TEXT("BP_NoActor"), BPTYPE_Normal,
		UBlueprint::StaticClass(), UBlueprintGeneratedClass::StaticClass(), TEXT("TriaxisArmoryTest"));
	TestEqual(TEXT("not on a Blueprint without components"), Entries(Data), FString());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTriaxisArmorySendBridgeTest, "TriaxisArmory.Send.Bridge", TRIAXIS_SCENE_TEST_FLAGS)
bool FTriaxisArmorySendBridgeTest::RunTest(const FString& Parameters)
{
	using namespace TriaxisArmorySceneTests;
	FTriaxisArmoryBridge& Bridge = FTriaxisArmoryBridge::Get();
	const FString BridgeDir = TestDir(TEXT("Bridge"));
	IFileManager::Get().DeleteDirectory(*BridgeDir, false, true);
	Bridge.SetBridgeDirOverride(BridgeDir);
	ON_SCOPE_EXIT
	{
		Bridge.SetBridgeDirOverride(FString());
	};
	auto Load = [](const FString& Path)
	{
		FString Text;
		TSharedPtr<FJsonObject> Object;
		if (FFileHelper::LoadFileToString(Text, *Path))
		{
			FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Object);
		}
		return Object;
	};
	// Only an editor somebody has open takes sends: a Blueprint built in an unseen one looks lost.
	TestTrue(TEXT("an editor opened from the launcher or a .uproject"), FTriaxisArmoryBridge::IsWatched(TEXT("\"D:/My Game/My Game.uproject\" -skipcompile -NoSound")));
	for (const TCHAR* Unseen : { TEXT("D:/G/G.uproject -ExecutePythonScript=a.py -unattended -nosplash"), TEXT("D:/G/G.uproject -RenderOffScreen"),
		TEXT("D:/G/G.uproject -NullRHI"), TEXT("D:/G/G.uproject -BuildMachine") })
	{
		TestFalse(FString::Printf(TEXT("nobody sees %s"), Unseen), FTriaxisArmoryBridge::IsWatched(Unseen));
	}
	TestTrue(TEXT("with a bridge folder of its own it takes part"), Bridge.TakesPart());
	if (FPlatformMisc::GetEnvironmentVariable(TEXT("TRIAXIS_ARMORY_BRIDGE")).IsEmpty())
	{
		Bridge.SetBridgeDirOverride(FString());
		TestEqual(TEXT("on the user's bridge folder only a watched editor does"), Bridge.TakesPart(), FTriaxisArmoryBridge::IsWatched(FCommandLine::Get()));
		Bridge.SetBridgeDirOverride(BridgeDir);
	}

	Bridge.WriteBeat();
	const TSharedPtr<FJsonObject> Beat = Load(Bridge.BeatPath());
	if (TestTrue(TEXT("Blender sees this editor"), Beat.IsValid()))
	{
		TestEqual(TEXT("its process"), uint32(Beat->GetNumberField(TEXT("pid"))), FPlatformProcess::GetCurrentProcessId());
		TestFalse(TEXT("its project"), Beat->GetStringField(TEXT("project")).IsEmpty());
		TestTrue(TEXT("that it takes sends"), Beat->GetBoolField(TEXT("takes_sends")));
	}

	FTestSend Scene = TwoWeapons(TEXT("Bridge"));
	FString Error;
	const FString Dir = Scene.Write(BridgeDir / TEXT("Sends/one"), Error);
	auto Ask = [&](const TCHAR* Id, const FString& Folder, uint32 Pid)
	{
		const TSharedRef<FJsonObject> Request = MakeShared<FJsonObject>();
		Request->SetStringField(TEXT("id"), Id);
		Request->SetStringField(TEXT("folder"), Folder);
		Request->SetNumberField(TEXT("target_pid"), Pid);
		FString Text;
		FJsonSerializer::Serialize(Request, TJsonWriterFactory<>::Create(&Text));
		FFileHelper::SaveStringToFile(Text, *(Bridge.GetToUnrealDir() / Id + TEXT(".json")));
	};
	Ask(TEXT("theirs"), Dir, FPlatformProcess::GetCurrentProcessId() + 1);
	Ask(TEXT("broken"), BridgeDir / TEXT("Sends/nothing"), FPlatformProcess::GetCurrentProcessId());
	AddExpectedError(TEXT("cannot read"), EAutomationExpectedErrorFlags::Contains, 0);
	TestEqual(TEXT("takes its own request only"), Bridge.TakeSends(), 1);
	const TSharedPtr<FJsonObject> Broken = Load(Bridge.GetResultsDir() / TEXT("broken.json"));
	TestTrue(TEXT("a broken send is answered"), Broken.IsValid() && !Broken->GetBoolField(TEXT("ok")) && Broken->GetStringField(TEXT("summary")).Contains(TEXT("could not build")));
	TestTrue(TEXT("another editor's request waits"), FPaths::FileExists(Bridge.GetToUnrealDir() / TEXT("theirs.json")));
	// A whole send saves its assets, so it is not run here: TriaxisArmory.Blender does it on a project of its own.
	return true;
}

#endif
