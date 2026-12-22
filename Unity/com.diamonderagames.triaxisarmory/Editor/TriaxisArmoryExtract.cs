// TriaxisArmory for Unity - Diamond Era Games
// Reads Unity assets (models, prefabs, meshes) into the plain export data the core writes for Blender.
//
// A model or prefab is one item, as it stands when you drag it into an empty scene: its root at the origin, with the root's
// own rotation and scale (Unity stands a model with Z up, as Blender and Unreal write them, up by turning its root). What is sent: every enabled MeshRenderer + MeshFilter and SkinnedMeshRenderer, LOD 0 only.
// A weapon or attachment with a SkinnedMeshRenderer comes with its skeleton (bind pose) and weights. A weapon built from
// several parts (magazine, bolt as their own objects) gets one bone per part when "Weapon Parts As Bones" is on, so the
// parts can be animated. Empty child objects (Muzzle, sight points, ...) come as sockets.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using DiamondEraGames.TriaxisArmory.Core;
using UnityEditor;
using UnityEngine;
using UnityEngine.Rendering;
using Object = UnityEngine.Object;

namespace DiamondEraGames.TriaxisArmory
{
    internal static class TriaxisArmoryExtract
    {
        const int MaxSockets = 64;
        static readonly string[] SocketWords = { "muzzle", "grip", "sight", "socket", "attach", "mount", "rail", "barrel", "scope", "hand", "point" };

        // ------------------------------------------------------------------------------------------------------------
        // Selection
        // ------------------------------------------------------------------------------------------------------------
        public static bool IsExportable(Object o)
        {
            if (o == null || !EditorUtility.IsPersistent(o)) return false;
            if (o is Mesh) return true;
            if (o is GameObject go)
            {
                foreach (var r in go.GetComponentsInChildren<Renderer>(true))
                    if (MeshOf(r) != null) return true;
            }
            return false;
        }

        public static bool HasExportable(Object[] selection)
        {
            if (selection == null) return false;
            foreach (var o in selection)
                if (IsExportable(o)) return true;
            return false;
        }

        /// <summary>The selected assets that can be sent (models, prefabs, meshes), once each.</summary>
        public static List<Object> Exportable(Object[] selection, List<string> notes)
        {
            var list = new List<Object>();
            var seen = new HashSet<string>();
            if (selection == null) return list;
            foreach (var o in selection)
            {
                if (o == null) continue;
                if (!IsExportable(o))
                {
                    if (o is DefaultAsset && AssetDatabase.IsValidFolder(AssetDatabase.GetAssetPath(o)))
                        notes.Add(o.name + " is a folder: select the models inside it");
                    else
                        notes.Add(o.name + " is not a model, prefab or mesh (left out)");
                    continue;
                }
                if (seen.Add(Identity(o))) list.Add(o);
            }
            return list;
        }

        public static Mesh MeshOf(Renderer r)
        {
            if (r is SkinnedMeshRenderer skinned) return skinned.sharedMesh;
            if (r is MeshRenderer)
            {
                var filter = r.GetComponent<MeshFilter>();
                return filter != null ? filter.sharedMesh : null;
            }
            return null;
        }

        /// <summary>A stable id of the asset (its GUID, plus its local id for a mesh inside a model): renaming or moving it keeps it.</summary>
        public static string Identity(Object o)
        {
            if (AssetDatabase.TryGetGUIDAndLocalFileIdentifier(o, out string guid, out long localId))
                return AssetDatabase.IsMainAsset(o) ? "unity:" + guid : "unity:" + guid + ":" + localId;
            return "unity:" + AssetDatabase.GetAssetPath(o) + ":" + o.name;
        }

        // ------------------------------------------------------------------------------------------------------------
        // One item
        // ------------------------------------------------------------------------------------------------------------
        public static SourceItem Build(Object asset, bool isWeapon, TriaxisArmorySettings settings)
        {
            if (asset is Mesh mesh) return BuildMesh(mesh, isWeapon, settings);
            return BuildObject((GameObject)asset, null, isWeapon, settings, asset.name, Identity(asset));
        }

