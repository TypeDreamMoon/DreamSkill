// Copyright DreamMoon. All Rights Reserved.

#include "DreamSkillCompiler.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "DreamSkillTrackRegistry.h"
#include "DskPublish.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"

namespace UE::DreamSkill::Tests::TrackCompiler
{
	using namespace Compiler;
	using EKind = EDreamSkillTrackFieldType;

	static FDreamSkillTrackSchema Pulse()
	{
		FDreamSkillTrackSchema Schema;
		Schema.Type = TEXT("CompilerPulse");
		Schema.Label = TEXT("Compiler pulse");
		Schema.bOptional = true;
		auto Field = [&](FName Name, EKind Type, const TCHAR* Default = TEXT("")) -> FDreamSkillTrackField&
		{
			auto& F = Schema.Fields.AddDefaulted_GetRef();
			F.Name = Name;
			F.Label = Name.ToString();
			F.Type = Type;
			F.DefaultValue = Default;
			F.bRequired = F.DefaultValue.IsEmpty();
			return F;
		};
		auto& Radius = Field(TEXT("Radius"), EKind::Centimeters);
		Radius.bRanged = true;
		Radius.Min = 1.;
		Radius.Max = 100.;
		Field(TEXT("Count"), EKind::Integer);
		Field(TEXT("Delay"), EKind::Seconds, TEXT("250ms"));
		Field(TEXT("Loop"), EKind::Bool, TEXT("false"));
		Field(TEXT("Anchor"), EKind::Name, TEXT("Self"));
		Field(TEXT("Caption"), EKind::Text, TEXT("\"Ready\""));
		Field(TEXT("Scale"), EKind::Number, TEXT("0.5"));
		return Schema;
	}

	static FGuid Install(const FDreamSkillTrackSchema& Schema, FString& Error)
	{
		FDreamSkillTrackCallbacks Callbacks;
		Callbacks.OnBegin = [](const FDreamSkillTrackContext&) {};
		return FDreamSkillTrackRegistry::Register(Schema, MoveTemp(Callbacks), Error);
	}

	static const FString Flash = TEXT("Flash {\nRadius = 80cm\nCount = 3\nStart = @Impact-1f\nEnd = @Impact+500ms\n")
		TEXT("Type = CompilerPulse\nVersion = 1\nCaption = \"Pulse 1\"\nLoop = true\n}\n");

	static FString Fixture(const FString& Body)
	{
		return FString(TEXT("Skill Nova {\nEntry = Cast\nAction Cast {\nDuration = 1s\nTracks {\n")) + Body
			+ TEXT("}\nMarkers { Impact = 400ms }\nFrameRate = 50\n}\n}");
	}

