// Copyright DreamMoon. All Rights Reserved.

#include "DskRigEdit.h"
#include "DskWorkspace.h"
#include "HAL/FileManager.h"
#include "Misc/Paths.h"

namespace UE::DreamSkill::Editor::RigEdit
{
	using FKey = FDreamSkillCameraKey;
	using namespace Lang;

	static bool Fail(FString& Error, const TCHAR* Message)
	{
		Error = Message;
		return false;
	}

	static FString Number(double Value)
	{
		FString Text = FString::Printf(TEXT("%.9f"), Value);
		while (Text.EndsWith(TEXT("0"))) { Text.LeftChopInline(1, EAllowShrinking::No); }
		Text.RemoveFromEnd(TEXT("."));
		return Text;
	}

	static FString Triple(double A, double B, double C, const TCHAR* Unit)
	{
		return TEXT("(") + Number(A) + Unit + TEXT(", ") + Number(B) + Unit + TEXT(", ") + Number(C) + Unit + TEXT(")");
	}

	static bool Same(const FKey& A, const FKey& B)
	{
		return A.Id == B.Id && A.TimeMs == B.TimeMs && A.Position.Equals(B.Position, 1.e-6) &&
			FMath::IsNearlyEqual(A.Rotation.Pitch, B.Rotation.Pitch, 1.e-6) &&
			FMath::IsNearlyEqual(A.Rotation.Yaw, B.Rotation.Yaw, 1.e-6) &&
			FMath::IsNearlyEqual(A.Rotation.Roll, B.Rotation.Roll, 1.e-6) &&
			A.FOV == B.FOV && A.Aperture == B.Aperture && A.FocusCm == B.FocusCm &&
			A.ShakeCm == B.ShakeCm && A.FrequencyHz == B.FrequencyHz && A.OrbitDeg == B.OrbitDeg && A.Ease == B.Ease;
	}

	static const FNode* Child(const FDocument& Doc, const FNode& Parent, ENodeKind Kind, FName Id)
	{
		for (int32 I : Parent.Children)
		{
			const auto& Node = Doc.Nodes[I];
			if (Node.Kind == Kind && FName(*Node.Name) == Id) { return &Node; }
		}
		return nullptr;
	}

	static FString Indent(const FString& Text, int32 Offset)
	{
		int32 Start = Offset;
		while (Start && (Text[Start - 1] == '\t' || Text[Start - 1] == ' ')) { --Start; }
		if (Start && Text[Start - 1] != '\n' && Text[Start - 1] != '\r') { return {}; }
		return Text.Mid(Start, Offset - Start);
	}

	// Apply right to left so the original parser offsets remain valid.
	struct FPatch
	{
		int32 At, Length;
		FString Text;

		static void Apply(TArray<FPatch>& Edits, FString& Source, int32 Base = 0)
		{
			Edits.Sort([](const FPatch& A, const FPatch& B) { return A.At > B.At; });
			for (const auto& Edit : Edits)
			{
				const int32 Offset = Edit.At - Base;
				Source.RemoveAt(Offset, Edit.Length, EAllowShrinking::No);
				Source.InsertAt(Offset, Edit.Text);
			}
		}
	};

	struct FWriter
	{
		const FDocument& Doc;
		FString NL, Unit, Pad;

		FPatch Append(const FNode& Parent, const FString& Lines) const
		{
			const int32 Close = Parent.Span.End() - 1;
			const int32 At = Close - Indent(Doc.Source, Close).Len();
			const bool bInline = At > 0 && Doc.Source[At - 1] != '\n' && Doc.Source[At - 1] != '\r';
			return {At, 0, (bInline ? NL : FString()) + Lines + NL + (bInline ? Indent(Doc.Source, Parent.Span.Offset) : FString())};
		}

