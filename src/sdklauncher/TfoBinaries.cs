using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Security.Cryptography;
using System.Text;
using launcher_ex;

namespace R1Delta
{
    /// <summary>
    /// The Titanfall Online (April 2017) binaries the native executables load, and the layout of the
    /// R1Delta package around them. The rewrite never loads a Titanfall 1 binary, so this list replaces
    /// the R1 DLL entries of the old download manifest. Titanfall Online binaries are not downloaded by
    /// the launcher: they ship in the package (docs/SDKLAUNCHER.md, "Titanfall Online binaries") and are
    /// only verified here.
    /// </summary>
    internal static class TfoBinaries
    {
        /// <summary>Executable that needs a file: the client (also hosts listen servers) or the dedicated server.</summary>
        [Flags]
        internal enum Role
        {
            Dedicated = 1,
            Client = 2,
        }

        internal const Role Shared = Role.Client | Role.Dedicated;

        internal const string BinDirectoryEnvironmentVariable = "R1DELTA_TFO_BIN";
        internal const string DefaultBinDirectoryName = "bin_tfo";

        internal readonly struct TfoFile
        {
            internal TfoFile(string name, long size, string sha256, Role roles)
            {
                Name = name;
                Size = size;
                Sha256 = sha256;
                Roles = roles;
            }

            internal string Name { get; }
            internal long Size { get; }
            internal string Sha256 { get; }
            internal Role Roles { get; }
        }

        internal enum ProblemKind
        {
            DirectoryMissing,
            FileMissing,
            WrongSize,
            WrongHash,
        }

        internal readonly struct Problem
        {
            internal Problem(ProblemKind kind, string name, string detail)
            {
                Kind = kind;
                Name = name;
                Detail = detail;
            }

            internal ProblemKind Kind { get; }
            internal string Name { get; }
            internal string Detail { get; }
        }

        // Files of C:\Users\r3muxd\oldtfobins that the game loads (docs/SDKLAUNCHER.md lists how the set
        // was derived). Size and SHA-256 are those of the supported build: every hook of the SDK is a
        // fixed address in it.
        internal static readonly TfoFile[] Files =
        {
            new TfoFile("tier0.dll",                1941832, "957CC35D0F9444DCB29B8A993DE2A0DA50FC555D8F0EB3E51F0D41747171C818", Shared),
            new TfoFile("vstdlib.dll",               346440, "1E15C3A942FEB479F436F021E1C26DF34EE8B9FFD83521614AD38C5FBCD6E7FE", Shared),
            new TfoFile("launcher.dll",             1041736, "10B75ABC67EADC02CF0BDCEBAB8BCA1EB76FD241ACA4D5A2A69A125A1B4AA0F6", Shared),
            new TfoFile("filesystem_stdio.dll",     1903432, "7EDF98A45B171F7168224A8C989C6F92CB09EBB8DE7DFD6333F64DA68BBA0E79", Shared),
            new TfoFile("engine.dll",               7746376, "7D85F8201F2A951A35DDB57DC8162169A1B3FA730B7A94B0CAEC002DCC569999", Shared),
            new TfoFile("inputsystem.dll",           250184, "B94CFCCC7D8786646D717A56CAA7448813F6CE19CB01CDC2327E9FB1F5AA4911", Shared),
            new TfoFile("vphysics.dll",             1670472, "229EB841628A677DFCC653D81F15C67F0D3D405F399BE1AF5024F17D61F6641B", Shared),
            new TfoFile("materialsystem_dx11.dll",  1946952, "DB3606606534783DF674E02451F9DA9B7C0E3F20DB6850E3AA381DE34D7AA4AB", Shared),
            new TfoFile("datacache.dll",             534344, "94E851F8E3BE809907E1F22E974F974527F4F1F571B50CEDC69CBBCA93E38531", Shared),
            new TfoFile("studiorender.dll",          386888, "3E954D6F0EBB026553035EBFE31AD74065C3A2CC21DA7E899647B0C9BC6E9F50", Shared),
            new TfoFile("localize.dll",              250184, "F883A88F0C74719CAB96039E2C73521038135D40B5210FF2F479E326583D3EB4", Shared),
            new TfoFile("server_local.dll",        13758792, "50FAAD928E0715A51AD624D0A3EB8F00F7FFAD9E66258DC95C960F9D11FF41E4", Shared),
            new TfoFile("GBClient.dll",              339784, "426E1811FB9B8DFEFAED33B946448D5D8D3DC667401CAF34B30350794FD319DD", Shared),
            new TfoFile("GFSDK_SSAO.win64.dll",      979272, "D2D0AF1AEEBF448733A49D41F30814680AD5D1929FE4C9E170CD2BD27C6B37F9", Shared),
            new TfoFile("GFSDK_TXAA.win64.dll",      106824, "5E7CC7694DF4463CC5D0F5402C952D2B0A57D2D21F054F5DFA46647ACF3D6D92", Shared),
            new TfoFile("d3dcompiler_47.dll",       4470976, "9AAD4901EA71D3C28DC1AFF593AAF39A121E4ED214BB57B06129E784A8D2EE60", Shared),
            new TfoFile("msvcr100.dll",              829264, "AE3CB6C6AFBA9A4AA5C85F66023C35338CA579B30326DD02918F9D55259503D5", Shared),
            new TfoFile("msvcp100.dll",              608080, "934D882EFD3C0F3F1EFBC238EF87708F3879F5BB456D30AF62F3368D58B6AA4C", Shared),

            new TfoFile("vgui2.dll",                 587592, "A1C127717AEC58510B41B568BA5D06D78494BC7AF49E64E55C2B6DBDFF772FC4", Shared),
            new TfoFile("AdminServer.dll",          1560392, "86C298BDE88A83DC0E0FD94761678A804376149E5E0299587906836A9479D56C", Role.Dedicated),

            new TfoFile("client.dll",              13796680, "C480EC1C45D79511D1D149B9E0511B8597EFB0BD1D984C4B24BF781D07C91C92", Role.Client),
            new TfoFile("vguimatsurface.dll",       1554760, "62E3DDF2F0F885F81A87435AAD4897CCDE789EEEB93B24D5AA32595861897AAB", Role.Client),
            new TfoFile("valve_avi.dll",             248136, "20BFBBF5C17D6BA3E99C4EF1742C922125354A7E30D85DF3C97F71FB4D2E91AF", Role.Client),
            new TfoFile("vaudio_speex.dll",          259912, "8F7031C4C96D5393BB050AA7C61D541676858F9393EE1B27FACB81EC71D3F666", Role.Client),
            new TfoFile("bink2w64.dll",              444232, "CEAB4BC46B2E40B0D58BB910FCBB5CD5181CF421E59616644E8F08F89B143200", Role.Client),
        };

