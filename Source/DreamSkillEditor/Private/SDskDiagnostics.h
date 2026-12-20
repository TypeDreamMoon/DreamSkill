// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "DskDiagnostics.h"
#include "Widgets/SCompoundWidget.h"

class SScrollBox;
class SWrapBox;

namespace UE::DreamSkill::Editor
{
	class SDskWorkspace;

	class SDskDiagnostics final : public SCompoundWidget
	{
	public:
		SLATE_BEGIN_ARGS(SDskDiagnostics) {}
		SLATE_END_ARGS()
		void Construct(const FArguments&, TSharedRef<SDskWorkspace> InOwner);
		void Refresh();

	private:
		friend class FDiagnosticsUICapture;
		virtual void Tick(const FGeometry&, double Now, float Delta) override;
		void Rebuild();
		void Scan();
		void Filter(Audit::EGroup Group);
		void Fix(Audit::FRow Row);
		void Locate(const Audit::FRow& Row, bool AsResource);
		TWeakPtr<SDskWorkspace> Owner;
		TSharedPtr<SWrapBox> Filters;
		TSharedPtr<SScrollBox> List;
		TArray<Audit::FRow> Rows;
		Audit::EGroup Current = Audit::EGroup::All;
		FString Summary;
		FGuid Session;
		uint64 Revision = 0;
		bool bPending = true;
	};
}
