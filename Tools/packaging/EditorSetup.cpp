// NightNine (Engine999 editor) installer / uninstaller. The editor kit is appended to this stub as an Engine999
// package (same format as exported games). Default: Program Files\NightNine for all users
// (administrator permission requested through UAC); another folder installs per user. A registered
// installation is found and updated in place (unchanged files are skipped, removed files deleted).
// Start menu shortcut, .e999project association and an "Installed apps" entry (publisher Ragony)
// whose uninstaller is this stub without the package.
//   NightNineSetup.exe [--silent] [--dir <folder>] [--no-register] [--migrate-from <beta folder>]
// The beta was called "Engine Studio" (Engine999Studio registration, EngineStudio.install): after a
// NightNine install it is removed (its manifest files, registration and shortcut), projects untouched.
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
constexpr wchar_t ProductName[]=L"NightNine";
constexpr wchar_t UninstallKey[]=L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\NightNine";
constexpr wchar_t Manifest[]=L"NightNine.install";
// Beta (Engine Studio) installation, replaced by NightNine.
constexpr wchar_t LegacyKey[]=L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\Engine999Studio";
constexpr wchar_t LegacyManifest[]=L"EngineStudio.install";
void Need(bool ok,const char* message){if(!ok)throw std::runtime_error(message);}
std::filesystem::path Known(REFKNOWNFOLDERID id){PWSTR path=nullptr;Need(SUCCEEDED(SHGetKnownFolderPath(id,0,nullptr,&path)),"Cannot find a user folder.");std::filesystem::path result=path;CoTaskMemFree(path);return result;}
// Program Files installs are machine-wide (HKLM, all users' Start menu); other folders per user.
constexpr wchar_t Publisher[]=L"Ragony";
bool Machine(const std::filesystem::path& dir){const auto root=Known(FOLDERID_ProgramFiles).wstring();const auto text=std::filesystem::absolute(dir).lexically_normal().wstring();return text.size()>=root.size()&&_wcsnicmp(text.c_str(),root.c_str(),root.size())==0;}
HKEY Root(bool machine){return machine?HKEY_LOCAL_MACHINE:HKEY_CURRENT_USER;}
std::filesystem::path Shortcut(bool machine,const wchar_t* name=L"NightNine.lnk"){return Known(machine?FOLDERID_CommonPrograms:FOLDERID_Programs)/name;}
bool Elevated(){HANDLE token=nullptr;TOKEN_ELEVATION elevation{};DWORD size=0;const bool ok=OpenProcessToken(GetCurrentProcess(),TOKEN_QUERY,&token)&&GetTokenInformation(token,TokenElevation,&elevation,sizeof(elevation),&size);if(token)CloseHandle(token);return ok&&elevation.TokenIsElevated;}
void SetString(HKEY key,const wchar_t* name,const std::wstring& value){RegSetValueExW(key,name,0,REG_SZ,reinterpret_cast<const BYTE*>(value.c_str()),DWORD((value.size()+1)*sizeof(wchar_t)));}
void SetDword(HKEY key,const wchar_t* name,DWORD value){RegSetValueExW(key,name,0,REG_DWORD,reinterpret_cast<const BYTE*>(&value),sizeof(value));}
std::wstring ReadString(HKEY root,const std::wstring& path,const wchar_t* name){wchar_t buffer[32768]{};DWORD bytes=sizeof(buffer);if(RegGetValueW(root,path.c_str(),name,RRF_RT_REG_SZ,nullptr,buffer,&bytes)!=ERROR_SUCCESS)return {};return buffer;}
void CreateShortcut(const std::filesystem::path& target,const std::filesystem::path& link){
 IShellLinkW* shell=nullptr;Need(SUCCEEDED(CoCreateInstance(CLSID_ShellLink,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&shell))),"Cannot create the Start menu shortcut.");
 shell->SetPath(target.c_str());shell->SetWorkingDirectory(target.parent_path().c_str());shell->SetDescription(ProductName);IPersistFile* file=nullptr;
 const bool saved=SUCCEEDED(shell->QueryInterface(IID_PPV_ARGS(&file)))&&SUCCEEDED(file->Save(link.c_str(),TRUE));if(file)file->Release();shell->Release();Need(saved,"Cannot save the Start menu shortcut.");}
