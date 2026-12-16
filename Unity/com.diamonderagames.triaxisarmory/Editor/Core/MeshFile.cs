// TriaxisArmory for Unity - Diamond Era Games
// The .ckmesh file the Blender add-on reads (the same format Unreal writes):
//
//     "CKBM" | uint32 version | uint32 header bytes | header (UTF-8 JSON) | blocks in the header's "blocks" order
//
// Every block is a little-endian array of "count" f32 or i32 values. The data is in Blender's space (right-handed, Z up,
// metres); the conversion from Unity happens before (see Space.cs). Version 2 adds the skeleton and skin weights.

using System;
using System.Collections.Generic;
using System.IO;
using System.Text;

namespace DiamondEraGames.TriaxisArmory.Core
{
    public sealed class MeshGroup
    {
        public string Slot = "";
        public string Material = "";
        public int Source;
    }

    public sealed class MeshBone
    {
        public string Name = "";
        public int Parent = -1;
        /// <summary>Row-major 4x4, Blender space, metres: the bone's bind pose (its Y axis along the bone, as Blender draws bones).</summary>
        public double[] Matrix = new double[16];
    }

    /// <summary>A mesh in Blender's space: faces of any size, attributes per face corner, optional skin.</summary>
    public sealed class MeshData
    {
        public float[] Positions = new float[0];       // V * 3
        public int[] FaceSizes = new int[0];            // F
        public int[] CornerVerts = new int[0];          // C
        public int[] FaceGroups = new int[0];           // F
        public float[] Normals = new float[0];          // C * 3
        public List<float[]> UVs = new List<float[]>(); // C * 2 each
        public float[] Colors;                          // C * 4 (linear) or null
        public int[] HardEdges;                         // H * 2 or null
        public List<MeshGroup> Groups = new List<MeshGroup>();
        public List<MeshBone> Bones = new List<MeshBone>();
        public int[] SkinCounts;                        // V
        public int[] SkinBones;                         // N
        public float[] SkinWeights;                     // N
        public int DroppedFaces;
        public JObject Header;                          // set by Read

        public int VertexCount => Positions.Length / 3;
        public int FaceCount => FaceSizes.Length;
        public int CornerCount => CornerVerts.Length;
        public bool Skinned => Bones.Count > 0 && SkinCounts != null;

        public void Validate()
        {
            int nv = VertexCount, nc = CornerCount, nf = FaceCount;
            if (Positions.Length % 3 != 0) throw new InvalidDataException("positions are not x, y, z triples");
            if (FaceGroups.Length != nf) throw new InvalidDataException(FaceGroups.Length + " face groups for " + nf + " faces");
            long sum = 0;
            foreach (int size in FaceSizes)
            {
                if (size < 3) throw new InvalidDataException("a face with fewer than 3 corners");
                sum += size;
            }
            if (sum != nc) throw new InvalidDataException("face sizes add up to " + sum + ", " + nc + " corners");
            foreach (int v in CornerVerts)
                if (v < 0 || v >= nv) throw new InvalidDataException("a corner uses a vertex out of range");
            foreach (int g in FaceGroups)
                if (g < 0 || g >= Groups.Count) throw new InvalidDataException("a face uses a material group out of range");
            if (Normals.Length != nc * 3) throw new InvalidDataException(Normals.Length / 3 + " normals for " + nc + " corners");
            for (int k = 0; k < UVs.Count; k++)
                if (UVs[k].Length != nc * 2) throw new InvalidDataException("UV channel " + k + " has " + UVs[k].Length / 2 + " values for " + nc + " corners");
            if (Colors != null && Colors.Length != nc * 4) throw new InvalidDataException(Colors.Length / 4 + " colors for " + nc + " corners");
            if (SkinCounts != null)
            {
                if (SkinCounts.Length != nv) throw new InvalidDataException(SkinCounts.Length + " skin counts for " + nv + " vertices");
                long total = 0;
                foreach (int n in SkinCounts) total += n;
                if (SkinBones == null || SkinWeights == null || SkinBones.Length != total || SkinWeights.Length != total)
                    throw new InvalidDataException("skin blocks do not add up to " + total + " influences");
                foreach (int b in SkinBones)
                    if (b < 0 || b >= Bones.Count) throw new InvalidDataException("an influence uses a bone out of range");
            }
            for (int i = 0; i < Bones.Count; i++)
            {
                if (Bones[i].Parent >= i || Bones[i].Parent < -1)
                    throw new InvalidDataException("bone " + i + " (" + Bones[i].Name + ") has parent " + Bones[i].Parent + ": parents come first");
                if (Bones[i].Matrix == null || Bones[i].Matrix.Length != 16)
                    throw new InvalidDataException("bone " + Bones[i].Name + " has no 4x4 matrix");
            }
        }
    }

