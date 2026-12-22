// Copyright Diamond Era Games. Licensed under the GNU General Public License v3.0 or later (see LICENSE).

#include "TriaxisArmoryGraph.h"

#include "EdGraphNode_Comment.h"
#include "EdGraphSchema_K2.h"
#include "Engine/Blueprint.h"
#include "K2Node_CallFunction.h"
#include "K2Node_DynamicCast.h"
#include "K2Node_Event.h"
#include "K2Node_FunctionEntry.h"
#include "K2Node_FunctionResult.h"
#include "K2Node_IfThenElse.h"
#include "K2Node_MacroInstance.h"
#include "K2Node_VariableGet.h"
#include "K2Node_VariableSet.h"
#include "Kismet2/BlueprintEditorUtils.h"

namespace TriaxisArmoryGraphLocals
{
	constexpr int32 NodeWidth = 300;
	constexpr int32 RowGap = 40;

	template <typename NodeClass, typename SetupType>
	NodeClass* AddNode(UEdGraph* Graph, SetupType Setup)
	{
		FGraphNodeCreator<NodeClass> Creator(*Graph);
		NodeClass* Node = Creator.CreateNode(false);
		Setup(Node);
		Creator.Finalize();
		return Node;
	}

	int32 HeightOf(const UEdGraphNode* Node)
	{
		if (Node->IsA<UK2Node_VariableGet>())
		{
			return 60;
		}
		int32 Inputs = 0;
		int32 Outputs = 0;
		for (const UEdGraphPin* Pin : Node->Pins)
		{
			if (!Pin->bHidden && !Pin->bAdvancedView)
			{
				(Pin->Direction == EGPD_Input ? Inputs : Outputs) += Pin->PinType.PinSubCategoryObject.IsValid() && Pin->LinkedTo.Num() == 0 && Pin->Direction == EGPD_Input ? 2 : 1;
			}
		}
		return 60 + 28 * FMath::Max(Inputs, Outputs);
	}

	bool HasLine(const UEdGraphNode* Node)
	{
		return Node->Pins.ContainsByPredicate([](const UEdGraphPin* Pin) { return Pin->PinType.PinCategory == UEdGraphSchema_K2::PC_Exec && !Pin->bHidden; });
	}
}

UK2Node* FTriaxisGraphWriter::Event(FName Name)
{
	using namespace TriaxisArmoryGraphLocals;
	UK2Node_Event* Node = AddNode<UK2Node_Event>(Graph, [&](UK2Node_Event* New)
	{
		New->EventReference.SetExternalMember(Name, Blueprint->ParentClass);
		New->bOverrideFunction = true;
	});
	Line = Node->FindPin(UEdGraphSchema_K2::PN_Then);
	Starts.Add(Node);
	return Node;
}

UK2Node* FTriaxisGraphWriter::FunctionEntry()
{
	TArray<UK2Node_FunctionEntry*> Entries;
	Graph->GetNodesOfClass(Entries);
	if (Entries.Num() == 0)
	{
		Errors.Add(TEXT("a function graph without an entry"));
		return nullptr;
	}
	Line = Entries[0]->FindPin(UEdGraphSchema_K2::PN_Then);
	Starts.Add(Entries[0]);
	return Entries[0];
}

void FTriaxisGraphWriter::Feed(UEdGraphPin* Pin, const FInput& Input)
{
	const UEdGraphSchema_K2* Schema = GetDefault<UEdGraphSchema_K2>();
	if (!Pin)
	{
		return;
	}
	if (Input.Pin)
	{
		if (!Schema->TryCreateConnection(Input.Pin, Pin))
		{
			Errors.Add(FString::Printf(TEXT("%s of %s does not fit %s of %s"), *Input.Pin->PinName.ToString(), *Input.Pin->GetOwningNode()->GetNodeTitle(ENodeTitleType::ListView).ToString(),
				*Pin->PinName.ToString(), *Pin->GetOwningNode()->GetNodeTitle(ENodeTitleType::ListView).ToString()));
		}
	}
	else if (Input.Object)
	{
		Schema->TrySetDefaultObject(*Pin, Input.Object);
	}
	else if (!Input.Value.IsEmpty())
	{
		Schema->TrySetDefaultValue(*Pin, Input.Value);
	}
}