		// Existing blocks retain spelling, field order, comments and any unrelated members.
		FString Block(const FKey& Key, const FNode* Site, const FKey* Old) const
		{
			TArray<FPatch> Edits;
			TArray<FString> Added;
			const FString Base = Site ? Indent(Doc.Source, Site->Span.Offset) : Pad;
			auto Field = [&](const TCHAR* Name, const FString& Value)
			{
				if (Site)
				{
					if (const auto* Node = Child(Doc, *Site, ENodeKind::Field, Name))
					{
						Edits.Add({Node->ValueSpan.Offset, Node->ValueSpan.Length, Value});
						return;
					}
				}
				Added.Add(Base + Unit + Name + TEXT(" = ") + Value);
			};
			if (!Old || Key.TimeMs != Old->TimeMs) { Field(TEXT("Time"), FString::FromInt(Key.TimeMs) + TEXT("ms")); }
			if (!Old || Key.Position != Old->Position) { Field(TEXT("Position"), Triple(Key.Position.X, Key.Position.Y, Key.Position.Z, TEXT("cm"))); }
			if (!Old || Key.Rotation != Old->Rotation) { Field(TEXT("Rotation"), Triple(Key.Rotation.Pitch, Key.Rotation.Yaw, Key.Rotation.Roll, TEXT(""))); }
			if (!Old || Key.FOV != Old->FOV) { Field(TEXT("FOV"), Number(Key.FOV)); }
			if (!Old || Key.FocusCm != Old->FocusCm) { Field(TEXT("Focus"), Number(Key.FocusCm) + TEXT("cm")); }
			if (!Old || Key.Aperture != Old->Aperture) { Field(TEXT("Aperture"), Number(Key.Aperture)); }
			if (!Old || Key.OrbitDeg != Old->OrbitDeg) { Field(TEXT("Orbit"), Number(Key.OrbitDeg)); }
			if (!Old || Key.ShakeCm != Old->ShakeCm) { Field(TEXT("Shake"), Number(Key.ShakeCm) + TEXT("cm")); }
			if (!Old || Key.FrequencyHz != Old->FrequencyHz) { Field(TEXT("Frequency"), Number(Key.FrequencyHz)); }
			if (!Old || Key.Ease != Old->Ease)
			{
				static const TCHAR* Names[] = { TEXT("Linear"), TEXT("Smooth"), TEXT("Step"), TEXT("Rail") };
				Field(TEXT("Ease"), Names[uint8(Key.Ease)]);
			}
			const FString Lines = FString::Join(Added, *NL);
			if (!Site) { return Key.Id.ToString() + TEXT(" {") + NL + Lines + NL + Base + TEXT("}"); }
			if (!Added.IsEmpty()) { Edits.Add(Append(*Site, Lines)); }
			FString Text = Doc.Slice(Site->Span);
			FPatch::Apply(Edits, Text, Site->Span.Offset);
			return Text;
		}
	};

