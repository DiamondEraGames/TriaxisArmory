// TriaxisArmory for Unity - Diamond Era Games
// Add to Character on made-up characters: a first-person one with its own arms on the camera, and a third-person one whose
// skeleton has other names, other axes and larger hands than the one in Blender. As a prefab and as an object in a scene.

using System.Collections.Generic;
using System.IO;
using System.Linq;
using DiamondEraGames.TriaxisArmory.Core;
using NUnit.Framework;
using UnityEditor;
using UnityEngine;
using UnityEngine.Rendering;
using Object = UnityEngine.Object;

namespace DiamondEraGames.TriaxisArmory.Tests
{
    public partial class TriaxisArmoryUnityTests
    {
        static readonly Vector3 Elsewhere = new Vector3(-5f, 1f, 4f);

        /// <summary>A small arm or body: every bone with axes of its own. names: chest, upper, lower, hand, then finger bones
        /// as "Index {0}".</summary>
        static SkinnedMeshRenderer Skeleton(Transform parent, string name, string chest, string arm, string hand, string[] fingers, float size, Vector3 shoulder)
        {
            var top = new GameObject(name).transform;
            top.SetParent(parent, false);
            var bones = new List<Transform>();
            Transform Bone(string boneName, Transform under, Vector3 at, float turn)
            {
                var bone = new GameObject(boneName).transform;
                bone.SetParent(under, false);
                bone.position = top.TransformPoint(at);
                bone.rotation = top.rotation * Quaternion.Euler(turn, turn * 2.3f, -turn);
                bones.Add(bone);
                return bone;
            }
            var root = Bone(chest, top, shoulder, 0f);
            var upper = Bone(arm, root, shoulder + new Vector3(0.18f, 0f, 0f) * size, 70f);
            var wrist = shoulder + new Vector3(0.12f, -0.05f, 0.45f) * size;
            var palm = Bone(hand, upper, wrist, 130f);
            for (int i = 0; i < fingers.Length; i++)
            {
                var knuckle = wrist + new Vector3(0f, 0.03f - 0.02f * i, 0.09f) * size;   // the hand is on edge: thumb up
                var first = Bone(string.Format(fingers[i], 1), palm, knuckle, 15f * i);
                Bone(string.Format(fingers[i], 2), first, knuckle + new Vector3(-0.01f, 0f, 0.04f) * size, 40f);
            }
            var box = GameObject.CreatePrimitive(PrimitiveType.Cube);
            var mesh = Object.Instantiate(box.GetComponent<MeshFilter>().sharedMesh);
            Object.DestroyImmediate(box);
            mesh.name = name + "Mesh";
            mesh.vertices = mesh.vertices.Select(v => shoulder + v * 0.2f).ToArray();
            mesh.boneWeights = Enumerable.Repeat(new BoneWeight { weight0 = 1f }, mesh.vertexCount).ToArray();
            mesh.bindposes = bones.Select(b => b.worldToLocalMatrix * top.localToWorldMatrix).ToArray();
            AssetDatabase.CreateAsset(mesh, AssetDatabase.GenerateUniqueAssetPath(Root + "/" + mesh.name + ".asset"));
            var shape = new GameObject(name + "Mesh").AddComponent<SkinnedMeshRenderer>();
            shape.transform.SetParent(top, false);
            shape.sharedMesh = mesh;
            shape.bones = bones.ToArray();
            shape.rootBone = root;
            top.gameObject.AddComponent<Animator>();
            return shape;
        }

        /// <summary>A usual first-person controller: a camera at the eyes, its own arms on it.</summary>
        static GameObject FirstPerson(string name)
        {
            var go = new GameObject(name);
            go.AddComponent<CharacterController>();
            var head = new GameObject("Head").transform;
            head.SetParent(go.transform, false);
            head.localPosition = new Vector3(0f, 1.62f, 0.05f);
            var camera = new GameObject("PlayerCamera").AddComponent<Camera>();
            camera.transform.SetParent(head, false);
            camera.fieldOfView = 71f;
            camera.nearClipPlane = 0.3f;
            Skeleton(camera.transform, "OwnArms", "spine", "upperarm_r", "hand_r", new[] { "index_0{0}_r", "middle_0{0}_r", "ring_0{0}_r" }, 1f, new Vector3(0f, -0.2f, 0f));
            return go;
        }

