// Send to Unity without Unity: Blender's space back to Unity's (the inverse of the way there), scene.json, .ckanim files and
// the bridge's receiving half.

using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Text;
using DiamondEraGames.TriaxisArmory.Core;

namespace DiamondEraGames.TriaxisArmory.CoreTests
{
    static class WayBack
    {
        public static void Run(string outDir)
        {
            Space();
            Scene(Path.Combine(outDir, "WayBack"));
            Animation(Path.Combine(outDir, "WayBack"));
            Requests(Path.Combine(outDir, "WayBackBridge"));
        }

        static double[] Times(double[] a, double[] b)
        {
            var m = new double[16];
            for (int r = 0; r < 4; r++)
                for (int c = 0; c < 4; c++)
                    for (int k = 0; k < 4; k++) m[r * 4 + c] += a[r * 4 + k] * b[k * 4 + c];
            return m;
        }

        static double Off(double[] a, double[] b) => a.Zip(b, (x, y) => Math.Abs(x - y)).Max();

        static double[] Turn(double ax, double ay, double az, double x, double y, double z)
        {
            double[] X = { 1, 0, 0, 0, 0, Math.Cos(ax), -Math.Sin(ax), 0, 0, Math.Sin(ax), Math.Cos(ax), 0, 0, 0, 0, 1 };
            double[] Y = { Math.Cos(ay), 0, Math.Sin(ay), 0, 0, 1, 0, 0, -Math.Sin(ay), 0, Math.Cos(ay), 0, 0, 0, 0, 1 };
            double[] Z = { Math.Cos(az), -Math.Sin(az), 0, 0, Math.Sin(az), Math.Cos(az), 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };
            var m = Times(Z, Times(Y, X));
            m[3] = x;
            m[7] = y;
            m[11] = z;
            return m;
        }

        static double Determinant(double[] m) =>
            m[0] * (m[5] * m[10] - m[6] * m[9]) - m[1] * (m[4] * m[10] - m[6] * m[8]) + m[2] * (m[4] * m[9] - m[5] * m[8]);

        static void Space()
        {
            BlenderSpace.Point(1.25, -2.5, 3.75, out double bx, out double by, out double bz);
            UnitySpace.Point(bx, by, bz, out double x, out double y, out double z);
            Program.Check("a point there and back", x == 1.25 && y == -2.5 && z == 3.75);

            var unity = Turn(0.4, -1.1, 2.3, 0.3, 1.6, -0.2);
            var there = BlenderSpace.Frame(new[] { unity[0], unity[1], unity[2], unity[4], unity[5], unity[6], unity[8], unity[9], unity[10] }, unity[3], unity[7], unity[11]);
            double off = Off(UnitySpace.Bone(there), unity);
            Program.Check("a bone there and back", off < 1e-12, off.ToString("E1"));

            // An object: a point of its mesh, moved in Blender, is where Unity's object puts the same point.
            var place = Turn(-0.7, 0.2, 1.9, -0.1, -0.5, 1.4);
            double[] p = { 0.05, 0.11, 0.42 };
            BlenderSpace.Point(p[0], p[1], p[2], out bx, out by, out bz);
            var moved = Times(place, new[] { 1.0, 0, 0, bx, 0, 1, 0, by, 0, 0, 1, bz, 0, 0, 0, 1 });
            UnitySpace.Point(moved[3], moved[7], moved[11], out x, out y, out z);
            var mine = UnitySpace.Place(place);
            var at = Times(mine, new[] { 1.0, 0, 0, p[0], 0, 1, 0, p[1], 0, 0, 1, p[2], 0, 0, 0, 1 });
            off = Math.Max(Math.Abs(at[3] - x), Math.Max(Math.Abs(at[7] - y), Math.Abs(at[11] - z)));
            Program.Check("an object's place puts its mesh where Blender has it", off < 1e-12 && Math.Abs(Determinant(mine) - 1.0) < 1e-12, off.ToString("E1"));
            double mirrored = Determinant(UnitySpace.Bone(place));
            Program.Check("a bone is a turn too, never a mirror", Math.Abs(mirrored - 1.0) < 1e-12, mirrored.ToString("F3"));

            // A camera that looks along Blender's front (-Y), up Z: Unity's looks along +Z, up Y, its X to the right.
            var view = UnitySpace.View(new double[] { 0, 1, 0, 0, -1, 0, 0, 0, 0, 0, 1, 1.65, 0, 0, 0, 1 });
            Program.Check("a camera straight ahead is Unity's straight ahead", Off(view, new double[] { 1, 0, 0, 0, 0, 1, 0, 1.65, 0, 0, 1, 0, 0, 0, 0, 1 }) < 1e-12,
                string.Join(" ", view));
            double fov = UnitySpace.VerticalFieldOfView(90.0, 16.0 / 9.0);
            Program.Check("90 degrees wide at 16:9 is 58.7 degrees high", Math.Abs(fov - 58.7155) < 1e-3, fov.ToString("F4"));
            Program.Check("a square picture: the same both ways", Math.Abs(UnitySpace.VerticalFieldOfView(70.0, 1.0) - 70.0) < 1e-9);
            foreach (float c in new[] { 0f, 0.002f, 0.2f, 0.73f, 1f })
                off = Math.Max(off, Math.Abs(BlenderSpace.GammaToLinear((float)UnitySpace.LinearToGamma(c)) - c));
            Program.Check("a color there and back", off < 1e-5, off.ToString("E1"));
        }

