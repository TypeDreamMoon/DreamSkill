// Copyright DreamMoon. All Rights Reserved.

#include "SDskPair.h"
#include "DskSlate.h"
#include "Animation/AnimSequence.h"
#include "AssetRegistry/AssetData.h"
#include "AssetCompilingManager.h"
#include "Engine/SkeletalMesh.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "PropertyCustomizationHelpers.h"
#include "Widgets/Input/SSpinBox.h"

namespace UE::DreamSkill::Editor
{
	bool SDskPair::LoadExample()
	{
		if (!Binding) { return false; }
		if (!FModuleManager::Get().IsModuleLoaded(TEXT("AnimationData")))
		{
			Issue = TEXT("试用模板角色需要启用 Animation Data 及 Control Rig。");
			if (OnMessage) { OnMessage(Issue); }
			return false;
		}
		const FString Root = TEXT("/Game/Characters/");
		const FString Path = FPaths::ConvertRelativePathToFull(FPaths::RootDir() / TEXT("Templates/TemplateResources/High/Characters/Content/"));
		TRefCountPtr<UE::PackageName::IMountPoint> Mount;
		if (!FPackageName::MountPointExists(Root) && !FPaths::DirectoryExists(FPaths::ProjectContentDir() / TEXT("Characters"))
			&& FPaths::FileExists(Path / TEXT("Mannequins/Meshes/SKM_Manny_Simple.uasset")))
		{
			Mount = FPackageName::RegisterMountPoint(Root, Path);
		}
		ON_SCOPE_EXIT { if (Mount) { FPackageName::UnRegisterMountPoint(Mount); } };
		auto Load = [&](const TCHAR* Name, UClass* Type) -> UObject*
		{
			const FString Asset = Root + TEXT("Mannequins/") + Name;
			return FPackageName::DoesPackageExist(Asset)
				? StaticLoadObject(Type, nullptr, *(Asset + TEXT(".") + FPaths::GetBaseFilename(Asset))) : nullptr;
		};
		auto* Manny = Cast<USkeletalMesh>(Load(TEXT("Meshes/SKM_Manny_Simple"), USkeletalMesh::StaticClass()));
		auto* Quinn = Cast<USkeletalMesh>(Load(TEXT("Meshes/SKM_Quinn_Simple"), USkeletalMesh::StaticClass()));
		auto* Idle = Cast<UAnimSequence>(Load(TEXT("Anims/Unarmed/MM_Idle"), UAnimSequence::StaticClass()));
		if (!Manny || !Quinn || !Idle || !Idle->GetSkeleton() || Manny->GetSkeleton() != Idle->GetSkeleton()
			|| Quinn->GetSkeleton() != Idle->GetSkeleton() || Idle->IsValidAdditive())
		{
			Issue = TEXT("未找到兼容的 Manny、Quinn 和 MM_Idle。请在属性中选择网格和可选基础序列。");
			if (OnMessage) { OnMessage(Issue); }
			return false;
		}
		Templates[0].Reset(Manny);
		Templates[1].Reset(Quinn);
		Templates[2].Reset(Idle);
		TArray<UObject*> Assets{ Manny, Quinn, Idle };
		FAssetCompilingManager::Get().FinishCompilationForObjects(Assets);
		for (auto& Entry : Bindings)
		{
			// Opening a set visits the alphabetically first action before the requested example.
			auto& Setup = Entry.Value;
			if (Setup != Binding && (Setup->Mesh[0].IsValid() || Setup->Mesh[1].IsValid())) { continue; }
			for (int32 I = 0; I < 2; ++I)
			{
				Setup->Mesh[I].Reset(Templates[I].Get());
				Setup->Sequence[I].Reset(Idle);
			}
		}
		Resume();
		Frame();
		if (!bSampled && OnMessage) { OnMessage(Issue); }
		return bSampled;
	}

	void SDskPair::Bind(int32 Index, bool bMesh, UObject* Asset)
	{
		if (!Binding) { return; }
		auto* Mesh = bMesh ? Cast<USkeletalMesh>(Asset) : Source(Index).Mesh;
		auto* Seq = bMesh ? Source(Index).Sequence : Cast<UAnimSequence>(Asset);
		if (Seq && (!Mesh || Seq->GetSkeleton() != Mesh->GetSkeleton() || Seq->IsValidAdditive()))
		{
			if (!bMesh)
			{
				if (OnMessage) { OnMessage(TEXT("请选择与该网格骨架一致的非叠加序列。")); }
				return;
			}
			Seq = nullptr;
		}
		Binding->Mesh[Index].Reset(Mesh);
		Binding->Sequence[Index].Reset(Seq);
		Sample(PositionMs);
		if (bMesh) { Frame(); }
	}

	void SDskPair::Bake()
	{
		if (!bSampled || !Binding || Hold[0] >= 0 || Hold[1] >= 0) { return; }
		FString Summary, Error;
		const bool bOK = BakePairPose(Current, Source(0), Source(1), TEXT("/Game/DreamSkill/Paired"), Summary, Error);
		if (OnMessage) { OnMessage(bOK ? Summary : TEXT("烘焙失败    ·    ") + Error); }
	}

