// TriaxisArmory for Unity - Diamond Era Games
// Per-user settings: Edit > Preferences > TriaxisArmory (shared by all your projects).

using System.Collections.Generic;
using System.IO;
using DiamondEraGames.TriaxisArmory.Core;
using UnityEditor;
using UnityEngine;

namespace DiamondEraGames.TriaxisArmory
{
    public enum ForwardAxis
    {
        [InspectorName("Automatic")] Automatic,
        [InspectorName("+Z (Unity forward)")] PlusZ,
        [InspectorName("-Z")] MinusZ,
        [InspectorName("+X")] PlusX,
        [InspectorName("-X")] MinusX,
    }

    [FilePath("TriaxisArmory/TriaxisArmorySettings.asset", FilePathAttribute.Location.PreferencesFolder)]
    public sealed class TriaxisArmorySettings : ScriptableSingleton<TriaxisArmorySettings>
    {
        [SerializeField] string blenderExecutable = "";
        [SerializeField] bool openBlenderAfterExport = true;
        [SerializeField] bool saveBlendAfterImport = true;
        [SerializeField] bool exportTextures = true;
        [SerializeField] int maxTextureSize = 0;
        [SerializeField] bool weaponPartsAsBones = true;
        [SerializeField] ForwardAxis weaponForwardAxis = ForwardAxis.Automatic;
        [SerializeField] ForwardAxis attachmentForwardAxis = ForwardAxis.Automatic;
        [SerializeField] int keepExportDays = 3;
        [SerializeField] string lastBlendFile = "";

        public string BlenderExecutable { get => blenderExecutable; set => blenderExecutable = value ?? ""; }
        public bool OpenBlenderAfterExport { get => openBlenderAfterExport; set => openBlenderAfterExport = value; }
        public bool SaveBlendAfterImport { get => saveBlendAfterImport; set => saveBlendAfterImport = value; }
        public bool ExportTextures { get => exportTextures; set => exportTextures = value; }
        public int MaxTextureSize { get => Mathf.Max(0, maxTextureSize); set => maxTextureSize = Mathf.Max(0, value); }
        public bool WeaponPartsAsBones { get => weaponPartsAsBones; set => weaponPartsAsBones = value; }
        public ForwardAxis WeaponForwardAxis { get => weaponForwardAxis; set => weaponForwardAxis = value; }
        public ForwardAxis AttachmentForwardAxis { get => attachmentForwardAxis; set => attachmentForwardAxis = value; }
        public int KeepExportDays { get => Mathf.Max(1, keepExportDays); set => keepExportDays = Mathf.Max(1, value); }
        public string LastBlendFile { get => lastBlendFile; set => lastBlendFile = value ?? ""; }

        public void SaveNow() => Save(true);

        /// <summary>The Blender program TriaxisArmory starts (the setting, else found on this computer), or null.</summary>
        public string ResolveBlender() => BlenderLocator.Find(blenderExecutable);

        public static string AxisName(ForwardAxis axis)
        {
            switch (axis)
            {
                case ForwardAxis.PlusZ: return "+Z";
                case ForwardAxis.MinusZ: return "-Z";
                case ForwardAxis.PlusX: return "+X";
                case ForwardAxis.MinusX: return "-X";
                default: return "AUTO";
            }
        }
    }

    static class TriaxisArmorySettingsProvider
    {
        public const string SettingsPath = "Preferences/TriaxisArmory";

        [SettingsProvider]
        public static SettingsProvider Create()
        {
            return new SettingsProvider(SettingsPath, SettingsScope.User)
            {
                label = "TriaxisArmory",
                guiHandler = _ => Draw(),
                keywords = new HashSet<string>(new[] { "TriaxisArmory", "Blender", "weapons", "attachments", "export", "rig" }),
            };
        }

        static void Help(string text)
        {
            EditorGUILayout.LabelField(text, EditorStyles.wordWrappedMiniLabel);
            EditorGUILayout.Space(4);
        }

