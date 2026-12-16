// Copyright Diamond Era Games. Licensed under the GNU General Public License v3.0 or later (see LICENSE).

#include "TriaxisArmoryExporter.h"

#include "TriaxisArmoryMeshFile.h"
#include "TriaxisArmorySettings.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Dom/JsonObject.h"
#include "Engine/EngineTypes.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/SkeletalMeshSocket.h"
#include "Engine/SkinnedAssetCommon.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshSocket.h"
#include "Engine/Texture.h"
#include "HAL/FileManager.h"
#include "ImageCore.h"
#include "ImageCoreUtils.h"
#include "ImageUtils.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialParameters.h"
#include "MeshDescription.h"
#include "Misc/App.h"
#include "Misc/DateTime.h"
#include "Misc/EngineVersion.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Misc/ScopedSlowTask.h"
#include "Misc/SecureHash.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "StaticMeshAttributes.h"
#include "StaticMeshOperations.h"

#define LOCTEXT_NAMESPACE "TriaxisArmory"

// ---------------------------------------------------------------------------------------------------------------------
// Categories
// ---------------------------------------------------------------------------------------------------------------------
FString TriaxisArmoryCategory::Id(ETriaxisArmoryCategory Category)
{
	switch (Category)
	{
	case ETriaxisArmoryCategory::Weapons: return TEXT("weapons");
	case ETriaxisArmoryCategory::Scopes: return TEXT("scopes");
	case ETriaxisArmoryCategory::LasersLights: return TEXT("lasers_lights");
	case ETriaxisArmoryCategory::Underbarrels: return TEXT("underbarrels");
	case ETriaxisArmoryCategory::Stocks: return TEXT("stocks");
	case ETriaxisArmoryCategory::Grips: return TEXT("grips");
	case ETriaxisArmoryCategory::Muzzles: return TEXT("muzzles");
	default: return TEXT("other");
	}
}

FText TriaxisArmoryCategory::MenuLabel(ETriaxisArmoryCategory Category)
{
	switch (Category)
	{
	case ETriaxisArmoryCategory::Weapons: return LOCTEXT("ExportWeapons", "Export Weapons to Blender");
	case ETriaxisArmoryCategory::Scopes: return LOCTEXT("ExportScopes", "Export Scopes to Blender");
	case ETriaxisArmoryCategory::LasersLights: return LOCTEXT("ExportLasers", "Export Lasers/Lights to Blender");
	case ETriaxisArmoryCategory::Underbarrels: return LOCTEXT("ExportUnderbarrels", "Export Underbarrels to Blender");
	case ETriaxisArmoryCategory::Stocks: return LOCTEXT("ExportStocks", "Export Stocks to Blender");
	case ETriaxisArmoryCategory::Grips: return LOCTEXT("ExportGrips", "Export Grips to Blender");
	case ETriaxisArmoryCategory::Muzzles: return LOCTEXT("ExportMuzzles", "Export Muzzles to Blender");
	default: return LOCTEXT("ExportOther", "Export Other to Blender");
	}
}

FText TriaxisArmoryCategory::Tooltip(ETriaxisArmoryCategory Category)
{
	switch (Category)
	{
	case ETriaxisArmoryCategory::Weapons:
		return LOCTEXT("ExportWeaponsTip", "Send the selected weapons to a Blender file you pick (a new or an existing .blend).\nEach weapon sits at the origin with its own action: pick an action in Blender's Action Editor and that weapon shows.\nNo keyframes are added.");
	case ETriaxisArmoryCategory::Scopes:
		return LOCTEXT("ExportScopesTip", "Send the selected meshes to a Blender file as scopes.\nEvery weapon in that file gets a copy, placed above the weapon so you can grab it easily.");
	case ETriaxisArmoryCategory::LasersLights:
		return LOCTEXT("ExportLasersTip", "Send the selected meshes to a Blender file as lasers and lights.\nEvery weapon in that file gets a copy, placed to the right of the weapon.");
	case ETriaxisArmoryCategory::Underbarrels:
		return LOCTEXT("ExportUnderbarrelsTip", "Send the selected meshes to a Blender file as underbarrel attachments (foregrips, launchers, bipods).\nEvery weapon in that file gets a copy, placed under the front of the weapon.");
	case ETriaxisArmoryCategory::Stocks:
		return LOCTEXT("ExportStocksTip", "Send the selected meshes to a Blender file as stocks.\nEvery weapon in that file gets a copy, placed behind the weapon.");
	case ETriaxisArmoryCategory::Grips:
		return LOCTEXT("ExportGripsTip", "Send the selected meshes to a Blender file as grips.\nEvery weapon in that file gets a copy, placed under the back of the weapon.");
	case ETriaxisArmoryCategory::Muzzles:
		return LOCTEXT("ExportMuzzlesTip", "Send the selected meshes to a Blender file as muzzle devices (suppressors, brakes, flash hiders).\nEvery weapon in that file gets a copy, placed in front of its muzzle.");
	default:
		return LOCTEXT("ExportOtherTip", "Send the selected meshes to a Blender file as other attachments (magazines, rails, anything else).\nEvery weapon in that file gets a copy, placed to the left of the weapon.");
	}
}

