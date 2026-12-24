// Copyright DreamMoon. All Rights Reserved.

#include "SDskWorkspace.h"
#include "DskCameraSequence.h"
#include "DskRigEdit.h"
#include "DskSlate.h"
#include "SDskPreview.h"
#include "SDskRigPanel.h"
#include "SDskTimeline.h"
#include "Editor.h"
#include "Interfaces/IPluginManager.h"
#include "LevelSequence.h"
#include "Misc/MessageDialog.h"
#include "PropertyCustomizationHelpers.h"
#include "Subsystems/AssetEditorSubsystem.h"

namespace UE::DreamSkill::Editor
{
	bool SDskWorkspace::RigPending() const
	{
		return Rig && Rig->HasPending();
	}

	bool SDskWorkspace::OpenCameraRig()
	{
		const auto Plugin = IPluginManager::Get().FindPlugin(TEXT("DreamSkill"));
		if (!Plugin || !ConfirmDiscard() || !Open(Plugin->GetBaseDir() / TEXT("Examples/CameraRig/CameraRig.dsks"))) { return false; }
		const auto* Action = Document->FindAction(TEXT("Orbit.Cast"));
		if (!Action || !Action->CameraRig.bEnabled || Action->CameraRig.Keys.Num() < 3) { Status = TEXT("请检查摄影机轨迹示例。"); return false; }
		Expanded.Add(TEXT("Orbit"));
		Expanded.Add(TEXT("Dolly"));
		// The preview binding is per action, so seed both shots without altering their source.
		Select(TEXT("Dolly.Cast"), 0);
		Preview->LoadMannequin();
		Select(TEXT("Orbit.Cast"), 1250);
		FocusPane(EPane::Skills);
		FocusPane(EPane::Rig);
		FocusPane(EPane::Timeline);
		FocusPane(EPane::Preview);
		const bool bLoaded = Preview->LoadMannequin();
		Preview->FollowCamera(false);
		JumpToRigKey(Action->CameraRig.Keys[2].Id, Action->CameraRig.Keys[2].TimeMs);
		Status = bLoaded ? TEXT("摄影机    ·    拖动轨迹点修改位置。推轨支持往返，环绕请使用烘焙。")
			: TEXT("已载入轨迹。请为角色绑定网格和动画。");
		return bLoaded;
	}

	void SDskWorkspace::JumpToRigKey(FName Id, int32 TimeMs)
	{
		if (RigPending()) { Status = TEXT("请先应用或还原当前关键帧。"); FocusPane(EPane::Rig); return; }
		bPlaying = false;
		Rig->SelectKey(Id);
		Timeline->SelectRigKey(Id);
		Preview->SelectRigKey(Id);
		Seek(TimeMs);
		FocusPane(EPane::Rig);
	}

	bool SDskWorkspace::ExportRig(const FString& Folder, bool bBake)
	{
		if (PendingProperties() || RigPending()) { Status = TEXT("导出前请应用或还原待编辑的属性。"); return false; }
		const auto* Action = Document->FindAction(Selected);
		if (!Action || !Action->CameraRig.bEnabled || !Document->Valid()) { Status = TEXT("请选择有效的摄影机轨迹。"); return false; }
		FTransform Anchor = FTransform::Identity, Target = FTransform::Identity;
		if (bBake && !Preview->RigBasis(Anchor, Target))
		{
			Status = TEXT("无法解析当前预览角色。请先绑定有效的锚点与注视对象。");
			return false;
		}
		ULevelSequence* Output = nullptr;
		const auto* LookAt = Action->CameraRig.LookAt.IsNone() ? nullptr : &Target;
		FString Report;
		// Asset creation can pump the editor. Pin the input data and fingerprint before starting it.
		const FDreamSkillAction Snapshot = *Action;
		const auto Fingerprint = Document->Set().Fingerprint;
		if (!ExportCameraSequence(Snapshot, Fingerprint, Folder, bBake, Anchor, LookAt, Output, Report) || !IsValid(Output))
		{
			Status = RigReport = Report.IsEmpty() ? TEXT("无法生成镜头序列。") : Report;
			return false;
		}
		RigSequence.Reset(Output);
		RigReport = Report;
		Status = (bBake ? TEXT("已烘焙固定角色的单向序列    ") : TEXT("已生成可回写序列    ")) + Output->GetName() + TEXT("    ") + Report;
		return true;
	}

	bool SDskWorkspace::ImportRig()
	{
		if (PendingProperties() || RigPending()) { Status = TEXT("导回前请应用或还原待编辑的属性。"); return false; }
		auto* Sequence = Cast<ULevelSequence>(RigSequence.Get());
		const auto* Action = Document->FindAction(Selected);
		if (!Action || !Action->CameraRig.bEnabled || !Document->Valid() || !Sequence)
		{
			Status = TEXT("请选中有效的原始镜头动作和对应的 Level Sequence。");
			return false;
		}
		const auto Fingerprint = Document->Set().Fingerprint;
		FString Report;
		FDreamSkillCameraRig Candidate;
		if (!ImportCameraSequence(Sequence, *Action, Fingerprint, Candidate, Report))
		{
			Status = RigReport = Report;
			return false;
		}
		FString Error;
		if (!RigEdit::WriteKeys(*Document, Selected, Fingerprint, Candidate.Keys, Error))
		{
			Status = RigReport = Error;
			return false;
		}
		Refresh();
		RigReport = Report;
		Status = TEXT("已检查序列并同步到草稿。保存前可撤销。    ") + Report;
		return true;
	}

