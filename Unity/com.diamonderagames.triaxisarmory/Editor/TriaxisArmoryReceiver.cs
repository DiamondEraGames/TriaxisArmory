// TriaxisArmory for Unity - Diamond Era Games
// Listens for Blender's Send to Unity: says every 2 seconds that this project is open, builds what comes and answers.
// A Unity without a window (batch mode) does not listen: what it built would look lost.

using System;
using System.Globalization;
using System.IO;
using System.Linq;
using DiamondEraGames.TriaxisArmory.Core;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;

namespace DiamondEraGames.TriaxisArmory
{
#if UNITY_6000_5_OR_NEWER
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
#endif
    [InitializeOnLoad]
    internal static class TriaxisArmoryReceiver
    {
        const string StartedKey = "TriaxisArmory.Started";
        static double nextLook, nextBeat;
        static string plugin;
        static string Plugin => plugin ??= VersionOf();

        static TriaxisArmoryReceiver()
        {
            if (Application.isBatchMode) return;
            EditorApplication.update += Tick;
            EditorApplication.quitting += Bridge.EndBeat;
        }

        static string VersionOf()
        {
            var package = UnityEditor.PackageManager.PackageInfo.FindForAssembly(typeof(TriaxisArmoryReceiver).Assembly);
            if (package != null) return package.version;
            // in Assets there is no package.json: the add-on beside it has the same version
            string manifest = Path.Combine(TriaxisArmoryCommands.AddonDir, "triaxis_armory", "blender_manifest.toml");
            string line = File.Exists(manifest) ? File.ReadLines(manifest).FirstOrDefault(l => l.StartsWith("version")) : null;
            return line != null ? line.Split('"')[1] : "";
        }

        static void Tick()
        {
            double t = EditorApplication.timeSinceStartup;
            if (t < nextLook) return;
            nextLook = t + 0.5;
            Look(true);
        }

        /// <summary>One look: the heartbeat, and the next send. show: select and open what it made.</summary>
        internal static BuildResult Look(bool show)
        {
            double t = EditorApplication.timeSinceStartup;
            if (t >= nextBeat || !show)
            {
                nextBeat = t + 2.0;
                try { Beat(); }
                catch (Exception error) when (error is IOException || error is UnauthorizedAccessException) { }   // Blender reads it: the next one
            }
            if (EditorApplication.isCompiling || EditorApplication.isUpdating || !Bridge.TakeSend(out string id, out string folder)) return null;
            var result = TriaxisArmoryBuilder.Build(folder);
            Bridge.Answer(id, result.Ok, result.Summary, result.Messages);
            if (show) Show(result);
            return result;
        }

        static void Beat()
        {
            // Kept over script reloads, which start this class anew.
            if (!double.TryParse(SessionState.GetString(StartedKey, ""), NumberStyles.Float, CultureInfo.InvariantCulture, out double started))
            {
                started = (DateTime.UtcNow - new DateTime(1970, 1, 1, 0, 0, 0, DateTimeKind.Utc)).TotalSeconds - EditorApplication.timeSinceStartup;
                SessionState.SetString(StartedKey, started.ToString("R", CultureInfo.InvariantCulture));
            }
            Bridge.BeatUnity(Application.productName, Path.GetDirectoryName(Application.dataPath), Application.unityVersion, Plugin, started);
        }

        static void Show(BuildResult result)
        {
            TriaxisArmoryCommands.Notify("From Blender: " + result.Summary + (result.Messages.Count > 0 ? "\n" + string.Join("\n", result.Messages) : ""), result.Ok);
            var prefab = result.Ok ? AssetDatabase.LoadAssetAtPath<GameObject>(result.PrefabPath) : null;
            if (prefab == null) return;
            Selection.activeObject = prefab;
            EditorGUIUtility.PingObject(prefab);
            var stage = PrefabStageUtility.GetCurrentPrefabStage();
            if (stage == null || !stage.scene.isDirty) AssetDatabase.OpenAsset(prefab);
        }
    }
}
