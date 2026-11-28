using launcher_ex;
using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Reflection;
using System.Windows;
using MessageBox = System.Windows.MessageBox;
using MessageBoxButton = System.Windows.MessageBoxButton;
using MessageBoxImage = System.Windows.MessageBoxImage;

namespace R1Delta
{
    /// <summary>
    /// Preserves LAUNCH-08 (optional deletion of launcher-downloaded game files from verified
    /// managed installs) under Velopack's 30-second OnBeforeUninstallFastCallback limit.
    ///
    /// During uninstall, Velopack runs the fast hook synchronously before deleting the app folder.
    /// The hook copies this standalone Costura-bundled executable to %TEMP% and launches it
    /// detached with --r1delta-uninstall-cleanup so Velopack finishes uninstalling immediately
    /// while the user decides whether to remove the ~12 GiB downloaded game content.
    /// </summary>
    internal static class UninstallCleanup
    {
        internal const string CleanupSwitch = "--r1delta-uninstall-cleanup";
        internal const string SelfDeleteSwitch = "--r1delta-uninstall-self-delete";

        internal sealed class CleanupExecutionResult
        {
            internal int FilesDeleted { get; set; }
            internal int Errors { get; set; }
            internal bool MarkerRemoved { get; set; }
            internal List<string> ErrorDetails { get; } = new List<string>();
        }

        internal static bool TryParseCommandLine(string[] args, out string gamePath, out bool selfDelete)
        {
            gamePath = null;
            selfDelete = false;
            if (args == null || args.Length == 0)
                return false;

            bool sawSwitch = false;
            for (int i = 0; i < args.Length; i++)
            {
                if (string.Equals(args[i], CleanupSwitch, StringComparison.OrdinalIgnoreCase))
                {
                    sawSwitch = true;
                    if (i + 1 < args.Length)
                    {
                        gamePath = args[++i];
                    }
                }
                else if (string.Equals(args[i], SelfDeleteSwitch, StringComparison.OrdinalIgnoreCase))
                {
                    selfDelete = true;
                }
            }

            return sawSwitch;
        }

        internal static bool TryHandleCommandLine(string[] args)
        {
            if (!TryParseCommandLine(args, out string gamePath, out bool selfDelete))
                return false;

            try
            {
                RunInteractiveCleanup(gamePath);
            }
            catch (Exception ex)
            {
                LauncherLog.Write("[Uninstall] Detached cleanup helper failed", ex);
                MessageBox.Show(
                    $"An error occurred while attempting to check for or delete downloaded game files:\n{ex.Message}",
                    "Uninstall Error",
                    MessageBoxButton.OK,
                    MessageBoxImage.Warning);
            }
            finally
            {
                if (selfDelete)
                    ScheduleTempSelfDelete();
            }

            return true;
        }

        internal static bool TryResolveAuthorizedGameRoot(
            string configuredPath,
            out string resolvedGamePath,
            out bool hasManagedOwnership,
            out bool hasLegacyCompletedInstall)
        {
            resolvedGamePath = null;
            hasManagedOwnership = false;
            hasLegacyCompletedInstall = false;

            if (string.IsNullOrWhiteSpace(configuredPath))
                return false;

            string candidate = configuredPath;
            var resolution = TitanfallManager.ResolveGameRoot(candidate);
            if (resolution.IsUsableDestination)
                candidate = resolution.ResolvedRoot;

            if (string.IsNullOrWhiteSpace(candidate) || !Directory.Exists(candidate))
                return false;

            hasManagedOwnership = TitanfallManager.HasValidManagedInstallOwnership(candidate);
            hasLegacyCompletedInstall = TitanfallManager.HasLegacyCompletedInstallProof(candidate);
            if (!TitanfallManager.IsManagedCleanupAuthorized(hasManagedOwnership, hasLegacyCompletedInstall))
                return false;

            resolvedGamePath = candidate;
            return true;
        }

