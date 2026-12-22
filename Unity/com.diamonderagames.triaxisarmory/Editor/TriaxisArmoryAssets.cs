// TriaxisArmory for Unity - Diamond Era Games
// The assets of one send: the character's mesh, the animation clips and the Animator Controllers, in a folder named after
// the prefab. Sending again fills the same assets, so everything that uses them stays connected.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using DiamondEraGames.TriaxisArmory.Core;
using UnityEditor;
using UnityEditor.Animations;
using UnityEngine;
using UnityEngine.Rendering;
using Object = UnityEngine.Object;
using Unity.Collections;

namespace DiamondEraGames.TriaxisArmory
{
    /// <summary>A place without shear: what a Transform can hold.</summary>
    internal struct Pose
    {
        public Vector3 Position;
        public Quaternion Rotation;
        public Vector3 Scale;

        public static readonly Pose Identity = new Pose { Rotation = Quaternion.identity, Scale = Vector3.one };

        public Matrix4x4 Matrix => Matrix4x4.TRS(Position, Rotation, Scale);

        /// <summary>The same place without its scale.</summary>
        public Matrix4x4 Rigid => Matrix4x4.TRS(Position, Rotation, Vector3.one);

        public static Pose Of(Matrix4x4 m)
        {
            Vector3 x = m.GetColumn(0), y = m.GetColumn(1), z = m.GetColumn(2);
            var pose = new Pose { Position = m.GetColumn(3), Scale = new Vector3(x.magnitude, y.magnitude, z.magnitude), Rotation = Quaternion.identity };
            if (Vector3.Dot(Vector3.Cross(x, y), z) < 0f)   // it mirrors
            {
                pose.Scale.x = -pose.Scale.x;
            }
            if (pose.Scale.y > 1e-8f && pose.Scale.z > 1e-8f) pose.Rotation = Quaternion.LookRotation(z, y);
            return pose;
        }

        public static Pose Of(Transform t) => new Pose { Position = t.localPosition, Rotation = t.localRotation, Scale = t.localScale };

        public void To(Transform t)
        {
            t.localPosition = Position;
            t.localRotation = Rotation;
            t.localScale = Scale;
        }
    }

    /// <summary>Blender's matrices as Unity's.</summary>
    internal static class FromBlender
    {
        public static Matrix4x4 Matrix(double[] m)
        {
            var r = new Matrix4x4();
            for (int row = 0; row < 4; row++)
                for (int col = 0; col < 4; col++) r[row, col] = (float)m[row * 4 + col];
            return r;
        }

        public static Matrix4x4 Place(double[] blender) => Matrix(UnitySpace.Place(blender));

        public static Matrix4x4 Bone(double[] blender) => Matrix(UnitySpace.Bone(blender));

        public static Matrix4x4 View(double[] blender) => Matrix(UnitySpace.View(blender));

        public static Vector3 Direction(double[] blender)
        {
            var d = UnitySpace.Direction(blender);
            return new Vector3((float)d[0], (float)d[1], (float)d[2]);
        }
    }

    /// <summary>One object's keys: one per frame, each a place under its parent.</summary>
    internal sealed class Track
    {
        public string Path = "";
        public Pose[] Keys;
    }

    internal sealed class TriaxisArmoryAssets
    {
        readonly SendFile send;
        readonly List<string> messages;
        readonly List<Object> touched = new List<Object>();
        /// <summary>Assets/TriaxisArmory/MyCharacter_Weapons, beside the prefab.</summary>
        public readonly string Folder;

        public TriaxisArmoryAssets(SendFile send, string folder, List<string> messages)
        {
            this.send = send;
            this.messages = messages;
            Folder = folder;
        }

        // ------------------------------------------------------------------------------------------------------------
        // The project
        // ------------------------------------------------------------------------------------------------------------
        /// <summary>The asset with an id that Export to Blender gave it (TriaxisArmoryExtract.Identity), or null.</summary>
        public static Object Load(string identity)
        {
            if (string.IsNullOrEmpty(identity) || !identity.StartsWith("unity:", StringComparison.Ordinal)) return null;
            string[] parts = identity.Substring(6).Split(new[] { ':' }, 2);
            string path = AssetDatabase.GUIDToAssetPath(parts[0]);
            if (string.IsNullOrEmpty(path)) return null;
            if (parts.Length == 1) return AssetDatabase.LoadMainAssetAtPath(path);
            foreach (var one in AssetDatabase.LoadAllAssetsAtPath(path))
                if (one != null && TriaxisArmoryExtract.Identity(one) == identity) return one;
            return null;
        }

