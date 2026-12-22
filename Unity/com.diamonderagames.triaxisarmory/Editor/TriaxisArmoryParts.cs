// TriaxisArmory for Unity - Diamond Era Games
// The objects that came from Blender, found again by their marker, and the merge that puts new ones into a prefab or a
// character that already has some: the same objects are updated where they are, so your own objects, scripts and references
// on them stay.

using System;
using System.Collections.Generic;
using System.Linq;
using UnityEditor;
using UnityEngine;
using UnityEngine.Rendering;
using Object = UnityEngine.Object;

namespace DiamondEraGames.TriaxisArmory
{
    internal static class TriaxisArmoryParts
    {
        public static TriaxisArmoryPart Mark(GameObject go, PartRole role, string key, string asset = "")
        {
            var part = go.GetComponent<TriaxisArmoryPart>();
            if (part == null) part = go.AddComponent<TriaxisArmoryPart>();
            part.role = role;
            part.key = key;
            part.asset = asset;
            return part;
        }

        /// <summary>The parts of this object, parents first. Those of another prefab from Blender inside it are its own.</summary>
        public static List<TriaxisArmoryPart> Of(Transform root)
        {
            var result = new List<TriaxisArmoryPart>();
            foreach (var part in root.GetComponentsInChildren<TriaxisArmoryPart>(true))
            {
                bool other = false;
                for (var t = part.transform; t != null && t != root && !other; t = t.parent)
                {
                    var up = t.GetComponent<TriaxisArmoryPart>();
                    other = up != null && (up.role == PartRole.Prefab || up.role == PartRole.Character);
                }
                if (!other) result.Add(part);
            }
            return result;
        }

        public static TriaxisArmoryPart Find(Transform root, PartRole role, string key = null) =>
            Of(root).Find(p => p.role == role && (key == null || p.key == key));

        /// <summary>The meshes of the arms or body themselves, not of the weapons they hold.</summary>
        public static List<SkinnedMeshRenderer> MeshesOf(TriaxisArmoryPart arms) =>
            arms.GetComponentsInChildren<SkinnedMeshRenderer>(true).Where(r => r.GetComponentInParent<TriaxisArmoryPart>(true) == arms).ToList();

        /// <summary>A prefab that Send to Unity made.</summary>
        public static bool IsFromBlender(GameObject go)
        {
            var part = go != null ? go.GetComponent<TriaxisArmoryPart>() : null;
            return part != null && part.role == PartRole.Prefab;
        }

        public static bool HasWeapons(GameObject go) => go != null && Of(go.transform).Exists(p => p.role == PartRole.Weapon);

        /// <summary>Names of what the user put on an object from Blender: objects and scripts of their own.</summary>
        public static List<string> UsersThings(Transform root)
        {
            var result = new List<string>();
            void Walk(Transform t)
            {
                foreach (var component in t.GetComponents<Component>())
                {
                    if (component == null || component is Transform || component is TriaxisArmoryPart || component is Animator) continue;
                    bool ours = PrefabUtility.IsPartOfPrefabInstance(component) && !PrefabUtility.IsAddedComponentOverride(component);
                    var part = t.GetComponent<TriaxisArmoryPart>();
                    ours |= component is Renderer || component is MeshFilter || component is WeaponAim || component is Camera && part != null;
                    if (!ours) result.Add(component.GetType().Name + " on " + t.name);
                }
                foreach (Transform child in t) Walk(child);
            }
            Walk(root);
            return result;
        }
    }

    /// <summary>Puts the objects of a fresh prefab from Blender (in the same scene, not a prefab instance) into a target.</summary>
    internal sealed class TriaxisArmoryMerge
    {
        sealed class Loose
        {
            public TriaxisArmoryPart Part;
            public Transform Parent;
            public Pose Place;
        }

        readonly Transform fresh, target;
        readonly bool undo;
        readonly List<string> messages;
        readonly Dictionary<Transform, Transform> map = new Dictionary<Transform, Transform>();
        readonly HashSet<TriaxisArmoryPart> put = new HashSet<TriaxisArmoryPart>();
        readonly List<Loose> loose = new List<Loose>();

