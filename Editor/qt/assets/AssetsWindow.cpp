#include "AssetsWindow.h"
#include "BuiltInAssets.h"
#include "Editor/qt/scene/SceneTools.h"
#include "Editor/qt/ui/LineIcons.h"
#include <QAction>
#include <QCloseEvent>
#include <QDateTime>
#include <QDesktopServices>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QImageReader>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QMimeData>
#include <QSettings>
#include <QSlider>
#include <QSplitter>
#include <QStyle>
#include <QTabWidget>
#include <QToolButton>
#include <QTreeWidget>
#include <QTreeWidgetItemIterator>
#include <QUrl>
#include <QVBoxLayout>
#include <algorithm>
#include <functional>
namespace e999 {
namespace {
QString ParentFolder(const QString& reference){const int slash=reference.lastIndexOf('/');return slash>0?reference.left(slash):QString("Assets");}
bool BuiltInFolder(const QString& folder){return folder=="Built-in"||folder.startsWith("Built-in/");}
bool IsImage(const QString& reference){const auto s=QFileInfo(reference).suffix().toLower();return s=="png"||s=="jpg"||s=="jpeg"||s=="bmp";}
// Grid that drags the files as file URLs: the viewport drop target places models and prefabs where they land.
class AssetGrid:public QListWidget {
public:
 AssetGrid(ProjectDocument& project,QWidget* parent):QListWidget(parent),m_Project(project){
  setViewMode(QListView::IconMode);setResizeMode(QListView::Adjust);setMovement(QListView::Static);setWordWrap(true);setUniformItemSizes(true);setSelectionMode(QAbstractItemView::SingleSelection);
  setDragEnabled(true);setDragDropMode(QAbstractItemView::DragOnly);setDefaultDropAction(Qt::CopyAction);setContextMenuPolicy(Qt::CustomContextMenu);setSpacing(4);}
protected:
 QStringList mimeTypes()const override{return {"text/uri-list"};}
 QMimeData* mimeData(const QList<QListWidgetItem*>& items)const override{auto* mime=new QMimeData;QList<QUrl> urls;
  for(auto* item:items){const auto reference=item->data(Qt::UserRole).toString();if(reference.isEmpty()||item->data(Qt::UserRole+1).toBool())continue;if(item->data(Qt::UserRole+2).toBool()){urls<<QUrl::fromLocalFile(reference);continue;}urls<<QUrl::fromLocalFile(QString::fromStdWString((m_Project.root/std::filesystem::u8path(reference.toStdString())).wstring()));}
  mime->setUrls(urls);return mime;}
private:
 ProjectDocument& m_Project;
};
// Import drop zone: files dropped from Explorer go through SceneTools::ImportFiles (conversion, copying, cooking).
class DropZone:public QLabel {
public:
 DropZone(QWidget* parent,std::function<void(const QStringList&)> drop):QLabel(parent),m_Drop(std::move(drop)){setAcceptDrops(true);setAlignment(Qt::AlignCenter);setWordWrap(true);setMinimumHeight(160);}
protected:
 void dragEnterEvent(QDragEnterEvent* event)override{if(event->mimeData()->hasUrls()){event->acceptProposedAction();setProperty("hover",true);style()->unpolish(this);style()->polish(this);}}
 void dragLeaveEvent(QDragLeaveEvent*)override{setProperty("hover",false);style()->unpolish(this);style()->polish(this);}
 void dropEvent(QDropEvent* event)override{setProperty("hover",false);style()->unpolish(this);style()->polish(this);QStringList files;for(const auto& url:event->mimeData()->urls())if(url.isLocalFile())files<<url.toLocalFile();
  if(!files.isEmpty()){event->acceptProposedAction();m_Drop(files);}}
private:
 std::function<void(const QStringList&)> m_Drop;
};
}
AssetsWindow::AssetsWindow(SceneTools& tools,ProjectDocument& project,QWidget* panel,QWidget* parent):QWidget(parent),m_Tools(tools),m_Project(project){
 setObjectName("assetsWindow");
 m_Source=panel->findChild<QTreeWidget*>("assetBrowser");m_Filter=panel->findChild<QLineEdit*>("assetFilter");if(!m_Source||!m_Filter)throw std::runtime_error("Asset panel is missing its list.");
 auto action=[this](const char* name)->QAction*{for(auto* a:m_Tools.assetActions)if(a->objectName()==name)return a;return nullptr;};
 auto tool=[action](QWidget* parent,const char* name,const QString& text={})->QToolButton*{auto* b=new QToolButton(parent);if(auto* a=action(name))b->setDefaultAction(a);if(!text.isEmpty())b->setText(text);
  b->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);b->setAutoRaise(true);b->setObjectName(QString(name)+"Button");return b;};
 auto* root=new QVBoxLayout(this);root->setContentsMargins(6,6,6,6);m_Tabs=new QTabWidget(this);m_Tabs->setObjectName("assetsWindowTabs");m_Tabs->setDocumentMode(true);root->addWidget(m_Tabs);
 // ---- Browse: folders | grid | refine pane
 auto* browse=new QWidget(m_Tabs);auto* browseLayout=new QHBoxLayout(browse);browseLayout->setContentsMargins(0,4,0,0);auto* split=new QSplitter(browse);split->setObjectName("assetsSplit");m_Split=split;browseLayout->addWidget(split);
 m_Folders=new QTreeWidget(split);m_Folders->setObjectName("assetFolders");m_Folders->setHeaderHidden(true);m_Folders->setMinimumWidth(170);m_Folders->setContextMenuPolicy(Qt::CustomContextMenu);
 auto* middle=new QWidget(split);auto* middleLayout=new QVBoxLayout(middle);middleLayout->setContentsMargins(0,0,0,0);auto* header=new QHBoxLayout;middleLayout->addLayout(header);
 m_Path=new QLabel(middle);m_Path->setObjectName("assetFolderPath");header->addWidget(m_Path,1);header->addWidget(m_Filter,1);
 m_Size=new QSlider(Qt::Horizontal,middle);m_Size->setObjectName("assetThumbSize");m_Size->setRange(48,160);m_Size->setValue(QSettings().value("assetsWindow/thumb",88).toInt());m_Size->setFixedWidth(110);m_Size->setToolTip("Thumbnail size");header->addWidget(m_Size);
 m_Grid=new AssetGrid(m_Project,middle);m_Grid->setObjectName("assetGrid");middleLayout->addWidget(m_Grid,1);
 auto* refine=new QWidget(split);auto* refineLayout=new QVBoxLayout(refine);refineLayout->setContentsMargins(4,0,0,0);
 auto* refineTitle=new QLabel("Refine",refine);refineTitle->setObjectName("assetRefineTitle");refineLayout->addWidget(refineTitle);
 auto* refineActions=new QHBoxLayout;refineLayout->addLayout(refineActions);refineActions->addWidget(tool(refine,"previewAsset"));refineActions->addWidget(tool(refine,"placeAsset"));refineActions->addStretch();
 panel->setParent(refine);refineLayout->addWidget(panel,1);panel->show();m_Source->hide();refine->setMinimumWidth(260);
 split->addWidget(m_Folders);split->addWidget(middle);split->addWidget(refine);split->setStretchFactor(0,1);split->setStretchFactor(1,4);split->setStretchFactor(2,2);split->setSizes({200,600,300});
 m_Tabs->addTab(browse,LineIcon("assets"),"Browse");
 // ---- Import
 auto* import=new QWidget(m_Tabs);auto* importLayout=new QVBoxLayout(import);
 auto* drop=new DropZone(import,[this](const QStringList& files){try{m_Tools.ImportFiles(files);}catch(const std::exception& e){QMessageBox::warning(this,"Import failed",QString::fromUtf8(e.what()));}});
 drop->setObjectName("assetDropZone");drop->setText("Drop files here to import\n\nModels .glb .E999 .e999curves   Textures .png .jpg .bmp   Audio .wav .ogg .mp3 .m4a .wma   Animation .e999anim\nUp to 2 GiB per file. Models convert to E999 and textures cook to BC7.");
 importLayout->addWidget(drop,1);auto* importActions=new QHBoxLayout;importLayout->addLayout(importActions);
 importActions->addWidget(tool(import,"importAssets"));importActions->addWidget(tool(import,"reimportAsset"));importActions->addWidget(tool(import,"linkSource"));importActions->addWidget(tool(import,"refreshAssets"));importActions->addStretch();
 auto* importNote=new QLabel("Reimport and Link source work on the model selected in Browse. Placement, IDs and scene links stay when a model is reimported.",import);importNote->setWordWrap(true);importLayout->addWidget(importNote);
 m_Tabs->addTab(import,LineIcon("import"),"Import");
 // ---- Materials: graphs | textures
 auto* materials=new QWidget(m_Tabs);auto* materialsLayout=new QHBoxLayout(materials);auto* materialSplit=new QSplitter(materials);materialsLayout->addWidget(materialSplit);
 auto* graphs=new QWidget(materialSplit);auto* graphsLayout=new QVBoxLayout(graphs);graphsLayout->setContentsMargins(0,0,0,0);graphsLayout->addWidget(new QLabel("Material graphs",graphs));
 m_Graphs=new QListWidget(graphs);m_Graphs->setObjectName("materialGraphList");graphsLayout->addWidget(m_Graphs,1);auto* graphActions=new QHBoxLayout;graphsLayout->addLayout(graphActions);
 graphActions->addWidget(tool(graphs,"createMaterialGraph","New..."));graphActions->addWidget(tool(graphs,"editSelectedGraph","Edit"));graphActions->addStretch();
 auto* textures=new QWidget(materialSplit);auto* texturesLayout=new QVBoxLayout(textures);texturesLayout->setContentsMargins(0,0,0,0);texturesLayout->addWidget(new QLabel("Textures - select one, then assign it to the selected object",textures));
 m_Textures=new AssetGrid(m_Project,textures);m_Textures->setObjectName("materialTextures");texturesLayout->addWidget(m_Textures,1);auto* assign=new QHBoxLayout;texturesLayout->addLayout(assign);
 const QStringList names{"Albedo","Normal","Roughness","Metallic","Height"};for(int i=0;i<5;++i)assign->addWidget(tool(textures,QString("assignMap%1").arg(i).toUtf8().constData(),names[i]));assign->addStretch();
 materialSplit->setStretchFactor(0,1);materialSplit->setStretchFactor(1,3);
 m_Tabs->addTab(materials,LineIcon("graphics"),"Materials");
 // ---- wiring
 m_Expanded.insert("Assets");
 connect(m_Folders,&QTreeWidget::currentItemChanged,this,[this](QTreeWidgetItem* item,QTreeWidgetItem*){if(item&&!m_Syncing)ShowFolder(item->data(0,Qt::UserRole).toString());});
 connect(m_Folders,&QTreeWidget::itemExpanded,this,[this](QTreeWidgetItem* item){if(!m_Syncing)m_Expanded.insert(item->data(0,Qt::UserRole).toString());});
 connect(m_Folders,&QTreeWidget::itemCollapsed,this,[this](QTreeWidgetItem* item){if(!m_Syncing)m_Expanded.remove(item->data(0,Qt::UserRole).toString());});
 connect(m_Folders,&QWidget::customContextMenuRequested,this,[this](const QPoint& at){auto* item=m_Folders->itemAt(at);if(!item)return;const auto folder=item->data(0,Qt::UserRole).toString();QMenu menu(this);
  menu.addAction("Show in Explorer",this,[this,folder]{QDesktopServices::openUrl(QUrl::fromLocalFile(BuiltInFolder(folder)?BuiltInLibraryFolder()+folder.mid(8):QString::fromStdWString((m_Project.root/std::filesystem::u8path(folder.toStdString())).wstring())));});menu.exec(m_Folders->viewport()->mapToGlobal(at));});
 auto pick=[this](QListWidgetItem* item){if(!item||m_Syncing||item->data(Qt::UserRole+1).toBool()||item->data(Qt::UserRole+2).toBool())return;Select(item->data(Qt::UserRole).toString());};
 auto open=[this](QListWidgetItem* item){if(!item)return;if(item->data(Qt::UserRole+1).toBool()){ShowFolder(item->data(Qt::UserRole).toString());return;}if(item->data(Qt::UserRole+2).toBool()){AddBuiltIn(item->data(Qt::UserRole).toString());return;}
  if(Select(item->data(Qt::UserRole).toString())&&m_Source->currentItem())Q_EMIT m_Source->itemDoubleClicked(m_Source->currentItem(),0);};
 for(auto* list:{m_Grid,m_Textures,m_Graphs}){
  connect(list,&QListWidget::currentItemChanged,this,[pick](QListWidgetItem* item,QListWidgetItem*){pick(item);});connect(list,&QListWidget::itemDoubleClicked,this,open);
  list->setContextMenuPolicy(Qt::CustomContextMenu);
  connect(list,&QWidget::customContextMenuRequested,this,[this,list](const QPoint& at){auto* item=list->itemAt(at);if(item&&item->data(Qt::UserRole+1).toBool())return;if(item&&item->data(Qt::UserRole+2).toBool()){const auto file=item->data(Qt::UserRole).toString();QMenu menu(this);menu.addAction(LineIcon("new"),"Add to scene",this,[this,file]{AddBuiltIn(file);});menu.exec(list->viewport()->mapToGlobal(at));return;}if(item)Select(item->data(Qt::UserRole).toString());m_Tools.ShowAssetMenu(list->viewport()->mapToGlobal(at));});}
 connect(m_Source,&QTreeWidget::currentItemChanged,this,[this]{Synced();});
 connect(m_Size,&QSlider::valueChanged,this,[this](int size){QSettings().setValue("assetsWindow/thumb",size);for(auto* list:{m_Grid,m_Textures}){list->setIconSize(QSize(size,size));list->setGridSize(QSize(size+44,size+40));}});
 connect(m_Tabs,&QTabWidget::currentChanged,this,[this]{Materials();});
 for(auto* list:{m_Grid,m_Textures}){list->setIconSize(QSize(m_Size->value(),m_Size->value()));list->setGridSize(QSize(m_Size->value()+44,m_Size->value()+40));}
 m_Tools.assetsChanged=[this]{Rebuild();};Rebuild();
}
QIcon AssetsWindow::Icon(const QString& reference){
 const auto absolute=QString::fromStdWString((m_Project.root/std::filesystem::u8path(reference.toStdString())).wstring());
 if(IsImage(reference)){const QFileInfo info(absolute);const qint64 stamp=info.lastModified().toMSecsSinceEpoch()^info.size();auto cached=m_Thumbnails.find(absolute);if(cached!=m_Thumbnails.end()&&cached->first==stamp)return cached->second;
  QImageReader reader(absolute);QIcon icon;if(reader.size().isValid()){reader.setScaledSize(reader.size().scaled(160,160,Qt::KeepAspectRatio));const auto image=reader.read();if(!image.isNull())icon=QIcon(QPixmap::fromImage(image));}
  if(icon.isNull())icon=LineIcon("decal");m_Thumbnails[absolute]={stamp,icon};return icon;}
 const auto lower=reference.toLower();const auto suffix=QFileInfo(lower).suffix();
 if(suffix=="e999"||suffix=="glb"||suffix=="e999curves")return LineIcon("scene");if(suffix=="e999prefab")return LineIcon("prefab");if(suffix=="e999matgraph")return LineIcon("graphics");
 if(suffix=="wav"||suffix=="ogg"||suffix=="mp3"||suffix=="m4a"||suffix=="wma")return LineIcon("audio");if(suffix=="e999anim"||suffix=="e999seq")return LineIcon("timeline");if(suffix=="e999fx")return LineIcon("vfx");
 if(suffix=="rb")return LineIcon("script");if(suffix=="e999body")return LineIcon("behaviour");return LineIcon("new");}
