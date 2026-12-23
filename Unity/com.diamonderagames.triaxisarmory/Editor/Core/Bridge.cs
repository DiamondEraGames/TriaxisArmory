// TriaxisArmory for Unity - Diamond Era Games
// The bridge folder Unity, Unreal and Blender share (one per user):
//
//     <per-user data folder>/TriaxisArmory/Bridge  (or $TRIAXIS_ARMORY_BRIDGE)
//       Blenders/<pid>.json   every Blender with the add-on: pid, the .blend it has open, time (every 2 s)
//       Requests/<id>.json    an import to do: the export folder, the .blend, which Blender (pid) takes it
//       Exports/<id>/         the export: manifest.json, .ckmesh files
//       TextureCache/         one image per texture version, reused by later exports
//       Results/<id>.json     what Blender did, or what Unity did (Blender shows it)
//       Unitys/<pid>.json     every open Unity project with this package (every 2 s): where Send to Unity can send
//       ToUnity/<id>.json     what Blender wants built in Unity: the send folder and which Unity (pid) takes it
//       Sends/<id>/           what Blender sent: scene.json, the character, animations, textures
//
// The per-user data folder: %LOCALAPPDATA% on Windows, ~/Library/Application Support on macOS, ~/.config on Linux.

using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Globalization;
using System.IO;
using System.Runtime.InteropServices;
using System.Text;

namespace DiamondEraGames.TriaxisArmory.Core
{
#if UNITY_6000_5_OR_NEWER
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
#endif
    public static class Bridge
    {
        public static string OverrideDir;   // tests

        public static string Dir
        {
            get
            {
                if (!string.IsNullOrEmpty(OverrideDir)) return Path.GetFullPath(OverrideDir);
                string env = Environment.GetEnvironmentVariable("TRIAXIS_ARMORY_BRIDGE");
                if (!string.IsNullOrEmpty(env)) return Path.GetFullPath(env);
                return Path.Combine(UserDataDir(), "TriaxisArmory", "Bridge");
            }
        }

        public static string UserDataDir()
        {
            if (RuntimeInformation.IsOSPlatform(OSPlatform.Windows))
            {
                string local = Environment.GetEnvironmentVariable("LOCALAPPDATA");
                return string.IsNullOrEmpty(local) ? Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData) : local;
            }
            string home = Environment.GetEnvironmentVariable("HOME") ?? Environment.GetFolderPath(Environment.SpecialFolder.Personal);
            if (RuntimeInformation.IsOSPlatform(OSPlatform.OSX)) return Path.Combine(home, "Library", "Application Support");
            return Path.Combine(home, ".config");
        }

        public static string BlendersDir => Path.Combine(Dir, "Blenders");
        public static string RequestsDir => Path.Combine(Dir, "Requests");
        public static string ExportsDir => Path.Combine(Dir, "Exports");
        public static string ResultsDir => Path.Combine(Dir, "Results");
        public static string TextureCacheDir => Path.Combine(Dir, "TextureCache");
        public static string UnitysDir => Path.Combine(Dir, "Unitys");
        public static string ToUnityDir => Path.Combine(Dir, "ToUnity");

        public static string NewId()
        {
            return DateTime.Now.ToString("yyyyMMdd-HHmmss", CultureInfo.InvariantCulture) + "-" + Guid.NewGuid().ToString("N").Substring(0, 6);
        }

        public static string NormalizePath(string path)
        {
            if (string.IsNullOrEmpty(path)) return "";
            string full;
            try { full = Path.GetFullPath(path); }
            catch (Exception) { full = path; }
            full = full.Replace('\\', '/');
            return RuntimeInformation.IsOSPlatform(OSPlatform.Linux) ? full : full.ToLowerInvariant();
        }

        public static bool SamePath(string a, string b) => NormalizePath(a) == NormalizePath(b);

        public static bool IsBlenderProcess(int pid)
        {
            if (pid <= 0) return false;
            try
            {
                using (var p = Process.GetProcessById(pid))
                    return !p.HasExited && p.ProcessName.IndexOf("blender", StringComparison.OrdinalIgnoreCase) >= 0;
            }
            catch (Exception)
            {
                return false;
            }
        }

        static double UnixNow() => (DateTime.UtcNow - new DateTime(1970, 1, 1, 0, 0, 0, DateTimeKind.Utc)).TotalSeconds;

