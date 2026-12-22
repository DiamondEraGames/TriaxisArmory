// Copyright Diamond Era Games. Licensed under the GNU General Public License v3.0 or later (see LICENSE).

#include "TriaxisArmoryAim.h"

#include "TriaxisArmoryBridge.h"
#include "TriaxisArmoryGraph.h"
#include "Animation/AnimationAsset.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Camera/CameraComponent.h"
#include "Components/ActorComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "EdGraphSchema_K2.h"
#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "K2Node_FunctionEntry.h"
#include "K2Node_FunctionResult.h"
#include "K2Node_VariableSet.h"
#include "Kismet/BlueprintMapLibrary.h"
#include "Kismet/GameplayStatics.h"
#include "Kismet/KismetMathLibrary.h"
#include "Kismet/KismetStringLibrary.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/CompilerResultsLog.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/EngineVersionComparison.h"
#include "UObject/Package.h"
#include "UObject/UnrealType.h"

const FName TriaxisArmoryAim::AssetName(TEXT("BPC_WeaponAim"));
const FName TriaxisArmoryAim::WeaponTag(TEXT("TA_Weapon"));
const FName TriaxisArmoryAim::AimedViewTag(TEXT("TA_AimedView"));
const FName TriaxisArmoryAim::CameraNameVariable(TEXT("CameraName"));
const FName TriaxisArmoryAim::MoveCameraVariable(TEXT("MoveCamera"));
const FName TriaxisArmoryAim::ZoomOnlyVariable(TEXT("ZoomOnly"));
const FName TriaxisArmoryAim::AnimationsVariable(TEXT("WeaponAnimations"));
const FName TriaxisArmoryAim::PlacesVariable(TEXT("WeaponPlaces"));

namespace TriaxisArmoryAimLocals
{
	using K2 = UEdGraphSchema_K2;
	using FInput = FTriaxisGraphWriter::FInput;

	FEdGraphPinType Type(FName Category, UObject* Object = nullptr, FName SubCategory = NAME_None)
	{
		return FEdGraphPinType(Category, SubCategory, Object, EPinContainerType::None, false, FEdGraphTerminalType());
	}

	FEdGraphPinType RealType()
	{
		return Type(K2::PC_Real, nullptr, K2::PC_Double);
	}

	FEdGraphPinType MapFromString(FName ValueCategory, UObject* ValueObject)
	{
		FEdGraphPinType Result = Type(K2::PC_String);
		Result.ContainerType = EPinContainerType::Map;
		Result.PinValueType.TerminalCategory = ValueCategory;
		Result.PinValueType.TerminalSubCategoryObject = ValueObject;
		return Result;
	}

	void Variable(UBlueprint* Blueprint, FName Name, const FEdGraphPinType& PinType, const TCHAR* Default, bool bSetting, const TCHAR* Tooltip, bool bAdvanced = false)
	{
		FBlueprintEditorUtils::AddMemberVariable(Blueprint, Name, PinType, Default);
		FBlueprintEditorUtils::SetBlueprintVariableCategory(Blueprint, Name, nullptr, FText::FromString(bSetting ? TEXT("Weapon Aim") : TEXT("Weapon Aim|State")), true);
		FBlueprintEditorUtils::SetBlueprintOnlyEditableFlag(Blueprint, Name, !bSetting);   // settings: the open eye
		FBlueprintEditorUtils::SetBlueprintVariableMetaData(Blueprint, Name, nullptr, TEXT("tooltip"), Tooltip);
		if (bAdvanced)
		{
			FBlueprintEditorUtils::SetVariableAdvancedDisplayFlag(Blueprint, Name, true);
		}
	}

	UEdGraph* Function(UBlueprint* Blueprint, FName Name, const TCHAR* Tooltip, bool bPrivate)
	{
		UEdGraph* Graph = FBlueprintEditorUtils::CreateNewGraph(Blueprint, Name, UEdGraph::StaticClass(), UEdGraphSchema_K2::StaticClass());
		FBlueprintEditorUtils::AddFunctionGraph<UClass>(Blueprint, Graph, true, nullptr);
		TArray<UK2Node_FunctionEntry*> Entries;
		Graph->GetNodesOfClass(Entries);
		for (UK2Node_FunctionEntry* Entry : Entries)
		{
			Entry->MetaData.ToolTip = FText::FromString(Tooltip);
			Entry->MetaData.Category = FText::FromString(TEXT("Weapon Aim"));
			if (bPrivate)
			{
				Entry->AddExtraFlags(FUNC_Private);
				Entry->ClearExtraFlags(FUNC_Public);
			}
		}
		return Graph;
	}

	UK2Node_FunctionEntry* EntryOf(UEdGraph* Graph)
	{
		TArray<UK2Node_FunctionEntry*> Entries;
		Graph->GetNodesOfClass(Entries);
		return Entries.Num() > 0 ? Entries[0] : nullptr;
	}

	void WriteBody(UBlueprint* Blueprint, UEdGraph* Graph, const TCHAR* Comment, TArray<FString>& Errors, TFunctionRef<void(FTriaxisGraphWriter&)> Lines)
	{
		FTriaxisGraphWriter G(Blueprint, Graph);
		G.FunctionEntry();
		if (Comment)
		{
			G.Comment(Comment);
		}
		Lines(G);
		G.Layout();
		Errors.Append(G.GetErrors());
	}

	void SightVariables(UBlueprint* Blueprint)
	{
		Variable(Blueprint, TEXT("SightRest"), Type(K2::PC_Struct, TBaseStructure<FTransform>::Get()), TEXT(""), false, TEXT("Where the aimed view is about to stay."));
		Variable(Blueprint, TEXT("RestTime"), RealType(), TEXT("0.0"), false, TEXT("How long it has been there."));
	}

	UEdGraph* SightFunction(UBlueprint* Blueprint)
	{
		return Function(Blueprint, TEXT("FindSightHome"), TEXT("Where the sight belongs in the hand."), true);
	}

