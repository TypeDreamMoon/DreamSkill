// Copyright DreamMoon. All Rights Reserved.

#include "DskIcons.h"
#include "Brushes/SlateImageBrush.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "Styling/SlateStyle.h"
#include "Styling/SlateStyleRegistry.h"

namespace UE::DreamSkill::Editor::Icons
{
	static const FName StyleId(TEXT("DreamSkill.Editor"));
	static TUniquePtr<FSlateStyleSet> Style;
	static const TCHAR* const Names[] = { TEXT("DreamSkill"), TEXT("Skills"), TEXT("Files"), TEXT("Preview"), TEXT("Graph"), TEXT("Source"),
		TEXT("Details"), TEXT("Replay"), TEXT("Bindings"), TEXT("Timeline"), TEXT("Animation"), TEXT("Effects"),
		TEXT("Sound"), TEXT("Hit"), TEXT("Combo"), TEXT("Cancel"), TEXT("Projectile"),
		TEXT("Move"), TEXT("Action"), TEXT("Duel") };

	void Register()
	{
		if (Style) { return; }
		Style = MakeUnique<FSlateStyleSet>(StyleId);
		const auto Plugin = IPluginManager::Get().FindPlugin(TEXT("DreamSkill"));
		check(Plugin.IsValid());
		Style->SetContentRoot(Plugin->GetBaseDir() / TEXT("Resources/Icons"));
		for (const TCHAR* Key : Names)
		{
			// The assets are monochrome alpha masks. Widgets supply the current Slate tint.
			Style->Set(Key, new FSlateVectorImageBrush(Style->RootToContentDir(Key, TEXT(".svg")), FVector2f(16)));
		}
		FSlateStyleRegistry::RegisterSlateStyle(*Style);
	}

	void Unregister()
	{
		if (Style)
		{
			FSlateStyleRegistry::UnRegisterSlateStyle(*Style);
			Style.Reset();
		}
	}

	FSlateIcon Get(FName Name) { return FSlateIcon(StyleId, Name); }
	const FSlateBrush* Brush(FName Name) { return Style ? Style->GetBrush(Name) : nullptr; }

	FName Track(FName Name)
	{
		if (Name == TEXT("anim")) { return TEXT("Animation"); }
		if (Name == TEXT("vfx")) { return TEXT("Effects"); }
		if (Name == TEXT("audio")) { return TEXT("Sound"); }
		if (Name == TEXT("hit") || Name == TEXT("combo") || Name == TEXT("cancel") || Name == TEXT("projectile")) { return Name; }
		if (Name == TEXT("move") || Name == TEXT("motion")) { return TEXT("Move"); }
		return TEXT("Action");
	}

#if WITH_DEV_AUTOMATION_TESTS
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FIconTest, "DreamSkill.Editor.Workspace.VectorIcons",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FIconTest::RunTest(const FString& Parameters)
	{
		for (FName Key : Names)
		{
			const auto* Glyph = Brush(Key);
			TestTrue(Key.ToString(), Glyph && Glyph == Get(Key).GetIcon() && Glyph->ImageType == ESlateBrushImageType::Vector
				&& FPaths::FileExists(Glyph->GetResourceName().ToString()));
		}
		return !HasAnyErrors();
	}
#endif
}
