// TriaxisArmory for Unity - Diamond Era Games
// Add to Character: brings the arms, weapons, attachments and aiming of a prefab that Send to Unity made into any existing
// character, a prefab or an object in the scene. It only adds objects and the Weapon Aim component (and hides the
// character's own arms when asked): your scripts, input and animations stay as they are. Again updates what it added, and
// Remove() takes everything out and puts back what it changed.

using System;
using System.Collections.Generic;
using System.Linq;
using DiamondEraGames.TriaxisArmory.Core;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using UnityEngine.Rendering;
using Object = UnityEngine.Object;

namespace DiamondEraGames.TriaxisArmory
{
    public enum HolderKind
    {
        /// <summary>The arms from Blender, with their animation, on the character's camera.</summary>
        Arms,
        /// <summary>The character's own hand.</summary>
        Hand,
        /// <summary>The camera itself: weapons without hands.</summary>
        Camera,
    }

    /// <summary>What holds the weapons in the character that gets them.</summary>
    internal sealed class Holder
    {
        public HolderKind Kind;
        public Transform Hand;
        /// <summary>The object whose skeleton it is.</summary>
        public Transform Body;
        public bool FirstPerson;

        public string Label => Kind == HolderKind.Arms ? "The arms from Blender, with their animation"
            : Kind == HolderKind.Camera ? "No hands: straight on the camera"
            : Body.name + ": its " + Hand.name;

        public bool Same(Holder other) => other != null && Kind == other.Kind && Hand == other.Hand;
    }

    internal sealed class TransferPlan
    {
        /// <summary>Empty when it can be done, else why not.</summary>
        public string Problem = "";
        public GameObject Source, Target;
        // What there is to pick from.
        public List<Holder> Holders = new List<Holder>();
        public List<Camera> Cameras = new List<Camera>();
        /// <summary>The character's own arms, or its body when the player sees it: what can be hidden.</summary>
        public List<Renderer> CanHide = new List<Renderer>();
        // What is picked.
        public Holder Holder;
        public Camera Camera;
        public bool Hide, Aim, FieldOfView;

        public string HideName => string.Join(", ", CanHide.Take(3).Select(r => r.name)) + (CanHide.Count > 3 ? ", ..." : "");
    }

    internal static class TriaxisArmoryTransfer
    {
        const string UndoName = "TriaxisArmory: Add Weapons";
        const float NearClip = 0.01f;

        /// <summary>The camera is at the character's eyes, not behind it.</summary>
        static bool IsAtTheEyes(Camera camera, Transform root)
        {
            Vector3 at = root.InverseTransformPoint(camera.transform.position);
            return new Vector2(at.x, at.z).magnitude < 0.6f;
        }

        static bool IsOwn(Transform t, Transform root)
        {
            for (; t != null && t != root; t = t.parent)
                if (t.GetComponent<TriaxisArmoryPart>() != null) return false;
            return true;
        }