        public static void MakeFolder(string path)
        {
            if (AssetDatabase.IsValidFolder(path)) return;
            string parent = Path.GetDirectoryName(path).Replace('\\', '/');
            MakeFolder(parent);
            AssetDatabase.CreateFolder(parent, Path.GetFileName(path));
        }

        T FindOrCreate<T>(string path, Func<T> make, out bool created) where T : Object
        {
            var asset = AssetDatabase.LoadAssetAtPath<T>(path);
            created = asset == null;
            if (!created)
            {
                touched.Add(asset);
                return asset;
            }
            MakeFolder(Path.GetDirectoryName(path).Replace('\\', '/'));
            if (AssetDatabase.LoadMainAssetAtPath(path) != null) path = AssetDatabase.GenerateUniqueAssetPath(path);
            asset = make();
            AssetDatabase.CreateAsset(asset, path);
            touched.Add(asset);
            return asset;
        }

        /// <summary>Writes this send's own assets to disk, and nothing else of the project.</summary>
        public void Save()
        {
            foreach (var asset in touched) AssetDatabase.SaveAssetIfDirty(asset);
        }

        // ------------------------------------------------------------------------------------------------------------
        // The character's mesh
        // ------------------------------------------------------------------------------------------------------------
        struct Corner : IEquatable<Corner>
        {
            public int Vertex;
            public Vector3 Normal;
            public Vector2 UV;

            public bool Equals(Corner o) => Vertex == o.Vertex && Normal.Equals(o.Normal) && UV.Equals(o.UV);
            public override bool Equals(object obj) => obj is Corner c && Equals(c);
            public override int GetHashCode() => Vertex * 397 ^ Normal.GetHashCode() ^ UV.GetHashCode() * 31;
        }

        public MeshData ReadCharacter()
        {
            var data = MeshFile.Read(Path.Combine(send.Dir, send.Character.MeshFile));
            if (!data.Skinned || data.FaceCount == 0) throw new InvalidDataException("the character has no skinned mesh");
            return data;
        }

        /// <summary>bones: the rest place of every bone, Unity's space.</summary>
        public Mesh BuildMesh(MeshData data, Matrix4x4[] bones)
        {
            var points = new Vector3[data.VertexCount];
            for (int v = 0; v < points.Length; v++) points[v] = Point(data.Positions, v * 3);
            var known = new Dictionary<Corner, int>(data.CornerCount);
            var vertices = new List<Vector3>();
            var normals = new List<Vector3>();
            var uvs = new List<Vector2>();
            var source = new List<int>();
            var index = new int[data.CornerCount];
            for (int c = 0; c < index.Length; c++)
            {
                var corner = new Corner { Vertex = data.CornerVerts[c], Normal = Point(data.Normals, c * 3) };
                if (data.UVs.Count > 0) corner.UV = new Vector2(data.UVs[0][c * 2], data.UVs[0][c * 2 + 1]);
                if (!known.TryGetValue(corner, out index[c]))
                {
                    index[c] = known[corner] = vertices.Count;
                    vertices.Add(points[corner.Vertex]);
                    normals.Add(corner.Normal);
                    uvs.Add(corner.UV);
                    source.Add(corner.Vertex);
                }
            }
            var triangles = data.Groups.Select(_ => new List<int>()).ToArray();
            var face = new List<Vector3>();
            for (int f = 0, first = 0; f < data.FaceCount; first += data.FaceSizes[f++])
            {
                int size = data.FaceSizes[f];
                var into = triangles[data.FaceGroups[f]];
                face.Clear();
                for (int i = 0; i < size; i++) face.Add(vertices[index[first + i]]);
                foreach (int corner in Triangulate(face)) into.Add(index[first + corner]);
            }

            var starts = new int[data.VertexCount];
            for (int v = 1; v < starts.Length; v++) starts[v] = starts[v - 1] + data.SkinCounts[v - 1];
            var perVertex = new byte[source.Count];
            var weights = new List<BoneWeight1>(source.Count * 4);
            for (int v = 0; v < source.Count; v++)
            {
                int start = starts[source[v]], count = data.SkinCounts[source[v]];
                var mine = new List<BoneWeight1>(count);
                for (int i = 0; i < count; i++) mine.Add(new BoneWeight1 { boneIndex = data.SkinBones[start + i], weight = data.SkinWeights[start + i] });
                mine.Sort((a, b) => b.weight.CompareTo(a.weight));   // Unity wants the strongest first
                perVertex[v] = (byte)mine.Count;
                weights.AddRange(mine);
            }

            var mesh = FindOrCreate(Folder + "/" + Files.SafeName(send.Character.Name) + ".asset", () => new Mesh(), out _);
            mesh.Clear();
            mesh.indexFormat = vertices.Count > 65535 ? IndexFormat.UInt32 : IndexFormat.UInt16;
            mesh.SetVertices(vertices);
            mesh.SetNormals(normals);
            if (data.UVs.Count > 0) mesh.SetUVs(0, uvs);
            mesh.subMeshCount = triangles.Length;
            for (int g = 0; g < triangles.Length; g++) mesh.SetTriangles(triangles[g], g, false);
            using (var counts = new NativeArray<byte>(perVertex, Allocator.Temp))
            using (var all = new NativeArray<BoneWeight1>(weights.ToArray(), Allocator.Temp))
                mesh.SetBoneWeights(counts, all);
            mesh.bindposes = bones.Select(b => b.inverse).ToArray();
            mesh.RecalculateBounds();
            if (data.UVs.Count > 0) mesh.RecalculateTangents();
            EditorUtility.SetDirty(mesh);
            return mesh;
        }

