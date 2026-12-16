// Copyright Diamond Era Games. Licensed under the GNU General Public License v3.0 or later (see LICENSE).

#pragma once

#include "CoreMinimal.h"
#include "AssetRegistry/AssetData.h"

/** What the selected meshes are sent to Blender as: weapons, or one kind of attachment (its place around each weapon). */
enum class ETriaxisArmoryCategory : uint8
{
	Weapons,
	Scopes,
	LasersLights,
	Underbarrels,
	Stocks,
	Grips,
	Muzzles,
	Other,
	Num
};

namespace TriaxisArmoryCategory
{
	/** The id the Blender add-on reads ("weapons", "scopes", "lasers_lights", ...). */
	FString Id(ETriaxisArmoryCategory Category);
	/** "Export Scopes to Blender" */
	FText MenuLabel(ETriaxisArmoryCategory Category);
	FText Tooltip(ETriaxisArmoryCategory Category);
	/** "weapons", "scopes", "lasers/lights" for messages. */
	FString Plural(ETriaxisArmoryCategory Category);
	bool IsAttachment(ETriaxisArmoryCategory Category);
}

struct FTriaxisArmoryExportResult
{
	FString ExportDir;
	TArray<FString> ItemNames;
	int32 NumTextures = 0;
	TArray<FString> Notes;
	TArray<FString> Errors;
	bool bCancelled = false;

	bool IsOk() const { return !bCancelled && ItemNames.Num() > 0; }
};

/**
 * Writes the export folder Blender imports (Docs/Architecture/TriaxisArmory_Plugin.md section 3):
 *   manifest.json        the category, settings and per item: asset, mesh file, materials (textures by kind), sockets,
 *                        companion parts (<name>_Glass)
 *   item_<n>.ckmesh      LOD0 in Blender's space; skeletal meshes with their skeleton and skin weights
 * Textures go to the bridge folder's TextureCache (one PNG per texture version, reused by later exports).
 */
class FTriaxisArmoryExporter
{
public:
	/** The static and skeletal meshes among the assets (loaded); a note for everything else. */
	static void CollectMeshes(const TArray<FAssetData>& Assets, TArray<UObject*>& OutMeshes, TArray<FString>& OutNotes);

	/** True when the asset class is a mesh the exporter takes (no loading). */
	static bool IsExportable(const FAssetData& Asset);

	/** Writes the export folder for Meshes. TextureCacheDir empty: textures are not sent. */
	static bool Export(const TArray<UObject*>& Meshes, ETriaxisArmoryCategory Category, const FString& ExportDir, const FString& TextureCacheDir,
		FTriaxisArmoryExportResult& OutResult, bool bShowProgress);

	/** The name Blender gives an asset: SK_akm -> akm. */
	static FString DisplayName(const FString& AssetName);
};
