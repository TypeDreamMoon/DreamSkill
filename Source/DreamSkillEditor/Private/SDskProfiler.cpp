// Copyright DreamMoon. All Rights Reserved.

#include "SDskProfiler.h"
#include "DskSlate.h"
#include "DreamSkillComponent.h"
#include "DreamSkillEffectProfile.h"
#include "DreamSkillResources.h"
#include "DreamSkillScheduler.h"
#include "DreamSkillProjectile.h"
#include "DreamSkillPresentationComponent.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "HAL/FileManager.h"
#include "Misc/Paths.h"
#include "Rendering/DrawElements.h"
#include "UObject/UObjectIterator.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Input/SSearchBox.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Layout/SWrapBox.h"
#include "Widgets/SLeafWidget.h"

namespace UE::DreamSkill::Editor
{
	namespace ProfileView
	{
		static FSlateColor Tint(int32 I)
		{
			const FSlateColor Palette[] = { FStyleColors::Foreground, FStyleColors::AccentBlue, FStyleColors::AccentGreen,
				FStyleColors::AccentPurple, FStyleColors::AccentRed, FStyleColors::AccentOrange, FStyleColors::AccentPink,
				FStyleColors::AccentYellow, FStyleColors::AccentGreen, FStyleColors::AccentBlue };
			return Palette[I % UE_ARRAY_COUNT(Palette)];
		}

		static FString Label(Profiling::EPhase Phase)
		{
			const TCHAR* Names[] = { TEXT("调度"), TEXT("执行"), TEXT("路由"), TEXT("动画"), TEXT("碰撞"),
				TEXT("弹体"), TEXT("表现"), TEXT("独立空间"), TEXT("资源"), TEXT("网络") };
			static_assert(UE_ARRAY_COUNT(Names) == Profiling::PhaseCount);
			return Names[int32(Phase)];
		}

		static TSharedRef<SWidget> Row(const FString& Name, const FString& Right, const FSlateColor& Color)
		{
			return SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)
				[Studio::Label(Name, Color, 10, true)]
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(5, 0)
				[SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Mono", 9)).Text(FText::FromString(Right))];
		}

		static double Percentile(const TArray<double>& Values, double Fraction)
		{
			return Values.Num() ? Values[FMath::Clamp(FMath::CeilToInt(Values.Num() * Fraction) - 1, 0, Values.Num() - 1)] : 0.;
		}
	}

	class SProfileHistogram final : public SLeafWidget
	{
	public:
		SLATE_BEGIN_ARGS(SProfileHistogram) {}
		SLATE_END_ARGS()
		void Construct(const FArguments&)
		{
			SetToolTipText(TAttribute<FText>::CreateSP(this, &SProfileHistogram::Describe));
		}

		FText Describe() const
		{
			if (!Frames.IsValidIndex(Hover)) { return INVTEXT("最近 240 帧的阶段独占计时。移动鼠标查看单帧。"); }
			const auto& Frame = Frames[Hover];
			FString Text = FString::Printf(TEXT("帧 #%llu    合计 %.4f ms    墙钟 %.2f ms"), Frame.Number, Frame.TotalSelfMs, Frame.IntervalMs);
			for (int32 I = 0; I < Profiling::PhaseCount; ++I)
			{
				const auto& Sample = Frame.Phases[I];
				if (!Sample.Calls) { continue; }
				Text += FString::Printf(TEXT("\n%s    %.4f ms    %u 次    单次最高 %.4f ms"),
					*ProfileView::Label(Profiling::EPhase(I)), Sample.SelfMs, Sample.Calls, Sample.PeakSelfMs);
			}
			return FText::FromString(Text);
		}

		virtual FReply OnMouseMove(const FGeometry& Geo, const FPointerEvent& Event) override
		{
			const double X = Geo.AbsoluteToLocal(Event.GetScreenSpacePosition()).X;
			const double Width = Geo.GetLocalSize().X;
			const int32 Columns = FMath::Max(60, Frames.Num());
			Hover = Width > 0. ? Frames.Num() - Columns + FMath::FloorToInt(X * Columns / Width) : INDEX_NONE;
			Invalidate(EInvalidateWidgetReason::Paint);
			return FReply::Handled();
		}

		virtual void OnMouseLeave(const FPointerEvent& Event) override
		{
			Hover = INDEX_NONE;
			Invalidate(EInvalidateWidgetReason::Paint);
			SLeafWidget::OnMouseLeave(Event);
		}

