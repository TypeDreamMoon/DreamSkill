# Production example

Open **Tools → DreamSkill Workspace → 示例 → 角色与武器套装示例**. Compare the two rows from [Scout.loadouts.json](Scout.loadouts.json). Opening the example does not write any files. For edits, migrate a copy of the family to an empty destination using **文件 → 迁移副本**.

## What travels together

- [ScoutBase.dsks](ScoutBase.dsks) holds the character, backend, movement, channels, commands and 140 ms input buffer.
- Rapier supplies the primary slot. Buckler supplies the secondary slot. [ScoutLong](ScoutLong.dsks) replaces only Primary with [LongThrust](LongThrust.dsk), which inherits the entry and ability from [Thrust](Thrust.dsk). Both actions use [ScoutTiming.dskl](ScoutTiming.dskl).
- [Scout.preview.json](Scout.preview.json) names the shared character. [ScoutQuick](ScoutQuick.preview.json) adds a weapon. [ScoutLong](ScoutLong.preview.json) overrides the grip and one animation. Install the UE template character assets locally for rendering.
- [Scout.cases.json](Scout.cases.json) runs two input sequences for both sets. The route simulation checks input, state and edge selection. The collision, abilities and actor effects remain the responsibility of the gameplay host.

## Authoring rules

Use one folder for a manifest, base sets, skills and generated sets. Keep the four top-level fields `Version`, `Characters`, `Weapons`, `Loadouts`. A character names an existing base set without its extension. Its optional Skills add shared slots. Each weapon names a non-empty Skills map. A loadout selects a character and an array of distinct weapons, plus optional Overrides for existing slots and a sibling .dtr Tree. IDs are case-sensitive. Resolve slot collisions explicitly. A generated set uses ordinary SkillSet inheritance with a complete Override Skills block. The runtime does not parse JSON.

Use **制作 → 角色与武器套装** to edit the manifest, compare slot origins and generate after review. Use the base set to regenerate an already open output. A changed source, external edit, read-only target or conflicting owner blocks publication. Removing a recipe keeps its old set on disk for reference review. A detached set with a generator stamp fails the audit until the owner is restored or the file is deliberately retired. Keep generated .dsks files and their manifest together in source control.

Use **制作 → 派生技能变体** to choose a member of the selected skill. A checked block becomes an explicit Override in a new skill. Quick numeric edits preserve the original unit and leave expressions alone. The preview shows the expanded value and changed lines. Create a new derived set to try the result. To ship the same skill through the manifest, select it for an existing slot under 变体覆盖. The variant tool never rewrites the parent or a managed output.

Use **资源 → 公共配置** to choose a sibling preview profile and save local changes. Version 1 is standalone. Version 2 requires Base, allows at most 16 files in a chain and supports null to remove optional assets or inherited resource keys. ReferencePose is an optional non-additive sequence on the hero skeleton. Its first frame may stand in for an unbound single-character animation. It never becomes an action binding.

## Review and CI

**制作 → 批量校验当前目录** checks all sets and reports syntax errors in unlinked sources, stale outputs, bad preview chains and failed cases. The workspace includes unsaved source buffers. Apply or discard form edits separately. Search **引用** by name, category or path, or put the source caret on a symbol and press Ctrl+Shift+F. Choose **定义** to follow a link or **影响** for reverse dependencies. Export writes a snapshot to Saved/DreamSkill/Reviews.

Run the following in PowerShell 7 with absolute paths in the three variables. A report path must be new. Omit `-CheckAssets` for a source-only machine. A validation failure returns nonzero. `-Impact` adds the affected entry points to a full audit. `-References=*` includes all reference locations. The legacy `-Check -Root` mode remains a syntax check.

~~~powershell
$ErrorActionPreference = 'Stop'
$flags = @('-unattended','-nop4','-NoLiveCoding','-NoAutoSave','-NoDreamShaderEditorBridge','-NoDreamMCP','-NullRHI')
& $editor $project '-run=DreamSkill' "-Loadouts=$folder/Scout.loadouts.json" @flags
if ($LASTEXITCODE -ne 0) { throw 'Loadout preview failed' }
$reviews = Join-Path (Split-Path -Parent $project) '.tmp/SkillReview'
[void][IO.Directory]::CreateDirectory($reviews)
$report = Join-Path $reviews ("SkillReview-" + [guid]::NewGuid() + ".json")
& $editor $project '-run=DreamSkill' '-Audit' "-Root=$folder" '-Strict' '-CheckAssets' '-Impact=ScoutTiming.dskl' '-References=*' "-Report=$report" @flags
if ($LASTEXITCODE -ne 0) { throw "Check the skill audit at $report" }
~~~

Add `-WriteLoadouts` to the loadout command only after reviewing the preview. When migrating a managed set, keep cases that span several sets within one loadout family or split them first. A transfer verifies all generated siblings and replays the included cases in the staging folder before exposing the copy. The audit never regenerates. Keep old reports as review evidence.

Each *.cases.json names sibling sets and an array of independently replayed cases. Steps use monotonic absolute Ms values. Commands, Tags and Grants are optional arrays. State names the expected state after the step. Edge checks a selected transition when present, including "None" to assert that no transition was chosen. Press actions before releasing them. Each step supplies its own tags. Runtime observations such as a perfect dodge must be supplied by the case.
