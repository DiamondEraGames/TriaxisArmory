// Copyright Diamond Era Games. Licensed under the GNU General Public License v3.0 or later (see LICENSE).

using UnrealBuildTool;

/**
 * TriaxisArmory: editor-only export of weapons and attachments to Blender for animation.
 * Content Browser > right-click > TriaxisArmory > Export Weapons / Scopes / Lasers-Lights / Underbarrels / Stocks / Grips /
 * Muzzles / Other to Blender writes the selected meshes (LOD0, skin weights, skeleton, sockets, textures) to an export
 * folder and has Blender import them into the .blend the user picks (the Blender add-on lives in Resources/Blender).
 * Engine modules only: the plugin works in any Unreal Engine 5 project.
 */
public class TriaxisArmory : ModuleRules
{
	public TriaxisArmory(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"CoreUObject",
				"Engine",
				"DeveloperSettings",
			});

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"AnimationCore",        // skin weights (FBoneWeight)
				"AssetRegistry",
				"BlueprintGraph",       // the Weapon Aim component's nodes
				"ContentBrowser",       // the asset context menu's context (selected assets)
				"EngineSettings",       // the project's default character
				"DesktopPlatform",      // the file dialog off Windows
				"GraphEditor",          // tests: pictures of the Weapon Aim component's graphs
				"ImageCore",
				"ImageWrapper",
				"InputCore",
				"Json",
				"KismetCompiler",
				"MainFrame",            // the editor window our window belongs to
				"MaterialEditor",       // UMaterialEditingLibrary: the character's materials
				"MeshDescription",
				"PhysicsUtilities",     // the character's physics asset
				"Projects",             // IPluginManager: the add-on in Resources/Blender
				"PropertyEditor",       // the asset pickers of Add to Character Blueprint
				"Settings",             // ISettingsModule: the Settings entry
				"SkeletalMeshDescription",
				"SkeletalMeshUtilitiesCommon",   // FStaticToSkeletalMeshConverter: the character's mesh
				"Slate",
				"SlateCore",
				"StaticMeshDescription",
				"RenderCore",           // tests: FlushRenderingCommands
				"ToolMenus",
				"ToolWidgets",          // SCustomDialog: the file-open-elsewhere question
				"UMG",                  // tests: FWidgetRenderer draws the menu for its picture
				"UnrealEd",
			});

		if (Target.Platform == UnrealTargetPlatform.Win64)
		{
			PublicSystemLibraries.AddRange(new string[] { "Shell32.lib", "Ole32.lib" });
		}
	}
}