void FTriaxisGraphWriter::Continue(UEdGraphNode* Node)
{
	UEdGraphPin* In = Node->FindPin(UEdGraphSchema_K2::PN_Execute);
	if (In && !Line)
	{
		Errors.Add(FString::Printf(TEXT("%s in %s would never run: the line ended before it"), *Node->GetNodeTitle(ENodeTitleType::ListView).ToString(), *Graph->GetName()));
	}
	if (In && Line)
	{
		GetDefault<UEdGraphSchema_K2>()->TryCreateConnection(Line, In);
		Line = Node->FindPin(UEdGraphSchema_K2::PN_Then);
	}
}

UEdGraphPin* FTriaxisGraphWriter::Call(UClass* Class, FName Function, const FArguments& Arguments, UEdGraphPin* Target)
{
	using namespace TriaxisArmoryGraphLocals;
	const UFunction* Found = Class ? Class->FindFunctionByName(Function) : nullptr;
	if (Class && !Found)
	{
		Errors.Add(FString::Printf(TEXT("%s has no function %s"), *Class->GetName(), *Function.ToString()));
		return nullptr;
	}
	UK2Node_CallFunction* Node = AddNode<UK2Node_CallFunction>(Graph, [&](UK2Node_CallFunction* New)
	{
		if (Found)
		{
			New->SetFromFunction(Found);
		}
		else
		{
			New->FunctionReference.SetSelfMember(Function);
		}
	});
	if (Target)
	{
		Feed(Node->FindPin(UEdGraphSchema_K2::PN_Self), Target);
	}
	for (const TPair<FName, FInput>& Argument : Arguments)
	{
		UEdGraphPin* Pin = Node->FindPin(Argument.Key, EGPD_Input);
		if (!Pin)
		{
			Errors.Add(FString::Printf(TEXT("%s has no input %s"), *Function.ToString(), *Argument.Key.ToString()));
			continue;
		}
		Feed(Pin, Argument.Value);
	}
	Continue(Node);
	if (UEdGraphPin* Result = Node->GetReturnValuePin())
	{
		return Result;
	}
	for (UEdGraphPin* Pin : Node->Pins)   // a pure function whose result is an out parameter
	{
		if (Pin->Direction == EGPD_Output && Pin->PinType.PinCategory != UEdGraphSchema_K2::PC_Exec)
		{
			return Pin;
		}
	}
	return nullptr;
}

UEdGraphPin* FTriaxisGraphWriter::Get(FName Variable)
{
	using namespace TriaxisArmoryGraphLocals;
	UK2Node_VariableGet* Node = AddNode<UK2Node_VariableGet>(Graph, [&](UK2Node_VariableGet* New) { New->VariableReference.SetSelfMember(Variable); });
	UEdGraphPin* Pin = Node->GetValuePin();
	if (!Pin)
	{
		Errors.Add(FString::Printf(TEXT("no variable %s"), *Variable.ToString()));
	}
	return Pin;
}

UEdGraphPin* FTriaxisGraphWriter::Get(UClass* Class, FName Property, UEdGraphPin* Target)
{
	using namespace TriaxisArmoryGraphLocals;
	const FProperty* Found = FindFProperty<FProperty>(Class, Property);
	if (!Found)
	{
		Errors.Add(FString::Printf(TEXT("%s has no property %s"), *Class->GetName(), *Property.ToString()));
		return nullptr;
	}
	UK2Node_VariableGet* Node = AddNode<UK2Node_VariableGet>(Graph, [&](UK2Node_VariableGet* New) { New->SetFromProperty(Found, false, Class); });
	Feed(Node->FindPin(UEdGraphSchema_K2::PN_Self), Target);
	return Node->GetValuePin();
}

void FTriaxisGraphWriter::Set(FName Variable, const FInput& Value)
{
	using namespace TriaxisArmoryGraphLocals;
	UK2Node_VariableSet* Node = AddNode<UK2Node_VariableSet>(Graph, [&](UK2Node_VariableSet* New) { New->VariableReference.SetSelfMember(Variable); });
	UEdGraphPin* Pin = Node->FindPin(Variable, EGPD_Input);
	if (!Pin)
	{
		Errors.Add(FString::Printf(TEXT("no variable %s to set"), *Variable.ToString()));
		return;
	}
	Feed(Pin, Value);
	Continue(Node);
}

