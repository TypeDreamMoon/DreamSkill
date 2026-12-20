// Copyright DreamMoon. All Rights Reserved.

#include "SDskSandbox.h"
#include "DreamSkillSandbox.h"
#include "DskPublish.h"
#include "DskWorkspace.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Framework/Application/SlateApplication.h"
#include "Widgets/Images/SImage.h"
#include "UObject/StrongObjectPtr.h"

namespace UE::DreamSkill::Editor
{
	SDskSandbox::~SDskSandbox()
	{
		Stop();
		if (FSlateApplication::IsInitialized())
		{
			FSlateApplication::Get().OnApplicationActivationStateChanged().Remove(Activation);
		}
	}

	void SDskSandbox::ChangeDocument()
	{
		Stop();
		Config.DraftSlot = NAME_None;
	}

	void SDskSandbox::Stop()
	{
		FTSTicker::RemoveTicker(Ticker);
		Ticker.Reset();
		ScrubMs = INDEX_NONE;
		Listening = INDEX_NONE;
		Held.Reset();
		Brush.SetResourceObject(nullptr);
		if (Screen) { Screen->InvalidateImage(); }
		if (auto Closing = MoveTemp(Session)) { Closing->Stop(); }
		Message.Reset();
		ActiveMap.Reset();
		Revision.Reset();
	}

	const Sandbox::FState& SDskSandbox::State() const
	{
		static const Sandbox::FState Idle;
		return Session ? Session->State() : Idle;
	}

	bool SDskSandbox::CanControl() const
	{
		return State().bReady && State().SeekingMs == INDEX_NONE && State().Error.IsEmpty();
	}

	FName SDskSandbox::Slot() const
	{
		const auto& Slots = Document->Set().Slots;
		if (Slots.Contains(Config.DraftSlot)) { return Config.DraftSlot; }
		FName First;
		for (const auto& Item : Slots)
		{
			if (First.IsNone() || Item.Key.LexicalLess(First)) { First = Item.Key; }
		}
		return First;
	}

