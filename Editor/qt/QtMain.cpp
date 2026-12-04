#include <QFontDatabase>
#include <cstdlib>
#include "Engine/core/BuildVersion.h"
#include "Engine/core/CrashReport.h"
#include "Engine/renderer/resources/TextureCooking.h"
#include "QtStudioApplication.h"
#include "project/ProjectHub.h"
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
  palette.setColor(group,QPalette::Window,QColor("#1f1f22"));
  palette.setColor(group,QPalette::WindowText,QColor(disabled?"#7c7c84":"#ececf1"));
  palette.setColor(group,QPalette::Base,QColor("#18181b"));
  palette.setColor(group,QPalette::AlternateBase,QColor("#222226"));
  palette.setColor(group,QPalette::Text,QColor(disabled?"#7c7c84":"#ececf1"));
  palette.setColor(group,QPalette::Button,QColor(disabled?"#26262a":"#323236"));
  palette.setColor(group,QPalette::ButtonText,QColor(disabled?"#7c7c84":"#ececf1"));
  palette.setColor(group,QPalette::Highlight,QColor("#0a6fdc"));
  palette.setColor(group,QPalette::HighlightedText,QColor("#ffffff"));
  palette.setColor(group,QPalette::ToolTipBase,QColor("#2c2c30"));
  palette.setColor(group,QPalette::ToolTipText,QColor("#ececf1"));
  palette.setColor(group,QPalette::Light,QColor("#55555c"));
  palette.setColor(group,QPalette::Midlight,QColor("#45454b"));
  palette.setColor(group,QPalette::Mid,QColor("#35353a"));
  palette.setColor(group,QPalette::Dark,QColor("#141416"));
  palette.setColor(group,QPalette::Shadow,QColor("#101216"));
  palette.setColor(group,QPalette::BrightText,QColor("#ffffff"));
  palette.setColor(group,QPalette::Link,QColor("#4da3ff"));
  palette.setColor(group,QPalette::LinkVisited,QColor("#b7a1df"));
 }
 QApplication::setPalette(palette);
 /* 1.4 look: Segoe UI Variable at medium weight, a touch heavier than the default for long sessions. */
 QFont font(QFontDatabase::hasFamily("Segoe UI Variable Text")?"Segoe UI Variable Text":"Segoe UI",10);font.setWeight(QFont::Medium);font.setHintingPreference(QFont::PreferFullHinting);QApplication::setFont(font);
}

// Start-up splash: Assets/Editor/Splash.png beside the editor when present, otherwise a drawn logo.
static QPixmap SplashImage(){
 QPixmap custom(QCoreApplication::applicationDirPath()+"/Assets/Editor/Splash.png");if(!custom.isNull())return custom;
 QPixmap image(640,360);QPainter p(&image);p.setRenderHint(QPainter::Antialiasing);
 QLinearGradient sky(0,0,0,360);sky.setColorAt(0,QColor("#0b0e1a"));sky.setColorAt(1,QColor("#1c2240"));p.fillRect(image.rect(),sky);
 for(int i=0;i<60;++i){const int x=(i*197)%640,y=(i*83)%220;p.setPen(QColor(255,255,255,40+(i*37)%120));p.drawPoint(x,y);}
 QPainterPath moon;moon.addEllipse(QPointF(118,150),58,58);QPainterPath bite;bite.addEllipse(QPointF(142,132),52,52);p.fillPath(moon.subtracted(bite),QColor("#e9e2c8"));
 p.setPen(QColor("#f1f3f8"));QFont title("Segoe UI",44,QFont::DemiBold);p.setFont(title);p.drawText(QRect(200,100,420,70),Qt::AlignLeft|Qt::AlignVCenter,"Engine999");
 p.setPen(QColor("#9aa6bd"));QFont sub("Segoe UI",13);p.setFont(sub);p.drawText(QRect(204,170,420,30),Qt::AlignLeft|Qt::AlignVCenter,QCoreApplication::applicationVersion());
 p.setPen(QColor(255,255,255,28));p.drawLine(0,318,640,318);return image;}
