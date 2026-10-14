#define NOMINMAX
#include "GamePackage.h"
#include "Engine/core/BackgroundMode.h"
#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>
#include <memory>
#include <stdexcept>

namespace {
struct Handle {HANDLE value=nullptr;~Handle(){if(value&&value!=INVALID_HANDLE_VALUE)CloseHandle(value);}};
bool cancelled=false;
LRESULT CALLBACK ProgressProc(HWND h,UINT message,WPARAM w,LPARAM l){if(message==WM_CLOSE){cancelled=true;ShowWindow(h,SW_HIDE);return 0;}return DefWindowProcW(h,message,w,l);}
struct ProgressWindow {
 HWND window=nullptr,label=nullptr;
 explicit ProgressWindow(bool visible){if(!visible)return;WNDCLASSW klass{};klass.lpfnWndProc=ProgressProc;klass.hInstance=GetModuleHandleW(nullptr);klass.lpszClassName=L"Engine999PackageLoading";klass.hCursor=LoadCursorW(nullptr,IDC_ARROW);klass.hbrBackground=HBRUSH(COLOR_WINDOW+1);RegisterClassW(&klass);window=CreateWindowW(klass.lpszClassName,L"Starting game",WS_OVERLAPPED|WS_CAPTION|WS_SYSMENU,CW_USEDEFAULT,CW_USEDEFAULT,460,125,nullptr,nullptr,klass.hInstance,nullptr);label=CreateWindowW(L"STATIC",L"Checking game files…",WS_CHILD|WS_VISIBLE,20,20,410,60,window,nullptr,klass.hInstance,nullptr);if(e999::BackgroundMode()){ShowWindow(window,SW_SHOWNOACTIVATE);e999::PlaceInBackground(window);}else ShowWindow(window,SW_SHOW);UpdateWindow(window);}
 ~ProgressWindow(){if(window)DestroyWindow(window);}
 bool Update(std::size_t done,std::size_t total,const std::string&){if(label){auto text=L"Preparing game: "+std::to_wstring(total?done*100/total:0)+L"%\nFirst launch extracts files; later launches reuse them.";SetWindowTextW(label,text.c_str());}MSG message;while(PeekMessageW(&message,nullptr,0,0,PM_REMOVE)){TranslateMessage(&message);DispatchMessageW(&message);}return !cancelled;}
};
}
int WINAPI wWinMain(HINSTANCE,HINSTANCE,PWSTR,int){
 bool test=false,verify=false,extract=false,smoke=false;std::filesystem::path logPath;
 try {
  int argc=0;auto arguments=CommandLineToArgvW(GetCommandLineW(),&argc);if(!arguments)throw std::runtime_error("Cannot read launch arguments.");for(int i=1;i<argc;++i){std::wstring arg=arguments[i];verify|=arg==L"--package-verify";extract|=arg==L"--package-extract-only";smoke|=arg==L"--package-smoke";}LocalFree(arguments);test=verify||extract||smoke;
  SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_SYSTEM32|LOAD_LIBRARY_SEARCH_APPLICATION_DIR);
  wchar_t executable[32768]{};if(!GetModuleFileNameW(nullptr,executable,32768))throw std::runtime_error("Cannot locate game executable.");ProgressWindow progress(!test);auto index=e999::package::Read(executable);if(verify)return 0;
  wchar_t temporary[32768]{};auto length=GetTempPathW(32768,temporary);if(!length||length>=32768)throw std::runtime_error("Cannot find the game extraction cache.");std::filesystem::path root=std::filesystem::path(temporary)/L"Engine999"/L"Games"/e999::package::Hex(index.hash);
  auto mutexName=L"Local\\Engine999Game-"+e999::package::Wide(e999::package::Hex(index.hash));Handle mutex;mutex.value=CreateMutexW(nullptr,FALSE,mutexName.c_str());if(!mutex.value)throw std::runtime_error("Cannot lock game cache.");DWORD locked;while((locked=WaitForSingleObject(mutex.value,50))==WAIT_TIMEOUT)if(!progress.Update(0,1,{}))return 2;if(locked!=WAIT_OBJECT_0&&locked!=WAIT_ABANDONED)throw std::runtime_error("Game cache lock failed.");
  struct Unlock {HANDLE handle;~Unlock(){if(handle)ReleaseMutex(handle);}} unlock{mutex.value};
  e999::package::Extract(index,root,[&](auto done,auto total,const auto& name){return progress.Update(done,total,name);});
  auto engine=root/L"Engine.exe",project=root/L"Project"/L"Game.e999project";
  if(!std::filesystem::is_regular_file(engine)||!std::filesystem::is_regular_file(project))throw std::runtime_error("Required engine/project file is missing.");if(extract)return 0;
  if(progress.window)ShowWindow(progress.window,SW_HIDE);
  // Keep the package mutex through launch only; the immutable cache can be used by other instances.
  logPath=root/L"Game.log";SECURITY_ATTRIBUTES security{sizeof(security),nullptr,TRUE};Handle log;log.value=CreateFileW(logPath.c_str(),GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr);
  if(log.value==INVALID_HANDLE_VALUE)throw std::runtime_error("Cannot open game log.");SetHandleInformation(log.value,HANDLE_FLAG_INHERIT,HANDLE_FLAG_INHERIT);
  STARTUPINFOW startup{};startup.cb=sizeof(startup);startup.dwFlags=STARTF_USESTDHANDLES;startup.hStdOutput=log.value;startup.hStdError=log.value;Handle input;input.value=CreateFileW(L"NUL",GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE,&security,OPEN_EXISTING,0,nullptr);startup.hStdInput=input.value;
  auto command=L"\""+engine.wstring()+L"\" --project \""+project.wstring()+L"\""+(smoke?L" --runtime-smoke":L"");PROCESS_INFORMATION process{};
  if(!CreateProcessW(engine.c_str(),command.data(),nullptr,nullptr,TRUE,CREATE_NO_WINDOW,nullptr,root.c_str(),&startup,&process))throw std::runtime_error("Cannot start the game engine.");Handle child;child.value=process.hProcess;CloseHandle(process.hThread);
  // Release before waiting so another launch is not blocked for the entire play session.
  ReleaseMutex(unlock.handle);unlock.handle=nullptr;
  WaitForSingleObject(child.value,INFINITE);DWORD result=1;GetExitCodeProcess(child.value,&result);
  if(result&&!test){auto message=L"The game stopped with an error.\nDetails: "+logPath.wstring();MessageBoxW(nullptr,message.c_str(),L"Game could not start",MB_OK|MB_ICONERROR);}return int(result);
 }catch(const std::exception& error){if(!test)MessageBoxW(nullptr,e999::package::Wide(error.what()).c_str(),L"Game package error",MB_OK|MB_ICONERROR);return 1;}
}
