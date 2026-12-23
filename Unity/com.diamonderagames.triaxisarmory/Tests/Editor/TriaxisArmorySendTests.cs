// TriaxisArmory for Unity - Diamond Era Games
// Send to Unity: a windowless Blender gets the test weapons, gives them a character and sends them back (SendBack~/
// send_back.py). The points its camera saw must be where the prefab's camera sees them. Then: sending again, Weapon Aim,
// and Add to Character on made-up characters.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using DiamondEraGames.TriaxisArmory.Core;
using NUnit.Framework;
using UnityEditor;
using UnityEditor.Animations;
using UnityEditor.SceneManagement;
using UnityEngine;
using UnityEngine.Rendering;
using Object = UnityEngine.Object;

namespace DiamondEraGames.TriaxisArmory.Tests
{
#if UNITY_6000_5_OR_NEWER
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
#endif
    public partial class TriaxisArmoryUnityTests
    {
        const float Exact = 0.0002f;   // 0.2 mm
        static JObject expected;
        static bool blenderFailed;
        static readonly Dictionary<string, BuildResult> Built = new Dictionary<string, BuildResult>();

        static Vector3 V(object list)
        {
            var l = (List<object>)list;
            return new Vector3(Convert.ToSingle(l[0]), Convert.ToSingle(l[1]), Convert.ToSingle(l[2]));
        }

        static JObject Sent(string name) => expected.List("sends").Cast<JObject>().First(s => s.Str("name") == name);

        static GameObject Prefab(string name) => AssetDatabase.LoadAssetAtPath<GameObject>(Built[name].PrefabPath);

        /// <summary>A path of a project folder that is not there yet, free of the test before it.</summary>
        static GameObject InScene(GameObject prefab)
        {
            var go = (GameObject)PrefabUtility.InstantiatePrefab(prefab);
            go.transform.SetPositionAndRotation(new Vector3(3f, 0.5f, -2f), Quaternion.Euler(0f, 200f, 0f));
            return go;
        }

        /// <summary>Blender's half, once: every send lands in Built, in order. what: only up to this one.</summary>
        void SendAll()
        {
            if (expected != null) return;
            if (blenderFailed) Assert.Fail("Blender's half did not work: see the first of these tests");
            blenderFailed = true;
            string exe = TriaxisArmorySettings.instance.ResolveBlender();
            if (exe == null) Assert.Ignore("Blender is not installed: Send to Unity skipped");
            string temp = Path.GetFullPath(Path.Combine("Temp", "TriaxisArmoryTest"));
            string blend = Path.Combine(temp, "Send Back.blend");
            Directory.CreateDirectory(temp);
            if (File.Exists(blend)) File.Delete(blend);
            void SendAndImport(Category category, params Object[] assets)
            {
                var sent = TriaxisArmoryCommands.Send(assets, category, blend, Delivery.RequestOnly, false);
                Assert.IsTrue(sent.Ok, sent.Message);
                var result = TriaxisArmoryCommands.RunBackgroundAndWait(sent, blend, 300, out string message);
                Assert.IsTrue(result != null && result.Bool("ok"), category + ": " + message);
            }
            SendAndImport(Category.Weapons, rifle, pistol);
            foreach (var c in new[] { Category.Scopes, Category.Grips, Category.LasersLights }) SendAndImport(c, attachments[c]);

            Assert.IsNull(TriaxisArmoryReceiver.Look(false), "nothing was sent yet");   // the heartbeat: Blender finds this project
            File.SetLastWriteTimeUtc(Directory.GetFiles(Bridge.UnitysDir).Single(), DateTime.UtcNow.AddHours(1));   // this test waits for Blender, so it does not beat again
            string report = Path.Combine(temp, "expected.json"), log = "";
            string tests = Path.GetDirectoryName(FileUtil.GetPhysicalPath(UnityEditor.Compilation.CompilationPipeline.GetAssemblyDefinitionFilePathFromAssemblyName(
                GetType().Assembly.GetName().Name)));
            string script = Path.Combine(tests, "SendBack~", "send_back.py");
            var info = new System.Diagnostics.ProcessStartInfo(exe, "-b --factory-startup -noaudio --python-exit-code 1 \"" + blend + "\" --python \"" + script +
                "\" -- --addon \"" + TriaxisArmoryCommands.AddonDir + "\" --out \"" + report + "\"")
                { UseShellExecute = false, CreateNoWindow = true, RedirectStandardOutput = true, RedirectStandardError = true };
            using (var p = System.Diagnostics.Process.Start(info))
            {
                p.ErrorDataReceived += (s, e) => log += e.Data + "\n";
                p.BeginErrorReadLine();
                string console = p.StandardOutput.ReadToEnd();
                Assert.IsTrue(p.WaitForExit(300000), "Blender did not finish");
                Assert.AreEqual(0, p.ExitCode, console + log);
            }
            expected = Bridge.ReadJson(report);
            Assert.IsNotNull(expected, "Blender wrote no report");
            blenderFailed = false;
        }