FString TriaxisArmoryCategory::Plural(ETriaxisArmoryCategory Category)
{
	switch (Category)
	{
	case ETriaxisArmoryCategory::Weapons: return TEXT("weapon(s)");
	case ETriaxisArmoryCategory::Scopes: return TEXT("scope(s)");
	case ETriaxisArmoryCategory::LasersLights: return TEXT("laser(s)/light(s)");
	case ETriaxisArmoryCategory::Underbarrels: return TEXT("underbarrel(s)");
	case ETriaxisArmoryCategory::Stocks: return TEXT("stock(s)");
	case ETriaxisArmoryCategory::Grips: return TEXT("grip(s)");
	case ETriaxisArmoryCategory::Muzzles: return TEXT("muzzle device(s)");
	default: return TEXT("other attachment(s)");
	}
}

bool TriaxisArmoryCategory::IsAttachment(ETriaxisArmoryCategory Category)
{
	return Category != ETriaxisArmoryCategory::Weapons && Category != ETriaxisArmoryCategory::Num;
}

// ---------------------------------------------------------------------------------------------------------------------
// Helpers
// ---------------------------------------------------------------------------------------------------------------------
namespace TriaxisArmoryExportLocals
{
	TArray<TSharedPtr<FJsonValue>> Numbers(const double* Values, int32 Num)
	{
		TArray<TSharedPtr<FJsonValue>> Result;
		for (int32 Index = 0; Index < Num; ++Index)
		{
			Result.Add(MakeShared<FJsonValueNumber>(Values[Index]));
		}
		return Result;
	}

	TArray<TSharedPtr<FJsonValue>> Color(const FLinearColor& Value)
	{
		const double Values[4] = { Value.R, Value.G, Value.B, Value.A };
		return Numbers(Values, 4);
	}

