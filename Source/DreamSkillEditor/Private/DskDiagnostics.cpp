// Copyright DreamMoon. All Rights Reserved.

#include "DskDiagnostics.h"
#include "DskWorkspace.h"
#include "DskEffectPreview.h"
#include "DreamSkillAnimPlan.h"
#include "DreamSkillBackendRegistry.h"
#include "DreamSkillTrackRegistry.h"
#include "Animation/AnimMontage.h"
#include "Animation/AnimSequence.h"
#include "Animation/AnimSequenceBase.h"
#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Misc/Paths.h"
#include "NiagaraSystem.h"
#include "Sound/SoundBase.h"

namespace UE::DreamSkill::Editor::Audit
{
	namespace
	{
		FRow& Add(TArray<FRow>& Rows, EGroup Group, ELevel Level, FString Title, FString Advice, FLocation Site = {})
		{
			auto& Row = Rows.AddDefaulted_GetRef();
			Row.Group = Group;
			Row.Level = Level;
			Row.Title = MoveTemp(Title);
			Row.Advice = MoveTemp(Advice);
			Row.Site = MoveTemp(Site);
			return Row;
		}

		// Compilation discards the IR on failure. Index the actual draft, never a prior successful set.
		struct FIndex
		{
			TMap<FString, FLocation> References, Symbols;
			FLocation Backend;

			void Read(const FString& File, const FString& Text)
			{
				if (!File.EndsWith(TEXT(".dsk")) && !File.EndsWith(TEXT(".dsks")) && !File.EndsWith(TEXT(".dskl"))) { return; }
				Lang::FDocument Parsed;
				TArray<Lang::FDiagnostic> Errors;
				Lang::Parse(Text, Parsed, Errors, File);
				for (const auto& Token : Parsed.Tokens)
				{
					if (Token.Is(Lang::ETokenKind::Identifier) || Token.Is(Lang::ETokenKind::String))
					{
						Symbols.FindOrAdd(Token.Text, FLocation{ File, Token.Span.Line, Token.Span.Column });
					}
				}
				for (const auto& Node : Parsed.Nodes)
				{
					const auto Value = Parsed.Slice(Node.ValueSpan);
					const FLocation Here{ File, Node.ValueSpan.Line, Node.ValueSpan.Column };
					if (Node.Kind == Lang::ENodeKind::Import)
					{
						FString Path = FPaths::GetPath(File) / Node.ImportPath;
						FPaths::CollapseRelativeDirectories(Path);
						References.Add(Path, Here);
					}
					if (!Node.Base.IsEmpty() && Node.Parent == INDEX_NONE)
					{
						References.Add(FPaths::GetPath(File) / (Node.Base + TEXT(".") + FPaths::GetExtension(File)),
							FLocation{ File, Node.Span.Line, Node.Span.Column });
					}
					if (Node.Kind != Lang::ENodeKind::Field || !Parsed.Nodes.IsValidIndex(Node.Parent)) { continue; }
					if (Node.Name == TEXT("Backend") && File.EndsWith(TEXT(".dsks"))) { Backend = Here; }
					if (Node.Name == TEXT("Tree") || Node.Name == TEXT("Stage")) { References.Add(Value.TrimQuotes(), Here); }
					if (Parsed.Nodes[Node.Parent].Name == TEXT("Skills")) { References.Add(Value + TEXT(".dsk"), Here); }
				}
			}
		};

		FString Replacement(const FWorkspace& Doc, const FString& File, FLocation& Site)
		{
			Lang::FDocument Parsed;
			TArray<Lang::FDiagnostic> Errors;
			if (!Lang::Parse(Doc.Draft(File), Parsed, Errors, File)) { return {}; }
			const auto& Root = Parsed.Nodes[Parsed.Root];
			const FString Name = FPaths::GetBaseFilename(File);
			if (Name.IsEmpty() || Name == Root.Name || Name.Len() >= NAME_SIZE || Name.Equals(TEXT("None"), ESearchCase::IgnoreCase)) { return {}; }
			const auto Span = Root.NameSpan;
			Site = { File, Span.Line, Span.Column };
			return Parsed.Source.Left(Span.Offset) + Name + Parsed.Source.Mid(Span.End());
		}

