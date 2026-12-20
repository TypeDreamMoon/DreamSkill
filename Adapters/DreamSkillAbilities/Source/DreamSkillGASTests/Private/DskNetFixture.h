// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "DreamSkillDefinition.h"

/** Same small in-memory contract on the producer and each receiving proxy. */
inline UDreamSkillSet* MakeDskNetSet(UObject* Outer)
{
	auto* Set = NewObject<UDreamSkillSet>(Outer);
	Set->SetId = TEXT("NetFixture");
	Set->Fingerprint = TEXT("51d12e7c11784de99b99eb04ad69b349");
	Set->Backend = TEXT("GAS");
	Set->InputBufferMs = 180;
	Set->Inputs.Add(TEXT("IA_Light"), TEXT("Input.Light"));
	auto* Asset = NewObject<UDreamSkillAsset>(Set);
	Set->Skills.Add(TEXT("Sword"), Asset);
	auto& Skill = Asset->Definition;
	Skill.SkillId = TEXT("NetSword");
	Skill.Entry = TEXT("A1");
	Skill.Ability = TEXT("GA_DreamSkill");
	Skill.Cost.Add(TEXT("Mana"), 5.f);
	for (FName Name : {FName(TEXT("A1")), FName(TEXT("A2"))})
	{
		auto& Action = Skill.Actions.AddDefaulted_GetRef();
		Action.Id = Name;
		Action.StableId = FGuid::NewDeterministicGuid(Name.ToString());
		Action.DurationMs = 850;
	}
	auto Route = [&](FName From, FName Id, FName Trigger, FName Target)
	{
		auto& Row = Set->Routes.AddDefaulted_GetRef();
		Row.From = From;
		Row.StableId = FGuid::NewDeterministicGuid(Id.ToString());
		Row.Edge.Id = Id;
		Row.Edge.Trigger = Trigger;
		Row.Edge.Target = Target;
		Row.Edge.SourceFile = TEXT("NetFixture.dtr");
		Row.Edge.SourceLine = Set->Routes.Num();
	};
	Route(TEXT("Idle"), TEXT("Light"), TEXT("Input.Light"), TEXT("Sword.A1"));
	Route(TEXT("Sword.A1"), TEXT("Release"), TEXT("Input.Light.Released"), TEXT("Sword.A2"));
	Route(TEXT("Sword.A1"), TEXT("Death"), TEXT("Combat.Death"), TEXT("Dead"));
	Route(TEXT("Sword.A2"), TEXT("Finish"), TEXT("Completed"), TEXT("End"));
	return Set;
}
