// Copyright Diamond Era Games. Licensed under the GNU General Public License v3.0 or later (see LICENSE).

/**
 * TriaxisArmory tests (Session Frontend or -ExecCmds="Automation RunTests TriaxisArmory"):
 *  - TriaxisArmory.Format    Unreal <-> Blender mapping of points and bone frames (a bone's X runs along Blender's bone Y),
 *                               .ckmesh version 2 (skeleton + skin weights) written and read back exactly
 *  - TriaxisArmory.Export    the export folder of engine meshes:
 *                               manifest, meshes, skeleton and weights, sockets, textures by kind, glass companions
 *  - TriaxisArmory.Blender   the whole flow through a headless Blender with the real add-on (skipped without Blender):
 *                               weapons into a new .blend, then each attachment kind into the same file; the add-on's self
 *                               check on the saved file (one action per weapon without keyframes, one weapon shown, every
 *                               attachment on its side of every weapon, textures loaded, Unhide All)
 *  - TriaxisArmory.Menus     Content Browser right-click on a mesh > TriaxisArmory with its nine entries; with a renderer
 *                               (-WithRHI) the submenu is drawn to Saved/TriaxisArmory/Menu_TriaxisArmory.png
 *  - TriaxisArmory.Edge.*     edge cases of the Unreal side: same names in two folders, UV channels / colors /
 *                               build scale, every texture source format, 16-bit and float color maps, excluded texture
 *                               parameters, companions in another folder, mixed selections, 200 meshes, skin weights,
 *                               clean-up of cancelled exports, unicode and network-share paths, two imports into one
 *                               .blend, a Blender that quits without a result
 */

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "ContentBrowserMenuContexts.h"
#include "Dom/JsonObject.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "ImageUtils.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "Misc/DateTime.h"
#include "Slate/WidgetRenderer.h"
#include "Rendering/SlateRenderer.h"
#include "Styling/AppStyle.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/SBoxPanel.h"
#include "Styling/SlateStyleRegistry.h"
#include "ToolMenus.h"
#include "TriaxisArmoryBridge.h"
#include "TriaxisArmoryExporter.h"
#include "TriaxisArmoryMenus.h"
#include "TriaxisArmoryMeshFile.h"
#include "TriaxisArmorySettings.h"
#include "TriaxisArmoryStyle.h"
#include "Engine/TextureRenderTarget2D.h"
#include "TextureResource.h"
#include "ImageCore.h"
#include "Misc/App.h"
#include "Misc/PackageName.h"
#include "Misc/ScopeExit.h"
#include "RenderingThread.h"

#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Engine/Texture2D.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionTextureSampleParameter2D.h"
#include "MeshDescription.h"
#include "StaticMeshAttributes.h"
#include "UObject/ObjectRedirector.h"
#include "UObject/Package.h"
#include "Misc/OutputDevice.h"
#include "Misc/ScopeLock.h"
#include "Math/Float16.h"

#define TRIAXIS_TEST_FLAGS (EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace TriaxisArmoryTestLocals
{
	FString TestRoot()
	{
		return FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("TriaxisArmory"), TEXT("Test")));
	}

	TSharedPtr<FJsonObject> LoadJson(const FString& Path)
	{
		FString Text;
		if (!FFileHelper::LoadFileToString(Text, *Path))
		{
			return nullptr;
		}
		TSharedPtr<FJsonObject> Object;
		FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Object);
		return Object;
	}

	template <typename T>
	T* LoadOptional(const TCHAR* Path)
	{
		return FPackageName::DoesPackageExist(FPackageName::ObjectPathToPackageName(FString(Path))) ? LoadObject<T>(nullptr, Path) : nullptr;
	}

	/** Engine meshes (every Unreal install has them) as weapons and attachments. */
	struct FTestAssets
	{
		TArray<UObject*> Weapons;
		TMap<ETriaxisArmoryCategory, TArray<UObject*>> Attachments;
	};

	FTestAssets Gather()
	{
		FTestAssets Assets;
		{
			if (UObject* Skeletal = LoadOptional<USkeletalMesh>(TEXT("/Engine/EngineMeshes/SkeletalCube.SkeletalCube")))
			{
				Assets.Weapons.Add(Skeletal);
			}
			if (UObject* Cone = LoadOptional<UStaticMesh>(TEXT("/Engine/BasicShapes/Cone.Cone")))
			{
				Assets.Weapons.Add(Cone);
			}
			if (UObject* Sphere = LoadOptional<UStaticMesh>(TEXT("/Engine/BasicShapes/Sphere.Sphere")))
			{
				Assets.Attachments.FindOrAdd(ETriaxisArmoryCategory::Scopes).Add(Sphere);
			}
		}
		if (UObject* Cylinder = LoadOptional<UStaticMesh>(TEXT("/Engine/BasicShapes/Cylinder.Cylinder")))
		{
			Assets.Attachments.FindOrAdd(ETriaxisArmoryCategory::Stocks).Add(Cylinder);   // a stand-in stock
		}
		return Assets;
	}

	FVector3f Column(const double M[16], int32 Col)
	{
		return FVector3f(float(M[0 * 4 + Col]), float(M[1 * 4 + Col]), float(M[2 * 4 + Col]));
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTriaxisArmoryFormatTest, "TriaxisArmory.Format", TRIAXIS_TEST_FLAGS)
bool FTriaxisArmoryFormatTest::RunTest(const FString& Parameters)
{
	using namespace TriaxisArmoryTestLocals;
	// Points: Unreal cm -> Blender m with Y flipped.
	const FVector3f P = TriaxisArmoryMesh::ToBlenderPoint(FVector3f(10.0f, 20.0f, 30.0f));
	TestTrue(TEXT("point mapping"), P.Equals(FVector3f(0.1f, -0.2f, 0.3f), 1e-6f));

	// A bone with Unreal's identity frame at (10, 20, 30): Blender bone Y = Unreal X, bone Z = Unreal Z, bone X = mapped Y.
	double M[16];
	TriaxisArmoryMesh::BoneTransformToBlenderMatrix(FTransform(FQuat::Identity, FVector(10, 20, 30)), M);
	TestTrue(TEXT("bone head"), FVector3f(float(M[3]), float(M[7]), float(M[11])).Equals(FVector3f(0.1f, -0.2f, 0.3f), 1e-6f));
	TestTrue(TEXT("bone Y is Unreal X"), Column(M, 1).Equals(FVector3f(1, 0, 0), 1e-6f));
	TestTrue(TEXT("bone Z is Unreal Z"), Column(M, 2).Equals(FVector3f(0, 0, 1), 1e-6f));
	TestTrue(TEXT("bone X is Unreal Y mapped"), Column(M, 0).Equals(FVector3f(0, -1, 0), 1e-6f));
	// Yawed 90 degrees in Unreal (X onto Unreal +Y): the bone runs along Blender -Y.
	TriaxisArmoryMesh::BoneTransformToBlenderMatrix(FTransform(FRotator(0, 90, 0)), M);
	TestTrue(TEXT("yawed bone along Blender -Y"), Column(M, 1).Equals(FVector3f(0, -1, 0), 1e-5f));
	const FVector3f X = Column(M, 0), Y = Column(M, 1), Z = Column(M, 2);
	TestTrue(TEXT("bone frame right-handed"), FVector3f::DotProduct(FVector3f::CrossProduct(X, Y), Z) > 0.999f);

	// .ckmesh version 2 round trip.
	FTriaxisMeshData Data;
	Data.Positions = { FVector3f(0, 0, 0), FVector3f(1, 0, 0), FVector3f(0, 1, 0), FVector3f(0, 0, 1) };
	Data.FaceSizes = { 3, 3 };
	Data.CornerVerts = { 0, 1, 2, 0, 2, 3 };
	Data.FaceGroups = { 0, 0 };
	Data.Normals.Init(FVector3f(0, 0, 1), 6);
	Data.UVs.SetNum(1);
	Data.UVs[0].Init(FVector2f(0.25f, 0.75f), 6);
	Data.Groups.AddDefaulted();
	Data.Groups[0].SlotName = TEXT("Body");
	Data.Bones.SetNum(2);
	Data.Bones[0].Name = TEXT("root");
	Data.Bones[1].Name = TEXT("mag");
	Data.Bones[1].Parent = 0;
	Data.Bones[1].Matrix[3] = 0.25;
	Data.SkinCounts = { 1, 1, 2, 1 };
	Data.SkinBones = { 0, 0, 0, 1, 1 };
	Data.SkinWeights = { 1.0f, 1.0f, 0.4f, 0.6f, 1.0f };
	const FString Path = FPaths::Combine(TestRoot(), TEXT("format_v2.ckmesh"));
	IFileManager::Get().MakeDirectory(*FPaths::GetPath(Path), true);
	FString Error;
	TestTrue(TEXT("write v2"), TriaxisArmoryMesh::Write(Path, Data, Error));
	FTriaxisMeshData Back;
	TestTrue(FString::Printf(TEXT("read v2 (%s)"), *Error), TriaxisArmoryMesh::Read(Path, Back, Error));
	TestTrue(TEXT("skin kept"), Back.IsSkinned() && Back.SkinBones == Data.SkinBones && Back.SkinWeights == Data.SkinWeights && Back.SkinCounts == Data.SkinCounts);
	TestTrue(TEXT("bones kept"), Back.Bones.Num() == 2 && Back.Bones[1].Name == TEXT("mag") && Back.Bones[1].Parent == 0 && FMath::IsNearlyEqual(Back.Bones[1].Matrix[3], 0.25));
	TestTrue(TEXT("geometry kept"), Back.Positions == Data.Positions && Back.CornerVerts == Data.CornerVerts && Back.UVs[0] == Data.UVs[0]);
	Data.SkinBones[1] = 7;
	TestFalse(TEXT("an influence on a missing bone is refused"), TriaxisArmoryMesh::Write(Path, Data, Error));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTriaxisArmoryExportTest, "TriaxisArmory.Export", TRIAXIS_TEST_FLAGS)
