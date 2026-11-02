#pragma once
// Collaboration client: brings a local project folder and the server's copy to the same files.
// A file changed only here is uploaded, one changed only on the server is downloaded, and when both
// changed the server's version wins and the local one is kept beside it as "name (mine).ext".
// The last synced state lives in <folder>/.e999collab, so an interrupted sync resumes where it stopped.
#include "CollabProtocol.h"
#include <functional>
#include <vector>
namespace e999::collab {
class Client {
public:
 struct Result {std::size_t downloaded=0,uploaded=0,deleted=0;std::uint64_t bytesDown=0,bytesUp=0;std::vector<std::string> conflicts,failed;};
 using Progress=std::function<void(const std::string& path,std::uint64_t done,std::uint64_t total)>;
 void Connect(const std::string& host,std::uint16_t port,const std::string& key);
 void Close();bool Connected()const{return m_Socket.Handle()!=Socket::Invalid;}
 Manifest Remote();
 Result Sync(const std::filesystem::path& folder,const Progress& progress={});
 // Paths other people changed since the last call (asks the server, so it also keeps the link alive).
 std::vector<std::string> Changes();
private:void Send(Type,const std::string& payload);std::pair<Type,std::string> Request(Type,const std::string& payload={});std::pair<Type,std::string> Next();
 void Download(const std::filesystem::path& folder,const std::string& path,const Entry& entry,Result&,const Progress&);
 bool Upload(const std::filesystem::path& folder,const std::string& path,const Entry& entry,const Hash& base,Result&,const Progress&);
 Socket m_Socket;std::vector<std::string> m_Changed;
};
}
