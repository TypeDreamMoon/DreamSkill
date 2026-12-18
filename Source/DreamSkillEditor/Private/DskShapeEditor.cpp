// Copyright DreamMoon. All Rights Reserved.

#include "DskShapeEditor.h"
#include "DskSlate.h"
#include "DskWorkspace.h"
#include "Components/SkinnedMeshComponent.h"
#include "PrimitiveDrawingUtils.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Input/SSpinBox.h"
#include "Widgets/SNullWidget.h"

namespace UE::DreamSkill::Editor
{
	namespace Shapes
	{
		using EType = EDreamSkillHitShape;

		static const TCHAR* Title(EType Type)
		{
			switch (Type)
			{
			case EType::Box: return TEXT("盒体");
			case EType::Capsule: return TEXT("胶囊");
			case EType::SocketSweep: return TEXT("双挂点扫掠");
			default: return TEXT("球体");
			}
		}

		static bool Identifier(const FString& Value)
		{
			TArray<Lang::FToken> Tokens;
			TArray<Lang::FDiagnostic> Issues;
			return Value.Len() < NAME_SIZE && !Value.Equals(TEXT("None"), ESearchCase::IgnoreCase)
				&& Lang::Tokenize(Value, Tokens, Issues) && Tokens.Num() == 2 && Tokens[0].Is(Lang::ETokenKind::Identifier);
		}

		static const Lang::FNode* LocalHit(const FShapeDraft& Draft, Lang::FDocument& Parsed)
		{
			TArray<Lang::FDiagnostic> Issues;
			if (!Draft.File.EndsWith(TEXT(".dsk")) || !Lang::Parse(Draft.Source, Parsed, Issues, Draft.File)) { return nullptr; }
			return Parsed.Nodes.FindByPredicate([&](const auto& Node)
			{
				return Node.Kind == Lang::ENodeKind::Hit && Node.Parent == Parsed.Root
					&& !Node.Children.IsEmpty() && FName(*Node.Name) == Draft.Hit.Id;
			});
		}

		static bool OnMesh(const FShapeDraft& Draft, const USkinnedMeshComponent* Body, FShapePose& Pose, FString& Error)
		{
			if (!Body || !Body->GetSkinnedAsset()) { Error = TEXT("请先选择骨骼网格"); return false; }
			return Draft.Resolve([Body](FName Name, FTransform& Frame)
			{
				// There is no gameplay actor in the preview scene. Self uses the preview root.
				if (Name == TEXT("Self")) { Frame = Body->GetComponentTransform(); return true; }
				if (!Body->DoesSocketExist(Name)) { return false; }
				Frame = Body->GetSocketTransform(Name, RTS_World);
				return true;
			}, Pose, Error);
		}
	}

	void FShapeEditor::Select(const FWorkspace& Document, FGuid Id)
	{
		Current.Reset();
		const auto* Site = Document.Set().ClipSources.Find(Id);
		if (!Site) { return; }
		for (const auto& Pair : Document.Set().Slots)
		{
			const auto& Skill = Pair.Value;
			for (const auto& Action : Skill.Actions)
			{
				const auto* Clip = Action.Clips.FindByPredicate([Id](const auto& Item) { return Item.StableId == Id; });
				if (!Clip) { continue; }
				if (Clip->Track != TEXT("hit") || Clip->Verb != TEXT("detect")) { return; }
				TArray<FString> Parts;
				Clip->Arguments.ParseIntoArrayWS(Parts);
				const auto* Hit = Parts.IsEmpty() ? nullptr : Skill.FindHit(FName(*Parts[0]));
				if (!Hit) { return; }

				Current = MakeShared<FShapeDraft>();
				Current->Hit = *Hit;
				Current->Slot = Pair.Key;
				Current->Fingerprint = Document.Set().Fingerprint;
				Current->File = Site->File;
				Current->Source = Document.Draft(Site->File);
				const bool bSweep = Hit->Shape == Shapes::EType::SocketSweep;
				Current->Anchor = (bSweep ? Hit->From : Hit->Socket.IsNone() ? Hit->Origin : Hit->Socket).ToString();
				if (bSweep) { Current->Tip = Hit->To.ToString(); }
				for (const auto& Owner : Skill.Actions)
				{
					for (const auto& Event : Owner.HitEvents)
					{
						if (Event.Hit == Hit->Id) { ++Current->Uses; }
					}
				}
				Lang::FDocument Parsed;
				Current->bReadOnly = !Site->DefinitionFile.IsEmpty() || !Shapes::LocalHit(*Current, Parsed)
					|| FName(*Parsed.Nodes[Parsed.Root].Name) != Skill.SkillId;
				return;
			}
		}
	}

