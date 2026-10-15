// UDP game networking (B-7), loopback only (no firewall prompt).
// 1) A client connects, both sides see each other, unreliable and reliable messages arrive.
// 2) With 30% packet loss in both directions, 300 reliable messages arrive complete and in order.
// 3) A full host rejects an extra client; Close() notifies peers; a silent (crashed) client
//    times out; bad sizes / peers are rejected.
// 4) Ruby scripts: two RubyRunner sessions host / connect and exchange messages via net.*.
#include "Engine/gameplay/GameNetwork.h"
#include "Engine/scripting/RubyRunner.h"
#include <chrono>
#include <fstream>
#include <functional>
#include <iostream>
#include <stdexcept>
#include <string>
#include <thread>
using namespace e999;
static void Need(bool ok,const std::string& message){if(!ok)throw std::runtime_error(message);}
using Events=std::vector<GameNetwork::Event>;
static void Pump(std::initializer_list<std::pair<GameNetwork*,Events*>> nodes,double seconds,const std::function<bool()>& done){
    auto start=std::chrono::steady_clock::now();while(std::chrono::duration<double>(std::chrono::steady_clock::now()-start).count()<seconds){for(auto& node:nodes){node.first->Update();for(auto& e:node.first->TakeEvents())node.second->push_back(std::move(e));}if(done())return;std::this_thread::sleep_for(std::chrono::milliseconds(2));}}
