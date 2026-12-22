// Tests of the TriaxisArmory Unity package's core, outside Unity:
//   dotnet run -c Release -- --addon <folder with triaxis_armory_launch.py> --out <folder> [--blender <exe>]...
// Prints "CORE TESTS PASSED n/n" or "CORE TESTS FAILED k/n".

using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Globalization;
using System.IO;
using System.IO.Compression;
using System.Linq;
using System.Text;
using DiamondEraGames.TriaxisArmory.Core;

namespace DiamondEraGames.TriaxisArmory.CoreTests
{
    static class Program
    {
        static int passed, failed;
        static readonly List<string> Failures = new List<string>();

        internal static bool Check(string name, bool ok, string detail = "")
        {
            if (ok) passed++;
            else
            {
                failed++;
                Failures.Add(name + (detail.Length > 0 ? " :: " + detail : ""));
            }
            Console.WriteLine((ok ? "  ok   " : "  FAIL ") + name + (detail.Length > 0 ? " :: " + detail : ""));
            return ok;
        }

        static string Arg(string[] args, string name, string fallback = null)
        {
            int i = Array.IndexOf(args, name);
            return i >= 0 && i + 1 < args.Length ? args[i + 1] : fallback;
        }

        static int Main(string[] args)
        {
            CultureInfo.DefaultThreadCurrentCulture = CultureInfo.GetCultureInfo("de-DE");   // decimal commas must not leak into files
            CultureInfo.CurrentCulture = CultureInfo.GetCultureInfo("de-DE");
            string addon = Arg(args, "--addon");
            string outDir = Path.GetFullPath(Arg(args, "--out", Path.Combine(Path.GetTempPath(), "triaxis_core_tests")));
            var blenders = new List<string>();
            for (int i = 0; i < args.Length - 1; i++)
                if (args[i] == "--blender") blenders.Add(args[i + 1]);
            if (Directory.Exists(outDir)) Directory.Delete(outDir, true);
            Directory.CreateDirectory(outDir);

            Run("Format", FormatTests);
            Run("Geometry", GeometryTests);
            Run("Writer", () => WriterTests(outDir));
            Run("Bridge", () => BridgeTests(outDir));
            Run("Send to Unity", () => WayBack.Run(outDir));
            string real = Arg(args, "--real");
            if (addon != null)
                foreach (string blender in blenders)
                {
                    Run("Blender " + blender, () => BlenderRoundTrip(blender, addon, outDir));
                    if (real != null) Run("Real geometry, Unity path, " + blender, () => RealRoundTrip(blender, addon, outDir, real));
                }

            Console.WriteLine(failed == 0 ? "CORE TESTS PASSED " + passed + "/" + passed : "CORE TESTS FAILED " + failed + "/" + (passed + failed));
            foreach (string f in Failures) Console.WriteLine("  - " + f);
            return failed == 0 ? 0 : 1;
        }

        static void Run(string name, Action test)
        {
            Console.WriteLine("== " + name);
            try { test(); }
            catch (Exception error) { Check(name + " ran without an exception", false, error.ToString()); }
        }

        // ------------------------------------------------------------------------------------------------------------
        // Unity-style data
        // ------------------------------------------------------------------------------------------------------------
        static double Dot(double[] a, double[] b) => a[0] * b[0] + a[1] * b[1] + a[2] * b[2];

        static double[] Cross(double[] a, double[] b) =>
            new[] { a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0] };

        static double[] Sub(double[] a, double[] b) => new[] { a[0] - b[0], a[1] - b[1], a[2] - b[2] };

        /// <summary>A box as Unity stores one: 24 vertices (4 per face), triangles that face out in Unity's convention.</summary>
        static SourcePart UnityBox(double[] lo, double[] hi, int group, string name, int rigidBone = -1)
        {
            var part = new SourcePart { Name = name, RigidBone = rigidBone };
            var pos = new List<double>();
            var nrm = new List<double>();
            var uv = new List<float>();
            var tris = new List<int>();
            for (int axis = 0; axis < 3; axis++)
                for (int side = 0; side < 2; side++)
                {
                    var n = new double[3];
                    n[axis] = side == 0 ? -1 : 1;
                    int u = (axis + 1) % 3, v = (axis + 2) % 3;
                    var corners = new List<double[]>();
                    foreach (var (a, b) in new[] { (0, 0), (1, 0), (1, 1), (0, 1) })
                    {
                        var p = new double[3];
                        p[axis] = side == 0 ? lo[axis] : hi[axis];
                        p[u] = a == 0 ? lo[u] : hi[u];
                        p[v] = b == 0 ? lo[v] : hi[v];
                        corners.Add(p);
                        uv.Add(a);
                        uv.Add(b);
                    }
                    int start = pos.Count / 3;
                    foreach (var p in corners)
                    {
                        pos.AddRange(p);
                        nrm.AddRange(n);
                    }
                    // Unity: cross(b - a, c - a) points out of a front face
                    bool keep = Dot(Cross(Sub(corners[1], corners[0]), Sub(corners[2], corners[0])), n) > 0;
                    if (keep) tris.AddRange(new[] { start, start + 1, start + 2, start, start + 2, start + 3 });
                    else tris.AddRange(new[] { start, start + 2, start + 1, start, start + 3, start + 2 });
                }
            part.Positions = pos.ToArray();
            part.Normals = nrm.ToArray();
            part.UVs.Add(uv.ToArray());
            part.Submeshes.Add(new SourceSubmesh { Indices = tris.ToArray(), CornersPerFace = 3, Group = group });
            return part;
        }

        static double[] V(double x, double y, double z) => new[] { x, y, z };

