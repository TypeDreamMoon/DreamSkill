# Predicting an owner's skill presentation

Use a replicated UDreamSkillNetComponent on a player-owned actor. Equip the authoritative skill host and give StartAuthority its idle router, compatible set and native tree after possession. On each client call BindClient with the same published set. Network sessions require an explicit rebind when the contract changes. A host that stopped mid-action may require a server-authorized Recover before a fresh StartAuthority. The network component owns routing while bound. Avoid manually ticking the host.

## Sampling and correction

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

InputGraceMs defaults to zero. Enable on authority only. For a remote owner with a measured ping, the allowed age is the minimum of the configured value, 150 ms, and half the server's measured round-trip time rounded up plus 16 ms. The normal packet freshness, ownership, contract, version, press and source-generation checks still apply. History stores up to 64 recent server-owned action samples. It interpolates only within the same action generation and rejects extrapolation and gaps over 80 ms. Unavailable history falls back to the ordinary receiving-time decision.

The historical time can select a physical input window on first dispatch. The authoritative current action must still be active. Historical control blocks are respected, current controls and interruption priority remain in force, and retries do not repeat a historical opportunity. A valid historical release just before a charge boundary can still select the early branch. CompensatedSamples counts attached historical samples, including those still subject to arbitration. This mechanism does not rewind world geometry or late projectile contacts.

## Loopback regression

Use an isolated UE editor host with DreamSkill, DreamSkillAbilities, GameplayAbilities and DreamStateTree. Run the automation filter DreamSkill.Net. in the editor. The opt-in wire fixture uses generated in-memory definitions. Start a dedicated server on loopback, wait for DSKPRED SERVER LISTEN, then start two separate clients. Use separate absolute logs in a new local directory.

~~~text
UnrealEditor.exe "<project>.uproject" "/Engine/Maps/Entry?game=/Script/DreamSkillGASTests.DskPredictionMode" -server -port=17941 -MULTIHOME=127.0.0.1 -nullrhi -nosound -unattended -DskPredictionWire -DskExpectedPlayers=2 -abslog="<new-folder>/server.log"
UnrealEditor.exe "<project>.uproject" 127.0.0.1:17941 -game -MULTIHOME=127.0.0.1 -nullrhi -nosound -unattended -DskPredictionWire -abslog="<new-folder>/client-a.log"
UnrealEditor.exe "<project>.uproject" 127.0.0.1:17941 -game -MULTIHOME=127.0.0.1 -nullrhi -nosound -unattended -DskPredictionWire -abslog="<new-folder>/client-b.log"
~~~

Check both clients for DSKPRED CLIENT PASS and the server for DSKPRED SERVER PASS with players=2, accounts=2 and cleaned=2. A run must have no DSKPRED FAIL. Each independent GAS actor first rejects a speculative press, then accepts one rapid press and release with two entered actions, two consumed inputs, and a single charge of five mana and exactly one confirmed physical contact on a private server-side target. The server verifies teardown after both clients leave. To test impaired transport, repeat in a new log directory with packet simulation enabled, for example -PktLag=75 -PktLagVariance=15 -PktLoss=2. Check the actual driver settings in the run. The deterministic LateWindow and ActionHistory cases exercise sample boundaries independently of packet timing.
