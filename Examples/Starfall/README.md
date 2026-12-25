# Starfall

Open **示例 → 星海终焉示例** or [Starfall.dsks](Starfall.dsks). The [cast](StarfallCast.dsk) uses one authoritative 3600 ms action. Its [DreamStage script](Starfall.dstage) supplies five camera shots. This example needs the DreamStage compiler. The optional DreamRealm adapter shows a separate scene for each participating local viewer. Each viewer has independent settings and a separate lease. Gameplay continues in the original world.

## Inspect

Select **Ultimate.Cast** and click a marker in **属性**. Compare **原场景** and **局部覆盖** at 1200 ms. They use the same shot. The latter applies a local −1.5 EV offset. Preview uses the UE mannequin template and an in-place sample animation. The preview HUD and input labels describe the viewer policy. Scrubbing never pays a cost or launches combat.

| Time | Authority | Local view |
|---|---|---|
| 0 ms | Spend 100 Energy and start an 18 s cooldown | Take the opening shot and apply requested HUD and input flags |
| 350 ms | EnterStage | Short ends here. A confirmed space opens here. Override starts a 100 ms fade |
| 1200 ms | Charge | Close shot |
| 2600 ms | Release | Release shot. The exposure offset fades out from 2650 to 2750 ms |
| 2750 ms | Return | The battlefield shot takes over and releases the space |
| 2800 ms | Impact | One Pulse query centered on the caster with a 1200 cm sphere. Only the game decides eligibility and applies the effect |
| 3200–3400 ms | Recover at 3400 | Blend to the previous target. Release the shot, HUD and input at Recover |
| 3600 ms | Action completes | No pending camera work |

## Runtime setup

1. Equip the authoritative host with the GAS backend and map Energy to a project GameplayAttribute. Bind the combat component and supply the Enemy filter, stable per-target IDs and a handler for GE_StarfallDamage. The [authority test](../../Adapters/DreamSkillAbilities/Source/DreamSkillGASTests/Private/DskStarfallTests.cpp) includes an example with real target attributes, payment, cooldown and a GameplayEffect.
2. A logic-only host can omit presentation entirely. For a local display, bind a UDreamSkillPresentationComponent to the equipped host. Call SetViewer for each local controller before activation. Without explicit bindings the component uses the owning pawn or player controller when local. It never chooses an unrelated first player for View.
3. Use Authored for the declared space or View.Mode when the action has no space, World for the original exposure, Override for the authored offset, Short for the opening or Off to opt out. SkipViewer(handle, controller) releases one player's presentation. Skip(handle) releases the presentation for all its viewers. Neither cancels gameplay. To cancel the authoritative cast use the host's Stop.
4. Use OnMarker to observe the action, including marker timestamps on long frames. Apply damage through the combat callback only. A view can be skipped, replaced or unavailable at any time.

View timings accept action markers or durations. The camera track and blends must end by Recover. The compiler rejects competing stage tracks and world changes on these actions. This local policy covers the game HUD and controller move/look counters. It does not disable arbitrary UI or lock every input action. Remote clients require project-side presentation routing.

## Opt in to StarOcean

Place DreamRealm next to DreamSkill in the project's Plugins directory and rebuild. The workspace shows timing, quality and fallback simulations. Rendering a second world needs an actual game viewport, a matching mesh and a project-approved scene. Opening a skill file alone never loads a map.

The [Space declaration](StarfallCast.dsk) names a scene key and the role whose mesh is copied. Bind the presentation once while idle. Register each viewer and start prewarming before requesting the action. For example, with a prepared FDreamSkillSpaceBinding named Ocean and a local player controller PC, use the following sequence.

~~~cpp
if (Show->Bind(Host, Set) && Show->SetViewer(PC, EDreamSkillViewPolicy::Full)
    && Show->BindSpace(PC, TEXT("StarOcean"), Ocean))
{
    Show->PrewarmSpace(PC, TEXT("Ultimate"), TEXT("Cast"));
}
~~~

