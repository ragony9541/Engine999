#include "CharacterCreator.h"
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QListWidget>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QSlider>
#include <QSplitter>
#include <QStackedWidget>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>
namespace e999 {
namespace {
QString Text(const std::string& s){return QString::fromUtf8(s.c_str());}
constexpr int SliderSteps=1000;
QColor RegionColor(const std::string& region){
 if(region.find("spine")!=std::string::npos||region=="Pelvis")return QColor(120,190,255);
 if(region=="Head")return QColor(255,200,120);if(region=="Shoulder"||region=="Arm")return QColor(140,230,150);
 if(region=="Hand")return QColor(120,220,200);if(region=="Leg")return QColor(230,150,230);if(region=="Foot")return QColor(240,170,170);return QColor(200,200,200);
}
}
// Front (X-Y) and side (Z-Y) orthographic views of the skeleton; segments are drawn with the mannequin's width.
class BodyPreview:public QWidget {
public:
 explicit BodyPreview(QWidget* parent):QWidget(parent){setObjectName("characterPreview");setMinimumSize(420,480);setMouseTracking(false);}
 const BodySkeleton* skeleton=nullptr;int selected=-1;std::function<void(int)> picked;
protected:
 struct Frame{QRectF area;float scale;QPointF origin;};
 Frame View(int panel)const{const QRectF all=rect().adjusted(8,24,-8,-8);const qreal w=all.width()/2;QRectF area(all.left()+panel*w,all.top(),w-6,all.height());
  const float stature=skeleton?std::max(skeleton->stature,.5f):1.7f;const float scale=float(std::min(area.height()/(stature*1.08),area.width()/(stature*1.0)));
  return {area,scale,QPointF(area.center().x(),std::min(area.bottom()-area.height()*.03,area.center().y()+stature*scale*.5))};} // figure centred vertically when the panel is tall
 QPointF Map(const Frame& f,int panel,const DirectX::XMFLOAT3& p)const{return f.origin+QPointF((panel==0?-p.x:p.z)*f.scale,-p.y*f.scale);} // front view: the body's right (+X) shows on screen left
 void paintEvent(QPaintEvent*)override{
  QPainter painter(this);painter.setRenderHint(QPainter::Antialiasing);painter.fillRect(rect(),QColor(28,30,34));
  if(!skeleton||skeleton->bones.empty())return;
  for(int panel=0;panel<2;++panel){const auto f=View(panel);painter.setPen(QColor(150,150,150));painter.drawText(QPointF(f.area.left()+4,f.area.top()-6),panel==0?"Front":"Side (facing right)");
   // Height grid every 10 cm (labelled every 50 cm) and the floor.
   for(int cm=0;cm<=int(skeleton->stature*100)+10;cm+=10){const qreal y=f.origin.y()-cm/100.0*f.scale;painter.setPen(QPen(cm%50?QColor(45,48,54):QColor(70,74,82),1));painter.drawLine(QPointF(f.area.left(),y),QPointF(f.area.right(),y));
    if(cm%50==0){painter.setPen(QColor(120,120,120));painter.drawText(QPointF(f.area.left()+2,y-2),QString::number(cm/100.0,'f',1)+" m");}}
   for(size_t i=0;i<skeleton->bones.size();++i){const auto& b=skeleton->bones[i];if(b.radius0<=0&&b.radius1<=0)continue;QColor c=RegionColor(b.region);c.setAlpha(55);
    const float r=std::max(b.radius0,b.radius1)*(panel==1?b.depthScale:1.f);painter.setPen(QPen(c,std::max(1.0,2.0*r*f.scale),Qt::SolidLine,Qt::RoundCap));painter.drawLine(Map(f,panel,b.head),Map(f,panel,b.tail));}
   for(size_t i=0;i<skeleton->bones.size();++i){const auto& b=skeleton->bones[i];const bool on=int(i)==selected;painter.setPen(QPen(on?QColor(255,230,60):RegionColor(b.region),on?3:1.4));painter.drawLine(Map(f,panel,b.head),Map(f,panel,b.tail));}
   for(size_t i=0;i<skeleton->bones.size();++i){const auto& b=skeleton->bones[i];const bool on=int(i)==selected;painter.setPen(Qt::NoPen);painter.setBrush(on?QColor(255,230,60):QColor(235,235,235));const qreal d=on?4.5:(b.kind==JointKind::Fixed?1.5:2.5);painter.drawEllipse(Map(f,panel,b.head),d,d);}
  }
 }
 void mousePressEvent(QMouseEvent* event)override{
  if(!skeleton||!picked)return;int best=-1;qreal bestDistance=12;
  for(int panel=0;panel<2;++panel){const auto f=View(panel);if(!f.area.contains(event->position()))continue;
   for(size_t i=0;i<skeleton->bones.size();++i){const auto d=Map(f,panel,skeleton->bones[i].head)-event->position();const qreal distance=std::hypot(d.x(),d.y());if(distance<bestDistance){bestDistance=distance;best=int(i);}}}
  if(best>=0)picked(best);
 }
};
CharacterCreator::CharacterCreator(const std::filesystem::path& file,const std::filesystem::path& projectRoot,QWidget* parent):QDialog(parent),m_File(file),m_Root(projectRoot),m_Body(HumanBody::Load(file)){
 setWindowTitle("Character creator - "+QString::fromStdWString(file.filename().wstring()));setObjectName("characterCreator");resize(1360,820);setModal(false);setAttribute(Qt::WA_DeleteOnClose);
 auto* layout=new QVBoxLayout(this);auto* bar=new QHBoxLayout;layout->addLayout(bar);
 auto* save=new QPushButton("Save",this);save->setObjectName("characterSave");bar->addWidget(save);
 auto* exportModel=new QPushButton("Export model",this);exportModel->setObjectName("characterExport");exportModel->setToolTip("Writes the skeleton and a preview mannequin to Assets/Characters/<name>.E999 (3D preview, Place).");bar->addWidget(exportModel);
 m_Status=new QLabel(this);m_Status->setObjectName("characterStatus");bar->addWidget(m_Status,1);
 auto* split=new QSplitter(this);layout->addWidget(split,1);
 m_Categories=new QListWidget(split);m_Categories->setObjectName("characterCategories");m_Categories->setMaximumWidth(170);
 m_Pages=new QStackedWidget(split);m_Pages->setObjectName("characterPages");
 for(auto& category:BodyCategories()){m_Categories->addItem(Text(category));
  if(category=="Skeleton")m_Pages->addWidget(SkeletonPage());
  else if(category=="Face")m_Pages->addWidget(PlannedPage("Face: face-shape sliders from craniofacial anthropometry (Farkas) and FACS action units for expressions. Planned stage."));
  else if(category=="Materials")m_Pages->addWidget(PlannedPage("Materials: skin (subsurface scattering, pores), eyes, hair and nail colours. Planned stage."));
  else if(category=="Parts")m_Pages->addWidget(PlannedPage("Parts: hair styles, clothing and accessories on the shared skeleton; hidden body is cut when baking. Planned stage."));
  else if(category=="Presets")m_Pages->addWidget(PlannedPage("Presets: saved value sets to start from and blend. Planned stage."));
  else m_Pages->addWidget(ParameterPage(category));}
 m_Preview=new BodyPreview(split);m_Preview->picked=[this](int bone){ShowBone(bone);m_Categories->setCurrentRow(0);};
 split->setStretchFactor(0,0);split->setStretchFactor(1,2);split->setStretchFactor(2,3);
 connect(m_Categories,&QListWidget::currentRowChanged,m_Pages,&QStackedWidget::setCurrentIndex);
 connect(save,&QPushButton::clicked,this,[this]{Save();});
 connect(exportModel,&QPushButton::clicked,this,[this]{const auto path=ExportModel();if(!path.empty())m_Status->setText("Exported "+QString::fromStdWString(path.filename().wstring()));});
 m_Categories->setCurrentRow(1);Rebuild();
}
QWidget* CharacterCreator::PlannedPage(const QString& text){auto* page=new QWidget(this);auto* l=new QVBoxLayout(page);auto* label=new QLabel(text,page);label->setWordWrap(true);l->addWidget(label);l->addStretch(1);return page;}
QWidget* CharacterCreator::SkeletonPage(){
 auto* page=new QWidget(this);auto* l=new QVBoxLayout(page);
 auto* hint=new QLabel("Anatomical skeleton built from the values in the other pages. Select a bone (or click a joint in the preview) to see its joint type, range of motion and source.",page);hint->setWordWrap(true);l->addWidget(hint);
 m_Bones=new QTreeWidget(page);m_Bones->setObjectName("characterBones");m_Bones->setHeaderLabels({"Bone","Joint","Anatomy"});m_Bones->header()->setSectionResizeMode(QHeaderView::ResizeToContents);l->addWidget(m_Bones,2);
 m_BoneInfo=new QLabel(page);m_BoneInfo->setObjectName("characterBoneInfo");m_BoneInfo->setWordWrap(true);m_BoneInfo->setTextFormat(Qt::RichText);m_BoneInfo->setAlignment(Qt::AlignTop|Qt::AlignLeft);l->addWidget(m_BoneInfo,1);
 connect(m_Bones,&QTreeWidget::currentItemChanged,this,[this](QTreeWidgetItem* item,QTreeWidgetItem*){if(!m_Loading&&item)ShowBone(item->data(0,Qt::UserRole).toInt());});
 return page;
}
QWidget* CharacterCreator::ParameterPage(const std::string& category){
 auto* page=new QWidget(this);auto* form=new QFormLayout(page);
 for(auto& parameter:BodyParameters()){if(parameter.category!=category)continue;const std::string key=parameter.key;
  auto* row=new QWidget(page);auto* h=new QHBoxLayout(row);h->setContentsMargins(0,0,0,0);
  auto* slider=new QSlider(Qt::Horizontal,row);slider->setObjectName(Text("characterSlider_"+key));slider->setRange(0,SliderSteps);
  auto* spin=new QDoubleSpinBox(row);spin->setObjectName(Text("characterValue_"+key));spin->setRange(parameter.minimum,parameter.maximum);spin->setDecimals(3);spin->setSingleStep((parameter.maximum-parameter.minimum)/100);spin->setSuffix(" "+Text(parameter.unit));
  const QString tip=Text(parameter.note)+QString("\nRange %1 .. %2, standard %3.").arg(parameter.minimum).arg(parameter.maximum).arg(parameter.standard);slider->setToolTip(tip);spin->setToolTip(tip);
  h->addWidget(slider,1);h->addWidget(spin);auto* reset=new QPushButton("Standard",row);reset->setToolTip("Back to the standard value.");h->addWidget(reset);
  form->addRow(Text(parameter.label),row);m_Fields[key]={slider,spin};
  const float lo=parameter.minimum,hi=parameter.maximum,standard=parameter.standard;
  connect(slider,&QSlider::valueChanged,this,[this,key,lo,hi](int v){if(!m_Loading)Set(key,lo+(hi-lo)*float(v)/SliderSteps);});
  connect(spin,qOverload<double>(&QDoubleSpinBox::valueChanged),this,[this,key](double v){if(!m_Loading)Set(key,float(v));});
  connect(reset,&QPushButton::clicked,this,[this,key,standard]{Set(key,standard);});
 }
 auto* note=new QLabel("Ranges are the team's limits (population averages for now; ANSUR II percentiles replace them in a later stage).",page);note->setWordWrap(true);form->addRow(note);
 return page;
}
bool CharacterCreator::Set(const std::string& key,float value){
 auto next=m_Body;try{next.Set(key,value);BuildSkeleton(next);}catch(const std::exception& e){m_Status->setText(QString::fromUtf8(e.what()));Sync();return false;}
 const auto* parameter=FindBodyParameter(key);if(parameter&&std::abs(value-parameter->standard)<1e-6f)next.values.erase(key);
 m_Body=std::move(next);m_Dirty=true;m_Status->setText("Unsaved changes");Rebuild();return true;
}
void CharacterCreator::Rebuild(){
 m_Skeleton=BuildSkeleton(m_Body);m_Preview->skeleton=&m_Skeleton;
 m_Loading=true;m_Bones->clear();std::vector<QTreeWidgetItem*> items(m_Skeleton.bones.size(),nullptr);
 for(size_t i=0;i<m_Skeleton.bones.size();++i){const auto& b=m_Skeleton.bones[i];auto* item=b.parent<0?new QTreeWidgetItem(m_Bones):new QTreeWidgetItem(items[size_t(b.parent)]);
  item->setText(0,Text(b.name));item->setText(1,JointKindName(b.kind));item->setText(2,Text(b.anatomy));item->setData(0,Qt::UserRole,int(i));items[i]=item;}
 m_Bones->expandToDepth(2);if(m_Bone>=0&&size_t(m_Bone)<items.size())m_Bones->setCurrentItem(items[size_t(m_Bone)]);m_Loading=false;
 Sync();ShowBone(m_Bone);
}
void CharacterCreator::Sync(){
 m_Loading=true;for(auto& [key,field]:m_Fields){const auto* parameter=FindBodyParameter(key);const float value=m_Body.Value(key);
  field.first->setValue(int(std::lround((value-parameter->minimum)/(parameter->maximum-parameter->minimum)*SliderSteps)));field.second->setValue(value);}
 m_Loading=false;
}
void CharacterCreator::ShowBone(int bone){
 m_Bone=bone;m_Preview->selected=bone;m_Preview->update();if(bone<0||size_t(bone)>=m_Skeleton.bones.size()){m_BoneInfo->setText(QString("%1 bones, stature %2 m.").arg(m_Skeleton.bones.size()).arg(m_Skeleton.stature,0,'f',3));return;}
 const auto& b=m_Skeleton.bones[size_t(bone)];
 QString html="<b>"+Text(b.name).toHtmlEscaped()+"</b> &mdash; "+Text(b.anatomy).toHtmlEscaped()+"<br>Joint: "+JointKindName(b.kind)+", region: "+Text(b.region).toHtmlEscaped()
  +QString("<br>Joint centre: x %1, y %2, z %3 m").arg(b.head.x,0,'f',3).arg(b.head.y,0,'f',3).arg(b.head.z,0,'f',3);
 if(!b.motions.empty()){html+="<br><br>Range of motion (degrees from the bind pose):<ul>";for(auto& m:b.motions)html+="<li>"+Text(m.positive).toHtmlEscaped()+" "+QString::number(m.maxPositive)+(m.maxNegative>0||!m.negative.empty()?" / "+Text(m.negative).toHtmlEscaped()+" "+QString::number(m.maxNegative):QString())+"</li>";html+="</ul>";}
 if(!b.note.empty())html+=Text(b.note).toHtmlEscaped()+"<br>";html+="<i>Source: "+Text(b.source).toHtmlEscaped()+"</i>";
 m_BoneInfo->setText(html);
 if(!m_Loading){m_Loading=true;for(auto* item:m_Bones->findItems(Text(b.name),Qt::MatchExactly|Qt::MatchRecursive))m_Bones->setCurrentItem(item);m_Loading=false;}
}
bool CharacterCreator::Save(){try{m_Body.Save(m_File);}catch(const std::exception& e){m_Status->setText(QString::fromUtf8(e.what()));return false;}m_Dirty=false;m_Status->setText("Saved");if(saved)saved();return true;}
std::filesystem::path CharacterCreator::ExportModel(){
 try{const auto folder=m_Root/"Assets"/"Characters";std::filesystem::create_directories(folder);auto name=m_File.stem();const auto target=folder/(name.wstring()+L".E999");
  E999File::Save(target,BuildPreviewModel(m_Skeleton));if(saved)saved();return target;}
 catch(const std::exception& e){m_Status->setText(QString::fromUtf8(e.what()));return {};}
}
void CharacterCreator::done(int result){
 if(m_Dirty){auto answer=QMessageBox::question(this,"Character creator","Save changes to "+QString::fromStdWString(m_File.filename().wstring())+"?",QMessageBox::Save|QMessageBox::Discard|QMessageBox::Cancel,QMessageBox::Save);
  if(answer==QMessageBox::Cancel||(answer==QMessageBox::Save&&!Save()))return;}
 QDialog::done(result);
}
}
