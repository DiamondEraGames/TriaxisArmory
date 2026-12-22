// TriaxisArmory for Unity - Diamond Era Games
// Send to Unity: a ready prefab from what Blender's game view showed.
//
//   MyCharacter_Weapons            Weapon Aim (right mouse button aims through the sight)
//     Camera                       the hip view; its field of view is Blender's
//       Arms                       Animator, skeleton, skinned mesh; where the hip view has them
//         ... hand_r
//           AK47                   your own prefab or model, held as in Blender
//             Red Dot, Grip, ...   your own attachments
//             AK47_AimedView       a switched-off camera: the view through the sight
//
// A whole body stands at the prefab's root instead, and the camera is at its eyes.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using DiamondEraGames.TriaxisArmory.Core;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using UnityEngine.Rendering;
using UnityEngine.SceneManagement;
using Object = UnityEngine.Object;

namespace DiamondEraGames.TriaxisArmory
{
    public sealed class BuildResult
    {
        public bool Ok;
        public string Summary = "";
        public List<string> Messages = new List<string>();
        public string PrefabPath = "";
    }

    internal sealed class TriaxisArmoryBuilder
    {
        const float NearClip = 0.01f;   // arms and sights are centimetres from the eye

        readonly SendFile send;
        readonly TriaxisArmoryAssets assets;
        readonly TriaxisArmorySentMaterials materials;
        readonly List<string> messages;
        readonly Scene scene;

        Transform root, armsRoot, moving;
        Camera camera;
        TriaxisArmoryPart arms;
        MeshData skeleton;
        readonly Dictionary<string, Transform> bones = new Dictionary<string, Transform>();
        readonly List<KeyValuePair<string, AnimationClip>> armClips = new List<KeyValuePair<string, AnimationClip>>();
        Matrix4x4 hipView;

        TriaxisArmoryBuilder(SendFile send, string folder, Scene scene, List<string> messages)
        {
            this.send = send;
            this.scene = scene;
            this.messages = messages;
            assets = new TriaxisArmoryAssets(send, folder, messages);
            materials = new TriaxisArmorySentMaterials(send, folder, messages);
        }

        bool FullBody => send.Character != null && !send.FirstPerson;

        float Vertical(double horizontal) => (float)UnitySpace.VerticalFieldOfView(horizontal, send.Aspect);

        // ------------------------------------------------------------------------------------------------------------
        public static BuildResult Build(string dir)
        {
            var result = new BuildResult();
            try
            {
                Build(dir, result);
            }
            catch (Exception error) when (!(error is OutOfMemoryException))
            {
                result.Ok = false;
                result.Summary = "Unity could not build the prefab: " + error.Message;
                Debug.LogException(error);
            }
            return result;
        }

