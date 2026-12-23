// TriaxisArmory for Unity - Diamond Era Games
// The .blend picker. On Windows: the system's save dialog with an "Import Here" button that never asks to replace the
// file (an export adds to an existing .blend, it does not overwrite it). Elsewhere, or if that dialog cannot open:
// Unity's own save panel.

using System;
using System.IO;
using System.Runtime.InteropServices;
using UnityEditor;
using UnityEngine;

namespace DiamondEraGames.TriaxisArmory
{
#if UNITY_6000_5_OR_NEWER
    [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
#endif
    public static class TriaxisArmoryFileDialog
    {
        /// <summary>Tests: answers the dialog instead of a person (title, default path) -> chosen path or null.</summary>
        public static Func<string, string, string> TestAnswer;

        public static bool PickBlendFile(string title, string defaultPath, out string chosen)
        {
            if (TestAnswer != null)
            {
                chosen = TestAnswer(title, defaultPath);
                return !string.IsNullOrEmpty(chosen);
            }
            if (Application.platform == RuntimePlatform.WindowsEditor)
            {
                try
                {
                    return Windows.Pick(title, defaultPath, out chosen);
                }
                catch (Exception error)
                {
                    Debug.LogWarning("[TriaxisArmory] The Windows file dialog failed (" + error.Message + "): using Unity's.");
                }
            }
            string dir = Path.GetDirectoryName(defaultPath) ?? "";
            string name = Path.GetFileNameWithoutExtension(defaultPath);
            chosen = EditorUtility.SaveFilePanel(title, dir, name, "blend");
            return !string.IsNullOrEmpty(chosen);
        }

        static class Windows
        {
            const uint FosNoChangeDir = 0x8;
            const uint FosForceFileSystem = 0x40;
            const uint FosPathMustExist = 0x800;
            const uint SigdnFileSysPath = 0x80058000;
            const int Cancelled = unchecked((int)0x800704C7);

            [ComImport, Guid("C0B4E2F3-BA21-4773-8DBA-335EC946EB8B")]
            class FileSaveDialogClass
            {
            }

            [ComImport, Guid("43826d1e-e718-42ee-bc55-a1e261c37bfe"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
            interface IShellItem
            {
                void BindToHandler(IntPtr pbc, ref Guid bhid, ref Guid riid, out IntPtr ppv);
                void GetParent(out IShellItem ppsi);
                void GetDisplayName(uint sigdnName, [MarshalAs(UnmanagedType.LPWStr)] out string ppszName);
                void GetAttributes(uint sfgaoMask, out uint psfgaoAttribs);
                void Compare(IShellItem psi, uint hint, out int piOrder);
            }

            [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
            struct FilterSpec
            {
                [MarshalAs(UnmanagedType.LPWStr)] public string Name;
                [MarshalAs(UnmanagedType.LPWStr)] public string Spec;
            }

            // IModalWindow::Show, then IFileDialog in vtable order
            [ComImport, Guid("42f85136-db7e-439c-85f1-e4075d135fc8"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
            interface IFileDialog
            {
                [PreserveSig] int Show(IntPtr parent);
                void SetFileTypes(uint count, [MarshalAs(UnmanagedType.LPArray)] FilterSpec[] filters);
                void SetFileTypeIndex(uint index);
                void GetFileTypeIndex(out uint index);
                void Advise(IntPtr events, out uint cookie);
                void Unadvise(uint cookie);
                void SetOptions(uint options);
                void GetOptions(out uint options);
                void SetDefaultFolder(IShellItem item);
                void SetFolder(IShellItem item);
                void GetFolder(out IShellItem item);
                void GetCurrentSelection(out IShellItem item);
                void SetFileName([MarshalAs(UnmanagedType.LPWStr)] string name);
                void GetFileName([MarshalAs(UnmanagedType.LPWStr)] out string name);
                void SetTitle([MarshalAs(UnmanagedType.LPWStr)] string title);
                void SetOkButtonLabel([MarshalAs(UnmanagedType.LPWStr)] string text);
                void SetFileNameLabel([MarshalAs(UnmanagedType.LPWStr)] string label);
                void GetResult(out IShellItem item);
                void AddPlace(IShellItem item, int where);
                void SetDefaultExtension([MarshalAs(UnmanagedType.LPWStr)] string extension);
                void Close(int hr);
                void SetClientGuid(ref Guid guid);
                void ClearClientData();
                void SetFilter(IntPtr filter);
            }

            [DllImport("shell32.dll", CharSet = CharSet.Unicode, PreserveSig = false)]
            static extern void SHCreateItemFromParsingName(string path, IntPtr bindContext,
                [MarshalAs(UnmanagedType.LPStruct)] Guid riid, [MarshalAs(UnmanagedType.Interface)] out IShellItem item);

            [DllImport("user32.dll")]
            static extern IntPtr GetActiveWindow();

            public static bool Pick(string title, string defaultPath, out string chosen)
            {
                chosen = null;
                var dialog = (IFileDialog)new FileSaveDialogClass();
                try
                {
                    dialog.SetTitle(title);
                    dialog.SetOkButtonLabel("Import Here");
                    dialog.SetFileNameLabel("Blender file:");
                    dialog.SetFileTypes(1, new[] { new FilterSpec { Name = "Blender file (*.blend)", Spec = "*.blend" } });
                    dialog.SetDefaultExtension("blend");
                    // no FOS_OVERWRITEPROMPT: picking an existing file adds to it
                    dialog.SetOptions(FosNoChangeDir | FosForceFileSystem | FosPathMustExist);
                    string folder = Path.GetDirectoryName(defaultPath);
                    if (!string.IsNullOrEmpty(folder) && Directory.Exists(folder))
                    {
                        SHCreateItemFromParsingName(folder, IntPtr.Zero, typeof(IShellItem).GUID, out IShellItem item);
                        dialog.SetFolder(item);
                    }
                    dialog.SetFileName(Path.GetFileName(defaultPath));
                    int hr = dialog.Show(GetActiveWindow());
                    if (hr == Cancelled) return false;
                    if (hr != 0) Marshal.ThrowExceptionForHR(hr);
                    dialog.GetResult(out IShellItem result);
                    result.GetDisplayName(SigdnFileSysPath, out chosen);
                    return !string.IsNullOrEmpty(chosen);
                }
                finally
                {
                    Marshal.ReleaseComObject(dialog);
                }
            }
        }
    }
}