	void SDskWorkspace::OpenRigSequence()
	{
		auto* Editors = GEditor ? GEditor->GetEditorSubsystem<UAssetEditorSubsystem>() : nullptr;
		if (!Editors || !RigSequence.IsValid() || !Editors->OpenEditorForAsset(RigSequence.Get()))
		{
			Status = TEXT("请先导出或选择 Level Sequence。");
		}
	}

	TSharedRef<SWidget> SDskWorkspace::RigPane()
	{
		Rig = SNew(SDskRigPanel);
		Rig->OnMessage = [this](FString Text) { Status = MoveTemp(Text); };
		Rig->OnJump = [this](int32 At) { bPlaying = false; Seek(At); };
		Rig->OnPick = [this](FName Id) { Preview->SelectRigKey(Id); Timeline->SelectRigKey(Id); };
		Rig->OnChanged = [this] { Refresh(); };
		Preview->OnRigPick = [this](FName Id, int32 At) { JumpToRigKey(Id, At); };
		Timeline->OnRigPick = Preview->OnRigPick;
		Timeline->OnRigEdit = [this](const FDreamSkillCameraKey& Key)
		{
			if (PendingProperties() || RigPending()) { Status = TEXT("请先应用或还原待编辑的属性。"); return; }
			const auto* Action = Document->FindAction(Selected);
			if (!Action || !Action->CameraRig.bEnabled) { return; }
			auto Keys = Action->CameraRig.Keys;
			auto* Edited = Keys.FindByPredicate([&Key](const auto& K) { return K.Id == Key.Id; });
			if (!Edited) { return; }
			Edited->FOV = Key.FOV;
			Edited->TimeMs = Key.TimeMs;
			Edited->Ease = Key.Ease;
			FString Error;
			if (!RigEdit::WriteKeys(*Document, Selected, Preview->RigFingerprint(), Keys, Error)) { Status = Error; return; }
			Refresh();
			JumpToRigKey(Key.Id, Key.TimeMs);
			Status = TEXT("已更新摄影机关键帧    ·    Ctrl+Z 撤销");
		};
		Preview->OnRigMove = [this](FName Id, FVector Position)
		{
			if (RigPending()) { Status = TEXT("请先处理当前关键帧的属性。"); return; }
			FString Error;
			if (!RigEdit::MoveKey(*Document, Selected, Preview->RigFingerprint(), Id, Position, Error))
			{
				Status = Error;
				return;
			}
			Refresh();
			JumpToRigKey(Id, PositionMs);
			Status = TEXT("已更新局部摄影机位置，可撤销。");
		};
		auto Export = [this](bool bBake)
		{
			bPlaying = false;
			if (ExportRig(TEXT("/Game/DreamSkill/Cameras"), bBake)) { OpenRigSequence(); }
			else { FMessageDialog::Open(EAppMsgType::Ok, FText::FromString(Status)); }
		};
		return SNew(SVerticalBox)
			+ SVerticalBox::Slot().FillHeight(1)[Rig.ToSharedRef()]
			+ SVerticalBox::Slot().AutoHeight()
			[Studio::Surface(FStyleColors::Header, SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth()[Studio::Tool("Icons.Save", TEXT("导出"),
					[Export] { Export(false); }, TEXT("新建可回写的 Level Sequence。手动旋转与局部位置，保留来源指纹。"), FStyleColors::AccentBlue)]
				+ SHorizontalBox::Slot().AutoWidth()[Studio::Tool(NAME_None, TEXT("烘焙"),
					[Export] { Export(true); }, TEXT("以当前固定角色朝向和位置生成单向序列，不可导回。"))]
				+ SHorizontalBox::Slot().AutoWidth()[Studio::Tool(NAME_None, TEXT("导回"), [this]
					{
						bPlaying = false;
						if (!ImportRig()) { FMessageDialog::Open(EAppMsgType::Ok, FText::FromString(Status)); }
					}, TEXT("校验来源与轨道，作为一次可撤销编辑导到当前动作草稿。"))]
				+ SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)
				[Studio::Tool(NAME_None, TEXT("Sequencer"), [this] { OpenRigSequence(); }, TEXT("打开选中序列"), FStyleColors::AccentBlue)]
			, FMargin(4, 1))]
			+ SVerticalBox::Slot().AutoHeight().Padding(6, 3)
			[
				SNew(SObjectPropertyEntryBox).AllowedClass(ULevelSequence::StaticClass())
				.ObjectPath_Lambda([this] { return RigSequence.IsValid() ? RigSequence->GetPathName() : FString(); })
				.OnObjectChanged_Lambda([this](const FAssetData& Data)
				{
					RigSequence.Reset(Cast<ULevelSequence>(Data.GetAsset()));
					RigReport.Reset();
				})
			];
	}
}