        /// <summary>Builds the sends in order, up to this one.</summary>
        void Build(string name)
        {
            SendAll();
            foreach (var send in expected.List("sends").Cast<JObject>())
            {
                string one = send.Str("name");
                if (!Built.ContainsKey(one))
                {
                    var result = TriaxisArmoryReceiver.Look(false);
                    Assert.IsNotNull(result, one + " did not arrive");
                    Built[one] = result;
                    Assert.IsTrue(result.Ok, one + ": " + result.Summary);
                    var answer = Bridge.ReadJson(Path.Combine(Bridge.ResultsDir, send.Str("id") + ".json"));
                    Assert.IsTrue(answer != null && answer.Bool("ok") && answer.Str("summary") == result.Summary, "Blender gets the answer");
                }
                if (one == name) return;
            }
        }

        static void Near(Vector3 want, Vector3 have, string what, float limit = Exact) =>
            Assert.Less((want - have).magnitude, limit, what + ": Blender " + want.ToString("F5") + ", Unity " + have.ToString("F5"));

        static TriaxisArmoryPart Part(GameObject go, PartRole role, string name = null) =>
            TriaxisArmoryParts.Of(go.transform).First(p => p.role == role && (name == null || p.name == name));

        /// <summary>The rotation the asset's own root has: Blender knows the item without it.</summary>
        Quaternion OwnTurn(string name)
        {
            var asset = name == "Rifle_Test" ? rifle : name == "Pistol_Test" ? pistol : attachments.First(a => a.Key + "_Test" == name).Value;
            return Quaternion.Euler(asset.transform.localEulerAngles.x > 269f ? -90f : 0f, 0f, 0f);
        }

        /// <summary>What Blender's camera saw is where this camera sees it.</summary>
        void SeenThrough(Camera camera, JObject want, GameObject go, string weaponName, string when, float limit = Exact)
        {
            Vector3 Seen(Vector3 world) => camera.transform.InverseTransformPoint(world);
            void Three(object points, Transform t, string what)
            {
                var three = (List<object>)points;
                var alone = Matrix4x4.TRS(t.position, t.rotation * Quaternion.Inverse(OwnTurn(what)), Vector3.one);
                Near(V(three[0]), Seen(alone.MultiplyPoint3x4(Vector3.zero)), when + ", " + what, limit);
                Near(V(three[1]), Seen(alone.MultiplyPoint3x4(new Vector3(0f, 0f, 0.1f))), when + ", " + what + ", its front", limit);
                Near(V(three[2]), Seen(alone.MultiplyPoint3x4(new Vector3(0f, 0.1f, 0f))), when + ", " + what + ", its top", limit);
            }
            var weapon = Part(go, PartRole.Weapon, weaponName).transform;
            Three(want["weapon"], weapon, weaponName);
            if (want.Has("Magazine")) Near(V(want["Magazine"]), Seen(weapon.Find("Magazine").position), when + ", the magazine", limit);
            foreach (var pair in (JObject)want["attachments"])
            {
                var part = weapon.GetComponentsInChildren<TriaxisArmoryPart>(true).First(p => p.role == PartRole.Attachment && pair.Key.Contains(p.name));
                Three(pair.Value, part.transform, part.name);
                var filter = part.GetComponent<MeshFilter>();
                var corners = filter.sharedMesh.vertices.Select(v => Seen(filter.transform.TransformPoint(v))).ToArray();
                foreach (object corner in (List<object>)((JObject)want["corners"])[pair.Key])
                {
                    Vector3 v = V(corner);
                    Assert.Less(corners.Min(c => (c - v).magnitude), limit, when + ", " + part.name + ", its corner at " + v.ToString("F4"));
                }
            }
            if (!want.Has("mesh")) return;
            var arms = Part(go, PartRole.Arms);
            Transform Bone(string name) => arms.GetComponentsInChildren<Transform>(true).First(t => t.name == name);
            Near(V(want["hand"]), Seen(Bone("RightHand").position), when + ", the hand", limit);
            Near(V(want["finger"]), Seen(Bone("RightIndexIntermediate").position), when + ", a finger", limit);
            var there = Posed(ArmsMesh(go)).Select(Seen).ToArray();
            foreach (object point in want.List("mesh"))
            {
                Vector3 v = V(point);
                Assert.Less(there.Min(t => (t - v).magnitude), limit * 2f, when + ", the mesh at " + v.ToString("F4"));
            }
        }