        // ------------------------------------------------------------------------------------------------------------
        static void FormatTests()
        {
            BlenderSpace.Point(1, 2, 3, out double x, out double y, out double z);
            Check("Unity (1, 2, 3) is Blender (-1, -3, 2)", x == -1 && y == -3 && z == 2, x + "," + y + "," + z);
            Check("forward setting +Z -> +Y (the add-on's Unreal names; Blender -Y)", BlenderSpace.ForwardSetting("+Z") == "+Y");
            Check("forward setting -X -> +X", BlenderSpace.ForwardSetting("-X") == "+X");
            Check("forward setting AUTO", BlenderSpace.ForwardSetting("AUTO") == "AUTO");

            // A frame: Blender's bone Y = the Unity transform's local Y, a proper rotation
            var rot90y = new double[] { 0, 0, 1, 0, 1, 0, -1, 0, 0 };   // 90 degrees about Unity Y: local Z -> world +X
            var m = BlenderSpace.Frame(rot90y, 1, 2, 3);
            double[] bx = { m[0], m[4], m[8] }, by = { m[1], m[5], m[9] }, bz = { m[2], m[6], m[10] };
            double det = Dot(bx, Cross(by, bz));
            Check("frame is a proper rotation (det +1)", Math.Abs(det - 1) < 1e-9, det.ToString());
            BlenderSpace.Point(0, 1, 0, out double uyx, out double uyy, out double uyz);   // local Y = world Y
            Check("frame Y = the mapped local Y", Math.Abs(by[0] - uyx) + Math.Abs(by[1] - uyy) + Math.Abs(by[2] - uyz) < 1e-9,
                string.Join(",", by));
            BlenderSpace.Point(1, 0, 0, out double lzx, out double lzy, out double lzz);   // local Z = world +X here
            Check("frame Z = the mapped local Z", Math.Abs(bz[0] - lzx) + Math.Abs(bz[1] - lzy) + Math.Abs(bz[2] - lzz) < 1e-9,
                string.Join(",", bz));
            Check("frame position mapped", m[3] == -1 && m[7] == -3 && m[11] == 2);

            // JSON: escapes, unicode, numbers in any culture
            var obj = new JObject().Add("path", "C:\\Weapons\\\"AK\" ü/ü").Add("n", 0.1).Add("f", 1.5f).Add("list", new List<object> { 1, "a", true, null });
            string text = Json.Write(obj);
            var back = Json.ParseObject(text);
            Check("JSON round trip of a path with quotes and unicode", back.Str("path") == "C:\\Weapons\\\"AK\" ü/ü");
            Check("JSON numbers use a decimal point in any culture", text.Contains("0.1") && text.Contains("1.5") && !text.Contains("0,1"), text);
            Check("JSON list", back.List("list").Count == 4 && back.List("list")[3] == null);
        }

        static void GeometryTests()
        {
            // Unity's built-in Quad: faces -Z, triangles (0, 3, 1), (3, 0, 2)
            var quad = new SourcePart
            {
                Positions = new double[] { -0.5, -0.5, 0, 0.5, -0.5, 0, -0.5, 0.5, 0, 0.5, 0.5, 0 },
                Normals = new double[] { 0, 0, -1, 0, 0, -1, 0, 0, -1, 0, 0, -1 },
            };
            quad.UVs.Add(new float[] { 0, 0, 1, 0, 0, 1, 1, 1 });
            quad.Submeshes.Add(new SourceSubmesh { Indices = new[] { 0, 3, 1, 3, 0, 2 }, CornersPerFace = 3 });
            var mesh = Geometry.Build(new List<SourcePart> { quad }, new List<MeshGroup> { new MeshGroup() }, null);
            Check("quad: 4 vertices, 2 faces", mesh.VertexCount == 4 && mesh.FaceCount == 2);
            Check("quad: every face faces where its normals point", FacesAgree(mesh, out string why), why);
            Check("quad: normal is Blender +Y (Unity -Z)", Math.Abs(mesh.Normals[1] - 1) < 1e-6, string.Join(",", mesh.Normals.Take(3)));

            var box = UnityBox(V(-0.1, -0.2, -0.3), V(0.1, 0.2, 0.3), 0, "box");
            var boxMesh = Geometry.Build(new List<SourcePart> { box }, new List<MeshGroup> { new MeshGroup() }, null);
            Check("box: Unity's 24 split vertices weld to 8", boxMesh.VertexCount == 8, boxMesh.VertexCount.ToString());
            Check("box: 12 triangles", boxMesh.FaceCount == 12);
            Check("box: faces agree with normals", FacesAgree(boxMesh, out why), why);
            Check("box: every face points out", FacesOut(boxMesh, out why), why);
            Check("box: extents mapped (x 0.2, y 0.6, z 0.4)", Extent(boxMesh, 0) > 0.199 && Extent(boxMesh, 1) > 0.599 && Extent(boxMesh, 2) > 0.399);

            // a mirrored part (negative scale baked in): Unity flips its faces back
            var mirrored = UnityBox(V(-0.1, -0.2, -0.3), V(0.1, 0.2, 0.3), 0, "mirrored");
            for (int i = 0; i < mirrored.Positions.Length; i += 3) mirrored.Positions[i] = -mirrored.Positions[i];
            for (int i = 0; i < mirrored.Normals.Length; i += 3) mirrored.Normals[i] = -mirrored.Normals[i];
            mirrored.Mirrored = true;
            var mirroredMesh = Geometry.Build(new List<SourcePart> { mirrored }, new List<MeshGroup> { new MeshGroup() }, null);
            Check("mirrored part: faces still point out", FacesOut(mirroredMesh, out why), why);

            // quads topology
            var quads = new SourcePart { Positions = quad.Positions, Normals = quad.Normals };
            quads.Submeshes.Add(new SourceSubmesh { Indices = new[] { 0, 2, 3, 1 }, CornersPerFace = 4 });
            var quadsMesh = Geometry.Build(new List<SourcePart> { quads }, new List<MeshGroup> { new MeshGroup() }, null);
            Check("quad topology: one 4-corner face", quadsMesh.FaceCount == 1 && quadsMesh.FaceSizes[0] == 4);

            // skin: two bones, welded corners keep their weights
            var bones = new List<SourceBone> { new SourceBone { Name = "root" }, new SourceBone { Name = "slide", Parent = 0, Position = V(0, 0.1, 0) } };
            var a = UnityBox(V(-0.1, -0.1, -0.1), V(0.1, 0.0, 0.1), 0, "frame", rigidBone: 0);
            var b = UnityBox(V(-0.1, 0.0, -0.1), V(0.1, 0.1, 0.1), 0, "slide", rigidBone: 1);
            var skinned = Geometry.Build(new List<SourcePart> { a, b }, new List<MeshGroup> { new MeshGroup() }, bones);
            Check("skin: parts stay apart (16 vertices)", skinned.VertexCount == 16, skinned.VertexCount.ToString());
            Check("skin: one influence per vertex", skinned.SkinCounts.All(c => c == 1) && skinned.SkinBones.Length == 16);
            Check("skin: slide vertices on bone 1", skinned.SkinBones.Skip(8).All(x => x == 1) && skinned.SkinBones.Take(8).All(x => x == 0));
            Check("skin: bones written parents first", skinned.Bones.Count == 2 && skinned.Bones[1].Parent == 0);

            // degenerate faces are left out, counted
            var broken = new SourcePart { Positions = new double[] { 0, 0, 0, 0, 0, 0, 1, 0, 0 } };
            broken.Submeshes.Add(new SourceSubmesh { Indices = new[] { 0, 1, 2 } });
            var brokenMesh = Geometry.Build(new List<SourcePart> { broken }, new List<MeshGroup> { new MeshGroup() }, null);
            Check("a face on one point twice is dropped and counted", brokenMesh.FaceCount == 0 && brokenMesh.DroppedFaces == 1);
        }