        static void Build(string dir, BuildResult result)
        {
            if (EditorApplication.isPlayingOrWillChangePlaymode) throw new InvalidOperationException("a game is playing in the editor. Stop it and send again.");
            var send = SendFile.Load(dir);
            string folder = send.Folder;
            if (folder != "Assets" && !folder.StartsWith("Assets/", StringComparison.Ordinal)) folder = "Assets/" + (folder.Length > 0 ? folder : "TriaxisArmory");
            TriaxisArmoryAssets.MakeFolder(folder);
            string name = Files.SafeName(send.Name.Length > 0 ? send.Name : "Weapons");
            string path = folder + "/" + name + ".prefab";
            for (int number = 2; AssetDatabase.LoadMainAssetAtPath(path) is Object there && !TriaxisArmoryParts.IsFromBlender(there as GameObject); number++)
            {
                path = folder + "/" + name + "_" + number + ".prefab";   // a prefab of yours has this name
            }
            name = Path.GetFileNameWithoutExtension(path);
            var stage = PrefabStageUtility.GetCurrentPrefabStage();
            if (stage != null && stage.assetPath == path && stage.scene.isDirty)
                throw new InvalidOperationException(name + " is open in Prefab Mode with changes that are not saved. Save it and send again.");
            bool update = File.Exists(path);

            var scene = EditorSceneManager.NewPreviewScene();
            GameObject contents = null;
            try
            {
                var builder = new TriaxisArmoryBuilder(send, folder + "/" + name, scene, result.Messages);
                int weapons = builder.Run(name, out int attachments);
                if (weapons == 0) throw new InvalidOperationException(result.Messages.Count > 0 ? result.Messages[0] : "none of its weapons is in this project.");
                builder.assets.Save();
                GameObject whole = builder.root.gameObject;
                if (update)
                {
                    contents = PrefabUtility.LoadPrefabContents(path);
                    SceneManager.MoveGameObjectToScene(builder.root.gameObject, contents.scene);
                    builder.MergeInto(contents.transform);
                    Object.DestroyImmediate(builder.root.gameObject);
                    whole = contents;
                }
                PrefabUtility.SaveAsPrefabAsset(whole, path, out bool saved);
                if (!saved) throw new IOException("Unity could not save " + path);
                result.Ok = true;
                result.PrefabPath = path;
                result.Summary = (update ? "Updated " : "Made ") + path + ": " + (send.Character != null ? "the character, " : "") +
                                 Count(weapons, "weapon") + ", " + Count(attachments, "attachment") + ".";
            }
            finally
            {
                if (contents != null) PrefabUtility.UnloadPrefabContents(contents);
                EditorSceneManager.ClosePreviewScene(scene);
            }
        }

        public static string Count(int number, string what) => number + " " + what + (number == 1 ? "" : "s");

        // ------------------------------------------------------------------------------------------------------------
        int Run(string name, out int attachments)
        {
            root = new GameObject(name).transform;
            SceneManager.MoveGameObjectToScene(root.gameObject, scene);
            root.SetPositionAndRotation(Vector3.zero, Quaternion.identity);
            TriaxisArmoryParts.Mark(root.gameObject, PartRole.Prefab, "");
            hipView = Rigid(FromBlender.View(send.Weapons[0].HipView));
            MakeCamera();
            if (send.Character != null) MakeArms();
            int made = 0;
            attachments = 0;
            foreach (var weapon in send.Weapons)
            {
                int count = MakeWeapon(weapon, made == 0);
                if (count < 0) continue;
                made++;
                attachments += count;
            }
            if (arms != null && armClips.Count > 0)
            {
                var controller = assets.BuildController(name, armClips);
                var animator = arms.gameObject.AddComponent<Animator>();
                animator.runtimeAnimatorController = controller;
                animator.applyRootMotion = false;
                animator.cullingMode = AnimatorCullingMode.AlwaysAnimate;
                arms.controller = controller;
            }
            if (made > 0 && (made > 1 || TriaxisArmoryParts.Find(root, PartRole.AimedView) != null))
                TriaxisArmoryMerge.SetAim(root, false, _ => true, camera, arms != null && !FullBody ? armsRoot : null, arms, false, FullBody);
            return made;
        }

        static Matrix4x4 Rigid(Matrix4x4 m) => Pose.Of(m).Rigid;

        /// <summary>At the eye's height, looking straight ahead; the arms make up for the rest. On a whole body: at its eyes.</summary>
        void MakeCamera()
        {
            var go = Child("Camera", root);
            camera = go.gameObject.AddComponent<Camera>();
            camera.fieldOfView = Vertical(send.Weapons[0].HipFov);
            camera.nearClipPlane = NearClip;
            go.gameObject.tag = "MainCamera";
            TriaxisArmoryParts.Mark(go.gameObject, PartRole.Camera, "Camera");
            if (FullBody)
            {
                var place = Pose.Of(hipView);
                go.localPosition = place.Position;
                go.localRotation = place.Rotation;
                return;
            }
            float eye = hipView.m13;
            go.localPosition = new Vector3(0f, eye > 1.2f && eye < 2.2f ? Mathf.Round(eye * 1000f) / 1000f : 1.6f, 0f);
        }

