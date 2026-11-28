# Shared helper functions for generating and verifying r1delta\content_manifest.txt.
# Format must match src/networksystem/scripterror_modding.{h,cpp} verbatim:
#   Line 1:  r1delta-content-manifest 1
#   Content: S <64 lowercase sha256 hex> <clean lowercase '/'-separated path>
#            (scripts/vscripts/** and resource/**/*.res|*.menu)
#   Modules: N <64 lowercase sha256 hex> <clean lowercase '/'-separated path>
#            (bin_delta/**/*.dll and bin_tfo/**/*.dll)
# Written as UTF-8 without BOM, LF line endings.

Set-StrictMode -Version Latest

$script:R1DeltaManifestHeader = 'r1delta-content-manifest 1'

function Get-R1DeltaNormalizedManifestPath {
    param(
        [Parameter(Mandatory = $true)]
        [string]$BaseDir,
        [Parameter(Mandatory = $true)]
        [string]$FilePath
    )

    $baseFull = [System.IO.Path]::GetFullPath($BaseDir).TrimEnd('\', '/') + [System.IO.Path]::DirectorySeparatorChar
    $fileFull = [System.IO.Path]::GetFullPath($FilePath)
    if (-not $fileFull.StartsWith($baseFull, [System.StringComparison]::OrdinalIgnoreCase)) {
        throw "Path '$FilePath' is outside mod directory '$BaseDir'"
    }

    $rel = $fileFull.Substring($baseFull.Length).Replace('\', '/').ToLowerInvariant()
    if ([string]::IsNullOrEmpty($rel) -or $rel.StartsWith('/') -or $rel.Contains(':') -or $rel.Contains('..') -or $rel.Contains('//')) {
        throw "Invalid normalized manifest relative path '$rel' (from '$FilePath')"
    }
    return $rel
}

function Get-R1DeltaLowerSha256 {
    param(
        [Parameter(Mandatory = $true)]
        [string]$Path
    )

    $hash = (Get-FileHash -LiteralPath $Path -Algorithm SHA256).Hash.ToLowerInvariant()
    if ($hash.Length -ne 64) {
        throw "Unexpected SHA-256 length for '$Path': '$hash'"
    }
    return $hash
}

function Get-R1DeltaManifestEntries {
    param(
        [Parameter(Mandatory = $true)]
        [string]$ModDir
    )

    $modFull = [System.IO.Path]::GetFullPath($ModDir)
    if (-not (Test-Path -LiteralPath $modFull -PathType Container)) {
        throw "Mod directory does not exist: $modFull"
    }

    $contentEntries = [System.Collections.Generic.SortedDictionary[string, string]]::new([System.StringComparer]::Ordinal)
    $moduleEntries = [System.Collections.Generic.SortedDictionary[string, string]]::new([System.StringComparer]::Ordinal)

    # Tracked content: scripts/vscripts/**
    $scriptsDir = Join-Path $modFull 'scripts\vscripts'
    if (Test-Path -LiteralPath $scriptsDir -PathType Container) {
        foreach ($file in Get-ChildItem -LiteralPath $scriptsDir -Recurse -File) {
            $rel = Get-R1DeltaNormalizedManifestPath -BaseDir $modFull -FilePath $file.FullName
            if ($contentEntries.ContainsKey($rel)) {
                throw "Duplicate normalized script path in manifest: $rel"
            }
            $contentEntries[$rel] = Get-R1DeltaLowerSha256 -Path $file.FullName
        }
    }

    # Tracked content: resource/**/*.res and resource/**/*.menu
    $resourceDir = Join-Path $modFull 'resource'
    if (Test-Path -LiteralPath $resourceDir -PathType Container) {
        foreach ($file in Get-ChildItem -LiteralPath $resourceDir -Recurse -File) {
            $ext = $file.Extension.ToLowerInvariant()
            if ($ext -ne '.res' -and $ext -ne '.menu') {
                continue
            }
            $rel = Get-R1DeltaNormalizedManifestPath -BaseDir $modFull -FilePath $file.FullName
            if ($contentEntries.ContainsKey($rel)) {
                throw "Duplicate normalized resource path in manifest: $rel"
            }
            $contentEntries[$rel] = Get-R1DeltaLowerSha256 -Path $file.FullName
        }
    }

    # Tracked modules: bin_delta/**/*.dll and bin_tfo/**/*.dll
    foreach ($sub in @('bin_delta', 'bin_tfo')) {
        $binDir = Join-Path $modFull $sub
        if (-not (Test-Path -LiteralPath $binDir -PathType Container)) {
            continue
        }
        foreach ($file in Get-ChildItem -LiteralPath $binDir -Recurse -File) {
            if ($file.Extension.ToLowerInvariant() -ne '.dll') {
                continue
            }
            $rel = Get-R1DeltaNormalizedManifestPath -BaseDir $modFull -FilePath $file.FullName
            if ($moduleEntries.ContainsKey($rel)) {
                throw "Duplicate normalized module path in manifest: $rel"
            }
            $moduleEntries[$rel] = Get-R1DeltaLowerSha256 -Path $file.FullName
        }
    }

    if ($contentEntries.Count -eq 0) {
        throw "No tracked content files found under '$modFull' (scripts/vscripts or resource/*.res|*.menu)"
    }

    return [PSCustomObject]@{
        Content = $contentEntries
        Modules = $moduleEntries
    }
}

function Format-R1DeltaContentManifest {
    param(
        [Parameter(Mandatory = $true)]
        $Entries
    )

    $sb = [System.Text.StringBuilder]::new()
    [void]$sb.Append($script:R1DeltaManifestHeader).Append("`n")
    foreach ($kv in $Entries.Content.GetEnumerator()) {
        [void]$sb.Append("S $($kv.Value) $($kv.Key)`n")
    }
    foreach ($kv in $Entries.Modules.GetEnumerator()) {
        [void]$sb.Append("N $($kv.Value) $($kv.Key)`n")
    }
    return $sb.ToString()
}

function Write-R1DeltaContentManifest {
    param(
        [Parameter(Mandatory = $true)]
        [string]$ModDir,
        [string]$OutputPath
    )

    if ([string]::IsNullOrWhiteSpace($OutputPath)) {
        $OutputPath = Join-Path ([System.IO.Path]::GetFullPath($ModDir)) 'content_manifest.txt'
    }

    $entries = Get-R1DeltaManifestEntries -ModDir $ModDir
    $text = Format-R1DeltaContentManifest -Entries $entries
    $utf8NoBom = [System.Text.UTF8Encoding]::new($false)
    [System.IO.File]::WriteAllText($OutputPath, $text, $utf8NoBom)

    return [PSCustomObject]@{
        OutputPath   = $OutputPath
        ContentCount = $entries.Content.Count
        ModuleCount  = $entries.Modules.Count
    }
}

function Test-R1DeltaContentManifest {
    param(
        [Parameter(Mandatory = $true)]
        [string]$ModDir,
        [string]$ManifestPath
    )

    if ([string]::IsNullOrWhiteSpace($ManifestPath)) {
        $ManifestPath = Join-Path ([System.IO.Path]::GetFullPath($ModDir)) 'content_manifest.txt'
    }
    if (-not (Test-Path -LiteralPath $ManifestPath -PathType Leaf)) {
        throw "Content manifest does not exist: $ManifestPath"
    }

    $rawBytes = [System.IO.File]::ReadAllBytes($ManifestPath)
    if ($rawBytes.Length -ge 3 -and $rawBytes[0] -eq 0xEF -and $rawBytes[1] -eq 0xBB -and $rawBytes[2] -eq 0xBF) {
        throw "Content manifest must not contain a UTF-8 BOM: $ManifestPath"
    }

    $actual = [System.Text.Encoding]::UTF8.GetString($rawBytes).Replace("`r`n", "`n")
    $entries = Get-R1DeltaManifestEntries -ModDir $ModDir
    $expected = Format-R1DeltaContentManifest -Entries $entries

    if ($actual -cne $expected) {
        $actualLines = $actual.Split("`n")
        $expectedLines = $expected.Split("`n")
        $limit = [Math]::Max($actualLines.Length, $expectedLines.Length)
        for ($i = 0; $i -lt $limit; $i++) {
            $a = if ($i -lt $actualLines.Length) { $actualLines[$i] } else { '<EOF>' }
            $e = if ($i -lt $expectedLines.Length) { $expectedLines[$i] } else { '<EOF>' }
            if ($a -cne $e) {
                throw "Content manifest mismatch at line $($i + 1): actual='$a', expected='$e'"
            }
        }
        throw "Content manifest does not match disk state: $ManifestPath"
    }

    return [PSCustomObject]@{
        ManifestPath = $ManifestPath
        ContentCount = $entries.Content.Count
        ModuleCount  = $entries.Modules.Count
    }
}
