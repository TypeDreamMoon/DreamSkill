// Copyright DreamMoon. All Rights Reserved.

#include "DskCameraSequence.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "Bindings/MovieSceneSpawnableActorBinding.h"
#include "Channels/MovieSceneChannelProxy.h"
#include "Channels/MovieSceneDoubleChannel.h"
#include "Channels/MovieSceneFloatChannel.h"
#include "CineCameraActor.h"
#include "CineCameraComponent.h"
#include "DreamSkillCameraSampler.h"
#include "LevelSequence.h"
#include "Misc/Crc.h"
#include "Misc/FeedbackContext.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "MovieScene.h"
#include "MovieSceneBindingReferences.h"
#include "Sections/MovieScene3DTransformSection.h"
#include "Sections/MovieSceneCameraCutSection.h"
#include "Sections/MovieSceneFloatSection.h"
#include "Sections/MovieSceneSpawnSection.h"
#include "Tracks/MovieScene3DTransformTrack.h"
#include "Tracks/MovieSceneCameraCutTrack.h"
#include "Tracks/MovieSceneFloatTrack.h"
#include "Tracks/MovieSceneSpawnTrack.h"
#include "UObject/MetaData.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"
#include "UObject/StrongObjectPtr.h"

namespace UE::DreamSkill::Editor::CameraSequence
{
	using FEase = EDreamSkillCameraEase;
	using FKeyData = FDreamSkillCameraKey;
	using FRig = FDreamSkillCameraRig;
	static const TCHAR* Properties[] = {TEXT("FieldOfView"), TEXT("ManualFocusDistance"), TEXT("CurrentAperture")};
	static const TCHAR* Paths[] = {TEXT("FieldOfView"), TEXT("FocusSettings.ManualFocusDistance"), TEXT("CurrentAperture")};
	static const FFrameRate Resolution(1000, 1);
	static const EMovieSceneTransformChannel Mask = EMovieSceneTransformChannel::Translation | EMovieSceneTransformChannel::Rotation;

	static bool Fail(FString& Report, FString Reason)
	{
		Report = MoveTemp(Reason);
		return false;
	}

	static int32 EndMs(const FDreamSkillAction& Action)
	{
		return Action.View.bEnabled ? Action.View.RecoverMs : Action.DurationMs;
	}

	static FString Unsupported(const FRig& Rig)
	{
		TArray<FString> Items;
		if (!Rig.LookAt.IsNone()) { Items.Add(TEXT("LookAt ") + Rig.LookAt.ToString()); }
		for (const auto& Key : Rig.Keys)
		{
			const FString Prefix = Key.Id.ToString() + TEXT(" / ");
			if (Key.Ease == FEase::Smooth) { Items.Add(Prefix + TEXT("Smooth")); }
			if (Key.Ease == FEase::Rail) { Items.Add(Prefix + TEXT("Rail")); }
			if (Key.OrbitDeg != 0) { Items.Add(Prefix + TEXT("Orbit")); }
			if (Key.ShakeCm != 0 || Key.FrequencyHz != 0) { Items.Add(Prefix + TEXT("Shake")); }
		}
		return FString::Join(Items, TEXT("，"));
	}

	static FString RigRevision(const FRig& Rig)
	{
		FString Text;
		FRig::StaticStruct()->ExportText(Text, &Rig, nullptr, nullptr, PPF_None, nullptr);
		return FString::Printf(TEXT("%08x"), FCrc::StrCrc32(*Text));
	}

