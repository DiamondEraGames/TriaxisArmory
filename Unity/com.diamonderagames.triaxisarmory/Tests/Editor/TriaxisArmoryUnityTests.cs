// TriaxisArmory for Unity - Diamond Era Games
// Edit Mode tests (Window > General > Test Runner, or batch mode -runTests -testPlatform EditMode).
// They make their own models, prefabs, materials and textures under Assets/TriaxisArmoryTest and delete them after.
// The Blender round trip runs when Blender is found (Preferences > TriaxisArmory, $TRIAXIS_ARMORY_BLENDER, or installed).

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using DiamondEraGames.TriaxisArmory.Core;
using NUnit.Framework;
using UnityEditor;
using UnityEngine;
using Object = UnityEngine.Object;

namespace DiamondEraGames.TriaxisArmory.Tests
{
    public partial class TriaxisArmoryUnityTests
    {
        const string Root = "Assets/TriaxisArmoryTest";
        string bridge;
        bool partsAsBones;
        bool exportTextures;
        ForwardAxis weaponAxis;

        GameObject rifle, pistol;
        readonly Dictionary<Category, GameObject> attachments = new Dictionary<Category, GameObject>();
        Mesh boxMesh, zUpMesh;
        Material body, plain;

        // ------------------------------------------------------------------------------------------------------------
        // Test assets: Unity-style weapons (barrel along +Z) and attachments
        // ------------------------------------------------------------------------------------------------------------
        static Mesh Box(string name, Vector3 lo, Vector3 hi)
        {
            var go = GameObject.CreatePrimitive(PrimitiveType.Cube);
            var mesh = Object.Instantiate(go.GetComponent<MeshFilter>().sharedMesh);
            Object.DestroyImmediate(go);
            var v = mesh.vertices;
            Vector3 size = hi - lo, center = (hi + lo) * 0.5f;
            for (int i = 0; i < v.Length; i++) v[i] = Vector3.Scale(v[i], size) + center;
            mesh.vertices = v;
            mesh.RecalculateBounds();
            mesh.name = name;
            return mesh;
        }

        static string Png(string name, Color32 color, bool normal = false)
        {
            string path = Root + "/" + name + ".png";
            var tex = new Texture2D(16, 16, TextureFormat.RGBA32, false);
            tex.SetPixels32(Enumerable.Repeat(color, 256).ToArray());
            tex.Apply();
            File.WriteAllBytes(path, tex.EncodeToPNG());
            Object.DestroyImmediate(tex);
            AssetDatabase.ImportAsset(path, ImportAssetOptions.ForceSynchronousImport);
            if (normal)
            {
                var importer = (TextureImporter)AssetImporter.GetAtPath(path);
                importer.textureType = TextureImporterType.NormalMap;
                importer.SaveAndReimport();
            }
            return path;
        }

        GameObject Part(Transform parent, string name, Mesh mesh, Material material, Vector3 position)
        {
            var go = new GameObject(name);
            go.transform.SetParent(parent, false);
            go.transform.localPosition = position;
            go.AddComponent<MeshFilter>().sharedMesh = mesh;
            go.AddComponent<MeshRenderer>().sharedMaterial = material;
            return go;
        }

        /// <summary>As Unity imports a model with Z up: its root turned, everything in it where it was.</summary>
        static void ZUp(GameObject o)
        {
            var children = o.transform.Cast<Transform>().ToArray();
            foreach (var child in children) child.SetParent(null, true);
            o.transform.localRotation = Quaternion.Euler(-90f, 0f, 0f);
            foreach (var child in children) child.SetParent(o.transform, true);
        }

