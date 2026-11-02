#include "CollabClient.h"
#include <chrono>
#include <fstream>
#include <set>
#include <sstream>
#include <stdexcept>
namespace e999::collab {
namespace {
std::filesystem::path State(const std::filesystem::path& folder){return folder/".e999collab";}
// path -> hash both sides agreed on at the last sync.
std::map<std::string,Hash> LoadBase(const std::filesystem::path& folder){std::map<std::string,Hash> base;std::ifstream in(State(folder)/"base.txt",std::ios::binary);std::string line;while(std::getline(in,line)){if(line.size()<66||line[64]!=' ')continue;Hash hash;if(HashFromText(line.substr(0,64),hash))base[line.substr(65)]=hash;}return base;}
void SaveBase(const std::filesystem::path& folder,const std::map<std::string,Hash>& base){std::filesystem::create_directories(State(folder));const auto file=State(folder)/"base.txt";auto temporary=file;temporary+=L".tmp";{std::ofstream out(temporary,std::ios::binary|std::ios::trunc);for(auto& [path,hash]:base)out<<HashText(hash)<<' '<<path<<'\n';if(!out)throw std::runtime_error("Cannot record the sync state.");}Replace(temporary,file);}
std::string Message(const std::string& payload){try{Reader in(payload);return in.Text();}catch(const std::exception&){return "Server error.";}}
// "Assets/Tree.glb" -> "Assets/Tree (mine).glb", numbered when that exists too.
std::filesystem::path Mine(const std::filesystem::path& file){for(int i=1;;++i){auto name=file.stem().wstring()+(i==1?L" (mine)":L" (mine "+std::to_wstring(i)+L")")+file.extension().wstring();auto candidate=file.parent_path()/name;if(!std::filesystem::exists(candidate))return candidate;}}
bool Unchanged(const std::filesystem::path& file,const Entry& scanned){std::error_code e;if(!std::filesystem::exists(file,e))return false;return std::filesystem::file_size(file,e)==scanned.size&&std::int64_t(std::filesystem::last_write_time(file,e).time_since_epoch().count())==scanned.time;}
}
void Client::Connect(const std::string& host,std::uint16_t port,const std::string& key){
 Close();m_Socket=Socket::Connect(host,port);m_Socket.Timeout(120000);
 m_Socket.Send(Type::Hello,Writer().U32(Version).bytes);auto [type,payload]=m_Socket.Receive();if(type==Type::Error){Close();throw std::runtime_error(Message(payload));}
 if(type!=Type::Challenge){Close();throw std::runtime_error("This is not an Engine999 collaboration server.");}
 m_Socket.Send(Type::Auth,Writer().Digest(Hmac(key,payload)).bytes);auto reply=m_Socket.Receive();if(reply.first!=Type::Welcome){Close();throw std::runtime_error(reply.first==Type::Error?Message(reply.second):"The server refused the connection.");}}
void Client::Close(){m_Socket=Socket();}
// A lost connection closes the client, so Sync stops instead of failing file after file.
void Client::Send(Type type,const std::string& payload){if(!Connected())throw std::runtime_error("Not connected to the collaboration server.");try{m_Socket.Send(type,payload);}catch(...){Close();throw;}}
std::pair<Type,std::string> Client::Next(){try{for(;;){auto frame=m_Socket.Receive();if(frame.first!=Type::Changed)return frame;Reader in(frame.second);m_Changed.push_back(in.Text());}}catch(...){Close();throw;}}
std::pair<Type,std::string> Client::Request(Type type,const std::string& payload){Send(type,payload);return Next();}
Manifest Client::Remote(){auto [type,payload]=Request(Type::ManifestRequest);if(type!=Type::Manifest)throw std::runtime_error(Message(payload));Reader in(payload);Manifest files;for(auto count=in.U32();count--;){auto path=in.Text();Entry entry;entry.size=in.U64();entry.hash=in.Digest();files[path]=entry;}return files;}
std::vector<std::string> Client::Changes(){auto [type,payload]=Request(Type::Ping);if(type!=Type::Pong)throw std::runtime_error(Message(payload));return std::exchange(m_Changed,{});}
void Client::Download(const std::filesystem::path& folder,const std::string& path,const Entry& entry,Result& result,const Progress& progress){
 const auto target=Resolve(folder,path);std::filesystem::create_directories(State(folder)/"parts");const auto part=State(folder)/"parts"/(HashText(entry.hash)+".part");
 std::error_code e;std::uint64_t at=std::filesystem::file_size(part,e);if(e||at>entry.size){at=0;std::filesystem::remove(part,e);}
 {std::ofstream out(part,std::ios::binary|std::ios::app);if(!out)throw std::runtime_error("Cannot write "+path+".");
  while(at<entry.size){const auto length=std::uint32_t(std::min<std::uint64_t>(Chunk,entry.size-at));auto [type,payload]=Request(Type::Read,Writer().Text(path).Digest(entry.hash).U64(at).U32(length).bytes);
   if(type!=Type::Data)throw std::runtime_error(Message(payload)=="changed"?path+" changed on the server during the sync.":Message(payload));if(payload.empty())throw std::runtime_error(path+" is shorter on the server than announced.");
   out.write(payload.data(),std::streamsize(payload.size()));out.flush();if(!out)throw std::runtime_error("Cannot write "+path+".");at+=payload.size();result.bytesDown+=payload.size();if(progress)progress(path,at,entry.size);}}
 if(HashFile(part)!=entry.hash){std::filesystem::remove(part);throw std::runtime_error(path+" arrived damaged; sync again.");}
 Replace(part,target);++result.downloaded;}
bool Client::Upload(const std::filesystem::path& folder,const std::string& path,const Entry& entry,const Hash& base,Result& result,const Progress& progress){
 auto [type,payload]=Request(Type::PutBegin,Writer().Text(path).U64(entry.size).Digest(entry.hash).Digest(base).bytes);
 if(type==Type::PutDone)return true;if(type==Type::Conflict)return false;if(type!=Type::PutReady)throw std::runtime_error(Message(payload));
 std::uint64_t at=Reader(payload).U64();std::ifstream in(Resolve(folder,path),std::ios::binary);in.seekg(std::streamoff(at));std::string block(Chunk,'\0');
 while(at<entry.size){in.read(block.data(),std::streamsize(std::min<std::uint64_t>(Chunk,entry.size-at)));const auto got=std::size_t(in.gcount());if(!got)throw std::runtime_error(path+" changed while uploading; sync again.");
  Send(Type::PutData,block.substr(0,got));at+=got;result.bytesUp+=got;if(progress)progress(path,at,entry.size);}
 auto reply=Next();if(reply.first==Type::Conflict)return false;if(reply.first!=Type::PutDone)throw std::runtime_error(Message(reply.second));++result.uploaded;return true;}
Client::Result Client::Sync(const std::filesystem::path& folder,const Progress& progress){
 Result result;auto base=LoadBase(folder);const auto local=Scan(folder,State(folder)/"hashes.txt");const auto remote=Remote();
 std::set<std::string> paths;for(auto& m:{&local,&remote})for(auto& [path,entry]:*m)paths.insert(path);for(auto& [path,hash]:base)paths.insert(path);
 auto saved=std::chrono::steady_clock::now();
 auto record=[&](const std::string& path,const Entry* entry){if(entry)base[path]=entry->hash;else base.erase(path);if(std::chrono::steady_clock::now()-saved>std::chrono::seconds(1)){SaveBase(folder,base);saved=std::chrono::steady_clock::now();}};
 for(const auto& path:paths){
  const auto l=local.find(path);const auto r=remote.find(path);const auto b=base.find(path);
  const Entry* L=l==local.end()?nullptr:&l->second;const Entry* R=r==remote.end()?nullptr:&r->second;const Hash B=b==base.end()?Hash{}:b->second;const bool hasBase=b!=base.end();
  try{
   if(L&&R&&L->hash==R->hash){record(path,R);continue;}
   if(!L&&!R){record(path,nullptr);continue;}
   const bool localChanged=L?(!hasBase||L->hash!=B):hasBase;const bool remoteChanged=R?(!hasBase||R->hash!=B):hasBase;
   const auto file=Resolve(folder,path);
   if(!localChanged||(remoteChanged&&R)){
    // Only the server changed, or both did and the server still has the file: take the server's.
    if(localChanged&&L){std::filesystem::rename(file,Mine(file));result.conflicts.push_back(path);}
    else if(L&&!Unchanged(file,*L)){result.failed.push_back(path+": edited during the sync");continue;}
    if(R)Download(folder,path,*R,result,progress);else{std::filesystem::remove(file);++result.deleted;}
    record(path,R);continue;}
   // Only this folder changed, or the server deleted what was edited here: the edit wins.
   if(L){if(!Upload(folder,path,*L,R?R->hash:Hash{},result,progress)){result.failed.push_back(path+": changed on the server meanwhile, sync again");continue;}record(path,L);continue;}
   auto [type,payload]=Request(Type::Delete,Writer().Text(path).Digest(R->hash).bytes);if(type==Type::Conflict){result.failed.push_back(path+": changed on the server meanwhile, sync again");continue;}if(type!=Type::Done)throw std::runtime_error(Message(payload));++result.deleted;record(path,nullptr);
  }catch(const std::runtime_error& e){if(!Connected())throw;result.failed.push_back(path+": "+e.what());}}
 SaveBase(folder,base);return result;}
}