        /// <summary>A usual third-person one: a body, the camera on an arm behind it.</summary>
        static GameObject ThirdPerson(string name)
        {
            var go = new GameObject(name);
            Skeleton(go.transform, "Body", "mixamorig:Spine2", "mixamorig:RightArm", "mixamorig:RightHand",
                new[] { "mixamorig:RightHandIndex{0}", "mixamorig:RightHandMiddle{0}", "mixamorig:RightHandRing{0}", "mixamorig:RightHandPinky{0}" }, 1.3f, new Vector3(0f, 1.45f, 0f));
            var camera = new GameObject("FollowCamera").AddComponent<Camera>();
            camera.transform.SetParent(go.transform, false);
            camera.transform.localPosition = new Vector3(0.5f, 1.9f, -3f);
            return go;
        }

        static GameObject SaveCharacter(GameObject go)
        {
            var prefab = PrefabUtility.SaveAsPrefabAsset(go, Root + "/" + go.name + ".prefab");
            Object.DestroyImmediate(go);
            return prefab;
        }

        static string Tree(GameObject go) => string.Join("\n", go.GetComponentsInChildren<Component>(true).Where(c => !(c is Transform)).Select(c => c.name + ":" + c.GetType().Name)) +
                                             "\n" + string.Join("\n", go.GetComponentsInChildren<Transform>(true).Select(t => t.name + t.localPosition.ToString("F4") + t.localRotation.ToString("F4")));

        // ------------------------------------------------------------------------------------------------------------
        [Test, Order(40)]
        public void Transfer_FirstPersonPrefab_LooksAsInBlender_AndRemoveUndoesIt()
        {
            Build("again");
            var target = SaveCharacter(FirstPerson("PF_Fps"));
            string before = Tree(target);
            var plan = TriaxisArmoryTransfer.Plan(Prefab("again"), target);
            Assert.AreEqual("", plan.Problem);
            Assert.AreEqual(HolderKind.Arms, plan.Holder.Kind);
            Assert.AreEqual("OwnArmsMesh", plan.HideName);
            Assert.IsTrue(plan.Hide && plan.Aim && plan.FieldOfView);
            string told = string.Join("\n", TriaxisArmoryTransfer.Describe(plan));
            StringAssert.Contains("PlayerCamera", told);
            StringAssert.Contains("OwnArmsMesh", told);
            var result = TriaxisArmoryTransfer.Apply(plan);
            Assert.IsTrue(result.Ok, result.Summary);
            target = AssetDatabase.LoadAssetAtPath<GameObject>(Root + "/PF_Fps.prefab");
            string once = Tree(target);
            var want = Sent("again");
            var go = InScene(target);
            try
            {
                var camera = go.GetComponentsInChildren<Camera>().Single(c => c.enabled);
                Assert.AreEqual("PlayerCamera", camera.name, "its own camera, and no second one that draws");
                Assert.AreEqual((float)want.Num("fov"), camera.fieldOfView, 0.01f);
                Assert.AreEqual(0.01f, camera.nearClipPlane, 1e-5f, "it does not cut the weapon off");
                var own = go.GetComponentsInChildren<SkinnedMeshRenderer>(true).First(r => r.name == "OwnArmsMesh");
                Assert.IsFalse(own.enabled, "its own arms do not show");
                Assert.IsNotNull(go.GetComponent<CharacterController>());
                foreach (JObject frame in want.List("frames"))
                {
                    PlayTo(go, want, "Rifle_Test", (float)frame.Num("frame"));
                    SeenThrough(camera, frame, go, "Rifle_Test", "in the character, frame " + frame.Num("frame"));
                }
                PlayTo(go, want, "Rifle_Test", 0f);
                AimFully(StartAim(go, out Camera view));
                Assert.AreEqual(camera, view);
                Assert.AreEqual((float)want.Num("aimed_fov"), camera.fieldOfView, 0.01f);
                SeenThrough(camera, (JObject)want["aimed"], go, "Rifle_Test", "in the character, aimed in");
            }
            finally
            {
                Object.DestroyImmediate(go);
            }

            // Once more: the same objects, no second set
            result = TriaxisArmoryTransfer.Apply(TriaxisArmoryTransfer.Plan(Prefab("again"), target));
            Assert.IsTrue(result.Ok, result.Summary);
            target = AssetDatabase.LoadAssetAtPath<GameObject>(Root + "/PF_Fps.prefab");
            Assert.AreEqual(once, Tree(target), "adding again changes nothing");

            // And out again
            result = TriaxisArmoryTransfer.Remove(target);
            Assert.IsTrue(result.Ok, result.Summary);
            target = AssetDatabase.LoadAssetAtPath<GameObject>(Root + "/PF_Fps.prefab");
            Assert.AreEqual(before, Tree(target), "the character is as it was");
            var back = target.GetComponentInChildren<Camera>(true);
            Assert.AreEqual(71f, back.fieldOfView, 1e-3f);
            Assert.AreEqual(0.3f, back.nearClipPlane, 1e-5f);
            Assert.IsTrue(target.GetComponentInChildren<SkinnedMeshRenderer>(true).enabled);
            Assert.IsFalse(TriaxisArmoryTransfer.Remove(target).Ok, "nothing is left to remove");
        }

