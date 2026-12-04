#include "ProjectHub.h"
#include "ProjectCreation.h"
#include "Engine/authoring/ProjectDocument.h"
#include "../storage/StudioLog.h"
#include <QApplication>
#include <QButtonGroup>
#include <QDateTime>
#include <QDesktopServices>
#include <QDialog>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFrame>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QPainter>
#include <QPainterPath>
#include <QProcess>
#include <QPushButton>
#include <QScreen>
#include <QSettings>
#include <QShortcut>
#include <QStackedWidget>
#include <QStyledItemDelegate>
#include <QUrl>
#include <QVBoxLayout>
namespace e999 {
namespace {
const char* HubStyle=R"(
QDialog#projectHub{background:#202328;}
#hubSidebar{background:#16191e;border-right:1px solid #2a2f37;}
#hubTitle{font-size:20pt;font-weight:600;color:#f1f3f8;}
#hubVersion{color:#7d8796;}
#hubHeading{font-size:18pt;font-weight:600;color:#f1f3f8;}
#hubHint{color:#8993a2;}
#hubEmptyTitle{font-size:14pt;font-weight:600;color:#d9dee7;}
QPushButton[nav="true"]{text-align:left;padding:10px 14px;border:none;border-radius:6px;background:transparent;font-size:11pt;color:#c9d1e0;}
QPushButton[nav="true"]:hover{background:#232830;}
QPushButton[nav="true"]:checked{background:#2b3a50;color:#ffffff;}
QPushButton[link="true"]{text-align:left;padding:6px 14px;border:none;background:transparent;color:#8bb8ef;}
QPushButton[link="true"]:hover{color:#b5d3f7;}
QPushButton[primary="true"]{background:#3d6fb0;color:#ffffff;border:none;border-radius:6px;padding:8px 20px;font-weight:600;}
QPushButton[primary="true"]:hover{background:#4a7fc4;}
QPushButton[primary="true"]:disabled{background:#2c3542;color:#7d8796;}
QPushButton[secondary="true"]{background:#2c323b;border:1px solid #3a414c;border-radius:6px;padding:8px 16px;color:#d9dee7;}
QPushButton[secondary="true"]:hover{background:#353c47;}
QLineEdit{padding:7px 10px;border:1px solid #343a44;border-radius:6px;background:#191c21;selection-background-color:#365780;}
QLineEdit:focus{border-color:#4a7fc4;}
QListWidget{border:none;background:transparent;outline:0;}
#hubFormPanel{background:#1b1e23;border-left:1px solid #2a2f37;}
)";
enum Role{FileRole=Qt::UserRole,MissingRole,WhenRole};
QString When(const QDateTime& time){const auto days=time.date().daysTo(QDate::currentDate());
 if(days<=0)return "Today, "+time.toString("HH:mm");if(days==1)return "Yesterday";if(days<30)return QString::number(days)+" days ago";return time.date().toString("yyyy-MM-dd");}
// Project row: coloured initial, name, folder (elided in the middle) and when the project was last saved.
class ProjectRow final:public QStyledItemDelegate{public:using QStyledItemDelegate::QStyledItemDelegate;
 QSize sizeHint(const QStyleOptionViewItem&,const QModelIndex&)const override{return {1,68};}
 void paint(QPainter* p,const QStyleOptionViewItem& o,const QModelIndex& index)const override{p->save();p->setRenderHint(QPainter::Antialiasing);
  const QRectF r=QRectF(o.rect).adjusted(2,2,-2,-2);const bool selected=o.state&QStyle::State_Selected,hover=o.state&QStyle::State_MouseOver,missing=index.data(MissingRole).toBool();
  if(selected||hover){p->setPen(Qt::NoPen);p->setBrush(QColor(selected?"#2b3a50":"#262b33"));p->drawRoundedRect(r,8,8);}
  const QString name=index.data(Qt::DisplayRole).toString();const QRectF badge(r.left()+14,r.center().y()-20,40,40);
  p->setPen(Qt::NoPen);p->setBrush(missing?QColor("#3a3f48"):QColor::fromHsv(int(qHash(name)%360),110,150));p->drawRoundedRect(badge,9,9);
  QFont initial=o.font;initial.setBold(true);if(initial.pointSizeF()>0)initial.setPointSizeF(initial.pointSizeF()+4);p->setFont(initial);p->setPen(QColor("#ffffff"));p->drawText(badge,Qt::AlignCenter,name.left(1).toUpper());
  QFont title=o.font;title.setBold(true);if(title.pointSizeF()>0)title.setPointSizeF(title.pointSizeF()+1.5);const QFontMetrics titleMetrics(title),metrics(o.font);
  const QString when=missing?"Not found":index.data(WhenRole).toString();const qreal whenWidth=metrics.horizontalAdvance(when)+20;
  const QRectF text(badge.right()+14,r.top()+12,r.width()-badge.width()-48-whenWidth,r.height()-24);
  p->setFont(title);p->setPen(QColor(missing?"#8993a2":"#f1f3f8"));p->drawText(text,Qt::AlignLeft|Qt::AlignTop,titleMetrics.elidedText(name,Qt::ElideRight,int(text.width())));
  p->setFont(o.font);p->setPen(QColor("#8993a2"));p->drawText(text,Qt::AlignLeft|Qt::AlignBottom,metrics.elidedText(QDir::toNativeSeparators(QFileInfo(index.data(FileRole).toString()).absolutePath()),Qt::ElideMiddle,int(text.width())));
  p->setPen(QColor(missing?"#e5a55a":"#8993a2"));p->drawText(QRectF(r.right()-whenWidth-18,r.top(),whenWidth,r.height()),Qt::AlignRight|Qt::AlignVCenter,when);p->restore();}};
QPushButton* Button(const QString& text,const char* kind,QWidget* parent){auto* b=new QPushButton(text,parent);b->setProperty(kind,true);b->setCursor(Qt::PointingHandCursor);b->setAutoDefault(false);return b;}
QLabel* Label(const QString& text,const char* name,QWidget* parent){auto* l=new QLabel(text,parent);l->setObjectName(name);l->setWordWrap(true);return l;}
}
bool ShowProjectHub(std::filesystem::path& project,const QString& snapshot){
 QDialog dialog;dialog.setObjectName("projectHub");dialog.setWindowTitle("Engine999");
 dialog.setWindowFlags(Qt::Window|Qt::WindowMinMaxButtonsHint|Qt::WindowCloseButtonHint);dialog.setStyleSheet(HubStyle);
 // Large like a launcher: about three quarters of the screen, centred.
 if(auto* screen=QGuiApplication::primaryScreen()){const QRect area=screen->availableGeometry();const QSize size(qBound(960,int(area.width()*0.72),area.width()),qBound(620,int(area.height()*0.76),area.height()));
  dialog.resize(size);dialog.move(area.center()-QPoint(size.width()/2,size.height()/2));}
 dialog.setMinimumSize(900,580);QSettings settings;
 auto* root=new QHBoxLayout(&dialog);root->setContentsMargins(0,0,0,0);root->setSpacing(0);

 // Sidebar.
 auto* sidebar=new QFrame(&dialog);sidebar->setObjectName("hubSidebar");sidebar->setFixedWidth(232);root->addWidget(sidebar);
 auto* side=new QVBoxLayout(sidebar);side->setContentsMargins(14,22,14,16);side->setSpacing(4);
 side->addWidget(Label("Engine999","hubTitle",sidebar));side->addWidget(Label("Version "+QCoreApplication::applicationVersion(),"hubVersion",sidebar));side->addSpacing(22);
 auto* projectsTab=Button("Projects","nav",sidebar);auto* newTab=Button("New project","nav",sidebar);
 for(auto* b:{projectsTab,newTab}){b->setCheckable(true);side->addWidget(b);}
 auto* tabs=new QButtonGroup(sidebar);tabs->addButton(projectsTab,0);tabs->addButton(newTab,1);tabs->setExclusive(true);
 side->addStretch(1);
 auto* quick=Button("Try a quick test scene","link",sidebar);quick->setToolTip("Opens a temporary scene without making a project.\nUse File > Save As later to keep it.");side->addWidget(quick);
 const QString docs=QCoreApplication::applicationDirPath()+"/Docs";
 auto* guides=Button("User guides","link",sidebar);guides->setToolTip(QDir::toNativeSeparators(docs));guides->setVisible(QDir(docs).exists());side->addWidget(guides);
 auto* logs=Button("Log folder","link",sidebar);logs->setToolTip("Where the editor writes its session logs (useful when reporting a problem).");side->addWidget(logs);

 auto* pages=new QStackedWidget(&dialog);root->addWidget(pages,1);

 // Projects page.
 auto* projectsPage=new QWidget(pages);pages->addWidget(projectsPage);auto* pl=new QVBoxLayout(projectsPage);pl->setContentsMargins(32,26,32,22);pl->setSpacing(12);
 auto* header=new QHBoxLayout;header->setSpacing(10);header->addWidget(Label("Projects","hubHeading",projectsPage));header->addStretch(1);
 auto* search=new QLineEdit(projectsPage);search->setPlaceholderText("Search projects");search->setClearButtonEnabled(true);search->setFixedWidth(260);header->addWidget(search);
 auto* openOther=Button("Open from disk…","secondary",projectsPage);openOther->setToolTip("Open a .e999project file that is not in this list.");header->addWidget(openOther);
 auto* createButton=Button("New project","primary",projectsPage);header->addWidget(createButton);pl->addLayout(header);
 pl->addWidget(Label("Double-click a project to open it. Right-click for more options.","hubHint",projectsPage));
 auto* listStack=new QStackedWidget(projectsPage);pl->addWidget(listStack,1);
 auto* list=new QListWidget(listStack);list->setItemDelegate(new ProjectRow(list));list->setMouseTracking(true);list->setContextMenuPolicy(Qt::CustomContextMenu);list->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);listStack->addWidget(list);
 auto* empty=new QWidget(listStack);listStack->addWidget(empty);{auto* el=new QVBoxLayout(empty);el->addStretch(1);
  auto* title=Label("No projects yet","hubEmptyTitle",empty);title->setAlignment(Qt::AlignCenter);el->addWidget(title);
  auto* hint=Label("Start from a template: an empty scene, a playable character, a physics demo and more.","hubHint",empty);hint->setAlignment(Qt::AlignCenter);el->addWidget(hint);el->addSpacing(10);
  auto* row=new QHBoxLayout;row->addStretch(1);auto* first=Button("Create your first project","primary",empty);row->addWidget(first);row->addStretch(1);el->addLayout(row);el->addStretch(2);
  QObject::connect(first,&QPushButton::clicked,newTab,&QPushButton::click);}
 auto* noMatch=Label("No project matches the search.","hubHint",listStack);noMatch->setAlignment(Qt::AlignCenter);listStack->addWidget(noMatch);
 auto* footer=new QHBoxLayout;auto* openButton=Button("Open","primary",projectsPage);openButton->setEnabled(false);footer->addStretch(1);footer->addWidget(openButton);pl->addLayout(footer);

 auto recent=[&]{return settings.value("projects/recent").toStringList();};
 auto refresh=[&]{const QString filter=search->text().trimmed();list->clear();const auto files=recent();
  for(const auto& file:files){const QFileInfo info(file);const QString name=info.completeBaseName();
   if(!filter.isEmpty()&&!name.contains(filter,Qt::CaseInsensitive)&&!file.contains(filter,Qt::CaseInsensitive))continue;
   auto* item=new QListWidgetItem(name,list);item->setData(FileRole,file);item->setData(MissingRole,!info.exists());item->setData(WhenRole,info.exists()?When(info.lastModified()):QString());
   item->setToolTip(info.exists()?QDir::toNativeSeparators(file):"This project was moved or deleted:\n"+QDir::toNativeSeparators(file));}
  listStack->setCurrentIndex(files.isEmpty()?1:list->count()?0:2);if(list->count())list->setCurrentRow(0);};
 auto remove=[&](const QString& file){auto files=recent();files.removeAll(file);settings.setValue("projects/recent",files);refresh();};
 auto open=[&](const QString& file){if(file.isEmpty())return;
  if(!QFileInfo::exists(file)){if(QMessageBox::question(&dialog,"Project not found","The project is no longer at\n"+QDir::toNativeSeparators(file)+"\n\nRemove it from the list?")==QMessageBox::Yes)remove(file);return;}
  try{ProjectDocument check;check.Load(file.toStdWString());project=file.toStdWString();settings.setValue("projects/lastFolder",QFileInfo(file).absolutePath());dialog.accept();}
  catch(const std::exception& error){QMessageBox::warning(&dialog,"Cannot open project",QString::fromUtf8(error.what()));}};
 auto current=[&]{auto* item=list->currentItem();return item?item->data(FileRole).toString():QString();};
 QObject::connect(search,&QLineEdit::textChanged,&dialog,refresh);
 QObject::connect(list,&QListWidget::currentItemChanged,&dialog,[&](QListWidgetItem* item){openButton->setEnabled(item&&!item->data(MissingRole).toBool());});
 QObject::connect(list,&QListWidget::itemActivated,&dialog,[&](QListWidgetItem* item){open(item->data(FileRole).toString());});
 QObject::connect(openButton,&QPushButton::clicked,&dialog,[&]{open(current());});
 QObject::connect(list,&QListWidget::customContextMenuRequested,&dialog,[&](const QPoint& at){auto* item=list->itemAt(at);if(!item)return;const QString file=item->data(FileRole).toString();const bool missing=item->data(MissingRole).toBool();
  QMenu menu(&dialog);auto* openAction=menu.addAction("Open");openAction->setEnabled(!missing);
  auto* showAction=menu.addAction("Show in Explorer");showAction->setEnabled(!missing);menu.addSeparator();auto* removeAction=menu.addAction("Remove from list (files stay)");
  auto* chosen=menu.exec(list->viewport()->mapToGlobal(at));
  if(chosen==openAction)open(file);else if(chosen==showAction)QProcess::startDetached("explorer.exe",{"/select,",QDir::toNativeSeparators(file)});else if(chosen==removeAction)remove(file);});
 auto* removeKey=new QShortcut(QKeySequence::Delete,list);removeKey->setContext(Qt::WidgetShortcut);QObject::connect(removeKey,&QShortcut::activated,&dialog,[&]{if(!current().isEmpty())remove(current());});
 QObject::connect(openOther,&QPushButton::clicked,&dialog,[&]{open(QFileDialog::getOpenFileName(&dialog,"Open project",settings.value("projects/lastFolder").toString(),"Engine999 project (*.e999project)"));});

 // New project page: template cards on the left, name / location on the right.
 auto* newPage=new QWidget(pages);pages->addWidget(newPage);auto* nl=new QHBoxLayout(newPage);nl->setContentsMargins(0,0,0,0);nl->setSpacing(0);
 auto* pick=new QWidget(newPage);nl->addWidget(pick,1);auto* kl=new QVBoxLayout(pick);kl->setContentsMargins(32,26,24,22);kl->setSpacing(12);
 kl->addWidget(Label("New project","hubHeading",pick));kl->addWidget(Label("Pick a starting point. Everything can be changed later.","hubHint",pick));
 auto* templates=new QListWidget(pick);ShowTemplateCards(templates);kl->addWidget(templates,1);
 auto* panel=new QFrame(newPage);panel->setObjectName("hubFormPanel");panel->setFixedWidth(340);nl->addWidget(panel);
 auto* fl=new QVBoxLayout(panel);fl->setContentsMargins(24,30,24,22);fl->setSpacing(8);
 auto* chosenName=Label({},"hubEmptyTitle",panel);fl->addWidget(chosenName);auto* chosenText=Label({},"hubHint",panel);fl->addWidget(chosenText);fl->addSpacing(18);
 fl->addWidget(new QLabel("Project name",panel));const QString location=DefaultProjectLocation();
 auto* nameEdit=new QLineEdit(SuggestedProjectName("MyGame",location),panel);fl->addWidget(nameEdit);fl->addSpacing(8);
 fl->addWidget(new QLabel("Location",panel));auto* locationRow=new QHBoxLayout;auto* locationEdit=new QLineEdit(location,panel);locationEdit->setCursorPosition(0);locationEdit->setToolTip(location);auto* browse=Button("…","secondary",panel);browse->setToolTip("Choose a folder");
 locationRow->addWidget(locationEdit,1);locationRow->addWidget(browse);fl->addLayout(locationRow);
 auto* preview=new QLabel(panel);preview->setWordWrap(true);preview->setTextInteractionFlags(Qt::TextSelectableByMouse);fl->addWidget(preview);fl->addStretch(1);
 auto* create=Button("Create project","primary",panel);fl->addWidget(create);
 auto validate=[&]{const QString problem=ProjectLocationProblem(nameEdit->text(),locationEdit->text());
  preview->setText(problem.isEmpty()?"Saved in\n"+QDir::toNativeSeparators(QString::fromStdWString(ProjectFileFor(nameEdit->text(),locationEdit->text()).parent_path().wstring())):problem);
  preview->setStyleSheet(problem.isEmpty()?"color:#8993a2;":"color:#e5a55a;");create->setEnabled(problem.isEmpty()&&templates->currentItem());};
 auto describe=[&]{if(auto* item=templates->currentItem()){chosenName->setText(item->text());chosenText->setText(item->toolTip());}validate();};
 auto build=[&]{if(!create->isEnabled())return;const auto file=std::filesystem::absolute(ProjectFileFor(nameEdit->text(),locationEdit->text())).lexically_normal();
  QApplication::setOverrideCursor(Qt::WaitCursor);
  try{CreateProjectFromTemplate(std::filesystem::path(QCoreApplication::applicationDirPath().toStdWString()),file,templates->currentItem()->data(Qt::UserRole).toString());QApplication::restoreOverrideCursor();
   settings.setValue("projects/location",locationEdit->text().trimmed());project=file;dialog.accept();}
  catch(const std::exception& error){QApplication::restoreOverrideCursor();QMessageBox::warning(&dialog,"Cannot create project",QString::fromUtf8(error.what()));}};
 QObject::connect(templates,&QListWidget::currentRowChanged,&dialog,describe);QObject::connect(nameEdit,&QLineEdit::textChanged,&dialog,validate);QObject::connect(locationEdit,&QLineEdit::textChanged,&dialog,validate);
 QObject::connect(templates,&QListWidget::itemDoubleClicked,&dialog,build);QObject::connect(create,&QPushButton::clicked,&dialog,build);
 QObject::connect(nameEdit,&QLineEdit::returnPressed,&dialog,build);QObject::connect(locationEdit,&QLineEdit::returnPressed,&dialog,build);
 QObject::connect(browse,&QPushButton::clicked,&dialog,[&]{const auto folder=QFileDialog::getExistingDirectory(&dialog,"Project location",locationEdit->text());if(!folder.isEmpty())locationEdit->setText(QDir::toNativeSeparators(folder));});

 // Navigation and links.
 QObject::connect(tabs,&QButtonGroup::idClicked,pages,[&](int id){pages->setCurrentIndex(id);if(id==1){nameEdit->setFocus();nameEdit->selectAll();}else list->setFocus();});
 QObject::connect(createButton,&QPushButton::clicked,newTab,&QPushButton::click);
 QObject::connect(quick,&QPushButton::clicked,&dialog,[&]{project.clear();dialog.accept();});
 QObject::connect(guides,&QPushButton::clicked,&dialog,[docs]{QDesktopServices::openUrl(QUrl::fromLocalFile(docs));});
 QObject::connect(logs,&QPushButton::clicked,&dialog,[]{QDesktopServices::openUrl(QUrl::fromLocalFile(studiolog::Folder()));});
 // Escape goes back to the project list instead of closing the hub.
 auto* back=new QShortcut(QKeySequence(Qt::Key_Escape),&dialog);QObject::connect(back,&QShortcut::activated,&dialog,[&]{if(pages->currentIndex()!=0)projectsTab->click();});

 refresh();describe();
 // First start (no projects yet) opens on the template picker.
 (recent().isEmpty()?newTab:projectsTab)->click();
 if(!snapshot.isEmpty()){dialog.setAttribute(Qt::WA_DontShowOnScreen);dialog.resize(1380,820);dialog.show();
  for(int page=0;page<2;++page){tabs->button(page)->click();QApplication::processEvents();dialog.grab().save(snapshot+QString::number(page)+".png");}return false;}
 return dialog.exec()==QDialog::Accepted;
}
}
