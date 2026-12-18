// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillCompiler.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include <limits>

namespace UE::DreamSkill::Tests::EffectsCompiler
{
	using namespace Compiler;

	static const FString ViewBlock = TEXT("View {\nMode = World\nEnter = @Rise\nReturn = 1500ms\nRecover = 1900ms\n}\n");
	static const FString Scene = TEXT("Space {\nMode = Hybrid\nScene = Arena\nRole = Self\nEnter = @Rise\nReturn = 1500ms\n}\n")
		TEXT("CameraRig {\nAnchor = Self\nKeys {\nFirst {\nTime = 0ms\nPosition = (0cm, 500cm, 100cm)\n}\n")
		TEXT("Last {\nTime = 1900ms\nPosition = (0cm, 400cm, 100cm)\n}\n}\n}\n");
	static const FString Halo = TEXT("Halo {\nKind = Niagara\nAsset = SparkRing\nSocket = hand_r\nStart = @Rise-1f\nEnd = @Rise+600ms\n")
		TEXT("FadeIn = 5f\nFadeOut = 0.2s\nStrength = 2\nRate = 1.5\nOffset = (-1cm, 0cm, 5cm)\nBudget = false\n}\n");
	static const FString Tint = TEXT("Tint {\nKind = Material\nLayer = Realm\nParameter = Glow\nStart = @Rise\nEnd = 1s\n}\n");
	static const FString Flash = TEXT("Flash {\nOffset = (0.1, -0.2, 0)\nKind = Screen\nParameter = Radial\nRadius = 0.3\nStart = 1s\nEnd = 1900ms\n}\n");

	static FString Fixture(const FString& Body, const FString& Viewer = ViewBlock)
	{
		return FString(TEXT("Skill Nova {\nEntry = Cast\nAction Cast {\nDuration = 2s\nEffects {\n")) + Body + TEXT("}\n")
			+ Viewer + TEXT("Markers { Rise = 400ms }\nFrameRate = 50\n}\n}");
	}

