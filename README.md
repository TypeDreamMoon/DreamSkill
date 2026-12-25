# DreamSkill

Text-authored combat skills for Unreal Engine 5.8. The plugin compiles skill sets, manages per-character execution and provides a Slate workspace for editing and replay.

[Runtime profiling and reproducible probes](Tools/Profiling.md) cover the skill performance dock, Unreal Insights, scheduling, asset streaming, stress, frame timing, presentation budgets and [owner prediction](Source/DreamSkillRuntime/Prediction.md).

## Select integrations

The base plugin includes the editor, sandbox, runtime and Minimal backend. Projects that used GAS before the split must install and enable **DreamSkillAbilities** before rebuilding. The adapter keeps the DreamSkillGAS module name and its runtime class paths. Add the adapter to your own plugin descriptor if you depend on that module.

| Configuration | Sibling plugin folders enabled under the project's Plugins directory |
|---|---|
| Without GAS | DreamSkill. GameplayAbilities may be explicitly disabled |
| GAS | DreamSkill and [DreamSkillAbilities](Adapters/DreamSkillAbilities/README.md). Enable GameplayAbilities |
| Registered track demo | Add [DreamSkillPulse](Examples/Tracks/README.md) to either configuration |
| Training game probe | Add [DreamSkillTraining](Adapters/DreamSkillTraining/README.md) to the configuration without GAS |
| Playable duel | Install [DreamSkillPlayground](Examples/Playground/README.md) with DreamAnim, DreamStage and DreamRealm |

On PowerShell 7, run the installer from the repository root with your project path and chosen adapters. It copies missing files and refuses mismatched local changes. Enable the copied plugins using the Plugins window or project descriptor, then rebuild. The script never edits the project descriptor.

~~~powershell
./Tools/Install-DreamSkillAdapter.ps1 -Project 'D:/Game/Game.uproject' -Adapter DreamSkillAbilities,DreamSkillPulse
~~~

For a manual install, copy the desired folders from Adapters to the project's Plugins directory beside DreamSkill. A nested adapter source directory alone does not enable it.

## Play a complete duel

[Glass Court](Examples/Playground/README.md) is an optional standalone game sample. Switch between blade and lance, break the Regent’s guard, counter an attack and trigger a separate stage for Zenith. The sample includes the DreamAnim graph and skill sources. It uses local UE template assets.

## First replay

1. Place this plugin in a C++ project under `Plugins/DreamSkill`, enable DreamSkill and rebuild the editor target.
2. Open **Tools → DreamSkill Workspace** and select **示例 → 两段连招示例** to load [Training.dsks](Examples/Training/Training.dsks) and run the example. For personal edits, copy the Training folder and open the copy with **文件 → 打开技能集** (Ctrl+O).
3. Open **回放** and select **运行** to repeat the following rounds. Each timestamp is in milliseconds.

~~~text
0 IA_Step
120 IA_Step
200
550
~~~

The second press waits for the Link window. At 200 ms, Step.Lean changes to Step.Pivot. At 550 ms, the skill finishes. Click a round to inspect the playhead and source. Click a graph edge to inspect the transition. Drag a clip or its right edge to edit timing. Shift disables frame snapping. Validate before saving the current file.

## Production workflow

Open **示例 → 角色与武器套装示例** to compare [two weapons and two attack variants](Examples/Production/README.md). **制作** groups loadout composition, shared character previews, inherited members and directory review. Use Ctrl+Shift+F at a symbol in the source view to follow declarations and uses across skills, libraries, routes, stage tracks, preview profiles and replay cases.

A source directory can contain three optional authoring files. A *.loadouts.json manifest generates regular .dsks files with explicit slot overrides. A *.preview.json file can inherit its mesh and resources from a sibling. A *.cases.json file replays a sequence of commands and checks states and transitions against each selected set. These companions do not introduce runtime dependencies. Migrate a managed set through the workspace to carry the related family and its regression cases together.

The existing `-run=DreamSkill -Check -Root=...` command checks syntax. The new `-Audit -Root=...` mode also compiles the sets, verifies generated files and runs the cases. See the [production guide](Examples/Production/README.md) for command lines, report fields and limitations.

## Workspace

**文件 → 从模板创建** opens the [six built-in templates and project template guide](Resources/Templates/README.md). Pick a template, review the source and dependencies, optionally bind preview assets, then create a set in a new folder. **文件 → 迁移副本** copies a validated draft and saved preview references. Move the underlying assets separately.