		void CompilerIssue(TArray<FRow>& Rows, const FWorkspace& Doc, const FIndex& Index, const Compiler::FIssue& Issue)
		{
			const auto& D = Issue.Diagnostic;
			FLocation Site{ Issue.File, FMath::Max(1, D.Span.Line), FMath::Max(1, D.Span.Column) };
			const bool bMissing = !Doc.Files().Contains(Issue.File);
			if (bMissing) { Site = Index.References.FindRef(Issue.File); }
			EGroup Group = EGroup::Source;
			FString Advice = TEXT("检查标记位置的名称、单位与括号，修改后重新校验。");
			if (D.Code == TEXT("DSK4107"))
			{
				Group = EGroup::Track;
				Advice = TEXT("在「注册轨道」核对提供方、Type、Version 与必填参数。注册后重新校验。");
			}
			else if (D.Code.StartsWith(TEXT("DSK32")) || D.Code == TEXT("DSK4103") || D.Code == TEXT("DSK4105")
				|| Issue.File.EndsWith(TEXT(".dstage")) || Issue.File.EndsWith(TEXT(".stage")))
			{
				Group = EGroup::Stage;
				Advice = D.Code == TEXT("DSK3203") ? TEXT("启用 DreamStage 并重新构建编辑器，或移除依赖该插件的演出。")
					: TEXT("核对演出路径、动作时长与镜头切换时间，确保回场在 Recover 之前完成。");
			}
			else if (D.Code == TEXT("DSK1102") || D.Code == TEXT("DSK1103") || D.Code == TEXT("DSK1104"))
			{
				Group = EGroup::File;
				Advice = TEXT("检查技能集目录内的相对路径、扩展名和 UTF-8 编码。恢复文件后重新校验。");
			}
			else if (D.Code == TEXT("DSK1101")) { Advice = TEXT("检查顶层声明是否与文件同名，排除同名声明。"); }
			else if (D.Code.StartsWith(TEXT("DSK21"))) { Advice = TEXT("核对路由起点、目标动作、输入映射以及窗口名。"); }
			else if (D.Code == TEXT("DSK3102")) { Advice = TEXT("检查 Animation.Channels 的槽、分组和 AnimSet，避免同时占用。"); }
			auto& Row = Add(Rows, Group, ELevel::Error, D.Code + TEXT("   ") + (bMissing ? Issue.File + TEXT("   ") : FString()) + D.Message, Advice, Site);
			if (D.Code == TEXT("DSK1101") && !bMissing && !Issue.File.EndsWith(TEXT(".dtr")))
			{
				const FString Proposed = Replacement(Doc, Issue.File, Row.Site);
				if (Proposed.IsEmpty()) { return; }
				auto Trial = Doc.Snapshot();
				if (!Trial.Select(Issue.File)) { return; }
				Trial.Edit(Proposed);
				if (!Trial.Valid()) { return; }
				Row.Original = Doc.Draft(Issue.File);
				Row.Session = Doc.SessionId();
				Row.Advice = TEXT("将声明名改为 ") + FPaths::GetBaseFilename(Issue.File) + TEXT("。仅修改草稿，Ctrl+Z 撤销。");
			}
		}

