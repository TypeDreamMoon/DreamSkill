// Copyright DreamMoon. All Rights Reserved.

#include "SDskLoadoutPanel.h"
#include "DskSlate.h"
#include "DskWorkspace.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "HAL/FileManager.h"
#include "Misc/Paths.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Layout/SExpandableArea.h"

namespace UE::DreamSkill::Editor
{
	using namespace Armory;

	TSharedRef<SWidget> SDskLoadoutPanel::Choices(TArray<FString> Options, TFunction<void(FString)> Set)
	{
		FMenuBuilder Menu(true, nullptr);
		Options.Sort();
		for (const auto& Value : Options)
		{
			Menu.AddMenuEntry(FText::FromString(Value), {}, {},
				FUIAction(FExecuteAction::CreateSPLambda(SharedThis(this), [this, Value, Set]
				{
					Set(Value);
					Edit();
					DrawForm();
				})));
		}
		return Menu.MakeWidget();
	}

	TSharedRef<SWidget> SDskLoadoutPanel::Field(FString Value, FString Hint, TFunction<void(FString)> Set, TArray<FString> Options)
	{
		auto Row = SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(1)
			[
				SNew(SEditableTextBox).Text(FText::FromString(Value)).HintText(FText::FromString(Hint))
				.ToolTipText(FText::FromString(Hint)).SelectAllTextWhenFocused(true)
				.OnTextChanged_Lambda([this, Set](const FText& Input) { Set(Input.ToString()); Edit(); })
			];
		if (!Options.IsEmpty())
		{
			Row->AddSlot().AutoWidth()[SNew(SComboButton).ToolTipText(INVTEXT("从可用条目选择"))
				.OnGetMenuContent_Lambda([this, Options, Set] { return Choices(Options, Set); })];
		}
		return Row;
	}