bool FTriaxisArmoryExportTest::RunTest(const FString& Parameters)
{
	using namespace TriaxisArmoryTestLocals;
	const FTestAssets Assets = Gather();
	if (!TestTrue(TEXT("test meshes found"), Assets.Weapons.Num() > 0))
	{
		return false;
	}
	const FString Dir = FPaths::Combine(TestRoot(), TEXT("Export"), TEXT("Weapons"));
	IFileManager::Get().DeleteDirectory(*Dir, false, true);
	FTriaxisArmoryExportResult Result;
	const bool bOk = FTriaxisArmoryExporter::Export(Assets.Weapons, ETriaxisArmoryCategory::Weapons, Dir, FPaths::Combine(TestRoot(), TEXT("TextureCache")), Result, false);
	TestTrue(FString::Printf(TEXT("export ok (%s)"), *FString::Join(Result.Errors, TEXT("; "))), bOk && Result.Errors.Num() == 0);
	TestEqual(TEXT("every weapon exported"), Result.ItemNames.Num(), Assets.Weapons.Num());
	const TSharedPtr<FJsonObject> Manifest = LoadJson(FPaths::Combine(Dir, TEXT("manifest.json")));
	if (!TestTrue(TEXT("manifest written"), Manifest.IsValid()))
	{
		return false;
	}
	TestEqual(TEXT("category"), Manifest->GetStringField(TEXT("category")), FString(TEXT("weapons")));
	const TArray<TSharedPtr<FJsonValue>>& Items = Manifest->GetArrayField(TEXT("items"));
	for (const TSharedPtr<FJsonValue>& Value : Items)
	{
		const TSharedPtr<FJsonObject> Item = Value->AsObject();
		const FString Name = Item->GetStringField(TEXT("asset_name"));
		FTriaxisMeshData Mesh;
		FString Error;
		const bool bRead = TriaxisArmoryMesh::Read(FPaths::Combine(Dir, Item->GetStringField(TEXT("mesh_file"))), Mesh, Error);
		TestTrue(FString::Printf(TEXT("%s: mesh reads back (%s)"), *Name, *Error), bRead && Mesh.FaceSizes.Num() > 0);
		if (Item->GetStringField(TEXT("type")) == TEXT("skeletal"))
		{
			TestTrue(FString::Printf(TEXT("%s: skeleton and weights"), *Name), Mesh.IsSkinned() && Mesh.Bones.Num() > 0);
		}
		TestTrue(FString::Printf(TEXT("%s: materials listed"), *Name), Item->GetArrayField(TEXT("materials")).Num() == Mesh.Groups.Num());
		TestFalse(FString::Printf(TEXT("%s: source id"), *Name), Item->GetStringField(TEXT("source_id")).IsEmpty());
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTriaxisArmoryBlenderTest, "TriaxisArmory.Blender", TRIAXIS_TEST_FLAGS)
bool FTriaxisArmoryBlenderTest::RunTest(const FString& Parameters)
{
	using namespace TriaxisArmoryTestLocals;
	const FString Exe = GetDefault<UTriaxisArmorySettings>()->ResolveBlenderExecutable();
	if (Exe.IsEmpty())
	{
		AddWarning(TEXT("No Blender installed: the round trip is skipped."));
		return true;
	}
	const FTestAssets Assets = Gather();
	FTriaxisArmoryBridge& Bridge = FTriaxisArmoryBridge::Get();
	const FString BridgeDir = FPaths::Combine(TestRoot(), TEXT("Bridge"));
	IFileManager::Get().DeleteDirectory(*BridgeDir, false, true);
	Bridge.SetBridgeDirOverride(BridgeDir);
	ON_SCOPE_EXIT { Bridge.SetBridgeDirOverride(FString()); };
	const FString Blend = FPaths::Combine(TestRoot(), TEXT("Blend"), TEXT("TriaxisArmory_Test.blend"));
	IFileManager::Get().DeleteDirectory(*FPaths::GetPath(Blend), false, true);
	IFileManager::Get().MakeDirectory(*FPaths::GetPath(Blend), true);

	// Export, write the request, run a headless Blender on it and wait for its result (no window, no live Blender).
	auto Run = [&](const TArray<UObject*>& Meshes, ETriaxisArmoryCategory Category) -> bool
	{
		FTriaxisArmoryExportResult Export;
		FString RequestId;
		FString Message;
		if (!Bridge.ExportAndSend(Meshes, Category, Blend, ETriaxisArmoryDelivery::RequestOnly, false, Export, RequestId, Message))
		{
			AddError(FString::Printf(TEXT("%s: export failed: %s"), *TriaxisArmoryCategory::Id(Category), *Message));
			return false;
		}
		TSharedPtr<FJsonObject> Result;
		if (!Bridge.RunBackgroundAndWait(RequestId, Blend, 600.0, Result, Message))
		{
			AddError(FString::Printf(TEXT("%s: Blender: %s"), *TriaxisArmoryCategory::Id(Category), *Message));
			return false;
		}
		bool bOk = false;
		bool bSaved = false;
		Result->TryGetBoolField(TEXT("ok"), bOk);
		Result->TryGetBoolField(TEXT("saved"), bSaved);
		TestTrue(FString::Printf(TEXT("%s imported and saved: %s"), *TriaxisArmoryCategory::Id(Category), *Message), bOk && bSaved);
		return bOk;
	};

	if (!Run(Assets.Weapons, ETriaxisArmoryCategory::Weapons))
	{
		return false;
	}
	TestTrue(TEXT("the new .blend exists"), FPaths::FileExists(Blend));
	int32 NumAttachments = 0;
	for (const TPair<ETriaxisArmoryCategory, TArray<UObject*>>& Pair : Assets.Attachments)
	{
		Run(Pair.Value, Pair.Key);
		NumAttachments += Pair.Value.Num();
	}

	// The add-on's own check of the saved file.
	const FString Script = FPaths::Combine(Bridge.GetAddonDir(), TEXT("triaxis_armory_selftest.py"));
	const FString Report = FPaths::Combine(TestRoot(), TEXT("selftest_report.json"));
	IFileManager::Get().Delete(*Report);
	const FString Args = FString::Printf(TEXT("-b --factory-startup \"%s\" --python \"%s\" -- --report \"%s\""), *Blend, *Script, *Report);
	FProcHandle Handle = FPlatformProcess::CreateProc(*Exe, *Args, false, true, true, nullptr, 0, nullptr, nullptr, nullptr);
	if (!TestTrue(TEXT("self check started"), Handle.IsValid()))
	{
		return false;
	}
	const double Start = FPlatformTime::Seconds();
	while (FPlatformProcess::IsProcRunning(Handle) && FPlatformTime::Seconds() - Start < 300.0)
	{
		FPlatformProcess::Sleep(0.25f);
	}
	if (FPlatformProcess::IsProcRunning(Handle))
	{
		FPlatformProcess::TerminateProc(Handle, true);
	}
	FPlatformProcess::CloseProc(Handle);
	const TSharedPtr<FJsonObject> Check = LoadJson(Report);
	if (!TestTrue(TEXT("self check report"), Check.IsValid()))
	{
		return false;
	}
	for (const TSharedPtr<FJsonValue>& Problem : Check->GetArrayField(TEXT("problems")))
	{
		AddError(FString::Printf(TEXT("Blender self check: %s"), *Problem->AsString()));
	}
	TestEqual(TEXT("weapons in the file"), Check->GetArrayField(TEXT("weapons")).Num(), Assets.Weapons.Num());
	TestEqual(TEXT("attachments in the library"), Check->GetArrayField(TEXT("attachments")).Num(), NumAttachments);
	TestEqual(TEXT("one copy of each attachment per weapon"), int32(Check->GetNumberField(TEXT("copies_total"))), NumAttachments * Assets.Weapons.Num());
	AddInfo(FString::Printf(TEXT("Blender %s: %s"), *Check->GetStringField(TEXT("blender")), *Blend));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTriaxisArmoryDeliveryTest, "TriaxisArmory.Delivery", TRIAXIS_TEST_FLAGS)
bool FTriaxisArmoryDeliveryTest::RunTest(const FString& Parameters)
{
	using namespace TriaxisArmoryTestLocals;
	const FString Exe = GetDefault<UTriaxisArmorySettings>()->ResolveBlenderExecutable();
	if (Exe.IsEmpty())
	{
		AddWarning(TEXT("No Blender installed: skipped."));
		return true;
	}
	FTriaxisArmoryBridge& Bridge = FTriaxisArmoryBridge::Get();
	const FString BridgeDir = FPaths::Combine(TestRoot(), TEXT("DeliveryBridge"));
	IFileManager::Get().DeleteDirectory(*BridgeDir, false, true);
	Bridge.SetBridgeDirOverride(BridgeDir);
	ON_SCOPE_EXIT { Bridge.SetBridgeDirOverride(FString()); };
	const FString Blend = FPaths::Combine(TestRoot(), TEXT("Delivery"), TEXT("Live.blend"));

	// A Blender process that stands for one the user has open (windowless, idle; it never takes the request).
	uint32 Pid = 0;
	FProcHandle Handle = FPlatformProcess::CreateProc(*Exe, TEXT("-b --factory-startup --python-expr \"import time; time.sleep(60)\""), false, true, true, &Pid, 0, nullptr, nullptr, nullptr);
	if (!TestTrue(TEXT("stand-in Blender started"), Handle.IsValid() && Pid != 0))
	{
		return false;
	}
	ON_SCOPE_EXIT
	{
		FPlatformProcess::TerminateProc(Handle, true);
		FPlatformProcess::CloseProc(Handle);
	};
	auto Beat = [&](double Age, bool bBackground, const FString& File)
	{
		const TSharedRef<FJsonObject> Info = MakeShared<FJsonObject>();
		Info->SetNumberField(TEXT("pid"), Pid);
		Info->SetStringField(TEXT("file"), File);
		Info->SetNumberField(TEXT("time"), double(FDateTime::UtcNow().ToUnixTimestamp()) - Age);
		Info->SetBoolField(TEXT("background"), bBackground);
		FString Text;
		FJsonSerializer::Serialize(Info, TJsonWriterFactory<>::Create(&Text));
		FFileHelper::SaveStringToFile(Text, *FPaths::Combine(Bridge.GetBlendersDir(), FString::Printf(TEXT("%u.json"), Pid)));
	};
	Beat(0.0, false, Blend);
	TestEqual(TEXT("a Blender with the file open is found"), Bridge.FindLiveBlender(Blend), int32(Pid));
	TestEqual(TEXT("not for another file"), Bridge.FindLiveBlender(FPaths::Combine(TestRoot(), TEXT("Other.blend"))), 0);
	Beat(60.0, false, Blend);
	TestEqual(TEXT("a stale heartbeat is ignored"), Bridge.FindLiveBlender(Blend), 0);
	Beat(0.0, true, Blend);
	TestEqual(TEXT("a windowless Blender is ignored"), Bridge.FindLiveBlender(Blend), 0);
	Beat(0.0, false, Blend.ToUpper().Replace(TEXT("/"), TEXT("\\")));
	TestEqual(TEXT("paths compare like Windows does"), Bridge.FindLiveBlender(Blend), int32(Pid));

	UStaticMesh* Cone = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cone.Cone"));
	FTriaxisArmoryExportResult Export;
	FString RequestId;
	FString Message;
	const bool bSent = Bridge.ExportAndSend({ Cone }, ETriaxisArmoryCategory::Scopes, Blend, ETriaxisArmoryDelivery::Auto, false, Export, RequestId, Message);
	Bridge.ForgetPending(RequestId);
	TestTrue(FString::Printf(TEXT("sent to the open Blender: %s"), *Message), bSent && Message.Contains(TEXT("has Live.blend open")));
	const TSharedPtr<FJsonObject> Request = LoadJson(FPaths::Combine(Bridge.GetRequestsDir(), RequestId + TEXT(".json")));
	if (TestTrue(TEXT("request written"), Request.IsValid()))
	{
		TestEqual(TEXT("addressed to that Blender"), int32(Request->GetNumberField(TEXT("target_pid"))), int32(Pid));
		TestEqual(TEXT("category"), Request->GetStringField(TEXT("category")), FString(TEXT("scopes")));
		TestEqual(TEXT("answers into this bridge"), Request->GetStringField(TEXT("bridge_dir")), BridgeDir);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTriaxisArmoryMenusTest, "TriaxisArmory.Menus", TRIAXIS_TEST_FLAGS)
bool FTriaxisArmoryMenusTest::RunTest(const FString& Parameters)
{
	UToolMenus* Menus = UToolMenus::Get();
	if (!TestNotNull(TEXT("tool menus"), Menus))
	{
		return false;
	}
	// Registered on the Content Browser's asset context menu.
	UToolMenu* Registered = Menus->FindMenu(TriaxisArmoryMenus::AssetContextMenu);
	const FToolMenuSection* RegisteredSection = Registered ? Registered->FindSection(TriaxisArmoryMenus::SectionName) : nullptr;
	TestTrue(TEXT("section on ContentBrowser.AssetContextMenu"), RegisteredSection && RegisteredSection->FindEntry(TEXT("TriaxisArmoryDynamic")));

	// The same section on a menu of the test's own: generating the real context menu would also run every other plugin's
	// extensions on a hand-made context (PluginBrowser's crashes on one without its common class).
	const FName TestMenuName(TEXT("TriaxisArmory.Test.AssetContextMenu"));
	if (!Menus->IsMenuRegistered(TestMenuName))
	{
		UToolMenu* TestMenu = Menus->RegisterMenu(TestMenuName);
		TestMenu->AddSection(TEXT("GetAssetActions"));   // the real menu's first section, which ours goes after
		TriaxisArmoryMenus::AddSection(TestMenu);
	}
	UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	UContentBrowserAssetContextMenuContext* ContextObject = NewObject<UContentBrowserAssetContextMenuContext>();
	ContextObject->SelectedAssets.Add(FAssetData(Cube));
	FToolMenuContext Context(ContextObject);
	UToolMenu* Menu = Menus->GenerateMenu(TestMenuName, Context);
	if (!TestNotNull(TEXT("asset context menu"), Menu))
	{
		return false;
	}
	const FToolMenuSection* Section = Menu->FindSection(TriaxisArmoryMenus::SectionName);
	const FToolMenuEntry* Entry = Section ? Section->FindEntry(TriaxisArmoryMenus::SubMenuName) : nullptr;
	if (!TestNotNull(TEXT("TriaxisArmory submenu on a mesh"), Entry))
	{
		return false;
	}
	UToolMenu* SubMenu = Menus->GenerateSubMenu(Menu, TriaxisArmoryMenus::SubMenuName);
	if (!TestNotNull(TEXT("submenu generated"), SubMenu))
	{
		return false;
	}
	TArray<FString> Labels;
	for (const FToolMenuSection& SubSection : SubMenu->Sections)
	{
		for (const FToolMenuEntry& Item : SubSection.Blocks)
		{
			Labels.Add(Item.Label.Get().ToString());
		}
	}
	const TArray<FString> Expected = { TEXT("Export Weapons to Blender"), TEXT("Export Scopes to Blender"), TEXT("Export Lasers/Lights to Blender"),
		TEXT("Export Underbarrels to Blender"), TEXT("Export Stocks to Blender"), TEXT("Export Grips to Blender"), TEXT("Export Muzzles to Blender"),
		TEXT("Export Other to Blender"), TEXT("Settings...") };
	TestEqual(TEXT("submenu entries in order"), FString::Join(Labels, TEXT(" | ")), FString::Join(Expected, TEXT(" | ")));

	// Not on assets that are not meshes.
	UContentBrowserAssetContextMenuContext* OtherContext = NewObject<UContentBrowserAssetContextMenuContext>();
	OtherContext->SelectedAssets.Add(FAssetData(Cube->GetMaterial(0)));
	UToolMenu* OtherMenu = Menus->GenerateMenu(TestMenuName, FToolMenuContext(OtherContext));
	const FToolMenuSection* OtherSection = OtherMenu ? OtherMenu->FindSection(TriaxisArmoryMenus::SectionName) : nullptr;
	TestTrue(TEXT("no TriaxisArmory entry on a material"), !OtherSection || !OtherSection->FindEntry(TriaxisArmoryMenus::SubMenuName));

	// A picture of the submenu for the docs (needs a renderer: -WithRHI).
	if (FSlateApplication::IsInitialized() && FApp::CanEverRender() && GEngine)
	{
		// The menu on its own background, as it shows in the editor; drawn twice so the icons have loaded.
		// The right-click entry and, beside it, the submenu it opens.
		const TSharedRef<SWidget> Widget = SNew(SBorder)
			.BorderImage(FAppStyle::GetBrush("Brushes.Recessed"))
			.Padding(FMargin(12.0f))
			[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Top)
			[
				SNew(SBorder)
				.BorderImage(FAppStyle::GetBrush("Menu.Background"))
				.Padding(FMargin(2.0f, 4.0f))
				[
					Menus->GenerateWidget(Menu)
				]
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Top).Padding(FMargin(2.0f, 0.0f, 0.0f, 0.0f))
			[
				SNew(SBorder)
				.BorderImage(FAppStyle::GetBrush("Menu.Background"))
				.Padding(FMargin(2.0f, 4.0f))
				[
					Menus->GenerateWidget(SubMenu)
				]
			]
			];
		// Offscreen nothing draws the main window, so the menu's SVG icons are never rasterized: ask for them first.
		if (FSlateRenderer* SlateRenderer = FSlateApplication::Get().GetRenderer())
		{
			for (const TCHAR* Icon : { TEXT("ClassIcon.SkeletalMesh"), TEXT("ClassIcon.StaticMesh"), TEXT("Icons.Settings") })
			{
				if (const FSlateBrush* Brush = FAppStyle::GetBrush(Icon))
				{
					SlateRenderer->GetResourceHandle(*Brush, FVector2f(32.0f, 32.0f), 2.0f);
				}
			}
			if (const ISlateStyle* Style = FSlateStyleRegistry::FindSlateStyle(FTriaxisArmoryStyle::GetStyleSetName()))
			{
				TestNotNull(TEXT("TriaxisArmory icon brush"), Style->GetBrush(FTriaxisArmoryStyle::IconName));
			}
		}
		FWidgetRenderer Renderer(true, false);
		Widget->SlatePrepass(2.0f);
		const FVector2D Size = Widget->GetDesiredSize() + FVector2D(48.0, 4.0);
		if (Size.X > 4 && Size.Y > 4)
		{
			UTextureRenderTarget2D* Target = FWidgetRenderer::CreateTargetFor(Size * 2.0, TF_Bilinear, false);
			for (int32 Pass = 0; Pass < 4; ++Pass)
			{
				Renderer.DrawWidget(Target, Widget, 2.0f, Size * 2.0, 0.016f);
				// A Slate tick draws the (offscreen) editor windows, which is when SVG icons are rasterized into the atlas.
				FSlateApplication::Get().Tick();
				FlushRenderingCommands();
			}
			TArray<FColor> Pixels;
			FTextureRenderTargetResource* Resource = Target->GameThread_GetRenderTargetResource();
			if (Resource && Resource->ReadPixels(Pixels) && Pixels.Num() == int32(Target->SizeX * Target->SizeY))
			{
				FImage Image;
				Image.Init(Target->SizeX, Target->SizeY, ERawImageFormat::BGRA8, EGammaSpace::sRGB);
				FMemory::Memcpy(Image.RawData.GetData(), Pixels.GetData(), Pixels.Num() * sizeof(FColor));
				const FString Png = FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("TriaxisArmory"), TEXT("Menu_TriaxisArmory.png")));
				IFileManager::Get().MakeDirectory(*FPaths::GetPath(Png), true);
				TestTrue(TEXT("menu picture saved"), FImageUtils::SaveImageByExtension(*Png, Image));
				AddInfo(Png);
			}
		}
	}
	return true;
}

