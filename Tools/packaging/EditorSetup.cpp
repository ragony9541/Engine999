// Engine Studio installer / uninstaller. The editor kit is appended to this stub as an Engine999
// package (same format as exported games). Per-user install (no administrator rights):
// %LOCALAPPDATA%\Programs\Engine Studio by default, Start menu shortcut, .e999project association
// and an entry in Windows "Installed apps" whose uninstaller is this stub without the package.
//   EngineStudioSetup.exe [--silent] [--dir <folder>] [--no-register]
//   Uninstall.exe --uninstall [--silent] [--no-register]
// Only files listed in the install manifest are ever removed; other files in the folder stay.
#define NOMINMAX
#include "GamePackage.h"
#include "Engine/core/BuildVersion.h"
#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <objbase.h>
#include <fstream>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
constexpr wchar_t ProductName[]=L"Engine Studio";
constexpr wchar_t UninstallKey[]=L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\Engine999Studio";
constexpr wchar_t Manifest[]=L"EngineStudio.install";
void Need(bool ok,const char* message){if(!ok)throw std::runtime_error(message);}
std::filesystem::path Known(REFKNOWNFOLDERID id){PWSTR path=nullptr;Need(SUCCEEDED(SHGetKnownFolderPath(id,0,nullptr,&path)),"Cannot find a user folder.");std::filesystem::path result=path;CoTaskMemFree(path);return result;}
std::filesystem::path Shortcut(){return Known(FOLDERID_Programs)/L"Engine Studio.lnk";}
void SetString(HKEY key,const wchar_t* name,const std::wstring& value){RegSetValueExW(key,name,0,REG_SZ,reinterpret_cast<const BYTE*>(value.c_str()),DWORD((value.size()+1)*sizeof(wchar_t)));}
void SetDword(HKEY key,const wchar_t* name,DWORD value){RegSetValueExW(key,name,0,REG_DWORD,reinterpret_cast<const BYTE*>(&value),sizeof(value));}
std::wstring ReadString(HKEY root,const std::wstring& path,const wchar_t* name){wchar_t buffer[32768]{};DWORD bytes=sizeof(buffer);if(RegGetValueW(root,path.c_str(),name,RRF_RT_REG_SZ,nullptr,buffer,&bytes)!=ERROR_SUCCESS)return {};return buffer;}
void CreateShortcut(const std::filesystem::path& target,const std::filesystem::path& link){
 IShellLinkW* shell=nullptr;Need(SUCCEEDED(CoCreateInstance(CLSID_ShellLink,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&shell))),"Cannot create the Start menu shortcut.");
 shell->SetPath(target.c_str());shell->SetWorkingDirectory(target.parent_path().c_str());shell->SetDescription(ProductName);IPersistFile* file=nullptr;
 const bool saved=SUCCEEDED(shell->QueryInterface(IID_PPV_ARGS(&file)))&&SUCCEEDED(file->Save(link.c_str(),TRUE));if(file)file->Release();shell->Release();Need(saved,"Cannot save the Start menu shortcut.");}
void Register(const std::filesystem::path& dir,std::uint64_t bytes){
 HKEY key=nullptr;Need(RegCreateKeyExW(HKEY_CURRENT_USER,UninstallKey,0,nullptr,0,KEY_WRITE,nullptr,&key,nullptr)==ERROR_SUCCESS,"Cannot register the uninstaller.");
 const auto editor=(dir/L"Editor.exe").wstring();SetString(key,L"DisplayName",ProductName);SetString(key,L"DisplayVersion",e999::package::Wide(e999::BuildVersion));SetString(key,L"Publisher",L"Engine999");
 SetString(key,L"InstallLocation",dir.wstring());SetString(key,L"DisplayIcon",editor);SetString(key,L"UninstallString",L"\""+(dir/L"Uninstall.exe").wstring()+L"\" --uninstall");
 SetDword(key,L"NoModify",1);SetDword(key,L"NoRepair",1);SetDword(key,L"EstimatedSize",DWORD(bytes/1024));RegCloseKey(key);
 // Double-clicking a project opens it in the editor.
 HKEY type=nullptr;if(RegCreateKeyExW(HKEY_CURRENT_USER,L"Software\\Classes\\.e999project",0,nullptr,0,KEY_WRITE,nullptr,&type,nullptr)==ERROR_SUCCESS){SetString(type,nullptr,L"Engine999.Project");RegCloseKey(type);}
 HKEY command=nullptr;if(RegCreateKeyExW(HKEY_CURRENT_USER,L"Software\\Classes\\Engine999.Project\\shell\\open\\command",0,nullptr,0,KEY_WRITE,nullptr,&command,nullptr)==ERROR_SUCCESS){SetString(command,nullptr,L"\""+editor+L"\" \"%1\"");RegCloseKey(command);}
 HKEY icon=nullptr;if(RegCreateKeyExW(HKEY_CURRENT_USER,L"Software\\Classes\\Engine999.Project\\DefaultIcon",0,nullptr,0,KEY_WRITE,nullptr,&icon,nullptr)==ERROR_SUCCESS){SetString(icon,nullptr,editor+L",0");RegCloseKey(icon);}
 CreateShortcut(dir/L"Editor.exe",Shortcut());SHChangeNotify(SHCNE_ASSOCCHANGED,SHCNF_IDLIST,nullptr,nullptr);}
