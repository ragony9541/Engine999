#include "SequenceEditor.h"
#include <QCheckBox>
#include <QDoubleSpinBox>
#include <QElapsedTimer>
#include <QFile>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QSaveFile>
#include <QScrollArea>
#include <QSplitter>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>
namespace e999 {
namespace {
using Vec=std::array<float,3>;
const QStringList Ranged{"shots","subtitles","fades"};
const QStringList PointSections{"clips","skeletal","sounds","signals","fx","shakes"};
QString Title(const QString& section){
 static const QMap<QString,QString> titles{{"shots","Camera"},{"clips","Clips"},{"skeletal","Skeletal"},{"sounds","Sounds"},{"subtitles","Subtitles"},{"fades","Fades"},{"signals","Signals"},{"fx","Effects"},{"shakes","Shakes"}};
 return titles.value(section,section);}
std::optional<Vec> V3(const QJsonValue& v){auto a=v.toArray();if(a.size()!=3)return std::nullopt;for(auto x:a)if(!x.isDouble())return std::nullopt;return Vec{float(a[0].toDouble()),float(a[1].toDouble()),float(a[2].toDouble())};}
QJsonArray J3(const Vec& v){return QJsonArray{double(v[0]),double(v[1]),double(v[2])};}
Vec Mix(const Vec& a,const Vec& b,double t){return {float(a[0]+(b[0]-a[0])*t),float(a[1]+(b[1]-a[1])*t),float(a[2]+(b[2]-a[2])*t)};}
double Ease(const QString& name,double t){t=std::clamp(t,0.,1.);if(name=="in")return t*t;if(name=="out")return 1-(1-t)*(1-t);if(name=="in_out")return t*t*(3-2*t);return t;}
// Uniform Catmull-Rom through the points (end points duplicated), as StudioSequencer#spline.
Vec Spline(const std::vector<Vec>& p,double t){const int segments=int(p.size())-1;const double u=t*segments;const int i=std::min(int(std::floor(u)),segments-1);const double f=u-i;
 const Vec& p0=p[size_t(std::max(i-1,0))];const Vec& p1=p[size_t(i)];const Vec& p2=p[size_t(i+1)];const Vec& p3=p[size_t(std::min(i+2,int(p.size())-1))];Vec r{};
 for(int k=0;k<3;++k)r[size_t(k)]=float(.5*((2*p1[k])+(-p0[k]+p2[k])*f+(2*p0[k]-5*p1[k]+4*p2[k]-p3[k])*f*f+(-p0[k]+3*p1[k]-3*p2[k]+p3[k])*f*f*f));return r;}
double Snap(double t){return std::round(t*20)/20;}
QString Compact(const QJsonValue& v){if(v.isArray())return QString::fromUtf8(QJsonDocument(v.toArray()).toJson(QJsonDocument::Compact));if(v.isObject())return QString::fromUtf8(QJsonDocument(v.toObject()).toJson(QJsonDocument::Compact));return v.toVariant().toString();}
}
// ---- Timeline view: name column, ruler, one row per track; items are bars (ranges) and diamonds (points).
class SequenceTimeline:public QWidget {
public:
 static constexpr int Left=170,Ruler=24,RowHeight=26;
 struct Row{QString section;int entry=-1;QString label;};
 explicit SequenceTimeline(SequenceEditor& editor):QWidget(&editor),m_Editor(editor){setMouseTracking(true);setMinimumHeight(220);setObjectName("sequenceTimeline");}
 std::vector<Row> Rows()const{
  std::vector<Row> rows{{"shots",-1,"Camera"}};const auto keys=m_Editor.m_Data.value("keys").toArray();
  for(int i=0;i<keys.size();++i){const auto id=std::uint64_t(keys[i].toObject().value("id").toDouble());rows.push_back({"keys",i,(m_Editor.objectName?m_Editor.objectName(id):QString())+" #"+QString::number(id)});}
  for(const auto& s:{"clips","skeletal","sounds","subtitles","fades","signals","fx","shakes"})rows.push_back({s,-1,Title(s)});return rows;}
 double Scale()const{return std::max(10.,(width()-Left-16)/std::max(m_Editor.Duration(),.1));}
 double X(double t)const{return Left+8+t*Scale();}
 double T(double x)const{return std::clamp((x-Left-8)/Scale(),0.,m_Editor.Duration());}
 QSize sizeHint()const override{return {900,Ruler+int(Rows().size())*RowHeight+8};}
 // Items of a row as (selection, start, end); points have start == end.
 std::vector<std::tuple<SequenceEditor::Selection,double,double>> Items(const Row& row)const{
  std::vector<std::tuple<SequenceEditor::Selection,double,double>> out;
  if(row.section=="keys"){const auto keys=m_Editor.m_Data.value("keys").toArray()[row.entry].toObject().value("keys").toArray();for(int k=0;k<keys.size();++k){const double t=keys[k].toObject().value("t").toDouble();out.push_back({{"keys",row.entry,k},t,t});}return out;}
  const auto list=m_Editor.m_Data.value(row.section).toArray();
  for(int i=0;i<list.size();++i){const auto o=list[i].toObject();if(Ranged.contains(row.section))out.push_back({{row.section,i,-1},o.value("start").toDouble(),o.value("end").toDouble()});else{const double t=o.value("t").toDouble();out.push_back({{row.section,i,-1},t,t});}}
  return out;}
protected:
 void paintEvent(QPaintEvent*)override{
  QPainter p(this);p.setRenderHint(QPainter::Antialiasing);const auto pal=palette();p.fillRect(rect(),pal.color(QPalette::Base));
  const auto rows=Rows();const double duration=m_Editor.Duration();
  p.fillRect(QRect(0,0,width(),Ruler),pal.color(QPalette::Window));p.setPen(pal.color(QPalette::Mid));
  const double step=Scale()>=60?.5:Scale()>=20?1:5;
  for(double t=0;t<=duration+1e-6;t+=step){const int x=int(X(t));const bool major=std::fmod(t+1e-6,step*2)<1e-3;p.setPen(pal.color(QPalette::Mid));p.drawLine(x,major?8:14,x,Ruler);if(major){p.setPen(pal.color(QPalette::Text));p.drawText(x+3,12,QString::number(t,'g',4)+"s");}}
  for(size_t r=0;r<rows.size();++r){const int y=Ruler+int(r)*RowHeight;QRect band(0,y,width(),RowHeight);
   if(r%2)p.fillRect(band,pal.color(QPalette::AlternateBase));p.setPen(pal.color(QPalette::Text));
   const bool rowSelected=m_Editor.m_Selected.section==rows[r].section&&(rows[r].section!="keys"||m_Editor.m_Selected.entry==rows[r].entry);
   QFont f=font();f.setBold(rowSelected);p.setFont(f);p.drawText(QRect(10,y,Left-14,RowHeight),Qt::AlignVCenter|Qt::AlignLeft,p.fontMetrics().elidedText(rows[r].label,Qt::ElideRight,Left-14));p.setFont(font());
   for(auto& [selection,start,end]:Items(rows[r])){const bool selected=selection==m_Editor.m_Selected;const QColor fill=selected?pal.color(QPalette::Highlight):QColor(rows[r].section=="shots"?QColor(70,140,230):rows[r].section=="keys"?QColor(235,170,60):QColor(120,190,140));
    if(end>start){QRectF bar(X(start),y+5,std::max(4.,X(end)-X(start)),RowHeight-10);p.setPen(Qt::NoPen);p.setBrush(fill);p.drawRoundedRect(bar,4,4);
     p.setPen(Qt::white);p.drawText(bar.adjusted(6,0,-4,0),Qt::AlignVCenter|Qt::AlignLeft,p.fontMetrics().elidedText(Label(selection),Qt::ElideRight,int(bar.width())-10));}
    else{const double x=X(start),cy=y+RowHeight/2.;QPolygonF diamond{{x,cy-7},{x+7,cy},{x,cy+7},{x-7,cy}};p.setPen(QPen(pal.color(QPalette::Text),1));p.setBrush(fill);p.drawPolygon(diamond);}}}
  p.setPen(pal.color(QPalette::Mid));p.drawLine(Left,0,Left,height());
  const int x=int(X(m_Editor.m_Time));p.setPen(QPen(QColor(230,70,60),2));p.drawLine(x,0,x,height());}
 QString Label(const SequenceEditor::Selection& s)const{const auto o=m_Editor.Item(s);if(s.section=="shots")return o.contains("path")?"Rail":"Shot";if(s.section=="subtitles")return o.value("text").toString();if(s.section=="fades")return "Fade";return {};}
 void mousePressEvent(QMouseEvent* event)override{
  const auto pos=event->position();m_Drag=false;
  if(pos.y()<Ruler||pos.x()<Left){if(pos.y()>=Ruler){const int r=int((pos.y()-Ruler)/RowHeight);const auto rows=Rows();if(r>=0&&r<int(rows.size())&&rows[size_t(r)].section=="keys")m_Editor.Select({"keys",rows[size_t(r)].entry,-1});return;}
   m_Scrub=true;m_Editor.SetTime(Snap(T(pos.x())));return;}
  const int r=int((pos.y()-Ruler)/RowHeight);const auto rows=Rows();if(r<0||r>=int(rows.size())){m_Editor.SetTime(Snap(T(pos.x())));return;}
  for(auto& [selection,start,end]:Items(rows[size_t(r)])){const bool hit=end>start?(pos.x()>=X(start)-3&&pos.x()<=X(end)+3):std::abs(pos.x()-X(start))<=7;
   if(hit){m_Editor.Select(selection);m_Drag=true;m_Moved=false;m_Grab=T(pos.x())-start;m_Length=end-start;return;}}
  m_Scrub=true;m_Editor.SetTime(Snap(T(pos.x())));}
 void mouseMoveEvent(QMouseEvent* event)override{
  const auto pos=event->position();if(m_Scrub&&(event->buttons()&Qt::LeftButton)){m_Editor.SetTime(Snap(T(pos.x())));return;}
  if(!m_Drag||!(event->buttons()&Qt::LeftButton))return;const auto& s=m_Editor.m_Selected;auto o=m_Editor.Item(s);
  const double start=std::clamp(Snap(T(pos.x())-m_Grab),0.,std::max(0.,m_Editor.Duration()-m_Length));
  if(m_Length>0){o["start"]=start;o["end"]=start+m_Length;}else o["t"]=start;m_Editor.SetItem(s,o);m_Moved=true;update();}
 void mouseReleaseEvent(QMouseEvent*)override{m_Scrub=false;if(m_Drag&&m_Moved){m_Editor.Changed();m_Editor.Panel();m_Editor.Preview();}m_Drag=false;}
private:
 SequenceEditor& m_Editor;bool m_Drag=false,m_Moved=false,m_Scrub=false;double m_Grab=0,m_Length=0;
};

QJsonObject SequenceEditor::Starter(double duration){return QJsonObject{{"version",1},{"duration",duration},{"skippable",true},{"letterbox",true},{"shots",QJsonArray{}},{"keys",QJsonArray{}},{"signals",QJsonArray{}},{"fx",QJsonArray{}},{"subtitles",QJsonArray{}},{"fades",QJsonArray{}}};}
SequenceEditor::SequenceEditor(const std::filesystem::path& file,QWidget* parent):QDialog(parent),m_File(file){
 setObjectName("sequenceEditor");setAttribute(Qt::WA_DeleteOnClose);setModal(false);resize(1180,560);
 QFile in(QString::fromStdWString(file.wstring()));if(!in.open(QIODevice::ReadOnly))throw std::runtime_error("Cannot open the sequence file.");
 QJsonParseError parseError{};const auto document=QJsonDocument::fromJson(in.readAll(),&parseError);if(parseError.error!=QJsonParseError::NoError||!document.isObject())throw std::runtime_error("The sequence file is not valid JSON: "+parseError.errorString().toStdString());
 m_Data=document.object();if(m_Data.value("version").toInt()!=1)throw std::runtime_error("Unsupported sequence format (version 1 expected).");
 auto* root=new QVBoxLayout(this);auto* bar=new QHBoxLayout;root->addLayout(bar);
 m_Duration=new QDoubleSpinBox(this);m_Duration->setObjectName("sequenceDuration");m_Duration->setRange(.1,3600);m_Duration->setDecimals(2);m_Duration->setSuffix(" s");m_Duration->setValue(Duration());
 m_Letterbox=new QCheckBox("Letterbox",this);m_Skippable=new QCheckBox("Skippable",this);
 auto* add=new QToolButton(this);add->setObjectName("sequenceAdd");add->setText("Add");add->setPopupMode(QToolButton::InstantPopup);auto* menu=new QMenu(add);
 for(const auto& [label,kind]:std::vector<std::pair<QString,QString>>{{"Camera shot from view","shot"},{"Camera rail from view","rail"},{"Key selected object here","key"},{"Signal (on_cue)","signal"},{"Effect (fx)","fx"},{"Camera shake","shake"},{"Sound","sound"},{"Subtitle","subtitle"},{"Fade","fade"},{"Node clip","clip"},{"Skeletal clip","skeletal"}})
  menu->addAction(label,this,[this,kind]{try{Add(kind);}catch(const std::exception& e){m_Status->setText(QString::fromUtf8(e.what()));}});
 add->setMenu(menu);
 auto* remove=new QPushButton("Delete",this);remove->setObjectName("sequenceDelete");m_PlayButton=new QPushButton("Play",this);m_PlayButton->setObjectName("sequencePlay");
 auto* run=new QPushButton("Run in game",this);run->setObjectName("sequenceRun");auto* save=new QPushButton("Save",this);save->setObjectName("sequenceSave");
 m_Clock=new QLabel(this);m_Clock->setMinimumWidth(110);m_Status=new QLabel(this);
 bar->addWidget(new QLabel("Duration",this));bar->addWidget(m_Duration);bar->addWidget(m_Letterbox);bar->addWidget(m_Skippable);bar->addSpacing(12);bar->addWidget(add);bar->addWidget(remove);
 bar->addSpacing(12);bar->addWidget(m_PlayButton);bar->addWidget(m_Clock);bar->addStretch();bar->addWidget(m_Status);bar->addWidget(run);bar->addWidget(save);
 auto* split=new QSplitter(this);root->addWidget(split,1);auto* scroll=new QScrollArea(split);m_Timeline=new SequenceTimeline(*this);scroll->setWidget(m_Timeline);scroll->setWidgetResizable(true);
 auto* side=new QScrollArea(split);side->setWidgetResizable(true);m_Fields=new QWidget(side);m_Form=new QFormLayout(m_Fields);side->setWidget(m_Fields);side->setMinimumWidth(330);split->setStretchFactor(0,3);split->setStretchFactor(1,1);
 m_Player=new QTimer(this);m_Player->setInterval(33);
 connect(m_Player,&QTimer::timeout,this,[this]{static QElapsedTimer clock;if(!clock.isValid()||m_Player->property("restart").toBool()){clock.start();m_Player->setProperty("restart",false);}
  const double next=m_Time+clock.restart()/1000.0;if(next>=Duration()){SetTime(Duration());m_Player->stop();m_PlayButton->setText("Play");return;}SetTime(next);});
 connect(m_PlayButton,&QPushButton::clicked,this,[this]{if(m_Player->isActive()){m_Player->stop();m_PlayButton->setText("Play");return;}if(m_Time>=Duration()-1e-6)SetTime(0);m_Player->setProperty("restart",true);m_Player->start();m_PlayButton->setText("Pause");});
 connect(m_Duration,qOverload<double>(&QDoubleSpinBox::valueChanged),this,[this](double v){if(std::abs(v-Duration())<1e-9)return;m_Data["duration"]=v;Changed();});
 connect(m_Letterbox,&QCheckBox::toggled,this,[this](bool on){if(m_Data.value("letterbox").toBool(true)==on)return;m_Data["letterbox"]=on;Changed();});
 connect(m_Skippable,&QCheckBox::toggled,this,[this](bool on){if(m_Data.value("skippable").toBool(true)==on)return;m_Data["skippable"]=on;Changed();});
 connect(remove,&QPushButton::clicked,this,[this]{RemoveSelected();});
 connect(save,&QPushButton::clicked,this,[this]{Save();});
 connect(run,&QPushButton::clicked,this,[this]{if(m_Dirty&&!Save())return;if(play)play(QString::fromStdWString(m_File.stem().wstring()));});
 Header();Panel();m_Dirty=false;setWindowTitle("Sequencer - "+QString::fromStdWString(m_File.filename().wstring()));SetTime(0,false);
}
SequenceEditor::~SequenceEditor()=default;
double SequenceEditor::Duration()const{return std::clamp(m_Data.value("duration").toDouble(8),.1,3600.);}
void SequenceEditor::Header(){const QSignalBlocker a(m_Duration),b(m_Letterbox),c(m_Skippable);m_Duration->setValue(Duration());m_Letterbox->setChecked(m_Data.value("letterbox").toBool(true));m_Skippable->setChecked(m_Data.value("skippable").toBool(true));}
void SequenceEditor::Changed(){m_Dirty=true;m_Status->setText("Unsaved");setWindowTitle("Sequencer - "+QString::fromStdWString(m_File.filename().wstring())+" *");m_Timeline->updateGeometry();m_Timeline->update();}
QJsonObject SequenceEditor::Item(const Selection& s)const{
 if(s.section.isEmpty()||s.entry<0)return {};const auto list=m_Data.value(s.section).toArray();if(s.entry>=list.size())return {};auto o=list[s.entry].toObject();
 if(s.section=="keys"&&s.key>=0){const auto keys=o.value("keys").toArray();return s.key<keys.size()?keys[s.key].toObject():QJsonObject{};}return o;}
void SequenceEditor::SetItem(const Selection& s,const QJsonObject& item){
 auto list=m_Data.value(s.section).toArray();if(s.entry<0||s.entry>=list.size())return;
 if(s.section=="keys"&&s.key>=0){auto entry=list[s.entry].toObject();auto keys=entry.value("keys").toArray();if(s.key>=keys.size())return;keys[s.key]=item;entry["keys"]=keys;list[s.entry]=entry;}
 else list[s.entry]=item;m_Data[s.section]=list;}
void SequenceEditor::Select(const Selection& s){m_Selected=s;Panel();m_Timeline->update();}
void SequenceEditor::SetTime(double seconds,bool preview){m_Time=std::clamp(seconds,0.,Duration());m_Clock->setText(QString::number(m_Time,'f',2)+" / "+QString::number(Duration(),'f',2)+" s");m_Timeline->update();if(preview)Preview();}
// Shot pose as StudioSequencer#apply: eye on the straight move or rail, target fixed / moving / an object / ahead on the rail.
std::optional<std::pair<Vec,Vec>> SequenceEditor::CameraAt(double t)const{
 const auto shots=m_Data.value("shots").toArray();int best=-1;double bestStart=-1;
 for(int i=0;i<shots.size();++i){const auto o=shots[i].toObject();const double s=o.value("start").toDouble(),e=o.value("end").toDouble();if(t>=s&&t<=e&&s>bestStart){best=i;bestStart=s;}}
 if(best<0)return std::nullopt;const auto o=shots[best].toObject();const double s=o.value("start").toDouble(),e=o.value("end").toDouble();
 auto at=[&](double u)->std::optional<Vec>{
  if(o.contains("path")){std::vector<Vec> points;for(auto p:o.value("path").toArray())if(auto v=V3(p))points.push_back(*v);if(points.size()<2)return std::nullopt;return Spline(points,u);}
  const auto eye=o.value("eye").toArray();if(eye.size()!=2)return std::nullopt;auto a=V3(eye[0]),b=V3(eye[1]);if(!a||!b)return std::nullopt;return Mix(*a,*b,u);};
 const double u=Ease(o.value("ease").toString(),(t-s)/std::max(e-s,1e-6));const auto eye=at(u);if(!eye)return std::nullopt;Vec target{};
 if(o.value("look").toString()=="forward"){auto a=at(std::min(u+.01,1.)),b=at(std::max(u-.01,0.));Vec d{(*a)[0]-(*b)[0],(*a)[1]-(*b)[1],(*a)[2]-(*b)[2]};const float l=std::sqrt(d[0]*d[0]+d[1]*d[1]+d[2]*d[2]);
  target=l<1e-6f?Vec{(*eye)[0],(*eye)[1],(*eye)[2]+1}:Vec{(*eye)[0]+d[0]/l*10,(*eye)[1]+d[1]/l*10,(*eye)[2]+d[2]/l*10};}
 else if(o.value("target").isDouble()){const auto id=std::uint64_t(o.value("target").toDouble());auto pose=object?object(id):std::nullopt;if(!pose)return std::nullopt;target={(*pose)[0],(*pose)[1],(*pose)[2]};}
 else if(auto fixed=V3(o.value("target")))target=*fixed;
 else{const auto pair=o.value("target").toArray();if(pair.size()!=2)return std::nullopt;auto a=V3(pair[0]),b=V3(pair[1]);if(!a||!b)return std::nullopt;target=Mix(*a,*b,u);}
 Vec finalEye=*eye;const double blend=o.value("blend").toDouble();
 if(blend>0&&t-s<blend&&s>0)if(auto before=CameraAt(s-1e-4)){/* smooth move from the previous shot's pose at this shot's start */const double k=Ease("in_out",(t-s)/blend);finalEye=Mix(before->first,finalEye,k);target=Mix(before->second,target,k);}
 return std::pair{finalEye,target};}
std::map<std::uint64_t,std::array<float,9>> SequenceEditor::ObjectsAt(double t)const{
 std::map<std::uint64_t,std::array<float,9>> out;if(!object)return out;
 for(auto entry:m_Data.value("keys").toArray()){const auto o=entry.toObject();const auto id=std::uint64_t(o.value("id").toDouble());auto base=object(id);if(!base)continue;auto pose=*base;
  const char* channels[3]{"position","rotation","scale"};
  for(int c=0;c<3;++c){std::vector<std::tuple<double,Vec,QString>> keys;for(auto k:o.value("keys").toArray()){const auto key=k.toObject();if(auto v=V3(key.value(channels[c])))keys.push_back({key.value("t").toDouble(),*v,key.value("ease").toString()});}
   if(keys.empty())continue;std::sort(keys.begin(),keys.end(),[](auto& a,auto& b){return std::get<0>(a)<std::get<0>(b);});Vec v;
   if(t<=std::get<0>(keys.front()))v=std::get<1>(keys.front());else if(t>=std::get<0>(keys.back()))v=std::get<1>(keys.back());
   else{size_t i=0;while(i+1<keys.size()&&std::get<0>(keys[i+1])<=t)++i;const auto& [ta,va,ea]=keys[i];const auto& [tb,vb,eb]=keys[i+1];v=Mix(va,vb,Ease(eb,(t-ta)/std::max(tb-ta,1e-6)));}
   for(int k=0;k<3;++k)pose[size_t(c*3+k)]=v[size_t(k)];}
  out[id]=pose;}
 return out;}
void SequenceEditor::Preview(){
 if(previewCamera)if(auto pose=CameraAt(m_Time))previewCamera(pose->first,pose->second);
 if(previewObjects){auto objects=ObjectsAt(m_Time);if(!objects.empty()){previewObjects(objects);m_Previewed=true;}}}
void SequenceEditor::Add(const QString& kind){
 const double t=m_Time,d=Duration();auto view=viewPose?viewPose():std::nullopt;
 auto requireView=[&]{if(!view)throw std::runtime_error("The viewport has not drawn a frame yet.");};
 auto append=[&](const QString& section,const QJsonObject& item){auto list=m_Data.value(section).toArray();list.append(item);m_Data[section]=list;Changed();Select({section,int(list.size())-1,-1});};
 if(kind=="shot"){requireView();const Vec eye{(*view)[0],(*view)[1],(*view)[2]},target{(*view)[3],(*view)[4],(*view)[5]};
  append("shots",QJsonObject{{"start",t},{"end",std::min(d,t+3)},{"eye",QJsonArray{J3(eye),J3(eye)}},{"target",J3(target)},{"ease","in_out"},{"blend",0}});}
 else if(kind=="rail"){requireView();const Vec e{(*view)[0],(*view)[1],(*view)[2]};Vec f{(*view)[3]-e[0],(*view)[4]-e[1],(*view)[5]-e[2]};
  append("shots",QJsonObject{{"start",t},{"end",std::min(d,t+4)},{"path",QJsonArray{J3(e),J3(Mix(e,Vec{e[0]+f[0],e[1]+f[1],e[2]+f[2]},.4)),J3(Mix(e,Vec{e[0]+f[0],e[1]+f[1],e[2]+f[2]},.8))}},{"look","forward"},{"ease","linear"}});}
 else if(kind=="key"){const auto id=selectedObject?selectedObject():0;if(!id)throw std::runtime_error("Select an object in the scene first.");auto pose=object?object(id):std::nullopt;if(!pose)throw std::runtime_error("The selected object was not found.");
  auto list=m_Data.value("keys").toArray();int entry=-1;for(int i=0;i<list.size();++i)if(std::uint64_t(list[i].toObject().value("id").toDouble())==id)entry=i;
  if(entry<0){list.append(QJsonObject{{"id",double(id)},{"keys",QJsonArray{}}});entry=int(list.size())-1;}
  auto o=list[entry].toObject();auto keys=o.value("keys").toArray();const QJsonObject key{{"t",t},{"position",J3({(*pose)[0],(*pose)[1],(*pose)[2]})},{"rotation",J3({(*pose)[3],(*pose)[4],(*pose)[5]})},{"scale",J3({(*pose)[6],(*pose)[7],(*pose)[8]})},{"ease","in_out"}};
  int index=-1;for(int k=0;k<keys.size();++k)if(std::abs(keys[k].toObject().value("t").toDouble()-t)<1e-4){keys[k]=key;index=k;}
  if(index<0){keys.append(key);index=int(keys.size())-1;}o["keys"]=keys;list[entry]=o;m_Data["keys"]=list;Changed();Select({"keys",entry,index});}
 else if(kind=="signal")append("signals",QJsonObject{{"t",t},{"name","cue"}});
 else if(kind=="fx"){const QJsonArray at=view?J3({(*view)[3],(*view)[4],(*view)[5]}):QJsonArray{0,0,0};append("fx",QJsonObject{{"t",t},{"effect","explosion"},{"position",at},{"direction",QJsonArray{0,1,0}},{"scale",1}});}
 else if(kind=="shake")append("shakes",QJsonObject{{"t",t},{"amplitude",.3},{"frequency",16},{"duration",.6}});
 else if(kind=="sound")append("sounds",QJsonObject{{"t",t},{"path","Assets/Audio/"},{"volume",1}});
 else if(kind=="subtitle")append("subtitles",QJsonObject{{"start",t},{"end",std::min(d,t+2)},{"text","..."}});
 else if(kind=="fade")append("fades",QJsonObject{{"start",t},{"end",std::min(d,t+1)},{"from",0},{"to",1},{"color",QJsonArray{0,0,0}}});
 else if(kind=="clip")append("clips",QJsonObject{{"t",t},{"name","Clip"},{"loop",false},{"speed",1}});
 else if(kind=="skeletal"){const auto id=selectedObject?selectedObject():0;if(!id)throw std::runtime_error("Select the character object first.");append("skeletal",QJsonObject{{"t",t},{"id",double(id)},{"clip","Idle"},{"loop",false},{"speed",1},{"fade",.2}});}
 else throw std::runtime_error("Unknown sequence item.");
 if(kind=="shot"||kind=="rail"||kind=="key")Preview();}
void SequenceEditor::RemoveSelected(){
 const auto s=m_Selected;if(s.section.isEmpty()||s.entry<0)return;auto list=m_Data.value(s.section).toArray();if(s.entry>=list.size())return;
 if(s.section=="keys"&&s.key>=0){auto o=list[s.entry].toObject();auto keys=o.value("keys").toArray();keys.removeAt(s.key);if(keys.isEmpty())list.removeAt(s.entry);else{o["keys"]=keys;list[s.entry]=o;}}
 else list.removeAt(s.entry);m_Data[s.section]=list;m_Selected={};Changed();Panel();Preview();}
// Property panel: one row per field of the selected item. Numbers, text and true / false edit in place; [x, y, z] as three
// numbers; other lists (eye pairs, rail points) as compact JSON text.
void SequenceEditor::Panel(){
 while(m_Form->rowCount())m_Form->removeRow(0);const auto s=m_Selected;
 if(s.section.isEmpty()||s.entry<0){auto* hint=new QLabel("Click the ruler to move the time line (the viewport follows).\nAdd puts new items at the time line. Drag items to move them.\nSelect an item to edit it here.",m_Fields);hint->setWordWrap(true);m_Form->addRow(hint);return;}
 const auto item=Item(s);auto* title=new QLabel("<b>"+(s.section=="keys"?(s.key>=0?"Key":"Keyed object"):Title(s.section))+"</b>",m_Fields);m_Form->addRow(title);
 auto commit=[this,s](const QString& field,const QJsonValue& value){auto o=Item(s);if(o.value(field)==value)return;o[field]=value;SetItem(s,o);Changed();Preview();};
 static const QStringList order{"t","start","end","name","effect","clip","id","text","path","eye","target","look","ease","blend","fov","focus","position","rotation","scale","color","intensity","direction","amplitude","frequency","duration","volume","from","to","loop","speed","fade"};
 auto keys=item.keys();std::sort(keys.begin(),keys.end(),[](const QString& a,const QString& b){const int ia=order.indexOf(a),ib=order.indexOf(b);return (ia<0?999:ia)<(ib<0?999:ib);});
 for(const auto& field:keys){if(field=="keys")continue;const auto value=item.value(field);
  if(value.isDouble()){auto* spin=new QDoubleSpinBox(m_Fields);spin->setRange(-1000000,1000000);spin->setDecimals(3);spin->setSingleStep(field=="t"||field=="start"||field=="end"?.05:.1);spin->setValue(value.toDouble());spin->setObjectName("sequenceField_"+field);
   connect(spin,&QDoubleSpinBox::editingFinished,this,[spin,field,commit]{commit(field,spin->value());});m_Form->addRow(field,spin);}
  else if(value.isBool()){auto* box=new QCheckBox(m_Fields);box->setChecked(value.toBool());connect(box,&QCheckBox::toggled,this,[field,commit](bool on){commit(field,on);});m_Form->addRow(field,box);}
  else if(value.isString()){auto* line=new QLineEdit(value.toString(),m_Fields);line->setObjectName("sequenceField_"+field);connect(line,&QLineEdit::editingFinished,this,[line,field,commit]{commit(field,line->text());});m_Form->addRow(field,line);}
  else if((field=="focus"||field=="fov")&&value.isArray()&&value.toArray().size()==2){
   auto* row=new QWidget(m_Fields);auto* h=new QHBoxLayout(row);h->setContentsMargins(0,0,0,0);
   std::array<QDoubleSpinBox*,2> pair{};
   for(int k=0;k<2;++k){
    auto* spin=new QDoubleSpinBox(row);pair[k]=spin;
    spin->setDecimals(3);spin->setRange(field=="focus"?.05:10,field=="focus"?10000:120);
    spin->setSingleStep(field=="focus"?.1:1);
    spin->setToolTip(k?"End":"Start");spin->setValue(value.toArray()[k].toDouble());
    spin->setObjectName("sequenceField_"+field+QString::number(k));h->addWidget(spin);
   }
   for(auto* spin:pair)connect(spin,&QDoubleSpinBox::editingFinished,this,[pair,field,commit]{commit(field,QJsonArray{pair[0]->value(),pair[1]->value()});});
   m_Form->addRow(field=="focus"?"Focus (m)":"FOV (deg)",row);
  }
  else if(auto v=V3(value)){auto* row=new QWidget(m_Fields);auto* h=new QHBoxLayout(row);h->setContentsMargins(0,0,0,0);std::array<QDoubleSpinBox*,3> spins{};
   for(int k=0;k<3;++k){spins[size_t(k)]=new QDoubleSpinBox(row);spins[size_t(k)]->setRange(-1000000,1000000);spins[size_t(k)]->setDecimals(3);spins[size_t(k)]->setSingleStep(.1);spins[size_t(k)]->setValue((*v)[size_t(k)]);h->addWidget(spins[size_t(k)]);}
   for(auto* spin:spins)connect(spin,&QDoubleSpinBox::editingFinished,this,[spins,field,commit]{commit(field,QJsonArray{spins[0]->value(),spins[1]->value(),spins[2]->value()});});m_Form->addRow(field,row);}
  else{auto* line=new QLineEdit(Compact(value),m_Fields);connect(line,&QLineEdit::editingFinished,this,[this,line,field,commit]{QJsonParseError e{};const auto doc=QJsonDocument::fromJson(("{\"v\":"+line->text()+"}").toUtf8(),&e);if(e.error!=QJsonParseError::NoError){m_Status->setText("Invalid value for "+field);return;}commit(field,doc.object().value("v"));});m_Form->addRow(field,line);}}
 auto button=[this](const QString& text,const QString& name,const std::function<void()>& action){auto* b=new QPushButton(text,m_Fields);b->setObjectName(name);connect(b,&QPushButton::clicked,this,[this,action]{try{action();}catch(const std::exception& e){m_Status->setText(QString::fromUtf8(e.what()));}});m_Form->addRow(b);};
 auto view=[this]{auto v=viewPose?viewPose():std::nullopt;if(!v)throw std::runtime_error("The viewport has not drawn a frame yet.");return *v;};
 if(s.section=="shots"){
  for(const QString field:{QString("focus"),QString("fov")}){
   const bool has=item.contains(field);
   button((has?QString("Remove "):QString("Add "))+(field=="focus"?"focus pull":"FOV keys"),"sequenceToggle_"+field,[this,s,field,has]{
    auto shot=Item(s);
    if(has)shot.remove(field);else shot[field]=field=="focus"?QJsonArray{6.,6.}:QJsonArray{60.,60.};
    SetItem(s,shot);Changed();Panel();Preview();
   });
  }
  if(item.contains("eye")){button("Start eye = current view","sequenceStartFromView",[this,s,view]{auto v=view();auto o=Item(s);auto eye=o.value("eye").toArray();eye[0]=J3({v[0],v[1],v[2]});o["eye"]=eye;if(!o.value("target").isDouble())o["target"]=J3({v[3],v[4],v[5]});SetItem(s,o);Changed();Panel();Preview();});
   button("End eye = current view","sequenceEndFromView",[this,s,view]{auto v=view();auto o=Item(s);auto eye=o.value("eye").toArray();eye[1]=J3({v[0],v[1],v[2]});o["eye"]=eye;if(V3(o.value("target"))){o["target"]=QJsonArray{o.value("target"),J3({v[3],v[4],v[5]})};}else if(o.value("target").isArray()){auto pair=o.value("target").toArray();pair[1]=J3({v[3],v[4],v[5]});o["target"]=pair;}SetItem(s,o);Changed();Panel();Preview();});}
  else button("Add rail point = current view","sequenceRailPoint",[this,s,view]{auto v=view();auto o=Item(s);auto path=o.value("path").toArray();if(path.size()>=64)throw std::runtime_error("A rail has at most 64 points.");path.append(J3({v[0],v[1],v[2]}));o["path"]=path;SetItem(s,o);Changed();Panel();Preview();});
  button("Look at selected object","sequenceTargetObject",[this,s]{const auto id=selectedObject?selectedObject():0;if(!id)throw std::runtime_error("Select an object in the scene first.");auto o=Item(s);o["target"]=double(id);o.remove("look");SetItem(s,o);Changed();Panel();Preview();});}
 if(s.section=="keys")button("Key selected object here","sequenceKeyHere",[this]{Add("key");});
 button("Delete","sequenceDeleteItem",[this]{RemoveSelected();});}
bool SequenceEditor::Save(){
 const double d=Duration();QStringList problems;
 for(const auto& section:Ranged)for(auto v:m_Data.value(section).toArray()){const auto o=v.toObject();if(o.value("start").toDouble()<0||o.value("end").toDouble()>d+1e-9||o.value("end").toDouble()<=o.value("start").toDouble())problems<<Title(section)+" range outside 0.."+QString::number(d);}
 for(const auto& section:PointSections)for(auto v:m_Data.value(section).toArray()){const double t=v.toObject().value("t").toDouble();if(t<0||t>d+1e-9)problems<<Title(section)+" time outside 0.."+QString::number(d);}
 for(auto v:m_Data.value("keys").toArray())for(auto k:v.toObject().value("keys").toArray()){const double t=k.toObject().value("t").toDouble();if(t<0||t>d+1e-9)problems<<"Key time outside 0.."+QString::number(d);}
 if(!problems.isEmpty()){problems.removeDuplicates();m_Status->setText(problems.join("; "));return false;}
 m_Data["version"]=1;QSaveFile out(QString::fromStdWString(m_File.wstring()));if(!out.open(QIODevice::WriteOnly)||out.write(QJsonDocument(m_Data).toJson(QJsonDocument::Indented))<0||!out.commit()){m_Status->setText("Save failed.");return false;}
 m_Dirty=false;m_Status->setText("Saved");setWindowTitle("Sequencer - "+QString::fromStdWString(m_File.filename().wstring()));return true;}
void SequenceEditor::done(int result){
 if(m_Dirty){const auto answer=QMessageBox::question(this,"Sequencer","Save changes to "+QString::fromStdWString(m_File.filename().wstring())+"?",QMessageBox::Save|QMessageBox::Discard|QMessageBox::Cancel);
  if(answer==QMessageBox::Cancel||(answer==QMessageBox::Save&&!Save()))return;}
 m_Player->stop();if(m_Previewed&&previewObjects)previewObjects({});m_Previewed=false;QDialog::done(result);}
}
