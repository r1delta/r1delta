param(
    [Parameter(Mandatory = $true)]
    [string]$LauncherPath
)

# Redirect the launcher log before any launcher code can write it (the log path is resolved once per process).
$logDirectory = Join-Path ([System.IO.Path]::GetTempPath()) ('r1delta-launcher-log-' + [Guid]::NewGuid().ToString('N'))
$env:R1DELTA_LAUNCHER_LOG_DIR = $logDirectory
$ErrorActionPreference = 'Stop'
$binding = [System.Reflection.BindingFlags]'Public,NonPublic,Static,Instance'
$assembly = [System.Reflection.Assembly]::LoadFrom((Resolve-Path -LiteralPath $LauncherPath))
$manager = $assembly.GetType('R1Delta.TitanfallManager', $true)
$setupWindow = $assembly.GetType('launcher_ex.SetupWindow', $true)
$statusInterface = $assembly.GetType('R1Delta.IInstallProgressStatus', $true)
$registryHelper = $assembly.GetType('R1Delta.RegistryHelper', $true)
$resolve = $manager.GetMethod('ResolveGameRoot', $binding)
$hasSidecars = $manager.GetMethod('HasDownloadSidecars', $binding)
$deleteArtifacts = $manager.GetMethod('DeleteDownloadArtifacts', $binding)
$hasOwnership = $manager.GetMethod('HasValidManagedInstallOwnership', $binding)
$ensureOwnership = $manager.GetMethod('TryEnsureManagedInstallOwnership', $binding)
$removeOwnership = $manager.GetMethod('TryRemoveManagedInstallOwnership', $binding)
$hasLegacyProof = $manager.GetMethod('HasLegacyCompletedInstallProof', $binding)
$cleanupAuthorized = $manager.GetMethod('IsManagedCleanupAuthorized', $binding)
$acquireLease = $manager.GetMethod('TryAcquireInstallOperationLease', $binding)
$claimOneTimeWarning = $registryHelper.GetMethod('TryClaimOneTimeWarning', $binding)
$isRootOfVolume = $manager.GetMethod('IsRootOfVolume', $binding)
$driveRootRefusal = $manager.GetMethod('TryGetDriveRootRefusal', $binding)
$describeMissingLaunchFiles = $manager.GetMethod('TryDescribeMissingLaunchFiles', $binding)
$fileList = $assembly.GetType('launcher_ex.TitanfallFileList', $true).GetField('s_fileList', $binding).GetValue($null)
$launchFailure = $assembly.GetType('launcher_ex.LaunchFailureMessage', $true)
$launcherLog = $assembly.GetType('launcher_ex.LauncherLog', $true)
$startupDiagnostics = $assembly.GetType('launcher_ex.StartupDiagnostics', $true)
$progressText = $assembly.GetType('launcher_ex.InstallProgressText', $true)
$statusType = $assembly.GetType('R1Delta.InstallProgressStatus', $true)
$phaseType = $assembly.GetType('R1Delta.InstallProgressPhase', $true)
$transferPhaseType = $assembly.GetType('DownloadTransferPhase', $true)
$backendType = $assembly.GetType('DownloadBackend', $true)
$buildWarningMutexName = $registryHelper.GetMethod('BuildPrerequisiteWarningClaimMutexName', $binding)
$warningClaimVersion = [int]$registryHelper.GetField(
    'PrerequisiteWarningClaimVersion',
    $binding).GetRawConstantValue()

function Assert-True([bool]$Condition, [string]$Message) {
    if (-not $Condition) {
        throw "FAILED: $Message"
    }
    Write-Host "PASS: $Message"
}

function Get-Resolution([string]$Path) {
    return $resolve.Invoke($null, @($Path))
}

function Get-Property($Object, [string]$Name) {
    return $Object.GetType().GetProperty($Name, $binding).GetValue($Object)
}