	FString SDskPair::Measurement() const
	{
		if (!bSampled) { return Issue; }
		return FString::Printf(TEXT("%.2f cm    /    %.1f°    ·    IK %.0f%%"), Pose.DistanceCm, Pose.AngleDeg, Pose.Weight * 100.f);
	}

	TSharedRef<SWidget> SDskPair::Toolbar()
	{
		auto Row = SNew(SHorizontalBox);
		Row->AddSlot().AutoWidth().VAlign(VAlign_Center).Padding(4, 0, 8, 0)[Studio::Glyph("Duel", FStyleColors::AccentBlue)];
		for (FName Mark : { FName(TEXT("Align")), FName(TEXT("Contact")), FName(TEXT("Commit")), FName(TEXT("Release")) })
		{
			Row->AddSlot().FillWidth(1).VAlign(VAlign_Center)
			[
				Studio::Click(SNew(STextBlock).Font(Studio::Font(9, true)).OverflowPolicy(ETextOverflowPolicy::Ellipsis)
					.Text_Lambda([this, Mark]
					{
						return FText::FromString(FString::Printf(TEXT("%s  %d"), *Mark.ToString(), Current.Markers.FindRef(Mark)));
					})
					.ColorAndOpacity_Lambda([this, Mark]
					{
						return PositionMs == Current.Markers.FindRef(Mark) ? FStyleColors::AccentOrange : FStyleColors::ForegroundHeader;
					}), [this, Mark] { if (OnJump) { OnJump(Current.Markers.FindRef(Mark)); } },
					TEXT("跳到同步标记，单位为毫秒"), FMargin(5, 5))
			];
		}
		Row->AddSlot().AutoWidth()[Studio::Tool("Icons.Visible", TEXT("辅助线"), [this] { bGuides = !bGuides; Sample(PositionMs); },
			TEXT("拖动紫色脚点移动伙伴，黄色箭尖调整朝向。蓝线为 IK 修正，接触点连线显示剩余偏差。"))];
		Row->AddSlot().AutoWidth()[Studio::Tool("Icons.Refresh", TEXT("复位"), [this] { Frame(); }, TEXT("重新取景"))];
		return SNew(SBox).Visibility_Lambda([this] { return Binding ? EVisibility::Visible : EVisibility::Collapsed; })
			[Studio::Surface(FStyleColors::Header, Row, FMargin(5, 3))];
	}

	TSharedRef<SWidget> SDskPair::Footer()
	{
		auto Row = SNew(SHorizontalBox);
		for (int32 I = 0; I < 2; ++I)
		{
			Row->AddSlot().FillWidth(1)
			[
				Studio::Click(SNew(STextBlock).Font(Studio::Font(9, true)).OverflowPolicy(ETextOverflowPolicy::Ellipsis)
					.ColorAndOpacity(I ? FStyleColors::AccentPurple : FStyleColors::AccentBlue)
					.Text_Lambda([this, I]
					{
						const FName Name = I ? Current.Pair.Receiver : Current.Pair.Initiator;
						return FText::FromString(FString::Printf(TEXT("%s   %d ms   %s"), *Name.ToString(), Time(I),
							Hold[I] < 0 ? TEXT("固定") : TEXT("已固定")));
					}), [this, I] { ToggleHold(I); }, TEXT("固定或释放这一方的采样时间，然后拖动时间轴检查另一方"), FMargin(6, 5))
			];
		}
		Row->AddSlot().AutoWidth()[Studio::Tool("Icons.Link", TEXT("同步"), [this] { Resume(); }, TEXT("双方恢复到当前播放头"))];
		Row->AddSlot().AutoWidth().VAlign(VAlign_Center).Padding(8, 0, 4, 0)
		[
			SNew(STextBlock).Font(Studio::Font(9, true))
				.Text_Lambda([this] { return FText::FromString(Measurement()); })
				.ColorAndOpacity_Lambda([this] { return Pose.bReachable ? FStyleColors::AccentGreen : FStyleColors::AccentOrange; })
				.ToolTipText(INVTEXT("两个接触坐标系的位置、朝向误差和约束权重。仅预览骨骼姿态。"))
		];
		return SNew(SBox).Visibility_Lambda([this] { return bSampled ? EVisibility::Visible : EVisibility::Collapsed; })
			[Studio::Surface(FStyleColors::Header, Row, FMargin(4, 3))];
	}

