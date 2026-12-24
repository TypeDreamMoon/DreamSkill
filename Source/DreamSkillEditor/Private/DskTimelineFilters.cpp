// Copyright DreamMoon. All Rights Reserved.

#include "SDskTimeline.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"

namespace UE::DreamSkill::Editor
{
	const SDskTimeline::FTrackView& SDskTimeline::TrackView() const
	{
		static const FTrackView DefaultView;
		const auto* View = TrackViews.Find(ActionId);
		return View ? *View : DefaultView;
	}

	bool SDskTimeline::AllowsTrack(FName Track) const
	{
		const auto& View = TrackView();
		return !View.Locked.Contains(Track) && View.Visible(Track);
	}

	bool SDskTimeline::AllowsClip(FGuid Id) const
	{
		const auto* Clip = Rows.FindByPredicate([Id](const auto& Row) { return Row.StableId == Id; });
		return Clip && AllowsTrack(Clip->Track);
	}

	bool SDskTimeline::CanReorder() const
	{
		const auto& View = TrackView();
		return TrackCounts.Num() > 1 && View.Solo.IsNone() && View.Hidden.IsEmpty();
	}

	void SDskTimeline::ChangeTrackView(FName Track, ETrackOp Op)
	{
		CancelGesture();
		auto& View = TrackViews.FindOrAdd(ActionId);
		switch (Op)
		{
		case ETrackOp::Lock:
			if (!View.Locked.Remove(Track)) { View.Locked.Add(Track); }
			break;
		case ETrackOp::Hide:
			View.Solo = NAME_None;
			if (!View.Hidden.Remove(Track)) { View.Hidden.Add(Track); }
			break;
		case ETrackOp::Solo:
			View.Solo = View.Solo == Track ? NAME_None : Track;
			break;
		case ETrackOp::Reveal:
			View.Hidden.Reset();
			View.Solo = NAME_None;
			break;
		case ETrackOp::Reset:
			TrackViews.Remove(ActionId);
			break;
		}
		RebuildLanes();
		const int32 BeforeCount = Selection.Num();
		SetSelection(MoveTemp(Selection));
		if (BeforeCount != Selection.Num()) { NotifySelection(); }
	}

	TSharedRef<SWidget> SDskTimeline::TrackMenu(FName Track)
	{
		FMenuBuilder Menu(true, nullptr);
		const auto& View = TrackView();
		auto Entry = [this, &Menu](FName Target, ETrackOp Op, const FString& Name, const FText& Tip)
		{
			Menu.AddMenuEntry(FText::FromString(Name), Tip, {}, FUIAction(FExecuteAction::CreateSPLambda(
				SharedThis(this), [this, Target, Op, Stamp = Revision]
				{
					if (Stamp == Revision) { ChangeTrackView(Target, Op); }
				})));
		};
		const FText Display = INVTEXT("仅过滤当前动作的时间轴片段。镜头和同步轨继续显示，预览与实战继续执行全部轨道。");
		if (!Track.IsNone())
		{
			Menu.BeginSection(NAME_None, FText::FromName(Track));
			Entry(Track, ETrackOp::Lock, View.Locked.Contains(Track) ? TEXT("解锁轨道组") : TEXT("锁定轨道组"),
				INVTEXT("阻止时间轴拖动、增删和粘贴。可继续编辑源文件，批量编辑独立运行。"));
			Entry(Track, ETrackOp::Solo, View.Solo == Track ? TEXT("结束独显") : TEXT("只显示此轨道组"), Display);
			if (View.Solo.IsNone()) { Entry(Track, ETrackOp::Hide, TEXT("隐藏轨道组"), Display); }
			Menu.EndSection();
		}
		else
		{
			Menu.BeginSection(NAME_None, INVTEXT("显示与隐藏  ·  右键轨道名称可锁定或独显"));
			TArray<FName> Names;
			TrackCounts.GetKeys(Names);
			Names.Sort(FNameLexicalLess());
			for (FName Name : Names)
			{
				if (!View.Solo.IsNone())
				{
					Entry(Name, ETrackOp::Solo, (View.Solo == Name ? TEXT("结束独显    ") : TEXT("切换独显    ")) + Name.ToString(), Display);
				}
				else
				{
					Entry(Name, ETrackOp::Hide, (View.Visible(Name) ? TEXT("隐藏    ") : TEXT("显示    ")) + Name.ToString(), Display);
				}
			}
			Menu.EndSection();
		}
		Menu.BeginSection(NAME_None, INVTEXT("当前动作"));
		Entry(NAME_None, ETrackOp::Reveal, TEXT("显示全部轨道"), Display);
		Entry(NAME_None, ETrackOp::Reset, TEXT("显示并解锁全部轨道"), INVTEXT("清除当前动作的显示过滤和时间轴锁定。保留轨道顺序。"));
		Menu.EndSection();
		return Menu.MakeWidget();
	}
}
