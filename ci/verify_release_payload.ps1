<#
.SYNOPSIS
    Verifies a staged R1Delta release payload and (optionally) its Velopack packaged output.
.DESCRIPTION
    Enforces every release invariant before publishing:
      - Zero Titanfall 1 DLLs or legacy 2015 layout artifacts
      - Exact byte sizes and SHA-256 digests of all 25 April 2017 TFO DLLs in r1delta\bin_tfo
      - All SDK, P2P plugin, and third-party DLLs in r1delta\bin_delta
      - .NET Framework 4.7.2 Velopack r1delta.exe with zero Squirrel/SharpCompress assemblies
      - Hash-verified bundled curl.exe
      - Core scripts, configs, wpatch, st_data.bin, R2 map patches, and AdminServer VGUI resources
      - Valid BOM-free r1delta\content_manifest.txt matching every file on disk
      - With -PackagedPayload: verifies Velopack releases.win.json, legacy RELEASES (for
        Clowd.Squirrel -> Velopack in-place upgrades), *-full.nupkg, and *Setup.exe
#>
[CmdletBinding()]
param(
    [Parameter(Mandatory = $true)]
    [string]$StageDir,
    [string]$PackageDir,
    [switch]$PackagedPayload,
    [string]$ExpectedVersion,
    [switch]$AllowMissingP2PPlugins
)

$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest

. (Join-Path $PSScriptRoot 'content_manifest_lib.ps1')

$script:Failures = [System.Collections.Generic.List[string]]::new()

function Assert-Check {
    param(
        [bool]$Condition,
        [string]$Message
    )
    if ($Condition) {
        Write-Host "PASS: $Message"
    }
    else {
        Write-Host "FAIL: $Message"
        $script:Failures.Add($Message)
    }
}

$stageFull = [System.IO.Path]::GetFullPath($StageDir)
if (-not (Test-Path -LiteralPath $stageFull -PathType Container)) {
    throw "StageDir does not exist: $stageFull"
}
$modDir = Join-Path $stageFull 'r1delta'

# 1. Required top-level files
foreach ($rel in @('r1delta.exe', 'r1delta.exe.config', 'Titanfall.exe', 'R1Delta_DS.exe', 'tools\curl\curl.exe')) {
    $full = Join-Path $stageFull $rel
    Assert-Check (Test-Path -LiteralPath $full -PathType Leaf) "top-level file present: $rel"
}

# Verify bundled curl.exe SHA-256 matches FastDownloadService.BundledCurlSha256
$curlPath = Join-Path $stageFull 'tools\curl\curl.exe'
if (Test-Path -LiteralPath $curlPath -PathType Leaf) {
    $curlSha = (Get-FileHash -LiteralPath $curlPath -Algorithm SHA256).Hash.ToLowerInvariant()
    Assert-Check ($curlSha -eq '8ccc93e6b939110636411df05cbcbcb41b2fc522e6d6b5f2666f4a07bf0c10a3') "bundled curl.exe SHA-256 matches launcher pin"
}

# 2. Launcher metadata: .NET 4.7.2, Velopack embedded, zero Squirrel/SharpCompress
$cfgPath = Join-Path $stageFull 'r1delta.exe.config'
if (Test-Path -LiteralPath $cfgPath -PathType Leaf) {
    $cfgText = Get-Content -LiteralPath $cfgPath -Raw
    Assert-Check ($cfgText -match 'sku="\.NETFramework,Version=v4\.7\.2"') 'r1delta.exe.config targets .NET Framework 4.7.2'
    Assert-Check ($cfgText -notmatch 'SharpCompress|Squirrel') 'r1delta.exe.config has no SharpCompress or Squirrel entries'
}

$launcherPath = Join-Path $stageFull 'r1delta.exe'
if (Test-Path -LiteralPath $launcherPath -PathType Leaf) {
    # Inspect manifest resources without locking the file in-process via byte load
    $asm = [System.Reflection.Assembly]::Load([System.IO.File]::ReadAllBytes($launcherPath))
    $resNames = @($asm.GetManifestResourceNames())
    $velopackMatches = @($resNames | Where-Object { $_ -match 'velopack' })
    $legacyMatches = @($resNames | Where-Object { $_ -match 'squirrel|sharpcompress|mono\.cecil|deltacompress' })
    Assert-Check ($velopackMatches.Count -gt 0) 'r1delta.exe embeds Velopack'
    Assert-Check ($legacyMatches.Count -eq 0) 'r1delta.exe embeds no Squirrel/SharpCompress/Mono.Cecil/DeltaCompression assemblies'
}