        [OneTimeSetUp]
        public void SetUp()
        {
            var settings = TriaxisArmorySettings.instance;
            partsAsBones = settings.WeaponPartsAsBones;
            exportTextures = settings.ExportTextures;
            weaponAxis = settings.WeaponForwardAxis;
            settings.WeaponPartsAsBones = true;
            settings.ExportTextures = true;
            settings.WeaponForwardAxis = ForwardAxis.Automatic;

            bridge = Path.GetFullPath(Path.Combine("Temp", "TriaxisArmoryTest", "Bridge"));
            if (Directory.Exists(bridge)) Directory.Delete(bridge, true);
            Bridge.OverrideDir = bridge;
            expected = null;
            blenderFailed = false;
            Built.Clear();
            Environment.SetEnvironmentVariable("TRIAXIS_ARMORY_BRIDGE", bridge);

            if (AssetDatabase.IsValidFolder(Root)) AssetDatabase.DeleteAsset(Root);
            AssetDatabase.CreateFolder("Assets", "TriaxisArmoryTest");
            var albedo = AssetDatabase.LoadAssetAtPath<Texture2D>(Png("T_Rifle_Albedo", new Color32(120, 100, 80, 255)));
            var normalMap = AssetDatabase.LoadAssetAtPath<Texture2D>(Png("T_Rifle_Normal", new Color32(128, 128, 255, 255), true));
            var metal = AssetDatabase.LoadAssetAtPath<Texture2D>(Png("T_Rifle_MetallicSmoothness", new Color32(230, 0, 0, 160)));

            body = new Material(Shader.Find("Standard")) { name = "M_Rifle_Body" };
            body.SetTexture("_MainTex", albedo);
            body.SetTexture("_BumpMap", normalMap);
            body.SetTexture("_MetallicGlossMap", metal);
            AssetDatabase.CreateAsset(body, Root + "/M_Rifle_Body.mat");
            plain = new Material(Shader.Find("Standard")) { name = "M_Plain" };
            plain.SetColor("_Color", new Color(0.2f, 0.2f, 0.2f, 1f));
            plain.SetFloat("_Glossiness", 0.7f);
            AssetDatabase.CreateAsset(plain, Root + "/M_Plain.mat");

            // meshes as assets (prefabs keep references to them)
            Mesh Save(Mesh m)
            {
                AssetDatabase.CreateAsset(m, Root + "/" + m.name + ".asset");
                return m;
            }
            var receiver = Save(Box("Receiver", new Vector3(-0.025f, -0.06f, -0.25f), new Vector3(0.025f, 0.06f, 0.35f)));
            var barrel = Save(Box("Barrel", new Vector3(-0.012f, -0.012f, 0f), new Vector3(0.012f, 0.012f, 0.4f)));
            var stock = Save(Box("Stock", new Vector3(-0.03f, -0.12f, -0.37f), new Vector3(0.03f, 0.06f, 0f)));
            var mag = Save(Box("Mag", new Vector3(-0.015f, -0.15f, -0.03f), new Vector3(0.015f, 0f, 0.03f)));
            boxMesh = Save(Box("AttachmentBox", new Vector3(-0.02f, -0.02f, -0.06f), new Vector3(0.02f, 0.02f, 0.06f)));

            zUpMesh = Save(Box("ZUpBox", new Vector3(-0.02f, -0.06f, 0f), new Vector3(0.03f, 0.05f, 0.09f)));   // 9 cm high, along its own Z

            // Rifle: parts (receiver, barrel, stock, magazine), a Muzzle point, a LOD 1 copy and a hidden part (both left out)
            var r = new GameObject("PF_Rifle_Test");
            Part(r.transform, "Receiver", receiver, body, Vector3.zero);
            Part(r.transform, "Barrel", barrel, plain, new Vector3(0, 0, 0.35f));
            Part(r.transform, "Stock", stock, body, new Vector3(0, 0, -0.25f));
            Part(r.transform, "Magazine", mag, body, new Vector3(0, -0.06f, 0.1f));
            var muzzle = new GameObject("Muzzle");
            muzzle.transform.SetParent(r.transform, false);
            muzzle.transform.localPosition = new Vector3(0, 0, 0.75f);
            var lod1 = Part(r.transform, "Receiver_LOD1", receiver, body, Vector3.zero);
            var lodGroup = r.AddComponent<LODGroup>();
            lodGroup.SetLODs(new[]
            {
                new LOD(0.5f, r.GetComponentsInChildren<Renderer>().Where(x => x.gameObject != lod1).ToArray()),
                new LOD(0.1f, new Renderer[] { lod1.GetComponent<Renderer>() }),
            });
            Part(r.transform, "Hidden", receiver, body, Vector3.up).SetActive(false);
            rifle = PrefabUtility.SaveAsPrefabAsset(r, Root + "/PF_Rifle_Test.prefab");
            Object.DestroyImmediate(r);

            // Pistol: a SkinnedMeshRenderer with root, slide and magazine bones
            var p = new GameObject("SK_Pistol_Test");
            var rootBone = new GameObject("root").transform;
            rootBone.SetParent(p.transform, false);
            var slide = new GameObject("slide").transform;
            slide.SetParent(rootBone, false);
            slide.localPosition = new Vector3(0, 0.03f, 0);
            var magBone = new GameObject("magazine").transform;
            magBone.SetParent(rootBone, false);
            magBone.localPosition = new Vector3(0, -0.05f, -0.06f);
            var skinMesh = Box("PistolBody", new Vector3(-0.015f, -0.1f, -0.09f), new Vector3(0.015f, 0.05f, 0.1f));
            var bones = new[] { rootBone, slide, magBone };
            skinMesh.bindposes = bones.Select(b => b.worldToLocalMatrix * p.transform.localToWorldMatrix).ToArray();
            var weights = new BoneWeight[skinMesh.vertexCount];
            var verts = skinMesh.vertices;
            for (int i = 0; i < weights.Length; i++)
                weights[i] = new BoneWeight { boneIndex0 = verts[i].y > 0.02f ? 1 : verts[i].y < -0.05f ? 2 : 0, weight0 = 1f };
            skinMesh.boneWeights = weights;
            Save(skinMesh);
            var smrObject = new GameObject("PistolMesh");
            smrObject.transform.SetParent(p.transform, false);
            var smr = smrObject.AddComponent<SkinnedMeshRenderer>();
            smr.sharedMesh = skinMesh;
            smr.bones = bones;
            smr.rootBone = rootBone;
            smr.sharedMaterial = plain;
            ZUp(p);
            pistol = PrefabUtility.SaveAsPrefabAsset(p, Root + "/SK_Pistol_Test.prefab");
            Object.DestroyImmediate(p);

            foreach (var c in Categories.All.Where(Categories.IsAttachment))
            {
                var a = new GameObject("PF_" + c + "_Test");
                a.AddComponent<MeshFilter>().sharedMesh = c == Category.Scopes || c == Category.Grips ? zUpMesh : boxMesh;
                a.AddComponent<MeshRenderer>().sharedMaterial = plain;
                if (c == Category.Scopes) a.transform.localRotation = Quaternion.Euler(-89.98f, 0f, 0f);
                if (c == Category.Grips) a.transform.localRotation = Quaternion.Euler(-90f, 0f, 0f);
                if (c == Category.Grips) a.transform.localScale = new Vector3(0.5f, 1.5f, 0.8f);
                attachments[c] = PrefabUtility.SaveAsPrefabAsset(a, Root + "/PF_" + c + "_Test.prefab");
                Object.DestroyImmediate(a);
            }
            AssetDatabase.SaveAssets();
        }