void FTriaxisGraphWriter::If(UEdGraphPin* Condition, TFunctionRef<void()> Then, TFunctionRef<void()> Else)
{
	using namespace TriaxisArmoryGraphLocals;
	UK2Node_IfThenElse* Node = AddNode<UK2Node_IfThenElse>(Graph, [](UK2Node_IfThenElse*) {});
	Feed(Node->GetConditionPin(), Condition);
	Continue(Node);
	Line = Node->GetThenPin();
	Then();
	Line = Node->GetElsePin();
	Else();
	Line = nullptr;
}

void FTriaxisGraphWriter::Cast(UClass* Class, UEdGraphPin* Object, TFunctionRef<void(UEdGraphPin*)> Then, TFunctionRef<void()> Else)
{
	using namespace TriaxisArmoryGraphLocals;
	UK2Node_DynamicCast* Node = AddNode<UK2Node_DynamicCast>(Graph, [&](UK2Node_DynamicCast* New)
	{
		New->TargetType = Class;
		New->SetPurity(false);
	});
	Feed(Node->GetCastSourcePin(), Object);
	Continue(Node);
	Line = Node->GetValidCastPin();
	Then(Node->GetCastResultPin());
	Line = Node->GetInvalidCastPin();
	Else();
	Line = nullptr;
}

UEdGraphPin* FTriaxisGraphWriter::As(UClass* Class, UEdGraphPin* Object)
{
	using namespace TriaxisArmoryGraphLocals;
	const UClass* From = Object ? ::Cast<UClass>(Object->PinType.PinSubCategoryObject.Get()) : nullptr;
	if (From && From->IsChildOf(Class))
	{
		return Object;   // it is one already
	}
	UK2Node_DynamicCast* Node = AddNode<UK2Node_DynamicCast>(Graph, [&](UK2Node_DynamicCast* New)
	{
		New->TargetType = Class;
		New->SetPurity(true);
	});
	Feed(Node->GetCastSourcePin(), Object);
	return Node->GetCastResultPin();
}

void FTriaxisGraphWriter::ForEach(UEdGraphPin* Array, TFunctionRef<void(UEdGraphPin*)> Body)
{
	using namespace TriaxisArmoryGraphLocals;
	UBlueprint* Macros = LoadObject<UBlueprint>(nullptr, TEXT("/Engine/EditorBlueprintResources/StandardMacros.StandardMacros"));
	UEdGraph* Macro = nullptr;
	if (Macros)
	{
		for (UEdGraph* Entry : Macros->MacroGraphs)
		{
			Macro = Entry && Entry->GetFName() == TEXT("ForEachLoop") ? Entry : Macro;
		}
	}
	if (!Macro)
	{
		Errors.Add(TEXT("the engine's For Each Loop is missing"));
		return;
	}
	UK2Node_MacroInstance* Node = AddNode<UK2Node_MacroInstance>(Graph, [&](UK2Node_MacroInstance* New) { New->SetMacroGraph(Macro); });
	UEdGraphPin* In = Node->FindPin(TEXT("Exec"), EGPD_Input);
	if (Line && In)
	{
		GetDefault<UEdGraphSchema_K2>()->TryCreateConnection(Line, In);
	}
	Feed(Node->FindPin(TEXT("Array"), EGPD_Input), Array);
	Line = Node->FindPin(TEXT("LoopBody"), EGPD_Output);
	Body(Node->FindPin(TEXT("Array Element"), EGPD_Output));
	Line = Node->FindPin(TEXT("Completed"), EGPD_Output);
}

void FTriaxisGraphWriter::Return(FName Output, const FInput& Value)
{
	TArray<UK2Node_FunctionResult*> Results;
	Graph->GetNodesOfClass(Results);
	if (Results.Num() == 0 || !Line)
	{
		Errors.Add(TEXT("a function without an output returns a value"));
		return;
	}
	GetDefault<UEdGraphSchema_K2>()->TryCreateConnection(Line, Results[0]->GetExecPin());
	Feed(Results[0]->FindPin(Output, EGPD_Input), Value);
	Line = nullptr;
}

void FTriaxisGraphWriter::Comment(const FString& Text)
{
	if (Starts.Num() > 0)
	{
		Comments.Emplace(Starts.Last(), Text);
	}
}

int32 FTriaxisGraphWriter::InputDepth(UEdGraphNode* Node, const TSet<UEdGraphNode*>& Placed) const
{
	int32 Depth = 0;
	for (const UEdGraphPin* Pin : Node->Pins)
	{
		if (Pin->Direction != EGPD_Input || Pin->PinType.PinCategory == UEdGraphSchema_K2::PC_Exec)
		{
			continue;
		}
		for (const UEdGraphPin* From : Pin->LinkedTo)
		{
			UEdGraphNode* Source = From->GetOwningNode();
			if (!TriaxisArmoryGraphLocals::HasLine(Source) && !Placed.Contains(Source))
			{
				Depth = FMath::Max(Depth, 1 + InputDepth(Source, Placed));
			}
		}
	}
	return Depth;
}