	static bool Bake(const FRig& Rig, int32 End, const FTransform& Anchor, const FTransform* Target,
		TArray<FKeyData>& Result, FString& Report)
	{
		if (!Anchor.IsValid() || (!Rig.LookAt.IsNone() && (!Target || !Target->IsValid())))
		{
			return Fail(Report, TEXT("烘焙跟踪镜头需要有效的锚点和 LookAt 目标变换。"));
		}
		// Match the integer action clock, including high-frequency shake and single millisecond steps.
		if (End > 120000) { return Fail(Report, TEXT("逐毫秒烘焙超过 120001 键，请先分段。")); }
		Result.Reserve(End + 1);
		for (int32 Ms = 0; Ms <= End; ++Ms)
		{
			FMinimalViewInfo View;
			if (!FDreamSkillCameraSampler::Sample(Rig, Ms, Anchor, Target, View))
			{
				return Fail(Report, FString::Printf(TEXT("无法烘焙 %d ms 的机位，请检查目标和锚点。"), Ms));
			}
			auto& Key = Result.AddDefaulted_GetRef();
			Key.TimeMs = Ms;
			Key.Position = View.Location;
			Key.Rotation = View.Rotation;
			if (Ms)
			{
				const auto& Prev = Result[Ms - 1].Rotation;
				Key.Rotation = Prev + (Key.Rotation - Prev).GetNormalized();
			}
			Key.FOV = View.FOV;
			Key.FocusCm = View.PostProcessSettings.DepthOfFieldFocalDistance;
			Key.Aperture = View.PostProcessSettings.DepthOfFieldFstop;
		}
		return true;
	}

	template<typename T>
	static T* Section(UMovieSceneTrack* Track, TRange<FFrameNumber> Range)
	{
		T* Part = Track ? Cast<T>(Track->CreateNewSection()) : nullptr;
		if (Part)
		{
			Part->SetRange(Range);
			Track->AddSection(*Part);
		}
		return Part;
	}

	template<typename TValue, typename TChannel, typename TGetter>
	static void Write(TChannel& Channel, TConstArrayView<FKeyData> Keys, TGetter Getter)
	{
		TArray<FFrameNumber> Times;
		TArray<TValue> Values;
		Times.Reserve(Keys.Num());
		Values.Reserve(Keys.Num());
		for (const auto& Key : Keys)
		{
			Times.Emplace(Key.TimeMs);
			Values.Emplace_GetRef(Getter(Key)).InterpMode = Key.Ease == FEase::Step ? RCIM_Constant : RCIM_Linear;
		}
		Channel.PreInfinityExtrap = Channel.PostInfinityExtrap = RCCE_Constant;
		Channel.Set(MoveTemp(Times), MoveTemp(Values));
	}

