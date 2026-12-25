#requires -Version 7.0
<#
.SYNOPSIS
Start a loopback-only Unreal dedicated server with consecutive pairs of independent clients.
.DESCRIPTION
Requires a dedicated, built C++ host with DreamSkillAbilities and DreamTree enabled.
Collects logs and a JSON ledger. The probes never connect to an external service.
#>
[CmdletBinding()]
param(
    [Parameter(Mandatory)][string] $Editor,
    [Parameter(Mandatory)][string] $Project,
    [Parameter(Mandatory)][string] $Output,
    [ValidateSet('Clean','Lag','Order','Duplicate','Grace')][string] $Profile = 'Clean',
    [ValidateRange(1024,65535)][int] $Port = 17941,
    [ValidateRange(1,8)][int] $Waves = 1,
    [switch] $Disconnect,
    [ValidateRange(30,600)][int] $TimeoutSeconds = 180
)
$ErrorActionPreference = 'Stop'
$exe = (Resolve-Path -LiteralPath $Editor).Path
$game = (Resolve-Path -LiteralPath $Project).Path
if ([IO.Path]::GetFileName($exe) -notin 'UnrealEditor.exe','UnrealEditor-Cmd.exe' -or
    ![IO.Path]::GetExtension($game).Equals('.uproject',[StringComparison]::OrdinalIgnoreCase)) {
    throw 'Expected a UE editor executable and a dedicated .uproject.'
}
if ($Profile -eq 'Grace' -and ($Waves -ne 1 -or $Disconnect)) { throw 'The window comparison uses one uninterrupted pair.' }
if ($Disconnect -and $Waves -ne 1) { throw 'The active disconnect probe uses one pair only.' }
$folder = [IO.Path]::GetFullPath($Output)
if (Test-Path -LiteralPath $folder) { throw 'Select a new report folder.' }
[void][IO.Directory]::CreateDirectory($folder)
$settings = switch ($Profile) {
    'Grace' { @{ PktLag = 22 } }
    'Lag' { @{ PktLag = 75; PktLagVariance = 15; PktLoss = 2 } }
    'Order' { @{ PktOrder = 1 } }
    'Duplicate' { @{ PktDup = 12 } }
    default { @{} }
}
$flags = @('-MULTIHOME=127.0.0.1','-nullrhi','-nosound','-unattended','-nosplash','-NoP4',
    '-NoDreamMCP','-NoDreamShaderEditorBridge','-NoAutoSave','-NoCrashDialog','-NoLiveCoding',
    '-NoSteam','-NoAnalytics','-NoAutoRecompile','-NoPause','-DskPredictionWire')
if ($Profile -eq 'Grace') { $flags += '-DskPredictionGrace' }
foreach ($key in $settings.Keys) { $flags += "-$key=$($settings[$key])" }
$pool = [ordered]@{}
$timer = [Diagnostics.Stopwatch]::StartNew()

