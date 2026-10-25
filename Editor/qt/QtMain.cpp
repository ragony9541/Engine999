#include "Engine/core/BuildVersion.h"
#include "Engine/core/CrashReport.h"
#include "Engine/renderer/resources/TextureCooking.h"
#include "QtStudioApplication.h"
#include "project/ProjectCreation.h"
#include "storage/StudioLog.h"
#include <QDesktopServices>
#include <QDir>
#include <QElapsedTimer>
#include <QLinearGradient>
#include <QPainter>
#include <QPainterPath>
#include <QSplashScreen>
#include <QTimer>
#include <QUrl>
#include <QApplication>
#include <QDialog>
#include <QVBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QPushButton>
#include <QFileDialog>
#include <QFileInfo>
#include <QMessageBox>
#include <QSettings>
#include <QPalette>
#include <iostream>

static void ApplyStudioPalette(){
 QPalette palette;
 for(auto group:{QPalette::Active,QPalette::Inactive,QPalette::Disabled}){
  const bool disabled=group==QPalette::Disabled;
  palette.setColor(group,QPalette::Window,QColor("#202328"));
  palette.setColor(group,QPalette::WindowText,QColor(disabled?"#8993a2":"#d9dee7"));
  palette.setColor(group,QPalette::Base,QColor("#191c21"));
  palette.setColor(group,QPalette::AlternateBase,QColor("#252a32"));
  palette.setColor(group,QPalette::Text,QColor(disabled?"#8993a2":"#d9dee7"));
  palette.setColor(group,QPalette::Button,QColor(disabled?"#292d34":"#343a44"));
  palette.setColor(group,QPalette::ButtonText,QColor(disabled?"#8993a2":"#d9dee7"));
  palette.setColor(group,QPalette::Highlight,QColor("#365780"));
  palette.setColor(group,QPalette::HighlightedText,QColor("#ffffff"));
  palette.setColor(group,QPalette::ToolTipBase,QColor("#292d34"));
  palette.setColor(group,QPalette::ToolTipText,QColor("#d9dee7"));
  palette.setColor(group,QPalette::Light,QColor("#505a68"));
  palette.setColor(group,QPalette::Midlight,QColor("#414b5a"));
  palette.setColor(group,QPalette::Mid,QColor("#343a44"));
  palette.setColor(group,QPalette::Dark,QColor("#14171c"));
  palette.setColor(group,QPalette::Shadow,QColor("#101216"));
  palette.setColor(group,QPalette::BrightText,QColor("#ffffff"));
  palette.setColor(group,QPalette::Link,QColor("#8bb8ef"));
  palette.setColor(group,QPalette::LinkVisited,QColor("#b7a1df"));
 }
 QApplication::setPalette(palette);
}

// Start-up splash: Assets/Editor/Splash.png beside the editor when present, otherwise a drawn logo.
static QPixmap SplashImage(){
 QPixmap custom(QCoreApplication::applicationDirPath()+"/Assets/Editor/Splash.png");if(!custom.isNull())return custom;
 QPixmap image(640,360);QPainter p(&image);p.setRenderHint(QPainter::Antialiasing);
 QLinearGradient sky(0,0,0,360);sky.setColorAt(0,QColor("#0b0e1a"));sky.setColorAt(1,QColor("#1c2240"));p.fillRect(image.rect(),sky);
 for(int i=0;i<60;++i){const int x=(i*197)%640,y=(i*83)%220;p.setPen(QColor(255,255,255,40+(i*37)%120));p.drawPoint(x,y);}
 QPainterPath moon;moon.addEllipse(QPointF(118,150),58,58);QPainterPath bite;bite.addEllipse(QPointF(142,132),52,52);p.fillPath(moon.subtracted(bite),QColor("#e9e2c8"));
 p.setPen(QColor("#f1f3f8"));QFont title("Segoe UI",44,QFont::DemiBold);p.setFont(title);p.drawText(QRect(200,100,420,70),Qt::AlignLeft|Qt::AlignVCenter,"NightNine");
 p.setPen(QColor("#9aa6bd"));QFont sub("Segoe UI",13);p.setFont(sub);p.drawText(QRect(204,170,420,30),Qt::AlignLeft|Qt::AlignVCenter,"Engine 999  ·  "+QCoreApplication::applicationVersion());
 p.setPen(QColor(255,255,255,28));p.drawLine(0,318,640,318);return image;}