# 3. Forbidden legacy Titanfall 1 / 2015-engine / dev artifacts
$forbiddenRelPaths = @(
    'bin\x64_retail',
    'r1\bin\x64_retail',
    'r1delta\bin',
    'r1delta\bin_nexon',
    'r1delta\bin_thirdparty',
    'r1delta\platform',
    'r1delta\r1delta_ds.wpatch',
    'r1delta\r1delta_noorigin.wpatch',
    'r1delta\cfg\delta\st_data.bin',
    'dedicated.dll',
    'tests',
    '.git',
    'r1delta\.git',
    'r1delta\logs',
    'crashes'
)
foreach ($rel in $forbiddenRelPaths) {
    Assert-Check (-not (Test-Path -LiteralPath (Join-Path $stageFull $rel))) "forbidden legacy/dev path absent: $rel"
}

$strayPdbs = @(Get-ChildItem -LiteralPath $stageFull -Recurse -File -Filter '*.pdb' -ErrorAction SilentlyContinue)
Assert-Check ($strayPdbs.Count -eq 0) "no PDB symbols leaked into release stage (found $($strayPdbs.Count))"

$strayLegacyDlls = @(Get-ChildItem -LiteralPath $stageFull -Recurse -File -Filter '*.dll' -ErrorAction SilentlyContinue | Where-Object {
    $_.Name -match '^(dedicated|engine_r1o|materialsystem_nodx|SquirrelLib|SharpCompress|Mono\.Cecil|DeltaCompressionDotNet).*\.dll$'
})
Assert-Check ($strayLegacyDlls.Count -eq 0) "no legacy R1 or Squirrel DLLs anywhere in release stage (found $($strayLegacyDlls.Count))"

# 4. Exact 25 April 2017 TFO DLLs in r1delta\bin_tfo
$expectedTfo = [ordered]@{
    'tier0.dll'               = @(1941832,  '957CC35D0F9444DCB29B8A993DE2A0DA50FC555D8F0EB3E51F0D41747171C818')
    'vstdlib.dll'             = @(346440,   '1E15C3A942FEB479F436F021E1C26DF34EE8B9FFD83521614AD38C5FBCD6E7FE')
    'launcher.dll'            = @(1041736,  '10B75ABC67EADC02CF0BDCEBAB8BCA1EB76FD241ACA4D5A2A69A125A1B4AA0F6')
    'filesystem_stdio.dll'    = @(1903432,  '7EDF98A45B171F7168224A8C989C6F92CB09EBB8DE7DFD6333F64DA68BBA0E79')
    'engine.dll'              = @(7746376,  '7D85F8201F2A951A35DDB57DC8162169A1B3FA730B7A94B0CAEC002DCC569999')
    'inputsystem.dll'         = @(250184,   'B94CFCCC7D8786646D717A56CAA7448813F6CE19CB01CDC2327E9FB1F5AA4911')
    'vphysics.dll'            = @(1670472,  '229EB841628A677DFCC653D81F15C67F0D3D405F399BE1AF5024F17D61F6641B')
    'materialsystem_dx11.dll' = @(1946952,  'DB3606606534783DF674E02451F9DA9B7C0E3F20DB6850E3AA381DE34D7AA4AB')
    'datacache.dll'           = @(534344,   '94E851F8E3BE809907E1F22E974F974527F4F1F571B50CEDC69CBBCA93E38531')
    'studiorender.dll'        = @(386888,   '3E954D6F0EBB026553035EBFE31AD74065C3A2CC21DA7E899647B0C9BC6E9F50')
    'localize.dll'            = @(250184,   'F883A88F0C74719CAB96039E2C73521038135D40B5210FF2F479E326583D3EB4')
    'server_local.dll'        = @(13758792, '50FAAD928E0715A51AD624D0A3EB8F00F7FFAD9E66258DC95C960F9D11FF41E4')
    'GBClient.dll'            = @(339784,   '426E1811FB9B8DFEFAED33B946448D5D8D3DC667401CAF34B30350794FD319DD')
    'GFSDK_SSAO.win64.dll'    = @(979272,   'D2D0AF1AEEBF448733A49D41F30814680AD5D1929FE4C9E170CD2BD27C6B37F9')
    'GFSDK_TXAA.win64.dll'    = @(106824,   '5E7CC7694DF4463CC5D0F5402C952D2B0A57D2D21F054F5DFA46647ACF3D6D92')
    'd3dcompiler_47.dll'      = @(4470976,  '9AAD4901EA71D3C28DC1AFF593AAF39A121E4ED214BB57B06129E784A8D2EE60')
    'msvcr100.dll'            = @(829264,   'AE3CB6C6AFBA9A4AA5C85F66023C35338CA579B30326DD02918F9D55259503D5')
    'msvcp100.dll'            = @(608080,   '934D882EFD3C0F3F1EFBC238EF87708F3879F5BB456D30AF62F3368D58B6AA4C')
    'vgui2.dll'               = @(587592,   'A1C127717AEC58510B41B568BA5D06D78494BC7AF49E64E55C2B6DBDFF772FC4')
    'AdminServer.dll'         = @(1560392,  '86C298BDE88A83DC0E0FD94761678A804376149E5E0299587906836A9479D56C')
    'client.dll'              = @(13796680, 'C480EC1C45D79511D1D149B9E0511B8597EFB0BD1D984C4B24BF781D07C91C92')
    'vguimatsurface.dll'      = @(1554760,  '62E3DDF2F0F885F81A87435AAD4897CCDE789EEEB93B24D5AA32595861897AAB')
    'valve_avi.dll'           = @(248136,   '20BFBBF5C17D6BA3E99C4EF1742C922125354A7E30D85DF3C97F71FB4D2E91AF')
    'vaudio_speex.dll'        = @(259912,   '8F7031C4C96D5393BB050AA7C61D541676858F9393EE1B27FACB81EC71D3F666')
    'bink2w64.dll'            = @(444232,   'CEAB4BC46B2E40B0D58BB910FCBB5CD5181CF421E59616644E8F08F89B143200')
}

