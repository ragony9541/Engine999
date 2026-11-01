// Editor installer: a package appended to EditorSetup.exe installs silently into a chosen folder
// (no registry / shortcuts with --no-register), writes the manifest and Uninstall.exe stub,
// reinstall replaces only manifest files, and uninstall removes them but keeps the user's files.
#define NOMINMAX
#include "Tools/packaging/GamePackage.h"
#include <windows.h>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
using namespace e999::package;
static void Check(bool ok,const char* text){if(!ok)throw std::runtime_error(text);}
static void Write(const std::filesystem::path& path,const std::string& data){std::filesystem::create_directories(path.parent_path());std::ofstream file(path,std::ios::binary);file.write(data.data(),std::streamsize(data.size()));}
static std::string Text(const std::filesystem::path& path){std::ifstream file(path,std::ios::binary);return {std::istreambuf_iterator<char>(file),{}};}
static DWORD Run(const std::filesystem::path& exe,const std::wstring& arguments){
 auto command=L"\""+exe.wstring()+L"\" "+arguments;STARTUPINFOW startup{};startup.cb=sizeof(startup);PROCESS_INFORMATION process{};
 Check(CreateProcessW(exe.c_str(),command.data(),nullptr,nullptr,FALSE,0,nullptr,exe.parent_path().c_str(),&startup,&process)!=0,"Setup did not start.");
 CloseHandle(process.hThread);Check(WaitForSingleObject(process.hProcess,60000)==WAIT_OBJECT_0,"Setup timed out.");DWORD code=1;GetExitCodeProcess(process.hProcess,&code);CloseHandle(process.hProcess);return code;}
int wmain(int argc,wchar_t** argv){try{
 Check(argc==2,"Setup stub argument missing.");
 const auto root=std::filesystem::temp_directory_path()/(L"E999SetupTests-"+std::to_wstring(GetCurrentProcessId()));std::filesystem::remove_all(root);
 struct Cleanup{std::filesystem::path path;~Cleanup(){std::error_code e;std::filesystem::remove_all(path,e);}} cleanup{root};
 Write(root/"kit/Editor.exe","editor v1");Write(root/"kit/Assets/Studio/Worker.rb","worker");Write(root/L"kit/Docs/설명.md","guide");
 std::vector<Source> files{{root/"kit/Editor.exe","Editor.exe"},{root/"kit/Assets/Studio/Worker.rb","Assets/Studio/Worker.rb"},{root/L"kit/Docs/설명.md",Utf8(L"Docs/설명.md")}};
 const auto setup=root/"Engine999Setup.exe";Build(argv[1],files,setup);
 const auto install=root/L"설치 폴더"/L"Engine999";
 Check(Run(setup,L"--silent --no-register --dir \""+install.wstring()+L"\"")==0,"Silent install failed.");
 Check(Text(install/"Editor.exe")=="editor v1"&&Text(install/L"Docs/설명.md")=="guide"&&std::filesystem::is_regular_file(install/"Assets/Studio/Worker.rb"),"Installed files missing.");
 Check(std::filesystem::is_regular_file(install/"Engine999.install")&&std::filesystem::is_regular_file(install/"Uninstall.exe"),"Manifest or uninstaller missing.");
 Check(std::filesystem::file_size(install/"Uninstall.exe")<std::filesystem::file_size(setup),"Uninstaller still carries the package.");
 // User data inside the folder is never part of the manifest.
 Write(install/"Projects/MyGame.e999project","user project");
 // Reinstall (newer kit): the old files are replaced, the user's file stays.
 Write(root/"kit/Editor.exe","editor v2");files.pop_back();Build(argv[1],files,setup);
 Check(Run(setup,L"--silent --no-register --dir \""+install.wstring()+L"\"")==0,"Reinstall failed.");
 Check(Text(install/"Editor.exe")=="editor v2"&&Text(install/"Projects/MyGame.e999project")=="user project","Reinstall lost the update or the user's file.");
 Check(!std::filesystem::exists(install/L"Docs/설명.md")&&Text(install/"Assets/Studio/Worker.rb")=="worker","Update did not delete a removed file or lost an unchanged one.");
 Check(Run(install/"Uninstall.exe",L"--uninstall --silent --no-register")==0,"Uninstall failed.");
 for(int i=0;i<100&&std::filesystem::exists(install/"Uninstall.exe");++i)Sleep(100);
 Check(!std::filesystem::exists(install/"Editor.exe")&&!std::filesystem::exists(install/"Assets")&&!std::filesystem::exists(install/"Docs")&&!std::filesystem::exists(install/"Engine999.install"),"Uninstall left installed files.");
 Check(!std::filesystem::exists(install/"Uninstall.exe"),"Uninstaller did not remove itself.");
 Check(Text(install/"Projects/MyGame.e999project")=="user project","Uninstall removed the user's file.");
 // A folder holding an editor copy that setup did not install is refused.
 Write(root/"foreign/Editor.exe","other");Check(Run(setup,L"--silent --no-register --dir \""+(root/"foreign").wstring()+L"\"")!=0&&Text(root/"foreign/Editor.exe")=="other","Setup overwrote an unmanaged editor copy.");
 // The "Engine Studio" beta is removed after an Engine999 install: its manifest files go, its user files stay.
 {const auto beta=root/L"베타"/L"Engine Studio";Write(beta/"Editor.exe","beta editor");Write(beta/"Assets/Studio/Worker.rb","beta worker");Write(beta/"Projects/Old.e999project","beta project");
  Write(beta/"EngineStudio.install","Engine Studio 1.5.0.0\nEditor.exe\nAssets/Studio/Worker.rb\n");const auto fresh=root/"Engine999";
  Check(Run(setup,L"--silent --no-register --dir \""+fresh.wstring()+L"\" --migrate-from \""+beta.wstring()+L"\"")==0,"Install with beta migration failed.");
  Check(Text(fresh/"Editor.exe")=="editor v2"&&!std::filesystem::exists(beta/"Editor.exe")&&!std::filesystem::exists(beta/"Assets")&&!std::filesystem::exists(beta/"EngineStudio.install"),"Beta files were not removed.");
  Check(Text(beta/"Projects/Old.e999project")=="beta project","Beta migration removed a user file.");}
 // So is an install under the NightNine name; a second --migrate-from covers both at once.
 {const auto old=root/"Old NightNine";const auto older=root/"Old Studio";Write(old/"Editor.exe","old editor");Write(old/"Projects/Mine.e999project","mine");Write(old/"NightNine.install","NightNine 1.1.5.0\nEditor.exe\n");Write(older/"Editor.exe","older editor");Write(older/"EngineStudio.install","Engine Studio 1.5.0.0\nEditor.exe\n");const auto fresh=root/"Engine999 Migrated";
  Check(Run(setup,L"--silent --no-register --dir \""+fresh.wstring()+L"\" --migrate-from \""+old.wstring()+L"\" --migrate-from \""+older.wstring()+L"\"")==0,"Install with NightNine migration failed.");
  Check(!std::filesystem::exists(old/"Editor.exe")&&!std::filesystem::exists(old/"NightNine.install")&&!std::filesystem::exists(older/"Editor.exe")&&Text(old/"Projects/Mine.e999project")=="mine","NightNine migration failed.");}
 std::cout<<"Editor installer: silent install, Unicode paths, manifest, stub uninstaller, reinstall keeps user files, uninstall, foreign folder refused, beta removal passed.\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