        static Vector3 Point(float[] blender, int at)
        {
            UnitySpace.Point(blender[at], blender[at + 1], blender[at + 2], out double x, out double y, out double z);
            return new Vector3((float)x, (float)y, (float)z);
        }

        /// <summary>Corner numbers of a face's triangles. The face goes round the other way (the space is mirrored).</summary>
        static IEnumerable<int> Triangulate(List<Vector3> face)
        {
            int n = face.Count;
            if (n == 3) return new[] { 0, 2, 1 };
            Vector3 normal = Vector3.zero;
            for (int i = 1; i + 1 < n; i++) normal += Vector3.Cross(face[i] - face[0], face[i + 1] - face[0]);
            var result = new List<int>((n - 2) * 3);
            var left = Enumerable.Range(0, n).ToList();
            while (left.Count > 3)   // cut off one good corner after the other
            {
                int best = -1;
                float bestShape = float.NegativeInfinity;
                for (int i = 0; i < left.Count; i++)
                {
                    int a = left[(i + left.Count - 1) % left.Count], b = left[i], c = left[(i + 1) % left.Count];
                    if (Vector3.Dot(Vector3.Cross(face[b] - face[a], face[c] - face[b]), normal) <= 0f) continue;   // it goes inwards
                    if (left.Any(p => p != a && p != b && p != c && Inside(face[p], face[a], face[b], face[c], normal))) continue;
                    float shape = -(face[c] - face[a]).sqrMagnitude;   // the shortest cut
                    if (shape > bestShape)
                    {
                        bestShape = shape;
                        best = i;
                    }
                }
                if (best < 0) best = 1;   // a face without area
                result.Add(left[(best + left.Count - 1) % left.Count]);
                result.Add(left[(best + 1) % left.Count]);
                result.Add(left[best]);
                left.RemoveAt(best);
            }
            result.Add(left[0]);
            result.Add(left[2]);
            result.Add(left[1]);
            return result;
        }

        static bool Inside(Vector3 p, Vector3 a, Vector3 b, Vector3 c, Vector3 normal) =>
            Vector3.Dot(Vector3.Cross(b - a, p - a), normal) > 0f && Vector3.Dot(Vector3.Cross(c - b, p - b), normal) > 0f &&
            Vector3.Dot(Vector3.Cross(a - c, p - c), normal) > 0f;

        // ------------------------------------------------------------------------------------------------------------
        // Animations
        // ------------------------------------------------------------------------------------------------------------
        static readonly string[] Loops = { "idle", "loop", "walk", "run", "sprint", "jog", "breath" };

