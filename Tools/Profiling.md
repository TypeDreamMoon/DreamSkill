# Measuring DreamSkill

## In a running editor

Open **调试 → 技能性能** in the DreamSkill workspace and start a recording. Play a skill in the sandbox or in PIE. The dockable view shows rolling game-thread times, individual stage peaks and named session totals. Use the live row to check registered game-world hosts, active and pending actions, scheduler entries, projectiles, presentations and warmup leases. Live counters sample game worlds once per second. A short-lived object can be missed. The sandbox uses its own world. Its calls also appear in the process timing data. The live table groups pending owners first, then components with the most retained references. Hover an entry to inspect the object path. A long-lived binding is a reason to check its owner. Check the corresponding teardown before diagnosing a leak.

The graph shows up to 240 frames. White caps flag values above the displayed range. Hover over a column to see the original values. Search a stage, action or hit name, sort by the peak call and use its frame number to inspect the corresponding trace. A row tooltip reports the highest call count in one frame. Several actors can share a key.

Use the export button for a new JSON file under `Saved/DreamSkill/Profiles`. The last 600 closed frames and up to 512 distinct stage and name pairs are retained. Session totals can span more frames than the curve. CPU times exclude nested DreamSkill scopes. The same hit or action name in two skill sets shares a bucket. A frame interval is wall time. Resident memory is a process reading at the start and end. Warmup estimates are described in [Streaming](../Examples/Streaming/README.md).

In a Development build, use `stat DreamSkill` for hierarchical durations, per-frame host visits, process-wide live lease count and estimated idle preload bytes or start Unreal Insights with the CPU channel and search for `DreamSkill_`. These are normal hierarchical scopes. Adding their inclusive durations double-counts nested work. For a console recording use `DreamSkill.Profile.Start`, `DreamSkill.Profile.Stop`, then `DreamSkill.Profile.Dump`. Alternatively pass `-DreamSkillProfileReport="<new absolute path>.json"` to capture from module startup through orderly shutdown. Only one tool can own a recording at a time. Prefer `-ExecCmds="Automation RunTests <filter>;SoftQuit"` for automated profile exports. A forced process exit can bypass the final export.

### Reading effect costs

A recording enables the engine's Niagara GPU profiler when supported. Timeline effects and manually pooled cues register their component while the capture is active. The effects table groups observed systems by asset path and counts attributable GPU simulation dispatches. Readbacks are asynchronous. Work from unrelated components, anonymous dispatches, retired pooled components, CPU simulation, draw calls and post-processing is outside this counter. Missing dispatches have no duration fields. Use a GPU frame capture for rendering cost. A simulation with zero measured microseconds still has a dispatch count.

## Execution policy

In a persistent Game or PIE level, ordinary automatic skill components share one world tick while they have work. An idle group sleeps. Pending requests wake it. Use `SetAutoAdvance()` to change clocks and `UseWorldScheduler(false)` while idle to opt out when a project needs independent prerequisites or ordering. Custom tick groups and intervals have a component path. Routed actions continue to use the router's clock. Manual callers own their time steps. Keep an independent scheduler per world.

## Reproducible probes

Use a built, idle Windows test project, PowerShell 7 and a fresh directory per run. Run one measurement at a time. Supply the editor binary and the project through the variables below.

```powershell
$ErrorActionPreference = 'Stop'
$hostPaths = @{ Editor = $EditorPath; Project = $ProjectPath }
& ./Tools/Measure-DreamSkill.ps1 @hostPaths -Mode Checks -Output ./Checks
& ./Tools/Measure-DreamSkill.ps1 @hostPaths -Mode Rates -Output ./Rates
& ./Tools/Measure-DreamSkill.ps1 @hostPaths -Mode Scale -Cycles 24 -Output ./Scale
& ./Tools/Measure-DreamSkill.ps1 @hostPaths -Mode Soak -Rounds 4096 -Output ./Soak
& ./Tools/Measure-DreamSkill.ps1 @hostPaths -Mode Travel -Legs 8 -Output ./Travel
& ./Tools/Measure-DreamSkill.ps1 @hostPaths -Mode Profiler -Output ./Inspector
```

| Probe | Reading |
|---|---|
| Checks | D3D12 editor, tree and GAS integrations, Niagara templates, handoff, authority, frame and lifecycle tests. Creates a CPU trace and checks that each group ran. |
| Rates | Eight constant cadences, jitter and a hitch. Pass `-TemperatureSources` for a directory containing the matching `RinFrost.dsks` and `RinCold.dsks` fixtures. The test loads source into memory. |
| Scale | Six full populations and 50 active in a population of 500. Compares native component ticks with the world scheduler, with warmup and direct world collision. Times cover a whole CPU fixture batch. It excludes GAS, AI, character rendering and VFX. Repeat with `-ReverseOrder` to alternate which execution path is timed first. |
| Soak | Repeating cast, abort, death, revision, retirement and teardown in temporary game worlds. Checks old handles, weak references, warmup leases and full GC. Compare post-GC checkpoints on the same machine. `-QuietWorldLogs` keeps warnings and errors while removing routine world and UI chatter. Use `-RoundsPerWorld 512` to hold a fixture longer. With this option the last group may be shorter and there are always at least two worlds. |
| Travel | Standalone repeated map loads. Alternate pending and executing actions at teardown. Supply an even number of transitions between 2 and 128. |
| Profiler | Rendering editor, live sandbox and PNG plus recording. |

