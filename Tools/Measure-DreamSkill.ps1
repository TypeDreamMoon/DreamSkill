#requires -Version 7.0
<#
.SYNOPSIS
Run one DreamSkill measurement in a built, idle desktop test project.
.DESCRIPTION
Use a fresh output directory. The game profiling tiers require the optional, prepared Glass Court playground.
Use a directory containing the two temperature skill sets for -TemperatureSources, or omit it for built-in fixtures.
#>
[CmdletBinding(DefaultParameterSetName='Editor')]
param(
    [Parameter(Mandatory,ParameterSetName='Editor')][string] $Editor,
    [Parameter(Mandatory,ParameterSetName='Editor')][string] $Project,
    [Parameter(Mandatory,ParameterSetName='Package')][string] $GameExecutable,
    [ValidateSet(30,60,120)][int] $Hz = 60,
    [Parameter(Mandatory)][string] $Output,
    [Parameter(Mandatory)][ValidateSet('Rates','Scale','Soak','Travel','Profiler','Checks','Full','Low','Field','Late','Auto','Pressure','Trace')][string] $Mode,
    [ValidateRange(1,120)][int] $Cycles = 24,
    [switch] $ReverseOrder,
    [ValidateRange(6,1000000)][int] $Rounds = 4096,
    [switch] $QuietWorldLogs,
    [ValidateRange(1,512)][int] $RoundsPerWorld,
    [ValidateRange(2,128)][ValidateScript({ $_ % 2 -eq 0 })][int] $Legs = 8,
    [string] $TemperatureSources
)
$ErrorActionPreference = 'Stop'
$package = $PSCmdlet.ParameterSetName -eq 'Package'
$cinema = $Mode -in 'Full','Low','Field','Late','Auto','Pressure','Trace'
if ($PSBoundParameters.ContainsKey('Hz') -and (!$cinema -or $Mode -eq 'Pressure')) {
    throw 'Use -Hz only for fixed-step cinematics.'
}
if ($package) {
    $exe = (Resolve-Path -LiteralPath $GameExecutable).Path
    if (!$cinema -or $exe -notmatch '[\\/]Binaries[\\/]Win64[\\/][^\\/]+\.exe$' -or
        [IO.Path]::GetFileName($exe) -in 'UnrealEditor.exe','UnrealEditor-Cmd.exe') {
        throw 'Supply the inner Development game executable in Binaries/Win64 and a cinematic mode.'
    }
} else {
    $exe = (Resolve-Path -LiteralPath $Editor).Path
    $game = (Resolve-Path -LiteralPath $Project).Path
    if ([IO.Path]::GetFileName($exe) -notin 'UnrealEditor.exe','UnrealEditor-Cmd.exe' -or
        ![IO.Path]::GetExtension($game).Equals('.uproject',[StringComparison]::OrdinalIgnoreCase)) {
        throw 'Expected a UE editor executable and a dedicated .uproject.'
    }
}
if (($QuietWorldLogs -or $RoundsPerWorld) -and $Mode -ne 'Soak') { throw 'Use -QuietWorldLogs and -RoundsPerWorld only for Soak.' }
if ($ReverseOrder -and $Mode -ne 'Scale') { throw 'Use -ReverseOrder only for Scale.' }
if ($TemperatureSources -and $Mode -ne 'Rates') { throw 'Use -TemperatureSources only for Rates.' }
$folder = [IO.Path]::GetFullPath($Output)
if (Test-Path -LiteralPath $folder) { throw 'Select a new output directory.' }
[void][IO.Directory]::CreateDirectory($folder)
$log = Join-Path $folder 'run.log'
$report = Join-Path $folder 'report'
$data = Join-Path $folder 'metrics.json'
$groups = @('DreamSkill.Performance.','DreamSkill.Stability.','DreamSkill.Resources.','DreamSkill.FrameRate.',
    'DreamSkill.Presentation.Budget.','DreamSkill.Net.','DreamSkill.Runtime.Scheduler.',
    'DreamSkill.Runtime.Host.PendingAtExpiry','DreamSkill.Starfall.CostAndCooldown')