	/** Where the sight is in the hand while aimed in: a new component's, and what Repair writes into an older one. */
	void WriteSight(UBlueprint* Blueprint, UEdGraph* FindSightHome, UEdGraph* FollowSight, TArray<FString>& Errors)
	{
		UClass* Scene = USceneComponent::StaticClass();
		UClass* Math = UKismetMathLibrary::StaticClass();
		auto Body = [&](UEdGraph* Graph, const TCHAR* Comment, TFunctionRef<void(FTriaxisGraphWriter&)> Lines) { WriteBody(Blueprint, Graph, Comment, Errors, Lines); };
		auto And = [&](FTriaxisGraphWriter& G, UEdGraphPin* A, UEdGraphPin* B) { return G.Call(Math, TEXT("BooleanAND"), { { TEXT("A"), A }, { TEXT("B"), B } }); };
		auto World = [&](FTriaxisGraphWriter& G, FName Part) { return G.Call(Scene, TEXT("K2_GetComponentToWorld"), {}, G.Get(Part)); };
		auto Live = [&](FTriaxisGraphWriter& G) { return G.Call(Math, TEXT("MakeRelativeTransform"), { { TEXT("A"), World(G, TEXT("AimedView")) }, { TEXT("RelativeTo"), World(G, TEXT("Moved")) } }); };
		auto NearTo = [&](FTriaxisGraphWriter& G, UEdGraphPin* Place, FName Other)
		{
			return G.Call(Math, TEXT("NearlyEqual_TransformTransform"), { { TEXT("A"), Place }, { TEXT("B"), G.Get(Other) }, { TEXT("LocationTolerance"), TEXT("3.0") }, { TEXT("RotationTolerance"), TEXT("0.1") }, { TEXT("Scale3DTolerance"), TEXT("1.0") } });
		};
		auto Rests = [&](FTriaxisGraphWriter& G)
		{
			G.Set(TEXT("SightRest"), Live(G));
			G.Set(TEXT("RestTime"), TEXT("0.0"));
		};
		Body(FindSightHome, TEXT("The sight's own place: where it is while aiming in, and later wherever it stays for a second.\nSo aiming that began in the middle of a reload ends in the middle of the screen too."), [&](FTriaxisGraphWriter& G)
		{
			G.If(And(G, G.Get(TEXT("WantsToAim")), G.Call(Math, TEXT("Less_DoubleDouble"), { { TEXT("A"), G.Get(TEXT("AimAmount")) }, { TEXT("B"), TEXT("1.0") } })),
				[&]()
				{
					G.Set(TEXT("SightHome"), Live(G));
					Rests(G);
				},
				[&]()
				{
					G.If(NearTo(G, Live(G), TEXT("SightRest")),
						[&]()
						{
							UEdGraphPin* Frame = G.Call(Math, TEXT("FMin"), { { TEXT("A"), G.Call(UGameplayStatics::StaticClass(), TEXT("GetWorldDeltaSeconds")) }, { TEXT("B"), TEXT("0.1") } });
							G.Set(TEXT("RestTime"), G.Call(Math, TEXT("Add_DoubleDouble"), { { TEXT("A"), G.Get(TEXT("RestTime")) }, { TEXT("B"), Frame } }));
							G.If(G.Call(Math, TEXT("GreaterEqual_DoubleDouble"), { { TEXT("A"), G.Get(TEXT("RestTime")) }, { TEXT("B"), TEXT("1.0") } }), [&]()
							{
								G.Set(TEXT("SightHome"), G.Get(TEXT("SightRest")));
							});
						},
						[&]() { Rests(G); });
				});
		});

		Body(FollowSight, TEXT("The arms breathe and sway with their animation: the sight stays in the middle all the same.\nFast moves (a shot's kick) still show, and so do big ones (a reload)."), [&](FTriaxisGraphWriter& G)
		{
			G.Call(nullptr, TEXT("FindSightHome"));
			UEdGraphPin* Now = Live(G);
			UEdGraphPin* Goal = G.Call(Math, TEXT("SelectTransform"), { { TEXT("A"), Now }, { TEXT("B"), G.Get(TEXT("SightHome")) }, { TEXT("bPickA"), NearTo(G, Now, TEXT("SightHome")) } });
			G.Set(TEXT("SightPlace"), G.Call(Math, TEXT("TInterpTo"), { { TEXT("Current"), G.Get(TEXT("SightPlace")) }, { TEXT("Target"), Goal },
				{ TEXT("DeltaTime"), G.Call(UGameplayStatics::StaticClass(), TEXT("GetWorldDeltaSeconds")) }, { TEXT("InterpSpeed"), G.Get(TEXT("SightFollow")) } }));
		});
	}

