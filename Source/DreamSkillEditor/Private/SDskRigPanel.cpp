// Copyright DreamMoon. All Rights Reserved.

#include "SDskRigPanel.h"
#include "DskSlate.h"
#include "DskWorkspace.h"
#include "DreamSkillCameraSampler.h"
#include "InputCoreTypes.h"
#include "Rendering/DrawElements.h"
#include "Widgets/Input/SSpinBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/SLeafWidget.h"
#include <type_traits>

namespace UE::DreamSkill::Editor
{
	namespace RigUI
	{
		using FCameraKey = FDreamSkillCameraKey;
		struct FChannel
		{
			const TCHAR* Name;
			float FCameraKey::*Value;
			float Min, Max, Margin;
			int32 Axis = INDEX_NONE;

			float Read(const FCameraKey& Key) const
			{
				if (Value) { return Key.*Value; }
				if (Axis < 3) { return float(Key.Position[Axis]); }
				return float(Axis == 3 ? Key.Rotation.Pitch : Axis == 4 ? Key.Rotation.Yaw : Key.Rotation.Roll);
			}

			void Write(FCameraKey& Key, float V) const
			{
				if (Value) { Key.*Value = V; }
				else if (Axis < 3) { Key.Position[Axis] = V; }
				else if (Axis == 3) { Key.Rotation.Pitch = V; }
				else if (Axis == 4) { Key.Rotation.Yaw = V; }
				else { Key.Rotation.Roll = V; }
			}
		};
		static const FChannel Channels[] = {
			{TEXT("FOV"), &FCameraKey::FOV, 5, 170, 8},
			{TEXT("焦点"), &FCameraKey::FocusCm, 1, 1000000, 50},
			{TEXT("光圈"), &FCameraKey::Aperture, 1, 32, 1},
			{TEXT("环绕"), &FCameraKey::OrbitDeg, -3600, 3600, 30},
			{TEXT("震动"), &FCameraKey::ShakeCm, 0, 100, 5},
			{TEXT("频率"), &FCameraKey::FrequencyHz, 0, 120, 5},
			{TEXT("X"), nullptr, -1.e6f, 1.e6f, 50, 0},
			{TEXT("Y"), nullptr, -1.e6f, 1.e6f, 50, 1},
			{TEXT("Z"), nullptr, -1.e6f, 1.e6f, 50, 2},
			{TEXT("俯仰"), nullptr, -3600, 3600, 10, 3},
			{TEXT("偏航"), nullptr, -3600, 3600, 10, 4},
			{TEXT("横滚"), nullptr, -3600, 3600, 10, 5}
		};

		static int32 Index(const FDreamSkillCameraRig& Rig, FName Id)
		{
			return Rig.Keys.IndexOfByPredicate([Id](const FCameraKey& K) { return K.Id == Id; });
		}

		static TSharedRef<SWidget> Choice(const TCHAR* Title, TFunction<bool()> Active, TFunction<void()> Click)
		{
			return SNew(SBorder).BorderImage(&Studio::Round).Padding(0)
				.BorderBackgroundColor_Lambda([Active] { return Active() ? FStyleColors::SelectInactive : FStyleColors::Panel; })
				[Studio::Click(SNew(STextBlock).Text(FText::FromString(Title)).Justification(ETextJustify::Center)
					.Font(Studio::Font(9, true)).ColorAndOpacity_Lambda([Active] { return Active() ? FStyleColors::AccentBlue : FStyleColors::Foreground; }),
					MoveTemp(Click), {}, FMargin(2, 4))];
		}
	}

	class SDskRigCurve final : public SLeafWidget
	{
	public:
		SLATE_BEGIN_ARGS(SDskRigCurve) {}
		SLATE_END_ARGS()
		void Construct(const FArguments&, TSharedRef<SDskRigPanel> Owner)
		{
			Panel = Owner;
			SetClipping(EWidgetClipping::ClipToBounds);
			SetToolTipText(INVTEXT("单击空白定位时间，拖点调整时间与数值。Shift 只移时间，Ctrl 只改数值，Esc 取消。"));
		}
		virtual FVector2D ComputeDesiredSize(float) const override { return FVector2D(260, 114); }
		virtual bool SupportsKeyboardFocus() const override { return true; }

