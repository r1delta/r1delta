param(
    # Build output directory holding Titanfall.exe, R1Delta_DS.exe and r1delta\bin_delta.
    [Parameter(Mandatory = $true)]
    [string]$BuildDir,
    # A complete Titanfall Online binary directory (the module files are copied; one is removed per case).
    [string]$TfoBin = 'C:\Users\r3muxd\oldtfobins',
    # Also exercise native client startup and read its error dialogs (opens windows; off by default).
    [switch]$ClientDialog,
    # Where the client's error dialogs are photographed (with -ClientDialog). Empty: no screenshots.
    [string]$ScreenshotDir = ''
)

# Starts the real executables against a copy of the game module directory that lost vstdlib.dll, which launcher.dll
# imports. LoadLibrary then fails with error 126 for launcher.dll; the message must name vstdlib.dll and the path it
# belongs at instead of blaming the Visual C++ runtime (docs/SDKLAUNCHER.md, src/launcher/dll_load_diagnostics.cpp).
#  - R1Delta_DS.exe (console): the text goes to stderr and the exit code is 0xBAD0C0DE.
#  - Titanfall.exe, with -ClientDialog: the same diagnostic through the GUI-selected and adjacent-content paths;
#    absent or directory-shaped local content markers must still take the GUI-launcher fallback.

$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot 'launcher_ui_helpers.ps1')

function Assert-True([bool]$Condition, [string]$Message) {
    if (-not $Condition) { throw "FAILED: $Message" }
    Write-Host "PASS: $Message"
}