        static SourceItem BuildMesh(Mesh mesh, bool isWeapon, TriaxisArmorySettings settings)
        {
            // A mesh inside a model: send it as the model shows it (its object's place in the model and its materials).
            string path = AssetDatabase.GetAssetPath(mesh);
            var model = AssetDatabase.LoadMainAssetAtPath(path) as GameObject;
            if (model != null)
            {
                foreach (var r in model.GetComponentsInChildren<Renderer>(true))
                    if (MeshOf(r) == mesh)
                        return BuildObject(model, r, isWeapon, settings, mesh.name, Identity(mesh));
            }
            var item = new SourceItem { Name = mesh.name, Asset = Identity(mesh), AssetPath = path };
            var part = ReadPart(mesh, Matrix4x4.identity, item, null, groupOfSubmesh: s => GroupFor(item, null, s, mesh.name, settings));
            part.Name = mesh.name;
            item.Parts.Add(part);
            return item;
        }

        static bool ActiveIn(Transform t, Transform root)
        {
            for (var x = t; x != null; x = x.parent)
            {
                if (!x.gameObject.activeSelf) return false;
                if (x == root) break;
            }
            return true;
        }

        /// <summary>From the world to the item's own space: its root at the origin, with its own rotation and scale.</summary>
        internal static Matrix4x4 ItemSpace(Transform root) => Matrix4x4.TRS(Vector3.zero, OwnTurn(root), root.localScale) * root.worldToLocalMatrix;

        /// <summary>The root's own rotation. -89.98 degrees, as some FBX files have it, is meant to be -90.</summary>
        internal static Quaternion OwnTurn(Transform root)
        {
            Vector3 angles = root.localEulerAngles;
            var straight = Quaternion.Euler(Mathf.Round(angles.x / 90f) * 90f, Mathf.Round(angles.y / 90f) * 90f, Mathf.Round(angles.z / 90f) * 90f);
            return Quaternion.Angle(straight, root.localRotation) < 0.1f ? straight : root.localRotation;
        }

        /// <summary>What is sent of a model: its enabled meshes, LOD 0 only.</summary>
        internal static List<Renderer> VisibleRenderers(Transform rootT, Renderer only, List<string> warnings)
        {
            // LOD 1 and further: left out (LOD 0 is the model)
            var notLod0 = new HashSet<Renderer>();
            foreach (var group in rootT.GetComponentsInChildren<LODGroup>(true))
            {
                var lods = group.GetLODs();
                if (lods.Length < 2) continue;
                var first = new HashSet<Renderer>(lods[0].renderers.Where(r => r != null));
                for (int i = 1; i < lods.Length; i++)
                    foreach (var r in lods[i].renderers)
                        if (r != null && !first.Contains(r)) notLod0.Add(r);
            }

            var renderers = new List<Renderer>();
            foreach (var r in rootT.GetComponentsInChildren<Renderer>(true))
            {
                if (only != null && r != only) continue;
                if (MeshOf(r) == null) continue;
                if (notLod0.Contains(r)) continue;
                if (!r.enabled || !ActiveIn(r.transform, rootT))
                {
                    warnings?.Add(r.name + " is hidden in Unity (left out)");
                    continue;
                }
                renderers.Add(r);
            }
            return renderers;
        }

        internal struct ModelBone
        {
            public Transform Transform;
            /// <summary>Its name in Blender.</summary>
            public string Name;
            public int Parent;
            /// <summary>Its rest place in the item's space, with its scale.</summary>
            public Matrix4x4 Rest;
        }