	private:
		struct FPlot
		{
			const RigUI::FChannel& Track;
			float Low, High, Width, Height;
			int32 Limit;

			FPlot(const FGeometry& Geo, const SDskRigPanel& Owner) : Track(RigUI::Channels[Owner.Channel]), Limit(Owner.Limit)
			{
				Width = FMath::Max(1.f, float(Geo.GetLocalSize().X) - 60.f);
				Height = FMath::Max(1.f, float(Geo.GetLocalSize().Y) - 35.f);
				Low = Track.Max;
				High = Track.Min;
				for (const auto& Key : Owner.Rig.Keys)
				{
					Low = FMath::Min(Low, Track.Read(Key));
					High = FMath::Max(High, Track.Read(Key));
				}
				const float Pad = FMath::Max(Track.Margin, (High - Low) * .2f);
				Low = FMath::Max(Track.Min, Low - Pad);
				High = FMath::Min(Track.Max, High + Pad);
			}
			float X(int32 Ms) const { return 48.f + Width * (double(Ms) / Limit); }
			float Y(const FDreamSkillCameraKey& Key) const { return 11.f + Height * (High - Track.Read(Key)) / (High - Low); }
			int32 Time(float Pixel) const
			{
				return int32(FMath::RoundToInt64(FMath::Clamp(double(Pixel-48.f)/Width, 0., 1.) * Limit));
			}
		};

		TWeakPtr<SDskRigPanel> Panel;
		FDreamSkillCameraKey Dragged;
		FVector2f Press;
		int32 Drag = INDEX_NONE;
		bool bMoved = false;

		virtual int32 OnPaint(const FPaintArgs&, const FGeometry& Geo, const FSlateRect&, FSlateWindowElementList& Out,
			int32 Layer, const FWidgetStyle& Style, bool) const override
		{
			const auto Owner = Panel.Pin();
			if (!Owner || Owner->Limit <= 0 || Owner->Rig.Keys.IsEmpty()) { return Layer; }
			const FPlot Plot(Geo, *Owner);
			auto Box = [&](float X, float Y, float W, float H, FSlateColor Color, int32 Z)
			{
				FSlateDrawElement::MakeBox(Out, Layer + Z, Geo.ToPaintGeometry(FVector2f(W, H), FSlateLayoutTransform(FVector2f(X,Y))),
					FCoreStyle::Get().GetBrush(TEXT("GenericWhiteBox")), ESlateDrawEffect::None, Color.GetColor(Style));
			};
			auto Text = [&](float X, float Y, FString Value, FSlateColor Color)
			{
				FSlateDrawElement::MakeText(Out, Layer+5, Geo.ToPaintGeometry(FVector2f(74,16), FSlateLayoutTransform(FVector2f(X,Y))),
					Value, Studio::Font(8), ESlateDrawEffect::None, Color.GetColor(Style));
			};
			for (int32 I=0; I<=4; ++I)
			{
				Box(48, 11 + I * Plot.Height / 4, Plot.Width, 1, FStyleColors::Secondary, 0);
				Box(48 + I * Plot.Width / 4, 11, 1, Plot.Height, FStyleColors::Secondary, 0);
			}
			Text(4, 4, FString::Printf(TEXT("%.1f"), Plot.High), FStyleColors::Foreground);
			Text(4, Plot.Height+4, FString::Printf(TEXT("%.1f"), Plot.Low), FStyleColors::Foreground);
			Text(45, Plot.Height+17, TEXT("0"), FStyleColors::Foreground);
			Text(Plot.Width+1, Plot.Height+17, FString::FromInt(Plot.Limit)+TEXT(" ms"), FStyleColors::Foreground);
			auto Preview = Owner->Rig;
			if (Preview.Keys.IsValidIndex(Drag) && bMoved) { Preview.Keys[Drag] = Dragged; }
			else if (Owner->bPending)
			{
				const int32 I = RigUI::Index(Preview, Owner->Selected);
				if (I != INDEX_NONE) { Preview.Keys[I] = Owner->Edited; }
				FString Error;
				if (!Preview.Validate(Plot.Limit, Error)) { Preview = Owner->Rig; }
			}
			TArray<FVector2f> Points;
			for (int32 I=0; I<=128; ++I)
			{
				const int32 Ms = int32(int64(Plot.Limit) * I / 128);
				FDreamSkillCameraKey Sample;
				if (FDreamSkillCameraSampler::Interpolate(Preview, Ms, Sample)) { Points.Emplace(Plot.X(Ms), Plot.Y(Sample)); }
			}
			if (Points.Num() > 1)
			{
				FSlateDrawElement::MakeLines(Out, Layer+1, Geo.ToPaintGeometry(), MoveTemp(Points), ESlateDrawEffect::None,
					FStyleColors::AccentBlue.GetColor(Style), true, 1.8f);
			}
			const int32 At = Drag != INDEX_NONE && bMoved ? Dragged.TimeMs : Owner->Time;
			if (At <= Plot.Limit) { Box(Plot.X(At), 4, 1.5f, Plot.Height+13, FStyleColors::AccentOrange, 2); }
			for (const auto& Key : Preview.Keys)
			{
				const bool bPicked = Key.Id == Owner->Selected;
				const float Half = bPicked ? 5.f : 3.5f;
				const float X = Plot.X(Key.TimeMs), Y = Plot.Y(Key);
				Box(X-Half-1, Y-Half-1, Half*2+2, Half*2+2, FStyleColors::Recessed, 3);
				Box(X-Half, Y-Half, Half*2, Half*2, bPicked ? FStyleColors::AccentOrange : FStyleColors::AccentBlue, 4);
			}
			Text(48 + Plot.Width*.38f, Plot.Height+17, FString::FromInt(At)+TEXT(" ms"), FStyleColors::AccentOrange);
			return Layer+5;
		}