$filters = @{ Checks=($groups -join '+'); Rates='DreamSkill.FrameRate.'; Scale='DreamSkillScale.WorldHosts'; Soak='DreamSkillSoak.Worlds'; Profiler='DreamSkillCapture.Profiler' }
$flags = @('-unattended','-nop4','-NoLiveCoding','-NoAutoSave','-NoDreamShaderEditorBridge','-NoDreamMCP',
    '-nosound','-NoCrashDialog','-nosplash','-NoSteam','-NoAutoRecompile','-NoAnalytics','-NoPause',('-abslog="' + $log + '"'))
$arguments = @()
if ($package) {
    # Keep profiling data and user configuration in this run's directory.
    $flags += ('-UserDir="' + (Join-Path $folder 'Runtime') + '"')
    $flags += '-culture=en'
} else { $arguments += ('"' + $game + '"') }
if ($filters.ContainsKey($Mode)) {
    $arguments += @('/Engine/Maps/Entry',('-ExecCmds="Automation RunTests ' + $filters[$Mode] + ';SoftQuit"'),
        ('-ReportExportPath="' + $report + '"'))
    if ($Mode -ne 'Profiler') { $arguments += '-culture=en' }
    if ($ReverseOrder) { $arguments += '-DreamSkillScaleReverse' }
    if ($RoundsPerWorld) { $arguments += "-DreamSkillSoakWorldSize=$RoundsPerWorld" }
    if ($QuietWorldLogs) {
        # Retain all warnings, errors and audit checkpoints. Compare with a normal run at the same round count.
        $arguments += '-LogCmds="LogWorld Warning, LogLoad Warning, LogSlate Warning, LogChaosDD Warning, LogUObjectHash Warning"'
    }
    switch ($Mode) {
        'Checks' {
            $arguments += @('-d3d12','-DreamSkillTestWorldGC','-windowed','-ResX=1280','-ResY=720','-ForceRes',
                '-trace=cpu,frame,bookmark',('-tracefile="' + (Join-Path $folder 'checks.utrace') + '"'))
        }
        'Rates' {
            $arguments += @('-nullrhi',('-DreamSkillRateReport="' + $data + '"'))
            if ($TemperatureSources) {
                $sources = (Resolve-Path -LiteralPath $TemperatureSources).Path
                $arguments += ('-DreamSkillRateRin="' + $sources + '"')
            }
        }
        'Scale' { $arguments += @('-nullrhi',"-DreamSkillScaleCycles=$Cycles",('-DreamSkillScaleReport="' + $data + '"')) }
        'Soak' { $arguments += @('-nullrhi',"-DreamSkillSoakRounds=$Rounds",('-DreamSkillSoakReport="' + $data + '"')) }
        'Profiler' { $arguments += @('-d3d12','-DreamSkillCapture','-windowed','-ResX=1600','-ResY=900','-ForceRes') }
    }
}
elseif ($Mode -eq 'Travel') {
    $arguments += @('/Engine/Maps/Entry?game=/Script/DreamSkillTests.DskTravelMode','-game','-nullrhi',"-DreamSkillTravel=$Legs")
}
else {
    $tier = if ($Mode -eq 'Trace') { 'Full' } elseif ($Mode -eq 'Pressure') { 'Auto' } else { $Mode }
    $arguments += @('/Engine/Maps/Entry?game=/Script/DreamSkillPlayground.DreamCourtMode','-game','-d3d12',
        '-windowed','-ForceRes','-ResX=1280','-ResY=720','-NoVSync','-DreamCourtProbe','-DreamCourtCinema',
        "-DreamSkillGPUTier=$tier",('-DreamSkillGPUReport="' + $data + '"'))
    if ($Mode -eq 'Pressure') {
        # Exercise policy under a real frame limiter without injecting synthetic GPU counters.
        $arguments += '-ExecCmds="t.MaxFPS 30"'
    }
    else { $arguments += @('-UseFixedTimeStep',"-FPS=$Hz") }
    if ($Mode -eq 'Trace') {
        if ($package) {
            # Start after engine initialization. Never put a caller-controlled path in ExecCmds.
            $traceLeaf = 'Court-' + [guid]::NewGuid().ToString('N') + '.utrace'
            $arguments += ('-ExecCmds="Trace.File ' + $traceLeaf + ' default"')
        } else {
            $arguments += @('-trace=cpu,frame,bookmark,gpu',('-tracefile="' + (Join-Path $folder 'court.utrace') + '"'))
        }
        $arguments += ('-DreamSkillProfileReport="' + (Join-Path $folder 'profile.json') + '"')
    }
}
$process = Start-Process -FilePath $exe -ArgumentList ($arguments + $flags) -WorkingDirectory (Split-Path -Parent $exe) -WindowStyle Hidden -PassThru
Write-Host "$Mode PID $($process.Id) $folder"
$process.WaitForExit()
if ($process.ExitCode -ne 0) { throw "$Mode exited with $($process.ExitCode). See $log" }
$text = Get-Content -LiteralPath $log -Raw -Encoding utf8
if ($text -match 'Fatal error|Ensure condition failed|Failed to register test|DSKGPU FAIL|DSKCOURT FAIL|DSKTRAVEL FAIL') { throw "Runtime error in $log" }
if ($filters.ContainsKey($Mode)) {
    $meta = Get-Content -LiteralPath (Join-Path $report 'index.json') -Raw -Encoding utf8 | ConvertFrom-Json
    if (!$meta.tests.Count -or ($Mode -eq 'Rates' -and $meta.tests.Count -lt 4) -or $meta.failed -or $meta.notRun -or $meta.inProcess -or
        @($meta.tests | Where-Object { $_.state -ne 'Success' -or $_.errors -or ($Mode -ne 'Checks' -and !$_.fullTestPath.StartsWith($filters[$Mode])) }).Count) {
        throw "Incomplete $Mode results in $report"
    }
    if ($Mode -eq 'Checks') {
        foreach ($group in $groups) {
            if (!($meta.tests.fullTestPath -like "$group*")) { throw "Missing test group $group" }
        }
        if (!($meta.tests.fullTestPath -contains 'DreamSkill.Resources.NiagaraReuse') -or
            !(Get-Item -LiteralPath (Join-Path $folder 'checks.utrace')).Length) { throw 'Missing render coverage or timing data.' }
        [ordered]@{ tests=@($meta.tests | Select-Object fullTestPath,state,warnings,errors); events=@(
            [regex]::Matches($text,'(DSKWORLD |Niagara pool enabled=|Async resource audit: )[^\r\n]+') | ForEach-Object { $_.Value }
        ) } | ConvertTo-Json -Depth 5 | Out-File -LiteralPath $data -Encoding utf8 -NoClobber
        Write-Host "DreamSkill checks PASS $($meta.tests.Count) cases $data"
        return
    }
    if ($Mode -eq 'Profiler') {
        $base = [regex]::Match($text,'DSKPROFILE UI [^\r\n]*?(SkillProfile-[A-Fa-f0-9]{32})').Groups[1].Value
        if (!$base) { throw 'Inspector capture was not executed.' }
        foreach ($suffix in 'json','png') {
            $file = Join-Path (Split-Path -Parent $game) "Saved/$base.$suffix"
            Copy-Item -LiteralPath $file -Destination (Join-Path $folder "metrics.$suffix")
        }
    }
}
elseif ($Mode -eq 'Travel') {
    $events = @([regex]::Matches($text,'DSKTRAVEL [^\r\n]+') | ForEach-Object { $_.Value })
    $end = @($events | Where-Object { $_ -match 'end leg=\d+ pending=[01] handles=0 roles=0 assets=0 scheduled=0' })
    if ($end.Count -ne $Legs -or @($end | Sort-Object -Unique).Count -ne $Legs -or !($events -contains
        "DSKTRAVEL PASS legs=$Legs worlds=$($Legs+1) active=$($Legs/2) pending=$($Legs/2) reclaimed=$(5*$Legs) final=clean")) {
        throw "Incomplete travel ledger. See $log"
    }
    [ordered]@{ legs=$Legs; worlds=$Legs+1; active=$Legs/2; pending=$Legs/2; reclaimed=5*$Legs; events=$events } |
        ConvertTo-Json -Depth 4 | Out-File -LiteralPath $data -Encoding utf8 -NoClobber
    Write-Host "DreamSkill Travel PASS $data"
    return
}
elseif (!$text.Contains('DSKGPU PASS') -or !$text.Contains('DSKCOURT PASS cinema')) { throw "Cinematic probe did not finish. See $log" }