static void SplashMessage(QSplashScreen* splash,const QString& text){if(!splash)return;splash->showMessage(text,Qt::AlignLeft|Qt::AlignBottom,QColor("#c9d1e0"));QApplication::processEvents();}
int main(int argc,char** argv){e999::crash::Install(L"Editor");e999::texturecook::EnableBackgroundCooking(true);QApplication app(argc,argv);QApplication::setOrganizationName("Engine999");QApplication::setApplicationName("Studio");QApplication::setApplicationVersion(e999::BuildVersion);QApplication::setStyle("Fusion");ApplyStudioPalette();app.setQuitOnLastWindowClosed(false);e999::studiolog::Start();bool test=false;try{auto args=app.arguments();
 // --save-splash <file.png>: writes the start-up image (a template for Assets/Editor/Splash.png) and exits.
 if(const auto at=args.indexOf("--save-splash");at>0&&at+1<args.size())return SplashImage().save(args[at+1])?0:1;
 // --save-hub <prefix>: writes the project hub pages to <prefix>0.png / <prefix>1.png and exits.
 if(const auto at=args.indexOf("--save-hub");at>0&&at+1<args.size()){std::filesystem::path unused;e999::ShowProjectHub(unused,args[at+1]);return 0;}test=args.contains("--ntc-preview-smoke")||args.contains("--hair-preview-smoke")||args.contains("--skin-preview-smoke")||args.contains("--ctf-preview-smoke")||args.contains("--ser-preview-smoke")||args.contains("--omm-preview-smoke")||args.contains("--nrc-preview-smoke")||args.contains("--rt-preview-smoke")||args.contains("--studio-smoke")||args.contains("--scene-assets-smoke")||args.contains("--workflow-smoke")||args.contains("--gizmo-smoke")||args.contains("--lighting-smoke")||args.contains("--production-smoke");std::filesystem::path project;for(int i=1;i<args.size();++i)if(!args[i].startsWith("--"))project=args[i].toStdWString();
 // Splash only for interactive starts (tests and benchmarks run unattended).
 const bool interactive=!test&&!qEnvironmentVariableIsSet("E999_EDITOR_BENCHMARK")&&!qEnvironmentVariableIsSet("E999_BACKGROUND");std::unique_ptr<QSplashScreen> splash;
 if(interactive){splash=std::make_unique<QSplashScreen>(SplashImage());splash->show();SplashMessage(splash.get(),"Starting…");QElapsedTimer shown;shown.start();while(shown.elapsed()<700)QApplication::processEvents(QEventLoop::AllEvents,50);}
 // --save-editor <file.png>: dev flag, opens a temporary project, saves a screenshot of the editor window after 8 s and exits.
 const auto saveEditor=args.indexOf("--save-editor");const QString editorShot=saveEditor>0&&saveEditor+1<args.size()?args[saveEditor+1]:QString{};
 if(project.empty()&&!test&&editorShot.isEmpty()&&!qEnvironmentVariableIsSet("E999_EDITOR_BENCHMARK")){if(splash)splash->hide();if(!e999::ShowProjectHub(project))return 0;if(splash)splash->show();}
 SplashMessage(splash.get(),project.empty()?"Preparing a temporary project…":"Opening "+QFileInfo(QString::fromStdWString(project.wstring())).completeBaseName()+"…");
 std::cout<<"Engine999 "<<e999::BuildVersion<<" log: "<<e999::studiolog::Path().toStdString()<<std::endl;
 e999::QtStudioApplication studio(test,project);if(splash){SplashMessage(splash.get(),"Starting the renderer…");QTimer::singleShot(0,splash.get(),[&]{splash->finish(&studio);});}if(!editorShot.isEmpty())QTimer::singleShot(8000,&studio,[&]{studio.grab().save(editorShot);std::_Exit(0);});return studio.Run();}catch(const std::exception& e){std::cerr<<e.what()<<'\n';if(!test)QMessageBox::critical(nullptr,"Engine999 could not start",QString::fromUtf8(e.what()));return 1;}}