        static Transform Child(string name, Transform parent)
        {
            var t = new GameObject(name).transform;
            t.SetParent(parent, false);
            return t;
        }

        // ------------------------------------------------------------------------------------------------------------
        // The arms or the body
        // ------------------------------------------------------------------------------------------------------------
        void MakeArms()
        {
            skeleton = assets.ReadCharacter();
            string key = FullBody ? "Body" : "Arms";
            armsRoot = Child(key, FullBody ? root : camera.transform);
            if (!FullBody) Set(armsRoot, Pose.Of(hipView.inverse));
            arms = TriaxisArmoryParts.Mark(armsRoot.gameObject, PartRole.Arms, key);
            var rest = new Matrix4x4[skeleton.Bones.Count];
            var list = new Transform[rest.Length];
            for (int i = 0; i < rest.Length; i++)
            {
                var bone = skeleton.Bones[i];
                rest[i] = Rigid(FromBlender.Bone(bone.Matrix));
                list[i] = Child(bone.Name, bone.Parent >= 0 ? list[bone.Parent] : armsRoot);
                Set(list[i], Pose.Of(bone.Parent >= 0 ? rest[bone.Parent].inverse * rest[i] : rest[i]));
                bones[bone.Name] = list[i];
            }
            var mesh = assets.BuildMesh(skeleton, rest);
            string meshName = send.Character.Name.Length > 0 && !bones.ContainsKey(send.Character.Name) ? send.Character.Name : "Mesh";
            var renderer = Child(meshName, armsRoot).gameObject.AddComponent<SkinnedMeshRenderer>();
            renderer.sharedMesh = mesh;
            renderer.bones = list;
            renderer.sharedMaterials = send.Character.Materials.Select(materials.Find).ToArray();
            arms.materials = send.Character.Materials.Select(m => m.Name).ToList();
            Transform hips = FullBody && list.Length > 1 ? list[1] : list[0];
            renderer.rootBone = hips;
            var bounds = mesh.bounds;
            bounds.Expand(bounds.size.magnitude * 0.5f);   // the animation moves it
            renderer.localBounds = Around(bounds, rest[Array.IndexOf(list, hips)].inverse);
            if (!FullBody)
            {
                renderer.updateWhenOffscreen = true;   // the arms are always near the camera's edge
                renderer.shadowCastingMode = ShadowCastingMode.Off;
            }
            if (send.Weapons.Any(w => w.MovesInHand)) moving = Child(SendFile.WeaponBone, armsRoot);
            foreach (var weapon in send.Weapons)
                foreach (var animation in weapon.Animations.Where(a => a.File.Length > 0)) MakeArmClip(animation, armClips.Count == 0);
        }

        static void Set(Transform t, Pose place)
        {
            t.localPosition = place.Position;
            t.localRotation = place.Rotation;
        }

        static Bounds Around(Bounds bounds, Matrix4x4 m)
        {
            var result = new Bounds(m.MultiplyPoint3x4(bounds.center), Vector3.zero);
            for (int i = 0; i < 8; i++)
                result.Encapsulate(m.MultiplyPoint3x4(bounds.center + Vector3.Scale(bounds.extents, new Vector3((i & 1) * 2 - 1, (i >> 1 & 1) * 2 - 1, (i >> 2) * 2 - 1))));
            return result;
        }

