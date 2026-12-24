// Copyright DreamMoon. All Rights Reserved.

#include "SDskWorkspace.h"
#include "DskSkillTransfer.h"
#include "DskPreviewProfile.h"
#include "SDskBatch.h"
#include "SDskDiagnostics.h"
#include "SDskPreview.h"
#include "SDskRegisteredTracks.h"
#include "SDskTemplateWizard.h"
#include "Animation/AnimSequenceBase.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "DesktopPlatformModule.h"
#include "Engine/SkeletalMesh.h"
#include "Framework/Application/SlateApplication.h"
#include "IDesktopPlatform.h"
#include "Misc/MessageDialog.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "NiagaraSystem.h"
#include "Sound/SoundBase.h"
#include "Widgets/SWindow.h"

namespace UE::DreamSkill::Editor
{
	TSharedRef<SWidget> SDskWorkspace::BatchPane()
	{
		const TWeakPtr<SDskWorkspace> Owner = SharedThis(this);
		return SAssignNew(BatchPanel, SDskBatch)
			.CanEdit_Lambda([Owner]
			{
				const auto W = Owner.Pin();
				return W && !W->PendingProperties() && !W->RigPending() && W->Registered && !W->Registered->Pending();
			})
			.OnChanged_Lambda([Owner](FName State)
			{
				if (const auto W = Owner.Pin())
				{
					W->Selected = State;
					W->PositionMs = 0;
					W->Refresh();
				}
			});
	}

	TSharedRef<SWidget> SDskWorkspace::DiagnosticsPane()
	{
		return SAssignNew(Diagnostics, SDskDiagnostics, SharedThis(this));
	}

	void SDskWorkspace::OpenTemplates()
	{
		if (auto Existing = TemplateWindow.Pin()) { Existing->BringToFront(); return; }
		const TWeakPtr<SDskWorkspace> Owner = SharedThis(this);
		auto Dialog = SNew(SWindow).Title(INVTEXT("DreamSkill   /   从模板创建"))
			.ClientSize(FVector2D(990, 710)).MinWidth(540.f).MinHeight(390.f)
			.SupportsMinimize(false).AutoCenter(EAutoCenter::PreferredWorkArea);
		TemplateWindow = Dialog;
		const TWeakPtr<SWindow> Window = Dialog;
		Dialog->SetContent(SNew(SDskTemplateWizard)
			.CanCreate_Lambda([Owner](FString& Error)
			{
				const auto W = Owner.Pin();
				if (!W) { Error = TEXT("请从工作区重新打开模板库。"); return false; }
				if (W->Document->Dirty() || W->ProductionPending() || W->PendingProperties() || W->RigPending() || W->Registered->Pending())
				{
					Error = TEXT("工作区仍有修改。请先应用属性并处理套装、变体与源码草稿。");
					return false;
				}
				return true;
			})
			.OnCreated_Lambda([Owner, Window](const FString& Path, FName State, const FDskTemplateAssets& Assets)
			{
				if (const auto W = Owner.Pin()) { W->CreatedFromTemplate(Path, State, Assets); }
				if (const auto D = Window.Pin()) { D->RequestDestroyWindow(); }
			})
			.OnCancel_Lambda([Window] { if (const auto D = Window.Pin()) { D->RequestDestroyWindow(); } }));
		if (auto Parent = FSlateApplication::Get().FindWidgetWindow(AsShared()))
		{
			FSlateApplication::Get().AddWindowAsNativeChild(Dialog, Parent.ToSharedRef());
		}
		else { FSlateApplication::Get().AddWindow(Dialog); }
	}

	void SDskWorkspace::CreatedFromTemplate(const FString& SetPath, FName State, const FDskTemplateAssets& Assets)
	{
		if (!Open(SetPath)) { return; }
		Select(State, 0);
		FocusPane(EPane::Preview);
		FocusPane(EPane::Timeline);
		Transfer::FBindings Saved;
		Saved.State = State;
		if (Assets.Mesh) { Saved.References.Add(TEXT("__Mesh"), FSoftObjectPath(Assets.Mesh.Get())); }
		for (const auto& Item : Assets.Resources)
		{
			if (Item.Value.IsValid()) { Saved.References.Add(Item.Key, FSoftObjectPath(Item.Value.Get())); }
		}
		FString Error;
		TemplateReferences = Saved.References;
		if (Saved.References.Num() && (!Preview->ApplyTemplateAssets(Assets, Error) || !Transfer::Write(SetPath, Saved, Error)))
		{
			Status = TEXT("技能集已创建，预览绑定未完整保存  ·  ") + Error;
			FocusPane(EPane::Bindings);
		}
		else { Status = TEXT("已创建  ") + State.ToString() + TEXT("    ·    点击沙盒开始实战，或打开诊断中心检查项目接线"); }
		Diagnostics->Refresh();
	}

