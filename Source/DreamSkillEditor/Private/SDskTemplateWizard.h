// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "DskTemplateLibrary.h"
#include "UObject/StrongObjectPtr.h"
#include "Widgets/SCompoundWidget.h"

class SBox;
class SScrollBox;
class USkeletalMesh;

namespace UE::DreamSkill::Editor
{
	class SDskPreview;

	/** Strong references keep preview assets alive until the host takes ownership. */
	struct FDskTemplateAssets
	{
		FName State;
		TStrongObjectPtr<USkeletalMesh> Mesh;
		TMap<FName, TStrongObjectPtr<UObject>> Resources;
	};

	class SDskTemplateWizard final : public SCompoundWidget
	{
	public:
		DECLARE_DELEGATE_RetVal_OneParam(bool, FCanCreate, FString&);
		DECLARE_DELEGATE_ThreeParams(FCreated, const FString&, FName, const FDskTemplateAssets&);

		SLATE_BEGIN_ARGS(SDskTemplateWizard) {}
			SLATE_ARGUMENT(FString, ParentFolder)
			SLATE_ARGUMENT(FString, ProjectTemplates)
			SLATE_EVENT(FCanCreate, CanCreate)
			SLATE_EVENT(FCreated, OnCreated)
			SLATE_EVENT(FSimpleDelegate, OnCancel)
		SLATE_END_ARGS()
		void Construct(const FArguments& Args);

	private:
		friend class FDskWizardCapture;
		void Discover();
		void Filter();
		void Select(int32 Index);
		void Review();
		void Create();
		void Browse();
		TSharedRef<SWidget> Library();
		TSharedRef<SWidget> Categories();
		TSharedRef<SWidget> Details();
		TSharedRef<SWidget> ReviewPage();
		TSharedRef<SWidget> Footer();
		TSharedRef<SWidget> Field(const TCHAR* Caption, FName WidgetTag, FString& Value, bool bFolder = false);

		FCanCreate CanCreate;
		FCreated OnCreated;
		FSimpleDelegate OnCancel;
		TArray<Templates::FTemplate> Items;
		TArray<FString> Issues;
		Templates::FOptions Options;
		Templates::FPreview Draft;
		FString ProjectTemplates, Query, Category, Error;
		int32 Selected = INDEX_NONE;
		bool bProjectOnly = false, bReview = false, bCreated = false;
		TSharedPtr<SBox> Page, DetailHost;
		TSharedPtr<SScrollBox> Cards;
		TSharedPtr<SDskPreview> Pose;
	};
}
