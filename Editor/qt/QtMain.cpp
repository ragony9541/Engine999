#include "Engine/core/BuildVersion.h"
#include "Engine/core/CrashReport.h"
#include "Engine/renderer/resources/TextureCooking.h"
#include "QtStudioApplication.h"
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

static bool Welcome(std::filesystem::path& project){
 QDialog dialog;dialog.setWindowTitle("Engine Studio — Projects");dialog.resize(640,380);auto* layout=new QVBoxLayout(&dialog);layout->addWidget(new QLabel("Open a project to develop it. Export a game EXE from the Project menu.",&dialog));auto* list=new QListWidget(&dialog);layout->addWidget(list);QSettings settings;
 for(auto file:settings.value("projects/recent").toStringList()){auto* item=new QListWidgetItem(QFileInfo(file).completeBaseName()+"\n"+file,list);item->setData(Qt::UserRole,file);if(!QFileInfo::exists(file))item->setFlags(item->flags()&~Qt::ItemIsEnabled);}
 auto open=[&](QString file){if(file.isEmpty())return;try{e999::ProjectDocument check;check.Load(file.toStdWString());project=file.toStdWString();dialog.accept();}catch(const std::exception& error){QMessageBox::warning(&dialog,"Cannot open project",QString::fromUtf8(error.what()));}};
 auto* recent=new QPushButton("Open selected recent project",&dialog);layout->addWidget(recent);QObject::connect(recent,&QPushButton::clicked,&dialog,[&]{if(auto* item=list->currentItem())open(item->data(Qt::UserRole).toString());});QObject::connect(list,&QListWidget::itemDoubleClicked,&dialog,[&](QListWidgetItem* item){open(item->data(Qt::UserRole).toString());});
 auto* browse=new QPushButton("Open project…",&dialog);layout->addWidget(browse);QObject::connect(browse,&QPushButton::clicked,&dialog,[&]{open(QFileDialog::getOpenFileName(&dialog,"Open project",settings.value("projects/lastFolder").toString(),"Engine project (*.e999project)"));});
 auto* create=new QPushButton("Create project in an empty folder…",&dialog);layout->addWidget(create);QObject::connect(create,&QPushButton::clicked,&dialog,[&]{auto file=QFileDialog::getSaveFileName(&dialog,"New project — choose an empty folder",settings.value("projects/lastFolder").toString(),"Engine project (*.e999project)");if(file.isEmpty())return;if(!file.endsWith(".e999project",Qt::CaseInsensitive))file+=".e999project";try{std::filesystem::path target=file.toStdWString();if(std::filesystem::exists(target.parent_path())&&!std::filesystem::is_empty(target.parent_path()))throw std::runtime_error("Choose an empty folder so existing project files are preserved.");e999::ProjectDocument next;next.Gallery();next.Save(target);auto bin=std::filesystem::path(QCoreApplication::applicationDirPath().toStdWString());std::filesystem::copy_file(bin/"Assets/Studio/Engine.rb",next.root/"Scripts/Engine.rb");project=target;dialog.accept();}catch(const std::exception& error){QMessageBox::warning(&dialog,"Cannot create project",QString::fromUtf8(error.what()));}});
 auto* temporary=new QPushButton("Temporary graphics test (save later)",&dialog);layout->addWidget(temporary);QObject::connect(temporary,&QPushButton::clicked,&dialog,[&]{project.clear();dialog.accept();});return dialog.exec()==QDialog::Accepted;
}
int main(int argc,char** argv){e999::crash::Install(L"Editor");e999::texturecook::EnableBackgroundCooking(true);QApplication app(argc,argv);QApplication::setOrganizationName("Engine999");QApplication::setApplicationName("Studio");QApplication::setApplicationVersion(e999::BuildVersion);QApplication::setStyle("Fusion");ApplyStudioPalette();app.setQuitOnLastWindowClosed(false);bool test=false;try{auto args=app.arguments();test=args.contains("--ntc-preview-smoke")||args.contains("--hair-preview-smoke")||args.contains("--skin-preview-smoke")||args.contains("--ctf-preview-smoke")||args.contains("--ser-preview-smoke")||args.contains("--omm-preview-smoke")||args.contains("--nrc-preview-smoke")||args.contains("--rt-preview-smoke")||args.contains("--studio-smoke")||args.contains("--scene-assets-smoke")||args.contains("--workflow-smoke")||args.contains("--gizmo-smoke")||args.contains("--lighting-smoke")||args.contains("--production-smoke");std::filesystem::path project;for(int i=1;i<args.size();++i)if(!args[i].startsWith("--"))project=args[i].toStdWString();if(project.empty()&&!test&&!qEnvironmentVariableIsSet("E999_EDITOR_BENCHMARK")&&!Welcome(project))return 0;e999::QtStudioApplication studio(test,project);return studio.Run();}catch(const std::exception& e){std::cerr<<e.what()<<'\n';if(!test)QMessageBox::critical(nullptr,"Engine Studio could not start",QString::fromUtf8(e.what()));return 1;}}