	static bool Compile(const FString& Source, FCompiledSet& Set, TArray<FIssue>& Issues)
	{
		return CompileDraft(FPaths::ProjectDir() / TEXT(".tmp/TrackCompiler/Show.dsks"), [&](const FString& Path, FString& Text)
		{
			if (Path.EndsWith(TEXT("/Show.dsks"))) { Text = TEXT("SkillSet Show { Skills { Ultimate = Nova } }"); return true; }
			if (Path.EndsWith(TEXT("/Nova.dsk"))) { Text = Source; return true; }
			return false;
		}, Set, Issues);
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTrackContract, "DreamSkill.Compiler.Tracks.Contract",
		EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

	bool FTrackContract::RunTest(const FString& Parameters)
	{
		FString Error;
		const auto Schema = Pulse();
		const FGuid Token = Install(Schema, Error);
		if (!Token.IsValid()) { AddError(Error); return false; }
		ON_SCOPE_EXIT { FDreamSkillTrackRegistry::Unregister(Token); };

		const FString Echo = TEXT("Echo {\nType = CompilerPulse\nVersion = 1\nStart = 90%\nEnd = @End\nRadius = 100cm\nCount = 1\n}\n");
		FCompiledSet Set;
		TArray<FIssue> Issues;
		UDreamSkillSet* Preview = nullptr;
		const FString Folder = TEXT("/Game/DreamSkillTrackCompiler/") + FGuid::NewGuid().ToString();
		if (!Compile(Fixture(Flash + Echo), Set, Issues) || !PublishSet(Set, Folder, false, Preview, Issues) || !Preview)
		{
			AddError(Issues.IsEmpty() ? FString(TEXT("Missing track preview asset.")) : Issues[0].Diagnostic.Message);
			return false;
		}
		const auto* Skill = Preview->FindSkill(TEXT("Ultimate"));
		if (!TestTrue(TEXT("Two published tracks"), Skill && Skill->Actions.Num() == 1 && Skill->Actions[0].Tracks.Num() == 2)) { return false; }
		const auto& Action = Skill->Actions[0];
		const auto& A = Action.Tracks[0];
		const auto& B = Action.Tracks[1];
		TestTrue(TEXT("No synthetic timeline events"), Action.Clips.IsEmpty() && Action.HitEvents.IsEmpty() && Action.Effects.IsEmpty());
		TestTrue(TEXT("Source order, marker offsets, frames and percentage"), A.Id == TEXT("Flash") && A.StartMs == 380 && A.EndMs == 900
			&& B.Id == TEXT("Echo") && B.StartMs == 900 && B.EndMs == 1000);
		if (!TestTrue(TEXT("Published values conform to the installed schema"), Schema.Matches(A) && Schema.Matches(B)
			&& A.bOptional && A.Type == Schema.Type && A.Version == 1 && A.Params.Num() == 7 && B.Params.Num() == 7)) { return false; }
		TestTrue(TEXT("Typed literals and defaults"), A.Params.FindRef(TEXT("Radius")).Number == 80.
			&& A.Params.FindRef(TEXT("Count")).Number == 3. && A.Params.FindRef(TEXT("Caption")).Text == TEXT("Pulse 1")
			&& A.Params.FindRef(TEXT("Loop")).bBool && A.Params.FindRef(TEXT("Delay")).Number == .25
			&& A.Params.FindRef(TEXT("Anchor")).Text == TEXT("Self") && A.Params.FindRef(TEXT("Scale")).Number == .5
			&& B.Params.FindRef(TEXT("Caption")).Text == TEXT("Ready") && !B.Params.FindRef(TEXT("Loop")).bBool);
		auto RejectAsset = [&](const TCHAR* Label, auto Change)
		{
			auto Candidate = Set;
			Change(Candidate.Slots.FindChecked(TEXT("Ultimate")).Actions[0]);
			UDreamSkillSet* Previous = Preview;
			Issues.Reset();
			TestTrue(Label, !PublishSet(Candidate, Folder, false, Previous, Issues) && Previous == Preview && Issues.Num() == 1
				&& Issues[0].Diagnostic.Code == TEXT("DSK7107") && Issues[0].Diagnostic.Message.Contains(TEXT("Cast.Tracks")));
		};
		RejectAsset(TEXT("Duplicate track ID"), [](auto& C) { C.Tracks[1].Id = C.Tracks[0].Id; });
		RejectAsset(TEXT("Empty interval"), [](auto& C) { C.Tracks[0].EndMs = C.Tracks[0].StartMs; });
		RejectAsset(TEXT("Exceeds action"), [](auto& C) { ++C.Tracks[1].EndMs; });
		RejectAsset(TEXT("Instant with tracks"), [](auto& C) { C.bInstant = true; C.DurationMs = 0; });
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTrackDefaults, "DreamSkill.Compiler.Tracks.Defaults",
		EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

	bool FTrackDefaults::RunTest(const FString& Parameters)
	{
		auto Schema = Pulse();
		FCompiledSet Set;
		TArray<FIssue> Issues;
		const FString Source = Fixture(Flash);
		auto Build = [&]() -> bool
		{
			FString Error;
			const FGuid Token = Install(Schema, Error);
			if (!Token.IsValid()) { AddError(Error); return false; }
			ON_SCOPE_EXIT { FDreamSkillTrackRegistry::Unregister(Token); };
			if (Compile(Source, Set, Issues)) { return true; }
			AddError(Issues.IsEmpty() ? FString(TEXT("Failed to compile track defaults.")) : Issues[0].Diagnostic.Message);
			return false;
		};
		if (!Build()) { return false; }
		const FString Original = Set.Fingerprint;
		TestTrue(TEXT("Unloaded provider cannot compile even optional tracks"), !Compile(Source, Set, Issues)
			&& Issues.Num() == 1 && Issues[0].Diagnostic.Code == TEXT("DSK4107") && Set.Fingerprint == Original);
		Schema.Fields.Swap(0, 1);
		if (!Build()) { return false; }
		TestEqual(TEXT("Stable across schema field ordering"), Set.Fingerprint, Original);
		Schema.Fields.Last().DefaultValue = TEXT("0.500000001");
		if (!Build()) { return false; }
		TestTrue(TEXT("Changed default invalidates a published revision"), Set.Fingerprint != Original);
		const FString WithDefault = Set.Fingerprint;
		Schema.bOptional = false;
		if (!Build()) { return false; }
		TestTrue(TEXT("Required provider changes the revision"), Set.Fingerprint != WithDefault);
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTrackDiagnostics, "DreamSkill.Compiler.Tracks.Diagnostics",
		EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

	bool FTrackDiagnostics::RunTest(const FString& Parameters)
	{
		FString Error;
		const FGuid Token = Install(Pulse(), Error);
		if (!Token.IsValid()) { AddError(Error); return false; }
		ON_SCOPE_EXIT { FDreamSkillTrackRegistry::Unregister(Token); };
		FCompiledSet Set;
		Set.SetId = TEXT("Previous");
		TArray<FIssue> Issues;
		auto Reject = [&](const FString& Source, const TCHAR* Site, const TCHAR* Code = TEXT("DSK4107"))
		{
			const int32 Offset = Source.Find(Site, ESearchCase::CaseSensitive);
			TestTrue(FString::Printf(TEXT("Reject %s at offset %d"), Site, Offset), Offset != INDEX_NONE && !Compile(Source, Set, Issues)
				&& Set.SetId == TEXT("Previous") && Issues.Num() == 1 && Issues[0].File.EndsWith(TEXT("/Nova.dsk"))
				&& Issues[0].Diagnostic.Code == Code && Issues[0].Diagnostic.Span.Offset == Offset);
		};
		Reject(Fixture(TEXT("")), TEXT("Tracks {"));
		Reject(Fixture(Flash).Replace(TEXT("Duration = 1s"), TEXT("Instant = true")), TEXT("Tracks {"));
		Reject(Fixture(Flash + Flash.Replace(TEXT("Flash {"), TEXT("flash {"))), TEXT("flash {"), TEXT("DSK2004"));
		Reject(Fixture(Flash.Replace(TEXT("Count = 3"), TEXT("Radius = 70cm"))), TEXT("Radius = 70cm"), TEXT("DSK2004"));
		Reject(Fixture(Flash.Replace(TEXT("CompilerPulse"), TEXT("UnregisteredPulse"))), TEXT("Type = "));
		Reject(Fixture(Flash.Replace(TEXT("CompilerPulse"), TEXT("\"CompilerPulse\""))), TEXT("Type = "));
		Reject(Fixture(Flash.Replace(TEXT("Version = 1"), TEXT(""))), TEXT("Flash {"));
		for (const TCHAR* Bad : { TEXT("2"), TEXT("0"), TEXT("1.5"), TEXT("1s"), TEXT("2147483648") })
		{
			const FString Version = FString(TEXT("Version = ")) + Bad;
			Reject(Fixture(Flash.Replace(TEXT("Version = 1"), *Version)), TEXT("Version = "));
		}
		Reject(Fixture(Flash.Replace(TEXT("Count = 3"), TEXT(""))), TEXT("Flash {"));
		Reject(Fixture(Flash.Replace(TEXT("Count = 3"), TEXT("Count = 2.5"))), TEXT("Count = "));
		Reject(Fixture(Flash.Replace(TEXT("80cm"), TEXT("101cm"))), TEXT("Radius = "));
		Reject(Fixture(Flash.Replace(TEXT("80cm"), TEXT("80ms"))), TEXT("Radius = "));
		Reject(Fixture(Flash.Replace(TEXT("Loop = true"), TEXT("Loop = 1"))), TEXT("Loop = "));
		Reject(Fixture(Flash.Replace(TEXT("Loop = true"), TEXT("BadKey = 1"))), TEXT("BadKey = "));
		Reject(Fixture(Flash.Replace(TEXT("@Impact-1f"), TEXT("@Absent"))), TEXT("Start = "), TEXT("DSK3101"));
		Reject(Fixture(Flash.Replace(TEXT("@Impact+500ms"), TEXT("1001ms"))), TEXT("End = "), TEXT("DSK3101"));
		Reject(Fixture(Flash.Replace(TEXT("@Impact+500ms"), TEXT("380ms"))), TEXT("End = "));
		return !HasAnyErrors();
	}
}
#endif
