// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "DreamSkillProfiler.h"
#include "Widgets/SCompoundWidget.h"

class SVerticalBox;

namespace UE::DreamSkill::Editor
{
	namespace Tests { class FProfilerPanels; }
	class SProfileHistogram;

	/** Statistics are process-wide. This panel stops only a recorder which it started. */
	class SDskProfiler final : public SCompoundWidget
	{
	public:
		SLATE_BEGIN_ARGS(SDskProfiler) {}
		SLATE_END_ARGS()
		void Construct(const FArguments&);
		virtual ~SDskProfiler() override;
		virtual void Tick(const FGeometry& Geo, double Now, float Delta) override;
		void Stop();

	private:
		friend class Tests::FProfilerPanels;
		void Toggle();
		void Refresh();
		bool MatchesHotspot(const Profiling::FHotspot& Item) const;
		void SnapshotWorlds();
		void Export();
		TSharedPtr<SProfileHistogram> Histogram;
		TSharedPtr<SVerticalBox> Phases, Hotspots, Instances;
		TArray<Profiling::FFrame> Samples;
		TArray<Profiling::FHotspot> Items;
		FString Summary, Worlds, Status, Filter;
		bool bSortByPeak = false;
		int32 Matches = 0;
		uint64 Session = 0;
		double UpdateAt = 0., InspectAt = 0.;
	};
}
