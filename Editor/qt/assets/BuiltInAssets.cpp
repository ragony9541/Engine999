#include "BuiltInAssets.h"
#include <QCoreApplication>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <algorithm>
namespace e999 {
namespace {
bool Primitive(const QString& kind,unsigned& primitive,QString& icon){
 static const struct{const char* kind;unsigned primitive;const char* icon;}kinds[]{{"cube",0,"cube"},{"sphere",1,"sphere"},{"point_light",4,"pointLight"},{"spot_light",5,"spotLight"},{"camera",6,"camera"},{"decal",7,"decal"},{"audio_source",8,"audio"}};
 for(const auto& k:kinds)if(kind==k.kind){primitive=k.primitive;icon=k.icon;return true;}return false;}
bool Read(const QString& file,BuiltInAsset& asset){
 QFile in(file);if(!in.open(QIODevice::ReadOnly))return false;const auto json=QJsonDocument::fromJson(in.readAll()).object();
 if(json.value("version").toInt()!=1||!Primitive(json.value("kind").toString(),asset.primitive,asset.icon))return false;
 const QFileInfo info(file);asset.file=info.absoluteFilePath();asset.category=info.dir().dirName();asset.title=json.value("title").toString(info.completeBaseName());
 asset.behaviour=json.value("behaviour").toString();asset.description=json.value("description").toString();
 // Behaviour scripts are plain file names in Assets/Studio/Behaviours (no folders).
 if(asset.behaviour.contains('/')||asset.behaviour.contains('\\')||(!asset.behaviour.isEmpty()&&!asset.behaviour.endsWith(".rb")))return false;
 return !asset.title.isEmpty();}
}
QString BuiltInLibraryFolder(){const auto custom=qEnvironmentVariable("E999_LIBRARY");return QDir(custom.isEmpty()?QCoreApplication::applicationDirPath()+"/Assets/Studio/Library":custom).absolutePath();}
std::vector<BuiltInAsset> BuiltInAssets(){
 std::vector<BuiltInAsset> list;const QString root=BuiltInLibraryFolder();
 QDirIterator it(root,{"*.e999node"},QDir::Files,QDirIterator::Subdirectories);
 while(it.hasNext()){BuiltInAsset asset;const auto file=it.next();if(QFileInfo(file).dir().absolutePath()==root)continue;/* one category level */if(Read(file,asset))list.push_back(asset);}
 std::sort(list.begin(),list.end(),[](const BuiltInAsset& a,const BuiltInAsset& b){const int c=a.category.compare(b.category,Qt::CaseInsensitive);return c?c<0:a.title.compare(b.title,Qt::CaseInsensitive)<0;});
 return list;}
bool FindBuiltInAsset(const QString& file,BuiltInAsset& asset){
 const QFileInfo info(file);if(info.suffix().compare("e999node",Qt::CaseInsensitive)!=0)return false;
 const auto root=BuiltInLibraryFolder();if(info.dir().absolutePath().compare(root,Qt::CaseInsensitive)==0)return false;
 if(!QDir(root).relativeFilePath(info.absoluteFilePath()).startsWith(".."))return Read(info.absoluteFilePath(),asset)&&info.absolutePath().startsWith(root,Qt::CaseInsensitive);
 return false;}
}
