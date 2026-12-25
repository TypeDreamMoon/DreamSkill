// Copyright DreamMoon. All Rights Reserved.

#include "DskGasFixture.h"
#include "DreamSkillAbilityMontage.h"
#include "DreamSkillBackendRegistry.h"
#include "DreamSkillComponent.h"
#include "DreamSkillGASBackend.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "UObject/StrongObjectPtr.h"

#if WITH_DEV_AUTOMATION_TESTS
namespace UE::DreamSkill::Tests::Gas
{
	static FDreamSkillDefinition& AddSkill(UDreamSkillSet& Set, FName Slot, FName Id, FName Entry, bool bInstant = false)
	{
		auto* Asset = NewObject<UDreamSkillAsset>(&Set);
		Set.Skills.Add(Slot, Asset);
		auto& Skill = Asset->Definition;
		Skill.SkillId = Id;
		Skill.Ability = TEXT("GA_DreamSkill");
		Skill.Entry = Entry;
		auto& Action = Skill.Actions.AddDefaulted_GetRef();
		Action.Id = Entry;
		Action.bInstant = bInstant;
		Action.DurationMs = bInstant ? 0 : 850;
		return Skill;
	}

	static bool IsActive(UAbilitySystemComponent& ASC, FGameplayAbilitySpecHandle Handle)
	{
		const auto* Spec = ASC.FindAbilitySpecFromHandle(Handle);
		return Spec && Spec->IsActive();
	}

