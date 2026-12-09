#include "ProjectCreation.h"
#include "Engine/authoring/ProjectDocument.h"
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QEvent>
#include <algorithm>
#include <QFileDialog>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPainter>
#include <QPushButton>
#include <QRegularExpression>
#include <QStyledItemDelegate>
#include <QSettings>
#include <QStandardPaths>
#include <QVBoxLayout>
#include <stdexcept>
namespace e999 {
namespace {
struct Source {const char* id;const char* scene;bool assets;};
// Scene file (relative to the editor's bin folder) and whether its Assets folder is copied; an empty
// scene means the document is generated (Empty / Starter / Gallery).
const Source Sources[]={{"empty","",false},{"starter","",false},{"gallery","",false},{"movement","Assets/GameplayDemo/GameplayDemo.e999project",false},
 {"character","Assets/SkeletalDemo/Skeletal.e999project",true},{"gameplay","Assets/GameplayAdvancedDemo/Gameplay.e999project",true},
 {"systems","Assets/GameSystemsDemo/GameSystems.e999project",true},{"physics","Assets/PhysicsShowcase/PhysicsShowcase.e999project",true},{"platformer2d","Assets/Platformer2D/Platformer2D.e999project",true},{"rt","Assets/RtDlssDemo/Gallery.e999project",false}};
std::filesystem::path Path(const QString& text){return std::filesystem::path(text.toStdWString());}
QString Text(const std::filesystem::path& path){return QString::fromStdWString(path.wstring());}
bool ValidName(const QString& name){return !name.trimmed().isEmpty()&&name==name.trimmed()&&!name.contains(QRegularExpression(R"([<>:"/\\|?*\x00-\x1f])"))&&!name.endsWith('.')&&name.size()<=64;}
bool Usable(const std::filesystem::path& folder){std::error_code e;return !std::filesystem::exists(folder,e)||(std::filesystem::is_directory(folder,e)&&std::filesystem::is_empty(folder,e));}
}
const std::vector<ProjectTemplate>& ProjectTemplates(){
 static const std::vector<ProjectTemplate> templates{
  {"empty","Empty scene","No objects. Default lights only."},
  {"starter","Starter","Ground, a cube rotated by Scripts/Spin.rb and a metal sphere."},
  {"gallery","Graphics gallery","The built-in graphics showcase scene."},
  {"movement","Movement","WASD movement, jump and a following camera."},
  {"character","Third-person character","VRoid character with idle / walk / run / jump, toon look, spring-bone hair, stocking cloth, hit reactions and ragdoll."},
  {"gameplay","Advanced gameplay","Orbit camera, combat, dialogue, quest and checkpoint."},
  {"systems","Game systems","GPU capsule, stairs, camera collision, audio, UI and door animation."},
  {"physics","Physics showcase","Rope, soft ball, runtime fracture, flag in the wind, car / tank / motorcycle."},
  {"platformer2d","2D platformer","Pixel-art side scroller: tilemap level, animated player with jump, coins and a goal flag."},
  {"rt","Ray tracing / DLSS","Standalone RT and DLSS 4.5 test scene."}};
 return templates;}
QString DefaultProjectLocation(){QSettings settings;const auto last=settings.value("projects/location").toString();if(!last.isEmpty()&&QDir(last).exists())return QDir::toNativeSeparators(last);
 return QDir::toNativeSeparators(QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation)+"/Engine999 Projects");}
std::filesystem::path ProjectFileFor(const QString& name,const QString& location){return Path(location.trimmed())/Path(name)/Path(name+".e999project");}
QString ProjectLocationProblem(const QString& name,const QString& location){
 if(name.trimmed().isEmpty())return "Type a project name.";
 if(!ValidName(name))return "Use a name without \\ / : * ? \" < > | (64 characters at most).";
 if(location.trimmed().isEmpty()||!Path(location.trimmed()).is_absolute())return "Choose a folder to keep the project in.";
 if(!Usable(ProjectFileFor(name,location).parent_path()))return "A folder named \""+name+"\" with files in it is already there. Pick another name.";
 return {};}
QString SuggestedProjectName(const QString& defaultName,const QString& location){const QString base=ValidName(defaultName)?defaultName:"MyGame";QString name=base;
 for(int i=2;!Usable(Path(location)/Path(name))&&i<1000;++i)name=base+QString::number(i);return name;}
namespace {
// Template card: a rounded tile with the name and a wrapped description (selected = blue outline).
class TemplateCard final:public QStyledItemDelegate{public:using QStyledItemDelegate::QStyledItemDelegate;
 QSize sizeHint(const QStyleOptionViewItem&,const QModelIndex&)const override{auto* list=qobject_cast<QListView*>(parent());return list&&list->gridSize().isValid()?list->gridSize():QSize(264,128);}
 void paint(QPainter* p,const QStyleOptionViewItem& o,const QModelIndex& index)const override{p->save();p->setRenderHint(QPainter::Antialiasing);
  const QRectF r=QRectF(o.rect).adjusted(5,5,-5,-5);const bool selected=o.state&QStyle::State_Selected,hover=o.state&QStyle::State_MouseOver;
  p->setPen(selected?QPen(QColor("#4a7fc4"),2):QPen(QColor("#323843"),1));p->setBrush(QColor(selected?"#24344a":hover?"#2a3039":"#252a32"));p->drawRoundedRect(r,8,8);
  QFont title=o.font;title.setBold(true);if(title.pointSizeF()>0)title.setPointSizeF(title.pointSizeF()+1.5);
  const QRectF text=r.adjusted(14,11,-14,-10);p->setFont(title);p->setPen(QColor("#f1f3f8"));p->drawText(text,Qt::AlignLeft|Qt::AlignTop,index.data(Qt::DisplayRole).toString());
  p->setFont(o.font);p->setPen(QColor("#9aa6bd"));p->drawText(text.adjusted(0,QFontMetrics(title).height()+6,0,0),Qt::AlignLeft|Qt::AlignTop|Qt::TextWordWrap,index.data(Qt::ToolTipRole).toString());p->restore();}};
// Cards stretch so the columns fill the list width (about 280 px or wider each).
class FitCards final:public QObject{public:explicit FitCards(QListWidget* list):QObject(list),m_List(list){}
 bool eventFilter(QObject*,QEvent* event)override{if(event->type()==QEvent::Resize){const int width=m_List->viewport()->width()-2,columns=std::max(1,width/280);
   const QSize grid(width/columns,120);if(grid!=m_List->gridSize())m_List->setGridSize(grid);}return false;}
 QListWidget* m_List;};
}
void ShowTemplateCards(QListWidget* list,const QString& preselected){list->clear();list->setViewMode(QListView::IconMode);list->setMovement(QListView::Static);list->setResizeMode(QListView::Adjust);list->setWrapping(true);
 list->setUniformItemSizes(true);list->setGridSize({264,128});list->setMouseTracking(true);list->setSelectionMode(QAbstractItemView::SingleSelection);list->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
 list->setItemDelegate(new TemplateCard(list));list->setFrameShape(QFrame::NoFrame);list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);list->viewport()->installEventFilter(new FitCards(list));
 int selected=0;for(int i=0;i<int(ProjectTemplates().size());++i){const auto& t=ProjectTemplates()[i];auto* item=new QListWidgetItem(t.name,list);item->setData(Qt::UserRole,t.id);item->setToolTip(t.description);
  if(t.id==(preselected.isEmpty()?QString("starter"):preselected))selected=i;}
 list->setCurrentRow(selected);}