        /// <summary>What fits the two best. camera: the one the user picked, or null.</summary>
        public static TransferPlan Plan(GameObject source, GameObject target, Camera camera = null)
        {
            var plan = new TransferPlan { Source = source, Target = target };
            plan.Problem = ProblemOf(source, target);
            if (plan.Problem.Length > 0) return plan;
            Transform root = target.transform;
            var from = TriaxisArmoryParts.Of(source.transform);
            bool sourceArms = from.Exists(p => p.role == PartRole.Arms && p.key == "Arms");

            foreach (var one in target.GetComponentsInChildren<Camera>(true))
                if (IsOwn(one.transform, root) && one.targetTexture == null) plan.Cameras.Add(one);
            plan.Camera = plan.Cameras.Contains(camera) ? camera
                : plan.Cameras.Find(c => c.enabled && IsAtTheEyes(c, root)) ?? plan.Cameras.Find(c => IsAtTheEyes(c, root)) ?? plan.Cameras.FirstOrDefault();
            bool eyes = plan.Camera != null && IsAtTheEyes(plan.Camera, root);

            // Its hands: one holder per skeleton.
            foreach (var renderer in target.GetComponentsInChildren<SkinnedMeshRenderer>(true))
            {
                if (!IsOwn(renderer.transform, root) || renderer.sharedMesh == null) continue;
                var animator = renderer.GetComponentInParent<Animator>(true);
                var hand = TriaxisArmoryHand.Find(animator, renderer.bones);
                if (hand == null || plan.Holders.Exists(h => h.Hand == hand)) continue;
                plan.Holders.Add(new Holder
                {
                    Kind = HolderKind.Hand, Hand = hand, Body = animator != null ? animator.transform : renderer.transform,
                    FirstPerson = plan.Camera != null && hand.IsChildOf(plan.Camera.transform),
                });
            }
            var ownArms = plan.Holders.Find(h => h.FirstPerson);
            var body = plan.Holders.Find(h => !h.FirstPerson);
            if (plan.Camera != null)
            {
                if (sourceArms) plan.Holders.Insert(0, new Holder { Kind = HolderKind.Arms });
                plan.Holders.Add(new Holder { Kind = HolderKind.Camera });
            }
            if (plan.Holders.Count == 0)
            {
                plan.Problem = target.name + " has no camera and no skinned mesh with a hand, so there is nothing that could hold a weapon.";
                return plan;
            }
            // A character with its own hands in front of the camera: into its hand. A first-person one: with the arms from Blender.
            plan.Holder = eyes && sourceArms ? plan.Holders[0] : eyes && ownArms != null ? ownArms : body ?? plan.Holders[0];

            foreach (var renderer in target.GetComponentsInChildren<SkinnedMeshRenderer>(true))
            {
                if (!IsOwn(renderer.transform, root) || !Shows(renderer, root)) continue;
                bool onCamera = plan.Camera != null && (renderer.transform.IsChildOf(plan.Camera.transform) || renderer.bones.Any(b => b != null && b.IsChildOf(plan.Camera.transform)));
                if (ownArms != null ? onCamera : eyes) plan.CanHide.Add(renderer);
            }
            plan.Hide = plan.CanHide.Count > 0;
            plan.Aim = plan.Camera != null && from.Exists(p => p.role == PartRole.AimedView);
            plan.FieldOfView = eyes;
            return plan;
        }

        /// <summary>It is on, or an earlier transfer hid it.</summary>
        static bool Shows(Renderer renderer, Transform root)
        {
            var record = root.GetComponent<TriaxisArmoryPart>();
            if (record != null && record.hidden.Exists(h => h.renderer == renderer)) return true;
            if (!renderer.enabled || renderer.shadowCastingMode == ShadowCastingMode.ShadowsOnly) return false;
            for (var t = renderer.transform; t != null && t != root; t = t.parent)   // a prefab's own objects are never activeInHierarchy
                if (!t.gameObject.activeSelf) return false;
            return true;
        }

        static string ProblemOf(GameObject source, GameObject target)
        {
            if (source == null) return "Pick the prefab that came from Blender (Send to Unity makes it).";
            if (!TriaxisArmoryParts.IsFromBlender(source) || !TriaxisArmoryParts.HasWeapons(source)) return source.name + " has no weapons from Blender in it.";
            if (target == null) return "Pick your character: its prefab, or its object in the scene.";
            if (target == source || TriaxisArmoryParts.IsFromBlender(target)) return "Pick your own character: this is the prefab from Blender.";
            if (EditorUtility.IsPersistent(target))
            {
                if (PrefabUtility.GetPrefabAssetType(target) == PrefabAssetType.Model)
                    return target.name + " is a model file, which Unity does not let anyone change. Drag it into a scene, and pick that object or a prefab of it.";
                if (PrefabUtility.IsPartOfImmutablePrefab(target)) return target.name + " is read-only (it belongs to a package). Make your own copy first.";
            }
            return "";
        }

        /// <summary>An object of the scene that is a prefab's: the prefab, which every scene then shows.</summary>
        public static GameObject TargetFor(GameObject picked)
        {
            if (picked == null || EditorUtility.IsPersistent(picked)) return picked != null ? picked.transform.root.gameObject : null;
            var stage = PrefabStageUtility.GetPrefabStage(picked);
            if (stage != null) return AssetDatabase.LoadAssetAtPath<GameObject>(stage.assetPath);
            var instance = PrefabUtility.GetOutermostPrefabInstanceRoot(picked);
            var asset = instance != null ? PrefabUtility.GetCorrespondingObjectFromSource(instance) : null;
            return asset != null && PrefabUtility.GetPrefabAssetType(asset) != PrefabAssetType.Model ? asset : picked;
        }

