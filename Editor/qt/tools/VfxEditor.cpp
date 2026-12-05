#include "VfxEditor.h"
#include <QCheckBox>
#include <QColorDialog>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFile>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QSaveFile>
#include <QScrollArea>
#include <QSpinBox>
#include <QSplitter>
#include <QToolButton>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>
#include <stdexcept>
namespace e999 {
namespace {
// Same values as StudioFx::PRESETS (Assets/Studio/GameServices.rb).
const char* PresetJson=R"({
 "explosion":{"version":1,"duration":1.5,"particles":[{"preset":"sparks","count":160,"speed":9,"spread":0.9},{"preset":"dust","count":140,"speed":3,"spread":1.2,"delay":0.03}],
  "flash":{"color":[1.0,0.62,0.32],"intensity":900,"range":16,"duration":0.45},"shake":{"amplitude":0.3,"frequency":16,"duration":0.7},
  "fire":{"radius":0.6,"duration":0.35,"temperature":3,"fuel":2.5,"smoke":2,"rate":60,"velocity":[0,4,0]}},
 "blood_hit":{"version":1,"duration":0.5,"particles":[{"preset":"blood","count":90,"speed":3.2,"spread":0.45}],"shake":{"amplitude":0.03,"frequency":20,"duration":0.15}},
 "magic":{"version":1,"duration":1.2,"particles":[{"system":{"capacity":2048,"radius":0.01,"color":[0.45,0.65,1.0],"emissive":30,"lifetime":1.4},"count":140,"speed":2.2,"spread":1.0},
  {"system":{"capacity":2048,"radius":0.01,"color":[0.45,0.65,1.0],"emissive":30,"lifetime":1.4},"count":60,"speed":4,"spread":0.3,"delay":0.15}],
  "flash":{"color":[0.45,0.6,1.0],"intensity":250,"range":9,"duration":0.9}},
 "sparks":{"version":1,"duration":0.4,"particles":[{"preset":"sparks","count":60,"speed":6,"spread":0.35}],"flash":{"color":[1.0,0.8,0.45],"intensity":80,"range":4,"duration":0.12}},
 "splash":{"version":1,"duration":0.5,"particles":[{"preset":"water","count":120,"speed":4,"spread":0.5}]}
})";
const QJsonObject& PresetTable(){static const QJsonObject table=QJsonDocument::fromJson(PresetJson).object();return table;}
// Particle presets of StudioPhysics::PARTICLE_PRESETS; blood / paint / mud leave stains (decals) where they land.
const QStringList ParticlePresets{"blood","paint","mud","water","sparks","dust"};
const QStringList SectionKinds{"flash","shake","fire","sound"};
QString SectionTitle(const QString& s){if(s=="general")return "General";if(s.startsWith("particles:"))return "Particles "+QString::number(s.mid(10).toInt()+1);
 if(s=="flash")return "Flash light";if(s=="shake")return "Camera shake";if(s=="fire")return "Fire burst (Flow)";if(s=="sound")return "Sound";return s;}
}
QStringList VfxEditor::Presets(){return PresetTable().keys();}
QJsonObject VfxEditor::Preset(const QString& name){return PresetTable().value(name).toObject();}
VfxEditor::VfxEditor(const std::filesystem::path& file,QWidget* parent):QDialog(parent),m_File(file){
 setObjectName("vfxEditor");setAttribute(Qt::WA_DeleteOnClose);setModal(false);resize(820,520);
 QFile in(QString::fromStdWString(file.wstring()));if(!in.open(QIODevice::ReadOnly))throw std::runtime_error("Cannot open the effect file.");
 QJsonParseError parseError{};const auto document=QJsonDocument::fromJson(in.readAll(),&parseError);if(parseError.error!=QJsonParseError::NoError||!document.isObject())throw std::runtime_error("The effect file is not valid JSON: "+parseError.errorString().toStdString());
 m_Data=document.object();if(m_Data.value("version").toInt()!=1)throw std::runtime_error("Unsupported effect format (version 1 expected).");
 auto* root=new QVBoxLayout(this);auto* bar=new QHBoxLayout;root->addLayout(bar);
 auto* presets=new QComboBox(this);presets->setObjectName("vfxPreset");presets->addItems(Presets());auto* apply=new QPushButton("Use preset",this);apply->setObjectName("vfxApplyPreset");
 auto* add=new QToolButton(this);add->setObjectName("vfxAdd");add->setText("Add");add->setPopupMode(QToolButton::InstantPopup);auto* menu=new QMenu(add);
 menu->addAction("Particles",this,[this]{AddParticles();});
 for(const auto& kind:SectionKinds)menu->addAction(SectionTitle(kind),this,[this,kind]{if(m_Data.contains(kind)){Show(kind);return;}
  if(kind=="flash")m_Data[kind]=QJsonObject{{"color",QJsonArray{1.0,0.8,0.5}},{"intensity",150},{"range",8},{"duration",0.3}};
  else if(kind=="shake")m_Data[kind]=QJsonObject{{"amplitude",0.2},{"frequency",18},{"duration",0.5}};
  else if(kind=="fire")m_Data[kind]=QJsonObject{{"radius",0.4},{"duration",0.4},{"temperature",1},{"fuel",1},{"smoke",1},{"rate",40},{"velocity",QJsonArray{0,3,0}}};
  else m_Data[kind]=QJsonObject{{"path","Assets/Audio/"},{"volume",1}};
  Changed();Sections();Show(kind);});
 add->setMenu(menu);
 auto* remove=new QPushButton("Remove",this);remove->setObjectName("vfxRemove");auto* previewButton=new QPushButton("Preview in game",this);previewButton->setObjectName("vfxPreview");
 auto* save=new QPushButton("Save",this);save->setObjectName("vfxSave");m_Status=new QLabel(this);
 bar->addWidget(new QLabel("Preset",this));bar->addWidget(presets);bar->addWidget(apply);bar->addSpacing(12);bar->addWidget(add);bar->addWidget(remove);bar->addStretch();bar->addWidget(m_Status);bar->addWidget(previewButton);bar->addWidget(save);
 auto* split=new QSplitter(this);root->addWidget(split,1);m_List=new QListWidget(split);m_List->setObjectName("vfxSections");m_List->setMinimumWidth(180);
 auto* side=new QScrollArea(split);side->setWidgetResizable(true);m_Fields=new QWidget(side);m_Form=new QFormLayout(m_Fields);side->setWidget(m_Fields);split->setStretchFactor(0,1);split->setStretchFactor(1,3);
 auto* hint=new QLabel("Play from a script: fx.play('"+[&]{const auto s=QString::fromStdWString(file.generic_wstring());const int at=s.lastIndexOf("/Assets/");return at>=0?s.mid(at+1):s;}()+"', position: p). Preview runs the project and repeats the effect 5 m in front of the camera.",this);
 hint->setWordWrap(true);root->addWidget(hint);
 connect(m_List,&QListWidget::currentRowChanged,this,[this](int row){if(row<0)return;const auto section=m_List->item(row)->data(Qt::UserRole).toString();if(section!=m_Section)Show(section);});
 connect(apply,&QPushButton::clicked,this,[this,presets]{ApplyPreset(presets->currentText());});
 connect(remove,&QPushButton::clicked,this,[this]{
  if(m_Section=="general")return;if(m_Section.startsWith("particles:")){auto list=m_Data.value("particles").toArray();const int i=m_Section.mid(10).toInt();if(i<list.size())list.removeAt(i);if(list.isEmpty())m_Data.remove("particles");else m_Data["particles"]=list;}
  else m_Data.remove(m_Section);Changed();Sections();Show("general");});
 connect(save,&QPushButton::clicked,this,[this]{Save();});
 connect(previewButton,&QPushButton::clicked,this,[this]{if(m_Dirty&&!Save())return;const auto s=QString::fromStdWString(m_File.generic_wstring());const int at=s.lastIndexOf("/Assets/");if(at<0){m_Status->setText("The effect must be inside the project's Assets folder.");return;}if(this->preview)this->preview(s.mid(at+1));});
 Sections();Show("general");m_Dirty=false;setWindowTitle("Effect - "+QString::fromStdWString(m_File.filename().wstring()));
}
void VfxEditor::Sections(){
 const QSignalBlocker block(m_List);m_List->clear();auto add=[this](const QString& section){auto* item=new QListWidgetItem(SectionTitle(section),m_List);item->setData(Qt::UserRole,section);};
 add("general");const auto particles=m_Data.value("particles").toArray();for(int i=0;i<particles.size();++i)add("particles:"+QString::number(i));
 for(const auto& kind:SectionKinds)if(m_Data.contains(kind))add(kind);
 for(int i=0;i<m_List->count();++i)if(m_List->item(i)->data(Qt::UserRole).toString()==m_Section)m_List->setCurrentRow(i);}