	void SDskLoadoutPanel::DrawForm()
	{
		Form->ClearChildren();
		auto Line = [this](const FString& Caption, TSharedRef<SWidget> Widget)
		{
			Form->AddSlot().AutoHeight().Padding(2, 3)
			[SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
				[SNew(SBox).WidthOverride(68)[Studio::Label(Caption, FStyleColors::Foreground)]]
				+ SHorizontalBox::Slot().FillWidth(1)[Widget]];
		};
		if (!Choice)
		{
			Form->AddSlot().AutoHeight().Padding(6, 7)
				[Studio::Label(TEXT("从基底到变体"), FStyleColors::ForegroundHeader, 12, true)];
			Form->AddSlot().AutoHeight().Padding(6)
				[SNew(STextBlock).AutoWrapText(true).Text(INVTEXT("选择已保存的 .dsks 作为基底。角色提供通用槽位，武器组合追加技能，套装按需覆盖槽位。生成的 .dsks 可直接在工作区打开。"))];
			return;
		}

		const auto Item = Choice;
		const bool bRecipe = Item->Group == EGroup::Loadout;
		const FString Kind = bRecipe ? TEXT("套装") : Item->Group == EGroup::Character ? TEXT("角色") : TEXT("武器");
		auto ListFiles = [this](const TCHAR* Pattern, bool bKeepExtension)
		{
			TArray<FString> Names;
			IFileManager::Get().FindFiles(Names, *(Document->Root() / Pattern), true, false);
			if (!bKeepExtension) { for (auto& Name : Names) { Name = FPaths::GetBaseFilename(Name); } }
			return Names;
		};
		TArray<FString> Heroes, Weapons, Slots;
		for (const auto& Other : Draft.Entries)
		{
			if (Other->Group == EGroup::Character) { Heroes.Add(Other->Id); }
			if (Other->Group == EGroup::Weapon) { Weapons.Add(Other->Id); }
			if (Other->Group != EGroup::Loadout)
			{
				for (const auto& Binding : Other->Bindings) { Slots.AddUnique(Binding.Slot); }
			}
		}
		for (const auto& Slot : Document->Set().Slots) { Slots.AddUnique(Slot.Key.ToString()); }

		Line(Kind + TEXT(" ID"), Field(Item->Id, bRecipe ? TEXT("生成的文件名，不含 .dsks") : TEXT("唯一标识符，改名后请同步引用"),
			[Item](FString Name) { Item->Id = MoveTemp(Name); }));
		if (Item->Group == EGroup::Character)
		{
			Line(TEXT("基底"), Field(Item->Base, TEXT("同目录下的 .dsks 名称，不带扩展名"),
				[Item](FString Value) { Item->Base = MoveTemp(Value); }, ListFiles(TEXT("*.dsks"), false)));
		}
		if (bRecipe)
		{
			Line(TEXT("角色"), Field(Item->Character, TEXT("角色 ID"), [Item](FString Value) { Item->Character = MoveTemp(Value); }, Heroes));
			Line(TEXT("路由树"), Field(Item->Tree, TEXT("留空沿用基底，或选择 .dtr"),
				[Item](FString Value) { Item->Tree = MoveTemp(Value); }, ListFiles(TEXT("*.dtr"), true)));
			for (int32 I = 0; I < Item->Weapons.Num(); ++I)
			{
				Line(FString::Printf(TEXT("武器 %d"), I + 1), SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().FillWidth(1)[Field(Item->Weapons[I], TEXT("武器 ID"), [Item, I](FString Value)
						{ if (Item->Weapons.IsValidIndex(I)) { Item->Weapons[I] = MoveTemp(Value); } }, Weapons)]
					+ SHorizontalBox::Slot().AutoWidth()[Studio::Tool("Icons.Delete", {}, [this, Item, I]
					{
						if (Item->Weapons.IsValidIndex(I)) { Item->Weapons.RemoveAt(I); Edit(); DrawForm(); }
					}, TEXT("取消装配"))]);
			}
			Form->AddSlot().AutoHeight().HAlign(HAlign_Left)[Studio::Tool("Icons.Plus", TEXT("装配武器"), [this, Item, Weapons]
			{
				FString Pick;
				for (const auto& Weapon : Weapons) { if (!Item->Weapons.Contains(Weapon)) { Pick = Weapon; break; } }
				Item->Weapons.Add(Pick);
				Edit();
				DrawForm();
			})];
		}
		Form->AddSlot().AutoHeight().Padding(2, 10, 2, 4)
			[Studio::Label(bRecipe ? TEXT("变体覆盖    ·    已有槽位") : TEXT("附加技能    ·    新槽位"), FStyleColors::AccentBlue, 10, true)];

		const auto Skills = ListFiles(TEXT("*.dsk"), false);
		for (int32 I = 0; I < Item->Bindings.Num(); ++I)
		{
			const auto& Binding = Item->Bindings[I];
			Form->AddSlot().AutoHeight().Padding(2, 2)
				[SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().FillWidth(.42f)[Field(Binding.Slot, TEXT("槽位"), [Item, I](FString Value)
					{
						if (Item->Bindings.IsValidIndex(I)) { Item->Bindings[I].Slot = MoveTemp(Value); }
					}, bRecipe ? Slots : TArray<FString>{})]
					+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(5, 0)[Studio::Label(TEXT("="))]
					+ SHorizontalBox::Slot().FillWidth(.58f)[Field(Binding.Skill, TEXT("技能 ID"), [Item, I](FString Value)
					{
						if (Item->Bindings.IsValidIndex(I)) { Item->Bindings[I].Skill = MoveTemp(Value); }
					}, Skills)]
					+ SHorizontalBox::Slot().AutoWidth()[Studio::Tool("Icons.Delete", {}, [this, Item, I]
					{
						if (Item->Bindings.IsValidIndex(I)) { Item->Bindings.RemoveAt(I); Edit(); DrawForm(); }
					}, TEXT("移除此行"))]];
		}
		Form->AddSlot().AutoHeight().HAlign(HAlign_Left)[Studio::Tool("Icons.Plus", bRecipe ? TEXT("添加覆盖") : TEXT("添加槽位"),
			[this, Item] { Item->Bindings.AddDefaulted(); Edit(); DrawForm(); })];
	}

