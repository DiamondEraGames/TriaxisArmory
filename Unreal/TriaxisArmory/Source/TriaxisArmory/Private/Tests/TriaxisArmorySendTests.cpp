// Copyright Diamond Era Games. Licensed under the GNU General Public License v3.0 or later (see LICENSE).

#include "TriaxisArmoryBlueprint.h"
#include "TriaxisArmoryBridge.h"
#include "TriaxisArmoryParts.h"
#include "TriaxisArmorySend.h"
#include "TriaxisArmoryTransfer.h"
#include "AssetToolsModule.h"
#include "Camera/CameraComponent.h"
#include "Components/SceneComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/Blueprint.h"
#include "HAL/PlatformMisc.h"
#include "EdGraph/EdGraph.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Framework/Application/SlateApplication.h"
#include "GraphEditor.h"
#include "ImageCore.h"
#include "ImageUtils.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "RenderingThread.h"
#include "Slate/WidgetRenderer.h"
#include "TextureResource.h"
#include "Widgets/Layout/SBox.h"

#if WITH_DEV_AUTOMATION_TESTS

#define TRIAXIS_SEND_TEST_FLAGS (EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace TriaxisArmorySendTests
{
	/** Content under this folder stays in memory: the checks can run in any project and leave nothing behind. */
	bool IsKept(const FString& Folder)
	{
		return !Folder.StartsWith(TEXT("/Game/TriaxisArmoryTest"));
	}

	void Print(FAutomationTestBase& Test, UBlueprint* Blueprint)
	{
		const FTriaxisArmoryParts Parts(Blueprint);
		for (const FTriaxisComponent& Entry : Parts.All())
		{
			const UObject* Mesh = TriaxisArmoryBlueprint::MeshOf(Entry.Template);
			Test.AddInfo(FString::Printf(TEXT("%-28s %-24s on %s.%s  %s  at %s  %s"), *Entry.Name.ToString(), *Entry.Template->GetClass()->GetName(), *Entry.Parent.ToString(), *Entry.Socket.ToString(),
				*TriaxisArmoryRole::Of(Entry.Template).ToString(), *Parts.PlaceOf(Entry.Name).ToHumanReadableString().Replace(TEXT("\n"), TEXT(" ")), Mesh ? *Mesh->GetName() : TEXT("")));
		}
	}
}

namespace TriaxisArmorySendTests
{
	/** Draws a widget into a .png (needs a renderer). */
	bool Draw(const TSharedRef<SWidget>& Widget, FVector2D Size, float Scale, int32 Passes, const FString& Png)
	{
		if (!FSlateApplication::IsInitialized() || !FApp::CanEverRender())
		{
			return false;
		}
		FWidgetRenderer Renderer(true, false);
		UTextureRenderTarget2D* Target = FWidgetRenderer::CreateTargetFor(Size * Scale, TF_Bilinear, false);
		for (int32 Pass = 0; Pass < Passes; ++Pass)
		{
			Renderer.DrawWidget(Target, Widget, Scale, Size * Scale, 0.1f);
			FSlateApplication::Get().Tick();
			FlushRenderingCommands();
		}
		TArray<FColor> Pixels;
		FTextureRenderTargetResource* Resource = Target->GameThread_GetRenderTargetResource();
		if (!Resource || !Resource->ReadPixels(Pixels) || Pixels.Num() != int32(Target->SizeX * Target->SizeY))
		{
			return false;
		}
		FImage Image;
		Image.Init(Target->SizeX, Target->SizeY, ERawImageFormat::BGRA8, EGammaSpace::sRGB);
		FMemory::Memcpy(Image.RawData.GetData(), Pixels.GetData(), Pixels.Num() * sizeof(FColor));
		for (FColor& Pixel : Image.AsBGRA8())
		{
			Pixel.A = 255;
		}
		return FImageUtils::SaveImageByExtension(*Png, Image);
	}
}

