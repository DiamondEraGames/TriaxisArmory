// TriaxisArmory for Unity - Diamond Era Games
// A Unity material as the Blender add-on rebuilds it (a Principled BSDF): which texture is which, and the values.
// Knows the Built-in Standard shaders, URP Lit / Simple Lit and HDRP Lit by their property names; any other shader by
// the names of its texture properties.

using System;
using System.Collections.Generic;
using System.IO;
using DiamondEraGames.TriaxisArmory.Core;
using UnityEditor;
using UnityEngine;
using UnityEngine.Rendering;

namespace DiamondEraGames.TriaxisArmory
{
#if UNITY_6000_5_OR_NEWER
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
#endif
    internal static class TriaxisArmoryMaterials
    {
        static readonly string[] BaseMaps = { "_BaseColorMap", "_BaseMap", "_MainTex", "_BaseColorTexture", "_AlbedoMap", "_Albedo", "_DiffuseMap", "_Diffuse" };
        static readonly string[] BaseColors = { "_BaseColor", "_Color", "_TintColor", "_MainColor" };
        static readonly string[] NormalMaps = { "_NormalMap", "_BumpMap", "_NormalTex", "_Normal" };
        static readonly string[] NormalScales = { "_NormalScale", "_BumpScale" };
        static readonly string[] EmissionMaps = { "_EmissiveColorMap", "_EmissionMap", "_EmissiveMap" };
        static readonly string[] EmissionColors = { "_EmissiveColor", "_EmissionColor" };

        /// <summary>Formats Blender reads straight from the file.</summary>
        static readonly HashSet<string> BlenderFormats = new HashSet<string>(StringComparer.OrdinalIgnoreCase)
            { ".png", ".jpg", ".jpeg", ".tga", ".tif", ".tiff", ".exr", ".hdr", ".bmp" };

        static Texture2D Tex(Material m, string name) =>
            m.HasTexture(name) ? m.GetTexture(name) as Texture2D : null;

        static Texture2D FirstTex(Material m, string[] names, out string used)
        {
            foreach (string n in names)
            {
                var t = Tex(m, n);
                if (t != null)
                {
                    used = n;
                    return t;
                }
            }
            used = null;
            return null;
        }

        static bool FirstColor(Material m, string[] names, out Color color, out string used)
        {
            foreach (string n in names)
                if (m.HasProperty(n))
                {
                    color = m.GetColor(n);
                    used = n;
                    return true;
                }
            color = Color.white;
            used = null;
            return false;
        }

        static float Float(Material m, string name, float fallback) => m.HasProperty(name) ? m.GetFloat(name) : fallback;

        /// <summary>
        /// Unity hands a color property that is marked [HDR] to the shader as it is (it is linear already), and turns any
        /// other one from gamma to linear first. The glow is [HDR] in URP and HDRP, and is not in the Standard shader.
        /// </summary>
        internal static bool IsLinear(Material m, string property)
        {
            if (QualitySettings.activeColorSpace != ColorSpace.Linear) return false;
            int i = m.shader.FindPropertyIndex(property);
            return i >= 0 && (m.shader.GetPropertyFlags(i) & ShaderPropertyFlags.HDR) != 0;
        }

        static float[] Linear(Material m, string property, Color c) => IsLinear(m, property)
            ? new[] { c.r, c.g, c.b, c.a }
            : new[] { Mathf.GammaToLinearSpace(c.r), Mathf.GammaToLinearSpace(c.g), Mathf.GammaToLinearSpace(c.b), c.a };