        /// <summary>
        /// The bones a model has in Blender, parents first; none for a model that comes as one mesh. They are the root, every
        /// bone the skinned meshes use, (parts as bones) every part's object, and the objects between them and the root.
        /// An animation from Blender finds its objects by the same names.
        /// </summary>
        internal static List<ModelBone> Skeleton(Transform rootT, List<Renderer> renderers, bool partsAsBones)
        {
            var bones = new List<ModelBone>();
            partsAsBones = partsAsBones && renderers.Select(r => r.transform).Distinct().Count() > 1;
            if (!partsAsBones && !renderers.Any(r => r is SkinnedMeshRenderer)) return bones;
            Matrix4x4 baseM = ItemSpace(rootT);
            var set = new HashSet<Transform> { rootT };
            void AddWithParents(Transform t)
            {
                for (var x = t; x != null && set.Add(x); x = x.parent)
                    if (x == rootT) break;
            }
            var bindWorld = new Dictionary<Transform, Matrix4x4>();
            foreach (var r in renderers)
            {
                if (r is SkinnedMeshRenderer smr)
                {
                    foreach (var b in smr.bones)
                        if (b != null && b.IsChildOf(rootT)) AddWithParents(b);
                    if (smr.bones.Length == 0) AddWithParents(smr.rootBone != null && smr.rootBone.IsChildOf(rootT) ? smr.rootBone : smr.transform);
                    var poses = smr.sharedMesh.bindposes;
                    Matrix4x4 smrM = baseM * smr.transform.localToWorldMatrix;
                    for (int i = 0; i < smr.bones.Length && i < poses.Length; i++)
                    {
                        var b = smr.bones[i];
                        if (b != null && !bindWorld.ContainsKey(b)) bindWorld[b] = smrM * poses[i].inverse;
                    }
                }
                else if (partsAsBones)
                {
                    AddWithParents(r.transform);
                }
            }
            var usedNames = new HashSet<string>();
            void Walk(Transform t, int parent)
            {
                int index = parent;
                if (set.Contains(t))
                {
                    index = bones.Count;
                    bones.Add(new ModelBone
                    {
                        Transform = t, Name = UniqueName(t.name, usedNames), Parent = parent,
                        Rest = bindWorld.TryGetValue(t, out var bind) ? bind : baseM * t.localToWorldMatrix,
                    });
                }
                foreach (Transform child in t) Walk(child, index);
            }
            Walk(rootT, -1);
            return bones;
        }

        static SourceItem BuildObject(GameObject root, Renderer only, bool isWeapon, TriaxisArmorySettings settings, string name, string identity)
        {
            var item = new SourceItem { Name = name, Asset = identity, AssetPath = AssetDatabase.GetAssetPath(root) };
            Transform rootT = root.transform;
            Matrix4x4 baseM = ItemSpace(rootT);

            var renderers = VisibleRenderers(rootT, only, item.Warnings);
            if (renderers.Count == 0)
            {
                item.Warnings.Add("nothing visible to send");
                return item;
            }

            var skeleton = Skeleton(rootT, renderers, isWeapon && settings.WeaponPartsAsBones && only == null);
            bool skeletal = skeleton.Count > 0;
            var boneIndex = new Dictionary<Transform, int>();
            foreach (var bone in skeleton)
            {
                boneIndex[bone.Transform] = item.Bones.Count;
                var written = new SourceBone { Name = bone.Name, Parent = bone.Parent };
                Frame(bone.Rest, written.Rotation, written.Position);
                item.Bones.Add(written);
            }

            int BoneOf(Transform t)
            {
                for (var x = t; x != null; x = x.parent)
                {
                    if (boneIndex.TryGetValue(x, out int i)) return i;
                    if (x == rootT) break;
                }
                return 0;
            }

            var groupOfMaterial = new Dictionary<Material, int>();
            foreach (var r in renderers)
            {
                Mesh mesh = MeshOf(r);
                var materials = r.sharedMaterials;
                Matrix4x4 m = baseM * r.transform.localToWorldMatrix;
                int GroupOf(int submesh)
                {
                    var material = submesh < materials.Length ? materials[submesh] : null;
                    if (material != null && groupOfMaterial.TryGetValue(material, out int known)) return known;
                    int g = GroupFor(item, material, submesh, r.name, settings);
                    if (material != null) groupOfMaterial[material] = g;
                    return g;
                }
                SourcePart part;
                if (r is SkinnedMeshRenderer smr)
                {
                    var map = new int[smr.bones.Length];
                    for (int i = 0; i < map.Length; i++)
                        map[i] = smr.bones[i] != null && boneIndex.ContainsKey(smr.bones[i]) ? boneIndex[smr.bones[i]] : BoneOf(smr.transform);
                    part = ReadPart(mesh, m, item, map, GroupOf);
                    part.RigidBone = BoneOf(smr.rootBone != null ? smr.rootBone : smr.transform);
                }
                else
                {
                    part = ReadPart(mesh, m, item, null, GroupOf);
                    part.RigidBone = skeletal ? BoneOf(r.transform) : -1;
                }
                part.Name = r.name;
                item.Parts.Add(part);
            }
            if (only == null) AddSockets(item, rootT, baseM, renderers, boneIndex);
            return item;
        }