		virtual FReply OnMouseButtonDown(const FGeometry& Geo, const FPointerEvent& Event) override
		{
			auto Owner = Panel.Pin();
			if (!Owner || Owner->Curve.Get() != this || Event.GetEffectingButton() != EKeys::LeftMouseButton) { return FReply::Unhandled(); }
			if (Owner->bPending || Owner->bConflict) { Owner->Report(TEXT("请先应用或重载属性。")); return FReply::Handled(); }
			Press = FVector2f(Geo.AbsoluteToLocal(Event.GetScreenSpacePosition()));
			FPlot Plot(Geo, *Owner);
			float Best = 100.f;
			Drag = INDEX_NONE;
			bMoved = false;
			for (int32 I=0; I<Owner->Rig.Keys.Num(); ++I)
			{
				const auto& Key = Owner->Rig.Keys[I];
				const float Distance = (FVector2f(Plot.X(Key.TimeMs), Plot.Y(Key)) - Press).SizeSquared();
				if (Distance < Best) { Drag = I; Best = Distance; }
			}
			if (Drag == INDEX_NONE)
			{
				const int32 At = Plot.Time(Press.X);
				Owner->Sample(At);
				if (Owner->OnJump) { Owner->OnJump(At); }
				return FReply::Handled();
			}
			Dragged = Owner->Rig.Keys[Drag];
			Owner->Pick(Dragged.Id);
			return FReply::Handled().CaptureMouse(SharedThis(this)).SetUserFocus(SharedThis(this));
		}

		virtual FReply OnMouseMove(const FGeometry& Geo, const FPointerEvent& Event) override
		{
			auto Owner = Panel.Pin();
			if (!Owner || Owner->Curve.Get() != this || Drag == INDEX_NONE || !HasMouseCapture()) { return FReply::Unhandled(); }
			const FVector2f Delta = FVector2f(Geo.AbsoluteToLocal(Event.GetScreenSpacePosition())) - Press;
			if (!bMoved && Delta.SizeSquared() < 9) { return FReply::Handled(); }
			bMoved = true;
			const FPlot Plot(Geo, *Owner);
			const auto& Keys = Owner->Rig.Keys;
			const int32 Upper = Keys.IsValidIndex(Drag+1) ? Keys[Drag+1].TimeMs-1 : Plot.Limit;
			Dragged = Keys[Drag];
			if (Drag > 0 && !Event.IsControlDown() && FMath::Abs(Delta.X) >= 2.f)
			{
				Dragged.TimeMs = FMath::Clamp(Plot.Time(Plot.X(Dragged.TimeMs) + Delta.X), Keys[Drag-1].TimeMs+1, Upper);
			}
			const auto& Track = Plot.Track;
			if (!Event.IsShiftDown() && FMath::Abs(Delta.Y) >= 2.f)
			{
				Track.Write(Dragged, FMath::Clamp(Track.Read(Dragged) - Delta.Y*(Plot.High-Plot.Low)/Plot.Height, Track.Min, Track.Max));
			}
			Invalidate(EInvalidateWidgetReason::Paint);
			return FReply::Handled();
		}

