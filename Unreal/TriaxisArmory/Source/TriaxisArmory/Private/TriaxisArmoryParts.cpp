// Copyright Diamond Era Games. Licensed under the GNU General Public License v3.0 or later (see LICENSE).

#include "TriaxisArmoryParts.h"

#include "TriaxisArmoryAim.h"
#include "Components/PrimitiveComponent.h"
#include "Components/SceneComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Engine/CollisionProfile.h"
#include "Engine/InheritableComponentHandler.h"
#include "Engine/SCS_Node.h"
#include "Engine/SimpleConstructionScript.h"
#include "Engine/SkeletalMesh.h"
#include "GameFramework/Actor.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/CompilerResultsLog.h"
#include "Kismet2/Kismet2NameValidators.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "ObjectTools.h"

const FName TriaxisArmoryRole::Camera(TEXT("TA_Camera"));
const FName TriaxisArmoryRole::Arms(TEXT("TA_Arms"));
const FName TriaxisArmoryRole::Weapon(TEXT("TA_Weapon"));
const FName TriaxisArmoryRole::Attachment(TEXT("TA_Attachment"));
const FName TriaxisArmoryRole::AimedView(TEXT("TA_AimedView"));
const FName TriaxisArmoryRole::Aim(TEXT("TA_Aim"));

namespace TriaxisArmoryPartsLocals
{
	const TCHAR* const KeyPrefix = TEXT("TA:");

	/** A bone or socket of a component's mesh in its rest pose (a template has no pose of its own). */
	FTransform SocketAtRest(const USceneComponent* Component, FName Socket)
	{
		const USkeletalMeshComponent* Skeletal = Cast<USkeletalMeshComponent>(Component);
		const USkeletalMesh* Mesh = Skeletal ? Skeletal->GetSkeletalMeshAsset() : nullptr;
		if (!Mesh)
		{
			return Component->GetSocketTransform(Socket, RTS_Component);
		}
		FTransform Result = FTransform::Identity;
		int32 Bone = Mesh->GetRefSkeleton().FindRawBoneIndex(Socket);
		if (Bone == INDEX_NONE)
		{
			int32 Index = INDEX_NONE;
			Mesh->FindSocketInfo(Socket, Result, Bone, Index);
		}
		for (; Bone != INDEX_NONE; Bone = Mesh->GetRefSkeleton().GetRawParentIndex(Bone))
		{
			Result = Result * Mesh->GetRefSkeleton().GetRawRefBonePose()[Bone];
		}
		return Result;
	}

	FName KeyTag(const FString& Key)
	{
		return FName(*(KeyPrefix + Key));
	}
}

FName TriaxisArmoryRole::Of(const UActorComponent* Template)
{
	if (Template)
	{
		for (const FName Role : { Camera, Arms, Weapon, Attachment, AimedView, Aim })
		{
			if (Template->ComponentTags.Contains(Role))
			{
				return Role;
			}
		}
	}
	return NAME_None;
}

USceneComponent* FTriaxisComponent::Scene() const
{
	return Cast<USceneComponent>(Template);
}

bool FTriaxisArmoryParts::IsActorBlueprint(const UBlueprint* Blueprint)
{
	return Blueprint && Blueprint->SimpleConstructionScript && Blueprint->GeneratedClass && Blueprint->GeneratedClass->IsChildOf<AActor>();
}

TArray<FTriaxisComponent> FTriaxisArmoryParts::All() const
{
	TArray<FTriaxisComponent> Result;
	UBlueprintGeneratedClass* Class = Cast<UBlueprintGeneratedClass>(Blueprint->GeneratedClass);
	if (!Class)
	{
		return Result;
	}
	if (const AActor* Default = Cast<AActor>(Class->GetDefaultObject()))
	{
		TInlineComponentArray<UActorComponent*> Components;
		Default->GetComponents(Components);
		if (USceneComponent* Root = Default->GetRootComponent())   // the root first
		{
			Components.Remove(Root);
			Components.Insert(Root, 0);
		}
		for (UActorComponent* Component : Components)
		{
			FTriaxisComponent& Entry = Result.AddDefaulted_GetRef();
			Entry.Name = Component->GetFName();
			Entry.Template = Component;
			if (const USceneComponent* Scene = Cast<USceneComponent>(Component))
			{
				Entry.Parent = Scene->GetAttachParent() ? Scene->GetAttachParent()->GetFName() : NAME_None;
				Entry.Socket = Scene->GetAttachSocketName();
			}
		}
	}
	TArray<const UBlueprintGeneratedClass*> Classes;
	UBlueprintGeneratedClass::GetGeneratedClassesHierarchy(Class, Classes);
	for (int32 Index = Classes.Num() - 1; Index >= 0; --Index)   // the oldest parent first
	{
		const bool bOwn = Classes[Index] == Class;
		const USimpleConstructionScript* Script = bOwn ? Blueprint->SimpleConstructionScript.Get() : Classes[Index]->SimpleConstructionScript.Get();
		if (!Script)
		{
			continue;
		}
		for (USCS_Node* Node : Script->GetAllNodes())
		{
			if (!Node || !Node->ComponentTemplate)
			{
				continue;
			}
			FTriaxisComponent& Entry = Result.AddDefaulted_GetRef();
			Entry.Name = Node->GetVariableName();
			Entry.Node = Node;
			Entry.bOwn = bOwn;
			Entry.Template = bOwn ? Node->ComponentTemplate.Get() : Node->GetActualComponentTemplate(Class);
			Entry.Socket = Node->AttachToName;
			const USCS_Node* ParentNode = Script->FindParentNode(Node);
			Entry.Parent = ParentNode ? ParentNode->GetVariableName() : Node->ParentComponentOrVariableName;
		}
	}
	return Result;
}