    public static class MeshFile
    {
        static readonly byte[] Magic = { (byte)'C', (byte)'K', (byte)'B', (byte)'M' };

        struct Block
        {
            public string Name;
            public bool IsFloat;
            public Array Data;
        }

        /// <summary>Writes the mesh (version 2 when it has a skin, else 1) under a temporary name, then renames it.</summary>
        public static void Write(string path, MeshData mesh)
        {
            mesh.Validate();
            var blocks = new List<Block>
            {
                new Block { Name = "positions", IsFloat = true, Data = mesh.Positions },
                new Block { Name = "face_sizes", IsFloat = false, Data = mesh.FaceSizes },
                new Block { Name = "corner_verts", IsFloat = false, Data = mesh.CornerVerts },
                new Block { Name = "face_groups", IsFloat = false, Data = mesh.FaceGroups },
                new Block { Name = "normals", IsFloat = true, Data = mesh.Normals },
            };
            for (int k = 0; k < mesh.UVs.Count; k++)
                blocks.Add(new Block { Name = "uv" + k, IsFloat = true, Data = mesh.UVs[k] });
            if (mesh.Colors != null)
                blocks.Add(new Block { Name = "colors", IsFloat = true, Data = mesh.Colors });
            if (mesh.HardEdges != null && mesh.HardEdges.Length > 0)
                blocks.Add(new Block { Name = "hard_edges", IsFloat = false, Data = mesh.HardEdges });
            int version = 1;
            if (mesh.Skinned)
            {
                version = 2;
                blocks.Add(new Block { Name = "skin_counts", IsFloat = false, Data = mesh.SkinCounts });
                blocks.Add(new Block { Name = "skin_bones", IsFloat = false, Data = mesh.SkinBones });
                blocks.Add(new Block { Name = "skin_weights", IsFloat = true, Data = mesh.SkinWeights });
            }

            var groups = new List<object>();
            foreach (var g in mesh.Groups)
                groups.Add(new JObject().Add("slot", g.Slot).Add("material", g.Material).Add("source", g.Source));
            var blockList = new List<object>();
            foreach (var b in blocks)
                blockList.Add(new JObject().Add("name", b.Name).Add("type", b.IsFloat ? "f32" : "i32").Add("count", b.Data.Length));
            var header = new JObject()
                .Add("format", "ckmesh")
                .Add("version", version)
                .Add("space", "blender")
                .Add("units", "m")
                .Add("vertices", mesh.VertexCount)
                .Add("faces", mesh.FaceCount)
                .Add("corners", mesh.CornerCount)
                .Add("uv_channels", mesh.UVs.Count)
                .Add("has_colors", mesh.Colors != null)
                .Add("dropped_faces", mesh.DroppedFaces)
                .Add("groups", groups)
                .Add("blocks", blockList);
            if (mesh.Bones.Count > 0)
            {
                var bones = new List<object>();
                foreach (var bone in mesh.Bones)
                    bones.Add(new JObject().Add("name", bone.Name).Add("parent", bone.Parent).Add("matrix", bone.Matrix));
                header.Add("bones", bones);
            }
            byte[] headerBytes = new UTF8Encoding(false).GetBytes(Json.Write(header, false));

            Directory.CreateDirectory(Path.GetDirectoryName(Path.GetFullPath(path)));
            string temp = path + ".tmp";
            using (var stream = new FileStream(temp, FileMode.Create, FileAccess.Write))
            using (var writer = new BinaryWriter(stream))
            {
                writer.Write(Magic);
                writer.Write((uint)version);
                writer.Write((uint)headerBytes.Length);
                writer.Write(headerBytes);
                foreach (var b in blocks)
                {
                    var bytes = new byte[Buffer.ByteLength(b.Data)];
                    Buffer.BlockCopy(b.Data, 0, bytes, 0, bytes.Length);
                    if (!BitConverter.IsLittleEndian) SwapEndian(bytes);
                    writer.Write(bytes);
                }
            }
            Files.ReplaceWith(temp, path);
        }

        static void SwapEndian(byte[] bytes)
        {
            for (int i = 0; i + 3 < bytes.Length; i += 4)
            {
                byte a = bytes[i], b = bytes[i + 1];
                bytes[i] = bytes[i + 3];
                bytes[i + 1] = bytes[i + 2];
                bytes[i + 2] = b;
                bytes[i + 3] = a;
            }
        }

