// Copyright DreamMoon. All Rights Reserved.

#include "SDskPreview.h"
#include "DskSlate.h"
#include "Components/PoseableMeshComponent.h"
#include "Animation/AnimSequence.h"
#include "Engine/SkeletalMesh.h"
#include "PropertyCustomizationHelpers.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SSpinBox.h"
#include "Widgets/Layout/SExpandableArea.h"
#include "Widgets/Layout/SScrollBox.h"

namespace UE::DreamSkill::Editor
{
	TSharedRef<SWidget> SDskPreview::SparringPanel()
	{
		auto Panel = SNew(SVerticalBox);
		auto Layout = SNew(SHorizontalBox);
		const TCHAR* Presets[] = { TEXT("单人"), TEXT("1 对 1"), TEXT("1 对 2"), TEXT("1 对 3") };
		for (int32 N = 0; N <= FDskSparring::Capacity; ++N)
		{
			Layout->AddSlot().FillWidth(1).Padding(1, 0)
			[
				Studio::Click(SNew(SBorder).Padding(FMargin(2, 5)).BorderImage(&Studio::Round).HAlign(HAlign_Center)
					.BorderBackgroundColor_Lambda([this, N] { return (Arena->bEnabled ? Arena->Count : 0) == N ?
						FStyleColors::SelectInactive : FStyleColors::Header; })
					[Studio::Label(Presets[N], FStyleColors::ForegroundHeader, 9, true)],
					[this, N] { UpdatePartners(N, !Arena->bEnabled); })
			];
		}
		Panel->AddSlot().AutoHeight().Padding(0, 0, 0, 6)[Layout];
		Panel->AddSlot().AutoHeight()
		[
			SNew(STextBlock).Font(Studio::Font(9)).ColorAndOpacity(FStyleColors::Foreground).AutoWrapText(true)
				.Visibility_Lambda([this] { return Arena->bEnabled ? EVisibility::Collapsed : EVisibility::Visible; })
				.Text(INVTEXT("选择人数开始预览。对手按当前动作的首个攻击挂点站位，拖动时间轴查看每次命中。"))
		];
		auto Controls = SNew(SVerticalBox).Visibility_Lambda([this] { return Arena->bEnabled ? EVisibility::Visible : EVisibility::Collapsed; });
		Panel->AddSlot().AutoHeight()[Controls];
		for (int32 I = 0; I < FDskSparring::Capacity; ++I)
		{
			Controls->AddSlot().AutoHeight().Padding(0, 1)
			[
				SNew(SBox).Visibility_Lambda([this, I] { return I < Arena->Count ? EVisibility::Visible : EVisibility::Collapsed; })
				[
					Studio::Click(SNew(SBorder).Padding(FMargin(8, 5)).BorderImage(&Studio::Round)
						.BorderBackgroundColor_Lambda([this, I] { return Arena->Active == I ? FStyleColors::SelectParent : FStyleColors::Recessed; })
						[
							SNew(SHorizontalBox)
							+ SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 8, 0)[Studio::Label(FString::Printf(TEXT("对手 %d"), I+1), FStyleColors::AccentBlue, 9, true)]
							+ SHorizontalBox::Slot().FillWidth(1)
							[
								SNew(STextBlock).Font(Studio::Font(9)).OverflowPolicy(ETextOverflowPolicy::Ellipsis)
								.ColorAndOpacity_Lambda([this, I] { return Arena->States.IsValidIndex(I) && Arena->States[I].bReacting ? FStyleColors::AccentOrange : FStyleColors::Foreground; })
								.Text_Lambda([this, I] { return Arena->States.IsValidIndex(I) ? FText::FromString(Arena->States[I].Label) : INVTEXT("等待采样"); })
							]
						], [this, I] { Arena->Active = I; UpdatePartners(Arena->Count, false, false); }, TEXT("选中此对手，编辑站位、外观和动作，作为镜头目标"))
				]
			];
		}
		Controls->AddSlot().AutoHeight().Padding(2, 2)
		[
			SNew(STextBlock).Font(Studio::Font(9)).ColorAndOpacity(FStyleColors::AccentOrange)
				.Visibility_Lambda([this] { return Arena->bMirror && Arena->Received.Count ? EVisibility::Visible : EVisibility::Collapsed; })
				.Text_Lambda([this] { return FText::FromString(FString::Printf(TEXT("主角受击  × %d    ·    %.0f ms"), Arena->Received.Count, Arena->Received.LastMs)); })
		];
		Controls->AddSlot().AutoHeight().Padding(2, 2)
		[
			SNew(STextBlock).Font(Studio::Font(9)).ColorAndOpacity(FStyleColors::Warning).AutoWrapText(true)
			.Visibility_Lambda([this] { return Arena->Diagnostic.IsEmpty() ? EVisibility::Collapsed : EVisibility::Visible; })
			.Text_Lambda([this] { return FText::FromString(Arena->Diagnostic); })
		];
		Controls->AddSlot().AutoHeight()
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth()[Studio::Tool("Icons.Refresh", TEXT("重新站位"), [this] { UpdatePartners(Arena->Count, true); }, TEXT("按攻击方向重置所有对手的位置"))]
			+ SHorizontalBox::Slot().AutoWidth()[Studio::Tool("Icons.Visible", TEXT("取景"), [this] { UpdatePartners(Arena->Count); })]
			+ SHorizontalBox::Slot().AutoWidth().Padding(4, 0)
			[
				SNew(SCheckBox).IsChecked_Lambda([this]{ return Arena->bCapsules ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
					.OnCheckStateChanged_Lambda([this](ECheckBoxState Value) { Arena->bCapsules = Value == ECheckBoxState::Checked; InvalidateShape(); })
					[Studio::Label(TEXT("胶囊"), FStyleColors::Foreground, 9)]
			]
		];
		auto Row = [](FString Key, TSharedRef<SWidget> Input)
		{
			return SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
				[SNew(SBox).WidthOverride(83)[Studio::Label(Key, FStyleColors::Foreground, 9)]]
				+ SHorizontalBox::Slot().FillWidth(1)[Input];
		};
		auto Number = [this](auto Read, auto Set, double Min, double Max)
		{
			return SNew(SSpinBox<double>).MinValue(Min).MaxValue(Max).Delta(1.).LinearDeltaSensitivity(2)
				.MaxFractionalDigits(1)
				.Value_Lambda([this, Read] { return double(Read(Arena->Partners[Arena->Active])); })
				.OnValueChanged_Lambda([this, Set, Min, Max](double Value)
				{
					if (!FMath::IsFinite(Value)) { return; }
					Set(Arena->Partners[Arena->Active], FMath::Clamp(Value, Min, Max));
					UpdatePartners(Arena->Count, false, false);
				});
		};
		Controls->AddSlot().AutoHeight().Padding(2, 4)
			[SNew(STextBlock).Font(Studio::Font(10, true)).Text_Lambda([this]{ return FText::FromString(FString::Printf(TEXT("对手 %d    /    站位与动作"), Arena->Active+1)); })];
		Controls->AddSlot().AutoHeight().Padding(2, 2)[Row(TEXT("前向距离 cm"), Number(
			[](const auto& P){return P.Offset.X;}, [](auto& P,double V){P.Offset.X=V;}, 0., 5000.))];
		Controls->AddSlot().AutoHeight().Padding(2, 2)[Row(TEXT("横向偏移 cm"), Number(
			[](const auto& P){return P.Offset.Y;}, [](auto& P,double V){P.Offset.Y=V;}, -2000., 2000.))];
		Controls->AddSlot().AutoHeight().Padding(2, 5)
		[
			SNew(SCheckBox).IsChecked_Lambda([this]{ return Arena->bMirror ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
				.OnCheckStateChanged_Lambda([this](ECheckBoxState Value)
				{
					Arena->bMirror = Value == ECheckBoxState::Checked;
					UpdatePartners(Arena->Count, false, false);
				})
				[Studio::Label(TEXT("选中对手延迟施放同一动作"), FStyleColors::ForegroundHeader, 9)]
		];
		Controls->AddSlot().AutoHeight().Padding(2, 2)
		[
			SNew(SBox).Visibility_Lambda([this] { return Arena->bMirror ? EVisibility::Visible : EVisibility::Collapsed; })
			[Row(TEXT("延迟 ms"), Number([this](const auto&){return Arena->DelayMs;}, [this](auto&, double V){Arena->DelayMs=FMath::RoundToInt(V);}, 0., 5000.))]
		];
		auto Advanced = SNew(SVerticalBox);
		Advanced->AddSlot().AutoHeight().Padding(2, 2)[Row(TEXT("半径 cm"), Number(
			[](const auto& P){return P.Radius;}, [](auto& P,double V){P.Radius=FMath::Min(P.HalfHeight,V);}, 1., 300.))];
		Advanced->AddSlot().AutoHeight().Padding(2, 2)[Row(TEXT("半高 cm"), Number(
			[](const auto& P){return P.HalfHeight;}, [](auto& P,double V){P.HalfHeight=FMath::Max(P.Radius,V);}, 1., 500.))];
		for (int32 Field = 0; Field < 3; ++Field)
		{
			const TCHAR* Label = Field == 0 ? TEXT("骨骼网格") : Field == 1 ? TEXT("待机序列") : TEXT("受击序列");
			Advanced->AddSlot().AutoHeight().Padding(2, 2)
			[
				Row(Label, SNew(SObjectPropertyEntryBox).DisplayThumbnail(false).DisplayBrowse(false)
					.AllowedClass(Field == 0 ? USkeletalMesh::StaticClass() : UAnimSequence::StaticClass())
					.ObjectPath_Lambda([this, Field]
					{
						const auto& P = Arena->Partners[Arena->Active];
						const UObject* Asset = Field == 0 ? static_cast<UObject*>(P.Mesh ? P.Mesh.Get() : Arena->DefaultMesh()) :
							Field == 1 ? (P.Idle ? P.Idle.Get() : Arena->DefaultIdle()) : (P.Flinch ? P.Flinch.Get() : Arena->DefaultFlinch());
						return Asset ? Asset->GetPathName() : FString();
					})
					.OnObjectChanged_Lambda([this, Field](const FAssetData& Data)
					{
						auto& P = Arena->Partners[Arena->Active];
						if (!Field) { P.Mesh.Reset(Cast<USkeletalMesh>(Data.GetAsset())); }
						else
						{
							auto* Sequence = Cast<UAnimSequence>(Data.GetAsset());
							if (Sequence)
							{
								const auto* Target = Arena->Target();
								if (Target && Target->GetSkinnedAsset() && Sequence->GetSkeleton() != Target->GetSkinnedAsset()->GetSkeleton())
								{
									Arena->Diagnostic = TEXT("请为该对手选择相同骨架的动画序列。");
									return;
								}
							}
							if (Field == 1) { P.Idle.Reset(Sequence); }
							else { P.Flinch.Reset(Sequence); }
						}
						UpdatePartners(Arena->Count, false, false);
					}))
			];
		}
		Controls->AddSlot().AutoHeight().Padding(0, 6)
		[
			SNew(SExpandableArea).InitiallyCollapsed(true).AllowAnimatedTransition(false)
				.BorderImage(&Studio::Round).BorderBackgroundColor(FStyleColors::Header)
				.HeaderContent()[Studio::Label(TEXT("角色资源与碰撞尺寸"), FStyleColors::ForegroundHeader, 9, true)]
				.BodyContent()[Advanced]
		];
		Controls->AddSlot().AutoHeight().Padding(3, 4)
		[
			SNew(STextBlock).AutoWrapText(true).Font(Studio::Font(9)).ColorAndOpacity(FStyleColors::Foreground)
				.Text(INVTEXT("按编排好的动作与静态胶囊预估接触。双方招式按时间表独立执行，受击不取消出招。结果不扣血、不写入角色资产。"))
		];
		return Studio::Surface(FStyleColors::Panel, SNew(SScrollBox) + SScrollBox::Slot()[Panel], FMargin(8, 6));
	}
}