bool FTriaxisArmoryParts::Find(FName Name, FTriaxisComponent& Out) const
{
	for (const FTriaxisComponent& Entry : All())
	{
		if (Entry.Name == Name)
		{
			Out = Entry;
			return true;
		}
	}
	return false;
}

bool FTriaxisArmoryParts::IsUnder(FName Child, FName Ancestor) const
{
	const TArray<FTriaxisComponent> Entries = All();
	FName Name = Child;
	for (int32 Step = 0; Step < Entries.Num() && !Name.IsNone(); ++Step)
	{
		const FTriaxisComponent* Entry = Entries.FindByPredicate([Name](const FTriaxisComponent& One) { return One.Name == Name; });
		Name = Entry ? Entry->Parent : NAME_None;
		if (Name == Ancestor)
		{
			return true;
		}
	}
	return false;
}

FTransform FTriaxisArmoryParts::PlaceOf(FName Name) const
{
	const TArray<FTriaxisComponent> Entries = All();
	FTransform Result = FTransform::Identity;
	for (int32 Step = 0; Step < Entries.Num() && !Name.IsNone(); ++Step)
	{
		const FTriaxisComponent* Entry = Entries.FindByPredicate([Name](const FTriaxisComponent& One) { return One.Name == Name; });
		const USceneComponent* Scene = Entry ? Entry->Scene() : nullptr;
		if (!Scene || Entry->Parent.IsNone())
		{
			break;   // the root: everything is measured from it
		}
		Result = Result * Scene->GetRelativeTransform();
		const FTriaxisComponent* Parent = Entries.FindByPredicate([Entry](const FTriaxisComponent& One) { return One.Name == Entry->Parent; });
		if (!Entry->Socket.IsNone() && Parent && Parent->Scene())
		{
			Result = Result * TriaxisArmoryPartsLocals::SocketAtRest(Parent->Scene(), Entry->Socket);
		}
		Name = Entry->Parent;
	}
	return Result;
}

bool FTriaxisArmoryParts::IsFree(const FString& Name) const
{
	const FName AsName(*Name);
	for (const FTriaxisComponent& Entry : All())
	{
		if (Entry.Name == AsName)
		{
			return false;
		}
	}
	return FKismetNameValidator(Blueprint).IsValid(Name) == EValidatorResult::Ok;
}

void FTriaxisArmoryParts::Detach(USCS_Node* Node)
{
	USimpleConstructionScript* Script = Blueprint->SimpleConstructionScript;
	if (USCS_Node* Parent = Script->FindParentNode(Node))
	{
		Parent->Modify();
		Parent->RemoveChildNode(Node);
	}
	else
	{
		Script->RemoveNode(Node, false);
	}
	Node->bIsParentComponentNative = false;
	Node->ParentComponentOrVariableName = NAME_None;
	Node->ParentComponentOwnerClassName = NAME_None;
}

void FTriaxisArmoryParts::Attach(USCS_Node* Node, FName Parent)
{
	USimpleConstructionScript* Script = Blueprint->SimpleConstructionScript;
	FTriaxisComponent On;
	if (Parent.IsNone() || !Find(Parent, On) || !On.Scene())
	{
		// The root: the actor's own, or the default root of a Blueprint that has nothing else.
		USCS_Node* RootNode = nullptr;
		USceneComponent* Root = Script->GetSceneRootComponentTemplate(true, &RootNode);
		if (Root && Root != Node->ComponentTemplate && RootNode && Script->GetAllNodes().Contains(RootNode))
		{
			RootNode->AddChildNode(Node);
			return;
		}
		if (Root && Root != Node->ComponentTemplate)
		{
			if (RootNode)
			{
				Node->SetParent(RootNode);
			}
			else
			{
				Node->SetParent(Root);
			}
		}
		Script->AddNode(Node);
		return;
	}
	if (On.Node && On.bOwn)
	{
		On.Node->Modify();
		On.Node->AddChildNode(Node);
		return;
	}
	if (On.Node)
	{
		Node->SetParent(On.Node);
	}
	else
	{
		Node->SetParent(On.Scene());
	}
	Script->AddNode(Node);
}