        static SkinnedMeshRenderer ArmsMesh(GameObject go) => TriaxisArmoryParts.MeshesOf(Part(go, PartRole.Arms)).Single();

        /// <summary>A skinned mesh's points where its bones have them now, in the world.</summary>
        static Vector3[] Posed(SkinnedMeshRenderer renderer)
        {
            var mesh = renderer.sharedMesh;
            var place = renderer.bones.Select((b, i) => b.localToWorldMatrix * mesh.bindposes[i]).ToArray();
            var counts = mesh.GetBonesPerVertex();
            var weights = mesh.GetAllBoneWeights();
            var points = mesh.vertices;
            for (int v = 0, at = 0; v < points.Length; at += counts[v++])
            {
                Vector3 sum = Vector3.zero;
                for (int i = at; i < at + counts[v]; i++) sum += place[weights[i].boneIndex].MultiplyPoint3x4(points[v]) * weights[i].weight;
                points[v] = sum;
            }
            return points;
        }

        static void PlayTo(GameObject go, JObject send, string weaponName, float frame)
        {
            var arms = Part(go, PartRole.Arms);
            float time = frame / (float)send.Num("fps");
            Clip(arms.controller, send.Str("action")).SampleAnimation(arms.gameObject, time);
            var weapon = Part(go, PartRole.Weapon, weaponName);
            if (weapon.controller != null && Clip(weapon.controller, send.Str("action")) is AnimationClip clip) clip.SampleAnimation(weapon.gameObject, time);
        }

        static AnimationClip Clip(RuntimeAnimatorController controller, string state) =>
            ((AnimatorController)controller).layers[0].stateMachine.states.Select(s => s.state).FirstOrDefault(s => s.name == state)?.motion as AnimationClip;