        [OneTimeTearDown]
        public void TearDown()
        {
            var settings = TriaxisArmorySettings.instance;
            settings.WeaponPartsAsBones = partsAsBones;
            settings.ExportTextures = exportTextures;
            settings.WeaponForwardAxis = weaponAxis;
            TriaxisArmoryCommands.ForgetPending();
            Bridge.OverrideDir = null;
            Environment.SetEnvironmentVariable("TRIAXIS_ARMORY_BRIDGE", null);
            AssetDatabase.DeleteAsset(Root);
        }

        // ------------------------------------------------------------------------------------------------------------
        [Test]
        public void Rifle_PartsBecomeBones_Lod1AndHiddenLeftOut()
        {
            var item = TriaxisArmoryExtract.Build(rifle, true, TriaxisArmorySettings.instance);
            Assert.AreEqual(4, item.Parts.Count, "receiver, barrel, stock, magazine (not LOD 1, not the hidden part): " +
                                                 string.Join(", ", item.Parts.Select(x => x.Name)));
            Assert.IsTrue(item.Skeletal, "a weapon of several parts gets bones");
            CollectionAssert.IsSubsetOf(new[] { "PF_Rifle_Test", "Receiver", "Barrel", "Stock", "Magazine" }, item.Bones.Select(b => b.Name).ToArray());
            Assert.AreEqual("Muzzle", item.Sockets.Single().Name);
            Assert.AreEqual(0.75, item.Sockets[0].Position[2], 1e-4);
            var magazine = item.Parts.First(x => x.Name == "Magazine");
            Assert.AreEqual(item.Bones.FindIndex(b => b.Name == "Magazine"), magazine.RigidBone, "the magazine moves with its own bone");
        }

