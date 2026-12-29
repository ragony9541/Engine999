// Engine999 editor installer / uninstaller. The editor kit is appended to this stub as an Engine999
// package (same format as exported games). Default: Program Files\Engine999 for all users
// (administrator permission requested through UAC); another folder installs per user. A registered
// installation is found and updated in place (unchanged files are skipped, removed files deleted).
// Start menu shortcut, .e999project association and an "Installed apps" entry (publisher Ragony)
// whose uninstaller is this stub without the package.
//   Engine999Setup.exe [--silent] [--dir <folder>] [--no-register] [--migrate-from <old install folder>]
// Older names: the "Engine Studio" beta and NightNine (Legacies below). After an Engine999 install their
// installation is removed (manifest files, registration and shortcut), projects untouched.
//   Uninstall.exe --uninstall [--silent] [--no-register]
// Only files listed in the install manifest are ever removed; other files in the folder stay.
// Interactive installs use a wizard window (welcome, folder, progress, finish; Korean when the Windows
// display language is Korean, otherwise English). A Program Files install re-runs elevated, and the
// elevated process shows the same window from the progress page.
#pragma comment(linker,"\"/manifestdependency:type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'\"")
#define NOMINMAX
#include "GamePackage.h"
#include "Engine/core/BuildVersion.h"
#include "License.h"
#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <objbase.h>
#include <commctrl.h>
#include <algorithm>
#include <atomic>
#include <fstream>
#include <thread>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
constexpr wchar_t ProductName[]=L"Engine999";
constexpr wchar_t UninstallKey[]=L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\Engine999";
constexpr wchar_t Manifest[]=L"Engine999.install";
// Installations under the product's earlier names, replaced by Engine999.
struct LegacyInstall{const wchar_t* key;const wchar_t* manifest;const wchar_t* shortcut;};
constexpr LegacyInstall Legacies[]={{L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\Engine999Studio",L"EngineStudio.install",L"Engine Studio.lnk"},{L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\NightNine",L"NightNine.install",L"NightNine.lnk"}};
void Need(bool ok,const char* message){if(!ok)throw std::runtime_error(message);}
std::filesystem::path Known(REFKNOWNFOLDERID id){PWSTR path=nullptr;Need(SUCCEEDED(SHGetKnownFolderPath(id,0,nullptr,&path)),"Cannot find a user folder.");std::filesystem::path result=path;CoTaskMemFree(path);return result;}
// Program Files installs are machine-wide (HKLM, all users' Start menu); other folders per user.
constexpr wchar_t Publisher[]=L"Ragony";
bool Machine(const std::filesystem::path& dir){const auto root=Known(FOLDERID_ProgramFiles).wstring();const auto text=std::filesystem::absolute(dir).lexically_normal().wstring();return text.size()>=root.size()&&_wcsnicmp(text.c_str(),root.c_str(),root.size())==0;}
HKEY Root(bool machine){return machine?HKEY_LOCAL_MACHINE:HKEY_CURRENT_USER;}
std::filesystem::path Shortcut(bool machine,const wchar_t* name=L"Engine999.lnk"){return Known(machine?FOLDERID_CommonPrograms:FOLDERID_Programs)/name;}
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
std::wstring InstalledVersion(const std::filesystem::path& dir){std::ifstream in(dir/Manifest,std::ios::binary);std::string line;std::getline(in,line);if(!line.empty()&&line.back()=='\r')line.pop_back();const std::string prefix="Engine999 ";return line.rfind(prefix,0)==0?e999::package::Wide(line.substr(prefix.size())):L"?";}
// Re-runs this program elevated (UAC) for Program Files; returns its exit code.
DWORD RunElevated(const std::filesystem::path& self,const std::wstring& arguments){
 SHELLEXECUTEINFOW info{};info.cbSize=sizeof(info);info.fMask=SEE_MASK_NOCLOSEPROCESS;info.lpVerb=L"runas";info.lpFile=self.c_str();info.lpParameters=arguments.c_str();info.nShow=SW_SHOWNORMAL;
 Need(ShellExecuteExW(&info)&&info.hProcess,"Administrator permission is required to install into Program Files.");WaitForSingleObject(info.hProcess,INFINITE);DWORD code=1;GetExitCodeProcess(info.hProcess,&code);CloseHandle(info.hProcess);return code;}