	bool FShapeDraft::ScaleFrom(const FDreamSkillHitDefinition& Initial, double DeltaPixels)
	{
		if (bReadOnly || Initial.Shape != Hit.Shape || !FMath::IsFinite(DeltaPixels)) { return false; }
		const double Scale = FMath::Exp2(FMath::Clamp(DeltaPixels / 160., -8., 8.));
		if (Hit.Shape == EDreamSkillHitShape::Box)
		{
			const FVector Extent = Initial.HalfExtentCm * Scale;
			if (Extent.ContainsNaN() || Extent.GetMin() < .001 || Extent.GetMax() > MAX_flt) { return false; }
			Hit.HalfExtentCm = Extent;
		}
		else
		{
			const double Radius = Initial.RadiusCm * Scale;
			const double Height = Initial.HalfHeightCm * Scale;
			if (Radius < .001 || Radius > MAX_flt || Height > MAX_flt) { return false; }
			Hit.RadiusCm = static_cast<float>(Radius);
			if (Hit.Shape == EDreamSkillHitShape::Capsule) { Hit.HalfHeightCm = static_cast<float>(Height); }
		}
		return true;
	}

	bool FShapeDraft::Resolve(TFunctionRef<bool(FName, FTransform&)> Lookup, FShapePose& Pose, FString& Error) const
	{
		using EType = Shapes::EType;
		Error.Reset();
		const bool bSweep = Hit.Shape == EType::SocketSweep;
		if (!Shapes::Identifier(Anchor) || (bSweep && (!Shapes::Identifier(Tip) || Anchor.Equals(Tip, ESearchCase::IgnoreCase))))
		{
			Error = TEXT("挂点须为有效名称，扫掠两端不能同名");
			return false;
		}
		if (Hit.Shape == EType::Capsule && Hit.HalfHeightCm < Hit.RadiusCm)
		{
			Error = TEXT("胶囊半高须包含端盖，不能小于半径");
			return false;
		}
		auto Read = [&](const FString& Name, FTransform& Out)
		{
			if (Lookup(FName(*Name), Out) && Out.IsValid()) { return true; }
			Error = TEXT("预览网格找不到有效挂点或骨骼  ·  ") + Name;
			return false;
		};
		if (!Read(Anchor, Pose.Frame)) { return false; }
		Pose.Frame.SetScale3D(FVector::OneVector);
		Pose.HalfHeight = Hit.HalfHeightCm;
		if (bSweep)
		{
			FTransform End;
			if (!Read(Tip, End)) { return false; }
			const FVector Start = Pose.Frame.GetLocation();
			const FVector Span = End.GetLocation() - Start;
			const double Length = Span.Size();
			const bool bPoint = Length <= UE_KINDA_SMALL_NUMBER;
			Pose.Frame = FTransform(bPoint ? FQuat::Identity : FQuat::FindBetweenNormals(FVector::UpVector, Span / Length), Start + Span * .5);
			Pose.HalfHeight = Hit.RadiusCm + (bPoint ? 0. : Length * .5);
		}
		return true;
	}

