<#
.SYNOPSIS
    Runs the full R1Delta release pipeline locally (build, native tests, P2P plugins,
    GUI launcher + offline tests, staging, manifest/payload verification, Velopack
    packaging, and symbol zip), matching .github/workflows/release.yml.
#>
[CmdletBinding()]
param(
    [string]$Version = 'v5.2.0',
    [string]$DisplayVersion = '',
    [string]$CoreDir = 'C:\Users\r3muxd\tmp\r1o_core_316993b',
    [string]$OutDir = 'C:\Users\r3muxd\tmp\r1delta-rewrite-scratch\release_local',
    [string]$BuildDir = '',
    [string]$UpdateRepoUrl = 'https://github.com/r1delta/r1delta',
    [switch]$SkipPlugins,
    [switch]$SkipNativeTests,
    [switch]$SkipLauncherTests,
    [switch]$SkipPackage,
    [switch]$KeepVersionHeader
)

$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest

function Invoke-Checked {
    param(
        [string]$Label,
        [scriptblock]$Action
    )
    Write-Host "`n=== $Label ===" -ForegroundColor Cyan
    $sw = [System.Diagnostics.Stopwatch]::StartNew()
    & $Action
    if ($LASTEXITCODE -ne 0) {
        throw "$Label failed with exit code $LASTEXITCODE"
    }
    $sw.Stop()
    Write-Host ("--- {0} finished in {1:N1}s ---" -f $Label, $sw.Elapsed.TotalSeconds) -ForegroundColor Green
}