// Manifest: first line "Engine999 <version>", then one UTF-8 package name per line.
// Extended-length name: installed Ruby library paths can exceed MAX_PATH.
std::wstring Extended(const std::filesystem::path& p){auto text=std::filesystem::absolute(p).lexically_normal().make_preferred().wstring();return text.rfind(L"\\\\?\\",0)==0?text:L"\\\\?\\"+text;}
std::vector<std::wstring> ReadManifest(const std::filesystem::path& dir,const wchar_t* manifest=Manifest){std::vector<std::wstring> names;std::ifstream in(dir/manifest,std::ios::binary);std::string line;std::getline(in,line);while(std::getline(in,line)){if(!line.empty()&&line.back()=='\r')line.pop_back();if(!line.empty()&&e999::package::SafeName(line))names.push_back(e999::package::Wide(line));}return names;}
// Deletes the files of a previous install (manifest entries only) and the folders they leave empty.
// keep: package names that stay (an update leaves them for Extract, which skips unchanged files).
void RemoveInstalled(const std::filesystem::path& dir,bool keepSelf,const std::set<std::wstring>& keep={},const wchar_t* manifest=Manifest){
 std::set<std::filesystem::path> folders;for(auto& name:ReadManifest(dir,manifest)){if(keep.count(name))continue;const auto path=(dir/name).lexically_normal();auto relative=path.lexically_relative(dir);if(relative.empty()||*relative.begin()==L"..")continue;if(keepSelf&&path.filename()==L"Uninstall.exe")continue;DeleteFileW(Extended(path).c_str());for(auto parent=path.parent_path();parent!=dir&&parent.wstring().size()>dir.wstring().size();parent=parent.parent_path())folders.insert(parent);}
 for(auto it=folders.rbegin();it!=folders.rend();++it)RemoveDirectoryW(Extended(*it).c_str()); // fails (kept) while the folder holds user files
 if(keep.empty()){std::error_code ignored;std::filesystem::remove(dir/manifest,ignored);}}
// Removes an install under an earlier name at dir (never the Engine999 folder itself): manifest files,
// its folders when empty, and - with registration - its uninstall entry, Start menu shortcut and file association.
void RemoveLegacy(const std::filesystem::path& dir,const std::filesystem::path& current,bool registration){
 for(auto& legacy:Legacies){if(dir.empty()||!std::filesystem::is_regular_file(dir/legacy.manifest))continue;
 if(_wcsicmp(std::filesystem::absolute(dir).lexically_normal().wstring().c_str(),std::filesystem::absolute(current).lexically_normal().wstring().c_str())==0)continue;
 RemoveInstalled(dir,false,{},legacy.manifest);RemoveDirectoryW(Extended(dir).c_str());
 if(!registration)continue;
 for(HKEY root:{HKEY_LOCAL_MACHINE,HKEY_CURRENT_USER}){const auto location=ReadString(root,legacy.key,L"InstallLocation");if(!location.empty()&&_wcsicmp(location.c_str(),dir.wstring().c_str())==0)RegDeleteTreeW(root,legacy.key);if(ReadString(root,L"Software\\Classes\\Engine999.Project\\shell\\open\\command",nullptr).find((dir/L"Editor.exe").wstring())!=std::wstring::npos){RegDeleteTreeW(root,L"Software\\Classes\\Engine999.Project");RegDeleteTreeW(root,L"Software\\Classes\\.e999project");}}
 std::error_code ignored;for(bool machine:{true,false})std::filesystem::remove(Shortcut(machine,legacy.shortcut),ignored);}}
std::vector<std::filesystem::path> LegacyInstalled(){std::vector<std::filesystem::path> found;for(auto& legacy:Legacies)for(HKEY root:{HKEY_LOCAL_MACHINE,HKEY_CURRENT_USER}){const auto location=ReadString(root,legacy.key,L"InstallLocation");if(!location.empty()&&std::filesystem::is_regular_file(std::filesystem::path(location)/legacy.manifest))found.push_back(location);}return found;}
std::filesystem::path PickFolder(HWND owner,const std::filesystem::path& initial,const wchar_t* title){
 IFileOpenDialog* dialog=nullptr;if(FAILED(CoCreateInstance(CLSID_FileOpenDialog,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&dialog))))return {};
 DWORD options=0;dialog->GetOptions(&options);dialog->SetOptions(options|FOS_PICKFOLDERS|FOS_FORCEFILESYSTEM);dialog->SetTitle(title);
 IShellItem* start=nullptr;if(SUCCEEDED(SHCreateItemFromParsingName(initial.parent_path().c_str(),nullptr,IID_PPV_ARGS(&start)))){dialog->SetFolder(start);start->Release();}
 std::filesystem::path result;if(SUCCEEDED(dialog->Show(owner))){IShellItem* item=nullptr;if(SUCCEEDED(dialog->GetResult(&item))){PWSTR path=nullptr;if(SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH,&path))){result=std::filesystem::path(path)/L"Engine999";CoTaskMemFree(path);}item->Release();}}
 dialog->Release();return result;}