        void MakeArmClip(SendAnimation animation, bool first)
        {
            var file = AnimFile.Read(Path.Combine(send.Dir, animation.File));
            var column = new Dictionary<string, int>();
            for (int i = 0; i < file.Bones.Count; i++) column[file.Bones[i]] = i;
            int count = skeleton.Bones.Count;
            var tracks = new List<Track>();
            for (int b = 0; b < count; b++)
                tracks.Add(new Track { Path = AnimationUtility.CalculateTransformPath(bones[skeleton.Bones[b].Name], armsRoot), Keys = new Pose[file.Frames] });
            var gun = moving != null && column.ContainsKey(SendFile.WeaponBone)
                ? new Track { Path = SendFile.WeaponBone, Keys = new Pose[file.Frames] } : null;
            var world = new Matrix4x4[count];
            for (int f = 0; f < file.Frames; f++)
            {
                for (int b = 0; b < count; b++)
                {
                    var bone = skeleton.Bones[b];
                    Matrix4x4 up = bone.Parent >= 0 ? world[bone.Parent] : Matrix4x4.identity;
                    Matrix4x4 now = column.TryGetValue(bone.Name, out int at) ? FromBlender.Bone(file.Matrix(f, at)) : up * Matrix4x4.TRS(bones[bone.Name].localPosition, bones[bone.Name].localRotation, Vector3.one);
                    var key = Pose.Of(up.inverse * now);
                    tracks[b].Keys[f] = key;
                    world[b] = up * key.Matrix;   // as Unity will have it, so that the next bone makes up for any shear
                }
                if (gun != null) gun.Keys[f] = Pose.Of(Rigid(FromBlender.Place(file.Matrix(f, column[SendFile.WeaponBone]))));
            }
            if (gun != null) tracks.Add(gun);
            armClips.Add(new KeyValuePair<string, AnimationClip>(animation.Name, assets.BuildClip(animation.Name, file.Fps, tracks, first)));
            if (!first) return;
            for (int b = 0; b < count; b++) tracks[b].Keys[0].To(bones[skeleton.Bones[b].Name]);   // the prefab stands as on Blender's screen
            if (gun != null) gun.Keys[0].To(moving);
        }

