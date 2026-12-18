# DreamSkill

Text-authored combat skills for Unreal Engine 5.8. The plugin compiles skill sets, manages per-character execution and provides a Slate workspace for editing and replay.

## First replay

1. Place this plugin in a C++ project under `Plugins/DreamSkill`, enable DreamSkill and rebuild the editor target.
2. Open **Tools → DreamSkill Workspace** and select **打开两段连招示例** to load [Training.dsks](Examples/Training/Training.dsks) and run the example. For personal edits, copy the Training folder and open the copy with **打开** (Ctrl+O).
3. Open **输入回放** and select **运行** to repeat the following rounds. Each timestamp is in milliseconds.

~~~text
0 IA_Step
120 IA_Step
200
550
~~~

The second press waits for the Link window. At 200 ms, Step.Lean changes to Step.Pivot. At 550 ms, the skill finishes. Click a round to inspect the playhead and source. Click a graph edge to inspect the transition. Drag a clip or its right edge to edit timing. Shift disables frame snapping. Validate before saving the current file.

## Workspace

- **技能 / 文件** searches the current set by slot, action or display name and lists its source files. The central tabs switch between **角色预览** (pose), **状态图** (routes) and **源码** (source).
- **属性** shows markers and clips. Select a clip to edit its start and end in milliseconds, then choose **更新时间**. Edits preserve authored units and anchors. Shared clips link to their library definition. Ctrl+Enter validates the set and Ctrl+S saves the current file.
- Click the timeline to give it focus. Space toggles playback and the arrow keys step one frame. Use the transport bar to change speed, loop, toggle snapping or fit the action.
- **试用 UE 模板人偶** binds the installed UE mannequin and a sample sequence to the current action for preview. Template content must be available. A project Characters directory takes precedence over engine templates. The grid spacing is 50 cm and the reference circle has a radius of 75 cm.

The preview viewport accepts a skeletal mesh and one compatible animation sequence per action. Scrubbing samples a pose without dispatching gameplay. The offline simulator models routing, input ownership, costs and cooldowns. Use a game world to verify collision, abilities, layered animation and rendering.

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

Run editor automation with the filter `DreamSkill.` in an isolated project with UE template mannequin content. To verify the revision handoff, use `-DreamSkillPIE` and filter `DreamSkillPIE.ApplyRevision` in an idle test editor. To capture the workspace with a rendering RHI, use `-DreamSkillCapture -DreamSkillSample=<absolute set path>` and filter `DreamSkillCapture.Workspace`. Add `-DreamSkillViews` to also capture the graph, clip inspector and source view.
