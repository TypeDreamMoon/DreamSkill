# Glass Court

A single-player third-person duel. The optional [DreamSkillPlayground](../../Adapters/DreamSkillPlayground/DreamSkillPlayground.uplugin) runtime plugin spawns the arena, player, Regent and HUD on the engine Entry map. It uses the same DreamSkill definitions in editor and packaged games. It does not require the editor sandbox or a GAS ability.

## Open a loadout in the editor

Open [CourtBlade](CourtBlade.dsks) or [CourtLance](CourtLance.dsks) in DreamSkill Workspace. The adjacent [blade](CourtBlade.preview.json) and [lance](CourtLance.preview.json) profiles restore the hero, twelve animation bindings, a right-hand weapon proxy and the default sparring partner. The editor needs the local template assets listed below and Animation Data. Select **Zenith → Cast** and scrub to **Charge** at 1450 ms. Use **对战** to bring the opponent on screen. When DreamSkillPlayground is enabled, its editor provider adds the procedural armor and weapon to the preview and dresses each visible Regent. Without it, the local mannequins and static weapon proxies still show reach and grip.

In **资源 → 武器与角色基准**, set the weapon mesh, socket, grip transform and the skeletal mesh transform relative to the actor. **保存预览配置** records these settings, the current opponent and the set-wide resource bindings in `<set>.preview.json`. **重新载入** discards temporary binding changes. Profile files use Unreal object paths. Transforms on disk are `X,Y,Z|Pitch,Yaw,Roll|ScaleX,ScaleY,ScaleZ` in cm and degrees. A saved profile takes precedence over the template wizard preset. Skill transfers include the profile and exclude binary assets.

## Run in an isolated C++ project

1. Use UE 5.8 with the third-person template's Manny and Quinn simple meshes, SK_Mannequin, unarmed jog, attacks, dash, jump, idle, hit reaction and death sequences at their original `/Game/Characters/Mannequins` paths. See [the loadout](../../Adapters/DreamSkillPlayground/Source/DreamSkillPlayground/Private/DreamCourtLoadout.cpp) for the exact paths. Supply the template content locally.
2. Install DreamSkill, DreamAnim, DreamStage and DreamRealm as sibling plugins. From the DreamSkill checkout, run `./Tools/Install-DreamSkillAdapter.ps1 -Project <project.uproject> -Adapter DreamSkillPlayground` in PowerShell 7. Enable the plugins, including the playground, then build the project's Editor and Game targets.
3. Reserve `/Game/GlassCourt` in the sample project. The following commands build or replace generated assets there. Use absolute paths in place of the placeholders and close the project editor before running the commands.

~~~text
UnrealEditor-Cmd.exe <project.uproject> -run=DreamAnim -File=<folder>/AB_GlassCourt.dab -unattended
UnrealEditor-Cmd.exe <project.uproject> -run=DreamSkill -Build -Set=<folder>/CourtBlade.dsks -Out=/Game/GlassCourt -unattended
UnrealEditor-Cmd.exe <project.uproject> -run=DreamSkill -Build -Set=<folder>/CourtLance.dsks -Out=/Game/GlassCourt -unattended
UnrealEditor-Cmd.exe <project.uproject> -run=DreamSkill -Build -Set=<folder>/CourtRegent.dsks -Out=/Game/GlassCourt -unattended
UnrealEditor.exe <project.uproject> /Engine/Maps/Entry?game=/Script/DreamSkillPlayground.DreamCourtMode -game -windowed
~~~

4. For standalone packaging, include `/Game/GlassCourt` and `/Game/Characters/Mannequins` in the cook. Use `/Engine/Maps/Entry` and `/Script/DreamSkillPlayground.DreamCourtMode` as the sample project's default map and game mode. Run the Win64 Development executable normally for free play. Other game modes do not spawn the court.

## First duel

Start with **I** to practice with a stationary opponent. Move close, tap LMB again during each strike and watch the chain count. Try Q for a launcher, then approach and use C while guard is broken. Toggle the AI back on and time F near the end of the red windup. Follow a parry with LMB. R consumes 100 focus. Attacking and countering rebuild focus.

