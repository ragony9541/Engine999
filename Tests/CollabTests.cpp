// Collaboration server and sync, loopback only (no firewall prompt): first download with a large file,
// resumed download and upload, upload limit, changes both ways with notifications, conflicts, deletes,
// Korean paths, wrong key, path escapes and local-only folders.
#include "Engine/collab/CollabClient.h"
#include "Engine/collab/CollabServer.h"
#include <windows.h>
#include <chrono>
#include <fstream>
#include <iostream>
#include <sstream>
#include <stdexcept>
namespace fs=std::filesystem;using namespace e999::collab;
static void Check(bool ok,const std::string& text){if(!ok)throw std::runtime_error(text);}
static void Write(const fs::path& file,const std::string& text){fs::create_directories(file.parent_path());std::ofstream(file,std::ios::binary)<<text;}
static std::string Read(const fs::path& file){std::ifstream in(file,std::ios::binary);std::ostringstream out;out<<in.rdbuf();return out.str();}
// Deterministic incompressible-looking bytes.
static void Big(const fs::path& file,std::uint64_t size,std::uint32_t seed){fs::create_directories(file.parent_path());std::ofstream out(file,std::ios::binary);std::string block(1u<<20,'\0');std::uint32_t x=seed;for(std::uint64_t at=0;at<size;at+=block.size()){for(auto& c:block){x=x*1664525u+1013904223u;c=char(x>>24);}out.write(block.data(),std::streamsize(std::min<std::uint64_t>(block.size(),size-at)));}}
static bool Same(const fs::path& a,const fs::path& b){return fs::file_size(a)==fs::file_size(b)&&HashFile(a)==HashFile(b);}
int main(){try{
 const auto root=fs::temp_directory_path()/(L"E999Collab-"+std::to_wstring(GetCurrentProcessId()));fs::remove_all(root);
 struct Cleanup{fs::path path;~Cleanup(){std::error_code e;fs::remove_all(path,e);}} cleanup{root};
 const auto store=root/L"서버";const auto a=root/L"철수";const auto b=root/L"영희";
 // The server starts from a project already in its folder: scene, script, a 160 MiB model.
 Write(store/L"게임.e999project","scene v1\n");Write(store/"Scripts/Main.rb","puts 1\n");Big(store/L"Assets/큰 모델.glb",160ull<<20,7);Write(store/".editor/draft.txt","personal");
 Server::Options options;options.root=store;options.key="room-key";options.port=0;options.bind="127.0.0.1";options.limitMbps=0;Server server(options);server.Start();const auto port=server.Port();
 Check(server.Files().size()==3,"Server shared a local-only folder or missed files.");Check(fs::exists(store/".e999collab/hashes.txt"),"Hash cache missing.");

 {Client wrong;bool refused=false;try{wrong.Connect("127.0.0.1",port,"guess");}catch(const std::runtime_error& e){refused=std::string(e.what()).find("Wrong room key")!=std::string::npos;}Check(refused,"Wrong key accepted.");}
 // Hostile requests after signing in are answered with errors and touch nothing outside the folder.
 {Socket raw=Socket::Connect("127.0.0.1",port);raw.Send(Type::Hello,Writer().U32(Version).bytes);auto challenge=raw.Receive();raw.Send(Type::Auth,Writer().Digest(Hmac("room-key",challenge.second)).bytes);Check(raw.Receive().first==Type::Welcome,"Sign-in failed.");
  for(const auto& bad:{"../escape.txt","C:/Windows/x.txt","Assets/../../x","CON","a\\..\\b",".git/config"}){raw.Send(Type::PutBegin,Writer().Text(bad).U64(1).Digest(Hash{}).Digest(Hash{}).bytes);Check(raw.Receive().first==Type::Error,std::string("Accepted path ")+bad);}
  raw.Send(Type::Read,Writer().Text("../hashes.txt").Digest(Hash{}).U64(0).U32(10).bytes);Check(raw.Receive().first==Type::Error,"Read outside the folder.");
  Check(!fs::exists(root/"escape.txt")&&!fs::exists(store/".git"),"A hostile path wrote a file.");}

 // A joins with an empty folder; a third of the model was already received before a dropped connection.
 const auto model=L"Assets/큰 모델.glb";const auto modelHash=HashFile(store/model);
 {std::ifstream in(store/model,std::ios::binary);std::string third(std::size_t(50ull<<20),'\0');in.read(third.data(),std::streamsize(third.size()));Write(a/".e999collab/parts"/(HashText(modelHash)+".part"),third);}
 Client ca;ca.Connect("127.0.0.1",port,"room-key");auto t0=std::chrono::steady_clock::now();auto first=ca.Sync(a);auto seconds=std::chrono::duration<double>(std::chrono::steady_clock::now()-t0).count();
 Check(first.downloaded==3&&first.failed.empty(),"First sync incomplete.");Check(Same(a/model,store/model)&&Read(a/L"게임.e999project")=="scene v1\n","Downloaded files differ.");
 Check(first.bytesDown<(115ull<<20),"Download did not resume: "+std::to_string(first.bytesDown));Check(!fs::exists(a/".editor"),"Local-only folder was sent.");
 std::cout<<"First sync: "<<first.bytesDown/(1<<20)<<" MiB in "<<seconds<<" s\n";
 auto idle=ca.Sync(a);Check(!idle.downloaded&&!idle.uploaded&&!idle.bytesDown,"An idle sync moved data.");

 // B joins; A edits the script, B is told and receives it.
 Client cb;cb.Connect("127.0.0.1",port,"room-key");cb.Sync(b);Check(Same(b/model,store/model),"B missing the model.");
 Write(a/"Scripts/Main.rb","puts 2\n");auto up=ca.Sync(a);Check(up.uploaded==1&&Read(store/"Scripts/Main.rb")=="puts 2\n","Upload did not reach the server.");
 auto changes=cb.Changes();Check(changes.size()==1&&changes.front()=="Scripts/Main.rb","B was not told about the change.");
 Check(cb.Sync(b).downloaded==1&&Read(b/"Scripts/Main.rb")=="puts 2\n","B did not receive the change.");

 // A new 40 MiB model from B, half uploaded earlier, resumes; A receives it.
 Big(b/"Assets/New.glb",40ull<<20,11);const auto newHash=HashFile(b/"Assets/New.glb");{std::ifstream in(b/"Assets/New.glb",std::ios::binary);std::string half(std::size_t(20ull<<20),'\0');in.read(half.data(),std::streamsize(half.size()));Write(store/".e999collab/incoming"/(HashText(newHash)+".part"),half);}
 auto added=cb.Sync(b);Check(added.uploaded==1&&added.bytesUp<=(21ull<<20)&&Same(store/"Assets/New.glb",b/"Assets/New.glb"),"Upload did not resume.");Check(ca.Sync(a).downloaded==1&&Same(a/"Assets/New.glb",b/"Assets/New.glb"),"A missing the new model.");

 // Both edit the scene: the first upload wins, the other keeps theirs beside it and shares it as a copy.
 Write(a/L"게임.e999project","scene A\n");Write(b/L"게임.e999project","scene B\n");ca.Sync(a);auto clash=cb.Sync(b);
 Check(clash.conflicts.size()==1&&Read(b/L"게임.e999project")=="scene A\n"&&Read(b/L"게임 (mine).e999project")=="scene B\n","Conflict handling.");
 cb.Sync(b);Check(Read(store/L"게임 (mine).e999project")=="scene B\n","The kept copy was not shared.");

 // Deletes travel; an edit beats a delete.
 ca.Sync(a);fs::remove(a/"Assets/New.glb");ca.Sync(a);Check(!fs::exists(store/"Assets/New.glb"),"Delete did not reach the server.");Check(cb.Sync(b).deleted==1&&!fs::exists(b/"Assets/New.glb"),"Delete did not reach B.");
 fs::remove(a/"Scripts/Main.rb");Write(b/"Scripts/Main.rb","puts 3\n");cb.Sync(b);auto revived=ca.Sync(a);Check(Read(a/"Scripts/Main.rb")=="puts 3\n"&&Read(store/"Scripts/Main.rb")=="puts 3\n","Edit lost to a delete.");

 // A restarted server finds everything again (hash cache), clients reconnect.
 ca.Close();cb.Close();server.Stop();Server again(options);again.Start();Check(again.Files().size()==server.Files().size(),"Restarted server lost files.");
 Client cc;cc.Connect("127.0.0.1",again.Port(),"room-key");Check(cc.Sync(a).failed.empty(),"Sync after restart failed.");cc.Close();again.Stop();

 // Upload limit: 80 Mbps = 10 MB/s, so 30 MiB takes about 3 s instead of a fraction of one.
 {const auto limited=root/L"제한";Big(limited/"Assets/L.glb",30ull<<20,3);Server::Options o=options;o.root=limited;o.limitMbps=80;Server slow(o);slow.Start();Client c;c.Connect("127.0.0.1",slow.Port(),"room-key");
  auto s0=std::chrono::steady_clock::now();c.Sync(root/L"제한 받기");auto took=std::chrono::duration<double>(std::chrono::steady_clock::now()-s0).count();Check(took>2.6&&took<8,"Limit not applied: "+std::to_string(took)+" s");std::cout<<"30 MiB at 80 Mbps: "<<took<<" s\n";c.Close();slow.Stop();}
 std::cout<<"Collaboration: resumed transfers, limit, sync both ways, conflicts, deletes, restart and refusals passed.\n";return 0;
 }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