	bool WriteKeys(FWorkspace& Workspace, FName State, const FString& ExpectedFingerprint,
		TConstArrayView<FKey> Keys, FString& Error)
	{
		Error.Reset();
		if (!Workspace.Valid() || ExpectedFingerprint.IsEmpty() || Workspace.Set().Fingerprint != ExpectedFingerprint)
		{
			return Fail(Error, TEXT("草稿版本已变化或校验失败，请重新加载镜头后再编辑。"));
		}
		const auto* Action = Workspace.FindAction(State);
		FString Slot, Id;
		if (!Action || !State.ToString().Split(TEXT("."), &Slot, &Id) || !Action->View.bEnabled)
		{
			return Fail(Error, TEXT("请选择包含 View 的动作。"));
		}
		auto Rig = Action->CameraRig;
		Rig.bEnabled = true;
		Rig.Keys.Reset(Keys.Num());
		Rig.Keys.Append(Keys.GetData(), Keys.Num());
		Rig.Keys.Sort([](const FKey& A, const FKey& B) { return A.TimeMs < B.TimeMs; });
		TArray<FToken> Tokens;
		TArray<FDiagnostic> Diagnostics;
		for (const auto& Key : Rig.Keys)
		{
			if (Key.Id.IsNone() || !Tokenize(Key.Id.ToString(), Tokens, Diagnostics) || Tokens.Num() != 2 || !Tokens[0].Is(ETokenKind::Identifier))
			{
				return Fail(Error, TEXT("关键帧名称必须是单个合法标识。"));
			}
		}
		if (!Rig.Validate(Action->View.RecoverMs, Error)) { return false; }

		const auto& Skill = Workspace.Set().Slots.FindChecked(FName(*Slot));
		const FString File = Skill.SkillId.ToString() + TEXT(".dsk");
		for (const auto& Pair : Workspace.Set().Slots)
		{
			if (Pair.Key != FName(*Slot) && Pair.Value.SkillId == Skill.SkillId) { return Fail(Error, TEXT("技能由多个槽位共用，请在源码中编辑。")); }
		}
		for (const auto& Path : Workspace.Set().Dependencies)
		{
			if (!Workspace.MatchesDisk(Path)) { Error = TEXT("磁盘文件已改变，请先核对外部修改  ") + Path; return false; }
		}
		if (IFileManager::Get().IsReadOnly(*(Workspace.Root() / File))) { return Fail(Error, TEXT("技能文件只读。")); }
		FDocument Doc;
		if (!Parse(Workspace.Draft(File), Doc, Diagnostics, File)) { return Fail(Error, TEXT("无法解析当前技能草稿。")); }
		const FNode* Local = Child(Doc, Doc.Nodes[Doc.Root], ENodeKind::Action, FName(*Id));
		if (!Local || Local->bOverride || Local->ValueSpan.Length) { return Fail(Error, TEXT("模板和继承动作请在源码中编辑。")); }
		const auto* Camera = Child(Doc, *Local, ENodeKind::Group, TEXT("CameraRig"));
		const auto* Group = Camera ? Child(Doc, *Camera, ENodeKind::Group, TEXT("Keys")) : nullptr;
		if ((Camera && !Group) || Action->CameraRig.bEnabled != (Group != nullptr)) { return Fail(Error, TEXT("镜头声明与编译结果不一致。")); }

		const FString Base = Indent(Doc.Source, Local->Span.Offset);
		const FString Unit = Base.Contains(TEXT("\t")) ? TEXT("\t") : TEXT("    ");
		const FString NL = Doc.Source.Contains(TEXT("\r\n")) ? TEXT("\r\n") : Doc.Source.Contains(TEXT("\r")) ? TEXT("\r") : TEXT("\n");
		const FString Pad = Base + Unit + Unit + Unit;
		FWriter Writer{Doc, NL, Unit, Pad};
		TArray<FPatch> Edits;
		TMap<FName, const FNode*> Sites;
		TArray<const FNode*> Kept;
		for (const auto& Old : Action->CameraRig.Keys)
		{
			const auto* Site = Group ? Child(Doc, *Group, ENodeKind::Group, Old.Id) : nullptr;
			const auto* Mapping = Workspace.Set().CameraKeySources.Find(State.ToString() + TEXT(".") + Old.Id.ToString());
			if (!Site || !Mapping || Mapping->bReadOnly || Mapping->File != File || Site->Span.Offset != Mapping->Site.Offset)
			{
				return Fail(Error, TEXT("关键帧没有独立的本地定义，请在源码中检查共享或继承关系。"));
			}
			Sites.Add(Old.Id, Site);
			if (Rig.Keys.ContainsByPredicate([&](const FKey& Key) { return Key.Id == Old.Id; })) { Kept.Add(Site); }
			else
			{
				// Comments are authored content. Retain even those inside a removed key.
				FString Notes;
				for (const auto& Token : Doc.Tokens)
				{
					if (Token.Is(ETokenKind::Comment) && Token.Span.Offset >= Site->Span.Offset && Token.Span.End() <= Site->Span.End())
					{ Notes += Token.Text + NL + Pad; }
				}
				Edits.Add({Site->Span.Offset, Site->Span.Length, MoveTemp(Notes)});
			}
		}

		// Reuse existing key positions in source order. New keys go immediately before the next retained key.
		int32 Index = 0;
		FString Insert;
		for (const auto& Key : Rig.Keys)
		{
			const auto* Old = Action->CameraRig.Keys.FindByPredicate([&](const FKey& Item) { return Item.Id == Key.Id; });
			const FString Text = Writer.Block(Key, Sites.FindRef(Key.Id), Old);
			if (!Old) { Insert += Text + NL + Pad; continue; }
			const auto& Span = Kept[Index++]->Span;
			Edits.Add({Span.Offset, Span.Length, Insert + Text});
			Insert.Reset();
		}
		if (!Insert.IsEmpty())
		{
			Insert.LeftChopInline(NL.Len() + Pad.Len());
			if (Group) { Edits.Add(Writer.Append(*Group, Pad + Insert)); }
			else
			{
				const FString Inner = Base + Unit;
				Edits.Add(Writer.Append(*Local, Inner + TEXT("CameraRig {") + NL + Inner + Unit + TEXT("Anchor = Self") +
					NL + Inner + Unit + TEXT("Keys {") + NL + Pad + Insert + NL + Inner + Unit + TEXT("}") + NL + Inner + TEXT("}")));
			}
		}
		FPatch::Apply(Edits, Doc.Source);
		return Workspace.ApplyDraft(File, MoveTemp(Doc.Source), Error, [&](const FWorkspace& Candidate)
		{
			const auto* Updated = Candidate.FindAction(State);
			if (!Updated || !Updated->CameraRig.bEnabled || Updated->CameraRig.Keys.Num() != Rig.Keys.Num())
			{
				return Fail(Error, TEXT("关键帧数量未能完整写回，已保留原稿。"));
			}
			for (int32 I = 0; I < Rig.Keys.Num(); ++I)
			{
				if (!Same(Updated->CameraRig.Keys[I], Rig.Keys[I])) { return Fail(Error, TEXT("镜头时间或属性精度无法往返，已保留原稿。")); }
			}
			return true;
		});
	}

	bool MoveKey(FWorkspace& Workspace, FName State, const FString& ExpectedFingerprint, FName Id, FVector Position, FString& Error)
	{
		const auto* Action = Workspace.FindAction(State);
		if (!Action) { return Fail(Error, TEXT("未找到动作。")); }
		auto Keys = Action->CameraRig.Keys;
		auto* Key = Keys.FindByPredicate([Id](const FKey& K) { return K.Id == Id; });
		if (!Key) { return Fail(Error, TEXT("关键帧已失效，请重新选择。")); }
		Key->Position = Position;
		return WriteKeys(Workspace, State, ExpectedFingerprint, Keys, Error);
	}
}