        [Test, Order(41)]
        public void Transfer_ThirdPerson_HeldTheSameWayInAnotherHand()
        {
            Build("again");
            var target = SaveCharacter(ThirdPerson("PF_Tps"));
            var source = Prefab("again");
            var plan = TriaxisArmoryTransfer.Plan(source, target);
            Assert.AreEqual("", plan.Problem);
            Assert.AreEqual(HolderKind.Hand, plan.Holder.Kind);
            Assert.AreEqual("mixamorig:RightHand", plan.Holder.Hand.name);
            Assert.IsFalse(plan.FieldOfView, "a camera behind the character keeps its own field of view");
            var result = TriaxisArmoryTransfer.Apply(plan);
            Assert.IsTrue(result.Ok, result.Summary);
            Assert.IsEmpty(result.Messages, string.Join(" | ", result.Messages));
            var go = InScene(AssetDatabase.LoadAssetAtPath<GameObject>(Root + "/PF_Tps.prefab"));
            var from = InScene(source);
            try
            {
                // Measured here from the bones' places alone: along the hand, across the knuckles, and out of the palm.
                Matrix4x4 Hand(GameObject who, string wrist, string index, string last, out float length)
                {
                    Transform Bone(string name) => who.GetComponentsInChildren<Transform>(true).First(t => t.name == name);
                    Vector3 at = Bone(wrist).position, a = Bone(index).position, b = Bone(last).position;
                    var ahead = (a + b) * 0.5f - at;
                    length = ahead.magnitude;
                    return Matrix4x4.TRS(at, Quaternion.LookRotation(ahead, a - b), Vector3.one);
                }
                var before = Hand(from, "RightHand", "RightIndexProximal", "RightLittleProximal", out float small);
                var after = Hand(go, "mixamorig:RightHand", "mixamorig:RightHandIndex1", "mixamorig:RightHandPinky1", out float large);
                var weapon = Part(go, PartRole.Weapon, "Rifle_Test").transform;
                var original = Part(from, PartRole.Weapon, "Rifle_Test").transform;
                Assert.AreEqual("mixamorig:RightHand", weapon.parent.name);
                Vector3 Along(Matrix4x4 hand, Transform t, Vector3 axis) => hand.inverse.MultiplyVector(t.TransformDirection(axis));
                Assert.Less(Vector3.Angle(Along(before, original, Vector3.forward), Along(after, weapon, Vector3.forward)), 1f, "the barrel points the same way in the hand");
                Assert.Less(Vector3.Angle(Along(before, original, Vector3.up), Along(after, weapon, Vector3.up)), 1f, "and it is upright the same way");
                Near(before.inverse.MultiplyPoint3x4(original.position) * (large / small), after.inverse.MultiplyPoint3x4(weapon.position), "its place, by the size of the hand", 0.002f);
                Assert.AreEqual(1f, weapon.lossyScale.x, 1e-3f, "the weapon keeps its size");
                Assert.IsTrue(weapon.GetComponentsInChildren<Renderer>(true).All(r => r.shadowCastingMode == ShadowCastingMode.On), "everybody sees it: it throws a shadow");
                Assert.IsTrue(go.GetComponentsInChildren<SkinnedMeshRenderer>(true).First(r => r.name == "BodyMesh").enabled);

                var aim = StartAim(go, out Camera camera);
                Assert.IsTrue(aim.zoomOnly);
                Vector3 eye = camera.transform.position, held = weapon.position;
                float fov = camera.fieldOfView;
                AimFully(aim);
                Assert.AreEqual(eye, camera.transform.position);
                Assert.AreEqual(held, weapon.position);
                float zoom = Mathf.Tan((float)Sent("again").Num("aimed_fov") * Mathf.Deg2Rad / 2f) / Mathf.Tan((float)Sent("again").Num("fov") * Mathf.Deg2Rad / 2f);
                Assert.AreEqual(Mathf.Tan(fov * Mathf.Deg2Rad / 2f) * zoom, Mathf.Tan(camera.fieldOfView * Mathf.Deg2Rad / 2f), 1e-3f, "it zooms as much as in Blender");
            }
            finally
            {
                Object.DestroyImmediate(go);
                Object.DestroyImmediate(from);
            }
        }