	IMPLEMENT_COMPLEX_AUTOMATION_TEST(FDskGasHostTests, "DreamSkill.GAS",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	void FDskGasHostTests::GetTests(TArray<FString>& Names, TArray<FString>& Commands) const
	{
		for (const TCHAR* Case : { TEXT("Takeover"), TEXT("Exclusive"), TEXT("CommitRace"), TEXT("ExternalCancel"),
			TEXT("Registration"), TEXT("GrantOwnership"), TEXT("StopAndUnequip"), TEXT("Instant"), TEXT("TagRace"), TEXT("Elapsed") })
		{
			Names.Add(Case);
			Commands.Add(Case);
		}
	}

	bool FDskGasHostTests::RunTest(const FString& Case)
	{
		FDskGasFixture Fixture;
		if (!Fixture.Open(*this)) { return false; }
		if (Case == TEXT("Elapsed") && !Fixture.BeginPlay()) { return false; }
		auto& ASC = *Fixture.ASC;
		auto& Resources = *Fixture.Attributes;
		Resources.SetStamina(20.f);
		Resources.SetAmmo(1.f);
		TStrongObjectPtr<UDreamSkillSet> Set(NewObject<UDreamSkillSet>());
		Set->SetId = TEXT("TestHero");
		Set->Backend = TEXT("GAS");
		auto& Sword = AddSkill(*Set, TEXT("Sword"), TEXT("SwordCombo"), TEXT("A1"));
		if (Case == TEXT("Registration"))
		{
			auto* Host = NewObject<UDreamSkillComponent>(Fixture.Fighter);
			Host->RegisterComponent();
			FString Error;
			if (!FDreamSkillBackendRegistry::Equip(*Host, Set.Get(), Error)) { AddError(Error); return false; }
			const auto* Spec = ASC.FindAbilitySpecFromClass(UDreamSkillGameplayAbility::StaticClass());
			TestTrue(TEXT("Factory grants a native GAS ability"), Spec && Spec->Handle.IsValid());
			TestTrue(TEXT("Factory starts the equipped skill"), Host->Request(TEXT("Sword")).Committed());
			Host->Unequip();
			TestNull(TEXT("Unequip clears the grant"), ASC.FindAbilitySpecFromClass(UDreamSkillGameplayAbility::StaticClass()));
			return !HasAnyErrors();
		}
		Sword.Cost.Add(TEXT("Mana"), 5.f);
		auto& Second = Sword.Actions.AddDefaulted_GetRef();
		Second.Id = TEXT("A2");
		Second.DurationMs = 900;
		Second.Cost.Add(TEXT("Ammo"), 1.f);
		auto& Frost = AddSkill(*Set, TEXT("Frost"), TEXT("FrostSlash"), TEXT("Slash"));
		Frost.Cost.Add(TEXT("Stamina"), 20.f);
		Frost.Cost.Add(TEXT("Energy"), 10.f);
		Frost.CooldownMs = 6000;
		const auto Blocker = FGameplayTag::RequestGameplayTag(TEXT("DreamSkill.Ability.Exclusive"));
		if (Case == TEXT("TagRace")) { Frost.BlockedTagNames.Add(Blocker.GetTagName()); }
		AddSkill(*Set, TEXT("Pulse"), TEXT("Pulse"), TEXT("Burst"), true).Cost.Add(TEXT("Energy"), 3.f);

		auto* Backend = Fixture.MakeBackend();
		if (Case == TEXT("Exclusive"))
		{
			Backend->Abilities.Add(TEXT("GA_DreamSkill"), UDreamSkillExclusiveAbility::StaticClass());
		}
		auto* Host = NewObject<UDreamSkillComponent>(Fixture.Fighter);
		Host->RegisterComponent();
		FString Error;
		if (!Host->Equip(Set.Get(), Backend, Error)) { AddError(TEXT("Equip: ") + Error); return false; }
		ON_SCOPE_EXIT { Host->Unequip(); };
		const auto SwordSpec = Backend->FindSpec(TEXT("Sword"));
		const auto FrostSpec = Backend->FindSpec(TEXT("Frost"));
		const auto PulseSpec = Backend->FindSpec(TEXT("Pulse"));
		if (!TestTrue(TEXT("Equip grants independent GAS specs"), SwordSpec.IsValid() && FrostSpec.IsValid()
			&& PulseSpec.IsValid() && SwordSpec != FrostSpec)) { return false; }

		if (Case == TEXT("GrantOwnership"))
		{
			auto* Spec = ASC.FindAbilitySpecFromHandle(SwordSpec);
			auto* Instance = Spec ? Cast<UDreamSkillGameplayAbility>(Spec->GetPrimaryInstance()) : nullptr;
			if (!TestTrue(TEXT("Standalone keeps the previous grant source"),
				Instance && Instance->GetDreamSkillBackend() == Backend && Spec->SourceObject.Get() == Backend)) { return false; }
			Spec->SourceObject = Fixture.Fighter;
			TestTrue(TEXT("Foreign spec source invalidates the grant"), !Instance->GetDreamSkillBackend() &&
				!Host->Request(TEXT("Sword")).Committed() && Resources.GetMana() == 100.f);
			Spec->SourceObject = Backend;
			TestTrue(TEXT("Restored source recovers this grant"), Instance->GetDreamSkillBackend() == Backend &&
				Host->Request(TEXT("Sword")).Committed() && Resources.GetMana() == 95.f);
			TStrongObjectPtr<UDreamSkillGameplayAbility> Kept(Instance);
			Host->Unequip();
			TestNull(TEXT("Retained instance cannot resolve a retired grant"), Kept->GetDreamSkillBackend());
			TestNull(TEXT("Old spec is gone"), ASC.FindAbilitySpecFromHandle(SwordSpec));
			return !HasAnyErrors();
		}

		int32 Commits = 0;
		int32 SwordEnds = 0;
		int32 Starts = 0;
		int32 Finishes = 0;
		bool bSwordCancelled = false;
		bool bDrained = false;
		bool bSwordAliveAtFrostCommit = false;
		const FDelegateHandle Activated = ASC.AbilityActivatedCallbacks.AddLambda([&](UGameplayAbility* Ability)
		{
			// GAS issues the activation callback from PreActivate, before CommitAbility checks the cost again.
			if (Case == TEXT("TagRace") && Ability->GetCurrentAbilitySpecHandle() == FrostSpec)
			{
				ASC.AddLooseGameplayTag(Blocker);
			}
			if (Case == TEXT("CommitRace") && !bDrained && Ability->GetCurrentAbilitySpecHandle() == FrostSpec)
			{
				bDrained = true;
				Resources.SetStamina(0.f);
			}
		});
		const FDelegateHandle Committed = ASC.AbilityCommittedCallbacks.AddLambda([&](UGameplayAbility* Ability)
		{
			++Commits;
			if (Ability->GetCurrentAbilitySpecHandle() == FrostSpec)
			{
				bSwordAliveAtFrostCommit = IsActive(ASC, SwordSpec);
			}
		});
		const FDelegateHandle Ended = ASC.OnAbilityEnded.AddLambda([&](const FAbilityEndedData& Data)
		{
			if (Data.AbilitySpecHandle == SwordSpec)
			{
				++SwordEnds;
				bSwordCancelled = Data.bWasCancelled;
			}
		});
		const FDelegateHandle Started = Host->OnStarted.AddLambda([&](FDreamSkillActionHandle) { ++Starts; });
		const FDelegateHandle Finished = Host->OnFinished.AddLambda([&](FDreamSkillActionHandle) { ++Finishes; });
		ON_SCOPE_EXIT
		{
			Host->OnFinished.Remove(Finished);
			Host->OnStarted.Remove(Started);
			ASC.OnAbilityEnded.Remove(Ended);
			ASC.AbilityCommittedCallbacks.Remove(Committed);
			ASC.AbilityActivatedCallbacks.Remove(Activated);
		};

		if (Case == TEXT("Instant"))
		{
			const auto Reply = Host->Request(TEXT("Pulse"));
			TestTrue(TEXT("Synchronous finish still reports a commit"), Reply.Result == EDreamSkillResult::CommittedFinished);
			TestTrue(TEXT("No live instant spec or foreground action"), !IsActive(ASC, PulseSpec) && !Host->IsActiveSkill());
			TestEqual(TEXT("Exactly one gameplay commit"), Commits, 1);
			TestEqual(TEXT("Instant resource paid once"), Resources.GetEnergy(), 97.f);
			return !HasAnyErrors();
		}

		if (!TestTrue(TEXT("Sword starts"), Host->Request(TEXT("Sword")).Result == EDreamSkillResult::CommittedRunning)) { return false; }
		const auto First = Host->Current();
		TestTrue(TEXT("Sword owns A1"), IsActive(ASC, SwordSpec) && Host->ActiveSlot() == TEXT("Sword") && First.ActionId == TEXT("A1"));
		TestTrue(TEXT("Initial skill cost and commit"), Commits == 1 && Resources.GetMana() == 95.f);
		TestEqual(TEXT("One start"), Starts, 1);

		if (Case == TEXT("Takeover"))
		{
			const auto* Bridge = IDreamSkillAbilityMontage::Find();
			UAbilitySystemComponent* Owner = nullptr;
			UGameplayAbility* Ability = nullptr;
			TestTrue(TEXT("Montage bridge resolves the active spec on this ASC"),
				Bridge && Bridge->Resolve(*Backend, Fixture.Fighter, TEXT("Sword"), Owner, Ability) &&
				Owner == &ASC && Ability && Ability->GetCurrentAbilitySpecHandle() == SwordSpec);
			TestTrue(TEXT("Montage bridge rejects an inactive grant"),
				Bridge && !Bridge->Resolve(*Backend, Fixture.Fighter, TEXT("Frost"), Owner, Ability));
		}
		if (Case == TEXT("Takeover") || Case == TEXT("CommitRace"))
		{
			TestTrue(TEXT("Side-effect-free eligibility"), Host->Query(TEXT("Frost")).IsNone() && Resources.GetStamina() == 20.f
				&& Resources.GetEnergy() == 100.f && Host->Current() == First && Commits == 1);
			if (Case == TEXT("CommitRace"))
			{
				const auto Rejected = Host->Request(TEXT("Frost"));
				TestTrue(TEXT("Resource drained between activation and commit"), bDrained && Rejected.Result == EDreamSkillResult::RejectedAlive);
				TestTrue(TEXT("No partial payment or commit"), Commits == 1 && Resources.GetStamina() == 0.f && Resources.GetEnergy() == 100.f);
				TestTrue(TEXT("Original A1 still active"), Host->Current() == First && IsActive(ASC, SwordSpec) && !IsActive(ASC, FrostSpec));
				TestTrue(TEXT("No handoff notification on rejection"), Starts == 1 && Finishes == 0 && SwordEnds == 0);
				Resources.SetStamina(20.f);
				TestEqual(TEXT("No cooldown effect after rejection"), Backend->Costs.Remaining(ASC, TEXT("FrostSlash")), 0.f);
				TestTrue(TEXT("No cooldown from a failed commit"), Host->Query(TEXT("Frost")).IsNone());
			}
			TestTrue(TEXT("Frost takes over"), Host->Request(TEXT("Frost")).Result == EDreamSkillResult::CommittedRunning);
			TestTrue(TEXT("Commit precedes cancellation"), bSwordAliveAtFrostCommit && SwordEnds == 1 && bSwordCancelled);
			TestTrue(TEXT("Only Frost remains"), !IsActive(ASC, SwordSpec) && IsActive(ASC, FrostSpec) && Host->ActiveSlot() == TEXT("Frost"));
			TestTrue(TEXT("Charge both resources once"), Commits == 2 && Resources.GetStamina() == 0.f && Resources.GetEnergy() == 90.f);
			TestFalse(TEXT("Stale stop cannot end the new skill"), Host->Stop(First));
			TestTrue(TEXT("End Frost"), Host->Stop(Host->Current(), false));
			Resources.SetStamina(20.f);
			TestEqual(TEXT("Six-second effect on the ASC"), Backend->Costs.Remaining(ASC, TEXT("FrostSlash")), 6.f, 0.01f);
			TestFalse(TEXT("Real commit starts cooldown"), Host->Query(TEXT("Frost")).IsNone());
		}
		else if (Case == TEXT("TagRace"))
		{
			TestTrue(TEXT("Query before control effect"), Host->Query(TEXT("Frost")).IsNone());
			const auto Reply = Host->Request(TEXT("Frost"));
			TestTrue(TEXT("Tag arriving before payment keeps prior cast"), Reply.Result == EDreamSkillResult::RejectedAlive
				&& Reply.Reason == TEXT("Blocked") && Host->Current() == First && Commits == 1 && Resources.GetStamina() == 20.f
				&& Resources.GetEnergy() == 100.f && Backend->Costs.Remaining(ASC, TEXT("FrostSlash")) == 0.f);
			ASC.RemoveLooseGameplayTag(Blocker);
		}
		else if (Case == TEXT("Elapsed"))
		{
			int32 Elapsed = 0;
			Host->OnElapsed.AddLambda([&](FDreamSkillActionHandle H)
			{
				if (++Elapsed == 1) { TestTrue(TEXT("Transition at natural end"), Host->EnterAction(H, TEXT("A2")).Committed()); }
			});
			for (int32 Frame = 0; Frame < 9; ++Frame) { Fixture.Tick(0.1f); }
			TestTrue(TEXT("Old expiry cannot cancel A2"), Elapsed == 1 && Host->Current().Generation == 2
				&& Host->ActiveSlot() == TEXT("Sword") && Commits == 1 && IsActive(ASC, SwordSpec));
			TestEqual(TEXT("A2 consumes the one available charge"), Resources.GetAmmo(), 0.f);
			for (int32 Frame = 0; Frame < 12; ++Frame) { Fixture.Tick(0.1f); }
			TestTrue(TEXT("Second action ends naturally once"), Elapsed == 2 && !Host->IsActiveSkill() && !Host->IsRecovering()
				&& Starts == 1 && Finishes == 1 && !bSwordCancelled && SwordEnds == 1 && !IsActive(ASC, SwordSpec));
			Host->OnElapsed.Clear();
		}
		else if (Case == TEXT("Exclusive"))
		{
			TestTrue(TEXT("Exclusive tag blocks live takeover"), Host->Request(TEXT("Frost")).Result == EDreamSkillResult::RejectedAlive);
			TestTrue(TEXT("No charge or cancel"), Host->Current() == First && Commits == 1 && SwordEnds == 0 && Resources.GetStamina() == 20.f);
			TestTrue(TEXT("Internal phase keeps the current ability"), Host->EnterAction(First, TEXT("A2")).Committed());
			const auto Next = Host->Current();
			TestTrue(TEXT("Same execution, new generation"), Next.ExecutionId == First.ExecutionId && Next.Generation > First.Generation);
			TestTrue(TEXT("Pay only the phase cost"), Resources.GetMana() == 95.f && Resources.GetAmmo() == 0.f && Commits == 1 && IsActive(ASC, SwordSpec));
			TestFalse(TEXT("Reject a duplicate phase request"), Host->EnterAction(First, TEXT("A2")).Committed());
			TestTrue(TEXT("End Sword"), Host->Stop(Next, false));
			TestTrue(TEXT("GAS block lifted when Sword exits"), Host->Request(TEXT("Frost")).Committed());
		}
		else if (Case == TEXT("ExternalCancel"))
		{
			ASC.CancelAbilityHandle(SwordSpec);
			TestTrue(TEXT("GAS cancellation reaches recovery"), !Host->IsActiveSkill() && Host->IsRecovering() && !IsActive(ASC, SwordSpec));
			TestTrue(TEXT("One cancelled exit"), SwordEnds == 1 && bSwordCancelled && Finishes == 1);
			TestFalse(TEXT("Stale stop rejected"), Host->Stop(First));
			TestTrue(TEXT("Explicit recovery"), Host->Recover() && !Host->IsRecovering());
			TestTrue(TEXT("Same slot can start a new execution"), Host->Request(TEXT("Sword")).Committed() && Host->Current().ExecutionId != First.ExecutionId);
			TestFalse(TEXT("Old callback cannot cancel replay"), Host->Stop(First));
		}
		else if (Case == TEXT("StopAndUnequip"))
		{
			TestTrue(TEXT("Natural stop"), Host->Stop(First, false));
			TestFalse(TEXT("Duplicate stop"), Host->Stop(First));
			TestTrue(TEXT("Single normal exit"), SwordEnds == 1 && !bSwordCancelled && Finishes == 1);
			TestTrue(TEXT("Restart before unequip"), Host->Request(TEXT("Sword")).Committed());
			const FGameplayAbilitySpecHandle Foreign = ASC.GiveAbility(FGameplayAbilitySpec(UDreamSkillExclusiveAbility::StaticClass(), 1));
			Host->Unequip();
			Host->Unequip();
			TestTrue(TEXT("Unequip cancels once"), SwordEnds == 2 && bSwordCancelled && !Host->IsActiveSkill());
			TestTrue(TEXT("Remove owned specs only"), !ASC.FindAbilitySpecFromHandle(SwordSpec) && !ASC.FindAbilitySpecFromHandle(FrostSpec)
				&& !ASC.FindAbilitySpecFromHandle(PulseSpec) && ASC.FindAbilitySpecFromHandle(Foreign));
			ASC.ClearAbility(Foreign);
			TestFalse(TEXT("Cannot request an unequipped skill"), Host->Request(TEXT("Sword")).Committed());
		}
		else { AddError(TEXT("Unexpected scenario.")); }
		return !HasAnyErrors();
	}
}
#endif