// ---------------------------------------------------------------------------------------------------------------------
// Edge cases (review of the Unreal side). Each test makes its own in-memory assets in /Temp/TATest (never saved),
// its own bridge folder under Saved/TriaxisArmory/Test/Edge and starts Blender only windowless (-b). A test that needs
// Blender (or a network share for NetworkSharePath) warns and passes when it is missing.
// ---------------------------------------------------------------------------------------------------------------------
namespace TriaxisArmoryEdgeLocals
{
	using namespace TriaxisArmoryTestLocals;

	FString EdgeRoot()
	{
		return FPaths::Combine(TestRoot(), TEXT("Edge"));
	}

	/** LogTriaxisArmory lines (with their verbosity) while it lives. */
	class FLogCapture : public FOutputDevice
	{
	public:
		FLogCapture() { GLog->AddOutputDevice(this); }
		virtual ~FLogCapture() override { GLog->RemoveOutputDevice(this); }
		virtual void Serialize(const TCHAR* Message, ELogVerbosity::Type Verbosity, const FName& Category) override
		{
			if (Category == LogTriaxisArmory.GetCategoryName())
			{
				FScopeLock Lock(&Mutex);
				Lines.Add(TPair<FString, ELogVerbosity::Type>(FString(Message), ELogVerbosity::Type(Verbosity & ELogVerbosity::VerbosityMask)));
			}
		}
		virtual bool CanBeUsedOnAnyThread() const override { return true; }

		/** Lines containing every needle (and at most MaxVerbosity: Warning = warnings and errors). */
		int32 Count(const TArray<FString>& Needles, ELogVerbosity::Type MaxVerbosity = ELogVerbosity::All) const
		{
			GLog->Flush();   // lines logged this frame reach output devices later otherwise
			FScopeLock Lock(&Mutex);
			int32 Result = 0;
			for (const TPair<FString, ELogVerbosity::Type>& Line : Lines)
			{
				bool bAll = Line.Value <= MaxVerbosity;
				for (const FString& Needle : Needles)
				{
					bAll &= Line.Key.Contains(Needle);
				}
				Result += bAll ? 1 : 0;
			}
			return Result;
		}

		FString Text() const
		{
			GLog->Flush();
			FScopeLock Lock(&Mutex);
			FString Result;
			for (const TPair<FString, ELogVerbosity::Type>& Line : Lines)
			{
				Result += Line.Key + TEXT("\n");
			}
			return Result;
		}

	private:
		mutable FCriticalSection Mutex;
		TArray<TPair<FString, ELogVerbosity::Type>> Lines;
	};

	template <typename T>
	T* NewTransient(UClass* Class, const FString& Folder, const FString& Name)
	{
		UPackage* Package = CreatePackage(*(Folder / Name));
		// Public, not transient: the asset registry lists it in memory (the companion lookup needs that). Never saved.
		return NewObject<T>(Package, Class, FName(*Name), RF_Public | RF_Standalone);
	}

	/** Lets the garbage collector take the test's transient assets again. */
	void Release(const TArray<UObject*>& Objects)
	{
		for (UObject* Object : Objects)
		{
			if (Object)
			{
				Object->ClearFlags(RF_Standalone);
			}
		}
	}

	/** A static mesh with one quad per slot (side by side along X), NumUV UV channels and optional vertex colors. */
	UStaticMesh* MakeStaticMesh(const FString& Folder, const FString& Name, const TArray<FName>& Slots, int32 NumUV = 1, bool bColors = false,
		const TArray<UMaterialInterface*>& SlotMaterials = TArray<UMaterialInterface*>(), const FVector3f& Size = FVector3f(30.0f, 4.0f, 6.0f))
	{
		UStaticMesh* Mesh = NewTransient<UStaticMesh>(UStaticMesh::StaticClass(), Folder, Name);
		for (int32 Slot = 0; Slot < Slots.Num(); ++Slot)
		{
			Mesh->GetStaticMaterials().Add(FStaticMaterial(SlotMaterials.IsValidIndex(Slot) ? SlotMaterials[Slot] : nullptr, Slots[Slot], Slots[Slot]));
		}
		FStaticMeshSourceModel& Source = Mesh->AddSourceModel();
		Source.BuildSettings.bRecomputeNormals = false;
		Source.BuildSettings.bRecomputeTangents = false;
		FMeshDescription* Description = Mesh->CreateMeshDescription(0);
		FStaticMeshAttributes Attributes(*Description);
		Attributes.Register();
		TVertexAttributesRef<FVector3f> Positions = Attributes.GetVertexPositions();
		TVertexInstanceAttributesRef<FVector3f> Normals = Attributes.GetVertexInstanceNormals();
		TVertexInstanceAttributesRef<FVector2f> UVs = Attributes.GetVertexInstanceUVs();
		TVertexInstanceAttributesRef<FVector4f> Colors = Attributes.GetVertexInstanceColors();
		TPolygonGroupAttributesRef<FName> SlotNames = Attributes.GetPolygonGroupMaterialSlotNames();
		UVs.SetNumChannels(NumUV);
		for (int32 Slot = 0; Slot < Slots.Num(); ++Slot)
		{
			const FPolygonGroupID Group = Description->CreatePolygonGroup();
			SlotNames[Group] = Slots[Slot];
			const float X0 = Size.X * Slot;
			const float X1 = X0 + Size.X;
			const FVector3f Corners[4] = { FVector3f(X0, 0, 0), FVector3f(X1, 0, 0), FVector3f(X1, Size.Y, Size.Z), FVector3f(X0, Size.Y, Size.Z) };
			TArray<FVertexInstanceID> Instances;
			for (int32 Corner = 0; Corner < 4; ++Corner)
			{
				const FVertexID Vertex = Description->CreateVertex();
				Positions[Vertex] = Corners[Corner];
				const FVertexInstanceID Instance = Description->CreateVertexInstance(Vertex);
				Normals[Instance] = FVector3f(0, 0, 1);
				for (int32 Channel = 0; Channel < NumUV; ++Channel)
				{
					UVs.Set(Instance, Channel, FVector2f(0.1f * float(Channel + 1) + 0.01f * float(Corner), 0.2f * float(Channel + 1)));
				}
				Colors[Instance] = bColors ? FVector4f(0.25f, 0.5f, 0.75f, 1.0f) : FVector4f(1.0f, 1.0f, 1.0f, 1.0f);
				Instances.Add(Instance);
			}
			Description->CreatePolygon(Group, Instances);
		}
		UStaticMesh::FCommitMeshDescriptionParams Params;
		Params.bMarkPackageDirty = false;
		Mesh->CommitMeshDescription(0, Params);
		return Mesh;
	}

	template <typename T>
	void Put(TArray<uint8>& Out, const T& Value)
	{
		Out.Append(reinterpret_cast<const uint8*>(&Value), sizeof(T));
	}

