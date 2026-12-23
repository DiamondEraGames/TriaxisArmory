// TriaxisArmory for Unity - Diamond Era Games
// The export commands: pick the .blend, write the export, hand it to Blender, and tell the user what happened.
//
// Delivery, as in Unreal:
//   Live        a Blender with the add-on has the .blend open: it imports right there (and saves, by the setting)
//   Launch      otherwise a Blender without a window imports and saves, then the file opens in Blender
//   Background  the same without opening it (setting "Open Blender After Export" off)

using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using DiamondEraGames.TriaxisArmory.Core;
using UnityEditor;
using UnityEngine;
using Debug = UnityEngine.Debug;
using Object = UnityEngine.Object;

namespace DiamondEraGames.TriaxisArmory
{
    public enum Delivery
    {
        Auto,
        Live,
        Launch,
        Background,
        RequestOnly,   // tests: write the export and the request, start nothing
    }

    public sealed class SendResult
    {
        public bool Ok;
        public string Message = "";
        public string RequestId = "";
        public string RequestPath = "";
        public Delivery Delivery;
        public ExportResult Export;
        public List<string> Notes = new List<string>();
    }

#if UNITY_6000_5_OR_NEWER
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
#endif
    [InitializeOnLoad]
    public static class TriaxisArmoryCommands
    {
        const string PendingKey = "TriaxisArmory.Pending";
        static double nextTick;
        static double nextClean;

        [Serializable]
        class Pending
        {
            public string id;
            public string blend;
            public string request;
            public string delivery;
            public int category;
            public int targetPid;
            public int blenderPid;
            public double sent;      // seconds since 1970 (survives a script reload)
            public string what;
            public bool openWhenDone;
            public bool warned;
            public bool queued;      // waits for an earlier windowless import into the same .blend
            public int progressId = -1;
        }

        [Serializable]
        class PendingList
        {
            public List<Pending> items = new List<Pending>();
        }

        static TriaxisArmoryCommands()
        {
            EditorApplication.update -= Tick;
            EditorApplication.update += Tick;
        }

        static double Now => (DateTime.UtcNow - new DateTime(1970, 1, 1, 0, 0, 0, DateTimeKind.Utc)).TotalSeconds;

        static PendingList Load()
        {
            string text = SessionState.GetString(PendingKey, "");
            if (string.IsNullOrEmpty(text)) return new PendingList();
            try { return JsonUtility.FromJson<PendingList>(text) ?? new PendingList(); }
            catch (Exception) { return new PendingList(); }
        }

        static void Store(PendingList list) => SessionState.SetString(PendingKey, JsonUtility.ToJson(list));

        /// <summary>The add-on as a zip, in a TriaxisArmory that came as a .unitypackage (beside its Editor folder).</summary>
        const string AddonZip = "TriaxisArmory_Blender_source.zip";
        static string addonDir;

        /// <summary>
        /// Where the Blender add-on and its launch script are: the package's Blender~ folder, or the zip's files, unpacked
        /// into the project's Library folder.
        /// </summary>
        public static string AddonDir
        {
            get
            {
                if (addonDir != null && Directory.Exists(addonDir)) return addonDir;
                string root = RootDir;
                if (root.Length == 0) return "";
                string folder = Path.Combine(root, "Blender~"), zip = Path.Combine(root, AddonZip);
                if (!Directory.Exists(folder) && File.Exists(zip)) folder = SourceZip.Unpack(zip, Path.Combine("Library", "TriaxisArmory"));
                return addonDir = folder;
            }
        }