	void SDskLoadoutPanel::DrawPlan()
	{
		Results->SetContent(SNullWidget::NullWidget);
		if (Draft.Plan.Outputs.IsEmpty()) { return; }
		auto Group = SNew(SVerticalBox);
		int32 Index = 0;
		for (const auto& Out : Draft.Plan.Outputs)
		{
			using EStatus = Compiler::ELoadoutStatus;
			const FString Label = Out.Status == EStatus::Current ? TEXT("不变") : Out.Status == EStatus::Update ? TEXT("更新") :
				Out.Status == EStatus::New ? TEXT("新增") : TEXT("冲突");
			const auto Badge = Out.Status == EStatus::Current ? FStyleColors::Foreground : FStyleColors::AccentOrange;
			const FString Path = Out.Path;
			const bool bCanOpen = !Draft.bDirty && Out.Status == EStatus::Current && OnOpen.IsBound();
			auto Line = SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0, 0, 10, 0)[Studio::Label(Label, Badge)]
				+ SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)[Studio::Label(Out.Id + TEXT(".dsks"), FStyleColors::ForegroundHeader, 10, true)];
			if (bCanOpen)
			{
				Line->AddSlot().AutoWidth()[Studio::Tool("Icons.FolderOpen", TEXT("打开"), [this, Path]
				{
					if (Document && Document->SessionId() == Session && !Pending()) { OnOpen.ExecuteIfBound(Path); }
				}, Path)];
			}
			Group->AddSlot().AutoHeight().Padding(0, 0, 0, 2)
				[Studio::Surface(FStyleColors::Header, Line, FMargin(6, 4))];
			if (const auto* Diff = Draft.Differences.Find(Out.Id); Diff && !Diff->IsEmpty())
			{
				Group->AddSlot().AutoHeight().Padding(5, 2)
				[SNew(SExpandableArea).InitiallyCollapsed(false).AllowAnimatedTransition(false)
					.HeaderContent()[Studio::Label(TEXT("槽位与声明差异"), FStyleColors::ForegroundHeader, 9, true)]
					.BodyContent()[SNew(STextBlock).Font(Studio::Font(9)).Text(FText::FromString(*Diff)).AutoWrapText(true)]];
			}
			if (!Draft.bReady || !Choice || (Choice->Group == EGroup::Loadout ? !Out.Id.Equals(Choice->Id) : Index++ > 0)) { continue; }
			Group->AddSlot().AutoHeight().Padding(6, 4)
				[Studio::Label(Out.Character + TEXT("   /   ") + Out.Base + (Out.Weapons.IsEmpty() ? FString() : TEXT("   +   ") + FString::Join(Out.Weapons, TEXT(", "))), FStyleColors::Foreground, 9)];
			TArray<FString> Keys;
			Out.Skills.GetKeys(Keys);
			Keys.Sort();
			for (const auto& Slot : Keys)
			{
				Group->AddSlot().AutoHeight().Padding(6, 2)
					[SNew(SHorizontalBox)
						+ SHorizontalBox::Slot().FillWidth(.28f)[Studio::Label(Slot, FStyleColors::AccentBlue)]
						+ SHorizontalBox::Slot().FillWidth(.38f)[Studio::Label(Out.Skills.FindChecked(Slot))]
						+ SHorizontalBox::Slot().FillWidth(.34f)[Studio::Label(Out.SlotOrigins.FindRef(Slot), FStyleColors::Foreground, 9)]];
			}
		}
		Results->SetContent(Studio::Surface(FStyleColors::Panel, Group, FMargin(3, 3, 3, 7)));
	}
}
