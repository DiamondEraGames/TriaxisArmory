// TriaxisArmory for Unity - Diamond Era Games
// Add to Character: pick the prefab from Blender and your own character, see what is going to happen, add it.

using System.Collections.Generic;
using System.Linq;
using UnityEditor;
using UnityEngine;

namespace DiamondEraGames.TriaxisArmory
{
    internal sealed class TriaxisArmoryTransferWindow : EditorWindow
    {
        [SerializeField] GameObject source, target;
        TransferPlan plan;
        List<string> lines = new List<string>();
        string note = "";
        bool done;
        Vector2 scroll;

        public static TriaxisArmoryTransferWindow Open(GameObject source, GameObject target)
        {
            var window = GetWindow<TriaxisArmoryTransferWindow>(true, "Add Weapons to a Character", true);
            window.minSize = new Vector2(520, 400);
            window.source = source != null ? source : FindSource();
            window.target = target;
            window.note = "";
            window.done = false;
            window.Look(null);
            return window;
        }

        /// <summary>The newest prefab from Blender in the project.</summary>
        static GameObject FindSource() =>
            AssetDatabase.FindAssets("t:Prefab", new[] { "Assets" }).Select(AssetDatabase.GUIDToAssetPath)
                .OrderByDescending(p => System.IO.File.GetLastWriteTimeUtc(p)).Take(200)
                .Select(AssetDatabase.LoadAssetAtPath<GameObject>).FirstOrDefault(TriaxisArmoryParts.IsFromBlender);

        void OnEnable()
        {
            Undo.undoRedoPerformed += LookAgain;
            if (source != null || target != null) Look(null);
        }

        void OnDisable() => Undo.undoRedoPerformed -= LookAgain;

        void LookAgain() => Look(null);

        void Look(Camera camera)
        {
            plan = TriaxisArmoryTransfer.Plan(source, target, camera);
            lines = TriaxisArmoryTransfer.Describe(plan);
            Repaint();
        }

        void OnGUI()
        {
            EditorGUILayout.Space(6);
            EditorGUI.BeginChangeCheck();
            source = (GameObject)EditorGUILayout.ObjectField(new GUIContent("From Blender", "The prefab that Send to Unity made."), source, typeof(GameObject), false);
            var picked = (GameObject)EditorGUILayout.ObjectField(new GUIContent("Your character", "Your character's prefab, or its object in the scene."), target, typeof(GameObject), true);
            if (EditorGUI.EndChangeCheck())
            {
                if (picked != target) target = TriaxisArmoryTransfer.TargetFor(picked);
                note = "";
                done = false;
                Look(null);
            }
            EditorGUILayout.Space(6);
            scroll = EditorGUILayout.BeginScrollView(scroll);
            if (plan == null) Look(null);
            if (plan.Problem.Length > 0) EditorGUILayout.HelpBox(plan.Problem, MessageType.Info);
            else Choices();
            if (note.Length > 0)
            {
                EditorGUILayout.Space(4);
                EditorGUILayout.HelpBox(note, done ? MessageType.Info : MessageType.Error);
            }
            EditorGUILayout.EndScrollView();
            using (new EditorGUILayout.HorizontalScope())
            {
                GUILayout.FlexibleSpace();
                using (new EditorGUI.DisabledScope(plan.Problem.Length > 0))
                    if (GUILayout.Button(done ? "Add Again" : "Add to Character", GUILayout.Width(150), GUILayout.Height(24))) Add();
                if (GUILayout.Button(done ? "Close" : "Cancel", GUILayout.Width(90), GUILayout.Height(24))) Close();
            }
            EditorGUILayout.Space(6);
        }

        void Choices()
        {
            EditorGUI.BeginChangeCheck();
            int holder = plan.Holders.IndexOf(plan.Holder);
            holder = EditorGUILayout.Popup(new GUIContent("Held by", "What holds the weapons in your character."), holder, plan.Holders.Select(h => new GUIContent(h.Label)).ToArray());
            plan.Holder = plan.Holders[holder];
            Camera other = null;
            if (plan.Cameras.Count > 1)
            {
                int camera = plan.Cameras.IndexOf(plan.Camera);
                int now = EditorGUILayout.Popup(new GUIContent("Camera", "The camera the player looks through."), camera, plan.Cameras.Select(c => new GUIContent(c.name)).ToArray());
                if (now != camera) other = plan.Cameras[now];
            }
            EditorGUILayout.Space(4);
            if (plan.CanHide.Count > 0)
                using (new EditorGUI.DisabledScope(plan.Holder.Kind != HolderKind.Arms))
                    plan.Hide = EditorGUILayout.ToggleLeft(new GUIContent("Hide " + plan.HideName + " from the player",
                        "The character's own arms or body, so the player sees the arms from Blender alone. It stays in the character, and its animations keep running."), plan.Hide);
            if (plan.Camera != null)
            {
                if (plan.Source.GetComponentsInChildren<TriaxisArmoryPart>(true).Any(p => p.role == PartRole.AimedView))
                    plan.Aim = EditorGUILayout.ToggleLeft(new GUIContent("Aim with the right mouse button",
                        "Adds the Weapon Aim component. Its Aim Key and Aim Time can be changed on it, and its AimIn() and AimOut() work from your own input."), plan.Aim);
                plan.FieldOfView = EditorGUILayout.ToggleLeft(new GUIContent("Use Blender's field of view",
                    "The camera shows the arms and weapons exactly as Blender's game view does."), plan.FieldOfView);
            }
            if (EditorGUI.EndChangeCheck())
            {
                note = "";
                done = false;
                if (other != null) Look(other);
                else lines = TriaxisArmoryTransfer.Describe(plan);
            }
            EditorGUILayout.Space(6);
            foreach (string line in lines) EditorGUILayout.LabelField("•  " + line, EditorStyles.wordWrappedLabel);
        }

        void Add()
        {
            var result = TriaxisArmoryTransfer.Apply(plan);
            done = result.Ok;
            note = result.Summary + (result.Messages.Count > 0 ? "\n" + string.Join("\n", result.Messages) : "");
            if (!result.Ok) return;
            Selection.activeObject = target;
            EditorGUIUtility.PingObject(target);
            var picked = plan;
            Look(plan.Camera);   // its objects may be new ones now
            if (plan.Problem.Length == 0)
            {
                plan.Holder = plan.Holders.Find(h => h.Same(picked.Holder)) ?? plan.Holder;
                plan.Hide = picked.Hide;
                plan.Aim = picked.Aim;
                plan.FieldOfView = picked.FieldOfView;
                lines = TriaxisArmoryTransfer.Describe(plan);
            }
        }
    }
}