		double GetRangeMs() const { return Scale; }
		void Update(const TArray<Profiling::FFrame>& Recent)
		{
			Frames.Reset();
			Scale = .01;
			TArray<double> NonZero;
			for (int32 I = FMath::Max(Recent.Num() - 240, 0); I < Recent.Num(); ++I)
			{
				Frames.Add(Recent[I]);
				Scale = FMath::Max(Scale, Recent[I].TotalSelfMs);
				if (Recent[I].TotalSelfMs > 0.) { NonZero.Add(Recent[I].TotalSelfMs); }
			}
			// A single cold hit can cost orders of magnitude more than the steady state.
			// Show clipped columns explicitly and retain exact values in the tooltip and JSON.
			NonZero.Sort();
			Scale = FMath::Min(Scale, FMath::Max(.01, 1.25 * ProfileView::Percentile(NonZero, .95)));
			Invalidate(EInvalidateWidgetReason::Paint);
		}
		virtual FVector2D ComputeDesiredSize(float) const override { return FVector2D(180, 72); }
		virtual int32 OnPaint(const FPaintArgs&, const FGeometry& Geo, const FSlateRect&, FSlateWindowElementList& Out,
			int32 Layer, const FWidgetStyle& Style, bool) const override
		{
			const auto Size = Geo.GetLocalSize();
			const auto* Brush = FCoreStyle::Get().GetBrush(TEXT("GenericWhiteBox"));
			auto Bar = [&](int32 Z, float X, float Y, float W, float H, FSlateColor Color)
			{
				if (W <= 0.f || H <= 0.f) { return; }
				FSlateDrawElement::MakeBox(Out, Layer + Z, Geo.ToPaintGeometry(FVector2f(W, H), FSlateLayoutTransform(FVector2f(X, Y))),
					Brush, ESlateDrawEffect::None, Color.GetColor(Style));
			};
			Bar(0, 0, 0, Size.X, Size.Y, FStyleColors::Background);
			for (int32 I = 1; I <= 3; ++I) { Bar(1, 0, I * Size.Y * .25f, Size.X, 1, FStyleColors::Recessed); }
			const float Width = Size.X / FMath::Max(60, Frames.Num());
			for (int32 I = 0; I < Frames.Num(); ++I)
			{
				const float X = Size.X - Width * (Frames.Num() - I);
				float Y = Size.Y;
				for (int32 P = 0; P < Profiling::PhaseCount; ++P)
				{
					const float H = FMath::Min(Y, float(Frames[I].Phases[P].SelfMs / Scale * double(Size.Y)));
					Y -= H;
					Bar(2, X, Y, Width > 2.f ? Width - 1 : Width, H, ProfileView::Tint(P));
				}
				if (Frames[I].TotalSelfMs > Scale) { Bar(3, X, 0, Width, 3.f, FStyleColors::Foreground); }
				if (I == Hover) { Bar(4, X, 0, 1.f, Size.Y, FStyleColors::AccentBlue); }
			}
			return Layer + 4;
		}
	private:
		TArray<Profiling::FFrame> Frames;
		int32 Hover = INDEX_NONE;
		double Scale = .01;
	};