        /// <summary>TriaxisArmory's own folder: the package, or the folder in Assets.</summary>
        static string RootDir
        {
            get
            {
                var package = UnityEditor.PackageManager.PackageInfo.FindForAssembly(typeof(TriaxisArmoryCommands).Assembly);
                if (package != null && !string.IsNullOrEmpty(package.resolvedPath)) return package.resolvedPath;
                string assembly = typeof(TriaxisArmoryCommands).Assembly.GetName().Name;
                string asmdef = UnityEditor.Compilation.CompilationPipeline.GetAssemblyDefinitionFilePathFromAssemblyName(assembly);
                return string.IsNullOrEmpty(asmdef) ? "" : Path.GetDirectoryName(Path.GetDirectoryName(Path.GetFullPath(asmdef))) ?? "";
            }
        }

        public static string LaunchScript => Path.Combine(AddonDir, "triaxis_armory_launch.py");

        // ------------------------------------------------------------------------------------------------------------
        // The menu commands
        // ------------------------------------------------------------------------------------------------------------
        public static void ExportSelection(Category category)
        {
            var notes = new List<string>();
            var assets = TriaxisArmoryExtract.Exportable(Selection.objects, notes);
            if (assets.Count == 0)
            {
                EditorUtility.DisplayDialog("TriaxisArmory",
                    "Select models or prefabs in the Project window first, then right-click > TriaxisArmory > " +
                    Categories.MenuLabel(category).Replace('∕', '/') + ".", "OK");
                return;
            }
            var settings = TriaxisArmorySettings.instance;
            string blender = settings.ResolveBlender();
            if (blender == null || BlenderLocator.IsTooOld(blender))
            {
                string why = blender == null
                    ? "Blender was not found on this computer."
                    : blender + " is Blender " + BlenderLocator.VersionOf(blender) + "; TriaxisArmory needs Blender 4.4 or newer.";
                if (EditorUtility.DisplayDialog("TriaxisArmory",
                        why + "\n\nInstall Blender 4.4 or newer, or set where it is in Preferences > TriaxisArmory > Blender Program.",
                        "Open Preferences", "Cancel"))
                    SettingsService.OpenUserPreferences(TriaxisArmorySettingsProvider.SettingsPath);
                return;
            }
            string defaultFile = settings.LastBlendFile;
            if (string.IsNullOrEmpty(defaultFile))
                defaultFile = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.MyDocuments), "Weapons.blend");
            string title = category == Category.Weapons
                ? "TriaxisArmory: pick the .blend for " + assets.Count + " weapon(s) (an existing file or a new name)"
                : "TriaxisArmory: pick the .blend with your weapons for " + assets.Count + " " + Categories.Plural(category);
            if (!TriaxisArmoryFileDialog.PickBlendFile(title, defaultFile, out string blend)) return;
            if (!blend.EndsWith(".blend", StringComparison.OrdinalIgnoreCase)) blend += ".blend";
            settings.LastBlendFile = blend;
            settings.SaveNow();

            // A Blender without the add-on that has the file open would not see the import, and its next save would undo it.
            while (Bridge.FindLiveBlender(blend) == 0 && Bridge.IsOpenInAnyBlenderWindow(blend))
            {
                // Try Again is the default (Enter); importing anyway must be a deliberate click.
                int answer = EditorUtility.DisplayDialogComplex("TriaxisArmory: the file is open in Blender",
                    Path.GetFileName(blend) + " looks open in a Blender that is not running TriaxisArmory.\n\n" +
                    "That Blender would not show the new items, and saving there would overwrite them.\n\n" +
                    "Save and close the file in that Blender, then click Try Again.\n" +
                    "(To skip this next time, open TriaxisArmory's Setup panel in that Blender and click Install in This Blender.)\n\n" +
                    "Import Anyway imports into the saved file now.",
                    "Try Again", "Cancel", "Import Anyway");
                if (answer == 1) return;
                if (answer == 2) break;
            }