        [Test, Order(42)]
        public void Transfer_SceneObject_IsOneUndo()
        {
            Build("again");
            var go = FirstPerson("Fps in the scene");
            try
            {
                go.transform.position = Elsewhere;
                string before = Tree(go);
                Assert.AreEqual(go, TriaxisArmoryTransfer.TargetFor(go.GetComponentInChildren<Camera>().transform.root.gameObject));
                var plan = TriaxisArmoryTransfer.Plan(Prefab("again"), go);
                var result = TriaxisArmoryTransfer.Apply(plan);
                Assert.IsTrue(result.Ok, result.Summary);
                var camera = go.GetComponentsInChildren<Camera>().Single(c => c.enabled);
                SeenThrough(camera, (JObject)Sent("again").List("frames")[0], go, "Rifle_Test", "in the scene");
                AimFully(StartAim(go, out camera));
                SeenThrough(camera, (JObject)Sent("again")["aimed"], go, "Rifle_Test", "in the scene, aimed in");
                go.GetComponent<WeaponAim>().Step(10f, false);
                Undo.PerformUndo();
                Assert.AreEqual(before, Tree(go), "one Undo");
                Assert.AreEqual(71f, go.GetComponentInChildren<Camera>().fieldOfView, 1e-3f);
                Assert.IsTrue(go.GetComponentsInChildren<SkinnedMeshRenderer>(true).All(r => r.enabled));
            }
            finally
            {
                Object.DestroyImmediate(go);
            }
        }