	bool FShapeDraft::Apply(FWorkspace& Document, FString& Error) const
	{
		Error.Reset();
		if (bReadOnly) { Error = TEXT("共享或继承定义只读"); return false; }
		const auto* Owner = Document.Set().Slots.Find(Slot);
		const auto* Before = Owner ? Owner->FindHit(Hit.Id) : nullptr;
		if (!Before || Document.Set().Fingerprint != Fingerprint || !Document.Draft(File).Equals(Source, ESearchCase::CaseSensitive))
		{
			Error = TEXT("草稿已变更，请重新选择片段");
			return false;
		}
		// A missing preview socket can still be supplied by a weapon in the game.
		FShapePose Pose;
		if (!Resolve([](FName, FTransform& Out) { Out = FTransform::Identity; return true; }, Pose, Error)) { return false; }
		Lang::FDocument Parsed;
		const auto* Node = Shapes::LocalHit(*this, Parsed);
		if (!Node) { Error = TEXT("无法定位当前技能的 Hit 定义"); return false; }
		const bool bSweep = Hit.Shape == Shapes::EType::SocketSweep;
		const FString Key = bSweep ? TEXT("From") : Hit.Socket.IsNone() ? TEXT("Origin") : TEXT("Socket");
		FString Edited = Source;
		// Work backwards in original offsets. Preserve comments, tuple spacing and untouched numeric spelling.
		for (int32 I = Node->Children.Num() - 1; I >= 0; --I)
		{
			const auto& Field = Parsed.Nodes[Node->Children[I]];
			const auto Span = Field.ValueSpan;
			auto Replace = [&](Lang::FSpan Range, const FString& Value)
			{
				Edited.RemoveAt(Range.Offset, Range.Length, EAllowShrinking::No);
				Edited.InsertAt(Range.Offset, Value);
			};
			if (Field.Name == Key || (bSweep && Field.Name == TEXT("To")))
			{
				const FString& Name = Field.Name == Key ? Anchor : Tip;
				const FName Old = Field.Name == TEXT("To") ? Before->To : bSweep ? Before->From
					: Before->Socket.IsNone() ? Before->Origin : Before->Socket;
				if (FName(*Name) != Old) { Replace(Span, Name); }
			}
			else if (Field.Name == TEXT("HalfExtent") && Hit.Shape == Shapes::EType::Box && Hit.HalfExtentCm != Before->HalfExtentCm)
			{
				int32 Axis = 2;
				for (int32 J = Parsed.Tokens.Num() - 1; J >= 0 && Axis >= 0; --J)
				{
					const auto& Token = Parsed.Tokens[J];
					if (Token.Span.Offset < Span.Offset) { break; }
					if (Token.Span.End() > Span.End() || !Token.Is(Lang::ETokenKind::Number)) { continue; }
					const double Value = Hit.HalfExtentCm[Axis--];
					if (Value != Token.Number) { Replace(Token.Span, FString::SanitizeFloat(Value, 0) + TEXT("cm")); }
				}
				if (Axis >= 0) { Error = TEXT("盒体尺寸引用了常量，请在源码中调整"); return false; }
			}
			else if ((Field.Name == TEXT("Radius") && Hit.Shape != Shapes::EType::Box)
				|| (Field.Name == TEXT("HalfHeight") && Hit.Shape == Shapes::EType::Capsule))
			{
				const bool bRadius = Field.Name == TEXT("Radius");
				const float Value = bRadius ? Hit.RadiusCm : Hit.HalfHeightCm;
				if (Value != (bRadius ? Before->RadiusCm : Before->HalfHeightCm))
				{
					Replace(Span, FString::SanitizeFloat(Value, 0) + TEXT("cm"));
				}
			}
		}
		if (Edited.Equals(Source, ESearchCase::CaseSensitive)) { Error = TEXT("碰撞参数未改变"); return false; }
		return Document.ApplyDraft(File, MoveTemp(Edited), Error);
	}

