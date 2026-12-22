// TriaxisArmory for Unity - Diamond Era Games
// Assets > TriaxisArmory > Help...: what every command and every Blender button does, in plain words.

using DiamondEraGames.TriaxisArmory.Core;
using UnityEditor;
using UnityEngine;

namespace DiamondEraGames.TriaxisArmory
{
    public sealed class TriaxisArmoryHelpWindow : EditorWindow
    {
        Vector2 scroll;

        public static void Open()
        {
            var window = GetWindow<TriaxisArmoryHelpWindow>(true, "TriaxisArmory Help", true);
            window.minSize = new Vector2(520, 480);
        }

        static void Heading(string text)
        {
            EditorGUILayout.Space(8);
            EditorGUILayout.LabelField(text, EditorStyles.boldLabel);
        }

        static void Text(string text) => EditorGUILayout.LabelField(text, EditorStyles.wordWrappedLabel);

        static void Entry(string name, string text)
        {
            EditorGUILayout.LabelField(name, EditorStyles.miniBoldLabel);
            EditorGUILayout.LabelField(text, EditorStyles.wordWrappedMiniLabel);
            EditorGUILayout.Space(2);
        }

        void OnGUI()
        {
            scroll = EditorGUILayout.BeginScrollView(scroll);
            EditorGUILayout.LabelField("TriaxisArmory", EditorStyles.largeLabel);
            Text("Sends your weapons and attachments from Unity to Blender, ready to animate: every weapon at the origin " +
                 "with its own action, attachments sorted around every weapon, and one click to put the weapons in a " +
                 "character's hand (Auto-Rig Pro, Rigify and other rigs). Then it brings everything back as a ready prefab.");

            Heading("1. Send your weapons");
            Text("In the Project window, select your weapon models or prefabs, right-click > TriaxisArmory > Export Weapons " +
                 "to Blender, and pick a .blend file: an existing one adds to it, a new name makes it. Nothing is ever keyed.");
            Heading("2. Send attachments");
            Text("Select attachment models, right-click > TriaxisArmory and pick the kind. Pick the same .blend: every weapon " +
                 "in it gets a copy, placed where that kind goes, close enough to see and far enough to click on its own.");
            foreach (var c in Categories.All)
                Entry(Categories.MenuLabel(c).Replace('∕', '/'), Categories.Description(c));

            Heading("3. Animate in Blender");
            Text("Open the Sidebar (N) > TriaxisArmory tab.");
            Entry("Weapons list / Action Editor", "Click a weapon, or pick its action in the Action Editor: that weapon shows, the others hide. A copy of an action (AKM_Reload) still shows the AKM.");
            Entry("Unhide All", "Shows every weapon and attachment at once, so you can select and move many together. Show Active Weapon Only goes back.");
            Entry("Attachments", "Switch each attachment or a whole kind on or off. Reset Attachment Places puts moved attachments back.");
            Entry("Assign Rig", "Import your character, click its armature, then Assign Rig: the weapon goes into the right hand. Works with Auto-Rig Pro, Rigify, Mixamo, the Unreal Mannequin and other rigs with hand bones.");
            Entry("Weapon Follows", "Right Hand, Left Hand or Free (the character's root). Switching never makes the weapon jump and adds no keys.");
            Entry("Put Weapon in Hand", "Moves the grip back into the palm, barrel forward.");
            Entry("Remove Rig", "Takes the weapons out of the hand; the character keeps its animation.");

            Heading("4. Back to Unity");
            Text("Keep this project open. In Blender's TriaxisArmory tab, Game View shows what the player sees, and Send to Unity " +
                 "makes a prefab in this project: the camera, the arms with their animations, the weapons and the attachments, each " +
                 "where you see it in Blender. Drag it into a scene, press Play and hold the right mouse button to aim.");
            Entry("Weapon Aim (on the prefab)", "Aims in and out. The key, the time and how much the sight follows a shot's kick are in the Inspector. From your own scripts: AimIn(), AimOut(), ShowWeapon(\"name\"), Play(\"animation\") and AimAmount.");
            Entry("Aimed View (on each weapon)", "A switched-off camera: the view when aimed in. Move it, or change its field of view, to change where aiming ends up.");
            Entry("Sending again", "Updates the same prefab. What you added to it and what you set on Weapon Aim stay.");

            Heading("5. Your own character");
            Text("Right-click your character's prefab (or your character in the scene) > TriaxisArmory > Add Weapons from Blender, and " +
                 "pick the prefab that Send to Unity made. The arms from Blender go under your camera, or the weapons go into your " +
                 "character's own hand. Your camera, scripts and Animator stay as they are.");
            Entry("Remove Weapons from Blender", "Takes everything away again, and shows what was hidden.");

            Heading("Exporting again");
            Text("Send the same models again any time: they update in place, and your actions, attachment places and rig stay.");

            Heading("Settings");
            Text("Edit > Preferences > TriaxisArmory: which Blender to use, whether Blender opens after an export, textures, " +
                 "weapon parts as bones and the forward axis.");
            string blender = TriaxisArmorySettings.instance.ResolveBlender();
            EditorGUILayout.LabelField(blender != null ? "Blender: " + blender : "Blender: not found (set it in the settings)",
                EditorStyles.wordWrappedMiniLabel);
            EditorGUILayout.Space(6);
            if (GUILayout.Button("Open Settings", GUILayout.Width(140)))
                SettingsService.OpenUserPreferences(TriaxisArmorySettingsProvider.SettingsPath);
            EditorGUILayout.EndScrollView();
        }
    }
}