FName FTriaxisArmoryParts::Put(const FTriaxisPart& Part)
{
	using namespace TriaxisArmoryPartsLocals;
	USimpleConstructionScript* Script = Blueprint->SimpleConstructionScript;
	if (!Script || !Part.Class)
	{
		return NAME_None;
	}
	Blueprint->Modify();
	Script->Modify();
	const FName Tag = KeyTag(Part.Key);
	USCS_Node* Node = nullptr;
	FName OldParent;
	for (const FTriaxisComponent& Entry : All())
	{
		if (Entry.bOwn && Entry.Template->ComponentTags.Contains(Tag) && TriaxisArmoryRole::Of(Entry.Template) == Part.Role && !Done.Contains(Entry.Name))
		{
			Node = Entry.Node;
			OldParent = Entry.Parent;
		}
	}
	if (Node && Node->ComponentClass != Part.Class)
	{
		Script->RemoveNodeAndPromoteChildren(Node);   // the asset became another kind: a static mesh is now skeletal
		Node = nullptr;
	}
	const bool bNew = Node == nullptr;
	if (bNew)
	{
		FString Name = ObjectTools::SanitizeObjectName(Part.Name);
		Name.ReplaceInline(TEXT("."), TEXT("_"));
		Name.ReplaceInline(TEXT(" "), TEXT("_"));
		Name = Name.IsEmpty() ? TEXT("Part") : Name;
		FString Free = Name;
		for (int32 Try = 2; !IsFree(Free) && Try < 1000; ++Try)
		{
			Free = FString::Printf(TEXT("%s_%d"), *Name, Try);
		}
		Node = Script->CreateNode(Part.Class, FName(*Free));
		if (!Node || !Node->ComponentTemplate)
		{
			return NAME_None;
		}
		Node->SetFlags(RF_Transactional);
		Node->ComponentTemplate->SetFlags(RF_Transactional);
	}
	Node->Modify();
	UActorComponent* Template = Node->ComponentTemplate;
	Template->Modify();
	if (UPrimitiveComponent* Primitive = Cast<UPrimitiveComponent>(Template); Primitive && bNew)
	{
		// A held weapon never pushes its own character around.
		Primitive->BodyInstance.SetCollisionProfileName(UCollisionProfile::NoCollision_ProfileName);
		Primitive->SetGenerateOverlapEvents(false);
		Primitive->CanCharacterStepUpOn = ECB_No;
	}
	if (Part.Setup)
	{
		Part.Setup(Template);
	}
	Template->ComponentTags.AddUnique(Part.Role);
	Template->ComponentTags.AddUnique(Tag);
	if (USceneComponent* Scene = Cast<USceneComponent>(Template))
	{
		Scene->SetRelativeTransform_Direct(Part.Place);
		if (bNew || OldParent != Part.Parent)
		{
			if (!bNew)
			{
				Detach(Node);
			}
			Attach(Node, Part.Parent);
		}
		Node->AttachToName = Part.Bone;
	}
	else if (bNew)
	{
		Script->AddNode(Node);
	}
	const FName Name = Node->GetVariableName();
	Done.Add(Name);
	return Name;
}

int32 FTriaxisArmoryParts::RemoveOthers(TFunctionRef<bool(const FTriaxisComponent&)> Which)
{
	USimpleConstructionScript* Script = Blueprint->SimpleConstructionScript;
	int32 Removed = 0;
	bool bAgain = true;
	while (bAgain)
	{
		bAgain = false;
		for (const FTriaxisComponent& Entry : All())
		{
			if (Entry.bOwn && !TriaxisArmoryRole::Of(Entry.Template).IsNone() && !Done.Contains(Entry.Name) && Which(Entry))
			{
				Blueprint->Modify();
				Script->Modify();
				Script->SaveToTransactionBuffer();
				FBlueprintEditorUtils::RemoveVariableNodes(Blueprint, Entry.Name);
				Script->RemoveNodeAndPromoteChildren(Entry.Node);
				++Removed;
				bAgain = true;
				break;
			}
		}
	}
	return Removed;
}

UActorComponent* FTriaxisArmoryParts::Edit(FName Name)
{
	FTriaxisComponent Entry;
	if (!Find(Name, Entry))
	{
		return nullptr;
	}
	Blueprint->Modify();
	UActorComponent* Template = Entry.Template;
	if (Entry.Node && !Entry.bOwn)
	{
		UInheritableComponentHandler* Handler = Blueprint->GetInheritableComponentHandler(true);
		if (!Handler)
		{
			return nullptr;
		}
		Handler->Modify();
		const FComponentKey Key(Entry.Node);
		Template = Handler->GetOverridenComponentTemplate(Key);
		if (!Template)
		{
			Template = Handler->CreateOverridenComponentTemplate(Key);
		}
	}
	if (Template)
	{
		Template->SetFlags(RF_Transactional);
		Template->Modify();
	}
	return Template;
}

bool FTriaxisArmoryParts::Compile(FString& OutError)
{
	FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(Blueprint);
	FCompilerResultsLog Results;
	Results.bSilentMode = true;
	FKismetEditorUtilities::CompileBlueprint(Blueprint, EBlueprintCompileOptions::None, &Results);
	if (Blueprint->Status != BS_Error)
	{
		return true;
	}
	for (const TSharedRef<FTokenizedMessage>& Message : Results.Messages)
	{
		if (Message->GetSeverity() == EMessageSeverity::Error)
		{
			OutError = Message->ToText().ToString();
			break;
		}
	}
	return false;
}