        // Modules the SDK maps itself, before the game's launcher, under r1delta\bin_delta. They replace
        // Nexon binaries that the game imports by name and are built together with the SDK, so they have
        // no fixed hash here.
        private static readonly string[] SdkModules =
        {
            "r1delta.dll",
            "BugTrap-x64.dll",
            "CoherentUIGT.dll",
            "nmcogame64.dll",
        };

        /// <summary>
        /// Directory with the Titanfall Online binaries: R1DELTA_TFO_BIN when set, else
        /// r1delta\bin_tfo next to the launcher (the rule of the native executables).
        /// </summary>
        internal static string ResolveBinDirectory(string launcherDirectory)
        {
            string overridePath = Environment.GetEnvironmentVariable(BinDirectoryEnvironmentVariable);
            if (!string.IsNullOrWhiteSpace(overridePath))
            {
                string trimmed = overridePath.Trim().Trim('"');
                if (!string.IsNullOrWhiteSpace(trimmed))
                {
                    string root = null;
                    try { root = Path.GetPathRoot(trimmed); } catch (ArgumentException) { }
                    if (!string.Equals(trimmed, root, StringComparison.OrdinalIgnoreCase))
                        trimmed = trimmed.TrimEnd(Path.DirectorySeparatorChar, Path.AltDirectorySeparatorChar);
                    return trimmed;
                }
            }

            return Path.Combine(launcherDirectory, App.R1DELTA_SUBDIR, DefaultBinDirectoryName);
        }

