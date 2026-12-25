// Copyright DreamMoon. All Rights Reserved.

#include "DskStarfallEffects.h"
#include "DskTestExamples.h"
#include "DskStarfallSound.h"
#include "DreamSkillPresentationComponent.h"
#include "Materials/Material.h"
#include "NiagaraSystem.h"
#if WITH_EDITOR
#include "AssetCompilingManager.h"
#endif

#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS && DSK_WITH_STAGE
#include "DskPublish.h"
#include "Misc/Paths.h"

namespace UE::DreamSkill::Tests::Starfall
{
	UDreamSkillSet* LoadWireSet(FString& Error)
	{
		Compiler::FCompiledSet Compiled;
		TArray<Compiler::FIssue> Issues;
		UDreamSkillSet* Set = nullptr;
		const FString Path = UE::DreamSkill::Tests::ExampleRoot() / TEXT("Starfall/Starfall.dsks");
		if (!Compiler::CompileSet(Path, Compiled, Issues) || !Compiler::PublishSet(Compiled, TEXT("/Game/DskStarfallProbe"), false, Set, Issues))
		{
			Error = Issues.IsEmpty() ? TEXT("Starfall publication failed.") : Issues[0].File + TEXT(" ") + Issues[0].Diagnostic.Message;
			return nullptr;
		}
		return Set;
	}
}
#endif

bool UE::DreamSkill::Tests::Starfall::BindEffects(UDreamSkillPresentationComponent& Show, FString& Error)
{
	// Only the opt-in integration test requires the generated DreamSource packages.
	auto* Mantle = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/DreamSkill48/M_StarMantle.M_StarMantle"));
	auto* Stars = LoadObject<UNiagaraSystem>(nullptr, TEXT("/Game/DreamSkill48/NS_StarBurst.NS_StarBurst"));
	auto* Trail = LoadObject<UNiagaraSystem>(nullptr, TEXT("/Niagara/DefaultAssets/Templates/Systems/AttributeReaderTrails.AttributeReaderTrails"));
	if (!Mantle || !Stars || !Trail || !Mantle->CheckMaterialUsage(MATUSAGE_SkeletalMesh))
	{
		Error = TEXT("Generate M_StarMantle and NS_StarBurst in /Game/DreamSkill48 and install Niagara templates.");
		return false;
	}
	Show.Assets.Add(TEXT("StarMantle"), Mantle);
	Show.Assets.Add(TEXT("StarBurst"), Stars);
	Show.Assets.Add(TEXT("BladeTrail"), Trail);
	BindSound(Show);
#if WITH_EDITOR
	FAssetCompilingManager::Get().FinishAllCompilation();
	Mantle->GetMaterial()->EnsureIsComplete();
#endif
	return true;
}
