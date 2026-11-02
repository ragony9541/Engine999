#define NOMINMAX
#include "CollabProtocol.h"
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <bcrypt.h>
#include <algorithm>
#include <chrono>
#include <fstream>
#include <mutex>
#include <sstream>
#include <stdexcept>
#include <thread>
#include <vector>
namespace e999::collab {
namespace {
class Sha {
public:explicit Sha(const std::string& key={}){if(BCryptOpenAlgorithmProvider(&m_Algorithm,BCRYPT_SHA256_ALGORITHM,nullptr,key.empty()?0:BCRYPT_ALG_HANDLE_HMAC_FLAG)||BCryptCreateHash(m_Algorithm,&m_Hash,nullptr,0,key.empty()?nullptr:PUCHAR(key.data()),ULONG(key.size()),0))throw std::runtime_error("SHA-256 is unavailable.");}
 ~Sha(){if(m_Hash)BCryptDestroyHash(m_Hash);if(m_Algorithm)BCryptCloseAlgorithmProvider(m_Algorithm,0);}
 void Add(const void* data,std::size_t size){if(BCryptHashData(m_Hash,PUCHAR(data),ULONG(size),0))throw std::runtime_error("SHA-256 failed.");}
 Hash Finish(){Hash out{};if(BCryptFinishHash(m_Hash,out.data(),ULONG(out.size()),0))throw std::runtime_error("SHA-256 failed.");return out;}
private:BCRYPT_ALG_HANDLE m_Algorithm=nullptr;BCRYPT_HASH_HANDLE m_Hash=nullptr;};
bool Reserved(std::string part){std::transform(part.begin(),part.end(),part.begin(),[](unsigned char c){return char(toupper(c));});part=part.substr(0,part.find('.'));
 static const char* names[]={"CON","PRN","AUX","NUL","COM1","COM2","COM3","COM4","COM5","COM6","COM7","COM8","COM9","LPT1","LPT2","LPT3","LPT4","LPT5","LPT6","LPT7","LPT8","LPT9"};
 return std::any_of(std::begin(names),std::end(names),[&](const char* n){return part==n;});}
std::string Lower(std::string text){std::transform(text.begin(),text.end(),text.begin(),[](unsigned char c){return char(tolower(c));});return text;}
}
std::string HashText(const Hash& hash){static const char digits[]="0123456789abcdef";std::string text;for(auto b:hash){text+=digits[b>>4];text+=digits[b&15];}return text;}
bool HashFromText(const std::string& text,Hash& hash){if(text.size()!=64)return false;for(std::size_t i=0;i<32;++i){auto value=[](char c)->int{return c>='0'&&c<='9'?c-'0':c>='a'&&c<='f'?c-'a'+10:-1;};int high=value(text[i*2]),low=value(text[i*2+1]);if(high<0||low<0)return false;hash[i]=std::uint8_t(high*16+low);}return true;}
bool IsZero(const Hash& hash){return std::all_of(hash.begin(),hash.end(),[](auto b){return b==0;});}
Hash HashFile(const std::filesystem::path& file){std::ifstream in(file,std::ios::binary);if(!in)throw std::runtime_error("Cannot read "+Utf8(file)+".");Sha sha;std::vector<char> block(4u<<20);while(in){in.read(block.data(),std::streamsize(block.size()));if(in.gcount())sha.Add(block.data(),std::size_t(in.gcount()));}if(in.bad())throw std::runtime_error("Cannot read "+Utf8(file)+".");return sha.Finish();}
Hash Hmac(const std::string& key,const std::string& message){Sha sha(key.empty()?std::string(1,'\0'):key);sha.Add(message.data(),message.size());return sha.Finish();}
std::string RandomBytes(std::size_t count){std::string bytes(count,'\0');if(BCryptGenRandom(nullptr,PUCHAR(bytes.data()),ULONG(count),BCRYPT_USE_SYSTEM_PREFERRED_RNG))throw std::runtime_error("No random source.");return bytes;}
std::filesystem::path Wide(const std::string& utf8){if(utf8.empty())return {};int size=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,utf8.data(),int(utf8.size()),nullptr,0);if(size<=0)throw std::runtime_error("Path is not UTF-8.");std::wstring wide(size_t(size),L'\0');MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,utf8.data(),int(utf8.size()),wide.data(),size);return wide;}
std::string Utf8(const std::filesystem::path& path){const auto wide=path.wstring();if(wide.empty())return {};int size=WideCharToMultiByte(CP_UTF8,0,wide.data(),int(wide.size()),nullptr,0,nullptr,nullptr);std::string text(size_t(size),'\0');WideCharToMultiByte(CP_UTF8,0,wide.data(),int(wide.size()),text.data(),size,nullptr,nullptr);return text;}
std::filesystem::path Resolve(const std::filesystem::path& root,const std::string& relative){
 auto bad=[&]{throw std::runtime_error("Refused path: "+relative.substr(0,200));};
 if(relative.empty()||relative.size()>1024||relative.front()=='/')bad();
 for(unsigned char c:relative)if(c<32||c=='\\'||c==':'||c=='*'||c=='?'||c=='"'||c=='<'||c=='>'||c=='|')bad();
 std::size_t start=0;while(start<=relative.size()){auto end=relative.find('/',start);if(end==std::string::npos)end=relative.size();const auto part=relative.substr(start,end-start);if(part.empty()||part=="."||part==".."||part.back()=='.'||part.back()==' '||Reserved(part))bad();start=end+1;}
 const auto path=(root/Wide(relative)).lexically_normal();const auto inside=path.lexically_relative(root.lexically_normal());if(inside.empty()||*inside.begin()==L"..")bad();return path;}