        [Test, Order(43)]
        public void Transfer_PicksAndProblems()
        {
            Build("alone");
            // An instance in the scene stands for its prefab; a prefab from Blender is no character.
            var prefab = SaveCharacter(ThirdPerson("PF_Picked"));
            var go = InScene(prefab);
            Assert.AreEqual(prefab, TriaxisArmoryTransfer.TargetFor(go.GetComponentInChildren<Camera>().gameObject));
            Object.DestroyImmediate(go);
            StringAssert.Contains("your own character", TriaxisArmoryTransfer.Plan(Prefab("again"), Prefab("body")).Problem);
            StringAssert.Contains("no weapons from Blender", TriaxisArmoryTransfer.Plan(prefab, prefab).Problem);
            StringAssert.Contains("nothing that could hold", TriaxisArmoryTransfer.Plan(Prefab("again"), rifle).Problem);

            // Weapons without hands: into the palm, the barrel along the hand.
            var plan = TriaxisArmoryTransfer.Plan(Prefab("alone"), prefab);
            Assert.AreEqual(HolderKind.Hand, plan.Holder.Kind);
            Assert.IsTrue(TriaxisArmoryTransfer.Apply(plan).Ok);
            go = InScene(AssetDatabase.LoadAssetAtPath<GameObject>(Root + "/PF_Picked.prefab"));
            try
            {
                Transform Bone(string name) => go.GetComponentsInChildren<Transform>(true).First(t => t.name == name);
                Vector3 wrist = Bone("mixamorig:RightHand").position, index = Bone("mixamorig:RightHandIndex1").position, pinky = Bone("mixamorig:RightHandPinky1").position;
                var weapon = Part(go, PartRole.Weapon, "Pistol_Test");
                Vector3 ahead = weapon.transform.TransformDirection(weapon.forward), up = weapon.transform.TransformDirection(weapon.up);
                Assert.Greater(Vector3.Dot(ahead, ((index + pinky) * 0.5f - wrist).normalized), 0.98f, "the barrel goes along the hand");
                Assert.Greater(Vector3.Dot(up, (index - pinky).normalized), 0.98f, "the index finger is on top");
                Assert.Less((weapon.transform.TransformPoint(weapon.grip) - (wrist + (index + pinky) * 0.5f) * 0.5f).magnitude, 0.01f, "the grip is in the palm");
            }
            finally
            {
                Object.DestroyImmediate(go);
            }
            // A whole body from Blender has no arms for a camera: the character's own hand takes the weapon.
            Build("body");
            var fps = SaveCharacter(FirstPerson("PF_FpsOwnHands"));
            plan = TriaxisArmoryTransfer.Plan(Prefab("body"), fps);
            Assert.IsTrue(plan.Holder.Kind == HolderKind.Hand && plan.Holder.FirstPerson);
            Assert.IsTrue(TriaxisArmoryTransfer.Apply(plan).Ok);
            go = InScene(AssetDatabase.LoadAssetAtPath<GameObject>(Root + "/PF_FpsOwnHands.prefab"));
            try
            {
                Assert.IsTrue(go.GetComponentsInChildren<SkinnedMeshRenderer>(true).First(r => r.name == "OwnArmsMesh").enabled, "the hands that hold it stay");
                var aim = StartAim(go, out Camera camera);
                Assert.AreEqual("OwnArms", aim.arms.name);
                AimFully(aim);
                Near(camera.transform.position, aim.Current.aimedView.transform.position, "its own arms bring the sight to the camera");
            }
            finally
            {
                Object.DestroyImmediate(go);
            }
        }

        [Test]
        public void Hands_AreFoundByTheirNames()
        {
            foreach (var pair in new Dictionary<string, string[]>
            {
                { "hand_r", new[] { "hand_l", "ik_hand_r", "hand_r", "hand_twist_01_r", "index_01_r", "thumb_01_r" } },
                { "mixamorig:RightHand", new[] { "mixamorig:LeftHand", "mixamorig:RightHandIndex1", "mixamorig:RightHand", "mixamorig:RightForeArm" } },
                { "Bip001 R Hand", new[] { "Bip001 L Hand", "Bip001 R Finger1", "Bip001 R Hand", "Bip001 Prop1" } },
                { "Hand.R", new[] { "Hand.L", "Hand.R", "HandIK.R" } },
                { "RightHand", new[] { "LeftHand", "RightHandWeapon", "RightHand", "RightLowerArm" } },
                { "rHand", new[] { "lHand", "rHand", "rShldr" } },
            })
            {
                var all = pair.Value.Select(n => new GameObject(n).transform).ToList();
                Assert.AreEqual(pair.Key, TriaxisArmoryHand.FindByName(all, true)?.name, string.Join(", ", pair.Value));
                foreach (var one in all) Object.DestroyImmediate(one.gameObject);
            }
        }
    }
}