bool ChooseProjectLocation(QWidget* parent,const QString& title,const QString& defaultName,std::filesystem::path& file,QString* templateId,const QString& preselected){
 QDialog dialog(parent);dialog.setWindowTitle(title);dialog.resize(templateId?860:600,templateId?600:220);auto* layout=new QVBoxLayout(&dialog);layout->setContentsMargins(18,16,18,16);layout->setSpacing(10);
 QListWidget* list=nullptr;
 if(templateId){layout->addWidget(new QLabel("Pick a starting point. You can change everything later.",&dialog));list=new QListWidget(&dialog);ShowTemplateCards(list,preselected);layout->addWidget(list,1);}
 auto* form=new QFormLayout;layout->addLayout(form);
 const auto location=DefaultProjectLocation();
 auto* nameEdit=new QLineEdit(SuggestedProjectName(defaultName,location),&dialog);form->addRow("Project name",nameEdit);
 auto* row=new QHBoxLayout;auto* locationEdit=new QLineEdit(location,&dialog);auto* browse=new QPushButton("Browse…",&dialog);row->addWidget(locationEdit);row->addWidget(browse);form->addRow("Location",row);
 auto* preview=new QLabel(&dialog);preview->setWordWrap(true);preview->setTextInteractionFlags(Qt::TextSelectableByMouse);layout->addWidget(preview);
 auto* buttons=new QDialogButtonBox(QDialogButtonBox::Ok|QDialogButtonBox::Cancel,&dialog);buttons->button(QDialogButtonBox::Ok)->setText(templateId?"Create":"Save");layout->addWidget(buttons);
 auto target=[&]{return ProjectFileFor(nameEdit->text(),locationEdit->text());};
 auto update=[&]{const QString problem=ProjectLocationProblem(nameEdit->text(),locationEdit->text());
  preview->setText(problem.isEmpty()?"Saved in "+QDir::toNativeSeparators(Text(target().parent_path())):problem);preview->setStyleSheet(problem.isEmpty()?"color:#8993a2;":"color:#e5a55a;");buttons->button(QDialogButtonBox::Ok)->setEnabled(problem.isEmpty());};
 QObject::connect(nameEdit,&QLineEdit::textChanged,&dialog,update);QObject::connect(locationEdit,&QLineEdit::textChanged,&dialog,update);
 QObject::connect(browse,&QPushButton::clicked,&dialog,[&]{const auto folder=QFileDialog::getExistingDirectory(&dialog,"Project location",locationEdit->text());if(!folder.isEmpty())locationEdit->setText(QDir::toNativeSeparators(folder));});
 QObject::connect(buttons,&QDialogButtonBox::accepted,&dialog,&QDialog::accept);QObject::connect(buttons,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);
 if(list)QObject::connect(list,&QListWidget::itemDoubleClicked,&dialog,[&]{if(buttons->button(QDialogButtonBox::Ok)->isEnabled())dialog.accept();});
 update();nameEdit->selectAll();nameEdit->setFocus();
 if(dialog.exec()!=QDialog::Accepted)return false;
 file=std::filesystem::absolute(target()).lexically_normal();if(templateId)*templateId=list->currentItem()?list->currentItem()->data(Qt::UserRole).toString():"starter";
 QSettings settings;settings.setValue("projects/location",locationEdit->text().trimmed());return true;}