	/** One pixel of Format holding Value (grey; alpha 1). */
	TArray<uint8> Pixel(ETextureSourceFormat Format, float Value, uint8 Byte)
	{
		TArray<uint8> Out;
		switch (Format)
		{
		case TSF_G8: Out.Add(Byte); break;
		case TSF_BGRA8: Out.Append({ Byte, Byte, Byte, 255 }); break;
		case TSF_G16: Put(Out, uint16(FMath::RoundToInt(Value * 65535.0f))); break;
		case TSF_RGBA16: for (int32 C = 0; C < 4; ++C) { Put(Out, uint16(C == 3 ? 65535 : FMath::RoundToInt(Value * 65535.0f))); } break;
		case TSF_RGBA16F: for (int32 C = 0; C < 4; ++C) { Put(Out, FFloat16(C == 3 ? 1.0f : Value)); } break;
		case TSF_RGBA32F: for (int32 C = 0; C < 4; ++C) { Put(Out, C == 3 ? 1.0f : Value); } break;
		case TSF_R16F: Put(Out, FFloat16(Value)); break;
		case TSF_R32F: Put(Out, Value); break;
		case TSF_BGRE8: Put(Out, FLinearColor(Value, Value, Value, 1.0f).ToRGBE()); break;
		default: break;
		}
		return Out;
	}

	UTexture2D* MakeTexture(const FString& Folder, const FString& Name, ETextureSourceFormat Format, const TArray<uint8>& OnePixel, bool bSRGB = true,
		TextureCompressionSettings Compression = TC_Default, int32 Size = 8)
	{
		UTexture2D* Texture = NewTransient<UTexture2D>(UTexture2D::StaticClass(), Folder, Name);
		TArray<uint8> Bytes;
		for (int32 Index = 0; Index < Size * Size; ++Index)
		{
			Bytes.Append(OnePixel);
		}
		Texture->Source.Init(Size, Size, 1, 1, Format, Bytes.GetData());
		Texture->SRGB = bSRGB;
		Texture->CompressionSettings = Compression;
		return Texture;
	}

	/** A material whose texture parameters are created in this order (the order Unreal lists them). */
	UMaterial* MakeMaterial(const FString& Folder, const FString& Name, const TArray<TPair<FName, UTexture*>>& Parameters)
	{
		UMaterial* Material = NewTransient<UMaterial>(UMaterial::StaticClass(), Folder, Name);
		for (const TPair<FName, UTexture*>& Parameter : Parameters)
		{
			UMaterialExpressionTextureSampleParameter2D* Expression = NewObject<UMaterialExpressionTextureSampleParameter2D>(Material);
			Expression->Material = Material;
			Expression->ParameterName = Parameter.Key;
			Expression->Texture = Parameter.Value;
			Expression->SamplerType = Parameter.Value->CompressionSettings == TC_Normalmap ? SAMPLERTYPE_Normal
				: (Parameter.Value->SRGB ? SAMPLERTYPE_Color : SAMPLERTYPE_LinearColor);
			Expression->UpdateParameterGuid(true, false);
			Material->GetExpressionCollection().AddExpression(Expression);
		}
		Material->UpdateCachedExpressionData();
		return Material;
	}

	/** The manifest's material entries of the first item. */
	TArray<TSharedPtr<FJsonObject>> MaterialsOf(const TSharedPtr<FJsonObject>& Manifest, int32 ItemIndex = 0)
	{
		TArray<TSharedPtr<FJsonObject>> Result;
		const TArray<TSharedPtr<FJsonValue>>* Items = nullptr;
		if (Manifest.IsValid() && Manifest->TryGetArrayField(TEXT("items"), Items) && Items->IsValidIndex(ItemIndex))
		{
			for (const TSharedPtr<FJsonValue>& Value : (*Items)[ItemIndex]->AsObject()->GetArrayField(TEXT("materials")))
			{
				Result.Add(Value->AsObject());
			}
		}
		return Result;
	}

	FString TextureOf(const TSharedPtr<FJsonObject>& Material, const FString& Kind)
	{
		const TSharedPtr<FJsonObject>* Textures = nullptr;
		FString Path;
		if (Material.IsValid() && Material->TryGetObjectField(TEXT("textures"), Textures))
		{
			(*Textures)->TryGetStringField(Kind, Path);
		}
		return Path;
	}

	/** The red (or grey) value of a PNG's first pixel, normalised 0..1 as stored (no gamma applied). */
	bool StoredValue(const FString& Png, float& OutValue, FString& OutFormat)
	{
		FImage Image;
		if (!FImageUtils::LoadImage(*Png, Image) || Image.RawData.Num() == 0)
		{
			return false;
		}
		const uint8* Data = Image.RawData.GetData();
		OutFormat = ERawImageFormat::GetName(Image.Format);
		switch (Image.Format)
		{
		case ERawImageFormat::G8: OutValue = Data[0] / 255.0f; return true;
		case ERawImageFormat::BGRA8: OutValue = Data[2] / 255.0f; return true;
		case ERawImageFormat::G16: OutValue = reinterpret_cast<const uint16*>(Data)[0] / 65535.0f; return true;
		case ERawImageFormat::RGBA16: OutValue = reinterpret_cast<const uint16*>(Data)[0] / 65535.0f; return true;
		default:
		{
			FImageView Linear = Image;
			Linear.GammaSpace = EGammaSpace::Linear;
			OutValue = Linear.GetOnePixelLinear(0, 0).R;
			return true;
		}
		}
	}

	float SRGBToLinear(float Value)
	{
		return Value <= 0.04045f ? Value / 12.92f : FMath::Pow((Value + 0.055f) / 1.055f, 2.4f);
	}

	FString UncOf(const FString& LocalPath)
	{
		// D:/x/y -> //localhost/D$/x/y (the administrative share; what the Windows file dialog returns for a network
		// folder, after the plugin's NormalizeFilename).
		if (LocalPath.Len() > 2 && LocalPath[1] == TEXT(':'))
		{
			return FString::Printf(TEXT("//localhost/%c$%s"), LocalPath[0], *LocalPath.Mid(2));
		}
		return FString();
	}

	/** Runs a windowless process and waits; kills it after TimeoutSeconds. */
	bool RunAndWait(const FString& Exe, const FString& Args, double TimeoutSeconds, int32& OutCode)
	{
		FProcHandle Handle = FPlatformProcess::CreateProc(*Exe, *Args, false, true, true, nullptr, 0, *FPaths::GetPath(Exe), nullptr, nullptr);
		if (!Handle.IsValid())
		{
			return false;
		}
		const double Start = FPlatformTime::Seconds();
		while (FPlatformProcess::IsProcRunning(Handle) && FPlatformTime::Seconds() - Start < TimeoutSeconds)
		{
			FPlatformProcess::Sleep(0.25f);
		}
		bool bDone = true;
		if (FPlatformProcess::IsProcRunning(Handle))
		{
			FPlatformProcess::TerminateProc(Handle, true);
			bDone = false;
		}
		OutCode = -1;
		FPlatformProcess::GetProcReturnCode(Handle, &OutCode);
		FPlatformProcess::CloseProc(Handle);
		return bDone;
	}

	/** The add-on's self check of a .blend (weapons, attachments, problems), or null. */
	TSharedPtr<FJsonObject> SelfCheck(const FString& Exe, const FString& Blend, const FString& Report)
	{
		IFileManager::Get().Delete(*Report);
		const FString Script = FPaths::Combine(FTriaxisArmoryBridge::Get().GetAddonDir(), TEXT("triaxis_armory_selftest.py"));
		int32 Code = 0;
		RunAndWait(Exe, FString::Printf(TEXT("-b --factory-startup \"%s\" --python \"%s\" -- --report \"%s\""), *Blend, *Script, *Report), 300.0, Code);
		return LoadJson(Report);
	}

	/** Everything a latent test keeps between frames and puts back at its end. */
	struct FLatentState
	{
		TUniquePtr<FLogCapture> Log;
		TArray<FString> RequestIds;
		TArray<UObject*> Objects;
		FString SavedBlenderExecutable;
		bool bRestoreBlenderExecutable = false;
		double Start = 0.0;
		int32 Stage = 0;

		void Finish()
		{
			FTriaxisArmoryBridge& Bridge = FTriaxisArmoryBridge::Get();
			for (const FString& Id : RequestIds)
			{
				Bridge.ForgetPending(Id);
			}
			Bridge.SetBridgeDirOverride(FString());
			if (bRestoreBlenderExecutable)
			{
				GetMutableDefault<UTriaxisArmorySettings>()->BlenderExecutable.FilePath = SavedBlenderExecutable;
			}
			Release(Objects);
			Log.Reset();
		}
	};
}

// Two meshes and two textures with the same names in different folders: separate files, the right pixels each.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTriaxisArmoryEdgeSameNameTest, "TriaxisArmory.Edge.SameNameAssets", TRIAXIS_TEST_FLAGS)
bool FTriaxisArmoryEdgeSameNameTest::RunTest(const FString& Parameters)
{
	using namespace TriaxisArmoryEdgeLocals;
	TArray<UObject*> Objects;
	ON_SCOPE_EXIT { Release(Objects); };
	TArray<UObject*> Meshes;
	const uint8 Shades[2] = { 40, 220 };
	for (int32 Side = 0; Side < 2; ++Side)
	{
		const FString Folder = FString::Printf(TEXT("/Temp/TATest/Same%c"), TCHAR('A' + Side));
		UTexture2D* Texture = MakeTexture(Folder, TEXT("T_TASame_D"), TSF_BGRA8, { Shades[Side], Shades[Side], Shades[Side], 255 });
		UMaterial* Material = MakeMaterial(Folder, TEXT("M_TASame"), { TPair<FName, UTexture*>(TEXT("BaseColor"), Texture) });
		UStaticMesh* Mesh = MakeStaticMesh(Folder, TEXT("SM_TASame"), { TEXT("Body") }, 1, false, { Material });
		Objects.Append({ Texture, Material, Mesh });
		Meshes.Add(Mesh);
	}
	const FString Dir = FPaths::Combine(EdgeRoot(), TEXT("SameName"));
	IFileManager::Get().DeleteDirectory(*Dir, false, true);
	FTriaxisArmoryExportResult Result;
	TestTrue(TEXT("exported"), FTriaxisArmoryExporter::Export(Meshes, ETriaxisArmoryCategory::Weapons, Dir, FPaths::Combine(Dir, TEXT("Cache")), Result, false));
	const TSharedPtr<FJsonObject> Manifest = LoadJson(FPaths::Combine(Dir, TEXT("manifest.json")));
	if (!TestTrue(TEXT("manifest"), Manifest.IsValid()) || !TestEqual(TEXT("two items"), Manifest->GetArrayField(TEXT("items")).Num(), 2))
	{
		return false;
	}
	TSet<FString> Files, Assets, Pngs;
	for (int32 Side = 0; Side < 2; ++Side)
	{
		const TSharedPtr<FJsonObject> Item = Manifest->GetArrayField(TEXT("items"))[Side]->AsObject();
		Files.Add(Item->GetStringField(TEXT("mesh_file")));
		Assets.Add(Item->GetStringField(TEXT("asset")));
		const FString Png = TextureOf(MaterialsOf(Manifest, Side)[0], TEXT("base_color"));
		Pngs.Add(Png);
		float Value = 0.0f;
		FString Format;
		if (TestTrue(FString::Printf(TEXT("item %d: base color PNG readable (%s)"), Side, *Png), StoredValue(Png, Value, Format)))
		{
			TestTrue(FString::Printf(TEXT("item %d: its own pixels (%.3f, want %.3f)"), Side, Value, Shades[Side] / 255.0f), FMath::IsNearlyEqual(Value, Shades[Side] / 255.0f, 0.01f));
		}
	}
	TestEqual(TEXT("separate mesh files"), Files.Num(), 2);
	TestEqual(TEXT("separate asset ids"), Assets.Num(), 2);
	TestEqual(TEXT("separate texture cache files"), Pngs.Num(), 2);
	return true;
}

