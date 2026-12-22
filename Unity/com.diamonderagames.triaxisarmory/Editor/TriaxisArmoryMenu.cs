// TriaxisArmory for Unity - Diamond Era Games
// Project window > right-click > TriaxisArmory (also in the main menu: Assets > TriaxisArmory).
// And in the Hierarchy: right-click a character > TriaxisArmory.
// Unity menus have no tooltips: Help... explains every command, and so does each command's dialog.

using DiamondEraGames.TriaxisArmory.Core;
using UnityEditor;
using UnityEngine;

namespace DiamondEraGames.TriaxisArmory
{
    static class TriaxisArmoryMenu
    {
        const string Root = "Assets/TriaxisArmory/";
        const string SceneRoot = "GameObject/TriaxisArmory/";
        // Unity draws a separator where priorities jump by more than 10: weapons | attachments | from Blender | settings and help
        const int First = 1100;

        [MenuItem(Root + "Export Weapons to Blender", false, First)]
        static void Weapons() => TriaxisArmoryCommands.ExportSelection(Category.Weapons);

        [MenuItem(Root + "Export Scopes to Blender", false, First + 20)]
        static void Scopes() => TriaxisArmoryCommands.ExportSelection(Category.Scopes);

        // U+2215 (division slash): a plain "/" would open a submenu
        [MenuItem(Root + "Export Lasers∕Lights to Blender", false, First + 21)]
        static void LasersLights() => TriaxisArmoryCommands.ExportSelection(Category.LasersLights);

        [MenuItem(Root + "Export Underbarrels to Blender", false, First + 22)]
        static void Underbarrels() => TriaxisArmoryCommands.ExportSelection(Category.Underbarrels);

        [MenuItem(Root + "Export Stocks to Blender", false, First + 23)]
        static void Stocks() => TriaxisArmoryCommands.ExportSelection(Category.Stocks);

        [MenuItem(Root + "Export Grips to Blender", false, First + 24)]
        static void Grips() => TriaxisArmoryCommands.ExportSelection(Category.Grips);

        [MenuItem(Root + "Export Muzzles to Blender", false, First + 25)]
        static void Muzzles() => TriaxisArmoryCommands.ExportSelection(Category.Muzzles);

        [MenuItem(Root + "Export Other to Blender", false, First + 26)]
        static void Other() => TriaxisArmoryCommands.ExportSelection(Category.Other);

        [MenuItem(Root + "Add Weapons from Blender...", false, First + 40)]
        static void Add() => OpenTransfer(Selection.activeGameObject);

        [MenuItem(Root + "Remove Weapons from Blender", false, First + 41)]
        static void Remove() => RemoveFrom(Selection.activeGameObject);

        [MenuItem(Root + "Settings...", false, First + 60)]
        static void Settings() => SettingsService.OpenUserPreferences(TriaxisArmorySettingsProvider.SettingsPath);

        [MenuItem(Root + "Help...", false, First + 61)]
        static void Help() => TriaxisArmoryHelpWindow.Open();

        // The export entries are greyed out unless models, prefabs or meshes are selected.
        [MenuItem(Root + "Export Weapons to Blender", true)]
        [MenuItem(Root + "Export Scopes to Blender", true)]
        [MenuItem(Root + "Export Lasers∕Lights to Blender", true)]
        [MenuItem(Root + "Export Underbarrels to Blender", true)]
        [MenuItem(Root + "Export Stocks to Blender", true)]
        [MenuItem(Root + "Export Grips to Blender", true)]
        [MenuItem(Root + "Export Muzzles to Blender", true)]
        [MenuItem(Root + "Export Other to Blender", true)]
        static bool CanExport() => TriaxisArmoryExtract.HasExportable(Selection.objects);

        [MenuItem(Root + "Add Weapons from Blender...", true)]
        static bool CanAdd() => Selection.activeGameObject != null;

        [MenuItem(Root + "Remove Weapons from Blender", true)]
        static bool CanRemove() => CanRemoveFrom(Selection.activeGameObject);

        // The Hierarchy's own menu. Unity calls it once per selected object: only the first one counts.
        [MenuItem(SceneRoot + "Add Weapons from Blender...", false, 49)]
        static void SceneAdd(MenuCommand command)
        {
            if (IsFirst(command)) OpenTransfer(Selection.activeGameObject);
        }

        [MenuItem(SceneRoot + "Remove Weapons from Blender", false, 50)]
        static void SceneRemove(MenuCommand command)
        {
            if (IsFirst(command)) RemoveFrom(Selection.activeGameObject);
        }

        [MenuItem(SceneRoot + "Add Weapons from Blender...", true)]
        static bool CanSceneAdd() => Selection.activeGameObject != null;

        [MenuItem(SceneRoot + "Remove Weapons from Blender", true)]
        static bool CanSceneRemove() => CanRemoveFrom(Selection.activeGameObject);

        static bool IsFirst(MenuCommand command) => command.context == null || command.context == Selection.activeGameObject;

        /// <summary>The prefab from Blender or the character, whichever of the two is picked.</summary>
        static void OpenTransfer(GameObject picked)
        {
            var target = TriaxisArmoryTransfer.TargetFor(picked);
            if (TriaxisArmoryParts.IsFromBlender(target)) TriaxisArmoryTransferWindow.Open(target, null);
            else TriaxisArmoryTransferWindow.Open(null, target);
        }

        static bool CanRemoveFrom(GameObject picked)
        {
            var target = TriaxisArmoryTransfer.TargetFor(picked);
            return target != null && !TriaxisArmoryParts.IsFromBlender(target) && TriaxisArmoryParts.HasWeapons(target);
        }

        static void RemoveFrom(GameObject picked)
        {
            var result = TriaxisArmoryTransfer.Remove(TriaxisArmoryTransfer.TargetFor(picked));
            TriaxisArmoryCommands.Notify(result.Summary, result.Ok);
        }
    }
}
