// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillAnimPlan.h"
#include "DskTimeline.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
namespace UE::DreamSkill::Tests::AnimPlan
{
	using ESync = EDreamSkillSync;

	struct FFixture
	{
		TStrongObjectPtr<UDreamSkillSet> Set{NewObject<UDreamSkillSet>()};
		FDreamSkillAction Action;
		FDreamSkillAnimPlanData Plan;
		FString Error;

		FFixture()
		{
			Action.Id = TEXT("Cast");
			Action.DurationMs = 1200;
			Set->AnimSet = TEXT("DAS_Hero");
			Set->Channels.Add(TEXT("RightArm"), TEXT("ArmRight"));
			Set->Channels.Add(TEXT("LeftArm"), TEXT("ArmLeft"));
			Set->Channels.Add(TEXT("Face"), TEXT("Face"));
			Set->Channels.Add(TEXT("Body"), TEXT("FullBody"));
			Set->ChannelSettings.Add(TEXT("RightArm"), TEXT("Slot(ArmRight, Group = ArmR, Mask = RightChain)"));
			Set->ChannelSettings.Add(TEXT("LeftArm"), TEXT("Slot(ArmLeft, Mask=LeftChain, Group=ArmL)"));
			Set->ChannelSettings.Add(TEXT("Face"), TEXT("Slot(Face,Group=Facial,Mask=FaceOnly,Additive=true)"));
			Set->ChannelSettings.Add(TEXT("Body"), TEXT("Slot(FullBody, Group=Main, Mask=All, Exclusive=true)"));
		}

		FDreamSkillClip& Add(FName Channel, const FString& Args, int32 Start = 0, int32 End = INDEX_NONE)
		{
			auto& Clip = Action.Clips.AddDefaulted_GetRef();
			Clip.Track = TEXT("anim");
			Clip.Verb = TEXT("play");
			Clip.Channel = Channel;
			Clip.Arguments = Args;
			Clip.StartMs = Start;
			Clip.EndMs = End;
			Clip.StableId = FGuid::NewGuid();
			return Clip;
		}

		bool Build() { return FDreamSkillAnimPlan::Build(*Set, Action, Plan, Error); }
	};

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDskAnimPlanLayers, "DreamSkill.Animation.Plan.Layers",
		EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

	bool FDskAnimPlanLayers::RunTest(const FString& Parameters)
	{
		// Feed the runtime exactly the arguments and channels emitted by the source compiler.
		const FString Text = TEXT("Skill Dual {\n Action Cast {\n Duration = 1.2s\n Timeline {\n")
			TEXT("  anim\n    200ms play AS_Face on Face sync Independent additive\n")
			TEXT("    0s play AnimSet.RightSlash on RightArm master\n    150ms play AnimSet.LeftCast on LeftArm sync Normalized\n")
			TEXT("  audio\n    10f sound S_Hit at Hero\n }\n }\n}");
		Lang::FDocument Doc;
		TArray<Lang::FDiagnostic> Errors;
		if (!TestTrue(TEXT("Parse layered skill"), Lang::Parse(Text, Doc, Errors, TEXT("Dual.dsk")))) return false;
		FFixture F;
		TArray<Compiler::FIssue> Issues;
		if (!TestTrue(TEXT("Compile authored timeline"), Compiler::LowerTimeline(Doc,
			Doc.Nodes[Doc.Root].Children[0], 60, F.Action, Issues) && F.Action.Clips.Num() == 4)) return false;
		const FGuid Id = F.Action.Clips[1].StableId = FGuid::NewGuid();
		if (!F.Build()) { AddError(F.Error); return false; }
		if (!TestTrue(TEXT("Three animation layers only"), F.Plan.Layers.Num() == 3 && F.Plan.DurationMs == 1200)) return false;
		const auto& Right = F.Plan.Layers[0];
		const auto& Left = F.Plan.Layers[1];
		const auto& Face = F.Plan.Layers[2];
		TestTrue(TEXT("Resource, channel, slot, group and mask stay distinct"), Right.Source == TEXT("AnimSet.RightSlash")
			&& Right.Channel == TEXT("RightArm") && Right.Slot == TEXT("ArmRight") && Right.Group == TEXT("ArmR")
			&& Right.Mask == TEXT("RightChain") && Right.Sync == ESync::Master && Right.ClipId == Id);
		TestTrue(TEXT("Normalized layer starts at 150 ms with a half-phase at 675 ms"),
			Left.Sync == ESync::Normalized && Left.StartMs == 150 && Left.EndMs == 1200
			&& 2 * (675 - Left.StartMs) == Left.EndMs - Left.StartMs && Left.Group == TEXT("ArmL"));
		TestTrue(TEXT("Face independent and additive"), Face.StartMs == 200 && Face.EndMs == 1200
			&& Face.Sync == ESync::Independent && Face.bAdditive && Face.Mask == TEXT("FaceOnly"));
		TestTrue(TEXT("Compiled clips keep their original order"), F.Action.Clips[0].Channel == TEXT("Face"));
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDskAnimPlanSources, "DreamSkill.Animation.Plan.Sources",
		EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

	bool FDskAnimPlanSources::RunTest(const FString& Parameters)
	{
		FFixture F;
		F.Add(TEXT("Body"), TEXT("Montage(\"Sword Set/Slash.dam\") section Swing on Body loop master"));
		if (!F.Build() || F.Plan.Layers.Num() != 1) { AddError(TEXT("DAM layer failed: ") + F.Error); return false; }
		const auto& Layer = F.Plan.Layers[0];
		TestTrue(TEXT("Decoded DAM key, section, looping and exclusive channel"),
			Layer.Source == TEXT("Sword Set/Slash.dam") && Layer.Section == TEXT("Swing") && Layer.Sync == ESync::Master
			&& Layer.bLoop && Layer.bExclusive && Layer.StartMs == 0 && Layer.EndMs == 1200);

		F.Action.Clips.Reset();
		F.Set->ChannelSettings[TEXT("Body")] = TEXT("Slot(FullBody)");
		F.Add(TEXT("Body"), TEXT("AM_Cut section Follow on Body"), 400, 1200);
		F.Add(TEXT("Body"), TEXT("AS_Lead on Body"), 0, 400);
		if (!F.Build() || F.Plan.Layers.Num() != 2) { AddError(TEXT("Adjacent layers failed: ") + F.Error); return false; }
		TestTrue(TEXT("Adjacent same-slot clips, no implicit master or invented channel metadata"),
			F.Plan.Layers[0].Sync == ESync::Independent && F.Plan.Layers[0].Source == TEXT("AS_Lead")
			&& F.Plan.Layers[0].Group.IsNone() && F.Plan.Layers[0].Mask.IsNone()
			&& F.Plan.Layers[0].EndMs == F.Plan.Layers[1].StartMs && F.Plan.Layers[1].Section == TEXT("Follow"));
		F.Action.Clips.Reset();
		F.Action.bInstant = true;
		F.Action.DurationMs = 0;
		TestTrue(TEXT("Instant action can have an empty plan"), F.Build() && F.Plan.DurationMs == 0 && F.Plan.Layers.IsEmpty());
		return !HasAnyErrors();
	}
}
#endif