        /// <summary>The pid of a running Blender (with a window and the add-on) that has this .blend open, else 0.</summary>
        public static int FindLiveBlender(string blendFile)
        {
            if (!Directory.Exists(BlendersDir)) return 0;
            double now = UnixNow();
            foreach (string beat in Directory.GetFiles(BlendersDir, "*.json"))
            {
                JObject info;
                try { info = Json.ParseObject(File.ReadAllText(beat)); }
                catch (Exception) { continue; }
                int pid = (int)info.Num("pid");
                string file = info.Str("file");
                // A Blender busy with an import beats again only when it is done: it still has the file open and takes the
                // next request then. Treating it as gone would start a second Blender on the same file.
                double maxAge = info.Bool("busy") ? 30 * 60 : 15.0;
                if (info.Bool("background") || string.IsNullOrEmpty(file) || now - info.Num("time") > maxAge || !SamePath(file, blendFile))
                    continue;
                if (IsBlenderProcess(pid)) return pid;
            }
            return 0;
        }

        // ------------------------------------------------------------------------------------------------------------
        // Send to Unity
        // ------------------------------------------------------------------------------------------------------------
        static string BeatPath => Path.Combine(UnitysDir, Process.GetCurrentProcess().Id + ".json");

        /// <summary>Tells Blender that this project is open and takes what it sends.</summary>
        public static void BeatUnity(string project, string projectFolder, string engine, string plugin, double started)
        {
            var beat = new JObject()
                .Add("pid", Process.GetCurrentProcess().Id)
                .Add("project", project)
                .Add("project_file", projectFolder.Replace('\\', '/').TrimEnd('/') + "/Assets")   // Blender shows its folder
                .Add("engine", engine)
                .Add("plugin", plugin)
                .Add("takes_sends", true)
                .Add("started", started)
                .Add("time", UnixNow());
            Files.WriteText(BeatPath, Json.Write(beat));
        }

        public static void EndBeat()
        {
            try { File.Delete(BeatPath); }
            catch (Exception) { }   // the folder is gone, or Blender reads it: it is old in 15 seconds
        }

        /// <summary>The oldest send for this Unity: its id and folder. It is taken, so it does not come again.</summary>
        public static bool TakeSend(out string id, out string folder)
        {
            id = folder = "";
            if (!Directory.Exists(ToUnityDir)) return false;
            int me = Process.GetCurrentProcess().Id;
            var mine = new List<KeyValuePair<string, JObject>>();
            foreach (string path in Directory.GetFiles(ToUnityDir, "*.json"))
            {
                var request = ReadJson(path);
                if (request != null && (int)request.Num("target_pid") == me) mine.Add(new KeyValuePair<string, JObject>(path, request));
            }
            mine.Sort((a, b) => a.Value.Num("time").CompareTo(b.Value.Num("time")));
            foreach (var one in mine)
            {
                try { File.Delete(one.Key); }
                catch (IOException) { continue; }   // still being written: the next look
                id = one.Value.Str("id");
                folder = one.Value.Str("folder");
                if (id.Length > 0 && folder.Length > 0) return true;
            }
            return false;
        }

        public static void Answer(string id, bool ok, string summary, List<string> messages)
        {
            var list = new List<object>();
            foreach (string message in messages) list.Add(message);
            Files.WriteText(Path.Combine(ResultsDir, id + ".json"), Json.Write(new JObject()
                .Add("id", id).Add("ok", ok).Add("summary", summary).Add("messages", list).Add("time", UnixNow())));
        }

        /// <summary>
        /// Windows: whether a Blender window's title names the file. A Blender without the add-on that has it open would
        /// not see the import, and its next save would undo it.
        /// </summary>
        public static bool IsOpenInAnyBlenderWindow(string blendFile)
        {
            if (!RuntimeInformation.IsOSPlatform(OSPlatform.Windows)) return false;
            foreach (var p in Process.GetProcesses())
            {
                try
                {
                    if (p.ProcessName.IndexOf("blender", StringComparison.OrdinalIgnoreCase) < 0) continue;
                    if (TitleShowsFile(p.MainWindowTitle ?? "", blendFile)) return true;
                }
                catch (Exception)
                {
                    // a process that ended or that we may not read
                }
                finally
                {
                    p.Dispose();
                }
            }
            return false;
        }