        /// <summary>What Apply is going to do, line by line.</summary>
        public static List<string> Describe(TransferPlan plan)
        {
            var lines = new List<string>();
            if (plan.Problem.Length > 0) return lines;
            var parts = TriaxisArmoryParts.Of(plan.Source.transform);
            int attachments = parts.Count(p => p.role == PartRole.Attachment);
            string what = string.Join(", ", parts.Where(p => p.role == PartRole.Weapon).Select(p => p.name)) + " with " + TriaxisArmoryBuilder.Count(attachments, "attachment");
            switch (plan.Holder.Kind)
            {
                case HolderKind.Arms: lines.Add("Adds the arms from Blender to " + plan.Camera.name + ", holding " + what + "."); break;
                case HolderKind.Camera: lines.Add("Adds " + what + " to " + plan.Camera.name + "."); break;
                default: lines.Add("Puts " + what + " in the " + plan.Holder.Hand.name + " of " + plan.Holder.Body.name + ", held as in Blender."); break;
            }
            bool onCamera = plan.Holder.Kind != HolderKind.Hand || plan.Holder.FirstPerson;
            if (Hides(plan))
                lines.Add(IsBody(plan) ? "You no longer see " + plan.HideName + ", only its shadow; it stays in the character." : "You no longer see " + plan.HideName + "; it stays in the character.");
            if (onCamera && plan.Camera != null && plan.Camera.nearClipPlane > NearClip * 1.01f)
                lines.Add(plan.Camera.name + " draws from " + NearClip * 100f + " cm on (it was " + plan.Camera.nearClipPlane * 100f + " cm), or it would cut the weapon off.");
            if (plan.Aim)
                lines.Add(IsAtTheEyes(plan.Camera, plan.Target.transform)
                    ? "Holding the right mouse button aims through the sight. Key and speed are on the Weapon Aim component."
                    : "Holding the right mouse button zooms in; the camera is behind the character, so it does not move to the sight. Key and speed are on the Weapon Aim component.");
            lines.Add(EditorUtility.IsPersistent(plan.Target)
                ? "Nothing else in the prefab changes, and Remove Weapons from Blender takes it all out again."
                : "Nothing else changes, and one Undo takes it back.");
            return lines;
        }

        static bool Hides(TransferPlan plan) => plan.Hide && plan.CanHide.Count > 0 && plan.Holder.Kind == HolderKind.Arms;

        static bool IsBody(TransferPlan plan) => !plan.Holders.Exists(h => h.Kind == HolderKind.Hand && h.FirstPerson);

        // ------------------------------------------------------------------------------------------------------------
        public static BuildResult Apply(TransferPlan plan)
        {
            return Change(plan.Target, plan.Problem, (target, undo, result) =>
            {
                var copy = Again(plan, target);
                var holder = (GameObject)PrefabUtility.InstantiatePrefab(plan.Source, target.scene);
                try
                {
                    PrefabUtility.UnpackPrefabInstance(holder, PrefabUnpackMode.OutermostRoot, InteractionMode.AutomatedAction);
                    holder.transform.SetPositionAndRotation(Vector3.zero, Quaternion.identity);
                    Put(copy, holder.transform, undo, result);
                }
                finally
                {
                    Object.DestroyImmediate(holder);
                }
            });
        }