// One install: extract (updating in place), uninstaller stub, manifest, registration, removal of older names.
struct Job{std::filesystem::path self,dir;std::vector<std::filesystem::path> migrate;bool registerShell=true;const e999::package::Index* index=nullptr;};
void Install(const Job& job,const e999::package::Progress& progress={}){
 const auto& index=*job.index;const auto dir=std::filesystem::absolute(job.dir).lexically_normal();std::filesystem::create_directories(dir);
 if(std::filesystem::is_regular_file(dir/Manifest)){std::set<std::wstring> keep;for(auto& entry:index.entries)keep.insert(e999::package::Wide(entry.name));keep.insert(L"Uninstall.exe");RemoveInstalled(dir,false,keep);}
 else{std::error_code ignored;Need(std::filesystem::is_empty(dir,ignored)||!std::filesystem::exists(dir/L"Editor.exe"),"The folder already contains an editor copy that was not installed by setup; choose another folder.");}
 e999::package::Extract(index,dir,progress);std::uint64_t bytes=0;for(auto& entry:index.entries)bytes+=entry.size;
 // Uninstaller: this stub without the appended package.
 {std::ifstream in(job.self,std::ios::binary);std::vector<char> stub(std::size_t(index.start));in.read(stub.data(),std::streamsize(stub.size()));Need(bool(in),"Cannot write the uninstaller.");std::ofstream out(dir/L"Uninstall.exe",std::ios::binary|std::ios::trunc);out.write(stub.data(),std::streamsize(stub.size()));Need(bool(out),"Cannot write the uninstaller.");}
 // License.txt (both languages, UTF-8 with BOM for Notepad) is listed in the manifest so uninstall removes it.
 {std::ofstream out(dir/L"License.txt",std::ios::binary|std::ios::trunc);const auto text=e999::package::Utf8(std::wstring(e999::setup::LicenseKorean)+L"\r\n\r\n"+e999::setup::LicenseEnglish);out<<"\xEF\xBB\xBF"<<text;}
 {std::ofstream out(dir/Manifest,std::ios::binary|std::ios::trunc);out<<"Engine999 "<<e999::BuildVersion<<"\n"<<"License.txt\n";for(auto& entry:index.entries)out<<entry.name<<"\n";out<<"Uninstall.exe\n";Need(bool(out),"Cannot write the install manifest.");}
 if(job.registerShell)Register(dir,bytes);
 for(auto& old:job.migrate)RemoveLegacy(old,dir,job.registerShell);}
// Wizard texts (Korean for a Korean Windows display language).
struct Texts{const wchar_t *setup,*welcomeTitle,*welcomeBody,*updateBody,*betaNote,*folderTitle,*folderBody,*browse,*adminNote,*space,*progressTitle,*copying,*doneTitle,*doneBody,*updatedBody,*launch,*failedTitle,*back,*next,*install,*update,*cancel,*finish,*close,*pickTitle,*font,*licenseTitle,*agree,*license;};
const std::wstring KoreanLicenseText = std::wstring(e999::setup::LicenseKorean) + L"\r\n" + e999::setup::LicenseEnglish;
const Texts Korean{L"설치",L"Engine999 설치를 시작합니다",L"이 마법사가 Engine999 에디터를 컴퓨터에 설치합니다.\n\n만들어 둔 프로젝트 파일은 건드리지 않습니다.\n\n계속하려면 [다음]을 누르세요.",L"설치된 Engine999 %OLD%을(를) %NEW%(으)로 업데이트합니다.\n\n위치: %DIR%\n\n바뀐 파일만 교체하며 프로젝트 파일은 건드리지 않습니다.",L"\n\n예전 이름으로 설치된 이전 버전은 설치 후 지웁니다.",
 L"설치 위치 선택",L"Engine999를 설치할 폴더를 고르세요.",L"찾아보기...",L"Program Files에 설치하면 관리자 권한을 묻습니다.",L"필요한 공간: 약 %MB% MB",L"설치하는 중",L"파일 복사 중... %DONE% / %TOTAL%",L"설치 완료",L"Engine999 %NEW% 설치가 끝났습니다.\n\n시작 메뉴의 Engine999로 실행할 수 있습니다.",L"Engine999가 %NEW%(으)로 업데이트되었습니다.",L"지금 Engine999 실행",L"설치하지 못했습니다",
 L"< 뒤로",L"다음 >",L"설치",L"업데이트",L"취소",L"마침",L"닫기",L"Engine999를 설치할 위치",L"Malgun Gothic",L"사용권 계약",L"위 사용권 계약에 동의합니다",KoreanLicenseText.c_str()};