| Keyboard or mouse | Controller | Action |
|---|---|---|
| WASD | Left stick | Move |
| Middle click, mouse | Right stick click, right stick | Toggle lock and orbit freely |
| LMB | West | Five-hit chain, counter after a perfect defense, plunge in air |
| Hold and release RMB | Left trigger | Charge a heavy strike or spear sweep |
| Space | South | Jump |
| Left Shift | East | Dodge in the movement direction or retreat when stationary |
| F | Left shoulder | Brief parry followed by a short block |
| E / Q | Right shoulder / right trigger | Rush or pierce / launcher |
| C | D-pad down | Execute a nearby grounded opponent with broken guard or low health |
| R / X | D-pad up / north | Zenith / skip either cinematic locally |
| Tab | D-pad left | Switch character and weapon while idle, sharing health, focus and slot cooldowns |
| I / H / Enter | | Toggle enemy AI / controls / restart |

## Cinematics

Build both character sets again after editing the shot files. Each generated set embeds its own stage assets. Keep the timing of the authored animation beats, the rig and the score aligned when moving a marker.

| Skill | Camera source | Choreography and gameplay |
|---|---|---|
| [Zenith](Zenith.dsk) | [Prism](Prism.dstage) | At 560 ms the camera enters the orrery. The visor close-up starts at 1450 ms, the blade descends at 2420 ms and the player returns to the arena at 2610 ms. The battlefield resolves damage at 2680 ms. |
| [Last Word](LastWord.dsk) | [Severance](Severance.dstage) | A swept approach closes to 122 cm by 210 ms. Both weapons meet at 630 ms. Damage resolves at 890 ms, control releases at 1260 ms and the shot blends back by 1430 ms. |

[The animation proxy](../../Adapters/DreamSkillPlayground/Source/DreamSkillPlayground/Private/CourtChoreography.cpp) evaluates both performers on the attacker's clock. The sample builds the helmets, armor, weapons and stage at runtime. It retains the template skeleton and underlying movement animations. [The score](../../Adapters/DreamSkillPlayground/Source/DreamSkillPlayground/Private/CourtScore.cpp) uses generated stereo sound. X relinquishes the local camera and fades the score while gameplay continues.

For a dedicated review, add `-DreamCourtCinema` to the Development probe below. It alternates blade and lance with scripted starting positions and guard levels. Add `-DreamCourtStress` to reset during both shots and skip during the execution. The log records the weapon segment separation, distance to the chest joint, camera handoff and remaining render-target bytes. With `-DreamCourtReel`, the cinematic review saves every second frame. The 48 kHz float files use stereo interleaved samples for Score, mono for Impact and simulation frame numbers for start times. ScoreStop markers specify the fade duration in milliseconds.

## Source and integration

- [CourtBlade](CourtBlade.dsks) and [CourtLance](CourtLance.dsks) share [a five-hit combo](GlassSteps.dsk) and use separate heavy and dash definitions. [CourtRegent](CourtRegent.dsks) alternates direct and area attacks, changing cadence below half health. The sample controller selects action transitions directly.
- [AB_GlassCourt](AB_GlassCourt.dab) reads locomotion, jump and left-hand IK targets from a native animation instance. Each fighter binds a DreamAnim set. Root-enabled source sequences are copied to transient locked poses. The authored RMS tracks move the character through CharacterMovement. The originals remain unchanged.
- The [response policy](../../Source/DreamSkillCombat/Public/DreamSkillResponse.h) covers local hit stop, poise and guard. The game supplies enemy filtering, focus, cooldowns, reactions, controller feedback, camera and contact sounds. [LastWord](LastWord.dsk) is a single-opponent sample with a timed lock and release.
- [Zenith](Zenith.dsk) uses [Prism](Prism.dstage) for the shot sequence. The alternate world holds only the visual proxy. Skip and rendering fallback cannot skip payment or trigger an extra hit.
- Run `DreamSkill.Combat.Response.` for the policy tests. An isolated rendered Development game with `-DreamCourtProbe -UseFixedTimeStep -FPS=60 -windowed -ResX=1280 -ResY=720` drives the scenario and exits. Check the log for **DSKCOURT PASS** and no **DSKCOURT FAIL**. The probe sets distances and health for its test cases. Use `-DreamCourtShots=<fresh absolute directory>` to capture checkpoints. Adding `-DreamCourtReel` records every third frame and raw 48 kHz mono float contact voices keyed by simulation frame.

This sample uses template bodies, procedural weapons, a fixed arena and one AI opponent. It has no network session, quest system or persistence. Controller bindings need validation on target hardware.