The [Glass Court playground](../Adapters/DreamSkillPlayground/README.md) adds `Full`, `Low`, `Field`, `Late`, `Auto`, `Pressure` and `Trace` modes. Prepare its content first. Pressure enables the 30 FPS frame limiter and checks real elapsed time and a reduced next shot. It exercises the policy with host pacing and makes no claim about GPU saturation. Trace records a Full run, an Insights trace and session profile. Compare the two presentation windows separately. GPU time covers the complete frame and can arrive late. Local video memory includes unrelated resources. The independent view's reserved bytes count the budgeted color surface only. Fixed simulation steps do not guarantee a display frame rate.

The Checks runner opts into `-DreamSkillTestWorldGC` for a dedicated rendering editor. This permits full garbage collection at DreamSkill test boundaries after groups of temporary worlds retire. The group limit is smaller under graphics address-space pressure. It leaves engine memory budgets unchanged. The stand-alone probes and normal editor sessions do not register this test hook.

## Packaged Development build

For a cooked Glass Court run, pass the inner game executable under the packaged project's Binaries/Win64 folder. Keep the stage, Engine and game folders together. The runner uses a run-specific user directory and checks the cooked flag, simulation frequency, repeated returns, hit counts, GPU report and process result. Use 30, 60 or 120 Hz for fixed-step measurements.

By default the unattended game probe first renders the battlefield until the engine's pending precompiles and field meshes are ready for three updates. The JSON reports this phase as `fieldWarmupFrames`, `fieldWarmupMs` and `fieldPeakOutstandingPSOs`. It times out after 60 real seconds. No independent view has been requested during this phase. The benchmark then runs the same inputs and deadlines. Pass `-ColdStart` to measure without that gate. A new run directory isolates configuration but does not reset any system or driver caches.

```powershell
& ./Tools/Measure-DreamSkill.ps1 -GameExecutable $GamePath -Mode Full -Hz 60 -Output ./Full60
& ./Tools/Measure-DreamSkill.ps1 -GameExecutable $GamePath -Mode Trace -Output ./Traced
```

In this UE 5.8.4 Development build, enabling tracing during process startup could produce exit code 777003 after a successful gameplay run. Starting a live trace file later also gave inconsistent termination results. The packaged probe instead enables CPU, frame, GPU and bookmark channels for the measured interval and writes an in-memory snapshot before exit. Open `court.utrace` in Unreal Insights. The recording uses a 64 MiB tail buffer and may omit early events on a very long run. The editor recipe retains its startup channels.

For scheduled playback the playground begins preparing the presentation during the lead-in. It reuses that request only while the actor anchor matches. The action still owns the cut and return times. When no advance notice exists, it requests the space at cast time and keeps the field visible if the first image is late. A strict Full probe reports a missed cut as a failure even when this fallback works.

## Loopback network test

Use a test host with [DreamSkillAbilities](../Adapters/DreamSkillAbilities/README.md) and the tree integration. The script starts a dedicated server with two separate clients bound to loopback. Use an unused local UDP port. Order, Duplicate and Lag request the engine's packet simulation. A setting must appear in the engine log. The setting alone cannot guarantee a particular packet was affected.

```powershell
& ./Tools/Test-DreamSkillPrediction.ps1 @hostPaths -Output ./Rejoin -Waves 2
& ./Tools/Test-DreamSkillPrediction.ps1 @hostPaths -Output ./LostPeer -Disconnect
& ./Tools/Test-DreamSkillPrediction.ps1 @hostPaths -Output ./WeakLink -Profile Lag
& ./Tools/Test-DreamSkillPrediction.ps1 @hostPaths -Output ./Boundary -Profile Grace
```

The `Grace` profile applies a fixed 22 ms one-way delay in both directions. Two clients release just before a branch boundary. The owner with a measured compensation budget must recover the earlier route. The control uses receipt time and takes the later route. The run fails if either release misses the comparison interval. No gameplay input is retransmitted by the probe. Confirm the age, budget and sampled action time in the server log.

Each wave uses new client processes on the same server. The next wave uses a prior session ID to challenge the local receipt path. The disconnect case closes one client during a pending release and keeps its authority objects under observation. See [presentation prediction](../Source/DreamSkillRuntime/Prediction.md) for acknowledgment, compensation limits and control flow.
