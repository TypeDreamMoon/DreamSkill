// Copyright DreamMoon. All Rights Reserved.

#pragma once

#include "DskWorkspace.h"
#include "DskStudioPreferences.h"
#include "DskRecentSets.h"
#include "DskClipBatch.h"
#include "Framework/Docking/TabManager.h"
#include "Widgets/SCompoundWidget.h"
#include "UObject/StrongObjectPtr.h"

struct FAssetData;
class UDreamSkillSet;
struct FUIAction;
class FMenuBuilder;
class FUICommandList;
class IStructureDetailsView;
class SBox;
class SDockTab;
class SMultiLineEditableTextBox;
class SScrollBox;
class SSearchBox;
class SWindow;

namespace UE::DreamSkill::Editor
{
	namespace Tests { class FProfilerPanels; class FProductionWorkspace; class FCourtWorkspace; class FStudioWorkflow; class FDockingWorkflow; class FAuthoringFlow; class FTimelineSelectionTest; class FTimelineLensTest; class FRoleDiagnostics; }
	enum class EInsertClip : uint8;
	enum class EClipCommand : uint8;
	class SDskTimeline;
	class SDskEffects;
	class SDskRegisteredTracks;
	class SDskBatch;
	class SDskDiagnostics;
	struct FDskTemplateAssets;
	class SDskGraph;
	class SDskSkillProperties;
	class SDskPreview;
	class SDskReplay;
	class SDskRoles;
	class SDskPair;
	class SDskRigPanel;
	class SDskSandbox;
	class SDskVariantPanel;
	class SDskLoadoutPanel;
	class SDskContentAudit;
	class SDskProfiler;
	namespace Tests { class FRigWorkflow; }
	namespace Tests { class FPairWorkspace; class FStarfallPreview; class FEffectsWorkspace; }

	class SDskWorkspace final : public SCompoundWidget
	{
	public:
		SLATE_BEGIN_ARGS(SDskWorkspace) {}
			SLATE_ARGUMENT(TSharedPtr<SDockTab>, OwnerTab)
		SLATE_END_ARGS()
		void Construct(const FArguments&);
		bool ConfirmDiscard() const;
		bool Open(const FString& Path);
		void OpenCompiledSet(const UDreamSkillSet& Asset);
		friend class SDskRegisteredTracks;
		friend class SDskDiagnostics;
		friend class SDskContentAudit;
#if WITH_DEV_AUTOMATION_TESTS
		friend class FWorkspaceCapture;
		friend class FLayoutUICapture;
		friend class FDiagnosticsUICapture;
		friend class FOnboardingCapture;
		friend class FTrainingMigration;
		friend class FSandboxUICapture;
		friend class FTracksUICapture;
		TWeakPtr<SWidget> WelcomeMark;
		friend class Tests::FCourtWorkspace;
		friend class Tests::FProfilerPanels;
		friend class Tests::FProductionWorkspace;
		friend class Tests::FStudioWorkflow;
		friend class Tests::FDockingWorkflow;
		friend class Tests::FAuthoringFlow;
		friend class Tests::FTimelineSelectionTest;
		friend class Tests::FTimelineLensTest;
		friend class Tests::FRoleDiagnostics;
		friend class Tests::FPairWorkspace;
		friend class Tests::FStarfallPreview;
		friend class Tests::FEffectsWorkspace;
		friend class Tests::FRigWorkflow;
#endif

