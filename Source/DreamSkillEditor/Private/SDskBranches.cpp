// Copyright DreamMoon. All Rights Reserved.

#include "SDskWorkspace.h"
#include "SDskGraph.h"

namespace UE::DreamSkill::Editor
{
	TSharedRef<SWidget> SDskWorkspace::GraphPane()
	{
		SAssignNew(Graph, SDskGraph, Document);
		Graph->OnState = [this](FName State) { Select(State, 0); };
		Graph->OnSource = [this](FString File, int32 Line) { Reveal(File, Line); };
		Graph->OnChanged = [this](FName State)
		{
			Selected = State;
			PositionMs = 0;
			Refresh();
			Status = TEXT("状态图已写入草稿    ·    ") + Document->Current() + TEXT("    ·    Ctrl+Z 撤销");
		};
		return Graph.ToSharedRef();
	}

	void SDskWorkspace::DrawRoutes(FGuid Via)
	{
		Graph->Populate(Selected, Via);
	}
}