        /// <summary>Opens a prefab's contents (or takes the scene's object), lets change work on it and saves.</summary>
        static BuildResult Change(GameObject target, string problem, Action<GameObject, bool, BuildResult> change)
        {
            var result = new BuildResult();
            if (problem.Length > 0)
            {
                result.Summary = problem;
                return result;
            }
            if (EditorApplication.isPlayingOrWillChangePlaymode)
            {
                result.Summary = "A game is playing in the editor: stop it first.";
                return result;
            }
            string path = EditorUtility.IsPersistent(target) ? AssetDatabase.GetAssetPath(target) : "";
            var stage = PrefabStageUtility.GetCurrentPrefabStage();
            if (path.Length > 0 && stage != null && stage.assetPath == path && stage.scene.isDirty)
            {
                result.Summary = target.name + " is open in Prefab Mode with changes that are not saved. Save it first.";
                return result;
            }
            GameObject contents = null;
            int group = 0;
            try
            {
                if (path.Length > 0)
                {
                    contents = PrefabUtility.LoadPrefabContents(path);
                    change(contents, false, result);
                    if (!result.Ok) return result;
                    PrefabUtility.SaveAsPrefabAsset(contents, path, out bool saved);
                    if (!saved) throw new System.IO.IOException("Unity could not save " + path);
                    result.PrefabPath = path;
                }
                else
                {
                    Undo.IncrementCurrentGroup();
                    group = Undo.GetCurrentGroup();
                    Undo.SetCurrentGroupName(UndoName);
                    change(target, true, result);
                    Undo.CollapseUndoOperations(group);
                    EditorSceneManager.MarkSceneDirty(target.scene);
                }
            }
            catch (Exception error)
            {
                if (group != 0) Undo.RevertAllDownToGroup(group);
                result.Ok = false;
                result.Summary = "It did not work, and nothing was changed: " + error.Message;
                Debug.LogException(error);
            }
            finally
            {
                if (contents != null) PrefabUtility.UnloadPrefabContents(contents);
            }
            return result;
        }

        /// <summary>The same plan on the opened prefab: its objects are copies of the asset's, in the same order.</summary>
        static TransferPlan Again(TransferPlan plan, GameObject target)
        {
            if (target == plan.Target) return plan;
            Transform There(Transform t) => t != null ? At(target.transform, PathOf(t, plan.Target.transform)) : null;
            Holder Moved(Holder h) => new Holder { Kind = h.Kind, Hand = There(h.Hand), Body = There(h.Body), FirstPerson = h.FirstPerson };
            return new TransferPlan
            {
                Source = plan.Source, Target = target, Holder = Moved(plan.Holder), Holders = plan.Holders.Select(Moved).ToList(),
                Camera = plan.Camera != null ? There(plan.Camera.transform).GetComponent<Camera>() : null,
                CanHide = plan.CanHide.Select(r => There(r.transform).GetComponent<Renderer>()).ToList(),
                Hide = plan.Hide, Aim = plan.Aim, FieldOfView = plan.FieldOfView,
            };
        }

        static List<int> PathOf(Transform t, Transform root)
        {
            var path = new List<int>();
            for (; t != root; t = t.parent) path.Insert(0, t.GetSiblingIndex());
            return path;
        }

        static Transform At(Transform root, List<int> path)
        {
            foreach (int index in path) root = root.GetChild(index);
            return root;
        }