void AssetsWindow::Rebuild(){m_BuiltIn=BuiltInAssets();Folders();Grid();Materials();}
// Double-click / Add to scene on a built-in pack item (`file`: its library .e999node).
void AssetsWindow::AddBuiltIn(const QString& file){BuiltInAsset asset;if(!FindBuiltInAsset(file,asset))return;try{m_Tools.AddBuiltIn(asset);}catch(const std::exception& e){QMessageBox::warning(this,"Add to scene",QString::fromUtf8(e.what()));}}
// Folder tree from the listed asset paths. Built only without a filter (a filter turns the grid into search results).
void AssetsWindow::Folders(){
 if(!m_Filter->text().isEmpty())return;QSet<QString> folders{"Assets"};
 for(int i=0;i<m_Source->topLevelItemCount();++i){auto folder=ParentFolder(m_Source->topLevelItem(i)->data(0,Qt::UserRole).toString());while(folder.startsWith("Assets/")&&!folders.contains(folder)){folders.insert(folder);folder=ParentFolder(folder);}}
 auto sorted=folders.values();std::sort(sorted.begin(),sorted.end(),[](const QString& a,const QString& b){return a.compare(b,Qt::CaseInsensitive)<0;});
 m_Syncing=true;m_Folders->clear();QHash<QString,QTreeWidgetItem*> items;
 for(const auto& folder:sorted){QTreeWidgetItem* item=folder=="Assets"?new QTreeWidgetItem(m_Folders):new QTreeWidgetItem(items.value(ParentFolder(folder)));item->setText(0,folder.mid(folder.lastIndexOf('/')+1));
  item->setData(0,Qt::UserRole,folder);item->setIcon(0,style()->standardIcon(QStyle::SP_DirIcon));item->setToolTip(0,folder);items[folder]=item;}
 // The built-in pack (read-only, shipped with the editor) as a second root.
 if(!m_BuiltIn.empty()){auto* pack=new QTreeWidgetItem(m_Folders);pack->setText(0,"Built-in");pack->setData(0,Qt::UserRole,QString("Built-in"));pack->setIcon(0,LineIcon("library"));pack->setToolTip(0,"Ready-made objects shipped with Engine999 (cameras, lights, shapes). Read-only; drag one into the viewport.");items["Built-in"]=pack;
  for(const auto& asset:m_BuiltIn){const auto folder="Built-in/"+asset.category;if(items.contains(folder))continue;auto* item=new QTreeWidgetItem(pack);item->setText(0,asset.category);item->setData(0,Qt::UserRole,folder);item->setIcon(0,LineIcon(asset.icon));item->setToolTip(0,folder);items[folder]=item;}}
 for(auto it=items.begin();it!=items.end();++it)it.value()->setExpanded(m_Expanded.contains(it.key()));
 if(!items.contains(m_Folder))m_Folder="Assets";for(auto* parent=items.value(m_Folder)->parent();parent;parent=parent->parent())parent->setExpanded(true);
 m_Folders->setCurrentItem(items.value(m_Folder));m_Syncing=false;}