$root = Join-Path ([System.IO.Path]::GetTempPath()) ('r1delta-installer-smoke-' + [Guid]::NewGuid().ToString('N'))
try {
    New-Item -ItemType Directory -Path $root | Out-Null
    $testSid = 'S-1-5-21-123-456-789-1001'
    $warningMutexName = [string]$buildWarningMutexName.Invoke(
        $null,
        [object[]]@($testSid))
    Assert-True (
        $warningMutexName -eq ('Global\R1Delta.PrerequisiteWarningClaim.' + $testSid)
    ) 'prerequisite-warning mutex is global and scoped to the current user SID'

    $claimState = [System.Collections.Generic.List[int]]::new()
    $claimState.Add(0)
    $readClaim = [Func[int]] { return $claimState[0] }
    $writeClaim = [Action[int]] { param([int]$version) $claimState[0] = $version }
    $claimArgs = [object[]]@($warningClaimVersion, $readClaim, $writeClaim)
    Assert-True ([bool]$claimOneTimeWarning.Invoke($null, $claimArgs)) 'first prerequisite-warning claim succeeds'
    Assert-True ($claimState[0] -eq $warningClaimVersion) 'prerequisite-warning claim writes the current version marker'
    Assert-True (-not [bool]$claimOneTimeWarning.Invoke($null, $claimArgs)) 'subsequent prerequisite-warning claim is suppressed'

    $unpersistedClaimState = [System.Collections.Generic.List[int]]::new()
    $unpersistedClaimState.Add(0)
    $readUnpersistedClaim = [Func[int]] { return $unpersistedClaimState[0] }
    $ignoreClaimWrite = [Action[int]] { param([int]$version) }
    $unpersistedClaimArgs = [object[]]@(
        $warningClaimVersion,
        $readUnpersistedClaim,
        $ignoreClaimWrite)
    Assert-True (-not [bool]$claimOneTimeWarning.Invoke($null, $unpersistedClaimArgs)) 'unpersisted prerequisite-warning claim is not displayed'

    $empty = Get-Resolution ''
    Assert-True (-not (Get-Property $empty 'IsUsableDestination')) 'empty selection is rejected'

    $freshPath = Join-Path $root 'fresh'
    $fresh = Get-Resolution $freshPath
    Assert-True (Get-Property $fresh 'IsUsableDestination') 'markerless fresh destination is usable'
    Assert-True (-not (Get-Property $fresh 'Succeeded')) 'markerless fresh destination is not mistaken for an existing install'
    Assert-True ((Get-Property $fresh 'ResolvedRoot') -eq [System.IO.Path]::GetFullPath($freshPath)) 'fresh destination remains the exact selected root'

    New-Item -ItemType Directory -Path $freshPath | Out-Null
    Set-Content -LiteralPath (Join-Path $freshPath 'partial.bin.curl.partial') -Value 'partial'
    $partial = Get-Resolution $freshPath
    Assert-True ((Get-Property $partial 'IsUsableDestination') -and -not (Get-Property $partial 'Succeeded')) 'markerless partial destination remains recoverable'

    $exactPath = Join-Path $root 'exact'
    New-Item -ItemType Directory -Path (Join-Path $exactPath 'vpk') -Force | Out-Null
    New-Item -ItemType File -Path (Join-Path $exactPath 'vpk/client_mp_common.bsp.pak000_000.vpk') | Out-Null
    $exact = Get-Resolution $exactPath
    Assert-True ((Get-Property $exact 'Succeeded') -and (Get-Property $exact 'ResolvedRoot') -eq [System.IO.Path]::GetFullPath($exactPath)) 'exact existing root is selected'

    $parentPath = Join-Path $root 'parent'
    $childPath = Join-Path $parentPath 'r1delta'
    New-Item -ItemType Directory -Path (Join-Path $childPath 'vpk') -Force | Out-Null
    New-Item -ItemType File -Path (Join-Path $childPath 'vpk/client_mp_common.bsp.pak000_000.vpk') | Out-Null
    $child = Get-Resolution $parentPath
    Assert-True ((Get-Property $child 'Succeeded') -and (Get-Property $child 'ResolvedRoot') -eq [System.IO.Path]::GetFullPath($childPath)) 'direct r1delta child is normalized and selected'

    New-Item -ItemType Directory -Path (Join-Path $parentPath 'vpk') -Force | Out-Null
    New-Item -ItemType File -Path (Join-Path $parentPath 'vpk/client_mp_common.bsp.pak000_000.vpk') | Out-Null
    $ambiguous = Get-Resolution $parentPath
    Assert-True (-not (Get-Property $ambiguous 'IsUsableDestination')) 'ambiguous parent and child roots are rejected'

    # --- Drive roots: content installed to D:\ later lost files and the game failed to start ---
    $rootArgs = [object[]]@('C:\', $null)
    Assert-True ([bool]$isRootOfVolume.Invoke($null, $rootArgs)) 'a drive root is recognised as a volume root'
    Assert-True ($rootArgs[1] -eq 'C:\') 'volume root reports the drive root itself'
    Assert-True (-not [bool]$isRootOfVolume.Invoke($null, [object[]]@('C:\Games\Titanfall\', $null))) 'a trailing separator does not make a normal folder look like a volume root'
    Assert-True (-not [bool]$isRootOfVolume.Invoke($null, [object[]]@('C:\Games\Titanfall', $null))) 'a folder below a drive root is a valid destination'
    Assert-True (-not [bool]$isRootOfVolume.Invoke($null, [object[]]@('', $null))) 'empty path is not a volume root'
    Assert-True ([bool]$isRootOfVolume.Invoke($null, [object[]]@('\\server\share\', $null))) 'a share root is recognised as a volume root'

    $freshRootArgs = [object[]]@('D:\', $false, $null)
    Assert-True ([bool]$driveRootRefusal.Invoke($null, $freshRootArgs)) 'a fresh install into a drive root is refused'
    Assert-True ($freshRootArgs[2] -like '*root of a drive ("D:\")*' -and $freshRootArgs[2] -like '*D:\Titanfall*') 'the refusal names the drive and suggests a folder on it'
    Assert-True (-not [bool]$driveRootRefusal.Invoke($null, [object[]]@('D:\', $true, $null))) 'a drive root that already holds an install is not refused'
    Assert-True (-not [bool]$driveRootRefusal.Invoke($null, [object[]]@('D:\Titanfall', $false, $null))) 'a fresh install into a folder is not refused'

    # A real drive root without touching the user's drives: map a scratch folder to an unused letter.
    $letter = 'Z', 'Y', 'X', 'W', 'V', 'U', 'T' | Where-Object { -not (Test-Path -LiteralPath ($_ + ':\')) } | Select-Object -First 1
    Assert-True ($null -ne $letter) 'an unused drive letter is available for the drive-root checks'
    $driveBacking = Join-Path $root 'drive-backing'
    New-Item -ItemType Directory -Path $driveBacking | Out-Null
    & subst.exe "${letter}:" $driveBacking
    if ($LASTEXITCODE -ne 0) { throw "subst ${letter}: failed" }
    try {
        $driveRoot = "${letter}:\"
        $emptyRoot = Get-Resolution $driveRoot
        Assert-True ((Get-Property $emptyRoot 'IsUsableDestination') -and -not (Get-Property $emptyRoot 'Succeeded')) 'an empty drive root resolves as a usable destination that is not an install'
        Assert-True ([bool]$driveRootRefusal.Invoke($null, [object[]]@($driveRoot, [bool](Get-Property $emptyRoot 'Succeeded'), $null))) 'setup refuses the empty drive root as a new install'

        # An install that already lives at the root keeps launching: it resolves as an existing install.
        New-Item -ItemType Directory -Path (Join-Path $driveRoot 'vpk') | Out-Null
        New-Item -ItemType File -Path (Join-Path $driveRoot 'vpk/client_mp_common.bsp.pak000_000.vpk') | Out-Null
        foreach ($entry in $fileList) {
            if ($entry.Item2 -like 'vpk/*' -or $entry.Item2 -eq 'bin/dxsupport.cfg' -or $entry.Item2 -eq 'r1/GameInfo.txt') {
                $libraryPath = Join-Path $driveRoot $entry.Item2
                New-Item -ItemType Directory -Path (Split-Path -Parent $libraryPath) -Force | Out-Null
                New-Item -ItemType File -Path $libraryPath -Force | Out-Null
            }
        }
        $rootInstall = Get-Resolution $driveRoot
        Assert-True (Get-Property $rootInstall 'Succeeded') 'a valid install at a drive root resolves as an existing install'
        Assert-True ((Get-Property $rootInstall 'ResolvedRoot') -eq $driveRoot) 'the existing root install keeps the drive root as its game root'
        Assert-True (-not [bool]$driveRootRefusal.Invoke($null, [object[]]@($driveRoot, [bool](Get-Property $rootInstall 'Succeeded'), $null))) 'the existing root install is not refused'
        $launchArgs = [object[]]@($driveRoot, $null)
        Assert-True (-not [bool]$describeMissingLaunchFiles.Invoke($null, $launchArgs)) 'a complete root install has every file the client reads at start'

        # An install that lost bin\dxsupport.cfg is detected as damaged, still resolves
        # as an install (so repair can run in place), and is not refused.
        Remove-Item -LiteralPath (Join-Path $driveRoot 'bin/dxsupport.cfg')
        $damagedArgs = [object[]]@($driveRoot, $null)
        Assert-True ([bool]$describeMissingLaunchFiles.Invoke($null, $damagedArgs)) 'a root install without dxsupport.cfg is detected as damaged'
        Assert-True ($damagedArgs[1] -eq 'bin\dxsupport.cfg') 'the damage report names the missing file'
        $damagedRoot = Get-Resolution $driveRoot
        Assert-True (Get-Property $damagedRoot 'Succeeded') 'a damaged root install still resolves as an install'
        Assert-True (-not [bool]$driveRootRefusal.Invoke($null, [object[]]@($driveRoot, [bool](Get-Property $damagedRoot 'Succeeded'), $null))) 'a damaged root install can be repaired in place'

        Remove-Item -LiteralPath (Join-Path $driveRoot 'vpk/client_mp_common.bsp.pak000_000.vpk')
        $noMarkerArgs = [object[]]@($driveRoot, $null)
        Assert-True ([bool]$describeMissingLaunchFiles.Invoke($null, $noMarkerArgs) -and $noMarkerArgs[1] -like '*client_mp_common.bsp.pak000_000.vpk*') 'a missing core VPK is reported as damage'
    }
    finally {
        & subst.exe "${letter}:" /d | Out-Null
    }

    # --- A launch that Windows application control blocks must say what was blocked ---
    $blockedPath = 'C:\Users\pilot\AppData\Local\R1Delta\app-3.0.5\Titanfall.exe'
    Assert-True ([bool]$launchFailure.GetMethod('IsApplicationControlBlock', $binding).Invoke($null, [object[]]@(4551))) 'error 4551 is an application control block'
    Assert-True (-not [bool]$launchFailure.GetMethod('IsApplicationControlBlock', $binding).Invoke($null, [object[]]@(2))) 'error 2 is not an application control block'
    $blockedText = [string]$launchFailure.GetMethod('Describe', $binding).Invoke($null, [object[]]@($blockedPath, 4551, 'An Application Control policy has blocked this file.'))
    Assert-True ($blockedText -like "*$blockedPath*") 'the blocked-file message names the file'
    Assert-True ($blockedText -like '*An Application Control policy has blocked this file.*' -and $blockedText -like '*error 4551*') 'the blocked-file message carries the Windows text and code'
    Assert-True ($blockedText -like '*Smart App Control*' -and $blockedText -like '*Windows Defender Application Control*') 'the blocked-file message explains which policies block files'
    $realException = [System.ComponentModel.Win32Exception]::new(4551)
    Write-Host "INFO: this Windows describes error 4551 as: $($realException.Message)"
    $startFailure = [string]$launchFailure.GetMethod('DescribeProcessStartFailure', $binding).Invoke($null, [object[]]@($blockedPath, $realException))
    Assert-True ($startFailure -like "*$blockedPath*" -and $startFailure -like '*Smart App Control*') 'a Process.Start failure with error 4551 is explained as a policy block'
    $missingText = [string]$launchFailure.GetMethod('Describe', $binding).Invoke($null, [object[]]@($blockedPath, 2, 'The system cannot find the file specified.'))
    Assert-True ($missingText -like "*$blockedPath*" -and $missingText -like '*is missing*') 'a missing game executable is named'
    Assert-True ($missingText -notlike '*Smart App Control*') 'a missing file is not blamed on application control'

    # --- Every failure leaves a log file that the dialog names ---
    $logPath = [string]$launcherLog.GetProperty('Path', $binding).GetValue($null)
    Assert-True ($logPath -eq (Join-Path $logDirectory 'launcher.log')) 'the log file lives in the configured directory'
    $launcherLog.GetMethod('Write', $binding, $null, [Type[]]@([string]), $null).Invoke($null, [object[]]@('integration test entry'))
    $thrown = [System.InvalidOperationException]::new('integration test exception')
    $launcherLog.GetMethod('Write', $binding, $null, [Type[]]@([string], [Exception]), $null).Invoke($null, [object[]]@('integration test failure', $thrown))
    $logText = Get-Content -LiteralPath $logPath -Raw
    Assert-True ($logText -like '*integration test entry*') 'a plain entry is written to the log'
    Assert-True ($logText -like '*integration test failure*InvalidOperationException*integration test exception*') 'an exception is written to the log with its type and message'
    Assert-True ($logText -like '*launcher session:*os=*clr=*') 'the log starts with the environment of the session'
    $fatalText = [string]$startupDiagnostics.GetMethod('BuildFatalMessage', $binding).Invoke($null, [object[]]@('the launcher failed during startup', $thrown, $null, $logPath))
    Assert-True ($fatalText -like "*$logPath*" -and $fatalText -like '*integration test exception*' -and $fatalText -like '*the launcher failed during startup*') 'the fatal dialog names what failed and where the log is'

    # --- Progress wording: the checking phases must say what they are doing ---
    function New-Status([string]$Phase, [string]$Transfer = 'Preparing', [string]$Backend = $null, [int]$Pass = 0, [string]$Detail = $null) {
        $status = [Activator]::CreateInstance($statusType)
        $statusType.GetProperty('Phase').SetValue($status, [Enum]::Parse($phaseType, $Phase))
        $statusType.GetProperty('TransferPhase').SetValue($status, [Enum]::Parse($transferPhaseType, $Transfer))
        if ($Backend) { $statusType.GetProperty('Backend').SetValue($status, [Enum]::Parse($backendType, $Backend)) }
        $statusType.GetProperty('VerificationPass').SetValue($status, $Pass)
        $statusType.GetProperty('MaxVerificationPasses').SetValue($status, 3)
        $statusType.GetProperty('Detail').SetValue($status, $Detail)
        return $status
    }
    function Get-ProgressText($Status, [long]$Bytes, [long]$Total, [double]$Rate) {
        return [string]$progressText.GetMethod('Compose', $binding).Invoke($null, [object[]]@($Status, $Bytes, $Total, $Rate, $null))
    }
    $gib = 1GB
    $verifying = Get-ProgressText (New-Status 'Verification' -Pass 1 -Detail 'File 2 of 190: englishclient_mp_common.bsp.pak000_040.vpk') (5 * $gib) (12 * $gib) (200MB)
    Assert-True ($verifying -like 'Verifying downloaded files (pass 1/3): 41.7% (5.0 GB / 12.0 GB)*') 'verification shows its own percentage and byte counts'
    Assert-True ($verifying -like '*File 2 of 190: englishclient_mp_common.bsp.pak000_040.vpk*') 'verification names the file being checked'
    Assert-True ($verifying -like '*Checking speed: 200.0 MB/s | ETA: 35s*') 'verification shows how fast files are read and when it will finish'
    $downloading = Get-ProgressText (New-Status 'Download' 'Downloading' 'Curl' -Detail '187 of 190 files complete, 118.4 MB left to download') (11.88 * $gib) (12 * $gib) 0
    Assert-True ($downloading -like 'Downloading with curl*99.0%*' -or $downloading -like 'Downloading with curl*98.*%*') 'the download phase keeps its heading and percentage'
    Assert-True ($downloading -like '*187 of 190 files complete, 118.4 MB left to download*') 'the download phase says how much is really left while the bar waits at 99%'
    Assert-True ($downloading -like '*Speed: 0 B/s | ETA: --:--*') 'a stalled transfer still reports its speed honestly'
    $preflight = Get-ProgressText (New-Status 'Preflight' -Detail 'File 7 of 190: vpk/client_mp_delta_common.bsp.pak000_000.vpk') (3 * $gib) (12 * $gib) (150MB)
    Assert-True ($preflight -like 'Checking existing files: 25.0%*' -and $preflight -like '*File 7 of 190: vpk/client_mp_delta_common.bsp.pak000_000.vpk*' -and $preflight -like '*Checking speed:*') 'checking existing files reports progress, file and read speed'
    $complete = Get-ProgressText (New-Status 'Complete') (12 * $gib) (12 * $gib) 0
    Assert-True ($complete -like 'Setup complete: 100.0%*' -and $complete -notlike '*speed*') 'completion shows 100% without a rate'

    Assert-True ($statusInterface.IsAssignableFrom($setupWindow)) 'SetupWindow consumes structured install status phases'
    $leasePath = Join-Path $root 'leased'
    $leaseArgs = [object[]]@([string]$leasePath, $null, $null)
    Assert-True ([bool]$acquireLease.Invoke($null, $leaseArgs)) 'first install-operation lease is acquired'
    $heldLease = [IDisposable]$leaseArgs[1]
    $lockPath = Join-Path $leasePath '.r1delta-install-operation.lock'
    Assert-True (Test-Path -LiteralPath $leasePath -PathType Container) 'install-operation lease creates the selected root'
    Assert-True (Test-Path -LiteralPath $lockPath -PathType Leaf) 'install-operation lease is rooted inside the shared install directory'
    try {
        $sameLeaseArgs = [object[]]@(
            [string]($leasePath + [System.IO.Path]::DirectorySeparatorChar),
            $null,
            $null)
        Assert-True (-not [bool]$acquireLease.Invoke($null, $sameLeaseArgs)) 'normalized same-root operation is excluded while leased'
        Assert-True (-not [string]::IsNullOrEmpty([string]$sameLeaseArgs[2])) 'same-root lease denial reports a concrete error'

        $otherLeaseArgs = [object[]]@([string](Join-Path $root 'other-leased'), $null, $null)
        Assert-True ([bool]$acquireLease.Invoke($null, $otherLeaseArgs)) 'independent install roots can be leased concurrently'
        ([IDisposable]$otherLeaseArgs[1]).Dispose()
    }
    finally {
        $heldLease.Dispose()
    }
    Assert-True (-not (Test-Path -LiteralPath $lockPath)) 'root-local install-operation lock is removed after disposal'

    $reacquireArgs = [object[]]@([string]$leasePath, $null, $null)
    Assert-True ([bool]$acquireLease.Invoke($null, $reacquireArgs)) 'install-operation lease is reacquired after disposal'
    ([IDisposable]$reacquireArgs[1]).Dispose()


    $artifact = Join-Path $root 'artifact.bin'
    @('', '.aria2', '.part', '.curl.partial') | ForEach-Object {
        Set-Content -LiteralPath ($artifact + $_) -Value $_
    }
    Assert-True ([bool]$hasSidecars.Invoke($null, [object[]]@([string]$artifact))) 'download sidecar detector sees resume artifacts'
    $deleted = [int]$deleteArtifacts.Invoke($null, [object[]]@([string]$artifact))
    Assert-True ($deleted -eq 4) 'download artifact cleanup removes final, aria2, part, and curl sidecars'
    Assert-True (-not [bool]$hasSidecars.Invoke($null, [object[]]@([string]$artifact))) 'download artifact cleanup leaves no sidecars'
    Assert-True (-not (Test-Path -LiteralPath $artifact)) 'download artifact cleanup removes the final file'

    $managedPath = Join-Path $root 'managed'
    $ensureArgs = [object[]]@([string]$managedPath, $null)
    Assert-True ([bool]$ensureOwnership.Invoke($null, $ensureArgs)) 'managed ownership marker is created for a confirmed fresh destination'
    Assert-True ([string]::IsNullOrEmpty([string]$ensureArgs[1])) 'managed ownership creation reports no error'
    Assert-True ([bool]$hasOwnership.Invoke($null, [object[]]@([string]$managedPath))) 'created managed ownership marker validates'
    $markerPath = Join-Path $managedPath '.r1delta-managed-install'
    $expectedMarkerBytes = [System.Text.Encoding]::UTF8.GetBytes("R1DELTA_MANAGED_INSTALL_V1`r`n")
    Assert-True ([System.Linq.Enumerable]::SequenceEqual[byte](
        [System.IO.File]::ReadAllBytes($markerPath),
        $expectedMarkerBytes)) 'managed ownership marker has exact versioned bytes'

    $ensureAgainArgs = [object[]]@([string]$managedPath, $null)
    Assert-True ([bool]$ensureOwnership.Invoke($null, $ensureAgainArgs)) 'managed ownership creation is idempotent'

    $malformedPath = Join-Path $root 'malformed'
    New-Item -ItemType Directory -Path $malformedPath | Out-Null
    Set-Content -LiteralPath (Join-Path $malformedPath '.r1delta-managed-install') -Value 'not-r1delta'
    Assert-True (-not [bool]$hasOwnership.Invoke($null, [object[]]@([string]$malformedPath))) 'malformed ownership marker is rejected'
    $malformedEnsureArgs = [object[]]@([string]$malformedPath, $null)
    Assert-True (-not [bool]$ensureOwnership.Invoke($null, $malformedEnsureArgs)) 'malformed ownership marker is not overwritten'
    $malformedRemoveArgs = [object[]]@([string]$malformedPath, $null)
    Assert-True (-not [bool]$removeOwnership.Invoke($null, $malformedRemoveArgs)) 'malformed ownership marker is not removed'
    Assert-True (Test-Path -LiteralPath (Join-Path $malformedPath '.r1delta-managed-install')) 'malformed ownership marker remains for manual recovery'

    $legacyPath = Join-Path $root 'legacy'
    New-Item -ItemType Directory -Path (Join-Path $legacyPath 'vpk') -Force | Out-Null
    New-Item -ItemType File -Path (Join-Path $legacyPath 'vpk/client_mp_delta_common.bsp.pak000_000.vpk') | Out-Null
    Assert-True ([bool]$hasLegacyProof.Invoke($null, [object[]]@([string]$legacyPath))) 'legacy completed delta VPK authorizes legacy cleanup'
    Assert-True (-not [bool]$cleanupAuthorized.Invoke($null, [object[]]@($false, $false))) 'manifest files and sidecars alone do not authorize cleanup'
    Assert-True ([bool]$cleanupAuthorized.Invoke($null, [object[]]@($true, $false))) 'valid managed marker authorizes cleanup'
    Assert-True ([bool]$cleanupAuthorized.Invoke($null, [object[]]@($false, $true))) 'legacy completed delta VPK authorizes cleanup'

    $ownershipRacePath = Join-Path $root 'ownership-race'
    $legacyRaceVpk = Join-Path $ownershipRacePath 'vpk/client_mp_delta_common.bsp.pak000_000.vpk'
    New-Item -ItemType Directory -Path (Split-Path -Parent $legacyRaceVpk) -Force | Out-Null
    New-Item -ItemType File -Path $legacyRaceVpk | Out-Null
    Assert-True ([bool]$hasLegacyProof.Invoke($null, [object[]]@([string]$ownershipRacePath))) 'legacy ownership is visible before an uninstall confirmation gap'
    $raceEnsureArgs = [object[]]@([string]$ownershipRacePath, $null)
    Assert-True ([bool]$ensureOwnership.Invoke($null, $raceEnsureArgs)) 'concurrent setup can replace legacy proof with managed ownership'
    Remove-Item -LiteralPath $legacyRaceVpk -Force
    $raceLeaseArgs = [object[]]@([string]$ownershipRacePath, $null, $null)
    Assert-True ([bool]$acquireLease.Invoke($null, $raceLeaseArgs)) 'uninstall acquires the shared-root lease after confirmation'
    try {
        $refreshedManaged = [bool]$hasOwnership.Invoke($null, [object[]]@([string]$ownershipRacePath))
        $refreshedLegacy = [bool]$hasLegacyProof.Invoke($null, [object[]]@([string]$ownershipRacePath))
        Assert-True ($refreshedManaged -and -not $refreshedLegacy) 'ownership proofs are refreshed after the prompt gap'
        Assert-True ([bool]$cleanupAuthorized.Invoke($null, [object[]]@($refreshedManaged, $refreshedLegacy))) 'refreshed managed ownership authorizes cleanup and marker removal'
    }
    finally {
        ([IDisposable]$raceLeaseArgs[1]).Dispose()
    }

    $removeArgs = [object[]]@([string]$managedPath, $null)
    Assert-True ([bool]$removeOwnership.Invoke($null, $removeArgs)) 'valid managed ownership marker can be removed after successful cleanup'
    Assert-True (-not (Test-Path -LiteralPath $markerPath)) 'managed ownership marker removal is observable'

    # --- TFO binary verification & package layout ---
    $tfoBinaries = $assembly.GetType('R1Delta.TfoBinaries', $true)
    $tfoRoleType = $tfoBinaries.GetNestedType('Role', $binding)
    $clientRole = [Enum]::Parse($tfoRoleType, 'Client')
    $dedicatedRole = [Enum]::Parse($tfoRoleType, 'Dedicated')
    $resolveTfoBin = $tfoBinaries.GetMethod('ResolveBinDirectory', $binding)
    $validateLayout = $tfoBinaries.GetMethod('ValidatePackageLayout', $binding)
    $validateTfo = $tfoBinaries.GetMethod('Validate', $binding)
    $describeTfo = $tfoBinaries.GetMethod('DescribeProblems', $binding)

    $savedTfoEnv = $env:R1DELTA_TFO_BIN
    try {
        $env:R1DELTA_TFO_BIN = $null
        $defaultBinDir = [string]$resolveTfoBin.Invoke($null, [object[]]@([string]$root))
        Assert-True ($defaultBinDir -eq (Join-Path $root 'r1delta\bin_tfo')) 'TfoBinaries defaults to r1delta\bin_tfo under the launcher directory'

        $env:R1DELTA_TFO_BIN = '   '
        $whitespaceFallback = [string]$resolveTfoBin.Invoke($null, [object[]]@([string]$root))
        Assert-True ($whitespaceFallback -eq (Join-Path $root 'r1delta\bin_tfo')) 'whitespace R1DELTA_TFO_BIN falls back to r1delta\bin_tfo'

        $env:R1DELTA_TFO_BIN = " `"$root\custom_tfo\`" "
        $overrideBinDir = [string]$resolveTfoBin.Invoke($null, [object[]]@([string]$root))
        Assert-True ($overrideBinDir -eq (Join-Path $root 'custom_tfo')) 'R1DELTA_TFO_BIN trims quotes and trailing separators'

        $env:R1DELTA_TFO_BIN = 'C:\'
        Assert-True (([string]$resolveTfoBin.Invoke($null, [object[]]@([string]$root))) -eq 'C:\') 'R1DELTA_TFO_BIN preserves a drive root separator'
    }
    finally {
        $env:R1DELTA_TFO_BIN = $savedTfoEnv
    }

    $pkgRoot = Join-Path $root 'pkg'
    New-Item -ItemType Directory -Path $pkgRoot | Out-Null
    $missingModErr = [string]$validateLayout.Invoke($null, [object[]]@([string]$pkgRoot))
    Assert-True ($missingModErr -like "*Essential directory 'r1delta' not found*") 'package layout check reports missing r1delta directory'

    New-Item -ItemType Directory -Path (Join-Path $pkgRoot 'r1delta\bin_delta') -Force | Out-Null
    $missingFilesErr = [string]$validateLayout.Invoke($null, [object[]]@([string]$pkgRoot))
    Assert-True ($missingFilesErr -like '*Titanfall.exe*' -and $missingFilesErr -like '*r1delta.dll*' -and $missingFilesErr -like '*CoherentUIGT.dll*') 'package layout check names missing Titanfall.exe and SDK stub modules'

    foreach ($rel in @('Titanfall.exe', 'r1delta\bin_delta\r1delta.dll', 'r1delta\bin_delta\BugTrap-x64.dll', 'r1delta\bin_delta\CoherentUIGT.dll', 'r1delta\bin_delta\nmcogame64.dll')) {
        Set-Content -LiteralPath (Join-Path $pkgRoot $rel) -Value 'stub'
    }
    Assert-True ($null -eq $validateLayout.Invoke($null, [object[]]@([string]$pkgRoot))) 'complete package layout passes validation'

    $missingTfoDir = Join-Path $root 'does-not-exist-tfo'
    $missingDirProblems = $validateTfo.Invoke($null, [object[]]@([string]$missingTfoDir, $clientRole))
    Assert-True ($missingDirProblems.Count -eq 1 -and ([string](Get-Property $missingDirProblems[0] 'Kind')) -eq 'DirectoryMissing') 'missing TFO bin directory reports DirectoryMissing'

    $emptyTfoDir = Join-Path $root 'empty-tfo'
    New-Item -ItemType Directory -Path $emptyTfoDir | Out-Null
    $clientMissingProblems = $validateTfo.Invoke($null, [object[]]@([string]$emptyTfoDir, $clientRole))
    $dediMissingProblems = $validateTfo.Invoke($null, [object[]]@([string]$emptyTfoDir, $dedicatedRole))
    Assert-True ($clientMissingProblems.Count -eq 24) 'empty TFO bin directory reports all 24 missing client modules'
    Assert-True ($dediMissingProblems.Count -eq 20) 'empty TFO bin directory reports all 20 missing dedicated modules (incl. vgui2.dll and AdminServer.dll)'
    $tfoDesc = [string]$describeTfo.Invoke($null, [object[]]@([string]$emptyTfoDir, $clientMissingProblems))
    Assert-True ($tfoDesc -like '*April 2017*' -and $tfoDesc -like '*tier0.dll: missing*' -and $tfoDesc -like '*and 12 more*') 'DescribeProblems summarizes missing TFO binaries'

    Set-Content -LiteralPath (Join-Path $emptyTfoDir 'tier0.dll') -Value 'wrongsize'
    $wrongSizeProblems = $validateTfo.Invoke($null, [object[]]@([string]$emptyTfoDir, $dedicatedRole))
    Assert-True (([string](Get-Property $wrongSizeProblems[0] 'Kind')) -eq 'WrongSize') 'wrong-size TFO binary reports WrongSize'

    # --- Velopack updater, BuildInfo, dedicated server shortcuts (LAUNCH-07), and detached uninstall cleanup (LAUNCH-08) ---
    $buildInfo = $assembly.GetType('launcher_ex.BuildInfo', $true)
    $updateRepoUrl = [string]$buildInfo.GetField('UpdateRepoUrl', $binding).GetRawConstantValue()
    Assert-True ($updateRepoUrl -eq 'https://github.com/r1delta/r1delta') "default BuildInfo.UpdateRepoUrl targets public r1delta/r1delta (got '$updateRepoUrl')"

    $embeddedNames = $assembly.GetManifestResourceNames()
    Assert-True (-not ($embeddedNames | Where-Object { $_ -match 'squirrel|sharpcompress|mono\.cecil|deltacompress' })) 'no legacy Squirrel or SharpCompress assemblies are embedded'
    Assert-True (($embeddedNames | Where-Object { $_ -match 'velopack' }).Count -gt 0) 'Velopack assembly is embedded in r1delta.exe'

    $shortcutHelper = $assembly.GetType('R1Delta.ShortcutHelper', $true)
    $createShortcuts = $shortcutHelper.GetMethod('CreateOrUpdateDedicatedServerShortcuts', $binding, $null, [Type[]]@([string], [string], [string], [bool]), $null)
    $removeShortcuts = $shortcutHelper.GetMethod('RemoveDedicatedServerShortcuts', $binding, $null, [Type[]]@([string], [string]), $null)
    $readShortcut = $shortcutHelper.GetMethod('ReadShortcutTarget', $binding)

    $scAppV1 = Join-Path $root 'sc-app-v1'
    $scAppV2 = Join-Path $root 'sc-app-v2'
    $scDesktop = Join-Path $root 'sc-desktop'
    $scPrograms = Join-Path $root 'sc-programs'
    New-Item -ItemType Directory -Path $scAppV1, $scAppV2, $scDesktop, $scPrograms -Force | Out-Null
    Set-Content -LiteralPath (Join-Path $scAppV1 'R1Delta_DS.exe') -Value 'ds-v1'
    Set-Content -LiteralPath (Join-Path $scAppV2 'R1Delta_DS.exe') -Value 'ds-v2'

    $createShortcuts.Invoke($null, [object[]]@([string]$scAppV1, [string]$scDesktop, [string]$scPrograms, $false)) | Out-Null
    $deskLnk = Join-Path $scDesktop 'R1Delta Dedicated Server.lnk'
    $menuLnk = Join-Path $scPrograms 'R1Delta Dedicated Server.lnk'
    Assert-True ((Test-Path -LiteralPath $deskLnk) -and (Test-Path -LiteralPath $menuLnk)) 'initial install creates Desktop and Start Menu shortcuts for R1Delta_DS.exe'
    Assert-True (([string]$readShortcut.Invoke($null, [object[]]@([string]$menuLnk))) -eq (Join-Path $scAppV1 'R1Delta_DS.exe')) 'dedicated server shortcut points to R1Delta_DS.exe'

    # An update must recreate a missing Start Menu shortcut (Squirrel -> Velopack upgrades skip AfterInstall)
    Remove-Item -LiteralPath $menuLnk -Force
    $createShortcuts.Invoke($null, [object[]]@([string]$scAppV2, [string]$scDesktop, [string]$scPrograms, $true)) | Out-Null
    Assert-True ((Test-Path -LiteralPath $menuLnk) -and (([string]$readShortcut.Invoke($null, [object[]]@([string]$menuLnk))) -eq (Join-Path $scAppV2 'R1Delta_DS.exe'))) 'update recreates a missing Start Menu dedicated server shortcut'

    # Simulate legacy Squirrel Start Menu subfolder shortcut migration on updateOnly=true
    Remove-Item -LiteralPath $menuLnk -Force
    $legacySub = Join-Path $scPrograms 'Interstellar Modding Corporation'
    New-Item -ItemType Directory -Path $legacySub -Force | Out-Null
    Set-Content -LiteralPath (Join-Path $legacySub 'R1Delta Dedicated Server.lnk') -Value 'legacy'
    $createShortcuts.Invoke($null, [object[]]@([string]$scAppV2, [string]$scDesktop, [string]$scPrograms, $true)) | Out-Null
    Assert-True ((Test-Path -LiteralPath $menuLnk) -and -not (Test-Path -LiteralPath $legacySub)) 'update migrates legacy Squirrel dedicated shortcut out of company subfolder'
    Assert-True (([string]$readShortcut.Invoke($null, [object[]]@([string]$deskLnk))) -eq (Join-Path $scAppV2 'R1Delta_DS.exe')) 'update repoints existing Desktop shortcut to new R1Delta_DS.exe'

    $removeShortcuts.Invoke($null, [object[]]@([string]$scDesktop, [string]$scPrograms)) | Out-Null
    Assert-True (-not (Test-Path -LiteralPath $deskLnk) -and -not (Test-Path -LiteralPath $menuLnk)) 'uninstall removes Desktop and Start Menu shortcuts for R1Delta_DS.exe'

    $uninstallCleanup = $assembly.GetType('R1Delta.UninstallCleanup', $true)
    $parseCleanup = $uninstallCleanup.GetMethod('TryParseCommandLine', $binding)
    $resolveCleanup = $uninstallCleanup.GetMethod('TryResolveAuthorizedGameRoot', $binding)
    $execCleanup = $uninstallCleanup.GetMethod('ExecuteAuthorizedFileDeletion', $binding)

    $parseArgs = [object[]]@([string[]]@('--r1delta-uninstall-cleanup', 'C:\Games\Titanfall', '--r1delta-uninstall-self-delete'), $null, $false)
    Assert-True ([bool]$parseCleanup.Invoke($null, $parseArgs) -and $parseArgs[1] -eq 'C:\Games\Titanfall' -and [bool]$parseArgs[2]) 'UninstallCleanup parses detached cleanup arguments'
    $noCleanupArgs = [object[]]@([string[]]@('-novid'), $null, $false)
    Assert-True (-not [bool]$parseCleanup.Invoke($null, $noCleanupArgs)) 'normal launch args do not trigger detached uninstall cleanup'

    $cleanTarget = Join-Path $root 'uninstall-managed'
    New-Item -ItemType Directory -Path (Join-Path $cleanTarget 'r1'), (Join-Path $cleanTarget 'vpk') -Force | Out-Null
    Set-Content -LiteralPath (Join-Path $cleanTarget 'r1\GameInfo.txt') -Value 'gameinfo'
    Set-Content -LiteralPath (Join-Path $cleanTarget 'vpk\client_mp_common.bsp.pak000_000.vpk') -Value 'common'
    Set-Content -LiteralPath (Join-Path $cleanTarget 'user_screenshot.png') -Value 'keepme'
    $unauthArgs = [object[]]@([string]$cleanTarget, $null, $false, $false)
    Assert-True (-not [bool]$resolveCleanup.Invoke($null, $unauthArgs)) 'unmarked folder is not authorized for detached uninstall cleanup'

    Assert-True ([bool]$ensureOwnership.Invoke($null, [object[]]@([string]$cleanTarget, $null))) 'create managed marker on uninstall cleanup target'
    $authArgs = [object[]]@([string]$cleanTarget, $null, $false, $false)
    Assert-True ([bool]$resolveCleanup.Invoke($null, $authArgs) -and [bool]$authArgs[2]) 'managed folder is authorized for detached uninstall cleanup'
    $execRes = $execCleanup.Invoke($null, [object[]]@([string]$cleanTarget, $true))
    Assert-True ((Get-Property $execRes 'Errors') -eq 0 -and (Get-Property $execRes 'FilesDeleted') -ge 2 -and [bool](Get-Property $execRes 'MarkerRemoved')) 'authorized uninstall deletes manifest files + common VPK and removes marker'
    Assert-True ((Test-Path -LiteralPath (Join-Path $cleanTarget 'user_screenshot.png')) -and -not (Test-Path -LiteralPath (Join-Path $cleanTarget 'r1\GameInfo.txt'))) 'authorized uninstall preserves non-manifest user files'

    # --- Titanfall 2 install discovery (parity with src/filesystem/titanfall2_install.cpp) ---
    $locator = $assembly.GetType('TitanfallFinder.TitanfallLocator', $true)
    $findTf2 = $locator.GetMethod('FindTitanfall2', $binding)
    $readSteamLibs = $locator.GetMethod('ReadSteamLibraryPaths', $binding)

    $tf2Root = Join-Path $root 'Titanfall2'
    New-Item -ItemType Directory -Path (Join-Path $tf2Root 'bin\x64_retail'), (Join-Path $tf2Root 'r2\paks\Win64'), (Join-Path $tf2Root 'vpk') -Force | Out-Null
    Set-Content -LiteralPath (Join-Path $tf2Root 'bin\x64_retail\rtech_game.dll') -Value 'r2'
    Set-Content -LiteralPath (Join-Path $tf2Root 'r2\paks\Win64\mp_colony02.rpak') -Value 'rpak'
    Set-Content -LiteralPath (Join-Path $tf2Root 'vpk\englishclient_mp_common.bsp.pak000_dir.vpk') -Value 'dir'
    Set-Content -LiteralPath (Join-Path $tf2Root 'vpk\client_mp_common.bsp.pak000_000.vpk') -Value 'pak'
    Set-Content -LiteralPath (Join-Path $tf2Root 'Titanfall2.exe') -Value 'exe'

    $foundManual = [string]$findTf2.Invoke($null, [object[]]@([string]$tf2Root))
    Assert-True ($foundManual -eq [System.IO.Path]::GetFullPath($tf2Root)) 'FindTitanfall2 validates a complete manual Titanfall 2 root'
    $foundFromExe = [string]$findTf2.Invoke($null, [object[]]@([string](Join-Path $tf2Root 'Titanfall2.exe')))
    Assert-True ($foundFromExe -eq [System.IO.Path]::GetFullPath($tf2Root)) 'FindTitanfall2 normalizes a file inside the Titanfall 2 install to its root'

    $savedTf2Env = $env:R1DELTA_TITANFALL2_PATH
    try {
        $env:R1DELTA_TITANFALL2_PATH = $tf2Root
        $foundEnv = [string]$findTf2.Invoke($null, [object[]]@($null))
        Assert-True ($foundEnv -eq [System.IO.Path]::GetFullPath($tf2Root)) 'FindTitanfall2 uses R1DELTA_TITANFALL2_PATH when manualPath is omitted'

        # Adding r1\gameinfo.txt makes the directory look like R1/R1Delta and must fail without fallback.
        New-Item -ItemType Directory -Path (Join-Path $tf2Root 'r1') -Force | Out-Null
        Set-Content -LiteralPath (Join-Path $tf2Root 'r1\gameinfo.txt') -Value 'r1'
        Assert-True ($null -eq $findTf2.Invoke($null, [object[]]@([string]$tf2Root))) 'FindTitanfall2 rejects an install containing r1\gameinfo.txt'
        Assert-True ($null -eq $findTf2.Invoke($null, [object[]]@($null))) 'FindTitanfall2 does not fall back when R1DELTA_TITANFALL2_PATH fails validation'
        Remove-Item -LiteralPath (Join-Path $tf2Root 'r1') -Recurse -Force

        # Missing rtech_game.dll must fail validation.
        Remove-Item -LiteralPath (Join-Path $tf2Root 'bin\x64_retail\rtech_game.dll') -Force
        Assert-True ($null -eq $findTf2.Invoke($null, [object[]]@([string]$tf2Root))) 'FindTitanfall2 rejects a Titanfall 2 install missing rtech_game.dll'
    }
    finally {
        $env:R1DELTA_TITANFALL2_PATH = $savedTf2Env
    }

    $vdfPath = Join-Path $root 'libraryfolders.vdf'
    Set-Content -LiteralPath $vdfPath -Value @"
"libraryfolders"
{
    "0"
    {
        "path"  "C:\\SteamLibrary"
    }
    "1"  "D:\\LegacySteamLib"
}
"@
    $parsedLibs = $readSteamLibs.Invoke($null, [object[]]@([string]$vdfPath))
    Assert-True ($parsedLibs.Count -eq 2 -and $parsedLibs[0] -eq 'C:\SteamLibrary' -and $parsedLibs[1] -eq 'D:\LegacySteamLib') 'ReadSteamLibraryPaths parses both modern path entries and legacy numeric entries'

    Write-Host 'All installer integration smoke tests passed.'
}
finally {
    Remove-Item -LiteralPath $root -Recurse -Force -ErrorAction SilentlyContinue
    Remove-Item -LiteralPath $logDirectory -Recurse -Force -ErrorAction SilentlyContinue
}