        static void Draw()
        {
            var s = TriaxisArmorySettings.instance;
            EditorGUI.BeginChangeCheck();
            EditorGUILayout.LabelField("Blender", EditorStyles.boldLabel);
            using (new EditorGUILayout.HorizontalScope())
            {
                s.BlenderExecutable = EditorGUILayout.TextField(new GUIContent("Blender Program",
                    "The Blender TriaxisArmory starts. Empty: the one .blend files open with, else the newest one installed."),
                    s.BlenderExecutable);
                if (GUILayout.Button("Browse...", GUILayout.Width(80)))
                {
                    string current = s.ResolveBlender() ?? "";
                    string folder = current.Length > 0 ? System.IO.Path.GetDirectoryName(current) : "";
                    string picked = EditorUtility.OpenFilePanel("Pick the Blender program", folder, "");
                    if (!string.IsNullOrEmpty(picked)) s.BlenderExecutable = picked;
                    GUI.FocusControl(null);
                }
            }
            string found = s.ResolveBlender();
            if (found == null)
                Help("Blender was not found on this computer. Install Blender 4.4 or newer, or pick blender.exe above.");
            else if (Core.BlenderLocator.IsTooOld(found))
                Help("Using: " + found + " (Blender " + Core.BlenderLocator.VersionOf(found) + "): too old, TriaxisArmory needs Blender 4.4 or newer.");
            else
                Help("Using: " + found);

            s.OpenBlenderAfterExport = EditorGUILayout.Toggle(new GUIContent("Open Blender After Export",
                "After an export, open the .blend in Blender so you can start animating."), s.OpenBlenderAfterExport);
            Help("On: the file opens in Blender when the import is done. Off: Blender imports and saves in the background, without a window.");
            s.SaveBlendAfterImport = EditorGUILayout.Toggle(new GUIContent("Save Blend After Import",
                "Save the .blend after each import into a Blender you already have open."), s.SaveBlendAfterImport);
            Help("When the file is already open in Blender, the import goes straight into that Blender. On: it saves the file afterwards.");

            EditorGUILayout.Space(6);
            EditorGUILayout.LabelField("What Is Sent", EditorStyles.boldLabel);
            s.ExportTextures = EditorGUILayout.Toggle(new GUIContent("Export Textures",
                "Send the materials' textures (base color, normal, metallic/smoothness, emission) so the models look right in Blender."), s.ExportTextures);
            s.MaxTextureSize = EditorGUILayout.IntField(new GUIContent("Max Texture Size",
                "0 = full size. Otherwise PNG and JPG textures larger than this are made smaller for Blender (your project is not changed)."), s.MaxTextureSize);
            Help("0 sends textures at full size.");
            s.WeaponPartsAsBones = EditorGUILayout.Toggle(new GUIContent("Weapon Parts As Bones",
                "A weapon built from several parts (magazine, bolt, trigger as their own objects) gets one bone per part, so you can animate them."),
                s.WeaponPartsAsBones);
            Help("On: each part of a weapon prefab can be moved in Blender (one bone per part). Off: the parts are joined into one mesh.");

            EditorGUILayout.Space(6);
            EditorGUILayout.LabelField("Direction", EditorStyles.boldLabel);
            s.WeaponForwardAxis = (ForwardAxis)EditorGUILayout.EnumPopup(new GUIContent("Weapon Forward Axis",
                "Which way your weapons' barrels point. Automatic finds it (a child named Muzzle, else the thin end)."), s.WeaponForwardAxis);
            s.AttachmentForwardAxis = (ForwardAxis)EditorGUILayout.EnumPopup(new GUIContent("Attachment Forward Axis",
                "Which way your attachments face. Automatic uses their longest side."), s.AttachmentForwardAxis);
            Help("Leave both on Automatic unless attachments come out turned the wrong way in Blender.");

            EditorGUILayout.Space(6);
            EditorGUILayout.LabelField("Housekeeping", EditorStyles.boldLabel);
            s.KeepExportDays = EditorGUILayout.IntField(new GUIContent("Keep Export Days",
                "Exports are kept this many days in the bridge folder, then deleted (the .blend files are never touched)."), s.KeepExportDays);
            Help("Bridge folder: " + Bridge.Dir);

            if (EditorGUI.EndChangeCheck()) s.SaveNow();
            EditorGUILayout.Space(8);
            if (GUILayout.Button("How TriaxisArmory Works", GUILayout.Width(200))) TriaxisArmoryHelpWindow.Open();
        }
    }
}