        /// <summary>A Blender window title shows this .blend: its full path when the title has one, else its whole file name
        /// (not "Old_Weapons.blend" for "Weapons.blend").</summary>
        public static bool TitleShowsFile(string title, string blendFile)
        {
            if (string.IsNullOrEmpty(title)) return false;
            bool hasPath = title.Contains(":\\") || title.Contains(":/") || title.Contains("\\\\");
            if (hasPath)
            {
                string full = Path.GetFullPath(blendFile);
                return title.IndexOf(full, StringComparison.OrdinalIgnoreCase) >= 0 ||
                       title.IndexOf(full.Replace('\\', '/'), StringComparison.OrdinalIgnoreCase) >= 0;
            }
            string name = Path.GetFileName(blendFile);
            for (int at = title.IndexOf(name, StringComparison.OrdinalIgnoreCase); at >= 0;
                 at = title.IndexOf(name, at + 1, StringComparison.OrdinalIgnoreCase))
            {
                int end = at + name.Length;
                if ((at == 0 || !IsNameChar(title[at - 1])) && (end >= title.Length || !IsNameChar(title[end]))) return true;
            }
            return false;
        }

        static bool IsNameChar(char c) => char.IsLetterOrDigit(c) || c == '_' || c == '-' || c == '.';

        public static string WriteRequest(string id, Category category, string exportDir, string blendFile, int targetPid,
            bool saveAfterSetting, string project)
        {
            bool exists = File.Exists(blendFile);
            var request = new JObject()
                .Add("format", "triaxis_armory_request")
                .Add("version", 1)
                .Add("id", id)
                .Add("category", Categories.Id(category))
                // Native paths: Blender reads "//..." as relative to the open .blend, so a network share (\\server\share)
                // must keep its backslashes.
                .Add("export_dir", exportDir)
                .Add("blend_file", Path.GetFullPath(blendFile))
                .Add("create", !exists)
                // A Blender without a window must save (nobody else will); a live one saves when the setting says so.
                .Add("save_after", targetPid == 0 || saveAfterSetting || !exists)
                .Add("target_pid", targetPid)
                .Add("created_unix", Math.Floor(UnixNow()))
                .Add("source", "unity")
                .Add("unity_pid", Process.GetCurrentProcess().Id)
                .Add("project", project ?? "")
                .Add("bridge_dir", Dir.Replace('\\', '/'));
            string path = Path.Combine(RequestsDir, id + ".json");
            Files.WriteText(path, Json.Write(request));
            return path;
        }

        public static JObject ReadJson(string path)
        {
            try { return Json.ParseObject(File.ReadAllText(path)); }
            catch (Exception) { return null; }
        }

        static string Quote(string s) => "\"" + s + "\"";

        /// <summary>
        /// The program and arguments that start Blender with the add-on: windowless (-b, factory settings, quits after the
        /// request) or with its window (on Windows through blender-launcher.exe, which opens no console).
        /// </summary>
        public static void LaunchCommand(string blenderExe, string launchScript, string blendFile, string requestPath, bool background,
            out string program, out string arguments)
        {
            var args = new StringBuilder();
            program = blenderExe;
            if (background)
            {
                args.Append("-b --factory-startup ");
            }
            else if (RuntimeInformation.IsOSPlatform(OSPlatform.Windows))
            {
                string launcher = Path.Combine(Path.GetDirectoryName(blenderExe) ?? "", "blender-launcher.exe");
                if (File.Exists(launcher)) program = launcher;
            }
            if (!string.IsNullOrEmpty(blendFile) && File.Exists(blendFile)) args.Append(Quote(blendFile)).Append(' ');
            args.Append("--python ").Append(Quote(launchScript)).Append(" --");
            if (!string.IsNullOrEmpty(requestPath)) args.Append(" --ta-request ").Append(Quote(requestPath));
            args.Append(background ? " --ta-quit" : " --ta-show");
            arguments = args.ToString();
        }

