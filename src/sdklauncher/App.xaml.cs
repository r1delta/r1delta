using Dark.Net;
using R1Delta;
using System;
using System.Collections.Generic;
using System.ComponentModel;
using System.Configuration;
using System.Data;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Reflection;
using System.Runtime.InteropServices;
using System.Text;
using System.Threading;
using System.Threading.Tasks;
using System.Windows;
using System.Windows.Documents;
using Velopack;
using Velopack.Sources;

using Application = System.Windows.Application;
using MessageBox = System.Windows.MessageBox; // Use WPF MessageBox
using MessageBoxButton = System.Windows.MessageBoxButton; // Disambiguate
using MessageBoxImage = System.Windows.MessageBoxImage; // Disambiguate

namespace launcher_ex
{
    /// <summary>
    /// Interaction logic for App.xaml
    /// </summary>
    public partial class App : Application
    {
        public App()
        {
            // Before XAML loads or OnStartup runs: any failure from here on is logged and shown.
            StartupDiagnostics.Install(this);
        }

        // --- P/Invoke Signatures ---

        [DllImport("kernel32.dll", SetLastError = true, CharSet = CharSet.Unicode)]
        private static extern IntPtr LoadLibraryW(string lpFileName);

        // Detects a held F4 key (forces the setup window).
        [DllImport("user32.dll")]
        private static extern short GetAsyncKeyState(int vKey);
        private const int VK_F4 = 0x73; // Virtual key code for F4

