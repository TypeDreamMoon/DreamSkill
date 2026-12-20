# Battle sandbox

Open [Sandbox.dsks](Sandbox.dsks) in DreamSkill Workspace. Choose **沙盒** on the toolbar or **窗口 → 战斗沙盒**. Press **开始实战** and click the arena to give it keyboard focus. The panel runs a transient copy of the compiled draft. Starting again uses the current settings and revision. Reset restarts the previous configuration and revision. Both start a fresh recording.

| Default input | Action |
|---|---|
| WASD | Move relative to the training camera |
| 1 or left click | [Strike](GuardStrike.dsk) with a five-sample hit window, once per target |
| 2 or right click | [Bolt](ArcBolt.dsk), launched at 160 ms, travelling at 1200 cm/s |
| 3 | [Moon execution](../Paired/MoonExecution.dsk), with the result committed at 800 ms |
| 4 | [Starfall](../Starfall/README.md), returning to the battle ahead of the 2800 ms hit |
| 5 | Try the selected draft slot's entry action |
| T / I | Cycle targets / toggle sparring AI |
| X / Space | Interrupt the action / skip only its presentation |

Click a key label to rebind it. Bindings belong to this workspace. Losing focus releases movement. With AI off, start 170 cm from an opponent at 100 HP. Wait for each action to finish, then press 1, 2, 4 and 3 in turn. Expect 80, 65, 25 and finally 0 HP. To observe collision, choose **路障场**, set distance to 900 cm and restart. Fire a bolt and walk toward the barrier. The projectile and capsule should stop independently.

## Timeline and traces

Use **暂停**, **单步** and **回放** to inspect the session. One step advances the action clock by 16 ms. Click an event or enter a timestamp to rebuild the scene, replay up to the preceding step boundary and pause. An input received during playback takes over at that point, replacing the remaining commands. **导出记录** writes a new JSON file under `Saved/DreamSkill/Sandbox` with configuration, draft fingerprint, commands, per-frame checks and events up to the cursor. Replay uses the current session's in-memory recording. Exported traces are for inspection.

## Integration boundaries

- Use UE 5.8 template Manny, Quinn and their standard animations. Install DreamStage for Starfall. To match the generated sparks and mantle, follow the [Starfall asset setup](../Starfall/README.md#reproduce-the-rendered-example). Preview assets remain local. The editor uses the pair solver to bake transient contact poses.
- Enable DreamRealm alongside DreamSkill for a separate performance world and the level picker. The two built-in arenas also work in an isolated GamePreview world without DreamRealm. Select only a trusted, saved, inactive, non-streaming test map. Its actors may run BeginPlay. Keep the floor near Z = 0 and leave space around the origin and the opposing +X spawn. Streaming levels and World Partition are unsupported.
- Each host frame advances at most one fixed step. Slow machines can run slower than wall time. This tool uses swept movement, spatial queries, manual projectiles and scripted opponents. It does not simulate general rigid-body dynamics, project navigation or an authoritative game server.
- Ordinary combat uses DreamSkill's action host, targeting and projectile components with a sandbox backend. Its per-resource starting balance is 100. The project supplies GAS attributes, external effects, custom assets, full tree transitions and root motion in a game. The sandbox rejects unsupported motion. Draft edits never replace the running revision mid-cast.
- The sandbox module is UncookedOnly. Run `DreamSkill.Sandbox.` and `DreamSkillSandbox.Session.` for combat and session checks. With a rendering RHI, add `-DreamSkillSandboxShots` for frame readbacks. `DreamSkillSandboxUI.Workspace` exercises actual Slate input and screenshots. The optional `-DreamSkillSandboxReel -DreamSkillSandboxShots` enables the `DreamSkillSandbox.Session.Reel` recording test.
