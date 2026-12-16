// TriaxisArmory for Unity - Diamond Era Games
// Writes one export folder the Blender add-on imports: manifest.json, item_<n>.ckmesh, and textures in the shared
// texture cache (one file per texture version, reused by later exports).

using System;
using System.Collections.Generic;
using System.Globalization;
using System.IO;
using System.Security.Cryptography;
using System.Text;

namespace DiamondEraGames.TriaxisArmory.Core
{
    public sealed class SourceTexture
    {
        public string Name = "";
        /// <summary>The image file on disk (used as is when Blender reads its format), or null when Png holds it.</summary>
        public string File;
        /// <summary>PNG bytes made by Unity (formats Blender cannot read, or a smaller copy), or null.</summary>
        public byte[] Png;
        /// <summary>Identity of this texture version (path + file date + size limit): the cache file name comes from it.</summary>
        public string Key = "";
    }

    public sealed class SourceMaterial
    {
        public string Slot = "";
        public string Id = "";
        public string Name = "";
        /// <summary>base_color, normal, metallic_smoothness, mask_map, smoothness_alpha, smoothness, roughness, metallic, orm, emissive.</summary>
        public Dictionary<string, SourceTexture> Textures = new Dictionary<string, SourceTexture>();
        /// <summary>Everything else the add-on reads (base_color_tint, roughness_value, blend_mode, ...).</summary>
        public JObject Values = new JObject();
    }

    public sealed class SourceItem
    {
        public string Name = "";        // the asset's name
        public string Asset = "";       // identity (stays the same when the asset is renamed or moved)
        public string AssetPath = "";   // for messages
        public List<SourcePart> Parts = new List<SourcePart>();
        public List<SourceBone> Bones = new List<SourceBone>();
        public List<SourceSocket> Sockets = new List<SourceSocket>();
        public List<SourceMaterial> Materials = new List<SourceMaterial>();   // index = material group
        public List<string> Warnings = new List<string>();
        public bool Skeletal => Bones.Count > 0;
    }

    public sealed class ExportOptions
    {
        public Category Category = Category.Weapons;
        public string WeaponForward = "AUTO";       // already in the add-on's axis names
        public string AttachmentForward = "AUTO";
        public bool ExportTextures = true;
        public string Project = "";
        public string Engine = "";
        public DateTime Created = DateTime.UtcNow;
    }

    public sealed class ExportResult
    {
        public string Folder = "";
        public string Manifest = "";
        public int Items;
        public int Textures;
        public List<string> Names = new List<string>();
        public List<string> Warnings = new List<string>();
    }

    public static class ExportWriter
    {
        // the same list as the add-on's common.display_name
        static readonly string[] Prefixes = { "SKM_", "SK_", "SM_", "S_", "BP_", "SKEL_", "PF_", "PFB_", "PREFAB_" };

        /// <summary>The asset's name without a type prefix (SM_, SK_, PF_ ...), like the add-on shows it.</summary>
        public static string DisplayName(string assetName)
        {
            foreach (string p in Prefixes)
                if (assetName.StartsWith(p, StringComparison.OrdinalIgnoreCase) && assetName.Length > p.Length)
                    return assetName.Substring(p.Length);
            return assetName;
        }