        static double Extent(MeshData m, int axis)
        {
            double lo = double.MaxValue, hi = double.MinValue;
            for (int i = axis; i < m.Positions.Length; i += 3)
            {
                lo = Math.Min(lo, m.Positions[i]);
                hi = Math.Max(hi, m.Positions[i]);
            }
            return hi - lo;
        }

        static double[] P(MeshData m, int v) => new double[] { m.Positions[v * 3], m.Positions[v * 3 + 1], m.Positions[v * 3 + 2] };

        /// <summary>Blender's face normal (corner order, right-handed) agrees with the corner normals.</summary>
        static bool FacesAgree(MeshData m, out string why)
        {
            int c = 0;
            for (int f = 0; f < m.FaceCount; f++)
            {
                var n = Cross(Sub(P(m, m.CornerVerts[c + 1]), P(m, m.CornerVerts[c])), Sub(P(m, m.CornerVerts[c + 2]), P(m, m.CornerVerts[c])));
                var cn = new double[] { m.Normals[c * 3], m.Normals[c * 3 + 1], m.Normals[c * 3 + 2] };
                if (Dot(n, cn) <= 0)
                {
                    why = "face " + f + " faces away from its normals";
                    return false;
                }
                c += m.FaceSizes[f];
            }
            why = "";
            return true;
        }

        static bool FacesOut(MeshData m, out string why)
        {
            var center = new double[3];
            for (int v = 0; v < m.VertexCount; v++)
                for (int k = 0; k < 3; k++) center[k] += m.Positions[v * 3 + k] / m.VertexCount;
            int c = 0;
            for (int f = 0; f < m.FaceCount; f++)
            {
                var a = P(m, m.CornerVerts[c]);
                var n = Cross(Sub(P(m, m.CornerVerts[c + 1]), a), Sub(P(m, m.CornerVerts[c + 2]), a));
                if (Dot(n, Sub(a, center)) <= 0)
                {
                    why = "face " + f + " points in";
                    return false;
                }
                c += m.FaceSizes[f];
            }
            why = "";
            return true;
        }

        // ------------------------------------------------------------------------------------------------------------
        static void BridgeTests(string outDir)
        {
            // Which Blender window shows a .blend: its whole path when the title has one, else its whole file name.
            string blend = @"C:\Work\Guns\Weapons.blend";
            Check("title with the file's path: found", Bridge.TitleShowsFile(@"Weapons.blend - C:\Work\Guns\Weapons.blend - Blender 5.0", blend));
            Check("title with the same name in another folder: not found", !Bridge.TitleShowsFile(@"Weapons.blend - D:\Other\Weapons.blend - Blender 5.0", blend));
            Check("title with a longer name (Old_Weapons.blend): not found", !Bridge.TitleShowsFile("Blender [Old_Weapons.blend]", blend));
            Check("title with only the name: found", Bridge.TitleShowsFile("* Weapons.blend - Blender 4.4", blend));
            Check("title with forward slashes: found", Bridge.TitleShowsFile("Blender [C:/Work/Guns/Weapons.blend]", blend));

            // Blender's version from its program; older than 4.4 is refused.
            foreach (string dir in Directory.Exists(@"C:\Program Files\Blender Foundation") ? Directory.GetDirectories(@"C:\Program Files\Blender Foundation", "Blender *") : new string[0])
            {
                string exe = Path.Combine(dir, "blender.exe");
                if (!File.Exists(exe)) continue;
                var folder = Version.Parse(Path.GetFileName(dir).Substring("Blender ".Length));
                var v = BlenderLocator.VersionOf(exe);
                Check("version of " + Path.GetFileName(dir) + " = " + v, v != null && v.Major == folder.Major && v.Minor == folder.Minor);
                Check(Path.GetFileName(dir) + (folder < new Version(4, 4) ? " is too old" : " is new enough"), BlenderLocator.IsTooOld(exe) == (folder < new Version(4, 4)));
            }
            string found = BlenderLocator.Find(null);
            Check("the Blender found is 4.4 or newer when one is installed: " + found, found == null || !BlenderLocator.IsTooOld(found));

            // Requests carry native paths: a network share keeps its backslashes (Blender reads "//..." as relative).
            Bridge.OverrideDir = Path.Combine(outDir, "BridgeTests");
            string unc = @"\\server\share\anims\Weapons.blend";
            string request = Bridge.WriteRequest("req1", Category.Weapons, Path.Combine(Bridge.ExportsDir, "req1"), unc, 0, true, "T");
            var json = Json.ParseObject(File.ReadAllText(request));
            Check("network share path stays \\\\server\\share\\... in the request", json.Str("blend_file") == unc, json.Str("blend_file"));
            Check("request names the export folder natively", json.Str("export_dir") == Path.Combine(Bridge.ExportsDir, "req1"), json.Str("export_dir"));

            // Old exports go, a cancelled one (no manifest) too; a fresh one stays.
            string oldDone = Path.Combine(Bridge.ExportsDir, "old_done");
            string oldCancelled = Path.Combine(Bridge.ExportsDir, "old_cancelled");
            string fresh = Path.Combine(Bridge.ExportsDir, "fresh_cancelled");
            foreach (string d in new[] { oldDone, oldCancelled, fresh }) Directory.CreateDirectory(d);
            File.WriteAllText(Path.Combine(oldDone, "manifest.json"), "{}");
            File.WriteAllText(Path.Combine(oldCancelled, "item_0.ckmesh"), "x");
            File.WriteAllText(Path.Combine(fresh, "item_0.ckmesh"), "x");
            var old = DateTime.UtcNow.AddDays(-10);
            File.SetLastWriteTimeUtc(Path.Combine(oldDone, "manifest.json"), old);
            File.SetLastWriteTimeUtc(Path.Combine(oldCancelled, "item_0.ckmesh"), old);
            Directory.SetLastWriteTimeUtc(oldCancelled, old);
            Bridge.CleanOld(3);
            Check("an old export is cleaned up", !Directory.Exists(oldDone));
            Check("an old cancelled export (no manifest) is cleaned up", !Directory.Exists(oldCancelled));
            Check("a fresh cancelled export stays", Directory.Exists(fresh));
            Bridge.OverrideDir = null;
        }

