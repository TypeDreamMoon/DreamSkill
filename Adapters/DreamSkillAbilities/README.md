# DreamSkillAbilities

This optional sibling plugin provides DreamSkillGAS, the ability-owned montage bridge and the GAS-specific automation module. Copy this directory, including Config, to the project's Plugins/DreamSkillAbilities. Keep the core under Plugins/DreamSkill. Enable both plugins and GameplayAbilities and rebuild the targets that use them.

## Grant identity

For a granted ability instance, use `UDreamSkillGameplayAbility::GetDreamSkillBackend()` to resolve its server-side backend. The weak link is scoped to the grant and cleared on removal. The getter returns null on a client. A networked spec leaves `SourceObject` empty so it cannot serialize this transient backend. Standalone grants retain their previous local source object. Custom abilities that accessed the backend through GAS's source object should switch to this getter for networked play. Install the matching adapter and rebuild all peers together.

## Migrating a project

1. Keep dependencies on the DreamSkillGAS module for code using its public headers. Add DreamSkillAbilities to the Plugins array of any consuming .uplugin. The runtime class names under /Script/DreamSkillGAS are unchanged.
2. Keep the project's existing UAbilitySystemComponent and attribute setup. A manually configured UDreamSkillGASBackend can still be supplied to Host.Equip. FDreamSkillBackendRegistry::Equip resolves an explicit Backend = GAS to the default adapter. Configure project-specific mappings before use when the default backend cannot meet them.
3. Development-only tests with GAS moved to DreamSkillGASTests. Their launch paths now include /Script/DreamSkillGASTests.DskSpaceRenderMode and /Script/DreamSkillGASTests.DskStarfallWireMode. The [redirects](Config/DefaultDreamSkillAbilities.ini) describe the fixture changes. Use the new paths in test scripts.
4. To remove GAS, migrate project assets, source imports and selected backends first. Disable this adapter. The base module offers Minimal and project-supplied factories, and refuses to silently substitute them for GAS. Other engine or project plugins can independently require GameplayAbilities.

The [core installation guide](../../README.md) includes the optional PowerShell installer. The [project backend and track example](../../Examples/Tracks/README.md) works with or without the GAS adapter.
