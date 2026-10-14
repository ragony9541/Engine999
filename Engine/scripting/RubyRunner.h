#pragma once
#include "Engine/authoring/AuthoringSession.h"
#include "Engine/core/Window.h"
#include "Engine/core/EngineControls.h"
#include <filesystem>
#include <string>
namespace e999 {
class RubyRunner {
public:
 ~RubyRunner(){Stop();}
 void Start(const std::filesystem::path& root,const AuthoringSession&,EngineControls* graphics=nullptr,bool preview=false,int previewRenderer=0);
 void Stop();
 bool Tick(AuthoringSession&,double dt,std::string& log);
 bool Active()const{return m_Process!=nullptr;}
 void ClearState(){m_StateJson.clear();}
 bool Pending()const{return m_Pending;}
 bool Ready()const{return m_Ready;}
private:
 void Write(const std::string&);
 HANDLE m_Process=nullptr,m_Input=nullptr,m_Output=nullptr,m_Job=nullptr;
 std::vector<AuthoringObject> m_InputSnapshot;
 std::string m_StateJson;std::filesystem::path m_StateRoot;std::map<std::string,GameUiNode> m_UiStaging;
 std::string m_Buffer;bool m_Pending=false;
 ULONGLONG m_Sent=0;
 double m_Accumulated=0;
 std::array<bool,256> m_Pressed{};float m_MouseX=0,m_MouseY=0;
 EngineControls* m_Graphics=nullptr;bool m_Ready=false;bool m_Preview=false;
};
}

