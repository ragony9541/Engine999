#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "GameNetwork.h"
#include <winsock2.h>
#include <ws2tcpip.h>
#include <algorithm>
#include <chrono>
#include <cstring>
#include <deque>
#include <map>
#include <mutex>
#include <stdexcept>
namespace e999 {
namespace {
constexpr std::uint32_t Magic=0x324e3945; // "E9N2"
enum Type:std::uint8_t{Hello=1,Welcome,Reject,Unreliable,Reliable,Ack,Ping,Bye};
#pragma pack(push,1)
struct Header{std::uint32_t magic;std::uint8_t type,padding[3];std::uint32_t sequence,sender;};
#pragma pack(pop)
static_assert(sizeof(Header)==16);
double Now(){return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();}
// Winsock is process-wide and reference counted.
struct Winsock{Winsock(){WSADATA data;if(WSAStartup(MAKEWORD(2,2),&data))throw std::runtime_error("Winsock initialization failed.");}~Winsock(){WSACleanup();}};
bool SameAddress(const sockaddr_in& a,const sockaddr_in& b){return a.sin_addr.s_addr==b.sin_addr.s_addr&&a.sin_port==b.sin_port;}
}
struct GameNetwork::Impl{
 struct Outgoing{std::uint32_t sequence;std::string data;double sent=0;};
 struct Peer{std::uint32_t id=0;sockaddr_in address{};double heard=0,sent=0;std::uint32_t nextSend=1,nextExpected=1;std::deque<Outgoing> unacked;std::map<std::uint32_t,std::string> early;};
 Winsock winsock;SOCKET socket=INVALID_SOCKET;bool host=false,connecting=false,connected=false;std::uint32_t localId=0,nextId=1;unsigned maxPeers=8;
 std::map<std::uint32_t,Peer> peers;std::vector<Event> events;double timeout=5,connectStarted=0,lastHello=0;float loss=0;std::uint32_t random=0x9E3779B9u;std::uint64_t sent=0,resent=0;
 ~Impl(){if(socket!=INVALID_SOCKET)closesocket(socket);}
 void Open(const sockaddr_in& bind){socket=::socket(AF_INET,SOCK_DGRAM,IPPROTO_UDP);if(socket==INVALID_SOCKET)throw std::runtime_error("UDP socket creation failed.");u_long nonBlocking=1;ioctlsocket(socket,FIONBIO,&nonBlocking);
  // Windows reports ICMP port-unreachable as WSAECONNRESET on the next recvfrom; ignore it.
  BOOL report=FALSE;DWORD bytes=0;WSAIoctl(socket,_WSAIOW(IOC_VENDOR,12),&report,sizeof(report),nullptr,0,&bytes,nullptr,nullptr);
  if(::bind(socket,reinterpret_cast<const sockaddr*>(&bind),sizeof(bind))==SOCKET_ERROR){closesocket(socket);socket=INVALID_SOCKET;throw std::runtime_error("UDP port is in use or unavailable.");}}
 void Raw(const sockaddr_in& to,Type type,std::uint32_t sequence,const std::string& payload={}){
  ++sent;random^=random<<13;random^=random>>17;random^=random<<5;if(loss>0&&float(random&0xffffff)/16777216.f<loss)return;
  std::string packet(sizeof(Header)+payload.size(),'\0');Header header{Magic,type,{},sequence,localId};std::memcpy(packet.data(),&header,sizeof(header));std::memcpy(packet.data()+sizeof(header),payload.data(),payload.size());
  sendto(socket,packet.data(),int(packet.size()),0,reinterpret_cast<const sockaddr*>(&to),sizeof(to));}
 void Lost(std::uint32_t id){if(peers.erase(id))events.push_back({Event::Kind::Disconnected,id,{}});if(!host){connected=connecting=false;}}
 void Deliver(Peer& peer,std::uint32_t sequence,std::string data){
  Raw(peer.address,Ack,sequence);
  if(sequence<peer.nextExpected||sequence>=peer.nextExpected+4096)return;
  peer.early.emplace(sequence,std::move(data));
  for(auto it=peer.early.find(peer.nextExpected);it!=peer.early.end();it=peer.early.find(peer.nextExpected)){events.push_back({Event::Kind::Message,peer.id,std::move(it->second)});peer.early.erase(it);++peer.nextExpected;}}
 Peer* FindAddress(const sockaddr_in& from){for(auto& pair:peers)if(SameAddress(pair.second.address,from))return &pair.second;return nullptr;}
 void Receive(double now){
  char buffer[2048];
  for(;;){sockaddr_in from{};int length=sizeof(from);int bytes=recvfrom(socket,buffer,sizeof(buffer),0,reinterpret_cast<sockaddr*>(&from),&length);if(bytes==SOCKET_ERROR)break;
   if(bytes<int(sizeof(Header)))continue;Header header;std::memcpy(&header,buffer,sizeof(header));if(header.magic!=Magic)continue;std::string payload(buffer+sizeof(header),buffer+bytes);
   auto* peer=FindAddress(from);
   if(host){
    if(header.type==Hello){if(!peer){if(peers.size()>=maxPeers){Raw(from,Reject,0);continue;}const auto id=nextId++;auto& added=peers[id];added.id=id;added.address=from;added.heard=now;peer=&added;events.push_back({Event::Kind::Connected,id,{}});}Raw(from,Welcome,peer->id);peer->sent=now;continue;}
    if(!peer)continue;
   }else{
    if(!peer||header.sender!=HostId)continue;
    if(header.type==Welcome){if(connecting){connecting=false;connected=true;localId=header.sequence;events.push_back({Event::Kind::Connected,HostId,{}});}peer->heard=now;continue;}
    if(header.type==Reject){events.push_back({Event::Kind::Disconnected,HostId,"full"});peers.clear();connecting=connected=false;return;}
    if(connecting)continue;
   }
   peer->heard=now;
   switch(header.type){
    case Unreliable:events.push_back({Event::Kind::Message,peer->id,std::move(payload)});break;
    case Reliable:Deliver(*peer,header.sequence,std::move(payload));break;
    case Ack:{auto& queue=peer->unacked;queue.erase(std::remove_if(queue.begin(),queue.end(),[&](const Outgoing& o){return o.sequence==header.sequence;}),queue.end());break;}
    case Bye:Lost(peer->id);break;
    default:break;
   }
  }
 }
 void Queue(Peer& peer,const std::string& data,bool reliable,double now){
  if(!reliable){Raw(peer.address,Unreliable,0,data);peer.sent=now;return;}
  if(peer.unacked.size()>=4096)throw std::runtime_error("Network peer is not acknowledging reliable messages (4096 pending).");
  peer.unacked.push_back({peer.nextSend++,data,now});Raw(peer.address,Reliable,peer.unacked.back().sequence,data);peer.sent=now;}
};
GameNetwork::GameNetwork():m_Impl(std::make_unique<Impl>()){}
GameNetwork::~GameNetwork(){if(m_Impl&&m_Impl->socket!=INVALID_SOCKET)Close();}
void GameNetwork::Host(std::uint16_t port,unsigned maxPeers,const std::string& bind){
 auto& n=*m_Impl;if(n.socket!=INVALID_SOCKET)throw std::runtime_error("Network is already active; close it first.");if(maxPeers<1||maxPeers>MaxPeers)throw std::invalid_argument("Host max peers must be 1..32.");
 sockaddr_in address{};address.sin_family=AF_INET;address.sin_port=htons(port);if(inet_pton(AF_INET,bind.c_str(),&address.sin_addr)!=1)throw std::invalid_argument("Host bind address must be an IPv4 address.");
 n.Open(address);n.host=true;n.connected=true;n.localId=HostId;n.maxPeers=maxPeers;n.nextId=1;
}
void GameNetwork::Connect(const std::string& address,std::uint16_t port){
 auto& n=*m_Impl;if(n.socket!=INVALID_SOCKET)throw std::runtime_error("Network is already active; close it first.");if(!port)throw std::invalid_argument("Connect needs a port 1..65535.");
 addrinfo hints{};hints.ai_family=AF_INET;hints.ai_socktype=SOCK_DGRAM;addrinfo* found=nullptr;if(getaddrinfo(address.c_str(),nullptr,&hints,&found)||!found)throw std::runtime_error("Cannot resolve host "+address+".");
 sockaddr_in target=*reinterpret_cast<sockaddr_in*>(found->ai_addr);freeaddrinfo(found);target.sin_port=htons(port);
 sockaddr_in local{};local.sin_family=AF_INET;n.Open(local);n.host=false;n.connecting=true;n.localId=Everyone;
 auto& server=n.peers[HostId];server.id=HostId;server.address=target;const double now=Now();server.heard=now;n.connectStarted=now;n.lastHello=now;n.Raw(target,Hello,0);
}
void GameNetwork::Send(std::uint32_t peer,const std::string& data,bool reliable){
 auto& n=*m_Impl;if(data.size()>MaxMessage)throw std::invalid_argument("Network messages are limited to 1200 bytes.");if(!n.connected)throw std::runtime_error("Network is not connected.");const double now=Now();
 if(peer==Everyone){for(auto& pair:n.peers)n.Queue(pair.second,data,reliable,now);return;}
 auto found=n.peers.find(peer);if(found==n.peers.end())throw std::invalid_argument("Unknown network peer "+std::to_string(peer)+".");n.Queue(found->second,data,reliable,now);
}
void GameNetwork::Disconnect(std::uint32_t peer){auto& n=*m_Impl;auto found=n.peers.find(peer);if(found==n.peers.end())return;n.Raw(found->second.address,Bye,0);n.Lost(peer);}
void GameNetwork::Close(){auto& n=*m_Impl;if(n.socket==INVALID_SOCKET)return;for(auto& pair:n.peers)for(int i=0;i<3;++i)n.Raw(pair.second.address,Bye,0);Abandon();}
void GameNetwork::Abandon(){auto& n=*m_Impl;if(n.socket!=INVALID_SOCKET)closesocket(n.socket);n.socket=INVALID_SOCKET;n.peers.clear();n.host=n.connected=n.connecting=false;}
void GameNetwork::Update(){
 auto& n=*m_Impl;if(n.socket==INVALID_SOCKET)return;const double now=Now();n.Receive(now);
 if(n.connecting){if(now-n.connectStarted>n.timeout){n.events.push_back({Event::Kind::Disconnected,HostId,"timeout"});Abandon();return;}if(now-n.lastHello>.25){n.lastHello=now;n.Raw(n.peers.at(HostId).address,Hello,0);}return;}
 std::vector<std::uint32_t> silent;
 for(auto& pair:n.peers){auto& peer=pair.second;if(now-peer.heard>n.timeout){silent.push_back(peer.id);continue;}
  for(auto& message:peer.unacked)if(now-message.sent>.12){n.Raw(peer.address,Reliable,message.sequence,message.data);message.sent=now;peer.sent=now;++n.resent;}
  if(now-peer.sent>.5){n.Raw(peer.address,Ping,0);peer.sent=now;}}
 for(auto id:silent)n.Lost(id);
 // A client that lost its host releases the socket so the script can connect again.
 if(!n.host&&!n.connecting&&n.peers.empty())Abandon();
}
std::vector<GameNetwork::Event> GameNetwork::TakeEvents(){std::vector<Event> events;events.swap(m_Impl->events);return events;}
bool GameNetwork::Active()const{return m_Impl->socket!=INVALID_SOCKET;}
bool GameNetwork::IsHost()const{return m_Impl->host;}
bool GameNetwork::Connected()const{return m_Impl->connected;}
std::uint32_t GameNetwork::LocalId()const{return m_Impl->localId;}
std::uint16_t GameNetwork::Port()const{if(m_Impl->socket==INVALID_SOCKET)return 0;sockaddr_in address{};int length=sizeof(address);getsockname(m_Impl->socket,reinterpret_cast<sockaddr*>(&address),&length);return ntohs(address.sin_port);}
std::vector<std::uint32_t> GameNetwork::Peers()const{std::vector<std::uint32_t> ids;if(m_Impl->connected)for(auto& pair:m_Impl->peers)ids.push_back(pair.first);return ids;}
void GameNetwork::SetPacketLoss(float fraction){m_Impl->loss=std::clamp(fraction,0.f,.95f);}
void GameNetwork::SetTimeout(double seconds){if(!(seconds>=.1&&seconds<=600))throw std::invalid_argument("Network timeout must be 0.1..600 s.");m_Impl->timeout=seconds;}
std::uint64_t GameNetwork::PacketsSent()const{return m_Impl->sent;}
std::uint64_t GameNetwork::PacketsResent()const{return m_Impl->resent;}
}