        public static SourceMaterial Describe(Material m, TriaxisArmorySettings settings, List<string> warnings)
        {
            var result = new SourceMaterial
            {
                Slot = m.name,
                Name = m.name,
                Id = TriaxisArmoryExtract.Identity(m),
            };
            var used = new HashSet<string>();
            void Put(string kind, Texture2D texture, string property)
            {
                if (texture == null || result.Textures.ContainsKey(kind)) return;
                var source = Texture(texture, kind == "normal", settings, warnings);
                if (source == null) return;
                result.Textures[kind] = source;
                if (property != null) used.Add(property);
            }

            // base color
            var baseMap = FirstTex(m, BaseMaps, out string baseProp);
            if (baseMap == null && m.HasProperty("_MainTex")) baseMap = m.mainTexture as Texture2D;
            Put("base_color", baseMap, baseProp);
            bool hasColor = FirstColor(m, BaseColors, out Color tint, out string tintProp);
            if (hasColor)
            {
                if (baseMap != null) result.Values.Add("base_color_tint", Linear(m, tintProp, tint));
                else result.Values.Add("base_color_value", Linear(m, tintProp, tint));
            }

            // normal
            var normal = FirstTex(m, NormalMaps, out string normalProp);
            if (normal != null && IsHeightMap(normal))
            {
                warnings.Add(m.name + ": its normal map is made from a grayscale height map in Unity (left out)");
                normal = null;
            }
            Put("normal", normal, normalProp);
            foreach (string n in NormalScales)
                if (m.HasProperty(n))
                {
                    result.Values.Add("normal_strength", m.GetFloat(n));
                    break;
                }

            // metallic / smoothness
            bool specularSetup = m.shader != null && m.shader.name.IndexOf("Specular", StringComparison.OrdinalIgnoreCase) >= 0
                                 || (m.HasProperty("_WorkflowMode") && Mathf.Approximately(m.GetFloat("_WorkflowMode"), 0f));
            Put("mask_map", Tex(m, "_MaskMap"), "_MaskMap");                                    // HDRP: R metal, G occlusion, A smoothness
            if (specularSetup) Put("smoothness_alpha", Tex(m, "_SpecGlossMap"), "_SpecGlossMap"); // specular RGB, A smoothness
            else Put("metallic_smoothness", Tex(m, "_MetallicGlossMap"), "_MetallicGlossMap");   // R metal, A smoothness
            bool smoothFromAlbedo = m.HasProperty("_SmoothnessTextureChannel") && Mathf.Approximately(m.GetFloat("_SmoothnessTextureChannel"), 1f);
            if (smoothFromAlbedo && result.Textures.ContainsKey("base_color")) result.Values.Add("smoothness_from_base_alpha", true);
            float smoothness = Float(m, "_Smoothness", Float(m, "_Glossiness", -1f));
            if (smoothness >= 0f) result.Values.Add("roughness_value", 1f - smoothness);
            float metallic = Float(m, "_Metallic", -1f);
            if (metallic >= 0f) result.Values.Add("metallic_value", specularSetup ? 0f : metallic);

            // other shaders: their texture properties by name
            foreach (string prop in m.GetTexturePropertyNames())
            {
                if (used.Contains(prop)) continue;
                var t = Tex(m, prop);
                if (t == null) continue;
                string p = prop.ToLowerInvariant();
                if (p.Contains("detail") || p.Contains("parallax") || p.Contains("height") || p.Contains("occlusion") && !p.Contains("rough")) continue;
                if (p.Contains("normal") || p.Contains("bump")) Put("normal", IsHeightMap(t) ? null : t, prop);
                else if (p.Contains("orm") || p.Contains("_arm") || p.Contains("occlusionroughnessmetal")) Put("orm", t, prop);
                else if (p.Contains("mask")) Put("mask_map", t, prop);
                else if (p.Contains("metal") && (p.Contains("smooth") || p.Contains("gloss"))) Put("metallic_smoothness", t, prop);
                else if (p.Contains("rough")) Put("roughness", t, prop);
                else if (p.Contains("smooth") || p.Contains("gloss")) Put("smoothness", t, prop);
                else if (p.Contains("metal")) Put("metallic", t, prop);
                else if (p.Contains("emiss")) continue;   // below, only when emission is on
                else if (p.Contains("albedo") || p.Contains("diffuse") || p.Contains("basecolor") || p.Contains("base_color") || p.Contains("color")) Put("base_color", t, prop);
            }

            // emission, when it is on (HDRP has no switch for it: any color but black glows)
            bool emissionOn = m.IsKeywordEnabled("_EMISSION") || m.HasProperty("_EmissiveColor");
            if (emissionOn && FirstColor(m, EmissionColors, out Color emission, out string glowProp) && emission.maxColorComponent > 0.001f)
            {
                // HDRP with "Use Emission Intensity": the color itself is beside it, the other one is in nits
                if (Float(m, "_UseEmissiveIntensity", 0f) >= 0.5f && m.HasProperty("_EmissiveColorLDR"))
                    emission = m.GetColor(glowProp = "_EmissiveColorLDR");
                var emissionMap = FirstTex(m, EmissionMaps, out string emissionProp);
                Put("emissive", emissionMap, emissionProp);
                result.Values.Add("emissive_value", Linear(m, glowProp, emission));
            }

            // how it blends
            string mode = BlendMode(m);
            result.Values.Add("blend_mode", mode);
            if (mode == "translucent" && hasColor) result.Values.Add("opacity_value", tint.a);
            return result;
        }