        // ------------------------------------------------------------------------------------------------------------
        static void Put(TransferPlan plan, Transform fresh, bool undo, BuildResult result)
        {
            Transform target = plan.Target.transform;
            var kind = plan.Holder.Kind;
            Camera view = plan.Camera;
            var sourceCamera = TriaxisArmoryParts.Find(fresh, PartRole.Camera).GetComponent<Camera>();
            var sourceArms = TriaxisArmoryParts.Find(fresh, PartRole.Arms);
            float blenderHip = sourceCamera.fieldOfView;
            bool eyes = view != null && IsAtTheEyes(view, target);
            bool onCamera = kind != HolderKind.Hand || plan.Holder.FirstPerson;
            Matrix4x4 toView = view != null ? Matrix4x4.TRS(view.transform.position, view.transform.rotation, Vector3.one) * Rigid(sourceCamera.transform).inverse : Matrix4x4.identity;

            // Where each weapon goes, before anything moves.
            var places = new Dictionary<string, Pose>();
            foreach (var weapon in TriaxisArmoryParts.Of(fresh).Where(p => p.role == PartRole.Weapon))
            {
                var t = weapon.transform;
                var world = new Pose { Position = t.position, Rotation = t.rotation, Scale = t.lossyScale };
                if (kind == HolderKind.Hand)
                {
                    var hand = sourceArms != null ? HandOf(sourceArms) : null;
                    if (!(hand != null ? TriaxisArmoryHand.ToOtherHand(hand, plan.Holder.Hand, ref world) : TriaxisArmoryHand.GripInHand(weapon, plan.Holder.Hand, ref world)))
                        result.Messages.Add("The fingers of " + plan.Holder.Body.name + " are not known by their names: check how " + weapon.name + " sits in the hand, and move it if it is off.");
                }
                else
                {
                    Vector3 scale = world.Scale;
                    world = Pose.Of(toView * world.Rigid);
                    world.Scale = scale;
                }
                places[weapon.key] = world;
            }

            var record = target.GetComponent<TriaxisArmoryPart>();
            if (record == null)
            {
                record = undo ? Undo.AddComponent<TriaxisArmoryPart>(target.gameObject) : target.gameObject.AddComponent<TriaxisArmoryPart>();
                record.role = PartRole.Character;
            }
            if (undo) Undo.RegisterCompleteObjectUndo(record, UndoName);

            if (view != null)
            {
                if (undo) Undo.RegisterCompleteObjectUndo(view, UndoName);
                if (record.changedCamera != view)
                {
                    PutBackCamera(record, undo);
                    record.changedCamera = view;
                    record.fieldOfView = view.fieldOfView;
                    record.nearClip = view.nearClipPlane;
                }
                if (plan.FieldOfView) view.fieldOfView = blenderHip;
                if (onCamera && view.nearClipPlane > NearClip) view.nearClipPlane = NearClip;
            }

            var merge = new TriaxisArmoryMerge(fresh, target, undo, result.Messages);
            TriaxisArmoryPart arms = null;
            if (kind == HolderKind.Arms)
                arms = merge.PutArms(sourceArms, view.transform, Pose.Of(toView * Rigid(sourceArms.transform)));
            foreach (var weapon in merge.FreshWeapons.ToList())
            {
                if (plan.Aim && !plan.FieldOfView)   // it zooms your own field of view as much as Blender's
                    foreach (var aimed in weapon.GetComponentsInChildren<TriaxisArmoryPart>(true).Where(p => p.role == PartRole.AimedView).Select(p => p.GetComponent<Camera>()))
                        aimed.fieldOfView = Zoomed(view.fieldOfView, blenderHip, aimed.fieldOfView);
                Transform parent = kind == HolderKind.Arms ? merge.ParentOf(weapon) : kind == HolderKind.Hand ? plan.Holder.Hand : view.transform;
                merge.PutWeapon(weapon, parent, kind == HolderKind.Arms ? merge.PlaceOf(weapon) : places[weapon.key], plan.Aim, onCamera);
            }
            // Attachments that are gone in Blender, and arms of an earlier time that hold nothing any more.
            var keys = new HashSet<string>(places.Keys);
            merge.RemoveOthers(p => (p.role == PartRole.Attachment || p.role == PartRole.AimedView) && keys.Contains(p.key.Split('/')[0]) ||
                                    p.role == PartRole.Arms && p.GetComponentsInChildren<TriaxisArmoryPart>(true).Length == 1);
            merge.HideOthers();

            var aim = target.GetComponent<WeaponAim>();
            if (plan.Aim)
            {
                bool ownHands = onCamera;
                Transform moved = kind == HolderKind.Arms ? arms.transform : kind == HolderKind.Hand && plan.Holder.FirstPerson ? Under(view.transform, plan.Holder.Hand) : null;
                merge.PutAim(view, moved, arms, !eyes, eyes && !ownHands);
            }
            else if (aim != null)
            {
                merge.Destroy(aim);
            }

            Hide(record, Hides(plan) ? plan.CanHide : new List<Renderer>(), IsBody(plan), view, undo);
            EditorUtility.SetDirty(record);
            result.Ok = true;
            result.Summary = target.name + " has " + (arms != null ? "the arms, " : "") + TriaxisArmoryBuilder.Count(merge.NumWeapons, "weapon") + " and " +
                             TriaxisArmoryBuilder.Count(merge.NumAttachments, "attachment") + " from Blender now.";
        }

        static Matrix4x4 Rigid(Transform t) => Matrix4x4.TRS(t.position, t.rotation, Vector3.one);

        static Transform HandOf(TriaxisArmoryPart arms) => TriaxisArmoryHand.FindByName(TriaxisArmoryParts.MeshesOf(arms).SelectMany(r => r.bones), true);

        /// <summary>The camera's child that leads to the hand: aiming moves all of it.</summary>
        static Transform Under(Transform camera, Transform hand)
        {
            while (hand.parent != camera) hand = hand.parent;
            return hand;
        }

