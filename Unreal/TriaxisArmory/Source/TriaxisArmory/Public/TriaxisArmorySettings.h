// Copyright Diamond Era Games. Licensed under the GNU General Public License v3.0 or later (see LICENSE).

#pragma once

#include "CoreMinimal.h"
#include "Engine/DeveloperSettings.h"
#include "TriaxisArmorySettings.generated.h"

/** Which way an exported mesh points (its barrel or front), in Unreal's axes. */
UENUM()
enum class ETriaxisArmoryForwardAxis : uint8
{
	/** Weapons: their Muzzle socket, else the thin end of their longest side. Attachments: their longest side (+X or +Y). */
	Auto UMETA(DisplayName = "Automatic"),
	PlusX UMETA(DisplayName = "+X"),
	MinusX UMETA(DisplayName = "-X"),
	PlusY UMETA(DisplayName = "+Y"),
	MinusY UMETA(DisplayName = "-Y"),
};

/**
 * TriaxisArmory: Editor Preferences > Plugins > TriaxisArmory. Per user (EditorPerProjectUserSettings), so each
 * person picks their own Blender.
 */
UCLASS(config = EditorPerProjectUserSettings, meta = (DisplayName = "TriaxisArmory"))
class TRIAXISARMORY_API UTriaxisArmorySettings : public UDeveloperSettings
{
	GENERATED_BODY()

public:
	virtual FName GetContainerName() const override { return TEXT("Editor"); }
	virtual FName GetCategoryName() const override { return TEXT("Plugins"); }
	virtual FName GetSectionName() const override { return TEXT("TriaxisArmory"); }
#if WITH_EDITOR
	virtual FText GetSectionText() const override { return NSLOCTEXT("TriaxisArmory", "SettingsTitle", "TriaxisArmory"); }
	virtual FText GetSectionDescription() const override
	{
		return NSLOCTEXT("TriaxisArmory", "SettingsDescription", "Sends weapons and attachments to Blender for animation (Content Browser > right-click > TriaxisArmory).");
	}
#endif

	/**
	 * The Blender to use (blender.exe), 4.4 or newer. Empty: the Blender that opens .blend files on this PC (unless it is
	 * older than 4.4 and a newer one is installed), else the newest Blender installed under Program Files > Blender Foundation.
	 */
	UPROPERTY(config, EditAnywhere, Category = "Blender", meta = (FilePathFilter = "Blender (blender.exe)|blender.exe"))
	FFilePath BlenderExecutable;

	/**
	 * On: Blender opens with the .blend so you see the result (a Blender that already has that file open gets the
	 * import instead). Off: Blender imports without a window and saves the file; open it when you like.
	 */
	UPROPERTY(config, EditAnywhere, Category = "Blender")
	bool bOpenBlenderAfterExport = true;

	/** Save the .blend after every import (Blender keeps its usual .blend1 backup of the previous save). */
	UPROPERTY(config, EditAnywhere, Category = "Blender")
	bool bSaveBlendAfterImport = true;

	/** Send the materials' textures (base color, normal, roughness, metallic, emissive) so weapons look like they do here. */
	UPROPERTY(config, EditAnywhere, Category = "Export")
	bool bExportTextures = true;

	/** Largest texture side sent to Blender, in pixels. 0 sends textures at full size. */
	UPROPERTY(config, EditAnywhere, Category = "Export", meta = (EditCondition = "bExportTextures", ClampMin = "0", ClampMax = "16384"))
	int32 MaxTextureSize = 0;

	/** Also send a weapon's "<name>_Glass" and "<name>_Lens" meshes from the same folder: they ride on the weapon. */
	UPROPERTY(config, EditAnywhere, Category = "Export")
	bool bIncludeGlassParts = true;

	/** Which way weapons point. Automatic reads the Muzzle socket, else the thin end of the gun. Used to place attachments. */
	UPROPERTY(config, EditAnywhere, Category = "Placement")
	ETriaxisArmoryForwardAxis WeaponForwardAxis = ETriaxisArmoryForwardAxis::Auto;

	/** Which way attachments point. Automatic takes their longest side. Used to turn them along each weapon. */
	UPROPERTY(config, EditAnywhere, Category = "Placement")
	ETriaxisArmoryForwardAxis AttachmentForwardAxis = ETriaxisArmoryForwardAxis::Auto;

	/** Export folders (in the bridge folder) older than this are deleted when the editor starts. */
	UPROPERTY(config, EditAnywhere, Category = "Advanced", meta = (ClampMin = "1", ClampMax = "365", Units = "Days"))
	int32 KeepExportDays = 3;

	/** The .blend picked last time: the file dialog starts there. */
	UPROPERTY(config, VisibleAnywhere, Category = "Advanced")
	FString LastBlendFile;

	/** The Blender to start, resolved as described on Blender Executable; empty when none is found. */
	FString ResolveBlenderExecutable() const;

	/** The oldest Blender the add-on runs in, as major * 100 + minor (slotted actions: 4.4). */
	static constexpr int32 MinBlenderVersion = 404;

	/** blender.exe's version as major * 100 + minor, 0 when unknown. */
	static int32 BlenderVersion(const FString& Exe);

	/** Unreal's axis name of a forward setting ("AUTO", "+X", ...), as the Blender add-on reads it. */
	static FString AxisName(ETriaxisArmoryForwardAxis Axis);
};