	void SDskWorkspace::LoadPreviewBindings(const FString& SetPath)
	{
		Transfer::FBindings Saved;
		FString Error;
		if (!Transfer::Read(SetPath, Saved, Error)) { Status = Error; return; }
		if (Saved.References.IsEmpty()) { return; }
		TemplateReferences = Saved.References;
		ON_SCOPE_EXIT { Diagnostics->Refresh(); };
		// The set-wide profile takes precedence over the original wizard's single-action preset.
		if (FPaths::FileExists(FDskPreviewProfile::Path(SetPath))) { return; }
		if (!FModuleManager::Get().IsModuleLoaded(TEXT("AnimationData")))
		{
			Status = TEXT("已保留预览引用。启用 Animation Data 及 Control Rig 后可自动装配动画。");
			return;
		}
		if (!Document->FindAction(Saved.State)) { Status = TEXT("预览资源清单中的动作已变化，请检查资源绑定。"); return; }

		// Only restore preview asset types. Do not load arbitrary classes from a copied manifest.
		const FString Root = TEXT("/Game/Characters/");
		TRefCountPtr<UE::PackageName::IMountPoint> Mount;
		const FString Template = FPaths::ConvertRelativePathToFull(FPaths::RootDir() / TEXT("Templates/TemplateResources/High/Characters/Content/"));
		if (!FPackageName::MountPointExists(Root) && !FPaths::DirectoryExists(FPaths::ProjectContentDir() / TEXT("Characters")) &&
			FPaths::DirectoryExists(Template)) { Mount = FPackageName::RegisterMountPoint(Root, Template); }
		ON_SCOPE_EXIT { if (Mount) { FPackageName::UnRegisterMountPoint(Mount); } };
		FDskTemplateAssets Assets;
		Assets.State = Saved.State;
		for (const auto& Pair : Saved.References)
		{
			const bool bMesh = Pair.Key == TEXT("__Mesh");
			const auto& Path = Pair.Value;
			UObject* Asset = Path.ResolveObject();
			if (!Asset)
			{
				if (Mount && Path.ToString().StartsWith(Root + TEXT("Mannequins/")))
				{
					Asset = StaticLoadObject(bMesh ? USkeletalMesh::StaticClass() : UAnimSequenceBase::StaticClass(),
						nullptr, *Path.ToString(), nullptr, LOAD_Quiet | LOAD_NoWarn);
				}
				else
				{
					auto& Registry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
					const FAssetData Data = Registry.GetAssetByObjectPath(Path);
					const auto* Class = Data.IsValid() ? Data.GetClass() : nullptr;
					if (Class && (Class->IsChildOf<USkeletalMesh>() || Class->IsChildOf<UAnimSequenceBase>() ||
						Class->IsChildOf<UNiagaraSystem>() || Class->IsChildOf<USoundBase>())) { Asset = Data.GetAsset(); }
				}
			}
			if (!IsValid(Asset) || (bMesh && !Asset->IsA<USkeletalMesh>()))
			{
				Status = TEXT("预览资源未找到，保留源码  ·  ") + Path.ToString(); return;
			}
			if (bMesh) { Assets.Mesh.Reset(CastChecked<USkeletalMesh>(Asset)); }
			else { Assets.Resources.Add(Pair.Key, TStrongObjectPtr<UObject>(Asset)); }
		}
		Select(Saved.State, 0);
		Status = Preview->ApplyTemplateAssets(Assets, Error) ? FString(TEXT("已恢复模板预览资源  ·  ") + Saved.State.ToString()) : Error;
	}

	void SDskWorkspace::ExportBundle()
	{
		if (!Document->Valid() || PendingProperties() || RigPending() || Registered->Pending())
		{
			Status = TEXT("迁移前请先应用所有属性并通过校验。");
			return;
		}
		auto* Platform = FDesktopPlatformModule::Get();
		if (!Platform) { Status = TEXT("目录选择器不可用。"); return; }
		FString Destination;
		const auto* Window = FSlateApplication::Get().FindBestParentWindowHandleForDialogs(AsShared());
		if (!Platform->OpenDirectoryDialog(Window, TEXT("选择接收技能集副本的目录"), FPaths::ProjectDir(), Destination)) { return; }
		const FString Target = Destination / Document->Set().SetId.ToString();
		const auto Info = FText::FromString(FString::Printf(TEXT("将当前草稿中的 %d 个源码文件和已有模板预览清单复制到新目录\n%s\n\n原文件保持不变。项目资产和外部插件需要在目标工程单独安装。"),
			Document->Set().Dependencies.Num(), *Target));
		if (FMessageDialog::Open(EAppMsgType::OkCancel, Info) != EAppReturnType::Ok) { return; }
		FString Path, Error;
		Status = Transfer::Export(*Document, Destination, Path, Error) ? TEXT("已迁移并复编  ") + Path : Error;
	}
}