        static string BlendMode(Material m)
        {
            if (m.HasProperty("_SurfaceType") && m.GetFloat("_SurfaceType") >= 0.5f) return "translucent";   // HDRP
            if (m.HasProperty("_Surface") && m.GetFloat("_Surface") >= 0.5f) return "translucent";           // URP
            if (m.HasProperty("_Mode") && m.shader != null && m.shader.name.StartsWith("Standard", StringComparison.Ordinal))
            {
                int mode = Mathf.RoundToInt(m.GetFloat("_Mode"));
                if (mode == 1) return "masked";
                if (mode >= 2) return "translucent";
                return "opaque";
            }
            if (m.HasProperty("_AlphaCutoffEnable") && m.GetFloat("_AlphaCutoffEnable") >= 0.5f) return "masked";
            if (m.HasProperty("_AlphaClip") && m.GetFloat("_AlphaClip") >= 0.5f) return "masked";
            if (m.IsKeywordEnabled("_ALPHATEST_ON")) return "masked";
            if (m.renderQueue >= 3000) return "translucent";
            string shader = m.shader != null ? m.shader.name : "";
            if (shader.IndexOf("Transparent", StringComparison.OrdinalIgnoreCase) >= 0) return "translucent";
            if (shader.IndexOf("Cutout", StringComparison.OrdinalIgnoreCase) >= 0) return "masked";
            return "opaque";
        }

        static bool IsHeightMap(Texture2D t)
        {
            var importer = AssetImporter.GetAtPath(AssetDatabase.GetAssetPath(t)) as TextureImporter;
            return importer != null && importer.textureType == TextureImporterType.NormalMap && importer.convertToNormalmap;
        }

        // ------------------------------------------------------------------------------------------------------------
        // Textures: the image file itself when Blender reads its format; else (or to make it smaller) a PNG from Unity
        // ------------------------------------------------------------------------------------------------------------
        public static SourceTexture Texture(Texture2D t, bool isNormal, TriaxisArmorySettings settings, List<string> warnings)
        {
            string assetPath = AssetDatabase.GetAssetPath(t);
            if (string.IsNullOrEmpty(assetPath) || assetPath.StartsWith("Resources/unity_builtin", StringComparison.Ordinal) ||
                assetPath.StartsWith("Library/", StringComparison.Ordinal))
                return null;   // Unity's built-in white/grey/bump textures: the default value does the same
            string file = Path.GetFullPath(assetPath);
            if (!File.Exists(file))
            {
                warnings.Add("texture " + t.name + ": its file " + assetPath + " is missing");
                return null;
            }
            var info = new FileInfo(file);
            int max = settings.MaxTextureSize;
            string ext = Path.GetExtension(file);
            string key = assetPath + "|" + info.Length + "|" + info.LastWriteTimeUtc.Ticks + "|" + max;
            var source = new SourceTexture { Name = t.name, Key = key };
            bool canRead = BlenderFormats.Contains(ext);
            bool tooBig = max > 0 && Mathf.Max(t.width, t.height) > max;
            if (canRead && !tooBig)
            {
                source.File = file;
                return source;
            }
            byte[] png = null;
            if ((ext.Equals(".png", StringComparison.OrdinalIgnoreCase) || ext.Equals(".jpg", StringComparison.OrdinalIgnoreCase) ||
                 ext.Equals(".jpeg", StringComparison.OrdinalIgnoreCase)) && tooBig)
                png = Shrink(File.ReadAllBytes(file), max);
            else if (!canRead && !isNormal)
                png = FromUnity(t, max);
            if (png != null)
            {
                source.Png = png;
                return source;
            }
            if (canRead)
            {
                source.File = file;   // could not make it smaller: send it as it is
                return source;
            }
            warnings.Add("texture " + t.name + " (" + ext + ") is a format Blender cannot read and Unity could not convert it (left out)");
            return null;
        }