	static bool Build(ULevelSequence& Sequence, const FDreamSkillAction& Action, TConstArrayView<FKeyData> Keys,
		FGuid& ActorId, FGuid& ComponentId, FString& Report)
	{
		Sequence.Initialize();
		auto* Scene = Sequence.GetMovieScene();
		auto* Refs = static_cast<UMovieSceneSequence&>(Sequence).GetBindingReferences();
		if (!Scene || !Refs) { return Fail(Report, TEXT("Level Sequence 未提供场景绑定。")); }
		Scene->SetTickResolutionDirectly(Resolution);
		Scene->SetDisplayRate(FFrameRate(50, 1));
		Scene->SetPlaybackRange(FFrameNumber(0), Action.DurationMs);
		const auto Range = Scene->GetPlaybackRange();
		// UE 5.8 stores spawnable actors as possessables with a custom binding. No editor-world actor is created.
		auto* Actor = NewObject<ACineCameraActor>(Scene, TEXT("SkillCamera"), RF_Transactional);
		auto* Spawn = NewObject<UMovieSceneSpawnableActorBinding>(Scene, NAME_None, RF_Transactional);
		Spawn->SetObjectTemplate(Actor);
		auto* Camera = Actor->GetCineCameraComponent();
		Camera->LensSettings.MinFocalLength = 0.1f;
		Camera->LensSettings.MaxFocalLength = 1000.f;
		Camera->LensSettings.MinFStop = 1.f;
		Camera->LensSettings.MaxFStop = 32.f;
		Camera->LensSettings.MinimumFocusDistance = 0;
		Camera->LensSettings.SqueezeFactor = 1;
		Camera->Filmback.SensorWidth = 36.f;
		Camera->Filmback.SensorHeight = 20.25f;
		Camera->FocusSettings.FocusMethod = ECameraFocusMethod::Manual;
		Camera->FocusSettings.bSmoothFocusChanges = false;
		Camera->FocusSettings.FocusOffset = 0;
		Camera->FocusSettings.ManualFocusDistance = Keys[0].FocusCm;
		Camera->SetCurrentAperture(Keys[0].Aperture);
		Camera->SetFieldOfView(Keys[0].FOV);
		ActorId = Scene->AddPossessable(TEXT("Skill Camera"), ACineCameraActor::StaticClass());
		Refs->AddOrReplaceBinding(ActorId, Spawn, 0);
		auto* Life = Section<UMovieSceneSpawnSection>(Scene->AddTrack<UMovieSceneSpawnTrack>(ActorId), Range);
		auto* Motion = Section<UMovieScene3DTransformSection>(Scene->AddTrack<UMovieScene3DTransformTrack>(ActorId), Range);
		auto* Cut = Section<UMovieSceneCameraCutSection>(Scene->AddCameraCutTrack(UMovieSceneCameraCutTrack::StaticClass()), Range);
		if (!Motion || !Life || !Cut) { return Fail(Report, TEXT("创建相机生成、变换或切镜轨道失败。")); }
		Life->GetChannel().SetDefault(true);
		Cut->SetCameraGuid(ActorId);
		Motion->SetMask(FMovieSceneTransformMask(Mask));
		Motion->SetUseQuaternionInterpolation(false);
		auto Channels = Motion->GetChannelProxy().GetChannels<FMovieSceneDoubleChannel>();
		if (Channels.Num() < 6) { return Fail(Report, TEXT("变换轨道缺少平移或旋转通道。")); }
		for (int32 I = 0; I < 6; ++I)
		{
			Write<FMovieSceneDoubleValue>(*Channels[I], Keys, [I](const FKeyData& Key)
			{
				return I < 3 ? Key.Position[I] : I == 3 ? Key.Rotation.Roll : I == 4 ? Key.Rotation.Pitch : Key.Rotation.Yaw;
			});
		}
		ComponentId = Scene->AddPossessable(TEXT("Lens"), UCineCameraComponent::StaticClass());
		Scene->FindPossessable(ComponentId)->SetParent(ActorId, Scene);
		Sequence.BindPossessableObject(ComponentId, *Camera, Actor);
		for (int32 I = 0; I < 3; ++I)
		{
			auto* Track = Scene->AddTrack<UMovieSceneFloatTrack>(ComponentId);
			if (!Track) { return Fail(Report, TEXT("无法创建镜头轨道。")); }
			Track->SetPropertyNameAndPath(FName(Properties[I]), Paths[I]);
			auto* Part = Section<UMovieSceneFloatSection>(Track, Range);
			if (!Part) { return Fail(Report, TEXT("无法创建镜头区段。")); }
			Write<FMovieSceneFloatValue>(Part->GetChannel(), Keys, [I](const FKeyData& Key)
			{
				return I == 0 ? Key.FOV : I == 1 ? Key.FocusCm : Key.Aperture;
			});
		}
		for (const auto& Key : Action.CameraRig.Keys)
		{
			FMovieSceneMarkedFrame Mark(FFrameNumber(Key.TimeMs));
			Mark.Label = Key.Id.ToString();
			Scene->AddMarkedFrame(Mark);
		}
		return true;
	}

	static bool PreparePath(const FString& Folder, FString& Package, FString& Filename, FString& Report)
	{
		Package = Folder / (TEXT("LS_DreamSkill_") + FGuid::NewGuid().ToString(EGuidFormats::Digits));
		if (!Package.StartsWith(TEXT("/Game/"), ESearchCase::CaseSensitive) || Package.Len() >= NAME_SIZE ||
			!FPackageName::IsValidLongPackageName(Package) ||
			!FPackageName::TryConvertLongPackageNameToFilename(Package, Filename, FPackageName::GetAssetPackageExtension()) ||
			!FPaths::IsUnderDirectory(FPaths::ConvertRelativePathToFull(Filename), FPaths::ConvertRelativePathToFull(FPaths::ProjectContentDir())) ||
			FindPackage(nullptr, *Package) || FPackageName::DoesPackageExist(Package) || FPaths::FileExists(Filename))
		{
			return Fail(Report, TEXT("请选择项目 Content 下的 /Game/ 目录。已有资产不会被覆盖。"));
		}
		return true;
	}

