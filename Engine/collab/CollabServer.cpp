#define NOMINMAX
#include "CollabServer.h"
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <atomic>
#include <chrono>
#include <fstream>
#include <list>
#include <mutex>
#include <stdexcept>
#include <thread>
namespace e999::collab {
namespace {
using Clock=std::chrono::steady_clock;
// Spaces sends so their average stays under the limit; every client waits in the same queue.
class Limiter {
public:explicit Limiter(double mbps):m_BytesPerSecond(mbps>0?mbps*125000.0:0){}
 void Take(std::size_t bytes){if(m_BytesPerSecond<=0)return;Clock::time_point start;{std::lock_guard lock(m_Mutex);const auto now=Clock::now();start=std::max(now,m_Next);m_Next=start+std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(double(bytes)/m_BytesPerSecond));}std::this_thread::sleep_until(start);}
private:double m_BytesPerSecond;std::mutex m_Mutex;Clock::time_point m_Next=Clock::now();};
bool Equal(const Hash& a,const Hash& b){unsigned char diff=0;for(std::size_t i=0;i<a.size();++i)diff|=a[i]^b[i];return diff==0;}
}
struct Server::Impl {
 Options options;Manifest files;mutable std::mutex mutex;Limiter limiter;Socket listener;std::thread acceptor;std::atomic<bool> running{false};std::uint16_t port=0;std::uint32_t nextId=1;
 struct Peer {Socket socket;std::mutex send;std::thread thread;std::uint32_t id=0;std::atomic<bool> done{false};bool ready=false;};
 std::list<Peer> peers; // guarded by mutex
 explicit Impl(Options o):options(std::move(o)),limiter(options.limitMbps){}
 std::filesystem::path State()const{return options.root/".e999collab";}
 Hash Current(const std::string& path)const{auto it=files.find(path);return it==files.end()?Hash{}:it->second.hash;}
 void Broadcast(std::uint32_t from,const std::string& path,const Entry* entry){Writer w;w.Text(path).U64(entry?entry->size:0).Digest(entry?entry->hash:Hash{});std::lock_guard lock(mutex);for(auto& peer:peers)if(peer.id!=from&&peer.ready&&!peer.done){std::lock_guard send(peer.send);try{peer.socket.Send(Type::Changed,w.bytes);}catch(const std::exception&){peer.socket.Shutdown();}}}
 void Serve(Peer& peer){
  auto send=[&](Type type,const std::string& payload={}){std::lock_guard lock(peer.send);peer.socket.Send(type,payload);};
  auto error=[&](const std::string& text){send(Type::Error,Writer().Text(text).bytes);};
  peer.socket.Timeout(10*60*1000);std::string nonce;bool authed=false;
  struct Upload {std::string path;std::filesystem::path part;std::uint64_t size=0,at=0;Hash hash{},base{};std::ofstream out;} upload;bool uploading=false;
  // Appends data; once everything arrived the file is checked and becomes the shared version.
  auto receive=[&](const std::string& data){if(upload.at+data.size()>upload.size){uploading=false;error("Upload larger than announced.");return;}
   upload.out.write(data.data(),std::streamsize(data.size()));upload.at+=data.size();if(upload.at<upload.size)return;upload.out.close();uploading=false;
   if(HashFile(upload.part)!=upload.hash){std::filesystem::remove(upload.part);error("Upload damaged in transit; sync again.");return;}
   Entry entry;entry.size=upload.size;entry.hash=upload.hash;
   {std::lock_guard lock(mutex);if(!Equal(Current(upload.path),upload.base)){send(Type::Conflict);return;}Replace(upload.part,Resolve(options.root,upload.path));files[upload.path]=entry;}
   Broadcast(peer.id,upload.path,&entry);send(Type::PutDone);};
  for(;;){auto [type,payload]=peer.socket.Receive();Reader in(payload);
   if(!authed){
    if(type==Type::Hello){if(in.U32()!=Version){error("This server runs a different Engine999 version.");return;}nonce=RandomBytes(32);send(Type::Challenge,nonce);continue;}
    if(type==Type::Auth&&!nonce.empty()){const auto answer=in.Digest();if(!Equal(answer,Hmac(options.key,nonce))){error("Wrong room key.");return;}authed=true;{std::lock_guard lock(mutex);peer.ready=true;}send(Type::Welcome,Writer().U32(peer.id).bytes);continue;}
    error("Sign in first.");return;}
   try{
    switch(type){
    case Type::Ping:send(Type::Pong);break;
    case Type::ManifestRequest:{Writer w;std::lock_guard lock(mutex);w.U32(std::uint32_t(files.size()));for(auto& [path,entry]:files)w.Text(path).U64(entry.size).Digest(entry.hash);send(Type::Manifest,w.bytes);break;}
    case Type::Read:{const auto path=in.Text();const auto hash=in.Digest();const auto offset=in.U64();const auto length=std::min(in.U32(),Chunk);const auto file=Resolve(options.root,path);
     {std::lock_guard lock(mutex);auto it=files.find(path);if(it==files.end()||!Equal(it->second.hash,hash)){error("changed");break;}if(offset>it->second.size){error("Read past the end.");break;}}
     std::string data;{std::ifstream source(file,std::ios::binary);source.seekg(std::streamoff(offset));data.resize(length);source.read(data.data(),length);data.resize(std::size_t(source.gcount()));}
     limiter.Take(data.size());send(Type::Data,data);break;}
    case Type::PutBegin:{upload=Upload{};upload.path=in.Text();upload.size=in.U64();upload.hash=in.Digest();upload.base=in.Digest();Resolve(options.root,upload.path);if(!Shared(upload.path)){error("This file stays local.");break;}
     {std::lock_guard lock(mutex);const auto current=Current(upload.path);if(Equal(current,upload.hash)){send(Type::PutDone);break;}if(!Equal(current,upload.base)){send(Type::Conflict);break;}}
     std::filesystem::create_directories(State()/"incoming");upload.part=State()/"incoming"/(HashText(upload.hash)+".part");std::error_code e;auto have=std::filesystem::file_size(upload.part,e);if(e||have>upload.size){have=0;std::filesystem::remove(upload.part,e);}
     upload.at=have;upload.out.open(upload.part,std::ios::binary|std::ios::app);if(!upload.out)throw std::runtime_error("Cannot store the upload.");uploading=true;send(Type::PutReady,Writer().U64(upload.at).bytes);
     if(upload.at==upload.size)receive({});break;}
    case Type::PutData:if(!uploading){error("No upload in progress.");break;}receive(in.Rest());break;
    case Type::Delete:{const auto path=in.Text();const auto base=in.Digest();const auto file=Resolve(options.root,path);
     {std::lock_guard lock(mutex);if(!files.count(path)){send(Type::Done);break;}if(!Equal(Current(path),base)){send(Type::Conflict);break;}std::filesystem::remove(file);files.erase(path);}
     Broadcast(peer.id,path,nullptr);send(Type::Done);break;}
    default:error("Unknown request.");return;}
   }catch(const std::runtime_error& e){error(e.what());}}}
};
Server::Server(Options options):m_Impl(std::make_unique<Impl>(std::move(options))){if(m_Impl->options.key.empty())throw std::runtime_error("The room needs a key.");}
Server::~Server(){Stop();}
void Server::Start(){
 auto& d=*m_Impl;Startup();d.files=Scan(d.options.root,d.State()/"hashes.txt");
 SOCKET s=socket(AF_INET,SOCK_STREAM,IPPROTO_TCP);if(s==INVALID_SOCKET)throw std::runtime_error("Cannot open the server socket.");d.listener=Socket(std::uintptr_t(s));
 sockaddr_in address{};address.sin_family=AF_INET;address.sin_port=htons(d.options.port);if(inet_pton(AF_INET,d.options.bind.c_str(),&address.sin_addr)!=1)throw std::runtime_error("Invalid bind address.");
 BOOL exclusive=TRUE;setsockopt(s,SOL_SOCKET,SO_EXCLUSIVEADDRUSE,reinterpret_cast<const char*>(&exclusive),sizeof exclusive);
 if(bind(s,reinterpret_cast<sockaddr*>(&address),sizeof address)||listen(s,SOMAXCONN))throw std::runtime_error("Port "+std::to_string(d.options.port)+" is already in use.");
 int length=sizeof address;getsockname(s,reinterpret_cast<sockaddr*>(&address),&length);d.port=ntohs(address.sin_port);d.running=true;
 d.acceptor=std::thread([&d]{while(d.running){SOCKET c=accept(SOCKET(d.listener.Handle()),nullptr,nullptr);if(c==INVALID_SOCKET){if(!d.running)return;continue;}
  BOOL on=TRUE;setsockopt(c,IPPROTO_TCP,TCP_NODELAY,reinterpret_cast<const char*>(&on),sizeof on);
  std::lock_guard lock(d.mutex);for(auto it=d.peers.begin();it!=d.peers.end();)if(it->done){it->thread.join();it=d.peers.erase(it);}else ++it;
  if(d.peers.size()>=d.options.maxClients){Socket refused{std::uintptr_t(c)};try{refused.Send(Type::Error,Writer().Text("The room is full.").bytes);}catch(...){}continue;}
  auto& peer=d.peers.emplace_back();peer.socket=Socket(std::uintptr_t(c));peer.id=d.nextId++;
  peer.thread=std::thread([&d,&peer]{try{d.Serve(peer);}catch(const std::exception&){}{std::lock_guard lock(d.mutex);peer.ready=false;}peer.socket.Shutdown();peer.done=true;});}});}
void Server::Stop(){auto& d=*m_Impl;if(!d.running.exchange(false))return;d.listener.Shutdown();d.listener=Socket();if(d.acceptor.joinable())d.acceptor.join();
 {std::lock_guard lock(d.mutex);for(auto& peer:d.peers)peer.socket.Shutdown();}for(auto& peer:d.peers)if(peer.thread.joinable())peer.thread.join();d.peers.clear();}
std::uint16_t Server::Port()const{return m_Impl->port;}
std::size_t Server::Clients()const{std::lock_guard lock(m_Impl->mutex);std::size_t count=0;for(auto& peer:m_Impl->peers)if(peer.ready&&!peer.done)++count;return count;}
Manifest Server::Files()const{std::lock_guard lock(m_Impl->mutex);return m_Impl->files;}
}