	/** Writes the variables, functions and events. */
	void Write(UBlueprint* Blueprint, TArray<FString>& Errors)
	{
		UClass* Camera = UCameraComponent::StaticClass();
		UClass* Scene = USceneComponent::StaticClass();
		UClass* Math = UKismetMathLibrary::StaticClass();
		UClass* System = UKismetSystemLibrary::StaticClass();
		UClass* Component = UActorComponent::StaticClass();
		UObject* Transform = TBaseStructure<FTransform>::Get();

		// Settings.
		Variable(Blueprint, TEXT("AimKey"), Type(K2::PC_Struct, FKey::StaticStruct()), TEXT("RightMouseButton"), true,
			TEXT("Held down, it aims. Set it to None to aim only with the Aim In and Aim Out functions (from your own input)."));
		Variable(Blueprint, TEXT("AimTime"), RealType(), TEXT("0.2"), true, TEXT("Seconds to aim in, and to come back out."));
		Variable(Blueprint, TriaxisArmoryAim::ZoomOnlyVariable, Type(K2::PC_Boolean), TEXT("false"), true,
			TEXT("Aiming only changes the camera's field of view: nothing moves. For cameras behind the character."));
		Variable(Blueprint, TriaxisArmoryAim::MoveCameraVariable, Type(K2::PC_Boolean), TEXT("false"), true,
			TEXT("On: the camera goes to the weapon's sight (full bodies). Off: the arms bring the sight to the camera."));
		Variable(Blueprint, TriaxisArmoryAim::CameraNameVariable, Type(K2::PC_String), TEXT(""), true,
			TEXT("The camera component it aims with. Empty: the character's first camera."), true);
		Variable(Blueprint, TriaxisArmoryAim::AnimationsVariable, MapFromString(K2::PC_Object, UAnimationAsset::StaticClass()), TEXT(""), true,
			TEXT("Show Weapon: what the arms play with each weapon, by the weapon component's name."), true);
		Variable(Blueprint, TriaxisArmoryAim::PlacesVariable, MapFromString(K2::PC_Struct, Transform), TEXT(""), true,
			TEXT("Show Weapon: where the arms are with each weapon, by the weapon component's name."), true);
		Variable(Blueprint, TEXT("SightFollow"), RealType(), TEXT("20.0"), true,
			TEXT("How quickly the aimed sight comes back to the middle of the screen when the arms' animation moves it. Lower: more of a shot's kick shows. 0: it never leaves the middle."));
		// State.
		Variable(Blueprint, TEXT("AimAmount"), RealType(), TEXT("0.0"), false, TEXT("0 at the hip, 1 aimed in. Read it for your crosshair, spread or sensitivity."));
		Variable(Blueprint, TEXT("Aiming"), Type(K2::PC_Boolean), TEXT("false"), false, TEXT("Aim In was called, and Aim Out not yet."));
		Variable(Blueprint, TEXT("WantsToAim"), Type(K2::PC_Boolean), TEXT("false"), false, TEXT("The aim key is held, or Aiming."));
		Variable(Blueprint, TEXT("OwnerPawn"), Type(K2::PC_Object, APawn::StaticClass()), TEXT(""), false, TEXT("The character."));
		Variable(Blueprint, TEXT("Camera"), Type(K2::PC_Object, Camera), TEXT(""), false, TEXT("The camera it aims with."));
		Variable(Blueprint, TEXT("AimedView"), Type(K2::PC_Object, Camera), TEXT(""), false, TEXT("The aimed-in view of the weapon that shows."));
		Variable(Blueprint, TEXT("Moved"), Type(K2::PC_Object, Scene), TEXT(""), false, TEXT("What aiming moves: the arms, or a weapon without arms."));
		Variable(Blueprint, TEXT("MovedPlace"), Type(K2::PC_Struct, Transform), TEXT(""), false, TEXT("Its place at the hip."));
		Variable(Blueprint, TEXT("SightPlace"), Type(K2::PC_Struct, Transform), TEXT(""), false, TEXT("The aimed view's place on it."));
		Variable(Blueprint, TEXT("SightHome"), Type(K2::PC_Struct, Transform), TEXT(""), false, TEXT("The aimed view's place on it when aiming in ended, or where it stayed for a second since."));
		SightVariables(Blueprint);
		Variable(Blueprint, TEXT("CameraPlace"), Type(K2::PC_Struct, Transform), TEXT(""), false, TEXT("The camera's place at the hip."));
		Variable(Blueprint, TEXT("CameraRotation"), Type(K2::PC_Struct, TBaseStructure<FRotator>::Get()), TEXT(""), false, TEXT("Where the camera looks this frame."));
		Variable(Blueprint, TEXT("CameraLocation"), Type(K2::PC_Struct, TBaseStructure<FVector>::Get()), TEXT(""), false, TEXT("Where the camera is this frame."));
		Variable(Blueprint, TEXT("HipFieldOfView"), RealType(), TEXT("90.0"), false, TEXT("The camera's field of view at the hip."));
		Variable(Blueprint, TEXT("HipGunFieldOfView"), RealType(), TEXT("90.0"), false, TEXT("The camera's first-person field of view at the hip."));
		Variable(Blueprint, TEXT("Blend"), RealType(), TEXT("0.0"), false, TEXT("Aim Amount, eased in and out."));

		// Functions: all of them first, with their inputs and outputs, so they can call each other.
		UEdGraph* AimIn = Function(Blueprint, TEXT("AimIn"), TEXT("Aims in, until Aim Out."), false);
		UEdGraph* AimOut = Function(Blueprint, TEXT("AimOut"), TEXT("Comes back to the hip."), false);
		UEdGraph* ShowWeapon = Function(Blueprint, TEXT("ShowWeapon"), TEXT("Shows one of the character's weapons and hides the others. Weapon: its component."), false);
		UEdGraph* FindParts = Function(Blueprint, TEXT("FindParts"), TEXT("Finds the character and its camera."), true);
		UEdGraph* IsAimKeyDown = Function(Blueprint, TEXT("IsAimKeyDown"), TEXT("The player holds the aim key."), true);
		UEdGraph* StartAim = Function(Blueprint, TEXT("StartAim"), TEXT("Aiming begins: finds the sight of the weapon that shows."), true);
		UEdGraph* RememberHip = Function(Blueprint, TEXT("RememberHip"), TEXT("Remembers where everything is at the hip."), true);
		UEdGraph* FindSightHome = SightFunction(Blueprint);
		UEdGraph* FollowSight = Function(Blueprint, TEXT("FollowSight"), TEXT("The sight's place in the hand this frame."), true);
		UEdGraph* FindCameraRotation = Function(Blueprint, TEXT("FindCameraRotation"), TEXT("Where the camera looks this frame."), true);
		UEdGraph* ApplyAim = Function(Blueprint, TEXT("ApplyAim"), TEXT("Moves everything to Aim Amount."), true);
		UEdGraph* StopAim = Function(Blueprint, TEXT("StopAim"), TEXT("Back to the hip at once."), true);
		UEdGraph* PlaceArms = Function(Blueprint, TEXT("PlaceArms"), TEXT("Puts the arms where they are with this weapon."), true);
		UEdGraph* PlayArms = Function(Blueprint, TEXT("PlayArms"), TEXT("Plays the arms' animation of this weapon."), true);
		TMap<UEdGraph*, UEdGraphPin*> WeaponInput;
		for (UEdGraph* Graph : { ShowWeapon, PlaceArms, PlayArms })
		{
			if (UK2Node_FunctionEntry* Entry = EntryOf(Graph))
			{
				WeaponInput.Add(Graph, Entry->CreateUserDefinedPin(TEXT("Weapon"), Type(K2::PC_Object, Scene), EGPD_Output));
			}
		}
		if (UK2Node_FunctionEntry* Entry = EntryOf(IsAimKeyDown))
		{
			if (UK2Node_FunctionResult* Result = FBlueprintEditorUtils::FindOrCreateFunctionResultNode(Entry))
			{
				Result->CreateUserDefinedPin(TEXT("Down"), Type(K2::PC_Boolean), EGPD_Input);
			}
		}
		FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(Blueprint);

		auto Body = [&](UEdGraph* Graph, const TCHAR* Comment, TFunctionRef<void(FTriaxisGraphWriter&)> Lines) { WriteBody(Blueprint, Graph, Comment, Errors, Lines); };
		auto And = [&](FTriaxisGraphWriter& G, UEdGraphPin* A, UEdGraphPin* B) { return G.Call(Math, TEXT("BooleanAND"), { { TEXT("A"), A }, { TEXT("B"), B } }); };
		auto Valid = [&](FTriaxisGraphWriter& G, FName Name) { return G.Call(System, TEXT("IsValid"), { { TEXT("Object"), G.Get(Name) } }); };
		auto Owner = [&](FTriaxisGraphWriter& G) { return G.Call(Component, TEXT("GetOwner")); };
		auto NameOf = [&](FTriaxisGraphWriter& G, UEdGraphPin* Object) { return G.Call(System, TEXT("GetObjectName"), { { TEXT("Object"), Object } }); };

		Body(AimIn, nullptr, [&](FTriaxisGraphWriter& G) { G.Set(TEXT("Aiming"), TEXT("true")); });
		Body(AimOut, nullptr, [&](FTriaxisGraphWriter& G) { G.Set(TEXT("Aiming"), TEXT("false")); });

		Body(FindParts, TEXT("The camera with the name in Camera Name, or else the character's first camera."), [&](FTriaxisGraphWriter& G)
		{
			G.Set(TEXT("OwnerPawn"), G.As(APawn::StaticClass(), Owner(G)));
			G.Set(TEXT("Camera"), G.As(Camera, G.Call(AActor::StaticClass(), TEXT("GetComponentByClass"), { { TEXT("ComponentClass"), Camera } }, Owner(G))));
			UEdGraphPin* Cameras = G.Call(AActor::StaticClass(), TEXT("K2_GetComponentsByClass"), { { TEXT("ComponentClass"), Camera } }, Owner(G));
			G.ForEach(Cameras, [&](UEdGraphPin* One)
			{
				UEdGraphPin* Same = G.Call(UKismetStringLibrary::StaticClass(), TEXT("EqualEqual_StriStri"), { { TEXT("A"), NameOf(G, One) }, { TEXT("B"), G.Get(TriaxisArmoryAim::CameraNameVariable) } });
				G.If(Same, [&]() { G.Set(TEXT("Camera"), G.As(Camera, One)); });
			});
		});

		Body(IsAimKeyDown, TEXT("Only the player who plays this character has its controller here: other players' characters do not follow your key."), [&](FTriaxisGraphWriter& G)
		{
			G.If(Valid(G, TEXT("OwnerPawn")), [&]()
			{
				G.Cast(APlayerController::StaticClass(), G.Call(APawn::StaticClass(), TEXT("GetController"), {}, G.Get(TEXT("OwnerPawn"))), [&](UEdGraphPin* Controller)
				{
					G.Return(TEXT("Down"), G.Call(APlayerController::StaticClass(), TEXT("IsInputKeyDown"), { { TEXT("Key"), G.Get(TEXT("AimKey")) } }, Controller));
				});
			});
		});

		Body(StartAim, TEXT("The weapon that shows has the aimed-in view: a camera on it with the tag TA_AimedView.\nWhat moves is what holds the weapon: the arms (or the weapon itself, when it hangs on the camera)."), [&](FTriaxisGraphWriter& G)
		{
			UEdGraphPin* AtHip = G.Call(Math, TEXT("LessEqual_DoubleDouble"), { { TEXT("A"), G.Get(TEXT("AimAmount")) }, { TEXT("B"), TEXT("0.0") } });
			G.If(And(G, G.Get(TEXT("WantsToAim")), AtHip), [&]()
			{
				auto ParentOf = [&](UEdGraphPin* Part) { return G.Call(Scene, TEXT("GetAttachParent"), {}, Part); };
				G.Set(TEXT("AimedView"), TEXT(""));
				UEdGraphPin* Views = G.Call(AActor::StaticClass(), TEXT("GetComponentsByTag"), { { TEXT("ComponentClass"), Camera }, { TEXT("Tag"), TriaxisArmoryAim::AimedViewTag.ToString() } }, Owner(G));
				G.ForEach(Views, [&](UEdGraphPin* One)
				{
					UEdGraphPin* View = G.As(Camera, One);
					G.If(G.Call(Scene, TEXT("IsVisible"), {}, ParentOf(View)), [&]() { G.Set(TEXT("AimedView"), View); });
				});
				G.If(And(G, Valid(G, TEXT("AimedView")), Valid(G, TEXT("Camera"))), [&]()
				{
					G.Cast(Camera, ParentOf(ParentOf(G.Get(TEXT("AimedView")))),
						[&](UEdGraphPin*)
						{
							G.Set(TEXT("Moved"), ParentOf(G.Get(TEXT("AimedView"))));
							G.Call(nullptr, TEXT("RememberHip"));
						},
						[&]()
						{
							G.Set(TEXT("Moved"), ParentOf(ParentOf(G.Get(TEXT("AimedView")))));
							G.Call(nullptr, TEXT("RememberHip"));
						});
				});
			});
		});

		const bool bGunFieldOfView = FindFProperty<FProperty>(Camera, TEXT("FirstPersonFieldOfView")) && Camera->FindFunctionByName(TEXT("SetFirstPersonFieldOfView"));   // Unreal 5.6 and newer
		auto World = [&](FTriaxisGraphWriter& G, FName Part) { return G.Call(Scene, TEXT("K2_GetComponentToWorld"), {}, G.Get(Part)); };
		Body(RememberHip, nullptr, [&](FTriaxisGraphWriter& G)
		{
			G.Set(TEXT("CameraPlace"), G.Call(Scene, TEXT("GetRelativeTransform"), {}, G.Get(TEXT("Camera"))));
			G.Set(TEXT("HipFieldOfView"), G.Get(Camera, TEXT("FieldOfView"), G.Get(TEXT("Camera"))));
			if (bGunFieldOfView)
			{
				G.Set(TEXT("HipGunFieldOfView"), G.Get(Camera, TEXT("FirstPersonFieldOfView"), G.Get(TEXT("Camera"))));
			}
			G.If(Valid(G, TEXT("Moved")), [&]()
			{
				G.Set(TEXT("MovedPlace"), G.Call(Scene, TEXT("GetRelativeTransform"), {}, G.Get(TEXT("Moved"))));
				G.Set(TEXT("SightPlace"), G.Call(Math, TEXT("MakeRelativeTransform"), { { TEXT("A"), World(G, TEXT("AimedView")) }, { TEXT("RelativeTo"), World(G, TEXT("Moved")) } }));
				G.Set(TEXT("SightHome"), G.Get(TEXT("SightPlace")));
			});
		});

		WriteSight(Blueprint, FindSightHome, FollowSight, Errors);

		Body(FindCameraRotation, TEXT("A camera that follows the controller turns after this component's tick: the controller knows its rotation already."), [&](FTriaxisGraphWriter& G)
		{
			G.Set(TEXT("CameraRotation"), G.Call(Scene, TEXT("K2_GetComponentRotation"), {}, G.Get(TEXT("Camera"))));
			G.If(And(G, G.Get(Camera, TEXT("bUsePawnControlRotation"), G.Get(TEXT("Camera"))), Valid(G, TEXT("OwnerPawn"))), [&]()
			{
				G.Cast(APlayerController::StaticClass(), G.Call(APawn::StaticClass(), TEXT("GetController"), {}, G.Get(TEXT("OwnerPawn"))), [&](UEdGraphPin*)
				{
					G.Set(TEXT("CameraRotation"), G.Call(APawn::StaticClass(), TEXT("GetControlRotation"), {}, G.Get(TEXT("OwnerPawn"))));
				});
			});
		});

		Body(ApplyAim, TEXT("The field of view, then either the camera goes to the sight, or the arms bring the sight to the camera."), [&](FTriaxisGraphWriter& G)
		{
			auto Mix = [&](UEdGraphPin* A, UEdGraphPin* B) { return G.Call(Math, TEXT("Lerp"), { { TEXT("A"), A }, { TEXT("B"), B }, { TEXT("Alpha"), G.Get(TEXT("Blend")) } }); };
			auto At = [&](FName Part) { return G.Call(Scene, TEXT("K2_GetComponentLocation"), {}, G.Get(Part)); };
			auto Turned = [&](FName Part) { return G.Call(Scene, TEXT("K2_GetComponentRotation"), {}, G.Get(Part)); };
			G.If(And(G, Valid(G, TEXT("AimedView")), Valid(G, TEXT("Camera"))), [&]()
			{
				G.Set(TEXT("Blend"), G.Call(Math, TEXT("Ease"), { { TEXT("A"), TEXT("0.0") }, { TEXT("B"), TEXT("1.0") }, { TEXT("Alpha"), G.Get(TEXT("AimAmount")) }, { TEXT("EasingFunc"), TEXT("EaseInOut") }, { TEXT("BlendExp"), TEXT("2.0") } }));
				G.Call(Camera, TEXT("SetFieldOfView"), { { TEXT("InFieldOfView"), Mix(G.Get(TEXT("HipFieldOfView")), G.Get(Camera, TEXT("FieldOfView"), G.Get(TEXT("AimedView")))) } }, G.Get(TEXT("Camera")));
				if (bGunFieldOfView)
				{
					G.Call(Camera, TEXT("SetFirstPersonFieldOfView"), { { TEXT("InFirstPersonFieldOfView"), Mix(G.Get(TEXT("HipGunFieldOfView")), G.Get(Camera, TEXT("FirstPersonFieldOfView"), G.Get(TEXT("AimedView")))) } }, G.Get(TEXT("Camera")));
				}
				G.If(G.Call(Math, TEXT("Not_PreBool"), { { TEXT("A"), G.Get(TriaxisArmoryAim::ZoomOnlyVariable) } }), [&]()
				{
					G.Call(Scene, TEXT("K2_SetRelativeTransform"), { { TEXT("NewTransform"), G.Get(TEXT("CameraPlace")) } }, G.Get(TEXT("Camera")));
					G.If(G.Get(TriaxisArmoryAim::MoveCameraVariable),
						[&]()
						{
							G.Call(Scene, TEXT("K2_SetWorldLocation"), { { TEXT("NewLocation"), G.Call(Math, TEXT("VLerp"), { { TEXT("A"), At(TEXT("Camera")) }, { TEXT("B"), At(TEXT("AimedView")) }, { TEXT("Alpha"), G.Get(TEXT("Blend")) } }) } }, G.Get(TEXT("Camera")));
							G.If(G.Call(Math, TEXT("Not_PreBool"), { { TEXT("A"), G.Get(Camera, TEXT("bUsePawnControlRotation"), G.Get(TEXT("Camera"))) } }), [&]()
							{
								G.Call(Scene, TEXT("K2_SetWorldRotation"), { { TEXT("NewRotation"), G.Call(Math, TEXT("RLerp"), { { TEXT("A"), Turned(TEXT("Camera")) }, { TEXT("B"), Turned(TEXT("AimedView")) }, { TEXT("Alpha"), G.Get(TEXT("Blend")) }, { TEXT("bShortestPath"), TEXT("true") } }) } }, G.Get(TEXT("Camera")));
							});
						},
						[&]()
						{
							G.If(Valid(G, TEXT("Moved")), [&]()
							{
								G.Call(Scene, TEXT("K2_SetRelativeTransform"), { { TEXT("NewTransform"), G.Get(TEXT("MovedPlace")) } }, G.Get(TEXT("Moved")));
								G.Call(nullptr, TEXT("FollowSight"));
								G.Call(nullptr, TEXT("FindCameraRotation"));
								G.Set(TEXT("CameraLocation"), At(TEXT("Camera")));
								// The camera turns now already, and arms that hang on it with it.
								G.Call(Scene, TEXT("K2_SetWorldRotation"), { { TEXT("NewRotation"), G.Get(TEXT("CameraRotation")) } }, G.Get(TEXT("Camera")));
								// The sight goes from its place at the hip to the camera, and what holds it follows.
								UEdGraphPin* AtHip = G.Call(Math, TEXT("ComposeTransforms"), { { TEXT("A"), G.Get(TEXT("SightPlace")) }, { TEXT("B"), World(G, TEXT("Moved")) } });
								UEdGraphPin* Aimed = G.Call(Math, TEXT("MakeTransform"), { { TEXT("Location"), G.Get(TEXT("CameraLocation")) }, { TEXT("Rotation"), G.Get(TEXT("CameraRotation")) },
									{ TEXT("Scale"), G.Call(Scene, TEXT("K2_GetComponentScale"), {}, G.Get(TEXT("AimedView"))) } });
								UEdGraphPin* Sight = G.Call(Math, TEXT("TLerp"), { { TEXT("A"), AtHip }, { TEXT("B"), Aimed }, { TEXT("Alpha"), G.Get(TEXT("Blend")) } });
								UEdGraphPin* Place = G.Call(Math, TEXT("ComposeTransforms"), { { TEXT("A"), G.Call(Math, TEXT("InvertTransform"), { { TEXT("T"), G.Get(TEXT("SightPlace")) } }) }, { TEXT("B"), Sight } });
								G.Call(Scene, TEXT("K2_SetWorldTransform"), { { TEXT("NewTransform"), Place } }, G.Get(TEXT("Moved")));
								// A camera that hangs on the arms went along: it stays where it was.
								G.Call(Scene, TEXT("K2_SetWorldLocationAndRotation"), { { TEXT("NewLocation"), G.Get(TEXT("CameraLocation")) }, { TEXT("NewRotation"), G.Get(TEXT("CameraRotation")) } }, G.Get(TEXT("Camera")));
							});
						});
				});
			});
		});

		Body(StopAim, nullptr, [&](FTriaxisGraphWriter& G)
		{
			G.If(G.Call(Math, TEXT("Greater_DoubleDouble"), { { TEXT("A"), G.Get(TEXT("AimAmount")) }, { TEXT("B"), TEXT("0.0") } }), [&]()
			{
				G.Set(TEXT("AimAmount"), TEXT("0.0"));
				G.Call(nullptr, TEXT("ApplyAim"));
			});
		});

		auto Find = [&](FTriaxisGraphWriter& G, FName Map, UEdGraphPin* Weapon, UEdGraphPin*& OutValue)
		{
			UEdGraphPin* Found = G.Call(UBlueprintMapLibrary::StaticClass(), TEXT("Map_Find"), { { TEXT("TargetMap"), G.Get(Map) }, { TEXT("Key"), NameOf(G, Weapon) } });
			OutValue = Found ? Found->GetOwningNode()->FindPin(TEXT("Value"), EGPD_Output) : nullptr;
			return Found;
		};
		Body(PlaceArms, nullptr, [&](FTriaxisGraphWriter& G)
		{
			UEdGraphPin* Weapon = WeaponInput.FindRef(PlaceArms);
			UEdGraphPin* Place = nullptr;
			UEdGraphPin* Found = Find(G, TriaxisArmoryAim::PlacesVariable, Weapon, Place);
			G.If(Found, [&]() { G.Call(Scene, TEXT("K2_SetRelativeTransform"), { { TEXT("NewTransform"), Place } }, G.Call(Scene, TEXT("GetAttachParent"), {}, Weapon)); });
		});
		Body(PlayArms, nullptr, [&](FTriaxisGraphWriter& G)
		{
			UEdGraphPin* Weapon = WeaponInput.FindRef(PlayArms);
			UEdGraphPin* Animation = nullptr;
			UEdGraphPin* Found = Find(G, TriaxisArmoryAim::AnimationsVariable, Weapon, Animation);
			G.If(Found, [&]()
			{
				G.Cast(USkeletalMeshComponent::StaticClass(), G.Call(Scene, TEXT("GetAttachParent"), {}, Weapon), [&](UEdGraphPin* Arms)
				{
					G.Call(USkeletalMeshComponent::StaticClass(), TEXT("PlayAnimation"), { { TEXT("NewAnimToPlay"), Animation }, { TEXT("bLooping"), TEXT("true") } }, Arms);
				});
			});
		});
		Body(ShowWeapon, TEXT("Every weapon component has the tag TA_Weapon; its attachments hang on it, so they show and hide with it."), [&](FTriaxisGraphWriter& G)
		{
			UEdGraphPin* Weapon = WeaponInput.FindRef(ShowWeapon);
			G.Call(nullptr, TEXT("StopAim"));
			UEdGraphPin* Weapons = G.Call(AActor::StaticClass(), TEXT("GetComponentsByTag"), { { TEXT("ComponentClass"), Scene }, { TEXT("Tag"), TriaxisArmoryAim::WeaponTag.ToString() } }, Owner(G));
			G.ForEach(Weapons, [&](UEdGraphPin* One)
			{
				UEdGraphPin* Shows = G.Call(Math, TEXT("EqualEqual_ObjectObject"), { { TEXT("A"), One }, { TEXT("B"), Weapon } });
				G.Call(Scene, TEXT("SetVisibility"), { { TEXT("bNewVisibility"), Shows }, { TEXT("bPropagateToChildren"), TEXT("true") } }, G.As(Scene, One));
			});
			G.Call(nullptr, TEXT("PlaceArms"), { { TEXT("Weapon"), Weapon } });
			G.Call(nullptr, TEXT("PlayArms"), { { TEXT("Weapon"), Weapon } });
		});

		// The events.
		UEdGraph* Events = FBlueprintEditorUtils::FindEventGraph(Blueprint);
		if (!Events)
		{
			Errors.Add(TEXT("no event graph"));
			return;
		}
		for (UEdGraphNode* Node : TArray<UEdGraphNode*>(Events->Nodes))   // the greyed-out events of a new Blueprint
		{
			FBlueprintEditorUtils::RemoveNode(Blueprint, Node, true);
		}
		FTriaxisGraphWriter G(Blueprint, Events);
		G.Event(TEXT("ReceiveBeginPlay"));
		G.Call(nullptr, TEXT("FindParts"));
		UK2Node* Tick = G.Event(TEXT("ReceiveTick"));
		G.Comment(TEXT("Aims in while the aim key is held (or after Aim In), and comes back after. At the hip it touches nothing."));
		G.Set(TEXT("WantsToAim"), G.Call(Math, TEXT("BooleanOR"), { { TEXT("A"), G.Call(nullptr, TEXT("IsAimKeyDown")) }, { TEXT("B"), G.Get(TEXT("Aiming")) } }));
		G.Call(nullptr, TEXT("StartAim"));
		UEdGraphPin* Moves = G.Call(Math, TEXT("Greater_DoubleDouble"), { { TEXT("A"), G.Get(TEXT("AimAmount")) }, { TEXT("B"), TEXT("0.0") } });
		G.If(G.Call(Math, TEXT("BooleanOR"), { { TEXT("A"), G.Get(TEXT("WantsToAim")) }, { TEXT("B"), Moves } }), [&]()
		{
			UEdGraphPin* Goal = G.Call(Math, TEXT("SelectFloat"), { { TEXT("A"), TEXT("1.0") }, { TEXT("B"), TEXT("0.0") }, { TEXT("bPickA"), G.Get(TEXT("WantsToAim")) } });
			UEdGraphPin* Seconds = G.Call(Math, TEXT("FMax"), { { TEXT("A"), G.Get(TEXT("AimTime")) }, { TEXT("B"), TEXT("0.001") } });
			UEdGraphPin* Speed = G.Call(Math, TEXT("Divide_DoubleDouble"), { { TEXT("A"), TEXT("1.0") }, { TEXT("B"), Seconds } });
			G.Set(TEXT("AimAmount"), G.Call(Math, TEXT("FInterpTo_Constant"), { { TEXT("Current"), G.Get(TEXT("AimAmount")) }, { TEXT("Target"), Goal },
				{ TEXT("DeltaTime"), Tick->FindPin(TEXT("DeltaSeconds"), EGPD_Output) }, { TEXT("InterpSpeed"), Speed } }));
			G.Call(nullptr, TEXT("ApplyAim"));
		});
		G.Layout();
		Errors.Append(G.GetErrors());
	}