        [Test]
        public void Rifle_PartsAsBonesOff_IsOneStaticMesh()
        {
            var settings = TriaxisArmorySettings.instance;
            settings.WeaponPartsAsBones = false;
            try
            {
                var item = TriaxisArmoryExtract.Build(rifle, true, settings);
                Assert.IsFalse(item.Skeletal);
                Assert.AreEqual(4, item.Parts.Count);
            }
            finally
            {
                settings.WeaponPartsAsBones = true;
            }
        }

        [Test]
        public void Item_StandsAsInAnEmptyScene()
        {
            foreach (var asset in new[] { rifle, pistol, attachments[Category.Scopes], attachments[Category.Grips], attachments[Category.Muzzles] })
            {
                var go = (GameObject)PrefabUtility.InstantiatePrefab(asset);
                var item = TriaxisArmoryExtract.Build(asset, asset == rifle || asset == pistol, TriaxisArmorySettings.instance);
                var shown = go.GetComponentsInChildren<MeshRenderer>().Where(r => r.name != "Receiver_LOD1").Select(r => r.bounds).ToList();
                if (asset == pistol) shown.Add(new Bounds(new Vector3(0f, -0.025f, 0.005f), new Vector3(0.03f, 0.15f, 0.19f)));   // its box, as it is made
                Object.DestroyImmediate(go);
                var bounds = shown[0];
                foreach (var one in shown) bounds.Encapsulate(one);
                for (int axis = 0; axis < 3; axis++)
                {
                    var values = item.Parts.SelectMany(p => p.Positions.Where((_, i) => i % 3 == axis)).ToList();
                    Assert.AreEqual(bounds.min[axis], values.Min(), 1e-4, asset.name + ", lowest " + "xyz"[axis]);
                    Assert.AreEqual(bounds.max[axis], values.Max(), 1e-4, asset.name + ", highest " + "xyz"[axis]);
                }
            }
        }

        [Test]
        public void Attachment_NeverGetsPartBones()
        {
            var item = TriaxisArmoryExtract.Build(attachments[Category.Scopes], false, TriaxisArmorySettings.instance);
            Assert.IsFalse(item.Skeletal);
            Assert.AreEqual(1, item.Parts.Count);
        }

        [Test]
        public void Materials_StandardShader()
        {
            var item = TriaxisArmoryExtract.Build(rifle, true, TriaxisArmorySettings.instance);
            var bodyMaterial = item.Materials.First(m => m.Name == "M_Rifle_Body");
            CollectionAssert.IsSubsetOf(new[] { "base_color", "normal", "metallic_smoothness" }, bodyMaterial.Textures.Keys.ToArray());
            Assert.AreEqual("opaque", bodyMaterial.Values.Str("blend_mode"));
            var plainMaterial = item.Materials.First(m => m.Name == "M_Plain");
            Assert.AreEqual(0.3, plainMaterial.Values.Num("roughness_value"), 1e-4, "roughness = 1 - smoothness");
            Assert.IsTrue(plainMaterial.Values.Has("base_color_value"));
            Assert.AreEqual(2, item.Materials.Count, "one group per material, shared by the parts that use it");
        }