        /// <summary>A field of view that zooms own as much as aimed zooms hip.</summary>
        internal static float Zoomed(float own, float hip, float aimed)
        {
            float Tan(float degrees) => Mathf.Tan(Mathf.Clamp(degrees, 1f, 170f) * 0.5f * Mathf.Deg2Rad);
            return Mathf.Atan(Tan(own) * Tan(aimed) / Tan(hip)) * 2f * Mathf.Rad2Deg;
        }

        // ------------------------------------------------------------------------------------------------------------
        // The character's own things, and putting them back
        // ------------------------------------------------------------------------------------------------------------
        static void Hide(TriaxisArmoryPart record, List<Renderer> hide, bool body, Camera view, bool undo)
        {
            foreach (var entry in record.hidden.ToList())
                if (!hide.Contains(entry.renderer))
                {
                    ShowAgain(entry, undo);
                    record.hidden.Remove(entry);
                }
            foreach (var renderer in hide)
            {
                if (record.hidden.Exists(h => h.renderer == renderer)) continue;
                record.hidden.Add(new TriaxisArmoryPart.HiddenRenderer { renderer = renderer, wasEnabled = renderer.enabled, shadows = renderer.shadowCastingMode });
                if (undo) Undo.RegisterCompleteObjectUndo(renderer, UndoName);
                if (body) renderer.shadowCastingMode = ShadowCastingMode.ShadowsOnly;
                else renderer.enabled = false;
                // A camera on a bone of it keeps moving with the head while nobody sees the mesh.
                var animator = renderer.GetComponentInParent<Animator>(true);
                if (animator == null || view == null || !view.transform.IsChildOf(animator.transform) || animator.cullingMode == AnimatorCullingMode.AlwaysAnimate || record.keptAnimating != null) continue;
                if (undo) Undo.RegisterCompleteObjectUndo(animator, UndoName);
                record.keptAnimating = animator;
                record.culling = animator.cullingMode;
                animator.cullingMode = AnimatorCullingMode.AlwaysAnimate;
            }
        }

        static void ShowAgain(TriaxisArmoryPart.HiddenRenderer entry, bool undo)
        {
            if (entry.renderer == null) return;
            if (undo) Undo.RegisterCompleteObjectUndo(entry.renderer, UndoName);
            entry.renderer.enabled = entry.wasEnabled;
            entry.renderer.shadowCastingMode = entry.shadows;
        }

        static void PutBackCamera(TriaxisArmoryPart record, bool undo)
        {
            if (record.changedCamera == null) return;
            if (undo) Undo.RegisterCompleteObjectUndo(record.changedCamera, UndoName);
            record.changedCamera.fieldOfView = record.fieldOfView;
            record.changedCamera.nearClipPlane = record.nearClip;
            record.changedCamera = null;
        }

        /// <summary>Takes everything Apply added out of a character, and puts back what it changed.</summary>
        public static BuildResult Remove(GameObject target)
        {
            string problem = target == null || !TriaxisArmoryParts.HasWeapons(target) || TriaxisArmoryParts.IsFromBlender(target)
                ? (target != null ? target.name : "This") + " has no weapons from Blender to remove." : "";
            return Change(target, problem, (root, undo, result) =>
            {
                int removed = 0;
                foreach (var part in TriaxisArmoryParts.Of(root.transform))
                {
                    if (part == null || part.role == PartRole.Character) continue;
                    if (part.role == PartRole.Weapon) removed++;
                    if (undo) Undo.DestroyObjectImmediate(part.gameObject);
                    else Object.DestroyImmediate(part.gameObject);
                }
                var aim = root.GetComponent<WeaponAim>();
                if (aim != null && !aim.weapons.Exists(w => w.weapon != null))
                {
                    if (undo) Undo.DestroyObjectImmediate(aim);
                    else Object.DestroyImmediate(aim);
                }
                var record = root.GetComponent<TriaxisArmoryPart>();
                if (record != null)
                {
                    foreach (var entry in record.hidden) ShowAgain(entry, undo);
                    PutBackCamera(record, undo);
                    if (record.keptAnimating != null) record.keptAnimating.cullingMode = record.culling;
                    if (undo) Undo.DestroyObjectImmediate(record);
                    else Object.DestroyImmediate(record);
                }
                result.Ok = true;
                result.Summary = "Removed " + TriaxisArmoryBuilder.Count(removed, "weapon") + " from Blender from " + root.name + ".";
            });
        }
    }
}