	/** The value's address in Component, when the variable is there with that property type. */
	template <typename PropertyClass>
	PropertyClass* Property(const UObject* Component, FName Variable)
	{
		return Component ? FindFProperty<PropertyClass>(Component->GetClass(), Variable) : nullptr;
	}
}

UBlueprint* TriaxisArmoryAim::FindOrCreate(const FString& Folder, bool& bOutCreated, FString& OutError)
{
	bOutCreated = false;
	const FString PackageName = Folder / AssetName.ToString();
	if (UBlueprint* Existing = LoadObject<UBlueprint>(nullptr, *(PackageName + TEXT(".") + AssetName.ToString()), nullptr, LOAD_NoWarn | LOAD_Quiet))
	{
		if (Existing->GeneratedClass && Existing->GeneratedClass->IsChildOf<UActorComponent>())
		{
			return Existing;
		}
		OutError = FString::Printf(TEXT("%s is something else"), *PackageName);
		return nullptr;
	}
	UPackage* Package = CreatePackage(*PackageName);
	Package->FullyLoad();
	UBlueprint* Blueprint = FKismetEditorUtilities::CreateBlueprint(UActorComponent::StaticClass(), Package, AssetName, BPTYPE_Normal,
		UBlueprint::StaticClass(), UBlueprintGeneratedClass::StaticClass(), TEXT("TriaxisArmory"));
	if (!Blueprint)
	{
		OutError = FString::Printf(TEXT("cannot make %s"), *PackageName);
		return nullptr;
	}
	Blueprint->BlueprintDisplayName = TEXT("Weapon Aim");
	Blueprint->BlueprintDescription = TEXT("Aims the weapon the character holds: the sight comes to the camera while the aim key is held, or between Aim In and Aim Out. Made by TriaxisArmory; it needs no plugin to play.");
	TArray<FString> Errors;
	TriaxisArmoryAimLocals::Write(Blueprint, Errors);
	FCompilerResultsLog Results;
	Results.bSilentMode = true;
	FKismetEditorUtilities::CompileBlueprint(Blueprint, EBlueprintCompileOptions::None, &Results);
	if (UActorComponent* Defaults = Blueprint->GeneratedClass ? Cast<UActorComponent>(Blueprint->GeneratedClass->GetDefaultObject()) : nullptr)
	{
		Defaults->PrimaryComponentTick.TickGroup = TG_PostPhysics;   // after the arms moved, before the camera is read
	}
	for (const TSharedRef<FTokenizedMessage>& Message : Results.Messages)
	{
		Errors.Add(Message->ToText().ToString());
	}
	for (const FString& Error : Errors)
	{
		UE_LOG(LogTriaxisArmory, Warning, TEXT("%s: %s"), *AssetName.ToString(), *Error);
	}
	if (Blueprint->Status == BS_Error)
	{
		OutError = FString::Printf(TEXT("%s does not compile: %s"), *AssetName.ToString(), Errors.Num() > 0 ? *Errors[0] : TEXT(""));
	}
	FAssetRegistryModule::AssetCreated(Blueprint);
	Package->MarkPackageDirty();
	bOutCreated = true;
	return Blueprint;
}