        internal static bool TryLaunchDetachedCleanupFromCurrentInstall()
        {
            try
            {
                string configuredPath = RegistryHelper.GetInstallPath();
                if (!TryResolveAuthorizedGameRoot(configuredPath, out string gamePath, out bool hasManaged, out bool hasLegacy))
                {
                    LauncherLog.Write(
                        $"[Velopack Uninstall] No authorized managed download found for '{configuredPath ?? "<none>"}'; " +
                        "skipping detached game-file cleanup helper.");
                    return false;
                }

                LauncherLog.Write(
                    $"[Velopack Uninstall] Cleanup authorized for '{gamePath}' " +
                    $"(managed={hasManaged}, legacy={hasLegacy}); spawning detached cleanup helper.");

                string sourceExe = Assembly.GetEntryAssembly()?.Location;
                if (string.IsNullOrWhiteSpace(sourceExe) || !File.Exists(sourceExe))
                {
                    LauncherLog.Write("[Velopack Uninstall] Could not locate launcher executable for detached cleanup.");
                    return false;
                }

                string tempDir = Path.GetTempPath();
                string token = $"{Process.GetCurrentProcess().Id}-{Guid.NewGuid():N}";
                string tempExe = Path.Combine(tempDir, $"r1delta-uninstall-cleanup-{token}.exe");
                File.Copy(sourceExe, tempExe, overwrite: true);

                string sourceConfig = sourceExe + ".config";
                if (File.Exists(sourceConfig))
                {
                    File.Copy(sourceConfig, tempExe + ".config", overwrite: true);
                }

                string escapedPath = gamePath.TrimEnd('\\');
                var psi = new ProcessStartInfo
                {
                    FileName = tempExe,
                    Arguments = $"{CleanupSwitch} \"{escapedPath}\" {SelfDeleteSwitch}",
                    UseShellExecute = false,
                    WorkingDirectory = tempDir,
                };
                Process.Start(psi);
                LauncherLog.Write($"[Velopack Uninstall] Spawned detached helper '{tempExe}' for '{gamePath}'.");
                return true;
            }
            catch (Exception ex)
            {
                LauncherLog.Write("[Velopack Uninstall] Failed to spawn detached cleanup helper", ex);
                return false;
            }
        }

        internal static CleanupExecutionResult ExecuteAuthorizedFileDeletion(string gamePath, bool hasManagedOwnership)
        {
            var result = new CleanupExecutionResult();

            foreach (var fileInfo in TitanfallFileList.s_fileList)
            {
                string fileToDelete = Path.Combine(gamePath, fileInfo.RelativePath);
                try
                {
                    result.FilesDeleted += TitanfallManager.DeleteDownloadArtifacts(fileToDelete);
                }
                catch (IOException ioEx)
                {
                    result.Errors++;
                    result.ErrorDetails.Add($"  ERROR deleting {fileToDelete}: {ioEx.Message}");
                }
                catch (UnauthorizedAccessException authEx)
                {
                    result.Errors++;
                    result.ErrorDetails.Add($"  ERROR deleting {fileToDelete} (Access Denied): {authEx.Message}");
                }
                catch (Exception ex)
                {
                    result.Errors++;
                    result.ErrorDetails.Add($"  UNEXPECTED ERROR deleting {fileToDelete}: {ex.Message}");
                }
            }

            string commonVpkPath = Path.Combine(gamePath, "vpk", "client_mp_common.bsp.pak000_000.vpk");
            try
            {
                result.FilesDeleted += TitanfallManager.DeleteDownloadArtifacts(commonVpkPath);
            }
            catch (Exception ex)
            {
                result.Errors++;
                result.ErrorDetails.Add($"  ERROR deleting additional file {commonVpkPath}: {ex.Message}");
            }

            if (hasManagedOwnership)
            {
                if (result.Errors == 0)
                {
                    if (TitanfallManager.TryRemoveManagedInstallOwnership(gamePath, out string markerRemovalError))
                    {
                        result.MarkerRemoved = true;
                    }
                    else
                    {
                        result.Errors++;
                        result.ErrorDetails.Add($"  ERROR removing managed-install marker: {markerRemovalError}");
                    }
                }
                else
                {
                    LauncherLog.Write("[Uninstall] Retaining managed-install marker because one or more file deletions failed.");
                }
            }

            return result;
        }

