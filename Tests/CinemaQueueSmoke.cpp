#include "Editor/qt/tools/Cinema.h"
#include "Engine/assets/ExrImage.h"
#include <QtWidgets>
#include <iostream>
#include <future>
#include <cmath>
#include <stdexcept>

static void require(bool ok,const QString& msg){
 if(!ok)throw std::runtime_error(msg.toStdString());
}
static void run(QString program,const QStringList& args){
 QProcess process;process.setProcessChannelMode(QProcess::MergedChannels);
 process.start(QCoreApplication::applicationDirPath()+"/"+program,args);
 require(process.waitForStarted(),process.errorString());
 bool done=process.waitForFinished(240000);
 require(done&&process.exitStatus()==QProcess::NormalExit&&process.exitCode()==0,
         program+" failed: "+QString::fromLocal8Bit(process.readAll().right(1800)));
}
static void writeFile(const QString& path,const QByteArray& bytes){
 QFile f(path);require(f.open(QIODevice::WriteOnly)&&f.write(bytes)==bytes.size()&&f.flush(),path);
}
int main(int argc,char** argv){
 QApplication app(argc,argv);
 try{
  qputenv("E999_BACKGROUND","1");
  QTemporaryDir temp;require(temp.isValid(),"Temporary folder");
  const QString dir=temp.path(),frames=dir+"/frames",project=dir+"/Demo.e999project",shot=dir+"/Assets/Cutscenes/Move.e999seq";
  require(QDir().mkpath(frames)&&QDir().mkpath(dir+"/Assets/Cutscenes")&&QDir().mkpath(dir+"/Scripts"),"Directories");
  QWidget parent;cinema::open(&parent,project);
  auto* dialog=parent.findChild<QDialog*>("cinemaQueue");
  require(dialog&&dialog->isVisible(),"Native render queue");
  bool sampleRange=false;QCheckBox *dlaa=nullptr,*exr=nullptr,*rr=nullptr;
  for(auto* box:dialog->findChildren<QSpinBox*>())if(box->suffix()==" samples")sampleRange=box->maximum()==65536&&box->value()==4096;
  for(auto* box:dialog->findChildren<QCheckBox*>()){
   if(box->text().contains("Ray Reconstruction"))rr=box;
   if(box->text().contains("DLAA"))dlaa=box;
   if(box->text().startsWith("EXR beauty"))exr=box;
  }
  require(sampleRange&&dlaa&&exr&&rr&&!rr->isChecked()&&!dlaa->isChecked(),"Cinema quality defaults");
  exr->setChecked(false);dlaa->setChecked(true);exr->setChecked(true);
  require(!dlaa->isChecked()&&!dlaa->isEnabled(),"EXR disables DLAA");
  rr->setChecked(true);require(rr->isChecked()&&rr->isEnabled(),"RR supports EXR");
  exr->setChecked(false);dlaa->setChecked(true);require(!rr->isChecked(),"DLAA clears RR");
  rr->setChecked(true);require(!dlaa->isChecked(),"RR clears DLAA");
  dialog->close();
  std::atomic_bool cancel{false};
  auto decoded=std::async(std::launch::async,[&]{return cinema::decode(QFileInfo("Tests/Assets/CinemaPattern.mp4").absoluteFilePath(),frames,24,cancel);});
  require(decoded.get()==6,"Expected six frames");
  QImage first(frames+"/frame_000000.png");
  require(first.size()==QSize(320,180)&&first!=QImage(frames+"/frame_000005.png"),"Decoded frames");
  cinema::saveCard(first,dir+"/photo.glb");
  cinema::saveCard(cinema::titleCard(QString::fromUtf8("졸업 2026")),dir+"/title.glb");
  for(QString name:{"photo","title"})run("E999Converter.exe",{dir+"/"+name+".glb",dir+"/"+name+".E999"});
  std::cout<<"Native dialog, video, photo and title passed."<<std::endl;
  QDir scripts("Assets/GameplayDemo/Scripts");
  for(const auto& file:scripts.entryList(QDir::Files))require(QFile::copy(scripts.filePath(file),dir+"/Scripts/"+file),file);
  QFile demo("Assets/GameplayDemo/GameplayDemo.e999project");require(demo.open(QIODevice::ReadOnly),"Demo");
  auto lines=demo.readAll().replace("\r","").trimmed().split('\n');
  require(lines.size()==5&&lines[0]=="E999STUDIO 4","Demo fixture changed");
  lines[0]="E999STUDIO 10";lines[1]="3 0 1 \"Demo.e999project\"";
  for(int i=2;i<=4;++i){
   lines[i]+=" 0 1 1 0 1 10 15 30 60 \"\" 0 \"\" 0 \"\" ";
   lines[i]+=(i==4?"4 2 1":"0 0 0");lines[i]+=" 1 0 0.5 0 1 1";
  }
  writeFile(project,lines.join('\n')+"\n");
  writeFile(shot,R"({"version":1,"duration":0.125,"letterbox":false,"shots":[{"start":0,"end":0.125,"eye":[[0,2,-6],[5,3,-4]],"target":[0,1,0],"focus":[3,5],"fov":[55,65]}]})");
  auto checkSamples=[&](int count){return cinema::makeJob(project,shot,dir+"/limit","320x180",24,count,false,false,false,0,0,"","","");};
  require(checkSamples(65536).args.contains("65536"),"High sample limit");
  bool rejected=false;try{checkSamples(65537);}catch(const std::runtime_error&){rejected=true;}
  require(rejected,"Reject excess samples");
  auto render=[&](QString name,bool resume,int start,bool layers){
   auto job=cinema::makeJob(project,shot,dir+"/"+name,"320x180",24,8,layers,layers,resume,start,2,
                            layers?"0.02":"",layers?"Obstacle":"",layers?frames:QString());
   run("Engine.exe",job.args);
   require(job.completed()==3-start,"Frame count: "+name);
   return job.folder;
  };
  auto png=render("full",false,0,false);
  auto zero=png+"/frame_000000.png",two=png+"/frame_000002.png";
  auto modified=QFileInfo(zero).lastModified();
  require(QImage(zero).size()==QSize(320,180)&&QImage(zero)!=QImage(two),"Camera animation");
  require(QFile::rename(two,dir+"/previous.png"),"Simulate interrupted render");
  render("full",true,0,false);
  require(QFileInfo(zero).lastModified()==modified&&QImage(two)==QImage(dir+"/previous.png"),"Resume");
  auto part=render("part",false,1,false);
  require(!QFile::exists(part+"/frame_000000.png")&&QImage(part+"/frame_000001.png")==QImage(png+"/frame_000001.png"),"Range replay");
  if(qEnvironmentVariableIsSet("E999_TEST_CINEMA_RR")){
   auto job=cinema::makeJob(project,shot,dir+"/rr","640x360",24,16,true,true,false,0,1,"","","");
   job.args<<"--rr";run("Engine.exe",job.args);
   auto beauty=e999::LoadExrImage((job.folder+"/frame_000001.exr").toStdWString());
   require(beauty.width==640&&beauty.height==360&&job.completed()==2,"RR EXR sequence");
   float peak=0;for(size_t i=0;i<beauty.rgba.size();i+=4){
    require(std::isfinite(beauty.rgba[i])&&beauty.rgba[i+3]==1.f,"RR finite opaque beauty");
    peak=std::max(peak,beauty.rgba[i]);
   }
   require(peak>0,"RR beauty is black");
  }
  auto hdr=render("layers",false,1,true);
  for(QString name:{"","Depth","Normal","ObjectID","Alpha","Motion","Emission"}){
   auto image=e999::LoadExrImage((hdr+"/"+name+"/frame_000001.exr").toStdWString());
   require(image.width==320&&image.height==180,"EXR size");
   float lo=1e9f,hi=-1e9f;
   for(size_t i=0;i<image.rgba.size();++i)if(i%4!=3){
    float x=image.rgba[i];lo=std::min(x,lo);hi=std::max(x,hi);
    if(name=="Alpha")require(x==0||x==1,"Alpha");
    if(name=="ObjectID")require(x==std::round(x),"ObjectID");
   }
   std::cout<<name.toStdString()<<" "<<lo<<" .. "<<hi<<std::endl;
   require(hi>lo&&(name!="Emission"||hi>1)&&(name!="Depth"||hi>1),"Invalid layer: "+name);
  }
  return 0;
 }catch(const std::exception& e){std::cerr<<e.what()<<std::endl;return 1;}
}