void VfxEditor::ApplyPreset(const QString& name){const auto preset=Preset(name);if(preset.isEmpty())return;m_Data=preset;Changed();m_Section="general";Sections();Show("general");m_Status->setText("Preset "+name+" (unsaved)");}
void VfxEditor::AddParticles(){auto list=m_Data.value("particles").toArray();if(list.size()>=8){m_Status->setText("An effect has at most 8 particle entries.");return;}
 list.append(QJsonObject{{"preset","sparks"},{"count",60},{"speed",5},{"spread",0.4}});m_Data["particles"]=list;Changed();Sections();Show("particles:"+QString::number(list.size()-1));}
void VfxEditor::Changed(){m_Dirty=true;m_Status->setText("Unsaved");setWindowTitle("Effect - "+QString::fromStdWString(m_File.filename().wstring())+" *");}
// One form per section. Every field has the range StudioFx.validate accepts.
void VfxEditor::Show(const QString& section){
 m_Section=section;while(m_Form->rowCount())m_Form->removeRow(0);
 for(int i=0;i<m_List->count();++i)if(m_List->item(i)->data(Qt::UserRole).toString()==section){const QSignalBlocker block(m_List);m_List->setCurrentRow(i);}
 // get / set of the object being edited (a top-level section, a particle entry, or its custom "system").
 using Getter=std::function<QJsonObject()>;using Setter=std::function<void(const QJsonObject&)>;
 auto number=[this](const Getter& get,const Setter& set,const QString& field,const QString& label,double lo,double hi,double fallback,int decimals=3,bool integer=false){
  if(integer){auto* spin=new QSpinBox(m_Fields);spin->setRange(int(lo),int(hi));spin->setValue(get().value(field).toInt(int(fallback)));spin->setObjectName("vfxField_"+field);
   connect(spin,&QSpinBox::editingFinished,this,[this,spin,get,set,field]{auto o=get();if(o.value(field).toInt(-1)==spin->value()&&o.contains(field))return;o[field]=spin->value();set(o);Changed();});m_Form->addRow(label,spin);return;}
  auto* spin=new QDoubleSpinBox(m_Fields);spin->setRange(lo,hi);spin->setDecimals(decimals);spin->setSingleStep(hi-lo>100?1:hi-lo>10?.1:.01);spin->setValue(get().value(field).toDouble(fallback));spin->setObjectName("vfxField_"+field);
  connect(spin,&QDoubleSpinBox::editingFinished,this,[this,spin,get,set,field]{auto o=get();if(o.contains(field)&&std::abs(o.value(field).toDouble()-spin->value())<1e-9)return;o[field]=spin->value();set(o);Changed();});m_Form->addRow(label,spin);};
 auto vector=[this](const Getter& get,const Setter& set,const QString& field,const QString& label,const std::array<double,3>& fallback,double lo,double hi,bool optional){
  auto* row=new QWidget(m_Fields);auto* h=new QHBoxLayout(row);h->setContentsMargins(0,0,0,0);std::array<QDoubleSpinBox*,3> spins{};const auto a=get().value(field).toArray();
  for(int k=0;k<3;++k){auto* s=spins[size_t(k)]=new QDoubleSpinBox(row);s->setRange(lo,hi);s->setDecimals(3);s->setSingleStep(hi<=1?.05:.1);s->setValue(a.size()==3?a[k].toDouble():fallback[size_t(k)]);h->addWidget(s);}
  for(auto* s:spins)connect(s,&QDoubleSpinBox::editingFinished,this,[this,spins,get,set,field,fallback,optional]{auto o=get();const QJsonArray v{spins[0]->value(),spins[1]->value(),spins[2]->value()};if(o.value(field)==v)return;
   if(optional&&!o.contains(field)&&std::abs(v[0].toDouble()-fallback[0])+std::abs(v[1].toDouble()-fallback[1])+std::abs(v[2].toDouble()-fallback[2])<1e-9)return;o[field]=v;set(o);Changed();});
  if(hi<=1){auto* pick=new QPushButton("...",row);pick->setFixedWidth(28);h->addWidget(pick);connect(pick,&QPushButton::clicked,this,[this,spins]{
   const QColor c=QColorDialog::getColor(QColor::fromRgbF(float(spins[0]->value()),float(spins[1]->value()),float(spins[2]->value())),this,"Colour");if(!c.isValid())return;
   spins[0]->setValue(c.redF());spins[1]->setValue(c.greenF());spins[2]->setValue(c.blueF());Q_EMIT spins[0]->editingFinished();});}
  m_Form->addRow(label,row);};
 auto boolean=[this](const Getter& get,const Setter& set,const QString& field,const QString& label){auto* box=new QCheckBox(m_Fields);box->setChecked(get().value(field).toBool());box->setObjectName("vfxField_"+field);
  connect(box,&QCheckBox::toggled,this,[this,get,set,field](bool on){auto o=get();o[field]=on;set(o);Changed();});m_Form->addRow(label,box);};
 auto top=[this](const QString& key)->std::pair<Getter,Setter>{return {[this,key]{return m_Data.value(key).toObject();},[this,key](const QJsonObject& o){m_Data[key]=o;}};};
 m_Form->addRow(new QLabel("<b>"+SectionTitle(section)+"</b>",m_Fields));
 if(section=="general"){
  number([this]{return m_Data;},[this](const QJsonObject& o){m_Data=o;},"duration","Duration (s)",.05,60,1,2);
  auto* summary=new QLabel(m_Fields);summary->setWordWrap(true);QStringList parts;const int particles=int(m_Data.value("particles").toArray().size());if(particles)parts<<QString::number(particles)+" particle entries";
  for(const auto& kind:SectionKinds)if(m_Data.contains(kind))parts<<SectionTitle(kind).toLower();summary->setText(parts.isEmpty()?"Empty effect. Add parts with Add, or start from a preset.":"Contains "+parts.join(", ")+".");m_Form->addRow(summary);
  auto* decal=new QLabel("Decals: blood, paint and mud particles leave stains where they land.",m_Fields);decal->setWordWrap(true);m_Form->addRow(decal);return;}
 if(section.startsWith("particles:")){const int index=section.mid(10).toInt();
  Getter get=[this,index]{return m_Data.value("particles").toArray().at(index).toObject();};
  Setter set=[this,index](const QJsonObject& o){auto list=m_Data.value("particles").toArray();if(index<list.size()){list[index]=o;m_Data["particles"]=list;}};
  auto* source=new QComboBox(m_Fields);source->setObjectName("vfxParticleSource");source->addItems(ParticlePresets);source->addItem("custom");
  const auto entry=get();source->setCurrentText(entry.contains("system")?"custom":entry.value("preset").toString("sparks"));
  connect(source,&QComboBox::currentTextChanged,this,[this,get,set,section](const QString& choice){auto o=get();
   if(choice=="custom"){if(!o.contains("system")){o.remove("preset");o["system"]=QJsonObject{{"capacity",2048},{"radius",0.02},{"color",QJsonArray{1,1,1}},{"emissive",0},{"lifetime",2}};}}
   else{o.remove("system");o["preset"]=choice;}set(o);Changed();QMetaObject::invokeMethod(this,[this,section]{Show(section);},Qt::QueuedConnection);});
  m_Form->addRow("Particles",source);
  number(get,set,"count","Count",1,4096,50,0,true);number(get,set,"speed","Speed (m/s)",0,100,3);number(get,set,"spread","Spread",0,100,.3);number(get,set,"delay","Delay (s)",0,60,0);
  vector(get,set,"offset","Offset (m)",{0,0,0},-1000,1000,true);
  if(entry.contains("system")){m_Form->addRow(new QLabel("<b>Custom particles</b>",m_Fields));
   Getter sys=[get]{return get().value("system").toObject();};Setter setSys=[get,set](const QJsonObject& s){auto o=get();o["system"]=s;set(o);};
   number(sys,setSys,"capacity","Capacity",1,65536,4096,0,true);number(sys,setSys,"radius","Radius (m)",.001,1,.05);vector(sys,setSys,"color","Colour",{1,1,1},0,1,false);
   number(sys,setSys,"emissive","Glow",0,1000,0,1);number(sys,setSys,"roughness","Roughness",0,1,.4,2);number(sys,setSys,"metallic","Metallic",0,1,0,2);number(sys,setSys,"lifetime","Lifetime (s)",.05,600,5,2);
   boolean(sys,setSys,"fluid","Fluid");number(sys,setSys,"viscosity","Viscosity",0,100,.01);number(sys,setSys,"cohesion","Cohesion",0,100,.01);boolean(sys,setSys,"stains","Leaves stains");}
  return;}
 const auto [get,set]=top(section);
 if(section=="flash"){vector(get,set,"color","Colour",{1,1,1},0,1,false);number(get,set,"intensity","Intensity",0,100000,100,1);number(get,set,"range","Range (m)",.1,1000,8,2);number(get,set,"duration","Duration (s)",.01,30,.3,2);}
 else if(section=="shake"){number(get,set,"amplitude","Amplitude (m)",0,2,.2);number(get,set,"frequency","Frequency (Hz)",.5,60,18,1);number(get,set,"duration","Duration (s)",0,30,.5,2);}
 else if(section=="fire"){number(get,set,"radius","Radius (m)",.01,10,.4);number(get,set,"duration","Duration (s)",.02,30,.4,2);number(get,set,"temperature","Temperature",0,10,1,2);
  number(get,set,"fuel","Fuel",0,10,1,2);number(get,set,"smoke","Smoke",0,10,1,2);number(get,set,"rate","Rate",0,100,40,1);vector(get,set,"velocity","Velocity (m/s)",{0,3,0},-1000,1000,true);
  auto* note=new QLabel("Needs graphics fluid on (NVIDIA Flow).",m_Fields);note->setWordWrap(true);m_Form->addRow(note);}
 else if(section=="sound"){auto* line=new QLineEdit(get().value("path").toString(),m_Fields);line->setObjectName("vfxField_path");
  connect(line,&QLineEdit::editingFinished,this,[this,line,get,set]{auto o=get();if(o.value("path").toString()==line->text())return;o["path"]=line->text();set(o);Changed();});m_Form->addRow("Path",line);
  number(get,set,"volume","Volume",0,4,1,2);}}