        // ------------------------------------------------------------------------------------------------------------
        [Test, Order(10)]
        public void Send_Arms_LookAsInBlender()
        {
            Build("arms");
            var result = Built["arms"];
            var want = Sent("arms");
            Assert.AreEqual(Root + "/Sent/Test_Arms.prefab", result.PrefabPath, "the name and folder from Blender's panel");
            Assert.IsEmpty(result.Messages.Where(m => !m.Contains("no sight")), string.Join(" | ", result.Messages));
            var go = InScene(Prefab("arms"));
            try
            {
                var camera = Part(go, PartRole.Camera).GetComponent<Camera>();
                Assert.AreEqual((float)want.Num("fov"), camera.fieldOfView, 0.01f, "the vertical field of view");
                Assert.AreEqual(go.transform.position.y + 1.65f, camera.transform.position.y, 0.15f, "the camera is at eye height");
                var weapon = Part(go, PartRole.Weapon, "Rifle_Test");
                Assert.IsTrue(PrefabUtility.GetCorrespondingObjectFromOriginalSource(weapon.gameObject) == rifle, "the rifle is the project's own prefab");
                CollectionAssert.AreEquivalent(new[] { "Scopes_Test", "Grips_Test" },
                    weapon.GetComponentsInChildren<TriaxisArmoryPart>(true).Where(p => p.role == PartRole.Attachment).Select(p => p.name), "only what is on the weapon and switched on");
                Assert.IsTrue(weapon.gameObject.activeSelf && !Part(go, PartRole.Weapon, "Pistol_Test").gameObject.activeSelf, "one weapon shows at a time");
                var arms = Part(go, PartRole.Arms);
                CollectionAssert.IsSubsetOf(new[] { "Rifle_Test_Reload", "Pistol_Test" }, arms.controller.animationClips.Select(c => c.name).ToArray());
                SeenThrough(camera, (JObject)want.List("frames")[0], go, "Rifle_Test", "as saved");
                foreach (JObject frame in want.List("frames"))
                {
                    PlayTo(go, want, "Rifle_Test", (float)frame.Num("frame"));
                    SeenThrough(camera, frame, go, "Rifle_Test", "frame " + frame.Num("frame"));
                }
                var renderer = ArmsMesh(go);
                var material = renderer.sharedMaterial;
                Assert.AreEqual("Sleeve", material.name);
                Assert.IsNotNull(material.GetTexture("_MainTex"), "its texture came along");
                Assert.AreEqual(0.25f, material.GetFloat("_Glossiness"), 0.01f, "smoothness = 1 - roughness");
                Assert.IsTrue(go.GetComponentsInChildren<Renderer>(true).All(r => r.shadowCastingMode == ShadowCastingMode.Off), "what only the player sees throws no shadow");
            }
            finally
            {
                Object.DestroyImmediate(go);
            }
        }

        [Test, Order(11)]
        public void Send_Faces_PointOutwards()
        {
            Build("arms");
            var mesh = ArmsMesh(Prefab("arms")).sharedMesh;
            var v = mesh.vertices;
            var n = mesh.normals;
            var t = mesh.triangles;
            for (int i = 0; i < t.Length; i += 3)
                Assert.Greater(Vector3.Dot(Vector3.Cross(v[t[i + 1]] - v[t[i]], v[t[i + 2]] - v[t[i]]).normalized, n[t[i]]), 0.9f, "triangle " + i / 3);
        }

        static WeaponAim StartAim(GameObject go, out Camera camera)
        {
            var aim = go.GetComponent<WeaponAim>();
            Assert.IsNotNull(aim, "it has the Weapon Aim component");
            camera = aim.view;
            aim.Step(0f, false);
            return aim;
        }

        static void AimFully(WeaponAim aim)
        {
            for (int i = 0; i < 30; i++) aim.Step(1f / 60f, true);
            Assert.AreEqual(1f, aim.AimAmount);
        }

        [Test, Order(12)]
        public void WeaponAim_BringsTheSightToTheCamera_AndBack()
        {
            Build("arms");
            var want = Sent("arms");
            var go = InScene(Prefab("arms"));
            try
            {
                var aim = StartAim(go, out Camera camera);
                var arms = Part(go, PartRole.Arms).transform;
                Vector3 home = arms.localPosition, eye = camera.transform.position;
                Quaternion turned = arms.localRotation;
                float fov = camera.fieldOfView;
                AimFully(aim);
                Assert.AreEqual((float)want.Num("aimed_fov"), camera.fieldOfView, 0.01f, "the aimed field of view");
                SeenThrough(camera, (JObject)want["aimed"], go, "Rifle_Test", "aimed in");
                Assert.AreEqual(eye, camera.transform.position, "the camera stays where the player's head is");

                // Halfway there in half the time, and out again to exactly where it was.
                for (int i = 0; i < 30; i++) aim.Step(1f / 60f, false);
                Assert.AreEqual(0f, aim.AimAmount);
                Assert.Less((home - arms.localPosition).magnitude, 1e-5f, "the arms are back");
                Assert.Less(Quaternion.Angle(turned, arms.localRotation), 0.02f);
                Assert.AreEqual(fov, camera.fieldOfView, 1e-3f);

                // A sway script moves the arms while they aim: that is not lost when they come back.
                AimFully(aim);
                arms.localPosition = home + new Vector3(0f, 0.02f, 0f);
                for (int i = 0; i < 30; i++) aim.Step(1f / 60f, false);
                Assert.Less((home + new Vector3(0f, 0.02f, 0f) - arms.localPosition).magnitude, 1e-5f, "the script's place counts");
                arms.localPosition = home;

                // The other weapon: by name, and by switching its object on.
                aim.ShowWeapon("Pistol_Test");
                Assert.AreEqual("Pistol_Test", aim.Current.weapon.name);
                Assert.IsFalse(Part(go, PartRole.Weapon, "Rifle_Test").gameObject.activeSelf);
                AimFully(aim);
                var sight = aim.Current.aimedView.transform;
                Assert.Less((sight.position - camera.transform.position).magnitude, Exact, "its own sight is at the camera");
                Assert.Less(Quaternion.Angle(sight.rotation, camera.transform.rotation), 0.05f);
            }
            finally
            {
                Object.DestroyImmediate(go);
            }
        }