        /// <summary>A PNG at most max pixels wide and high (box filter on the CPU; the project's texture is not changed).</summary>
        static byte[] Shrink(byte[] encoded, int max)
        {
            var src = new Texture2D(2, 2, TextureFormat.RGBA32, false, false);
            try
            {
                if (!src.LoadImage(encoded, false)) return null;
                int w = src.width, h = src.height;
                int factor = 1;
                while (Mathf.Max(w / factor, h / factor) > max) factor *= 2;
                if (factor == 1) return src.EncodeToPNG();
                int nw = Mathf.Max(1, w / factor), nh = Mathf.Max(1, h / factor);
                var pixels = src.GetPixels32();
                var output = new Color32[nw * nh];
                for (int y = 0; y < nh; y++)
                    for (int x = 0; x < nw; x++)
                    {
                        int r = 0, g = 0, b = 0, a = 0, n = 0;
                        for (int dy = 0; dy < factor; dy++)
                            for (int dx = 0; dx < factor; dx++)
                            {
                                int sx = x * factor + dx, sy = y * factor + dy;
                                if (sx >= w || sy >= h) continue;
                                var c = pixels[sy * w + sx];
                                r += c.r; g += c.g; b += c.b; a += c.a; n++;
                            }
                        output[y * nw + x] = new Color32((byte)(r / n), (byte)(g / n), (byte)(b / n), (byte)(a / n));
                    }
                var dst = new Texture2D(nw, nh, TextureFormat.RGBA32, false, false);
                try
                {
                    dst.SetPixels32(output);
                    dst.Apply(false, false);
                    return dst.EncodeToPNG();
                }
                finally
                {
                    UnityEngine.Object.DestroyImmediate(dst);
                }
            }
            finally
            {
                UnityEngine.Object.DestroyImmediate(src);
            }
        }

        /// <summary>A PNG of a texture whose file Blender cannot read (PSD, DDS, ...), drawn by Unity's GPU.</summary>
        static byte[] FromUnity(Texture2D t, int max)
        {
            if (SystemInfo.graphicsDeviceType == UnityEngine.Rendering.GraphicsDeviceType.Null) return null;
            int w = t.width, h = t.height;
            while (max > 0 && Mathf.Max(w, h) > max)
            {
                w = Mathf.Max(1, w / 2);
                h = Mathf.Max(1, h / 2);
            }
            var rt = RenderTexture.GetTemporary(w, h, 0, RenderTextureFormat.ARGB32, RenderTextureReadWrite.sRGB);
            var previous = RenderTexture.active;
            var copy = new Texture2D(w, h, TextureFormat.RGBA32, false, false);
            try
            {
                Graphics.Blit(t, rt);
                RenderTexture.active = rt;
                copy.ReadPixels(new Rect(0, 0, w, h), 0, 0, false);
                copy.Apply(false, false);
                return copy.EncodeToPNG();
            }
            catch (Exception)
            {
                return null;
            }
            finally
            {
                RenderTexture.active = previous;
                RenderTexture.ReleaseTemporary(rt);
                UnityEngine.Object.DestroyImmediate(copy);
            }
        }
    }
}