	bool SaveJson(const TSharedRef<FJsonObject>& Object, const FString& Path)
	{
		FString Text;
		const TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&Text);
		if (!FJsonSerializer::Serialize(Object, Writer))
		{
			return false;
		}
		const FString TempPath = Path + TEXT(".tmp");
		if (!FFileHelper::SaveStringToFile(Text, *TempPath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
		{
			return false;
		}
		return IFileManager::Get().Move(*Path, *TempPath, true, true);
	}

	FString Simplified(const FString& Name)
	{
		FString Result;
		for (const TCHAR Char : Name.ToLower())
		{
			if (FChar::IsAlnum(Char))
			{
				Result.AppendChar(Char);
			}
		}
		return Result;
	}

	/** A parameter that never holds one of the surface's own maps (a detail normal, a mask, noise, a tint). */
	bool IsExcludedParameter(const FString& ParameterName)
	{
		const FString N = Simplified(ParameterName);
		return N.Contains(TEXT("detail")) || N.Contains(TEXT("mask")) || N.Contains(TEXT("noise")) || N.Contains(TEXT("tint"));
	}

	/** A material parameter's meaning from its name ("BaseColor", "Normal Map", "ORM", ...), empty when unknown. */
	FString KindFromParameter(const FString& ParameterName)
	{
		const FString N = Simplified(ParameterName);
		if (IsExcludedParameter(ParameterName))
		{
			return FString();
		}
		if (N.Contains(TEXT("normal")) || N == TEXT("nrm") || N == TEXT("nm"))
		{
			return TEXT("normal");
		}
		if (N == TEXT("orm") || N == TEXT("arm") || N.EndsWith(TEXT("orm")) || N.Contains(TEXT("occlusionroughnessmetal")) || N.Contains(TEXT("aoroughnessmetal")))
		{
			return TEXT("orm");
		}
		if (N.Contains(TEXT("emiss")) || N.Contains(TEXT("emit")) || N.Contains(TEXT("glow")))
		{
			return TEXT("emissive");
		}
		if (N.Contains(TEXT("basecolor")) || N.Contains(TEXT("basecolour")) || N.Contains(TEXT("albedo")) || N.Contains(TEXT("diffuse"))
			|| N == TEXT("color") || N == TEXT("colour") || N == TEXT("maintex") || N == TEXT("bc") || N == TEXT("texture"))
		{
			return TEXT("base_color");
		}
		if (N.Contains(TEXT("rough")))
		{
			return TEXT("roughness");
		}
		if (N.Contains(TEXT("metal")))
		{
			return TEXT("metallic");
		}
		if (N.Contains(TEXT("ambientocclusion")) || N == TEXT("ao") || N.Contains(TEXT("occlusion")))
		{
			return TEXT("ao");
		}
		return FString();
	}

	/** A texture's meaning from its asset name's last token (T_Gun_D, T_Gun_Normal, T_Gun_ORM, ...). */
	FString KindFromTextureName(const FString& TextureName)
	{
		TArray<FString> Tokens;
		TextureName.ToLower().ParseIntoArray(Tokens, TEXT("_"), true);
		if (Tokens.Num() == 0)
		{
			return FString();
		}
		const FString Last = Tokens.Last();
		static const TMap<FString, FString> Suffixes = {
			{ TEXT("d"), TEXT("base_color") }, { TEXT("bc"), TEXT("base_color") }, { TEXT("basecolor"), TEXT("base_color") },
			{ TEXT("albedo"), TEXT("base_color") }, { TEXT("alb"), TEXT("base_color") }, { TEXT("diffuse"), TEXT("base_color") },
			{ TEXT("diff"), TEXT("base_color") }, { TEXT("col"), TEXT("base_color") }, { TEXT("color"), TEXT("base_color") },
			{ TEXT("c"), TEXT("base_color") }, { TEXT("a"), TEXT("base_color") },
			{ TEXT("n"), TEXT("normal") }, { TEXT("nrm"), TEXT("normal") }, { TEXT("normal"), TEXT("normal") }, { TEXT("nor"), TEXT("normal") },
			{ TEXT("nm"), TEXT("normal") }, { TEXT("norm"), TEXT("normal") },
			{ TEXT("r"), TEXT("roughness") }, { TEXT("rough"), TEXT("roughness") }, { TEXT("roughness"), TEXT("roughness") },
			{ TEXT("m"), TEXT("metallic") }, { TEXT("metal"), TEXT("metallic") }, { TEXT("metallic"), TEXT("metallic") }, { TEXT("metalness"), TEXT("metallic") },
			{ TEXT("orm"), TEXT("orm") }, { TEXT("arm"), TEXT("orm") },
			{ TEXT("ao"), TEXT("ao") }, { TEXT("occlusion"), TEXT("ao") },
			{ TEXT("e"), TEXT("emissive") }, { TEXT("emissive"), TEXT("emissive") }, { TEXT("emission"), TEXT("emissive") }, { TEXT("emit"), TEXT("emissive") },
		};
		if (const FString* Kind = Suffixes.Find(Last))
		{
			return *Kind;
		}
		return FString();
	}

	/** Writes textures as PNG into the cache folder, once per texture version. */
	class FTextureWriter
	{
	public:
		FTextureWriter(const FString& InCacheDir, int32 InMaxSize) : CacheDir(InCacheDir), MaxSize(InMaxSize) {}

		bool IsEnabled() const { return !CacheDir.IsEmpty(); }
		int32 NumWritten() const { return Written; }

		/**
		 * The PNG of Texture (absolute path), empty when it has no source pixels to send. bColor: Blender reads it as sRGB
		 * (base color, emissive), so pixels Unreal keeps linear (16-bit, float) are written as 8-bit sRGB.
		 */
		FString Write(UTexture* Texture, bool bColor)
		{
			if (!IsEnabled() || !Texture)
			{
				return FString();
			}
			const TPair<UTexture*, bool> MapKey(Texture, bColor);
			if (const FString* Done = Paths.Find(MapKey))
			{
				return *Done;
			}
			FString Result;
#if WITH_EDITORONLY_DATA
			if (Texture->Source.IsValid())
			{
				const ERawImageFormat::Type SourceFormat = FImageCoreUtils::ConvertToRawImageFormat(Texture->Source.GetFormat());
				const bool bLinearToSRGB = bColor && !ERawImageFormat::GetFormatNeedsGammaSpace(SourceFormat);
				const FString Key = FString::Printf(TEXT("%s|%s|%d%s"), *Texture->GetPathName(), *Texture->Source.GetId().ToString(), MaxSize,
					bLinearToSRGB ? TEXT("|srgb8") : TEXT(""));
				const FString File = FString::Printf(TEXT("%s_%08x.png"), *Texture->GetName(), FCrc::StrCrc32(*Key));
				const FString Path = FPaths::Combine(CacheDir, File);
				if (FPaths::FileExists(Path))
				{
					IFileManager::Get().SetTimeStamp(*Path, FDateTime::UtcNow());
					Result = Path;
				}
				else
				{
					FImage Image;
					if (Texture->Source.GetMipImage(Image, 0, 0, 0))
					{
						if (MaxSize > 0 && FMath::Max(Image.SizeX, Image.SizeY) > MaxSize)
						{
							const double Scale = double(MaxSize) / double(FMath::Max(Image.SizeX, Image.SizeY));
							FImageCore::ResizeImageInPlace(Image, FMath::Max(1, FMath::RoundToInt(Image.SizeX * Scale)), FMath::Max(1, FMath::RoundToInt(Image.SizeY * Scale)));
						}
						if (bLinearToSRGB)
						{
							// Unreal treats 16-bit and float pixels as linear; Blender reads a color map as sRGB.
							Image.ChangeFormat(ERawImageFormat::BGRA8, EGammaSpace::sRGB);
						}
						else if (ERawImageFormat::IsHDR(Image.Format))
						{
							Image.ChangeFormat(ERawImageFormat::RGBA16, EGammaSpace::Linear);
						}
						IFileManager::Get().MakeDirectory(*CacheDir, true);
						const FString Temp = Path + TEXT(".tmp.png");
						bool bSaved = FImageUtils::SaveImageByExtension(*Temp, Image, -1);
						if (!bSaved)
						{
							Image.ChangeFormat(ERawImageFormat::BGRA8, Texture->SRGB ? EGammaSpace::sRGB : EGammaSpace::Linear);
							bSaved = FImageUtils::SaveImageByExtension(*Temp, Image, -1);
						}
						if (bSaved && IFileManager::Get().Move(*Path, *Temp, true, true))
						{
							Result = Path;
							++Written;
						}
						else
						{
							IFileManager::Get().Delete(*Temp);
						}
					}
				}
			}
#endif
			Paths.Add(MapKey, Result);
			return Result;
		}

	private:
		FString CacheDir;
		int32 MaxSize = 0;
		int32 Written = 0;
		TMap<TPair<UTexture*, bool>, FString> Paths;
	};

	/** One material slot for Blender: its textures by kind and the values that stand in for missing ones. */
	TSharedRef<FJsonObject> DescribeMaterial(UMaterialInterface* Material, const FName SlotName, FTextureWriter& Textures)
	{
		const TSharedRef<FJsonObject> Entry = MakeShared<FJsonObject>();
		Entry->SetStringField(TEXT("slot"), SlotName.ToString());
		Entry->SetStringField(TEXT("material"), Material ? Material->GetPathName() : FString());
		Entry->SetStringField(TEXT("material_name"), Material ? Material->GetName() : SlotName.ToString());
		if (!Material)
		{
			return Entry;
		}

		TMap<FString, UTexture*> ByKind;
		auto Offer = [&ByKind](const FString& Kind, UTexture* Texture)
		{
			if (!Kind.IsEmpty() && Texture && !ByKind.Contains(Kind))
			{
				ByKind.Add(Kind, Texture);
			}
		};
		TSet<UTexture*> Excluded;
		auto KindOf = [&Excluded](const FString& ParameterName, UTexture* Texture)
		{
			if (!ParameterName.IsEmpty() && IsExcludedParameter(ParameterName))
			{
				Excluded.Add(Texture);   // a detail normal or a mask: neither its compression nor its name makes it a main map
				return FString();
			}
			if (ParameterName.IsEmpty() && Texture && Excluded.Contains(Texture))
			{
				return FString();   // the used-textures fallback does not bring an excluded one back
			}
			if (Texture && Texture->CompressionSettings == TC_Normalmap)
			{
				return FString(TEXT("normal"));
			}
			FString Kind = KindFromParameter(ParameterName);
			if (Kind.IsEmpty() && Texture)
			{
				Kind = KindFromTextureName(Texture->GetName());
			}
			if (Kind == TEXT("base_color") && Texture && !Texture->SRGB && Texture->CompressionSettings != TC_Default)
			{
				return FString();   // a linear mask named like a color: not trusted as base color
			}
			return Kind;
		};

		TArray<FMaterialParameterInfo> Infos;
		TArray<FGuid> Ids;
		Material->GetAllTextureParameterInfo(Infos, Ids);
		for (const FMaterialParameterInfo& Info : Infos)
		{
			UTexture* Texture = nullptr;
			if (Material->GetTextureParameterValue(Info, Texture) && Texture)
			{
				Offer(KindOf(Info.Name.ToString(), Texture), Texture);
			}
		}
		if (ByKind.Num() == 0)
		{
			TArray<UTexture*> Used;
			Material->GetUsedTextures(Used);
			for (UTexture* Texture : Used)
			{
				Offer(KindOf(FString(), Texture), Texture);
			}
		}

		const TSharedRef<FJsonObject> TextureObject = MakeShared<FJsonObject>();
		for (const TPair<FString, UTexture*>& Pair : ByKind)
		{
			if (Pair.Key == TEXT("ao"))
			{
				continue;   // Blender's Principled BSDF has no occlusion input
			}
			const FString Path = Textures.Write(Pair.Value, Pair.Key == TEXT("base_color") || Pair.Key == TEXT("emissive"));
			if (!Path.IsEmpty())
			{
				TextureObject->SetStringField(Pair.Key, Path);
				if (Pair.Key == TEXT("normal"))
				{
					// Unreal normal maps are DirectX style (green down); Blender wants OpenGL style unless the source already is.
					Entry->SetBoolField(TEXT("normal_flip_green"), !Pair.Value->bFlipGreenChannel);
				}
			}
		}
		Entry->SetObjectField(TEXT("textures"), TextureObject);

		Infos.Reset();
		Ids.Reset();
		Material->GetAllVectorParameterInfo(Infos, Ids);
		for (const FMaterialParameterInfo& Info : Infos)
		{
			FLinearColor Value;
			if (!Material->GetVectorParameterValue(Info, Value))
			{
				continue;
			}
			const FString N = Simplified(Info.Name.ToString());
			if (N.Contains(TEXT("tint")) && !Entry->HasField(TEXT("base_color_tint")) && (N.Contains(TEXT("base")) || N.Contains(TEXT("color")) || N == TEXT("tint")))
			{
				Entry->SetArrayField(TEXT("base_color_tint"), Color(Value));
			}
			else if ((N == TEXT("basecolor") || N == TEXT("color") || N == TEXT("albedo") || N == TEXT("diffuse") || N == TEXT("basecolour") || N == TEXT("colour"))
				&& !Entry->HasField(TEXT("base_color_value")))
			{
				Entry->SetArrayField(TEXT("base_color_value"), Color(Value));
			}
		}
		Infos.Reset();
		Ids.Reset();
		Material->GetAllScalarParameterInfo(Infos, Ids);
		for (const FMaterialParameterInfo& Info : Infos)
		{
			float Value = 0.0f;
			if (!Material->GetScalarParameterValue(Info, Value))
			{
				continue;
			}
			const FString N = Simplified(Info.Name.ToString());
			if ((N == TEXT("roughness") || N == TEXT("rough")) && !Entry->HasField(TEXT("roughness_value")))
			{
				Entry->SetNumberField(TEXT("roughness_value"), Value);
			}
			else if ((N == TEXT("metallic") || N == TEXT("metalness") || N == TEXT("metal")) && !Entry->HasField(TEXT("metallic_value")))
			{
				Entry->SetNumberField(TEXT("metallic_value"), Value);
			}
			else if (N == TEXT("opacity") && !Entry->HasField(TEXT("opacity_value")))
			{
				Entry->SetNumberField(TEXT("opacity_value"), Value);
			}
		}

		const EBlendMode Blend = Material->GetBlendMode();
		Entry->SetStringField(TEXT("blend_mode"), Blend == BLEND_Opaque ? TEXT("opaque") : (Blend == BLEND_Masked ? TEXT("masked") : TEXT("translucent")));
		return Entry;
	}

	UMaterialInterface* StaticSectionMaterial(const UStaticMesh* Mesh, int32 Section)
	{
		const int32 MaterialIndex = Mesh->GetSectionInfoMap().Get(0, Section).MaterialIndex;
		const TArray<FStaticMaterial>& Materials = Mesh->GetStaticMaterials();
		return Materials.IsValidIndex(MaterialIndex) ? Materials[MaterialIndex].MaterialInterface.Get() : nullptr;
	}

	UMaterialInterface* SkeletalGroupMaterial(const USkeletalMesh* Mesh, FName SlotName, int32 Group)
	{
		const TArray<FSkeletalMaterial>& Materials = Mesh->GetMaterials();
		for (const FSkeletalMaterial& Material : Materials)
		{
			if (SlotName != NAME_None && (Material.ImportedMaterialSlotName == SlotName || Material.MaterialSlotName == SlotName))
			{
				return Material.MaterialInterface;
			}
		}
		const FSkeletalMeshLODInfo* Info = Mesh->GetLODInfo(0);
		int32 Index = Group;
		if (Info && Info->LODMaterialMap.IsValidIndex(Group) && Info->LODMaterialMap[Group] != INDEX_NONE)
		{
			Index = Info->LODMaterialMap[Group];
		}
		return Materials.IsValidIndex(Index) ? Materials[Index].MaterialInterface.Get() : nullptr;
	}

	/** LOD0 as the mesh build sees it: compacted, build scale applied, missing normals made (all of them when the build recomputes). */
	void PrepareStatic(const UStaticMesh* Mesh, FMeshDescription& MeshDescription)
	{
		if (MeshDescription.NeedsCompact())
		{
			FElementIDRemappings Remappings;
			MeshDescription.Compact(Remappings);
		}
		const FMeshBuildSettings& Build = Mesh->GetSourceModel(0).BuildSettings;
		if (!Build.BuildScale3D.Equals(FVector::OneVector))
		{
			FStaticMeshOperations::ApplyTransform(MeshDescription, FTransform(FQuat::Identity, FVector::ZeroVector, Build.BuildScale3D), true);
		}
		FStaticMeshOperations::ComputeTriangleTangentsAndNormals(MeshDescription, 0.0f);
		EComputeNTBsFlags Flags = EComputeNTBsFlags::BlendOverlappingNormals;
		Flags |= Build.bComputeWeightedNormals ? EComputeNTBsFlags::WeightedNTBs : EComputeNTBsFlags::None;
		Flags |= Build.bRecomputeNormals ? EComputeNTBsFlags::Normals : EComputeNTBsFlags::None;
		Flags |= Build.bUseMikkTSpace ? EComputeNTBsFlags::UseMikkTSpace : EComputeNTBsFlags::None;
		FStaticMeshOperations::ComputeTangentsAndNormals(MeshDescription, Flags);
	}

	void PrepareSkeletal(const USkeletalMesh* Mesh, FMeshDescription& MeshDescription)
	{
		if (MeshDescription.NeedsCompact())
		{
			FElementIDRemappings Remappings;
			MeshDescription.Compact(Remappings);
		}
		const FSkeletalMeshLODInfo* Info = Mesh->GetLODInfo(0);
		FStaticMeshOperations::ComputeTriangleTangentsAndNormals(MeshDescription, 0.0f);
		EComputeNTBsFlags Flags = EComputeNTBsFlags::BlendOverlappingNormals;
		if (Info)
		{
			Flags |= Info->BuildSettings.bComputeWeightedNormals ? EComputeNTBsFlags::WeightedNTBs : EComputeNTBsFlags::None;
			Flags |= Info->BuildSettings.bRecomputeNormals ? EComputeNTBsFlags::Normals : EComputeNTBsFlags::None;
			Flags |= Info->BuildSettings.bUseMikkTSpace ? EComputeNTBsFlags::UseMikkTSpace : EComputeNTBsFlags::None;
		}
		FStaticMeshOperations::ComputeTangentsAndNormals(MeshDescription, Flags);
	}

	/** Writes one mesh (and its materials, sockets) as an item; false with OutError when it has no usable LOD0. */
	bool WriteMesh(UObject* Asset, const FString& ExportDir, const FString& FileName, FTextureWriter& Textures, const TSharedRef<FJsonObject>& Item, FString& OutError)
	{
		FMeshDescription MeshDescription;
		FTriaxisMeshData Data;
		TArray<int32> VertexIndex;
		TArray<TSharedPtr<FJsonValue>> Sockets;
		TArray<TSharedPtr<FJsonValue>> Materials;
		if (UStaticMesh* Static = Cast<UStaticMesh>(Asset))
		{
			if (!Static->IsSourceModelValid(0) || !Static->CloneMeshDescription(0, MeshDescription))
			{
				OutError = TEXT("it has no LOD0 source geometry (cooked or generated content)");
				return false;
			}
			PrepareStatic(Static, MeshDescription);
			TriaxisArmoryMesh::FromMeshDescription(MeshDescription, Data, &VertexIndex);
			for (int32 Group = 0; Group < Data.Groups.Num(); ++Group)
			{
				UMaterialInterface* Material = StaticSectionMaterial(Static, Group);
				Data.Groups[Group].MaterialPath = Material ? Material->GetPathName() : FString();
				Materials.Add(MakeShared<FJsonValueObject>(DescribeMaterial(Material, Data.Groups[Group].SlotName, Textures)));
			}
			for (const UStaticMeshSocket* Socket : Static->Sockets)
			{
				if (!Socket)
				{
					continue;
				}
				double Matrix[16];
				TriaxisArmoryMesh::TransformToBlenderMatrix(FTransform(Socket->RelativeRotation, Socket->RelativeLocation, Socket->RelativeScale), Matrix);
				const TSharedRef<FJsonObject> Entry = MakeShared<FJsonObject>();
				Entry->SetStringField(TEXT("name"), Socket->SocketName.ToString());
				Entry->SetStringField(TEXT("bone"), FString());
				Entry->SetArrayField(TEXT("matrix"), Numbers(Matrix, 16));
				Sockets.Add(MakeShared<FJsonValueObject>(Entry));
			}
			Item->SetStringField(TEXT("type"), TEXT("static"));
		}
		else if (USkeletalMesh* Skeletal = Cast<USkeletalMesh>(Asset))
		{
			if (!Skeletal->HasMeshDescription(0) || !Skeletal->CloneMeshDescription(0, MeshDescription))
			{
				OutError = TEXT("it has no LOD0 source geometry (cooked or generated content)");
				return false;
			}
			PrepareSkeletal(Skeletal, MeshDescription);
			TriaxisArmoryMesh::FromMeshDescription(MeshDescription, Data, &VertexIndex);
			TriaxisArmoryMesh::AddSkin(MeshDescription, Skeletal->GetRefSkeleton(), VertexIndex, Data);
			for (int32 Group = 0; Group < Data.Groups.Num(); ++Group)
			{
				UMaterialInterface* Material = SkeletalGroupMaterial(Skeletal, Data.Groups[Group].SlotName, Group);
				Data.Groups[Group].MaterialPath = Material ? Material->GetPathName() : FString();
				Materials.Add(MakeShared<FJsonValueObject>(DescribeMaterial(Material, Data.Groups[Group].SlotName, Textures)));
			}
			const FReferenceSkeleton& Skeleton = Skeletal->GetRefSkeleton();
			const TArray<FTransform> Global = TriaxisArmoryMesh::ComponentSpaceRefPose(Skeleton);
			for (const USkeletalMeshSocket* Socket : Skeletal->GetActiveSocketList())
			{
				if (!Socket)
				{
					continue;
				}
				const int32 Bone = Skeleton.FindRawBoneIndex(Socket->BoneName);
				const FTransform BoneTransform = Global.IsValidIndex(Bone) ? Global[Bone] : FTransform::Identity;
				double Matrix[16];
				TriaxisArmoryMesh::TransformToBlenderMatrix(Socket->GetSocketLocalTransform() * BoneTransform, Matrix);
				const TSharedRef<FJsonObject> Entry = MakeShared<FJsonObject>();
				Entry->SetStringField(TEXT("name"), Socket->SocketName.ToString());
				Entry->SetStringField(TEXT("bone"), Global.IsValidIndex(Bone) ? Socket->BoneName.ToString() : FString());
				Entry->SetArrayField(TEXT("matrix"), Numbers(Matrix, 16));
				Sockets.Add(MakeShared<FJsonValueObject>(Entry));
			}
			Item->SetStringField(TEXT("type"), TEXT("skeletal"));
			Item->SetNumberField(TEXT("bones"), Data.Bones.Num());
		}
		else
		{
			OutError = TEXT("not a static or skeletal mesh");
			return false;
		}
		if (Data.FaceSizes.Num() == 0)
		{
			OutError = TEXT("its LOD0 has no faces");
			return false;
		}
		const FString Path = FPaths::Combine(ExportDir, FileName);
		if (!TriaxisArmoryMesh::Write(Path, Data, OutError))
		{
			return false;
		}
		// Blender keeps a mesh whose id did not change (and what was done to it there): the file's hash plus its materials.
		const FString FileHash = LexToString(FMD5Hash::HashFile(*Path));
		FString Slots;
		for (const FTriaxisMeshGroup& Group : Data.Groups)
		{
			Slots += TEXT("|") + Group.MaterialPath;
		}
		Item->SetStringField(TEXT("asset"), Asset->GetPathName());
		Item->SetStringField(TEXT("asset_name"), Asset->GetName());
		Item->SetStringField(TEXT("mesh_file"), FileName);
		Item->SetStringField(TEXT("source_id"), FString::Printf(TEXT("%s-%08x"), *FileHash, FCrc::StrCrc32(*Slots)));
		Item->SetNumberField(TEXT("vertices"), Data.Positions.Num());
		Item->SetNumberField(TEXT("faces"), Data.FaceSizes.Num());
		Item->SetNumberField(TEXT("dropped_faces"), Data.DroppedFaces);
		Item->SetArrayField(TEXT("materials"), Materials);
		Item->SetArrayField(TEXT("sockets"), Sockets);
		return true;
	}

	/** <Name>_Glass / <Name>_Lens next to Asset (same folder), when they exist. */
	TArray<UObject*> CompanionParts(const UObject* Asset)
	{
		TArray<UObject*> Result;
		const FString PackagePath = FPackageName::GetLongPackagePath(Asset->GetOutermost()->GetName());
		const IAssetRegistry& Registry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
		for (const TCHAR* Suffix : { TEXT("_Glass"), TEXT("_Lens") })
		{
			const FString Name = Asset->GetName() + Suffix;
			const FSoftObjectPath Path(FString::Printf(TEXT("%s/%s.%s"), *PackagePath, *Name, *Name));
			const FAssetData Data = Registry.GetAssetByObjectPath(Path);
			if (Data.IsValid() && FTriaxisArmoryExporter::IsExportable(Data))
			{
				if (UObject* Loaded = Data.GetAsset())
				{
					Result.Add(Loaded);
				}
			}
		}
		return Result;
	}

	bool IsCompanionName(const FString& Name)
	{
		return Name.EndsWith(TEXT("_Glass")) || Name.EndsWith(TEXT("_Lens"));
	}
}

// ---------------------------------------------------------------------------------------------------------------------
// The exporter
// ---------------------------------------------------------------------------------------------------------------------
bool FTriaxisArmoryExporter::IsExportable(const FAssetData& Asset)
{
	const FTopLevelAssetPath Class = Asset.AssetClassPath;
	return Class == UStaticMesh::StaticClass()->GetClassPathName() || Class == USkeletalMesh::StaticClass()->GetClassPathName();
}

FString FTriaxisArmoryExporter::DisplayName(const FString& AssetName)
{
	for (const TCHAR* Prefix : { TEXT("SKM_"), TEXT("SK_"), TEXT("SM_"), TEXT("S_") })
	{
		if (AssetName.StartsWith(Prefix, ESearchCase::IgnoreCase) && AssetName.Len() > FCString::Strlen(Prefix))
		{
			return AssetName.Mid(FCString::Strlen(Prefix));
		}
	}
	return AssetName;
}

void FTriaxisArmoryExporter::CollectMeshes(const TArray<FAssetData>& Assets, TArray<UObject*>& OutMeshes, TArray<FString>& OutNotes)
{
	int32 Skipped = 0;
	for (const FAssetData& Asset : Assets)
	{
		if (!IsExportable(Asset))
		{
			++Skipped;
			continue;
		}
		if (UObject* Loaded = Asset.GetAsset())
		{
			OutMeshes.AddUnique(Loaded);
		}
	}
	if (Skipped > 0)
	{
		OutNotes.Add(FString::Printf(TEXT("%d selected asset(s) are not static or skeletal meshes and were left out."), Skipped));
	}
}

bool FTriaxisArmoryExporter::Export(const TArray<UObject*>& Meshes, ETriaxisArmoryCategory Category, const FString& ExportDir, const FString& TextureCacheDir,
	FTriaxisArmoryExportResult& OutResult, bool bShowProgress)
{
	using namespace TriaxisArmoryExportLocals;
	const UTriaxisArmorySettings& Settings = *GetDefault<UTriaxisArmorySettings>();
	OutResult.ExportDir = ExportDir;
	if (!IFileManager::Get().MakeDirectory(*ExportDir, true))
	{
		OutResult.Errors.Add(FString::Printf(TEXT("Cannot create %s"), *ExportDir));
		return false;
	}

	// Weapons: a <name>_Glass picked together with <name> from the same folder rides on it (CompanionParts finds it there)
	// instead of being a weapon of its own. One from another folder is not that weapon's companion: it stays an item.
	auto FolderAndName = [](const UObject* Mesh, const FString& Name)
	{
		return FPackageName::GetLongPackagePath(Mesh->GetOutermost()->GetName()) / Name;
	};
	TArray<UObject*> Items;
	TSet<FString> Names;
	for (UObject* Mesh : Meshes)
	{
		if (Mesh)
		{
			Names.Add(FolderAndName(Mesh, Mesh->GetName()));
		}
	}
	for (UObject* Mesh : Meshes)
	{
		if (!Mesh)
		{
			continue;
		}
		if (Category == ETriaxisArmoryCategory::Weapons && Settings.bIncludeGlassParts && IsCompanionName(Mesh->GetName()))
		{
			FString Base = Mesh->GetName();
			Base.RemoveFromEnd(TEXT("_Glass"));
			Base.RemoveFromEnd(TEXT("_Lens"));
			if (Names.Contains(FolderAndName(Mesh, Base)))
			{
				continue;
			}
		}
		Items.Add(Mesh);
	}

	FTextureWriter Textures(Settings.bExportTextures ? TextureCacheDir : FString(), Settings.MaxTextureSize);
	FScopedSlowTask Task(float(Items.Num() + 1), FText::Format(LOCTEXT("Exporting", "TriaxisArmory: exporting {0} {1}"), Items.Num(), FText::FromString(TriaxisArmoryCategory::Plural(Category))));
	if (bShowProgress)
	{
		Task.MakeDialog(true);
	}

	TArray<TSharedPtr<FJsonValue>> ItemValues;
	for (int32 Index = 0; Index < Items.Num(); ++Index)
	{
		UObject* Asset = Items[Index];
		Task.EnterProgressFrame(1.0f, FText::Format(LOCTEXT("ExportingOne", "Exporting {0}"), FText::FromString(Asset->GetName())));
		if (Task.ShouldCancel())
		{
			OutResult.bCancelled = true;
			return false;
		}
		const TSharedRef<FJsonObject> Item = MakeShared<FJsonObject>();
		Item->SetNumberField(TEXT("id"), Index);
		Item->SetStringField(TEXT("name"), DisplayName(Asset->GetName()));
		FString Error;
		if (!WriteMesh(Asset, ExportDir, FString::Printf(TEXT("item_%d.ckmesh"), Index), Textures, Item, Error))
		{
			OutResult.Errors.Add(FString::Printf(TEXT("%s: %s"), *Asset->GetName(), *Error));
			continue;
		}
		if (Category == ETriaxisArmoryCategory::Weapons && Settings.bIncludeGlassParts)
		{
			TArray<TSharedPtr<FJsonValue>> Parts;
			int32 PartIndex = 0;
			for (UObject* Part : CompanionParts(Asset))
			{
				const TSharedRef<FJsonObject> PartItem = MakeShared<FJsonObject>();
				FString PartError;
				if (WriteMesh(Part, ExportDir, FString::Printf(TEXT("item_%d_part_%d.ckmesh"), Index, PartIndex++), Textures, PartItem, PartError))
				{
					Parts.Add(MakeShared<FJsonValueObject>(PartItem));
				}
				else
				{
					OutResult.Notes.Add(FString::Printf(TEXT("%s: left out (%s)"), *Part->GetName(), *PartError));
				}
			}
			Item->SetArrayField(TEXT("parts"), Parts);
		}
		ItemValues.Add(MakeShared<FJsonValueObject>(Item));
		OutResult.ItemNames.Add(DisplayName(Asset->GetName()));
	}
	Task.EnterProgressFrame(1.0f, LOCTEXT("WritingManifest", "Writing the manifest"));

	const TSharedRef<FJsonObject> Manifest = MakeShared<FJsonObject>();
	Manifest->SetStringField(TEXT("format"), TEXT("triaxis_armory_export"));
	Manifest->SetNumberField(TEXT("version"), 1);
	Manifest->SetStringField(TEXT("category"), TriaxisArmoryCategory::Id(Category));
	Manifest->SetStringField(TEXT("project"), FApp::GetProjectName());
	Manifest->SetStringField(TEXT("engine"), FEngineVersion::Current().ToString());
	Manifest->SetStringField(TEXT("created"), FDateTime::UtcNow().ToIso8601());
	const TSharedRef<FJsonObject> SettingsObject = MakeShared<FJsonObject>();
	SettingsObject->SetStringField(TEXT("weapon_forward"), UTriaxisArmorySettings::AxisName(Settings.WeaponForwardAxis));
	SettingsObject->SetStringField(TEXT("attachment_forward"), UTriaxisArmorySettings::AxisName(Settings.AttachmentForwardAxis));
	Manifest->SetObjectField(TEXT("settings"), SettingsObject);
	Manifest->SetArrayField(TEXT("items"), ItemValues);
	if (!SaveJson(Manifest, FPaths::Combine(ExportDir, TEXT("manifest.json"))))
	{
		OutResult.Errors.Add(FString::Printf(TEXT("Cannot write %s/manifest.json"), *ExportDir));
		return false;
	}
	OutResult.NumTextures = Textures.NumWritten();
	return OutResult.ItemNames.Num() > 0;
}

#undef LOCTEXT_NAMESPACE