const Texts English{L"Setup",L"Welcome to Engine999 Setup",L"This wizard installs the Engine999 editor on your computer.\n\nYour project files are not touched.\n\nClick Next to continue.",L"Engine999 %OLD% will be updated to %NEW%.\n\nLocation: %DIR%\n\nOnly changed files are replaced; your project files are not touched.",L"\n\nA previous version installed under an earlier name is removed afterwards.",
 L"Choose install location",L"Choose the folder to install Engine999 in.",L"Browse...",L"Installing into Program Files asks for administrator permission.",L"Space required: about %MB% MB",L"Installing",L"Copying files... %DONE% / %TOTAL%",L"Setup complete",L"Engine999 %NEW% is installed.\n\nStart it from Engine999 in the Start menu.",L"Engine999 was updated to %NEW%.",L"Start Engine999 now",L"Setup failed",
 L"< Back",L"Next >",L"Install",L"Update",L"Cancel",L"Finish",L"Close",L"Install Engine999 to",L"Segoe UI",L"License agreement",L"I accept the license agreement above",e999::setup::LicenseEnglish};
// 1.1.1.0 -> 1.1.1 for display (the file version keeps four parts).
std::wstring ShortVersion(std::wstring version){if(std::count(version.begin(),version.end(),L'.')==3&&version.size()>2&&version.compare(version.size()-2,2,L".0")==0)version.resize(version.size()-2);return version;}
std::wstring Fill(std::wstring text,std::initializer_list<std::pair<const wchar_t*,std::wstring>> values){for(auto& [key,value]:values)for(size_t at;(at=text.find(key))!=std::wstring::npos;)text.replace(at,wcslen(key),value);return text;}
enum Page{Welcome,License,Folder,Copying,Done,Failed};
enum Control{BackId=101,NextId,CancelId,BrowseId,PathId,LaunchId,LicenseId,AgreeId};
constexpr UINT ProgressMessage=WM_APP,FinishedMessage=WM_APP+1,StartMessage=WM_APP+2;
struct Wizard{
 const Texts* text=&English;Job job;bool update=false,elevated=false;std::wstring version,previous;float scale=1;int page=Welcome,exitCode=1;
 HWND window=nullptr,title=nullptr,body=nullptr,path=nullptr,browse=nullptr,note=nullptr,bar=nullptr,status=nullptr,launch=nullptr,terms=nullptr,agree=nullptr,back=nullptr,next=nullptr,cancel=nullptr;
 HFONT font=nullptr,bold=nullptr,logo=nullptr,minor=nullptr;std::thread worker;std::atomic<size_t> done{0},total{1};std::wstring error;bool installing=false;
 int S(int value)const{return int(value*scale+.5f);}
} wizard;
void Show(int page){
 auto& w=wizard;w.page=page;const auto& t=*w.text;auto visible=[](HWND control,bool on){ShowWindow(control,on?SW_SHOW:SW_HIDE);};
 std::wstring title,body;
 if(page==Welcome){title=t.welcomeTitle;body=w.update?Fill(t.updateBody,{{L"%OLD%",w.previous},{L"%NEW%",w.version},{L"%DIR%",w.job.dir.wstring()}}):t.welcomeBody;if(!w.job.migrate.empty())body+=t.betaNote;}
 else if(page==License)title=t.licenseTitle;
 else if(page==Folder){title=t.folderTitle;body=t.folderBody;}
 else if(page==Copying)title=t.progressTitle;
 else if(page==Done){title=t.doneTitle;body=Fill(w.update?t.updatedBody:t.doneBody,{{L"%NEW%",w.version}});}
 else{title=t.failedTitle;body=w.error;}
 SetWindowTextW(w.title,title.c_str());SetWindowTextW(w.body,body.c_str());
 visible(w.path,page==Folder);visible(w.browse,page==Folder);visible(w.note,page==Folder);visible(w.bar,page==Copying);visible(w.status,page==Copying);visible(w.launch,page==Done);visible(w.body,page!=License);visible(w.terms,page==License);visible(w.agree,page==License);
 // Installing requires accepting the license (a silent or elevated run was started after that page).
 visible(w.back,page==License||page==Folder);visible(w.cancel,page<=Folder);EnableWindow(w.next,page!=Copying&&(page!=License||SendMessageW(w.agree,BM_GETCHECK,0,0)==BST_CHECKED));visible(w.next,true);
 SetWindowTextW(w.next,page==Welcome?t.next:page==License?(w.update?t.update:t.next):page==Folder?t.install:page==Copying?t.install:page==Done?t.finish:t.close);
 if(page==Folder){std::uint64_t bytes=0;for(auto& entry:w.job.index->entries)bytes+=entry.size;SetWindowTextW(w.note,(std::wstring(t.adminNote)+L"\n\n"+Fill(t.space,{{L"%MB%",std::to_wstring(bytes>>20)}})).c_str());SetWindowTextW(w.path,w.job.dir.wstring().c_str());}
 SetFocus(page==License&&!IsWindowEnabled(w.next)?w.agree:w.next);}