// Several UV channels, vertex colors, build scale, two material slots: all in the .ckmesh, mapped to Blender's space.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTriaxisArmoryEdgeMeshChannelsTest, "TriaxisArmory.Edge.MeshChannels", TRIAXIS_TEST_FLAGS)
bool FTriaxisArmoryEdgeMeshChannelsTest::RunTest(const FString& Parameters)
{
	using namespace TriaxisArmoryEdgeLocals;
	UStaticMesh* Mesh = MakeStaticMesh(TEXT("/Temp/TATest/Channels"), TEXT("SM_TAChannels"), { TEXT("Body"), TEXT("Glass") }, 3, true);
	ON_SCOPE_EXIT { Release({ Mesh }); };
	Mesh->GetSourceModel(0).BuildSettings.BuildScale3D = FVector(2.0, 2.0, 2.0);
	const FString Dir = FPaths::Combine(EdgeRoot(), TEXT("Channels"));
	IFileManager::Get().DeleteDirectory(*Dir, false, true);
	FTriaxisArmoryExportResult Result;
	TestTrue(TEXT("exported"), FTriaxisArmoryExporter::Export({ Mesh }, ETriaxisArmoryCategory::Scopes, Dir, FString(), Result, false));
	FTriaxisMeshData Data;
	FString Error;
	if (!TestTrue(FString::Printf(TEXT("reads back (%s)"), *Error), TriaxisArmoryMesh::Read(FPaths::Combine(Dir, TEXT("item_0.ckmesh")), Data, Error)))
	{
		return false;
	}
	TestEqual(TEXT("three UV channels"), Data.UVs.Num(), 3);
	// The first quad's corners in Blender's space (cm * 2 build scale -> m, Y flipped), in the order they were made.
	const FVector3f Made[4] = { FVector3f(0.0f, 0.0f, 0.0f), FVector3f(0.6f, 0.0f, 0.0f), FVector3f(0.6f, -0.08f, 0.12f), FVector3f(0.0f, -0.08f, 0.12f) };
	TArray<int32> Order;   // which made corner each written corner of face 0 is
	for (int32 Corner = 0; Corner < (Data.FaceSizes.Num() > 0 ? Data.FaceSizes[0] : 0); ++Corner)
	{
		const FVector3f P = Data.Positions[Data.CornerVerts[Corner]];
		int32 Which = INDEX_NONE;
		for (int32 K = 0; K < 4; ++K)
		{
			Which = P.Equals(Made[K], 1e-4f) ? K : Which;
		}
		Order.Add(Which);
		if (Which == 0)
		{
			for (int32 Channel = 0; Channel < Data.UVs.Num(); ++Channel)
			{
				const FVector2f Want(0.1f * float(Channel + 1), 1.0f - 0.2f * float(Channel + 1));
				TestTrue(FString::Printf(TEXT("UV%d of the first made corner (%s, want %s)"), Channel, *Data.UVs[Channel][Corner].ToString(), *Want.ToString()), Data.UVs[Channel][Corner].Equals(Want, 1e-4f));
			}
		}
	}
	const bool bSameWinding = Order.Num() == 4 && Order.Contains(0) && Order[(Order.IndexOfByKey(0) + 1) % 4] == 1 && Order[(Order.IndexOfByKey(0) + 2) % 4] == 2;
	TestTrue(FString::Printf(TEXT("face 0 keeps its corner order (a rotation at most): %d %d %d %d"), Order.IsValidIndex(0) ? Order[0] : -1,
		Order.IsValidIndex(1) ? Order[1] : -1, Order.IsValidIndex(2) ? Order[2] : -1, Order.IsValidIndex(3) ? Order[3] : -1), bSameWinding);
	TestEqual(TEXT("a color per corner"), Data.Colors.Num(), Data.NumCorners());
	TestTrue(TEXT("vertex color kept"), Data.Colors.Num() > 0 && Data.Colors[0].Equals(FVector4f(0.25f, 0.5f, 0.75f, 1.0f), 1e-4f));
	TestEqual(TEXT("two material groups"), Data.Groups.Num(), 2);
	TestTrue(TEXT("slot names"), Data.Groups.Num() == 2 && Data.Groups[0].SlotName == TEXT("Body") && Data.Groups[1].SlotName == TEXT("Glass"));
	float MaxX = 0.0f, MinY = 0.0f;
	for (const FVector3f& P : Data.Positions)
	{
		MaxX = FMath::Max(MaxX, P.X);
		MinY = FMath::Min(MinY, P.Y);
	}
	TestTrue(FString::Printf(TEXT("build scale applied: 2 x 60 cm = 1.2 m (%.3f)"), MaxX), FMath::IsNearlyEqual(MaxX, 1.2f, 1e-3f));
	TestTrue(FString::Printf(TEXT("Unreal +Y is Blender -Y: 2 x 4 cm (%.3f)"), MinY), FMath::IsNearlyEqual(MinY, -0.08f, 1e-3f));
	return true;
}

// Every texture source format becomes a readable PNG; data maps (roughness) keep their values.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTriaxisArmoryEdgeTextureFormatsTest, "TriaxisArmory.Edge.TextureFormats", TRIAXIS_TEST_FLAGS)
bool FTriaxisArmoryEdgeTextureFormatsTest::RunTest(const FString& Parameters)
{
	using namespace TriaxisArmoryEdgeLocals;
	const ETextureSourceFormat Formats[] = { TSF_G8, TSF_BGRA8, TSF_G16, TSF_RGBA16, TSF_RGBA16F, TSF_RGBA32F, TSF_R16F, TSF_R32F, TSF_BGRE8 };
	TArray<UObject*> Objects;
	ON_SCOPE_EXIT { Release(Objects); };
	TArray<FName> Slots;
	TArray<UMaterialInterface*> Materials;
	for (const ETextureSourceFormat Format : Formats)
	{
		const FString Tag = FString::Printf(TEXT("F%d"), int32(Format));
		UTexture2D* Rough = MakeTexture(TEXT("/Temp/TATest/Formats"), FString::Printf(TEXT("T_TAFormat_%s_R"), *Tag), Format, Pixel(Format, 0.5f, 128), false, TC_Masks);
		UMaterial* Material = MakeMaterial(TEXT("/Temp/TATest/Formats"), FString::Printf(TEXT("M_TAFormat_%s"), *Tag), { TPair<FName, UTexture*>(TEXT("Roughness"), Rough) });
		Objects.Append({ Rough, Material });
		Slots.Add(FName(*Tag));
		Materials.Add(Material);
	}
	UTexture2D* NoSource = NewTransient<UTexture2D>(UTexture2D::StaticClass(), TEXT("/Temp/TATest/Formats"), TEXT("T_TANoSource_D"));
	UMaterial* NoSourceMaterial = MakeMaterial(TEXT("/Temp/TATest/Formats"), TEXT("M_TANoSource"), { TPair<FName, UTexture*>(TEXT("BaseColor"), NoSource) });
	Objects.Append({ NoSource, NoSourceMaterial });
	Slots.Add(TEXT("NoSource"));
	Materials.Add(NoSourceMaterial);
	UStaticMesh* Mesh = MakeStaticMesh(TEXT("/Temp/TATest/Formats"), TEXT("SM_TAFormats"), Slots, 1, false, Materials);
	Objects.Add(Mesh);
	const FString Dir = FPaths::Combine(EdgeRoot(), TEXT("Formats"));
	IFileManager::Get().DeleteDirectory(*Dir, false, true);
	FTriaxisArmoryExportResult Result;
	TestTrue(TEXT("exported"), FTriaxisArmoryExporter::Export({ Mesh }, ETriaxisArmoryCategory::Other, Dir, FPaths::Combine(Dir, TEXT("Cache")), Result, false));
	const TArray<TSharedPtr<FJsonObject>> Entries = MaterialsOf(LoadJson(FPaths::Combine(Dir, TEXT("manifest.json"))));
	if (!TestEqual(TEXT("one material entry per slot"), Entries.Num(), Slots.Num()))
	{
		return false;
	}
	for (int32 Index = 0; Index < UE_ARRAY_COUNT(Formats); ++Index)
	{
		const FString Png = TextureOf(Entries[Index], TEXT("roughness"));
		float Value = 0.0f;
		FString Stored;
		if (TestTrue(FString::Printf(TEXT("%s: roughness PNG readable"), *Slots[Index].ToString()), !Png.IsEmpty() && StoredValue(Png, Value, Stored)))
		{
			const float Want = (Formats[Index] == TSF_G8 || Formats[Index] == TSF_BGRA8) ? 128.0f / 255.0f : 0.5f;
			TestTrue(FString::Printf(TEXT("%s: roughness value kept (%.3f as %s, want %.3f)"), *Slots[Index].ToString(), Value, *Stored, Want), FMath::IsNearlyEqual(Value, Want, 0.01f));
		}
	}
	TestTrue(TEXT("a texture without source pixels is left out, no crash"), TextureOf(Entries.Last(), TEXT("base_color")).IsEmpty());
	return true;
}

// BUG: Unreal keeps 16-bit and float pixels linear; Blender reads base color / emissive PNGs as sRGB.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTriaxisArmoryEdgeLinearColorTest, "TriaxisArmory.Edge.LinearColorTextures", TRIAXIS_TEST_FLAGS)
bool FTriaxisArmoryEdgeLinearColorTest::RunTest(const FString& Parameters)
{
	using namespace TriaxisArmoryEdgeLocals;
	const ETextureSourceFormat Formats[] = { TSF_BGRA8, TSF_G8, TSF_G16, TSF_RGBA16, TSF_RGBA16F, TSF_RGBA32F, TSF_BGRE8 };
	TArray<UObject*> Objects;
	ON_SCOPE_EXIT { Release(Objects); };
	TArray<FName> Slots;
	TArray<UMaterialInterface*> Materials;
	for (const ETextureSourceFormat Format : Formats)
	{
		const FString Tag = FString::Printf(TEXT("F%d"), int32(Format));
		// 8-bit: byte 188 is about 0.5 linear once decoded as sRGB (Unreal's reading); 16-bit and float: 0.5 linear.
		UTexture2D* Color = MakeTexture(TEXT("/Temp/TATest/Linear"), FString::Printf(TEXT("T_TALinear_%s_D"), *Tag), Format, Pixel(Format, 0.5f, 188), true, TC_Default);
		UMaterial* Material = MakeMaterial(TEXT("/Temp/TATest/Linear"), FString::Printf(TEXT("M_TALinear_%s"), *Tag), { TPair<FName, UTexture*>(TEXT("BaseColor"), Color) });
		Objects.Append({ Color, Material });
		Slots.Add(FName(*Tag));
		Materials.Add(Material);
	}
	UStaticMesh* Mesh = MakeStaticMesh(TEXT("/Temp/TATest/Linear"), TEXT("SM_TALinear"), Slots, 1, false, Materials);
	Objects.Add(Mesh);
	const FString Dir = FPaths::Combine(EdgeRoot(), TEXT("Linear"));
	IFileManager::Get().DeleteDirectory(*Dir, false, true);
	FTriaxisArmoryExportResult Result;
	TestTrue(TEXT("exported"), FTriaxisArmoryExporter::Export({ Mesh }, ETriaxisArmoryCategory::Other, Dir, FPaths::Combine(Dir, TEXT("Cache")), Result, false));
	const TArray<TSharedPtr<FJsonObject>> Entries = MaterialsOf(LoadJson(FPaths::Combine(Dir, TEXT("manifest.json"))));
	if (!TestEqual(TEXT("one material entry per slot"), Entries.Num(), Slots.Num()))
	{
		return false;
	}
	for (int32 Index = 0; Index < UE_ARRAY_COUNT(Formats); ++Index)
	{
		const FString Png = TextureOf(Entries[Index], TEXT("base_color"));
		float Stored = 0.0f;
		FString StoredFormat;
		if (!TestTrue(FString::Printf(TEXT("%s: base color PNG readable"), *Slots[Index].ToString()), !Png.IsEmpty() && StoredValue(Png, Stored, StoredFormat)))
		{
			continue;
		}
		const bool b8Bit = Formats[Index] == TSF_BGRA8 || Formats[Index] == TSF_G8;
		const float UnrealLinear = b8Bit ? SRGBToLinear(188.0f / 255.0f) : 0.5f;
		const float BlenderLinear = SRGBToLinear(Stored);   // materials.py: base color images are sRGB
		TestTrue(FString::Printf(TEXT("%s: Blender shows the color Unreal shows (stored %.3f as %s -> %.3f linear in Blender, Unreal %.3f)"),
			*Slots[Index].ToString(), Stored, *StoredFormat, BlenderLinear, UnrealLinear), FMath::IsNearlyEqual(BlenderLinear, UnrealLinear, 0.02f));
	}
	return true;
}

