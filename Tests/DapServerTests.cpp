// VS Code debugger bridge: DAP framing, the request flow of a VS Code F5 / F9 session against DapServer,
// and the VS Code command line used to open file:line.
#include "Editor/qt/code/DapServer.h"
#include "Editor/qt/code/VsCode.h"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QHostAddress>
#include <QJsonArray>
#include <QTcpSocket>
#include <cstdlib>
#include <iostream>
#include <vector>
static void Need(bool ok,const char* message){if(!ok){std::cerr<<"DapServerTests failed: "<<message<<'\n';std::exit(1);}}
struct Client {
 QTcpSocket socket;QByteArray buffer;std::vector<QJsonObject> inbox;int seq=1;
 void Send(const QString& command,const QJsonObject& arguments={}){QJsonObject request{{"seq",seq++},{"type","request"},{"command",command}};if(!arguments.isEmpty())request["arguments"]=arguments;socket.write(e999::DapServer::Frame(request));socket.flush();}
 // Waits for a response to command or an event of that name.
 QJsonObject Wait(const QString& type,const QString& name){
  QElapsedTimer timer;timer.start();
  for(;;){
   for(auto it=inbox.begin();it!=inbox.end();++it)if(it->value("type").toString()==type&&it->value(type=="event"?"event":"command").toString()==name){auto found=*it;inbox.erase(it);return found;}
   Need(timer.elapsed()<5000,("timed out waiting for "+type+" "+name).toUtf8().constData());
   QCoreApplication::processEvents(QEventLoop::AllEvents,20);socket.waitForReadyRead(20);buffer+=socket.readAll();for(auto& message:e999::DapServer::Parse(buffer))inbox.push_back(message);}}
};
int main(int argc,char** argv){
 QCoreApplication app(argc,argv);
 {// Framing: two frames and a partial third in one read.
  QByteArray buffer=e999::DapServer::Frame({{"seq",1}})+e999::DapServer::Frame({{"seq",2}});auto third=e999::DapServer::Frame({{"seq",3}});buffer+=third.left(10);
  auto messages=e999::DapServer::Parse(buffer);Need(messages.size()==2&&messages[1].value("seq").toInt()==2,"frame parse");Need(buffer==third.left(10),"partial frame kept");
  buffer+=third.mid(10);messages=e999::DapServer::Parse(buffer);Need(messages.size()==1&&messages[0].value("seq").toInt()==3&&buffer.isEmpty(),"partial frame completed");
  QByteArray bad="Content-Length: x\r\n\r\n{}";Need(e999::DapServer::Parse(bad).empty()&&bad.isEmpty(),"malformed header dropped");}
 {// VS Code command line: folder, then -g file:line.
  auto arguments=e999::vscode::OpenArguments("C:/Games/My Game","C:/Games/My Game/Scripts/Engine.rb",12);
  Need(arguments.size()==3&&arguments[0]=="C:\\Games\\My Game"&&arguments[1]=="-g"&&arguments[2]=="C:\\Games\\My Game\\Scripts\\Engine.rb:12","open arguments");
  Need(e999::vscode::OpenArguments("C:/Games/My Game",{},0).size()==1,"folder only");}
 bool playing=false;int launches=0,stops=0;std::vector<std::string> resumed;std::map<std::filesystem::path,std::set<int>> breakpoints;int breakpointCalls=0;
 e999::DapServer::Hooks hooks;
 hooks.launch=[&](bool){++launches;playing=true;};hooks.stop=[&]{++stops;playing=false;};hooks.playing=[&]{return playing;};
 hooks.breakpoints=[&](const auto& value){breakpoints=value;++breakpointCalls;};hooks.resume=[&](const std::string& mode){resumed.push_back(mode);};
 e999::DapServer server(hooks);Need(server.Listen(),"listen");Need(server.Port()!=0,"port");
 Client client;client.socket.connectToHost(QHostAddress::LocalHost,server.Port());Need(client.socket.waitForConnected(3000),"connect");
 const auto script=QString::fromStdWString(std::filesystem::absolute("DapScript/Scripts/Engine.rb").lexically_normal().wstring());
 client.Send("initialize",{{"adapterID","engine999"}});auto init=client.Wait("response","initialize");Need(init.value("success").toBool()&&init.value("body").toObject().value("supportsConfigurationDoneRequest").toBool(),"initialize");client.Wait("event","initialized");
 Need(server.Connected(),"connected");
 client.Send("launch",{{"type","engine999"}});client.Wait("response","launch");
 client.Send("setBreakpoints",{{"source",QJsonObject{{"path",script.toLower()}}},{"breakpoints",QJsonArray{QJsonObject{{"line",6}},QJsonObject{{"line",9}}}}});
 auto set=client.Wait("response","setBreakpoints");Need(set.value("body").toObject().value("breakpoints").toArray().size()==2,"breakpoints verified");
 Need(breakpoints.size()==1&&breakpoints.begin()->second==std::set<int>{6,9},"breakpoints reach the Ruby worker");
 client.Send("configurationDone");client.Wait("response","configurationDone");Need(launches==1&&playing,"F5 starts Run");
 client.Send("threads");Need(client.Wait("response","threads").value("body").toObject().value("threads").toArray().size()==1,"threads");
 server.Stopped(script,6,{"bonus = 5","@score = 0"});auto stopped=client.Wait("event","stopped");Need(stopped.value("body").toObject().value("reason").toString()=="breakpoint","stopped on breakpoint");
 client.Send("stackTrace",{{"threadId",1}});auto stack=client.Wait("response","stackTrace").value("body").toObject().value("stackFrames").toArray();Need(stack.size()==1&&stack[0].toObject().value("line").toInt()==6,"stack frame line");
 client.Send("scopes",{{"frameId",1}});auto scopes=client.Wait("response","scopes").value("body").toObject().value("scopes").toArray();Need(scopes.size()==1&&scopes[0].toObject().value("variablesReference").toInt()==1,"scope");
 client.Send("variables",{{"variablesReference",1}});auto variables=client.Wait("response","variables").value("body").toObject().value("variables").toArray();Need(variables.size()==2&&variables[1].toObject().value("name").toString()=="@score"&&variables[0].toObject().value("value").toString()=="5","variables");
 client.Send("evaluate",{{"expression","bonus"},{"context","hover"}});Need(client.Wait("response","evaluate").value("body").toObject().value("result").toString()=="5","hover evaluate");
 client.Send("next",{{"threadId",1}});client.Wait("response","next");Need(resumed.size()==1&&resumed[0]=="next","step over");
 server.Stopped(script,7,{"bonus = 5"});Need(client.Wait("event","stopped").value("body").toObject().value("reason").toString()=="step","step reason");
 client.Send("continue",{{"threadId",1}});client.Wait("response","continue");Need(resumed.size()==2&&resumed[1]=="continue","continue");
 client.Send("continue",{{"threadId",1}});Need(!client.Wait("response","continue").value("success").toBool(),"continue while running refused");
 server.Stopped(script,6,{});client.Wait("event","stopped");server.Continued();client.Wait("event","continued");Need(!server.Stopped(),"editor resume clears the stopped state");
 server.Output("hello");Need(client.Wait("event","output").value("body").toObject().value("output").toString()=="hello\n","output");
 server.Terminated();client.Wait("event","terminated");
 client.Send("disconnect",{{"terminateDebuggee",true}});client.Wait("response","disconnect");
 QElapsedTimer timer;timer.start();while(server.Connected()&&timer.elapsed()<3000){QCoreApplication::processEvents(QEventLoop::AllEvents,20);client.socket.waitForDisconnected(20);}
 Need(!server.Connected(),"disconnect drops the client");Need(breakpoints.empty()&&breakpointCalls>=2,"detach clears breakpoints");
 // A dropped session while the script is held resumes it, so the game never stays frozen.
 Client second;second.socket.connectToHost(QHostAddress::LocalHost,server.Port());Need(second.socket.waitForConnected(3000),"reconnect");
 second.Send("initialize");second.Wait("response","initialize");second.Send("attach");second.Wait("response","attach");second.Send("configurationDone");second.Wait("response","configurationDone");
 Need(launches==1,"attach does not start Run");
 server.Stopped(script,6,{});second.Wait("event","stopped");resumed.clear();second.socket.abort();
 timer.restart();while(server.Connected()&&timer.elapsed()<3000)QCoreApplication::processEvents(QEventLoop::AllEvents,20);
 Need(!server.Connected()&&resumed.size()==1&&resumed[0]=="continue","lost session resumes the held script");
 std::cout<<"DapServerTests passed\n";return 0;}