	static bool Compile(const FString& Source, FCompiledSet& Set, TArray<FIssue>& Issues)
	{
		return CompileDraft(FPaths::ProjectDir() / TEXT(".tmp/EffectsCompiler/Show.dsks"), [&](const FString& Path, FString& Text)
		{
			if (Path.EndsWith(TEXT("/Show.dsks"))) { Text = TEXT("SkillSet Show { Skills { Ultimate = Nova } }"); return true; }
			if (Path.EndsWith(TEXT("/Nova.dsk"))) { Text = Source; return true; }
			return false;
		}, Set, Issues);
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEffectsContract, "DreamSkill.Compiler.Effects.Contract",
		EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

	bool FEffectsContract::RunTest(const FString& Parameters)
	{
		const FString Body = Halo + Tint + Flash
			+ TEXT("Rim {\nKind = Light\nLayer = Battlefield\nStrength = 1000000\nRadius = 350cm\nColor = (1, 0.2, 0.4)\nStart = @Start\nEnd = 50%\n}\n")
			TEXT("Chime {\nKind = Sound\nAsset = Bell\nRole = None\nStart = 1s\nEnd = 1.1s\n}\n")
			TEXT("Score {\nKind = Music\nAsset = Song\nStart = @Start\nEnd = @End-100ms\n}\n");
		FCompiledSet Set;
		TArray<FIssue> Issues;
		if (!Compile(Fixture(Body, Scene + ViewBlock), Set, Issues))
		{
			AddError(Issues.Num() ? Issues[0].Diagnostic.Message : TEXT("Could not compile viewer effects."));
			return false;
		}
		const auto& Skill = Set.Slots.FindChecked(TEXT("Ultimate"));
		const auto& Action = Skill.Actions[0];
		const auto& FX = Action.Effects;
		if (!TestEqual(TEXT("Six effects"), FX.Num(), 6)) { return false; }
		using EKind = EDreamSkillEffectKind;
		using ELayer = EDreamSkillEffectLayer;
		TestTrue(TEXT("FX do not generate gameplay events"), Action.HitEvents.IsEmpty() && Action.Clips.IsEmpty() && Action.Handlers.IsEmpty());
		TestTrue(TEXT("Asset and socket bindings without filename prefixes"), Set.DeferredBindings.Contains(TEXT("SparkRing"))
			&& Set.DeferredBindings.Contains(TEXT("hand_r")) && Set.DeferredBindings.Contains(TEXT("Song")));
		const auto& Ring = FX[0];
		TestTrue(TEXT("Default scope and custom particle settings"), Ring.Id == TEXT("Halo") && Ring.Kind == EKind::Niagara
			&& Ring.Layer == ELayer::Both && Ring.Role == TEXT("Self") && Ring.Socket == TEXT("hand_r") && Ring.Asset == TEXT("SparkRing")
			&& Ring.Rate == 1.5f && Ring.Offset == FVector(-1., 0., 5.) && !Ring.bBudget && Ring.Strength == 2.f);
		TestTrue(TEXT("Forward marker, frames and fades"), Ring.StartMs == 380 && Ring.EndMs == 1000 && Ring.FadeInMs == 100 && Ring.FadeOutMs == 200);
		TestTrue(TEXT("Half-open envelope excludes strength"), Ring.Weight(379) == 0.f && Ring.Weight(380) == 0.f && Ring.Weight(430) == 0.5f
			&& Ring.Weight(480) == 1.f && Ring.Weight(800) == 1.f && Ring.Weight(900) == 0.5f && Ring.Weight(1000) == 0.f);
		TestTrue(TEXT("Material on proxy without replacement asset"), FX[1].Kind == EKind::Material && FX[1].Layer == ELayer::Realm
			&& FX[1].Asset.IsNone() && FX[1].Parameter == TEXT("Glow") && FX[1].bBudget);
		TestTrue(TEXT("Screen offset before Kind"), FX[2].Kind == EKind::Screen && FX[2].Parameter == TEXT("Radial")
			&& FX[2].Offset.Equals(FVector(0.1, -0.2, 0.)) && FX[2].Radius == 0.3f);
		TestTrue(TEXT("Bright local light without fades"), FX[3].Kind == EKind::Light && FX[3].Layer == ELayer::Battlefield
			&& FX[3].Strength == 1000000.f && FX[3].Radius == 350.f && FX[3].Color == FLinearColor(1.f, 0.2f, 0.4f)
			&& FX[3].Weight(0) == 1.f && FX[3].Weight(999) == 1.f && FX[3].Weight(1000) == 0.f);
		TestTrue(TEXT("Audio can omit roles"), FX[4].Kind == EKind::Sound && FX[4].Role.IsNone() && FX[5].Kind == EKind::Music
			&& FX[5].Asset == TEXT("Song") && FX[5].EndMs == Action.View.RecoverMs);
		auto Reject = [&](const TCHAR* Label, auto Change)
		{
			auto Snapshot = Skill;
			Change(Snapshot.Actions[0].Effects);
			FString Error;
			TestTrue(Label, !Snapshot.Validate(Error) && Error.Contains(TEXT("Effects.")));
		};
		Reject(TEXT("Duplicate asset IDs"), [](auto& A) { A[1].Id = A[0].Id; });
		Reject(TEXT("Unknown kind"), [](auto& A) { A[0].Kind = static_cast<EKind>(255); });
		Reject(TEXT("Unknown layer"), [](auto& A) { A[0].Layer = static_cast<ELayer>(255); });
		Reject(TEXT("Invalid asset key"), [](auto& A) { A[0].Asset = TEXT("/Game/FX.Ring"); });
		Reject(TEXT("Nonfinite strength"), [](auto& A) { A[3].Strength = std::numeric_limits<float>::quiet_NaN(); });
		Reject(TEXT("No shared material mutation"), [](auto& A) { A[1].Layer = ELayer::Both; });
		Reject(TEXT("Fades cannot overflow"), [](auto& A) { A[0].FadeOutMs = MAX_int32; });
		for (const TCHAR* Parameter : { TEXT("Point"), TEXT("Spot"), TEXT("Rim"), TEXT("Environment") })
		{
			auto Light = FX[3];
			Light.Parameter = FName(Parameter);
			Light.Layer = ELayer::Realm;
			FString Error;
			TestTrue(TEXT("Light may start before the realm is visible"), Light.Validate(Action, Error));
		}
		if (!TestTrue(TEXT("Both works without Space"), Compile(Fixture(Halo + Flash.Replace(TEXT("Parameter = Radial"), TEXT(""))), Set, Issues))) { return false; }
		const auto& Local = Set.Slots.FindChecked(TEXT("Ultimate")).Actions[0];
		TestTrue(TEXT("Default screen parameter"), !Local.Space.bEnabled && Local.Effects.Num() == 2 && Local.Effects[1].Parameter == TEXT("Impact"));
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEffectsDiagnostics, "DreamSkill.Compiler.Effects.Diagnostics",
		EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

	bool FEffectsDiagnostics::RunTest(const FString& Parameters)
	{
		FCompiledSet Set;
		Set.SetId = TEXT("Previous");
		TArray<FIssue> Issues;
		auto Reject = [&](const FString& Source, const TCHAR* Site, const TCHAR* Code = TEXT("DSK4106"))
		{
			const int32 Offset = Source.Find(Site, ESearchCase::CaseSensitive);
			const bool bBuilt = Compile(Source, Set, Issues);
			TestTrue(FString::Printf(TEXT("Reject %s at offset %d"), Site, Offset), Offset != INDEX_NONE && !bBuilt
				&& Set.SetId == TEXT("Previous") && Issues.Num() == 1 && Issues[0].File.EndsWith(TEXT("/Nova.dsk"))
				&& Issues[0].Diagnostic.Code == Code && Issues[0].Diagnostic.Span.Offset == Offset);
		};
		Reject(Fixture(Halo, TEXT("")), TEXT("Effects {"));
		Reject(Fixture(TEXT("")), TEXT("Effects {"));
		Reject(Fixture(Halo + Halo.Replace(TEXT("Halo {"), TEXT("halo {"))), TEXT("halo {"), TEXT("DSK2004"));
		Reject(Fixture(Halo.Replace(TEXT("Kind = Niagara"), TEXT(""))), TEXT("Halo {"));
		Reject(Fixture(Halo.Replace(TEXT("Kind = Niagara"), TEXT("Kind = Decal"))), TEXT("Kind = Decal"));
		Reject(Fixture(Halo.Replace(TEXT("Asset = SparkRing"), TEXT(""))), TEXT("Halo {"));
		Reject(Fixture(Halo.Replace(TEXT("Asset = SparkRing"), TEXT("Asset = \"/Game/Spark\""))), TEXT("Asset = "));
		Reject(Fixture(Halo.Replace(TEXT("Socket = hand_r"), TEXT("Role = None"))), TEXT("Role = None"));
		Reject(Fixture(Halo.Replace(TEXT("@Rise-1f"), TEXT("@Unknown"))), TEXT("Start = "), TEXT("DSK3101"));
		Reject(Fixture(Halo.Replace(TEXT("@Rise+600ms"), TEXT("380ms"))), TEXT("End = "));
		Reject(Fixture(Halo.Replace(TEXT("@Rise+600ms"), TEXT("1901ms"))), TEXT("End = "));
		Reject(Fixture(Halo.Replace(TEXT("0.2s"), TEXT("521ms"))), TEXT("FadeOut = "));
		Reject(Fixture(Halo.Replace(TEXT("5f"), TEXT("5cm"))), TEXT("FadeIn = "));
		Reject(Fixture(Halo.Replace(TEXT("-1cm"), TEXT("-1ms"))), TEXT("Offset = "));
		Reject(Fixture(Halo.Replace(TEXT("Strength = 2"), TEXT("Strength = -1"))), TEXT("Strength = "));
		Reject(Fixture(Halo.Replace(TEXT("Rate = 1.5"), TEXT("Rate = 0"))), TEXT("Rate = "));
		Reject(Fixture(Halo.Replace(TEXT("Budget = false"), TEXT("Budget = 1"))), TEXT("Budget = "));
		Reject(Fixture(Halo.Replace(TEXT("Budget = false"), TEXT("Strength = 1"))), TEXT("Strength = 1"), TEXT("DSK2004"));
		Reject(Fixture(Halo.Replace(TEXT("Budget = false"), TEXT("WorldTime = 1"))), TEXT("WorldTime = "));
		Reject(Fixture(Tint), TEXT("Layer = Realm"));
		Reject(Fixture(Tint.Replace(TEXT("Realm"), TEXT("Battlefield")), Scene + ViewBlock), TEXT("Layer = Battlefield"));
		Reject(Fixture(Tint.Replace(TEXT("Parameter = Glow"), TEXT("")), Scene + ViewBlock), TEXT("Tint {"));
		Reject(Fixture(Tint.Replace(TEXT("Layer = Realm"), TEXT("Layer = Realm\nRole = Target")), Scene + ViewBlock), TEXT("Role = Target"));
		Reject(Fixture(Tint.Replace(TEXT("Kind = Material"), TEXT("Kind = Light")), Scene + ViewBlock), TEXT("Parameter = Glow"));
		Reject(Fixture(Tint.Replace(TEXT("Kind = Material"), TEXT("Kind = Light")).Replace(TEXT("Glow"), TEXT("Environment"))
			.Replace(TEXT("Layer = Realm"), TEXT("Layer = Battlefield")), Scene + ViewBlock), TEXT("Layer = Battlefield"));
		Reject(Fixture(Flash.Replace(TEXT("Radial"), TEXT("Global"))), TEXT("Parameter = "));
		Reject(Fixture(Flash.Replace(TEXT("Radius = 0.3"), TEXT("Color = (-1, 1, 1)"))), TEXT("Color = "));
		return !HasAnyErrors();
	}
}
#endif