		void PreviewAssets(TArray<FRow>& Rows, const FWorkspace& Doc, const FBindings& Bindings, const FIndex& Index)
		{
			for (const auto& Ref : Bindings.References)
			{
				if (Ref.Value.IsValid() && IsValid(Ref.Value.ResolveObject())) { continue; }
				auto* Registry = IAssetRegistry::Get();
				if (Registry && Ref.Value.IsValid() && Registry->GetAssetByObjectPath(Ref.Value).IsValid()) { continue; }
				const bool Pending = Registry && Registry->IsLoadingAssets() && Ref.Value.IsValid();
				Add(Rows, EGroup::Preview, ELevel::Warning, Ref.Key.ToString() + TEXT("   ·   ") + Ref.Value.ToString(),
					Pending ? TEXT("资产索引仍在扫描，请稍后复查。") : TEXT("找不到清单中的预览资产。请恢复对应资源或在「资源」重新绑定。"),
					Index.Symbols.FindRef(Ref.Key.ToString()));
			}

			auto* Context = NewObject<UDreamSkillSet>();
			Context->Channels = Doc.Set().Channels;
			Context->ChannelSettings = Doc.Set().ChannelSettings;
			Context->AnimSet = Doc.Set().AnimSet;
			for (const FName State : Doc.States())
			{
				const auto* Action = Doc.FindAction(State);
				if (!Action) { continue; }
				FDreamSkillAnimPlanData Plan;
				FString Error;
				if (!FDreamSkillAnimPlan::Build(*Context, *Action, Plan, Error))
				{
					Add(Rows, EGroup::Preview, ELevel::Warning, State.ToString() + TEXT("   ·   ") + Error,
						TEXT("检查动画通道和主层设置。")).State = State;
				}
				for (const auto& Clip : Action->Clips)
				{
					FName Key = FDskEffectPreview::Resource(Clip);
					UClass* Expected = UNiagaraSystem::StaticClass();
					const auto* Layer = Plan.Layers.FindByPredicate([&](const auto& Item) { return Item.ClipId == Clip.StableId; });
					if (Layer)
					{
						Key = FName(*Layer->Source);
						Expected = UAnimSequenceBase::StaticClass();
					}
					else if (Clip.Track == TEXT("audio") && Clip.Verb == TEXT("sound"))
					{
						TArray<FString> Words;
						Clip.Arguments.ParseIntoArrayWS(Words);
						if (Words.Num() && Words[0].Len() < NAME_SIZE) { Key = FName(*Words[0]); }
						Expected = USoundBase::StaticClass();
					}
					if (Key.IsNone()) { continue; }
					const auto* Live = Bindings.Live.Find(Key);
					UObject* Asset = Live ? Live->Get() : nullptr;
					Error.Reset();
					if (!Live) { Error = TEXT("可在「资源」绑定预览对象，项目运行时仍需单独映射。"); }
					else if (!Asset || !Asset->IsA(Expected)) { Error = TEXT("预览对象已失效或类型不符，请重新选择。"); }
					else if (Layer)
					{
						const auto* Seq = Cast<UAnimSequence>(Asset);
						if (!Seq && !Asset->IsA<UAnimMontage>()) { Error = TEXT("请选择动画序列或蒙太奇。"); }
						else if (Seq && (!Layer->Section.IsNone() || Seq->IsValidAdditive() != Layer->bAdditive))
						{
							Error = TEXT("动画序列与 Section 或叠加设置不兼容，请重新绑定。");
						}
						else if (Bindings.Compatible && !Bindings.Compatible(Asset, Error) && Error.IsEmpty())
						{
							Error = TEXT("请核对动画和预览模型的骨架。");
						}
					}
					const auto* Source = Doc.Set().ClipSources.Find(Clip.StableId);
					auto& Row = Add(Rows, EGroup::Preview, !Live ? ELevel::Binding : Error.IsEmpty() ? ELevel::Ready : ELevel::Warning,
						Key.ToString() + TEXT("   ·   ") + State.ToString(), Error.IsEmpty() ? Asset->GetPathName() : Error,
						Source ? FLocation{ Source->File, Source->Site.Line, Source->Site.Column } : FLocation{});
					Row.State = State;
					Row.TimeMs = Clip.StartMs;
				}
			}
		}
	}