static size_t Count(const Events& events,GameNetwork::Event::Kind kind){size_t n=0;for(auto& e:events)n+=e.kind==kind;return n;}
int main(){try{
    std::cout.setf(std::ios::unitbuf);
    {// 1) Connect and exchange.
     GameNetwork host,client;host.Host(0,2,"127.0.0.1");const auto port=host.Port();Need(port!=0&&host.IsHost(),"Host did not bind");client.Connect("127.0.0.1",port);Events h,c;
     Pump({{&host,&h},{&client,&c}},3,[&]{return client.Connected()&&!h.empty();});
     Need(client.Connected()&&client.LocalId()==1&&Count(h,GameNetwork::Event::Kind::Connected)==1&&Count(c,GameNetwork::Event::Kind::Connected)==1&&host.Peers()==std::vector<std::uint32_t>{1},"Connection handshake failed");
     client.Send(GameNetwork::HostId,"hello host",true);host.Send(1,std::string("bin\0\t\n",6),false);host.Send(GameNetwork::Everyone,"all",true);h.clear();c.clear();
     Pump({{&host,&h},{&client,&c}},3,[&]{return h.size()>=1&&c.size()>=2;});
     Need(h.size()==1&&h[0].data=="hello host"&&h[0].peer==1,"Client message did not arrive");Need(c.size()==2&&c[0].data==std::string("bin\0\t\n",6)&&c[1].data=="all","Host messages did not arrive intact");
     // 3) Full host, close notification.
     GameNetwork extra1,extra2;extra1.Connect("localhost",port);extra2.Connect("127.0.0.1",port);Events e1,e2;h.clear();
     Pump({{&host,&h},{&client,&c},{&extra1,&e1},{&extra2,&e2}},3,[&]{return Count(e1,GameNetwork::Event::Kind::Connected)+Count(e2,GameNetwork::Event::Kind::Connected)==1&&Count(e1,GameNetwork::Event::Kind::Disconnected)+Count(e2,GameNetwork::Event::Kind::Disconnected)==1;});
     Need(host.Peers().size()==2&&Count(e1,GameNetwork::Event::Kind::Connected)+Count(e2,GameNetwork::Event::Kind::Connected)==1&&Count(e1,GameNetwork::Event::Kind::Disconnected)+Count(e2,GameNetwork::Event::Kind::Disconnected)==1,"Host accepted more peers than max_peers");
     bool rejected=false;try{host.Send(1,std::string(1201,'x'),true);}catch(const std::invalid_argument&){rejected=true;}Need(rejected,"Oversized message accepted");
     rejected=false;try{host.Send(99,"x",true);}catch(const std::invalid_argument&){rejected=true;}Need(rejected,"Unknown peer accepted");
     c.clear();host.Close();Pump({{&client,&c}},2,[&]{return !c.empty();});Need(Count(c,GameNetwork::Event::Kind::Disconnected)==1&&!client.Active(),"Close() did not notify the client");
     std::cout<<"connect/exchange/full/close passed\n";}
    {// 2) Reliability under loss.
     GameNetwork host,client;host.Host(0,4,"127.0.0.1");client.Connect("127.0.0.1",host.Port());Events h,c;Pump({{&host,&h},{&client,&c}},3,[&]{return client.Connected();});Need(client.Connected(),"Lossy pair did not connect");
     host.SetPacketLoss(.3f);client.SetPacketLoss(.3f);h.clear();const unsigned count=300;for(unsigned i=0;i<count;++i)client.Send(GameNetwork::HostId,"m"+std::to_string(i),true);
     for(unsigned i=0;i<200;++i)client.Send(GameNetwork::HostId,"u",false);
     Pump({{&host,&h},{&client,&c}},15,[&]{size_t n=0;for(auto& e:h)n+=e.data!="u";return n>=count;});
     std::vector<std::string> reliable;size_t unreliable=0;for(auto& e:h){if(e.kind!=GameNetwork::Event::Kind::Message)continue;if(e.data=="u")++unreliable;else reliable.push_back(e.data);}
     std::cout<<"30% loss: reliable "<<reliable.size()<<"/"<<count<<", unreliable "<<unreliable<<"/200, packets "<<client.PacketsSent()<<" resent "<<client.PacketsResent()<<'\n';
     Need(reliable.size()==count,"Reliable messages were lost");for(unsigned i=0;i<count;++i)Need(reliable[i]=="m"+std::to_string(i),"Reliable messages arrived out of order");
     Need(unreliable>100&&unreliable<200,"Unreliable channel did not behave like UDP under loss");
     // Silent client times out.
     host.SetPacketLoss(0);host.SetTimeout(1);h.clear();client.Abandon();Pump({{&host,&h}},4,[&]{return Count(h,GameNetwork::Event::Kind::Disconnected)==1;});
     Need(Count(h,GameNetwork::Event::Kind::Disconnected)==1&&host.Peers().empty(),"Silent client did not time out");std::cout<<"loss/order/timeout passed\n";}
    {// 4) Ruby scripts on both ends.
     wchar_t temp[MAX_PATH]{};GetTempPathW(MAX_PATH,temp);auto make=[&](const std::wstring& name,const std::string& engine){auto root=std::filesystem::path(temp)/(name+std::to_wstring(GetCurrentProcessId()));std::filesystem::remove_all(root);std::filesystem::create_directories(root/"Scripts");std::ofstream(root/"Scripts"/"Engine.rb")<<engine;return root;};
     auto hostRoot=make(L"e999-net-host-","def start\n net.host(0, max_peers: 2, bind: '127.0.0.1')\n @got=[]\nend\ndef update(dt)\n net.poll.each { |kind, peer, data| @got << data if kind==:message; net.send_message(peer, 'pong '+data) if kind==:message }\n debug.watch('port', net.port)\n debug.watch('got', @got.join(','))\nend\n");
     struct Cleanup{std::vector<std::filesystem::path> paths;~Cleanup(){for(auto& p:paths){std::error_code e;std::filesystem::remove_all(p,e);}}} cleanup{{hostRoot}};
     AuthoringSession hostSession;hostSession.assetRoot=hostRoot;EngineControls hostControls;RubyRunner hostRuby;hostRuby.Start(hostRoot,hostSession,&hostControls);std::string log;
     auto tick=[&](RubyRunner& ruby,AuthoringSession& session){if(!ruby.Tick(session,1.0/60,log))throw std::runtime_error("Ruby failed: "+log);};
     auto start=std::chrono::steady_clock::now();std::string port;while(std::chrono::steady_clock::now()-start<std::chrono::seconds(60)){tick(hostRuby,hostSession);auto found=hostControls.debugValues.find("port");if(found!=hostControls.debugValues.end()&&found->second!="0"){port=found->second;break;}Sleep(5);}
     Need(!port.empty(),"Ruby host did not open a port: "+log);
     auto clientRoot=make(L"e999-net-client-","def start\n net.connect('127.0.0.1', "+port+")\n @sent=false\n @replies=[]\nend\ndef update(dt)\n net.poll.each { |kind, peer, data| @replies << data if kind==:message }\n if net.connected? && !@sent\n  net.send_message(0, 'ping')\n  @sent=true\n end\n debug.watch('replies', @replies.join(','))\n debug.watch('id', net.id)\nend\n");cleanup.paths.push_back(clientRoot);
     AuthoringSession clientSession;clientSession.assetRoot=clientRoot;EngineControls clientControls;RubyRunner clientRuby;clientRuby.Start(clientRoot,clientSession,&clientControls);
     start=std::chrono::steady_clock::now();while(std::chrono::steady_clock::now()-start<std::chrono::seconds(60)){tick(hostRuby,hostSession);tick(clientRuby,clientSession);if(clientControls.debugValues["replies"]=="\"pong ping\"")break;Sleep(5);}
     std::cout<<"Ruby host got "<<hostControls.debugValues["got"]<<", client replies "<<clientControls.debugValues["replies"]<<" id "<<clientControls.debugValues["id"]<<'\n';
     Need(clientControls.debugValues["replies"]=="\"pong ping\""&&hostControls.debugValues["got"]=="\"ping\""&&clientControls.debugValues["id"]=="1","Ruby scripts did not exchange messages: "+log);
     Need(log.find("rror")==std::string::npos,"Ruby reported an error: "+log);clientRuby.Stop();hostRuby.Stop();}
    std::cout<<"UDP networking: handshake, reliable ordering under 30% loss, capacity, close, timeout and Ruby net API passed.\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
