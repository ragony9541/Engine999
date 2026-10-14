#include "Editor/qt/storage/SaveService.h"
#include <QCoreApplication>
#include <QTemporaryDir>
#include <QSaveFile>
#include <QFile>
#include <QDir>
#include <iostream>
#include <stdexcept>
using namespace e999;
static void Check(bool value,const char* error){if(!value)throw std::runtime_error(error);}
static QByteArray Read(QString path){QFile file(path);file.open(QIODevice::ReadOnly);return file.readAll();}
static void Write(QString path,QByteArray bytes){QSaveFile file(path);Check(file.open(QIODevice::WriteOnly),"File creation failed.");file.write(bytes);Check(file.commit(),"File commit failed.");}
int main(int argc,char** argv){QCoreApplication app(argc,argv);try{QTemporaryDir temp;auto root=temp.path()+"/storage";auto path=temp.path()+"/한글.rb";Write(path,"# first\n");SaveService live(root);{SaveService other(root);live.Draft({path,temp.path()+"/Project.e999project","# unsaved 한글",{},Read(path),true,"metadata"});Check(other.Recoverable().empty(),"Another active editor's draft was offered for recovery.");auto own=live.Recoverable(true);Check(own.size()==1&&own[0].text.contains("한글")&&own[0].projectData=="metadata","Draft roundtrip failed.");}
 live.Save(path,"# first\n","# second\n");Check(Read(path)=="# second\n"&&live.Recoverable(true).empty(),"Save did not clear recovery draft.");Check(QDir(live.BackupFolder(path)).entryList({"*.bak"},QDir::Files).size()==1,"Previous version backup missing.");bool rejected=false;try{live.Save(path,"stale","overwrite");}catch(...){rejected=true;}Check(rejected&&Read(path)=="# second\n","Conflict replaced the file.");for(int i=0;i<8;++i)live.Save(path,Read(path),QByteArray::number(i));Check(QDir(live.BackupFolder(path)).entryList({"*.bak"},QDir::Files).size()==5,"Backup retention failed.");
 QString abandoned;{SaveService crash(root);crash.Draft({path,"project.e999project","recover me",{},Read(path),false,{}});auto drafts=crash.Recoverable(true);abandoned=drafts[0].snapshot;}auto drafts=live.Recoverable();Check(drafts.size()==1&&drafts[0].snapshot==abandoned,"Closed session draft not recoverable.");live.Consume(drafts[0]);Check(live.Recoverable().empty(),"Recovery consumption failed.");
 rejected=false;try{live.Save(temp.path()+"/missing/file.rb",{},"not writable",true);}catch(...){rejected=true;}Check(rejected,"Write failure was not reported.");std::cout<<"Atomic saves, conflicts, backups, retention, Unicode recovery and active-session isolation passed.\n";return 0;}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
