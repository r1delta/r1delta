<#
.SYNOPSIS
    Generates or verifies r1delta\content_manifest.txt for script-error modding classification.
.DESCRIPTION
    Hashes every tracked content file (scripts/vscripts/**, resource/**/*.res, resource/**/*.menu)
    and shipped native module (bin_delta/**/*.dll, bin_tfo/**/*.dll) under the r1delta mod
    directory using the exact format parsed by src/networksystem/scripterror_modding.cpp.
.EXAMPLE
    pwsh -NoProfile -File ci\new_content_manifest.ps1 -ModDir stage\r1delta
.EXAMPLE
    pwsh -NoProfile -File ci\new_content_manifest.ps1 -RootDir stage -Verify
#>
[CmdletBinding()]
param(
    [string]$ModDir,
    [string]$RootDir,
    [string]$OutputPath,
    [switch]$Verify
)

$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest

. (Join-Path $PSScriptRoot 'content_manifest_lib.ps1')

if ([string]::IsNullOrWhiteSpace($ModDir)) {
    if ([string]::IsNullOrWhiteSpace($RootDir)) {
        throw 'Specify either -ModDir <path-to-r1delta> or -RootDir <package-root>.'
    }
    $ModDir = Join-Path $RootDir 'r1delta'
}

if ($Verify) {
    $res = Test-R1DeltaContentManifest -ModDir $ModDir -ManifestPath $OutputPath
    Write-Host "OK: verified $($res.ManifestPath) ($($res.ContentCount) content entries, $($res.ModuleCount) module entries)"
}
else {
    $res = Write-R1DeltaContentManifest -ModDir $ModDir -OutputPath $OutputPath
    Write-Host "Wrote $($res.OutputPath) ($($res.ContentCount) content entries, $($res.ModuleCount) module entries)"
}