        static void WriterTests(string outDir)
        {
            var bones = new List<SourceBone> { new SourceBone { Name = "root" }, new SourceBone { Name = "slide", Parent = 0, Position = V(0, 0.1, 0) } };
            var mesh = Geometry.Build(new List<SourcePart>
            {
                UnityBox(V(-0.1, -0.1, -0.1), V(0.1, 0, 0.1), 0, "a", 0),
                UnityBox(V(-0.1, 0, -0.1), V(0.1, 0.1, 0.1), 0, "b", 1),
            }, new List<MeshGroup> { new MeshGroup { Slot = "Body", Material = "unity:x" } }, bones);
            string path = Path.Combine(outDir, "format_v2.ckmesh");
            MeshFile.Write(path, mesh);
            var back = MeshFile.Read(path);
            Check(".ckmesh v2 round trip: counts", back.VertexCount == mesh.VertexCount && back.FaceCount == mesh.FaceCount && back.Bones.Count == 2);
            Check(".ckmesh v2 round trip: values", back.Positions.SequenceEqual(mesh.Positions) && back.SkinBones.SequenceEqual(mesh.SkinBones)
                                                  && back.Bones[1].Matrix.SequenceEqual(mesh.Bones[1].Matrix));
            Check(".ckmesh header says version 2, Blender space, metres", (int)back.Header.Num("version") == 2 && back.Header.Str("space") == "blender");
            bool refused = false;
            try
            {
                mesh.SkinBones[0] = 9;
                MeshFile.Write(Path.Combine(outDir, "bad.ckmesh"), mesh);
            }
            catch (InvalidDataException) { refused = true; }
            Check("a weight on a missing bone is refused", refused);

            // the export folder: manifest, textures cached once, source id stable
            Bridge.OverrideDir = Path.Combine(outDir, "WriterBridge");
            var items = new List<SourceItem> { Rifle(outDir) };
            var r1 = ExportWriter.Write(Path.Combine(Bridge.ExportsDir, "a"), Bridge.TextureCacheDir, items, new ExportOptions { Project = "T", Engine = "Unity test" });
            var r2 = ExportWriter.Write(Path.Combine(Bridge.ExportsDir, "b"), Bridge.TextureCacheDir, new List<SourceItem> { Rifle(outDir) }, new ExportOptions());
            var m1 = Json.ParseObject(File.ReadAllText(r1.Manifest));
            var m2 = Json.ParseObject(File.ReadAllText(r2.Manifest));
            var item1 = (JObject)m1.List("items")[0];
            var item2 = (JObject)m2.List("items")[0];
            Check("manifest: format, version, category, source", m1.Str("format") == "triaxis_armory_export" && (int)m1.Num("version") == 1
                                                                && m1.Str("category") == "weapons" && m1.Str("source") == "unity");
            Check("manifest item: static, 2 materials, a Muzzle socket", item1.Str("type") == "static" && item1.List("materials").Count == 2
                                                                         && ((JObject)item1.List("sockets")[0]).Str("name") == "Muzzle");
            var textures = ((JObject)item1.List("materials")[0]).Obj("textures");
            Check("material: base color, normal and metallic-smoothness textures", textures.Has("base_color") && textures.Has("normal") && textures.Has("metallic_smoothness"));
            Check("texture files exist", textures.All(t => File.Exists((string)t.Value)));
            Check("textures are cached once (3 files)", Directory.GetFiles(Bridge.TextureCacheDir).Length == 3, Directory.GetFiles(Bridge.TextureCacheDir).Length.ToString());
            Check("same input, same source id", item1.Str("source_id") == item2.Str("source_id") && item1.Str("source_id").Length > 10);
            var moved = Rifle(outDir);
            moved.Parts[0].Positions[0] += 0.01;
            var r3 = ExportWriter.Write(Path.Combine(Bridge.ExportsDir, "c"), Bridge.TextureCacheDir, new List<SourceItem> { moved }, new ExportOptions());
            var item3 = (JObject)Json.ParseObject(File.ReadAllText(r3.Manifest)).List("items")[0];
            Check("changed geometry, new source id", item3.Str("source_id") != item1.Str("source_id"));
            Check("normal maps are not flipped (Unity is OpenGL style)", ((JObject)item1.List("materials")[0]).Bool("normal_flip_green", true) == false);

            // request + launch command
            string request = Bridge.WriteRequest("req1", Category.Scopes, Path.Combine(Bridge.ExportsDir, "a"), Path.Combine(outDir, "My Weapons.blend"), 0, false, "T");
            var req = Json.ParseObject(File.ReadAllText(request));
            Check("request: category, create, save_after (windowless Blender saves), bridge_dir",
                req.Str("category") == "scopes" && req.Bool("create") && req.Bool("save_after") && req.Str("bridge_dir").Length > 0);
            Bridge.LaunchCommand(@"C:\B\blender.exe", @"C:\A b\launch.py", Path.Combine(outDir, "missing.blend"), @"C:\R\r 1.json", true, out string prog, out string cmd);
            Check("launch command: windowless, quoted paths, no missing file", prog == @"C:\B\blender.exe" &&
                cmd == "-b --factory-startup --python \"C:\\A b\\launch.py\" -- --ta-request \"C:\\R\\r 1.json\" --ta-quit", cmd);
            Bridge.OverrideDir = null;
        }

        // ------------------------------------------------------------------------------------------------------------
        // Unity-like test items
        // ------------------------------------------------------------------------------------------------------------
        static uint[] crcTable;

        static uint Crc(byte[] data, int start, int count, uint crc = 0xFFFFFFFF)
        {
            if (crcTable == null)
            {
                crcTable = new uint[256];
                for (uint n = 0; n < 256; n++)
                {
                    uint c = n;
                    for (int k = 0; k < 8; k++) c = (c & 1) != 0 ? 0xEDB88320u ^ (c >> 1) : c >> 1;
                    crcTable[n] = c;
                }
            }
            for (int i = start; i < start + count; i++) crc = crcTable[(crc ^ data[i]) & 0xFF] ^ (crc >> 8);
            return crc;
        }

        static void Chunk(Stream s, string type, byte[] data)
        {
            var len = BitConverter.GetBytes(data.Length);
            Array.Reverse(len);
            s.Write(len, 0, 4);
            var all = Encoding.ASCII.GetBytes(type).Concat(data).ToArray();
            s.Write(all, 0, all.Length);
            var crc = BitConverter.GetBytes(Crc(all, 0, all.Length) ^ 0xFFFFFFFF);
            Array.Reverse(crc);
            s.Write(crc, 0, 4);
        }