        /// <summary>
        /// Checks that the files the native client loads from the launcher's directory exist.
        /// Returns null when the layout is complete, else a message for the user.
        /// </summary>
        internal static string ValidatePackageLayout(string launcherDirectory)
        {
            string modDirectory = Path.Combine(launcherDirectory, App.R1DELTA_SUBDIR);
            var missing = new List<string>();

            if (!Directory.Exists(modDirectory))
            {
                return $"Essential directory '{App.R1DELTA_SUBDIR}' not found in:\n{launcherDirectory}\n\n" +
                       "This usually means the R1Delta package was not installed or extracted correctly.\n\n" +
                       "Please reinstall R1Delta, or extract *ALL* files and folders of the R1Delta package " +
                       "directly into a new, empty folder that also holds this launcher.";
            }

            if (!File.Exists(Path.Combine(launcherDirectory, "Titanfall.exe")))
            {
                missing.Add("Titanfall.exe");
            }

            string sdkDirectory = Path.Combine(modDirectory, "bin_delta");
            foreach (string module in SdkModules)
            {
                if (!File.Exists(Path.Combine(sdkDirectory, module)))
                {
                    missing.Add(Path.Combine(App.R1DELTA_SUBDIR, "bin_delta", module));
                }
            }

            if (missing.Count == 0)
            {
                return null;
            }

            return $"These R1Delta files are missing from:\n{launcherDirectory}\n\n  " +
                   string.Join("\n  ", missing) +
                   "\n\nPlease reinstall R1Delta, or extract *ALL* files and folders of the R1Delta package " +
                   "directly into the folder that holds this launcher.";
        }

        /// <summary>
        /// Checks the files of one role in a directory against the supported build by size and SHA-256.
        /// A file that is missing or has the wrong size is not hashed.
        /// </summary>
        internal static List<Problem> Validate(string directory, Role role)
        {
            var problems = new List<Problem>();

            if (!Directory.Exists(directory))
            {
                problems.Add(new Problem(ProblemKind.DirectoryMissing, directory, "directory does not exist"));
                return problems;
            }

            foreach (TfoFile file in Files.Where(f => (f.Roles & role) != 0))
            {
                string path = Path.Combine(directory, file.Name);
                var info = new FileInfo(path);

                if (!info.Exists)
                {
                    problems.Add(new Problem(ProblemKind.FileMissing, file.Name, "missing"));
                    continue;
                }

                if (info.Length != file.Size)
                {
                    problems.Add(new Problem(
                        ProblemKind.WrongSize,
                        file.Name,
                        $"size {info.Length} bytes, expected {file.Size}"));
                    continue;
                }

                string actual;
                try
                {
                    actual = ComputeSha256(path);
                }
                catch (Exception ex) when (ex is IOException || ex is UnauthorizedAccessException)
                {
                    problems.Add(new Problem(ProblemKind.FileMissing, file.Name, $"cannot be read: {ex.Message}"));
                    continue;
                }

                if (!string.Equals(actual, file.Sha256, StringComparison.OrdinalIgnoreCase))
                {
                    problems.Add(new Problem(ProblemKind.WrongHash, file.Name, $"SHA-256 {actual}, expected {file.Sha256}"));
                }
            }

            return problems;
        }

        internal static string DescribeProblems(string directory, IReadOnlyList<Problem> problems)
        {
            const int MaxListed = 12;

            var text = new StringBuilder();
            text.AppendFormat("The Titanfall Online binaries in:\n{0}\n\nare missing or are not the supported build (April 2017):\n", directory);

            foreach (Problem problem in problems.Take(MaxListed))
            {
                text.AppendFormat("\n  {0}: {1}", problem.Name, problem.Detail);
            }

            if (problems.Count > MaxListed)
            {
                text.AppendFormat("\n  ... and {0} more", problems.Count - MaxListed);
            }

            text.Append("\n\nR1Delta needs exactly these files; a different Titanfall Online build crashes the game.");
            text.AppendFormat(
                "\nThey ship with the R1Delta package in '{0}\\{1}'. Reinstall R1Delta to restore them, or point the " +
                "environment variable {2} at a folder that holds them.",
                App.R1DELTA_SUBDIR,
                DefaultBinDirectoryName,
                BinDirectoryEnvironmentVariable);

            if (!string.IsNullOrEmpty(Environment.GetEnvironmentVariable(BinDirectoryEnvironmentVariable)))
            {
                text.AppendFormat("\n\n{0} is set in your environment and overrides the default folder.", BinDirectoryEnvironmentVariable);
            }

            return text.ToString();
        }

        private static string ComputeSha256(string path)
        {
            using (var stream = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.Read, 1 << 16))
            using (var sha = SHA256.Create())
            {
                byte[] hash = sha.ComputeHash(stream);
                var hex = new StringBuilder(hash.Length * 2);
                foreach (byte b in hash)
                {
                    hex.Append(b.ToString("X2"));
                }

                return hex.ToString();
            }
        }
    }
}