void StartInstall(){
 auto& w=wizard;
 if(w.page==Folder){wchar_t text[32768]{};GetWindowTextW(w.path,text,32768);if(!*text)return;w.job.dir=text;}
 if(Machine(w.job.dir)&&!Elevated()&&!w.elevated){
  // The elevated copy shows its own window from the progress page; this one waits hidden.
  std::wstring args=L"--dir \""+w.job.dir.wstring()+L"\" --elevated";if(!w.job.registerShell)args+=L" --no-register";for(auto& old:w.job.migrate)args+=L" --migrate-from \""+old.wstring()+L"\"";
  ShowWindow(w.window,SW_HIDE);try{w.exitCode=int(RunElevated(w.job.self,args));}catch(const std::exception& error){ShowWindow(w.window,SW_SHOW);MessageBoxW(w.window,e999::package::Wide(error.what()).c_str(),ProductName,MB_OK|MB_ICONWARNING);return;}
  DestroyWindow(w.window);return;}
 Show(Copying);w.installing=true;
 w.worker=std::thread([]{auto& w=wizard;
  try{CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);Install(w.job,[](std::size_t done,std::size_t total,const std::string&){auto& z=wizard;const bool changed=done*200/std::max<size_t>(total,1)!=z.done*200/std::max<size_t>(z.total,1);z.done=done;z.total=total;if(changed||done==total)PostMessageW(z.window,ProgressMessage,0,0);return true;});CoUninitialize();}
  catch(const std::exception& error){w.error=e999::package::Wide(error.what());}
  PostMessageW(w.window,FinishedMessage,0,0);});}
