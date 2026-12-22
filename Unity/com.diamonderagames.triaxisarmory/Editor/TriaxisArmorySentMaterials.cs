// TriaxisArmory for Unity - Diamond Era Games
// The materials of a character that came from Blender. In this order: the project's own material it was exported from, the
// one project material with the same name, one an earlier send made (never rewritten: it is yours by now), else a new one
// for the project's render pipeline (Built-in Standard, URP Lit, HDRP Lit) with the images its Principled BSDF reads.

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
    internal enum Pipeline
    {
        BuiltIn,
        Universal,
        HighDefinition,
        /// <summary>Somebody's own: its default material's shader, by property names.</summary>
        Other,
    }

    internal sealed class TriaxisArmorySentMaterials
    {
        /// <summary>A glow counts in baked light; the flag's name changed between Unity versions.</summary>
        const MaterialGlobalIlluminationFlags Baked = (MaterialGlobalIlluminationFlags)2;

        readonly SendFile send;
        readonly string folder;
        readonly List<string> messages;
        readonly Dictionary<string, Texture2D> textures = new Dictionary<string, Texture2D>();

        public TriaxisArmorySentMaterials(SendFile send, string folder, List<string> messages)
        {
            this.send = send;
            this.folder = folder;
            this.messages = messages;
        }

        public static Pipeline ActivePipeline
        {
            get
            {
                var asset = GraphicsSettings.currentRenderPipeline;
                if (asset == null) return Pipeline.BuiltIn;
                string name = asset.GetType().Name;
                if (name.IndexOf("Universal", StringComparison.Ordinal) >= 0) return Pipeline.Universal;
                return name.IndexOf("HDRender", StringComparison.Ordinal) >= 0 ? Pipeline.HighDefinition : Pipeline.Other;
            }
        }

        public Material Find(SendMaterial sent)
        {
            var own = TriaxisArmoryAssets.Load(sent.EngineAsset) as Material;
            if (own != null) return own;
            var same = ProjectMaterial(sent.Name);
            if (same != null) return same;
            string path = folder + "/Materials/" + Files.SafeName(sent.Name) + ".mat";
            var made = AssetDatabase.LoadAssetAtPath<Material>(path);
            if (made != null) return made;
            made = Make(sent);
            made.name = Path.GetFileNameWithoutExtension(path);
            TriaxisArmoryAssets.MakeFolder(folder + "/Materials");
            AssetDatabase.CreateAsset(made, path);
            return made;
        }

        /// <summary>The one project material with this name. Names Blender hands out by itself ("Material.001") never count.</summary>
        Material ProjectMaterial(string name)
        {
            if (string.IsNullOrEmpty(name) || name.StartsWith("Material", StringComparison.Ordinal)) return null;
            Material found = null;
            foreach (string guid in AssetDatabase.FindAssets("t:Material", new[] { "Assets" }))
            {
                string path = AssetDatabase.GUIDToAssetPath(guid);
                if (path.StartsWith(folder + "/", StringComparison.OrdinalIgnoreCase)) continue;
                if (path.EndsWith(".mat", StringComparison.OrdinalIgnoreCase) && Clean(Path.GetFileNameWithoutExtension(path)) != name) continue;
                foreach (var one in AssetDatabase.LoadAllAssetsAtPath(path).OfType<Material>())   // a model holds its own ones
                {
                    if (Clean(one.name) != name || one == found) continue;
                    if (found != null) return null;   // two of them: neither
                    found = one;
                }
            }
            return found;
        }

        /// <summary>The name as Blender sends it.</summary>
        static string Clean(string name) => System.Text.RegularExpressions.Regex.Replace(name, "[^A-Za-z0-9_\\-]+", "_").Trim('_');

        // ------------------------------------------------------------------------------------------------------------
        // A new material
        // ------------------------------------------------------------------------------------------------------------
        Material Make(SendMaterial sent)
        {
            var pipeline = ActivePipeline;
            Shader shader = null;
            if (pipeline == Pipeline.Universal) shader = Shader.Find("Universal Render Pipeline/Lit");
            if (pipeline == Pipeline.HighDefinition) shader = Shader.Find("HDRP/Lit");
            if (pipeline == Pipeline.Other && GraphicsSettings.currentRenderPipeline.defaultMaterial != null) shader = GraphicsSettings.currentRenderPipeline.defaultMaterial.shader;
            if (shader == null) shader = Shader.Find("Standard");
            var m = new Material(shader);
            string name = Files.SafeName(sent.Name);

            bool cutout = sent.BlendMode == "masked", through = sent.BlendMode == "translucent";
            Color color = Gamma(sent.BaseColor, 1f);
            Texture2D baseMap;
            sent.Textures.TryGetValue("base_color", out var baseImage);
            sent.Textures.TryGetValue("alpha", out var alphaImage);
            if (baseImage != null) color = Color.white;
            if (alphaImage != null && (baseImage == null || alphaImage.File != baseImage.File || alphaImage.Channel != "a" || alphaImage.Invert))
                baseMap = Packed(name + "_BaseColor", true, Image(baseImage), baseImage == null ? color : Color.white, Image(alphaImage), alphaImage);
            else baseMap = baseImage != null ? Texture(baseImage, "base_color") : null;
            if (alphaImage != null && baseImage == null) color = Color.white;   // the color is in the packed image
            if (through && alphaImage == null) color.a = Mathf.Clamp01((float)sent.Alpha);

            sent.Textures.TryGetValue("normal", out var normalImage);
            Texture2D normal = normalImage != null ? Texture(normalImage, "normal") : null;
            sent.Textures.TryGetValue("roughness", out var roughImage);
            sent.Textures.TryGetValue("metallic", out var metalImage);
            Texture2D surface = roughImage != null || metalImage != null
                ? Surface(name + (pipeline == Pipeline.HighDefinition ? "_MaskMap" : "_MetallicSmoothness"), sent, metalImage, roughImage, pipeline == Pipeline.HighDefinition)
                : null;
            sent.Textures.TryGetValue("emissive", out var glowImage);
            Texture2D glow = glowImage != null ? Texture(glowImage, "emissive") : null;
            Color glowColor = glow != null ? Color.white : new Color((float)sent.Emissive[0], (float)sent.Emissive[1], (float)sent.Emissive[2]);
            glowColor *= (float)sent.EmissiveStrength;
            glowColor.a = 1f;
            bool glows = glowColor.maxColorComponent > 0.001f && sent.EmissiveStrength > 0.0;

            SetColor(m, color, "_BaseColor", "_Color");
            SetTexture(m, baseMap, "_BaseColorMap", "_BaseMap", "_MainTex");
            SetFloat(m, "_Metallic", (float)sent.Metallic);
            float smoothness = 1f - Mathf.Clamp01((float)sent.Roughness);
            SetFloat(m, "_Smoothness", surface != null ? 1f : smoothness);
            SetFloat(m, "_Glossiness", surface != null ? 1f : smoothness);
            if (pipeline == Pipeline.HighDefinition)
            {
                if (normal != null)
                {
                    SetTexture(m, normal, "_NormalMap");
                    m.EnableKeyword("_NORMALMAP");
                    m.EnableKeyword("_NORMALMAP_TANGENT_SPACE");
                }
                if (surface != null)
                {
                    SetTexture(m, surface, "_MaskMap");
                    m.EnableKeyword("_MASKMAP");
                }
                if (glows)
                {
                    SetTexture(m, glow, "_EmissiveColorMap");
                    SetGlow(m, glowColor, "_EmissiveColor");
                    SetFloat(m, "_EmissiveExposureWeight", 0f);   // as bright as in Blender, by day too
                    if (glow != null) m.EnableKeyword("_EMISSIVE_COLOR_MAP");
                    m.globalIlluminationFlags = Baked;
                }
                SetFloat(m, "_AlphaCutoffEnable", cutout ? 1f : 0f);
                SetFloat(m, "_AlphaCutoff", 0.5f);
                SetFloat(m, "_SurfaceType", through ? 1f : 0f);
                SetFloat(m, "_DoubleSidedEnable", sent.TwoSided ? 1f : 0f);
                ValidateHighDefinition(m);
                return m;
            }
            if (normal != null)
            {
                SetTexture(m, normal, "_BumpMap");
                m.EnableKeyword("_NORMALMAP");
            }
            if (surface != null)
            {
                SetTexture(m, surface, "_MetallicGlossMap");
                SetFloat(m, "_GlossMapScale", 1f);
                m.EnableKeyword(pipeline == Pipeline.BuiltIn ? "_METALLICGLOSSMAP" : "_METALLICSPECGLOSSMAP");
            }
            if (glows)
            {
                SetTexture(m, glow, "_EmissionMap");
                SetGlow(m, glowColor, "_EmissionColor");
                m.EnableKeyword("_EMISSION");
                m.globalIlluminationFlags = Baked;
            }
            SetFloat(m, "_Cutoff", 0.5f);
            if (sent.TwoSided)
            {
                SetFloat(m, "_Cull", (float)CullMode.Off);
                m.doubleSidedGI = true;
            }
            if (cutout)
            {
                SetFloat(m, "_AlphaClip", 1f);
                SetFloat(m, "_Mode", 1f);
                m.EnableKeyword("_ALPHATEST_ON");
                m.SetOverrideTag("RenderType", "TransparentCutout");
                m.renderQueue = (int)RenderQueue.AlphaTest;
            }
            else if (through)
            {
                bool standard = pipeline == Pipeline.BuiltIn;
                SetFloat(m, "_Surface", 1f);
                SetFloat(m, "_Mode", 3f);
                SetFloat(m, "_SrcBlend", (float)(standard ? BlendMode.One : BlendMode.SrcAlpha));
                SetFloat(m, "_DstBlend", (float)BlendMode.OneMinusSrcAlpha);
                SetFloat(m, "_SrcBlendAlpha", (float)BlendMode.One);
                SetFloat(m, "_DstBlendAlpha", (float)BlendMode.OneMinusSrcAlpha);
                SetFloat(m, "_ZWrite", 0f);
                m.EnableKeyword(standard ? "_ALPHAPREMULTIPLY_ON" : "_SURFACE_TYPE_TRANSPARENT");
                m.SetOverrideTag("RenderType", "Transparent");
                m.renderQueue = (int)RenderQueue.Transparent;
            }
            return m;
        }

        /// <summary>HDRP works out a material's passes and keywords itself (its assembly is only there in HDRP projects).</summary>
        static void ValidateHighDefinition(Material m)
        {
            var type = Type.GetType("UnityEngine.Rendering.HighDefinition.HDMaterial, Unity.RenderPipelines.HighDefinition.Runtime");
            var validate = type?.GetMethod("ValidateMaterial", new[] { typeof(Material) });
            validate?.Invoke(null, new object[] { m });
        }

        static Color Gamma(double[] linear, float alpha) =>
            new Color((float)UnitySpace.LinearToGamma(linear[0]), (float)UnitySpace.LinearToGamma(linear[1]), (float)UnitySpace.LinearToGamma(linear[2]), alpha);

        static void SetFloat(Material m, string property, float value)
        {
            if (m.HasProperty(property)) m.SetFloat(property, value);
        }

        static void SetColor(Material m, Color value, params string[] properties)
        {
            foreach (string property in properties)
                if (m.HasProperty(property)) m.SetColor(property, value);
        }

        /// <summary>A linear color, as the shader's property wants it.</summary>
        internal static void SetGlow(Material m, Color value, string property)
        {
            if (!m.HasProperty(property)) return;
            m.SetColor(property, TriaxisArmoryMaterials.IsLinear(m, property) ? value :
                new Color(Mathf.LinearToGammaSpace(value.r), Mathf.LinearToGammaSpace(value.g), Mathf.LinearToGammaSpace(value.b), value.a));
        }

        static void SetTexture(Material m, Texture2D value, params string[] properties)
        {
            if (value == null) return;
            foreach (string property in properties)
                if (m.HasProperty(property)) m.SetTexture(property, value);
        }

        // ------------------------------------------------------------------------------------------------------------
        // Images
        // ------------------------------------------------------------------------------------------------------------
        string Sent(SendTexture texture) => Path.Combine(send.Dir, "textures", texture.File);

        Texture2D Texture(SendTexture sent, string kind)
        {
            string key = sent.File + "|" + (kind == "normal");
            if (textures.TryGetValue(key, out var known)) return known;
            Texture2D result = null;
            if (File.Exists(Sent(sent)))
                result = Import(folder + "/Textures/" + Files.SafeName(sent.File), File.ReadAllBytes(Sent(sent)), kind == "normal", sent.Srgb && kind != "normal", sent.DirectX);
            else messages.Add("The texture " + sent.File + " did not arrive.");
            textures[key] = result;
            return result;
        }

        static Texture2D Import(string path, byte[] bytes, bool isNormal, bool srgb, bool directX)
        {
            TriaxisArmoryAssets.MakeFolder(Path.GetDirectoryName(path).Replace('\\', '/'));
            bool there = File.Exists(path);
            if (there && File.ReadAllBytes(path).SequenceEqual(bytes)) return AssetDatabase.LoadAssetAtPath<Texture2D>(path);
            File.WriteAllBytes(path, bytes);
            AssetDatabase.ImportAsset(path, ImportAssetOptions.ForceSynchronousImport);
            if (!there && AssetImporter.GetAtPath(path) is TextureImporter importer)   // later its settings are yours
            {
                importer.textureType = isNormal ? TextureImporterType.NormalMap : TextureImporterType.Default;
                importer.flipGreenChannel = isNormal && directX;
                importer.sRGBTexture = srgb;
                importer.GetSourceTextureWidthAndHeight(out int width, out int height);
                int size = 2048;
                while (size < Mathf.Max(width, height) && size < 16384) size *= 2;
                importer.maxTextureSize = size;   // its full size
                importer.SaveAndReimport();
            }
            return AssetDatabase.LoadAssetAtPath<Texture2D>(path);
        }

        sealed class Pixels
        {
            public int Width, Height;
            public Color32[] Data;
            public bool Srgb;

            public Color32 At(int x, int y, int width, int height) => Data[y * Height / height * Width + x * Width / width];
        }

        readonly Dictionary<string, Pixels> images = new Dictionary<string, Pixels>();

        Pixels Image(SendTexture sent)
        {
            if (sent == null) return null;
            if (images.TryGetValue(sent.File, out var known)) return known;
            Pixels result = null;
            var texture = new Texture2D(2, 2, TextureFormat.RGBA32, false, true);
            try
            {
                if (File.Exists(Sent(sent)) && texture.LoadImage(File.ReadAllBytes(Sent(sent)), false))
                    result = new Pixels { Width = texture.width, Height = texture.height, Data = texture.GetPixels32(), Srgb = sent.Srgb };
                else messages.Add("The texture " + sent.File + " could not be read.");
            }
            finally
            {
                Object.DestroyImmediate(texture);
            }
            images[sent.File] = result;
            return result;
        }

        /// <summary>One channel as Blender reads it into a number socket: 0 to 255, per image value.</summary>
        static byte[] Channel(Pixels image, SendTexture sent)
        {
            var table = new byte[256];
            for (int i = 0; i < 256; i++)
            {
                float v = i / 255f;
                if (image != null && image.Srgb && sent.Channel != "a") v = BlenderSpace.GammaToLinear(v);
                if (sent.Invert) v = 1f - v;
                table[i] = (byte)Mathf.RoundToInt(v * 255f);
            }
            return table;
        }

        static byte Pick(Color32 c, string channel) => channel == "g" ? c.g : channel == "b" ? c.b : channel == "a" ? c.a : c.r;

        /// <summary>Metal in red, smoothness in alpha (HDRP's mask map: no occlusion darkening in green, no detail in blue).</summary>
        Texture2D Surface(string name, SendMaterial sent, SendTexture metalImage, SendTexture roughImage, bool mask)
        {
            Pixels metal = Image(metalImage), rough = Image(roughImage);
            if (metal == null && rough == null) return null;
            int width = Mathf.Max(metal?.Width ?? 1, rough?.Width ?? 1), height = Mathf.Max(metal?.Height ?? 1, rough?.Height ?? 1);
            byte[] metalTable = metal != null ? Channel(metal, metalImage) : null, roughTable = rough != null ? Channel(rough, roughImage) : null;
            byte flatMetal = (byte)Mathf.RoundToInt(Mathf.Clamp01((float)sent.Metallic) * 255f), flatRough = (byte)Mathf.RoundToInt(Mathf.Clamp01((float)sent.Roughness) * 255f);
            return Write(name, false, width, height, (x, y) =>
            {
                byte m = metal != null ? metalTable[Pick(metal.At(x, y, width, height), metalImage.Channel)] : flatMetal;
                byte r = rough != null ? roughTable[Pick(rough.At(x, y, width, height), roughImage.Channel)] : flatRough;
                return new Color32(m, mask ? (byte)255 : m, mask ? (byte)0 : m, (byte)(255 - r));
            });
        }

        /// <summary>The base color with the alpha image in its alpha channel.</summary>
        Texture2D Packed(string name, bool srgb, Pixels color, Color flat, Pixels alpha, SendTexture alphaImage)
        {
            if (alpha == null && color == null) return null;
            int width = Mathf.Max(color?.Width ?? 1, alpha?.Width ?? 1), height = Mathf.Max(color?.Height ?? 1, alpha?.Height ?? 1);
            byte[] table = alpha != null ? Channel(alpha, alphaImage) : null;
            Color32 even = flat;
            return Write(name, srgb, width, height, (x, y) =>
            {
                Color32 c = color != null ? color.At(x, y, width, height) : even;
                c.a = alpha != null ? table[Pick(alpha.At(x, y, width, height), alphaImage.Channel)] : (byte)255;
                return c;
            });
        }

        Texture2D Write(string name, bool srgb, int width, int height, Func<int, int, Color32> pixel)
        {
            var data = new Color32[width * height];
            for (int y = 0; y < height; y++)
                for (int x = 0; x < width; x++) data[y * width + x] = pixel(x, y);
            var texture = new Texture2D(width, height, TextureFormat.RGBA32, false, true);
            try
            {
                texture.SetPixels32(data);
                return Import(folder + "/Textures/" + name + ".png", texture.EncodeToPNG(), false, srgb, false);
            }
            finally
            {
                Object.DestroyImmediate(texture);
            }
        }
    }
}
