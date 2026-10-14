#pragma once
#include "project/ProjectDocument.h"
#include "Engine/core/Application.h"
#include <vector>
#include "scripting/RubyRunner.h"
namespace e999 {
class StudioApplication {
public: int Run(bool test=false,const std::filesystem::path& project={});
private:
 static LRESULT CALLBACK Proc(HWND,UINT,WPARAM,LPARAM);
 static LRESULT CALLBACK CodeProc(HWND,UINT,WPARAM,LPARAM,UINT_PTR,DWORD_PTR);
 void UpdatePreviewGraphics();
 void OpenFile(const std::filesystem::path&);void NewScript();void ShowTab(int);void SaveFile(size_t);void SaveFiles();bool ConfirmFiles();void CloseTab();void ClearFiles();void UpdateTab(size_t);
 struct FileTab {std::filesystem::path path;HWND editor=nullptr;std::string disk;bool dirty=false;};
 std::vector<FileTab> m_Files;std::vector<std::filesystem::path> m_FileList;HWND m_Tabs=nullptr;HFONT m_CodeFont=nullptr;int m_ActiveTab=0;bool m_LoadingFiles=false;
 void Layout();void Action(int);void Save(bool choose=false);void Open();void NewProject();void BeginPlay();void EndPlay();void Tick(const EngineStatus&);void Log(const std::wstring&);void Refresh();
 HWND m_Window=nullptr,m_Viewport=nullptr,m_Engine=nullptr,m_Log=nullptr,m_Status=nullptr,m_Assets=nullptr;
 std::vector<HWND> m_Buttons;
 EngineControls m_Control;ProjectDocument m_Project;
 RubyRunner m_PreviewRuby;EngineControls m_PreviewCandidate;AuthoringSession m_PreviewEmpty;std::string m_PreviewSource;std::filesystem::path m_PreviewRoot;ULONGLONG m_PreviewPoll=0;bool m_PreviewKnown=false;ULONGLONG m_TestPreviewChange=0;
 ProjectDocument m_RuntimeProject;RubyRunner m_Ruby;bool m_Playing=false;double m_LastSimulation=0;
 bool m_Reload=false,m_Test=false,m_Closing=false,m_Error=false;unsigned m_Phase=0;ULONGLONG m_TestStart=0;
};
}