$BuildDir = (Resolve-Path -LiteralPath $BuildDir).Path
$root = Join-Path ([System.IO.Path]::GetTempPath()) ('r1delta-loadfail-' + [Guid]::NewGuid().ToString('N'))
$content = Join-Path $root 'content'
$bin = Join-Path $root 'tfobin'
$expectedMissing = Join-Path $bin 'vstdlib.dll'
$savedBin = $env:R1DELTA_TFO_BIN
$savedFrom = $env:FROM_DELTA_LAUNCHER
try {
    New-Item -ItemType Directory -Force -Path (Join-Path $content 'r1'), $bin | Out-Null
    Set-Content -LiteralPath (Join-Path $content 'r1\GameInfo.txt') -Value 'x'
    Get-ChildItem -LiteralPath $TfoBin -Filter '*.dll' -File | Copy-Item -Destination $bin
    Remove-Item -LiteralPath $expectedMissing
    Assert-True (-not (Test-Path -LiteralPath $expectedMissing)) 'the module directory copy has no vstdlib.dll'
    $env:R1DELTA_TFO_BIN = $bin

    # --- dedicated server: stderr ---
    $env:FROM_DELTA_LAUNCHER = $null
    $dedicated = Start-Process -FilePath (Join-Path $BuildDir 'R1Delta_DS.exe') -WorkingDirectory $content -PassThru -NoNewWindow `
        -ArgumentList '-r1delta_userdir', (Join-Path $root 'userdir') `
        -RedirectStandardError (Join-Path $root 'ds_err.txt') -RedirectStandardOutput (Join-Path $root 'ds_out.txt')
    Assert-True $dedicated.WaitForExit(60000) 'the dedicated server exits on the load failure'
    $text = Get-Content -LiteralPath (Join-Path $root 'ds_err.txt') -Raw
    Assert-True ($dedicated.ExitCode -eq -1160724258) 'the dedicated server exits with the SDK fatal exit code 0xBAD0C0DE'
    Assert-True ($text -like '*Failed to load launcher.dll (error 126)*') 'dedicated: the message names launcher.dll and error 126'
    Assert-True ($text -like '*Missing file: vstdlib.dll (needed by launcher.dll)*') 'dedicated: the message names the missing import vstdlib.dll'
    Assert-True ($text -like "*$expectedMissing*") 'dedicated: the message gives the exact path vstdlib.dll belongs at'
    Assert-True ($text -like '*Working directory:*' -and $text -like '*Searched after the file*') 'dedicated: the message lists the working directory and searched folders'
    Assert-True ($text -notlike '*vc_redist*') 'dedicated: the Visual C++ runtime is not blamed'
    Write-Host '--- dedicated server output ---'
    Write-Host $text

    # --- client: dialog (opens a real dialog on the desktop, so only on request) ---
    if ($ClientDialog) {
        $env:FROM_DELTA_LAUNCHER = '1'
        $client = Start-Process -FilePath (Join-Path $BuildDir 'Titanfall.exe') -WorkingDirectory $content -PassThru `
            -ArgumentList '-r1delta_userdir', (Join-Path $root 'userdir')
        $dialog = Wait-ProcessWindow $client.Id 'R1Delta Launcher Error' 60
        Assert-True ($null -ne $dialog) 'the client shows an "R1Delta Launcher Error" dialog for the load failure'
        $dialogText = Get-WindowText $dialog
        Assert-True ($dialogText -like '*Missing file: vstdlib.dll*' -and $dialogText -like "*$expectedMissing*") 'the dialog names vstdlib.dll and its expected path'
        if ($ScreenshotDir) { Save-WindowImage $dialog (Join-Path $ScreenshotDir 'launcher_dll_load_failure.png') }
        Invoke-WindowButton $dialog 'OK'
        Assert-True $client.WaitForExit(30000) 'the client exits after the dialog is dismissed'
        Assert-True ($client.ExitCode -eq -1160724258) 'the client exits with the SDK fatal exit code 0xBAD0C0DE'

        # A colocated content root must start the SDK with no launcher environment marker.
        $localRoot = Join-Path $root 'local'
        $localSdkBin = Join-Path $localRoot 'r1delta\bin_delta'
        New-Item -ItemType Directory -Force -Path (Join-Path $localRoot 'r1'), $localSdkBin | Out-Null
        Set-Content -LiteralPath (Join-Path $localRoot 'r1\GameInfo.txt') -Value 'x'
        Copy-Item -LiteralPath (Join-Path $BuildDir 'Titanfall.exe') -Destination $localRoot
        Get-ChildItem -LiteralPath (Join-Path $BuildDir 'r1delta\bin_delta') -Filter '*.dll' -File |
            Copy-Item -Destination $localSdkBin
        Copy-Item -LiteralPath (Join-Path $BuildDir 'r1delta\r1delta.wpatch') -Destination (Join-Path $localRoot 'r1delta')
        $env:FROM_DELTA_LAUNCHER = $null
        $client = Start-Process -FilePath (Join-Path $localRoot 'Titanfall.exe') -WorkingDirectory $root -PassThru `
            -ArgumentList '-r1delta_userdir', (Join-Path $root 'userdir')
        $dialog = Wait-ProcessWindow $client.Id 'R1Delta Launcher Error' 60
        Assert-True ($null -ne $dialog) 'the local-content client reaches the SDK without FROM_DELTA_LAUNCHER'
        $dialogText = Get-WindowText $dialog
        Assert-True ($dialogText -like '*Missing file: vstdlib.dll*' -and $dialogText -like "*$expectedMissing*") `
            'local content: startup reports the TFO dependency failure, not a GUI handoff'
        if ($ScreenshotDir) { Save-WindowImage $dialog (Join-Path $ScreenshotDir 'launcher_local_content.png') }
        Invoke-WindowButton $dialog 'OK'
        Assert-True $client.WaitForExit(30000) 'the local-content client exits after the dialog is dismissed'
        Assert-True ($client.ExitCode -eq -1160724258) 'local content: the SDK owns the fatal exit'

        # A missing marker, or a directory with the marker's name, is not local game content.
        foreach ($markerKind in @('missing', 'directory')) {
            $fallbackRoot = Join-Path $root ('fallback-' + $markerKind)
            New-Item -ItemType Directory -Force -Path $fallbackRoot | Out-Null
            if ($markerKind -eq 'directory') {
                New-Item -ItemType Directory -Force -Path (Join-Path $fallbackRoot 'r1\GameInfo.txt') | Out-Null
            }
            Copy-Item -LiteralPath (Join-Path $BuildDir 'Titanfall.exe') -Destination $fallbackRoot
            $client = Start-Process -FilePath (Join-Path $fallbackRoot 'Titanfall.exe') -WorkingDirectory $content -PassThru `
                -ArgumentList '-r1delta_userdir', (Join-Path $root 'userdir')
            $dialog = Wait-ProcessWindow $client.Id 'R1Delta Launcher Error' 30
            Assert-True ($null -ne $dialog) "$markerKind local marker: the client takes the GUI-launcher fallback"
            $dialogText = Get-WindowText $dialog
            Assert-True ($dialogText -like '*Failed to start the launcher!*') `
                "$markerKind local marker: the absent GUI launcher is reported instead of loading the SDK"
            Invoke-WindowButton $dialog 'OK'
            Assert-True $client.WaitForExit(30000) "$markerKind local marker: the client exits after fallback"
            Assert-True ($client.ExitCode -eq 1) "$markerKind local marker: the existing handoff exit code is preserved"
        }
    }

    Write-Host 'All launcher load failure tests passed.'
}
finally {
    $env:R1DELTA_TFO_BIN = $savedBin
    $env:FROM_DELTA_LAUNCHER = $savedFrom
    if ($null -ne $client -and -not $client.HasExited) { $client.Kill() }
    if (Test-Path -LiteralPath $root) { Remove-Item -LiteralPath $root -Recurse -Force -ErrorAction SilentlyContinue }
}
