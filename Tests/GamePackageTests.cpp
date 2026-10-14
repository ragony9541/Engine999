#define NOMINMAX
#include "Tools/packaging/GamePackage.h"
#include <windows.h>
#include <fstream>
#include <iostream>
#include <random>
#include <stdexcept>
using namespace e999::package;
static void Check(bool ok,const char* text){if(!ok)throw std::runtime_error(text);}
static void Write(const std::filesystem::path& path,const std::string& data){std::filesystem::create_directories(path.parent_path());std::ofstream file(path,std::ios::binary);file.write(data.data(),std::streamsize(data.size()));Check(bool(file),"Test write failed.");}
static std::string Text(const std::filesystem::path& path){std::ifstream file(path,std::ios::binary);return {std::istreambuf_iterator<char>(file),{}};}
template<class F>static void Reject(F work,const char* message){bool rejected=false;try{work();}catch(...){rejected=true;}Check(rejected,message);}
int wmain(int argc,wchar_t** argv){try{
 Check(argc==2,"Launcher argument missing.");auto root=std::filesystem::temp_directory_path()/(L"E999PackageTests-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64()));std::filesystem::create_directories(root);
 // More than one 4 MiB chunk, both incompressible and compressible data, UTF-8 paths and empty files.
 std::string noise(5*1024*1024,0);std::mt19937 random(123);for(auto& c:noise)c=char(random()&255);std::string repeated(5*1024*1024,'a');Write(root/L"source/랜덤.bin",noise);Write(root/"source/repeat.bin",repeated);Write(root/"source/empty","");
 std::vector<Source> files{{root/L"source/랜덤.bin",Utf8(L"Project/Assets/한글 공백.bin")},{root/"source/repeat.bin","Runtime/repeat.bin"},{root/"source/empty","Project/Scripts/empty.rb"}};auto output=root/L"테스트 게임.exe";Build(argv[1],files,output);auto index=Read(output);Check(index.entries.size()==3,"Index count failed.");auto extracted=root/"cache";Extract(index,extracted);Check(Text(extracted/L"Project/Assets/한글 공백.bin")==noise&&Text(extracted/"Runtime/repeat.bin")==repeated,"Roundtrip failed.");Check(std::filesystem::file_size(extracted/"Project/Scripts/empty.rb")==0,"Empty file failed.");
 Write(extracted/"Runtime/repeat.bin","corrupted");Extract(index,extracted);Check(Text(extracted/"Runtime/repeat.bin")==repeated,"Cache repair failed.");
 auto old=Text(output);Reject([&]{Build(argv[1],files,output,[](auto,auto,const auto&){return false;});},"Cancellation ignored.");Check(Text(output)==old,"Cancelled export destroyed prior game.");
 auto unsafe=files;unsafe[0].name="../outside.bin";Reject([&]{Build(argv[1],unsafe,output);},"Traversal accepted.");unsafe=files;unsafe.push_back(files[0]);Reject([&]{Build(argv[1],unsafe,output);},"Duplicate accepted.");unsafe=files;unsafe[0].name="runtime/REPEAT.bin";Reject([&]{Build(argv[1],unsafe,output);},"Case collision accepted.");
 for(auto name:{"/absolute","C:/drive","a/../b","a//b","a\\b","CON.txt","a/NUL","a/file.","a/file ","a/"})Check(!SafeName(name),"Unsafe path accepted.");
 auto damaged=root/"damaged.exe";std::filesystem::copy_file(output,damaged);{std::fstream file(damaged,std::ios::binary|std::ios::in|std::ios::out);file.seekp(std::streamoff(index.start+20));file.put('!');}Reject([&]{Read(damaged);},"Corrupt archive accepted.");auto truncated=root/"truncated.exe";Write(truncated,old.substr(0,old.size()-20));Reject([&]{Read(truncated);},"Truncated archive accepted.");
 auto forged=index;forged.entries[0].name="../../outside";Reject([&]{Extract(forged,root/"forged");},"Extraction traversal accepted.");
 // The launcher verifies a real appended package without needing engine/Qt installed.
 auto command=L"\""+output.wstring()+L"\" --package-verify";STARTUPINFOW startup{};startup.cb=sizeof(startup);PROCESS_INFORMATION process{};Check(CreateProcessW(output.c_str(),command.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW,nullptr,root.c_str(),&startup,&process),"Launcher did not start.");CloseHandle(process.hThread);Check(WaitForSingleObject(process.hProcess,15000)==WAIT_OBJECT_0,"Launcher timed out.");DWORD code=1;GetExitCodeProcess(process.hProcess,&code);CloseHandle(process.hProcess);Check(code==0,"Launcher verification failed.");
 std::cout<<"Package compression/chunks/Unicode/cache repair/cancellation/integrity/traversal/launcher passed.\nArtifacts: "<<Utf8(root)<<'\n';return 0;
 }catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}}
