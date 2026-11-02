#pragma once
// Collaboration server: owns the shared copy of a project in its own folder (the host's editor syncs
// with it like everyone else). Serves the manifest and file chunks, takes uploads that are based on its
// current version (otherwise answers Conflict), and tells connected clients about every change.
// Outgoing file data shares one rate limit so a first download of many GB leaves the home line usable.
#include "CollabProtocol.h"
#include <memory>
namespace e999::collab {
class Server {
public:
 struct Options {std::filesystem::path root;std::string key;std::uint16_t port=DefaultPort;std::string bind="0.0.0.0";double limitMbps=80;unsigned maxClients=16;};
 explicit Server(Options);~Server();Server(const Server&)=delete;Server& operator=(const Server&)=delete;
 void Start(); // scans the folder, then listens; port 0 picks a free port
 void Stop();
 std::uint16_t Port()const;std::size_t Clients()const;Manifest Files()const;
private:struct Impl;std::unique_ptr<Impl> m_Impl;
};
}
