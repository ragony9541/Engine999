// Engine999Server.exe: keeps a team's shared project folder and serves it to Engine999 editors.
//   Engine999Server --folder <storage folder> [--key <room key>] [--port 47999] [--limit-mbps 80] [--bind 0.0.0.0]
// Without --key a random key is made and printed. --limit-mbps 0 removes the upload limit.
#include "Engine/collab/CollabServer.h"
#include <windows.h>
#include <iomanip>
#include <iostream>
#include <stdexcept>
#include <string>
static HANDLE g_Stop=CreateEventW(nullptr,TRUE,FALSE,nullptr);
static BOOL WINAPI OnConsole(DWORD){SetEvent(g_Stop);return TRUE;}
static std::string Narrow(const std::wstring& text){return e999::collab::Utf8(text);}
int wmain(int argc,wchar_t** argv){SetConsoleOutputCP(CP_UTF8);try{
 e999::collab::Server::Options options;
 for(int i=1;i<argc;++i){std::wstring arg=argv[i];auto value=[&]{if(i+1>=argc)throw std::runtime_error("Missing value after "+Narrow(arg)+".");return std::wstring(argv[++i]);};
  if(arg==L"--folder")options.root=std::filesystem::absolute(value()).lexically_normal();else if(arg==L"--key")options.key=Narrow(value());else if(arg==L"--port")options.port=std::uint16_t(std::stoul(value()));
  else if(arg==L"--limit-mbps")options.limitMbps=std::stod(value());else if(arg==L"--bind")options.bind=Narrow(value());else throw std::runtime_error("Unknown argument "+Narrow(arg)+".");}
 if(options.root.empty())throw std::runtime_error("Usage: Engine999Server --folder <storage folder> [--key <room key>] [--port 47999] [--limit-mbps 80]");
 if(options.key.empty()){static const char letters[]="ABCDEFGHJKLMNPQRSTUVWXYZ23456789";for(unsigned char b:e999::collab::RandomBytes(12))options.key+=letters[b%32];}
 std::cout<<"Scanning "<<Narrow(options.root.wstring())<<" ...\n";e999::collab::Server server(options);server.Start();
 std::uint64_t bytes=0;const auto files=server.Files();for(auto& [path,entry]:files)bytes+=entry.size;
 std::cout<<"Engine999 collaboration server\n  port      "<<server.Port()<<"\n  room key  "<<options.key<<"\n  files     "<<files.size()<<" ("<<std::fixed<<std::setprecision(2)<<double(bytes)/(1<<30)<<" GiB)\n  upload    "<<(options.limitMbps>0?std::to_string(int(options.limitMbps))+" Mbps max":std::string("unlimited"))<<"\nCtrl+C stops the server."<<std::endl;
 SetConsoleCtrlHandler(OnConsole,TRUE);std::size_t shown=SIZE_MAX;
 while(WaitForSingleObject(g_Stop,1000)==WAIT_TIMEOUT){const auto clients=server.Clients();if(clients!=shown){std::cout<<"Connected editors: "<<clients<<std::endl;shown=clients;}}
 server.Stop();std::cout<<"Stopped.\n";return 0;
 }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
