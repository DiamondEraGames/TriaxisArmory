// Real geometry through the Unity path: a TriaxisArmory export Unreal wrote (Blender space) turned into what Unity's
// API hands the exporter (one vertex per face corner as Unity splits them, triangles in Unity's winding, Unity axes,
// bones and sockets as Unity transforms), then through the Unity core again. The result must be the same model.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using DiamondEraGames.TriaxisArmory.Core;

namespace DiamondEraGames.TriaxisArmory.CoreTests
{
    static class RealData
    {
        // Blender -> Unity: the inverse of (x, y, z) -> (-x, -z, y)
        static void ToUnity(double bx, double by, double bz, out double ux, out double uy, out double uz)
        {
            ux = -bx;
            uy = bz;
            uz = -by;
        }

        /// <summary>Unity frame of a Blender 4x4 (row-major): R = C^T * B * M, position = C^T * t.</summary>
        static void Frame(IList<double> b, double[] rotation, double[] position)
        {
            // C^T rows: (-1, 0, 0), (0, 0, 1), (0, -1, 0)
            double[,] ctb = new double[3, 3];
            for (int col = 0; col < 3; col++)
            {
                ctb[0, col] = -b[0 * 4 + col];
                ctb[1, col] = b[2 * 4 + col];
                ctb[2, col] = -b[1 * 4 + col];
            }
            for (int row = 0; row < 3; row++)
            {
                rotation[row * 3] = -ctb[row, 0];   // * M: the first column negated
                rotation[row * 3 + 1] = ctb[row, 1];
                rotation[row * 3 + 2] = ctb[row, 2];
            }
            ToUnity(b[3], b[7], b[11], out position[0], out position[1], out position[2]);
        }

        public static SourceItem FromExport(string exportDir, JObject item, string suffix)
        {
            var mesh = MeshFile.Read(Path.Combine(exportDir, item.Str("mesh_file")));
            var source = new SourceItem
            {
                Name = item.Str("asset_name") + suffix,
                Asset = "unity:real:" + item.Str("asset"),
                AssetPath = item.Str("asset"),
            };
            int nc = mesh.CornerCount;
            var part = new SourcePart { Name = source.Name, Positions = new double[nc * 3], Normals = new double[nc * 3] };
            for (int c = 0; c < nc; c++)
            {
                int v = mesh.CornerVerts[c];
                ToUnity(mesh.Positions[v * 3], mesh.Positions[v * 3 + 1], mesh.Positions[v * 3 + 2],
                    out part.Positions[c * 3], out part.Positions[c * 3 + 1], out part.Positions[c * 3 + 2]);
                ToUnity(mesh.Normals[c * 3], mesh.Normals[c * 3 + 1], mesh.Normals[c * 3 + 2],
                    out part.Normals[c * 3], out part.Normals[c * 3 + 1], out part.Normals[c * 3 + 2]);
            }
            foreach (var uv in mesh.UVs) part.UVs.Add((float[])uv.Clone());   // per corner already, same V-up convention
            if (mesh.Skinned)
            {
                var first = new int[mesh.VertexCount];
                for (int v = 0, run = 0; v < mesh.VertexCount; v++)
                {
                    first[v] = run;
                    run += mesh.SkinCounts[v];
                }
                var counts = new List<int>();
                var bones = new List<int>();
                var weights = new List<float>();
                for (int c = 0; c < nc; c++)
                {
                    int v = mesh.CornerVerts[c];
                    counts.Add(mesh.SkinCounts[v]);
                    for (int i = 0; i < mesh.SkinCounts[v]; i++)
                    {
                        bones.Add(mesh.SkinBones[first[v] + i]);
                        weights.Add(mesh.SkinWeights[first[v] + i]);
                    }
                }
                part.SkinCounts = counts.ToArray();
                part.SkinBones = bones.ToArray();
                part.SkinWeights = weights.ToArray();
                foreach (var b in mesh.Bones)
                {
                    var bone = new SourceBone { Name = b.Name, Parent = b.Parent };
                    Frame(b.Matrix, bone.Rotation, bone.Position);
                    source.Bones.Add(bone);
                }
            }
            // faces: fan triangles, written in Unity's winding (the reverse of Blender's)
            var perGroup = new SortedDictionary<int, List<int>>();
            for (int f = 0, c = 0; f < mesh.FaceCount; c += mesh.FaceSizes[f], f++)
            {
                if (!perGroup.TryGetValue(mesh.FaceGroups[f], out var list)) perGroup[mesh.FaceGroups[f]] = list = new List<int>();
                for (int i = 1; i + 1 < mesh.FaceSizes[f]; i++)
                    list.AddRange(new[] { c, c + i + 1, c + i });
            }
            foreach (var pair in perGroup)
                part.Submeshes.Add(new SourceSubmesh { Indices = pair.Value.ToArray(), CornersPerFace = 3, Group = pair.Key });
            source.Parts.Add(part);

            var materials = item.List("materials") ?? new List<object>();
            for (int g = 0; g < Math.Max(1, mesh.Groups.Count); g++)
            {
                var entry = g < materials.Count ? (JObject)materials[g] : new JObject();
                var m = new SourceMaterial { Slot = entry.Str("slot", "Slot " + g), Name = entry.Str("material_name", "M_" + g) + suffix, Id = "unity:real:" + entry.Str("material") };
                var textures = entry.Obj("textures");
                string baseColor = textures?.Str("base_color");
                if (!string.IsNullOrEmpty(baseColor) && File.Exists(baseColor))
                    m.Textures["base_color"] = new SourceTexture { Name = Path.GetFileNameWithoutExtension(baseColor), File = baseColor, Key = baseColor };
                m.Values.Add("roughness_value", 0.55f).Add("metallic_value", 0.2f).Add("blend_mode", entry.Str("blend_mode", "opaque"));
                source.Materials.Add(m);
            }
            foreach (object o in item.List("sockets") ?? new List<object>())
            {
                var s = (JObject)o;
                var socket = new SourceSocket { Name = s.Str("name"), Bone = s.Str("bone") };
                var matrix = s.List("matrix").Select(x => (double)x).ToList();
                Frame(matrix, socket.Rotation, socket.Position);
                source.Sockets.Add(socket);
            }
            return source;
        }

        /// <summary>Unity-route items from every manifest item of an Unreal export folder.</summary>
        public static List<SourceItem> Load(string exportDir, string suffix)
        {
            var manifest = Json.ParseObject(File.ReadAllText(Path.Combine(exportDir, "manifest.json")));
            return manifest.List("items").Cast<JObject>().Select(i => FromExport(exportDir, i, suffix)).ToList();
        }
    }
}