	private:
		TSharedRef<SWidget> Button(FString Label, TFunction<void()> Action);
		enum class EView { Preview, Graph, Source, Roles, Pair };
		enum class ESide { Details, Replay };
		TSharedRef<SWidget> HeaderBar();
		enum class EPane : uint8 { Skills, Files, Preview, Graph, Source, Details, Replay, Bindings, Duel, Timeline, Roles, Pair, Rig, Effects, Sandbox, Registered, Batch, Diagnostics, LiveDebugger, Compiled, Loadouts, Variant, Audit, Profiler, Count };
		TSharedPtr<SDskVariantPanel> Variants;
		TSharedPtr<SDskLoadoutPanel> LoadoutPanel;
		TSharedPtr<SDskContentAudit> AuditPanel;
		TSharedPtr<SDskProfiler> Profiler;
		void ReviewSources(bool bAtCaret);
		bool ProductionPending() const;
		void ProductionMenu(FMenuBuilder& Menu);
		FStudioPreferences Preferences;
		FRecentSets Recent;
		void RememberSelection();
		void OpenBookmark(FSetBookmark Bookmark);
		void RecentMenu(FMenuBuilder& Menu);
		TSharedRef<SWidget> RecentList();
		void SavePreferences();
		void SwitchLayout(EStudioLayout Layout);
		TSharedRef<SWidget> PreferencesPane();
		FReply StudioKey(const FKeyEvent& Event);
		TSharedRef<SWidget> BatchPane();
		TSharedRef<SWidget> DiagnosticsPane();
		void OpenTemplates();
		void CreatedFromTemplate(const FString& SetPath, FName State, const FDskTemplateAssets& Assets);
		void LoadPreviewBindings(const FString& SetPath);
		void ExportBundle();
		void InitPanes(TSharedPtr<SDockTab> Owner);
		void RestorePanes(bool Reset);
		void ClosePanes();
		void FocusPane(EPane Pane);
		void Activated(EPane Pane);
		TSharedRef<SWidget> MenuBar();
		void AddStudioEntry(FMenuBuilder& Menu, EStudioCommand Command, FName Icon, const FText& Tip);
		void FileMenu(FMenuBuilder& Menu);
		void EditMenu(FMenuBuilder& Menu);
		void DebugMenu(FMenuBuilder& Menu);
		void WindowMenu(FMenuBuilder& Menu);
		void ToolsMenu(FMenuBuilder& Menu);
		void ExamplesMenu(FMenuBuilder& Menu);
		FUIAction StudioAction(EStudioCommand Command);
		void InitCommands();
		TSharedPtr<FUICommandList> Commands;
		FUIAction HistoryAction(bool Redo);
		FUIAction PaneAction(EPane Pane);
		FUIAction PreviewAction();
		FUIAction SceneAction();
		TSharedRef<SWidget> Browser(bool bSources);
		TSharedRef<SWidget> SourcePane();
		TSharedRef<SWidget> GraphPane();
		TSharedRef<SWidget> InspectorPane();
		TSharedRef<SWidget> CompiledPane();
		void InspectCompiledAction();
		TSharedPtr<SBox> CompiledHost;
		TSharedPtr<IStructureDetailsView> CompiledDetails;
		void UpdateProperties();
		void InspectSkill(bool Enable);
		bool PendingProperties() const;
		TSharedRef<SWidget> TimelinePane();
		TSharedRef<SWidget> EffectsPane();
		void InspectEffect(bool bSource);
		TSharedRef<SWidget> Welcome();
		TSharedRef<SWidget> Actions();
		TSharedRef<SWidget> InsertMenu(int32 Time);
		void AddClip(int32 Time, EInsertClip Kind, FString Resource, FName Channel = NAME_None, UObject* Asset = nullptr);
		void DropAsset(const FAssetData& Asset, int32 Time, FName Channel = NAME_None);
		void ChooseAsset(EInsertClip Kind, int32 Time, FName Channel);
		void BuildLibrary();
		void BuildDetails();
		void TimelineCommand(EClipCommand Command);
		void SelectBatch(TArray<FGuid> Ids);
		void ShiftClips(TArray<FGuid> Ids, int32 Delta);
		void EditTiming(FGuid Id, int32 Start, int32 End);
		void Reveal(FString File, int32 Line = 1, int32 Column = 1);
		void CheckSet();
		void OpenExample();
		bool OpenLayered();
		bool OpenMinimal();
		bool OpenPaired();
		bool OpenStarfall();
		bool OpenCourt(bool bLance);
		bool OpenProductionExample();
		bool OpenCameraRig();
		TSharedRef<SWidget> RigPane();
		void JumpToRigKey(FName Id, int32 TimeMs);
		bool RigPending() const;
		bool ExportRig(const FString& Folder, bool bBake);
		bool ImportRig();
		void OpenRigSequence();
		void OpenDuel();
		void NewSkill(bool Append);
		void Visit(FName State);
		void StepFrame(int32 Direction);
		TSharedRef<SWidget> Transport();
		virtual FReply OnPreviewKeyDown(const FGeometry&, const FKeyEvent&) override;
		void Browse();
		void Save();
		void SaveAll();
		void Refresh(bool bTyping = false);
		void Show(FString File, int32 Line = 1, int32 Column = 1);
		void FollowLine(int32 Line);
		void Pick(FGuid Id, bool bDefinition = false);
		void Select(FName State, int32 AtMs, FGuid Via = {});
		void DrawRoutes(FGuid Via);
		void Seek(int32 AtMs);
		void TogglePlay();
		EActiveTimerReturnType Play(double Now, float Delta);

		TSharedRef<FWorkspace> Document = MakeShared<FWorkspace>();
		TSharedPtr<SMultiLineEditableTextBox> Source;
		TSharedPtr<SScrollBox> Files, Sources, Problems, Details, Horizontal, PropertyScroll;
		TSharedPtr<SDskGraph> Graph;
		TSharedPtr<SDskSkillProperties> Properties;
		FName PropertyState;
		FString PropertyVersion;
		bool bSkillSheet = false;
		TSharedPtr<SSearchBox> SourceFilter;
		TSharedPtr<FTabManager> PaneManager;
		TSharedPtr<SDockTab> TestOwner;
		TSharedPtr<SBox> DockHost;
		TArray<TSharedPtr<SWidget>> PaneContent;
		bool bPersistPanes = false, bRestoring = false, bPanesReady = false;
		TSharedPtr<SSearchBox> Filter;
		TSet<FName> Expanded;
		EView ViewMode = EView::Preview;
		ESide Side = ESide::Details;
		bool bLoop = false;
		float Speed = 1.f;
		TSharedPtr<SDskTimeline> Timeline;
		TSharedPtr<SDskEffects> Effects;
		TSharedPtr<SDskRegisteredTracks> Registered;
		TSharedPtr<SDskBatch> BatchPanel;
		TSharedPtr<SDskDiagnostics> Diagnostics;
		TWeakPtr<SWindow> TemplateWindow;
		TMap<FName, FSoftObjectPath> TemplateReferences;
		TSharedPtr<SDskPreview> Preview;
		TSharedPtr<SDskReplay> Replay;
		TSharedPtr<SDskRoles> Roles;
		TSharedPtr<SDskPair> Paired;
		TSharedPtr<SDskRigPanel> Rig;
		TSharedPtr<SDskSandbox> Battle;
		TStrongObjectPtr<UObject> RigSequence;
		FString RigReport;
		FName Selected;
		FClipClipboard Clipboard;
		FGuid Clip;
		FString Status;
		int32 Caret = 1, ActionCount = 0;
		int32 PositionMs = 0;
		bool bUpdating = false;
		bool bPlaying = false;
		double ElapsedMs = 0;
		TWeakPtr<FActiveTimerHandle> Clock;
	};
}
