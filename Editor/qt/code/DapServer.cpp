#include "DapServer.h"
#include <QFileInfo>
#include <QHostAddress>
#include <QJsonArray>
#include <QJsonDocument>
#include <QTcpServer>
#include <QTcpSocket>
namespace e999 {
namespace {
std::filesystem::path Normal(const QString& file){return std::filesystem::absolute(std::filesystem::path(file.toStdWString())).lexically_normal();}
}
DapServer::DapServer(Hooks hooks,QObject* parent):QObject(parent),m_Hooks(std::move(hooks)){}
DapServer::~DapServer(){if(m_Client)m_Client->disconnect(this);}
bool DapServer::Listen(quint16 port){
 m_Server=new QTcpServer(this);connect(m_Server,&QTcpServer::newConnection,this,[this]{Accept();});
 return m_Server->listen(QHostAddress::LocalHost,port);}
quint16 DapServer::Port()const{return m_Server?m_Server->serverPort():0;}
QByteArray DapServer::Frame(const QJsonObject& message){const auto json=QJsonDocument(message).toJson(QJsonDocument::Compact);return "Content-Length: "+QByteArray::number(json.size())+"\r\n\r\n"+json;}
std::vector<QJsonObject> DapServer::Parse(QByteArray& buffer){
 std::vector<QJsonObject> messages;
 for(;;){
  const auto end=buffer.indexOf("\r\n\r\n");if(end<0){if(buffer.size()>65536)buffer.clear();break;}
  qsizetype length=-1;for(const auto& line:buffer.left(end).split('\n')){const auto trimmed=line.trimmed();if(trimmed.toLower().startsWith("content-length:")){bool ok=false;length=trimmed.mid(15).trimmed().toLongLong(&ok);if(!ok)length=-1;}}
  if(length<0||length>64*1024*1024){buffer.clear();break;}
  if(buffer.size()<end+4+length)break;
  const auto document=QJsonDocument::fromJson(buffer.mid(end+4,length));buffer.remove(0,end+4+length);
  if(document.isObject())messages.push_back(document.object());}
 return messages;}
void DapServer::Accept(){
 while(auto* socket=m_Server->nextPendingConnection()){
  if(m_Client){socket->write(Frame({{"seq",0},{"type","event"},{"event","output"},{"body",QJsonObject{{"category","stderr"},{"output","Another VS Code debug session is already attached to this Engine999 editor.\n"}}}}));socket->flush();socket->disconnectFromHost();socket->deleteLater();continue;}
  m_Client=socket;m_Buffer.clear();m_Launched=false;m_NoDebug=false;
  connect(socket,&QTcpSocket::readyRead,this,[this]{Read();});
  connect(socket,&QTcpSocket::disconnected,this,[this,socket]{if(socket==m_Client)Drop();socket->deleteLater();});
  if(m_Hooks.log)m_Hooks.log("VS Code debugger attached.");}}
void DapServer::Read(){if(!m_Client)return;m_Buffer+=m_Client->readAll();for(const auto& message:Parse(m_Buffer))if(message.value("type").toString()=="request")Handle(message);}
void DapServer::Respond(const QJsonObject& request,bool success,const QJsonObject& body,const QString& message){
 if(!m_Client)return;QJsonObject response{{"seq",m_Sequence++},{"type","response"},{"request_seq",request.value("seq")},{"command",request.value("command")},{"success",success}};
 if(!body.isEmpty())response["body"]=body;if(!message.isEmpty())response["message"]=message;m_Client->write(Frame(response));}
void DapServer::Event(const QString& name,const QJsonObject& body){
 if(!m_Client)return;QJsonObject event{{"seq",m_Sequence++},{"type","event"},{"event",name}};if(!body.isEmpty())event["body"]=body;m_Client->write(Frame(event));}
void DapServer::Handle(const QJsonObject& request){
 const auto command=request.value("command").toString();const auto arguments=request.value("arguments").toObject();
 if(command=="initialize"){Respond(request,true,{{"supportsConfigurationDoneRequest",true},{"supportsTerminateRequest",true},{"supportsEvaluateForHovers",true}});Event("initialized");}
 else if(command=="launch"||command=="attach"){m_Launched=command=="launch";m_NoDebug=arguments.value("noDebug").toBool();Respond(request,true);if(m_NoDebug&&m_Hooks.breakpoints)m_Hooks.breakpoints({});}
 else if(command=="setBreakpoints"){
  const auto file=arguments.value("source").toObject().value("path").toString();QJsonArray verified;std::set<int> lines;
  for(const auto& value:arguments.value("breakpoints").toArray()){const int line=value.toObject().value("line").toInt();if(line>0){lines.insert(line);verified.append(QJsonObject{{"verified",true},{"line",line}});}}
  if(!file.isEmpty()){const auto path=Normal(file);if(lines.empty())m_Breakpoints.erase(path);else m_Breakpoints[path]=lines;}
  if(!m_NoDebug&&m_Hooks.breakpoints)m_Hooks.breakpoints(m_Breakpoints);
  Respond(request,true,{{"breakpoints",verified}});}
 else if(command=="setExceptionBreakpoints")Respond(request,true,{{"breakpoints",QJsonArray{}}});
 else if(command=="configurationDone"){Respond(request,true);if(m_Launched&&m_Hooks.launch&&!(m_Hooks.playing&&m_Hooks.playing()))m_Hooks.launch(m_NoDebug);}
 else if(command=="threads")Respond(request,true,{{"threads",QJsonArray{QJsonObject{{"id",1},{"name","Engine999 scripts"}}}}});
 else if(command=="stackTrace"){
  QJsonArray frames;if(m_Stopped)frames.append(QJsonObject{{"id",1},{"name",QFileInfo(m_File).fileName()+":"+QString::number(m_Line)},{"line",m_Line},{"column",1},{"source",QJsonObject{{"name",QFileInfo(m_File).fileName()},{"path",m_File}}}});
  Respond(request,true,{{"stackFrames",frames},{"totalFrames",int(frames.size())}});}
 else if(command=="scopes")Respond(request,true,{{"scopes",QJsonArray{QJsonObject{{"name","Locals and @instance variables"},{"variablesReference",m_Stopped?1:0},{"expensive",false}}}}});
 else if(command=="variables"){
  QJsonArray variables;if(m_Stopped&&arguments.value("variablesReference").toInt()==1)for(const auto& entry:m_Variables)variables.append(QJsonObject{{"name",entry.section(" = ",0,0)},{"value",entry.section(" = ",1)},{"variablesReference",0}});
  Respond(request,true,{{"variables",variables}});}
 else if(command=="evaluate"){
  const auto expression=arguments.value("expression").toString().trimmed();
  for(const auto& entry:m_Variables)if(m_Stopped&&entry.section(" = ",0,0)==expression){Respond(request,true,{{"result",entry.section(" = ",1)},{"variablesReference",0}});return;}
  Respond(request,false,{},"Only variables of the stopped line can be shown.");}
 else if(command=="continue"||command=="next"||command=="stepIn"||command=="stepOut"){
  if(!m_Stopped){Respond(request,false,{},"The script is not stopped on a line.");return;}
  const std::string mode=command=="continue"?"continue":command=="next"?"next":command=="stepIn"?"step":"out";
  Respond(request,true,command=="continue"?QJsonObject{{"allThreadsContinued",true}}:QJsonObject{});m_Stopped=false;m_Stepping=mode!="continue";if(m_Hooks.resume)m_Hooks.resume(mode);}
 else if(command=="pause")Respond(request,false,{},"Set a breakpoint (F9) on a script line to stop there.");
 else if(command=="terminate"){Respond(request,true);if(m_Hooks.stop)m_Hooks.stop();}
 else if(command=="disconnect"){
  const bool terminate=arguments.contains("terminateDebuggee")?arguments.value("terminateDebuggee").toBool():m_Launched;
  Respond(request,true);if(m_Client)m_Client->flush();if(terminate&&m_Hooks.stop&&m_Hooks.playing&&m_Hooks.playing())m_Hooks.stop();if(m_Client)m_Client->disconnectFromHost();}
 else Respond(request,false,{},"Engine999 does not support "+command+".");}
void DapServer::Stopped(const QString& file,int line,const QStringList& variables){
 const bool step=m_Stepping;m_Stepping=false;m_Stopped=true;m_File=QString::fromStdWString(Normal(file).wstring());m_Line=line;m_Variables=variables;
 Event("stopped",{{"reason",step?"step":"breakpoint"},{"threadId",1},{"allThreadsStopped",true}});}
void DapServer::Continued(){if(!m_Stopped)return;m_Stopped=false;m_Variables.clear();Event("continued",{{"threadId",1},{"allThreadsContinued",true}});}
void DapServer::Terminated(){if(m_Stopped){m_Stopped=false;m_Variables.clear();}if(m_Client)Event("terminated");}
void DapServer::Output(const QString& text,const QString& category){if(m_Client)Event("output",{{"category",category},{"output",text.endsWith('\n')?text:text+"\n"}});}
void DapServer::Drop(){
 m_Client=nullptr;m_Buffer.clear();const bool held=m_Stopped;m_Stopped=false;m_Variables.clear();m_Breakpoints.clear();
 if(m_Hooks.breakpoints)m_Hooks.breakpoints({});if(held&&m_Hooks.resume)m_Hooks.resume("continue");
 if(m_Hooks.log)m_Hooks.log("VS Code debugger detached.");}
}
