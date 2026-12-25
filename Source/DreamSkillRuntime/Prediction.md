# Predicting an owner's skill presentation

Use a replicated UDreamSkillNetComponent on a player-owned actor. Equip the authoritative skill host and give StartAuthority its idle router, compatible set and native tree after possession. On each client call BindClient with the same published set. Network sessions require an explicit rebind when the contract changes. A host that stopped mid-action may require a server-authorized Recover before a fresh StartAuthority. The network component owns routing while bound. Avoid manually ticking the host.

## Sampling and correction

When joining a busy server or re-enabling controls after an idle period, poll `PrepareInputClock()` during readiness checks. Once it returns true, enable the physical input stream. Do not gate every button edge on a new handshake. The component can receive its first ownership snapshot before GameState synchronization, and an idle snapshot may remain unchanged throughout startup. The optional probe obtains a fresh time directly from the server and leaves the gameplay sequence untouched. Existing callers can continue to predict directly with the normal replicated clock.

A missed probe can be retried after 500 ms. The client ignores mismatched sessions, nonces, duplicate responses and round trips over 450 ms. The readiness check allows up to 64 ms of age on both the local game and real clocks. The estimated forward correction is capped at 30 ms. These bounds are independent of the authoritative input check. Packets older than 500 ms or more than 100 ms ahead of the server remain invalid. A caller should surface an unavailable connection if readiness never completes. Never resend an expired physical command automatically.

Send each physical edge through PredictInput. The first argument names the physical binding, for example IA_Light. Pass true for a release. The same-frame tap path keeps both edges alive. Bind OnPrediction to create keyed, reversible cosmetic feedback. Bind OnResolution to remove its speculative ownership exactly once. An empty reason confirms that input. A Superseded reason means a newer state is already visible. Use the current authoritative snapshot for reconciliation even if the actual cast committed earlier.

Call PresentationCursor from the camera or animation update to choose the displayed state, action and time. The call starts from the newest accepted snapshot and replays pending owner input in sequence order. It follows unambiguous unguarded actions from the current publication. Guarded, instant and conflicting choices wait for the server. It can extrapolate a known pose by up to 250 ms. A cursor is never an execution handle. It cannot authorize simulated hits, apply costs, spend grants, mutate the tree or change gameplay state.

~~~
const FGuid Press = Link->PredictInput(TEXT("IA_Light"));
const FGuid Release = Link->PredictInput(TEXT("IA_Light"), true);
const FDreamSkillNetCursor Pose = Link->PresentationCursor();
const FDreamSkillNetState& Authority = Link->Snapshot();
~~~

A late receipt retires its own prediction only. A pending release may follow its paired press across the immediate confirmed action boundary. An earlier session epoch or execution cannot replace the newer cursor. On timeout, ownership loss, new session, or mismatched version, dispose of any cosmetics created by the corresponding prediction. Shutdown the link before changing owners or publications. Do not reuse a client's previous contract after locally shutting it down.

## Input grace

InputGraceMs defaults to zero. Enable on authority only. The server records the RPC arrival time and the player's measured latency budget before queueing. Only commands from the same action execution, generation and revision on both sides of the queue can use history.

- Transit time runs from the input stamp to RPC arrival. It must be positive and at most half the measured round-trip time rounded up plus 16 ms, also capped by the configured limit and 150 ms.
- Queue time runs from RPC arrival to the first authority dispatch. Up to 80 ms of scheduling delay is allowed within the total age limit.
- Total age runs from input stamp through dispatch. It must not exceed 150 ms or the lower of the configured limits at arrival and dispatch.

Packet freshness still applies at both arrival and dispatch. The ownership, contract, version, press and source-generation checks also remain in force. History stores up to 64 recent server-owned action samples. It interpolates only within the same action generation and rejects extrapolation and gaps over 80 ms. Unavailable history falls back to the ordinary receiving-time decision.

The server uses the player controller attached to the pinned open network connection. The controller must still belong to this world and point back to that same owning player and connection. A split-screen child must match its own controller, never the parent or a sibling. A missing or unmeasured player state gives no grace. Looking up a local player controller by world does not resolve a remote player on a dedicated server.

The historical time can select a physical input window on first dispatch. The authoritative current action must still be active. Historical control blocks are respected, current controls and interruption priority remain in force, and retries do not repeat a historical opportunity. A valid historical release just before a charge boundary can still select the early branch. CompensatedSamples counts attached historical samples, including those still subject to arbitration. This mechanism does not rewind world geometry or late projectile contacts.

## Loopback regression

Use an isolated UE editor host with DreamSkill, DreamSkillAbilities, GameplayAbilities and DreamStateTree. Run the automation filter DreamSkill.Net. in the editor. The opt-in wire fixture uses generated in-memory definitions. Start a dedicated server on loopback, wait for DSKPRED SERVER LISTEN, then start two separate clients. Use separate absolute logs in a new local directory.

~~~text
UnrealEditor.exe "<project>.uproject" "/Engine/Maps/Entry?game=/Script/DreamSkillGASTests.DskPredictionMode" -server -port=17941 -MULTIHOME=127.0.0.1 -nullrhi -nosound -unattended -DskPredictionWire -DskExpectedPlayers=2 -abslog="<new-folder>/server.log"
UnrealEditor.exe "<project>.uproject" 127.0.0.1:17941 -game -MULTIHOME=127.0.0.1 -nullrhi -nosound -unattended -DskPredictionWire -abslog="<new-folder>/client-a.log"
UnrealEditor.exe "<project>.uproject" 127.0.0.1:17941 -game -MULTIHOME=127.0.0.1 -nullrhi -nosound -unattended -DskPredictionWire -abslog="<new-folder>/client-b.log"
~~~