// BUG: a "DetailNormal" (or a mask) parameter is excluded by name, but its compression or its texture's suffix brings it
// back: the first one Unreal lists becomes the surface's normal (or metallic) map.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTriaxisArmoryEdgeExcludedParametersTest, "TriaxisArmory.Edge.ExcludedTextureParameters", TRIAXIS_TEST_FLAGS)
bool FTriaxisArmoryEdgeExcludedParametersTest::RunTest(const FString& Parameters)
{
	using namespace TriaxisArmoryEdgeLocals;
	const FString Folder = TEXT("/Temp/TATest/Excluded");
	const TArray<uint8> Flat = { 255, 128, 128, 255 };
	UTexture2D* Detail = MakeTexture(Folder, TEXT("T_TADetail_N"), TSF_BGRA8, Flat, false, TC_Normalmap);
	UTexture2D* Normal = MakeTexture(Folder, TEXT("T_TABody_N"), TSF_BGRA8, Flat, false, TC_Normalmap);
	UTexture2D* Base = MakeTexture(Folder, TEXT("T_TABody_D"), TSF_BGRA8, { 90, 90, 90, 255 }, true, TC_Default);
	UTexture2D* Wear = MakeTexture(Folder, TEXT("T_TAWear_M"), TSF_BGRA8, { 0, 0, 255, 255 }, false, TC_Masks);
	UMaterial* Material = MakeMaterial(Folder, TEXT("M_TAExcluded"), {
		TPair<FName, UTexture*>(TEXT("DetailNormal"), Detail),
		TPair<FName, UTexture*>(TEXT("Normal"), Normal),
		TPair<FName, UTexture*>(TEXT("BaseColor"), Base),
		TPair<FName, UTexture*>(TEXT("WearMask"), Wear) });
	UStaticMesh* Mesh = MakeStaticMesh(Folder, TEXT("SM_TAExcluded"), { TEXT("Body") }, 1, false, { Material });
	ON_SCOPE_EXIT { Release({ Detail, Normal, Base, Wear, Material, Mesh }); };
	TArray<FMaterialParameterInfo> Infos;
	TArray<FGuid> Ids;
	Material->GetAllTextureParameterInfo(Infos, Ids);
	FString Order;
	for (const FMaterialParameterInfo& Info : Infos)
	{
		Order += Info.Name.ToString() + TEXT(" ");
	}
	AddInfo(FString::Printf(TEXT("parameters as Unreal lists them: %s"), *Order));
	const FString Dir = FPaths::Combine(EdgeRoot(), TEXT("Excluded"));
	IFileManager::Get().DeleteDirectory(*Dir, false, true);
	FTriaxisArmoryExportResult Result;
	TestTrue(TEXT("exported"), FTriaxisArmoryExporter::Export({ Mesh }, ETriaxisArmoryCategory::Weapons, Dir, FPaths::Combine(Dir, TEXT("Cache")), Result, false));
	const TArray<TSharedPtr<FJsonObject>> Entries = MaterialsOf(LoadJson(FPaths::Combine(Dir, TEXT("manifest.json"))));
	if (!TestEqual(TEXT("one material"), Entries.Num(), 1))
	{
		return false;
	}
	const FString NormalPng = FPaths::GetCleanFilename(TextureOf(Entries[0], TEXT("normal")));
	const FString MetallicPng = FPaths::GetCleanFilename(TextureOf(Entries[0], TEXT("metallic")));
	TestTrue(FString::Printf(TEXT("the Normal parameter is the normal map, not DetailNormal (sent: %s)"), *NormalPng), NormalPng.StartsWith(TEXT("T_TABody_N_")));
	TestFalse(FString::Printf(TEXT("the WearMask parameter is not sent as metallic (sent: %s)"), *MetallicPng), MetallicPng.StartsWith(TEXT("T_TAWear_M_")));
	TestTrue(TEXT("the base color is still found"), FPaths::GetCleanFilename(TextureOf(Entries[0], TEXT("base_color"))).StartsWith(TEXT("T_TABody_D_")));
	return true;
}

// BUG: SM_X_Glass selected with SM_X from another folder is dropped: not an item (its base name is selected), not a part
// (CompanionParts looks in SM_X's folder only), and no note says so. The same-folder companion still rides on its weapon.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTriaxisArmoryEdgeCompanionTest, "TriaxisArmory.Edge.CompanionInOtherFolder", TRIAXIS_TEST_FLAGS)
bool FTriaxisArmoryEdgeCompanionTest::RunTest(const FString& Parameters)
{
	using namespace TriaxisArmoryEdgeLocals;
	UStaticMesh* GunA = MakeStaticMesh(TEXT("/Temp/TATest/GunA"), TEXT("SM_TAGun"), { TEXT("Body") });
	UStaticMesh* GlassB = MakeStaticMesh(TEXT("/Temp/TATest/GunB"), TEXT("SM_TAGun_Glass"), { TEXT("Glass") });
	UStaticMesh* GunC = MakeStaticMesh(TEXT("/Temp/TATest/GunC"), TEXT("SM_TAPistol"), { TEXT("Body") });
	UStaticMesh* GlassC = MakeStaticMesh(TEXT("/Temp/TATest/GunC"), TEXT("SM_TAPistol_Glass"), { TEXT("Glass") });
	ON_SCOPE_EXIT { Release({ GunA, GlassB, GunC, GlassC }); };
	if (!GetDefault<UTriaxisArmorySettings>()->bIncludeGlassParts)
	{
		AddWarning(TEXT("Include Glass Parts is off in this editor's settings: skipped."));
		return true;
	}
	const FString Dir = FPaths::Combine(EdgeRoot(), TEXT("Companion"));
	IFileManager::Get().DeleteDirectory(*Dir, false, true);
	FTriaxisArmoryExportResult Result;
	TestTrue(TEXT("exported"), FTriaxisArmoryExporter::Export({ GunA, GlassB, GunC, GlassC }, ETriaxisArmoryCategory::Weapons, Dir, FString(), Result, false));
	const TSharedPtr<FJsonObject> Manifest = LoadJson(FPaths::Combine(Dir, TEXT("manifest.json")));
	if (!TestTrue(TEXT("manifest"), Manifest.IsValid()))
	{
		return false;
	}
	TSet<FString> Sent;
	FString PistolParts;
	for (const TSharedPtr<FJsonValue>& Value : Manifest->GetArrayField(TEXT("items")))
	{
		const TSharedPtr<FJsonObject> Item = Value->AsObject();
		Sent.Add(Item->GetStringField(TEXT("asset")));
		const TArray<TSharedPtr<FJsonValue>>* Parts = nullptr;
		if (Item->TryGetArrayField(TEXT("parts"), Parts))
		{
			for (const TSharedPtr<FJsonValue>& Part : *Parts)
			{
				Sent.Add(Part->AsObject()->GetStringField(TEXT("asset")));
				if (Item->GetStringField(TEXT("asset_name")) == TEXT("SM_TAPistol"))
				{
					PistolParts += Part->AsObject()->GetStringField(TEXT("asset_name"));
				}
			}
		}
	}
	const FString Notes = FString::Join(Result.Notes, TEXT(" ")) + FString::Join(Result.Errors, TEXT(" "));
	TestTrue(FString::Printf(TEXT("SM_TAGun_Glass (another folder than SM_TAGun) is sent or a note says why not (notes: %s)"), *Notes),
		Sent.Contains(GlassB->GetPathName()) || Notes.Contains(TEXT("SM_TAGun_Glass")));
	TestEqual(TEXT("the same-folder SM_TAPistol_Glass rides on SM_TAPistol"), PistolParts, FString(TEXT("SM_TAPistol_Glass")));
	return true;
}

// Mixed selection: duplicates once, non-meshes and redirectors left out with a note, an unloaded engine mesh loaded.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTriaxisArmoryEdgeSelectionTest, "TriaxisArmory.Edge.Selection", TRIAXIS_TEST_FLAGS)
bool FTriaxisArmoryEdgeSelectionTest::RunTest(const FString& Parameters)
{
	using namespace TriaxisArmoryEdgeLocals;
	UStaticMesh* Cone = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cone.Cone"));
	const IAssetRegistry& Registry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
	const FAssetData Skeletal = Registry.GetAssetByObjectPath(FSoftObjectPath(TEXT("/Engine/EngineMeshes/SkeletalCube.SkeletalCube")));
	const FAssetData Redirector(FName(TEXT("/Temp/TATest/Old/SM_Moved")), FName(TEXT("/Temp/TATest/Old")), FName(TEXT("SM_Moved")), UObjectRedirector::StaticClass()->GetClassPathName());
	TArray<FAssetData> Selection = { FAssetData(Cone), FAssetData(Cone), FAssetData(Cone->GetMaterial(0)), Redirector };
	if (Skeletal.IsValid())
	{
		Selection.Add(Skeletal);
	}
	TArray<UObject*> Meshes;
	TArray<FString> Notes;
	FTriaxisArmoryExporter::CollectMeshes(Selection, Meshes, Notes);
	TestEqual(TEXT("the meshes, each once"), Meshes.Num(), Skeletal.IsValid() ? 2 : 1);
	TestTrue(FString::Printf(TEXT("a note for the material and the redirector (%s)"), *FString::Join(Notes, TEXT(" "))), Notes.Num() == 1 && Notes[0].StartsWith(TEXT("2 selected")));
	TestEqual(TEXT("SK_ prefix off for Blender"), FTriaxisArmoryExporter::DisplayName(TEXT("SK_Rifle")), FString(TEXT("Rifle")));
	TestEqual(TEXT("a bare prefix stays"), FTriaxisArmoryExporter::DisplayName(TEXT("SK_")), FString(TEXT("SK_")));
	return true;
}

// 200 meshes in one export: every item written, in time.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTriaxisArmoryEdgeManyTest, "TriaxisArmory.Edge.ManyAssets", TRIAXIS_TEST_FLAGS)
bool FTriaxisArmoryEdgeManyTest::RunTest(const FString& Parameters)
{
	using namespace TriaxisArmoryEdgeLocals;
	TArray<UObject*> Meshes;
	ON_SCOPE_EXIT { Release(Meshes); };
	for (int32 Index = 0; Index < 200; ++Index)
	{
		Meshes.Add(MakeStaticMesh(TEXT("/Temp/TATest/Many"), FString::Printf(TEXT("SM_TAMany_%03d"), Index), { TEXT("Body") }));
	}
	const FString Dir = FPaths::Combine(EdgeRoot(), TEXT("Many"));
	IFileManager::Get().DeleteDirectory(*Dir, false, true);
	FTriaxisArmoryExportResult Result;
	const double Start = FPlatformTime::Seconds();
	TestTrue(TEXT("exported"), FTriaxisArmoryExporter::Export(Meshes, ETriaxisArmoryCategory::Muzzles, Dir, FString(), Result, false));
	const double Seconds = FPlatformTime::Seconds() - Start;
	TestEqual(TEXT("200 items"), Result.ItemNames.Num(), 200);
	int32 Files = 0;
	for (int32 Index = 0; Index < 200; ++Index)
	{
		Files += FPaths::FileExists(FPaths::Combine(Dir, FString::Printf(TEXT("item_%d.ckmesh"), Index))) ? 1 : 0;
	}
	TestEqual(TEXT("200 mesh files"), Files, 200);
	TestTrue(FString::Printf(TEXT("in time (%.2f s)"), Seconds), Seconds < 60.0);
	AddInfo(FString::Printf(TEXT("200 meshes exported in %.2f s"), Seconds));
	return true;
}

