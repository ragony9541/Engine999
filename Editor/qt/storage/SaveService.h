#pragma once
#include <QByteArray>
#include <QString>
#include <QVector>
#include <memory>
class QLockFile;
namespace e999 {
struct RecoveryDraft {QString file,project,text,snapshot;QByteArray baseline;bool temporaryProject=false;QByteArray projectData;bool scene=false;};
class SaveService {
public:
 explicit SaveService(QString root={});~SaveService();
 void Save(const QString& file,const QByteArray& expected,const QByteArray& bytes,bool overwrite=false);
 void Draft(const RecoveryDraft&);void Discard(const QString& file);void Consume(const RecoveryDraft&);
 QVector<RecoveryDraft> Recoverable(bool includeOwn=false)const;
 QString Root()const{return m_Root;}
 QString BackupFolder(const QString& file)const;
private:QString m_Root,m_Session;std::unique_ptr<QLockFile> m_Lock;
};
}