	void SDskProfiler::Construct(const FArguments&)
	{
		Status = TEXT("计时覆盖本进程游戏线程，阶段去重。上限 600 帧。热点按整个采集期间的键名合并。");
		ChildSlot
		[
			Studio::Surface(FStyleColors::Panel, SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight()
			[
				SNew(SWrapBox).UseAllottedSize(true)
				+ SWrapBox::Slot()
				[
					SNew(SButton).ButtonStyle(&FAppStyle::Get().GetWidgetStyle<FButtonStyle>("PrimaryButton"))
					.IsEnabled_Lambda([this] { return !Profiling::FRecorder::Recording() || Session == Profiling::FRecorder::Recording(); })
					.OnClicked_Lambda([this] { Toggle(); return FReply::Handled(); })
					[SNew(STextBlock).Text_Lambda([this]
					{
						if (!Profiling::FRecorder::Recording()) { return INVTEXT("开始采集"); }
						return Session == Profiling::FRecorder::Recording() ? INVTEXT("停止采集") : INVTEXT("其他工具正在采集");
					})]
				]
				+ SWrapBox::Slot()[Studio::Tool("Icons.Save", TEXT("导出 JSON"), [this] { Export(); }, TEXT("保存已结束帧与热点，实时计数不写入历史。"))]
				+ SWrapBox::Slot().VAlign(VAlign_Center).Padding(6, 0)
				[SNew(SBox).WidthOverride(200)
					[SNew(SSearchBox).HintText(INVTEXT("阶段、动作或判定名"))
						.OnTextChanged_Lambda([this](const FText& Text) { Filter = Text.ToString().TrimStartAndEnd(); Refresh(); })]]
				+ SWrapBox::Slot().VAlign(VAlign_Center).Padding(4, 0)
				[SNew(SCheckBox).IsChecked_Lambda([this] { return bSortByPeak ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
					.OnCheckStateChanged_Lambda([this](ECheckBoxState Value) { bSortByPeak = Value == ECheckBoxState::Checked; Refresh(); })
					[SNew(STextBlock).Text(INVTEXT("峰值排序"))]]
				+ SWrapBox::Slot().VAlign(VAlign_Center).Padding(8, 3)
				[SNew(STextBlock).Font(Studio::Font(10, true)).Text_Lambda([this] { return FText::FromString(Summary); })]
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(2, 6)
			[SNew(STextBlock).AutoWrapText(true).Font(Studio::Font(9)).Text_Lambda([this] { return FText::FromString(Worlds); })]
			+ SVerticalBox::Slot().FillHeight(1)
			[
				SNew(SScrollBox)
				+ SScrollBox::Slot()[SAssignNew(Histogram, SProfileHistogram)]
				+ SScrollBox::Slot().Padding(0, 6)
				[
					SNew(SWrapBox).UseAllottedSize(true)
					+ SWrapBox::Slot().FillEmptySpace(true)[SNew(SBox).MinDesiredWidth(396)[SAssignNew(Phases, SVerticalBox)]]
					+ SWrapBox::Slot().FillEmptySpace(true)[SNew(SBox).MinDesiredWidth(414)[SAssignNew(Hotspots, SVerticalBox)]]
					+ SWrapBox::Slot().FillEmptySpace(true)[SNew(SBox).MinDesiredWidth(305)[SAssignNew(Instances, SVerticalBox)]]
				]
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0, 4)
			[SNew(STextBlock).AutoWrapText(true).Font(Studio::Font(9)).Text_Lambda([this] { return FText::FromString(Status); })],
			FMargin(12, 6))
		];
		Refresh();
	}

	SDskProfiler::~SDskProfiler() { Stop(); }

	void SDskProfiler::Stop()
	{
		if (Session) { Profiling::FRecorder::End(Session); Session = 0; }
	}

	void SDskProfiler::Toggle()
	{
		if (Session) { Stop(); }
		else { Session = Profiling::FRecorder::Begin(); }
		Refresh();
	}

	void SDskProfiler::Export()
	{
		const FString Folder = FPaths::ProjectSavedDir() / TEXT("DreamSkill/Profiles");
		const FString File = Folder / (FGuid::NewGuid().ToString() + TEXT(".json"));
		Status = IFileManager::Get().MakeDirectory(*Folder, true) && Profiling::FRecorder::Export(File)
			? FPaths::ConvertRelativePathToFull(File) : TEXT("没有已完成的采样帧或目标目录不可写。");
	}

	void SDskProfiler::SnapshotWorlds()
	{
		using namespace ProfileView;
		struct FVisit
		{
			FString Name, Value, Tooltip;
			int32 References;
			bool bWaiting;
		};
		TArray<FVisit> Entries;
		int32 Actors = 0, Active = 0, Waiting = 0, Live = 0, Projectiles = 0, Scheduled = 0;
		int32 Leases = 0, Queue = 0;
		int64 Retained = 0, Pinned = 0;
		for (TObjectIterator<UDreamSkillComponent> It; It; ++It)
		{
			if (It->IsRegistered() && It->GetWorld() && It->GetWorld()->IsGameWorld())
			{
				++Actors;
				Active += It->IsActiveSkill();
				Waiting += It->HasPending();
				if (It->IsActiveSkill() || It->HasPending())
				{
					const FDreamSkillSnapshot Sample = It->Snapshot();
					const FString Name = GetNameSafe(It->GetOwner());
					const FString Description = It->HasPending() ? FString(TEXT("等待确认")) :
						FString::Printf(TEXT("%s.%s    %d ms"), *Sample.Slot.ToString(), *Sample.Handle.ActionId.ToString(), Sample.LocalMs);
					Entries.Add(FVisit{Name, Description, It->GetPathName(), 0, It->HasPending()});
				}
			}
		}
		for (TObjectIterator<ADreamSkillProjectileActor> It; It; ++It)
		{
			if (!It->IsActorBeingDestroyed() && It->GetWorld() && It->GetWorld()->IsGameWorld()) { ++Projectiles; }
		}
		for (TObjectIterator<UDreamSkillPresentationComponent> It; It; ++It)
		{
			if (!It->IsRegistered() || !It->GetWorld() || !It->GetWorld()->IsGameWorld()) { continue; }
			Live += It->IsPlaying();
			const int32 Held = It->NumHeldCues(), Preloads = It->NumPreloads();
			if (Held || Preloads || It->IsPlaying())
			{
				Entries.Add(FVisit{GetNameSafe(It->GetOwner()),
					FString::Printf(TEXT("预载 %d    持有 %d"), Preloads, Held),
					FString::Printf(TEXT("%s\n绑定 %d    缺失 %d    正在演出 %s"), *It->GetPathName(), It->Assets.Num(),
						It->MissingAssets(), It->IsPlaying() ? TEXT("是") : TEXT("否")), Held + Preloads, false});
			}
		}
		for (TObjectIterator<UDreamSkillScheduler> It; It; ++It)
		{
			if (It->GetWorld() && It->GetWorld()->IsGameWorld()) { Scheduled += It->NumScheduled(); }
		}
		for (TObjectIterator<UDreamSkillResources> It; It; ++It)
		{
			if (!It->GetWorld() || !It->GetWorld()->IsGameWorld()) { continue; }
			const auto Metrics = It->Stats();
			Retained += Metrics.RetainedBytes;
			Pinned += Metrics.PinnedBytes;
			Leases += Metrics.Leases;
			Queue += Metrics.Queued + Metrics.Loading;
		}
		Entries.Sort([](const FVisit& A, const FVisit& B)
		{
			if (A.bWaiting != B.bWaiting) { return A.bWaiting; }
			if (A.References != B.References) { return A.References > B.References; }
			return A.Name < B.Name;
		});
		Instances->ClearChildren();
		Instances->AddSlot().AutoHeight().Padding(6, 3)
			[Row(FString::Printf(TEXT("实时实例   %d / %d"), FMath::Min(10, Entries.Num()), Entries.Num()), TEXT("动作或资源引用"), FStyleColors::Foreground)];
		for (int32 I = 0; I < FMath::Min(10, Entries.Num()); ++I)
		{
			const auto& Entry = Entries[I];
			const FString Short = Entry.Name.Len() > 19 ? Entry.Name.Left(12) + TEXT("…") + Entry.Name.Right(6) : Entry.Name;
			auto Line = Row(Short, Entry.Value, Entry.bWaiting ? FStyleColors::AccentYellow : FStyleColors::Foreground);
			Line->SetToolTipText(FText::FromString(Entry.Tooltip + TEXT("\n") + Entry.Value));
			Instances->AddSlot().AutoHeight().Padding(6, 2)[Line];
		}
		if (Entries.IsEmpty())
		{
			Instances->AddSlot().AutoHeight().Padding(6, 2)[Studio::Label(TEXT("当前无活跃动作与预载引用"), FStyleColors::Foreground, 10)];
		}
		Worlds = FString::Printf(TEXT("实时    ·    宿主 %d    活跃 %d    等待 %d    调度 %d    弹体 %d    演出 %d    |    加载 %d    租约 %d    估算持有 %.2f MiB    缓存 %.2f MiB"),
			Actors, Active, Waiting, Scheduled, Projectiles, Live, Queue, Leases, Pinned / 1048576., Retained / 1048576.);
	}

	bool SDskProfiler::MatchesHotspot(const Profiling::FHotspot& Item) const
	{
		return Filter.IsEmpty() || Item.Key.ToString().Contains(Filter) || ProfileView::Label(Item.Phase).Contains(Filter)
			|| Profiling::FRecorder::Name(Item.Phase).Contains(Filter);
	}

	void SDskProfiler::Refresh()
	{
		using namespace ProfileView;
		uint64 Count = 0, Dropped = 0;
		Profiling::FRecorder::Read(Samples, Items, Count, Dropped);
		Histogram->Update(Samples);
		TArray<double> Values;
		for (const auto& Frame : Samples) { Values.Add(Frame.TotalSelfMs); }
		Values.Sort();
		Summary = Samples.IsEmpty() ? TEXT("等待采集    ·    运行 PIE 或战斗沙盒后观察曲线")
			: FString::Printf(TEXT("CPU  %.3f ms 中位    %.3f ms P95    %.3f ms 峰值    ·    %d / %llu 帧"),
				Percentile(Values, .5), Percentile(Values, .95), Values.Last(), Samples.Num(), Count);
		if (!Samples.IsEmpty()) { Summary += FString::Printf(TEXT("    ·    图顶 %.3f ms，白标超出"), Histogram->GetRangeMs()); }
		Phases->ClearChildren();
		Hotspots->ClearChildren();
		Phases->AddSlot().AutoHeight().Padding(6, 3)[Row(TEXT("阶段 · 独占 ms"), TEXT("次数     P50     P95    单次峰值"), FStyleColors::Foreground)];
		if (bSortByPeak)
		{
			Items.StableSort([](const Profiling::FHotspot& A, const Profiling::FHotspot& B) { return A.PeakSelfMs > B.PeakSelfMs; });
		}
		Matches = 0;
		for (const auto& Item : Items) { Matches += MatchesHotspot(Item) ? 1 : 0; }
		Hotspots->AddSlot().AutoHeight().Padding(6, 3)[Row(FString::Printf(TEXT("会话热点   %d / %d"), FMath::Min(10, Matches), Matches),
			TEXT("次数    累计 ms    峰值 ms    峰值帧"), FStyleColors::Foreground)];
		for (int32 I = 0; I < Profiling::PhaseCount; ++I)
		{
			Values.Reset();
			uint64 Calls = 0;
			double Peak = 0;
			for (const auto& Frame : Samples)
			{
				const auto& Stage = Frame.Phases[I];
				Calls += Stage.Calls;
				Values.Add(Stage.SelfMs);
				Peak = FMath::Max(Peak, Stage.PeakSelfMs);
			}
			Values.Sort();
			Phases->AddSlot().AutoHeight().Padding(6, 2)[Row(Label(Profiling::EPhase(I)),
				FString::Printf(TEXT("%7llu   %7.3f   %7.3f   %7.3f"), Calls, Percentile(Values, .5), Percentile(Values, .95), Peak), Tint(I))];
		}
		int32 Shown = 0;
		for (const auto& Hot : Items)
		{
			if (!MatchesHotspot(Hot)) { continue; }
			auto Line = Row(Label(Hot.Phase) + TEXT("    /    ") + Hot.Key.ToString(),
				FString::Printf(TEXT("%7lld   %8.3f   %8.3f   #%6llu"), Hot.Calls, Hot.SelfMs, Hot.PeakSelfMs, Hot.PeakFrame), Tint(int32(Hot.Phase)));
			Line->SetToolTipText(FText::FromString(FString::Printf(TEXT("%s    ·    单帧最多 %u 次，首次出现在帧 #%llu。相同键名合并计算。"),
				*Hot.Key.ToString(), Hot.MaxCallsPerFrame, Hot.BusiestFrame)));
			Hotspots->AddSlot().AutoHeight().Padding(6, 2)[Line];
			if (++Shown == 10) { break; }
		}
		if (!Shown)
		{
			Hotspots->AddSlot().AutoHeight().Padding(6, 2)
			[Studio::Label(Filter.IsEmpty() ? TEXT("尚未记录带名称的调用") : TEXT("没有匹配的热点"), FStyleColors::Foreground, 10)];
		}
		TArray<Profiling::FEffectSample> Effects;
		uint64 Missing = 0;
		Profiling::FEffectProfile::Read(Effects, Missing);
		if (!Effects.IsEmpty())
		{
			Hotspots->AddSlot().AutoHeight().Padding(6, 6)
			[Row(TEXT("Niagara · GPU 模拟"), TEXT("调度    累计 ms    峰值 ms"), FStyleColors::Foreground)];
			for (int32 I = 0; I < FMath::Min(8, Effects.Num()); ++I)
			{
				const auto& FX = Effects[I];
				Hotspots->AddSlot().AutoHeight().Padding(6, 2)
				[Row(FPaths::GetBaseFilename(FX.System.ToString()), FX.Dispatches ?
					FString::Printf(TEXT("%7llu   %8.3f   %8.3f"), FX.Dispatches, FX.TotalUs * .001, FX.PeakUs * .001)
					: FString(TEXT("尚无 GPU 调度样本")), FStyleColors::AccentYellow)];
			}
			if (Missing) { Hotspots->AddSlot().AutoHeight()[Row(TEXT("未归属的特效采样"), LexToString(Missing), FStyleColors::Foreground)]; }
		}
		if (Dropped > 0) { Status = FString::Printf(TEXT("热点名称已达上限。%llu 次额外调用只进入阶段统计。"), Dropped); }
	}

	void SDskProfiler::Tick(const FGeometry& Geo, double Now, float Delta)
	{
		SCompoundWidget::Tick(Geo, Now, Delta);
		if (Now >= InspectAt) { InspectAt = Now + 1.; SnapshotWorlds(); }
		if (Now >= UpdateAt) { UpdateAt = Now + .25; Refresh(); }
	}
}
