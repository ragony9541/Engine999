#pragma once
#include "Engine/core/Application.h"
#include "Engine/authoring/ProjectDocument.h"
#include "Engine/scripting/RubyRunner.h"
#include <QMainWindow>
#include <QPlainTextEdit>
#include <QDockWidget>
#include <QTabWidget>
#include <QStringList>
#include <memory>
#include <vector>
#include <map>
class QTreeWidget;class QTreeWidgetItem;class QFileSystemWatcher;class QTimer;
class QMenu;class QComboBox;class QAction;
class QDragEnterEvent;
class QDropEvent;
namespace Ui { class StudioWindow; }
namespace e999 {
class SaveService;
class ViewportDropTarget;class SceneTools;class ViewportGizmo;class PerformanceDock;class DiscordPresence;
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
 struct Document {std::filesystem::path path;QPlainTextEdit* editor;QByteArray disk;};
 void PersistProject();void SaveFileAs(const QString& target={});bool SaveProjectAs(const QString& target={});void ReloadFile();void RestoreBackup();void Snapshot();void RecoverFiles(bool startup=false);void Indicators();void RecentProjects();void RememberProject();
 void ShareProject();void OpenSharedProject();void SyncProject();
 void LoadProject(const std::filesystem::path&);void ExportGame();void ExportEditor();void Export(bool editor);void RestoreTabs();void RememberTabs();
 void PreviewAsset(const std::string&);void ReturnScene();void PreviewAnimation(const std::filesystem::path&,const SkeletalRequest&);PerformanceDock* m_Performance=nullptr;
 void NewFromTemplate(const QString& templateId,const QString& title,const QString& defaultName,const QString& message);void NewRtDlssProject();void NewGameplayProject();void NewGameSystemsProject();void NewSkeletalProject();void NewAdvancedGameplayProject();void NewScene();void RefreshScenes();void UpdateDebug();
 QComboBox* m_Scenes=nullptr;QTreeWidget* m_DebugTree=nullptr;std::filesystem::path m_RuntimeScene;ULONGLONG m_DebugPoll=0,m_SceneSwitchTime=0;unsigned m_SceneSwitches=0;
 void SetupDiagnostics();bool ValidateProject(bool save);void OpenDiagnostic(QTreeWidgetItem*);void ExportDiagnostics(const QString& target={});
 QString m_LogPath;QTreeWidget* m_Issues=nullptr;bool m_Validating=false,m_WorkflowTest=false,m_ExpectedFailure=false,m_ExpectedPreviewFailure=false;
 void ProductionSmoke(const EngineStatus&);bool m_ProductionTest=false;double m_PausedSimulation=0;
 void LightingSmoke(const EngineStatus&);bool m_LightingTest=false;
 void GizmoSmoke(const EngineStatus&);bool m_GizmoTest=false;
 void SceneSmoke(const EngineStatus&);
 void Log(const QString&);QTabWidget* Tabs(QWidget* editor)const;void ShowEditor(QWidget* editor);void CloseEditor(QPlainTextEdit* editor);void CloseCurrentFile();void SetCodeBeside(bool on);QTabWidget* m_CodeTabs=nullptr;QDockWidget* m_CodeDock=nullptr;bool m_CodeBeside=true;void SyncBreakpoints();void ShowScriptBreak();void Debugger(const std::string& command);QStringList m_LastBreak;QString m_LastBreakWhere;void Refresh();void OpenFile(const std::filesystem::path&);void SaveFile(Document&);void SaveFiles();bool ConfirmFiles(bool leavingProject=true);void CloseFile(int);void ClearFiles();void NewScript();void SaveProject();void OpenProject();void NewProject();void BeginPlay();void EndPlay();void Tick(const EngineStatus&);void UpdatePreviewGraphics();void UpdateActions();void ResizeViewport();void DetachViewport();void Theme();void Smoke(const EngineStatus&);Document* CurrentDocument();void Guard(const std::function<void()>&);
 std::unique_ptr<SaveService> m_SaveService;QMenu* m_RecentMenu=nullptr;bool m_TemporaryProject=false,m_TemporaryEdited=false;
 std::unique_ptr<Ui::StudioWindow> m_Ui;std::vector<Document> m_Documents;
 EngineControls m_Control,m_PreviewCandidate;ProjectDocument m_Project,m_RuntimeProject;AuthoringSession m_Empty;
 RubyRunner m_Ruby,m_PreviewRuby;HWND m_Engine=nullptr;QWidget* m_Container=nullptr;
 bool m_Test=false,m_Error=false,m_Closing=false,m_Reload=false,m_Playing=false,m_PreviewKnown=false;
 std::unique_ptr<D3D12Device> m_RenderDevice;
 unsigned m_PreviewRenderer=0;RendererMode m_ProjectPreviewRenderer=RendererMode::Raster;
 unsigned m_Phase=0;ULONGLONG m_Start=0,m_PreviewPoll=0,m_TestChange=0;double m_LastSimulation=0;
 QByteArray m_ProjectDisk;ULONGLONG m_NoticeUntil=0;
 bool m_Exporting=false;
 /* Discord Rich Presence (View > Discord status, off by default; the project name only when also ticked). */
 void SetupDiscord();void UpdateDiscord();std::unique_ptr<DiscordPresence> m_Discord;QAction* m_DiscordStatus=nullptr;QAction* m_DiscordProject=nullptr;long long m_DiscordStart=0;QString m_DiscordError;
 std::unique_ptr<ViewportGizmo> m_Gizmo;std::unique_ptr<ViewportDropTarget> m_ViewportDrop;void DropAssets(const QStringList&,QPointF);
 std::unique_ptr<SceneTools> m_SceneTools;AuthoringSession m_AssetPreview;bool m_ViewAsset=false,m_FocusRequested=false;QString m_LastAssetError;
 EngineStatus m_LastStatus;std::uint64_t m_ViewedCamera=0;
 bool m_SceneTest=false;
 QByteArray m_PreviewSource,m_DefaultLayout;std::array<float,3> m_TestCamera{};
 // Scripts saved outside the editor (VS Code): reload unmodified tabs, hot reload into Run, re-read Engine.rb graphics.
 QFileSystemWatcher* m_Watcher=nullptr;QTimer* m_WatchTimer=nullptr;std::map<std::filesystem::path,std::filesystem::file_time_type> m_WatchTimes;
 void WatchScripts();void ExternalChanges();
};
}