        [Test]
        public void Glow_GoesToBlenderAndBackTheSame()
        {
            var shaders = new List<Shader> { Shader.Find("Standard") };
            // URP and HDRP mark their glow [HDR]: the same number means another color there
            shaders.Add(ShaderUtil.CreateShaderAsset("Shader \"Hidden/TriaxisArmoryHdrGlow\" { Properties { [HDR] _EmissionColor(\"G\", Color) = (0,0,0,1) } SubShader { Pass { CGPROGRAM\n" +
                "#pragma vertex vert\n#pragma fragment frag\n#pragma shader_feature _EMISSION\n#include \"UnityCG.cginc\"\nfloat4 _EmissionColor;\n" +
                "float4 vert(float4 v : POSITION) : SV_POSITION { return UnityObjectToClipPos(v); }\nfloat4 frag() : SV_Target {\n#ifdef _EMISSION\nreturn _EmissionColor;\n#endif\nreturn 0; }\nENDCG } } }"));
            var glow = new Color(0.5f, 0.25f, 2f, 1f);
            foreach (var shader in shaders)
            {
                var m = new Material(shader) { name = "Glow" };
                m.SetColor("_EmissionColor", glow);
                m.EnableKeyword("_EMISSION");
                var values = (float[])TriaxisArmoryMaterials.Describe(m, TriaxisArmorySettings.instance, new List<string>()).Values["emissive_value"];
                bool linear = shader != shaders[0] && QualitySettings.activeColorSpace == ColorSpace.Linear;
                Assert.AreEqual(linear ? 0.5f : 0.2140f, values[0], 1e-3f, shader.name);
                Assert.Greater(values[2], 1.9f, "brighter than white stays brighter than white");

                var back = new Material(shader);
                TriaxisArmorySentMaterials.SetGlow(back, new Color(values[0], values[1], values[2], 1f), "_EmissionColor");
                var same = back.GetColor("_EmissionColor");
                for (int i = 0; i < 3; i++) Assert.AreEqual(glow[i], same[i], 1e-3f, shader.name + " channel " + i);
                Object.DestroyImmediate(m);
                Object.DestroyImmediate(back);
            }
        }

        [Test]
        public void Pistol_SkinnedMeshComesWithItsSkeleton()
        {
            var item = TriaxisArmoryExtract.Build(pistol, true, TriaxisArmorySettings.instance);
            Assert.IsTrue(item.Skeletal);
            CollectionAssert.IsSubsetOf(new[] { "root", "slide", "magazine" }, item.Bones.Select(b => b.Name).ToArray());
            var part = item.Parts.Single();
            Assert.IsNotNull(part.SkinCounts);
            int slide = item.Bones.FindIndex(b => b.Name == "slide");
            Assert.IsTrue(part.SkinBones.Contains(slide), "the slide's vertices are weighted to the slide bone");
            foreach (var b in item.Bones.Where(b => b.Parent >= 0)) Assert.Less(b.Parent, item.Bones.IndexOf(b), "parents first");
        }

        [Test]
        public void Selection_OnlyModelsPrefabsAndMeshes()
        {
            Assert.IsTrue(TriaxisArmoryExtract.HasExportable(new Object[] { rifle }));
            Assert.IsTrue(TriaxisArmoryExtract.HasExportable(new Object[] { boxMesh }));
            Assert.IsFalse(TriaxisArmoryExtract.HasExportable(new Object[] { body }));
            Assert.IsFalse(TriaxisArmoryExtract.HasExportable(new Object[] { AssetDatabase.LoadAssetAtPath<DefaultAsset>(Root) }));
            var notes = new List<string>();
            var list = TriaxisArmoryExtract.Exportable(new Object[] { rifle, rifle, body }, notes);
            Assert.AreEqual(1, list.Count, "each asset once");
            Assert.AreEqual(1, notes.Count, "the material is named as left out");
        }

        [Test]
        public void Menu_HasTheEntriesInOrder()
        {
            var entries = typeof(TriaxisArmorySettings).Assembly.GetTypes()
                .SelectMany(t => t.GetMethods(System.Reflection.BindingFlags.Static | System.Reflection.BindingFlags.NonPublic | System.Reflection.BindingFlags.Public))
                .SelectMany(m => m.GetCustomAttributes(typeof(MenuItem), false).Cast<MenuItem>())
                .Where(a => !a.validate)
                .OrderBy(a => a.priority)
                .Select(a => a.menuItem.Replace("Assets/TriaxisArmory/", "").Replace("GameObject/TriaxisArmory/", "Hierarchy: "))
                .ToArray();
            CollectionAssert.AreEqual(new[]
            {
                "Hierarchy: Add Weapons from Blender...", "Hierarchy: Remove Weapons from Blender",
                "Export Weapons to Blender", "Export Scopes to Blender", "Export Lasers∕Lights to Blender",
                "Export Underbarrels to Blender", "Export Stocks to Blender", "Export Grips to Blender",
                "Export Muzzles to Blender", "Export Other to Blender",
                "Add Weapons from Blender...", "Remove Weapons from Blender", "Settings...", "Help...",
            }, entries);
        }