void AssetsWindow::ShowFolder(const QString& folder){
 if(folder.isEmpty())return;if(!m_Filter->text().isEmpty()){m_Filter->clear();}m_Folder=folder;
 m_Syncing=true;QTreeWidgetItemIterator it(m_Folders);for(;*it;++it)if((*it)->data(0,Qt::UserRole).toString()==folder){m_Folders->setCurrentItem(*it);for(auto* p=(*it)->parent();p;p=p->parent())p->setExpanded(true);break;}m_Syncing=false;Grid();}
// The current folder's subfolders, then its files; with a filter, every matching asset.
void AssetsWindow::Grid(){
 const bool search=!m_Filter->text().isEmpty();m_Path->setText(search?"Search results":m_Folder);const auto current=m_Source->currentItem()?m_Source->currentItem()->data(0,Qt::UserRole).toString():QString{};
 m_Syncing=true;m_Grid->clear();
 if(!search){QTreeWidgetItemIterator it(m_Folders);for(;*it;++it)if(auto* item=*it;item->parent()&&item->parent()->data(0,Qt::UserRole).toString()==m_Folder){
   auto* entry=new QListWidgetItem(style()->standardIcon(QStyle::SP_DirIcon),item->text(0),m_Grid);entry->setData(Qt::UserRole,item->data(0,Qt::UserRole));entry->setData(Qt::UserRole+1,true);entry->setToolTip(item->data(0,Qt::UserRole).toString());}}
 for(const auto& asset:m_BuiltIn){if(search?!asset.title.contains(m_Filter->text(),Qt::CaseInsensitive):"Built-in/"+asset.category!=m_Folder)continue;
  auto* entry=new QListWidgetItem(LineIcon(asset.icon),asset.title,m_Grid);entry->setData(Qt::UserRole,asset.file);entry->setData(Qt::UserRole+2,true);entry->setToolTip(asset.Path()+"\n"+asset.description+"\nDrag into the viewport or double-click to add it.");}
 if(BuiltInFolder(m_Folder)&&!search){m_Syncing=false;return;}
 for(int i=0;i<m_Source->topLevelItemCount();++i){const auto reference=m_Source->topLevelItem(i)->data(0,Qt::UserRole).toString();if(!search&&ParentFolder(reference)!=m_Folder)continue;
  auto* entry=new QListWidgetItem(Icon(reference),reference.mid(reference.lastIndexOf('/')+1),m_Grid);entry->setData(Qt::UserRole,reference);entry->setToolTip(reference);if(reference==current)m_Grid->setCurrentItem(entry);}
 m_Syncing=false;}