        public AnimationClip BuildClip(string name, double fps, List<Track> tracks, bool shown)
        {
            var clip = FindOrCreate(Folder + "/Animations/" + Files.SafeName(name) + ".anim", () => new AnimationClip(), out bool created);
            clip.ClearCurves();
            clip.frameRate = (float)fps;
            var bindings = new List<EditorCurveBinding>();
            var curves = new List<AnimationCurve>();
            void Add(Track track, string property, Func<Pose, float> value, float same)
            {
                bindings.Add(EditorCurveBinding.FloatCurve(track.Path, typeof(Transform), property));
                curves.Add(Curve(track.Keys, value, fps, same));
            }
            foreach (var track in tracks)
            {
                for (int i = 1; i < track.Keys.Length; i++)   // the short way round
                    if (Quaternion.Dot(track.Keys[i - 1].Rotation, track.Keys[i].Rotation) < 0f)
                    {
                        var q = track.Keys[i].Rotation;
                        track.Keys[i].Rotation = new Quaternion(-q.x, -q.y, -q.z, -q.w);
                    }
                // All of them, moving or not: a bone one animation leaves alone would keep the place of the one before it.
                bool turns = track.Keys.Any(k => !Close(k.Rotation, track.Keys[0].Rotation));
                Add(track, "m_LocalPosition.x", k => k.Position.x, 1e-6f);
                Add(track, "m_LocalPosition.y", k => k.Position.y, 1e-6f);
                Add(track, "m_LocalPosition.z", k => k.Position.z, 1e-6f);
                Add(track, "m_LocalRotation.x", k => k.Rotation.x, turns ? -1f : 1e-6f);
                Add(track, "m_LocalRotation.y", k => k.Rotation.y, turns ? -1f : 1e-6f);
                Add(track, "m_LocalRotation.z", k => k.Rotation.z, turns ? -1f : 1e-6f);
                Add(track, "m_LocalRotation.w", k => k.Rotation.w, turns ? -1f : 1e-6f);
                Add(track, "m_LocalScale.x", k => k.Scale.x, 1e-5f);
                Add(track, "m_LocalScale.y", k => k.Scale.y, 1e-5f);
                Add(track, "m_LocalScale.z", k => k.Scale.z, 1e-5f);
            }
            AnimationUtility.SetEditorCurves(clip, bindings.ToArray(), curves.ToArray());
            if (created)   // later its settings are yours
            {
                var settings = AnimationUtility.GetAnimationClipSettings(clip);
                settings.loopTime = shown || Loops.Any(w => name.IndexOf(w, StringComparison.OrdinalIgnoreCase) >= 0);
                AnimationUtility.SetAnimationClipSettings(clip, settings);
            }
            EditorUtility.SetDirty(clip);
            return clip;
        }

        static bool Close(Quaternion a, Quaternion b) =>
            Mathf.Abs(a.x - b.x) + Mathf.Abs(a.y - b.y) + Mathf.Abs(a.z - b.z) + Mathf.Abs(a.w - b.w) < 4e-6f;

        /// <summary>A key on every frame, straight between them; two keys for a value that stays (same: how still is still).</summary>
        static AnimationCurve Curve(Pose[] frames, Func<Pose, float> value, double fps, float same)
        {
            float end = (float)((frames.Length - 1) / fps), first = value(frames[0]);
            if (frames.Length == 1) return new AnimationCurve(new Keyframe(0f, first, 0f, 0f), new Keyframe((float)(1.0 / fps), first, 0f, 0f));
            if (frames.All(f => Mathf.Abs(value(f) - first) <= same)) return new AnimationCurve(new Keyframe(0f, first, 0f, 0f), new Keyframe(end, first, 0f, 0f));
            var keys = new Keyframe[frames.Length];
            float before = first, now = first;
            for (int i = 0; i < keys.Length; i++)
            {
                float next = i + 1 < keys.Length ? value(frames[i + 1]) : now;
                float into = (float)((now - before) * fps), from = (float)((next - now) * fps);
                keys[i] = new Keyframe((float)(i / fps), now, i == 0 ? from : into, i + 1 < keys.Length ? from : into);
                before = now;
                now = next;
            }
            return new AnimationCurve(keys);
        }

        /// <summary>A controller with one state per animation, the first one playing. Later sends add states and never take
        /// any away, so your transitions stay.</summary>
        public AnimatorController BuildController(string name, List<KeyValuePair<string, AnimationClip>> clips)
        {
            string path = Folder + "/Animations/" + Files.SafeName(name) + ".controller";
            var controller = AssetDatabase.LoadAssetAtPath<AnimatorController>(path);
            if (controller == null)
            {
                MakeFolder(Folder + "/Animations");
                controller = AnimatorController.CreateAnimatorControllerAtPath(path);
            }
            if (controller.layers.Length == 0) controller.AddLayer("Base Layer");
            var machine = controller.layers[0].stateMachine;
            AnimatorState first = null;
            foreach (var clip in clips)
            {
                var state = machine.states.Select(s => s.state).FirstOrDefault(s => s.name == clip.Key);
                if (state == null) state = machine.AddState(clip.Key);
                if (state.motion == null) state.motion = clip.Value;
                first = first ?? state;
            }
            bool yours = controller.parameters.Length > 0 || machine.anyStateTransitions.Length > 0 || machine.entryTransitions.Length > 0 ||
                         machine.states.Any(s => s.state.transitions.Length > 0);
            if (first != null && (!yours || machine.defaultState == null)) machine.defaultState = first;
            EditorUtility.SetDirty(controller);
            touched.Add(controller);
            return controller;
        }
    }
}