bool VfxEditor::Save(){
 QStringList problems;const auto particles=m_Data.value("particles").toArray();if(particles.size()>8)problems<<"At most 8 particle entries";
 for(auto p:particles){const auto o=p.toObject();if(o.contains("preset")==o.contains("system"))problems<<"Each particle entry needs a preset or custom settings";else if(o.contains("preset")&&!ParticlePresets.contains(o.value("preset").toString()))problems<<"Unknown particle preset "+o.value("preset").toString();}
 if(m_Data.contains("sound")&&!m_Data.value("sound").toObject().value("path").toString().startsWith("Assets/"))problems<<"Sound path must start with Assets/";
 const double duration=m_Data.value("duration").toDouble(1);if(duration<.05||duration>60)problems<<"Duration must be 0.05..60";
 if(!problems.isEmpty()){problems.removeDuplicates();m_Status->setText(problems.join("; "));return false;}
 m_Data["version"]=1;QSaveFile out(QString::fromStdWString(m_File.wstring()));if(!out.open(QIODevice::WriteOnly)||out.write(QJsonDocument(m_Data).toJson(QJsonDocument::Indented))<0||!out.commit()){m_Status->setText("Save failed.");return false;}
 m_Dirty=false;m_Status->setText("Saved");setWindowTitle("Effect - "+QString::fromStdWString(m_File.filename().wstring()));return true;}
void VfxEditor::done(int result){
 if(m_Dirty){const auto answer=QMessageBox::question(this,"Effect","Save changes to "+QString::fromStdWString(m_File.filename().wstring())+"?",QMessageBox::Save|QMessageBox::Discard|QMessageBox::Cancel);
  if(answer==QMessageBox::Cancel||(answer==QMessageBox::Save&&!Save()))return;}
 QDialog::done(result);}
}