        // ------------------------------------------------------------------------------------------------------------
        // The weapons
        // ------------------------------------------------------------------------------------------------------------
        /// <summary>Its number of attachments, or -1 when it is not in this project.</summary>
        int MakeWeapon(SendWeapon weapon, bool show)
        {
            var asset = TriaxisArmoryAssets.Load(weapon.Asset);
            var made = Instance(asset, weapon.Name, out Pose own);
            if (made == null)
            {
                messages.Add(weapon.Name + (weapon.Asset.StartsWith("unity:", StringComparison.Ordinal)
                    ? " is not in this project: send it to the project it came from, or bring that model here with its .meta file."
                    : " came from Unreal, not from Unity: send it to its Unreal project."));
                return -1;
            }
            Matrix4x4 place = Rigid(FromBlender.Place(weapon.Matrix));   // in the character's space
            Vector3 size = Turned(weapon.Scale);
            Transform t = made.transform;
            Matrix4x4 local;
            Transform parent;
            if (arms != null)
            {
                bones.TryGetValue(weapon.Hand, out parent);
                if (weapon.MovesInHand && moving != null)
                {
                    parent = moving;
                    local = Matrix4x4.identity;
                }
                else if (parent != null && weapon.HandMatrix != null)
                {
                    // rel = hand^-1 W in Blender: M rel C here, which is Bone(hand)^-1 Place(W)
                    local = FromBlender.Bone(Identity).inverse * FromBlender.Place(weapon.HandMatrix);
                }
                else
                {
                    parent = armsRoot;
                    local = place;
                }
            }
            else
            {
                parent = camera.transform;
                local = Rigid(FromBlender.View(weapon.HipView)).inverse * place;
            }
            t.SetParent(parent, false);
            var pose = Pose.Of(local);
            pose.Scale = Vector3.Scale(own.Scale, Along(own.Rotation, size));
            pose.Rotation *= own.Rotation;
            pose.To(t);

            var part = TriaxisArmoryParts.Mark(made, PartRole.Weapon, weapon.Asset, weapon.Asset);
            Quaternion back = Quaternion.Inverse(own.Rotation);   // from the item's space to the object's own
            part.grip = Divided(back * Position(FromBlender.Place(PointMatrix(weapon.Grip))), own.Scale);
            part.forward = back * FromBlender.Direction(weapon.Forward);
            part.up = back * FromBlender.Direction(weapon.Up);
            var armPlace = Pose.Of(Rigid(FromBlender.View(weapon.HipView)).inverse);
            part.armsPosition = armPlace.Position;
            part.armsRotation = armPlace.Rotation;
            part.animationState = weapon.Animations.Where(a => a.File.Length > 0).Select(a => a.Name).FirstOrDefault() ?? "";
            HoldBodies(made);
            MakeWeaponClips(weapon, asset as GameObject, part);

            // Everything on the weapon is placed in the item's space, as if its root had no rotation and scale of its own.
            Matrix4x4 space = Matrix4x4.TRS(t.position, t.rotation * back, size);
            var numbers = new Dictionary<string, int>();
            int attachments = 0;
            foreach (var attachment in weapon.Attachments)
            {
                numbers.TryGetValue(attachment.Asset, out int number);
                numbers[attachment.Asset] = ++number;
                var on = Instance(TriaxisArmoryAssets.Load(attachment.Asset), number > 1 ? attachment.Name + "_" + number : attachment.Name, out Pose its);
                if (on == null)
                {
                    messages.Add(attachment.Name + " is not in this project, so it is not on " + weapon.Name + ".");
                    continue;
                }
                var at = Pose.Of(space * FromBlender.Place(attachment.Matrix));
                on.transform.SetPositionAndRotation(at.Position, at.Rotation * its.Rotation);
                on.transform.localScale = Vector3.Scale(its.Scale, Along(its.Rotation, at.Scale));
                on.transform.SetParent(t, true);
                TriaxisArmoryParts.Mark(on, PartRole.Attachment, weapon.Asset + "/" + attachment.Asset + (number > 1 ? "#" + number : ""), attachment.Asset);
                HoldBodies(on);
                attachments++;
            }
            if (weapon.AimedView != null)
            {
                var view = new GameObject(weapon.Name + "_AimedView").transform;
                SceneManager.MoveGameObjectToScene(view.gameObject, scene);
                Matrix4x4 inWeapon = place.inverse * Rigid(FromBlender.View(weapon.AimedView));
                var at = Pose.Of(Matrix4x4.TRS(t.position, t.rotation * back, Vector3.one) * inWeapon);
                view.SetPositionAndRotation(at.Position, at.Rotation);
                view.SetParent(t, true);
                var aimed = view.gameObject.AddComponent<Camera>();
                aimed.enabled = false;   // it marks the aimed view, it never draws
                aimed.fieldOfView = Vertical(weapon.AimedFov);
                aimed.nearClipPlane = NearClip;
                TriaxisArmoryParts.Mark(view.gameObject, PartRole.AimedView, weapon.Asset + "/AimedView");
            }
            else
            {
                messages.Add(weapon.Name + " has no sight to aim through, so it only has its hip view.");
            }
            if (!FullBody) TriaxisArmoryMerge.Shadows(t, false);
            made.SetActive(show);
            return attachments;
        }

        static readonly double[] Identity = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };

        static double[] PointMatrix(double[] p) => new[] { 1, 0, 0, p[0], 0, 1, 0, p[1], 0, 0, 1, p[2], 0, 0, 0, 1 };

        static Vector3 Position(Matrix4x4 m) => m.GetColumn(3);

        /// <summary>A Blender scale (x, y, z) along Unity's axes.</summary>
        static Vector3 Turned(double[] scale) => new Vector3((float)scale[0], (float)scale[2], (float)scale[1]);

        /// <summary>A scale of the item, along the axes of an object that is turned this way in it.</summary>
        static Vector3 Along(Quaternion turn, Vector3 scale)
        {
            float On(Vector3 axis)
            {
                Vector3 v = turn * axis;
                return Vector3.Dot(Vector3.Scale(v, scale), v);
            }
            return new Vector3(On(Vector3.right), On(Vector3.up), On(Vector3.forward));
        }

        static Vector3 Divided(Vector3 a, Vector3 b) => new Vector3(a.x / (b.x == 0f ? 1f : b.x), a.y / (b.y == 0f ? 1f : b.y), a.z / (b.z == 0f ? 1f : b.z));

