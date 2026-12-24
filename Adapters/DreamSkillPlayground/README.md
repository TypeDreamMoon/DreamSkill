# Preview Zenith in the DreamSkill workspace

Install the optional [Glass Court sample](../../Examples/Playground/README.md) in the project, including the template animations, generated combat graph and Regent set. Rebuild the Editor target with DreamRealm, DreamStage and the playground enabled. Leave the editor idle and use a rendering RHI.

1. Open `CourtBlade.dsks` or `CourtLance.dsks` in DreamSkill Workspace. Expand **Zenith** and select **Cast**.
2. Apply pending property and camera edits to the working copy. Select **调试 → 独立演出 PIE** or the toolbar button. The command compiles a transient snapshot of the draft, including stage data. It leaves the source files and the generated player assets untouched.
3. The new PIE window uses a copy of the engine Entry map. It pauses enemy AI and automatically casts Zenith once. The same actor, armor, weapon, animated orrery, camera grading and frame acceptance callbacks run as in the duel.
4. **Enter** resets the duel and replays the same snapshot. **X** skips the local presentation. **Esc** stops PIE. Stop PIE and launch again to see new edits. The HUD identifies a skipped presentation, an unavailable frame or a battlefield fallback.

The workspace timeline still scrubs offline. This command plays from the beginning in real time so acquisition, first-frame checks, gameplay impact and handoff all run in order. A stage camera and pose in the offline viewport alone cannot confirm that a DreamRealm view was shown.

## Offline wardrobe

With this adapter installed, the sample preview profiles dress Manny as Lyra, Quinn as Sol and sparring partners as the Regent. The viewport reuses the duel's procedural armor and weapon sections. The grip remains at the authored hand socket. Its placeholder cube or cylinder is hidden while the matching weapon is present. Changing to a custom weapon keeps that mesh visible. Changing the mannequin to one without a matching fit removes the outfit.

Each mannequin owns separate transient attachments and local armor materials. Scrubbing resamples the armor glow and joint transforms without spawning a game actor. The offline animation uses the profile's sequences and retains the original mannequin materials. Use **独立演出 PIE** for the live animation graph, dynamic weapon choreography, scene lighting and sound.

## Rendered regression

Run this in a dedicated editor with absolute project and sample paths. Repeat with the lance set to exercise the second loadout.

~~~text
UnrealEditor.exe "<project>.uproject" /Engine/Maps/Entry -unattended -nosplash -NoP4 -NoLiveCoding -UseFixedTimeStep -FPS=60 -DreamSkillRealmPIE -DreamSkillRealmSample="<folder>/CourtBlade.dsks" -ExecCmds="Automation RunTests DreamSkillPIE.ScenePreview" -TestExit="Automation Test Queue Empty"
~~~

The opt-in test rejects a second queued launch, checks the transient set and the independent director, reads the PIE window, verifies one show, one hide, a matched return, released output bytes and one hit, then closes only its own session. Check the test result, `DSKPREVIEW` log lines and the uniquely named `Saved/DreamSkill-Prism-*.png` for framing and visual quality.