bool TriaxisArmoryAim::Repair(UBlueprint* Blueprint)
{
	using namespace TriaxisArmoryAimLocals;
	UEdGraph* FollowSight = nullptr;
	for (UEdGraph* Graph : Blueprint->FunctionGraphs)
	{
		if (Graph && Graph->GetFName() == TEXT("FindSightHome"))
		{
			return false;
		}
		FollowSight = Graph && Graph->GetFName() == TEXT("FollowSight") ? Graph : FollowSight;
	}
	// 1.3.0 to 1.3.2 wrote the step that moves the sight without a line to it: it never ran. Anything else there is the user's.
	TArray<UK2Node_VariableSet*> Sets;
	if (FollowSight)
	{
		FollowSight->GetNodesOfClass(Sets);
	}
	const bool bBroken = Sets.ContainsByPredicate([](const UK2Node_VariableSet* Node)
	{
		const UEdGraphPin* In = Node->FindPin(K2::PN_Execute);
		return Node->GetVarName() == TEXT("SightPlace") && In && In->LinkedTo.Num() == 0;
	});
	if (!bBroken)
	{
		return false;
	}
	Blueprint->Modify();
	FollowSight->Modify();
	for (UEdGraphNode* Node : TArray<UEdGraphNode*>(FollowSight->Nodes))
	{
		if (!Node->IsA<UK2Node_FunctionEntry>())
		{
			FBlueprintEditorUtils::RemoveNode(Blueprint, Node, true);
		}
	}
	SightVariables(Blueprint);
	UEdGraph* FindSightHome = SightFunction(Blueprint);
	FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(Blueprint);
	TArray<FString> Errors;
	WriteSight(Blueprint, FindSightHome, FollowSight, Errors);
	FKismetEditorUtilities::CompileBlueprint(Blueprint);
	for (const FString& Error : Errors)
	{
		UE_LOG(LogTriaxisArmory, Warning, TEXT("%s: %s"), *Blueprint->GetName(), *Error);
	}
	Blueprint->MarkPackageDirty();
	return true;
}