	template<typename T>
	static T* OnlySection(UMovieSceneTrack* Track, const TRange<FFrameNumber>& Range)
	{
		if (!Track || Track->IsEvalDisabled() || Track->GetAllSections().Num() != 1) { return nullptr; }
		T* Part = Cast<T>(Track->GetAllSections()[0]);
		if (!Part || !Part->IsActive() || Part->GetRange() != Range || Part->Easing.GetEaseInDuration()
			|| Part->Easing.GetEaseOutDuration() || (Part->GetBlendType().IsValid()
			&& Part->GetBlendType().Get() != EMovieSceneBlendType::Absolute)) { return nullptr; }
		return Part;
	}

	// The first channel establishes the edited timeline. Every remaining channel must agree
	// on time and outgoing interpolation. Extra keys may not be discarded during import.
	template<typename TChannel, typename TSetter>
	static bool Read(const TChannel& Channel, TArray<FKeyData>& Keys, bool bFirst, const FString& Name, TSetter Setter, FString& Report)
	{
		const auto Times = Channel.GetTimes();
		const auto Values = Channel.GetValues();
		if (Times.Num() != Keys.Num() || Values.Num() != Keys.Num() || Channel.PreInfinityExtrap != RCCE_Constant
			|| Channel.PostInfinityExtrap != RCCE_Constant)
		{
			return Fail(Report, Name + TEXT(" 的键数或区间外插值已改变，无法对应原始镜头键。"));
		}
		for (int32 I = 0; I < Keys.Num(); ++I)
		{
			auto& Key = Keys[I];
			const auto& V = Values[I];
			if ((V.InterpMode != RCIM_Linear && V.InterpMode != RCIM_Constant) || !FMath::IsFinite(V.Value))
			{
				return Fail(Report, Name + TEXT(" / ") + Key.Id.ToString() + TEXT(" 只接受有限值和 Linear 或 Step 插值。"));
			}
			const auto Ease = V.InterpMode == RCIM_Constant ? FEase::Step : FEase::Linear;
			if (bFirst) { Key.TimeMs = Times[I].Value; Key.Ease = Ease; }
			else if (Key.TimeMs != Times[I].Value || Key.Ease != Ease)
			{
				return Fail(Report, Name + TEXT(" / ") + Key.Id.ToString() + TEXT(" 的时间或插值与其他通道不一致。请同步修改九条通道。"));
			}
			Setter(Key, V.Value);
		}
		return true;
	}