- Set Ocean.Mesh to Hero's skeletal mesh. Supply an optional directly attached static Weapon, a SourceToRealm transform, and an approved Map or BuildScene callback. AcceptFrame must verify the candidate image and proxy before the cut. Callbacks run on the game thread. Use weak references to external objects.
- The [rendered example](../../Adapters/DreamSkillAbilities/Source/DreamSkillGASTests/Private/DskSpaceRenderProbe.cpp) builds [test scenery](../../Source/DreamSkillTests/Private/DskSpaceRenderProbeScene.cpp), checks the visible actor, weapon and background, and demonstrates optional Pose and Grade callbacks. Synchronous pixel readback is for this test only.
- Start the Stage camera with a cut at 0 s. Match Space.Enter and Space.Return to View. Hybrid blends the proxy pose and camera toward their battlefield counterparts at each boundary using View.Fade. Isolated uses the independent shot and pose directly. A single Space covers one interval and one actor proxy per viewer.
- Full requests 960 × 540 and LowBudget requests 480 × 270 in this example. Explicit World, Override, Short and Off bypass the second world. If the binding or adapter is missing or the first frame misses 350 ms, the declared World fallback keeps the battlefield shot. Fallback can also be Short. A late frame cannot re-open a missed interval.
- Normal component ticks service prewarming. A manually driven host can call PumpSpaces and inspect SpaceStatus and SpaceOutput. CancelPrewarm when abandoning a pending cast. Do not delay gameplay while waiting. SkipViewer affects only that local presentation.

The [network test](../../Adapters/DreamSkillAbilities/Source/DreamSkillGASTests/Private/DskStarfallWireProbe.cpp) drives two clients from a single server cast. Its test clock and preload window are local verification aids. Projects provide their own replication and preloading strategy.

## Budget an independent presentation

Create one [output budget](../../Source/DreamSkillPresentation/Public/DreamSkillSpaceBudget.h) for the participating local players in a game instance. Keep the pool alive across casts. Assign it to each approved scene binding **before** calling BindSpace. Omitting the pool preserves the authored sizes and deadlines.

~~~cpp
FDreamSkillSpaceLimits Limits;
Limits.TotalBytes = 3 * 1024 * 1024;
Limits.ViewerBytes = 2 * 1024 * 1024;
Limits.MaxViews = 2;
Limits.MaxReadyMs = 300.;
auto Pool = MakeShared<FDreamSkillSpaceBudget>(Limits);
Ocean.Budget = Pool;
Ocean.SceneLimitBytes = 2 * 1024 * 1024;
~~~

On the game thread, call `Pool->Observe(GFrameCounter, WallMs, GpuMs)` once per host frame with measured, undilated frame times in milliseconds. Zero means the channel has no measurement. Pass a ULocalPlayer as the fourth argument to report pressure isolated to one viewer. [Glass Court](../../Adapters/DreamSkillPlayground/Source/DreamSkillPlayground/Private/DreamCourtMode.cpp) samples wall time and the latest GPU frame when adaptive mode is enabled.

- Six consecutive samples of at least 22 ms request the lower tier. Recovery takes 45 consecutive samples at or below 16 ms. Both thresholds and streak lengths are configurable. A duplicate sample cannot extend a streak. Only a new request changes size.
- A pending prewarm reserves bytes and a view slot. The most restrictive remaining scene, player or shared limit applies. Full uses 2,073,600 bytes here. A second seat in the example above receives LowBudget at 518,400 bytes. The low tier also excludes effects marked `Budget = false`. If the low output cannot fit, the declared battlefield fallback starts without allocating an independent view.
- MaxReadyMs applies to warmup wall time starting at Prepare. Zero leaves only the authored action-clock deadline. Repeated first-frame misses for the same player and scene reduce the next attempt until a frame is accepted. Use CancelPrewarm for abandoned casts, including those already ready.
- Inspect `Show->SpaceStatus(PC)` for BudgetReason, BudgetLimitBytes, ReservedBytes, PeakBytes, ReadyMs, ShowAtMs and the denial or timeout flags. `Pool->Snapshot()` totals reservations across all participants. The byte values cover BGRA8 outputs only. Use the GPU profiler separately for transient allocations, mesh data and frame cost. All quality decisions are local and leave payment, hit timing and movement authority on the host.