void TriaxisArmoryAim::SetString(UObject* Component, FName Variable, const FString& Value)
{
	if (const FStrProperty* Property = TriaxisArmoryAimLocals::Property<FStrProperty>(Component, Variable))
	{
		Property->SetPropertyValue_InContainer(Component, Value);
	}
}

void TriaxisArmoryAim::SetBool(UObject* Component, FName Variable, bool bValue)
{
	if (const FBoolProperty* Property = TriaxisArmoryAimLocals::Property<FBoolProperty>(Component, Variable))
	{
		Property->SetPropertyValue_InContainer(Component, bValue);
	}
}

bool TriaxisArmoryAim::GetBool(const UObject* Component, FName Variable)
{
	const FBoolProperty* Property = TriaxisArmoryAimLocals::Property<FBoolProperty>(Component, Variable);
	return Property && Property->GetPropertyValue_InContainer(Component);
}

void TriaxisArmoryAim::SetWeapons(UObject* Component, const TMap<FString, UObject*>& Animations, const TMap<FString, FTransform>& Places)
{
	using namespace TriaxisArmoryAimLocals;
	if (const FMapProperty* Map = Property<FMapProperty>(Component, AnimationsVariable))
	{
		const FObjectPropertyBase* ValueProperty = CastField<FObjectPropertyBase>(Map->ValueProp);
		FScriptMapHelper Helper(Map, Map->ContainerPtrToValuePtr<void>(Component));
		Helper.EmptyValues();
		for (const TPair<FString, UObject*>& Pair : Animations)
		{
			if (ValueProperty && CastField<FStrProperty>(Map->KeyProp))
			{
				const int32 Index = Helper.AddDefaultValue_Invalid_NeedsRehash();
				CastField<FStrProperty>(Map->KeyProp)->SetPropertyValue(Helper.GetKeyPtr(Index), Pair.Key);
				ValueProperty->SetObjectPropertyValue(Helper.GetValuePtr(Index), Pair.Value);
			}
		}
		Helper.Rehash();
	}
	if (const FMapProperty* Map = Property<FMapProperty>(Component, PlacesVariable))
	{
		const FStructProperty* ValueProperty = CastField<FStructProperty>(Map->ValueProp);
		FScriptMapHelper Helper(Map, Map->ContainerPtrToValuePtr<void>(Component));
		Helper.EmptyValues();
		for (const TPair<FString, FTransform>& Pair : Places)
		{
			if (ValueProperty && ValueProperty->Struct == TBaseStructure<FTransform>::Get() && CastField<FStrProperty>(Map->KeyProp))
			{
				const int32 Index = Helper.AddDefaultValue_Invalid_NeedsRehash();
				CastField<FStrProperty>(Map->KeyProp)->SetPropertyValue(Helper.GetKeyPtr(Index), Pair.Key);
				*reinterpret_cast<FTransform*>(Helper.GetValuePtr(Index)) = Pair.Value;
			}
		}
		Helper.Rehash();
	}
}