        public static ExportResult Write(string folder, string textureCache, List<SourceItem> items, ExportOptions options)
        {
            Directory.CreateDirectory(folder);
            var result = new ExportResult { Folder = folder, Manifest = Path.Combine(folder, "manifest.json") };
            var textureFiles = new Dictionary<string, string>();
            var itemList = new List<object>();
            for (int index = 0; index < items.Count; index++)
            {
                var item = items[index];
                var groups = new List<MeshGroup>();
                for (int g = 0; g < Math.Max(1, item.Materials.Count); g++)
                {
                    var m = g < item.Materials.Count ? item.Materials[g] : null;
                    groups.Add(new MeshGroup { Slot = m?.Slot ?? "Material", Material = m?.Id ?? "", Source = g });
                }
                MeshData mesh = Geometry.Build(item.Parts, groups, item.Bones);
                if (mesh.FaceCount == 0)
                {
                    result.Warnings.Add(item.Name + ": no faces to send (skipped)");
                    continue;
                }
                string meshFile = "item_" + index.ToString(CultureInfo.InvariantCulture) + ".ckmesh";
                string meshPath = Path.Combine(folder, meshFile);
                MeshFile.Write(meshPath, mesh);

                var materials = new List<object>();
                var idParts = new StringBuilder();
                for (int g = 0; g < groups.Count; g++)
                {
                    var source = g < item.Materials.Count ? item.Materials[g] : null;
                    var entry = new JObject()
                        .Add("slot", groups[g].Slot)
                        .Add("material", source?.Id ?? "")
                        .Add("material_name", source?.Name ?? groups[g].Slot)
                        .Add("normal_flip_green", false);   // Unity's normal maps are OpenGL style, like Blender's
                    var textures = new JObject();
                    if (source != null && options.ExportTextures)
                    {
                        foreach (var pair in source.Textures)
                        {
                            string path = CacheTexture(pair.Value, textureCache, textureFiles, result.Warnings);
                            if (path != null)
                            {
                                textures.Add(pair.Key, path.Replace('\\', '/'));
                                idParts.Append(pair.Key).Append('=').Append(pair.Value.Key).Append(';');
                            }
                        }
                    }
                    entry.Add("textures", textures);
                    if (source != null)
                        foreach (var value in source.Values) entry.Add(value.Key, value.Value);
                    idParts.Append(source?.Id ?? "").Append('|').Append(Json.Write(entry, false)).Append('\n');
                    materials.Add(entry);
                }

                var sockets = new List<object>();
                foreach (var socket in item.Sockets)
                    sockets.Add(new JObject()
                        .Add("name", socket.Name)
                        .Add("bone", socket.Bone ?? "")
                        .Add("matrix", BlenderSpace.Frame(socket.Rotation, socket.Position[0], socket.Position[1], socket.Position[2])));

                string sourceId = Md5File(meshPath) + "-" + Files.Crc(idParts.ToString());
                itemList.Add(new JObject()
                    .Add("id", itemList.Count)
                    .Add("name", DisplayName(item.Name))
                    .Add("type", item.Skeletal ? "skeletal" : "static")
                    .Add("bones", mesh.Bones.Count)
                    .Add("asset", item.Asset)
                    .Add("asset_name", item.Name)
                    .Add("asset_path", item.AssetPath)
                    .Add("mesh_file", meshFile)
                    .Add("source_id", sourceId)
                    .Add("vertices", mesh.VertexCount)
                    .Add("faces", mesh.FaceCount)
                    .Add("dropped_faces", mesh.DroppedFaces)
                    .Add("materials", materials)
                    .Add("sockets", sockets));
                result.Names.Add(DisplayName(item.Name));
                foreach (string w in item.Warnings) result.Warnings.Add(item.Name + ": " + w);
                if (mesh.DroppedFaces > 0)
                    result.Warnings.Add(item.Name + ": " + mesh.DroppedFaces + " broken face(s) left out (corners on one point)");
            }
            result.Items = itemList.Count;
            result.Textures = textureFiles.Count;

            var manifest = new JObject()
                .Add("format", "triaxis_armory_export")
                .Add("version", 1)
                .Add("category", Categories.Id(options.Category))
                .Add("source", "unity")
                .Add("project", options.Project)
                .Add("engine", options.Engine)
                .Add("created", options.Created.ToString("yyyy-MM-ddTHH:mm:ss.fffZ", CultureInfo.InvariantCulture))
                .Add("settings", new JObject()
                    .Add("weapon_forward", options.WeaponForward)
                    .Add("attachment_forward", options.AttachmentForward))
                .Add("items", itemList);
            Files.WriteText(result.Manifest, Json.Write(manifest));
            return result;
        }

        /// <summary>The texture's file in the cache (copied or written once per version), or null when it has no image.</summary>
        static string CacheTexture(SourceTexture texture, string cache, Dictionary<string, string> done, List<string> warnings)
        {
            if (done.TryGetValue(texture.Key, out string known)) return known;
            string ext = texture.Png != null ? ".png" : Path.GetExtension(texture.File ?? "").ToLowerInvariant();
            if (texture.Png == null && (string.IsNullOrEmpty(texture.File) || !System.IO.File.Exists(texture.File)))
            {
                warnings.Add("texture " + texture.Name + " has no image file (left out)");
                return null;
            }
            Directory.CreateDirectory(cache);
            string target = Path.Combine(cache, Files.SafeName(texture.Name, 60) + "_" + Files.Crc(texture.Key) + ext);
            try
            {
                if (!System.IO.File.Exists(target))
                {
                    string temp = target + "." + System.Diagnostics.Process.GetCurrentProcess().Id + ".tmp";
                    if (texture.Png != null) System.IO.File.WriteAllBytes(temp, texture.Png);
                    else System.IO.File.Copy(texture.File, temp, true);
                    Files.ReplaceWith(temp, target);
                }
                else
                {
                    System.IO.File.SetLastWriteTimeUtc(target, DateTime.UtcNow);   // still in use: kept by the clean-up
                }
            }
            catch (IOException error)
            {
                warnings.Add("texture " + texture.Name + " could not be written: " + error.Message);
                return null;
            }
            catch (UnauthorizedAccessException error)
            {
                warnings.Add("texture " + texture.Name + " could not be written: " + error.Message);
                return null;
            }
            done[texture.Key] = target;
            return target;
        }

        static string Md5File(string path)
        {
            using (var md5 = MD5.Create())
            using (var stream = System.IO.File.OpenRead(path))
            {
                var sb = new StringBuilder(32);
                foreach (byte b in md5.ComputeHash(stream)) sb.Append(b.ToString("x2", CultureInfo.InvariantCulture));
                return sb.ToString();
            }
        }
    }
}
