#pragma once
#include "Engine/core/Application.h"
#include <vector>
#include <functional>
#include <chrono>
namespace e999 {
class EditorApplication {
public:
 int Run(bool smokeTest=false);
private:
 struct Widget { HWND handle; RECT rect; };
 struct Binding { int id; HWND handle; std::function<void()> change; bool raster; std::function<void()> sync; bool rt=false; };
 static LRESULT CALLBACK Proc(HWND,UINT,WPARAM,LPARAM);
 HWND Add(const wchar_t* cls,const wchar_t* text,DWORD style,int x,int y,int w,int h,int id=0);
 void Button(const wchar_t*,int x,int y,int w,int id,std::function<void()>);
 void Check(const wchar_t*,bool&,int column,int row,bool raster=true);
 void Slider(const wchar_t*,float&,float lo,float hi,int column,int row,bool raster=true);
 void Layout();
 void Update(const EngineStatus&);
 void Preset(int);
 HWND m_Window=nullptr,m_Panel=nullptr,m_Viewport=nullptr,m_RenderWindow=nullptr,m_Status=nullptr,m_Renderer=nullptr,m_Scene=nullptr;
 HWND m_BloomToggle=nullptr,m_BloomSlider=nullptr,m_Resolution=nullptr,m_WidthEdit=nullptr,m_HeightEdit=nullptr;
 EngineControls m_Control;
 std::vector<Widget> m_Widgets;
 std::vector<Binding> m_Bindings;
 int m_NextId=100,m_Scroll=0,m_ContentHeight=1160;
 bool m_Closing=false,m_Start=true,m_Smoke=false;
 std::uint64_t m_LastSmoke=0,m_UiRevision=0;
 int m_SmokeCycle=0;
 double m_PausedTime=0;
 std::array<float,3> m_CameraBefore{};
 std::chrono::steady_clock::time_point m_LastUi{};
 RendererMode m_LastRenderer=RendererMode::Raster;
};
}





