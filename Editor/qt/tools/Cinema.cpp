#include "Cinema.h"
#include "../../../Engine/core/CinemaSampling.h"
#include <QtWidgets>
#include <cmath>
#include <stdexcept>

namespace cinema {
Job makeJob(QString project,QString shot,QString output,QString size,int fps,int samples,
            bool exr,bool passes,bool resume,int first,int last,QString lens,QString screen,QString frames){
 QFileInfo p(project),s(shot);QFile f(shot);
 if(!p.isFile()||!s.isFile()||s.canonicalPath()!=QDir(p.absolutePath()+"/Assets/Cutscenes").canonicalPath()||s.suffix()!="e999seq"||!f.open(QIODevice::ReadOnly))
  throw std::runtime_error("Choose a saved project and its Assets/Cutscenes sequence.");
 double length=std::ceil(QJsonDocument::fromJson(f.readAll()).object()["duration"].toDouble()*fps);
 if(length<1||length>999999||fps<10||fps>120||samples<1||samples>int(e999::cinema_sampling::Maximum)||!QDir::isAbsolutePath(output))
  throw std::runtime_error("Check duration, output folder, FPS and samples.");
 if(last==-1)last=int(length)-1;
 if(first<0||first>last||last>=length)throw std::runtime_error("Frame range outside cutscene.");
 QString folder=QDir(output).filePath(s.completeBaseName());
 QStringList args{"--project",p.absoluteFilePath(),"--sequence",s.completeBaseName(),"--cinema",folder,
  "--fps",QString::number(fps),"--size",size.section('x',0,0),size.section('x',1,1),
  "--frames",QString::number(int(length)),"--samples",QString::number(samples),
  "--start-frame",QString::number(first),"--end-frame",QString::number(last)};
 if(exr)args<<"--exr";
 if(resume)args<<"--resume";
 if(passes)args<<"--passes";
 if(!lens.isEmpty()){
  bool ok=false;double value=lens.toDouble(&ok);
  if(!ok||!std::isfinite(value)||value<0||value>1)throw std::runtime_error("Lens radius must be 0 to 1.");
  args<<"--lens-radius"<<lens;
 }
 if(!screen.isEmpty()||!frames.isEmpty()){
  if(screen.isEmpty()||!QFileInfo::exists(frames+"/frame_000000.png"))throw std::runtime_error("Choose both a screen name and PNG sequence.");
  QFile rate(frames+"/fps.txt");
  if(rate.open(QIODevice::ReadOnly)&&rate.readAll().trimmed().toInt()!=fps)throw std::runtime_error("Video FPS differs from render FPS.");
  args<<"--screen"<<screen<<frames;
 }
 return {args,folder,first,last};
}
int Job::completed()const{
 int total=0;
 for(const auto& name:QDir(folder).entryList({args.contains("--exr")?"frame_??????.exr":"frame_??????.png"},QDir::Files,QDir::NoSort)){
  bool ok=false;int i=name.mid(6,6).toInt(&ok);if(!ok||i<first||i>last)continue;
  bool complete=true;
  if(args.contains("--passes"))for(auto layer:{"Depth","Normal","ObjectID","Alpha","Motion","Emission"})
   if(!QFileInfo::exists(folder+"/"+layer+"/"+name.left(12)+".exr")){complete=false;break;}
  if(complete)++total;
 }
 return total;
}

class Queue final:public QDialog {
 QProcess process;
 QTimer timer;
 QElapsedTimer elapsed;
 QThread* worker=nullptr;
 std::atomic_bool cancel{false};
 QList<Job> jobs;
 QListWidget* list=new QListWidget;
 QProgressBar* progress=new QProgressBar;
 QLabel* status=new QLabel("Ready");
 QLineEdit *project,*shot,*output,*screen,*frames,*lens;
 QComboBox *size,*fps;
 QSpinBox *samples,*first,*last;
 QCheckBox *passes,*resume,*exr,*dlaa,*rr;
 bool active=false,stop=false;
 int initial=0;
 void updateProgress(){
  if(!active)return;
  const auto& j=jobs.front();int total=j.last-j.first+1,done=j.completed();
  progress->setRange(0,total);progress->setValue(done);
  QString note=QString("%1 / %2 frames").arg(done).arg(total);
  if(done>initial)note+=QString("    %1 min left").arg(elapsed.elapsed()/60000.*(total-done)/(done-initial),0,'f',1);
  status->setText(note);
 }
 void start(){
  if(active||worker||jobs.isEmpty())return;
  auto& j=jobs.front();stop=false;
  if(!QDir().mkpath(QFileInfo(j.folder).absolutePath())){status->setText("Cannot create output folder.");return;}
  process.setStandardOutputFile(j.folder+".render.log",QIODevice::Append);
  process.setProcessChannelMode(QProcess::MergedChannels);
  initial=j.completed();elapsed.start();active=true;timer.start(1000);updateProgress();
  process.start(QCoreApplication::applicationDirPath()+"/Engine.exe",j.args);
 }
 void finish(bool ok){
  if(!active)return;
  updateProgress();timer.stop();active=false;
  if(!ok||progress->value()!=progress->maximum()){
   status->setText("Stopped. Check the render log. Remove and re-add with Resume to continue.");
   status->setToolTip(jobs.front().folder+".render.log");return;
  }
  jobs.removeFirst();delete list->takeItem(0);
  status->setText(jobs.isEmpty()?"Queue complete":"Shot complete");
  if(!stop)start();
 }
 void decodeVideo(){
  if(worker){cancel=true;return;}
  if(active)return;
  auto input=QFileDialog::getOpenFileName(this,"Video",{},"Video (*.mp4 *.mov *.avi *.mkv *.wmv *.webm)");
  if(input.isEmpty())return;
  auto dir=QFileDialog::getExistingDirectory(this,"Empty PNG folder");if(dir.isEmpty())return;
  auto rate=fps->currentText().toInt();cancel=false;
  status->setText("Decoding video. Press Decode video again to cancel.");
  auto result=std::make_shared<QString>();
  worker=QThread::create([this,input,dir,rate,result]{
   try{decode(input,dir,rate,cancel);}catch(const std::exception& e){*result=QString::fromUtf8(e.what());}
  });
  connect(worker,&QThread::finished,this,[this,dir,result]{
   worker->deleteLater();worker=nullptr;
   if(result->isEmpty()){frames->setText(dir);status->setText("Frames ready. Enter the screen object name.");}
   else status->setText(*result);
  });
  worker->start();
 }
 void card(bool title){
  QImage image;
  if(title){
   auto text=QInputDialog::getMultiLineText(this,"Title card","Text");if(text.isEmpty())return;
   image=titleCard(text);
  }else{
   auto path=QFileDialog::getOpenFileName(this,"Photo",{},"Images (*.png *.jpg *.jpeg *.bmp)");
   if(path.isEmpty())return;
   QImageReader reader(path);reader.setAutoTransform(true);image=reader.read();
  }
  auto file=QFileDialog::getSaveFileName(this,"Save new card","Card.glb","GLB (*.glb)");
  if(file.isEmpty())return;
  if(!file.endsWith(".glb",Qt::CaseInsensitive))file+=".glb";
  saveCard(image,file);status->setText("Card ready. Import the GLB in Assets.");
 }
public:
 Queue(QWidget* parent,const QString& path):QDialog(parent){
  setWindowTitle("Cinema Render Queue");setObjectName("cinemaQueue");resize(720,610);
  auto* main=new QVBoxLayout(this);auto* form=new QFormLayout;main->addLayout(form);
  auto field=[&](QString label,QString filter){
   auto* edit=new QLineEdit;auto* row=new QHBoxLayout;auto* browse=new QPushButton("Browse...");
   row->addWidget(edit);row->addWidget(browse);form->addRow(label,row);
   connect(browse,&QPushButton::clicked,this,[=]{
    auto dir=edit==shot?QFileInfo(project->text()).absolutePath()+"/Assets/Cutscenes":QString();
    auto file=filter.isEmpty()?QFileDialog::getExistingDirectory(this,label):QFileDialog::getOpenFileName(this,label,dir,filter);
    if(!file.isEmpty())edit->setText(file);
   });return edit;
  };
  project=field("Project","Project (*.e999project)");project->setText(path);
  shot=field("Cutscene","Cutscene (*.e999seq)");output=field("Output",{});
  auto* quality=new QHBoxLayout;form->addRow("Render",quality);
  size=new QComboBox;size->addItems({"3840x2160","1920x1080","960x540","7680x4320"});quality->addWidget(size);
  fps=new QComboBox;fps->addItems({"24","25","30","50","60"});quality->addWidget(fps);quality->addWidget(new QLabel("FPS"));
  samples=new QSpinBox;samples->setRange(1,e999::cinema_sampling::Maximum);samples->setValue(e999::cinema_sampling::Default);samples->setSuffix(" samples");quality->addWidget(samples);
  auto* range=new QHBoxLayout;form->addRow("Frames (inclusive)",range);
  first=new QSpinBox;first->setRange(0,999998);last=new QSpinBox;last->setRange(-1,999998);last->setValue(-1);last->setSpecialValueText("End of shot");
  range->addWidget(first);range->addWidget(new QLabel("to"));range->addWidget(last);
  lens=new QLineEdit;lens->setPlaceholderText("Project default");range->addWidget(new QLabel("Lens radius"));range->addWidget(lens);
  auto* options=new QHBoxLayout;form->addRow("Output options",options);
  exr=new QCheckBox("EXR beauty (off = PNG)");passes=new QCheckBox("EXR passes");resume=new QCheckBox("Resume");
  dlaa=new QCheckBox("NVIDIA DLAA (PNG)");
  dlaa->setToolTip("Native RTX anti-aliasing over accumulated samples. Requires supported NVIDIA hardware and driver. EXR stays linear.");
  connect(exr,&QCheckBox::toggled,this,[this](bool on){if(on)dlaa->setChecked(false);dlaa->setEnabled(!on);});
  for(auto* c:{exr,passes,resume})options->addWidget(c);
  rr=new QCheckBox("NVIDIA Ray Reconstruction");
  rr->setToolTip("Native RTX denoising for PNG and linear EXR beauty. Try 1024 samples. No effect on EXR passes.");
  auto* ai=new QHBoxLayout;form->addRow("Reconstruction",ai);ai->addWidget(rr);ai->addWidget(dlaa);
  connect(rr,&QCheckBox::toggled,this,[this](bool on){if(on)dlaa->setChecked(false);});
  connect(dlaa,&QCheckBox::toggled,this,[this](bool on){if(on)rr->setChecked(false);});
  screen=new QLineEdit;screen->setPlaceholderText("Optional mesh name");form->addRow("Screen object",screen);frames=field("Video frames",{});
  auto* media=new QHBoxLayout;main->addLayout(media);
  auto button=[&](QHBoxLayout* row,QString label,std::function<void()> fn){
   auto* b=new QPushButton(label);b->setAutoDefault(false);row->addWidget(b);
   connect(b,&QPushButton::clicked,this,[this,fn]{try{fn();}catch(const std::exception& e){QMessageBox::warning(this,"Cinema",QString::fromUtf8(e.what()));}});
  };
  button(media,"Photo to GLB",[this]{card(false);});button(media,"Title to GLB",[this]{card(true);});
  button(media,"Decode video",[this]{decodeVideo();});
  main->addWidget(list);main->addWidget(progress);status->setWordWrap(true);main->addWidget(status);
  auto* actions=new QHBoxLayout;main->addLayout(actions);
  button(actions,"Add shot",[this]{
   if(worker)return;
   auto j=makeJob(project->text(),shot->text(),output->text(),size->currentText(),fps->currentText().toInt(),samples->value(),exr->isChecked(),passes->isChecked(),resume->isChecked(),first->value(),last->value(),lens->text().trimmed(),screen->text().trimmed(),frames->text());
   if(rr->isChecked())j.args<<"--rr";
   else if(dlaa->isChecked())j.args<<"--dlaa";
   for(auto& old:jobs)if(old.folder.compare(j.folder,Qt::CaseInsensitive)==0)throw std::runtime_error("Choose a different output folder for each queued shot.");
   list->addItem(QString("%1   |   %2   |   %3–%4   |   %5 samples").arg(QFileInfo(j.folder).fileName(),size->currentText()).arg(j.first).arg(j.last).arg(samples->value())+(rr->isChecked()?" + RR":dlaa->isChecked()?" + DLAA":""));jobs.append(j);
  });
  button(actions,"Remove",[this]{int i=list->currentRow();if(!active&&i>=0){jobs.removeAt(i);delete list->takeItem(i);}});
  button(actions,"Render queue",[this]{start();});
  button(actions,"Stop after shot",[this]{stop=true;});
  connect(&timer,&QTimer::timeout,this,[this]{updateProgress();});
  connect(&process,&QProcess::finished,this,[this](int code,QProcess::ExitStatus exit){finish(code==0&&exit==QProcess::NormalExit);});
  connect(&process,&QProcess::errorOccurred,this,[this](QProcess::ProcessError e){if(e==QProcess::FailedToStart)finish(false);});
 }
 ~Queue()override{if(worker){cancel=true;worker->wait();delete worker;}}
 void reject()override{
  if(active||worker){status->setText("Press Esc in Engine to interrupt a shot, or cancel decoding first.");return;}
  QDialog::reject();
 }
};
void open(QWidget* parent,const QString& project){
 auto* dialog=parent->findChild<QDialog*>("cinemaQueue");
 if(!dialog)dialog=new Queue(parent,project);
 dialog->show();dialog->raise();dialog->activateWindow();
}
}
