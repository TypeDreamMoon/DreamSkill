# Starfall

Open **窗口 → 星海终焉示例** or [Starfall.dsks](Starfall.dsks). The [cast](StarfallCast.dsk) uses one authoritative 3600 ms action. Its [DreamStage script](Starfall.dstage) supplies five camera shots. This example needs the DreamStage compiler and runs in the existing game world. DreamRealm is optional and unused here.

## Inspect

Select **Ultimate.Cast** and click a marker in **属性**. Compare **原场景** and **局部覆盖** at 1200 ms. They use the same shot. The latter applies a local −1.5 EV offset. Preview uses the UE mannequin template and an in-place sample animation. The preview HUD and input labels describe the viewer policy. Scrubbing never pays a cost or launches combat.

| Time | Authority | Local view |
|---|---|---|
| 0 ms | Spend 100 Energy and start an 18 s cooldown | Take the opening shot and apply requested HUD and input flags |
| 350 ms | EnterStage | Short ends here. Override starts a 100 ms fade |
| 1200 ms | Charge | Close shot |
| 2600 ms | Release | Release shot. The exposure offset fades out from 2650 to 2750 ms |
| 2750 ms | Return | World exposure with the battlefield shot |
| 2800 ms | Impact | One Pulse query centered on the caster with a 1200 cm sphere. Only the game decides eligibility and applies the effect |
| 3200–3400 ms | Recover at 3400 | Blend to the previous target. Release the shot, HUD and input at Recover |
| 3600 ms | Action completes | No pending camera work |

## Runtime setup

1. Equip the authoritative host with the GAS backend and map Energy to a project GameplayAttribute. Bind the combat component and supply the Enemy filter, stable per-target IDs and a handler for GE_StarfallDamage. The [authority test](../../Source/DreamSkillTests/Private/DskStarfallTests.cpp) includes an example with real target attributes, payment, cooldown and a GameplayEffect.
2. A logic-only host can omit presentation entirely. For a local display, bind a UDreamSkillPresentationComponent to the equipped host. Call SetViewer for each local controller before activation. Without explicit bindings the component uses the owning pawn or player controller when local. It never chooses an unrelated first player for View.
3. Use Authored to follow View.Mode, World for the original exposure, Override for the authored offset, Short for the opening or Off to opt out. SkipViewer(handle, controller) releases one player's presentation. Skip(handle) releases the presentation for all its viewers. Neither cancels gameplay. To cancel the authoritative cast use the host's Stop.
4. Use OnMarker to observe the action, including marker timestamps on long frames. Apply damage through the combat callback only. A view can be skipped, replaced or unavailable at any time.

View timings accept action markers or durations. The camera track and blends must end by Recover. The compiler rejects competing stage tracks and world changes on these actions. This local policy covers the game HUD and controller move/look counters. It does not disable arbitrary UI or lock every input action. Remote clients require project-side presentation routing.