$tfoDir = Join-Path $modDir 'bin_tfo'
Assert-Check (Test-Path -LiteralPath $tfoDir -PathType Container) 'r1delta\bin_tfo directory exists'
if (Test-Path -LiteralPath $tfoDir -PathType Container) {
    $actualTfoDlls = @(Get-ChildItem -LiteralPath $tfoDir -File -Filter '*.dll')
    Assert-Check ($actualTfoDlls.Count -eq 25) "r1delta\bin_tfo contains exactly 25 DLLs (found $($actualTfoDlls.Count))"
    $allTfoValid = $true
    foreach ($kv in $expectedTfo.GetEnumerator()) {
        $p = Join-Path $tfoDir $kv.Key
        if (-not (Test-Path -LiteralPath $p -PathType Leaf)) {
            $script:Failures.Add("missing TFO DLL: $($kv.Key)")
            $allTfoValid = $false
            continue
        }
        $len = (Get-Item -LiteralPath $p).Length
        $sha = (Get-FileHash -LiteralPath $p -Algorithm SHA256).Hash.ToUpperInvariant()
        if ($len -ne $kv.Value[0] -or $sha -ne $kv.Value[1]) {
            $script:Failures.Add("TFO DLL mismatch for $($kv.Key): len=$len (exp $($kv.Value[0])), sha=$sha (exp $($kv.Value[1]))")
            $allTfoValid = $false
        }
    }
    Assert-Check $allTfoValid 'all 25 April 2017 TFO DLLs match pinned size and SHA-256'
}

# 5. SDK + third-party + P2P plugin DLLs in r1delta\bin_delta
$deltaDir = Join-Path $modDir 'bin_delta'
$requiredDeltaDlls = [System.Collections.Generic.List[string]]@(
    'r1delta.dll',
    'BugTrap-x64.dll',
    'CoherentUIGT.dll',
    'nmcogame64.dll',
    'EOSSDK-Win64-Shipping.dll',
    'discord_game_sdk.dll'
)
if (-not $AllowMissingP2PPlugins) {
    $requiredDeltaDlls.Add('r1delta_iroh.dll')
    $requiredDeltaDlls.Add('r1delta_tailcat.dll')
}
foreach ($dll in $requiredDeltaDlls) {
    Assert-Check (Test-Path -LiteralPath (Join-Path $deltaDir $dll) -PathType Leaf) "bin_delta module present: $dll"
}

# 6. Core mod files
$requiredCoreFiles = @(
    'GameInfo.txt',
    'r1delta.wpatch',
    'playlists.txt',
    'cfg\autoexec_delta.cfg',
    'cfg\startup_retail.cfg',
    'cfg\startup_dedi_retail.cfg',
    'cfg\buggy_binds.cfg',
    'cfg\client\st_data.bin',
    'admin\dialoggamepanelinfo.res',
    'admin\mainserverconfig.vdf',
    'resource\respawnscheme.res',
    'resource\ui\hudscoreboard.res',
    'resource\ui\menus\eog_scoreboard.menu',
    'resource\ui\menus\eog_scoreboard_bar_compact.res',
    'materials\r1d\worldborder_grid.vmt',
    'scripts\vscripts\autorun\sv_r1delta_fast_fallback.nut',
    'scripts\vscripts\autorun\sv_r1delta_worldborder.nut',
    'scripts\vscripts\client\cl_scoreboard.nut',
    'scripts\vscripts\ui\menu_eog_scoreboard.nut',
    'content_manifest.txt'
)
foreach ($rel in $requiredCoreFiles) {
    Assert-Check (Test-Path -LiteralPath (Join-Path $modDir $rel) -PathType Leaf) "r1delta mod file present: $rel"
}

