// Copyright DreamMoon. All Rights Reserved.

#include "SDskRoles.h"
#include "DreamSkillComponent.h"
#include "DskSlate.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/Paths.h"
#include "UObject/UObjectIterator.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/SNullWidget.h"

namespace UE::DreamSkill::Editor
{
	namespace RolePanel
	{
		static void CopyExplicit(const TMap<FName, FDreamSkillRoleDeclaration>& Source, TArray<FDreamSkillRoleDeclaration>& Out)
		{
			Out.Reset();
			for (const auto& Pair : Source)
			{
				if (Pair.Value.bExplicit) { Out.Add(Pair.Value); }
			}
			Out.Sort([](const auto& A, const auto& B)
			{
				if (A.SourceFile != B.SourceFile) { return A.SourceFile < B.SourceFile; }
				if (A.SourceLine != B.SourceLine) { return A.SourceLine < B.SourceLine; }
				return A.Name.LexicalLess(B.Name);
			});
		}

		static FString Contract(const FDreamSkillRoleDeclaration& R)
		{
			auto Name = [](auto Value) { return StaticEnum<decltype(Value)>()->GetNameStringByValue(int64(Value)); };
			const FString Count = R.MinCount == R.MaxCount ? FString::FromInt(R.MinCount)
				: FString::Printf(TEXT("%d–%d"), R.MinCount, R.MaxCount);
			return FString::Printf(TEXT("%s  ·  %s  ·  %s 个  ·  %s  ·  %s"),
				*Name(R.Kind), *Name(R.Timing), *Count, *Name(R.Loss), *Name(R.Scope));
		}

		static TSharedRef<SWidget> Note(FString Message)
		{
			return SNew(STextBlock).Text(FText::FromString(Message)).ColorAndOpacity(FStyleColors::Foreground)
				.Font(Studio::Font(9)).AutoWrapText(true);
		}
	}

	void SDskRoles::Construct(const FArguments&)
	{
		ChildSlot[Studio::Surface(FStyleColors::Panel, SAssignNew(Report, SScrollBox), FMargin(14, 6))];
	}

	void SDskRoles::Configure(const Compiler::FCompiledSet& Set, const FDreamSkillAction* Action, FName State)
	{
		SetId = Set.SetId;
		Selected = State;
		SourceFile = Set.SourceFile;
		Fingerprint = Set.Fingerprint;
		bHasAction = Action != nullptr;
		RolePanel::CopyExplicit(Set.RoleDeclarations, Shared);
		Local.Reset();
		if (Action) { RolePanel::CopyExplicit(Action->RoleDeclarations, Local); }
		bDirty = true;
		Poll();
	}

	void SDskRoles::Tick(const FGeometry& Geo, double Now, float Delta)
	{
		SCompoundWidget::Tick(Geo, Now, Delta);
		if (Now >= NextPoll) { NextPoll = Now + .1; Poll(); }
	}

	bool SDskRoles::FHost::SameRows(const FHost& Other) const
	{
		if (Path != Other.Path || Slot != Other.Slot || bSameRevision != Other.bSameRevision
			|| Session.Handle != Other.Session.Handle || Session.TimesMs.Num() != Other.Session.TimesMs.Num()) { return false; }
		for (const auto& Pair : Session.TimesMs)
		{
			if (!Other.Session.TimesMs.Contains(Pair.Key)) { return false; }
		}
		return Session.Sources.OrderIndependentCompareEqual(Other.Session.Sources)
			&& Session.Owners.OrderIndependentCompareEqual(Other.Session.Owners)
			&& Session.Counts.OrderIndependentCompareEqual(Other.Session.Counts);
	}

	void SDskRoles::Poll()
	{
		bool bPlaying = false;
		if (GEngine)
		{
			for (const FWorldContext& Context : GEngine->GetWorldContexts())
			{
				if (Context.WorldType == EWorldType::PIE && IsValid(Context.World())) { bPlaying = true; break; }
			}
		}
		TArray<FHost> Live;
		int32 Count = 0;
		if (bPlaying && !SetId.IsNone())
		{
			// A PIE server and several clients can coexist. Only inspect authoritative
			// hosts equipped from this source, independent of the editor's selected action.
			for (TObjectIterator<UDreamSkillComponent> It; It; ++It)
			{
				auto* Host = *It;
				if (!IsValid(Host) || !Host->IsRegistered() || !Host->MatchesSource(SetId, SourceFile)) { continue; }
				const auto* World = Host->GetWorld();
				if (!IsValid(World) || World->WorldType != EWorldType::PIE || World->bIsTearingDown || World->GetNetMode() == NM_Client
					|| !IsValid(Host->GetOwner()) || Host->GetOwner()->IsActorBeingDestroyed() || !Host->GetOwner()->HasAuthority()) { continue; }
				++Count;
				auto Snapshot = Host->SessionSnapshot();
				if (!Snapshot.Handle.ExecutionId.IsValid() || Snapshot.Handle != Host->Current()) { continue; }
				Live.Add(FHost{Host->GetPathName(), Host->ActiveSlot(), Host->Fingerprint() == Fingerprint, MoveTemp(Snapshot)});
			}
			Live.Sort([](const auto& A, const auto& B) { return A.Path < B.Path; });
		}
		bDirty |= bInPIE != bPlaying || Matching != Count || Hosts.Num() != Live.Num();
		for (int32 I = 0; !bDirty && I < Live.Num(); ++I) { bDirty = !Hosts[I].SameRows(Live[I]); }
		Hosts = MoveTemp(Live);
		bInPIE = bPlaying;
		Matching = Count;
		// Clock values are bound independently so ticking a session does not recreate its widgets.
		if (bDirty) { Rebuild(); bDirty = false; }
	}