        [Test, Order(12)]
        public void WeaponAim_ABigMoveShows_AndWhereItEndsIsTheMiddle()
        {
            Build("arms");
            var go = InScene(Prefab("arms"));
            try
            {
                var aim = StartAim(go, out Camera camera);
                var arms = Part(go, PartRole.Arms).transform;
                Vector3 home = arms.localPosition;
                AimFully(aim);
                Transform hand = aim.Current.weapon.transform.parent, sight = aim.Current.aimedView.transform;
                Vector3 idle = hand.position - arms.position, away = new Vector3(0.1f, -0.05f, 0f);
                float Off() => (sight.position - camera.transform.position).magnitude;
                void Hold(Vector3 where, float seconds)
                {
                    for (int i = 0; i < Mathf.RoundToInt(seconds * 60f); i++)
                    {
                        hand.position = arms.position + arms.rotation * where;   // the animation, before Weapon Aim
                        aim.Step(1f / 60f, true);
                    }
                }
                idle = Quaternion.Inverse(arms.rotation) * idle;
                Hold(idle, 0.5f);
                Assert.Less(Off(), Exact * 2f, "in the middle");
                Hold(idle + away, 0.5f);                        // a reload
                Assert.Greater(Off(), 0.08f, "a big move shows");
                Hold(idle, 0.5f);
                Assert.Less(Off(), Exact * 2f, "and it is back in the middle");
                Hold(idle + away, 2f);                          // aiming began in a reload: it ends somewhere else, and stays there
                Assert.Less(Off(), Exact * 2f, "where the sight stays is the middle");
                for (int i = 0; i < 30; i++) aim.Step(1f / 60f, false);
                Assert.Less((home - arms.localPosition).magnitude, 1e-5f, "the arms are back at the hip");
            }
            finally
            {
                Object.DestroyImmediate(go);
            }
        }

