param(
    [Parameter(Mandatory = $true)]
    [string]$LauncherPath,
    # Host that is behind Cloudflare and publishes an ECH key; /cdn-cgi/trace answers "sni=encrypted" when the
    # server really saw an encrypted ClientHello.
    [string]$EchHost = 'crypto.cloudflare.com',
    # A real download host of the launcher (ECH-enabled Cloudflare zone).
    [string]$DownloadUrl = 'https://but.nobody-ca.me/r1/r1/GameInfo.txt',
    [long]$DownloadSize = 1622
)

# Live network test of the launcher's ECH support (FastDownloadService): the ECHConfigList is supplied by the
# launcher (DoH lookup, bundled seed, retry_configs), so ECH works even when the system resolver strips HTTPS records.
# Needs internet access to 1.1.1.1 and to the Cloudflare hosts above.

$logDirectory = Join-Path ([System.IO.Path]::GetTempPath()) ('r1delta-ech-log-' + [Guid]::NewGuid().ToString('N'))
$env:R1DELTA_LAUNCHER_LOG_DIR = $logDirectory
$ErrorActionPreference = 'Stop'
$binding = [System.Reflection.BindingFlags]'Public,NonPublic,Static,Instance'
$launcherFull = (Resolve-Path -LiteralPath $LauncherPath).Path
$assembly = [System.Reflection.Assembly]::LoadFrom($launcherFull)
$serviceType = $assembly.GetType('FastDownloadService', $true)
$requestType = $serviceType.GetNestedType('DownloadRequest', $binding)
$echModeType = $serviceType.GetNestedType('CurlEchMode', $binding)
$suppliedEch = [Enum]::Parse($echModeType, 'SuppliedConfig')
$echStore = $serviceType.GetNestedType('EchConfigStore', $binding)
$constructor = $serviceType.GetConstructor($binding, $null, [Type[]]@([string], [TimeSpan]), $null)
$downloadFiles = $serviceType.GetMethod('DownloadFilesAsync', $binding)
$curlAttempt = $serviceType.GetMethod('RunCurlAttemptAsync', $binding)
$buildCurlArguments = $serviceType.GetMethod('BuildCurlArguments', $binding)
$parseRetry = $serviceType.GetMethod('TryParseRetryConfigs', $binding)
$isAccepted = $serviceType.GetMethod('IsEchAcceptedLine', $binding)
$refreshEch = $serviceType.GetMethod('RefreshEchConfigsAsync', $binding)
$resolveBundledCurl = $serviceType.GetMethod('ResolveBundledCurlPath', $binding)
$bundledField = $serviceType.GetField('BundledEchConfigList', $binding)
$cachePathProperty = $echStore.GetProperty('CachePath', $binding)
$launcherLog = $assembly.GetType('launcher_ex.LauncherLog', $true)

# The ECHConfigList of the original launcher's 2026-10-27 seed, rotated out by Cloudflare since: a server rejects it
# and answers with retry_configs.
$staleSeed = 'AEX+DQBBwwAgACCfeC0d9U8Og1C7TXom52o4IkyBC3oHIZBcL3erINk+IgAEAAEAAQASY2xvdWRmbGFyZS1lY2guY29tAAA='

function Assert-True([bool]$Condition, [string]$Message) {
    if (-not $Condition) {
        throw "FAILED: $Message"
    }
    Write-Host "PASS: $Message"
}

function New-RequestArray([string]$Url, [string]$Destination, [long]$ExpectedSize) {
    $request = [Activator]::CreateInstance($requestType)
    $requestType.GetProperty('Url').SetValue($request, $Url)
    $requestType.GetProperty('DestinationPath').SetValue($request, $Destination)
    $requestType.GetProperty('ExpectedSize').SetValue($request, $ExpectedSize)
    $requests = [Array]::CreateInstance($requestType, 1)
    $requests.SetValue($request, 0)
    return ,$requests
}

function Get-LogText {
    $path = [string]$launcherLog.GetProperty('Path', $binding).GetValue($null)
    if (Test-Path -LiteralPath $path) { return (Get-Content -LiteralPath $path -Raw) }
    return ''
}