		virtual FReply OnMouseButtonUp(const FGeometry&, const FPointerEvent& Event) override
		{
			if (Event.GetEffectingButton() != EKeys::LeftMouseButton || !HasMouseCapture()) { return FReply::Unhandled(); }
			auto Owner = Panel.Pin();
			if (Owner && Owner->Curve.Get() == this && bMoved && Owner->Rig.Keys.IsValidIndex(Drag))
			{
				auto Keys = Owner->Rig.Keys;
				Keys[Drag] = Dragged;
				Drag = INDEX_NONE;
				Owner->Publish(MoveTemp(Keys), Dragged.Id);
			}
			return FReply::Handled().ReleaseMouseCapture();
		}

		virtual void OnMouseCaptureLost(const FCaptureLostEvent&) override
		{
			Drag = INDEX_NONE;
			Invalidate(EInvalidateWidgetReason::Paint);
		}

		virtual FReply OnKeyDown(const FGeometry&, const FKeyEvent& Event) override
		{
			if (Drag != INDEX_NONE && Event.GetKey() == EKeys::Escape)
			{
				Drag = INDEX_NONE;
				Invalidate(EInvalidateWidgetReason::Paint);
				return FReply::Handled().ReleaseMouseCapture();
			}
			return FReply::Unhandled();
		}
	};

	void SDskRigPanel::Construct(const FArguments&)
	{
		ChildSlot[SAssignNew(Body, SBox)];
		Build();
	}

	void SDskRigPanel::Configure(TSharedPtr<FWorkspace> Doc, FName InState)
	{
		Requested = InState;
		const bool bSame = Document == Doc && Doc && State == InState && Folder == Doc->Root() &&
			Fingerprint == Doc->Set().Fingerprint && Doc->Valid();
		Document = MoveTemp(Doc);
		if (bSame) { return; }
		if (bPending)
		{
			bConflict = true;
			Report(TEXT("动作或草稿已变化，未应用的属性仍保留。请重载后再编辑。"));
			return;
		}
		Reload();
	}

	void SDskRigPanel::ResetDocument()
	{
		bPending = bConflict = false;
		Document.Reset();
		Selected = NAME_None;
		Fingerprint.Reset();
	}

	void SDskRigPanel::Reload()
	{
		Status.Reset();
		bPending = bConflict = false;
		if (Requested != State || !Document || Document->Root() != Folder) { Selected = NAME_None; }
		State = Requested;
		const auto* Action = Document ? Document->FindAction(State) : nullptr;
		Folder = Document ? Document->Root() : FString();
		Fingerprint = Document ? Document->Set().Fingerprint : FString();
		Limit = Action && Action->View.bEnabled ? Action->View.RecoverMs : 0;
		Rig = Action ? Action->CameraRig : FDreamSkillCameraRig();
		if (Rig.bEnabled && !Rig.Keys.IsEmpty())
		{
			SelectKey(RigUI::Index(Rig, Selected) == INDEX_NONE ? Rig.Keys[0].Id : Selected);
		}
		else { Selected = NAME_None; }
		Build();
	}

	void SDskRigPanel::Sample(int32 TimeMs)
	{
		Time = FMath::Max(0, TimeMs);
		if (Curve) { Curve->Invalidate(EInvalidateWidgetReason::Paint); }
	}

	void SDskRigPanel::Report(FString Message)
	{
		Status = MoveTemp(Message);
		if (OnMessage) { OnMessage(Status); }
	}

	void SDskRigPanel::SelectKey(FName Id)
	{
		if (bPending)
		{
			if (Selected != Id) { Report(TEXT("请先应用或重载当前关键帧的属性。")); }
			return;
		}
		const int32 I = RigUI::Index(Rig, Id);
		if (I == INDEX_NONE) { return; }
		Selected = Id;
		Edited = Rig.Keys[I];
		Status.Reset();
		if (Curve) { Curve->Invalidate(EInvalidateWidgetReason::Paint); }
	}