static void SplashMessage(QSplashScreen* splash,const QString& text){if(!splash)return;splash->showMessage(text,Qt::AlignLeft|Qt::AlignBottom,QColor("#c9d1e0"));QApplication::processEvents();}
static bool Welcome(std::filesystem::path& project){
 QDialog dialog;dialog.setWindowTitle("NightNine — Projects");dialog.resize(640,420);auto* layout=new QVBoxLayout(&dialog);layout->addWidget(new QLabel("Open a project to develop it. Export a game EXE from the Project menu.",&dialog));auto* list=new QListWidget(&dialog);layout->addWidget(list);QSettings settings;
 for(auto file:settings.value("projects/recent").toStringList()){auto* item=new QListWidgetItem(QFileInfo(file).completeBaseName()+"\n"+file,list);item->setData(Qt::UserRole,file);if(!QFileInfo::exists(file))item->setFlags(item->flags()&~Qt::ItemIsEnabled);}
 auto open=[&](QString file){if(file.isEmpty())return;try{e999::ProjectDocument check;check.Load(file.toStdWString());project=file.toStdWString();dialog.accept();}catch(const std::exception& error){QMessageBox::warning(&dialog,"Cannot open project",QString::fromUtf8(error.what()));}};
 auto* recent=new QPushButton("Open selected recent project",&dialog);layout->addWidget(recent);QObject::connect(recent,&QPushButton::clicked,&dialog,[&]{if(auto* item=list->currentItem())open(item->data(Qt::UserRole).toString());});QObject::connect(list,&QListWidget::itemDoubleClicked,&dialog,[&](QListWidgetItem* item){open(item->data(Qt::UserRole).toString());});
 auto* browse=new QPushButton("Open project…",&dialog);layout->addWidget(browse);QObject::connect(browse,&QPushButton::clicked,&dialog,[&]{open(QFileDialog::getOpenFileName(&dialog,"Open project",settings.value("projects/lastFolder").toString(),"Engine project (*.e999project)"));});
 auto* create=new QPushButton("New project…",&dialog);layout->addWidget(create);QObject::connect(create,&QPushButton::clicked,&dialog,[&]{std::filesystem::path target;QString templateId;if(!e999::ChooseProjectLocation(&dialog,"New project","MyGame",target,&templateId))return;
  try{e999::CreateProjectFromTemplate(std::filesystem::path(QCoreApplication::applicationDirPath().toStdWString()),target,templateId);project=target;dialog.accept();}catch(const std::exception& error){QMessageBox::warning(&dialog,"Cannot create project",QString::fromUtf8(error.what()));}});
 auto* temporary=new QPushButton("Temporary graphics test (save later)",&dialog);layout->addWidget(temporary);QObject::connect(temporary,&QPushButton::clicked,&dialog,[&]{project.clear();dialog.accept();});
 auto* logs=new QPushButton("Open log folder",&dialog);layout->addWidget(logs);QObject::connect(logs,&QPushButton::clicked,&dialog,[]{QDesktopServices::openUrl(QUrl::fromLocalFile(e999::studiolog::Folder()));});
 return dialog.exec()==QDialog::Accepted;
}
int main(int argc,char** argv){e999::crash::Install(L"Editor");e999::texturecook::EnableBackgroundCooking(true);QApplication app(argc,argv);QApplication::setOrganizationName("Engine999");QApplication::setApplicationName("Studio");QApplication::setApplicationVersion(e999::BuildVersion);QApplication::setStyle("Fusion");ApplyStudioPalette();app.setQuitOnLastWindowClosed(false);e999::studiolog::Start();bool test=false;try{auto args=app.arguments();
 // --save-splash <file.png>: writes the start-up image (a template for Assets/Editor/Splash.png) and exits.
 if(const auto at=args.indexOf("--save-splash");at>0&&at+1<args.size())return SplashImage().save(args[at+1])?0:1;test=args.contains("--ntc-preview-smoke")||args.contains("--hair-preview-smoke")||args.contains("--skin-preview-smoke")||args.contains("--ctf-preview-smoke")||args.contains("--ser-preview-smoke")||args.contains("--omm-preview-smoke")||args.contains("--nrc-preview-smoke")||args.contains("--rt-preview-smoke")||args.contains("--studio-smoke")||args.contains("--scene-assets-smoke")||args.contains("--workflow-smoke")||args.contains("--gizmo-smoke")||args.contains("--lighting-smoke")||args.contains("--production-smoke");std::filesystem::path project;for(int i=1;i<args.size();++i)if(!args[i].startsWith("--"))project=args[i].toStdWString();
 // Splash only for interactive starts (tests and benchmarks run unattended).
 const bool interactive=!test&&!qEnvironmentVariableIsSet("E999_EDITOR_BENCHMARK")&&!qEnvironmentVariableIsSet("E999_BACKGROUND");std::unique_ptr<QSplashScreen> splash;
 if(interactive){splash=std::make_unique<QSplashScreen>(SplashImage());splash->show();SplashMessage(splash.get(),"Starting…");QElapsedTimer shown;shown.start();while(shown.elapsed()<700)QApplication::processEvents(QEventLoop::AllEvents,50);}
 if(project.empty()&&!test&&!qEnvironmentVariableIsSet("E999_EDITOR_BENCHMARK")){if(splash)splash->hide();if(!Welcome(project))return 0;if(splash)splash->show();}
 SplashMessage(splash.get(),project.empty()?"Preparing a temporary project…":"Opening "+QFileInfo(QString::fromStdWString(project.wstring())).completeBaseName()+"…");
 std::cout<<"NightNine "<<e999::BuildVersion<<" log: "<<e999::studiolog::Path().toStdString()<<std::endl;
 e999::QtStudioApplication studio(test,project);if(splash){SplashMessage(splash.get(),"Starting the renderer…");QTimer::singleShot(0,splash.get(),[&]{splash->finish(&studio);});}return studio.Run();}catch(const std::exception& e){std::cerr<<e.what()<<'\n';if(!test)QMessageBox::critical(nullptr,"NightNine could not start",QString::fromUtf8(e.what()));return 1;}}