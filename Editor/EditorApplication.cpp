#include "EditorApplication.h"
#include <commctrl.h>
#include <algorithm>
#include <stdexcept>
#include <sstream>
#include <iostream>
#include <cmath>
#include <d3d12.h>
#include <wrl.h>
#include <fstream>
#include <filesystem>
namespace e999 {
// Development smoke-test capture of this application's client area only.
static void SavePreview(HWND window) {
 RECT r{}; GetClientRect(window,&r); const int width=r.right,height=r.bottom;
 POINT origin{}; ClientToScreen(window,&origin);
 HDC source=GetDC(nullptr),memory=CreateCompatibleDC(source);
 BITMAPINFO info{}; info.bmiHeader.biSize=sizeof(BITMAPINFOHEADER); info.bmiHeader.biWidth=width; info.bmiHeader.biHeight=-height; info.bmiHeader.biPlanes=1; info.bmiHeader.biBitCount=32; info.bmiHeader.biCompression=BI_RGB;
 void* pixels=nullptr; HBITMAP bitmap=CreateDIBSection(source,&info,DIB_RGB_COLORS,&pixels,nullptr,0);
 if(bitmap) {
  HGDIOBJ previous=SelectObject(memory,bitmap);
  if(BitBlt(memory,0,0,width,height,source,origin.x,origin.y,SRCCOPY)) {
   BITMAPFILEHEADER file{}; file.bfType=0x4d42; file.bfOffBits=sizeof(file)+sizeof(info.bmiHeader); file.bfSize=file.bfOffBits+width*height*4;
   wchar_t executable[32768]{}; GetModuleFileNameW(nullptr,executable,32768);
   std::ofstream output(std::filesystem::path(executable).parent_path()/L"EditorSmoke.bmp",std::ios::binary);
   output.write(reinterpret_cast<const char*>(&file),sizeof(file)); output.write(reinterpret_cast<const char*>(&info.bmiHeader),sizeof(info.bmiHeader)); output.write(static_cast<const char*>(pixels),width*height*4);
  }
  SelectObject(memory,previous); DeleteObject(bitmap);
 }
 DeleteDC(memory); ReleaseDC(nullptr,source);
}
HWND EditorApplication::Add(const wchar_t* cls,const wchar_t* text,DWORD style,int x,int y,int w,int h,int id) {
 HWND control=CreateWindowExW(0,cls,text,WS_CHILD|WS_VISIBLE|style,x,y,w,h,m_Panel,reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),GetModuleHandleW(nullptr),nullptr);
 if(!control) throw std::runtime_error("Editor control creation failed.");
 SendMessageW(control,WM_SETFONT,reinterpret_cast<WPARAM>(GetStockObject(DEFAULT_GUI_FONT)),TRUE);
 m_Widgets.push_back({control,{x,y,x+w,y+h}}); return control;
}
void EditorApplication::Button(const wchar_t* text,int x,int y,int w,int id,std::function<void()> command) {
 HWND h=Add(L"BUTTON",text,BS_PUSHBUTTON,x,y,w,26,id);
 m_Bindings.push_back({id,h,std::move(command),id>=30 && id<=37,{}});
}
void EditorApplication::Check(const wchar_t* text,bool& value,int col,int row,bool raster) {
 const int id=m_NextId++; HWND h=Add(L"BUTTON",text,BS_AUTOCHECKBOX,10+col*245,210+row*25,240,24,id);
 SendMessageW(h,BM_SETCHECK,value?BST_CHECKED:BST_UNCHECKED,0);
 m_Bindings.push_back({id,h,[this,h,p=&value]{*p=SendMessageW(h,BM_GETCHECK,0,0)==BST_CHECKED; m_Control.Changed();},raster,[h,p=&value]{SendMessageW(h,BM_SETCHECK,*p?BST_CHECKED:BST_UNCHECKED,0);}});
}
void EditorApplication::Slider(const wchar_t* text,float& value,float lo,float hi,int col,int row,bool raster) {
 const int x=10+col*245,y=635+row*62,id=m_NextId++;
 HWND label=Add(L"STATIC",text,0,x,y,235,20);
 HWND h=Add(TRACKBAR_CLASSW,L"",TBS_HORZ|TBS_NOTICKS,x,y+20,235,30,id);
 SendMessageW(h,TBM_SETRANGE,TRUE,MAKELPARAM(0,1000));
 SendMessageW(h,TBM_SETPOS,TRUE,static_cast<LPARAM>((value-lo)/(hi-lo)*1000));
 auto change=[this,h,label,p=&value,lo,hi,title=std::wstring(text)]{
  if(title==L"Exposure EV") m_Control.autoExposure=false;
  *p=lo+(hi-lo)*static_cast<float>(SendMessageW(h,TBM_GETPOS,0,0))/1000;
  std::wostringstream s; s.precision(4); s<<title<<L": "<<*p; SetWindowTextW(label,s.str().c_str()); m_Control.Changed();
 };
 auto sync=[h,label,p=&value,lo,hi,title=std::wstring(text)]{
  SendMessageW(h,TBM_SETPOS,TRUE,static_cast<LPARAM>((*p-lo)/(hi-lo)*1000));
  std::wostringstream s; s.precision(4); s<<title<<L": "<<*p; SetWindowTextW(label,s.str().c_str());
 };
 sync(); m_Bindings.push_back({id,h,std::move(change),raster,std::move(sync),!raster});
}
void EditorApplication::Preset(int quality) {
 m_Control.ao=quality>0; m_Control.ssr=quality>0; m_Control.aoSamples=quality==2?64:quality==1?32:16;
 m_Control.ssrSteps=quality==2?72:48; m_Control.dynamicProbe=quality==2; m_Control.localScattering=quality==2;
 m_Control.Changed();
 for(const auto& b:m_Bindings) if(b.sync) b.sync();
}
void EditorApplication::Layout() {
 if(!m_Window) return; RECT r{}; GetClientRect(m_Window,&r);
 const int panelWidth=510, width=std::max(1L,r.right-panelWidth),height=std::max(1L,r.bottom-55);
 if(m_Panel) MoveWindow(m_Panel,0,0,std::min(panelWidth,static_cast<int>(r.right)),height,TRUE);
 if(m_Viewport) MoveWindow(m_Viewport,panelWidth,0,width,height,TRUE);
 if(m_RenderWindow) MoveWindow(m_RenderWindow,0,0,width,height,TRUE);
 if(m_Status) MoveWindow(m_Status,10,height+5,std::max(1L,r.right-20),45,TRUE);
 m_Scroll=std::clamp(m_Scroll,0,std::max(0,m_ContentHeight-height));
 SCROLLINFO si{sizeof(si),SIF_RANGE|SIF_PAGE|SIF_POS}; si.nMin=0; si.nMax=m_ContentHeight-1; si.nPage=static_cast<UINT>(height); si.nPos=m_Scroll;
 if(m_Panel) SetScrollInfo(m_Panel,SB_VERT,&si,TRUE);
 for(const auto& w:m_Widgets) MoveWindow(w.handle,w.rect.left,w.rect.top-m_Scroll,w.rect.right-w.rect.left,w.rect.bottom-w.rect.top,TRUE);
}
LRESULT CALLBACK EditorApplication::Proc(HWND h,UINT msg,WPARAM wp,LPARAM lp) {
 auto* self=reinterpret_cast<EditorApplication*>(GetWindowLongPtrW(h,GWLP_USERDATA));
 if(msg==WM_NCCREATE) { self=static_cast<EditorApplication*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams); SetWindowLongPtrW(h,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(self)); }
 if(self) {
  if(msg==WM_CLOSE) { self->m_Closing=true; self->m_Control.running=false; return 0; }
  if(msg==WM_SIZE && h==self->m_Window) { self->Layout(); return 0; }
  if(msg==WM_VSCROLL || msg==WM_MOUSEWHEEL) {
   int pos=self->m_Scroll;
   if(msg==WM_MOUSEWHEEL) pos-=GET_WHEEL_DELTA_WPARAM(wp)/WHEEL_DELTA*75;
   else { SCROLLINFO si{sizeof(si),SIF_TRACKPOS}; GetScrollInfo(h,SB_VERT,&si);
    switch(LOWORD(wp)){case SB_LINEUP:pos-=25;break;case SB_LINEDOWN:pos+=25;break;case SB_PAGEUP:pos-=250;break;case SB_PAGEDOWN:pos+=250;break;case SB_THUMBTRACK:pos=si.nTrackPos;break;}
   }
   self->m_Scroll=pos; self->Layout(); return 0;
  }
  if(msg==WM_COMMAND) {
   if(LOWORD(wp)==22 && (HIWORD(wp)==CBN_SELENDOK || (HIWORD(wp)==CBN_SELCHANGE && !SendMessageW(self->m_Resolution,CB_GETDROPPEDSTATE,0,0)))) {
    const auto selection=SendMessageW(self->m_Resolution,CB_GETCURSEL,0,0);
    const unsigned sizes[4][2]={{1280,720},{1920,1080},{2560,1440},{3840,2160}};
    if(selection>=0 && selection<4) { self->m_Control.renderWidth=sizes[selection][0];self->m_Control.renderHeight=sizes[selection][1];SetWindowTextW(self->m_WidthEdit,std::to_wstring(self->m_Control.renderWidth).c_str());SetWindowTextW(self->m_HeightEdit,std::to_wstring(self->m_Control.renderHeight).c_str());self->m_Control.Changed(); }
    return 0;
   }
   if(LOWORD(wp)==20 && (HIWORD(wp)==CBN_SELENDOK || (HIWORD(wp)==CBN_SELCHANGE && !SendMessageW(self->m_Renderer,CB_GETDROPPEDSTATE,0,0)))) { self->m_Control.renderer=SendMessageW(self->m_Renderer,CB_GETCURSEL,0,0)==1?RendererMode::RayTracing:RendererMode::Raster; self->m_Control.Changed(); return 0; }
   if(LOWORD(wp)==21 && (HIWORD(wp)==CBN_SELENDOK || (HIWORD(wp)==CBN_SELCHANGE && !SendMessageW(self->m_Scene,CB_GETDROPPEDSTATE,0,0)))) { self->m_Control.scene=static_cast<PreviewScene>(SendMessageW(self->m_Scene,CB_GETCURSEL,0,0)); self->m_Control.Changed(); return 0; }
   for(const auto& b:self->m_Bindings) if(b.id==LOWORD(wp)) { b.change(); return 0; }
  }
  if(msg==WM_HSCROLL) { for(const auto& b:self->m_Bindings) if(b.handle==reinterpret_cast<HWND>(lp)) { b.change(); return 0; } }
  if(msg==WM_KEYDOWN && wp==VK_ESCAPE) { self->m_Control.running=false; return 0; }
 }
 return DefWindowProcW(h,msg,wp,lp);
}
void EditorApplication::Update(const EngineStatus& status) {
 const auto now=std::chrono::steady_clock::now();
 if(m_UiRevision!=m_Control.revision || m_LastRenderer!=status.renderer || now-m_LastUi>std::chrono::milliseconds(100)) {
 std::wostringstream s; s.precision(4);
 s<<(status.renderer==RendererMode::RayTracing?L"RT":L"Raster")<<L" | Render "<<status.renderWidth<<L"x"<<status.renderHeight<<L" -> View "<<status.width<<L"x"<<status.height<<L" | "<<status.frameMilliseconds<<L" ms | "<<(status.paused?L"Simulation paused":L"Running")<<L" | "<<std::wstring(status.message.begin(),status.message.end());
 SetWindowTextW(m_Status,s.str().c_str());
 if(!SendMessageW(m_Renderer,CB_GETDROPPEDSTATE,0,0) && status.appliedRevision>=m_Control.revision) SendMessageW(m_Renderer,CB_SETCURSEL,m_Control.renderer==RendererMode::RayTracing?1:0,0);
 for(const auto& b:m_Bindings) { if(b.raster) EnableWindow(b.handle,status.renderer==RendererMode::Raster); if(b.rt) EnableWindow(b.handle,status.renderer==RendererMode::RayTracing); if(b.sync) b.sync(); }
 m_LastUi=now; m_UiRevision=m_Control.revision; m_LastRenderer=status.renderer;
 }
 if(m_Smoke && status.frames!=m_LastSmoke) {
  m_LastSmoke=status.frames;
  if(m_SmokeCycle) {
   if(status.frames==1) { m_Control.renderWidth=status.width;m_Control.renderHeight=status.height;m_Control.Changed(); }
   if(status.frames==4) { if(GetParent(m_RenderWindow)!=m_Viewport || status.width==0 || status.renderWidth!=status.width || status.renderHeight!=status.height) throw std::runtime_error("Editor engine restart failed."); std::cout<<"Editor stop/start lifecycle and GPU validation passed.\n";m_Control.running=false;m_Closing=true; }
   return;
  }
  if(status.frames==2) { SetWindowTextW(m_WidthEdit,L"640");SetWindowTextW(m_HeightEdit,L"360");SendMessageW(m_Panel,WM_COMMAND,60,0); if(GetParent(m_RenderWindow)!=m_Viewport) throw std::runtime_error("Engine viewport is not embedded."); SendMessageW(m_Panel,WM_COMMAND,31,0);
   m_Control.autoExposure=true; m_Control.Changed();
   SendMessageW(m_BloomToggle,BM_SETCHECK,BST_UNCHECKED,0); SendMessageW(m_Panel,WM_COMMAND,GetDlgCtrlID(m_BloomToggle),reinterpret_cast<LPARAM>(m_BloomToggle));
   SendMessageW(m_BloomSlider,TBM_SETPOS,TRUE,250); SendMessageW(m_Panel,WM_HSCROLL,TB_THUMBPOSITION,reinterpret_cast<LPARAM>(m_BloomSlider));
  }
  if(status.frames==4) { if(status.renderWidth!=640||status.renderHeight!=360)throw std::runtime_error("Custom render size was not applied."); if(status.rasterBloomEnabled || std::abs(status.rasterBloomStrength-.25f)>1e-6 || !status.rasterAoEnabled || !status.rasterAutoExposure) throw std::runtime_error("Editor graphics controls did not reach renderer."); m_Control.paused=true; m_PausedTime=status.simulationSeconds; }
  if(status.frames==6) { if(status.simulationSeconds!=m_PausedTime) throw std::runtime_error("Pause advanced simulation."); m_Control.step=true; }
  if(status.frames==8) { if(std::abs(status.simulationSeconds-m_PausedTime-1./60)>1e-6) throw std::runtime_error("Single step was not one simulation frame."); m_Control.paused=false; SendMessageW(m_Scene,CB_SETCURSEL,1,0); SendMessageW(m_Panel,WM_COMMAND,MAKEWPARAM(21,CBN_SELCHANGE),reinterpret_cast<LPARAM>(m_Scene)); }
  if(status.frames==9 && status.rtSupported) { SetFocus(m_Renderer); SendMessageW(m_Renderer,CB_SHOWDROPDOWN,TRUE,0); SendMessageW(m_Renderer,CB_SETCURSEL,1,0); m_LastUi={}; }
  if(status.frames==10 && status.rtSupported) { if(SendMessageW(m_Renderer,CB_GETCURSEL,0,0)!=1) throw std::runtime_error("Open renderer dropdown was overwritten."); SendMessageW(m_Renderer,WM_KEYDOWN,VK_RETURN,0); SendMessageW(m_Renderer,WM_KEYUP,VK_RETURN,0); }
  if(status.frames==11) { SendMessageW(m_Resolution,CB_SETCURSEL,3,0);SendMessageW(m_Panel,WM_COMMAND,MAKEWPARAM(22,CBN_SELENDOK),reinterpret_cast<LPARAM>(m_Resolution)); }
  if(status.frames==12) { if(status.renderWidth!=3840||status.renderHeight!=2160)throw std::runtime_error("RT ignored fixed render size."); if(status.rtSupported && status.renderer!=RendererMode::RayTracing) throw std::runtime_error("Editor RT command failed."); SendMessageW(m_Renderer,CB_SETCURSEL,0,0); SendMessageW(m_Panel,WM_COMMAND,MAKEWPARAM(20,CBN_SELCHANGE),reinterpret_cast<LPARAM>(m_Renderer)); }
  if(status.frames==14) { if(status.renderer!=RendererMode::Raster) throw std::runtime_error("Editor raster return failed."); SetWindowPos(m_Window,nullptr,0,0,1400,850,SWP_NOMOVE|SWP_NOZORDER); }
  if(status.frames==15) { m_CameraBefore=status.cameraPosition; SendMessageW(m_RenderWindow,WM_RBUTTONDOWN,0,0); SendMessageW(m_RenderWindow,WM_KEYDOWN,'W',0); SendMessageW(m_RenderWindow,WM_MOUSEMOVE,MK_RBUTTON,MAKELPARAM(20,10)); }
  if(status.frames==17) { SendMessageW(m_RenderWindow,WM_KEYUP,'W',0); SendMessageW(m_RenderWindow,WM_RBUTTONUP,0,0); if(status.cameraPosition==m_CameraBefore) throw std::runtime_error("Viewport fly camera failed."); }
  if(status.frames==16) { for(const auto key:{int('B'),int(VK_F11)}) { SendMessageW(m_RenderWindow,WM_KEYDOWN,key,0); SendMessageW(m_RenderWindow,WM_KEYUP,key,0); } }
  if(status.frames==17) m_LastUi={};
  if(status.frames==18) {
   if(status.renderer!=RendererMode::Raster || status.rasterBloomEnabled) throw std::runtime_error("Legacy engine shortcuts are active.");
   if(status.renderWidth!=3840||status.renderHeight!=2160)throw std::runtime_error("Window resize changed render resolution.");
   RECT view{}; GetClientRect(m_Viewport,&view); if(status.width!=static_cast<unsigned>(view.right) || status.height!=static_cast<unsigned>(view.bottom)) throw std::runtime_error("Editor viewport resize did not reach engine.");
   Sleep(50); SavePreview(m_Window); std::cout<<"Editor embedded viewport, graphics commands, pause/step, scene, RT/raster and resize passed.\n"; m_Control.running=false; }
 }
}
int EditorApplication::Run(bool smoke) {
 m_Smoke=smoke;
 if(smoke) { Microsoft::WRL::ComPtr<ID3D12Debug> debug; if(SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug)))) debug->EnableDebugLayer(); }
 SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
 INITCOMMONCONTROLSEX common{sizeof(common),ICC_BAR_CLASSES}; InitCommonControlsEx(&common);
 WNDCLASSEXW wc{}; wc.cbSize=sizeof(wc); wc.lpfnWndProc=Proc; wc.hInstance=GetModuleHandleW(nullptr); wc.lpszClassName=L"E999Editor"; wc.hCursor=LoadCursorW(nullptr,IDC_ARROW); wc.hbrBackground=reinterpret_cast<HBRUSH>(COLOR_BTNFACE+1);
 if(!RegisterClassExW(&wc) && GetLastError()!=ERROR_CLASS_ALREADY_EXISTS) throw std::runtime_error("Editor class registration failed.");
 m_Window=CreateWindowExW(0,wc.lpszClassName,L"Engine 999 Editor",WS_OVERLAPPEDWINDOW|WS_CLIPCHILDREN,CW_USEDEFAULT,CW_USEDEFAULT,1600,1000,nullptr,nullptr,wc.hInstance,this);
 if(!m_Window) throw std::runtime_error("Editor window creation failed.");
 m_Panel=CreateWindowExW(0,wc.lpszClassName,L"Controls",WS_CHILD|WS_VISIBLE|WS_VSCROLL|WS_CLIPCHILDREN,0,0,510,900,m_Window,nullptr,wc.hInstance,this);
 m_Viewport=CreateWindowExW(0,L"STATIC",L"Engine stopped",WS_CHILD|WS_VISIBLE|WS_CLIPCHILDREN,510,0,1000,900,m_Window,nullptr,wc.hInstance,nullptr);
 m_Status=CreateWindowExW(0,L"STATIC",L"Starting engine...",WS_CHILD|WS_VISIBLE,10,910,1500,45,m_Window,nullptr,wc.hInstance,nullptr);
 Add(L"STATIC",L"Engine control",0,10,8,230,20);
 Button(L"Start",10,32,80,1,[this]{if(!m_Control.running) m_Start=true;}); Button(L"Stop",95,32,80,2,[this]{m_Control.running=false;});
 Button(L"Pause / Resume",180,32,145,3,[this]{m_Control.paused=!m_Control.paused;}); Button(L"Step",330,32,80,4,[this]{m_Control.paused=true;m_Control.step=true;});
 Add(L"STATIC",L"Renderer",0,10,68,90,20); m_Renderer=Add(L"COMBOBOX",L"",CBS_DROPDOWNLIST,105,65,385,130,20);
 SendMessageW(m_Renderer,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(L"Raster")); SendMessageW(m_Renderer,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(L"Standalone RT")); SendMessageW(m_Renderer,CB_SETCURSEL,0,0);
 Add(L"STATIC",L"Scene",0,10,100,90,20); m_Scene=Add(L"COMBOBOX",L"",CBS_DROPDOWNLIST,105,97,385,130,21);
 for(const auto text:{L"Gallery",L"Feature gallery",L"Material test (raster)"}) SendMessageW(m_Scene,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(text)); SendMessageW(m_Scene,CB_SETCURSEL,0,0);
 Button(L"Performance",10,130,150,30,[this]{Preset(0);}); Button(L"Balanced",170,130,150,31,[this]{Preset(1);}); Button(L"Quality",330,130,150,32,[this]{Preset(2);});
 Button(L"AO 16",10,165,75,33,[this]{m_Control.aoSamples=16;m_Control.Changed();}); Button(L"AO 32",90,165,75,34,[this]{m_Control.aoSamples=32;m_Control.Changed();}); Button(L"AO 64",170,165,75,35,[this]{m_Control.aoSamples=64;m_Control.Changed();});
 Button(L"SSR 48",255,165,100,36,[this]{m_Control.ssrSteps=48;m_Control.Changed();}); Button(L"SSR 72",360,165,100,37,[this]{m_Control.ssrSteps=72;m_Control.Changed();});
 Check(L"Bloom",m_Control.bloom,0,0); m_BloomToggle=m_Bindings.back().handle; Check(L"AO enabled",m_Control.ao,0,1); Check(L"GTAO (off = SSAO)",m_Control.gtao,0,2); Check(L"SSR",m_Control.ssr,0,3); Check(L"TAA",m_Control.taa,0,4);
 Check(L"Height fog",m_Control.fog,0,5); Check(L"Half resolution fog",m_Control.halfFog,0,6); Check(L"Sun scattering",m_Control.sunScattering,0,7); Check(L"Local scattering",m_Control.localScattering,0,8); Check(L"Dynamic reflection probe",m_Control.dynamicProbe,0,9); Check(L"HDRI",m_Control.hdri,0,10); Check(L"Auto exposure",m_Control.autoExposure,0,11); Check(L"Filmic tone mapping",m_Control.filmic,0,12); Check(L"Decals",m_Control.decals,0,13); Check(L"Transparency / OIT",m_Control.transparency,0,14); Check(L"LOD",m_Control.lod,0,15);
 Check(L"VSync",m_Control.vsync,1,0,false); Check(L"Occlusion culling",m_Control.culling,1,1); Check(L"Wind",m_Control.wind,1,2); Check(L"Leaf transmission",m_Control.transmission,1,3); Check(L"Normal maps (material scene)",m_Control.normalMaps,1,4); Check(L"Local shadows (material scene)",m_Control.localShadows,1,5); Check(L"Point light (material scene)",m_Control.pointLight,1,6); Check(L"Flashlight (material scene)",m_Control.flashlight,1,7); Check(L"GPU profiling",m_Control.gpuProfiling,1,8); Check(L"AO debug",m_Control.aoDebug,1,9); Check(L"Motion debug",m_Control.motionDebug,1,10); Check(L"Cascade debug",m_Control.cascadeDebug,1,11);
 Check(L"RT accumulation",m_Control.rtAccumulation,1,12,false); m_Bindings.back().rt=true;
 Slider(L"RT exposure EV",m_Control.rtExposure,-5,5,1,3,false);
 Slider(L"Bloom strength",m_Control.bloomStrength,0,1,0,0); m_BloomSlider=m_Bindings.back().handle; Slider(L"Exposure EV",m_Control.exposure,-5,5,1,0); Slider(L"Fog density",m_Control.fogDensity,0,.02f,0,1); Slider(L"Fog start distance",m_Control.fogStart,0,60,1,1); Slider(L"Environment intensity",m_Control.environment,0,2,0,2); Slider(L"Sun intensity",m_Control.sun,0,3,1,2); Slider(L"Normal strength",m_Control.normalStrength,0,2,0,3);
 Add(L"STATIC",L"Camera: viewport focus, RMB look, WASD/QE, Shift fast",0,10,890,480,20);
 Button(L"Forward",10,915,80,40,[this]{m_Control.forward+=.5f;}); Button(L"Back",95,915,80,41,[this]{m_Control.forward-=.5f;}); Button(L"Left",180,915,80,42,[this]{m_Control.right-=.5f;}); Button(L"Right",265,915,80,43,[this]{m_Control.right+=.5f;}); Button(L"Reset",350,915,100,44,[this]{m_Control.resetCamera=true;});
 Button(L"Up",10,945,80,45,[this]{m_Control.up+=.5f;}); Button(L"Down",95,945,80,46,[this]{m_Control.up-=.5f;}); Button(L"Yaw -",180,945,80,47,[this]{m_Control.yaw-=20;}); Button(L"Yaw +",265,945,80,48,[this]{m_Control.yaw+=20;}); Button(L"Pitch -",350,945,70,49,[this]{m_Control.pitch-=20;}); Button(L"Pitch +",425,945,70,50,[this]{m_Control.pitch+=20;});
 Add(L"STATIC",L"Raster controls are disabled in RT. RT uses its own renderer.",0,10,985,485,35);
 for(auto& widget:m_Widgets) if(widget.rect.top>=130) { widget.rect.top+=100;widget.rect.bottom+=100; }
 Add(L"STATIC",L"Render resolution",0,10,129,140,20);
 m_Resolution=Add(L"COMBOBOX",L"",CBS_DROPDOWNLIST,155,125,335,160,22);
 for(const auto text:{L"1280 x 720",L"1920 x 1080",L"2560 x 1440",L"3840 x 2160",L"Custom"}) SendMessageW(m_Resolution,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(text));
 SendMessageW(m_Resolution,CB_SETCURSEL,1,0);
 Add(L"STATIC",L"W",0,10,162,25,20);m_WidthEdit=Add(L"EDIT",L"1920",WS_BORDER|ES_NUMBER,35,158,105,25,61);
 Add(L"STATIC",L"H",0,155,162,25,20);m_HeightEdit=Add(L"EDIT",L"1080",WS_BORDER|ES_NUMBER,180,158,105,25,62);
 Button(L"Apply",300,157,100,60,[this]{
  BOOL validWidth=FALSE,validHeight=FALSE;const UINT width=GetDlgItemInt(m_Panel,61,&validWidth,FALSE),height=GetDlgItemInt(m_Panel,62,&validHeight,FALSE);
  if(!validWidth||!validHeight||width<64||width>7680||height<64||height>4320) { SetWindowTextW(m_Status,L"Render size: width 64..7680, height 64..4320.");return; }
  m_Control.renderWidth=width;m_Control.renderHeight=height;m_Control.Changed();SendMessageW(m_Resolution,CB_SETCURSEL,4,0);
 });
 HWND aspect=Add(L"BUTTON",L"Keep aspect ratio (off = stretch)",BS_AUTOCHECKBOX,10,191,480,24,63);SendMessageW(aspect,BM_SETCHECK,BST_CHECKED,0);
 m_Bindings.push_back({63,aspect,[this,aspect]{m_Control.preserveAspect=SendMessageW(aspect,BM_GETCHECK,0,0)==BST_CHECKED;m_Control.Changed();},false,{}});
 Layout(); ShowWindow(m_Window,SW_SHOW);
 try {
  while(!m_Closing) {
   if(m_Start) {
    m_Start=false; m_Control.running=true; m_Control.Changed();
    Application runtime; ApplicationHost host; host.viewportParent=m_Viewport; host.controls=&m_Control; host.validateGpu=m_Smoke;
    host.viewportReady=[this](HWND viewport){m_RenderWindow=viewport;Layout();};
    host.update=[this](const EngineStatus& status){Update(status);};
        runtime.Run(host); m_RenderWindow=nullptr; m_Control.running=false; SetWindowTextW(m_Status,L"Engine stopped. Start to restart.");
    if(m_Smoke && !m_Closing) { ++m_SmokeCycle; m_LastSmoke=0; SendMessageW(m_Panel,WM_COMMAND,1,0); }
   }
   if(m_Closing) break;
   if(m_Start) continue;
   MSG message{}; if(GetMessageW(&message,nullptr,0,0)<=0) break; TranslateMessage(&message); DispatchMessageW(&message);
  }
 } catch(...) { DestroyWindow(m_Window); throw; }
 DestroyWindow(m_Window); return 0;
}
}