	TSharedRef<SWidget> FShapeEditor::Controls(TSharedRef<FWorkspace> Document, TFunction<void(FString)> Completed, TFunction<void()> Redraw)
	{
		using EType = Shapes::EType;
		if (!Current) { return SNullWidget::NullWidget; }
		const auto Draft = Current.ToSharedRef();
		const auto& Hit = Draft->Hit;
		const bool bSweep = Hit.Shape == EType::SocketSweep;
		auto Panel = SNew(SVerticalBox);
		Panel->AddSlot().AutoHeight().Padding(0, 0, 0, 4)
			[Studio::Label(FString::Printf(TEXT("%s   /   %s"), Shapes::Title(Hit.Shape), *Hit.Id.ToString()), FStyleColors::AccentRed, 10, true)];
		auto Field = [&](FString Key, TSharedRef<SWidget> Control)
		{
			Control->SetEnabled(!Draft->bReadOnly);
			Panel->AddSlot().AutoHeight().Padding(0, 2)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
				[SNew(SBox).WidthOverride(77)[Studio::Label(Key, FStyleColors::Foreground, 9)]]
				+ SHorizontalBox::Slot().FillWidth(1)[Control]
			];
		};
		auto Socket = [&](FString Label, bool bEnd)
		{
			Field(Label, SNew(SEditableTextBox)
				.Text(FText::FromString(bEnd ? Draft->Tip : Draft->Anchor))
				.SelectAllTextWhenFocused(true).Padding(FMargin(6, 3))
				.ToolTipText(INVTEXT("输入骨骼、Socket 名或 Self。预览网格可以缺少项目武器上的挂点。"))
				.OnTextChanged_Lambda([Draft, Redraw, bEnd](const FText& Text)
				{
					(bEnd ? Draft->Tip : Draft->Anchor) = Text.ToString().TrimStartAndEnd();
					Redraw();
				}));
		};
		Socket(bSweep ? TEXT("起点 From") : Hit.Socket.IsNone() ? TEXT("原点 Origin") : TEXT("挂点 Socket"), false);
		if (bSweep) { Socket(TEXT("终点 To"), true); }

