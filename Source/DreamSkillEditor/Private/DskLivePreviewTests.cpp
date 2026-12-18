// Copyright DreamMoon. All Rights Reserved.

#include "DskLivePreview.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AbilitySystemComponent.h"
#include "DreamSkillComponent.h"
#include "DreamSkillGASBackend.h"
#include "DskPublish.h"
#include "SDskRoles.h"
#include "Editor.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Tests/AutomationEditorCommon.h"

namespace UE::DreamSkill::Editor::Tests
{
	// Opt-in only. Never take over a running session.
	class FTestInPIE final : public IAutomationLatentCommand
	{
	public:
		explicit FTestInPIE(FAutomationTestBase* In) : Test(In) {}
		virtual bool Update() override
		{
			UWorld* World = GEditor->PlayWorld;
			if (!World || !World->HasBegunPlay())
			{
				if (FPlatformTime::Seconds() < Until) { return false; }
				Test->AddError(TEXT("Editor did not start a playable world."));
				return true;
			}
			FString Error;
			using namespace UE::DreamSkill::Compiler;
			TArray<FIssue> Issues;
			FCompiledSet Draft;
			const FString Entry = FPaths::ProjectDir() / TEXT("DreamSkillPreview/Runner.dsks");
			auto Compile = [&](int32 Length)
			{
				return CompileDraft(Entry, [&](const FString& Path, FString& Text)
				{
					Text = Path.EndsWith(TEXT(".dsks"))
						? TEXT("SkillSet Runner {\nBackend = GAS\nSkills { Sword = Slash }\n}")
						: FString::Printf(TEXT("Skill Slash {\nEntry = A1\nAbility = GA_DreamSkill\nAction A1 { Duration = %dms\n")
							TEXT("Roles { Hero = Object(Self, Access = Write) }\n}\n}"), Length);
					return true;
				}, Draft, Issues);
			};
			UDreamSkillSet* Set = nullptr;
			if (!Compile(850) || !PublishSet(Draft, TEXT("/Game/DreamSkillPreview"), false, Set, Issues))
			{
				Test->AddError(Issues.IsEmpty() ? FString(TEXT("Publish failed")) : Issues[0].Diagnostic.Message);
				return true;
			}
			auto* Actor = World->SpawnActor<AActor>();
			if (!Test->TestNotNull(TEXT("PIE actor"), Actor)) { return true; }
			ON_SCOPE_EXIT { Actor->Destroy(); };
			auto* ASC = NewObject<UAbilitySystemComponent>(Actor);
			ASC->RegisterComponent();
			ASC->InitAbilityActorInfo(Actor, Actor);
			auto* Host = NewObject<UDreamSkillComponent>(Actor);
			Host->RegisterComponent();
			if (!Host->Equip(Set, NewObject<UDreamSkillGASBackend>(Actor), Error)) { Test->AddError(Error); return true; }
			ON_SCOPE_EXIT { Host->Unequip(); };
			if (!Test->TestTrue(TEXT("Bind shared role leases"), Host->BindRoles({}, MakeShared<FDreamSkillLeaseTable>()))) { return true; }
			if (!Test->TestTrue(TEXT("Start original skill"), Host->Request(TEXT("Sword")).Committed())) { return true; }
			const auto Prior = Host->Current();
			const auto Inspector = SNew(SDskRoles);
			Inspector->Configure(Draft, nullptr, NAME_None);
			Test->TestTrue(TEXT("PIE actor, owner and counts are visible without an editor action selection"),
				Inspector->Hosts.Num() == 1 && Inspector->Hosts[0].Session.Handle == Prior
				&& Inspector->Hosts[0].Session.Owners.FindRef(TEXT("Hero")) == Actor->GetName()
				&& Inspector->Hosts[0].Session.Sources.FindRef(TEXT("Hero")) == Actor->GetName()
				&& Inspector->Hosts[0].Session.Counts.FindRef(TEXT("Hero")) == 1);
			if (!Compile(1000) || !ApplyToPIE(Draft, Error)) { Test->AddError(TEXT("PIE apply: ") + Error); return true; }
			Test->AddInfo(Error);
			Test->TestTrue(TEXT("Keep current cast"), Host->HasQueuedRevision() && Host->Current() == Prior && !Host->AdvanceTo(Prior, 950));
			Test->TestTrue(TEXT("Commit at next cast"), Host->Stop(Prior, false) && Host->Request(TEXT("Sword")).Committed()
				&& Host->Revision() == Prior.Version + 1 && Host->AdvanceTo(Host->Current(), 950) && !Host->Stop(Prior));
			Inspector->Poll();
			Test->TestTrue(TEXT("Clock follows the new execution, independently of the editor draft"),
				Inspector->Hosts.Num() == 1 && Inspector->Hosts[0].Session.Handle == Host->Current()
				&& !Inspector->Hosts[0].bSameRevision && Inspector->Clock(0, TEXT("Action")) == TEXT("950 ms"));
			Host->Stop(Host->Current(), false);
			Inspector->Poll();
			Test->TestTrue(TEXT("Idle clears previous owner and clocks"), Inspector->Matching == 1 && Inspector->Hosts.IsEmpty()
				&& Inspector->Clock(0, TEXT("Action")) == TEXT("—"));
			return true;
		}
	private:
		FAutomationTestBase* Test;
		double Until = FPlatformTime::Seconds() + 30;
	};

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkillLiveTest, "DreamSkillPIE.ApplyRevision",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FSkillLiveTest::RunTest(const FString& Parameters)
	{
		if (!GEditor || GEditor->PlayWorld || !FParse::Param(FCommandLine::Get(), TEXT("DreamSkillPIE")))
		{
			AddInfo(TEXT("Opt in using -DreamSkillPIE in an idle test editor."));
			return true;
		}
		ADD_LATENT_AUTOMATION_COMMAND(FStartPIECommand(false));
		ADD_LATENT_AUTOMATION_COMMAND(FTestInPIE(this));
		ADD_LATENT_AUTOMATION_COMMAND(FEndPlayMapCommand());
		return true;
	}
}
#endif
