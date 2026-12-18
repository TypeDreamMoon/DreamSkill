// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "DreamSkillCompiler.h"
#include "DreamSkillSession.h"
#include "Widgets/SCompoundWidget.h"

class SScrollBox;

namespace UE::DreamSkill::Editor
{
	namespace Tests { class FRoleDiagnostics; class FTestInPIE; }

	class SDskRoles final : public SCompoundWidget
	{
	public:
		SLATE_BEGIN_ARGS(SDskRoles) {}
		SLATE_END_ARGS()
		void Construct(const FArguments&);
		void Configure(const Compiler::FCompiledSet& Set, const FDreamSkillAction* Action, FName State);
		void Poll();
		TFunction<void(const FDreamSkillRoleDeclaration&)> OnReveal;

	private:
#if WITH_DEV_AUTOMATION_TESTS
		friend class FWorkspaceCapture;
		friend class Tests::FRoleDiagnostics;
		friend class Tests::FTestInPIE;
#endif
		struct FHost
		{
			FString Path;
			FName Slot;
			bool bSameRevision = false;
			FDreamSkillSessionSnapshot Session;
			bool SameRows(const FHost& Other) const;
		};
		virtual void Tick(const FGeometry&, double Now, float Delta) override;
		void Rebuild();
		void AddRole(const FDreamSkillRoleDeclaration& Role, const FDreamSkillSessionSnapshot* Live);
		void AddClocks(int32 Host);
		FString Clock(int32 Host, FName Domain) const;

		TSharedPtr<SScrollBox> Report;
		TArray<FDreamSkillRoleDeclaration> Shared, Local;
		TArray<FHost> Hosts;
		FName SetId, Selected;
		FString SourceFile, Fingerprint;
		bool bHasAction = false, bInPIE = false, bDirty = true;
		int32 Matching = 0;
		double NextPoll = 0.;
	};
}