/**
 * Developer check (-WithRHI): draws the Add Weapons to a Character window for "source;character;file.png" in
 * $TRIAXIS_WINDOW, and every graph of the Blueprint in "blueprint;folder" in $TRIAXIS_GRAPHS.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTriaxisArmoryPicturesTest, "TriaxisArmory.Send.Pictures", TRIAXIS_SEND_TEST_FLAGS)
bool FTriaxisArmoryPicturesTest::RunTest(const FString& Parameters)
{
	TArray<FString> Jobs;
	FPlatformMisc::GetEnvironmentVariable(TEXT("TRIAXIS_WINDOW")).ParseIntoArray(Jobs, TEXT("|"));
	for (const FString& Job : Jobs)
	{
		TArray<FString> Words;
		Job.ParseIntoArray(Words, TEXT(";"), false);
		if (Words.Num() == 3)
		{
			UBlueprint* Source = Words[0].IsEmpty() ? nullptr : LoadObject<UBlueprint>(nullptr, *Words[0]);
			UBlueprint* Target = Words[1].IsEmpty() ? nullptr : LoadObject<UBlueprint>(nullptr, *Words[1]);
			TestTrue(Words[2], TriaxisArmorySendTests::Draw(TriaxisArmoryTransfer::MakeContent(Source, Target, FSimpleDelegate()), FVector2D(560.0, 440.0), 2.0f, 12, Words[2]));
		}
	}
	TArray<FString> Words;
	FPlatformMisc::GetEnvironmentVariable(TEXT("TRIAXIS_GRAPHS")).ParseIntoArray(Words, TEXT(";"));
	UBlueprint* Blueprint = Words.Num() == 2 ? LoadObject<UBlueprint>(nullptr, *Words[0]) : nullptr;
	if (Blueprint)
	{
		TArray<UEdGraph*> Graphs;
		Blueprint->GetAllGraphs(Graphs);
		for (UEdGraph* Graph : Graphs)
		{
			const TSharedRef<SGraphEditor> Editor = SNew(SGraphEditor).GraphToEdit(Graph).IsEditable(false);
			Editor->ZoomToFit(false);
			TestTrue(Graph->GetName(), TriaxisArmorySendTests::Draw(Editor, FVector2D(2400.0, 1200.0), 1.0f, 10, Words[1] / Graph->GetName() + TEXT(".png")));
		}
	}
	return true;
}

/** Developer check: lists the components of the Blueprints in $TRIAXIS_LIST. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTriaxisArmoryListTest, "TriaxisArmory.Send.List", TRIAXIS_SEND_TEST_FLAGS)
bool FTriaxisArmoryListTest::RunTest(const FString& Parameters)
{
	TArray<FString> Paths;
	FPlatformMisc::GetEnvironmentVariable(TEXT("TRIAXIS_LIST")).ParseIntoArray(Paths, TEXT(";"));
	for (const FString& Path : Paths)
	{
		if (UBlueprint* Blueprint = LoadObject<UBlueprint>(nullptr, *Path))
		{
			TriaxisArmorySendTests::Print(*this, Blueprint);
			for (const FTriaxisComponent& Entry : FTriaxisArmoryParts(Blueprint).All())
			{
				if (const UCameraComponent* Camera = Cast<UCameraComponent>(Entry.Template))
				{
					AddInfo(FString::Printf(TEXT("%s: fov %.1f, gun fov %.1f (%d), gun scale %.2f (%d), control %d"), *Entry.Name.ToString(), Camera->FieldOfView, Camera->FirstPersonFieldOfView,
						Camera->bEnableFirstPersonFieldOfView, Camera->FirstPersonScale, Camera->bEnableFirstPersonScale, Camera->bUsePawnControlRotation));
				}
				if (const USkeletalMeshComponent* Mesh = Cast<USkeletalMeshComponent>(Entry.Template))
				{
					AddInfo(FString::Printf(TEXT("%s: only owner %d, owner no %d, first person %d, visible %d, anim %s"), *Entry.Name.ToString(), Mesh->bOnlyOwnerSee, Mesh->bOwnerNoSee,
						int32(Mesh->FirstPersonPrimitiveType), Mesh->GetVisibleFlag(), *GetNameSafe(Mesh->AnimClass)));
				}
			}
		}
	}
	return true;
}

/**
 * Developer check: "source;character;copy[;holder[;+remove]]" in $TRIAXIS_TRANSFER ('|' between several): copies the
 * character's Blueprint to the path copy (when it is not there yet) and adds the source's weapons to the copy.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTriaxisArmoryTransferFolderTest, "TriaxisArmory.Send.TransferTo", TRIAXIS_SEND_TEST_FLAGS)
bool FTriaxisArmoryTransferFolderTest::RunTest(const FString& Parameters)
{
	TArray<FString> Jobs;
	FPlatformMisc::GetEnvironmentVariable(TEXT("TRIAXIS_TRANSFER")).ParseIntoArray(Jobs, TEXT("|"));
	for (const FString& Job : Jobs)
	{
		TArray<FString> Words;
		Job.ParseIntoArray(Words, TEXT(";"));
		if (Words.Num() < 3)
		{
			continue;
		}
		UBlueprint* Source = LoadObject<UBlueprint>(nullptr, *Words[0]);
		UBlueprint* Target = LoadObject<UBlueprint>(nullptr, *Words[2], nullptr, LOAD_NoWarn | LOAD_Quiet);
		if (!Target)
		{
			Target = Cast<UBlueprint>(FModuleManager::LoadModuleChecked<FAssetToolsModule>(TEXT("AssetTools")).Get().DuplicateAsset(
				FPaths::GetBaseFilename(Words[2]), FPaths::GetPath(Words[2]), LoadObject<UBlueprint>(nullptr, *Words[1])));
		}
		FTriaxisTransferPlan Plan = TriaxisArmoryTransfer::Plan(Source, Target);
		AddInfo(FString::Printf(TEXT("---- %s -> %s  %s"), *GetNameSafe(Source), *GetNameSafe(Target), *Plan.Problem));
		for (const FTriaxisHolder& Holder : Plan.Holders)
		{
			AddInfo(FString::Printf(TEXT("%s %s"), Holder == Plan.Options.Holder ? TEXT("*") : TEXT(" "), *TriaxisArmoryTransfer::LabelOf(Holder).ToString()));
		}
		if (Words.Num() > 3 && Plan.Holders.IsValidIndex(FCString::Atoi(*Words[3])))
		{
			Plan.Options.Holder = Plan.Holders[FCString::Atoi(*Words[3])];
		}
		for (const FText& Line : TriaxisArmoryTransfer::Describe(Plan, Plan.Options))
		{
			AddInfo(Line.ToString());
		}
		FTriaxisTransferResult Done = TriaxisArmoryTransfer::Apply(Plan.Options);
		if (Words.Num() > 4)
		{
			AddInfo(Done.Summary);
			Done = TriaxisArmoryTransfer::Remove(Target);
		}
		AddInfo(Done.Summary);
		for (const FString& Message : Done.Messages)
		{
			AddInfo(Message);
		}
		if (TestTrue(TEXT("done"), Done.bOk))
		{
			TriaxisArmorySendTests::Print(*this, Target);
			if (TriaxisArmorySendTests::IsKept(Words[2]))
			{
				TriaxisArmoryBlueprint::Save({ Target->GetPackage() });
			}
		}
	}
	return true;
}

/** Developer check: builds the send in $TRIAXIS_SEND and lists the Blueprint. Passes when the variable is not set. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTriaxisArmorySendFolderTest, "TriaxisArmory.Send.Folder", TRIAXIS_SEND_TEST_FLAGS)
bool FTriaxisArmorySendFolderTest::RunTest(const FString& Parameters)
{
	TArray<FString> Folders;
	FPlatformMisc::GetEnvironmentVariable(TEXT("TRIAXIS_SEND")).ParseIntoArray(Folders, TEXT(";"));
	for (const FString& Folder : Folders)
	{
		const double Start = FPlatformTime::Seconds();
		FTriaxisSend Send;
		FString Error;
		const bool bSave = TriaxisArmorySend::Load(Folder, Send, Error) && TriaxisArmorySendTests::IsKept(Send.Folder);
		const FTriaxisBuildResult Built = TriaxisArmoryBlueprint::Build(Folder, bSave, false);
		AddInfo(FString::Printf(TEXT("%s (%.1f s)"), *Built.Summary, FPlatformTime::Seconds() - Start));
		for (const FString& Message : Built.Messages)
		{
			AddInfo(Message);
		}
		if (TestTrue(TEXT("built"), Built.bOk))
		{
			TriaxisArmorySendTests::Print(*this, Built.Blueprint);
		}
	}
	return true;
}

#endif
