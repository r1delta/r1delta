# Build the Windows Tailcat DLL with Wine-compatible UDP socket setup.
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest

# Wine before SIO_UDP_NETRESET support does not report the ICMP resets
# Go is asking Winsock to suppress. Keep every other socket error intact.
function New-UdpOverlay([string]$Root, [string]$Work) {
    $source = Join-Path $Root 'src\net\fd_windows.go'
    $body = [IO.File]::ReadAllText($source)
    $call = '(?m)^\s*err = syscall\.WSAIoctl\(fd\.pfd\.Sysfd, windows\.SIO_UDP_NETRESET, [^\r\n]+\)\r?\n\s*if err != nil \{'
    $matchesFound = [regex]::Matches($body, $call)
    if ($matchesFound.Count -ne 1) {
        throw 'Go UDP socket setup changed. Review the Wine SIO_UDP_NETRESET override.'
    }
    $wineCheck = @'
const wsaeopnotsupp = syscall.Errno(10045)
		if err != nil && !(err == wsaeopnotsupp && syscall.NewLazyDLL("ntdll.dll").NewProc("wine_get_version").Find() == nil) {
'@
    $original = $matchesFound[0].Value
    $replacement = $original.Replace('if err != nil {', $wineCheck)
    $patched = Join-Path $Work 'fd_windows.go'
    $overlay = Join-Path $Work 'overlay.json'
    $encoding = [Text.UTF8Encoding]::new($false)
    [IO.File]::WriteAllText($patched, $body.Replace($original, $replacement), $encoding)
    $mapping = @{ Replace = @{ $source = $patched } } | ConvertTo-Json -Depth 3
    [IO.File]::WriteAllText($overlay, $mapping, $encoding)
    return $overlay
}

Push-Location (Join-Path $PSScriptRoot '..\src\networksystem\p2p\plugins\tailcat')
$work = Join-Path ([IO.Path]::GetTempPath()) ([IO.Path]::GetRandomFileName())
$root = Join-Path $work 'go'
try {
    $toolchain = go env GOROOT
    if ($LASTEXITCODE -ne 0) { throw 'Cannot locate Tailcat Go toolchain' }
    # Downloaded toolchains live under GOMODCACHE, where Go forbids overlays.
    # Give this build a private GOROOT path, leaving the SDK untouched.
    New-Item -ItemType Directory -Path $work | Out-Null
    New-Item -ItemType Junction -Path $root -Target $toolchain | Out-Null
    $overlay = New-UdpOverlay $root $work
    $env:GOROOT = $root
    $env:GOTOOLCHAIN = 'local'
    $env:CGO_ENABLED = '1'
    $env:GOOS = 'windows'
    $env:GOARCH = 'amd64'
    & (Join-Path $root 'bin\go.exe') build -trimpath "-overlay=$overlay" -buildmode=c-shared -ldflags='-s -w' -o r1delta_tailcat.dll .
    if ($LASTEXITCODE -ne 0) { throw 'Tailcat DLL build failed' }
} finally {
    Pop-Location
    if (Test-Path -LiteralPath $root) { [IO.Directory]::Delete($root) }
    if (Test-Path -LiteralPath $work) { Remove-Item -LiteralPath $work -Recurse -Force }
}