The editor owns a native title bar menu. **窗口 → 工作区布局** switches between authoring, presentation and script debugging. Each layout remembers its own dock positions. **编辑 → 快捷键与偏好** sets local project shortcuts. Playback and frame shortcuts require timeline focus.

**编辑 → 批量编辑** previews changes before applying them. Select several clips, shift their timing, copy supported clips to other actions in the same set or rename an action and review the updated references. One undo reverses the group. Use **文件 → 全部保存** (Ctrl+Shift+S by default) to save related source files together. **工具 → 诊断中心** groups problems and locates declarations. Review any proposed source correction before applying it.

Open **示例 → 分层打击示例** to preview [Layered.dsks](Examples/Layered/Layered.dsks). At 420 ms you can inspect the body and both arm poses, a Niagara burst on the right hand and the selected hit sphere. This example needs DreamStage, the UE mannequin template and the Niagara RadialBurst template.

Open **示例 → 星海终焉示例** to compare [World, Override and the short version](Examples/Starfall/README.md). Select a marker to inspect the camera and local exposure at the same action time. Switching preview policies leaves the gameplay definition intact. The Space track previews the handoff and requested resolution. To render [an independent scene per local player](Examples/Starfall/README.md#opt-in-to-starocean), install DreamRealm alongside DreamSkill, rebuild and bind the scene in your game. The example falls back to a battlefield camera when the scene is unavailable.

Use **窗口 → 演出轨道** on Ultimate.Cast to inspect particle, material, light, screen, sound and music envelopes. Click an event, then **编辑事件** to adjust its timing, gain, layer and budget. **应用技能属性** validates the entire edit. The monitor simulates visibility and mute. See [Starfall effect bindings](Examples/Starfall/README.md#effect-tracks) for running the scene.

Open **示例 → 摄影机轨迹示例** to [edit camera keys, orbit, focus and aperture](Examples/CameraRig/README.md). The free viewport and final camera share one scene. Use the **镜头** tab to exchange a manual dolly shot with Sequencer or bake a tracked orbit.

Open **沙盒** or **窗口 → 战斗沙盒** to [test a working copy in a separate world](Examples/Sandbox/README.md). Click **开始实战**. Use WASD to move, 1–4 to try the included moves, and 5 to execute the selected draft slot. The battle panel is a development tool and does not require an active PIE session.

Drag the native Unreal tabs to rearrange or float them. **窗口** reopens individual tabs and **恢复默认布局** restores the default layout with the working copy intact. The layout is saved by Unreal for the local editor.

- **技能 / 文件** searches the current set by slot, action or display name and lists its source files. The central tabs switch between **角色预览** (pose), **状态图** (routes) and **源码** (source).
- **属性** shows markers and clips. Select a clip to edit its start and end in milliseconds, then choose **更新时间**. Edits preserve authored units and anchors. Shared clips link to their library definition. Ctrl+Enter validates the set and Ctrl+S saves the current file.
- Click the timeline to give it focus. Space toggles playback and the arrow keys step one frame. Use the transport bar to change speed, loop, toggle snapping or fit the action.
- **试用 UE 模板人偶** binds the installed UE mannequin and a sample sequence to the current action for preview. Template content must be available. A project Characters directory takes precedence over engine templates. The grid spacing is 50 cm and the reference circle has a radius of 75 cm.

Open **示例 → 双人交互示例** for [paired execution, pursuit and rescue](Examples/Paired/README.md). Inspect two skeletons on a shared timeline, adjust the receiver in the viewport and bake both poses to new linked sequences.

### Inspect a character or a running game

- **示例 → 剑士 Lyra / 长枪 Sol** opens [Glass Court](Examples/Playground/README.md) at the Zenith charge marker. In **资源**, configure preview assets, weapon socket, grip and the mesh transform relative to the owning actor. **保存预览配置** writes a sibling `<set>.preview.json`. The file contains asset paths. Install those assets in the destination project as well. The optional playground supplies armor and weapons for its template meshes.
- **文件 → 最近打开的技能集** restores a saved action and playhead. Automatic reopening is opt-in per project. Unsaved edits are never serialized by this feature. In the Content Browser, right-click a generated DreamSkill set and select **在 DreamSkill 中打开技能源码**. For external builds, locate the original source or a fingerprint-matching copy when prompted.
- **工具 → 编译结果** shows a searchable, read-only snapshot of the selected action in the Unreal property inspector. Use the editable properties or source tab to make changes. Undo and redo in the toolbar operate on the current document.
- In the [CameraRig example](Examples/CameraRig/README.md), drag a field-of-view key on the timeline to edit its time and angle, hold Ctrl to keep its time, Shift to bypass snapping, or press Esc to cancel. Right-click a key to set interpolation for the outgoing segment across all channels. External stage shots are read-only here. **轨道组** hides, isolates or locks timeline groups for this action. These controls do not mute playback or prevent source and batch edits.
- **调试 → 独立演出 PIE** plays a validated draft through a registered scene provider in a separate PIE window. The [Glass Court provider](Adapters/DreamSkillPlayground/README.md) handles Zenith. The offline scrubber evaluates local animation and camera samples. It does not start another game.
- **调试 → PIE 调试** selects an authoritative skill component. Freeze event collection without pausing PIE, search decisions and contacts, or export the capture to `Saved/DreamSkill/Captures`. Snapshot sampling is 10 Hz while visible. Events are collected synchronously. The inspector retains up to 512 events and 1024 router rounds. Input simulation requires a matching draft fingerprint and replays router steps only. It cannot reconstruct physics, custom backend state or arbitrary direct gameplay calls.

### Create and edit

1. **新建技能集** creates a skill, set and route tree. **添加技能** adds a skill, slot, input and entry route to the current set. Save pending edits first. Review the file list before confirming. Creation writes files after validation. The wizard checks name conflicts and external changes.
2. On the **时间轴** tab, right-click a time or use **+ 轨道**. Insert an animation, Niagara system, sound, combo or cancel window, or reference a hit declared by the skill. Drag a single animation sequence, Niagara system or sound from the Content Browser onto the timeline. The orange playhead marks the drop time. Use **指定动画通道** to choose a specific channel.
3. Edits to an open timeline update the in-memory skill source. Ctrl+Z undoes one edit. Invalid insertions leave the draft intact. Saving stores resource symbols in the source. The **资源** panel binds assets to symbols for the current preview session. Project runtime bindings are still required.
4. Select a hit clip. Adjust its bone or socket and dimensions in **属性**, or hold Shift and drag horizontally in the viewport to resize the volume. Escape cancels the gesture. **应用碰撞参数** validates and applies the draft. Shared and inherited definitions remain read-only.

### Editable graph and skill properties

Open **状态图**. Use **当前** to inspect the selected state and its neighbors or **全局** to connect states in different branches. Drag a node to arrange it, drag empty space to pan, scroll to zoom, and press F to fit. Node placement stays in the current workspace. Drag the right output pin to a destination, then enter the trigger, window, priority, guard and optional fallback. Click a wire to edit the transition or open its source. Delete requires confirmation. The editor protects entry actions, linked actions and shared definitions.

Try this in a copy of the Training example.

1. Select Step.Lean and choose **+ 动作** to add Strike to the Step slot with a duration of 300 ms.
2. Connect Step.Lean to Step.Strike. Name the transition Counter. Use IA_Step, the Link window, High priority and the guard HasTag(Self, State.Ready).
3. Replay the input below. The tagged press enters Step.Strike at 220 ms. Without the tag, the existing Step.Pivot branch wins.

~~~text
0 IA_Step
220 IA_Step Tag=State.Ready
520
~~~

New actions update the owning skill draft. New links use the set's bound DreamTree file. Existing local transitions stay in the file that declared them. Template and wildcard transitions can be inspected at their source. **全部保存** (Ctrl+Shift+S) checks dependencies and verifies the saved set, with rollback on a failed replacement. Ctrl+S saves only the current source file.

Select **属性 → 技能属性** to edit the skill, costs, requirements, parameters, current action and existing hit, projectile and handler declarations. Enter text for display names and stage filenames. Other values use the DSL. The × control marks an optional declaration for removal. **应用技能属性** checks all pending fields together and creates one undo step. A pending sheet keeps its original action when selection changes. Apply it or reload before saving all.

### Timeline editing

- Ctrl-click clips to toggle them or drag a rectangle on open track space. Ctrl+A selects all action clips. Drag one of the selected clips to shift the group. Esc cancels a drag or clears the selection.
- Ctrl+C copies into the workspace clipboard. Click the ruler and press Ctrl+V to paste at the playhead, including across actions. Ctrl+D duplicates immediately after the selection. Delete removes the selection. A group edit is validated as a unit and can be undone in one step. Shared template clips and invalid references produce diagnostics.
- Click the arrow beside a track to collapse its repeating rows, or use **折叠** for all tracks. **磁吸** aligns edges to nearby markers, clips, shots and the playhead. **帧吸附** rounds to frames independently. Hold Shift to bypass both.
- Select a local hit and drag its colored shape handles to adjust an individual dimension. The box uses three axes. Capsules expose radius and half-height. Shift-drag scales the whole shape. Use **应用碰撞参数** to keep the change.
- Click an event in the DreamStage camera row or switch on **跟随镜头**. In [StrikeCamera.dstage](Examples/Layered/StrikeCamera.dstage) the second shot cuts at 320 ms. The action ends at 900 ms and the camera finishes returning at 1150 ms. Use the track menu to insert a local cut to an existing shot or add a push. The external performance file remains unchanged. The preview uses the selected opponent for target roles, falls back to the caster when no partner is active and shows camera shake as a cue.

- Drag the six-dot grip on a track group header to reorder the current action's display. Use **还原轨道顺序** in the track menu to reset that order. This leaves the source unchanged. Drag a single local animation clip vertically onto a compatible channel to change its binding while preserving its timing. A horizontal drag retimes it. A sequence dropped from the Content Browser directly on a channel uses that channel.

### Sparring preview

Open **示例 → 多人对战示例**. For another skill, choose **对战** from the pose viewport. Set up one to three opponents. Select a partner to adjust distance, lateral offset, capsule, skeletal mesh and idle or hit reaction. **重新站位** aligns the group with the first attack. The selected partner also supplies the preview camera's target role.

The panel samples scripted melee contact against stationary upright capsules and caches the results for scrubbing. It supports spheres, oriented boxes, capsules and socket sweeps. Enable the mirrored action to have the selected partner start the same action after a configurable delay. Attack timing remains independent of hit reactions. The preview uses a 75 ms impact interval and 300 ms reaction window. It does not simulate world occlusion, team filtering, invulnerability, damage, network play or projectile flight.

### Preview limits

In **资源**, bind a compatible sequence or Montage to a layer. Montage sampling follows the named section, slot, group and segment timing. The preview uses bone masks and additive settings. Runtime blend transitions, facial curves, game-world collision results and notify dispatch require separate in-game verification. Sounds are authored silently. Preview playback can seek backward. Niagara is limited to eight systems and ten seconds of history. Very expensive warm-ups and tiny fixed time steps are skipped. Seeking reconstructs effects at the current pose and cannot restore the historical path of a world-space trail.

Open **窗口 → 注册轨道** for the versioned provider catalog, generated parameters, timeline, independent preview and source editing. The [Tracks example](Examples/Tracks/Tracks.dsks) requires the optional DreamSkillPulse plugin.

## Building content

A `.dsks` file owns the slot map and input bindings. Each equipped skill is a sibling `.dsk` file. A `.dskl` library can supply constants and templates. The optional `.dtr` contains SkillRoutes. Standalone performances use `.dstage`.

The editor commandlet accepts these arguments after `-run=DreamSkill`.

| Arguments | Operation |
|---|---|
| `-Check -File=<file>` | Check one skill or library |
| `-Check -Set=<set.dsks>` | Validate the reachable source graph |
| `-Build -Set=<set.dsks> -Out=/Game/Skills` | Publish a collection with owned subobjects |
| `-Inspect=/Game/Skills/Training` | Check a saved collection |
| `-BuildTree=/Game/Skills/Training -Out=/Game/Skills/Trees` | Generate the matching native routing tree |

Add `-NoSave` to preview a build in memory. Keep the originating path stable. Review the deferred binding list and supply the required project resources. The routing tree and collection must have matching fingerprints.

Install optional integrations in sibling plugin folders. Rebuild after changing the set of installed plugins.

- [DreamTree](https://github.com/TypeDreamMoon/DreamTree) supplies the editor compiler for routing trees. Its folder name is `DreamStateTree`.
- [DreamStage](https://github.com/TypeDreamMoon/DreamStage) enables embedded performances and playback.
- [DreamAnim](https://github.com/TypeDreamMoon/DreamAnim) supplies live animation sets. Explicit sequences and montages are also supported.

## Runtime

Equip a UDreamSkillComponent on an authoritative actor. The supplied GAS backend uses the actor's ASC. Map the resource names to gameplay attributes. Bind any animator, combat and presentation adapters before activation. A router owns the action clock while attached.

For native formula evaluation leave the combat component's EvaluatePower override empty. Capture supplies attributes such as Attack. Bind UDreamSkillNumbers for numeric level rows in UDataTable, float curves and explicitly registered C++ or Blueprint functions. Committed projectiles retain their launch snapshots.

For multiplayer, use UDreamSkillNetComponent on a replicated player-owned actor. StartAuthority owns a router. BindClient selects the matching collection. OnPrediction and OnResolution let project code start or revoke cosmetic feedback. The server resolves physical input intents and owns all gameplay effects.

**应用到 PIE** stages the validated draft for a compatible character in a standalone play session. Select one actor if multiple hosts match. A running action keeps its original version until idle. Changing slot identity or ability class requires re-equipping. Network sessions require explicit rebinding.

### Typed roles and direct requests

Open **示例 → 机关与护盾示例** for [Minimal.dsks](Examples/Minimal/Minimal.dsks). **角色与时钟** links each declaration to its source. During PIE the panel shows active authoritative components equipped from the same source, including participants, write owners and domain times. An offline view shows declarations only.

Declare roles at set or action scope. A local definition takes precedence. Existing bare symbols and two-argument Socket bindings retain their original behavior.

~~~text
Roles {
    Hero = Object(Self)
    Hinge = Component(DoorHinge, Access = Write)
    Targets = Collection(Enemies, Min = 0, Max = 5, Timing = Hit, Loss = Continue)
}
~~~

The host supplies Self. After Equip, use BindRoles to install a server-side provider and share one FDreamSkillLeaseTable among competing writers. Return stable nonzero IDs and advance the generation when recycling one. Give temporary participants a release callback through Own. A preview query can resolve borrowed cast roles and never takes a write lease. A cast-time temporary requires an actual request.

Keep `Timing = Cast` in skill sources. The reflected enum and AngelScript spelling is `EDreamSkillRoleTiming::OnCast` because `Cast` is a reserved script identifier. Existing C++ callers can still use `EDreamSkillRoleTiming::Cast`. Keep [the enum redirects](Config/DefaultDreamSkill.ini) with the plugin when upgrading existing assets.

Cast and Release freeze their first results. The Release and Impact markers resolve Release and Hit roles. Projects can also call ResolveRoles with an authoritative occurrence ID. Continuous queries run at entry and each action sample. ReadRole checks the execution handle. SessionSnapshot reports the six clocks. An existing animation or routing driver owns action time. SampleClocks reads history without dispatching events.

[OpenDoor](Examples/Minimal/OpenDoor.dsk) and [PassiveShield](Examples/Minimal/PassiveShield.dsk) use UDreamSkillMinimalBackend. Set Resources, NowMs, CanCommit and the exact Effects callbacks on the authoritative host, then assign the result of MakeExecutor to the component's Execute. See the [runnable fixture](Source/DreamSkillTests/Private/DskMinimalBackendTests.cpp) for direct Request and Trigger calls. The backend supports registered effects and timed or instant actions. It rejects unsupported gameplay tracks. For a registry-managed backend, set Backend in the skill set and call FDreamSkillBackendRegistry::Equip. A missing name fails explicitly. See the [native and Blueprint extension walkthrough](Examples/Tracks/README.md).

## Local tools

- [VS Code extension](Tools/vscode-dreamskill/README.md) for navigation, syntax, snippets and manual commandlet checks.
- [DreamMCP manifest](Resources/DreamMCP.json) for read-only status, validation and routing simulation. Start an interactive editor with `-DreamSkillMCP` to opt in. Keep accessible sources under `DreamSource/Skill/`. The service binds to loopback. Do not share the local session record.

Use `DreamSkillCapture.TitleBar` with `-DreamSkillCapture` in a fresh rendering editor to check both the welcome screen and the loaded workspace. Run editor automation with the filter `DreamSkill.` in an isolated project with UE template mannequin content. To verify the revision handoff, use `-DreamSkillPIE` and filter `DreamSkillPIE.ApplyRevision` in an idle test editor. To capture the workspace with a rendering RHI, use `-DreamSkillCapture -DreamSkillSample=<absolute set path>` and filter `DreamSkillCapture.Workspace`. Add `-DreamSkillViews` to also capture the graph, clip inspector and source view. For the built-in example, run the same filter with `-DreamSkillCapture -DreamSkillLayered` to check layer and effect counts and capture both the inspector and the binding panel. Add `-DreamSkillViews` for camera and grouped-edit captures, or use `-DreamSkillWelcome` by itself with `-DreamSkillCapture` to check the welcome mark geometry. With the same capture filter, use -DreamSkillCombo for the conditional branch example, or -DreamSkillDuel -DreamSkillTracks for the sparring and channel drag checks.