        static string WritePng(string path, int w, int h, Func<int, int, byte[]> pixel)
        {
            if (File.Exists(path)) return path;
            Directory.CreateDirectory(Path.GetDirectoryName(path));
            var raw = new MemoryStream();
            for (int y = 0; y < h; y++)
            {
                raw.WriteByte(0);
                for (int x = 0; x < w; x++) raw.Write(pixel(x, y), 0, 4);
            }
            var packed = new MemoryStream();
            using (var z = new ZLibStream(packed, CompressionLevel.Fastest, true)) raw.WriteTo(z);
            using (var f = File.Create(path))
            {
                f.Write(new byte[] { 137, 80, 78, 71, 13, 10, 26, 10 }, 0, 8);
                var ihdr = new byte[13];
                var wb = BitConverter.GetBytes(w);
                var hb = BitConverter.GetBytes(h);
                Array.Reverse(wb);
                Array.Reverse(hb);
                Array.Copy(wb, 0, ihdr, 0, 4);
                Array.Copy(hb, 0, ihdr, 4, 4);
                ihdr[8] = 8;
                ihdr[9] = 6;
                Chunk(f, "IHDR", ihdr);
                Chunk(f, "IDAT", packed.ToArray());
                Chunk(f, "IEND", new byte[0]);
            }
            return path;
        }

        static SourceTexture Tex(string outDir, string name, Func<int, int, byte[]> pixel)
        {
            string file = WritePng(Path.Combine(outDir, "Textures", name + ".png"), 64, 64, pixel);
            return new SourceTexture { Name = name, File = file, Key = "Assets/Textures/" + name + ".png|1" };
        }

        /// <summary>A rifle as Unity holds one: barrel along +Z, a Muzzle child, two materials.</summary>
        static SourceItem Rifle(string outDir)
        {
            var item = new SourceItem { Name = "Rifle_Unity", Asset = "unity:rifle-guid", AssetPath = "Assets/Weapons/Rifle_Unity.prefab" };
            item.Parts.Add(UnityBox(V(-0.025, -0.06, -0.25), V(0.025, 0.06, 0.35), 0, "Receiver"));
            item.Parts.Add(UnityBox(V(-0.012, -0.012, 0.35), V(0.012, 0.012, 0.75), 1, "Barrel"));
            item.Parts.Add(UnityBox(V(-0.03, -0.12, -0.62), V(0.03, 0.06, -0.25), 0, "Stock"));
            item.Parts.Add(UnityBox(V(-0.02, -0.18, -0.12), V(0.02, -0.06, -0.06), 0, "Grip"));
            var body = new SourceMaterial { Slot = "Body", Name = "M_Rifle_Body", Id = "unity:mat-body" };
            body.Textures["base_color"] = Tex(outDir, "T_Rifle_Albedo", (x, y) => new byte[] { (byte)(60 + x), 70, (byte)(80 + y), 255 });
            body.Textures["normal"] = Tex(outDir, "T_Rifle_Normal", (x, y) => new byte[] { 128, (byte)(110 + (y % 8) * 5), 255, 255 });
            body.Textures["metallic_smoothness"] = Tex(outDir, "T_Rifle_MetallicSmoothness", (x, y) => new byte[] { 230, 0, 0, 160 });
            body.Values.Add("base_color_tint", new[] { 1f, 1f, 1f, 1f }).Add("normal_strength", 1.0f).Add("roughness_value", 0.4f).Add("metallic_value", 1f).Add("blend_mode", "opaque");
            var barrel = new SourceMaterial { Slot = "Barrel", Name = "M_Rifle_Barrel", Id = "unity:mat-barrel" };
            barrel.Values.Add("base_color_value", new[] { 0.05f, 0.05f, 0.05f, 1f }).Add("roughness_value", 0.3f).Add("metallic_value", 0.8f).Add("blend_mode", "opaque")
                .Add("emissive_value", new[] { 0f, 0f, 0f, 1f });
            item.Materials.Add(body);
            item.Materials.Add(barrel);
            item.Sockets.Add(new SourceSocket { Name = "Muzzle", Position = V(0, 0, 0.75) });
            item.Sockets.Add(new SourceSocket { Name = "Sight_Rear", Position = V(0, 0.07, 0.0) });
            return item;
        }

        /// <summary>A skinned pistol (root, slide, magazine), no muzzle point: the thin end finds its front.</summary>
        static SourceItem Pistol()
        {
            var item = new SourceItem { Name = "SK_Pistol_Unity", Asset = "unity:pistol-guid", AssetPath = "Assets/Weapons/SK_Pistol_Unity.fbx" };
            item.Bones.Add(new SourceBone { Name = "root" });
            item.Bones.Add(new SourceBone { Name = "slide", Parent = 0, Position = V(0, 0.03, 0) });
            item.Bones.Add(new SourceBone { Name = "magazine", Parent = 0, Position = V(0, -0.05, -0.06) });
            item.Parts.Add(UnityBox(V(-0.014, 0.0, -0.09), V(0.014, 0.025, 0.1), 0, "Frame", 0));
            item.Parts.Add(UnityBox(V(-0.015, 0.025, -0.09), V(0.015, 0.05, 0.1), 0, "Slide", 1));
            item.Parts.Add(UnityBox(V(-0.016, -0.11, -0.09), V(0.016, 0.0, -0.03), 0, "Grip", 0));
            item.Parts.Add(UnityBox(V(-0.012, -0.12, -0.085), V(0.012, -0.02, -0.04), 0, "Mag", 2));
            item.Materials.Add(new SourceMaterial { Slot = "Pistol", Name = "M_Pistol", Id = "unity:mat-pistol" });
            item.Materials[0].Values.Add("base_color_value", new[] { 0.1f, 0.1f, 0.1f, 1f }).Add("blend_mode", "opaque");
            return item;
        }