	void SDskRoles::AddRole(const FDreamSkillRoleDeclaration& Role, const FDreamSkillSessionSnapshot* Live)
	{
		const bool bWrite = Role.Access == EDreamSkillRoleAccess::Write;
		FString Source = Role.Source.ToString();
		if (!Role.Socket.IsNone()) { Source += TEXT("  /  ") + Role.Socket.ToString(); }
		const FString Location = FString::Printf(TEXT("%s   ·   %d"), *FPaths::GetCleanFilename(Role.SourceFile), Role.SourceLine);
		const FString Contract = RolePanel::Contract(Role);
		FString Detail = Contract;
		FString Right = Location;
		if (Live)
		{
			const auto* Resolved = Live->Sources.Find(Role.Name);
			Source = !Resolved ? TEXT("未报告    /    ") + Source : Resolved->IsEmpty() ? FString(TEXT("空集合")) : *Resolved;
			const auto* Owner = Live->Owners.Find(Role.Name);
			const auto* Count = Live->Counts.Find(Role.Name);
			Right = TEXT("占用人   ") + (Owner && !Owner->IsEmpty() ? *Owner : FString(TEXT("—")));
			Detail = Count ? FString::Printf(TEXT("已解析 %d 个    ·    %s"), *Count, *Contract) : TEXT("未报告数量    ·    ") + Contract;
		}
		auto Row = SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(.24f).VAlign(VAlign_Center)
			[Studio::Label(Role.Name.ToString(), FStyleColors::ForegroundHeader, 11, true)]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(4, 0, 12, 0)
			[Studio::Surface(FStyleColors::Recessed, Studio::Label(bWrite ? TEXT("写入") : TEXT("只读"),
				bWrite ? FStyleColors::AccentOrange : FStyleColors::AccentGreen, 9, true), FMargin(7, 3), true)]
			+ SHorizontalBox::Slot().FillWidth(.76f).VAlign(VAlign_Center)
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight()[Studio::Label(Source, FStyleColors::ForegroundHeader, 10, true)]
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 2, 0, 0)[Studio::Label(Detail, FStyleColors::Foreground, 9)]
			]
			+ SHorizontalBox::Slot().FillWidth(.41f).VAlign(VAlign_Center).Padding(8, 0, 0, 0)
			[Studio::Label(Right, Live ? FStyleColors::ForegroundHeader : FStyleColors::AccentBlue, 9)];
		const FString Tip = Role.Name.ToString() + TEXT("    /    ") + Source
			+ TEXT("\n类型  ·  绑定时机  ·  数量  ·  丢失策略  ·  可见范围\n") + Contract + TEXT("\n") + Right;
		const bool bLink = !Live && !Role.SourceFile.IsEmpty() && Role.SourceLine > 0;
		TSharedRef<SWidget> Content = Row;
		if (bLink)
		{
			Content = Studio::Click(Row, [this, Role] { if (OnReveal) { OnReveal(Role); } },
				Tip + TEXT("\n点击定位声明    ") + Role.SourceFile, FMargin(10, 4));
		}
		else { Row->SetToolTipText(FText::FromString(Tip)); }
		Report->AddSlot().Padding(0, 2)[Studio::Surface(FStyleColors::Header, Content, bLink ? FMargin(0) : FMargin(10, 4), true)];
	}

	FString SDskRoles::Clock(int32 Host, FName Domain) const
	{
		if (Hosts.IsValidIndex(Host))
		{
			if (const auto* Ms = Hosts[Host].Session.TimesMs.Find(Domain)) { return LexToString(*Ms) + TEXT(" ms"); }
		}
		return TEXT("—");
	}

	void SDskRoles::AddClocks(int32 Host)
	{
		TArray<FName> Domains{ TEXT("Combat"), TEXT("Action"), TEXT("Interaction"), TEXT("Input"), TEXT("Presentation"), TEXT("Replay") };
		if (Hosts.IsValidIndex(Host))
		{
			TArray<FName> Keys;
			Hosts[Host].Session.TimesMs.GetKeys(Keys);
			Keys.Sort(FNameLexicalLess());
			for (const auto Key : Keys) { Domains.AddUnique(Key); }
		}
		for (int32 Start = 0; Start < Domains.Num(); Start += 3)
		{
			auto Row = SNew(SHorizontalBox);
			for (int32 I = Start; I < Start + 3; ++I)
			{
				if (!Domains.IsValidIndex(I)) { Row->AddSlot()[SNullWidget::NullWidget]; continue; }
				const auto Domain = Domains[I];
				Row->AddSlot().FillWidth(1).Padding(I == Start ? 0 : 5, 0, 0, 0)
				[
					Studio::Surface(FStyleColors::Recessed, SNew(SHorizontalBox)
						+ SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)[Studio::Label(Domain.ToString(), FStyleColors::Foreground, 9)]
						+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
						[SNew(STextBlock).ColorAndOpacity(Host < 0 ? FStyleColors::Foreground : FStyleColors::AccentBlue)
							.Font(Studio::Font(10, true)).Text_Lambda([this, Host, Domain] { return FText::FromString(Clock(Host, Domain)); })],
						FMargin(9, 4), true)
				];
			}
			Report->AddSlot().Padding(0, 2)[Row];
		}
	}

	void SDskRoles::Rebuild()
	{
		Report->ClearChildren();
		auto Heading = [&](FString Name, FString Hint, FSlateColor Color)
		{
			Report->AddSlot().Padding(0, 5, 0, 4)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)[Studio::Label(Name, FStyleColors::ForegroundHeader, 11, true)]
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[Studio::Label(Hint, Color, 9, true)]
			];
		};
		if (SetId.IsNone())
		{
			Report->AddSlot()[RolePanel::Note(TEXT("请先打开并校验技能集。"))];
			return;
		}
		if (Hosts.IsEmpty())
		{
			const FString Hint = !bInPIE ? TEXT("未运行 PIE") : !Matching ? TEXT("PIE 中没有匹配的权威组件") : TEXT("匹配的组件没有活动快照");
			Heading(TEXT("角色声明"), TEXT("仅声明    ·    ") + Hint, FStyleColors::AccentOrange);
			Report->AddSlot()[RolePanel::Note(TEXT("点击角色可定位源码。写入表示请求权限，实际占用人和时间由 PIE 报告。"))];
		}
		for (int32 I = 0; I < Hosts.Num(); ++I)
		{
			const auto& Host = Hosts[I];
			const auto& Session = Host.Session;
			Heading(TEXT("PIE    /    ") + Host.Slot.ToString() + TEXT(".") + Session.Handle.ActionId.ToString(),
				FString::Printf(TEXT("实时    ·    v%d    ·    第 %u 代"), Session.Handle.Version, Session.Handle.Generation),
				FStyleColors::AccentGreen);
			Report->AddSlot()[RolePanel::Note(Host.Path + (Host.bSameRevision ? TEXT("") : TEXT("    ·    运行版本与草稿不同")))];
			for (const auto& Role : Session.Declarations) { AddRole(Role, &Session); }
			if (Session.Declarations.IsEmpty()) { Report->AddSlot()[RolePanel::Note(TEXT("本次执行没有显式角色。"))]; }
			AddClocks(I);
		}
		auto Declarations = [&](FString Label, const TArray<FDreamSkillRoleDeclaration>& Roles)
		{
			if (Roles.IsEmpty()) { return; }
			Heading(Label, FString::Printf(TEXT("%d 个声明    ·    来源文件 / 行"), Roles.Num()), FStyleColors::AccentBlue);
			for (const auto& Role : Roles) { AddRole(Role, nullptr); }
		};
		Declarations(TEXT("技能集    /    ") + SetId.ToString(), Shared);
		Declarations(TEXT("动作    /    ") + Selected.ToString(), Local);
		if (!bHasAction || (Shared.IsEmpty() && Local.IsEmpty()))
		{
			Report->AddSlot().Padding(0, 9)[RolePanel::Note(!bHasAction ? TEXT("未选择动作。可从技能列表查看动作声明。")
				: TEXT("当前技能集和动作没有显式角色。"))];
		}
		if (Hosts.IsEmpty())
		{
			Heading(TEXT("时间域"), TEXT("未采样"), FStyleColors::Foreground);
			AddClocks(INDEX_NONE);
		}
	}
}