        static string Matrix(params double[] m) => "[" + string.Join(", ", m.Select(v => v.ToString("R", System.Globalization.CultureInfo.InvariantCulture))) + "]";

        static string Expect<T>(Action action) where T : Exception
        {
            try { action(); }
            catch (T error) { return error.Message; }
            return "";
        }

        static void Scene(string dir)
        {
            Directory.CreateDirectory(dir);
            string place = Matrix(Turn(0.1, 0.2, 0.3, 1, 2, 3)), path = Path.Combine(dir, "scene.json");
            string text = "{\"format\": \"triaxis_armory_send\", \"version\": 1, \"name\": \"Ärms\", \"folder\": \"Assets\\\\Guns/\", \"view\": \"full_body\", " +
                "\"fps\": 23.976, \"aspect\": 1.5, \"character\": {\"name\": \"Body\", \"mesh_file\": \"character.ckmesh\", \"hand_r\": \"hand_r\", \"materials\": [" +
                "{\"name\": \"Skin\", \"unreal\": \"unity:abc\", \"base_color\": [0.5, 0.25, 0.125, 1], \"two_sided\": true, \"textures\": {" +
                "\"normal\": {\"file\": \"textures/../n.png\", \"directx\": true}, \"roughness\": {\"file\": \"r.png\", \"channel\": \"g\", \"invert\": true}}}]}, " +
                "\"weapons\": [{\"asset\": \"unity:1\", \"name\": \"AK\", \"matrix\": " + place + ", \"hand\": \"hand_r\", \"hand_matrix\": null, \"hip_view\": " + place +
                ", \"aimed_view\": null, \"hip_fov\": 80.5, \"scale\": [2, 2, 2], \"weapon_moves\": true, \"attachments\": [{\"asset\": \"unity:2\", \"name\": \"Dot\", " +
                "\"category\": \"scopes\", \"matrix\": " + place + "}, {\"asset\": \"unity:3\", \"name\": \"Broken\", \"matrix\": [1]}], " +
                "\"animations\": [{\"name\": \"AK_Fire\", \"file\": \"anim_0.ckanim\", \"weapon_file\": \"\", \"frames\": 12}]}]}";
            File.WriteAllText(path, text);
            var send = SendFile.Load(dir);
            var w = send.Weapons[0];
            Program.Check("scene.json: name, folder, view, frame rate, picture", send.Name == "Ärms" && send.Folder == "Assets/Guns" && !send.FirstPerson &&
                Math.Abs(send.Fps - 23.976) < 1e-9 && send.Aspect == 1.5, send.Name + " " + send.Folder + " " + send.Fps);
            Program.Check("scene.json: the weapon", w.Asset == "unity:1" && w.HipFov == 80.5 && w.AimedView == null && w.HandMatrix == null && w.MovesInHand && w.Scale[1] == 2 &&
                w.Matrix[11] == 3 && w.Animations.Count == 1 && w.Animations[0].Frames == 12);
            Program.Check("scene.json: an attachment without a place is skipped", w.Attachments.Count == 1 && w.Attachments[0].Name == "Dot");
            var m = send.Character.Materials[0];
            Program.Check("scene.json: a material", m.EngineAsset == "unity:abc" && m.TwoSided && m.BaseColor[2] == 0.125 && m.Textures["roughness"].Channel == "g" &&
                m.Textures["roughness"].Invert && m.Textures["normal"].DirectX);
            Program.Check("a texture is only ever read from the send's own folder", m.Textures["normal"].File == "n.png", m.Textures["normal"].File);

            File.WriteAllText(path, text.Replace("\"version\": 1", "\"version\": 2"));
            Program.Check("a newer Blender side: a clear message", Expect<InvalidDataException>(() => SendFile.Load(dir)).Contains("update the Unity package"));
            File.WriteAllText(path, text.Replace("triaxis_armory_send", "other"));
            Program.Check("another program's file: a clear message", Expect<InvalidDataException>(() => SendFile.Load(dir)).Contains("not from TriaxisArmory"));
            File.Delete(path);
            Program.Check("the files are gone: a clear message", Expect<InvalidDataException>(() => SendFile.Load(dir)).Contains("not there any more"));
        }