void Register(const std::filesystem::path& dir,std::uint64_t bytes){
 const bool machine=Machine(dir);const HKEY root=Root(machine);const std::wstring classes=machine?L"Software\\Classes\\":L"Software\\Classes\\";
 HKEY key=nullptr;Need(RegCreateKeyExW(root,UninstallKey,0,nullptr,0,KEY_WRITE,nullptr,&key,nullptr)==ERROR_SUCCESS,"Cannot register the uninstaller.");
 const auto editor=(dir/L"Editor.exe").wstring();SetString(key,L"DisplayName",ProductName);SetString(key,L"DisplayVersion",e999::package::Wide(e999::BuildVersion));SetString(key,L"Publisher",Publisher);
 SetString(key,L"InstallLocation",dir.wstring());SetString(key,L"DisplayIcon",editor);SetString(key,L"UninstallString",L"\""+(dir/L"Uninstall.exe").wstring()+L"\" --uninstall");
 SetDword(key,L"NoModify",1);SetDword(key,L"NoRepair",1);SetDword(key,L"EstimatedSize",DWORD(bytes/1024));RegCloseKey(key);
 // Double-clicking a project opens it in the editor.
 HKEY type=nullptr;if(RegCreateKeyExW(root,(classes+L".e999project").c_str(),0,nullptr,0,KEY_WRITE,nullptr,&type,nullptr)==ERROR_SUCCESS){SetString(type,nullptr,L"Engine999.Project");RegCloseKey(type);}
 HKEY command=nullptr;if(RegCreateKeyExW(root,(classes+L"Engine999.Project\\shell\\open\\command").c_str(),0,nullptr,0,KEY_WRITE,nullptr,&command,nullptr)==ERROR_SUCCESS){SetString(command,nullptr,L"\""+editor+L"\" \"%1\"");RegCloseKey(command);}
 HKEY icon=nullptr;if(RegCreateKeyExW(root,(classes+L"Engine999.Project\\DefaultIcon").c_str(),0,nullptr,0,KEY_WRITE,nullptr,&icon,nullptr)==ERROR_SUCCESS){SetString(icon,nullptr,editor+L",0");RegCloseKey(icon);}
 CreateShortcut(dir/L"Editor.exe",Shortcut(machine));SHChangeNotify(SHCNE_ASSOCCHANGED,SHCNF_IDLIST,nullptr,nullptr);}
// Remove registration only when it points at this installation.
void Unregister(const std::filesystem::path& dir){
 const bool machine=Machine(dir);const HKEY root=Root(machine);
 const auto location=ReadString(root,UninstallKey,L"InstallLocation");if(location.empty()||_wcsicmp(location.c_str(),dir.wstring().c_str())!=0)return;
 RegDeleteTreeW(root,UninstallKey);
 const auto command=ReadString(root,L"Software\\Classes\\Engine999.Project\\shell\\open\\command",nullptr);
 if(command.find((dir/L"Editor.exe").wstring())!=std::wstring::npos){RegDeleteTreeW(root,L"Software\\Classes\\Engine999.Project");RegDeleteTreeW(root,L"Software\\Classes\\.e999project");}
 std::error_code ignored;std::filesystem::remove(Shortcut(machine),ignored);SHChangeNotify(SHCNE_ASSOCCHANGED,SHCNF_IDLIST,nullptr,nullptr);}