bool Shared(const std::string& relative){const auto first=Lower(relative.substr(0,relative.find('/')));return first!=".git"&&first!=".editor"&&first!=".e999collab"&&!(relative.size()>9&&Lower(relative.substr(relative.size()-9))==".e999part");}
Manifest Scan(const std::filesystem::path& root,const std::filesystem::path& cache){
 Manifest cached;{std::ifstream in(cache,std::ios::binary);std::string line;while(std::getline(in,line)){std::istringstream fields(line);std::string hash;Entry entry;fields>>hash>>entry.size>>entry.time;std::string path;if(fields.get()!=' '||!std::getline(fields,path)||!HashFromText(hash,entry.hash))continue;cached[path]=entry;}}
 Manifest result;std::error_code e;std::filesystem::create_directories(root,e);
 for(auto it=std::filesystem::recursive_directory_iterator(root,std::filesystem::directory_options::skip_permission_denied);it!=std::filesystem::recursive_directory_iterator();++it){
  const auto relative=Utf8(it->path().lexically_relative(root).generic_wstring());if(!Shared(relative)){if(it->is_directory())it.disable_recursion_pending();continue;}
  if(!it->is_regular_file()||it->is_symlink())continue;
  Entry entry;entry.size=it->file_size();entry.time=std::int64_t(it->last_write_time().time_since_epoch().count());
  auto known=cached.find(relative);if(known!=cached.end()&&known->second.size==entry.size&&known->second.time==entry.time)entry.hash=known->second.hash;else entry.hash=HashFile(it->path());
  result[relative]=entry;}
 std::filesystem::create_directories(cache.parent_path(),e);auto temporary=cache;temporary+=L".tmp";{std::ofstream out(temporary,std::ios::binary|std::ios::trunc);for(auto& [path,entry]:result)out<<HashText(entry.hash)<<' '<<entry.size<<' '<<entry.time<<' '<<path<<'\n';}
 MoveFileExW(temporary.c_str(),cache.c_str(),MOVEFILE_REPLACE_EXISTING);return result;}