        public static Process Launch(string blenderExe, string launchScript, string blendFile, string requestPath, bool background)
        {
            LaunchCommand(blenderExe, launchScript, blendFile, requestPath, background, out string program, out string arguments);
            var info = new ProcessStartInfo(program, arguments)
            {
                UseShellExecute = false,
                CreateNoWindow = background,
                WorkingDirectory = Path.GetDirectoryName(blenderExe) ?? "",
            };
            if (background)
            {
                info.RedirectStandardOutput = true;
                info.RedirectStandardError = true;
            }
            var process = new Process { StartInfo = info };
            if (background)
            {
                // drain Blender's console so it never blocks on a full pipe
                process.OutputDataReceived += (s, e) => { };
                process.ErrorDataReceived += (s, e) => { };
            }
            process.Start();
            if (background)
            {
                process.BeginOutputReadLine();
                process.BeginErrorReadLine();
            }
            return process;
        }

        /// <summary>Deletes old exports, results, requests, unused cached textures and heartbeats of closed Blenders.</summary>
        public static void CleanOld(int keepExportDays)
        {
            DateTime now = DateTime.UtcNow;
            try
            {
                if (Directory.Exists(ExportsDir))
                    foreach (string folder in Directory.GetDirectories(ExportsDir))
                    {
                        string manifest = Path.Combine(folder, "manifest.json");
                        DateTime stamp;
                        if (File.Exists(manifest))
                        {
                            stamp = File.GetLastWriteTimeUtc(manifest);
                        }
                        else
                        {
                            // No manifest: a cancelled or failed export. Its newest file says how old it is.
                            stamp = Directory.GetLastWriteTimeUtc(folder);
                            foreach (string file in Directory.GetFiles(folder, "*", SearchOption.AllDirectories))
                            {
                                DateTime t = File.GetLastWriteTimeUtc(file);
                                if (t > stamp) stamp = t;
                            }
                        }
                        if (stamp < now.AddDays(-Math.Max(1, keepExportDays)))
                            Directory.Delete(folder, true);
                    }
                DeleteOlder(ResultsDir, "*.json", now.AddDays(-2));
                DeleteOlder(RequestsDir, "*", now.AddDays(-1));
                DeleteOlder(TextureCacheDir, "*", now.AddDays(-30));
                DeleteOlder(ToUnityDir, "*", now.AddDays(-1));
                DeleteOlder(UnitysDir, "*", now.AddDays(-1));
                if (Directory.Exists(BlendersDir))
                    foreach (string beat in Directory.GetFiles(BlendersDir, "*.json"))
                        if (int.TryParse(Path.GetFileNameWithoutExtension(beat), out int pid) && !IsBlenderProcess(pid))
                            File.Delete(beat);
            }
            catch (IOException)
            {
                // another program is using a file: next time
            }
            catch (UnauthorizedAccessException)
            {
            }
        }

