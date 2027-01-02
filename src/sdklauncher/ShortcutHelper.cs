using launcher_ex;
using System;
using System.IO;
using System.Runtime.InteropServices;
using System.Runtime.InteropServices.ComTypes;
using System.Text;

namespace R1Delta
{
    /// <summary>
    /// Creates, updates, and removes Start Menu and Desktop shortcuts for the dedicated server
    /// executable (R1Delta_DS.exe) alongside the main launcher shortcuts Velopack manages (LAUNCH-07).
    /// </summary>
    internal static class ShortcutHelper
    {
        internal const string DedicatedServerExeName = "R1Delta_DS.exe";
        internal const string DedicatedServerShortcutFileName = "R1Delta Dedicated Server.lnk";
        internal const string DedicatedServerDescription = "R1Delta Dedicated Server";

        private static readonly string[] LegacyStartMenuSubfolders =
        {
            "Interstellar Modding Corporation",
            "The Interstellar Modding Corporation",
        };

        [ComImport]
        [Guid("00021401-0000-0000-C000-000000000046")]
        private class ShellLink
        {
        }

        [ComImport]
        [InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
        [Guid("000214F9-0000-0000-C000-000000000046")]
        private interface IShellLinkW
        {
            void GetPath([Out, MarshalAs(UnmanagedType.LPWStr)] StringBuilder pszFile, int cchMaxPath, IntPtr pfd, uint fFlags);
            void GetIDList(out IntPtr ppidl);
            void SetIDList(IntPtr pidl);
            void GetDescription([Out, MarshalAs(UnmanagedType.LPWStr)] StringBuilder pszName, int cchMaxName);
            void SetDescription([MarshalAs(UnmanagedType.LPWStr)] string pszName);
            void GetWorkingDirectory([Out, MarshalAs(UnmanagedType.LPWStr)] StringBuilder pszDir, int cchMaxPath);
            void SetWorkingDirectory([MarshalAs(UnmanagedType.LPWStr)] string pszDir);
            void GetArguments([Out, MarshalAs(UnmanagedType.LPWStr)] StringBuilder pszArgs, int cchMaxPath);
            void SetArguments([MarshalAs(UnmanagedType.LPWStr)] string pszArgs);
            void GetHotkey(out short pwHotkey);
            void SetHotkey(short wHotkey);
            void GetShowCmd(out int piShowCmd);
            void SetShowCmd(int iShowCmd);
            void GetIconLocation([Out, MarshalAs(UnmanagedType.LPWStr)] StringBuilder pszIconPath, int cchIconPath, out int piIcon);
            void SetIconLocation([MarshalAs(UnmanagedType.LPWStr)] string pszIconPath, int iIcon);
            void SetRelativePath([MarshalAs(UnmanagedType.LPWStr)] string pszPathRel, uint dwReserved);
            void Resolve(IntPtr hwnd, uint fFlags);
            void SetPath([MarshalAs(UnmanagedType.LPWStr)] string pszFile);
        }

        internal static void CreateOrUpdateDedicatedServerShortcuts(string appDirectory, bool updateOnly)
        {
            CreateOrUpdateDedicatedServerShortcuts(
                appDirectory,
                Environment.GetFolderPath(Environment.SpecialFolder.DesktopDirectory),
                Environment.GetFolderPath(Environment.SpecialFolder.Programs),
                updateOnly);
        }

        internal static void CreateOrUpdateDedicatedServerShortcuts(
            string appDirectory,
            string desktopDirectory,
            string startMenuProgramsDirectory,
            bool updateOnly)
        {
            if (string.IsNullOrWhiteSpace(appDirectory))
                return;

            string trimmedAppDir = appDirectory.TrimEnd(Path.DirectorySeparatorChar, Path.AltDirectorySeparatorChar);
            string targetExe = Path.Combine(trimmedAppDir, DedicatedServerExeName);
            if (!File.Exists(targetExe))
            {
                LauncherLog.Write($"[Shortcuts] Skipping dedicated server shortcut: '{targetExe}' does not exist.");
                return;
            }

            if (!string.IsNullOrWhiteSpace(startMenuProgramsDirectory))
            {
                // Velopack only manages shortcuts for the main launcher executable and runs no
                // callback for Squirrel -> Velopack upgrades (--squirrel-updated is a fast-exit
                // hook), so the documented Start Menu entry for the dedicated server must be
                // (re)created on install and on every update; this also repairs missing or stale
                // shortcuts left behind by older Squirrel installs.
                RemoveLegacyStartMenuShortcuts(startMenuProgramsDirectory);
                string startMenuLink = Path.Combine(startMenuProgramsDirectory, DedicatedServerShortcutFileName);
                TryWriteShortcut(startMenuLink, targetExe, trimmedAppDir, DedicatedServerDescription);
            }

            if (!string.IsNullOrWhiteSpace(desktopDirectory))
            {
                string desktopLink = Path.Combine(desktopDirectory, DedicatedServerShortcutFileName);
                if (!updateOnly || File.Exists(desktopLink))
                {
                    TryWriteShortcut(desktopLink, targetExe, trimmedAppDir, DedicatedServerDescription);
                }
            }
        }

        internal static void RemoveDedicatedServerShortcuts()
        {
            RemoveDedicatedServerShortcuts(
                Environment.GetFolderPath(Environment.SpecialFolder.DesktopDirectory),
                Environment.GetFolderPath(Environment.SpecialFolder.Programs));
        }

        internal static void RemoveDedicatedServerShortcuts(string desktopDirectory, string startMenuProgramsDirectory)
        {
            if (!string.IsNullOrWhiteSpace(desktopDirectory))
            {
                TryDeleteFile(Path.Combine(desktopDirectory, DedicatedServerShortcutFileName));
            }

            if (!string.IsNullOrWhiteSpace(startMenuProgramsDirectory))
            {
                TryDeleteFile(Path.Combine(startMenuProgramsDirectory, DedicatedServerShortcutFileName));
                RemoveLegacyStartMenuShortcuts(startMenuProgramsDirectory);
            }
        }

        internal static string ReadShortcutTarget(string shortcutPath)
        {
            if (string.IsNullOrWhiteSpace(shortcutPath) || !File.Exists(shortcutPath))
                return null;

            object linkObj = null;
            try
            {
                linkObj = new ShellLink();
                var persist = (IPersistFile)linkObj;
                persist.Load(shortcutPath, 0);
                var link = (IShellLinkW)linkObj;
                var sb = new StringBuilder(1024);
                link.GetPath(sb, sb.Capacity, IntPtr.Zero, 0);
                return sb.ToString();
            }
            catch
            {
                return null;
            }
            finally
            {
                if (linkObj != null && Marshal.IsComObject(linkObj))
                    Marshal.FinalReleaseComObject(linkObj);
            }
        }

        private static bool RemoveLegacyStartMenuShortcuts(string startMenuProgramsDirectory)
        {
            bool removedAny = false;
            foreach (string subfolder in LegacyStartMenuSubfolders)
            {
                string folder = Path.Combine(startMenuProgramsDirectory, subfolder);
                string legacyLink = Path.Combine(folder, DedicatedServerShortcutFileName);
                if (TryDeleteFile(legacyLink))
                {
                    removedAny = true;
                }

                try
                {
                    if (Directory.Exists(folder) && Directory.GetFileSystemEntries(folder).Length == 0)
                        Directory.Delete(folder, false);
                }
                catch
                {
                    // Best-effort cleanup of empty legacy Start Menu folder.
                }
            }

            return removedAny;
        }

        private static void TryWriteShortcut(string shortcutPath, string targetPath, string workingDirectory, string description)
        {
            object linkObj = null;
            try
            {
                string parent = Path.GetDirectoryName(shortcutPath);
                if (!string.IsNullOrEmpty(parent))
                    Directory.CreateDirectory(parent);

                linkObj = new ShellLink();
                var link = (IShellLinkW)linkObj;
                link.SetPath(targetPath);
                link.SetWorkingDirectory(workingDirectory);
                link.SetDescription(description);
                link.SetIconLocation(targetPath, 0);

                var persist = (IPersistFile)linkObj;
                persist.Save(shortcutPath, true);
                LauncherLog.Write($"[Shortcuts] Wrote '{shortcutPath}' -> '{targetPath}'");
            }
            catch (Exception ex)
            {
                LauncherLog.Write($"[Shortcuts] Failed to write '{shortcutPath}'", ex);
            }
            finally
            {
                if (linkObj != null && Marshal.IsComObject(linkObj))
                    Marshal.FinalReleaseComObject(linkObj);
            }
        }

        private static bool TryDeleteFile(string path)
        {
            try
            {
                if (!File.Exists(path))
                    return false;
                File.Delete(path);
                LauncherLog.Write($"[Shortcuts] Removed '{path}'");
                return true;
            }
            catch (Exception ex)
            {
                LauncherLog.Write($"[Shortcuts] Failed to remove '{path}'", ex);
                return false;
            }
        }
    }
}
