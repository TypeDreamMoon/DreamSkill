# DreamSkillTraining

This optional sibling plugin registers the **TrainingProject** backend used by the melee template. It accepts a Strike action with hit events, no cost and no skill cooldown. Damage, teams and targets still belong to the host. The training probe supplies a small example of each. The door uses the built-in Minimal backend and its own event binding.

## Run the two checks

1. From the DreamSkill root, run `./Tools/Install-DreamSkillAdapter.ps1 -Project <project.uproject> -Adapter DreamSkillTraining` in PowerShell 7. Enable the sibling plugin and rebuild the editor and game. GameplayAbilities can stay disabled.
2. Use **文件 → 从模板创建** to make a [Melee](../../Resources/Templates/Melee) set named `TrainingMelee` and a [Door](../../Resources/Templates/Door) set named `TrainingDoor`. Keep the original slots and actions. Preview assets are optional.
3. Run these commands with absolute project and set paths. Include `/Game/DreamTraining` in the project's cook directories when packaging. The checks load both assets by path.

~~~text
UnrealEditor-Cmd.exe <project.uproject> -run=DreamSkill -Build -Set=<path/TrainingMelee.dsks> -Out=/Game/DreamTraining -unattended
UnrealEditor-Cmd.exe <project.uproject> -run=DreamSkill -Build -Set=<path/TrainingDoor.dsks> -Out=/Game/DreamTraining -unattended
~~~

4. In a separate test process run the Development game with `/Engine/Maps/Entry -DreamSkillTrainingProbe -nullrhi -nosound -unattended -log`. The probe creates temporary actors on map load and exits automatically. It expects GAS disabled. Look for `DSKTRAIN PASS cooked=1 gas=0 melee=1 door=1` in the packaged game log. An uncooked `-game` run reports `cooked=0`.

[The probe](Source/DreamSkillTraining/Private/DreamSkillTrainingProbe.cpp) checks one 20-point hit at 160 ms and one Door.Unlocked event that rotates a box by 90 degrees and disables collision. It is excluded from Shipping. Use your project's own backend and effect implementations for production.