	void SDskSandbox::Start()
	{
		if (Config.Map == Sandbox::EMap::Level && !Config.Level.IsValid())
		{
			Message = TEXT("请选择已获准运行的非流式测试关卡。");
			return;
		}
		// FWorkspace validates every source edit. Publish only that in-memory revision.
		if (!Document->Valid() || Slot().IsNone())
		{
			Message = TEXT("请先修正技能集错误并添加技能槽。");
			return;
		}
		UDreamSkillSet* Draft = nullptr;
		TArray<Compiler::FIssue> Issues;
		if (!Compiler::PublishSet(Document->Set(), TEXT("/Game/DreamSkillPreview"), false, Draft, Issues))
		{
			Message = Issues.Num() ? Issues[0].Diagnostic.Message : TEXT("无法编译当前技能集。");
			return;
		}

		TStrongObjectPtr<UDreamSkillSet> Keep(Draft);
		Stop();
		Config.DraftSlot = Slot();
		Revision = Document->Set().Fingerprint;
		ActiveMap = Config.Map == Sandbox::EMap::Level ? Config.Level.GetAssetName()
			: Config.Map == Sandbox::EMap::Court ? TEXT("演武场") : TEXT("路障场");
		Session = MakeShared<Sandbox::FSession>();
		if (!Session->Start(Config, Draft))
		{
			Message = State().Error.IsEmpty() ? FString(TEXT("无法启动战斗世界。")) : State().Error;
			return;
		}
		Session->Pause(false);
		Ticker = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateSP(this, &SDskSandbox::Pump));
		FSlateApplication::Get().SetKeyboardFocus(AsShared());
	}

	void SDskSandbox::Reset()
	{
		if (!Session) { return; }
		ReleaseKeys();
		Message.Reset();
		Session->Reset();
		Session->Pause(false);
		UpdateOutput();
		FSlateApplication::Get().SetKeyboardFocus(AsShared());
	}

	void SDskSandbox::Seek(int32 AtMs)
	{
		if (!CanControl()) { return; }
		ReleaseKeys();
		Message.Reset();
		Session->Seek(FMath::Clamp(AtMs, 0, State().LengthMs));
		UpdateOutput();
	}

	void SDskSandbox::UpdateOutput()
	{
		auto* Output = Session && State().SeekingMs == INDEX_NONE ? Session->Output() : nullptr;
		if (Brush.GetResourceObject() != Output)
		{
			Brush.SetResourceObject(Output);
			if (Output) { Brush.SetImageSize(FVector2f(Output->SizeX, Output->SizeY)); }
			Screen->InvalidateImage();
		}
	}

	bool SDskSandbox::Pump(float Delta)
	{
		// Tick worlds outside Slate paint, even during pause, loading and a replay seek.
		const auto Running = Session;
		if (!Running) { return false; }
		Running->Tick(Delta);
		if (Running != Session) { return false; }
		UpdateOutput();
		return true;
	}

	void SDskSandbox::SetDefaults()
	{
		using Sandbox::ECommand;
		ReleaseKeys();
		Listening = INDEX_NONE;
		Bindings = {
			{ TEXT("前进"), EKeys::W, ECommand::Move, {0, -1} },
			{ TEXT("左移"), EKeys::A, ECommand::Move, {-1, 0} },
			{ TEXT("后退"), EKeys::S, ECommand::Move, {0, 1} },
			{ TEXT("右移"), EKeys::D, ECommand::Move, {1, 0} },
			{ TEXT("普攻"), EKeys::One, ECommand::Strike },
			{ TEXT("弹道"), EKeys::Two, ECommand::Bolt },
			{ TEXT("处决"), EKeys::Three, ECommand::Execute },
			{ TEXT("星海"), EKeys::Four, ECommand::Ultimate },
			{ TEXT("草稿槽"), EKeys::Five, ECommand::Draft },
			{ TEXT("切换目标"), EKeys::T, ECommand::Target },
			{ TEXT("切换 AI"), EKeys::I, ECommand::ToggleAI },
			{ TEXT("打断"), EKeys::X, ECommand::Cancel },
			{ TEXT("跳过演出"), EKeys::SpaceBar, ECommand::Skip },
			{ TEXT("普攻"), EKeys::LeftMouseButton, ECommand::Strike },
			{ TEXT("弹道"), EKeys::RightMouseButton, ECommand::Bolt }
		};
	}

	void SDskSandbox::Activate(Sandbox::ECommand Command)
	{
		if (!CanControl()) { return; }
		Message.Reset();
		Sandbox::FInput Input;
		Input.Command = Command;
		if (Command == Sandbox::ECommand::Draft)
		{
			if (Revision != Document->Set().Fingerprint)
			{
				Message = TEXT("草稿已更改，请点击「开始实战」加载新版本。");
				return;
			}
			Input.Slot = Slot();
		}
		Session->Input(Input);
	}

	void SDskSandbox::Move()
	{
		if (!CanControl()) { return; }
		Sandbox::FInput Input;
		Input.Command = Sandbox::ECommand::Move;
		for (const auto& Binding : Bindings)
		{
			if (Held.Contains(Binding.Key)) { Input.Axis += Binding.Axis; }
		}
		Input.Axis = Input.Axis.GetSafeNormal();
		Session->Input(Input);
	}

	void SDskSandbox::OnAppActivation(bool Active)
	{
		if (!Active) { ReleaseKeys(); Listening = INDEX_NONE; }
	}

	void SDskSandbox::ReleaseKeys()
	{
		if (Held.Num()) { Held.Reset(); Move(); }
	}

	bool SDskSandbox::Press(FKey Key)
	{
		if (Listening != INDEX_NONE)
		{
			if (Key == EKeys::Escape) { Listening = INDEX_NONE; return true; }
			auto& Pending = Bindings[Listening];
			if (Key.IsModifierKey() || !Key.IsValid() || Key == EKeys::Tab ||
				(Key.IsMouseButton() && Pending.Command == Sandbox::ECommand::Move))
			{
				return true;
			}
			for (auto& Other : Bindings)
			{
				if (Other.Key != Key) { continue; }
				if (Other.Command == Sandbox::ECommand::Move && Pending.Key.IsMouseButton()) { return true; }
				Other.Key = Pending.Key;
				break;
			}
			Pending.Key = Key;
			Listening = INDEX_NONE;
			return true;
		}
		if (!CanControl()) { return false; }
		for (const auto& Binding : Bindings)
		{
			if (Binding.Key != Key) { continue; }
			if (Binding.Command == Sandbox::ECommand::Move) { Held.Add(Key); Move(); }
			else { Activate(Binding.Command); }
			return true;
		}
		return false;
	}

	FReply SDskSandbox::Mouse(const FGeometry&, const FPointerEvent& Event)
	{
		Press(Event.GetEffectingButton());
		return FReply::Handled().SetUserFocus(AsShared());
	}

	FReply SDskSandbox::OnKeyDown(const FGeometry&, const FKeyEvent& Event)
	{
		if (!HasKeyboardFocus() || Event.IsControlDown() || Event.IsAltDown() || Event.IsCommandDown()) { return FReply::Unhandled(); }
		return Event.IsRepeat() || Press(Event.GetKey()) ? FReply::Handled() : FReply::Unhandled();
	}

	FReply SDskSandbox::OnKeyUp(const FGeometry&, const FKeyEvent& Event)
	{
		if (Held.Remove(Event.GetKey())) { Move(); return FReply::Handled(); }
		return FReply::Unhandled();
	}

	void SDskSandbox::OnFocusLost(const FFocusEvent& Event)
	{
		ReleaseKeys();
		Listening = INDEX_NONE;
		SCompoundWidget::OnFocusLost(Event);
	}
}