	void SDskRigPanel::Pick(FName Id)
	{
		SelectKey(Id);
		if (Selected != Id || bPending) { return; }
		Sample(Edited.TimeMs);
		if (OnPick) { OnPick(Id); }
		if (OnJump) { OnJump(Edited.TimeMs); }
	}

	void SDskRigPanel::Step(int32 Direction)
	{
		if (!Rig.Keys.IsEmpty())
		{
			const int32 Index = RigUI::Index(Rig, Selected);
			Pick(Rig.Keys[(Index + Direction + Rig.Keys.Num()) % Rig.Keys.Num()].Id);
		}
	}

	void SDskRigPanel::Publish(TArray<FDreamSkillCameraKey> Keys, FName Picked)
	{
		if (!Document || bConflict || Document->Root() != Folder || Document->Set().Fingerprint != Fingerprint)
		{
			bConflict = true;
			Report(TEXT("草稿已变化，写回已取消。请重载镜头。"));
			return;
		}
		FString Error;
		if (!RigEdit::WriteKeys(*Document, State, Fingerprint, Keys, Error)) { Report(Error); return; }
		Selected = Picked;
		Reload();
		if (OnChanged) { OnChanged(); }
		Pick(Picked);
	}

	void SDskRigPanel::Add()
	{
		if (bPending) { Report(TEXT("添加前请应用或重载当前属性。")); return; }
		if (Limit <= 0) { return; }
		if (!Rig.bEnabled)
		{
			FDreamSkillCameraKey First, Last;
			First.Id = TEXT("Opening");
			First.Position = FVector(-350, 0, 140);
			Last = First;
			Last.Id = TEXT("Closing");
			Last.Position.X = -260;
			Last.TimeMs = Limit;
			Publish({First, Last}, First.Id);
			return;
		}
		if (Time > Limit || Rig.Keys.ContainsByPredicate([this](const auto& Key) { return Key.TimeMs == Time; }))
		{
			Report(TEXT("请在恢复时刻之前选一个尚未使用的时间点。"));
			return;
		}
		FDreamSkillCameraKey Value;
		if (!FDreamSkillCameraSampler::Interpolate(Rig, Time, Value)) { Report(TEXT("无法采样此时刻。")); return; }
		int32 N = 1;
		do { Value.Id = FName(*FString::Printf(TEXT("Key%d"), N++)); } while (RigUI::Index(Rig, Value.Id) != INDEX_NONE);
		auto Keys = Rig.Keys;
		Keys.Add(Value);
		Publish(MoveTemp(Keys), Value.Id);
	}

	void SDskRigPanel::Remove()
	{
		if (bPending) { Report(TEXT("删除前请应用或重载属性。")); return; }
		const int32 I = RigUI::Index(Rig, Selected);
		if (I <= 0 || Rig.Keys.Num() <= 2) { Report(TEXT("保留首帧及至少两个关键帧。")); return; }
		auto Keys = Rig.Keys;
		Keys.RemoveAt(I);
		Publish(MoveTemp(Keys), Rig.Keys[I-1].Id);
	}

	void SDskRigPanel::Apply()
	{
		if (!bPending) { return; }
		const int32 I = RigUI::Index(Rig, Selected);
		if (I == INDEX_NONE) { Report(TEXT("请重载当前关键帧。")); return; }
		auto Keys = Rig.Keys;
		Keys[I] = Edited;
		Publish(MoveTemp(Keys), Selected);
	}