        static void Animation(string dir)
        {
            string path = Path.Combine(dir, "a.ckanim");
            byte[] header = Encoding.UTF8.GetBytes("{\"format\":\"ckanim\",\"version\":1,\"fps\":60,\"frames\":2,\"bones\":[\"root\",\"hände\"]}");
            using (var file = new BinaryWriter(File.Create(path)))
            {
                file.Write(Encoding.ASCII.GetBytes("CKAN"));
                file.Write(1u);
                file.Write((uint)header.Length);
                file.Write(header);
                for (int i = 0; i < 2 * 2 * 12; i++) file.Write((float)i);
            }
            var anim = AnimFile.Read(path);
            var last = anim.Matrix(1, 1);
            Program.Check(".ckanim: frames, bones, matrices", anim.Fps == 60 && anim.Frames == 2 && anim.Bones[1] == "hände" && last[0] == 36 && last[11] == 47 && last[12] == 0 && last[15] == 1);
            byte[] whole = File.ReadAllBytes(path);
            File.WriteAllBytes(path, whole.Take(whole.Length - 4).ToArray());
            Program.Check(".ckanim cut off: a clear message", Expect<InvalidDataException>(() => AnimFile.Read(path)).Contains("cut off"));
            File.WriteAllBytes(path, new byte[] { 1, 2, 3 });
            Program.Check(".ckanim of something else: a clear message", Expect<InvalidDataException>(() => AnimFile.Read(path)).Contains("not an animation"));
        }

        static void Requests(string dir)
        {
            Bridge.OverrideDir = dir;
            int me = Process.GetCurrentProcess().Id;
            Bridge.BeatUnity("Mein Spiel", @"C:\Games\Mein Spiel\", "6000.1.13f1", "1.4.0", 5);
            string beat = Path.Combine(Bridge.UnitysDir, me + ".json");
            var b = Bridge.ReadJson(beat);
            Program.Check("the heartbeat names the project and that it takes sends", b != null && b.Bool("takes_sends") && (int)b.Num("pid") == me && b.Str("project") == "Mein Spiel" &&
                Path.GetDirectoryName(b.Str("project_file")).Replace('\\', '/') == "C:/Games/Mein Spiel", b?.Str("project_file") ?? "none");
            Bridge.EndBeat();
            Program.Check("closing Unity takes it away", !File.Exists(beat));

            Program.Check("nothing sent: nothing taken", !Bridge.TakeSend(out _, out _));
            Directory.CreateDirectory(Bridge.ToUnityDir);
            void Ask(string file, string id, int pid, double time) => File.WriteAllText(Path.Combine(Bridge.ToUnityDir, file + ".json"),
                Json.Write(new JObject().Add("id", id).Add("target_pid", pid).Add("folder", "F_" + id).Add("time", time)));
            Ask("a", "second", me, 20.5);
            Ask("b", "first", me, 20.25);
            Ask("c", "other", me + 1, 1);
            File.WriteAllText(Path.Combine(Bridge.ToUnityDir, "d.json"), "{\"id\": ");
            var taken = new List<string>();
            while (Bridge.TakeSend(out string id, out string folder)) taken.Add(id + ":" + folder);
            Program.Check("sends come in the order they were made, only this Unity's, each once", string.Join(",", taken) == "first:F_first,second:F_second", string.Join(",", taken));
            Program.Check("another Unity's request stays", File.Exists(Path.Combine(Bridge.ToUnityDir, "c.json")));
            Bridge.Answer("first", true, "Made it.", new List<string> { "One \"note\"" });
            var answer = Bridge.ReadJson(Path.Combine(Bridge.ResultsDir, "first.json"));
            Program.Check("the answer for Blender", answer != null && answer.Bool("ok") && answer.Str("summary") == "Made it." && (string)answer.List("messages")[0] == "One \"note\"");
            Bridge.OverrideDir = null;
        }
    }
}