	TArray<FRow> Inspect(const FWorkspace& Doc, const FBindings& Bindings)
	{
		TArray<FRow> Rows;
		const auto& Set = Doc.Set();
		FIndex Index;
		for (const auto& File : Doc.Valid() ? Set.Dependencies : Doc.Files()) { Index.Read(File, Doc.Draft(File)); }
		for (const auto& Issue : Doc.Diagnostics()) { CompilerIssue(Rows, Doc, Index, Issue); }
		if (!Doc.Valid()) { return Rows; }

		for (const auto& File : Set.Dependencies)
		{
			const bool Match = Doc.MatchesDisk(File);
			Add(Rows, EGroup::File, Match ? ELevel::Ready : ELevel::Warning, File,
				Match ? (Doc.Dirty(File) ? TEXT("已修改，尚未保存。") : TEXT("磁盘版本与载入时一致。"))
					: TEXT("文件丢失或磁盘版本已变化。请保留草稿并核对外部改动。"), { File });
		}
		if (!Set.Backend.IsNone())
		{
			const bool Available = FDreamSkillBackendRegistry::IsRegistered(Set.Backend);
			Add(Rows, EGroup::Backend, Available ? ELevel::Ready : ELevel::Warning, Set.Backend.ToString(),
				Available ? TEXT("当前编辑器可用。") : Set.Backend == TEXT("GAS")
				? TEXT("当前未注册 GAS。若使用此后端，请启用可选的 DreamSkillAbilities 和 GameplayAbilities 并重新构建。")
				: TEXT("当前编辑器未注册此后端，请核对项目在装备前的注册逻辑。"), Index.Backend);
		}
		for (const auto& Pair : Set.Stages)
		{
			const auto* Action = Doc.FindAction(Pair.Key);
			if (!Action) { continue; }
			FLocation Site = Index.References.FindRef(Action->Stage);
			if (Action->Stage.IsEmpty())
			{
				for (const auto& Clip : Action->Clips)
				{
					if (!Clip.bPresentation) { continue; }
					if (const auto* Source = Set.ClipSources.Find(Clip.StableId))
					{
						Site = { Source->File, Source->Site.Line, Source->Site.Column };
						break;
					}
				}
			}
			Add(Rows, EGroup::Stage, ELevel::Ready, Pair.Key.ToString() + TEXT("   ·   DreamStage"),
				Action->Stage.IsEmpty() ? TEXT("内嵌演出已编译。") : Action->Stage, Site);
		}
		for (const auto State : Doc.States())
		{
			const auto* Action = Doc.FindAction(State);
			if (!Action) { continue; }
			for (const auto& Track : Action->Tracks)
			{
				FDreamSkillTrackSchema Schema;
				const bool Available = FDreamSkillTrackRegistry::Find(Track.Type, Track.Version, Schema);
				Add(Rows, EGroup::Track, Available ? ELevel::Ready : Track.bOptional ? ELevel::Warning : ELevel::Error,
					FString::Printf(TEXT("%s   ·   %s   ·   %s v%d"), *State.ToString(), *Track.Id.ToString(), *Track.Type.ToString(), Track.Version),
					Available ? TEXT("提供方与版本已注册。") : TEXT("提供方已卸载，请恢复匹配版本并重新校验。"), Index.Symbols.FindRef(Track.Id.ToString()));
			}
		}
		PreviewAssets(Rows, Doc, Bindings, Index);
		for (const auto& Name : Set.DeferredBindings)
		{
			Add(Rows, EGroup::Project, ELevel::Binding, Name, TEXT("请在项目中核对该符号的运行时映射，编辑器无法确认。"), Index.Symbols.FindRef(Name));
		}
		Rows.StableSort([](const FRow& A, const FRow& B) { return A.Level < B.Level; });
		return Rows;
	}

	bool Repair(FWorkspace& Doc, const FRow& Row, FString& Error)
	{
		Error.Reset();
		const auto& File = Row.Site.File;
		if (!Row.Session.IsValid() || Row.Session != Doc.SessionId() || !Doc.Draft(File).Equals(Row.Original, ESearchCase::CaseSensitive))
		{
			Error = TEXT("诊断已过期，请复查当前草稿。");
			return false;
		}
		// ApplyDraft requires a valid starting set. Stage this repair with its original undo/redo
		// stacks and swap only if the complete set now compiles.
		FLocation Site;
		FString Text = Replacement(Doc, File, Site);
		FWorkspace Trial = Doc;
		if (Text.IsEmpty() || !Trial.Select(File)) { Error = TEXT("无法安全修复该声明。"); return false; }
		Trial.Edit(MoveTemp(Text));
		if (!Trial.Valid()) { Error = TEXT("修复后仍有错误，草稿未改变。"); return false; }
		Doc = MoveTemp(Trial);
		return true;
	}
}
