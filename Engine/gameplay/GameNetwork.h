#pragma once
#include <cstdint>
#include <memory>
#include <string>
#include <vector>
namespace e999 {
// UDP game networking (B-7): one host, up to 32 clients (star topology; the host relays).
// Unreliable messages are delivered as they arrive; reliable messages are resent until
// acknowledged and delivered in order. Messages are at most MaxMessage bytes. Peers that
// stay silent for the timeout are disconnected. IPv4; names resolve with getaddrinfo.
class GameNetwork {
public:
 static constexpr std::size_t MaxMessage=1200;static constexpr unsigned MaxPeers=32;
 static constexpr std::uint32_t HostId=0,Everyone=0xffffffffu;
 struct Event{enum class Kind{Connected,Disconnected,Message} kind=Kind::Message;std::uint32_t peer=0;std::string data;};
 GameNetwork();~GameNetwork();GameNetwork(const GameNetwork&)=delete;GameNetwork& operator=(const GameNetwork&)=delete;
 // port 0 picks a free port (see Port()). bind "0.0.0.0" listens on every interface.
 void Host(std::uint16_t port,unsigned maxPeers=8,const std::string& bind="0.0.0.0");
 void Connect(const std::string& address,std::uint16_t port);
 // Host: peer is a client id or Everyone. Client: peer must be HostId (or Everyone).
 void Send(std::uint32_t peer,const std::string& data,bool reliable);
 void Disconnect(std::uint32_t peer);
 void Close(); // notifies peers, then stops
 void Update(); // send/receive/resend/timeouts; call every frame
 std::vector<Event> TakeEvents();
 bool Active()const;bool IsHost()const;bool Connected()const;std::uint32_t LocalId()const;std::uint16_t Port()const;
 std::vector<std::uint32_t> Peers()const;
 // Testing hooks: drop a fraction of outgoing packets; shorten the silence timeout.
 void SetPacketLoss(float fraction);void SetTimeout(double seconds);
 // Stops without telling peers (simulates a crash / cable pull).
 void Abandon();
 std::uint64_t PacketsSent()const;std::uint64_t PacketsResent()const;
private:struct Impl;std::unique_ptr<Impl> m_Impl;
};
}