$result = Get-Content -LiteralPath $data -Raw -Encoding utf8 | ConvertFrom-Json
switch ($Mode) {
    'Rates' {
        if ($result.samples.Count -ne 10 -or [bool]$result.projectSources -ne [bool]$TemperatureSources -or
            @($result.samples | Where-Object { $_.routes -ne 12 }).Count) { throw 'Unexpected timing sample set.' }
    }
    'Scale' {
        $first = if ($ReverseOrder) { 'component' } else { 'scheduler' }
        if ($result.runs[0].mode -ne $first -or $result.runs.Count -ne 14 -or @($result.runs | Where-Object { $_.cycles -ne $Cycles -or $_.work.starts -ne $_.active * $Cycles -or
            $_.work.confirmedContacts -ne 2 * $_.work.starts -or $_.work.finished -ne $_.work.starts -or $_.work.idleSchedulerVisits }).Count) {
            throw 'Unexpected scale accounting.'
        }
    }
    'Soak' {
        if ($RoundsPerWorld -and ($result.roundsPerWorld -ne $RoundsPerWorld -or
            $result.worlds -ne [Math]::Max(2.0,[Math]::Ceiling($Rounds / $RoundsPerWorld)))) {
            throw 'Unexpected number of world instances.'
        }
        if (!$result.passed -or $result.rounds -ne $Rounds -or !$result.worlds -or !$result.fullCollections -or
            $result.reclaimedProbes -ne 10 * $result.worlds -or $result.assetLeaseAcquires -ne $result.assetLeaseReleases -or
            $result.survivingProbes -or $result.residualHandles -or $result.residualRoles -or
            $result.residualScheduled -or $result.residualResourceEntriesAndLeases) { throw 'Incomplete lifecycle run.' }
    }
    'Profiler' {
        if (!$result.retainedFrames -or !$result.sessionHotspots.Count) { throw 'No recorded skill work.' }
    }
    default {
        if ([bool]$result.cooked -ne $package -or ($Mode -ne 'Pressure' -and
            (!$result.fixedStep -or [Math]::Abs($result.fixedStepMs - 1000.0/$Hz) -gt 0.01))) {
            throw 'Unexpected runtime or simulation frequency.'
        }
        if (!$result.probePassed -or $result.novaHits -ne 2 -or $result.executionHits -ne 2 -or $result.truncated -or $result.tier -ne $tier -or $result.returns.Count -ne 2 -or
            @($result.returns | Where-Object { $_.remainingOutputBytes -or $_.remainingReservedBytes -or !$_.released }).Count) {
            throw 'Incomplete cinematic returns.'
        }
        if ($Mode -eq 'Pressure' -and ($result.fixedStep -or $result.summary.all.wallMs.p50 -lt 28 -or
            !@($result.returns | Where-Object { $_.pressure -and $_.lowBudget -and $_.shows -eq 1 }).Count)) {
            throw 'The real 30 FPS cap did not exercise the new-shot pressure path.'
        }
        if (!$result.gpuCompletions -or !$result.memoryObservations) {
            Write-Warning 'At least one device counter was unavailable. Do not infer GPU time or VRAM usage from missing samples.'
        }
        if ($Mode -eq 'Trace') {
            if ($package) {
                $capture = [regex]::Match($text,'Trace started \(writing to file "([^"]+)"\)').Groups[1].Value
                if (!$capture -or [IO.Path]::GetFileName($capture) -ne $traceLeaf) { throw 'Could not identify the requested trace.' }
                $from = [IO.Path]::GetFullPath($capture, (Split-Path -Parent $exe))
                if (!$from.StartsWith($folder + [IO.Path]::DirectorySeparatorChar, [StringComparison]::OrdinalIgnoreCase)) {
                    throw "Expected this run's profiling directory."
                }
                Copy-Item -LiteralPath $from -Destination (Join-Path $folder 'court.utrace')
            }
            $profile = Get-Content -LiteralPath (Join-Path $folder 'profile.json') -Raw -Encoding utf8 | ConvertFrom-Json
            if (!$profile.closedFrames -or !$profile.sessionHotspots.Count -or !(Get-Item -LiteralPath (Join-Path $folder 'court.utrace')).Length) {
                throw 'Missing timing or Insights capture.'
            }
        }
    }
}
Write-Host "DreamSkill $Mode PASS $data"