        /// <summary>The project's own prefab or model (still connected to it), or an object for a single mesh of one.
        /// own: the rotation and scale its root has by itself.</summary>
        GameObject Instance(Object asset, string name, out Pose own)
        {
            own = Pose.Identity;
            Pose Own(GameObject o) => new Pose { Rotation = TriaxisArmoryExtract.OwnTurn(o.transform), Scale = o.transform.localScale };
            GameObject made = null;
            if (asset is GameObject source)
            {
                own = Own(source);
                made = AssetDatabase.IsMainAsset(source) ? (GameObject)PrefabUtility.InstantiatePrefab(source, scene) : Object.Instantiate(source);
            }
            else if (asset is Mesh mesh)
            {
                var model = AssetDatabase.LoadMainAssetAtPath(AssetDatabase.GetAssetPath(mesh)) as GameObject;
                var shown = model != null ? model.GetComponentsInChildren<Renderer>(true).FirstOrDefault(r => TriaxisArmoryExtract.MeshOf(r) == mesh) : null;
                if (shown is SkinnedMeshRenderer)   // it needs its bones: the whole model, with the other meshes switched off
                {
                    own = Own(model);
                    made = (GameObject)PrefabUtility.InstantiatePrefab(model, scene);
                    foreach (var renderer in made.GetComponentsInChildren<Renderer>(true))
                        if (TriaxisArmoryExtract.MeshOf(renderer) != mesh) renderer.enabled = false;
                }
                else
                {
                    made = new GameObject(name);
                    var body = Child(mesh.name, made.transform);
                    if (shown != null) Pose.Of(TriaxisArmoryExtract.ItemSpace(model.transform) * shown.transform.localToWorldMatrix).To(body);
                    body.gameObject.AddComponent<MeshFilter>().sharedMesh = mesh;
                    body.gameObject.AddComponent<MeshRenderer>().sharedMaterials = shown != null
                        ? shown.sharedMaterials
                        : new[] { AssetDatabase.GetBuiltinExtraResource<Material>("Default-Material.mat") };
                }
            }
            if (made == null) return null;
            if (made.scene != scene) SceneManager.MoveGameObjectToScene(made, scene);
            made.name = name;
            return made;
        }

        /// <summary>A weapon prefab made to be picked up falls: in the hand it must not.</summary>
        void HoldBodies(GameObject made)
        {
            foreach (var body in made.GetComponentsInChildren<Rigidbody>(true))
            {
                if (body.isKinematic) continue;
                body.isKinematic = true;
                messages.Add(made.name + " has a Rigidbody (" + body.name + "). It is kinematic in this prefab, or it would fall out of the hand.");
            }
        }

        /// <summary>The weapon's own animation: its slide, bolt, magazine.</summary>
        void MakeWeaponClips(SendWeapon weapon, GameObject model, TriaxisArmoryPart part)
        {
            var clips = new List<KeyValuePair<string, AnimationClip>>();
            foreach (var animation in weapon.Animations.Where(a => a.WeaponFile.Length > 0))
            {
                var file = AnimFile.Read(Path.Combine(send.Dir, animation.WeaponFile));
                var parts = model != null ? BonesFor(model, file.Bones) : null;
                if (parts == null)
                {
                    messages.Add(weapon.Name + " has other parts than when it went to Blender: its own animation (" + animation.Name + ") was left out. Export it to Blender again.");
                    continue;
                }
                var tracks = WeaponTracks(model.transform, parts, file);
                if (tracks.Count > 0)
                    clips.Add(new KeyValuePair<string, AnimationClip>(animation.Name, assets.BuildClip(animation.Name + "_Weapon", file.Fps, tracks, clips.Count == 0)));
            }
            if (clips.Count == 0) return;
            var controller = assets.BuildController(weapon.Name + "_Weapon", clips);
            var animator = part.GetComponent<Animator>();
            if (animator == null) animator = part.gameObject.AddComponent<Animator>();
            else if (animator.runtimeAnimatorController != null)
                messages.Add(weapon.Name + " plays its animation from Blender here, in place of its own Animator Controller " + animator.runtimeAnimatorController.name + ".");
            animator.runtimeAnimatorController = controller;
            animator.applyRootMotion = false;
            animator.cullingMode = AnimatorCullingMode.AlwaysAnimate;
            part.controller = controller;
        }