        public int NumWeapons { get; private set; }
        public int NumAttachments { get; private set; }

        public TriaxisArmoryMerge(Transform fresh, Transform target, bool undo, List<string> messages)
        {
            this.fresh = fresh;
            this.target = target;
            this.undo = undo;
            this.messages = messages;
            // The weapons come off the arms, so that the arms can be matched bone by bone.
            foreach (var part in TriaxisArmoryParts.Of(fresh).Where(p => p.role == PartRole.Weapon))
                loose.Add(new Loose { Part = part, Parent = part.transform.parent, Place = Pose.Of(part.transform) });
            foreach (var weapon in loose) weapon.Part.transform.SetParent(fresh, true);
        }

        public IEnumerable<TriaxisArmoryPart> FreshWeapons => loose.Select(w => w.Part);

        /// <summary>The fresh object, or the one of the target that took its place.</summary>
        public Transform Now(Transform one) => one != null && map.TryGetValue(one, out var there) ? there : one;

        /// <summary>The weapon's place in the world now, on the arms it came with.</summary>
        public Pose PlaceOf(TriaxisArmoryPart weapon)
        {
            var entry = loose.Find(w => w.Part == weapon);
            Transform parent = Now(entry.Parent);
            return Pose.Of(parent.localToWorldMatrix * entry.Place.Matrix);
        }

        public Transform ParentOf(TriaxisArmoryPart weapon) => Now(loose.Find(w => w.Part == weapon).Parent);

        // ------------------------------------------------------------------------------------------------------------
        void Record(Object o)
        {
            if (undo) Undo.RegisterCompleteObjectUndo(o, "TriaxisArmory");
        }

        void MoveIn(Transform t, Transform parent)
        {
            t.SetParent(parent, true);
            if (undo) Undo.RegisterCreatedObjectUndo(t.gameObject, "TriaxisArmory");
        }

        /// <summary>Under parent, at this place in the world. What you put in between (a sway pivot) stays in between.</summary>
        void Place(Transform t, Transform parent, Pose world)
        {
            if (t.parent == null || t.parent != parent && !t.parent.IsChildOf(parent))
            {
                if (undo) Undo.SetTransformParent(t, parent, "TriaxisArmory");
                else t.SetParent(parent, true);
            }
            Record(t);
            t.SetPositionAndRotation(world.Position, world.Rotation);
            Vector3 up = t.parent != null ? t.parent.lossyScale : Vector3.one;
            t.localScale = new Vector3(world.Scale.x / Safe(up.x), world.Scale.y / Safe(up.y), world.Scale.z / Safe(up.z));
        }

        static float Safe(float scale) => Mathf.Abs(scale) < 1e-8f ? 1f : scale;

        public void Destroy(Object o)
        {
            if (undo) Undo.DestroyObjectImmediate(o);
            else Object.DestroyImmediate(o);
        }

        static void CopyData(TriaxisArmoryPart from, TriaxisArmoryPart to)
        {
            to.asset = from.asset;
            to.animationState = from.animationState;
            to.armsPosition = from.armsPosition;
            to.armsRotation = from.armsRotation;
            to.grip = from.grip;
            to.forward = from.forward;
            to.up = from.up;
        }

        // ------------------------------------------------------------------------------------------------------------
        /// <summary>The camera of a prefab from Blender (your character keeps its own).</summary>
        public Camera PutCamera()
        {
            var part = TriaxisArmoryParts.Find(fresh, PartRole.Camera);
            var old = TriaxisArmoryParts.Find(target, PartRole.Camera);
            var camera = part.GetComponent<Camera>();
            Matrix4x4 place = target.localToWorldMatrix * fresh.worldToLocalMatrix * part.transform.localToWorldMatrix;
            if (old == null || old.GetComponent<Camera>() == null)
            {
                MoveIn(part.transform, target);
                old = part;
            }
            else
            {
                map[part.transform] = old.transform;
                var there = old.GetComponent<Camera>();
                Record(there);
                there.fieldOfView = camera.fieldOfView;
                camera = there;
            }
            Place(old.transform, target, Pose.Of(place));
            put.Add(old);
            return camera;
        }

