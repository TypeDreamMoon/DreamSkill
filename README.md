# DreamSkill

Text-authored combat skills for Unreal Engine 5.8. The plugin compiles skill sets, manages per-character execution and provides a Slate workspace for editing and replay.

## First replay

1. Place this plugin in a C++ project under `Plugins/DreamSkill`, enable DreamSkill and rebuild the editor target.
2. Open **Tools → DreamSkill Workspace** and select **两段连招** to load [Training.dsks](Examples/Training/Training.dsks) and run the example. For personal edits, copy the Training folder and open the copy with **打开** (Ctrl+O).
3. Open **输入回放** and select **运行** to repeat the following rounds. Each timestamp is in milliseconds.

~~~text
0 IA_Step
120 IA_Step
200
550
~~~

The second press waits for the Link window. At 200 ms, Step.Lean changes to Step.Pivot. At 550 ms, the skill finishes. Click a round to inspect the playhead and source. Click a graph edge to inspect the transition. Drag a clip or its right edge to edit timing. Shift disables frame snapping. Validate before saving the current file.

## Workspace

Open **分层打击示例** on the welcome screen or in **窗口** to preview [Layered.dsks](Examples/Layered/Layered.dsks). At 420 ms you can inspect the body and both arm poses, a Niagara burst on the right hand and the selected hit sphere. This example needs DreamStage, the UE mannequin template and the Niagara RadialBurst template.

Drag the native Unreal tabs to rearrange or float them. **窗口** reopens individual tabs and **恢复默认布局** restores all nine panels with the working copy intact. The layout is saved by Unreal for the local editor.

- **技能 / 文件** searches the current set by slot, action or display name and lists its source files. The central tabs switch between **角色预览** (pose), **状态图** (routes) and **源码** (source).
- **属性** shows markers and clips. Select a clip to edit its start and end in milliseconds, then choose **更新时间**. Edits preserve authored units and anchors. Shared clips link to their library definition. Ctrl+Enter validates the set and Ctrl+S saves the current file.
- Click the timeline to give it focus. Space toggles playback and the arrow keys step one frame. Use the transport bar to change speed, loop, toggle snapping or fit the action.
- **试用 UE 模板人偶** binds the installed UE mannequin and a sample sequence to the current action for preview. Template content must be available. A project Characters directory takes precedence over engine templates. The grid spacing is 50 cm and the reference circle has a radius of 75 cm.

### Create and edit

1. **新建技能集** creates a skill, set and route tree. **添加技能** adds a skill, slot, input and entry route to the current set. Save pending edits first. Review the file list before confirming. Creation writes files after validation. The wizard checks name conflicts and external changes.
2. On the **时间轴** tab, right-click a time or use **+ 轨道**. Insert an animation, Niagara system, sound, combo or cancel window, or reference a hit declared by the skill. Drag a single animation sequence, Niagara system or sound from the Content Browser onto the timeline. The orange playhead marks the drop time. Use **指定动画通道** to choose a specific channel.
3. Edits to an open timeline update the in-memory skill source. Ctrl+Z undoes one edit. Invalid insertions leave the draft intact. Saving stores resource symbols in the source. The **资源** panel binds assets to symbols for the current preview session. Project runtime bindings are still required.
4. Select a hit clip. Adjust its bone or socket and dimensions in **属性**, or hold Shift and drag horizontally in the viewport to resize the volume. Escape cancels the gesture. **应用碰撞参数** validates and applies the draft. Shared and inherited definitions remain read-only.

### Timeline editing

- Ctrl-click clips to toggle them or drag a rectangle on open track space. Ctrl+A selects all action clips. Drag one of the selected clips to shift the group. Esc cancels a drag or clears the selection.
- Ctrl+C copies into the workspace clipboard. Click the ruler and press Ctrl+V to paste at the playhead, including across actions. Ctrl+D duplicates immediately after the selection. Delete removes the selection. A group edit is validated as a unit and can be undone in one step. Shared template clips and invalid references produce diagnostics.
- Click the arrow beside a track to collapse its repeating rows, or use **折叠** for all tracks. **磁吸** aligns edges to nearby markers, clips, shots and the playhead. **帧吸附** rounds to frames independently. Hold Shift to bypass both.
- Select a local hit and drag its colored shape handles to adjust an individual dimension. The box uses three axes. Capsules expose radius and half-height. Shift-drag scales the whole shape. Use **应用碰撞参数** to keep the change.
- Click an event in the DreamStage camera row or switch on **跟随镜头**. In [StrikeCamera.dstage](Examples/Layered/StrikeCamera.dstage) the second shot cuts at 320 ms. The action ends at 900 ms and the camera finishes returning at 1150 ms. Use the track menu to insert a local cut to an existing shot or add a push. The external performance file remains unchanged. The preview uses one subject for unresolved actor roles and shows camera shake as a cue.

### Preview limits

In **资源**, bind a compatible sequence or Montage to a layer. Montage sampling follows the named section, slot, group and segment timing. The preview uses bone masks and additive settings. Runtime blend transitions, facial curves, game-world collision results and notify dispatch require separate in-game verification. Sounds are authored silently. Preview playback can seek backward. Niagara is limited to eight systems and ten seconds of history. Very expensive warm-ups and tiny fixed time steps are skipped. Seeking reconstructs effects at the current pose and cannot restore the historical path of a world-space trail.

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

## Local tools

- [VS Code extension](Tools/vscode-dreamskill/README.md) for navigation, syntax, snippets and manual commandlet checks.
- [DreamMCP manifest](Resources/DreamMCP.json) for read-only status, validation and routing simulation. Start an interactive editor with `-DreamSkillMCP` to opt in. Keep accessible sources under `DreamSource/Skill/`. The service binds to loopback. Do not share the local session record.

Run editor automation with the filter `DreamSkill.` in an isolated project with UE template mannequin content. To verify the revision handoff, use `-DreamSkillPIE` and filter `DreamSkillPIE.ApplyRevision` in an idle test editor. To capture the workspace with a rendering RHI, use `-DreamSkillCapture -DreamSkillSample=<absolute set path>` and filter `DreamSkillCapture.Workspace`. Add `-DreamSkillViews` to also capture the graph, clip inspector and source view. For the built-in example, run the same filter with `-DreamSkillCapture -DreamSkillLayered` to check layer and effect counts and capture both the inspector and the binding panel. Add `-DreamSkillViews` for camera and grouped-edit captures, or use `-DreamSkillWelcome` by itself with `-DreamSkillCapture` to check the welcome mark geometry.
