#include "SaveService.h"
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLockFile>
#include <QSaveFile>
#include <QStandardPaths>
#include <QUuid>
#include <stdexcept>
namespace e999 {
static QString Key(const QString& file){return QString::fromLatin1(QCryptographicHash::hash(QFileInfo(file).absoluteFilePath().toLower().toUtf8(),QCryptographicHash::Sha256).toHex());}
static QByteArray Read(const QString& path){QFile file(path);if(!file.open(QIODevice::ReadOnly))throw std::runtime_error("Cannot read file.");return file.readAll();}
static void Write(const QString& path,const QByteArray& bytes){QSaveFile file(path);if(!file.open(QIODevice::WriteOnly)||file.write(bytes)!=bytes.size()||!file.commit())throw std::runtime_error("Atomic save failed. Your edits have been kept.");}
SaveService::SaveService(QString root):m_Root(root.isEmpty()?QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation)+"/storage":root){m_Root=QDir::cleanPath(QDir::fromNativeSeparators(m_Root));m_Session=m_Root+"/recovery/"+QUuid::createUuid().toString(QUuid::WithoutBraces);if(!QDir().mkpath(m_Session))throw std::runtime_error("Cannot prepare editor recovery storage.");m_Lock=std::make_unique<QLockFile>(m_Session+"/session.lock");m_Lock->setStaleLockTime(0);if(!m_Lock->tryLock())throw std::runtime_error("Cannot lock recovery session.");}
SaveService::~SaveService(){m_Lock.reset();QDir().rmdir(m_Session);}
QString SaveService::BackupFolder(const QString& file)const{return m_Root+"/backups/"+Key(file);}
void SaveService::Save(const QString& file,const QByteArray& expected,const QByteArray& bytes,bool overwrite){bool exists=QFile::exists(file);auto current=exists?Read(file):QByteArray{};if(!overwrite&&(!exists||current!=expected))throw std::runtime_error("File changed outside Studio. Save a copy or reload it before saving.");if(exists){auto folder=BackupFolder(file);if(!QDir().mkpath(folder))throw std::runtime_error("Cannot prepare save backup.");auto name=QDateTime::currentDateTimeUtc().toString("yyyyMMdd_HHmmss_zzz")+"_"+QUuid::createUuid().toString(QUuid::WithoutBraces)+".bak";Write(folder+"/"+name,current);}Write(file,bytes);Discard(file);auto folder=BackupFolder(file);auto old=QDir(folder).entryList({"*.bak"},QDir::Files,QDir::Name);while(old.size()>5){QFile::remove(folder+"/"+old.takeFirst());}}
void SaveService::Draft(const RecoveryDraft& draft){QJsonObject object{{"scene",draft.scene},{"schema",1},{"file",draft.file},{"project",draft.project},{"text",draft.text},{"baseline",QString::fromLatin1(draft.baseline.toBase64())},{"temporary",draft.temporaryProject},{"projectData",QString::fromLatin1(draft.projectData.toBase64())},{"savedAt",QDateTime::currentDateTimeUtc().toString(Qt::ISODate)}};Write(m_Session+"/"+Key(draft.file)+".json",QJsonDocument(object).toJson(QJsonDocument::Compact));}
void SaveService::Discard(const QString& file){QFile::remove(m_Session+"/"+Key(file)+".json");}
void SaveService::Consume(const RecoveryDraft& draft){auto root=QDir(m_Root+"/recovery").absolutePath()+"/";auto snapshot=QFileInfo(draft.snapshot).absoluteFilePath();if(snapshot.startsWith(root)&&snapshot.endsWith(".json"))QFile::remove(snapshot);}
QVector<RecoveryDraft> SaveService::Recoverable(bool includeOwn)const{QVector<RecoveryDraft> result;QDir recovery(m_Root+"/recovery");for(const auto& folder:recovery.entryList(QDir::Dirs|QDir::NoDotAndDotDot)){auto path=recovery.absoluteFilePath(folder);bool own=path==m_Session;if(own&&!includeOwn)continue;std::unique_ptr<QLockFile> lock;if(!own){lock=std::make_unique<QLockFile>(path+"/session.lock");lock->setStaleLockTime(0);if(!lock->tryLock())continue;}QDir directory(path);for(const auto& name:directory.entryList({"*.json"},QDir::Files)){auto file=directory.absoluteFilePath(name);QFile input(file);if(!input.open(QIODevice::ReadOnly)||input.size()>8*1024*1024)continue;auto object=QJsonDocument::fromJson(input.readAll()).object();if(object.value("schema").toInt()!=1||object.value("file").toString().isEmpty())continue;result.push_back({object.value("file").toString(),object.value("project").toString(),object.value("text").toString(),file,QByteArray::fromBase64(object.value("baseline").toString().toLatin1()),object.value("temporary").toBool(),QByteArray::fromBase64(object.value("projectData").toString().toLatin1()),object.value("scene").toBool()});}}return result;}
}