        // The game resolves paths through ANSI APIs (fopen-class opens and the
        // LoadLibraryA PATH search), which cannot represent non-ASCII Windows
        // usernames: script and content loading fails for those players while
        // DLLs (loaded through Unicode APIs) keep working. Give the game ASCII
        // views of the same directories through junctions in %WINDIR%\Temp;
        // junctions need no admin.
        private static string EnsureAsciiLaunchPath(string path)
        {
            try
            {
                var full = Path.GetFullPath(path);
                // R1DELTA_FORCE_ASCII_LAUNCH=1 forces the junction for ASCII
                // installs too, so the mechanism can be verified on any
                // machine (and used as a diagnostic for suspected path bugs).
                var force = Environment.GetEnvironmentVariable("R1DELTA_FORCE_ASCII_LAUNCH") == "1";
                if (!force && full.All(c => c < 128))
                    return full;

                var digest = new StringBuilder(16);
                using (var sha = System.Security.Cryptography.SHA256.Create())
                {
                    foreach (var b in sha.ComputeHash(Encoding.UTF8.GetBytes(full.ToUpperInvariant())))
                        digest.Append(b.ToString("x2"));
                }
                var name = "r1delta_" + digest.ToString().Substring(0, 16);
                // The junction must sit on an ASCII, user-writable path — but
                // never in a temp directory: recursive "system cleaners" that
                // do not check FILE_ATTRIBUTE_REPARSE_POINT follow the link and
                // delete the real install through it. %ProgramData% is ASCII
                // for every username and is not a cleanup target; %WINDIR%\Temp
                // is the fallback for images that lock ProgramData down.
                var roots = new[]
                {
                    Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.CommonApplicationData), "R1Delta", "launch"),
                    Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.Windows), "Temp"),
                };
                foreach (var root in roots)
                {
                    var junction = Path.Combine(root, name);
                    if (Directory.Exists(junction))
                    {
                        if ((File.GetAttributes(junction) & FileAttributes.ReparsePoint) != 0)
                            return junction;
                        continue; // occupied by a real directory: leave it alone
                    }
                    try
                    {
                        Directory.CreateDirectory(root);
                        var creator = new ProcessStartInfo(
                            "cmd.exe",
                            "/c (if exist \"" + junction + "\" rmdir \"" + junction + "\") & mklink /J \"" + junction + "\" \"" + full + "\" >nul")
                        {
                            CreateNoWindow = true,
                            UseShellExecute = false
                        };
                        using (var proc = Process.Start(creator))
                            proc?.WaitForExit(5000);
                    }
                    catch
                    {
                        // try the next root
                    }
                    if (Directory.Exists(junction))
                        return junction;
                }
                return full;
            }
            catch
            {
                return path;
            }
        }

        // --- Constants ---
        internal const string R1DELTA_SUBDIR = "r1delta"; // Made internal for TitanfallManager
        private const string GAME_EXECUTABLE = "Titanfall.exe"; // Native client, next to this launcher
        internal const string UpdateFeedOverrideEnvironmentVariable = "R1DELTA_UPDATE_FEED_OVERRIDE";

        private static UpdateManager CreateUpdateManager()
        {
            string overrideFeed = Environment.GetEnvironmentVariable(UpdateFeedOverrideEnvironmentVariable);
            if (!string.IsNullOrWhiteSpace(overrideFeed))
            {
                return new UpdateManager(overrideFeed.Trim());
            }

            return new UpdateManager(new GithubSource(BuildInfo.UpdateRepoUrl, null, false));
        }

        protected async Task<bool> UpdateCheck() // Returns true if startup should continue, false otherwise
        {
            if (Debugger.IsAttached)
            {
                Debug.WriteLine("[Velopack] Skipping update check because a debugger is attached.");
                return true;
            }

            UpdateManager updateManager;
            try
            {
                updateManager = CreateUpdateManager();
            }
            catch (Exception ex)
            {
                LauncherLog.Write("[Velopack] Failed to create UpdateManager", ex);
                return true;
            }

            if (!updateManager.IsInstalled)
            {
                Debug.WriteLine("[Velopack] Portable or development build detected (IsInstalled == false); skipping update check.");
                return true;
            }

            Debug.WriteLine("[Velopack] Checking for updates...");
            try
            {
                UpdateInfo updateInfo = await updateManager.CheckForUpdatesAsync();
                if (updateInfo == null)
                {
                    Debug.WriteLine("[Velopack] No updates found.");
                    return true;
                }

                LauncherLog.Write($"[Velopack] Update available: {updateInfo.TargetFullRelease.Version}");

                var progressWindow = new UpdateProgressWindow();
                DarkNet.Instance.SetWindowThemeWpf(progressWindow, Theme.Auto);
                progressWindow.Show();

                using var cts = new CancellationTokenSource();
                progressWindow.CancelButton.Click += (s, e) => cts.Cancel();
                progressWindow.Closed += (s, e) =>
                {
                    if (progressWindow.Canceled && !cts.IsCancellationRequested)
                        cts.Cancel();
                };

                try
                {
                    await updateManager.DownloadUpdatesAsync(
                        updateInfo,
                        p => progressWindow.UpdateProgress(p, "Downloading update..."),
                        cts.Token);

                    progressWindow.UpdateProgress(100, "Applying update...");
                }
                catch (OperationCanceledException)
                {
                    progressWindow.Close();
                    return false;
                }
                catch (Exception ex)
                {
                    LauncherLog.Write("[Velopack] Update download failed", ex);
                    ShowError($"An error occurred while applying the update:\n{ex.Message}", "Update Error");
                    progressWindow.Close();
                    return false;
                }
                finally
                {
                    if (progressWindow.IsVisible)
                        progressWindow.Close();
                }

                LauncherLog.Write("[Velopack] Update downloaded. Applying update and restarting.");
                updateManager.ApplyUpdatesAndRestart(updateInfo);
                return false;
            }
            catch (Exception ex)
            {
                LauncherLog.Write("[Velopack] Update check failed", ex);
                ShowWarning($"Could not check for updates. You might be offline or GitHub is unreachable.\n\n" +
                            $"The application might be out of date.\n\nError: {ex.Message}",
                            "Update Check Failed");
                return true;
            }
        }

        // --- Main Entry Point ---
        protected override async void OnStartup(StartupEventArgs e)
        {
            // async void: an exception that escapes would end the process without a trace.
            try
            {
                await RunStartupAsync();
            }
            catch (Exception ex)
            {
                StartupDiagnostics.ReportFatal("the launcher failed during startup", ex);
            }
        }

        private async Task RunStartupAsync()
        {
            // --- Run Update Check Asynchronously ---
            bool shouldContinueStartup = false; // Default to not continuing
            try
            {
                shouldContinueStartup = await UpdateCheck(); // Use await
            }
            catch (Exception ex)
            {
                // Catch potential exceptions from UpdateCheck itself if not caught inside
                Debug.WriteLine($"[Startup] Critical error during async UpdateCheck: {ex.Message}");
                ShowError($"A critical error occurred during the update check:\n{ex.Message}\n\nThe application cannot start.", "Startup Error");
                Process.GetCurrentProcess().Kill(); // Use Shutdown instead of Environment.Exit in WPF App
                return;
            }

            // --- Exit if Update Check Handled It ---
            if (!shouldContinueStartup)
            {
                // If UpdateCheck returned false, it likely called RestartApp or handled shutdown.
                // We might need to explicitly shut down if RestartApp doesn't guarantee it immediately.
                Debug.WriteLine("[Startup] UpdateCheck indicated shutdown/restart. Exiting OnStartup.");
                // Check if Shutdown has already been called or is pending
                if (Application.Current != null && Application.Current.Dispatcher != null && !Application.Current.Dispatcher.HasShutdownStarted)
                {
                     Shutdown(0); // Graceful shutdown
                }
                return; // Exit OnStartup cleanly
            }

            // --- Continue with the rest of the startup logic ---
            DarkNet.Instance.SetCurrentProcessTheme(Theme.Auto);

            if (RegistryHelper.TryClaimPrerequisiteWarning())
            {
                ShowWarning(
                    "R1Delta no longer checks for or installs these native prerequisites."
                    + "\n\nInstall them yourself if they are not already installed:"
                    + "\n\nMicrosoft Visual C++ 2015-2022 Redistributable (x64):"
                    + "\nhttps://learn.microsoft.com/en-us/cpp/windows/latest-supported-vc-redist"
                    + "\n\nThe Visual C++ 2010 runtime the game needs (msvcr100.dll, msvcp100.dll) is included with R1Delta."
                    + "\nThe Universal C Runtime is part of Windows 10 and later; on older Windows install it through Windows Update (KB2999226)."
                    + "\nA graphics card and driver with DirectX 11 support are required."
                    + "\n\nChoose OK to acknowledge this warning and continue."
                    + "\nIt will not be shown again for this Windows account.",
                    "R1Delta Native Prerequisite Notice");
            }

            string originalLauncherExeDir;
            try
            {
                originalLauncherExeDir = AppContext.BaseDirectory ?? Path.GetDirectoryName(Assembly.GetEntryAssembly()?.Location);
                if (string.IsNullOrEmpty(originalLauncherExeDir))
                {
                    throw new Exception("Could not determine launcher executable directory.");
                }
                originalLauncherExeDir = originalLauncherExeDir.TrimEnd(Path.DirectorySeparatorChar, Path.AltDirectorySeparatorChar);
                Debug.WriteLine($"[*] Original Launcher Directory: {originalLauncherExeDir}");
            }
            catch (Exception ex)
            {
                ShowError($"Fatal error getting launcher path: {ex.Message}");
                Process.GetCurrentProcess().Kill(); // Use Shutdown
                return; // Keep compiler happy
            }

            // The native executables expect Titanfall.exe next to this launcher and the SDK modules
            // under r1delta\bin_delta (docs/SDKLAUNCHER.md, "Package layout").
            string layoutError = TfoBinaries.ValidatePackageLayout(originalLauncherExeDir);
            if (layoutError != null)
            {
                ShowError(layoutError, "R1Delta Installation Error");
                Process.GetCurrentProcess().Kill(); // Use Shutdown
                return; // Exit immediately
            }

            // --- Setup and Validation Logic ---
            string finalInstallPath = null;
            string finalLaunchArgs = null;
            bool finalShowSetupSetting = true; // Default to showing setup

            string[] passedLaunchArgs = Environment.GetCommandLineArgs();
            for (int i = 1; i < passedLaunchArgs.Length; i++)
                finalLaunchArgs += " " + passedLaunchArgs[i];
            finalLaunchArgs += " ";

            try
            {
                // 1. Check F4 key state
                bool f4Pressed = (GetAsyncKeyState(VK_F4) & 0x8000) != 0;
                if (f4Pressed) Debug.WriteLine("[*] F4 key detected during startup.");

                // 2. Read current settings from registry
                bool currentShowSetupSetting = RegistryHelper.GetShowSetupOnLaunch();
                string currentArgs = RegistryHelper.GetLaunchArguments();
                string currentInstallPath = RegistryHelper.GetInstallPath();

                // 3. Resolve the configured path once before deciding whether setup is needed.
                string configuredInstallPath = currentInstallPath;
                var currentRootResolution = TitanfallManager.ResolveGameRoot(configuredInstallPath);
                bool coreVpkExists = currentRootResolution.Succeeded;
                if (coreVpkExists)
                {
                    currentInstallPath = currentRootResolution.ResolvedRoot;
                    if (!string.Equals(
                        configuredInstallPath,
                        currentInstallPath,
                        StringComparison.OrdinalIgnoreCase))
                    {
                        RegistryHelper.SaveInstallPath(currentInstallPath);
                        Debug.WriteLine($"[*] Persisted resolved direct-child game root: '{currentInstallPath}'.");
                    }
                }
                Debug.WriteLine(
                    $"[*] Current Install Path: '{currentInstallPath ?? "Not Set"}', " +
                    $"Core VPK Exists: {coreVpkExists}. {currentRootResolution.Message}");

                // 4. Determine if Setup window is needed. An install missing a file the client reads at start (for
                // example a VPK or bin\dxsupport.cfg after a drive was cleaned) goes through setup, whose download
                // pass verifies every file and fetches only what is gone.
                string missingLaunchFiles = null;
                bool installDamaged = coreVpkExists &&
                    TitanfallManager.TryDescribeMissingLaunchFiles(currentInstallPath, out missingLaunchFiles);
                if (installDamaged && !f4Pressed)
                {
                    ShowWarning(
                        $"Your Titanfall install at '{currentInstallPath}' is missing files the game needs: {missingLaunchFiles}.\n\n" +
                        "Setup will open now. It verifies every game file against its checksum and downloads only " +
                        "what is actually gone, so nothing extra is fetched.",
                        "R1Delta Install Damaged");
                }
                bool needsSetup = f4Pressed || !coreVpkExists || installDamaged || currentShowSetupSetting;
                LauncherLog.Write(
                    $"Needs setup? {needsSetup} (F4: {f4Pressed}, core VPK exists: {coreVpkExists}, " +
                    $"missing launch files: {(installDamaged ? missingLaunchFiles : "none")}, show setting: {currentShowSetupSetting})");

                // 5. Run Setup or Use Existing Settings
                if (needsSetup)
                {
                    Debug.WriteLine("[*] Launching Setup Window...");
                    SetupWindow setupWindow = null; // Assumes SetupWindow exists in R1Delta namespace
                    try
                    {
                        // Pass current settings to SetupWindow constructor
                        setupWindow = new SetupWindow(originalLauncherExeDir, currentShowSetupSetting, currentArgs);
                        DarkNet.Instance.SetWindowThemeWpf(setupWindow, Theme.Auto);

                        bool? dialogResult = setupWindow.ShowDialog();

                        if (dialogResult == true)
                        {
                            // Setup completed successfully (path validated, download done if needed)
                            finalInstallPath = setupWindow.SelectedPath;
                            finalShowSetupSetting = setupWindow.ShowSetupOnLaunch;
                            finalLaunchArgs += setupWindow.LaunchArguments;

                            Debug.WriteLine($"[*] Setup Window OK. Path: '{finalInstallPath}', ShowNextTime: {finalShowSetupSetting}, Args: '{finalLaunchArgs}'");

                            // Save the chosen settings back to the registry
                            RegistryHelper.SaveInstallPath(finalInstallPath); // Path saved by SetupWindow only if download happened, ensure it's saved here too.
                            RegistryHelper.SaveShowSetupOnLaunch(finalShowSetupSetting);
                            RegistryHelper.SaveLaunchArguments(setupWindow.LaunchArguments);

                            // F4 hint message box moved to SetupWindow.xaml.cs
                        }
                        else
                        {
                            // User cancelled the setup window
                            LauncherLog.Write("Setup window closed without completing (cancelled, or the error was reported by setup)");
                            Shutdown(0); // Exit gracefully using WPF's Shutdown
                            return;
                        }
                    }
                    finally
                    {
                        // If SetupWindow implements IDisposable (e.g., for IProgress), dispose it
                        (setupWindow as IDisposable)?.Dispose();
                    }
                }
                else
                {
                    // Setup is not needed only when the configured path was resolved above.
                    Debug.WriteLine("[*] Skipping Setup Window based on settings and resolved game root.");
                    finalInstallPath = currentInstallPath;
                    finalShowSetupSetting = currentShowSetupSetting;
                    finalLaunchArgs += currentArgs;
                }
            }
            catch (Exception ex)
            {
                LauncherLog.Write("initial setup check failed", ex);
                ShowError($"An unexpected error occurred during the initial setup check: {ex.Message}\nThe application will now exit.");
                Process.GetCurrentProcess().Kill(); // Use Shutdown
                return;
            }

            // --- Proceed to Launch ---

            // 6. Set Current Directory
            try
            {
                Directory.SetCurrentDirectory(finalInstallPath);
                Debug.WriteLine($"[*] Current Directory set to: {Directory.GetCurrentDirectory()}");
            }
            catch (Exception ex)
            {
                ShowError($"Fatal Error: Could not change directory to the game path:\n{finalInstallPath}\n\nError: {ex.Message}");
                Process.GetCurrentProcess().Kill(); // Use Shutdown
                return;
            }

            // 7. Force High Performance GPU (unchanged logic)
            IntPtr hNvApi = LoadLibraryW("nvapi64.dll"); // Attempt to load nvapi
            LoadLibraryW("TextShaping.dll"); // Load TextShaping
            // Optional: FreeLibrary(hNvApi); // Usually not needed, OS handles ref counting

            // 8. Set ContentId environment variable (unchanged logic)
            Environment.SetEnvironmentVariable("ContentId", "1025161");

            // 9. Verify the Titanfall Online binaries. Every hook of the SDK is a fixed address in
            //    this exact build, so a different build must stop here with a readable message
            //    instead of crashing inside the game.
            string tfoBinDir = TfoBinaries.ResolveBinDirectory(originalLauncherExeDir);
            var tfoProblems = TfoBinaries.Validate(tfoBinDir, TfoBinaries.Role.Client);
            if (tfoProblems.Count != 0)
            {
                ShowError(TfoBinaries.DescribeProblems(tfoBinDir, tfoProblems), "R1Delta Installation Error");
                Process.GetCurrentProcess().Kill();
                return;
            }

            // 10. Start the game executable. It loads the SDK and the Titanfall Online binaries by
            //     absolute path, so nothing is added to PATH. FROM_DELTA_LAUNCHER is the marker the
            //     executable checks before it starts the game itself.
            Environment.SetEnvironmentVariable("FROM_DELTA_LAUNCHER", "1");
            string gameExePath = null;
            try
            {
                var launcherDirAscii = EnsureAsciiLaunchPath(originalLauncherExeDir);
                gameExePath = Path.Combine(launcherDirAscii, GAME_EXECUTABLE);
                var psi = new ProcessStartInfo
                {
                    FileName = gameExePath,
                    WorkingDirectory = EnsureAsciiLaunchPath(finalInstallPath),
                    UseShellExecute = false,
                    Arguments = finalLaunchArgs,
                };
                LauncherLog.Write($"Starting {gameExePath} (working directory '{psi.WorkingDirectory}', arguments '{finalLaunchArgs}', R1Delta {BuildInfo.DisplayVersion}, {BuildInfo.Version})");
                psi.EnvironmentVariables["__COMPAT_LAYER"] = "NoDTToDITMouseBatch=1";
                if (!string.IsNullOrWhiteSpace(Environment.GetEnvironmentVariable(TfoBinaries.BinDirectoryEnvironmentVariable)))
                    psi.EnvironmentVariables[TfoBinaries.BinDirectoryEnvironmentVariable] = EnsureAsciiLaunchPath(tfoBinDir);
                Process.Start(psi);
            }
            catch (Exception ex)
            {
                LauncherLog.Write("starting the game executable failed", ex);
                ShowError(
                    LaunchFailureMessage.DescribeProcessStartFailure(
                        gameExePath ?? Path.Combine(originalLauncherExeDir, GAME_EXECUTABLE),
                        ex) +
                    "\n\nThe game cannot continue and has to exit.");
                Process.GetCurrentProcess().Kill();
                return;
            }
            Process.GetCurrentProcess().Kill();
        }


        // --- Helper Functions ---

        private static void ShowError(string message, string title = "R1Delta Launcher Error")
        {
            LauncherLog.Write($"error dialog '{title}': {message}");
            StartupDiagnostics.ShowDialog(title, $"{message}\n\nDiagnostic log:\n{LauncherLog.Path}", error: true);
        }

        private static void ShowWarning(string message, string title = "R1Delta Launcher Warning")
        {
            LauncherLog.Write($"warning dialog '{title}': {message}");
            StartupDiagnostics.ShowDialog(title, message, error: false);
        }

    }
}