// Remove registration only when it points at this installation.
void Unregister(const std::filesystem::path& dir){
 const auto location=ReadString(HKEY_CURRENT_USER,UninstallKey,L"InstallLocation");if(location.empty()||_wcsicmp(location.c_str(),dir.wstring().c_str())!=0)return;
 RegDeleteTreeW(HKEY_CURRENT_USER,UninstallKey);
 const auto command=ReadString(HKEY_CURRENT_USER,L"Software\\Classes\\Engine999.Project\\shell\\open\\command",nullptr);
 if(command.find((dir/L"Editor.exe").wstring())!=std::wstring::npos){RegDeleteTreeW(HKEY_CURRENT_USER,L"Software\\Classes\\Engine999.Project");RegDeleteTreeW(HKEY_CURRENT_USER,L"Software\\Classes\\.e999project");}
 std::error_code ignored;std::filesystem::remove(Shortcut(),ignored);SHChangeNotify(SHCNE_ASSOCCHANGED,SHCNF_IDLIST,nullptr,nullptr);}
// Manifest: first line "Engine Studio <version>", then one UTF-8 package name per line.
// Extended-length name: installed Ruby library paths can exceed MAX_PATH.
std::wstring Extended(const std::filesystem::path& p){auto text=std::filesystem::absolute(p).lexically_normal().make_preferred().wstring();return text.rfind(L"\\\\?\\",0)==0?text:L"\\\\?\\"+text;}
std::vector<std::wstring> ReadManifest(const std::filesystem::path& dir){std::vector<std::wstring> names;std::ifstream in(dir/Manifest,std::ios::binary);std::string line;std::getline(in,line);while(std::getline(in,line)){if(!line.empty()&&line.back()=='\r')line.pop_back();if(!line.empty()&&e999::package::SafeName(line))names.push_back(e999::package::Wide(line));}return names;}
// Deletes the files of a previous install (manifest entries only) and the folders they leave empty.
void RemoveInstalled(const std::filesystem::path& dir,bool keepSelf){
 std::set<std::filesystem::path> folders;for(auto& name:ReadManifest(dir)){const auto path=(dir/name).lexically_normal();auto relative=path.lexically_relative(dir);if(relative.empty()||*relative.begin()==L"..")continue;if(keepSelf&&path.filename()==L"Uninstall.exe")continue;DeleteFileW(Extended(path).c_str());for(auto parent=path.parent_path();parent!=dir&&parent.wstring().size()>dir.wstring().size();parent=parent.parent_path())folders.insert(parent);}
 for(auto it=folders.rbegin();it!=folders.rend();++it)RemoveDirectoryW(Extended(*it).c_str()); // fails (kept) while the folder holds user files
 std::error_code ignored;std::filesystem::remove(dir/Manifest,ignored);}