        static string UniqueName(string name, HashSet<string> used)
        {
            // Blender keeps names up to 63 bytes: shorter, and unique, so bones and vertex groups still match
            string baseName = string.IsNullOrEmpty(name) ? "Bone" : name;
            if (System.Text.Encoding.UTF8.GetByteCount(baseName) > 56)
            {
                while (System.Text.Encoding.UTF8.GetByteCount(baseName) > 56) baseName = baseName.Substring(0, baseName.Length - 1);
            }
            string candidate = baseName;
            for (int n = 2; !used.Add(candidate); n++) candidate = baseName + "_" + n;
            return candidate;
        }

        /// <summary>Rotation (row-major 3x3, columns = axes, scale removed) and position of a Unity matrix.</summary>
        static void Frame(Matrix4x4 m, double[] rotation, double[] position)
        {
            Vector3 x = m.GetColumn(0), y = m.GetColumn(1), z = m.GetColumn(2);
            position[0] = m.m03;
            position[1] = m.m13;
            position[2] = m.m23;
            if (z.sqrMagnitude < 1e-20f || y.sqrMagnitude < 1e-20f)
            {
                rotation[0] = 1; rotation[1] = 0; rotation[2] = 0;
                rotation[3] = 0; rotation[4] = 1; rotation[5] = 0;
                rotation[6] = 0; rotation[7] = 0; rotation[8] = 1;
                return;
            }
            Quaternion q = Quaternion.LookRotation(z, y);   // a proper rotation even when the matrix mirrors
            Matrix4x4 r = Matrix4x4.Rotate(q);
            for (int row = 0; row < 3; row++)
                for (int col = 0; col < 3; col++)
                    rotation[row * 3 + col] = r[row, col];
        }

        // ------------------------------------------------------------------------------------------------------------
        // Mesh data
        // ------------------------------------------------------------------------------------------------------------
        static SourcePart ReadPart(Mesh mesh, Matrix4x4 m, SourceItem item, int[] boneMap, Func<int, int> groupOfSubmesh)
        {
            var part = new SourcePart { Mirrored = m.determinant < 0f };
            Vector3[] vertices;
            try
            {
                vertices = mesh.vertices;
            }
            catch (Exception error)
            {
                item.Warnings.Add(mesh.name + " could not be read (" + error.Message + "): turn on Read/Write in its import settings");
                return part;
            }
            if (vertices == null || vertices.Length == 0)
            {
                item.Warnings.Add(mesh.name + " has no vertices Unity lets us read: turn on Read/Write in its import settings");
                return part;
            }
            int nv = vertices.Length;
            part.Positions = new double[nv * 3];
            for (int i = 0; i < nv; i++)
            {
                Vector3 p = m.MultiplyPoint3x4(vertices[i]);
                part.Positions[i * 3] = p.x;
                part.Positions[i * 3 + 1] = p.y;
                part.Positions[i * 3 + 2] = p.z;
            }
            var normals = mesh.normals;
            if (normals != null && normals.Length == nv)
            {
                Matrix4x4 n = m.inverse.transpose;
                part.Normals = new double[nv * 3];
                for (int i = 0; i < nv; i++)
                {
                    Vector3 v = n.MultiplyVector(normals[i]).normalized;
                    part.Normals[i * 3] = v.x;
                    part.Normals[i * 3 + 1] = v.y;
                    part.Normals[i * 3 + 2] = v.z;
                }
            }
            var uv = new List<Vector2>();
            int lastChannel = -1;
            for (int k = 0; k < 8; k++)
                if (mesh.HasVertexAttribute((VertexAttribute)((int)VertexAttribute.TexCoord0 + k))) lastChannel = k;
            for (int k = 0; k <= lastChannel; k++)
            {
                if (!mesh.HasVertexAttribute((VertexAttribute)((int)VertexAttribute.TexCoord0 + k)))
                {
                    part.UVs.Add(null);
                    continue;
                }
                uv.Clear();
                mesh.GetUVs(k, uv);
                var channel = new float[nv * 2];
                for (int i = 0; i < nv && i < uv.Count; i++)
                {
                    channel[i * 2] = uv[i].x;
                    channel[i * 2 + 1] = uv[i].y;
                }
                part.UVs.Add(channel);
            }
            if (mesh.HasVertexAttribute(VertexAttribute.Color))
            {
                var colors = mesh.colors;
                if (colors != null && colors.Length == nv)
                {
                    part.Colors = new float[nv * 4];
                    for (int i = 0; i < nv; i++)
                    {
                        part.Colors[i * 4] = colors[i].r;
                        part.Colors[i * 4 + 1] = colors[i].g;
                        part.Colors[i * 4 + 2] = colors[i].b;
                        part.Colors[i * 4 + 3] = colors[i].a;
                    }
                }
            }
            for (int s = 0; s < mesh.subMeshCount; s++)
            {
                var topology = mesh.GetTopology(s);
                int corners = topology == MeshTopology.Triangles ? 3 : topology == MeshTopology.Quads ? 4 : 0;
                if (corners == 0)
                {
                    item.Warnings.Add(mesh.name + " part " + s + " is made of " + topology + ", not faces (left out)");
                    continue;
                }
                part.Submeshes.Add(new SourceSubmesh { Indices = mesh.GetIndices(s), CornersPerFace = corners, Group = groupOfSubmesh(s) });
            }
            if (boneMap != null)
            {
                var perVertex = mesh.GetBonesPerVertex();
                var weights = mesh.GetAllBoneWeights();
                if (perVertex.Length == nv && weights.Length > 0)
                {
                    part.SkinCounts = new int[nv];
                    part.SkinBones = new int[weights.Length];
                    part.SkinWeights = new float[weights.Length];
                    for (int i = 0; i < nv; i++) part.SkinCounts[i] = perVertex[i];
                    for (int i = 0; i < weights.Length; i++)
                    {
                        int b = weights[i].boneIndex;
                        part.SkinBones[i] = b >= 0 && b < boneMap.Length ? boneMap[b] : 0;
                        part.SkinWeights[i] = weights[i].weight;
                    }
                }
            }
            return part;
        }

