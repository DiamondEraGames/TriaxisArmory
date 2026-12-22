// Copyright Diamond Era Games. Licensed under the GNU General Public License v3.0 or later (see LICENSE).

#pragma once

#include "CoreMinimal.h"
#include "EdGraph/EdGraph.h"
#include "EdGraph/EdGraphPin.h"

class UBlueprint;
class UEdGraphNode;
class UK2Node;

/**
 * Writes Blueprint nodes the way code is written: Call, Get, Set, If and ForEach return the pins they make, and the
 * execution line runs from one to the next. Layout() then places everything left to right, so the graph reads well in the
 * Blueprint editor.
 */
class FTriaxisGraphWriter
{
public:
	/** An input: another node's output pin, or a value typed into the pin. */
	struct FInput
	{
		FInput(UEdGraphPin* InPin) : Pin(InPin) {}
		FInput(const TCHAR* InValue) : Value(InValue) {}
		FInput(const FString& InValue) : Value(InValue) {}
		FInput(UClass* InClass) : Object(InClass) {}
		UEdGraphPin* Pin = nullptr;
		FString Value;
		UObject* Object = nullptr;
	};
	using FArguments = TArray<TPair<FName, FInput>>;

	FTriaxisGraphWriter(UBlueprint* InBlueprint, UEdGraph* InGraph) : Blueprint(InBlueprint), Graph(InGraph) {}

	/** Starts at an event of the Blueprint's parent class ("ReceiveBeginPlay"); returns its node. */
	UK2Node* Event(FName Name);
	/** Starts at the function graph's entry; returns its node. */
	UK2Node* FunctionEntry();

	/** Calls Function of Class (or of this Blueprint when Class is null) on Target. Returns its result pin, if it has one. */
	UEdGraphPin* Call(UClass* Class, FName Function, const FArguments& Arguments = {}, UEdGraphPin* Target = nullptr);
	/** The value of this Blueprint's variable, or of a property of the object Target points to. */
	UEdGraphPin* Get(FName Variable);
	UEdGraphPin* Get(UClass* Class, FName Property, UEdGraphPin* Target);
	void Set(FName Variable, const FInput& Value);

	/** Runs Then where Condition holds, else Else; what follows runs after neither (the line ends here). */
	void If(UEdGraphPin* Condition, TFunctionRef<void()> Then, TFunctionRef<void()> Else = []() {});
	/** Runs Then, with the object as Class, when it is one, else Else. */
	void Cast(UClass* Class, UEdGraphPin* Object, TFunctionRef<void(UEdGraphPin*)> Then, TFunctionRef<void()> Else = []() {});
	/** The object as Class, or None when it is not one (no execution line). */
	UEdGraphPin* As(UClass* Class, UEdGraphPin* Object);
	/** Runs Body for every element; what follows runs when all are done. */
	void ForEach(UEdGraphPin* Array, TFunctionRef<void(UEdGraphPin*)> Body);
	/** Ends the function with a value. */
	void Return(FName Output, const FInput& Value);

	/** A comment box around everything written so far that no other box holds. */
	void Comment(const FString& Text);

	/** Places the nodes of the graph. */
	void Layout();

	const TArray<FString>& GetErrors() const { return Errors; }

private:
	struct FBox2
	{
		int32 Right = 0;
		int32 Bottom = 0;
	};
	void Feed(UEdGraphPin* Pin, const FInput& Input);
	void Continue(UEdGraphNode* Node);
	FBox2 PlaceLine(UEdGraphNode* Node, int32 X, int32 Y, TSet<UEdGraphNode*>& Placed);
	FBox2 PlaceInputs(UEdGraphNode* Node, int32 X, int32 Y, TSet<UEdGraphNode*>& Placed);
	int32 InputDepth(UEdGraphNode* Node, const TSet<UEdGraphNode*>& Placed) const;

	UBlueprint* Blueprint;
	UEdGraph* Graph;
	/** The execution output the next node hangs on. */
	UEdGraphPin* Line = nullptr;
	TArray<UEdGraphNode*> Starts;
	TArray<TPair<UEdGraphNode*, FString>> Comments;
	TArray<FString> Errors;
};