        static void DeleteOlder(string dir, string pattern, DateTime limit)
        {
            if (!Directory.Exists(dir)) return;
            foreach (string file in Directory.GetFiles(dir, pattern))
                if (File.GetLastWriteTimeUtc(file) < limit)
                    File.Delete(file);
        }
    }

    /// <summary>Where Blender is: the setting, $TRIAXIS_ARMORY_BLENDER, the program .blend files open with, the newest install.</summary>
    public static class BlenderLocator
    {
        [DllImport("shlwapi.dll", CharSet = CharSet.Unicode)]
        static extern uint AssocQueryString(uint flags, uint str, string assoc, string extra, StringBuilder output, ref uint size);

        const uint AssocStrExecutable = 2;

        /// <summary>The oldest Blender the add-on runs in (slotted actions).</summary>
        public static readonly Version MinVersion = new Version(4, 4);

        /// <summary>Blender's version from its program (Windows file version, else the "Blender X.Y" folder), null when unknown.</summary>
        public static Version VersionOf(string exe)
        {
            if (string.IsNullOrEmpty(exe)) return null;
            try
            {
                if (RuntimeInformation.IsOSPlatform(OSPlatform.Windows) && File.Exists(exe))
                {
                    var info = FileVersionInfo.GetVersionInfo(exe);
                    if (info.FileMajorPart > 0) return new Version(info.FileMajorPart, info.FileMinorPart);
                }
            }
            catch (Exception)
            {
            }
            string folder = Path.GetFileName(Path.GetDirectoryName(exe) ?? "") ?? "";
            if (folder.StartsWith("Blender ", StringComparison.OrdinalIgnoreCase) &&
                Version.TryParse(folder.Substring("Blender ".Length).Trim(), out Version v))
                return v;
            return null;
        }

        /// <summary>Known to be older than MinVersion (an unknown version is given the benefit of the doubt).</summary>
        public static bool IsTooOld(string exe)
        {
            var v = VersionOf(exe);
            return v != null && v < MinVersion;
        }

        public static string Find(string setting)
        {
            string fromSetting = Resolve(setting);
            if (fromSetting != null) return fromSetting;
            string fromEnv = Resolve(Environment.GetEnvironmentVariable("TRIAXIS_ARMORY_BLENDER"));
            if (fromEnv != null) return fromEnv;
            if (RuntimeInformation.IsOSPlatform(OSPlatform.Windows))
            {
                string newest = null;
                foreach (string root in new[]
                {
                    Environment.GetEnvironmentVariable("ProgramW6432"),
                    Environment.GetEnvironmentVariable("ProgramFiles"),
                })
                {
                    newest = Newest(root == null ? null : Path.Combine(root, "Blender Foundation"), "blender.exe");
                    if (newest != null) break;
                }
                // The Blender that opens .blend files, unless it is too old for the add-on and a newer one is installed.
                string associated = Resolve(Associated(".blend"));
                if (associated != null && (!IsTooOld(associated) || newest == null || IsTooOld(newest))) return associated;
                if (newest != null) return newest;
                string steam = Resolve(@"C:\Program Files (x86)\Steam\steamapps\common\Blender\blender.exe");
                if (steam != null) return steam;
                return associated;
            }
            if (RuntimeInformation.IsOSPlatform(OSPlatform.OSX))
            {
                return Resolve("/Applications/Blender.app") ??
                       Resolve(Path.Combine(Environment.GetEnvironmentVariable("HOME") ?? "", "Applications", "Blender.app"));
            }
            foreach (string dir in (Environment.GetEnvironmentVariable("PATH") ?? "").Split(Path.PathSeparator))
            {
                string candidate = Resolve(Path.Combine(dir, "blender"));
                if (candidate != null) return candidate;
            }
            return Resolve("/snap/bin/blender");
        }

        /// <summary>A usable Blender program from a path the user gave: the program, its folder, blender-launcher.exe or a .app.</summary>
        public static string Resolve(string path)
        {
            if (string.IsNullOrWhiteSpace(path)) return null;
            path = path.Trim().Trim('"');
            try
            {
                if (path.EndsWith(".app", StringComparison.OrdinalIgnoreCase) && Directory.Exists(path))
                {
                    string inner = Path.Combine(path, "Contents", "MacOS", "Blender");
                    return File.Exists(inner) ? inner : null;
                }
                if (Directory.Exists(path))
                {
                    foreach (string name in new[] { "blender.exe", "blender", "Blender" })
                        if (File.Exists(Path.Combine(path, name))) return Path.Combine(path, name);
                    return null;
                }
                if (!File.Exists(path)) return null;
                if (Path.GetFileName(path).Equals("blender-launcher.exe", StringComparison.OrdinalIgnoreCase))
                {
                    string exe = Path.Combine(Path.GetDirectoryName(path) ?? "", "blender.exe");
                    return File.Exists(exe) ? exe : null;
                }
                return Path.GetFileName(path).IndexOf("blender", StringComparison.OrdinalIgnoreCase) >= 0 ? path : null;
            }
            catch (Exception)
            {
                return null;
            }
        }

        static string Associated(string extension)
        {
            try
            {
                uint size = 1024;
                var sb = new StringBuilder((int)size);
                return AssocQueryString(0, AssocStrExecutable, extension, "open", sb, ref size) == 0 ? sb.ToString() : null;
            }
            catch (Exception)
            {
                return null;
            }
        }

        /// <summary>The highest "Blender X.Y" folder that holds the program.</summary>
        static string Newest(string root, string exe)
        {
            if (string.IsNullOrEmpty(root) || !Directory.Exists(root)) return null;
            string best = null;
            Version bestVersion = null;
            foreach (string dir in Directory.GetDirectories(root, "Blender*"))
            {
                string candidate = Path.Combine(dir, exe);
                if (!File.Exists(candidate)) continue;
                string tail = Path.GetFileName(dir).Substring("Blender".Length).Trim();
                if (!Version.TryParse(tail.Contains(".") ? tail : tail + ".0", out Version v)) v = new Version(0, 0);
                if (bestVersion == null || v > bestVersion)
                {
                    bestVersion = v;
                    best = candidate;
                }
            }
            return best;
        }
    }
}