        // ------------------------------------------------------------------------------------------------------------
        // Sockets: empty objects (no mesh below them), e.g. Muzzle, sight and grip points
        // ------------------------------------------------------------------------------------------------------------
        static void AddSockets(SourceItem item, Transform root, Matrix4x4 baseM, List<Renderer> renderers, Dictionary<Transform, int> boneIndex)
        {
            var withMesh = new HashSet<Transform>();
            foreach (var r in root.GetComponentsInChildren<Renderer>(true))
                for (var x = r.transform; x != null; x = x.parent)
                {
                    if (!withMesh.Add(x)) break;
                    if (x == root) break;
                }
            var candidates = new List<Transform>();
            foreach (var t in root.GetComponentsInChildren<Transform>(true))
            {
                if (t == root || withMesh.Contains(t) || boneIndex.ContainsKey(t)) continue;
                candidates.Add(t);
            }
            // names that look like attach points first
            candidates = candidates
                .OrderBy(t => SocketWords.Any(w => t.name.IndexOf(w, StringComparison.OrdinalIgnoreCase) >= 0) ? 0 : 1)
                .ToList();
            if (candidates.Count > MaxSockets)
            {
                item.Warnings.Add(candidates.Count + " empty objects: the first " + MaxSockets + " come as sockets");
                candidates = candidates.Take(MaxSockets).ToList();
            }
            var used = new HashSet<string>(item.Bones.Select(b => b.Name));
            foreach (var t in candidates)
            {
                var socket = new SourceSocket { Name = t.name };
                Frame(baseM * t.localToWorldMatrix, socket.Rotation, socket.Position);
                for (var x = t.parent; x != null; x = x.parent)
                {
                    if (boneIndex.TryGetValue(x, out int b))
                    {
                        socket.Bone = item.Bones[b].Name;
                        break;
                    }
                    if (x == root) break;
                }
                item.Sockets.Add(socket);
            }
        }

        // ------------------------------------------------------------------------------------------------------------
        // Materials
        // ------------------------------------------------------------------------------------------------------------
        static int GroupFor(SourceItem item, Material material, int submesh, string owner, TriaxisArmorySettings settings)
        {
            var source = material != null
                ? TriaxisArmoryMaterials.Describe(material, settings, item.Warnings)
                : new SourceMaterial { Slot = owner + " " + submesh, Name = owner + " " + submesh, Id = "" };
            item.Materials.Add(source);
            return item.Materials.Count - 1;
        }
    }
}