void TriaxisArmoryAim::GetWeapons(const UObject* Component, TMap<FString, UObject*>& OutAnimations, TMap<FString, FTransform>& OutPlaces)
{
	using namespace TriaxisArmoryAimLocals;
	OutAnimations.Reset();
	OutPlaces.Reset();
	if (const FMapProperty* Map = Property<FMapProperty>(Component, AnimationsVariable))
	{
		const FStrProperty* Key = CastField<FStrProperty>(Map->KeyProp);
		const FObjectPropertyBase* Value = CastField<FObjectPropertyBase>(Map->ValueProp);
		FScriptMapHelper Helper(Map, Map->ContainerPtrToValuePtr<void>(Component));
		for (int32 Index = 0; Key && Value && Index < Helper.GetMaxIndex(); ++Index)
		{
			if (Helper.IsValidIndex(Index))
			{
				OutAnimations.Add(Key->GetPropertyValue(Helper.GetKeyPtr(Index)), Value->GetObjectPropertyValue(Helper.GetValuePtr(Index)));
			}
		}
	}
	if (const FMapProperty* Map = Property<FMapProperty>(Component, PlacesVariable))
	{
		const FStrProperty* Key = CastField<FStrProperty>(Map->KeyProp);
		const FStructProperty* Value = CastField<FStructProperty>(Map->ValueProp);
		FScriptMapHelper Helper(Map, Map->ContainerPtrToValuePtr<void>(Component));
		for (int32 Index = 0; Key && Value && Value->Struct == TBaseStructure<FTransform>::Get() && Index < Helper.GetMaxIndex(); ++Index)
		{
			if (Helper.IsValidIndex(Index))
			{
				OutPlaces.Add(Key->GetPropertyValue(Helper.GetKeyPtr(Index)), *reinterpret_cast<const FTransform*>(Helper.GetValuePtr(Index)));
			}
		}
	}
}

bool TriaxisArmoryAim::IsAimComponent(const UObject* Component)
{
	using namespace TriaxisArmoryAimLocals;
	return Property<FBoolProperty>(Component, MoveCameraVariable) && Property<FBoolProperty>(Component, ZoomOnlyVariable)
		&& Property<FStrProperty>(Component, CameraNameVariable) && Property<FMapProperty>(Component, AnimationsVariable);
}