	TSharedRef<SWidget> SDskPair::Inspector(TFunction<void()> Show)
	{
		auto Panel = SNew(SVerticalBox);
		Panel->AddSlot().AutoHeight()
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth()[Studio::Tool("Icons.Visible", TEXT("双人交互"), MoveTemp(Show), TEXT("切换到共用视口"), FStyleColors::AccentBlue)]
			+ SHorizontalBox::Slot().AutoWidth()[Studio::Tool("Icons.Refresh", TEXT("UE 模板人偶"), [this] { LoadExample(); },
				TEXT("将当前动作的两个预览网格和基础序列替换为 Manny、Quinn 和 MM_Idle"))]
			+ SHorizontalBox::Slot().FillWidth(1).HAlign(HAlign_Right)
			[
				SNew(SBox).IsEnabled_Lambda([this] { return bSampled && Hold[0] < 0 && Hold[1] < 0; })
				[Studio::Surface(FStyleColors::SelectParent, Studio::Tool("Icons.Save", TEXT("成对烘焙"), [this] { Bake(); },
					TEXT("双方同步时可用。写入 /Game/DreamSkill/Paired 下的两个新动画资产，保留原序列。"), FStyleColors::AccentBlue), 0, true)]
			]
		];
		for (int32 I = 0; I < 2; ++I)
		{
			const auto& Pair = Current.Pair;
			const auto Role = I ? Pair.Receiver : Pair.Initiator;
			const auto PoseName = I ? Pair.ReceiverPose : Pair.InitiatorPose;
			const auto Tint = I ? FStyleColors::AccentPurple : FStyleColors::AccentBlue;
			Panel->AddSlot().AutoHeight().Padding(0, 6, 0, 2)
				[Studio::Label(Role.ToString() + TEXT("     /     ") + PoseName.ToString(), Tint, 10, true)];
			auto Assets = SNew(SHorizontalBox);
			for (bool bMesh : { true, false })
			{
				Assets->AddSlot().FillWidth(1).Padding(0, 0, bMesh ? 6 : 0, 0)
				[
					SNew(SObjectPropertyEntryBox).DisplayThumbnail(false)
					.AllowedClass(bMesh ? USkeletalMesh::StaticClass() : UAnimSequence::StaticClass())
					.ObjectPath_Lambda([this, I, bMesh]
					{
						if (!Binding) { return FString(); }
						const UObject* Asset = bMesh ? Binding->Mesh[I].Get() : Binding->Sequence[I].Get();
						return Asset ? Asset->GetPathName() : FString();
					})
					.OnObjectChanged_Lambda([this, I, bMesh](const FAssetData& Asset) { Bind(I, bMesh, Asset.GetAsset()); })
				];
			}
			Panel->AddSlot().AutoHeight()[Assets];
		}
		Panel->AddSlot().AutoHeight().Padding(0, 10, 0, 4)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)[Studio::Label(TEXT("相对站位   /   cm、度"), FStyleColors::ForegroundHeader, 10, true)]
			+ SHorizontalBox::Slot().AutoWidth()[Studio::Tool("Icons.Link", TEXT("求解对齐"), [this] { Align(); },
				TEXT("按距离、朝向和高度限制重新求解接触站位，仅影响当前动作的预览与烘焙"))]
			+ SHorizontalBox::Slot().AutoWidth()[Studio::Tool("Icons.Refresh", TEXT("初始"), [this] { ResetPlacement(); })]
		];
		auto Position = SNew(SHorizontalBox);
		const TCHAR* Labels[] = { TEXT("X"), TEXT("Y"), TEXT("Z"), TEXT("朝向") };
		for (int32 I = 0; I < 4; ++I)
		{
			Position->AddSlot().AutoWidth().VAlign(VAlign_Center).Padding(3, 0, 4, 0)[Studio::Label(Labels[I], FStyleColors::Foreground, 9)];
			Position->AddSlot().FillWidth(1)
			[
				SNew(SSpinBox<double>).Delta(.5).LinearDeltaSensitivity(2).MaxFractionalDigits(1)
				.Value_Lambda([this, I] { return !Binding ? 0. : I < 3 ? Binding->Offset[I] : Binding->Yaw; })
				.OnValueChanged_Lambda([this, I](double Value)
				{
					if (!Binding || !FMath::IsFinite(Value)) { return; }
					if (I < 3) { Binding->Offset[I] = FMath::Clamp(Value, -5000., 5000.); }
					else { Binding->Yaw = FRotator::NormalizeAxis(Value); }
					Sample(PositionMs);
				})
			];
		}
		Panel->AddSlot().AutoHeight()[Position];
		Panel->AddSlot().AutoHeight().Padding(0, 5, 0, 0)
			[Studio::Label(TEXT("视口拖动    ·    紫色脚点移动   /   黄色箭尖转向   /   Esc 取消"), FStyleColors::Foreground, 9)];
		Panel->AddSlot().AutoHeight().Padding(0, 9, 0, 3)
		[
			Studio::Surface(FStyleColors::Header, SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight()
				[Studio::Label(Current.Pair.FromBone.ToString() + TEXT("    →    ") + Current.Pair.ToBone.ToString(), FStyleColors::ForegroundHeader, 10, true)]
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 4, 0, 0)
				[SNew(STextBlock).Font(Studio::Font(9)).AutoWrapText(true).ColorAndOpacity(FStyleColors::Foreground)
					.Text_Lambda([this]
					{
						return FText::FromString((bSampled ? TEXT("接触误差    ") + Measurement() : FString(TEXT("等待姿态")))
							+ TEXT("    ·    预览不触发结算"));
					})], FMargin(9, 6), true)
		];
		return Panel;
	}
}