        /// <summary>An SMG made of parts (Weapon Parts As Bones): each part on its own bone.</summary>
        static SourceItem PartsSmg()
        {
            var item = new SourceItem { Name = "PF_SMG_Parts", Asset = "unity:smg-guid", AssetPath = "Assets/Weapons/PF_SMG_Parts.prefab" };
            item.Bones.Add(new SourceBone { Name = "PF_SMG_Parts" });
            item.Bones.Add(new SourceBone { Name = "Magazine", Parent = 0, Position = V(0, -0.06, 0.05) });
            item.Bones.Add(new SourceBone { Name = "Bolt", Parent = 0, Position = V(0, 0.04, 0.0) });
            item.Parts.Add(UnityBox(V(-0.025, -0.05, -0.2), V(0.025, 0.05, 0.2), 0, "Body", 0));
            item.Parts.Add(UnityBox(V(-0.01, -0.01, 0.2), V(0.01, 0.01, 0.38), 0, "Barrel", 0));
            item.Parts.Add(UnityBox(V(-0.015, -0.2, 0.02), V(0.015, -0.05, 0.08), 0, "Magazine", 1));
            item.Parts.Add(UnityBox(V(-0.01, 0.05, -0.05), V(0.01, 0.065, 0.05), 0, "Bolt", 2));
            item.Materials.Add(new SourceMaterial { Slot = "SMG", Name = "M_SMG", Id = "unity:mat-smg" });
            item.Materials[0].Values.Add("base_color_value", new[] { 0.2f, 0.22f, 0.2f, 1f }).Add("blend_mode", "opaque");
            item.Sockets.Add(new SourceSocket { Name = "Muzzle", Bone = "PF_SMG_Parts", Position = V(0, 0, 0.38) });
            return item;
        }

        static SourceItem Attachment(string name, double[] lo, double[] hi)
        {
            var item = new SourceItem { Name = name, Asset = "unity:" + name, AssetPath = "Assets/Attachments/" + name + ".prefab" };
            item.Parts.Add(UnityBox(lo, hi, 0, name));
            item.Materials.Add(new SourceMaterial { Slot = name, Name = "M_" + name, Id = "unity:mat-" + name });
            item.Materials[0].Values.Add("base_color_value", new[] { 0.3f, 0.3f, 0.35f, 1f }).Add("blend_mode", "opaque");
            return item;
        }

        static readonly (Category Kind, string Name, double[] Lo, double[] Hi)[] Attachments =
        {
            (Category.Scopes, "Scope_Unity", new[] { -0.02, -0.02, -0.08 }, new[] { 0.02, 0.02, 0.08 }),
            (Category.LasersLights, "Laser_Unity", new[] { -0.012, -0.012, -0.04 }, new[] { 0.012, 0.012, 0.04 }),
            (Category.Underbarrels, "Launcher_Unity", new[] { -0.03, -0.03, -0.15 }, new[] { 0.03, 0.03, 0.15 }),
            (Category.Stocks, "Stock_Unity", new[] { -0.02, -0.05, -0.12 }, new[] { 0.02, 0.05, 0.12 }),
            (Category.Grips, "Grip_Unity", new[] { -0.015, -0.05, -0.02 }, new[] { 0.015, 0.05, 0.02 }),
            (Category.Muzzles, "Suppressor_Unity", new[] { -0.018, -0.018, -0.09 }, new[] { 0.018, 0.018, 0.09 }),
            (Category.Other, "Charm_Unity", new[] { -0.01, -0.02, -0.03 }, new[] { 0.01, 0.02, 0.03 }),
        };

        // ------------------------------------------------------------------------------------------------------------
        static int RunProcess(string exe, string arguments, int timeoutMs, out string output)
        {
            var info = new ProcessStartInfo(exe, arguments)
            {
                UseShellExecute = false,
                CreateNoWindow = true,
                RedirectStandardOutput = true,
                RedirectStandardError = true,
            };
            var sb = new StringBuilder();
            using (var p = new Process { StartInfo = info })
            {
                p.OutputDataReceived += (s, e) => { if (e.Data != null) lock (sb) sb.AppendLine(e.Data); };
                p.ErrorDataReceived += (s, e) => { if (e.Data != null) lock (sb) sb.AppendLine(e.Data); };
                p.Start();
                p.BeginOutputReadLine();
                p.BeginErrorReadLine();
                if (!p.WaitForExit(timeoutMs))
                {
                    p.Kill(true);
                    output = sb + "\n[timeout]";
                    return -1;
                }
                p.WaitForExit();
                output = sb.ToString();
                return p.ExitCode;
            }
        }