        [Test, Order(20)]
        public void Send_Again_UpdatesAndKeepsWhatYouAdded()
        {
            Build("arms");
            // Yours: a light on the rifle, a sway pivot, a component on the root, your own material on the arms
            string path = Built["arms"].PrefabPath;
            var contents = PrefabUtility.LoadPrefabContents(path);
            var mine = new GameObject("My Light").transform;
            mine.SetParent(Part(contents, PartRole.Weapon, "Rifle_Test").transform, false);
            mine.localPosition = new Vector3(0f, 0f, 0.7f);
            mine.gameObject.AddComponent<Light>();
            contents.AddComponent<CharacterController>();
            contents.GetComponent<WeaponAim>().aimTime = 0.35f;
            ArmsMesh(contents).sharedMaterial = plain;
            PrefabUtility.SaveAsPrefabAsset(contents, path);
            PrefabUtility.UnloadPrefabContents(contents);
            string guid = AssetDatabase.AssetPathToGUID(path);
            int assets = AssetDatabase.FindAssets("", new[] { Root + "/Sent" }).Length;

            Build("again");
            Assert.AreEqual(path, Built["again"].PrefabPath);
            Assert.AreEqual(guid, AssetDatabase.AssetPathToGUID(path), "scenes that use the prefab keep it");
            Assert.AreEqual(assets, AssetDatabase.FindAssets("", new[] { Root + "/Sent" }).Length, "no second copy of any asset");
            var go = InScene(Prefab("again"));
            try
            {
                var weapon = Part(go, PartRole.Weapon, "Rifle_Test");
                CollectionAssert.AreEquivalent(new[] { "LasersLights_Test", "Grips_Test" },
                    weapon.GetComponentsInChildren<TriaxisArmoryPart>(true).Where(p => p.role == PartRole.Attachment).Select(p => p.name), "the laser came, the scope went");
                Assert.IsNotNull(weapon.transform.Find("My Light").GetComponent<Light>(), "your light stays on the rifle");
                Assert.IsNotNull(go.GetComponent<CharacterController>(), "your component stays");
                Assert.AreEqual(0.35f, go.GetComponent<WeaponAim>().aimTime, "your aim time stays");
                Assert.AreEqual(plain, ArmsMesh(go).sharedMaterial, "your material stays");
                Assert.AreEqual(1, TriaxisArmoryParts.Of(go.transform).Count(p => p.role == PartRole.Weapon), "only the rifle was sent this time");
                var want = Sent("again");
                var camera = Part(go, PartRole.Camera).GetComponent<Camera>();
                foreach (JObject frame in want.List("frames"))
                {
                    PlayTo(go, want, "Rifle_Test", (float)frame.Num("frame"));
                    SeenThrough(camera, frame, go, "Rifle_Test", "again, frame " + frame.Num("frame"));
                }
                PlayTo(go, want, "Rifle_Test", 0f);
                var aim = StartAim(go, out camera);
                AimFully(aim);
                SeenThrough(camera, (JObject)want["aimed"], go, "Rifle_Test", "again, aimed in");
            }
            finally
            {
                Object.DestroyImmediate(go);
            }
        }

        [Test, Order(30)]
        public void Send_Body_StandsOnTheGround()
        {
            Build("body");
            var want = Sent("body");
            var go = InScene(Prefab("body"));
            try
            {
                var camera = Part(go, PartRole.Camera).GetComponent<Camera>();
                Assert.AreEqual((float)want.Num("height"), camera.transform.position.y - go.transform.position.y, Exact, "the camera is as high as in Blender");
                Assert.Greater(Vector3.Dot(camera.transform.forward, go.transform.forward), 0.99f, "it looks along the prefab's front");
                SeenThrough(camera, (JObject)want.List("frames")[0], go, "Rifle_Test", "the body");
                Assert.IsFalse(Part(go, PartRole.Arms).transform.IsChildOf(camera.transform), "the body does not hang on the camera");
                Assert.IsTrue(go.GetComponentsInChildren<Renderer>(true).All(r => r.shadowCastingMode == ShadowCastingMode.On));
                var aim = StartAim(go, out camera);
                Assert.IsTrue(aim.moveCamera);
                Vector3 eye = camera.transform.localPosition;
                AimFully(aim);
                SeenThrough(camera, (JObject)want["aimed"], go, "Rifle_Test", "the body, aimed in");
                for (int i = 0; i < 30; i++) aim.Step(1f / 60f, false);
                Assert.Less((eye - camera.transform.localPosition).magnitude, 1e-5f);
            }
            finally
            {
                Object.DestroyImmediate(go);
            }
        }

        [Test, Order(31)]
        public void Send_WithoutCharacter()
        {
            Build("alone");
            var want = Sent("alone");
            Assert.AreEqual("Weapons.prefab", Path.GetFileName(Built["alone"].PrefabPath), "the name when none was given");
            var go = InScene(Prefab("alone"));
            try
            {
                var camera = Part(go, PartRole.Camera).GetComponent<Camera>();
                SeenThrough(camera, (JObject)want.List("frames")[0], go, "Pistol_Test", "the pistol alone");
                AimFully(StartAim(go, out camera));
                SeenThrough(camera, (JObject)want["aimed"], go, "Pistol_Test", "the pistol alone, aimed in");
            }
            finally
            {
                Object.DestroyImmediate(go);
            }
        }
    }
}