LRESULT CALLBACK WizardProc(HWND window,UINT message,WPARAM wParam,LPARAM lParam){
 auto& w=wizard;const auto& t=*w.text;
 switch(message){
 case WM_CREATE:{
  w.window=window;auto S=[&](int v){return w.S(v);};
  w.font=CreateFontW(-S(14),0,0,0,FW_NORMAL,0,0,0,DEFAULT_CHARSET,0,0,CLEARTYPE_QUALITY,0,t.font);w.bold=CreateFontW(-S(19),0,0,0,FW_SEMIBOLD,0,0,0,DEFAULT_CHARSET,0,0,CLEARTYPE_QUALITY,0,t.font);
  w.logo=CreateFontW(-S(24),0,0,0,FW_SEMIBOLD,0,0,0,DEFAULT_CHARSET,0,0,CLEARTYPE_QUALITY,0,L"Segoe UI");w.minor=CreateFontW(-S(12),0,0,0,FW_NORMAL,0,0,0,DEFAULT_CHARSET,0,0,CLEARTYPE_QUALITY,0,L"Segoe UI");
  auto make=[&](const wchar_t* type,DWORD style,int x,int y,int cx,int cy,int id=0,HFONT font=nullptr){HWND control=CreateWindowExW(0,type,L"",WS_CHILD|style,S(x),S(y),S(cx),S(cy),window,reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),nullptr,nullptr);SendMessageW(control,WM_SETFONT,reinterpret_cast<WPARAM>(font?font:w.font),TRUE);return control;};
  w.title=make(L"STATIC",WS_VISIBLE,200,26,400,30,0,w.bold);w.body=make(L"STATIC",WS_VISIBLE,200,70,400,150);
  w.path=make(L"EDIT",WS_BORDER|WS_TABSTOP|ES_AUTOHSCROLL,200,128,304,25,PathId);w.browse=make(L"BUTTON",WS_TABSTOP|BS_PUSHBUTTON,512,127,88,27,BrowseId);SetWindowTextW(w.browse,t.browse);
  w.note=make(L"STATIC",0,200,168,400,80);w.status=make(L"STATIC",0,200,90,400,22);w.bar=make(PROGRESS_CLASSW,0,200,118,400,20);SendMessageW(w.bar,PBM_SETRANGE32,0,1000);
  w.launch=make(L"BUTTON",WS_TABSTOP|BS_AUTOCHECKBOX,200,190,400,24,LaunchId);SetWindowTextW(w.launch,t.launch);SendMessageW(w.launch,BM_SETCHECK,BST_CHECKED,0);
  w.terms=make(L"EDIT",WS_BORDER|WS_VSCROLL|WS_TABSTOP|ES_MULTILINE|ES_READONLY|ES_AUTOVSCROLL,200,64,400,240,LicenseId,w.minor);SetWindowTextW(w.terms,t.license);
  w.agree=make(L"BUTTON",WS_TABSTOP|BS_AUTOCHECKBOX,200,312,400,24,AgreeId);SetWindowTextW(w.agree,t.agree);
  w.back=make(L"BUTTON",WS_TABSTOP|BS_PUSHBUTTON,322,362,92,28,BackId);SetWindowTextW(w.back,t.back);w.next=make(L"BUTTON",WS_VISIBLE|WS_TABSTOP|BS_DEFPUSHBUTTON,420,362,92,28,NextId);w.cancel=make(L"BUTTON",WS_TABSTOP|BS_PUSHBUTTON,524,362,84,28,IDCANCEL);SetWindowTextW(w.cancel,t.cancel);
  Show(w.elevated?Copying:Welcome);if(w.elevated)PostMessageW(window,StartMessage,0,0);return 0;}
 case StartMessage:StartInstall();return 0;
 case WM_PAINT:{
  PAINTSTRUCT paint;HDC dc=BeginPaint(window,&paint);RECT client;GetClientRect(window,&client);const int bar=w.S(346);
  RECT bottom{0,bar,client.right,client.bottom};FillRect(dc,&bottom,GetSysColorBrush(COLOR_BTNFACE));
  HPEN line=CreatePen(PS_SOLID,1,RGB(214,214,214));auto old=SelectObject(dc,line);MoveToEx(dc,0,bar,nullptr);LineTo(dc,client.right,bar);SelectObject(dc,old);DeleteObject(line);
  // Banner: night gradient, stars, crescent moon and the product name (as the editor splash).
  const int width=w.S(176);for(int y=0;y<bar;++y){const float f=float(y)/float(bar);HBRUSH brush=CreateSolidBrush(RGB(int(11+17*f),int(14+20*f),int(26+38*f)));RECT row{0,y,width,y+1};FillRect(dc,&row,brush);DeleteObject(brush);}
  for(int i=0;i<34;++i)SetPixel(dc,(i*97)%width,(i*53)%(bar*2/3),RGB(170+(i*37)%80,170+(i*37)%80,190));
  auto disc=[&](int x,int y,int r,COLORREF color){HBRUSH brush=CreateSolidBrush(color);HPEN pen=CreatePen(PS_SOLID,1,color);auto b=SelectObject(dc,brush);auto p=SelectObject(dc,pen);Ellipse(dc,x-r,y-r,x+r,y+r);SelectObject(dc,b);SelectObject(dc,p);DeleteObject(brush);DeleteObject(pen);};
  const int cx=w.S(88),cy=w.S(104);disc(cx,cy,w.S(34),RGB(233,226,200));{const float f=float(cy-w.S(16))/float(bar);disc(cx+w.S(15),cy-w.S(16),w.S(31),RGB(int(11+17*f),int(14+20*f),int(26+38*f)));}
  SetBkMode(dc,TRANSPARENT);SetTextColor(dc,RGB(241,243,248));auto f=SelectObject(dc,w.logo);RECT name{0,w.S(160),width,w.S(196)};DrawTextW(dc,L"Engine999",-1,&name,DT_CENTER|DT_SINGLELINE);
  SelectObject(dc,w.minor);SetTextColor(dc,RGB(154,166,189));RECT sub{0,w.S(198),width,w.S(218)};const auto subtitle=w.version;DrawTextW(dc,subtitle.c_str(),-1,&sub,DT_CENTER|DT_SINGLELINE);SelectObject(dc,f);
  EndPaint(window,&paint);return 0;}
 case WM_CTLCOLORSTATIC:{HDC dc=reinterpret_cast<HDC>(wParam);SetBkColor(dc,RGB(255,255,255));SetTextColor(dc,reinterpret_cast<HWND>(lParam)==w.note?RGB(96,100,110):RGB(24,26,30));return reinterpret_cast<LRESULT>(GetStockObject(WHITE_BRUSH));}
 case ProgressMessage:{const size_t done=w.done,total=std::max<size_t>(w.total,1);SendMessageW(w.bar,PBM_SETPOS,WPARAM(done*1000/total),0);SetWindowTextW(w.status,Fill(t.copying,{{L"%DONE%",std::to_wstring(done)},{L"%TOTAL%",std::to_wstring(total)}}).c_str());return 0;}
 case FinishedMessage:if(w.worker.joinable())w.worker.join();w.installing=false;if(w.error.empty()){w.exitCode=0;Show(Done);}else{w.exitCode=2;Show(Failed);}return 0;
 case WM_COMMAND:
  switch(LOWORD(wParam)){
  case NextId:
   if(w.page==Welcome)Show(License);
   else if(w.page==License){if(w.update)StartInstall();else Show(Folder);}
   else if(w.page==Folder)StartInstall();
   else if(w.page==Done){if(SendMessageW(w.launch,BM_GETCHECK,0,0)==BST_CHECKED){const auto dir=std::filesystem::absolute(w.job.dir).lexically_normal();ShellExecuteW(nullptr,L"open",(dir/L"Editor.exe").c_str(),nullptr,dir.c_str(),SW_SHOWNORMAL);}DestroyWindow(window);}
   else if(w.page==Failed)DestroyWindow(window);
   return 0;
  case BackId:Show(w.page==Folder?License:Welcome);return 0;
  case AgreeId:EnableWindow(w.next,SendMessageW(w.agree,BM_GETCHECK,0,0)==BST_CHECKED);return 0;
  case BrowseId:{wchar_t text[32768]{};GetWindowTextW(w.path,text,32768);const auto chosen=PickFolder(window,text,t.pickTitle);if(!chosen.empty())SetWindowTextW(w.path,chosen.wstring().c_str());return 0;}
  case IDCANCEL:if(!w.installing&&w.page<=Folder)DestroyWindow(window);return 0;}
  break;
 case WM_CLOSE:if(!w.installing)DestroyWindow(window);return 0;
 case WM_DESTROY:for(HFONT font:{w.font,w.bold,w.logo,w.minor})DeleteObject(font);PostQuitMessage(0);return 0;}
 return DefWindowProcW(window,message,wParam,lParam);}
