# Paired interactions

Open **窗口 → 双人交互示例** or [Paired.dsks](Paired.dsks). The three actions use the same two participants and four synchronization markers. The owning game supplies the outcome.

| Slot | Alignment | Contact | Commit | Release | End | Example policy |
|---|---:|---:|---:|---:|---:|---|
| [Moon](MoonExecution.dsk) | 200 | 450 | 800 | 1500 | 1800 | Defeat a normal enemy, stagger an elite or advance a boss phase |
| [Chase](NonlethalChase.dsk) | 160 | 360 | 640 | 1050 | 1250 | Pull the pair 60 cm and clamp damage to leave at least one HP |
| [Rescue](PartnerRescue.dsk) | 250 | 500 | 900 | 1400 | 1650 | Help a downed partner stand without dealing damage |

All times are milliseconds. The receiver's rule executes once at Commit. Release frees both actors before the initiating action finishes. Either participant may interrupt before Commit. Rescue also allows a voluntary exit after Commit. Disconnect, lost actors, invalid paths and forced host teardown always end the pairing.

## Inspect and bake

1. Choose an action. **UE 模板人偶** uses Manny and Quinn and requires the UE mannequin template. The example shapes a base pose and solves two-bone IK in a preview scene.
2. Click a marker or scrub the timeline. Click a role's track title to freeze that side. **同步** resumes shared sampling. The error readout compares the two world-space contact frames with a calibrated rest grip.
3. Move the purple foot handle, rotate the yellow arrow, or edit the receiver offset and yaw in the details panel. Escape cancels a drag. **求解对齐** uses geometric alignment. The authority additionally sweeps both capsules in the game world.
4. **成对烘焙** creates two new animation sequences in `/Game/DreamSkill/Paired`. Both have unique names, reciprocal partner metadata and four sync markers. The original sequences stay intact. Keep the source skeletons installed in the destination project. If saving the second package fails, the diagnostic gives the first saved package's path.

Preview bindings and offsets belong to the workspace. The scripts retain the declared distances and logical pose names. Baking samples in-place skeleton motion. Runtime alignment and travel drive the actor roots. Scrubbing never applies gameplay effects.

## Connect to a game

The [runtime fixture](../../Source/DreamSkillTests/Private/DskPairedRuntimeTests.cpp) demonstrates registration and complete requests in an Unreal world.

- Put one `UDreamSkillPairParticipant` on each authoritative actor. Use movable upright capsules that block static geometry. The built-in solver owns horizontal motion and yaw. It rejects blocked paths, steep slopes and changes of support.
- Equip the initiator's `UDreamSkillComponent` with the published set and matching backend. Use `BindRoles` with the same lease table for all contenders. Resolve Target to the server-selected actor with a stable ID and generation. Self resolves automatically.
- Register the accepted effect in the receiver's `Effects` table. Use `CanJoin` and the effect's `Eligible` for side-effect-free state checks. The `Apply` callback returns a project outcome. An empty outcome signals failure. A committed callback is never retried.
- Bind the two baked sequences or montages under their logical names in `Clips`. A variant key such as `MoonStrike.Side` takes precedence over `MoonStrike`. Ensure the AnimGraph exposes the selected slot. Supply four strictly increasing source times in `SyncMs` to retime authored clips. Enable `bRequireAnimation` to reject missing assets. A logic-only host can leave clips empty.
- Call `Request` on the initiator. Use `OnSample` for synchronized cues and `OnControl` for game-specific control changes. The initiator can provide a local camera under `LocalShots[Effect]`. A replacement view is preserved on exit. Use `Interrupt` or `Disconnect` with the current ticket to avoid stale cancellation.
- Check `DreamSkill.Runtime.Pairs.`, `DreamSkill.Runtime.Pair.Motion.`, `DreamSkill.Compiler.Paired.` and `DreamSkill.Editor.PairPose.` in Automation. The preview demonstrates contact and choreography. Dedicated-server outcome selection and per-client visual prediction require project bindings.
