// TriaxisArmory for Unity - Diamond Era Games
// What Blender's Send to Unity wrote: scene.json (what goes where) and .ckanim files (one animation each). sender.py in the
// Blender add-on documents both. The numbers stay in Blender's space here; UnitySpace turns them.

using System;
using System.Collections.Generic;
using System.IO;
using System.Text;

namespace DiamondEraGames.TriaxisArmory.Core
{
    public sealed class SendTexture
    {
        public string File = "";
        public bool Srgb;
        /// <summary>"rgb", "r", "g", "b" or "a".</summary>
        public string Channel = "rgb";
        public bool Invert;
        /// <summary>A normal map with its green channel down.</summary>
        public bool DirectX;
    }

    public sealed class SendMaterial
    {
        public string Name = "";
        /// <summary>The project's own material it came from (Send to Blender), or empty.</summary>
        public string EngineAsset = "";
        public double[] BaseColor = { 0.6, 0.6, 0.6, 1.0 };
        public double Roughness = 0.6, Metallic, Alpha = 1.0;
        public double[] Emissive = { 0.0, 0.0, 0.0, 1.0 };
        public double EmissiveStrength = 1.0;
        public string BlendMode = "opaque";
        public bool TwoSided;
        public Dictionary<string, SendTexture> Textures = new Dictionary<string, SendTexture>();
    }

    public sealed class SendCharacter
    {
        public string Name = "", MeshFile = "", HandR = "", HandL = "", Head = "";
        public List<SendMaterial> Materials = new List<SendMaterial>();
    }

    public sealed class SendAttachment
    {
        public string Asset = "", Name = "", Category = "";
        public double[] Matrix;
    }

    public sealed class SendAnimation
    {
        public string Name = "", File = "", WeaponFile = "";
        public int Frames;
    }

    public sealed class SendWeapon
    {
        public string Asset = "", Name = "", Hand = "", Sight = "";
        public double[] Matrix, HandMatrix, HipView, AimedView;
        public double[] Scale = { 1, 1, 1 }, Forward = { 0, -1, 0 }, Up = { 0, 0, 1 }, Grip = { 0, 0, 0 };
        public double HipFov = 90, AimedFov = 60;
        public bool MovesInHand;
        public List<SendAttachment> Attachments = new List<SendAttachment>();
        public List<SendAnimation> Animations = new List<SendAnimation>();
    }

    public sealed class SendFile
    {
        /// <summary>The last bone of an animation when the weapon moves in the hand: the weapon's own place.</summary>
        public const string WeaponBone = "TA_Weapon";

        public string Dir = "", Name = "", Folder = "", BlendFile = "";
        public bool FirstPerson = true;
        public double Fps = 30, Aspect = 16.0 / 9.0;
        public SendCharacter Character;
        public List<SendWeapon> Weapons = new List<SendWeapon>();

        public static SendFile Load(string dir)
        {
            string path = Path.Combine(dir, "scene.json");
            if (!File.Exists(path)) throw new InvalidDataException("the files Blender wrote are not there any more (" + dir + ")");
            var root = Json.ParseObject(File.ReadAllText(path));
            if (root.Str("format") != "triaxis_armory_send") throw new InvalidDataException(path + " is not from TriaxisArmory");
            if (root.Num("version") > 1) throw new InvalidDataException("Blender's TriaxisArmory is newer than this one: update the Unity package");
            var send = new SendFile
            {
                Dir = dir,
                Name = root.Str("name"),
                Folder = root.Str("folder").Replace('\\', '/').Trim('/'),
                BlendFile = root.Str("blend_file"),
                FirstPerson = root.Str("view", "first_person") != "full_body",
                Fps = Math.Max(1.0, root.Num("fps", 30)),
                Aspect = Math.Max(0.1, root.Num("aspect", 16.0 / 9.0)),
            };
            if (root["character"] is JObject c)
            {
                send.Character = new SendCharacter
                {
                    Name = c.Str("name"), MeshFile = c.Str("mesh_file"), HandR = c.Str("hand_r"), HandL = c.Str("hand_l"), Head = c.Str("head"),
                };
                foreach (var m in Objects(c, "materials")) send.Character.Materials.Add(Material(m));
            }
            foreach (var w in Objects(root, "weapons"))
            {
                var weapon = new SendWeapon
                {
                    Asset = w.Str("asset"), Name = w.Str("name"), Hand = w.Str("hand"), Sight = w.Str("sight"),
                    Matrix = Matrix(w, "matrix"), HandMatrix = Matrix(w, "hand_matrix"),
                    HipView = Matrix(w, "hip_view"), AimedView = Matrix(w, "aimed_view"),
                    HipFov = w.Num("hip_fov", 90), AimedFov = w.Num("aimed_fov", 60), MovesInHand = w.Bool("weapon_moves"),
                };
                weapon.Scale = Numbers(w, "scale", 3) ?? weapon.Scale;
                weapon.Forward = Numbers(w, "forward", 3) ?? weapon.Forward;
                weapon.Up = Numbers(w, "up", 3) ?? weapon.Up;
                weapon.Grip = Numbers(w, "grip", 3) ?? weapon.Grip;
                if (weapon.Matrix == null || weapon.HipView == null) throw new InvalidDataException("the weapon " + weapon.Name + " has no place in " + path);
                foreach (var a in Objects(w, "attachments"))
                {
                    var matrix = Matrix(a, "matrix");
                    if (matrix != null) weapon.Attachments.Add(new SendAttachment { Asset = a.Str("asset"), Name = a.Str("name"), Category = a.Str("category"), Matrix = matrix });
                }
                foreach (var a in Objects(w, "animations"))
                    weapon.Animations.Add(new SendAnimation { Name = a.Str("name"), File = a.Str("file"), WeaponFile = a.Str("weapon_file"), Frames = (int)a.Num("frames") });
                send.Weapons.Add(weapon);
            }
            if (send.Weapons.Count == 0) throw new InvalidDataException("there is no weapon in it");
            return send;
        }