	static bool Decode(ULevelSequence& Sequence, FGuid ActorId, FGuid ComponentId, const FDreamSkillAction& Action,
		FRig& Candidate, FString& Report)
	{
		const auto& Scene = *Sequence.GetMovieScene();
		const auto Range = Scene.GetPlaybackRange();
		if (Scene.GetTickResolution() != Resolution || Range != TRange<FFrameNumber>(FFrameNumber(0), FFrameNumber(Action.DurationMs)))
		{
			return Fail(Report, TEXT("时间基或播放区间已改变，请保留 1000 ticks/s 和原始动作时长。"));
		}
		const auto* Body = Scene.FindBinding(ActorId);
		const auto* Lens = Scene.FindBinding(ComponentId);
		const auto* Child = Sequence.GetMovieScene()->FindPossessable(ComponentId);
		auto* Refs = static_cast<UMovieSceneSequence&>(Sequence).GetBindingReferences();
		auto* Binding = Refs ? Cast<UMovieSceneSpawnableActorBinding>(Refs->GetCustomBinding(ActorId, 0)) : nullptr;
		auto* Actor = Binding ? Cast<ACineCameraActor>(Binding->GetObjectTemplate()) : nullptr;
		if (!Actor || !Body || !Lens || !Child || Child->GetParent() != ActorId || Refs->GetReferences(ActorId).Num() != 1
			|| Refs->GetReferences(ComponentId).Num() != 1 || Scene.GetBindings().Num() != 2)
		{
			return Fail(Report, TEXT("镜头绑定已改变。只支持原来的单台 CineCamera 和一个镜头组件。"));
		}
		if (!Scene.GetTracks().IsEmpty())
		{
			return Fail(Report, TEXT("存在无法回写的额外主轨道 ") + Scene.GetTracks()[0]->GetClass()->GetName());
		}
		const auto* Camera = Actor->GetCineCameraComponent();
		if (!Camera || Actor->LookatTrackingSettings.bEnableLookAtTracking || Camera->FocusSettings.FocusMethod != ECameraFocusMethod::Manual
			|| Camera->FocusSettings.bSmoothFocusChanges || Camera->FocusSettings.FocusOffset != 0
			|| Camera->Filmback.SensorWidth != 36.f || Camera->Filmback.SensorHeight != 20.25f
			|| Camera->LensSettings.SqueezeFactor != 1.f || Camera->LensSettings.MinFocalLength != .1f
			|| Camera->LensSettings.MaxFocalLength != 1000.f || Camera->LensSettings.MinimumFocusDistance != 0
			|| Camera->LensSettings.MinFStop != 1.f || Camera->LensSettings.MaxFStop != 32.f)
		{
			return Fail(Report, TEXT("相机模板的 LookAt、对焦、镜头或传感器设置已改变，无法无损回写。"));
		}
		const auto* Cut = OnlySection<UMovieSceneCameraCutSection>(Scene.GetCameraCutTrack(), Range);
		if (!Cut || Cut->GetCameraBindingID().GetGuid() != ActorId)
		{
			return Fail(Report, TEXT("只允许一个覆盖完整动作、绑定原相机的 Camera Cut。"));
		}
		UMovieScene3DTransformSection* Motion = nullptr;
		UMovieSceneSpawnSection* Spawn = nullptr;
		for (auto* Track : Body->GetTracks())
		{
			if (Track->IsA<UMovieScene3DTransformTrack>()) { Motion = OnlySection<UMovieScene3DTransformSection>(Track, Range); }
			else if (Track->IsA<UMovieSceneSpawnTrack>()) { Spawn = OnlySection<UMovieSceneSpawnSection>(Track, Range); }
			else { return Fail(Report, TEXT("无法回写相机附加轨道 ") + Track->GetClass()->GetName()); }
		}
		if (Body->GetTracks().Num() != 2 || !Motion || !Spawn || Spawn->GetChannel().GetNumKeys()
			|| !Spawn->GetChannel().GetDefault().Get(false) || Motion->GetMask().GetChannels() != Mask || Motion->GetUseQuaternionInterpolation())
		{
			return Fail(Report, TEXT("原始生成或变换区段已改变。请保留单区段、欧拉旋转和无缩放设置。"));
		}
		const auto Axes = Motion->GetChannelProxy().GetChannels<FMovieSceneDoubleChannel>();
		if (Axes.Num() != 9) { return Fail(Report, TEXT("变换通道被替换。")); }
		for (int32 I = 6; I < 9; ++I)
		{
			if (Axes[I]->GetNumKeys() || Axes[I]->GetDefault().Get(1.) != 1.) { return Fail(Report, TEXT("不支持新增缩放曲线。")); }
		}
		for (const auto* Weight : Motion->GetChannelProxy().GetChannels<FMovieSceneFloatChannel>())
		{
			if (Weight->GetNumKeys()) { return Fail(Report, TEXT("不支持混合权重曲线。")); }
		}
		for (int32 I = 0; I < 6; ++I)
		{
			if (!Read(*Axes[I], Candidate.Keys, I == 0, FString::Printf(TEXT("Transform[%d]"), I),
				[I](FKeyData& Key, double V)
				{
					if (I < 3) { Key.Position[I] = V; }
					else if (I == 3) { Key.Rotation.Roll = V; }
					else if (I == 4) { Key.Rotation.Pitch = V; }
					else { Key.Rotation.Yaw = V; }
				}, Report)) { return false; }
		}
		bool Seen[3] = {};
		for (auto* Track : Lens->GetTracks())
		{
			const auto* Property = Cast<UMovieSceneFloatTrack>(Track);
			if (!Property) { return Fail(Report, TEXT("不支持镜头附加轨道 ") + Track->GetClass()->GetName()); }
			int32 Index = 0;
			while (Index < 3 && Property->GetPropertyPath() != Paths[Index]) { ++Index; }
			auto* Part = OnlySection<UMovieSceneFloatSection>(Track, Range);
			if (Index == 3 || Seen[Index] || !Part || Property->GetPropertyName() != Properties[Index])
			{
				return Fail(Report, TEXT("镜头属性或区段无法回写：") + Property->GetPropertyPath().ToString());
			}
			Seen[Index] = true;
			if (!Read(Part->GetChannel(), Candidate.Keys, false, Paths[Index], [Index](FKeyData& Key, float V)
			{
				if (Index == 0) { Key.FOV = V; }
				else if (Index == 1) { Key.FocusCm = V; }
				else { Key.Aperture = V; }
			}, Report)) { return false; }
		}
		if (!Seen[0] || !Seen[1] || !Seen[2]) { return Fail(Report, TEXT("缺少视场角、手动对焦或光圈轨道。")); }
		const auto& Marks = Scene.GetMarkedFrames();
		if (Marks.Num() != Candidate.Keys.Num()) { return Fail(Report, TEXT("源键标记数量冲突。")); }
		for (int32 I = 0; I < Marks.Num(); ++I)
		{
			const auto& Key = Candidate.Keys[I];
			if (!Marks[I].Label.Equals(Key.Id.ToString(), ESearchCase::CaseSensitive)
				|| (Marks[I].FrameNumber.Value != Key.TimeMs && Marks[I].FrameNumber.Value != Action.CameraRig.Keys[I].TimeMs))
			{
				return Fail(Report, TEXT("镜头键标识或标记位置冲突：") + Key.Id.ToString());
			}
		}
		return Candidate.Validate(EndMs(Action), Report);
	}
}