std::filesystem::path PickFolder(const std::filesystem::path& initial){
 IFileOpenDialog* dialog=nullptr;if(FAILED(CoCreateInstance(CLSID_FileOpenDialog,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&dialog))))return {};
 DWORD options=0;dialog->GetOptions(&options);dialog->SetOptions(options|FOS_PICKFOLDERS|FOS_FORCEFILESYSTEM);dialog->SetTitle(L"Install Engine Studio to");
 IShellItem* start=nullptr;if(SUCCEEDED(SHCreateItemFromParsingName(initial.parent_path().c_str(),nullptr,IID_PPV_ARGS(&start)))){dialog->SetFolder(start);start->Release();}
 std::filesystem::path result;if(SUCCEEDED(dialog->Show(nullptr))){IShellItem* item=nullptr;if(SUCCEEDED(dialog->GetResult(&item))){PWSTR path=nullptr;if(SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH,&path))){result=std::filesystem::path(path)/L"Engine Studio";CoTaskMemFree(path);}item->Release();}}
 dialog->Release();return result;}
}
int WINAPI wWinMain(HINSTANCE,HINSTANCE,PWSTR,int){
 bool silent=false,uninstall=false,registerShell=true;std::filesystem::path dir;
 try{
  Need(SUCCEEDED(CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED)),"COM initialization failed.");
  int argc=0;auto arguments=CommandLineToArgvW(GetCommandLineW(),&argc);Need(arguments!=nullptr,"Cannot read arguments.");
  for(int i=1;i<argc;++i){std::wstring arg=arguments[i];if(arg==L"--silent")silent=true;else if(arg==L"--uninstall")uninstall=true;else if(arg==L"--no-register")registerShell=false;else if(arg==L"--dir"&&i+1<argc)dir=arguments[++i];}
  LocalFree(arguments);
  wchar_t executable[32768]{};Need(GetModuleFileNameW(nullptr,executable,32768)>0,"Cannot locate the setup program.");const std::filesystem::path self=executable;
  if(uninstall){
   dir=self.parent_path();Need(std::filesystem::is_regular_file(dir/Manifest),"This folder has no Engine Studio installation.");
   if(!silent&&MessageBoxW(nullptr,(L"Remove Engine Studio from\n"+dir.wstring()+L"?\n\nYour projects are not touched.").c_str(),ProductName,MB_OKCANCEL|MB_ICONQUESTION)!=IDOK)return 1;
   if(registerShell)Unregister(dir);RemoveInstalled(dir,true);
   // The running uninstaller removes itself (and the folder if it is empty) after exiting.
   auto command=L"cmd.exe /c ping -n 3 127.0.0.1 >nul & del /f /q \""+self.wstring()+L"\" & rmdir \""+dir.wstring()+L"\"";STARTUPINFOW startup{};startup.cb=sizeof(startup);PROCESS_INFORMATION process{};
   if(CreateProcessW(nullptr,command.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW,nullptr,nullptr,&startup,&process)){CloseHandle(process.hThread);CloseHandle(process.hProcess);}
   if(!silent)MessageBoxW(nullptr,L"Engine Studio was removed.",ProductName,MB_OK|MB_ICONINFORMATION);return 0;}
  const auto index=e999::package::Read(self);
  if(dir.empty())dir=Known(FOLDERID_LocalAppData)/L"Programs"/L"Engine Studio";
  if(!silent){const auto answer=MessageBoxW(nullptr,(std::wstring(L"Install Engine Studio ")+e999::package::Wide(e999::BuildVersion)+L" to\n"+dir.wstring()+L"?\n\nYes: install here   No: choose another folder").c_str(),ProductName,MB_YESNOCANCEL|MB_ICONQUESTION);
   if(answer==IDCANCEL)return 1;if(answer==IDNO){dir=PickFolder(dir);if(dir.empty())return 1;}}
  dir=std::filesystem::absolute(dir).lexically_normal();std::filesystem::create_directories(dir);
  if(std::filesystem::is_regular_file(dir/Manifest))RemoveInstalled(dir,false);
  else{std::error_code ignored;Need(std::filesystem::is_empty(dir,ignored)||!std::filesystem::exists(dir/L"Editor.exe"),"The folder already contains an Engine Studio copy that was not installed by setup; choose another folder.");}
  e999::package::Extract(index,dir);std::uint64_t bytes=0;for(auto& entry:index.entries)bytes+=entry.size;
  // Uninstaller: this stub without the appended package.
  {std::ifstream in(self,std::ios::binary);std::vector<char> stub(std::size_t(index.start));in.read(stub.data(),std::streamsize(stub.size()));Need(bool(in),"Cannot write the uninstaller.");std::ofstream out(dir/L"Uninstall.exe",std::ios::binary|std::ios::trunc);out.write(stub.data(),std::streamsize(stub.size()));Need(bool(out),"Cannot write the uninstaller.");}
  {std::ofstream out(dir/Manifest,std::ios::binary|std::ios::trunc);out<<"Engine Studio "<<e999::BuildVersion<<"\n";for(auto& entry:index.entries)out<<entry.name<<"\n";out<<"Uninstall.exe\n";Need(bool(out),"Cannot write the install manifest.");}
  if(registerShell)Register(dir,bytes);
  if(!silent&&MessageBoxW(nullptr,L"Engine Studio is installed. Start it now?",ProductName,MB_YESNO|MB_ICONINFORMATION)==IDYES)ShellExecuteW(nullptr,L"open",(dir/L"Editor.exe").c_str(),nullptr,dir.c_str(),SW_SHOWNORMAL);
  return 0;
 }catch(const std::exception& error){
  // Silent runs (and support) read the reason from %TEMP%\EngineStudioSetup.log.
  {wchar_t temp[MAX_PATH]{};GetTempPathW(MAX_PATH,temp);std::ofstream log(std::filesystem::path(temp)/L"EngineStudioSetup.log",std::ios::app);log<<error.what()<<"\n";}
  if(!silent)MessageBoxA(nullptr,error.what(),"Engine Studio setup",MB_OK|MB_ICONERROR);return 2;}
}