void CreateProjectFromTemplate(const std::filesystem::path& bin,const std::filesystem::path& file,const QString& templateId){
 const Source* source=nullptr;for(const auto& s:Sources)if(templateId==s.id)source=&s;if(!source)throw std::runtime_error("Unknown project template.");
 const auto folder=file.parent_path();if(!Usable(folder))throw std::runtime_error("Choose an empty or new folder so existing files are preserved.");
 std::filesystem::create_directories(folder);ProjectDocument next;
 if(*source->scene){const auto scene=bin/Path(source->scene);if(!std::filesystem::is_regular_file(scene))throw std::runtime_error("Template is missing from this Engine999 install: "+Text(scene).toStdString());next.Load(scene);}
 else if(templateId=="empty")next.Empty();else if(templateId=="starter")next.Starter();else next.Gallery();
 // Save copies the template's Scripts (a loaded template's root is its own folder).
 next.Save(file);
 if(source->assets)std::filesystem::copy(bin/Path(source->scene).parent_path()/"Assets",folder/"Assets",std::filesystem::copy_options::recursive|std::filesystem::copy_options::skip_existing);
 if(templateId=="starter")std::filesystem::copy_file(bin/"Assets/Studio/Spin.rb",folder/"Scripts/Spin.rb",std::filesystem::copy_options::skip_existing);
 // Every new project starts with the latest default graphics script.
 std::filesystem::copy_file(bin/"Assets/Studio/Engine.rb",folder/"Scripts/Engine.rb",std::filesystem::copy_options::skip_existing);
 AddAiSkillBook(bin,folder);}
int AddAiSkillBook(const std::filesystem::path& bin,const std::filesystem::path& folder){
 const auto book=bin/"Assets/Studio/AiSkillBook";if(!std::filesystem::is_directory(book))return 0;int added=0;
 for(auto& entry:std::filesystem::recursive_directory_iterator(book)){if(!entry.is_regular_file())continue;
  const auto target=folder/entry.path().lexically_relative(book);if(std::filesystem::exists(target))continue;
  std::filesystem::create_directories(target.parent_path());std::filesystem::copy_file(entry.path(),target);++added;}
 return added;}
}