	TSharedRef<SWidget> SDskRigPanel::Inspector()
	{
		auto Rows = SNew(SVerticalBox);
		auto Row = [&]()
		{
			auto Bar = SNew(SHorizontalBox);
			Rows->AddSlot().AutoHeight().Padding(0, 2)[Bar];
			return Bar;
		};
		auto Field = [this](TSharedRef<SHorizontalBox> Bar, const TCHAR* Label, auto& Value, double Min, double Max)
		{
			using Scalar = std::remove_reference_t<decltype(Value)>;
			auto* Ptr = &Value;
			Bar->AddSlot().FillWidth(1).Padding(0, 0, 4, 0)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0, 0, 4, 0)[Studio::Label(Label, FStyleColors::Foreground, 9)]
				+ SHorizontalBox::Slot().FillWidth(1)
				[
					SNew(SSpinBox<Scalar>).MinValue(Scalar(Min)).MaxValue(Scalar(Max)).MinSliderValue(Scalar(FMath::Max(Min, -1000.)))
					.MaxSliderValue(Scalar(FMath::Min(Max, 1000.))).MaxFractionalDigits(3).Font(Studio::Font(9))
					.Value_Lambda([Ptr] { return *Ptr; })
					.OnValueChanged_Lambda([this, Ptr](Scalar V)
					{
						if (*Ptr == V || bConflict) { return; }
						*Ptr = V;
						bPending = true;
						Status.Reset();
						if (Curve) { Curve->Invalidate(EInvalidateWidgetReason::Paint); }
					})
				]
			];
		};
		auto Caption = [&](const TCHAR* Title)
		{
			Rows->AddSlot().AutoHeight().Padding(0, 6, 0, 2)[Studio::Label(Title, FStyleColors::ForegroundHeader, 9, true)];
		};
		auto EaseRow = Row();
		EaseRow->AddSlot().AutoWidth().VAlign(VAlign_Center).Padding(0, 0, 8, 0)[Studio::Label(TEXT("插值"), FStyleColors::Foreground, 9)];
		const TCHAR* Eases[] = { TEXT("线性"), TEXT("平滑"), TEXT("阶梯"), TEXT("轨道") };
		for (int32 I = 0; I < UE_ARRAY_COUNT(Eases); ++I)
		{
			const auto Ease = EDreamSkillCameraEase(I);
			EaseRow->AddSlot().FillWidth(1).Padding(1, 0)[RigUI::Choice(Eases[I], [this, Ease] { return Edited.Ease == Ease; },
				[this, Ease]
				{
					if (Edited.Ease != Ease && !bConflict) { Edited.Ease = Ease; bPending = true; Status.Reset(); Curve->Invalidate(EInvalidateWidgetReason::Paint); }
				})];
		}
		Caption(TEXT("局部位置  ·  cm"));
		auto Position = Row();
		Field(Position, TEXT("X"), Edited.Position.X, -1.e6, 1.e6);
		Field(Position, TEXT("Y"), Edited.Position.Y, -1.e6, 1.e6);
		Field(Position, TEXT("Z"), Edited.Position.Z, -1.e6, 1.e6);
		Caption(Rig.LookAt.IsNone() ? TEXT("旋转  ·  °") : TEXT("跟踪旋转偏移  ·  °"));
		auto Angles = Row();
		Field(Angles, TEXT("俯仰"), Edited.Rotation.Pitch, -3600, 3600);
		Field(Angles, TEXT("偏航"), Edited.Rotation.Yaw, -3600, 3600);
		Field(Angles, TEXT("横滚"), Edited.Rotation.Roll, -3600, 3600);
		Caption(TEXT("镜头与景深"));
		auto Lens = Row();
		Field(Lens, TEXT("FOV °"), Edited.FOV, 5, 170);
		Field(Lens, TEXT("焦点 cm"), Edited.FocusCm, 1, 1.e6);
		auto Aperture = Row();
		Field(Aperture, TEXT("光圈 f/"), Edited.Aperture, 1, 32);
		Field(Aperture, TEXT("环绕 °"), Edited.OrbitDeg, -3600, 3600);
		Caption(TEXT("相机震动"));
		auto Shake = Row();
		Field(Shake, TEXT("幅度 cm"), Edited.ShakeCm, 0, 100);
		Field(Shake, TEXT("频率 Hz"), Edited.FrequencyHz, 0, 120);
		return Rows;
	}

	void SDskRigPanel::Build()
	{
		Curve.Reset();
		auto Root = SNew(SVerticalBox);
		Body->SetContent(Studio::Surface(FStyleColors::Panel, Root, 8));
		if (Limit <= 0)
		{
			Root->AddSlot().AutoHeight().Padding(6)
			[SNew(STextBlock).AutoWrapText(true).Text(INVTEXT("请选择已配置 View 的动作，再编辑镜头关键帧。"))];
			return;
		}
		const bool bReady = Rig.bEnabled && !Rig.Keys.IsEmpty();
		auto Tools = SNew(SHorizontalBox);
		Root->AddSlot().AutoHeight()[Tools];
		Tools->AddSlot().AutoWidth()[Studio::Tool("Icons.Plus", bReady ? TEXT("加键") : TEXT("创建双关键帧镜头"), [this] { Add(); },
			TEXT("在当前时间插入采样值"), FStyleColors::AccentBlue)];
		if (bReady)
		{
			Tools->AddSlot().AutoWidth()[Studio::Tool("Icons.Delete", TEXT("删键"), [this] { Remove(); }, TEXT("移除当前关键帧"))];
			Tools->AddSlot().FillWidth(1)[SNew(SBox)];
			auto ApplyButton = Studio::Tool("Icons.Check", TEXT("应用"), [this] { Apply(); }, TEXT("提交关键帧属性到草稿，一步撤销"), FStyleColors::AccentGreen);
			ApplyButton->SetEnabled(TAttribute<bool>::CreateLambda([this] { return bPending && !bConflict; }));
			Tools->AddSlot().AutoWidth()[ApplyButton];
		}
		Tools->AddSlot().AutoWidth()[Studio::Tool("Icons.Refresh", TEXT("重载"), [this] { Reload(); }, TEXT("放弃未应用的属性并重载草稿"))];
		Root->AddSlot().AutoHeight().Padding(3, 2)
		[
			SNew(STextBlock).ColorAndOpacity(FStyleColors::Warning).Font(Studio::Font(9)).AutoWrapText(true)
			.Visibility_Lambda([this] { return Status.IsEmpty() && !bPending ? EVisibility::Collapsed : EVisibility::Visible; })
			.Text_Lambda([this] { return Status.IsEmpty() ? INVTEXT("属性待应用") : FText::FromString(Status); })
		];
		if (!bReady) { return; }
		// Keep Apply/Reload reachable when a dock is short or the status message wraps.
		auto Contents = SNew(SVerticalBox);
		Root->AddSlot().FillHeight(1)[SNew(SScrollBox) + SScrollBox::Slot()[Contents]];
		for (int32 Start = 0; Start < UE_ARRAY_COUNT(RigUI::Channels); Start += 6)
		{
			auto Tabs = SNew(SHorizontalBox);
			for (int32 I = Start; I < Start + 6; ++I)
			{
				Tabs->AddSlot().FillWidth(1).Padding(1, 0)
				[RigUI::Choice(RigUI::Channels[I].Name, [this,I] { return I == Channel; },
					[this,I] { Channel = I; Curve->Invalidate(EInvalidateWidgetReason::Paint); })];
			}
			Contents->AddSlot().AutoHeight().Padding(0, 1)[Tabs];
		}
		Contents->AddSlot().AutoHeight()[Studio::Surface(FStyleColors::Recessed, SAssignNew(Curve, SDskRigCurve, SharedThis(this)), 0, true)];
		Contents->AddSlot().AutoHeight().Padding(0, 4)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth()[Studio::Tool("Icons.ChevronLeft", {}, [this] { Step(-1); }, TEXT("上一帧"))]
			+ SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)
			[SNew(STextBlock).Font(Studio::Font(10, true)).OverflowPolicy(ETextOverflowPolicy::Ellipsis)
				.Text_Lambda([this] { return FText::FromString(FString::Printf(TEXT("%d / %d   %s"), RigUI::Index(Rig, Selected)+1,
					Rig.Keys.Num(), *Selected.ToString())); })]
			+ SHorizontalBox::Slot().AutoWidth()[Studio::Tool("Icons.ChevronRight", {}, [this] { Step(1); }, TEXT("下一帧"))]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(4, 0)
			[
				SNew(SBox).WidthOverride(84)
				[SNew(SSpinBox<int32>).MinValue(0).MaxValue(Limit).Value_Lambda([this] { return Edited.TimeMs; })
					.IsEnabled_Lambda([this] { return !bConflict && RigUI::Index(Rig, Selected) > 0; })
					.OnValueChanged_Lambda([this](int32 V)
					{
						if (!bConflict && V != Edited.TimeMs) { Edited.TimeMs = V; bPending = true; Status.Reset(); Curve->Invalidate(EInvalidateWidgetReason::Paint); }
					})]
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[Studio::Label(TEXT("ms"), FStyleColors::Foreground, 9)]
		];
		Contents->AddSlot().AutoHeight()[Inspector()];
	}
}