        /// <summary>The arms or the body, at a place in the world.</summary>
        public TriaxisArmoryPart PutArms(TriaxisArmoryPart arms, Transform parent, Pose world)
        {
            var old = TriaxisArmoryParts.Find(target, PartRole.Arms, arms.key);
            if (old == null)
            {
                MoveIn(arms.transform, parent);
                Place(arms.transform, parent, world);
                put.Add(arms);
                return arms;
            }
            Place(old.transform, parent, world);
            var bonesBefore = TriaxisArmoryParts.MeshesOf(old).SelectMany(r => r.bones).Where(b => b != null).Distinct().ToList();
            var renderers = TriaxisArmoryParts.MeshesOf(arms);
            var animator = arms.GetComponent<Animator>();
            Match(arms.transform, old.transform);
            foreach (var renderer in renderers)
            {
                Transform[] bones = renderer.bones.Select(Now).ToArray();
                Transform root = Now(renderer.rootBone);
                var there = renderer;
                if (map.TryGetValue(renderer.transform, out var place))
                {
                    there = place.GetComponent<SkinnedMeshRenderer>();
                    if (there == null) there = undo ? Undo.AddComponent<SkinnedMeshRenderer>(place.gameObject) : place.gameObject.AddComponent<SkinnedMeshRenderer>();
                    Record(there);
                    there.sharedMesh = renderer.sharedMesh;
                    there.sharedMaterials = Materials(there.sharedMaterials, old.materials, renderer.sharedMaterials, arms.materials);
                    there.localBounds = renderer.localBounds;
                }
                there.bones = bones;
                there.rootBone = root;
            }
            var kept = new HashSet<Transform>(map.Values);
            foreach (var bone in bonesBefore.OrderByDescending(Depth))
                if (bone != null && !kept.Contains(bone) && bone.childCount == 0 && bone.GetComponents<Component>().Length == 1) Destroy(bone.gameObject);
            PutAnimator(animator, arms, old);
            CopyData(arms, old);
            old.materials = arms.materials;
            put.Add(old);
            return old;
        }

        static int Depth(Transform t)
        {
            int depth = 0;
            for (; t.parent != null; t = t.parent) depth++;
            return depth;
        }

        /// <summary>A material you put on by hand stays while Blender sends the same one for its slot.</summary>
        static Material[] Materials(Material[] there, List<string> thereSent, Material[] now, List<string> nowSent)
        {
            var result = (Material[])now.Clone();
            for (int i = 0; i < result.Length; i++)
                if (i < there.Length && there[i] != null && i < thereSent.Count && i < nowSent.Count && thereSent[i] == nowSent[i]) result[i] = there[i];
            return result;
        }

        /// <summary>Walks two skeletons by the names of their objects: the target's take the fresh places, missing ones move in.</summary>
        void Match(Transform from, Transform to)
        {
            map[from] = to;
            foreach (var child in from.Cast<Transform>().ToList())
            {
                Transform there = to.Cast<Transform>().FirstOrDefault(t => t.name == child.name && t.GetComponent<TriaxisArmoryPart>() == null && !map.ContainsValue(t));
                if (there == null)
                {
                    var place = Pose.Of(child);
                    MoveIn(child, to);
                    place.To(child);
                    foreach (var moved in child.GetComponentsInChildren<Transform>(true)) map[moved] = moved;
                    continue;
                }
                Record(there);
                Pose.Of(child).To(there);
                Match(child, there);
            }
        }