int RunWizard(){
 auto& w=wizard;SetProcessDPIAware();HDC screen=GetDC(nullptr);w.scale=float(GetDeviceCaps(screen,LOGPIXELSY))/96.f;ReleaseDC(nullptr,screen);
 INITCOMMONCONTROLSEX controls{sizeof(controls),ICC_PROGRESS_CLASS|ICC_STANDARD_CLASSES};InitCommonControlsEx(&controls);
 WNDCLASSEXW type{sizeof(type)};type.lpfnWndProc=WizardProc;type.hInstance=GetModuleHandleW(nullptr);type.hCursor=LoadCursorW(nullptr,IDC_ARROW);type.hbrBackground=static_cast<HBRUSH>(GetStockObject(WHITE_BRUSH));type.lpszClassName=L"Engine999Setup";
 type.hIcon=LoadIconW(nullptr,IDI_APPLICATION);RegisterClassExW(&type);
 const DWORD style=WS_OVERLAPPED|WS_CAPTION|WS_SYSMENU|WS_MINIMIZEBOX;RECT frame{0,0,w.S(620),w.S(404)};AdjustWindowRect(&frame,style,FALSE);const int cx=frame.right-frame.left,cy=frame.bottom-frame.top;
 const auto caption=L"Engine999 "+w.version+L" "+w.text->setup;
 HWND window=CreateWindowExW(0,type.lpszClassName,caption.c_str(),style,(GetSystemMetrics(SM_CXSCREEN)-cx)/2,(GetSystemMetrics(SM_CYSCREEN)-cy)/2,cx,cy,nullptr,nullptr,type.hInstance,nullptr);
 Need(window!=nullptr,"Cannot open the setup window.");ShowWindow(window,SW_SHOW);UpdateWindow(window);SetForegroundWindow(window);
 MSG message;while(GetMessageW(&message,nullptr,0,0)>0){if(!IsDialogMessageW(window,&message)){TranslateMessage(&message);DispatchMessageW(&message);}}
 if(w.worker.joinable())w.worker.join();return w.exitCode;}
}
int WINAPI wWinMain(HINSTANCE,HINSTANCE,PWSTR,int){
 bool silent=false,uninstall=false,registerShell=true,elevated=false;std::filesystem::path dir;std::vector<std::filesystem::path> migrate;
 try{
  Need(SUCCEEDED(CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED)),"COM initialization failed.");
  int argc=0;auto arguments=CommandLineToArgvW(GetCommandLineW(),&argc);Need(arguments!=nullptr,"Cannot read arguments.");
  for(int i=1;i<argc;++i){std::wstring arg=arguments[i];if(arg==L"--silent")silent=true;else if(arg==L"--uninstall")uninstall=true;else if(arg==L"--no-register")registerShell=false;else if(arg==L"--elevated")elevated=true;else if(arg==L"--dir"&&i+1<argc)dir=arguments[++i];else if(arg==L"--migrate-from"&&i+1<argc)migrate.push_back(arguments[++i]);}
  LocalFree(arguments);
  wchar_t executable[32768]{};Need(GetModuleFileNameW(nullptr,executable,32768)>0,"Cannot locate the setup program.");const std::filesystem::path self=executable;
  auto relaunch=[&](const std::filesystem::path& target){std::wstring args=uninstall?L"--uninstall":L"";if(silent)args+=L" --silent";if(!registerShell)args+=L" --no-register";if(!uninstall)args+=L" --dir \""+target.wstring()+L"\"";for(auto& old:migrate)args+=L" --migrate-from \""+old.wstring()+L"\"";return RunElevated(self,args+L" --elevated");};
  if(uninstall){
   dir=self.parent_path();Need(std::filesystem::is_regular_file(dir/Manifest),"This folder has no Engine999 installation.");
   if(Machine(dir)&&!Elevated()&&!elevated)return int(relaunch(dir));
   if(!silent&&MessageBoxW(nullptr,(L"Remove Engine999 from\n"+dir.wstring()+L"?\n\nYour projects are not touched.").c_str(),ProductName,MB_OKCANCEL|MB_ICONQUESTION)!=IDOK)return 1;
   if(registerShell)Unregister(dir);RemoveInstalled(dir,true);
   // The running uninstaller removes itself (and the folder if it is empty) after exiting.
   auto command=L"cmd.exe /c ping -n 3 127.0.0.1 >nul & del /f /q \""+self.wstring()+L"\" & rmdir \""+dir.wstring()+L"\"";STARTUPINFOW startup{};startup.cb=sizeof(startup);PROCESS_INFORMATION process{};
   if(CreateProcessW(nullptr,command.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW,nullptr,nullptr,&startup,&process)){CloseHandle(process.hThread);CloseHandle(process.hProcess);}
   if(!silent)MessageBoxW(nullptr,L"Engine999 was removed.",ProductName,MB_OK|MB_ICONINFORMATION);return 0;}
  const auto index=e999::package::Read(self);
  // An existing installation is updated in place; otherwise Program Files\Engine999 by default.
  const auto previous=Installed();const bool update=dir.empty()&&!previous.empty();
  if(dir.empty())dir=update?previous:Known(FOLDERID_ProgramFiles)/L"Engine999";
  // Installs under earlier names, found through registration (or --migrate-from), are removed after this install.
  if(migrate.empty()&&registerShell)migrate=LegacyInstalled();
  Job job{self,dir,migrate,registerShell,&index};
  if(!silent){
   auto& w=wizard;w.text=PRIMARYLANGID(GetUserDefaultUILanguage())==LANG_KOREAN?&Korean:&English;w.job=job;w.elevated=elevated;w.version=ShortVersion(e999::package::Wide(e999::BuildVersion));
   w.update=update||(elevated&&std::filesystem::is_regular_file(dir/Manifest));w.previous=ShortVersion(InstalledVersion(dir));return RunWizard();}
  if(Machine(dir)&&!Elevated()&&!elevated)return int(relaunch(dir));
  Install(job);return 0;
 }catch(const std::exception& error){
  // Silent runs (and support) read the reason from %TEMP%\Engine999Setup.log.
  {wchar_t temp[MAX_PATH]{};GetTempPathW(MAX_PATH,temp);std::ofstream log(std::filesystem::path(temp)/L"Engine999Setup.log",std::ios::app);log<<error.what()<<"\n";}
  if(!silent)MessageBoxA(nullptr,error.what(),"Engine999 setup",MB_OK|MB_ICONERROR);return 2;}
}