#include "CharacterCreator.h"
#include <QColorDialog>
#include <QDateTime>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QImage>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QComboBox>
#include <QSlider>
#include <QSplitter>
#include <QStackedWidget>
#include <QTabWidget>
#include <QTimer>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <QWheelEvent>
#include <QRegularExpression>
#include <algorithm>
#include <cmath>
#include <optional>
namespace e999 {
namespace {
QString Text(const std::string& s){return QString::fromUtf8(s.c_str());}
constexpr int SliderSteps=1000;
QColor RegionColor(const std::string& region){
 if(region.find("spine")!=std::string::npos||region=="Pelvis")return QColor(120,190,255);
 if(region=="Head")return QColor(255,200,120);if(region=="Shoulder"||region=="Arm")return QColor(140,230,150);
 if(region=="Hand")return QColor(120,220,200);if(region=="Leg")return QColor(230,150,230);if(region=="Foot")return QColor(240,170,170);return QColor(200,200,200);
}
QColor Srgb(std::array<float,3> c){return QColor::fromRgbF(std::clamp(c[0],0.f,1.f),std::clamp(c[1],0.f,1.f),std::clamp(c[2],0.f,1.f));}
float LinearToSrgb(float l){l=std::clamp(l,0.f,1.f);return l<=.0031308f?l*12.92f:1.055f*std::pow(l,1/2.4f)-.055f;}
void Swatch(QPushButton* button,std::array<float,3> c){const QColor q=Srgb(c);button->setStyleSheet(QString("background-color:%1;min-width:46px;").arg(q.name()));button->setToolTip(QString("sRGB %1, %2, %3").arg(c[0],0,'f',2).arg(c[1],0,'f',2).arg(c[2],0,'f',2));}
std::string SlotOf(const std::string& id){const auto* part=FindBuiltInPart(id);return part?part->slot:std::string();}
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
// Software-rasterised 3D view of the generated character (z-buffer, smooth shading); drag to turn, wheel to zoom,
// double-click to face the front again.
class MeshPreview:public QWidget {
public:
 explicit MeshPreview(QWidget* parent):QWidget(parent){setObjectName("characterMeshPreview");setMinimumSize(420,480);}
 void SetModel(const ModelAsset* model){m_Model=model;update();}
 float yaw=.45f,pitch=.08f,zoom=1;
protected:
 void paintEvent(QPaintEvent*)override{
  QPainter painter(this);const int w=std::max(1,width()),h=std::max(1,height());QImage image(w,h,QImage::Format_RGB32);
  for(int y=0;y<h;++y){const int g=int(34+14*float(y)/float(h));auto* line=reinterpret_cast<QRgb*>(image.scanLine(y));for(int x=0;x<w;++x)line[x]=qRgb(g,g+2,g+6);}
  if(!m_Model||m_Model->objects.empty()){painter.drawImage(0,0,image);return;}
  float lo[3]={1e9f,1e9f,1e9f},hi[3]={-1e9f,-1e9f,-1e9f};
  for(auto& mesh:m_Model->meshes)for(auto& v:mesh.vertices)for(int c=0;c<3;++c){lo[c]=std::min(lo[c],v.position[size_t(c)]);hi[c]=std::max(hi[c],v.position[size_t(c)]);}
  const float cx=(lo[0]+hi[0])*.5f,cy=(lo[1]+hi[1])*.5f,cz=(lo[2]+hi[2])*.5f,extent=std::max({hi[1]-lo[1],(hi[0]-lo[0])*.75f,.2f});
  const float scale=std::min(float(h)*.92f/extent,float(w)*.98f/std::max(hi[0]-lo[0],.2f))*zoom;const float sy=std::sin(yaw),cyaw=std::cos(yaw),sp=std::sin(pitch),cp=std::cos(pitch);
  std::vector<float> depth(size_t(w)*size_t(h),-1e30f);
  const float light[3]={-.45f,.62f,.64f};
  for(auto& object:m_Model->objects){const auto& mesh=m_Model->meshes[object.mesh];const auto& material=m_Model->materials[object.material];
   const float albedo[3]={LinearToSrgb(material.baseColor[0]),LinearToSrgb(material.baseColor[1]),LinearToSrgb(material.baseColor[2])};
   std::vector<std::array<float,6>> projected(mesh.vertices.size()); // screen x, y, depth, then the shade per channel
   for(size_t i=0;i<mesh.vertices.size();++i){const auto& v=mesh.vertices[i];
    const float px=v.position[0]-cx,py=v.position[1]-cy,pz=v.position[2]-cz;
    const float rx=px*cyaw+pz*sy,rz=-px*sy+pz*cyaw;const float ry=py*cp-rz*sp,rz2=py*sp+rz*cp; // camera at +Z looking back at the figure
    const float nx0=v.normal[0]*cyaw+v.normal[2]*sy,nz0=-v.normal[0]*sy+v.normal[2]*cyaw;float ny=v.normal[1]*cp-nz0*sp,nz=v.normal[1]*sp+nz0*cp,nx=nx0;
    if(nz<0&&material.doubleSided){nx=-nx;ny=-ny;nz=-nz;}
    const float diffuse=std::max(0.f,-nx*light[0]+ny*light[1]+nz*light[2]),rim=std::pow(1-std::clamp(nz,0.f,1.f),3.f)*.25f,sky=.22f+.12f*ny;
    const float spec=material.roughness<.3f?std::pow(std::max(0.f,nz),40.f)*.4f:0.f;
    projected[i]={w*.5f-rx*scale,h*.5f-ry*scale,rz2,0,0,0};for(int c=0;c<3;++c)projected[i][size_t(3+c)]=std::min(1.f,albedo[c]*(sky+.85f*diffuse)+rim+spec);}
   for(size_t t=0;t+2<mesh.indices.size();t+=3){const auto& a=projected[mesh.indices[t]];const auto& b=projected[mesh.indices[t+1]];const auto& c=projected[mesh.indices[t+2]];
    const float area=(b[0]-a[0])*(c[1]-a[1])-(b[1]-a[1])*(c[0]-a[0]);if(std::abs(area)<1e-6f)continue;
    const int x0=std::max(0,int(std::floor(std::min({a[0],b[0],c[0]})))),x1=std::min(w-1,int(std::ceil(std::max({a[0],b[0],c[0]}))));
    const int y0=std::max(0,int(std::floor(std::min({a[1],b[1],c[1]})))),y1=std::min(h-1,int(std::ceil(std::max({a[1],b[1],c[1]}))));
    for(int y=y0;y<=y1;++y){auto* line=reinterpret_cast<QRgb*>(image.scanLine(y));for(int x=x0;x<=x1;++x){const float px=x+.5f,py=y+.5f;
     const float w0=((b[0]-px)*(c[1]-py)-(b[1]-py)*(c[0]-px))/area,w1=((c[0]-px)*(a[1]-py)-(c[1]-py)*(a[0]-px))/area,w2=1-w0-w1;if(w0<0||w1<0||w2<0)continue;
     const float z=w0*a[2]+w1*b[2]+w2*c[2];float& stored=depth[size_t(y)*size_t(w)+size_t(x)];if(z<=stored)continue;stored=z;
     line[x]=qRgb(int(255*(w0*a[3]+w1*b[3]+w2*c[3])),int(255*(w0*a[4]+w1*b[4]+w2*c[4])),int(255*(w0*a[5]+w1*b[5]+w2*c[5])));}}}
  }
  painter.drawImage(0,0,image);painter.setPen(QColor(150,150,150));painter.drawText(QPointF(8,18),"Drag to turn, wheel to zoom, double-click for the front view");
 }
 void mousePressEvent(QMouseEvent* event)override{m_Last=event->position();}
 void mouseMoveEvent(QMouseEvent* event)override{const auto d=event->position()-m_Last;m_Last=event->position();yaw-=float(d.x())*.01f;pitch=std::clamp(pitch+float(d.y())*.01f,-1.4f,1.4f);update();}
 void mouseDoubleClickEvent(QMouseEvent*)override{yaw=0;pitch=0;zoom=1;update();}
 void wheelEvent(QWheelEvent* event)override{zoom=std::clamp(zoom*(event->angleDelta().y()>0?1.12f:1/1.12f),.5f,6.f);update();}
private:
 const ModelAsset* m_Model=nullptr;QPointF m_Last;
};
CharacterCreator::CharacterCreator(const std::filesystem::path& file,const std::filesystem::path& projectRoot,QWidget* parent):QDialog(parent),m_File(file),m_Root(projectRoot),m_Body(HumanBody::Load(file)){
 setWindowTitle("Character creator - "+QString::fromStdWString(file.filename().wstring()));setObjectName("characterCreator");resize(1440,860);setModal(false);setAttribute(Qt::WA_DeleteOnClose);
 auto* layout=new QVBoxLayout(this);auto* bar=new QHBoxLayout;layout->addLayout(bar);
 auto* save=new QPushButton("Save",this);save->setObjectName("characterSave");bar->addWidget(save);
 m_Detail=new QComboBox(this);m_Detail->setObjectName("characterDetail");m_Detail->addItem("Game detail (6 mm)",.006);m_Detail->addItem("Hero detail (4 mm)",.004);m_Detail->addItem("Low detail (9 mm)",.009);
 m_Detail->setToolTip("Surface resolution of the exported body (the preview always uses 9 mm).");bar->addWidget(m_Detail);
 auto* exportModel=new QPushButton("Export model",this);exportModel->setObjectName("characterExport");exportModel->setToolTip("Bakes the body, eyes, hair and parts into Assets/Characters/<name>.E999 (skinned on the anatomical skeleton).");bar->addWidget(exportModel);
 auto* exportGlb=new QPushButton("Export for Blender",this);exportGlb->setObjectName("characterExportGlb");exportGlb->setToolTip("Writes Blender/<name>.glb (outside Assets, never shipped) to sculpt a custom base or make parts on this skeleton.");bar->addWidget(exportGlb);
 m_Status=new QLabel(this);m_Status->setObjectName("characterStatus");bar->addWidget(m_Status,1);
 auto* split=new QSplitter(this);layout->addWidget(split,1);
 m_Categories=new QListWidget(split);m_Categories->setObjectName("characterCategories");m_Categories->setMaximumWidth(170);
 m_Pages=new QStackedWidget(split);m_Pages->setObjectName("characterPages");
 for(auto& category:BodyCategories()){m_Categories->addItem(Text(category));
  if(category=="Skeleton")m_Pages->addWidget(SkeletonPage());
  else if(category=="Materials")m_Pages->addWidget(MaterialsPage());
  else if(category=="Parts")m_Pages->addWidget(PartsPage());
  else if(category=="Presets")m_Pages->addWidget(PresetsPage());
  else m_Pages->addWidget(ParameterPage(category));}
 auto* views=new QTabWidget(split);views->setObjectName("characterViews");
 m_Mesh=new MeshPreview(views);views->addTab(m_Mesh,"3D");
 m_Skeleton2d=new BodyPreview(views);m_Skeleton2d->picked=[this](int bone){ShowBone(bone);m_Categories->setCurrentRow(0);};views->addTab(m_Skeleton2d,"Skeleton");
 split->setStretchFactor(0,0);split->setStretchFactor(1,2);split->setStretchFactor(2,3);
 m_PreviewTimer=new QTimer(this);m_PreviewTimer->setSingleShot(true);m_PreviewTimer->setInterval(140);connect(m_PreviewTimer,&QTimer::timeout,this,[this]{BuildPreview();});
 connect(m_Categories,&QListWidget::currentRowChanged,m_Pages,&QStackedWidget::setCurrentIndex);
 connect(save,&QPushButton::clicked,this,[this]{Save();});
 connect(exportModel,&QPushButton::clicked,this,[this]{const auto path=ExportModel();if(!path.empty())m_Status->setText("Exported "+QString::fromStdWString(path.filename().wstring()));});
 connect(exportGlb,&QPushButton::clicked,this,[this]{const auto path=ExportGlb();if(!path.empty())m_Status->setText("Wrote "+QString::fromStdWString(path.wstring()));});
 m_Categories->setCurrentRow(1);Rebuild();
}
QWidget* CharacterCreator::SkeletonPage(){
 auto* page=new QWidget(this);auto* l=new QVBoxLayout(page);
 auto* hint=new QLabel("Anatomical skeleton built from the values in the other pages. Select a bone (or click a joint in the Skeleton view) to see its joint type, range of motion and source.",page);hint->setWordWrap(true);l->addWidget(hint);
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
  auto* spin=new QDoubleSpinBox(row);spin->setObjectName(Text("characterValue_"+key));spin->setRange(parameter.minimum,parameter.maximum);spin->setDecimals(3);spin->setSingleStep((parameter.maximum-parameter.minimum)/100);if(!parameter.unit.empty())spin->setSuffix(" "+Text(parameter.unit));
  const QString tip=Text(parameter.note)+QString("\nRange %1 .. %2, literature average %3.").arg(parameter.minimum).arg(parameter.maximum).arg(parameter.standard);slider->setToolTip(tip);spin->setToolTip(tip);
  h->addWidget(slider,1);h->addWidget(spin);auto* reset=new QPushButton("Average",row);reset->setToolTip("Back to the literature average.");h->addWidget(reset);
  form->addRow(Text(parameter.label),row);m_Fields[key]={slider,spin};
  const float lo=parameter.minimum,hi=parameter.maximum,standard=parameter.standard;
  connect(slider,&QSlider::valueChanged,this,[this,key,lo,hi](int v){if(!m_Loading)Set(key,lo+(hi-lo)*float(v)/SliderSteps);});
  connect(spin,qOverload<double>(&QDoubleSpinBox::valueChanged),this,[this,key](double v){if(!m_Loading)Set(key,float(v));});
  connect(reset,&QPushButton::clicked,this,[this,key,standard]{Set(key,standard);});
 }
 auto* note=new QLabel("Ranges are the team's artistic limits. \"Average\" is the measured population average (a plausibility reference, not the target look: start from a preset).",page);note->setWordWrap(true);form->addRow(note);
 return page;
}
QWidget* CharacterCreator::MaterialsPage(){
 auto* page=ParameterPage("Materials");auto* form=static_cast<QFormLayout*>(page->layout());
 for(auto& key:BodyColorKeys()){auto* button=new QPushButton(page);button->setObjectName(Text("characterColor_"+key));m_ColorButtons[key]=button;
  form->insertRow(form->rowCount()-1,Text(key=="iris"?"Iris colour":key=="hair"?"Hair colour":"Lip colour"),button);
  connect(button,&QPushButton::clicked,this,[this,key]{const QColor picked=QColorDialog::getColor(Srgb(m_Body.Color(key)),this,"Colour");if(picked.isValid())SetColor(key,{float(picked.redF()),float(picked.greenF()),float(picked.blueF())});});}
 return page;
}
QWidget* CharacterCreator::PartsPage(){
 auto* page=new QWidget(this);auto* l=new QVBoxLayout(page);auto* slotBox=new QGroupBox("Built-in parts",page);auto* form=new QFormLayout(slotBox);l->addWidget(slotBox);
 for(const char* slot:{"hair","top","bottom","feet","hands"}){const std::string s=slot;auto* row=new QWidget(slotBox);auto* h=new QHBoxLayout(row);h->setContentsMargins(0,0,0,0);
  auto* combo=new QComboBox(row);combo->setObjectName(Text("characterSlot_"+s));combo->addItem("None",QString());for(auto& part:BodyBuiltInParts())if(part.slot==s)combo->addItem(Text(part.label),Text(part.id));
  auto* color=new QPushButton(row);color->setObjectName(Text("characterSlotColor_"+s));h->addWidget(combo,1);h->addWidget(color);
  QString label=Text(s);label[0]=label[0].toUpper();form->addRow(label,row);m_Slots[s]={combo,color};
  connect(combo,qOverload<int>(&QComboBox::currentIndexChanged),this,[this,s,combo](int){if(m_Loading)return;auto next=m_Body;std::array<float,3> color{.5f,.5f,.5f};bool had=false;
   for(auto& part:next.parts)if(SlotOf(part.id)==s){color=part.color;had=true;}
   next.parts.erase(std::remove_if(next.parts.begin(),next.parts.end(),[&](const BodyPart& p){return SlotOf(p.id)==s;}),next.parts.end());
   const std::string id=combo->currentData().toString().toStdString();if(!id.empty())next.parts.push_back({id,had?color:FindBuiltInPart(id)->color});Apply(next,"Parts changed");});
  connect(color,&QPushButton::clicked,this,[this,s]{auto next=m_Body;for(auto& part:next.parts)if(SlotOf(part.id)==s){const QColor picked=QColorDialog::getColor(Srgb(part.color),this,"Part colour");if(picked.isValid()){part.color={float(picked.redF()),float(picked.greenF()),float(picked.blueF())};Apply(next,"Part colour changed");}return;}});
 }
 auto* files=new QGroupBox("File parts (models made on this skeleton, bones named like the Skeleton page)",page);auto* fl=new QVBoxLayout(files);l->addWidget(files);
 m_FileParts=new QListWidget(files);m_FileParts->setObjectName("characterFileParts");fl->addWidget(m_FileParts);auto* fb=new QHBoxLayout;fl->addLayout(fb);
 auto* add=new QPushButton("Add .E999 part...",files);auto* remove=new QPushButton("Remove",files);fb->addWidget(add);fb->addWidget(remove);fb->addStretch(1);
 auto relative=[this](const QString& chosen)->std::string{if(chosen.isEmpty())return {};std::error_code ec;const auto rel=std::filesystem::relative(std::filesystem::path(chosen.toStdWString()),m_Root,ec);
  const std::string text=rel.generic_u8string();if(ec||text.rfind("Assets/",0)!=0){m_Status->setText("Choose a file inside the project's Assets folder.");return {};}return text;};
 connect(add,&QPushButton::clicked,this,[this,relative]{const auto path=relative(QFileDialog::getOpenFileName(this,"Part model",QString::fromStdWString((m_Root/"Assets").wstring()),"E999 model (*.E999 *.e999)"));
  if(path.empty())return;auto next=m_Body;next.parts.push_back({"file:"+path,{.5f,.5f,.5f}});Apply(next,"Part added");});
 connect(remove,&QPushButton::clicked,this,[this]{auto* item=m_FileParts->currentItem();if(!item)return;const std::string id=item->data(Qt::UserRole).toString().toStdString();auto next=m_Body;
  next.parts.erase(std::remove_if(next.parts.begin(),next.parts.end(),[&](const BodyPart& p){return p.id==id;}),next.parts.end());Apply(next,"Part removed");});
 auto* baseBox=new QGroupBox("Base body",page);auto* bl=new QHBoxLayout(baseBox);l->addWidget(baseBox);
 m_Base=new QLineEdit(baseBox);m_Base->setObjectName("characterBase");m_Base->setReadOnly(true);m_Base->setPlaceholderText("Generated from the values");bl->addWidget(m_Base,1);
 auto* choose=new QPushButton("Custom .E999...",baseBox);auto* generated=new QPushButton("Generated",baseBox);bl->addWidget(choose);bl->addWidget(generated);
 connect(choose,&QPushButton::clicked,this,[this,relative]{const auto path=relative(QFileDialog::getOpenFileName(this,"Base body",QString::fromStdWString((m_Root/"Assets").wstring()),"E999 model (*.E999 *.e999)"));if(path.empty())return;auto next=m_Body;next.base=path;Apply(next,"Custom base");});
 connect(generated,&QPushButton::clicked,this,[this]{auto next=m_Body;next.base.clear();Apply(next,"Generated base");});
 auto* note=new QLabel("Clothing is a shell over the regions its bones cover; the body under it is removed when baking. A custom base (for example sculpted in Blender from \"Export for Blender\", converted with E999Converter) replaces the generated body and follows the proportions.",page);
 note->setWordWrap(true);l->addWidget(note);l->addStretch(1);return page;
}
QWidget* CharacterCreator::PresetsPage(){
 auto* page=new QWidget(this);auto* l=new QVBoxLayout(page);
 m_Presets=new QListWidget(page);m_Presets->setObjectName("characterPresets");l->addWidget(m_Presets,1);
 auto* buttons=new QHBoxLayout;l->addLayout(buttons);auto* apply=new QPushButton("Apply",page);apply->setObjectName("characterPresetApply");auto* saveAs=new QPushButton("Save current as preset...",page);buttons->addWidget(apply);buttons->addWidget(saveAs);buttons->addStretch(1);
 auto* blendRow=new QHBoxLayout;l->addLayout(blendRow);blendRow->addWidget(new QLabel("Blend toward the selected preset",page));m_Blend=new QSlider(Qt::Horizontal,page);m_Blend->setObjectName("characterPresetBlend");m_Blend->setRange(0,100);blendRow->addWidget(m_Blend,1);
 auto* randomRow=new QHBoxLayout;l->addLayout(randomRow);auto* randomize=new QPushButton("Randomize",page);randomize->setObjectName("characterRandomize");auto* amount=new QDoubleSpinBox(page);amount->setRange(.02,1);amount->setValue(.15);amount->setSingleStep(.05);amount->setPrefix("amount ");
 randomRow->addWidget(randomize);randomRow->addWidget(amount);randomRow->addStretch(1);
 auto* note=new QLabel("Built-in presets are the team's idealised looks (\"Reference\" is the measured average). Project presets live in Assets/Characters/Presets. Randomize varies the shape around the current values (height and materials stay).",page);note->setWordWrap(true);l->addWidget(note);
 auto selected=[this]()->std::optional<HumanBody>{auto* item=m_Presets->currentItem();if(!item)return std::nullopt;const QString key=item->data(Qt::UserRole).toString();
  try{if(key.startsWith("builtin:"))return BodyPresets().at(size_t(key.mid(8).toInt())).body;return HumanBody::Load(std::filesystem::path(key.mid(5).toStdWString()));}catch(const std::exception& e){m_Status->setText(QString::fromUtf8(e.what()));return std::nullopt;}};
 connect(apply,&QPushButton::clicked,this,[this,selected]{if(auto body=selected()){m_Loading=true;m_Blend->setValue(0);m_Loading=false;Apply(*body,"Preset applied");}});
 connect(saveAs,&QPushButton::clicked,this,[this]{bool ok=false;const auto name=QInputDialog::getText(this,"Save preset","Preset name",QLineEdit::Normal,"Preset",&ok).trimmed();if(ok&&!name.isEmpty())SavePreset(name);});
 connect(m_Blend,&QSlider::sliderPressed,this,[this]{m_BlendFrom=m_Body;});
 connect(m_Blend,&QSlider::valueChanged,this,[this,selected](int v){if(m_Loading)return;if(m_BlendFrom.values.empty()&&m_BlendFrom.parts.empty())m_BlendFrom=m_Body;if(auto body=selected())Apply(BlendBodies(m_BlendFrom,*body,float(v)/100.f),"Blended");});
 connect(m_Presets,&QListWidget::currentRowChanged,this,[this](int){m_BlendFrom=m_Body;m_Loading=true;m_Blend->setValue(0);m_Loading=false;});
 connect(randomize,&QPushButton::clicked,this,[this,amount]{Apply(RandomizeBody(m_Body,unsigned(QDateTime::currentMSecsSinceEpoch()&0xffffffff),float(amount->value())),"Randomized");});
 RefreshPresets();return page;
}
void CharacterCreator::RefreshPresets(){
 if(!m_Presets)return;m_Presets->clear();
 for(size_t i=0;i<BodyPresets().size();++i){auto* item=new QListWidgetItem(Text(BodyPresets()[i].name),m_Presets);item->setData(Qt::UserRole,QString("builtin:%1").arg(i));item->setToolTip(Text(BodyPresets()[i].note));}
 const auto folder=m_Root/"Assets"/"Characters"/"Presets";std::error_code ec;
 if(std::filesystem::is_directory(folder,ec))for(auto& entry:std::filesystem::directory_iterator(folder,ec)){if(entry.path().extension()!=".e999body")continue;
  auto* item=new QListWidgetItem("Project: "+QString::fromStdWString(entry.path().stem().wstring()),m_Presets);item->setData(Qt::UserRole,"file:"+QString::fromStdWString(entry.path().wstring()));}
}
bool CharacterCreator::SavePreset(const QString& name){
 if(name.contains(QRegularExpression("[\\\\/:*?\"<>|]"))||name.startsWith('.')){m_Status->setText("Preset name cannot contain path characters.");return false;}
 try{const auto folder=m_Root/"Assets"/"Characters"/"Presets";std::filesystem::create_directories(folder);auto preset=m_Body;preset.name=name.toStdString();preset.Save(folder/std::filesystem::path((name+".e999body").toStdWString()));}
 catch(const std::exception& e){m_Status->setText(QString::fromUtf8(e.what()));return false;}
 RefreshPresets();m_Status->setText("Preset saved");if(saved)saved();return true;
}
bool CharacterCreator::Apply(HumanBody next,const QString& what){
 next.name=m_Body.name;try{next.Validate();BuildSkeleton(next);}catch(const std::exception& e){m_Status->setText(QString::fromUtf8(e.what()));Sync();return false;}
 m_Body=std::move(next);m_Dirty=true;m_Status->setText(what+" - unsaved");Rebuild();return true;
}
bool CharacterCreator::Set(const std::string& key,float value){
 auto next=m_Body;try{next.Set(key,value);BuildSkeleton(next);}catch(const std::exception& e){m_Status->setText(QString::fromUtf8(e.what()));Sync();return false;}
 const auto* parameter=FindBodyParameter(key);if(parameter&&std::abs(value-parameter->standard)<1e-6f)next.values.erase(key);
 m_Body=std::move(next);m_Dirty=true;m_Status->setText("Unsaved changes");Rebuild();return true;
}
bool CharacterCreator::SetColor(const std::string& key,std::array<float,3> srgb){auto next=m_Body;try{next.SetColor(key,srgb);}catch(const std::exception& e){m_Status->setText(QString::fromUtf8(e.what()));return false;}return Apply(next,"Colour changed");}
void CharacterCreator::Rebuild(){
 m_Skeleton=BuildSkeleton(m_Body);m_Skeleton2d->skeleton=&m_Skeleton;
 m_Loading=true;m_Bones->clear();std::vector<QTreeWidgetItem*> items(m_Skeleton.bones.size(),nullptr);
 for(size_t i=0;i<m_Skeleton.bones.size();++i){const auto& b=m_Skeleton.bones[i];auto* item=b.parent<0?new QTreeWidgetItem(m_Bones):new QTreeWidgetItem(items[size_t(b.parent)]);
  item->setText(0,Text(b.name));item->setText(1,JointKindName(b.kind));item->setText(2,Text(b.anatomy));item->setData(0,Qt::UserRole,int(i));items[i]=item;}
 m_Bones->expandToDepth(2);if(m_Bone>=0&&size_t(m_Bone)<items.size())m_Bones->setCurrentItem(items[size_t(m_Bone)]);m_Loading=false;
 Sync();ShowBone(m_Bone);SchedulePreview();
}
void CharacterCreator::SchedulePreview(){m_PreviewPending=true;m_PreviewTimer->start();}
void CharacterCreator::BuildPreview(){
 m_PreviewTimer->stop();m_PreviewPending=false;CharacterBuildOptions options;options.cell=.009f;options.projectRoot=m_Root;
 try{m_Build=BuildCharacter(m_Body,options);m_Mesh->SetModel(&m_Build.model);
  QString text=QString("%1 triangles, %2 objects").arg(m_Build.triangles).arg(m_Build.model.objects.size());for(auto& w:m_Build.warnings)text+=" | "+Text(w);m_Mesh->setToolTip(text);
  if(!m_Build.warnings.empty())m_Status->setText(Text(m_Build.warnings.front()));}
 catch(const std::exception& e){m_Mesh->SetModel(nullptr);m_Status->setText(QString::fromUtf8(e.what()));}
}
const CharacterBuild& CharacterCreator::Preview(){if(m_PreviewPending)BuildPreview();return m_Build;}
void CharacterCreator::Sync(){
 m_Loading=true;for(auto& [key,field]:m_Fields){const auto* parameter=FindBodyParameter(key);const float value=m_Body.Value(key);
  field.first->setValue(int(std::lround((value-parameter->minimum)/(parameter->maximum-parameter->minimum)*SliderSteps)));field.second->setValue(value);}
 for(auto& [key,button]:m_ColorButtons)Swatch(button,m_Body.Color(key));
 for(auto& [slot,controls]:m_Slots){auto [combo,color]=controls;int index=0;std::array<float,3> c{.5f,.5f,.5f};
  for(auto& part:m_Body.parts)if(SlotOf(part.id)==slot){index=std::max(0,combo->findData(Text(part.id)));c=part.color;}
  combo->setCurrentIndex(index);Swatch(color,slot=="hair"?m_Body.Color("hair"):c);color->setEnabled(index>0&&slot!="hair");if(slot=="hair")color->setToolTip("Hair uses the hair colour on the Materials page.");}
 if(m_FileParts){m_FileParts->clear();for(auto& part:m_Body.parts)if(!FindBuiltInPart(part.id)){auto* item=new QListWidgetItem(Text(part.id.substr(5)),m_FileParts);item->setData(Qt::UserRole,Text(part.id));}}
 if(m_Base)m_Base->setText(Text(m_Body.base));
 m_Loading=false;
}
void CharacterCreator::ShowBone(int bone){
 m_Bone=bone;m_Skeleton2d->selected=bone;m_Skeleton2d->update();if(bone<0||size_t(bone)>=m_Skeleton.bones.size()){m_BoneInfo->setText(QString("%1 bones, stature %2 m.").arg(m_Skeleton.bones.size()).arg(m_Skeleton.stature,0,'f',3));return;}
 const auto& b=m_Skeleton.bones[size_t(bone)];
 QString html="<b>"+Text(b.name).toHtmlEscaped()+"</b> &mdash; "+Text(b.anatomy).toHtmlEscaped()+"<br>Joint: "+JointKindName(b.kind)+", region: "+Text(b.region).toHtmlEscaped()
  +QString("<br>Joint centre: x %1, y %2, z %3 m").arg(b.head.x,0,'f',3).arg(b.head.y,0,'f',3).arg(b.head.z,0,'f',3);
 if(!b.motions.empty()){html+="<br><br>Range of motion (degrees from the bind pose):<ul>";for(auto& m:b.motions)html+="<li>"+Text(m.positive).toHtmlEscaped()+" "+QString::number(m.maxPositive)+(m.maxNegative>0||!m.negative.empty()?" / "+Text(m.negative).toHtmlEscaped()+" "+QString::number(m.maxNegative):QString())+"</li>";html+="</ul>";}
 if(!b.note.empty())html+=Text(b.note).toHtmlEscaped()+"<br>";html+="<i>Source: "+Text(b.source).toHtmlEscaped()+"</i>";
 m_BoneInfo->setText(html);
 if(!m_Loading){m_Loading=true;for(auto* item:m_Bones->findItems(Text(b.name),Qt::MatchExactly|Qt::MatchRecursive))m_Bones->setCurrentItem(item);m_Loading=false;}
}
bool CharacterCreator::Save(){try{m_Body.Save(m_File);}catch(const std::exception& e){m_Status->setText(QString::fromUtf8(e.what()));return false;}m_Dirty=false;m_Status->setText("Saved");if(saved)saved();return true;}
float CharacterCreator::ExportCell()const{return float(m_Detail->currentData().toDouble());}
std::filesystem::path CharacterCreator::ExportModel(){
 try{const auto folder=m_Root/"Assets"/"Characters";std::filesystem::create_directories(folder);const auto target=folder/(m_File.stem().wstring()+L".E999");
  CharacterBuildOptions options;options.cell=ExportCell();options.projectRoot=m_Root;const auto build=BuildCharacter(m_Body,options);E999File::Save(target,build.model);
  if(saved)saved();return target;}
 catch(const std::exception& e){m_Status->setText(QString::fromUtf8(e.what()));return {};}
}
std::filesystem::path CharacterCreator::ExportGlb(){
 try{const auto folder=m_Root/"Blender";std::filesystem::create_directories(folder);const auto target=folder/(m_File.stem().wstring()+L".glb");
  CharacterBuildOptions options;options.cell=ExportCell();options.projectRoot=m_Root;SaveGlb(target,BuildCharacter(m_Body,options).model);return target;}
 catch(const std::exception& e){m_Status->setText(QString::fromUtf8(e.what()));return {};}
}
void CharacterCreator::done(int result){
 if(m_Dirty){auto answer=QMessageBox::question(this,"Character creator","Save changes to "+QString::fromStdWString(m_File.filename().wstring())+"?",QMessageBox::Save|QMessageBox::Discard|QMessageBox::Cancel,QMessageBox::Save);
  if(answer==QMessageBox::Cancel||(answer==QMessageBox::Save&&!Save()))return;}
 QDialog::done(result);
}
}