// An earlier installation registered for the machine or this user (update target), or empty.
std::filesystem::path Installed(){for(HKEY root:{HKEY_LOCAL_MACHINE,HKEY_CURRENT_USER}){const auto location=ReadString(root,UninstallKey,L"InstallLocation");if(!location.empty()&&std::filesystem::is_regular_file(std::filesystem::path(location)/Manifest))return location;}return {};}
std::wstring InstalledVersion(const std::filesystem::path& dir){std::ifstream in(dir/Manifest,std::ios::binary);std::string line;std::getline(in,line);if(!line.empty()&&line.back()=='\r')line.pop_back();const std::string prefix="NightNine ";return line.rfind(prefix,0)==0?e999::package::Wide(line.substr(prefix.size())):L"?";}
// Re-runs this program elevated (UAC) for Program Files; returns its exit code.
DWORD RunElevated(const std::filesystem::path& self,const std::wstring& arguments){
 SHELLEXECUTEINFOW info{};info.cbSize=sizeof(info);info.fMask=SEE_MASK_NOCLOSEPROCESS;info.lpVerb=L"runas";info.lpFile=self.c_str();info.lpParameters=arguments.c_str();info.nShow=SW_SHOWNORMAL;
 Need(ShellExecuteExW(&info)&&info.hProcess,"Administrator permission is required to install into Program Files.");WaitForSingleObject(info.hProcess,INFINITE);DWORD code=1;GetExitCodeProcess(info.hProcess,&code);CloseHandle(info.hProcess);return code;}
// Manifest: first line "NightNine <version>", then one UTF-8 package name per line.
// Extended-length name: installed Ruby library paths can exceed MAX_PATH.
std::wstring Extended(const std::filesystem::path& p){auto text=std::filesystem::absolute(p).lexically_normal().make_preferred().wstring();return text.rfind(L"\\\\?\\",0)==0?text:L"\\\\?\\"+text;}
std::vector<std::wstring> ReadManifest(const std::filesystem::path& dir,const wchar_t* manifest=Manifest){std::vector<std::wstring> names;std::ifstream in(dir/manifest,std::ios::binary);std::string line;std::getline(in,line);while(std::getline(in,line)){if(!line.empty()&&line.back()=='\r')line.pop_back();if(!line.empty()&&e999::package::SafeName(line))names.push_back(e999::package::Wide(line));}return names;}
// Deletes the files of a previous install (manifest entries only) and the folders they leave empty.
// keep: package names that stay (an update leaves them for Extract, which skips unchanged files).
void RemoveInstalled(const std::filesystem::path& dir,bool keepSelf,const std::set<std::wstring>& keep={},const wchar_t* manifest=Manifest){
 std::set<std::filesystem::path> folders;for(auto& name:ReadManifest(dir,manifest)){if(keep.count(name))continue;const auto path=(dir/name).lexically_normal();auto relative=path.lexically_relative(dir);if(relative.empty()||*relative.begin()==L"..")continue;if(keepSelf&&path.filename()==L"Uninstall.exe")continue;DeleteFileW(Extended(path).c_str());for(auto parent=path.parent_path();parent!=dir&&parent.wstring().size()>dir.wstring().size();parent=parent.parent_path())folders.insert(parent);}
 for(auto it=folders.rbegin();it!=folders.rend();++it)RemoveDirectoryW(Extended(*it).c_str()); // fails (kept) while the folder holds user files
 if(keep.empty()){std::error_code ignored;std::filesystem::remove(dir/manifest,ignored);}}
// Removes the beta "Engine Studio" install at dir (never the NightNine folder itself): manifest files,
// its folders when empty, and - with registration - its uninstall entry and Start menu shortcut.
void RemoveLegacy(const std::filesystem::path& dir,const std::filesystem::path& current,bool registration){
 if(dir.empty()||!std::filesystem::is_regular_file(dir/LegacyManifest))return;
 if(_wcsicmp(std::filesystem::absolute(dir).lexically_normal().wstring().c_str(),std::filesystem::absolute(current).lexically_normal().wstring().c_str())==0)return;
 RemoveInstalled(dir,false,{},LegacyManifest);RemoveDirectoryW(Extended(dir).c_str());
 if(!registration)return;
 for(HKEY root:{HKEY_LOCAL_MACHINE,HKEY_CURRENT_USER}){const auto location=ReadString(root,LegacyKey,L"InstallLocation");if(!location.empty()&&_wcsicmp(location.c_str(),dir.wstring().c_str())==0)RegDeleteTreeW(root,LegacyKey);}
 std::error_code ignored;for(bool machine:{true,false})std::filesystem::remove(Shortcut(machine,L"Engine Studio.lnk"),ignored);}