## Effect tracks

A timed action with View can carry an Effects block. Each named event requires Kind, Start and End. Markers and offsets use the same action clock as the hit query. The end is exclusive and cannot exceed Recover. FadeIn and FadeOut use local durations. The normalized linear envelope multiplies Strength. All events are cosmetic and optional.

~~~text
Effects {
    ChargeLight {
        Kind = Light
        Layer = Realm
        Role = Hero
        Socket = spine_03
        Start = @Charge
        End = @Release
        FadeIn = 120ms
        FadeOut = 150ms
        Parameter = Rim
        Color = (0.24, 0.55, 1)
        Strength = 165
        Budget = false
    }
}
~~~

| Kind | Project binding and ownership |
|---|---|
| Niagara | Bind a UNiagaraSystem. Attach to Role, an optional bone or Socket, or Weapon for one attached static prop. Offset and Radius are in cm. Rate changes the sampled age. Exposed float Strength, float Radius and linear Color user parameters can be driven. Parameter selects a different strength input. Without a strength input the envelope scales the local effect. |
| Material | Realm only. Supply a UMaterialInterface or use the existing proxy materials. Parameter names a scalar or vector. Simultaneous tracks share one replacement per proxy. The first available replacement wins. Earlier materials return when the envelope ends. |
| Light | Point, Spot or Rim use candelas, Radius and Offset. Environment grades only the independent camera's scene color, using Color and a clamped blend strength. |
| Screen | Impact, Radial, Distort and KeepColor run after tone mapping on SM5 or higher. Radius is a fraction of the short axis. Offset uses normalized XY displacement from center. Rate sets distortion frequency. KeepColor preserves the chosen hue in the disc, or all hues for a white key. |
| Sound, Music | Bind seekable USoundBase assets. SetMix(PC, Mix) changes that viewer's Sound and Music gains, Duck fraction during SFX, or bMuted. Split screen still shares the physical audio device. |

Layer selects Battlefield, Realm or Both. Realm requires Space. For actor tracks visible in a realm, use Self or the copied Space.Role. Budget = false omits an event on LowBudget. Local screen and audio state follow the viewer. Battlefield lights and particles are shared, so they run once only when all local players are participating on the battlefield. The most restrictive viewer budget applies. A missing binding skips its event.

### Reproduce the rendered example

Copy the two DreamSource subfolders to your project's DreamSource directory. Generate [NS_StarBurst](DreamSource/FX/DreamSkill48/NS_StarBurst.dfs) using DreamFX and [M_StarMantle](DreamSource/Shader/DreamSkill48/M_StarMantle.dss) using DreamShader. Both outputs belong under /Game/DreamSkill48. The generated DreamShaderMaterialInstance needs DreamShader runtime support. The skill code accepts UMaterialInterface. It can also use an ordinary project material with the same parameters.

Before starting the action, populate UDreamSkillPresentationComponent::Assets with loaded project objects. StarBurst, BladeTrail and StarMantle select the burst system, a trail system and the mantle material. StarTheme, ChargeSFX and ImpactSFX select three sounds. The [render fixture](../../Source/DreamSkillTests/Private/DskStarfallEffects.cpp) uses the Niagara AttributeReaderTrails template and [seekable demo sounds](../../Source/DreamSkillSandbox/Private/DskStarfallSound.cpp). The template and generated packages are external to this repository.

In DreamStageTestHost, add -DreamSkillPerformance to the -DreamSkillRealmProbe game mode for the integrated test. Use -DreamSkillNoFilters to capture a control run. With -DreamSkillRealmFrames the test writes action-clock PNGs and a matching mono WAV in a new Saved/DreamSkillRealmProbe session folder. Audio device tests run separately with -AudioMixer -DeterministicAudio -EnableSound and the DreamSkillAudio. filter.
