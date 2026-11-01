#include "StudioLog.h"
#include <QDateTime>
#include <QDir>
#include <QStandardPaths>
#include <windows.h>
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <mutex>
#include <streambuf>
namespace e999::studiolog {
namespace {
std::mutex mutex;std::FILE* file=nullptr;QString path,folder;QtMessageHandler previousHandler=nullptr;
void Append(const char* text,size_t size){std::lock_guard lock(mutex);if(!file)return;std::fwrite(text,1,size,file);if(std::memchr(text,'\n',size))std::fflush(file);}
// Copies a standard stream into the log and still forwards to the original (redirected) handle.
class Tee:public std::streambuf{
public:explicit Tee(std::streambuf* original):m_Original(original){}
protected:
 int overflow(int c)override{if(c==traits_type::eof())return traits_type::not_eof(c);const char ch=char(c);if(m_Original)m_Original->sputc(ch);Append(&ch,1);return c;}
 std::streamsize xsputn(const char* text,std::streamsize size)override{if(m_Original)m_Original->sputn(text,size);Append(text,size_t(size));return size;}
 int sync()override{if(m_Original)m_Original->pubsync();std::lock_guard lock(mutex);if(file)std::fflush(file);return 0;}
private:std::streambuf* m_Original;};
void QtMessages(QtMsgType type,const QMessageLogContext& context,const QString& message){
 static const char* names[]={"debug","warning","critical","fatal","info"};const auto line=QString("[qt %1] %2\n").arg(names[std::min<int>(type,4)],message).toUtf8();Append(line.constData(),size_t(line.size()));
 if(previousHandler)previousHandler(type,context,message);}
}
void Start(){
 if(file)return;folder=QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation)+"/Logs";if(!QDir().mkpath(folder))return;
 // Keep the 20 newest session logs (editor sessions and older Studio-*.log files).
 QDir directory(folder);auto old=directory.entryList({"Engine999-*.log","NightNine-*.log","Studio-*.log"},QDir::Files,QDir::Time);while(old.size()>=20)directory.remove(old.takeLast());
 path=folder+"/Engine999-"+QDateTime::currentDateTime().toString("yyyyMMdd-HHmmss")+"-"+QString::number(GetCurrentProcessId())+".log";
 file=_wfsopen(reinterpret_cast<const wchar_t*>(QDir::toNativeSeparators(path).utf16()),L"ab",_SH_DENYNO);if(!file)return;
 const auto header=("Engine999 session "+QDateTime::currentDateTime().toString(Qt::ISODate)+"\n").toUtf8();Append(header.constData(),size_t(header.size()));
 static Tee out(std::cout.rdbuf()),error(std::cerr.rdbuf()),log(std::clog.rdbuf());std::cout.rdbuf(&out);std::cerr.rdbuf(&error);std::clog.rdbuf(&log);
 previousHandler=qInstallMessageHandler(QtMessages);}
QString Path(){return path;}
QString Folder(){return folder;}
}