// The engine's skinned cube: every vertex's weights add up to 1 on existing bones, bone frames orthonormal.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTriaxisArmoryEdgeSkinTest, "TriaxisArmory.Edge.SkinWeights", TRIAXIS_TEST_FLAGS)
bool FTriaxisArmoryEdgeSkinTest::RunTest(const FString& Parameters)
{
	using namespace TriaxisArmoryEdgeLocals;
	USkeletalMesh* Cube = LoadObject<USkeletalMesh>(nullptr, TEXT("/Engine/EngineMeshes/SkeletalCube.SkeletalCube"));
	if (!Cube)
	{
		AddWarning(TEXT("No /Engine/EngineMeshes/SkeletalCube: skipped."));
		return true;
	}
	const FString Dir = FPaths::Combine(EdgeRoot(), TEXT("Skin"));
	IFileManager::Get().DeleteDirectory(*Dir, false, true);
	FTriaxisArmoryExportResult Result;
	TestTrue(TEXT("exported"), FTriaxisArmoryExporter::Export({ Cube }, ETriaxisArmoryCategory::Weapons, Dir, FString(), Result, false));
	FTriaxisMeshData Data;
	FString Error;
	if (!TestTrue(FString::Printf(TEXT("reads back (%s)"), *Error), TriaxisArmoryMesh::Read(FPaths::Combine(Dir, TEXT("item_0.ckmesh")), Data, Error)) || !TestTrue(TEXT("skinned"), Data.IsSkinned()))
	{
		return false;
	}
	TestEqual(TEXT("every bone of the reference skeleton"), Data.Bones.Num(), Cube->GetRefSkeleton().GetRawBoneNum());
	int32 Offset = 0;
	int32 Bad = 0;
	for (int32 Vertex = 0; Vertex < Data.SkinCounts.Num(); ++Vertex)
	{
		float Sum = 0.0f;
		for (int32 Influence = 0; Influence < Data.SkinCounts[Vertex]; ++Influence)
		{
			Sum += Data.SkinWeights[Offset + Influence];
		}
		Offset += Data.SkinCounts[Vertex];
		Bad += FMath::IsNearlyEqual(Sum, 1.0f, 0.01f) ? 0 : 1;
	}
	TestEqual(TEXT("vertices whose weights do not add up to 1"), Bad, 0);
	for (const FTriaxisMeshBone& Bone : Data.Bones)
	{
		const FVector3f X = Column(Bone.Matrix, 0), Y = Column(Bone.Matrix, 1), Z = Column(Bone.Matrix, 2);
		TestTrue(FString::Printf(TEXT("%s: orthonormal, right-handed"), *Bone.Name), FMath::IsNearlyEqual(FVector3f::DotProduct(FVector3f::CrossProduct(X, Y), Z), 1.0f, 1e-3f));
	}
	return true;
}

// BUG: a cancelled export leaves item files and no manifest.json; CleanOld ages folders by their manifest only, so such a
// folder is never deleted.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTriaxisArmoryEdgeCleanTest, "TriaxisArmory.Edge.CleanPartialExports", TRIAXIS_TEST_FLAGS)
bool FTriaxisArmoryEdgeCleanTest::RunTest(const FString& Parameters)
{
	using namespace TriaxisArmoryEdgeLocals;
	FTriaxisArmoryBridge& Bridge = FTriaxisArmoryBridge::Get();
	const FString BridgeDir = FPaths::Combine(EdgeRoot(), TEXT("CleanBridge"));
	IFileManager::Get().DeleteDirectory(*BridgeDir, false, true);
	Bridge.SetBridgeDirOverride(BridgeDir);
	ON_SCOPE_EXIT { Bridge.SetBridgeDirOverride(FString()); };
	const FDateTime Old = FDateTime::UtcNow() - FTimespan::FromDays(FMath::Max(1, GetDefault<UTriaxisArmorySettings>()->KeepExportDays) + 5);
	auto MakeFolder = [&](const TCHAR* Name, bool bManifest, bool bOld)
	{
		const FString Folder = FPaths::Combine(Bridge.GetExportsDir(), Name);
		IFileManager::Get().MakeDirectory(*Folder, true);
		TArray<FString> Files = { FPaths::Combine(Folder, TEXT("item_0.ckmesh")) };
		if (bManifest)
		{
			Files.Add(FPaths::Combine(Folder, TEXT("manifest.json")));
		}
		for (const FString& File : Files)
		{
			FFileHelper::SaveStringToFile(TEXT("x"), *File);
			if (bOld)
			{
				IFileManager::Get().SetTimeStamp(*File, Old);
			}
		}
		return Folder;
	};
	const FString OldDone = MakeFolder(TEXT("20200101-000000-aaaaaa"), true, true);
	const FString OldCancelled = MakeFolder(TEXT("20200101-000000-bbbbbb"), false, true);
	const FString NewCancelled = MakeFolder(TEXT("20990101-000000-cccccc"), false, false);
	Bridge.Startup();   // the ticker is already there: this is the clean-up an editor start runs
	TestFalse(TEXT("an old export is cleaned up"), FPaths::DirectoryExists(OldDone));
	TestFalse(TEXT("an old cancelled export (no manifest) is cleaned up"), FPaths::DirectoryExists(OldCancelled));
	TestTrue(TEXT("a recent cancelled export stays"), FPaths::DirectoryExists(NewCancelled));
	return true;
}

// Unicode, spaces, an apostrophe, '#', '&' and '%' in the .blend path: the request carries it and Blender makes that file.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTriaxisArmoryEdgeUnicodePathTest, "TriaxisArmory.Edge.UnicodePath", TRIAXIS_TEST_FLAGS)
bool FTriaxisArmoryEdgeUnicodePathTest::RunTest(const FString& Parameters)
{
	using namespace TriaxisArmoryEdgeLocals;
	if (GetDefault<UTriaxisArmorySettings>()->ResolveBlenderExecutable().IsEmpty())
	{
		AddWarning(TEXT("No Blender installed: skipped."));
		return true;
	}
	FTriaxisArmoryBridge& Bridge = FTriaxisArmoryBridge::Get();
	const FString BridgeDir = FPaths::Combine(EdgeRoot(), TEXT("UnicodeBridge"));
	IFileManager::Get().DeleteDirectory(*BridgeDir, false, true);
	Bridge.SetBridgeDirOverride(BridgeDir);
	ON_SCOPE_EXIT { Bridge.SetBridgeDirOverride(FString()); };
	const FString Folder = FPaths::Combine(EdgeRoot(), TEXT("W\u00e4ffen \u00fc \u6b66\u5668 it's #1 & 50%"));
	IFileManager::Get().DeleteDirectory(*Folder, false, true);
	const FString Blend = FPaths::Combine(Folder, TEXT("Armory \u00e4.blend"));
	UStaticMesh* Cone = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cone.Cone"));
	FTriaxisArmoryExportResult Export;
	FString RequestId, Message;
	if (!TestTrue(FString::Printf(TEXT("export: %s"), *Message), Bridge.ExportAndSend({ Cone }, ETriaxisArmoryCategory::Weapons, Blend, ETriaxisArmoryDelivery::RequestOnly, false, Export, RequestId, Message)))
	{
		return false;
	}
	const TSharedPtr<FJsonObject> Request = LoadJson(FPaths::Combine(Bridge.GetRequestsDir(), RequestId + TEXT(".json")));
	TestTrue(TEXT("the request names the .blend exactly"), Request.IsValid() && FTriaxisArmoryBridge::SamePath(Request->GetStringField(TEXT("blend_file")), Blend));
	TSharedPtr<FJsonObject> Result;
	const bool bRan = Bridge.RunBackgroundAndWait(RequestId, Blend, 300.0, Result, Message);
	bool bOk = false, bSaved = false;
	if (Result.IsValid())
	{
		Result->TryGetBoolField(TEXT("ok"), bOk);
		Result->TryGetBoolField(TEXT("saved"), bSaved);
	}
	TestTrue(FString::Printf(TEXT("Blender imported and saved: %s"), *Message), bRan && bOk && bSaved);
	TestTrue(TEXT("the file is where the user picked"), FPaths::FileExists(Blend));
	return true;
}

// BUG: a .blend on a network share. The file dialog's path, normalized, is "//server/share/...", which Blender reads as
// "relative to the open .blend": a new file is not saved ("Import failed: Cannot open file ...") and an existing one is
// not opened (Blender quits without a result).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTriaxisArmoryEdgeNetworkShareTest, "TriaxisArmory.Edge.NetworkSharePath", TRIAXIS_TEST_FLAGS)
bool FTriaxisArmoryEdgeNetworkShareTest::RunTest(const FString& Parameters)
{
	using namespace TriaxisArmoryEdgeLocals;
	if (GetDefault<UTriaxisArmorySettings>()->ResolveBlenderExecutable().IsEmpty())
	{
		AddWarning(TEXT("No Blender installed: skipped."));
		return true;
	}
	const FString LocalFolder = FPaths::Combine(EdgeRoot(), TEXT("Net"));
	IFileManager::Get().DeleteDirectory(*LocalFolder, false, true);
	IFileManager::Get().MakeDirectory(*LocalFolder, true);
	FString UncFolder = UncOf(LocalFolder);
	FPaths::NormalizeFilename(UncFolder);   // as TriaxisArmoryFileDialog returns it
	if (UncFolder.IsEmpty() || !FPaths::DirectoryExists(UncFolder))
	{
		AddWarning(FString::Printf(TEXT("%s is not reachable (no administrative share): skipped."), *UncFolder));
		return true;
	}
	FTriaxisArmoryBridge& Bridge = FTriaxisArmoryBridge::Get();
	const FString BridgeDir = FPaths::Combine(EdgeRoot(), TEXT("NetBridge"));
	IFileManager::Get().DeleteDirectory(*BridgeDir, false, true);
	Bridge.SetBridgeDirOverride(BridgeDir);
	ON_SCOPE_EXIT { Bridge.SetBridgeDirOverride(FString()); };
	UStaticMesh* Cone = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cone.Cone"));
	UStaticMesh* Sphere = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Sphere.Sphere"));
	auto Import = [&](UStaticMesh* Mesh, ETriaxisArmoryCategory Category, const FString& Blend, FString& OutText) -> bool
	{
		FTriaxisArmoryExportResult Export;
		FString RequestId, Message;
		if (!Bridge.ExportAndSend({ Mesh }, Category, Blend, ETriaxisArmoryDelivery::RequestOnly, false, Export, RequestId, Message))
		{
			OutText = Message;
			return false;
		}
		TSharedPtr<FJsonObject> Result;
		const bool bRan = Bridge.RunBackgroundAndWait(RequestId, Blend, 300.0, Result, Message);
		bool bOk = false, bSaved = false;
		if (Result.IsValid())
		{
			Result->TryGetBoolField(TEXT("ok"), bOk);
			Result->TryGetBoolField(TEXT("saved"), bSaved);
		}
		OutText = Message;
		return bRan && bOk && bSaved;
	};
	// An existing .blend in a shared folder (made through the local path), then attachments into it through the share.
	FString Text;
	const FString LocalBlend = FPaths::Combine(LocalFolder, TEXT("Existing.blend"));
	TestTrue(FString::Printf(TEXT("weapons into a local .blend: %s"), *Text), Import(Cone, ETriaxisArmoryCategory::Weapons, LocalBlend, Text));
	TestTrue(FString::Printf(TEXT("scopes into the same .blend through the share (%s): %s"), *(UncFolder / TEXT("Existing.blend")), *Text),
		Import(Sphere, ETriaxisArmoryCategory::Scopes, UncFolder / TEXT("Existing.blend"), Text));
	// A new .blend picked in a shared folder.
	TestTrue(FString::Printf(TEXT("weapons into a new .blend on the share: %s"), *Text), Import(Cone, ETriaxisArmoryCategory::Weapons, UncFolder / TEXT("New.blend"), Text));
	TestTrue(TEXT("the new file exists on the share"), FPaths::FileExists(FPaths::Combine(LocalFolder, TEXT("New.blend"))));
	return true;
}