        private static void RunInteractiveCleanup(string initialGamePath)
        {
            if (!TryResolveAuthorizedGameRoot(
                initialGamePath,
                out string gamePath,
                out bool hasManagedOwnership,
                out bool hasLegacyCompletedInstall))
            {
                LauncherLog.Write(
                    $"[Uninstall] Detached helper found no valid cleanup authorization for '{initialGamePath ?? "<none>"}'.");
                return;
            }

            string ownershipReason = hasManagedOwnership
                ? "a valid R1Delta managed-download marker"
                : "the legacy R1Delta delta VPK from a completed older download";

            var choice = MessageBox.Show(
                $"R1Delta verified this folder using {ownershipReason}:\n\n{gamePath}\n\n" +
                $"Do you want to delete the downloaded game files listed by this launcher?\n\n" +
                $"Files outside the launcher's download list will be left in place.",
                "Delete R1Delta Downloaded Files?",
                MessageBoxButton.YesNo,
                MessageBoxImage.Question);

            if (choice != MessageBoxResult.Yes)
            {
                LauncherLog.Write("[Uninstall] User declined downloaded game file deletion.");
                return;
            }

            if (!TitanfallManager.TryAcquireInstallOperationLease(
                gamePath,
                out IDisposable operationLease,
                out string leaseError))
            {
                LauncherLog.Write($"[Uninstall] Cleanup lease denied: {leaseError}");
                MessageBox.Show(
                    leaseError,
                    "R1Delta Files Are In Use",
                    MessageBoxButton.OK,
                    MessageBoxImage.Warning);
                return;
            }

            using var heldOperationLease = operationLease;

            // Refresh ownership proofs after the confirmation prompt gap.
            hasManagedOwnership = TitanfallManager.HasValidManagedInstallOwnership(gamePath);
            hasLegacyCompletedInstall = TitanfallManager.HasLegacyCompletedInstallProof(gamePath);
            if (!TitanfallManager.IsManagedCleanupAuthorized(hasManagedOwnership, hasLegacyCompletedInstall))
            {
                LauncherLog.Write("[Uninstall] Cleanup authorization changed while waiting for confirmation; no files were deleted.");
                MessageBox.Show(
                    "R1Delta could no longer verify that this folder belongs to a completed managed download. No files were deleted.",
                    "R1Delta Cleanup Cancelled",
                    MessageBoxButton.OK,
                    MessageBoxImage.Warning);
                return;
            }

            LauncherLog.Write($"[Uninstall] User confirmed deletion. Deleting managed files from '{gamePath}'...");
            CleanupExecutionResult result = ExecuteAuthorizedFileDeletion(gamePath, hasManagedOwnership);
            LauncherLog.Write($"[Uninstall] Deletion complete. Files deleted: {result.FilesDeleted}, Errors: {result.Errors}");

            string summaryMessage =
                $"Attempted to delete downloaded game files.\n\n" +
                $"Files successfully deleted: {result.FilesDeleted}\n" +
                $"Errors encountered: {result.Errors}";
            if (hasManagedOwnership)
            {
                summaryMessage += result.MarkerRemoved
                    ? "\nManaged-install marker removed."
                    : "\nManaged-install marker retained.";
            }

            if (result.Errors > 0)
            {
                summaryMessage +=
                    "\n\nSome files could not be deleted (they might be in use or permissions may be required):\n" +
                    string.Join("\n", result.ErrorDetails.Take(5)) +
                    (result.ErrorDetails.Count > 5 ? "\n..." : "");
            }

            MessageBox.Show(
                summaryMessage,
                "Deletion Result",
                MessageBoxButton.OK,
                result.Errors > 0 ? MessageBoxImage.Warning : MessageBoxImage.Information);
        }

        private static void ScheduleTempSelfDelete()
        {
            try
            {
                string selfExe = Assembly.GetEntryAssembly()?.Location;
                if (string.IsNullOrWhiteSpace(selfExe))
                    return;

                string fullSelf = Path.GetFullPath(selfExe);
                string fullTemp = Path.GetFullPath(Path.GetTempPath()).TrimEnd(Path.DirectorySeparatorChar) + Path.DirectorySeparatorChar;
                if (!fullSelf.StartsWith(fullTemp, StringComparison.OrdinalIgnoreCase))
                    return;

                string selfCfg = fullSelf + ".config";
                var psi = new ProcessStartInfo(
                    "cmd.exe",
                    $"/c ping -n 2 127.0.0.1 >nul & del /f /q \"{fullSelf}\" \"{selfCfg}\" >nul 2>&1")
                {
                    CreateNoWindow = true,
                    UseShellExecute = false,
                };
                Process.Start(psi);
            }
            catch
            {
                // Best-effort temp cleanup.
            }
        }
    }
}
