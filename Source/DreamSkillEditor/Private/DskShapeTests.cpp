// Copyright DreamMoon. All Rights Reserved.

#include "DskShapeEditor.h"
#include <limits>
#include "DskWorkspace.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Widgets/SWidget.h"

#if WITH_DEV_AUTOMATION_TESTS
namespace UE::DreamSkill::Editor::Tests
{
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FShapeProjection, "DreamSkill.Editor.Workspace.ShapeProjection",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FShapeProjection::RunTest(const FString& Parameters)
	{
		FShapeDraft Draft;
		FShapePose Pose;
		FString Error;
		const FQuat Direction(FVector::ForwardVector, UE_DOUBLE_HALF_PI);
		const FVector Start(11., 13., 17.);
		auto Lookup = [&](FName Name, FTransform& Out)
		{
			Out = FTransform(Direction, Start, FVector(2., 3., 4.));
			if (Name == TEXT("Tip")) { Out.AddToTranslation(FVector(60., 0., 0.)); }
			return Name != TEXT("Missing");
		};

		Draft.Anchor = TEXT("Self");
		Draft.Hit.RadiusCm = 8.f;
		TestTrue(TEXT("Sphere centered on Self"), Draft.Resolve(Lookup, Pose, Error) && Pose.Frame.GetLocation().Equals(Start));
		Draft.Anchor = TEXT("Base");
		Draft.Hit.Shape = EDreamSkillHitShape::Box;
		Draft.Hit.HalfExtentCm = FVector(1., 2., 3.);
		TestTrue(TEXT("Socket rotation without scale"), Draft.Resolve(Lookup, Pose, Error)
			&& Pose.Frame.GetRotation().Equals(Direction) && Pose.Frame.GetScale3D().Equals(FVector::OneVector));

		Draft.Hit.Shape = EDreamSkillHitShape::Capsule;
		Draft.Hit.HalfHeightCm = 11.f;
		TestTrue(TEXT("Capsule uses inclusive half height"), Draft.Resolve(Lookup, Pose, Error) && Pose.HalfHeight == 11.);
		Draft.Hit.HalfHeightCm = 5.f;
		TestFalse(TEXT("Capsule smaller than its caps"), Draft.Resolve(Lookup, Pose, Error));

		Draft.Hit.Shape = EDreamSkillHitShape::SocketSweep;
		Draft.Tip = TEXT("Missing");
		TestTrue(TEXT("Missing weapon socket is named"), !Draft.Resolve(Lookup, Pose, Error) && Error.Contains(TEXT("Missing")));
		Draft.Tip = TEXT("Tip");
		TestTrue(TEXT("Blade spans both sockets plus caps"), Draft.Resolve(Lookup, Pose, Error)
			&& Pose.Frame.GetLocation().Equals(Start + FVector(30., 0., 0.)) && Pose.HalfHeight == 38.
			&& Pose.Frame.GetUnitAxis(EAxis::Z).Equals(FVector::ForwardVector));
		Draft.Tip = TEXT("SamePosition");
		TestTrue(TEXT("Coincident sockets collapse to a sphere"), Draft.Resolve(Lookup, Pose, Error) && Pose.HalfHeight == 8.);
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FShapeGesture, "DreamSkill.Editor.Workspace.ShapeScale",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FShapeGesture::RunTest(const FString& Parameters)
	{
		FShapeDraft Draft;
		Draft.Hit.Shape = EDreamSkillHitShape::Capsule;
		Draft.Hit.RadiusCm = 8;
		Draft.Hit.HalfHeightCm = 20;
		const auto Initial = Draft.Hit;
		TestFalse(TEXT("Shared definitions cannot be resized"), Draft.ScaleFrom(Initial, 160));
		Draft.bReadOnly = false;
		TestTrue(TEXT("Capsule retains aspect"), Draft.ScaleFrom(Initial, 160) && Draft.Hit.RadiusCm == 16 && Draft.Hit.HalfHeightCm == 40);
		TestTrue(TEXT("Reverse uses initial dimensions"), Draft.ScaleFrom(Initial, -160) && Draft.Hit.RadiusCm == 4 && Draft.Hit.HalfHeightCm == 10);
		Draft.Hit.Shape = EDreamSkillHitShape::Box;
		Draft.Hit.HalfExtentCm = FVector(2, 4, 6);
		const auto Box = Draft.Hit;
		TestTrue(TEXT("All three dimensions"), Draft.ScaleFrom(Box, 160) && Draft.Hit.HalfExtentCm.Equals(FVector(4, 8, 12)));
		TestFalse(TEXT("Invalid delta"), Draft.ScaleFrom(Box, std::numeric_limits<double>::infinity()));
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FShapeRoundTrip, "DreamSkill.Editor.Workspace.ShapeRoundTrip",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FShapeRoundTrip::RunTest(const FString& Parameters)
	{
		auto& Disk = IFileManager::Get();
		const FString Folder = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir() / TEXT(".tmp")
			/ (TEXT("DreamSkillShape_") + FGuid::NewGuid().ToString(EGuidFormats::Digits)));
		if (!TestTrue(TEXT("Isolated fixture"), !FPaths::DirectoryExists(Folder) && Disk.MakeDirectory(*Folder, true))) { return false; }
		const FString Set = Folder / TEXT("Demo.dsks");
		const FString File = Folder / TEXT("Strike.dsk");
		const FString Library = Folder / TEXT("Common.dskl");
		ON_SCOPE_EXIT
		{
			for (const auto& Path : { File, Library, Set }) { Disk.Delete(*Path); }
			Disk.DeleteDirectory(*Folder, false, false);
		};
		auto Write = [](const FString& Path, const FString& Value)
		{
			return FFileHelper::SaveStringToFile(Value, *Path, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
		};
		const FString Original = TEXT("use \"Common.dskl\" as C\r\nSkill Strike {\r\n    Entry = Slash\r\n")
			TEXT("    Hit Cut {\r\n        Shape = Box\r\n        Socket = Weapon_R\r\n")
			TEXT("        HalfExtent = (16.00cm,   28cm, 70cm) // keep\r\n    }\r\n")
			TEXT("    Hit Finish = C.Blade(2)\r\n    Action Slash {\r\n        Duration = 1s\r\n")
			TEXT("        Timeline {\r\n            hit\r\n                100ms..300ms detect Cut every 50ms\r\n")
			TEXT("                400ms detect Finish\r\n                500ms detect Cut\r\n        }\r\n")
			TEXT("        Transitions { Done -> End on Completed }\r\n    }\r\n}");
		auto Document = MakeShared<FWorkspace>();
		FString Error;
		if (!TestTrue(TEXT("Open set"), Write(Set, TEXT("SkillSet Demo {\n Backend = GAS\n Skills { Sword = Strike }\n}"))
			&& Write(Library, TEXT("Library Common {\n Template Hit Blade(Float scale) {\n Shape = Sphere\n Origin = Self\n Radius = 10cm\n Power = Caster.Attack * scale\n }\n}"))
			&& Write(File, Original) && Document->Open(Set, Error))) { return false; }
		for (const auto& Issue : Document->Diagnostics()) { AddError(Issue.Diagnostic.Code + TEXT(" ") + Issue.Diagnostic.Message); }
		const auto* Action = Document->FindAction(TEXT("Sword.Slash"));
		if (!TestTrue(TEXT("Compile three detections"), Action && Action->Clips.Num() == 3)) { return false; }
		const FGuid Cut = Action->Clips[0].StableId;
		const FGuid Finish = Action->Clips[1].StableId;

		FShapeEditor Editor;
		Editor.Select(*Document, Finish);
		const auto Shared = Editor.Selection();
		if (!TestTrue(TEXT("Shared template preview only"), Shared && Shared->bReadOnly)) { return false; }
		Shared->Hit.RadiusCm = 88.f;
		TestTrue(TEXT("Template protected"), !Shared->Apply(*Document, Error) && !Document->Dirty());
		Editor.Select(*Document, Cut);
		const auto Box = Editor.Selection();
		if (!TestTrue(TEXT("Shared local hit count"), Box && !Box->bReadOnly && Box->Uses == 2)) { return false; }
		Editor.Controls(Document, [](FString) {}, [] {});
		TestFalse(TEXT("No mesh warning"), Editor.Hint(nullptr).IsEmpty());
		Box->Anchor = TEXT("hand_r\nRadius = 1cm");
		TestTrue(TEXT("No extra statement"), !Box->Apply(*Document, Error) && !Document->Dirty());
		Box->Anchor = TEXT("hand_r");
		Box->Hit.HalfExtentCm.Y = 35.5;
		Box->Hit.HalfExtentCm.Z = 110.;
		if (!TestTrue(TEXT("Apply draft"), Box->Apply(*Document, Error))) { AddError(Error); return false; }
		const FString Expected = Original.Replace(TEXT("Weapon_R"), TEXT("hand_r")).Replace(TEXT("28cm, 70cm"), TEXT("35.5cm, 110cm"));
		TestTrue(TEXT("Only changed tokens rewritten"), Document->Text().Equals(Expected, ESearchCase::CaseSensitive));
		Editor.Select(*Document, Cut);
		const auto Updated = Editor.Selection();
		TestTrue(TEXT("Recompiled shape"), Updated && Updated->Hit.HalfExtentCm.Equals(FVector(16., 35.5, 110.)) && Updated->Hit.Socket == TEXT("hand_r"));
		TestFalse(TEXT("Refuse stale inspector"), Box->Apply(*Document, Error));
		TestTrue(TEXT("One undo for all dimensions and anchor"), Document->Undo() && Document->Text() == Original && !Document->Dirty());
		TestTrue(TEXT("Redo revalidates"), Document->Undo(true) && Document->Valid() && Document->Text() == Expected && !Document->Dirty(TEXT("Common.dskl")));
		Editor.Select(*Document, {});
		TestTrue(TEXT("Deselect clears overlay"), Editor.Hint(nullptr).IsEmpty() && !Editor.Selection());
		return !HasAnyErrors();
	}
}
#endif
