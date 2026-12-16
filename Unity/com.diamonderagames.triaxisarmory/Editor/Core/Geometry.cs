// TriaxisArmory for Unity - Diamond Era Games
// From Unity's space to Blender's, and from Unity-style mesh parts to one .ckmesh mesh.
//
// Unity: X right, Y up, Z forward, left-handed, metres. Blender: right-handed, Z up, metres.
// A point (x, y, z) in Unity is (-x, -z, y) in Blender: Unity's forward (+Z) becomes Blender's front (-Y), the side a
// Blender character faces, and Blender's FBX exporter (default axes) brings it back to Unity unchanged.
// The mapping mirrors (left- to right-handed), so every face's corner order is reversed to keep it facing out.
// Bone and socket frames: B = C * R * M (C the point mapping, R the Unity rotation, M = diag(-1, 1, 1)), the frame
// Blender's FBX importer gives the same bone, so Blender's bone Y axis is the Unity transform's local Y.

using System;
using System.Collections.Generic;

namespace DiamondEraGames.TriaxisArmory.Core
{
    public static class BlenderSpace
    {
        public static void Point(double x, double y, double z, out double bx, out double by, out double bz)
        {
            bx = -x;
            by = -z;
            bz = y;
        }

        /// <summary>A Unity frame (3x3 rotation, row-major, columns = the local axes; position) as a Blender row-major 4x4.</summary>
        public static double[] Frame(double[] rotation, double px, double py, double pz)
        {
            var r = rotation;
            // C * R: row 0 = -R row 0, row 1 = -R row 2, row 2 = R row 1
            double[,] cr =
            {
                { -r[0], -r[1], -r[2] },
                { -r[6], -r[7], -r[8] },
                { r[3], r[4], r[5] },
            };
            Point(px, py, pz, out double bx, out double by, out double bz);
            return new[]
            {
                -cr[0, 0], cr[0, 1], cr[0, 2], bx,
                -cr[1, 0], cr[1, 1], cr[1, 2], by,
                -cr[2, 0], cr[2, 1], cr[2, 2], bz,
                0.0, 0.0, 0.0, 1.0,
            };
        }

        /// <summary>The forward-axis setting as the axis name the add-on reads (Unreal's axis names: +X, -X, +Y, -Y).</summary>
        public static string ForwardSetting(string unityAxis)
        {
            switch (unityAxis)
            {
                case "+Z": return "+Y";   // Unity +Z = Blender -Y = Unreal +Y
                case "-Z": return "-Y";
                case "+X": return "-X";   // Unity +X = Blender -X
                case "-X": return "+X";
                default: return "AUTO";
            }
        }

        public static float GammaToLinear(float c)
        {
            if (c <= 0.04045f) return c / 12.92f;
            return (float)Math.Pow((c + 0.055) / 1.055, 2.4);
        }
    }

    // ----------------------------------------------------------------------------------------------------------------
    // What the Unity side collects (all in the item's own space: its root at the origin, Unity axes, metres)
    // ----------------------------------------------------------------------------------------------------------------
    public sealed class SourceSubmesh
    {
        public int[] Indices = new int[0];
        public int CornersPerFace = 3;   // 3 (triangles) or 4 (quads)
        public int Group;                // material group (index into the item's materials)
    }

    public sealed class SourcePart
    {
        public string Name = "";
        public double[] Positions = new double[0];          // V * 3
        public double[] Normals;                            // V * 3 or null
        public List<float[]> UVs = new List<float[]>();     // per channel: V * 2, or null when the part has none
        public float[] Colors;                              // V * 4 (as Unity stores them: gamma) or null
        public List<SourceSubmesh> Submeshes = new List<SourceSubmesh>();
        public bool Mirrored;                               // its transform mirrors (negative scale): Unity flips it back
        public int[] SkinCounts;                            // V, influences per vertex (indices into the item's bones)
        public int[] SkinBones;
        public float[] SkinWeights;
        public int RigidBone = -1;                          // or every vertex fully on this bone

        public int VertexCount => Positions.Length / 3;
    }

    public sealed class SourceBone
    {
        public string Name = "";
        public int Parent = -1;
        public double[] Rotation = { 1, 0, 0, 0, 1, 0, 0, 0, 1 };   // row-major 3x3, columns = local axes
        public double[] Position = new double[3];
    }

    public sealed class SourceSocket
    {
        public string Name = "";
        public string Bone = "";
        public double[] Rotation = { 1, 0, 0, 0, 1, 0, 0, 0, 1 };
        public double[] Position = new double[3];
    }

    public static class Geometry
    {
        struct WeldKey : IEquatable<WeldKey>
        {
            public long X, Y, Z, Skin;

            public bool Equals(WeldKey o) => X == o.X && Y == o.Y && Z == o.Z && Skin == o.Skin;
            public override bool Equals(object obj) => obj is WeldKey k && Equals(k);