// Graph and texture lists, filled while the Materials tab is open (texture thumbnails load on demand).
void AssetsWindow::Materials(){
 if(m_Tabs->currentIndex()!=2)return;const auto current=m_Source->currentItem()?m_Source->currentItem()->data(0,Qt::UserRole).toString():QString{};m_Syncing=true;m_Graphs->clear();m_Textures->clear();
 for(int i=0;i<m_Source->topLevelItemCount();++i){const auto reference=m_Source->topLevelItem(i)->data(0,Qt::UserRole).toString();QListWidget* list=reference.endsWith(".e999matgraph",Qt::CaseInsensitive)?m_Graphs:IsImage(reference)?m_Textures:nullptr;if(!list)continue;
  auto* entry=new QListWidgetItem(list==m_Graphs?LineIcon("graphics"):Icon(reference),list==m_Graphs?reference.mid(reference.lastIndexOf('/')+1):reference.mid(reference.lastIndexOf('/')+1),list);entry->setData(Qt::UserRole,reference);entry->setToolTip(reference);if(reference==current)list->setCurrentItem(entry);}
 m_Syncing=false;}
bool AssetsWindow::Select(const QString& reference){
 for(int i=0;i<m_Source->topLevelItemCount();++i)if(m_Source->topLevelItem(i)->data(0,Qt::UserRole).toString()==reference){if(m_Source->currentItem()!=m_Source->topLevelItem(i))m_Source->setCurrentItem(m_Source->topLevelItem(i));return true;}return false;}
