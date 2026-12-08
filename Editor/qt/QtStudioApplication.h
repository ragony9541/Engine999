#pragma once
#include "Engine/core/Application.h"
#include "Engine/authoring/ProjectDocument.h"
#include "Engine/scripting/RubyRunner.h"
#include <QMainWindow>
#include <QDockWidget>
#include <QTabWidget>
#include <QStringList>
#include <memory>
#include <vector>
#include <map>
class QTreeWidget;class QTreeWidgetItem;class QFileSystemWatcher;class QTimer;
class QMenu;class QComboBox;class QAction;class QGridLayout;
class QDragEnterEvent;
class QDropEvent;
namespace Ui { class StudioWindow; }
namespace e999 {
class SaveService;
struct PaletteEntry;
struct AuthoredResidentAssets;class ViewportDropTarget;class SceneTools;class AssetsWindow;class ViewportGizmo;class PerformanceDock;class DiscordPresence;class DapServer;
class QtStudioApplication : public QMainWindow {
public:
 QtStudioApplication(bool test,const std::filesystem::path& project={});
 ~QtStudioApplication() override;
 int Run();
protected:
 void closeEvent(QCloseEvent*) override;
 bool eventFilter(QObject*,QEvent*) override;
 void dragEnterEvent(QDragEnterEvent*) override;void dropEvent(QDropEvent*) override;
private:
 void PersistProject();bool SaveProjectAs(const QString& target={});void Snapshot();void RecoverFiles(bool startup=false);void Indicators();void RecentProjects();void RememberProject();void RebuildDerived(bool automatic);void FillProjectFiles();
 void ShareProject();void OpenSharedProject();void SyncProject();
 void LoadProject(const std::filesystem::path&);void ExportGame();void ExportEditor();void Export(bool editor);
 void PreviewAsset(const std::string&);void ReturnScene();void PreviewAnimation(const std::filesystem::path&,const SkeletalRequest&);PerformanceDock* m_Performance=nullptr;
 void NewFromTemplate(const QString& templateId,const QString& title,const QString& defaultName,const QString& message);void NewRtDlssProject();void NewGameplayProject();void NewGameSystemsProject();void NewSkeletalProject();void NewAdvancedGameplayProject();void NewScene();void RefreshScenes();void UpdateDebug();
 QComboBox* m_Scenes=nullptr;QTreeWidget* m_DebugTree=nullptr;std::filesystem::path m_RuntimeScene;ULONGLONG m_DebugPoll=0,m_SceneSwitchTime=0;unsigned m_SceneSwitches=0;
 void SetupDiagnostics();bool ValidateProject(bool save);void OpenDiagnostic(QTreeWidgetItem*);void ExportDiagnostics(const QString& target={});
 QString m_LogPath;QTreeWidget* m_Issues=nullptr;bool m_Validating=false,m_WorkflowTest=false,m_ExpectedFailure=false,m_ExpectedPreviewFailure=false;
 void ProductionSmoke(const EngineStatus&);bool m_ProductionTest=false;double m_PausedSimulation=0;
 void LightingSmoke(const EngineStatus&);bool m_LightingTest=false;
 void GizmoSmoke(const EngineStatus&);bool m_GizmoTest=false;
 void SceneSmoke(const EngineStatus&);
 void Log(const QString&);void ShowScriptBreak();void Debugger(const std::string& command);QStringList m_LastBreak;QString m_LastBreakWhere;void Refresh();void SaveFiles();bool ConfirmFiles(bool leavingProject=true);void ClearFiles();void NewScript();
 /* Scripts are edited in VS Code: OpenFile opens file:line there (tests only record it); the DAP server lets the
    Engine999 VS Code extension set breakpoints and step; WriteScript is the tests' stand-in for a VS Code save. */
 void OpenFile(const std::filesystem::path&,int line=0);void OpenVsCode();void InstallVsCodeExtension(bool quiet);void SetupVsCode();void WriteScript(const std::filesystem::path&,const QByteArray&);
 std::unique_ptr<DapServer> m_Dap;std::filesystem::path m_LastOpened;int m_LastOpenedLine=0;unsigned m_ExternalReloads=0;void SaveProject();void OpenProject();void NewProject();void BeginPlay();void EndPlay();void Tick(const EngineStatus&);void UpdatePreviewGraphics();void UpdateActions();void ResizeViewport();void DetachViewport();void Theme();void Smoke(const EngineStatus&);void Guard(const std::function<void()>&);
 std::unique_ptr<SaveService> m_SaveService;QMenu* m_RecentMenu=nullptr;bool m_TemporaryProject=false,m_TemporaryEdited=false;
 std::unique_ptr<Ui::StudioWindow> m_Ui;
 EngineControls m_Control,m_PreviewCandidate;ProjectDocument m_Project,m_RuntimeProject;AuthoringSession m_Empty;
 RubyRunner m_Ruby,m_PreviewRuby;HWND m_Engine=nullptr;QWidget* m_Container=nullptr;
 bool m_Test=false,m_Error=false,m_Closing=false,m_Reload=false,m_Playing=false,m_PreviewKnown=false;
 std::unique_ptr<GraphicsDevice> m_RenderDevice;std::shared_ptr<AuthoredResidentAssets> m_Resident; // after the device: released first
 unsigned m_PreviewRenderer=0;RendererMode m_ProjectPreviewRenderer=RendererMode::Raster;bool m_ProjectRendererReady=false;std::filesystem::path m_AutoBakeFile;
 unsigned m_Phase=0;ULONGLONG m_Start=0,m_PreviewPoll=0,m_TestChange=0;double m_LastSimulation=0;
 QByteArray m_ProjectDisk;ULONGLONG m_NoticeUntil=0;
 bool m_Exporting=false;
 /* Discord Rich Presence (View > Discord status, off by default; the project name only when also ticked). */
 /* View > Game UI preview (Ctrl+U): the game scripts run on a copy of the scene (RubyRunner uiOnly) and their `ui`
    nodes are drawn over the edit viewport. Restarts after a script save or a scene edit; never during Run. */
 void SetupUiPreview();void UpdateUiPreview();QAction* m_UiPreview=nullptr;RubyRunner m_UiRuby;EngineControls m_UiControls;AuthoringSession m_UiSession;
 bool m_UiDirty=true,m_UiWanted=false;ULONGLONG m_UiChanged=0,m_UiLast=0;std::uint64_t m_UiRevision=0,m_UiTestRevision=0;QString m_UiError;
 /* Command palette (View > Command palette, Ctrl+P): every menu command, scene object (select + focus), script (VS Code),
    scene (open) and model / prefab (place in front of the view). Recent picks are listed first. */
 std::vector<PaletteEntry> PaletteEntries();void ShowPalette();
 // Selects an object in the hierarchy (0 = clear; additive = Ctrl toggles it in the selection). Viewport clicks use it.
 void SelectObject(std::uint64_t id,bool additive);
 // Scene > Drop to ground (End): selected objects move down onto the surface below (ScenePicker), one undo step.
 void DropToGround();
 /* New script from a template (Assets/Studio/ScriptTemplates/*.rb, first line "# Template: Title | description"):
    File > New script and the Inspector's New... button. WriteScriptFromTemplate never overwrites a file. */
 std::filesystem::path WriteScriptFromTemplate(const QString& name,const QString& templateFile);
 void NewScriptDialog(bool attach);
 /* Run > Keep transforms from Run (Ctrl+K, during Run): captures the scene objects whose position / rotation / scale
    differ from the edited scene; after Stop a checklist applies the chosen ones as one undo step. */
 struct KeptTransform{std::uint64_t id=0;QString name;std::array<float,3> position{},rotation{},scale{};float moved=0;};
 std::vector<KeptTransform> m_Kept;std::filesystem::path m_KeptScene;QAction* m_KeepAction=nullptr;bool m_KeptOffer=false;
 void CaptureRunTransforms();void OfferKeptTransforms();unsigned ApplyKeptTransforms(const std::vector<std::uint64_t>& ids);QAction* m_PaletteAction=nullptr;
 void SetupDiscord();void UpdateDiscord();std::unique_ptr<DiscordPresence> m_Discord;QAction* m_DiscordStatus=nullptr;QAction* m_DiscordProject=nullptr;long long m_DiscordStart=0;QString m_DiscordError;
 std::unique_ptr<ViewportGizmo> m_Gizmo;std::unique_ptr<ViewportDropTarget> m_ViewportDrop;void DropAssets(const QStringList&,QPointF);
 std::unique_ptr<SceneTools> m_SceneTools;AuthoringSession m_AssetPreview;bool m_ViewAsset=false,m_FocusRequested=false;QString m_LastAssetError;
 EngineStatus m_LastStatus;std::uint64_t m_ViewedCamera=0;
 void OpenTimedAsset(const QString& reference,bool sequence);void PreviewSequenceObjects(const std::map<std::uint64_t,std::array<float,9>>& poses);std::map<std::uint64_t,std::array<float,9>> m_SequenceOriginals;AssetsWindow* m_AssetsWindow=nullptr;void ShowRemembered();bool m_WasMaximized=true;QAction* m_FullScreen=nullptr;
 bool m_SceneTest=false;
 QByteArray m_PreviewSource,m_DefaultLayout;std::array<float,3> m_TestCamera{};
 // Scripts saved in VS Code: hot reload into Run, re-read Engine.rb graphics for the preview.
 QFileSystemWatcher* m_Watcher=nullptr;QTimer* m_WatchTimer=nullptr;std::map<std::filesystem::path,std::filesystem::file_time_type> m_WatchTimes;
 void WatchScripts();void ExternalChanges();
 QGridLayout* m_ToolGrid=nullptr; // Inspector transform tools (former top toolbar widgets)
};
}