        static void BlenderRoundTrip(string blender, string addon, string outDir)
        {
            string version = Path.GetFileName(Path.GetDirectoryName(blender)).Replace(" ", "");
            string dir = Path.Combine(outDir, version);
            Directory.CreateDirectory(dir);
            Bridge.OverrideDir = Path.Combine(dir, "Bridge");
            Environment.SetEnvironmentVariable("TRIAXIS_ARMORY_BRIDGE", Bridge.Dir);   // the Blenders started here use it too
            string blend = Path.Combine(dir, "Unity Weapons ü.blend");
            string launch = Path.Combine(addon, "triaxis_armory_launch.py");

            JObject Send(Category category, List<SourceItem> items)
            {
                string id = Bridge.NewId();
                string exportDir = Path.Combine(Bridge.ExportsDir, id);
                var options = new ExportOptions { Category = category, Project = "CoreTests", Engine = "Unity 6000.1 (test)" };
                ExportWriter.Write(exportDir, Bridge.TextureCacheDir, items, options);
                string request = Bridge.WriteRequest(id, category, exportDir, blend, 0, true, "CoreTests");
                Bridge.LaunchCommand(blender, launch, blend, request, true, out string program, out string arguments);
                int code = RunProcess(program, arguments, 300000, out string log);
                File.WriteAllText(Path.Combine(dir, "blender_" + Categories.Id(category) + ".log"), log);
                var result = Bridge.ReadJson(Path.Combine(Bridge.ResultsDir, id + ".json"));
                Check(version + ": " + Categories.Id(category) + " imported", result != null && result.Bool("ok"),
                    result == null ? "no result (exit " + code + "), see blender_" + Categories.Id(category) + ".log" : result.Str("summary"));
                return result;
            }

            var weapons = Send(Category.Weapons, new List<SourceItem> { Rifle(outDir), Pistol(), PartsSmg() });
            if (weapons == null || !weapons.Bool("ok")) return;
            foreach (var a in Attachments) Send(a.Kind, new List<SourceItem> { Attachment(a.Name, a.Lo, a.Hi) });
            // export the weapons again: updated in place
            var again = Send(Category.Weapons, new List<SourceItem> { Rifle(outDir), Pistol(), PartsSmg() });
            Check(version + ": re-export updates in place", again != null && again.Str("summary").IndexOf("updated", StringComparison.OrdinalIgnoreCase) >= 0,
                again?.Str("summary") ?? "");

            string report = Path.Combine(dir, "selftest_report.json");
            int selfCode = RunProcess(blender, "-b --factory-startup \"" + blend + "\" --python \"" + Path.Combine(addon, "triaxis_armory_selftest.py") +
                                               "\" -- --report \"" + report + "\"", 300000, out string selfLog);
            File.WriteAllText(Path.Combine(dir, "selftest.log"), selfLog);
            var r = Bridge.ReadJson(report);
            if (!Check(version + ": self test ran", r != null, "exit " + selfCode)) return;
            var problems = r.List("problems") ?? new List<object>();
            Check(version + ": self test finds no problems", problems.Count == 0, string.Join(" | ", problems));
            var ws = (r.List("weapons") ?? new List<object>()).Cast<JObject>().ToList();
            Check(version + ": 3 weapons", ws.Count == 3, ws.Count.ToString());
            JObject W(string name) => ws.FirstOrDefault(w => w.Str("name") == name);
            var rifle = W("Rifle_Unity");
            var pistol = W("Pistol_Unity");
            var smg = W("SMG_Parts");
            Check(version + ": weapon names without their prefix", rifle != null && pistol != null && smg != null,
                string.Join(", ", ws.Select(w => w.Str("name"))));
            if (rifle == null || pistol == null || smg == null) return;
            var fwd = rifle.List("forward").Select(o => (double)o).ToArray();
            Check(version + ": rifle forward from its Muzzle child = Blender -Y (Unity +Z)", rifle.Str("forward_from") == "muzzle socket" && fwd[1] < -0.99,
                rifle.Str("forward_from") + " " + string.Join(",", fwd));
            var pfwd = pistol.List("forward").Select(o => (double)o).ToArray();
            Check(version + ": pistol forward by its thin end = Blender -Y", pfwd[1] < -0.99, pistol.Str("forward_from") + " " + string.Join(",", pfwd));
            Check(version + ": rifle keeps both material slots", (int)rifle.Num("slots_used") == 2, rifle.Num("slots_used").ToString());
            var images = ((JObject)rifle.List("materials")[0]).List("images").Cast<string>().ToList();
            Check(version + ": rifle body textured (base color, normal, metallic smoothness)",
                images.Contains("Base Color") && images.Contains("Normal") && images.Contains("Metallic Smoothness"), string.Join(", ", images));
            Check(version + ": pistol skinned with 3 bones", pistol.Bool("skeletal") && (int)pistol.Num("bones") == 3);
            Check(version + ": parts-as-bones SMG has 3 bones", smg.Bool("skeletal") && (int)smg.Num("bones") == 3);
            Check(version + ": sockets came", rifle.List("sockets").Cast<string>().Contains("Muzzle"));
            Check(version + ": 7 attachment copies per weapon (21)", (int)r.Num("copies_total") == 21, r.Num("copies_total").ToString());

            // Materials as built: smoothness turned into roughness, Unity normal map not flipped
            string check = Path.Combine(dir, "check_materials.py");
            File.WriteAllText(check, string.Join("\n", new[]
            {
                "import bpy, json, sys",
                "out = {}",
                "m = bpy.data.materials.get('M_Rifle_Body')",
                "nodes = m.node_tree.nodes if m else []",
                "bsdf = next((n for n in nodes if n.type == 'BSDF_PRINCIPLED'), None)",
                "rough = bsdf.inputs['Roughness'].links[0].from_node if bsdf and bsdf.inputs['Roughness'].links else None",
                "out['rough_from'] = (rough.type, rough.operation) if rough is not None and rough.type == 'MATH' else (rough.type if rough else '')",
                "metal = bsdf.inputs['Metallic'].links[0].from_node if bsdf and bsdf.inputs['Metallic'].links else None",
                "out['metal_from'] = metal.type if metal else ''",
                "nm = next((n for n in nodes if n.type == 'NORMAL_MAP'), None)",
                "src = nm.inputs['Color'].links[0].from_node if nm and nm.inputs['Color'].links else None",
                "out['normal_from'] = src.type if src else ''",
                "b = bpy.data.materials.get('M_Rifle_Barrel')",
                "bb = next((n for n in b.node_tree.nodes if n.type == 'BSDF_PRINCIPLED'), None) if b else None",
                "out['barrel_rough'] = bb.inputs['Roughness'].default_value if bb else -1",
                "out['barrel_metal'] = bb.inputs['Metallic'].default_value if bb else -1",
                "json.dump(out, open(sys.argv[sys.argv.index('--') + 1], 'w'))",
            }));
            string checkOut = Path.Combine(dir, "check_materials.json");
            RunProcess(blender, "-b --factory-startup \"" + blend + "\" --python \"" + check + "\" -- \"" + checkOut + "\"", 120000, out string checkLog);
            var mat = Bridge.ReadJson(checkOut);
            if (Check(version + ": material check ran", mat != null, checkLog.Length > 400 ? checkLog.Substring(checkLog.Length - 400) : checkLog))
            {
                var roughFrom = mat.List("rough_from");
                Check(version + ": roughness = 1 - smoothness (alpha of the metallic map)", roughFrom != null && roughFrom.Count == 2 && (string)roughFrom[1] == "SUBTRACT",
                    Json.Write(mat["rough_from"], false));
                Check(version + ": metallic from the map's red", mat.Str("metal_from") == "SEPRGB" || mat.Str("metal_from") == "SEPARATE_COLOR", mat.Str("metal_from"));
                Check(version + ": Unity normal map goes straight in (no green flip)", mat.Str("normal_from") == "TEX_IMAGE", mat.Str("normal_from"));
                Check(version + ": barrel values (roughness 0.3, metallic 0.8)", Math.Abs(mat.Num("barrel_rough") - 0.3) < 1e-3 && Math.Abs(mat.Num("barrel_metal") - 0.8) < 1e-3,
                    mat.Num("barrel_rough") + " " + mat.Num("barrel_metal"));
            }
            Environment.SetEnvironmentVariable("TRIAXIS_ARMORY_BRIDGE", null);
            Bridge.OverrideDir = null;
        }