        static SendMaterial Material(JObject m)
        {
            var result = new SendMaterial
            {
                Name = m.Str("name"), EngineAsset = m.Str("unreal"), Roughness = m.Num("roughness", 0.6), Metallic = m.Num("metallic"),
                Alpha = m.Num("alpha", 1.0), EmissiveStrength = m.Num("emissive_strength", 1.0),
                BlendMode = m.Str("blend_mode", "opaque"), TwoSided = m.Bool("two_sided"),
            };
            result.BaseColor = Numbers(m, "base_color", 3) ?? result.BaseColor;
            result.Emissive = Numbers(m, "emissive", 3) ?? result.Emissive;
            if (m["textures"] is JObject textures)
                foreach (var entry in textures)
                    if (entry.Value is JObject t && t.Str("file").Length > 0)
                        result.Textures[entry.Key] = new SendTexture
                        {
                            File = Path.GetFileName(t.Str("file")), Srgb = t.Bool("srgb"), Channel = t.Str("channel", "rgb"),
                            Invert = t.Bool("invert"), DirectX = t.Bool("directx"),
                        };
            return result;
        }

        static IEnumerable<JObject> Objects(JObject o, string key)
        {
            foreach (object entry in o.List(key) ?? new List<object>())
                if (entry is JObject item) yield return item;
        }

        static double[] Matrix(JObject o, string key) => Numbers(o, key, 16);

        /// <summary>A list of at least this many numbers, or null.</summary>
        static double[] Numbers(JObject o, string key, int least)
        {
            var list = o.List(key);
            if (list == null || list.Count < least) return null;
            var result = new double[list.Count];
            for (int i = 0; i < result.Length; i++) result[i] = Convert.ToDouble(list[i], System.Globalization.CultureInfo.InvariantCulture);
            return result;
        }
    }

    /// <summary>One animation: every bone's matrix on every frame.</summary>
    public sealed class AnimFile
    {
        public double Fps = 30;
        public int Frames;
        public List<string> Bones = new List<string>();
        float[] values = new float[0];

        /// <summary>Row-major 4x4, Blender's space.</summary>
        public double[] Matrix(int frame, int bone)
        {
            var m = new double[16];
            int at = (frame * Bones.Count + bone) * 12;
            for (int i = 0; i < 12; i++) m[i] = values[at + i];
            m[15] = 1.0;
            return m;
        }

        public static AnimFile Read(string path)
        {
            byte[] data = File.ReadAllBytes(path);
            if (data.Length < 12 || Encoding.ASCII.GetString(data, 0, 4) != "CKAN") throw new InvalidDataException(path + " is not an animation from TriaxisArmory");
            if (BitConverter.ToUInt32(data, 4) != 1) throw new InvalidDataException(path + ": version " + BitConverter.ToUInt32(data, 4));
            int headerBytes = (int)BitConverter.ToUInt32(data, 8);
            var header = Json.ParseObject(Encoding.UTF8.GetString(data, 12, headerBytes));
            var result = new AnimFile { Fps = Math.Max(1.0, header.Num("fps", 30)), Frames = (int)header.Num("frames") };
            foreach (object bone in header.List("bones") ?? new List<object>()) result.Bones.Add(bone as string ?? "");
            long count = (long)result.Frames * result.Bones.Count * 12;
            if (result.Frames < 1 || result.Bones.Count == 0 || 12 + headerBytes + count * 4 > data.Length) throw new InvalidDataException(path + " is cut off");
            result.values = new float[count];
            Buffer.BlockCopy(data, 12 + headerBytes, result.values, 0, (int)(count * 4));
            return result;
        }
    }
}