Check both clients for `DSKPRED CLOCK READY phase=0` before the cost rejection and `DSKPRED CLOCK READY phase=1` before the funded attempt. For timing diagnostics use `-LogCmds="LogTemp Verbose"` on the server and compare the authoritative server and input sample values on a DreamSkill expired line. The InputClock automation test covers late startup, a stalled world clock, probe loss, reordering and a change of session.

Check both clients for DSKPRED CLIENT PASS and the server for DSKPRED SERVER PASS with players=2, accounts=2 and cleaned=2. A run must have no DSKPRED FAIL. Each independent GAS actor first rejects a speculative press, then accepts one rapid press and release with two entered actions, two consumed inputs, and a single charge of five mana and exactly one confirmed physical contact on a private server-side target. The server verifies teardown after both clients leave. To test impaired transport, repeat in a new log directory with packet simulation enabled, for example -PktLag=75 -PktLagVariance=15 -PktLoss=2. Check the actual driver settings in the run. The deterministic LateWindow and ActionHistory cases exercise sample boundaries independently of packet timing.

### Measure late release with an uncompensated control

Run a separate, single-wave two-client trial with `-DskPredictionGrace -PktLag=22` added on **all three processes**. Leave disconnect, packet loss, variance, duplication and ordering simulation off. Confirm the driver actually reports the requested packet lag. The fixture sets the isolated dedicated driver to a maximum of 120 ticks per second to sample more frequently than the simulated transit time. Actual frame spacing and measured player ping still depend on the machine.

Both players use identical release windows, a real StateTree, a private target and the normal cost rejection followed by a funded press. The first login gets a configured upper limit of 120 ms subject to the ordinary server-measured budget. The other gets zero. Each client waits for confirmed A1, samples the owning clock while holding, then releases once when the displayed action reaches [584,594) ms. Both should preview A2. The server reads the last completed action time and any server-assigned historical sample immediately before arbitration. Each account must still show exactly one payment of five mana, two consumed edges and one hit.

| Expected observation | First login | Second login |
| --- | --- | --- |
| Client GRACE RELEASE | shown=Sword.A2 | shown=Sword.A2 |
| Server GRACE ROUTE | enabled=1 action=A2 | enabled=0 action=A3 |
| Last completed action time | before >= 594 | before >= 594 |
| Historical sample | 0 <= sample < 594 | sample=-1 |
| Compensated sample count | recovered=1 | recovered=0 |
| Confirmed branch | Early | Late |

Use `-LogCmds="LogTemp Verbose"` on the server to compare the original packet stamp against the authoritative clock in `DreamSkill release ingress` and `DreamSkill release dispatch`. For the enabled player check `0 < transit <= budget`, `0 <= queued <= 80`, `age = transit + queued <= totalLimit`, `historicalLocal` inside the early interval and `window=1`. A 35 ms transit plus 16 ms queue can recover a window with a 47 ms network budget and a 120 ms total limit. The IngressBudget automation case covers this split and each boundary. The control must report `budget=0 historicalLocal=-1 window=0`. Client release logs include the latest replicated cursor independently of the outgoing sample.

Require positive measured ping on both accounts, both `DSKPRED GRACE CLIENT PASS` records, and `DSKPRED GRACE SERVER PASS players=2 accounts=2 cleaned=2 contacts=2 recovered=1 controls=1`. Match login order using session IDs. The clients can finish in either order. This is a timing experiment. A missed interval, early arrival, insufficient history or insufficient measured budget fails the trial. Keep that log and use a fresh run to repeat. The fixture never retries or backdates a release.

### Repeat a login wave without restarting the server

Add `-DskPredictionWaves=2` to the server only. Launch the first two clients normally. After both clients exit, wait for `DSKPRED WAVE PASS wave=1` and `DSKPRED SERVER LISTEN expected=2 wave=2` before launching another pair with fresh log paths. The server permits the next wave only when the previous peers and driver connections are gone. It rejects reused session IDs across waves. Each second-wave client receives a retired session ID from the previous pair and injects that identity locally into a receipt while the same sequence is pending. Check both logs for `DSKPRED STALE PASS`, both wave summaries for zero connections and the final `DSKPRED SERVER PASS players=4 accounts=4 cleaned=4 contacts=4 waves=2`. This uses new client processes against the same server. The injected stale receipt is a deterministic callback check in addition to the normal network traffic.

### Disconnect during a pending branch

In a separate run, give only the server `-DskPredictionDisconnect -DskExpectedPlayers=2`. Leave waves at one. Use the same loopback client commands as above. The server selects the first player to join. After a real GAS charge and confirmation of A1, the fixture pauses only that actor's routing clock. The client predicts A2 and submits a physical release. Once the server sees that release in the actual undecided input queue, it asks this client to exit. No final release confirmation is sent.

Expect one `DSKPRED DISCONNECT CLIENT PASS pending=1 retired=1 active=1` and one ordinary `DSKPRED CLIENT PASS`, in either client log order. The server must record ARMED and CLEAN, then `DSKPRED DISCONNECT SERVER PASS players=2 interrupted=1 completed=1 accounts=2 cleaned=2 contacts=1 pending=0 gas=0 scheduled=0`. The interrupted actor stays equipped but detached through at least four server ticks and half a second of observation. Its recovery state, stopped GAS ability, input queue, tick registration, payment, contact count and callback counts must remain stable while the other actor finishes normally. The test drives an orderly client exit with unfinished gameplay. It does not emulate a hard process kill, arbitrary loss of connectivity or a transport timeout.