            var result = Send(assets, category, blend, Delivery.Auto, true);
            result.Notes.InsertRange(0, notes);
            string text = result.Message;
            if (result.Ok && result.Export != null && result.Export.Warnings.Count + result.Notes.Count > 0)
                text += " " + (result.Export.Warnings.Count + result.Notes.Count) + " note(s) in the Console.";
            if (result.Ok && Categories.IsAttachment(category) && !File.Exists(blend))
                text += " The file is new: export weapons into it too, every weapon gets these attachments.";
            foreach (string note in result.Notes) Debug.Log("[TriaxisArmory]   " + note);
            if (result.Export != null)
                foreach (string warning in result.Export.Warnings) Debug.LogWarning("[TriaxisArmory]   " + warning);
            Notify(text, result.Ok);
        }

        /// <summary>Exports the assets and hands them to Blender (also used by the tests).</summary>
        public static SendResult Send(IList<Object> assets, Category category, string blend, Delivery delivery, bool showProgress)
        {
            var settings = TriaxisArmorySettings.instance;
            var result = new SendResult();
            string id = Bridge.NewId();
            result.RequestId = id;
            string exportDir = Path.Combine(Bridge.ExportsDir, id);

            var items = new List<SourceItem>();
            try
            {
                for (int i = 0; i < assets.Count; i++)
                {
                    if (showProgress && EditorUtility.DisplayCancelableProgressBar("TriaxisArmory",
                            "Reading " + assets[i].name + " (" + (i + 1) + " of " + assets.Count + ")", (float)i / assets.Count))
                    {
                        result.Message = "Export cancelled.";
                        return result;
                    }
                    try
                    {
                        var item = TriaxisArmoryExtract.Build(assets[i], category == Category.Weapons, settings);
                        if (item.Parts.Count == 0) result.Notes.Add(assets[i].name + ": " + string.Join("; ", item.Warnings));
                        else items.Add(item);
                    }
                    catch (Exception error)
                    {
                        result.Notes.Add(assets[i].name + " could not be read: " + error.Message);
                        Debug.LogException(error);
                    }
                }
                if (showProgress) EditorUtility.DisplayProgressBar("TriaxisArmory", "Writing the export", 0.95f);
                var options = new ExportOptions
                {
                    Category = category,
                    WeaponForward = BlenderSpace.ForwardSetting(TriaxisArmorySettings.AxisName(settings.WeaponForwardAxis)),
                    AttachmentForward = BlenderSpace.ForwardSetting(TriaxisArmorySettings.AxisName(settings.AttachmentForwardAxis)),
                    ExportTextures = settings.ExportTextures,
                    Project = Application.productName,
                    Engine = "Unity " + Application.unityVersion,
                };
                result.Export = items.Count > 0 ? ExportWriter.Write(exportDir, Bridge.TextureCacheDir, items, options) : null;
            }
            finally
            {
                if (showProgress) EditorUtility.ClearProgressBar();
            }
            if (result.Export == null || result.Export.Items == 0)
            {
                result.Message = "Nothing could be exported: " + string.Join("; ", result.Notes);
                return result;
            }

            int livePid = Bridge.FindLiveBlender(blend);
            var mode = delivery;
            if (mode == Delivery.Auto)
                mode = livePid != 0 ? Delivery.Live : settings.OpenBlenderAfterExport ? Delivery.Launch : Delivery.Background;
            if (mode == Delivery.Live && livePid == 0)
            {
                result.Message = "No running Blender has " + Path.GetFileName(blend) + " open.";
                return result;
            }
            result.Delivery = mode;
            result.RequestPath = Bridge.WriteRequest(id, category, exportDir, blend, mode == Delivery.Live ? livePid : 0,
                settings.SaveBlendAfterImport, Application.productName);
            string what = result.Export.Items + " " + Categories.Plural(category);
            if (mode == Delivery.RequestOnly)
            {
                result.Ok = true;
                result.Message = "Wrote the request for " + what + " (" + result.RequestPath + ").";
                return result;
            }

            var entry = new Pending
            {
                id = id,
                blend = blend,
                request = result.RequestPath,
                delivery = mode.ToString(),
                category = (int)category,
                targetPid = mode == Delivery.Live ? livePid : 0,
                sent = Now,
                what = what,
                openWhenDone = mode == Delivery.Launch,
            };
            var list = Load();
            if (mode == Delivery.Live)
            {
                result.Message = "Sent " + what + " to the Blender that has " + Path.GetFileName(blend) + " open.";
            }
            else if (HasBackgroundImport(list, blend))
            {
                // Another windowless Blender is importing into this .blend: two Blenders saving one file keep only one import.
                entry.queued = true;
                result.Message = "Importing " + what + " into " + Path.GetFileName(blend) + " after the import that is still running.";
            }
            else
            {
                if (!StartBackground(entry, out string error))
                {
                    result.Message = "Could not start Blender: " + error;
                    return result;
                }
                result.Message = mode == Delivery.Launch
                    ? "Importing " + what + " into " + Path.GetFileName(blend) + "; Blender opens it when it is saved."
                    : "Importing " + what + " into " + Path.GetFileName(blend) + " in the background.";
            }
            entry.progressId = StartProgress(what, blend);
            list.items.Add(entry);
            Store(list);
            result.Ok = true;
            Bridge.CleanOld(settings.KeepExportDays);
            return result;
        }

        static bool IsBackground(Pending entry) =>
            entry.delivery == nameof(Delivery.Launch) || entry.delivery == nameof(Delivery.Background);

        static bool HasBackgroundImport(PendingList list, string blend, string exceptId = null) =>
            list.items.Exists(e => e.id != exceptId && IsBackground(e) && Bridge.SamePath(e.blend, blend));

        static bool StartBackground(Pending entry, out string error)
        {
            error = "";
            entry.queued = false;
            entry.sent = Now;
            try
            {
                using (var process = Bridge.Launch(TriaxisArmorySettings.instance.ResolveBlender(), LaunchScript, entry.blend, entry.request, true))
                    entry.blenderPid = process.Id;
                return true;
            }
            catch (Exception e)
            {
                error = e.Message;
                return false;
            }
        }

        /// <summary>Starts the oldest queued import into blend once no windowless import into it runs (its request is
        /// written again: the .blend may exist by now).</summary>
        static void StartNextQueued(PendingList list, string blend)
        {
            if (list.items.Exists(e => !e.queued && IsBackground(e) && Bridge.SamePath(e.blend, blend))) return;
            for (int i = 0; i < list.items.Count; i++)
            {
                var entry = list.items[i];
                if (!entry.queued || !Bridge.SamePath(entry.blend, blend)) continue;
                try
                {
                    if (File.Exists(entry.request)) File.Delete(entry.request);
                    entry.request = Bridge.WriteRequest(entry.id, (Category)entry.category, Path.Combine(Bridge.ExportsDir, entry.id),
                        entry.blend, 0, TriaxisArmorySettings.instance.SaveBlendAfterImport, Application.productName);
                    if (StartBackground(entry, out string error))
                    {
                        Debug.Log("[TriaxisArmory] Importing " + entry.what + " into " + Path.GetFileName(entry.blend) +
                                  " now (it waited for the previous import).");
                        return;
                    }
                    Notify("TriaxisArmory could not start Blender: " + error, false);
                }
                catch (Exception e)
                {
                    Notify("TriaxisArmory could not reach Blender: " + e.Message, false);
                }
                EndProgress(entry.progressId, false);
                list.items.RemoveAt(i);
                i--;
            }
        }

        static int StartProgress(string what, string blend)
        {
            try
            {
                return Progress.Start("TriaxisArmory", "Blender is importing " + what + " into " + Path.GetFileName(blend), Progress.Options.Indefinite);
            }
            catch (Exception)
            {
                return -1;
            }
        }

        static void EndProgress(int id, bool ok)
        {
            if (id < 0) return;
            try
            {
                if (Progress.Exists(id)) Progress.Finish(id, ok ? Progress.Status.Succeeded : Progress.Status.Failed);
            }
            catch (Exception)
            {
                // the progress item went with a script reload
            }
        }

        // ------------------------------------------------------------------------------------------------------------
        // Waiting for Blender (time-based: twice a second)
        // ------------------------------------------------------------------------------------------------------------
        static void Tick()
        {
            double t = EditorApplication.timeSinceStartup;
            if (t < nextTick) return;
            nextTick = t + 0.5;
            if (t > nextClean)
            {
                nextClean = t + 3600;   // at start-up, then hourly
                Bridge.CleanOld(TriaxisArmorySettings.instance.KeepExportDays);
            }
            string text = SessionState.GetString(PendingKey, "");
            if (string.IsNullOrEmpty(text)) return;
            var list = Load();
            if (list.items.Count == 0) return;
            bool changed = false;
            double now = Now;
            var freed = new List<string>();   // .blend files whose windowless import ended: their next queued import may start
            for (int i = list.items.Count - 1; i >= 0; i--)
            {
                var entry = list.items[i];
                string resultPath = Path.Combine(Bridge.ResultsDir, entry.id + ".json");
                if (File.Exists(resultPath))
                {
                    list.items.RemoveAt(i);
                    changed = true;
                    freed.Add(entry.blend);
                    if (entry.openWhenDone && HasBackgroundImport(list, entry.blend))
                    {
                        // More imports into this file wait: open it after the last one (a Blender showing it now would miss them).
                        entry.openWhenDone = false;
                        list.items.FindLast(e => IsBackground(e) && Bridge.SamePath(e.blend, entry.blend)).openWhenDone = true;
                    }
                    TakeResult(entry, resultPath);
                    continue;
                }
                if (entry.queued) continue;   // starts when the import before it ends
                bool waiting = File.Exists(entry.request);
                if (entry.delivery == nameof(Delivery.Live) && waiting)
                {
                    if (!Bridge.IsBlenderProcess(entry.targetPid))
                    {
                        // The Blender that had the file closed before taking the import: a new one opens the file and takes it.
                        File.Delete(entry.request);
                        try
                        {
                            entry.request = Bridge.WriteRequest(entry.id, (Category)entry.category, Path.Combine(Bridge.ExportsDir, entry.id),
                                entry.blend, 0, TriaxisArmorySettings.instance.SaveBlendAfterImport, Application.productName);
                            bool busy = HasBackgroundImport(list, entry.blend, entry.id);
                            entry.delivery = nameof(Delivery.Launch);
                            entry.targetPid = 0;
                            entry.sent = now;
                            entry.openWhenDone = true;
                            if (busy)
                            {
                                entry.queued = true;   // a windowless import into this file runs: this one follows it
                            }
                            else if (!StartBackground(entry, out string error))
                            {
                                throw new IOException(error);
                            }
                            Notify("The Blender with " + Path.GetFileName(entry.blend) + " closed before importing: opening it again with " + entry.what + ".", true);
                        }
                        catch (Exception error)
                        {
                            Notify("TriaxisArmory could not reach Blender: " + error.Message, false);
                            EndProgress(entry.progressId, false);
                            list.items.RemoveAt(i);
                        }
                        changed = true;
                        continue;
                    }
                    if (!entry.warned && now - entry.sent > 20.0)
                    {
                        entry.warned = true;
                        changed = true;
                        Notify("Blender has not taken the import yet (it may be busy): it will import " + entry.what + " into " +
                               Path.GetFileName(entry.blend) + " when it is free.", true);
                    }
                }
                else if (entry.delivery != nameof(Delivery.Live) && entry.blenderPid > 0 && !Bridge.IsBlenderProcess(entry.blenderPid)
                         && now - entry.sent > 3.0 && !File.Exists(resultPath))
                {
                    // the windowless Blender ended without an answer (crashed, or the add-on failed to load)
                    if (!File.Exists(resultPath))
                    {
                        Notify("Blender closed without importing " + entry.what + " into " + Path.GetFileName(entry.blend) +
                               ": nothing was changed. The file may be from a newer Blender than " +
                               TriaxisArmorySettings.instance.ResolveBlender() + ", or damaged; Blender's console says why.", false);
                        EndProgress(entry.progressId, false);
                        list.items.RemoveAt(i);
                        freed.Add(entry.blend);
                        changed = true;
                        continue;
                    }
                }
                if (now - entry.sent > 30 * 60)
                {
                    Notify("Blender has not answered about " + Path.GetFileName(entry.blend) + " for 30 minutes: TriaxisArmory stopped waiting.", false);
                    EndProgress(entry.progressId, false);
                    list.items.RemoveAt(i);
                    freed.Add(entry.blend);
                    changed = true;
                }
            }
            foreach (string blend in freed) StartNextQueued(list, blend);
            if (changed) Store(list);
        }

        static void TakeResult(Pending entry, string resultPath)
        {
            var result = Bridge.ReadJson(resultPath);
            if (result == null) return;
            bool ok = result.Bool("ok");
            string text = "Blender: " + result.Str("summary") + " (" + Path.GetFileName(entry.blend) + ")";
            var messages = result.List("messages");
            if (messages != null)
                foreach (object m in messages)
                    Debug.LogWarning("[TriaxisArmory]   " + m);
            Notify(text, ok);
            EndProgress(entry.progressId, ok);
            try
            {
                string keep = Path.Combine(Bridge.ExportsDir, entry.id, "result.json");
                if (Directory.Exists(Path.GetDirectoryName(keep)))
                {
                    if (File.Exists(keep)) File.Delete(keep);
                    File.Move(resultPath, keep);
                }
                else
                {
                    File.Delete(resultPath);
                }
            }
            catch (IOException)
            {
            }
            if (ok && entry.openWhenDone) OpenInBlender(entry.blend);
        }

        /// <summary>Opens the .blend in Blender (with the add-on loaded), unless a Blender shows it already.</summary>
        public static void OpenInBlender(string blend)
        {
            if (Bridge.FindLiveBlender(blend) != 0 || Bridge.IsOpenInAnyBlenderWindow(blend)) return;
            try
            {
                Bridge.Launch(TriaxisArmorySettings.instance.ResolveBlender(), LaunchScript, blend, null, false).Dispose();
            }
            catch (Exception error)
            {
                Notify("Could not open Blender: " + error.Message, false);
            }
        }

        public static void Notify(string text, bool ok)
        {
            if (ok) Debug.Log("[TriaxisArmory] " + text);
            else Debug.LogWarning("[TriaxisArmory] " + text);
            if (Application.isBatchMode) return;
            foreach (var window in Resources.FindObjectsOfTypeAll<EditorWindow>())
            {
                if (window.GetType().Name != "ProjectBrowser") continue;
                window.ShowNotification(new GUIContent(text), ok ? 5.0 : 10.0);
                break;
            }
        }

        /// <summary>Tests: forget what is pending (their Blender runs are waited for directly).</summary>
        internal static void ForgetPending() => SessionState.EraseString(PendingKey);

        /// <summary>Tests: start a windowless Blender for a written request and wait for its result.</summary>
        internal static JObject RunBackgroundAndWait(SendResult sent, string blend, double timeoutSeconds, out string message)
        {
            using (var process = Bridge.Launch(TriaxisArmorySettings.instance.ResolveBlender(), LaunchScript, blend, sent.RequestPath, true))
            {
                if (!process.WaitForExit((int)(timeoutSeconds * 1000)))
                {
                    try { process.Kill(); }
                    catch (Exception) { }
                    message = "Blender did not finish within " + timeoutSeconds + " s";
                    return null;
                }
            }
            var result = Bridge.ReadJson(Path.Combine(Bridge.ResultsDir, sent.RequestId + ".json"));
            message = result == null ? "Blender ended without writing a result" : result.Str("summary");
            return result;
        }
    }
}