// BUG (Blender side of SameFileImports): two exports into one new .blend in a row. Both requests say "create" and both
// Blenders start without a file; the second one saves an empty file over the first one's import (run one after the other
// here, as Unreal starts them: no file argument, the file did not exist yet).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTriaxisArmoryEdgeLateCreateTest, "TriaxisArmory.Edge.LateCreateKeepsFile", TRIAXIS_TEST_FLAGS)
bool FTriaxisArmoryEdgeLateCreateTest::RunTest(const FString& Parameters)
{
	using namespace TriaxisArmoryEdgeLocals;
	const FString Exe = GetDefault<UTriaxisArmorySettings>()->ResolveBlenderExecutable();
	if (Exe.IsEmpty())
	{
		AddWarning(TEXT("No Blender installed: skipped."));
		return true;
	}
	FTriaxisArmoryBridge& Bridge = FTriaxisArmoryBridge::Get();
	const FString BridgeDir = FPaths::Combine(EdgeRoot(), TEXT("LateBridge"));
	IFileManager::Get().DeleteDirectory(*BridgeDir, false, true);
	Bridge.SetBridgeDirOverride(BridgeDir);
	ON_SCOPE_EXIT { Bridge.SetBridgeDirOverride(FString()); };
	const FString Blend = FPaths::Combine(EdgeRoot(), TEXT("Late"), TEXT("Late.blend"));
	IFileManager::Get().DeleteDirectory(*FPaths::GetPath(Blend), false, true);
	UStaticMesh* Cone = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cone.Cone"));
	UStaticMesh* Sphere = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Sphere.Sphere"));
	TArray<FString> Ids;
	for (const TPair<UStaticMesh*, ETriaxisArmoryCategory>& Pair : { TPair<UStaticMesh*, ETriaxisArmoryCategory>(Cone, ETriaxisArmoryCategory::Weapons),
		TPair<UStaticMesh*, ETriaxisArmoryCategory>(Sphere, ETriaxisArmoryCategory::Scopes) })
	{
		FTriaxisArmoryExportResult Export;
		FString RequestId, Message;
		if (!TestTrue(FString::Printf(TEXT("export: %s"), *Message), Bridge.ExportAndSend({ Pair.Key }, Pair.Value, Blend, ETriaxisArmoryDelivery::RequestOnly, false, Export, RequestId, Message)))
		{
			return false;
		}
		Ids.Add(RequestId);
	}
	const FString Script = FPaths::Combine(Bridge.GetAddonDir(), TEXT("triaxis_armory_launch.py"));
	for (const FString& Id : Ids)
	{
		// LaunchBlender's background command line for a .blend that does not exist yet (no file argument).
		const FString Args = FString::Printf(TEXT("-b --factory-startup --python \"%s\" -- --ta-request \"%s\" --ta-quit"), *Script, *FPaths::Combine(Bridge.GetRequestsDir(), Id + TEXT(".json")));
		int32 Code = 0;
		TestTrue(TEXT("Blender finished"), RunAndWait(Exe, Args, 300.0, Code));
		const TSharedPtr<FJsonObject> Result = LoadJson(FPaths::Combine(Bridge.GetResultsDir(), Id + TEXT(".json")));
		bool bOk = false;
		if (Result.IsValid())
		{
			Result->TryGetBoolField(TEXT("ok"), bOk);
		}
		TestTrue(FString::Printf(TEXT("request %s: Blender says ok"), *Id), bOk);
	}
	const TSharedPtr<FJsonObject> Check = SelfCheck(Exe, Blend, FPaths::Combine(EdgeRoot(), TEXT("Late"), TEXT("report.json")));
	if (!TestTrue(TEXT("self check report"), Check.IsValid()))
	{
		return false;
	}
	TestEqual(TEXT("the weapon of the first export is still in the file"), Check->GetArrayField(TEXT("weapons")).Num(), 1);
	TestEqual(TEXT("the scope of the second export is in the file"), Check->GetArrayField(TEXT("attachments")).Num(), 1);
	return true;
}

// BUG: Export Weapons then Export Scopes into the same .blend while the first windowless Blender still runs: Unreal starts a
// second Blender on the same file at once (they save over each other). A stand-in for Blender (a script that waits 3 s and
// writes nothing) counts the starts; it also shows that a Blender quitting without a result is never reported.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTriaxisArmoryEdgeSameFileTest, "TriaxisArmory.Edge.SameFileImports", TRIAXIS_TEST_FLAGS)
bool FTriaxisArmoryEdgeSameFileTest::RunTest(const FString& Parameters)
{
	using namespace TriaxisArmoryEdgeLocals;
	FTriaxisArmoryBridge& Bridge = FTriaxisArmoryBridge::Get();
	const TSharedRef<FLatentState> State = MakeShared<FLatentState>();
	const FString Folder = FPaths::Combine(EdgeRoot(), TEXT("Queue"));
	IFileManager::Get().DeleteDirectory(*Folder, false, true);
	const FString Stub = FPaths::Combine(Folder, TEXT("stand_in_blender.cmd"));
	if (!TestTrue(TEXT("stand-in written"), FFileHelper::SaveStringToFile(TEXT("@ping -n 4 127.0.0.1 >nul\r\n"), *Stub)))
	{
		return false;
	}
	UTriaxisArmorySettings* Settings = GetMutableDefault<UTriaxisArmorySettings>();
	State->SavedBlenderExecutable = Settings->BlenderExecutable.FilePath;
	State->bRestoreBlenderExecutable = true;
	Settings->BlenderExecutable.FilePath = Stub;
	Bridge.SetBridgeDirOverride(FPaths::Combine(Folder, TEXT("Bridge")));
	State->Log = MakeUnique<FLogCapture>();
	const FString Blend = FPaths::Combine(Folder, TEXT("Queue.blend"));
	UStaticMesh* Cone = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cone.Cone"));
	UStaticMesh* Sphere = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Sphere.Sphere"));
	for (const TPair<UStaticMesh*, ETriaxisArmoryCategory>& Pair : { TPair<UStaticMesh*, ETriaxisArmoryCategory>(Cone, ETriaxisArmoryCategory::Weapons),
		TPair<UStaticMesh*, ETriaxisArmoryCategory>(Sphere, ETriaxisArmoryCategory::Scopes) })
	{
		FTriaxisArmoryExportResult Export;
		FString RequestId, Message;
		const bool bSent = Bridge.ExportAndSend({ Pair.Key }, Pair.Value, Blend, ETriaxisArmoryDelivery::Background, false, Export, RequestId, Message);
		State->RequestIds.Add(RequestId);
		if (!TestTrue(FString::Printf(TEXT("sent: %s"), *Message), bSent))
		{
			State->Finish();
			return false;
		}
	}
	auto Started = [State](int32 Index) { return State->Log->Count({ TEXT("Started"), State->RequestIds[Index] }); };
	TestEqual(TEXT("one Blender works on Queue.blend at a time (Blenders started right away)"), Started(0) + Started(1), 1);
	State->Start = FPlatformTime::Seconds();
	ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, State, Started]() -> bool
	{
		const double Waited = FPlatformTime::Seconds() - State->Start;
		const bool bSecondStarted = Started(1) > 0;
		const bool bFirstReported = State->Log->Count({ TEXT("Queue.blend") }, ELogVerbosity::Warning) > 0;
		if (!(bSecondStarted && bFirstReported) && Waited < 20.0)
		{
			return false;
		}
		TestTrue(TEXT("the second import starts once the first Blender is done"), bSecondStarted);
		TestTrue(FString::Printf(TEXT("the first Blender quitting without a result is reported (log: %s)"), *State->Log->Text()), bFirstReported);
		// Let the stand-ins end before the next test.
		const double Until = FPlatformTime::Seconds() + 4.0;
		while (FPlatformTime::Seconds() < Until)
		{
			FPlatformProcess::Sleep(0.25f);
		}
		State->Finish();
		return true;
	}));
	return true;
}

// BUG: a windowless Blender that quits without importing (here a damaged .blend; also a .blend from a newer Blender, a
// crash) is never reported: Unreal said "Importing ..." and waits 30 minutes in silence.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTriaxisArmoryEdgeExitTest, "TriaxisArmory.Edge.BlenderExitWithoutResult", TRIAXIS_TEST_FLAGS)
bool FTriaxisArmoryEdgeExitTest::RunTest(const FString& Parameters)
{
	using namespace TriaxisArmoryEdgeLocals;
	if (GetDefault<UTriaxisArmorySettings>()->ResolveBlenderExecutable().IsEmpty())
	{
		AddWarning(TEXT("No Blender installed: skipped."));
		return true;
	}
	FTriaxisArmoryBridge& Bridge = FTriaxisArmoryBridge::Get();
	const TSharedRef<FLatentState> State = MakeShared<FLatentState>();
	const FString Folder = FPaths::Combine(EdgeRoot(), TEXT("Exit"));
	IFileManager::Get().DeleteDirectory(*Folder, false, true);
	const FString Blend = FPaths::Combine(Folder, TEXT("Damaged.blend"));
	FFileHelper::SaveStringToFile(TEXT("not a blend file"), *Blend);   // a .blend Blender cannot read
	Bridge.SetBridgeDirOverride(FPaths::Combine(Folder, TEXT("Bridge")));
	State->Log = MakeUnique<FLogCapture>();
	UStaticMesh* Cone = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cone.Cone"));
	FTriaxisArmoryExportResult Export;
	FString RequestId, Message;
	const bool bSent = Bridge.ExportAndSend({ Cone }, ETriaxisArmoryCategory::Weapons, Blend, ETriaxisArmoryDelivery::Background, false, Export, RequestId, Message);
	State->RequestIds.Add(RequestId);
	if (!TestTrue(FString::Printf(TEXT("sent: %s"), *Message), bSent))
	{
		State->Finish();
		return false;
	}
	State->Start = FPlatformTime::Seconds();
	ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, State]() -> bool
	{
		const bool bReported = State->Log->Count({ TEXT("Damaged.blend") }, ELogVerbosity::Warning) > 0;
		if (!bReported && FPlatformTime::Seconds() - State->Start < 60.0)
		{
			return false;
		}
		TestTrue(FString::Printf(TEXT("within 60 s the user hears that Blender did not import (log: %s)"), *State->Log->Text()), bReported);
		State->Finish();
		return true;
	}));
	return true;
}

// BUG: a Blender that is importing (a long live import) stops beating until it is done; Unreal drops it after 15 s although
// its heartbeat says "busy", so the next export goes to a second Blender on the same file (and the open-elsewhere dialog
// says that Blender is "not running TriaxisArmory"). A stand-in Blender process with a busy, 40 s old heartbeat.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTriaxisArmoryEdgeBusyTest, "TriaxisArmory.Edge.BusyLiveBlender", TRIAXIS_TEST_FLAGS)
bool FTriaxisArmoryEdgeBusyTest::RunTest(const FString& Parameters)
{
	using namespace TriaxisArmoryEdgeLocals;
	const FString Exe = GetDefault<UTriaxisArmorySettings>()->ResolveBlenderExecutable();
	if (Exe.IsEmpty())
	{
		AddWarning(TEXT("No Blender installed: skipped."));
		return true;
	}
	FTriaxisArmoryBridge& Bridge = FTriaxisArmoryBridge::Get();
	const FString BridgeDir = FPaths::Combine(EdgeRoot(), TEXT("BusyBridge"));
	IFileManager::Get().DeleteDirectory(*BridgeDir, false, true);
	Bridge.SetBridgeDirOverride(BridgeDir);
	ON_SCOPE_EXIT { Bridge.SetBridgeDirOverride(FString()); };
	const FString Blend = FPaths::Combine(EdgeRoot(), TEXT("Busy"), TEXT("Busy.blend"));
	uint32 Pid = 0;
	FProcHandle Handle = FPlatformProcess::CreateProc(*Exe, TEXT("-b --factory-startup --python-expr \"import time; time.sleep(30)\""), false, true, true, &Pid, 0, nullptr, nullptr, nullptr);
	if (!TestTrue(TEXT("stand-in Blender started"), Handle.IsValid() && Pid != 0))
	{
		return false;
	}
	ON_SCOPE_EXIT
	{
		FPlatformProcess::TerminateProc(Handle, true);
		FPlatformProcess::CloseProc(Handle);
	};
	auto Beat = [&](double Age, bool bBusy)
	{
		const TSharedRef<FJsonObject> Info = MakeShared<FJsonObject>();
		Info->SetNumberField(TEXT("pid"), Pid);
		Info->SetStringField(TEXT("file"), Blend);
		Info->SetNumberField(TEXT("time"), double(FDateTime::UtcNow().ToUnixTimestamp()) - Age);
		Info->SetBoolField(TEXT("background"), false);
		Info->SetBoolField(TEXT("busy"), bBusy);
		FString Text;
		FJsonSerializer::Serialize(Info, TJsonWriterFactory<>::Create(&Text));
		FFileHelper::SaveStringToFile(Text, *FPaths::Combine(Bridge.GetBlendersDir(), FString::Printf(TEXT("%u.json"), Pid)));
	};
	Beat(40.0, false);
	TestEqual(TEXT("an idle Blender silent for 40 s is gone"), Bridge.FindLiveBlender(Blend), 0);
	Beat(40.0, true);
	TestEqual(TEXT("a Blender busy importing for 40 s still has the file open"), Bridge.FindLiveBlender(Blend), int32(Pid));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
