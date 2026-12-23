// TriaxisArmory for Unity - Diamond Era Games
// Unpacks the Blender add-on where the package brings it as a zip. A .unitypackage cannot hold a folder Unity ignores
// (Blender~), and loose Python files do not belong among a project's assets.
//
// Read with DeflateStream alone, so that no assembly reference is needed in any Unity version or API level.

using System;
using System.IO;
using System.IO.Compression;
using System.Security.Cryptography;
using System.Text;

namespace DiamondEraGames.TriaxisArmory.Core
{
    public static class SourceZip
    {
        /// <summary>
        /// The folder with the zip's files, unpacked on first use. Its name comes from the zip's content, so an update gets
        /// a folder of its own, and a Blender that still reads the old one is not disturbed.
        /// </summary>
        public static string Unpack(string zip, string into)
        {
            byte[] data = File.ReadAllBytes(zip);
            string folder;
            using (var md5 = MD5.Create())
                folder = Path.GetFullPath(Path.Combine(into, "Blender_" + BitConverter.ToString(md5.ComputeHash(data), 0, 6).Replace("-", "").ToLowerInvariant()));
            if (Directory.Exists(folder)) return folder;

            // unpacked beside it and renamed when complete: a folder of that name is always whole
            string part = folder + "_" + Guid.NewGuid().ToString("N").Substring(0, 8);
            try
            {
                Extract(data, part);
                try { Directory.Move(part, folder); }
                catch (IOException) when (Directory.Exists(folder)) { }   // another Unity was faster
            }
            finally
            {
                if (Directory.Exists(part)) Directory.Delete(part, true);
            }
            return folder;
        }

        static void Extract(byte[] data, string folder)
        {
            // the directory at the end of the file names every entry
            int end = data.Length - 22;
            while (end >= 0 && BitConverter.ToUInt32(data, end) != 0x06054b50) end--;
            if (end < 0) throw new InvalidDataException("not a zip file");
            int count = BitConverter.ToUInt16(data, end + 10);
            int at = BitConverter.ToInt32(data, end + 16);
            string root = Path.GetFullPath(folder) + Path.DirectorySeparatorChar;
            Directory.CreateDirectory(root);
            for (int i = 0; i < count; i++)
            {
                if (BitConverter.ToUInt32(data, at) != 0x02014b50) throw new InvalidDataException("the zip file is damaged");
                int method = BitConverter.ToUInt16(data, at + 10);
                int packed = BitConverter.ToInt32(data, at + 20), size = BitConverter.ToInt32(data, at + 24);
                int nameLength = BitConverter.ToUInt16(data, at + 28);
                int local = BitConverter.ToInt32(data, at + 42);
                string name = Encoding.UTF8.GetString(data, at + 46, nameLength);
                at += 46 + nameLength + BitConverter.ToUInt16(data, at + 30) + BitConverter.ToUInt16(data, at + 32);
                if (name.EndsWith("/")) continue;

                string path = Path.GetFullPath(Path.Combine(root, name));
                if (!path.StartsWith(root, StringComparison.OrdinalIgnoreCase)) throw new InvalidDataException("the zip file has a wrong path: " + name);
                int from = local + 30 + BitConverter.ToUInt16(data, local + 26) + BitConverter.ToUInt16(data, local + 28);
                var bytes = new byte[size];
                if (method == 0) Array.Copy(data, from, bytes, 0, size);
                else if (method == 8)
                    using (var stream = new DeflateStream(new MemoryStream(data, from, packed), CompressionMode.Decompress))
                        for (int done = 0; done < size;)
                        {
                            int read = stream.Read(bytes, done, size - done);
                            if (read == 0) throw new InvalidDataException("the zip file is damaged: " + name);
                            done += read;
                        }
                else throw new InvalidDataException("the zip file uses a compression this cannot read: " + name);
                Directory.CreateDirectory(Path.GetDirectoryName(path));
                File.WriteAllBytes(path, bytes);
            }
        }
    }
}