		auto Dimension = [&](FString Label, TFunction<double(const FDreamSkillHitDefinition&)> Read, TFunction<void(FDreamSkillHitDefinition&, double)> Set)
		{
			Field(Label, SNew(SSpinBox<double>).Value_Lambda([Draft, Read] { return Read(Draft->Hit); }).MinValue(.001).Delta(.1).LinearDeltaSensitivity(2)
				.MaxFractionalDigits(4).ToolTipText(INVTEXT("左右拖动预览尺寸，或单击输入厘米数"))
				.OnValueChanged_Lambda([Draft, Redraw, Set](double V)
				{
					if (!FMath::IsFinite(V) || V > MAX_flt) { return; }
					Set(Draft->Hit, V);
					Redraw();
				}));
		};
		if (Hit.Shape == EType::Box)
		{
			for (int32 Axis = 0; Axis < 3; ++Axis)
			{
				Dimension(FString::Printf(TEXT("半长 %c  cm"), TEXT('X') + Axis), [Axis](const auto& Shape) { return Shape.HalfExtentCm[Axis]; },
					[Axis](auto& Shape, double V) { Shape.HalfExtentCm[Axis] = V; });
			}
		}
		else
		{
			Dimension(TEXT("半径  cm"), [](const auto& Shape) { return Shape.RadiusCm; }, [](auto& Shape, double V) { Shape.RadiusCm = static_cast<float>(V); });
			if (Hit.Shape == EType::Capsule)
			{
				Dimension(TEXT("半高  cm"), [](const auto& Shape) { return Shape.HalfHeightCm; }, [](auto& Shape, double V) { Shape.HalfHeightCm = static_cast<float>(V); });
			}
		}
		auto Note = [&](FString Message, FSlateColor Tint)
		{
			Panel->AddSlot().AutoHeight().Padding(0, 3)
				[SNew(STextBlock).Text(FText::FromString(Message)).ColorAndOpacity(Tint).Font(Studio::Font(9)).AutoWrapText(true)];
		};
		if (bSweep) { Note(TEXT("箭头从起点指向终点。预览仅显示当前姿态。"), FStyleColors::Foreground); }
		else if (Hit.Shape != EType::Sphere) { Note(TEXT("方向跟随挂点旋转，尺寸不随挂点缩放。"), FStyleColors::Foreground); }
		if (Draft->bReadOnly)
		{
			Note(TEXT("来自模板或继承定义，只读。请在源码中检查共享范围。"), FStyleColors::Warning);
		}
		else
		{
			Note(TEXT("预览中按住 Shift 左右拖动可缩放，按 Esc 取消本次拖动。"), FStyleColors::Foreground);
			if (Draft->Uses > 1) { Note(FString::Printf(TEXT("此修改会影响技能内的 %d 个检测片段。"), Draft->Uses), FStyleColors::Warning); }
			Panel->AddSlot().AutoHeight().HAlign(HAlign_Left).Padding(0, 5, 0, 0)
			[
				Studio::Surface(FStyleColors::SelectParent, Studio::Tool("Icons.Check", TEXT("应用碰撞参数"),
					[Draft, Document, Completed]
					{
						FString Error;
						Draft->Apply(*Document, Error);
						Completed(Error);
					}, TEXT("写入技能草稿并校验，可一次撤销"), FStyleColors::AccentBlue), 0, true)
			];
		}
		return Studio::Surface(FStyleColors::Header, Panel, 9, true);
	}

	FString FShapeEditor::Hint(const USkinnedMeshComponent* Body) const
	{
		if (!Current) { return {}; }
		FShapePose Pose;
		FString Error;
		if (!Shapes::OnMesh(*Current, Body, Pose, Error)) { return Error; }
		return Current->Hit.Id.ToString() + TEXT("  ·  ") + Shapes::Title(Current->Hit.Shape) + TEXT("  ·  当前姿态预览");
	}

	void FShapeEditor::Draw(FPrimitiveDrawInterface* PDI, const USkinnedMeshComponent* Body) const
	{
		using EType = Shapes::EType;
		FShapePose Pose;
		FString Error;
		if (!Current || !PDI || !Shapes::OnMesh(*Current, Body, Pose, Error)) { return; }
		const auto& Hit = Current->Hit;
		const FVector Center = Pose.Frame.GetLocation();
		const auto Color = FStyleColors::AccentRed.GetSpecifiedColor();
		const auto Axis = FStyleColors::AccentYellow.GetSpecifiedColor();
		const FVector Z = Pose.Frame.GetUnitAxis(EAxis::Z);
		if (Hit.Shape == EType::Box)
		{
			DrawWireBox(PDI, Pose.Frame.ToMatrixNoScale(), FBox(-Hit.HalfExtentCm, Hit.HalfExtentCm), Color, SDPG_Foreground, 0.75f, 0.f, true);
		}
		else if (Hit.Shape == EType::Sphere || Pose.HalfHeight <= Hit.RadiusCm)
		{
			DrawWireSphere(PDI, Center, Color, Hit.RadiusCm, 32, SDPG_Foreground, 0.75f, 0.f, true);
		}
		else
		{
			DrawWireCapsule(PDI, Center, Pose.Frame.GetUnitAxis(EAxis::X), Pose.Frame.GetUnitAxis(EAxis::Y),
				Z, Color, Hit.RadiusCm, Pose.HalfHeight, 32, SDPG_Foreground, 0.75f, 0.f, true);
		}
		if (Hit.Shape == EType::SocketSweep && Pose.HalfHeight > Hit.RadiusCm)
		{
			const FVector Offset = Z * (Pose.HalfHeight - Hit.RadiusCm);
			const FVector End = Center + Offset;
			PDI->DrawLine(Center - Offset, End, Axis, SDPG_Foreground, 2.f, 0.f, true);
			const double Arrow = FMath::Min(Offset.Size(), 8.);
			for (double Side : { -0.5, 0.5 })
			{
				PDI->DrawLine(End, End - Arrow * (Z + Side * Pose.Frame.GetUnitAxis(EAxis::X)), Axis, SDPG_Foreground, 2.f, 0.f, true);
			}
			PDI->DrawPoint(Center - Offset, Axis, 6.f, SDPG_Foreground);
		}
		else { PDI->DrawPoint(Center, Axis, 6.f, SDPG_Foreground); }
	}
}