            public override int GetHashCode()
            {
                unchecked
                {
                    long h = X * 73856093L ^ Y * 19349663L ^ Z * 83492791L ^ Skin;
                    return (int)(h ^ (h >> 32));
                }
            }
        }

        static long SkinSignature(SourcePart part, int vertex, int[] firstInfluence)
        {
            if (part.SkinCounts == null) return part.RigidBone;
            long h = 1469598103934665603L;
            int start = firstInfluence[vertex];
            for (int i = 0; i < part.SkinCounts[vertex]; i++)
            {
                unchecked
                {
                    h = (h ^ part.SkinBones[start + i]) * 1099511628211L;
                    h = (h ^ (long)Math.Round(part.SkinWeights[start + i] * 1000000.0)) * 1099511628211L;
                }
            }
            return h;
        }

        /// <summary>
        /// One Blender-space mesh from the parts: vertices welded where Unity split them (same place, same weights) so the
        /// model is one connected surface, every face's corner order reversed for the handedness change, normals, UVs
        /// and colors per corner. bones: the item's skeleton (null or empty for a static item).
        /// </summary>
        public static MeshData Build(List<SourcePart> parts, List<MeshGroup> groups, List<SourceBone> bones)
        {
            bool skinned = bones != null && bones.Count > 0;
            int uvChannels = 0;
            bool anyColors = false;
            foreach (var part in parts)
            {
                uvChannels = Math.Max(uvChannels, part.UVs.Count);
                anyColors |= part.Colors != null;
            }
            uvChannels = Math.Min(uvChannels, 8);

            var positions = new List<float>();
            var faceSizes = new List<int>();
            var corners = new List<int>();
            var faceGroups = new List<int>();
            var normals = new List<float>();
            var uvs = new List<List<float>>();
            for (int k = 0; k < uvChannels; k++) uvs.Add(new List<float>());
            var colors = anyColors ? new List<float>() : null;
            var skinCounts = skinned ? new List<int>() : null;
            var skinBones = skinned ? new List<int>() : null;
            var skinWeights = skinned ? new List<float>() : null;
            int dropped = 0;

            foreach (var part in parts)
            {
                int nv = part.VertexCount;
                int[] firstInfluence = null;
                if (part.SkinCounts != null)
                {
                    firstInfluence = new int[nv];
                    int run = 0;
                    for (int v = 0; v < nv; v++)
                    {
                        firstInfluence[v] = run;
                        run += part.SkinCounts[v];
                    }
                }
                var weld = new Dictionary<WeldKey, int>();
                var remap = new int[nv];
                for (int v = 0; v < nv; v++)
                {
                    double x = part.Positions[v * 3], y = part.Positions[v * 3 + 1], z = part.Positions[v * 3 + 2];
                    var key = new WeldKey
                    {
                        X = BitConverter.DoubleToInt64Bits(x + 0.0),
                        Y = BitConverter.DoubleToInt64Bits(y + 0.0),
                        Z = BitConverter.DoubleToInt64Bits(z + 0.0),
                        Skin = skinned ? SkinSignature(part, v, firstInfluence) : 0,
                    };
                    if (weld.TryGetValue(key, out int existing))
                    {
                        remap[v] = existing;
                        continue;
                    }
                    int index = positions.Count / 3;
                    weld[key] = index;
                    remap[v] = index;
                    BlenderSpace.Point(x, y, z, out double bx, out double by, out double bz);
                    positions.Add((float)bx);
                    positions.Add((float)by);
                    positions.Add((float)bz);
                    if (skinned)
                    {
                        if (part.SkinCounts != null && part.SkinCounts[v] > 0)
                        {
                            int start = firstInfluence[v], kept = 0;
                            for (int i = 0; i < part.SkinCounts[v]; i++)
                            {
                                float w = part.SkinWeights[start + i];
                                int b = part.SkinBones[start + i];
                                if (w <= 0f || b < 0 || b >= bones.Count) continue;
                                skinBones.Add(b);
                                skinWeights.Add(w);
                                kept++;
                            }
                            if (kept == 0)
                            {
                                skinBones.Add(Math.Max(0, part.RigidBone));
                                skinWeights.Add(1f);
                                kept = 1;
                            }
                            skinCounts.Add(kept);
                        }
                        else
                        {
                            skinCounts.Add(1);
                            skinBones.Add(Math.Max(0, part.RigidBone));
                            skinWeights.Add(1f);
                        }
                    }
                }

                bool reverse = !part.Mirrored;
                var face = new int[4];
                foreach (var sub in part.Submeshes)
                {
                    int n = sub.CornersPerFace;
                    if (n != 3 && n != 4) continue;
                    for (int f = 0; f + n <= sub.Indices.Length; f += n)
                    {
                        bool bad = false;
                        for (int i = 0; i < n; i++)
                        {
                            int src = sub.Indices[f + i];
                            if (src < 0 || src >= nv) { bad = true; break; }
                            face[i] = src;
                        }
                        if (bad) { dropped++; continue; }
                        if (reverse)
                        {
                            // (a, b, c) -> (a, c, b); (a, b, c, d) -> (a, d, c, b)
                            int t = face[1];
                            face[1] = face[n - 1];
                            face[n - 1] = t;
                        }
                        // a face whose corners weld onto one vertex twice cannot exist in Blender
                        bool degenerate = false;
                        for (int i = 0; i < n && !degenerate; i++)
                            for (int j = i + 1; j < n; j++)
                                if (remap[face[i]] == remap[face[j]]) { degenerate = true; break; }
                        if (degenerate) { dropped++; continue; }

                        // flat normal (Blender space) for parts without normals
                        double fnx = 0, fny = 0, fnz = 0;
                        if (part.Normals == null)
                        {
                            int a = remap[face[0]] * 3, b = remap[face[1]] * 3, c = remap[face[2]] * 3;
                            double ux = positions[b] - positions[a], uy = positions[b + 1] - positions[a + 1], uz = positions[b + 2] - positions[a + 2];
                            double vx = positions[c] - positions[a], vy = positions[c + 1] - positions[a + 1], vz = positions[c + 2] - positions[a + 2];
                            fnx = uy * vz - uz * vy;
                            fny = uz * vx - ux * vz;
                            fnz = ux * vy - uy * vx;
                            double len = Math.Sqrt(fnx * fnx + fny * fny + fnz * fnz);
                            if (len > 0) { fnx /= len; fny /= len; fnz /= len; }
                        }

                        faceSizes.Add(n);
                        faceGroups.Add(Math.Max(0, Math.Min(sub.Group, groups.Count - 1)));
                        for (int i = 0; i < n; i++)
                        {
                            int src = face[i];
                            corners.Add(remap[src]);
                            if (part.Normals != null)
                            {
                                BlenderSpace.Point(part.Normals[src * 3], part.Normals[src * 3 + 1], part.Normals[src * 3 + 2],
                                    out double nx, out double ny, out double nz);
                                double len = Math.Sqrt(nx * nx + ny * ny + nz * nz);
                                if (len > 1e-12) { nx /= len; ny /= len; nz /= len; }
                                else { nx = 0; ny = 0; nz = 1; }
                                normals.Add((float)nx);
                                normals.Add((float)ny);
                                normals.Add((float)nz);
                            }
                            else
                            {
                                normals.Add((float)fnx);
                                normals.Add((float)fny);
                                normals.Add((float)fnz);
                            }
                            for (int k = 0; k < uvChannels; k++)
                            {
                                float[] channel = k < part.UVs.Count ? part.UVs[k] : null;
                                if (channel != null && src * 2 + 1 < channel.Length)
                                {
                                    uvs[k].Add(channel[src * 2]);
                                    uvs[k].Add(channel[src * 2 + 1]);   // Unity and Blender both put V = 0 at the bottom
                                }
                                else
                                {
                                    uvs[k].Add(0f);
                                    uvs[k].Add(0f);
                                }
                            }
                            if (colors != null)
                            {
                                if (part.Colors != null && src * 4 + 3 < part.Colors.Length)
                                {
                                    colors.Add(BlenderSpace.GammaToLinear(part.Colors[src * 4]));
                                    colors.Add(BlenderSpace.GammaToLinear(part.Colors[src * 4 + 1]));
                                    colors.Add(BlenderSpace.GammaToLinear(part.Colors[src * 4 + 2]));
                                    colors.Add(part.Colors[src * 4 + 3]);
                                }
                                else
                                {
                                    colors.Add(1f);
                                    colors.Add(1f);
                                    colors.Add(1f);
                                    colors.Add(1f);
                                }
                            }
                        }
                    }
                }
            }

            var mesh = new MeshData
            {
                Positions = positions.ToArray(),
                FaceSizes = faceSizes.ToArray(),
                CornerVerts = corners.ToArray(),
                FaceGroups = faceGroups.ToArray(),
                Normals = normals.ToArray(),
                Colors = colors?.ToArray(),
                Groups = groups,
                DroppedFaces = dropped,
            };
            foreach (var channel in uvs) mesh.UVs.Add(channel.ToArray());
            if (skinned)
            {
                foreach (var bone in bones)
                    mesh.Bones.Add(new MeshBone
                    {
                        Name = bone.Name,
                        Parent = bone.Parent,
                        Matrix = BlenderSpace.Frame(bone.Rotation, bone.Position[0], bone.Position[1], bone.Position[2]),
                    });
                mesh.SkinCounts = skinCounts.ToArray();
                mesh.SkinBones = skinBones.ToArray();
                mesh.SkinWeights = skinWeights.ToArray();
            }
            if (mesh.Groups.Count == 0) mesh.Groups.Add(new MeshGroup { Slot = "Material", Material = "", Source = 0 });
            return mesh;
        }
    }
}