$r2Patches = @(Get-ChildItem -LiteralPath (Join-Path $modDir 'r2port\patches') -Filter '*.r2patch' -ErrorAction SilentlyContinue)
Assert-Check ($r2Patches.Count -gt 0) "r1delta\r2port\patches contains R2 map patches ($($r2Patches.Count) files)"

# 7. Verify r1delta\content_manifest.txt matches disk exactly
try {
    $manifestResult = Test-R1DeltaContentManifest -ModDir $modDir
    Assert-Check ($manifestResult.ModuleCount -ge 31) "content_manifest.txt verified ($($manifestResult.ContentCount) content, $($manifestResult.ModuleCount) modules)"
}
catch {
    Assert-Check $false "content_manifest.txt verification failed: $($_.Exception.Message)"
}

# 8. Packaged Velopack artifacts (when -PackagedPayload or -PackageDir is given)
if ($PackagedPayload -or -not [string]::IsNullOrWhiteSpace($PackageDir)) {
    if ([string]::IsNullOrWhiteSpace($PackageDir)) {
        throw '-PackagedPayload requires -PackageDir <velopack-output-dir>.'
    }
    $pkgFull = [System.IO.Path]::GetFullPath($PackageDir)
    Assert-Check (Test-Path -LiteralPath $pkgFull -PathType Container) "PackageDir exists: $pkgFull"

    $releasesLegacy = Join-Path $pkgFull 'RELEASES'
    $releasesJson = Join-Path $pkgFull 'releases.win.json'
    $fullNupkgs = @(Get-ChildItem -LiteralPath $pkgFull -File -Filter '*-full.nupkg' -ErrorAction SilentlyContinue)
    $setups = @(Get-ChildItem -LiteralPath $pkgFull -File -Filter '*Setup.exe' -ErrorAction SilentlyContinue)

    Assert-Check (Test-Path -LiteralPath $releasesLegacy -PathType Leaf) 'legacy RELEASES file present (required for Clowd.Squirrel -> Velopack in-place upgrade)'
    Assert-Check (Test-Path -LiteralPath $releasesJson -PathType Leaf) 'Velopack releases.win.json present'
    Assert-Check ($fullNupkgs.Count -ge 1) "Velopack -full.nupkg present ($($fullNupkgs.Count) found)"
    Assert-Check ($setups.Count -ge 1) "Velopack Setup.exe present ($($setups.Count) found)"

    if ((Test-Path -LiteralPath $releasesLegacy) -and $fullNupkgs.Count -ge 1) {
        $targetPkg = $fullNupkgs | Sort-Object LastWriteTime -Descending | Select-Object -First 1
        $sha1 = (Get-FileHash -LiteralPath $targetPkg.FullName -Algorithm SHA1).Hash.ToUpperInvariant()
        $relText = Get-Content -LiteralPath $releasesLegacy -Raw
        Assert-Check ($relText -match [regex]::Escape($sha1) -and $relText -match [regex]::Escape($targetPkg.Name)) "RELEASES lists $($targetPkg.Name) with matching SHA-1"
        if (-not [string]::IsNullOrWhiteSpace($ExpectedVersion)) {
            $cleanVer = $ExpectedVersion.TrimStart('v')
            Assert-Check ($targetPkg.Name -like "*-$cleanVer-full.nupkg") "full nupkg matches ExpectedVersion $cleanVer"
        }
    }

    if (Test-Path -LiteralPath $releasesJson) {
        $parsed = Get-Content -LiteralPath $releasesJson -Raw | ConvertFrom-Json
        Assert-Check ($null -ne $parsed.Assets -and @($parsed.Assets).Count -ge 1) "releases.win.json parses and lists $(@($parsed.Assets).Count) asset(s)"
        if (-not [string]::IsNullOrWhiteSpace($ExpectedVersion)) {
            $cleanVer = $ExpectedVersion.TrimStart('v')
            $matchingVerAssets = @($parsed.Assets | Where-Object { $_.Version -eq $cleanVer })
            Assert-Check ($matchingVerAssets.Count -ge 1) "releases.win.json includes version $cleanVer"
        }
    }
}

if ($script:Failures.Count -gt 0) {
    Write-Error "Release payload verification FAILED with $($script:Failures.Count) failure(s):`n - $($script:Failures -join "`n - ")"
}
Write-Host "`nAll release payload checks passed."