        /// <summary>
        /// The game's own exports (AKM, HK416, one attachment of every kind) as Unity would hand them over, through the
        /// Unity core into Blender: same models, every copy on its side, no keys.
        /// </summary>
        static void RealRoundTrip(string blender, string addon, string outDir, string exportsRoot)
        {
            string version = Path.GetFileName(Path.GetDirectoryName(blender)).Replace(" ", "");
            string dir = Path.Combine(outDir, "real_" + version);
            Directory.CreateDirectory(dir);
            Bridge.OverrideDir = Path.Combine(dir, "Bridge");
            Environment.SetEnvironmentVariable("TRIAXIS_ARMORY_BRIDGE", Bridge.Dir);
            string blend = Path.Combine(dir, "UnityRoute.blend");
            string launch = Path.Combine(addon, "triaxis_armory_launch.py");
            var folders = Directory.GetDirectories(exportsRoot)
                .Select(d => (Dir: d, Manifest: Bridge.ReadJson(Path.Combine(d, "manifest.json"))))
                .Where(x => x.Manifest != null)
                .OrderBy(x => x.Manifest.Str("category") == "weapons" ? 0 : 1)
                .ToList();
            var originals = new Dictionary<string, MeshData>();
            foreach (var (folder, manifest) in folders)
            {
                string categoryId = manifest.Str("category");
                var category = Categories.All.First(c => Categories.Id(c) == categoryId);
                var items = RealData.Load(folder, "");
                foreach (JObject item in manifest.List("items")) originals[item.Str("asset_name")] = MeshFile.Read(Path.Combine(folder, item.Str("mesh_file")));
                string id = Bridge.NewId();
                string exportDir = Path.Combine(Bridge.ExportsDir, id);
                var written = ExportWriter.Write(exportDir, Bridge.TextureCacheDir, items, new ExportOptions { Category = category, Project = "CoreTests", Engine = "Unity (real geometry)" });
                // the same model: welded back to the original vertex count, same bounds
                var newManifest = Json.ParseObject(File.ReadAllText(written.Manifest));
                foreach (JObject item in newManifest.List("items"))
                {
                    var mine = MeshFile.Read(Path.Combine(exportDir, item.Str("mesh_file")));
                    var original = originals[item.Str("asset_name")];
                    bool sameBounds = Enumerable.Range(0, 3).All(a => Math.Abs(Min(mine, a) - Min(original, a)) < 1e-5 && Math.Abs(Max(mine, a) - Max(original, a)) < 1e-5);
                    Check(version + " real: " + item.Str("asset_name") + " same bounds, vertices welded back (" + mine.VertexCount + " of " + original.VertexCount + ")",
                        sameBounds && mine.VertexCount <= original.VertexCount && mine.VertexCount >= original.VertexCount * 0.95);
                    // corner order: every face the original has facing its normals faces them here too
                    int agreeMine = CountAgree(mine), agreeOriginal = CountAgreeTriangulated(original);
                    Check(version + " real: " + item.Str("asset_name") + " faces face where they did (" + agreeMine + " of " + mine.FaceCount +
                          " agree with their normals; original " + agreeOriginal + ")", agreeMine == agreeOriginal && mine.DroppedFaces == 0,
                        "dropped " + mine.DroppedFaces);
                    if (original.Skinned)
                        Check(version + " real: " + item.Str("asset_name") + " bone frames come back exactly",
                            mine.Bones.Count == original.Bones.Count && mine.Bones.Zip(original.Bones, (x, y) => x.Matrix.Zip(y.Matrix, (p, q) => Math.Abs(p - q)).Max()).Max() < 1e-6);
                }
                string request = Bridge.WriteRequest(id, category, exportDir, blend, 0, true, "CoreTests");
                Bridge.LaunchCommand(blender, launch, blend, request, true, out string program, out string arguments);
                RunProcess(program, arguments, 300000, out string log);
                File.WriteAllText(Path.Combine(dir, "blender_" + categoryId + ".log"), log);
                var result = Bridge.ReadJson(Path.Combine(Bridge.ResultsDir, id + ".json"));
                Check(version + " real: " + categoryId + " imported", result != null && result.Bool("ok"), result?.Str("summary") ?? "no result");
            }
            string report = Path.Combine(dir, "selftest_report.json");
            RunProcess(blender, "-b --factory-startup \"" + blend + "\" --python \"" + Path.Combine(addon, "triaxis_armory_selftest.py") +
                                "\" -- --report \"" + report + "\"", 300000, out string selfLog);
            var r = Bridge.ReadJson(report);
            if (!Check(version + " real: self test ran", r != null, selfLog.Length > 300 ? selfLog.Substring(selfLog.Length - 300) : selfLog)) return;
            var problems = r.List("problems") ?? new List<object>();
            Check(version + " real: no problems", problems.Count == 0, string.Join(" | ", problems));
            var ws = r.List("weapons").Cast<JObject>().ToList();
            Check(version + " real: akm and hk416, forward from their Muzzle", ws.Count == 2 && ws.All(w => w.Str("forward_from") == "muzzle socket"),
                string.Join(", ", ws.Select(w => w.Str("name") + " " + w.Str("forward_from"))));
            Check(version + " real: every material slot keeps its faces", ws.All(w => (int)w.Num("slots_used") == w.List("materials").Count),
                string.Join(", ", ws.Select(w => w.Num("slots_used") + "/" + w.List("materials").Count)));
            Check(version + " real: 7 attachments on each weapon", (int)r.Num("copies_total") == 14, r.Num("copies_total").ToString());
            Environment.SetEnvironmentVariable("TRIAXIS_ARMORY_BRIDGE", null);
            Bridge.OverrideDir = null;
        }

        /// <summary>Faces whose corner order agrees with their first corner's normal.</summary>
        static int CountAgree(MeshData m)
        {
            int n = 0;
            for (int f = 0, c = 0; f < m.FaceCount; c += m.FaceSizes[f], f++)
            {
                var g = Cross(Sub(P(m, m.CornerVerts[c + 1]), P(m, m.CornerVerts[c])), Sub(P(m, m.CornerVerts[c + 2]), P(m, m.CornerVerts[c])));
                if (Dot(g, new double[] { m.Normals[c * 3], m.Normals[c * 3 + 1], m.Normals[c * 3 + 2] }) > 0) n++;
            }
            return n;
        }

        /// <summary>The same count over the fan triangles of an n-gon mesh (as the Unity path splits it).</summary>
        static int CountAgreeTriangulated(MeshData m)
        {
            int n = 0;
            for (int f = 0, c = 0; f < m.FaceCount; c += m.FaceSizes[f], f++)
                for (int i = 1; i + 1 < m.FaceSizes[f]; i++)
                {
                    var g = Cross(Sub(P(m, m.CornerVerts[c + i]), P(m, m.CornerVerts[c])), Sub(P(m, m.CornerVerts[c + i + 1]), P(m, m.CornerVerts[c])));
                    if (Dot(g, new double[] { m.Normals[c * 3], m.Normals[c * 3 + 1], m.Normals[c * 3 + 2] }) > 0) n++;
                }
            return n;
        }

        static double Min(MeshData m, int axis)
        {
            double v = double.MaxValue;
            for (int i = axis; i < m.Positions.Length; i += 3) v = Math.Min(v, m.Positions[i]);
            return v;
        }

        static double Max(MeshData m, int axis)
        {
            double v = double.MinValue;
            for (int i = axis; i < m.Positions.Length; i += 3) v = Math.Max(v, m.Positions[i]);
            return v;
        }
    }
}