// The shared selection changed (here, by a new asset, or by the app): show its folder and mark it in every list.
void AssetsWindow::Synced(){
 if(m_Syncing)return;const auto current=m_Source->currentItem()?m_Source->currentItem()->data(0,Qt::UserRole).toString():QString{};if(current.isEmpty())return;
 if(m_Filter->text().isEmpty()&&ParentFolder(current)!=m_Folder)ShowFolder(ParentFolder(current));
 m_Syncing=true;for(auto* list:{m_Grid,m_Textures,m_Graphs})for(int i=0;i<list->count();++i)if(list->item(i)->data(Qt::UserRole).toString()==current&&list->currentItem()!=list->item(i))list->setCurrentItem(list->item(i));m_Syncing=false;}
void AssetsWindow::SaveState()const{QSettings settings;settings.setValue("assets/tab",m_Tabs->currentIndex());settings.setValue("assets/folder",m_Folder);settings.setValue("assets/split",m_Split->saveState());}
void AssetsWindow::RestoreState(){QSettings settings;m_Split->restoreState(settings.value("assets/split").toByteArray());const auto folder=settings.value("assets/folder").toString();if(!folder.isEmpty())ShowFolder(folder);Folders();Grid();const int tab=settings.value("assets/tab",0).toInt();if(tab>=0&&tab<m_Tabs->count())m_Tabs->setCurrentIndex(tab);}
}
