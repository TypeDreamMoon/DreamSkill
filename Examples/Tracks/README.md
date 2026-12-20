# Registered tracks and project backends

Install the optional [Pulse project plugin](../../Adapters/DreamSkillPulse) as a sibling of DreamSkill, enable it in the project and rebuild. The example registers one native track type, Pulse v1, and a separate PulseProject backend. Both work with GameplayAbilities disabled. See [installation](../../README.md#select-integrations).

## Try the editor

1. Open [Tracks.dsks](Tracks.dsks) and select Strike.Swing. Choose **窗口 → 注册轨道**. The first row comes from [PulseStrike.dsk](PulseStrike.dsk).
2. Select Flash. Set Radius to 160cm and Count to 4, click **应用属性** and seek to 350 ms. The preview should show a 160 cm radius and about 95 percent intensity. Use Ctrl+Z to undo both edits.
3. Click a catalog entry to create another named interval. Start and End accept milliseconds, percentages and action markers. A bad value leaves the working copy intact. The source button reveals the declaration. Dragging on the ruler selects a sample time. Edit boundaries using the property fields.
4. The preview calls only the selected provider's OnPreview function. In a running skill, Pulse attaches a local point light for the duration of the interval. The World editor test checks its radius, intensity and removal. No mesh is required for the property preview.

## Native integration

Use [DreamSkillPulse.cpp](../../Adapters/DreamSkillPulse/Source/DreamSkillPulse/Private/DreamSkillPulse.cpp) as a working example. Add DreamSkillCore and DreamSkillRuntime to your module dependencies. Register your providers on the game thread before compiling their DSL or equipping an action. Store the returned registration IDs. During shutdown, unregister before unloading your module. A false return during an active callback means the registration must be retired after the call returns.

A [schema](../../Source/DreamSkillCore/Public/DreamSkillTrack.h) defines a type, positive version and up to 64 fields. The ID is the name of a block in Tracks. Type, Version, Start and End are reserved. Use a new version for incompatible contracts. Required fields must appear in the file. Optional fields with a default are materialized when compiled. Supply defaults in source notation.

| Kind | Example | Stored value |
|---|---|---|
| Number | 0.75 | number |
| Integer | 3 | signed 32-bit integer represented as a number |
| Bool | true | bBool |
| Name | RightHand | Text |
| Text | "Flash A" | Text without delimiters |
| Centimeters | 80cm | Number in cm |
| Seconds | 250ms or 0.25s | Number in seconds |

Enable bRanged on numeric fields to enforce inclusive bounds. The compiler uses the registered definition even for optional tracks. Published assets retain canonical values, time boundaries and the missing-provider policy. At runtime a required missing provider rejects a cast before payment. A missing optional provider skips that interval. A newly registered provider cannot inherit a pending or active action's old registration.

The [registry](../../Source/DreamSkillRuntime/Public/DreamSkillTrackRegistry.h) dispatches Begin at Start, Sample while active, and End when the interval closes or is cancelled. TimeMs is absolute action time. A step crossing an entire clip still delivers Begin and End. A shared boundary closes the preceding interval first. A provider can service multiple components. Store per-play state using ExecutionId, Generation and Track.Id. Release any actor references and owned resources at End. Unregister retires active intervals and stops required casts.

## Blueprint integration

Create a Blueprint inheriting from [UDreamSkillBlueprintTrack](../../Source/DreamSkillRuntime/Public/DreamSkillBlueprintTrack.h). Implement OnTrackBegin and, as needed, OnTrackSample and OnTrackEnd. Enable bPreview only if OnTrackPreview is implemented. Register Track accepts a provider class and schema, and returns a token and a runtime provider. Read Track Parameter retrieves a typed value. Use Unregister Track with the same token before recompilation or teardown.

Preview and runtime have separate transient objects. Keep OnTrackPreview free of gameplay and world side effects. Provide your own registration entry point for the editor, commandlet and runtime contexts that need the type. Cooking must include any Blueprint class used by the project. The [graph test](../../Source/DreamSkillTests/Private/DskBlueprintTrackTests.cpp) builds a transient Blueprint and verifies event dispatch and lifetime.

## Backend choice

Set Backend explicitly to use FDreamSkillBackendRegistry::Equip. Minimal is built in. The GAS adapter adds GAS. Register another factory for a project-specific name, keeping its token for cleanup. A project backend must be a fresh object owned by the host. [FDreamSkillProjectHooks](../../Source/DreamSkillRuntime/Public/DreamSkillProjectBackend.h) separates the read-only eligibility check, atomic payment and termination. The sample provides two charges per equipment and deliberately accepts only its own zero-cost Strike skill. For more involved costs and cancellation see [the integration tests](../../Source/DreamSkillTests/Private/DskBackendRegistryTests.cpp). Existing projects can still supply a backend directly to the component.

## Verify a development package

Build the set with `-run=DreamSkill -Build -Set=<absolute path to Tracks.dsks> -Out=/Game/DreamTrackProbe`. Include /Game/DreamTrackProbe in the cook. Run a standalone Development game with `-DreamSkillPulseProbe -nullrhi -nosound`. Add `-DreamSkillExpectGAS` when the GAS adapter is enabled. This opt-in probe loads the cooked asset, runs the project and requested GAS paths, logs DSKPULSE PASS or FAIL and exits. It is excluded from Shipping. The sandbox's own combat backend is independent of the PulseProject charge policy.
