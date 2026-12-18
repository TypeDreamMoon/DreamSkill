# Starfall

Open **窗口 → 星海终焉示例** or [Starfall.dsks](Starfall.dsks). The [cast](StarfallCast.dsk) uses one authoritative 3600 ms action. Its [DreamStage script](Starfall.dstage) supplies five camera shots. This example needs the DreamStage compiler. The optional DreamRealm adapter shows a separate scene for each participating local viewer. Each viewer has independent settings and a separate lease. Gameplay continues in the original world.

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

1. Equip the authoritative host with the GAS backend and map Energy to a project GameplayAttribute. Bind the combat component and supply the Enemy filter, stable per-target IDs and a handler for GE_StarfallDamage. The [authority test](../../Source/DreamSkillTests/Private/DskStarfallTests.cpp) includes an example with real target attributes, payment, cooldown and a GameplayEffect.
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
- The [rendered example](../../Source/DreamSkillTests/Private/DskSpaceRenderProbe.cpp) builds [test scenery](../../Source/DreamSkillTests/Private/DskSpaceRenderProbeScene.cpp), checks the visible actor, weapon and background, and demonstrates optional Pose and Grade callbacks. Synchronous pixel readback is for this test only.
- Start the Stage camera with a cut at 0 s. Match Space.Enter and Space.Return to View. Hybrid blends the proxy pose and camera toward their battlefield counterparts at each boundary using View.Fade. Isolated uses the independent shot and pose directly. A single Space covers one interval and one actor proxy per viewer.
- Full requests 960 × 540 and LowBudget requests 480 × 270 in this example. Explicit World, Override, Short and Off bypass the second world. If the binding or adapter is missing or the first frame misses 350 ms, the declared World fallback keeps the battlefield shot. Fallback can also be Short. A late frame cannot re-open a missed interval.
- Normal component ticks service prewarming. A manually driven host can call PumpSpaces and inspect SpaceStatus and SpaceOutput. CancelPrewarm when abandoning a pending cast. Do not delay gameplay while waiting. SkipViewer affects only that local presentation.

The [network test](../../Source/DreamSkillTests/Private/DskStarfallWireProbe.cpp) drives two clients from a single server cast. Its test clock and preload window are local verification aids. Projects provide their own replication and preloading strategy.
