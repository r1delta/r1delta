using R1Delta;
using System;
using Velopack;

namespace launcher_ex
{
    internal static class Program
    {
        [STAThread]
        public static int Main(string[] args)
        {
            if (UninstallCleanup.TryHandleCommandLine(args))
                return 0;

            try
            {
                VelopackApp.Build()
                    .OnAfterInstallFastCallback(version =>
                    {
                        LauncherLog.Write($"[Velopack] AfterInstall {version}");
                        ShortcutHelper.CreateOrUpdateDedicatedServerShortcuts(AppContext.BaseDirectory, updateOnly: false);
                    })
                    .OnAfterUpdateFastCallback(version =>
                    {
                        LauncherLog.Write($"[Velopack] AfterUpdate {version}");
                        ShortcutHelper.CreateOrUpdateDedicatedServerShortcuts(AppContext.BaseDirectory, updateOnly: true);
                    })
                    .OnBeforeUninstallFastCallback(version =>
                    {
                        LauncherLog.Write($"[Velopack] BeforeUninstall {version}");
                        ShortcutHelper.RemoveDedicatedServerShortcuts();
                        UninstallCleanup.TryLaunchDetachedCleanupFromCurrentInstall();
                    })
                    .Run();
            }
            catch (Exception ex)
            {
                LauncherLog.Write("[Velopack] lifecycle hook handling failed", ex);
            }

            var app = new App();
            app.InitializeComponent();
            return app.Run();
        }
    }
}