        /// <summary>Its controller, unless you gave it one of your own.</summary>
        void PutAnimator(Animator from, TriaxisArmoryPart fromPart, TriaxisArmoryPart to)
        {
            if (from == null || from.runtimeAnimatorController == null) return;
            var there = to.GetComponent<Animator>();
            if (there == null) there = undo ? Undo.AddComponent<Animator>(to.gameObject) : to.gameObject.AddComponent<Animator>();
            Record(there);
            if (there.runtimeAnimatorController == null || there.runtimeAnimatorController == to.controller || fromPart.controller == null)
            {
                there.runtimeAnimatorController = from.runtimeAnimatorController;
                there.applyRootMotion = false;
                there.cullingMode = from.cullingMode;
            }
            else if (there.runtimeAnimatorController != from.runtimeAnimatorController)
            {
                messages.Add(to.name + " keeps your Animator Controller " + there.runtimeAnimatorController.name + ". The one from Blender is " + from.runtimeAnimatorController.name + ".");
            }
            Record(to);
            to.controller = fromPart.controller;
        }

        /// <summary>A weapon with everything that hangs on it, at a place in the world.</summary>
        public TriaxisArmoryPart PutWeapon(TriaxisArmoryPart weapon, Transform parent, Pose world, bool withAim, bool firstPerson)
        {
            var old = TriaxisArmoryParts.Find(target, PartRole.Weapon, weapon.key);
            var children = weapon.GetComponentsInChildren<TriaxisArmoryPart>(true).Where(p => p != weapon).ToList();
            if (!withAim)
                foreach (var view in children.Where(p => p.role == PartRole.AimedView).ToList())
                {
                    children.Remove(view);
                    Object.DestroyImmediate(view.gameObject);
                }
            ++NumWeapons;
            NumAttachments += children.Count(p => p.role == PartRole.Attachment);
            if (old == null)
            {
                MoveIn(weapon.transform, parent);
                Place(weapon.transform, parent, world);
                Shadows(weapon.transform, !firstPerson);
                put.Add(weapon);
                foreach (var child in children) put.Add(child);
                return weapon;
            }
            map[weapon.transform] = old.transform;
            Place(old.transform, parent, world);
            Record(old.gameObject);
            old.gameObject.SetActive(weapon.gameObject.activeSelf);
            Record(old);
            CopyData(weapon, old);
            PutAnimator(weapon.GetComponent<Animator>(), weapon, old);
            var there = old.GetComponentsInChildren<TriaxisArmoryPart>(true).ToList();
            // What you hung on the weapon in the prefab from Blender (a light, an effect) comes along too.
            foreach (var extra in weapon.transform.Cast<Transform>().ToList())
            {
                bool own = extra.GetComponent<TriaxisArmoryPart>() == null &&
                           (!PrefabUtility.IsPartOfPrefabInstance(extra.gameObject) || PrefabUtility.IsAddedGameObjectOverride(extra.gameObject));
                if (own && old.transform.Find(extra.name) == null) MoveOn(extra, old.transform);
            }
            foreach (var child in children)
            {
                var same = there.Find(p => p != null && p.role == child.role && p.key == child.key);
                if (same == null)
                {
                    MoveOn(child.transform, old.transform);
                    put.Add(child);
                    continue;
                }
                Place(same.transform, old.transform, Pose.Of(old.transform.localToWorldMatrix * weapon.transform.worldToLocalMatrix * child.transform.localToWorldMatrix));
                Record(same);
                CopyData(child, same);
                var view = same.GetComponent<Camera>();
                if (view != null && child.GetComponent<Camera>() != null)
                {
                    Record(view);
                    view.fieldOfView = child.GetComponent<Camera>().fieldOfView;
                }
                put.Add(same);
            }
            put.Add(old);
            return old;
        }

        /// <summary>Arms that only the player sees throw no shadow, and neither does what they hold.</summary>
        public static void Shadows(Transform weapon, bool on)
        {
            foreach (var renderer in weapon.GetComponentsInChildren<Renderer>(true))
            {
                var source = PrefabUtility.GetCorrespondingObjectFromSource(renderer);
                renderer.shadowCastingMode = !on ? ShadowCastingMode.Off : source != null ? source.shadowCastingMode : ShadowCastingMode.On;
            }
        }