void Replace(const std::filesystem::path& source,const std::filesystem::path& target){std::filesystem::create_directories(target.parent_path());for(int attempt=0;;++attempt){if(MoveFileExW(source.c_str(),target.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH))return;if(attempt>=40)throw std::runtime_error("Cannot replace "+Utf8(target)+": it is open in another program.");std::this_thread::sleep_for(std::chrono::milliseconds(50));}}
Writer& Writer::U8(std::uint8_t v){bytes+=char(v);return *this;}
Writer& Writer::U32(std::uint32_t v){for(int i=0;i<4;++i)bytes+=char(v>>(i*8));return *this;}
Writer& Writer::U64(std::uint64_t v){for(int i=0;i<8;++i)bytes+=char(v>>(i*8));return *this;}
Writer& Writer::Text(const std::string& text){U32(std::uint32_t(text.size()));bytes+=text;return *this;}
Writer& Writer::Digest(const Hash& hash){bytes.append(reinterpret_cast<const char*>(hash.data()),hash.size());return *this;}
Writer& Writer::Raw(const std::string& raw){bytes+=raw;return *this;}
const char* Reader::Take(std::size_t count){if(m_Bytes.size()-m_At<count)throw std::runtime_error("Malformed collaboration message.");auto at=m_Bytes.data()+m_At;m_At+=count;return at;}
std::uint8_t Reader::U8(){return std::uint8_t(*Take(1));}
std::uint32_t Reader::U32(){auto p=Take(4);std::uint32_t v=0;for(int i=0;i<4;++i)v|=std::uint32_t(std::uint8_t(p[i]))<<(i*8);return v;}
std::uint64_t Reader::U64(){auto p=Take(8);std::uint64_t v=0;for(int i=0;i<8;++i)v|=std::uint64_t(std::uint8_t(p[i]))<<(i*8);return v;}
std::string Reader::Text(){auto size=U32();if(size>4096)throw std::runtime_error("Malformed collaboration message.");return std::string(Take(size),size);}
Hash Reader::Digest(){Hash hash;auto p=Take(32);std::copy(p,p+32,hash.begin());return hash;}
std::string Reader::Rest(){auto size=m_Bytes.size()-m_At;return std::string(Take(size),size);}
void Startup(){static std::once_flag once;std::call_once(once,[]{WSADATA data;if(WSAStartup(MAKEWORD(2,2),&data))throw std::runtime_error("Winsock is unavailable.");});}
Socket::~Socket(){if(m_Handle!=Invalid)closesocket(SOCKET(m_Handle));}
Socket& Socket::operator=(Socket&& other)noexcept{if(this!=&other){if(m_Handle!=Invalid)closesocket(SOCKET(m_Handle));m_Handle=std::exchange(other.m_Handle,Invalid);}return *this;}
Socket Socket::Connect(const std::string& host,std::uint16_t port){
 Startup();addrinfo hints{};hints.ai_family=AF_UNSPEC;hints.ai_socktype=SOCK_STREAM;hints.ai_protocol=IPPROTO_TCP;addrinfo* found=nullptr;
 if(getaddrinfo(host.c_str(),std::to_string(port).c_str(),&hints,&found)||!found)throw std::runtime_error("Cannot find the server "+host+".");
 for(auto* a=found;a;a=a->ai_next){SOCKET s=socket(a->ai_family,a->ai_socktype,a->ai_protocol);if(s==INVALID_SOCKET)continue;if(connect(s,a->ai_addr,int(a->ai_addrlen))==0){freeaddrinfo(found);BOOL on=TRUE;setsockopt(s,IPPROTO_TCP,TCP_NODELAY,reinterpret_cast<const char*>(&on),sizeof on);return Socket(std::uintptr_t(s));}closesocket(s);}
 freeaddrinfo(found);throw std::runtime_error("Cannot connect to "+host+":"+std::to_string(port)+". Check that the server is running and the address is right.");}
void Socket::Send(Type type,const std::string& payload){
 if(payload.size()>MaxPayload)throw std::runtime_error("Collaboration message too large.");std::string frame;frame.reserve(5+payload.size());frame+=char(type);for(int i=0;i<4;++i)frame+=char(std::uint32_t(payload.size())>>(i*8));frame+=payload;
 for(std::size_t sent=0;sent<frame.size();){int n=send(SOCKET(m_Handle),frame.data()+sent,int(std::min<std::size_t>(frame.size()-sent,1u<<20)),0);if(n<=0)throw std::runtime_error("Connection to the collaboration peer was lost.");sent+=std::size_t(n);}}
std::pair<Type,std::string> Socket::Receive(){
 auto exact=[&](char* out,std::size_t size){for(std::size_t got=0;got<size;){int n=recv(SOCKET(m_Handle),out+got,int(std::min<std::size_t>(size-got,1u<<20)),0);if(n<=0)throw std::runtime_error("Connection to the collaboration peer was lost.");got+=std::size_t(n);}};
 char header[5];exact(header,5);std::uint32_t size=0;for(int i=0;i<4;++i)size|=std::uint32_t(std::uint8_t(header[1+i]))<<(i*8);if(size>MaxPayload)throw std::runtime_error("Collaboration message too large.");
 std::string payload(size,'\0');if(size)exact(payload.data(),size);return {Type(std::uint8_t(header[0])),std::move(payload)};}
void Socket::Timeout(unsigned milliseconds){DWORD value=milliseconds;setsockopt(SOCKET(m_Handle),SOL_SOCKET,SO_RCVTIMEO,reinterpret_cast<const char*>(&value),sizeof value);setsockopt(SOCKET(m_Handle),SOL_SOCKET,SO_SNDTIMEO,reinterpret_cast<const char*>(&value),sizeof value);}
void Socket::Shutdown(){if(m_Handle!=Invalid)shutdown(SOCKET(m_Handle),SD_BOTH);}
}