function Import-VsDevEnv {
    if ((Get-Command cl -ErrorAction SilentlyContinue) -and (Get-Command msbuild -ErrorAction SilentlyContinue)) {
        return
    }
    $vswhere = 'C:\Program Files (x86)\Microsoft Visual Studio\Installer\vswhere.exe'
    if (-not (Test-Path -LiteralPath $vswhere)) {
        throw "vswhere.exe not found at $vswhere"
    }
    $vsPath = (& $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath | Select-Object -First 1).Trim()
    if (-not $vsPath) {
        throw 'Visual Studio with C++ x64 tools not found.'
    }
    $devCmd = Join-Path $vsPath 'Common7\Tools\VsDevCmd.bat'
    if (-not (Test-Path -LiteralPath $devCmd)) {
        throw "VsDevCmd.bat not found at $devCmd"
    }
    Write-Host "Importing VS x64 developer environment from $vsPath ..."
    $envLines = cmd /c "`"$devCmd`" -arch=amd64 -host_arch=amd64 -no_logo >nul && set"
    if ($LASTEXITCODE -ne 0) {
        throw "VsDevCmd.bat failed with exit code $LASTEXITCODE"
    }
    foreach ($line in $envLines) {
        $idx = $line.IndexOf('=')
        if ($idx -gt 0) {
            $name = $line.Substring(0, $idx)
            $val = $line.Substring($idx + 1)
            [System.Environment]::SetEnvironmentVariable($name, $val, 'Process')
        }
    }
}

$sdkRoot = [System.IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'))
$coreRoot = [System.IO.Path]::GetFullPath($CoreDir)
$outRoot = [System.IO.Path]::GetFullPath($OutDir)
$cmakeBuildDir = if ($BuildDir) { [System.IO.Path]::GetFullPath($BuildDir) } else { Join-Path $outRoot 'build_release' }
$nativeOut = Join-Path $outRoot 'native_out'
$stage = Join-Path $outRoot 'stage'
$vpkOut = Join-Path $outRoot 'release_out'
$pdbStage = Join-Path $outRoot 'pdb_stage'

if (-not (Test-Path -LiteralPath $coreRoot -PathType Container)) {
    throw "CoreDir does not exist: $coreRoot"
}

if ([string]::IsNullOrWhiteSpace($DisplayVersion)) {
    $DisplayVersion = $Version
}
$packVersion = $Version.TrimStart('v')
if ($packVersion -notmatch '^\d+\.\d+\.\d+(-[0-9A-Za-z.-]+)?$') {
    throw "Version '$Version' is not valid SemVer for Velopack packVersion '$packVersion'."
}

$commit = (git -C $sdkRoot rev-parse --short=12 HEAD).Trim()
if ($LASTEXITCODE -ne 0 -or -not $commit) {
    throw 'Could not resolve git commit from SDK repo.'
}

$totalSw = [System.Diagnostics.Stopwatch]::StartNew()
Import-VsDevEnv

# Ensure Strawberry/MSYS gcc is discoverable for Go CGO if not already on PATH
if (-not (Get-Command gcc -ErrorAction SilentlyContinue)) {
    foreach ($gccDir in @('C:\Strawberry\c\bin', 'C:\msys64\mingw64\bin', 'C:\msys64\ucrt64\bin')) {
        if (Test-Path -LiteralPath (Join-Path $gccDir 'gcc.exe')) {
            $env:PATH = "$gccDir;$env:PATH"
            break
        }
    }
}

New-Item -ItemType Directory -Force -Path $outRoot, $nativeOut | Out-Null

$versionHdr = Join-Path $sdkRoot 'src\public\r1dversion.h'
$origVersionHdr = [System.IO.File]::ReadAllText($versionHdr)
try {
    # 1. Stamp r1dversion.h
    $stamped = $origVersionHdr
    $stamped = $stamped -replace '#define R1D_VERSION "[^"]*"', "#define R1D_VERSION `"$Version`""
    $stamped = $stamped -replace '#define R1D_DISPLAY_VERSION "[^"]*"', "#define R1D_DISPLAY_VERSION `"$DisplayVersion`""
    $stamped = $stamped -replace '#define R1D_COMMIT "[^"]*"', "#define R1D_COMMIT `"$commit`""
    [System.IO.File]::WriteAllText($versionHdr, $stamped, [System.Text.UTF8Encoding]::new($false))
    Write-Host "Stamped r1dversion.h: version=$Version display=$DisplayVersion commit=$commit pack=$packVersion"

    # 2. Configure and build native SDK (Release)
    Invoke-Checked 'Configure native SDK (Release / Ninja)' {
        $nativeOutForward = $nativeOut.Replace('\', '/')
        cmake -S $sdkRoot -B $cmakeBuildDir -G Ninja `
            -DCMAKE_BUILD_TYPE=Release `
            '-DCMAKE_C_COMPILER=cl' '-DCMAKE_CXX_COMPILER=cl' '-DCMAKE_LINKER=link.exe' `
            '-DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreaded' `
            "-DR1D_BINARY_DIR:PATH=$nativeOutForward"
    }

    Invoke-Checked 'Build native SDK (Release / Ninja --parallel)' {
        cmake --build $cmakeBuildDir --parallel
    }

    # 3. Run native unit tests
    if (-not $SkipNativeTests) {
        Invoke-Checked 'Run native unit tests' {
            $testDir = Join-Path $nativeOut 'tests'
            Push-Location $testDir
            try {
                $tests = @(
                    'crash_report_minidump_tests.exe',
                    'dll_load_diagnostics_tests.exe',
                    'fastdl_tests.exe',
                    'filesystem_tests.exe',
                    'game_tests.exe',
                    'httpclient_tests.exe',
                    'p2p_tests.exe',
                    'rendering_tests.exe',
                    'scripterror_tests.exe',
                    'security_tests.exe'
                )
                foreach ($t in $tests) {
                    Write-Host "  -> $t"
                    & (Join-Path $testDir $t)
                    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
                }
                Write-Host '  -> hook_lifecycle_tests (client)'
                & (Join-Path $testDir 'hook_lifecycle_tests.exe')
                if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

                Write-Host '  -> hook_lifecycle_tests (dedicated)'
                & (Join-Path $testDir 'hook_lifecycle_tests.exe') -dedicated
                if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

                Write-Host '  -> hook_lifecycle_tests (fail-first)'
                $env:R1DELTA_HOOK_TEST_FAIL_FIRST = '1'
                try {
                    & (Join-Path $testDir 'hook_lifecycle_tests.exe')
                    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
                } finally {
                    Remove-Item Env:R1DELTA_HOOK_TEST_FAIL_FIRST -ErrorAction SilentlyContinue
                }
            } finally {
                Pop-Location
            }
        }
    }

    # 4. Build P2P overlay plugins (iroh + tailcat)
    $irohDll = Join-Path $sdkRoot 'src\networksystem\p2p\plugins\iroh\target\x86_64-pc-windows-msvc\release\r1delta_iroh.dll'
    $tailcatDll = Join-Path $sdkRoot 'src\networksystem\p2p\plugins\tailcat\r1delta_tailcat.dll'
    if (-not $SkipPlugins) {
        Invoke-Checked 'Build r1delta_iroh.dll (Rust)' {
            $cargoToolchainArgs = @()
            $sysroot = (rustc --print sysroot 2>$null | Select-Object -First 1)
            $hasCore = $sysroot -and (Get-ChildItem -LiteralPath (Join-Path $sysroot 'lib\rustlib\x86_64-pc-windows-msvc\lib') -Filter 'libcore-*.rlib' -ErrorAction SilentlyContinue)
            if (-not $hasCore) {
                $tc = rustup toolchain list | ForEach-Object { ($_ -split '\s+')[0] } | Where-Object { $_ -match '^\d+\.\d+\.\d+-x86_64-pc-windows-msvc$' } | Sort-Object -Descending | Select-Object -First 1
                if ($tc) {
                    Write-Host "  Active Rust sysroot lacks libcore; using toolchain +$tc"
                    $cargoToolchainArgs = @("+$tc")
                }
            }
            Push-Location (Join-Path $sdkRoot 'src\networksystem\p2p\plugins\iroh')
            try {
                & cargo @cargoToolchainArgs build --release --target x86_64-pc-windows-msvc
            } finally { Pop-Location }
        }

        Invoke-Checked 'Build r1delta_tailcat.dll (Go)' {
            Push-Location (Join-Path $sdkRoot 'src\networksystem\p2p\plugins\tailcat')
            try {
                $env:CGO_ENABLED = '1'
                $env:GOOS = 'windows'
                $env:GOARCH = 'amd64'
                go build -buildmode=c-shared -ldflags='-s -w' -o r1delta_tailcat.dll .
            } finally { Pop-Location }
        }
    }

    # 5. Build GUI launcher (sdklauncher)
    Invoke-Checked 'Build GUI launcher (sdklauncher Release)' {
        msbuild (Join-Path $sdkRoot 'src\sdklauncher\sdklauncher.csproj') `
            -restore -p:RestorePackagesConfig=true `
            -p:Configuration=Release -p:Platform=AnyCPU `
            "-p:R1DVersion=$Version" `
            "-p:R1DDisplayVersion=$DisplayVersion" `
            "-p:R1DCommit=$commit" `
            "-p:R1DeltaUpdateRepoUrl=$UpdateRepoUrl"
    }

    # 6. Run offline launcher tests
    if (-not $SkipLauncherTests) {
        Invoke-Checked 'Run offline launcher tests' {
            $launcher = Join-Path $sdkRoot 'src\sdklauncher\bin\Release\r1delta.exe'
            foreach ($rel in @(
                'tests\launcher\launcher_installer_integration_tests.ps1',
                'tests\launcher\launcher_install_progress_tests.ps1',
                'tests\launcher\fastdownload_httpclient_idle_tests.ps1',
                'tests\launcher\fastdownload_process_cleanup_tests.ps1'
            )) {
                $script = Join-Path $sdkRoot $rel
                Write-Host "  -> $rel"
                pwsh -NoProfile -ExecutionPolicy Bypass -File $script -LauncherPath $launcher
                if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
            }
        }
    }

    # 7. Stage release payload and verify
    Invoke-Checked 'Stage release payload and generate content_manifest.txt' {
        if (Test-Path -LiteralPath $stage) {
            Remove-Item -LiteralPath $stage -Recurse -Force
        }
        $stageMod = Join-Path $stage 'r1delta'
        $stageDelta = Join-Path $stageMod 'bin_delta'
        New-Item -ItemType Directory -Force -Path $stageDelta | Out-Null

        Get-ChildItem -LiteralPath $coreRoot -Force | Where-Object {
            $_.Name -notin @('.git', '.gitignore', 'README.md', 'bin_thirdparty', 'logs', 'crashes', 'demos', 'addons')
        } | ForEach-Object {
            if ($_.Name -eq 'r2port') {
                $dstR2 = Join-Path $stageMod 'r2port'
                New-Item -ItemType Directory -Force -Path $dstR2 | Out-Null
                Get-ChildItem -LiteralPath $_.FullName -Force | Where-Object { $_.Name -ne 'cache' } | ForEach-Object {
                    Copy-Item -LiteralPath $_.FullName -Destination (Join-Path $dstR2 $_.Name) -Recurse -Force
                }
            } else {
                Copy-Item -LiteralPath $_.FullName -Destination (Join-Path $stageMod $_.Name) -Recurse -Force
            }
        }

        Copy-Item -Path (Join-Path $coreRoot 'bin_thirdparty\*.dll') -Destination $stageDelta -Force
        Copy-Item -LiteralPath (Join-Path $nativeOut 'Titanfall.exe') -Destination $stage -Force
        Copy-Item -LiteralPath (Join-Path $nativeOut 'R1Delta_DS.exe') -Destination $stage -Force
        Copy-Item -Path (Join-Path $nativeOut 'r1delta\bin_delta\*.dll') -Destination $stageDelta -Force

        if (Test-Path -LiteralPath $irohDll) {
            Copy-Item -LiteralPath $irohDll -Destination $stageDelta -Force
        }
        if (Test-Path -LiteralPath $tailcatDll) {
            Copy-Item -LiteralPath $tailcatDll -Destination $stageDelta -Force
        }

        $launcherDir = Join-Path $sdkRoot 'src\sdklauncher\bin\Release'
        Copy-Item -LiteralPath (Join-Path $launcherDir 'r1delta.exe') -Destination $stage -Force
        Copy-Item -LiteralPath (Join-Path $launcherDir 'r1delta.exe.config') -Destination $stage -Force
        Copy-Item -LiteralPath (Join-Path $launcherDir 'tools') -Destination (Join-Path $stage 'tools') -Recurse -Force

        pwsh -NoProfile -ExecutionPolicy Bypass -File (Join-Path $sdkRoot 'ci\new_content_manifest.ps1') -ModDir $stageMod
        if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

        $verifyArgs = @('-StageDir', $stage)
        if ($SkipPlugins -and -not ((Test-Path -LiteralPath $irohDll) -and (Test-Path -LiteralPath $tailcatDll))) {
            $verifyArgs += '-AllowMissingP2PPlugins'
        }
        pwsh -NoProfile -ExecutionPolicy Bypass -File (Join-Path $sdkRoot 'ci\verify_release_payload.ps1') @verifyArgs
    }

    # 8. Package with Velopack and archive PDB symbols
    if (-not $SkipPackage) {
        Invoke-Checked 'Package with Velopack (vpk) and verify artifacts' {
            if (Test-Path -LiteralPath $vpkOut) {
                Remove-Item -LiteralPath $vpkOut -Recurse -Force
            }
            New-Item -ItemType Directory -Force -Path $vpkOut | Out-Null

            vpk pack `
                --packId R1Delta `
                --packVersion $packVersion `
                --packDir $stage `
                --mainExe r1delta.exe `
                --runtime win-x64 `
                --packTitle 'R1Delta' `
                --packAuthors 'Interstellar Modding Corporation' `
                --icon (Join-Path $sdkRoot 'src\sdklauncher\icon1.ico') `
                --outputDir $vpkOut `
                --delta BestSpeed
            if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

            pwsh -NoProfile -ExecutionPolicy Bypass -File (Join-Path $sdkRoot 'ci\verify_release_payload.ps1') `
                -StageDir $stage `
                -PackageDir $vpkOut `
                -PackagedPayload `
                -ExpectedVersion $packVersion
            if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

            if (Test-Path -LiteralPath $pdbStage) {
                Remove-Item -LiteralPath $pdbStage -Recurse -Force
            }
            New-Item -ItemType Directory -Force -Path $pdbStage | Out-Null
            Get-ChildItem -LiteralPath $nativeOut -Recurse -File -Filter '*.pdb' | Copy-Item -Destination $pdbStage -Force
            $symZip = Join-Path $outRoot "r1delta-symbols-$Version.zip"
            if (Test-Path -LiteralPath $symZip) { Remove-Item -LiteralPath $symZip -Force }
            Compress-Archive -Path (Join-Path $pdbStage '*') -DestinationPath $symZip -Force
            Write-Host "Release artifacts ready in: $vpkOut"
            Write-Host "Symbols archive ready at:   $symZip"
        }
    }
}
finally {
    if (-not $KeepVersionHeader) {
        [System.IO.File]::WriteAllText($versionHdr, $origVersionHdr, [System.Text.UTF8Encoding]::new($false))
    }
}

$totalSw.Stop()
Write-Host ("`nAll local release steps succeeded in {0:N1}s." -f $totalSw.Elapsed.TotalSeconds) -ForegroundColor Green