FTriaxisGraphWriter::FBox2 FTriaxisGraphWriter::PlaceInputs(UEdGraphNode* Node, int32 X, int32 Y, TSet<UEdGraphNode*>& Placed)
{
	using namespace TriaxisArmoryGraphLocals;
	FBox2 Box;
	Box.Right = X;
	Box.Bottom = Y;
	for (const UEdGraphPin* Pin : Node->Pins)
	{
		if (Pin->Direction != EGPD_Input || Pin->PinType.PinCategory == UEdGraphSchema_K2::PC_Exec)
		{
			continue;
		}
		for (const UEdGraphPin* From : Pin->LinkedTo)
		{
			UEdGraphNode* Source = From->GetOwningNode();
			if (HasLine(Source) || Placed.Contains(Source))
			{
				continue;
			}
			Placed.Add(Source);
			Source->NodePosX = X - NodeWidth;
			Source->NodePosY = Box.Bottom;
			const int32 Own = Box.Bottom + HeightOf(Source) + RowGap;
			const FBox2 Inner = PlaceInputs(Source, X - NodeWidth, Box.Bottom, Placed);
			Box.Bottom = FMath::Max(Own, Inner.Bottom);
		}
	}
	return Box;
}

FTriaxisGraphWriter::FBox2 FTriaxisGraphWriter::PlaceLine(UEdGraphNode* Node, int32 X, int32 Y, TSet<UEdGraphNode*>& Placed)
{
	using namespace TriaxisArmoryGraphLocals;
	FBox2 Box;
	Box.Right = X;
	Box.Bottom = Y;
	if (!Node || Placed.Contains(Node))
	{
		return Box;
	}
	Placed.Add(Node);
	const int32 At = X + InputDepth(Node, Placed) * NodeWidth;
	Node->NodePosX = At;
	Node->NodePosY = Y;
	const FBox2 Inputs = PlaceInputs(Node, At, Y + 120, Placed);
	Box.Right = At + NodeWidth;
	Box.Bottom = FMath::Max(Y + HeightOf(Node) + RowGap, Inputs.Bottom);
	int32 NextY = Y;
	for (const UEdGraphPin* Pin : Node->Pins)
	{
		if (Pin->Direction != EGPD_Output || Pin->PinType.PinCategory != UEdGraphSchema_K2::PC_Exec || Pin->LinkedTo.Num() == 0)
		{
			continue;
		}
		const FBox2 Next = PlaceLine(Pin->LinkedTo[0]->GetOwningNode(), At + NodeWidth + 60, NextY, Placed);
		Box.Right = FMath::Max(Box.Right, Next.Right);
		Box.Bottom = FMath::Max(Box.Bottom, Next.Bottom);
		NextY = FMath::Max(NextY, Next.Bottom + RowGap);
	}
	return Box;
}

void FTriaxisGraphWriter::Layout()
{
	using namespace TriaxisArmoryGraphLocals;
	TSet<UEdGraphNode*> Placed;
	int32 Y = 0;
	for (UEdGraphNode* Start : Starts)
	{
		const TSet<UEdGraphNode*> Before = Placed;
		const FBox2 Box = PlaceLine(Start, 0, Y, Placed);
		const TPair<UEdGraphNode*, FString>* Text = Comments.FindByPredicate([Start](const TPair<UEdGraphNode*, FString>& Entry) { return Entry.Key == Start; });
		if (Text)
		{
			UEdGraphNode_Comment* Note = NewObject<UEdGraphNode_Comment>(Graph);
			Graph->AddNode(Note, false, false);
			Note->CreateNewGuid();
			Note->NodeComment = Text->Value;
			Note->NodePosX = -60;
			Note->NodePosY = Y - 90;
			Note->NodeWidth = Box.Right + 120;
			Note->NodeHeight = Box.Bottom - Y + 110;
			Note->CommentColor = FLinearColor(0.02f, 0.02f, 0.02f);
			Note->bCommentBubbleVisible_InDetailsPanel = false;
		}
		Y = Box.Bottom + 200;
	}
}