namespace UE::DreamSkill::Editor
{
	bool ExportCameraSequence(const FDreamSkillAction& Action, const FString& SourceFingerprint, const FString& Folder,
		bool bBake, const FTransform& Anchor, const FTransform* Target, ULevelSequence*& Out, FString& Report)
	{
		using namespace CameraSequence;
		Out = nullptr;
		Report.Reset();
		const auto& Rig = Action.CameraRig;
		if (!Rig.bEnabled || !Action.StableId.IsValid() || SourceFingerprint.IsEmpty() || Action.DurationMs <= 0)
		{
			return Fail(Report, TEXT("请先校验具有 CameraRig 的动作及其源指纹。"));
		}
		if (!Rig.Validate(EndMs(Action), Report)) { return false; }
		const FString Missing = Unsupported(Rig);
		if (!bBake && !Missing.IsEmpty())
		{
			return Fail(Report, TEXT("不可逆属性：") + Missing + TEXT("。请选择采样烘焙，原始曲线仍保留在源码中。"));
		}
		FString Path, Filename;
		if (!Folder.IsEmpty() && !PreparePath(Folder, Path, Filename, Report)) { return false; }
		TArray<FKeyData> Samples;
		if (bBake && !Bake(Rig, EndMs(Action), Anchor, Target, Samples, Report)) { return false; }
		TStrongObjectPtr<ULevelSequence> Asset(NewObject<ULevelSequence>(GetTransientPackage(), NAME_None, RF_Transient | RF_Transactional));
		FGuid ActorId, ComponentId;
		if (!Build(*Asset, Action, bBake ? Samples : Rig.Keys, ActorId, ComponentId, Report)) { return false; }
		if (!Folder.IsEmpty())
		{
			auto* Package = CreatePackage(*Path);
			const FString Name = FPackageName::GetLongPackageAssetName(Path);
			if (!Package || !Asset->Rename(*Name, Package, REN_DontCreateRedirectors | REN_DoNotDirty | REN_NonTransactional))
			{
				return Fail(Report, TEXT("无法创建新序列包 ") + Path);
			}
			Asset->ClearFlags(RF_Transient);
			Asset->SetFlags(RF_Public | RF_Standalone);
		}
		auto& Meta = Asset->GetPackage()->GetMetaData();
		auto Set = [&](const TCHAR* Key, const FString& Value) { Meta.SetValue(Asset.Get(), Key, *Value); };
		Set(TEXT("DreamSkill.Generator"), TEXT("CameraSequence/1"));
		Set(TEXT("DreamSkill.SourceFingerprint"), SourceFingerprint);
		Set(TEXT("DreamSkill.ActionGuid"), Action.StableId.ToString());
		Set(TEXT("DreamSkill.RigRevision"), RigRevision(Rig));
		Set(TEXT("DreamSkill.Actor"), ActorId.ToString());
		Set(TEXT("DreamSkill.Lens"), ComponentId.ToString());
		Set(TEXT("DreamSkill.Space"), bBake ? TEXT("Baked") : TEXT("Local"));
		Set(TEXT("DreamSkill.Anchor"), Rig.Anchor.ToString());
		if (!Missing.IsEmpty()) { Set(TEXT("DreamSkill.BakedFeatures"), Missing); }
		if (!Folder.IsEmpty())
		{
			FSavePackageArgs Args;
			Args.TopLevelFlags = RF_Public | RF_Standalone;
			Args.SaveFlags = SAVE_NoError;
			Args.Error = GWarn;
			Args.bSlowTask = false;
			if (FPaths::FileExists(Filename) || !UPackage::Save(Asset->GetPackage(), Asset.Get(), *Filename, Args).IsSuccessful())
			{
				Asset->ClearFlags(RF_Public | RF_Standalone);
				Asset->SetFlags(RF_Transient);
				Asset->GetPackage()->SetDirtyFlag(false);
				return Fail(Report, TEXT("无法保存新序列 ") + Path);
			}
			FAssetRegistryModule::AssetCreated(Asset.Get());
		}
		Out = Asset.Get();
		Report = bBake ? TEXT("已按固定角色变换逐毫秒烘焙，不能回写。") + Missing
			: TEXT("已导出可逆镜头，锚点局部空间 ") + Rig.Anchor.ToString();
		if (!Folder.IsEmpty()) { Report += TEXT("\n") + Path; }
		return true;
	}