$root = Join-Path ([System.IO.Path]::GetTempPath()) ('r1delta-ech-' + [Guid]::NewGuid().ToString('N'))
# The per-host config cache lives in %LOCALAPPDATA%\R1Delta; keep what was there and put it back afterwards.
$cachePath = [string]$cachePathProperty.GetValue($null)
$cacheBackup = $null
if (Test-Path -LiteralPath $cachePath) { $cacheBackup = [System.IO.File]::ReadAllBytes($cachePath) }
$service = $null
try {
    New-Item -ItemType Directory -Path $root | Out-Null

    # --- curl --verbose line parsing (the two lines curl 8.23 prints when a server rejects the config) ---
    $retryLine1 = "* ECH: retry_configs $staleSeed"
    $retryLine2 = '* ECH: retry_configs for crypto.cloudflare.com from cloudflare-ech.com, 424 -105'
    $parseArgs = [object[]]@($retryLine1, $null)
    Assert-True ([bool]$parseRetry.Invoke($null, $parseArgs) -and $parseArgs[1] -eq $staleSeed) 'the retry_configs line yields the ECHConfigList'
    Assert-True (-not [bool]$parseRetry.Invoke($null, [object[]]@($retryLine2, $null))) 'the "retry_configs for <host>" line is not mistaken for a config'
    Assert-True ([bool]$isAccepted.Invoke($null, [object[]]@("* ECH: result 'succeeded' (inner=crypto.cloudflare.com, outer=cloudflare-ech.com)"))) 'curl 8.23 acceptance line is recognised'
    Assert-True ([bool]$isAccepted.Invoke($null, [object[]]@('* ECH: result: status is succeeded'))) 'older curl acceptance line is recognised'
    Assert-True (-not [bool]$isAccepted.Invoke($null, [object[]]@('* ECH: rejected, error:0A0001A8:SSL routines::ech required'))) 'a rejection is not an acceptance'

    # --- the curl command line carries the supplied config and requires ECH ---
    $probe = New-RequestArray "https://$EchHost/cdn-cgi/trace" (Join-Path $root 'probe.txt') 0
    $suppliedArguments = [string]$buildCurlArguments.Invoke($null, [object[]]@($probe.GetValue(0), [string]($root + '\probe.partial'), $staleSeed))
    Assert-True ($suppliedArguments -like '*--ech hard*' -and $suppliedArguments -like "*--ech ecl:$staleSeed*") 'the supplied-config pass requires ECH and passes the ECHConfigList'
    Assert-True ($suppliedArguments -like '*--verbose*') 'the supplied-config pass is verbose so retry_configs can be read'

    $curlPath = [string]$resolveBundledCurl.Invoke($null, $null)
    Assert-True (Test-Path -LiteralPath $curlPath -PathType Leaf) 'the hash-verified bundled curl is available'

    # --- DoH lookup: the launcher gets the current ECHConfigList for the host without the system resolver ---
    $service = $constructor.Invoke([object[]]@([string]$root, [TimeSpan]::FromSeconds(30)))
    if (Test-Path -LiteralPath $cachePath) { Remove-Item -LiteralPath $cachePath }
    $seedFromStore = [string]$echStore.GetMethod('Get', $binding).Invoke($null, [object[]]@($EchHost))
    Assert-True ($seedFromStore -eq [string]$bundledField.GetRawConstantValue()) 'with no cache the bundled seed is used'
    $refreshTask = $refreshEch.Invoke($null, [object[]]@([object]$probe, [System.Threading.CancellationToken]::None))
    Assert-True $refreshTask.Wait(30000) 'the DoH lookup finishes'
    $refreshTask.GetAwaiter().GetResult()
    $fresh = [string]$echStore.GetMethod('Get', $binding).Invoke($null, [object[]]@($EchHost))
    Assert-True ($fresh -ne $seedFromStore -or (Get-LogText) -like '*refreshed ECH config via*') 'DoH returned an ECHConfigList for the host'
    Assert-True ((Get-LogText) -like "*$EchHost*refreshed ECH config via 1.1.1.1*") 'the lookup went to 1.1.1.1 (IP-addressed DoH, no system resolver)'
    Assert-True ([bool]$echStore.GetMethod('IsValid', $binding).Invoke($null, [object[]]@($fresh))) 'the looked-up ECHConfigList is well formed'

    # --- stale config: the server rejects it, answers retry_configs, the launcher retries and ECH is accepted ---
    $echStore.GetMethod('Set', $binding).Invoke($null, [object[]]@($EchHost, $staleSeed))
    $traceDestination = Join-Path $root 'trace-stale.txt'
    $traceRequests = New-RequestArray "https://$EchHost/cdn-cgi/trace" $traceDestination 0
    $attempt = $curlAttempt.Invoke($service, [object[]]@([string]$curlPath, [object]$traceRequests, $suppliedEch, [System.Threading.CancellationToken]::None))
    Assert-True $attempt.Wait(60000) 'the ECH attempt with a stale config finishes'
    $result = $attempt.GetAwaiter().GetResult()
    $failures = $result.GetType().GetProperty('Failures', $binding).GetValue($result)
    Assert-True ($failures.Count -eq 0) 'the stale config does not fail the download'
    $log = Get-LogText
    Assert-True ($log -like "*$EchHost*server rejected our ECH config and sent retry_configs; retrying with them.*") 'the rejection and retry_configs pickup are logged'
    Assert-True ($log -like "*$EchHost*download finished, ECH accepted=True*") 'the retry is accepted with ECH'
    $trace = Get-Content -LiteralPath $traceDestination -Raw
    Assert-True ($trace -match 'sni=encrypted') 'the Cloudflare ECH test endpoint reports sni=encrypted (the server saw an encrypted ClientHello)'
    Assert-True ($trace -match 'http=http/2') 'the transfer ran over HTTP/2'
    Assert-True (([string]$echStore.GetMethod('Get', $binding).Invoke($null, [object[]]@($EchHost))) -ne $staleSeed) 'the retry_configs value replaced the stale cache entry'

    # --- the real download path against the launcher's download host: DoH refresh, then ECH required ---
    ([IDisposable]$service).Dispose()
    $service = $constructor.Invoke([object[]]@([string]$root, [TimeSpan]::FromSeconds(30)))
    $downloadDestination = Join-Path $root 'GameInfo.txt'
    $downloadRequests = New-RequestArray $DownloadUrl $downloadDestination $DownloadSize
    $downloadHost = ([Uri]$DownloadUrl).Host
    $download = $downloadFiles.Invoke($service, [object[]]@([object]$downloadRequests, [System.Threading.CancellationToken]::None))
    Assert-True $download.Wait(120000) 'DownloadFilesAsync finishes against the download host'
    $download.GetAwaiter().GetResult()
    Assert-True ((Test-Path -LiteralPath $downloadDestination) -and (Get-Item -LiteralPath $downloadDestination).Length -eq $DownloadSize) "the file arrived with the expected size ($DownloadSize bytes)"
    $log = Get-LogText
    Assert-True ($log -like "*$downloadHost*refreshed ECH config via*") 'the download host config was refreshed over DoH before the transfer'
    Assert-True ($log -like "*$downloadHost*download finished, ECH accepted=True*") 'the download used an accepted ECH handshake'
    Write-Host "INFO: launcher log excerpt:"
    ($log -split "`n" | Where-Object { $_ -like '*FastDownloadService*' }) | ForEach-Object { Write-Host "  $_" }

    # --- curl --verbose straight from the launcher's own arguments, for the record ---
    # Windows PowerShell 5.1 exposes normal native stderr as ErrorRecords. Keep
    # curl's verbose output without treating it as failure; check its exit code.
    $verbose = & {
        $ErrorActionPreference = 'Continue'
        & $curlPath --silent --output NUL --verbose --ech hard --ech "ecl:$fresh" "https://$EchHost/cdn-cgi/trace" 2>&1
        if ($LASTEXITCODE -ne 0) { throw "curl ECH probe failed with exit code $LASTEXITCODE" }
    } | Where-Object { $_ -match 'ECH' }
    $verbose | ForEach-Object { Write-Host "  curl: $_" }
    Assert-True (($verbose -join "`n") -match "ECH: result 'succeeded'") 'curl verbose shows ECH accepted against the Cloudflare ECH test host'

    Write-Host 'All launcher ECH tests passed.'
}
finally {
    if ($null -ne $service) { ([IDisposable]$service).Dispose() }
    if ($null -ne $cacheBackup) { [System.IO.File]::WriteAllBytes($cachePath, $cacheBackup) }
    elseif (Test-Path -LiteralPath $cachePath) { Remove-Item -LiteralPath $cachePath }
    if (Test-Path -LiteralPath $root) { Remove-Item -LiteralPath $root -Recurse -Force -ErrorAction SilentlyContinue }
}