        void MoveOn(Transform t, Transform parent)
        {
            var place = Pose.Of(t);
            MoveIn(t, parent);
            place.To(t);
        }

        /// <summary>Takes out what came from Blender before and does not any more. A weapon you put things on only hides.</summary>
        public void RemoveOthers(Func<TriaxisArmoryPart, bool> which)
        {
            foreach (var part in TriaxisArmoryParts.Of(target))
            {
                if (part == null || put.Contains(part) || part.transform == target || !which(part)) continue;
                if (part.role == PartRole.Weapon)
                {
                    var yours = TriaxisArmoryParts.UsersThings(part.transform);
                    if (yours.Count > 0)
                    {
                        Record(part.gameObject);
                        part.gameObject.SetActive(false);
                        messages.Add(part.name + " did not come this time. It is hidden, not deleted, because you added to it: " + string.Join(", ", yours.Take(4)) + ".");
                        continue;
                    }
                }
                Destroy(part.gameObject);
            }
        }

        /// <summary>Weapons of earlier times step back: the new one shows.</summary>
        public void HideOthers()
        {
            foreach (var part in TriaxisArmoryParts.Of(target))
                if (part.role == PartRole.Weapon && !put.Contains(part))
                {
                    Record(part.gameObject);
                    part.gameObject.SetActive(false);
                }
        }

        // ------------------------------------------------------------------------------------------------------------
        public WeaponAim PutAim(Camera view, Transform moved, TriaxisArmoryPart arms, bool zoomOnly, bool moveCamera) =>
            SetAim(target, undo, put.Contains, view, moved, arms, zoomOnly, moveCamera);

        /// <summary>The Weapon Aim component for the weapons in the target now. Its key, its times and your own weapons in its
        /// list stay. moved: what aiming moves (null: the weapon itself, or the camera).</summary>
        public static WeaponAim SetAim(Transform target, bool undo, Func<TriaxisArmoryPart, bool> isNew, Camera view, Transform moved,
            TriaxisArmoryPart arms, bool zoomOnly, bool moveCamera)
        {
            var aim = target.GetComponent<WeaponAim>();
            if (aim == null) aim = undo ? Undo.AddComponent<WeaponAim>(target.gameObject) : target.gameObject.AddComponent<WeaponAim>();
            if (undo) Undo.RegisterCompleteObjectUndo(aim, "TriaxisArmory");
            aim.view = view;
            aim.arms = moved;
            aim.zoomOnly = zoomOnly;
            aim.moveCamera = moveCamera;
            aim.armsAnimator = arms != null ? arms.GetComponent<Animator>() : null;
            aim.weapons.RemoveAll(w => w == null || w.weapon == null);
            foreach (var part in TriaxisArmoryParts.Of(target).Where(p => p.role == PartRole.Weapon))
            {
                var entry = aim.weapons.Find(w => w.weapon == part.gameObject);
                if (entry == null) aim.weapons.Add(entry = new WeaponAim.Weapon { weapon = part.gameObject });
                else if (!isNew(part)) continue;
                var sight = part.GetComponentsInChildren<TriaxisArmoryPart>(true).FirstOrDefault(p => p.role == PartRole.AimedView);
                entry.aimedView = sight != null ? sight.GetComponent<Camera>() : null;
                bool onArms = arms != null && part.transform.IsChildOf(arms.transform);
                entry.animation = onArms ? part.animationState : "";
                entry.controller = onArms ? arms.controller : null;
                entry.placesArms = onArms && moved == arms.transform && moved.IsChildOf(view.transform);
                if (!entry.placesArms) continue;
                var place = Pose.Of(moved.parent.worldToLocalMatrix * view.transform.localToWorldMatrix * Matrix4x4.TRS(part.armsPosition, part.armsRotation, Vector3.one));
                entry.armsPosition = place.Position;
                entry.armsRotation = place.Rotation;
            }
            return aim;
        }
    }
}
