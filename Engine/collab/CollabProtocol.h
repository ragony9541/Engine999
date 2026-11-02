#pragma once
// Project collaboration, stage 1: a server keeps the shared copy of a project folder and clients sync
// their folder with it over TCP. Files are identified by SHA-256 and move in 1 MiB chunks that resume
// after a dropped connection, so multi-GB models are sent once and only changed files move later.
// The room key never crosses the wire (HMAC challenge), but file contents are not encrypted: use it on
// a LAN or over a VPN such as Tailscale.
#include <array>
#include <cstdint>
#include <filesystem>
#include <map>
#include <string>
#include <utility>
namespace e999::collab {
using Hash=std::array<std::uint8_t,32>;
constexpr std::uint32_t Version=1;constexpr std::uint16_t DefaultPort=47999;constexpr std::uint32_t Chunk=1u<<20;
// time is the local write time, used only for the hash cache and never sent.
struct Entry {std::uint64_t size=0;Hash hash{};std::int64_t time=0;};
using Manifest=std::map<std::string,Entry>; // UTF-8 relative path with '/' -> entry
std::string HashText(const Hash&);bool HashFromText(const std::string&,Hash&);bool IsZero(const Hash&);
Hash HashFile(const std::filesystem::path&);
Hash Hmac(const std::string& key,const std::string& message);
std::string RandomBytes(std::size_t count);
std::filesystem::path Wide(const std::string& utf8);std::string Utf8(const std::filesystem::path&);
// The file a relative path names under root; throws for anything that could leave root.
std::filesystem::path Resolve(const std::filesystem::path& root,const std::string& relative);
// False for files that stay local: .git, .editor (personal drafts) and .e999collab (sync state).
bool Shared(const std::string& relative);
// Every shared file under root. Hashes are cached by size and write time in `cache`.
Manifest Scan(const std::filesystem::path& root,const std::filesystem::path& cache);
// Replaces target with source, retrying while another program briefly holds the target open.
void Replace(const std::filesystem::path& source,const std::filesystem::path& target);
enum class Type:std::uint8_t {Hello=1,Challenge,Auth,Welcome,Error,ManifestRequest,Manifest,Read,Data,PutBegin,PutReady,PutData,PutDone,Delete,Done,Conflict,Changed,Ping,Pong};
struct Writer {std::string bytes;Writer& U8(std::uint8_t);Writer& U32(std::uint32_t);Writer& U64(std::uint64_t);Writer& Text(const std::string&);Writer& Digest(const Hash&);Writer& Raw(const std::string&);};
class Reader {
public:explicit Reader(const std::string& bytes):m_Bytes(bytes){}
 std::uint8_t U8();std::uint32_t U32();std::uint64_t U64();std::string Text();Hash Digest();std::string Rest();
private:const char* Take(std::size_t);const std::string& m_Bytes;std::size_t m_At=0;};
// One framed TCP connection: [type u8][length u32][payload]. Throws when the peer is gone.
class Socket {
public:Socket()=default;explicit Socket(std::uintptr_t handle):m_Handle(handle){}~Socket();
 Socket(Socket&& other)noexcept:m_Handle(std::exchange(other.m_Handle,Invalid)){}Socket& operator=(Socket&& other)noexcept;
 static Socket Connect(const std::string& host,std::uint16_t port);
 void Send(Type,const std::string& payload={});std::pair<Type,std::string> Receive();
 void Timeout(unsigned milliseconds);void Shutdown();std::uintptr_t Handle()const{return m_Handle;}
 static constexpr std::uintptr_t Invalid=~std::uintptr_t(0);static constexpr std::uint32_t MaxPayload=Chunk+64*1024;
private:std::uintptr_t m_Handle=Invalid;};
void Startup();
}