std::filesystem::path LegacyInstalled(){for(HKEY root:{HKEY_LOCAL_MACHINE,HKEY_CURRENT_USER}){const auto location=ReadString(root,LegacyKey,L"InstallLocation");if(!location.empty()&&std::filesystem::is_regular_file(std::filesystem::path(location)/LegacyManifest))return location;}return {};}
std::filesystem::path PickFolder(const std::filesystem::path& initial){
 IFileOpenDialog* dialog=nullptr;if(FAILED(CoCreateInstance(CLSID_FileOpenDialog,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&dialog))))return {};
 DWORD options=0;dialog->GetOptions(&options);dialog->SetOptions(options|FOS_PICKFOLDERS|FOS_FORCEFILESYSTEM);dialog->SetTitle(L"Install NightNine to");
 IShellItem* start=nullptr;if(SUCCEEDED(SHCreateItemFromParsingName(initial.parent_path().c_str(),nullptr,IID_PPV_ARGS(&start)))){dialog->SetFolder(start);start->Release();}
 std::filesystem::path result;if(SUCCEEDED(dialog->Show(nullptr))){IShellItem* item=nullptr;if(SUCCEEDED(dialog->GetResult(&item))){PWSTR path=nullptr;if(SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH,&path))){result=std::filesystem::path(path)/L"NightNine";CoTaskMemFree(path);}item->Release();}}
 dialog->Release();return result;}
}
int WINAPI wWinMain(HINSTANCE,HINSTANCE,PWSTR,int){
 bool silent=false,uninstall=false,registerShell=true,elevated=false;std::filesystem::path dir,migrate;
 try{
  Need(SUCCEEDED(CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED)),"COM initialization failed.");
  int argc=0;auto arguments=CommandLineToArgvW(GetCommandLineW(),&argc);Need(arguments!=nullptr,"Cannot read arguments.");
  for(int i=1;i<argc;++i){std::wstring arg=arguments[i];if(arg==L"--silent")silent=true;else if(arg==L"--uninstall")uninstall=true;else if(arg==L"--no-register")registerShell=false;else if(arg==L"--elevated")elevated=true;else if(arg==L"--dir"&&i+1<argc)dir=arguments[++i];else if(arg==L"--migrate-from"&&i+1<argc)migrate=arguments[++i];}
  LocalFree(arguments);
  wchar_t executable[32768]{};Need(GetModuleFileNameW(nullptr,executable,32768)>0,"Cannot locate the setup program.");const std::filesystem::path self=executable;
  auto relaunch=[&](const std::filesystem::path& target){std::wstring args=uninstall?L"--uninstall":L"";if(silent)args+=L" --silent";if(!registerShell)args+=L" --no-register";if(!uninstall)args+=L" --dir \""+target.wstring()+L"\"";if(!migrate.empty())args+=L" --migrate-from \""+migrate.wstring()+L"\"";return RunElevated(self,args+L" --elevated");};
  if(uninstall){
   dir=self.parent_path();Need(std::filesystem::is_regular_file(dir/Manifest),"This folder has no NightNine installation.");
   if(Machine(dir)&&!Elevated()&&!elevated)return int(relaunch(dir));
   if(!silent&&MessageBoxW(nullptr,(L"Remove NightNine from\n"+dir.wstring()+L"?\n\nYour projects are not touched.").c_str(),ProductName,MB_OKCANCEL|MB_ICONQUESTION)!=IDOK)return 1;
   if(registerShell)Unregister(dir);RemoveInstalled(dir,true);
   // The running uninstaller removes itself (and the folder if it is empty) after exiting.
   auto command=L"cmd.exe /c ping -n 3 127.0.0.1 >nul & del /f /q \""+self.wstring()+L"\" & rmdir \""+dir.wstring()+L"\"";STARTUPINFOW startup{};startup.cb=sizeof(startup);PROCESS_INFORMATION process{};
   if(CreateProcessW(nullptr,command.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW,nullptr,nullptr,&startup,&process)){CloseHandle(process.hThread);CloseHandle(process.hProcess);}
   if(!silent)MessageBoxW(nullptr,L"NightNine was removed.",ProductName,MB_OK|MB_ICONINFORMATION);return 0;}
  const auto index=e999::package::Read(self);
  // An existing installation is updated in place; otherwise Program Files\NightNine by default.
  const auto previous=Installed();const bool update=dir.empty()&&!previous.empty();
  if(dir.empty())dir=update?previous:Known(FOLDERID_ProgramFiles)/L"NightNine";
  // The beta found through its registration (or --migrate-from) is removed after this install.
  if(migrate.empty()&&registerShell)migrate=LegacyInstalled();
  const auto version=e999::package::Wide(e999::BuildVersion);
  if(!silent&&!elevated){
   if(update){if(MessageBoxW(nullptr,(L"Update NightNine "+InstalledVersion(dir)+L" to "+version+L" in\n"+dir.wstring()+L"?\n\nYour projects are not touched.").c_str(),ProductName,MB_OKCANCEL|MB_ICONQUESTION)!=IDOK)return 1;}
   else{const auto answer=MessageBoxW(nullptr,(L"Install NightNine "+version+L" to\n"+dir.wstring()+(migrate.empty()?std::wstring{}:L"\n\nThe Engine Studio beta in "+migrate.wstring()+L" will be removed.")+L"?\n\nYes: install here   No: choose another folder").c_str(),ProductName,MB_YESNOCANCEL|MB_ICONQUESTION);
    if(answer==IDCANCEL)return 1;if(answer==IDNO){dir=PickFolder(dir);if(dir.empty())return 1;}}}
  if(Machine(dir)&&!Elevated()&&!elevated)return int(relaunch(dir));
  dir=std::filesystem::absolute(dir).lexically_normal();std::filesystem::create_directories(dir);
  if(std::filesystem::is_regular_file(dir/Manifest)){std::set<std::wstring> keep;for(auto& entry:index.entries)keep.insert(e999::package::Wide(entry.name));keep.insert(L"Uninstall.exe");RemoveInstalled(dir,false,keep);}
  else{std::error_code ignored;Need(std::filesystem::is_empty(dir,ignored)||!std::filesystem::exists(dir/L"Editor.exe"),"The folder already contains an editor copy that was not installed by setup; choose another folder.");}
  e999::package::Extract(index,dir);std::uint64_t bytes=0;for(auto& entry:index.entries)bytes+=entry.size;
  // Uninstaller: this stub without the appended package.
  {std::ifstream in(self,std::ios::binary);std::vector<char> stub(std::size_t(index.start));in.read(stub.data(),std::streamsize(stub.size()));Need(bool(in),"Cannot write the uninstaller.");std::ofstream out(dir/L"Uninstall.exe",std::ios::binary|std::ios::trunc);out.write(stub.data(),std::streamsize(stub.size()));Need(bool(out),"Cannot write the uninstaller.");}
  {std::ofstream out(dir/Manifest,std::ios::binary|std::ios::trunc);out<<"NightNine "<<e999::BuildVersion<<"\n";for(auto& entry:index.entries)out<<entry.name<<"\n";out<<"Uninstall.exe\n";Need(bool(out),"Cannot write the install manifest.");}
  if(registerShell)Register(dir,bytes);
  RemoveLegacy(migrate,dir,registerShell);
  if(!silent&&MessageBoxW(nullptr,(std::wstring(update?L"NightNine was updated to ":L"NightNine ")+version+(update?L". Start it now?":L" is installed. Start it now?")).c_str(),ProductName,MB_YESNO|MB_ICONINFORMATION)==IDYES)ShellExecuteW(nullptr,L"open",(dir/L"Editor.exe").c_str(),nullptr,dir.c_str(),SW_SHOWNORMAL);
  return 0;
 }catch(const std::exception& error){
  // Silent runs (and support) read the reason from %TEMP%\NightNineSetup.log.
  {wchar_t temp[MAX_PATH]{};GetTempPathW(MAX_PATH,temp);std::ofstream log(std::filesystem::path(temp)/L"NightNineSetup.log",std::ios::app);log<<error.what()<<"\n";}
  if(!silent)MessageBoxA(nullptr,error.what(),"NightNine setup",MB_OK|MB_ICONERROR);return 2;}
}
