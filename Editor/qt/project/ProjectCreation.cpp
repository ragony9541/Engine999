#include "ProjectCreation.h"
#include "Engine/authoring/ProjectDocument.h"
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QRegularExpression>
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
 {"systems","Assets/GameSystemsDemo/GameSystems.e999project",true},{"physics","Assets/PhysicsShowcase/PhysicsShowcase.e999project",true},{"rt","Assets/RtDlssDemo/Gallery.e999project",false}};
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
  {"rt","Ray tracing / DLSS","Standalone RT and DLSS 4.5 test scene."}};
 return templates;}
QString DefaultProjectLocation(){QSettings settings;const auto last=settings.value("projects/location").toString();if(!last.isEmpty()&&QDir(last).exists())return QDir::toNativeSeparators(last);
 return QDir::toNativeSeparators(QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation)+"/Engine999 Projects");}
bool ChooseProjectLocation(QWidget* parent,const QString& title,const QString& defaultName,std::filesystem::path& file,QString* templateId,const QString& preselected){
 QDialog dialog(parent);dialog.setWindowTitle(title);dialog.resize(560,templateId?440:200);auto* layout=new QVBoxLayout(&dialog);auto* form=new QFormLayout;layout->addLayout(form);
 const auto location=DefaultProjectLocation();QString name=ValidName(defaultName)?defaultName:"MyGame";
 for(int i=2;!Usable(Path(location)/Path(name))&&i<1000;++i)name=(ValidName(defaultName)?defaultName:"MyGame")+QString::number(i);
 auto* nameEdit=new QLineEdit(name,&dialog);form->addRow("Project name",nameEdit);
 auto* row=new QHBoxLayout;auto* locationEdit=new QLineEdit(location,&dialog);auto* browse=new QPushButton("Browse…",&dialog);row->addWidget(locationEdit);row->addWidget(browse);form->addRow("Location",row);
 QListWidget* list=nullptr;QLabel* description=nullptr;
 if(templateId){list=new QListWidget(&dialog);for(const auto& t:ProjectTemplates()){auto* item=new QListWidgetItem(t.name,list);item->setData(Qt::UserRole,t.id);item->setToolTip(t.description);}
  layout->addWidget(new QLabel("Template",&dialog));layout->addWidget(list);description=new QLabel(&dialog);description->setWordWrap(true);layout->addWidget(description);
  int selected=0;for(int i=0;i<int(ProjectTemplates().size());++i)if(ProjectTemplates()[i].id==(preselected.isEmpty()?QString("starter"):preselected))selected=i;list->setCurrentRow(selected);}
 auto* preview=new QLabel(&dialog);preview->setWordWrap(true);preview->setTextInteractionFlags(Qt::TextSelectableByMouse);layout->addWidget(preview);
 auto* buttons=new QDialogButtonBox(QDialogButtonBox::Ok|QDialogButtonBox::Cancel,&dialog);buttons->button(QDialogButtonBox::Ok)->setText(templateId?"Create":"Save");layout->addWidget(buttons);
 auto target=[&]{const auto n=nameEdit->text();return Path(locationEdit->text().trimmed())/Path(n)/Path(n+".e999project");};
 auto update=[&]{const auto n=nameEdit->text();QString problem;
  if(!ValidName(n))problem="Use a name without \\ / : * ? \" < > | (64 characters at most).";
  else if(locationEdit->text().trimmed().isEmpty()||!Path(locationEdit->text().trimmed()).is_absolute())problem="Choose a location folder.";
  else if(!Usable(target().parent_path()))problem="A non-empty folder with this name already exists there.";
  preview->setText(problem.isEmpty()?"Creates "+QDir::toNativeSeparators(Text(target())):problem);buttons->button(QDialogButtonBox::Ok)->setEnabled(problem.isEmpty());
  if(list&&list->currentItem())description->setText(list->currentItem()->toolTip());};
 QObject::connect(nameEdit,&QLineEdit::textChanged,&dialog,update);QObject::connect(locationEdit,&QLineEdit::textChanged,&dialog,update);if(list)QObject::connect(list,&QListWidget::currentRowChanged,&dialog,update);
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
