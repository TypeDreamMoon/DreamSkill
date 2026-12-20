# Skill templates

Open **文件 → 从模板创建** in DreamSkill Workspace. Search by title, tags or IDs, filter by category and review the generated sources before creating a set. Choose an absolute parent directory. The wizard creates a new subfolder named after your set and will refuse an existing destination.

| Template | Try it | Game integration |
|---|---|---|
| [近战挥击](Melee) | Strike checks a 180 cm sphere at 160–240 ms | Supply a project combat binding for GE_Damage. [DreamSkillTraining](../../Adapters/DreamSkillTraining/README.md) demonstrates one hit. |
| [定向飞弹](Projectile) | Fire at 160 ms | Provide the projectile and damage mappings. |
| [两段步法](Combo) | Replay IA_Step at 0 and 120 ms | The second press is buffered until 200 ms. |
| [机关开门](Door) | Request Unlock | Bind the Minimal event Door.Unlocked to the mechanism. |
| [受击护盾](Shield) | Dispatch Combat.Damaged | Bind Shield to the project effect implementation. |
| [角色敬礼](Motion) | Bind an animation to AS_Salute | Supply a compatible skeleton, animation and runtime driver. |

Preview resources are optional. The mannequin shortcut needs installed UE template content and the editor's animation dependencies, including AnimationData for the sample attack. It provides a sample pose for visual inspection. It does not choose production art or register runtime effects.

## Add a project template

Copy a template folder into `<Project>/DreamSource/SkillTemplates/<Folder>/`. Give it a unique `Id`. Discovery reads one folder level. IDs are compared without regard to case. Use [Door/Template.json](Door/Template.json) as a complete manifest.

- Keep `Version` at 1. Fill in `Title`, `Description`, `Category` and a string array of `Tags`. List required plugin names in `Requires` or use an empty array. Missing plugins are shown before creation.
- Match `SetId` and `SkillId` to the two distinct declarations and filenames, for example `DoorSet.dsks` and `OpenDoor.dsk`. Use identifiers up to 64 characters. The wizard renames the primary pair and checks the compiled result.
- Keep all referenced source files in that directory. Use .dsks, .dsk, .dskl, .dtr or .dstage. Legacy .stage files are also accepted. Linked folders and paths that escape the directory are rejected.

Use **文件 → 迁移副本** to export the current validated draft to a fresh folder. Opening the copied set in a second project checks it against that project's plugins. Transfer includes reachable sources and the saved template preview references. Install plugins and migrate UE assets separately, keeping their object paths. Recheck **工具 → 诊断中心** and the runtime bindings before publishing.