        [Test]
        public void Send_RequestOnly_WritesExportAndRequest()
        {
            string blend = Path.Combine(bridge, "..", "RequestOnly.blend");
            var sent = TriaxisArmoryCommands.Send(new Object[] { rifle, pistol }, Category.Weapons, blend, Delivery.RequestOnly, false);
            Assert.IsTrue(sent.Ok, sent.Message);
            Assert.AreEqual(2, sent.Export.Items);
            var request = Bridge.ReadJson(sent.RequestPath);
            Assert.AreEqual("weapons", request.Str("category"));
            Assert.AreEqual(0, (int)request.Num("target_pid"));
            var manifest = Bridge.ReadJson(sent.Export.Manifest);
            Assert.AreEqual("unity", manifest.Str("source"));
            var items = manifest.List("items").Cast<JObject>().ToList();
            Assert.AreEqual("skeletal", items[0].Str("type"));
            Assert.IsTrue(items[0].Str("asset").StartsWith("unity:"), items[0].Str("asset"));
            foreach (var item in items) Assert.IsTrue(File.Exists(Path.Combine(sent.Export.Folder, item.Str("mesh_file"))));
        }

        [Test]
        public void Blender_RoundTrip()
        {
            string exe = TriaxisArmorySettings.instance.ResolveBlender();
            if (exe == null) Assert.Ignore("Blender is not installed: round trip skipped");
            if (!File.Exists(TriaxisArmoryCommands.LaunchScript)) Assert.Fail("the add-on is missing: " + TriaxisArmoryCommands.LaunchScript);
            string blend = Path.GetFullPath(Path.Combine("Temp", "TriaxisArmoryTest", "Unity Round Trip.blend"));
            if (File.Exists(blend)) File.Delete(blend);

            void SendAndImport(Category category, params Object[] assets)
            {
                var sent = TriaxisArmoryCommands.Send(assets, category, blend, Delivery.RequestOnly, false);
                Assert.IsTrue(sent.Ok, sent.Message);
                var result = TriaxisArmoryCommands.RunBackgroundAndWait(sent, blend, 300, out string message);
                Assert.IsNotNull(result, message);
                Assert.IsTrue(result.Bool("ok"), category + ": " + message);
            }

            SendAndImport(Category.Weapons, rifle, pistol);
            foreach (var pair in attachments) SendAndImport(pair.Key, pair.Value);

            string report = Path.GetFullPath(Path.Combine("Temp", "TriaxisArmoryTest", "selftest_report.json"));
            string selftest = Path.Combine(TriaxisArmoryCommands.AddonDir, "triaxis_armory_selftest.py");
            using (var p = System.Diagnostics.Process.Start(new System.Diagnostics.ProcessStartInfo(exe,
                       "-b --factory-startup \"" + blend + "\" --python \"" + selftest + "\" -- --report \"" + report + "\"")
                   { UseShellExecute = false, CreateNoWindow = true }))
            {
                Assert.IsTrue(p.WaitForExit(300000), "the self test did not finish");
            }
            var r = Bridge.ReadJson(report);
            Assert.IsNotNull(r, "no self test report");
            Assert.AreEqual(0, r.List("problems").Count, string.Join(" | ", r.List("problems")));
            var weapons = r.List("weapons").Cast<JObject>().ToList();
            Assert.AreEqual(2, weapons.Count);
            var rifleReport = weapons.First(w => w.Str("name") == "Rifle_Test");
            Assert.AreEqual("muzzle socket", rifleReport.Str("forward_from"));
            Assert.Less((double)rifleReport.List("forward")[1], -0.99, "Unity +Z is Blender -Y");
            Assert.AreEqual(14, (int)r.Num("copies_total"), "7 attachments on each of 2 weapons");
            Assert.Greater((int)r.Num("textured_materials"), 0);
        }
    }
}