	bool ImportCameraSequence(ULevelSequence* Sequence, const FDreamSkillAction& Current, const FString& SourceFingerprint,
		FDreamSkillCameraRig& Out, FString& Report)
	{
		using namespace CameraSequence;
		if (!IsValid(Sequence) || !Sequence->GetMovieScene() || !Current.CameraRig.bEnabled)
		{
			return Fail(Report, TEXT("请选择已导出的 Level Sequence 和有效的 CameraRig 动作。"));
		}
		auto& Meta = Sequence->GetPackage()->GetMetaData();
		auto Get = [&](const TCHAR* Key) { return Meta.GetValue(Sequence, Key); };
		if (Get(TEXT("DreamSkill.Generator")) != TEXT("CameraSequence/1"))
		{
			return Fail(Report, TEXT("序列缺少 DreamSkill 镜头来源映射。"));
		}
		if (Get(TEXT("DreamSkill.Space")) != TEXT("Local"))
		{
			return Fail(Report, TEXT("已烘焙的世界空间镜头不能还原控制参数：") + Get(TEXT("DreamSkill.BakedFeatures")));
		}
		FGuid ActorId, ComponentId;
		if (SourceFingerprint.IsEmpty() || Get(TEXT("DreamSkill.SourceFingerprint")) != SourceFingerprint ||
			Get(TEXT("DreamSkill.ActionGuid")) != Current.StableId.ToString() || Get(TEXT("DreamSkill.RigRevision")) != RigRevision(Current.CameraRig)
			|| !FGuid::Parse(Get(TEXT("DreamSkill.Actor")), ActorId) || !FGuid::Parse(Get(TEXT("DreamSkill.Lens")), ComponentId))
		{
			return Fail(Report, TEXT("源指纹、动作或绑定冲突。请从当前草稿重新导出。"));
		}
		FRig Candidate = Current.CameraRig;
		if (!Decode(*Sequence, ActorId, ComponentId, Current, Candidate, Report)) { return false; }
		Out = MoveTemp(Candidate);
		Report = FString::Printf(TEXT("已从 Sequencer 读取 %d 个镜头键。"), Out.Keys.Num());
		return true;
	}
}