        /// <summary>The model's objects behind the names Blender has for its bones (with or without its parts as bones).</summary>
        static List<TriaxisArmoryExtract.ModelBone> BonesFor(GameObject model, List<string> names)
        {
            var renderers = TriaxisArmoryExtract.VisibleRenderers(model.transform, null, null);
            foreach (bool partsAsBones in new[] { true, false })
            {
                var found = TriaxisArmoryExtract.Skeleton(model.transform, renderers, partsAsBones);
                if (found.Count > 0 && names.All(n => found.Exists(b => b.Name == n))) return found;
            }
            return null;
        }

        static List<Track> WeaponTracks(Transform model, List<TriaxisArmoryExtract.ModelBone> parts, AnimFile file)
        {
            var column = new Dictionary<string, int>();
            for (int i = 0; i < file.Bones.Count; i++) column[file.Bones[i]] = i;
            var restBone = parts.Select(p => Rigid(p.Rest)).ToArray();
            var world = new Matrix4x4[parts.Count];
            var tracks = parts.Select(p => new Track { Path = AnimationUtility.CalculateTransformPath(p.Transform, model), Keys = new Pose[file.Frames] }).ToArray();
            for (int f = 0; f < file.Frames; f++)
                for (int b = 0; b < parts.Count; b++)
                {
                    // Each part moves by as much as its bone moved from its rest; its scale and its own axes stay.
                    Matrix4x4 now = b > 0 && column.TryGetValue(parts[b].Name, out int at)
                        ? Rigid(FromBlender.Bone(file.Matrix(f, at))) * restBone[b].inverse * parts[b].Rest
                        : parts[b].Rest;   // the root is the weapon itself: the hand holds it
                    if (b == 0)
                    {
                        world[b] = now;
                        continue;
                    }
                    var key = Pose.Of(world[parts[b].Parent].inverse * now);
                    key.Scale = parts[b].Transform.localScale;
                    tracks[b].Keys[f] = key;
                    world[b] = world[parts[b].Parent] * key.Matrix;
                }
            var moving = new List<Track>();
            for (int b = 1; b < parts.Count; b++)
            {
                var rest = Pose.Of(parts[b].Transform);
                if (tracks[b].Keys.Any(k => (k.Position - rest.Position).magnitude * parts[b].Transform.parent.lossyScale.magnitude > 1e-5f || Quaternion.Dot(k.Rotation, rest.Rotation) is float d && Mathf.Abs(d) < 0.9999995f))
                    moving.Add(tracks[b]);
            }
            return moving;
        }

        // ------------------------------------------------------------------------------------------------------------
        // Sending again
        // ------------------------------------------------------------------------------------------------------------
        void MergeInto(Transform target)
        {
            var merge = new TriaxisArmoryMerge(root, target, false, messages);
            TriaxisArmoryParts.Mark(target.gameObject, PartRole.Prefab, "");
            var view = merge.PutCamera();
            TriaxisArmoryPart there = null;
            if (arms != null)
            {
                Transform parent = FullBody ? target : view.transform;
                Matrix4x4 inParent = (FullBody ? root : camera.transform).worldToLocalMatrix * armsRoot.localToWorldMatrix;
                there = merge.PutArms(arms, parent, Pose.Of(parent.localToWorldMatrix * inParent));
            }
            foreach (var weapon in merge.FreshWeapons.ToList())
                merge.PutWeapon(weapon, merge.ParentOf(weapon), merge.PlaceOf(weapon), true, !FullBody);
            merge.RemoveOthers(_ => true);
            if (root.GetComponent<WeaponAim>() != null) merge.PutAim(view, there != null && !FullBody ? there.transform : null, there, false, FullBody);
        }
    }
}