        /// <summary>Reads a .ckmesh (tests and checks).</summary>
        public static MeshData Read(string path)
        {
            byte[] data = File.ReadAllBytes(path);
            if (data.Length < 12 || data[0] != Magic[0] || data[1] != Magic[1] || data[2] != Magic[2] || data[3] != Magic[3])
                throw new InvalidDataException(path + " is not a .ckmesh file");
            uint version = BitConverter.ToUInt32(data, 4);
            int headerBytes = (int)BitConverter.ToUInt32(data, 8);
            if (version != 1 && version != 2) throw new InvalidDataException(path + ": version " + version);
            var header = Json.ParseObject(Encoding.UTF8.GetString(data, 12, headerBytes));
            var mesh = new MeshData { Header = header, DroppedFaces = (int)header.Num("dropped_faces") };
            foreach (object g in header.List("groups") ?? new List<object>())
            {
                var o = (JObject)g;
                mesh.Groups.Add(new MeshGroup { Slot = o.Str("slot"), Material = o.Str("material"), Source = (int)o.Num("source") });
            }
            foreach (object b in header.List("bones") ?? new List<object>())
            {
                var o = (JObject)b;
                var m = o.List("matrix");
                var bone = new MeshBone { Name = o.Str("name"), Parent = (int)o.Num("parent", -1) };
                for (int i = 0; i < 16 && m != null && i < m.Count; i++) bone.Matrix[i] = (double)m[i];
                mesh.Bones.Add(bone);
            }
            int offset = 12 + headerBytes;
            var uvs = new SortedDictionary<int, float[]>();
            foreach (object b in header.List("blocks"))
            {
                var o = (JObject)b;
                string name = o.Str("name");
                int count = (int)o.Num("count");
                if (offset + count * 4L > data.Length) throw new InvalidDataException(path + ": block " + name + " runs past the end");
                bool isFloat = o.Str("type") == "f32";
                Array array = isFloat ? (Array)new float[count] : new int[count];
                Buffer.BlockCopy(data, offset, array, 0, count * 4);
                offset += count * 4;
                switch (name)
                {
                    case "positions": mesh.Positions = (float[])array; break;
                    case "face_sizes": mesh.FaceSizes = (int[])array; break;
                    case "corner_verts": mesh.CornerVerts = (int[])array; break;
                    case "face_groups": mesh.FaceGroups = (int[])array; break;
                    case "normals": mesh.Normals = (float[])array; break;
                    case "colors": mesh.Colors = (float[])array; break;
                    case "hard_edges": mesh.HardEdges = (int[])array; break;
                    case "skin_counts": mesh.SkinCounts = (int[])array; break;
                    case "skin_bones": mesh.SkinBones = (int[])array; break;
                    case "skin_weights": mesh.SkinWeights = (float[])array; break;
                    default:
                        if (name.StartsWith("uv", StringComparison.Ordinal) && int.TryParse(name.Substring(2), out int k))
                            uvs[k] = (float[])array;
                        break;
                }
            }
            foreach (var uv in uvs.Values) mesh.UVs.Add(uv);
            mesh.Validate();
            return mesh;
        }
    }

    /// <summary>File helpers: write under a temporary name, then rename, so no reader sees half a file.</summary>
    public static class Files
    {
        public static void ReplaceWith(string temp, string path)
        {
            if (File.Exists(path)) File.Delete(path);
            File.Move(temp, path);
        }

        public static void WriteText(string path, string text)
        {
            Directory.CreateDirectory(Path.GetDirectoryName(Path.GetFullPath(path)));
            string temp = path + "." + System.Diagnostics.Process.GetCurrentProcess().Id + ".tmp";
            File.WriteAllText(temp, text, new UTF8Encoding(false));
            ReplaceWith(temp, path);
        }

        /// <summary>A file name made safe for every OS (the asset's name may hold any character).</summary>
        public static string SafeName(string name, int maxLength = 80)
        {
            var sb = new StringBuilder(name.Length);
            foreach (char c in name)
            {
                bool bad = c < 32 || "<>:\"/\\|?*".IndexOf(c) >= 0;
                sb.Append(bad ? '_' : c);
            }
            string s = sb.ToString().Trim().TrimEnd('.');
            if (s.Length == 0) s = "item";
            if (s.Length > maxLength) s = s.Substring(0, maxLength);
            return s;
        }

        /// <summary>CRC-32 (the zlib one) of text, as 8 hex digits: short stable ids for cache file names.</summary>
        public static string Crc(string text)
        {
            uint crc = 0xFFFFFFFFu;
            foreach (byte b in Encoding.UTF8.GetBytes(text))
            {
                crc ^= b;
                for (int k = 0; k < 8; k++) crc = (crc & 1) != 0 ? (crc >> 1) ^ 0xEDB88320u : crc >> 1;
            }
            return (~crc).ToString("x8");
        }
    }
}