function Start-DreamPredictionPeer([string] $Label, [string[]] $Mode) {
    $logPath = Join-Path $folder "$Label.log"
    $params = @('"' + $game + '"') + $Mode + $flags + @('-abslog="' + $logPath + '"')
    $process = Start-Process -FilePath $exe -WindowStyle Hidden -PassThru -WorkingDirectory (Split-Path -Parent $exe) -ArgumentList $params
    $pool[$Label] = $process
    Write-Host "$Label $($process.Id) $Profile"
}
function Get-PredictionOutput([string] $Label) {
    $path = Join-Path $folder "$Label.log"
    if (!(Test-Path -LiteralPath $path -PathType Leaf) -or !(Get-Item -LiteralPath $path).Length) { return '' }
    # Read a forward snapshot. Seeking back from a growing or empty log can fail on the first flush.
    $contents = Get-Content -LiteralPath $path -Encoding utf8 -Raw
    return ($contents ?? '')
}
try {
    $serverMode = @('/Engine/Maps/Entry?game=/Script/DreamSkillGASTests.DskPredictionMode',
        '-server',"-port=$Port",'-DskExpectedPlayers=2',"-DskPredictionWaves=$Waves")
    if ($Disconnect) { $serverMode += '-DskPredictionDisconnect' }
    if ($Profile -eq 'Grace') { $serverMode += '-LogCmds="LogTemp Verbose"' }
    Start-DreamPredictionPeer 'server' $serverMode
    $details = [ordered]@{}
    $waveTimer = [Diagnostics.Stopwatch]::StartNew()
    for ($wave = 1; $wave -le $Waves; $wave++) {
        $waveTimer.Restart()
        $marker = 'DSKPRED SERVER LISTEN expected=2'
        if ($wave -gt 1) { $marker += " wave=$wave" }
        while (!([string](Get-PredictionOutput 'server') ?? '').Contains($marker)) {
            if ($pool.server.WaitForExit(300) -or $waveTimer.Elapsed.TotalSeconds -gt $TimeoutSeconds) {
                throw "Server did not enter wave $wave. See $folder"
            }
        }
        $names = if ($wave -eq 1) { 'first','second' } else { "first-$wave","second-$wave" }
        foreach ($name in $names) { Start-DreamPredictionPeer $name @("127.0.0.1:$Port",'-game') }
        $waiting = $names
        if ($wave -eq $Waves) { $waiting += 'server' }
        do {
            $done = $true
            foreach ($label in @('server') + $names) {
                $file = Join-Path $folder "$label.log"
                if ((Get-PredictionOutput $label) -match 'DSKPRED FAIL|Fatal error|Ensure condition failed') {
                    throw "Prediction probe reported a failure on $label. See $file"
                }
            }
            foreach ($name in $waiting) {
                $p = $pool[$name]
                if ($waveTimer.Elapsed.TotalSeconds -gt $TimeoutSeconds) { throw "Timed out waiting for $name. See $folder" }
                if (!$p.WaitForExit(150)) { $done = $false; continue }
                if ($p.ExitCode -ne 0) { throw "$name exited with $($p.ExitCode). See $folder" }
                if ((Get-PredictionOutput $name) -notmatch 'DSKPRED (DISCONNECT |GRACE )?(CLIENT|SERVER) PASS') {
                    throw "No final result from $name. See $folder"
                }
            }
            if ($pool.server.HasExited -and ($pool.server.ExitCode -ne 0 -or $wave -lt $Waves)) {
                throw "Server exited early during wave $wave. See $folder"
            }
        } until ($done)
    }
    $total = 2 * $Waves
    $interrupted = 0
    foreach ($name in $pool.Keys) {
        $log = (Get-PredictionOutput $name) ?? ''
        $p = $pool[$name]
        $pass = if ($name -eq 'server') { "DSKPRED SERVER PASS players=$total accounts=$total cleaned=$total contacts=$total" }
                else { 'DSKPRED CLIENT PASS denied=1 replayed=2 resolved=3' }
        if ($Profile -eq 'Grace') {
            $pass = if ($name -eq 'server') {
                'DSKPRED GRACE SERVER PASS players=2 accounts=2 cleaned=2 contacts=2 recovered=1 controls=1'
            } else { 'DSKPRED GRACE CLIENT PASS enabled=' }
        }
        if ($Disconnect -and $name -eq 'server') {
            $pass = 'DSKPRED DISCONNECT SERVER PASS players=2 interrupted=1 completed=1 accounts=2 cleaned=2 contacts=1 pending=0 gas=0 scheduled=0'
            if ($log -notmatch 'DSKPRED DISCONNECT ARMED session=\S+ pending=1 action=A1 gas=1 mana=95' -or
                !$log.Contains('DSKPRED DISCONNECT CLEAN active=0 pending=0 gas=0 mana=95 scheduled=0')) { throw 'Missing disconnect evidence.' }
        }
        elseif ($Disconnect -and $log.Contains('DSKPRED DISCONNECT CLIENT PASS')) {
            $pass = 'DSKPRED DISCONNECT CLIENT PASS pending=1 retired=1 active=1'
            $interrupted++
        }
        if ($p.ExitCode -ne 0 -or !$log.Contains($pass) -or $log -match 'DSKPRED FAIL|Fatal error|Ensure condition failed') {
            throw "Incomplete prediction exercise for $name. See $folder"
        }
        if ($log -match 'FNetGUIDCache::SupportsObject:.*DreamSkillGASBackend') {
            throw "Authority backend leaked into replicated grant data on $name."
        }
        if ($name -ne 'server') {
            if ([regex]::Matches($log, 'DSKPRED CLIENT GRANT spec=1 backend=0').Count -ne 1) {
                throw "No isolated client ability spec on $name."
            }
            $clock = @([regex]::Matches($log,'DSKPRED CLOCK READY phase=([01]) session=(\S+)'))
            if ($clock.Count -ne 2 -or $clock[0].Groups[1].Value -ne '0' -or $clock[1].Groups[1].Value -ne '1' -or
                $clock[0].Groups[2].Value -ne $clock[1].Groups[2].Value -or
                !$log.Contains('DSKPRED RESULT 0 reason=Cost authority=Idle shown=Idle unresolved=0')) {
                throw "Incomplete clock handshake or cost rollback for $name."
            }
            $identity = $clock[0].Groups[2].Value
            if (!($details.server.events -contains "DSKPRED SERVER READY session=$identity")) {
                throw "Client $name reported a session missing from the server."
            }
        }
        foreach ($key in $settings.Keys) {
            if (!$log.Contains("$key set to $($settings[$key])")) { throw "Missing engine confirmation for $key on $name" }
        }
        $details[$name] = [ordered]@{
            exitCode = $p.ExitCode
            events = @([regex]::Matches($log,'DSKPRED [^\r\n]+') | ForEach-Object { $_.Value })
        }
    }
    $accounts = @($details.server.events | Where-Object { $_ -match 'SERVER CONFIRM session=\S+ starts=1 entered=2 mana=95 consumed=2' })
    $sessions = @($details.server.events | Where-Object { $_ -like 'DSKPRED SERVER READY session=*' })
    if ($sessions.Count -ne $total -or @($sessions | Sort-Object -Unique).Count -ne $total) {
        throw 'Missing or reused server session identities.'
    }
    if ($interrupted -ne [int]$Disconnect.IsPresent) { throw 'Unexpected interrupted session count.' }
    $completed = $total - $interrupted
    if ($accounts.Count -ne $completed -or @($accounts | Sort-Object -Unique).Count -ne $completed) { throw 'Missing independent authority receipts.' }
    if ($Profile -eq 'Grace') {
        $clientResults = @($details.first.events) + @($details.second.events)
        foreach ($pair in 'enabled=1 action=A2','enabled=0 action=A3') {
            if (!($clientResults -contains "DSKPRED GRACE CLIENT PASS $pair denied=1 resolved=3") -or
                @($details.server.events | Where-Object { $_ -like "DSKPRED GRACE ROUTE $pair *" }).Count -ne 1) {
                throw "The late-window control pair did not produce $pair."
            }
        }
    }
    if ($Waves -gt 1) {
        $prior = @()
        for ($wave = 1; $wave -le $Waves; $wave++) {
            $joined = @($details.server.events | ForEach-Object {
                if ($_ -match "WAVE JOIN wave=$wave slot=[01] session=(\S+)") { $Matches[1] }
            })
            if ($joined.Count -ne 2 -or !($details.server.events -contains
                "DSKPRED WAVE PASS wave=$wave players=2 accounts=2 cleaned=2 contacts=2 pending=0 connections=0")) {
                throw "Unbalanced connection ledger at wave $wave."
            }
            if ($wave -gt 1) {
                $rejected = foreach ($name in "first-$wave","second-$wave") {
                    $event = @($details[$name].events | Where-Object { $_ -like 'DSKPRED STALE PASS *' })
                    if ($event.Count -ne 1 -or $event[0] -notmatch 'previous=(\S+) active=(\S+) unresolved=2' -or
                        $Matches[1] -notin $prior -or $Matches[2] -notin $joined) { throw "Bad stale receipt on $name." }
                    $Matches[2]
                }
                if (@($rejected | Sort-Object -Unique).Count -ne 2) { throw 'Expected independent stale receipts.' }
            }
            $prior = $joined
        }
    }
    [ordered]@{ profile=$Profile; waves=$Waves; interrupted=$interrupted; settings=$settings; wallSeconds=$timer.Elapsed.TotalSeconds; processes=$details } |
        ConvertTo-Json -Depth 6 | Out-File -LiteralPath (Join-Path $folder 'Sessions.json') -Encoding utf8 -NoClobber
    Write-Host "Prediction $Profile PASS $folder"
}
finally {
    foreach ($p in $pool.Values) {
        # Only processes launched by this invocation. Never enumerate or close the user's editors.
        if (!$p.HasExited) { $p.Kill(); $p.WaitForExit() }
        $p.Dispose()
    }
}
