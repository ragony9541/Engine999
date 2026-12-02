#pragma once
#include <QObject>
#include <QJsonObject>
#include <QStringList>
#include <QByteArray>
#include <filesystem>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <vector>
class QTcpServer;class QTcpSocket;
namespace e999 {
// Debug Adapter Protocol server for the Engine999 VS Code extension (debug type "engine999").
// Listens on 127.0.0.1 (one client at a time). VS Code's F9 breakpoints reach the Ruby worker through
// the hooks; a script stopped on a line is reported back as a "stopped" event with its variables.
class DapServer final : public QObject {
public:
 struct Hooks {
  std::function<void(bool noDebug)> launch;   // configurationDone of a launch request: start Run
  std::function<void()> stop;                 // terminate / disconnect of a launched session: stop Run
  std::function<void(const std::map<std::filesystem::path,std::set<int>>&)> breakpoints;
  std::function<void(const std::string&)> resume; // continue / next / step / out
  std::function<bool()> playing;
  std::function<void(const QString&)> log;
 };
 explicit DapServer(Hooks hooks,QObject* parent=nullptr);
 ~DapServer() override;
 bool Listen(quint16 port=0);
 quint16 Port()const;
 bool Connected()const{return m_Client!=nullptr;}
 // The Ruby worker holds a script on file:line; variables are "name = value" lines.
 void Stopped(const QString& file,int line,const QStringList& variables);
 // The editor resumed the script itself (Run menu): VS Code leaves the stopped state.
 void Continued();
 bool Stopped()const{return m_Stopped;}
 // Run ended (Stop, Escape, script failure): ends the VS Code debug session.
 void Terminated();
 void Output(const QString& text,const QString& category="console");
 const std::map<std::filesystem::path,std::set<int>>& Breakpoints()const{return m_Breakpoints;}
 // Content-Length framing (exposed for tests).
 static QByteArray Frame(const QJsonObject& message);
 // Removes complete frames from buffer; a malformed header drops the buffer.
 static std::vector<QJsonObject> Parse(QByteArray& buffer);
private:
 void Accept();void Read();void Handle(const QJsonObject& request);
 void Respond(const QJsonObject& request,bool success,const QJsonObject& body={},const QString& message={});
 void Event(const QString& name,const QJsonObject& body={});
 void Drop();
 Hooks m_Hooks;QTcpServer* m_Server=nullptr;QTcpSocket* m_Client=nullptr;QByteArray m_Buffer;int m_Sequence=1;
 std::map<std::filesystem::path,std::set<int>> m_Breakpoints;
 bool m_Launched=false,m_NoDebug=false,m_Stopped=false,m_Stepping=false;QString m_File;int m_Line=0;QStringList m_Variables;
};
}
