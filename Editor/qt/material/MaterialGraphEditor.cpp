#include "MaterialGraphEditor.h"
#include <QComboBox>
#include <QDir>
#include <QFileDialog>
#include <QFormLayout>
#include <QGraphicsEllipseItem>
#include <QGraphicsPathItem>
#include <QGraphicsRectItem>
#include <QGraphicsScene>
#include <QGraphicsSceneMouseEvent>
#include <QGraphicsSimpleTextItem>
#include <QGraphicsView>
#include <QHBoxLayout>
#include <QImage>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPainterPath>
#include <QPixmap>
#include <QPushButton>
#include <QSpinBox>
#include <QSplitter>
#include <QVBoxLayout>
#include <algorithm>
#include <map>
namespace e999 {
namespace {
constexpr qreal Width=160,Header=22,Row=18,Port=5;
constexpr int NodeKey=0,PortKey=1; // item data: node id; port index (-1 = output)
qreal Height(const MaterialGraphType& type){return Header+Row*qreal(std::max<size_t>(1,type.inputs.size()))+6;}
QPainterPath Curve(QPointF a,QPointF b){QPainterPath path(a);const qreal dx=std::max<qreal>(40,std::abs(b.x()-a.x())*.5);path.cubicTo(a+QPointF(dx,0),b-QPointF(dx,0),b);return path;}
QString Text(const std::string& s){return QString::fromUtf8(s.c_str());}
}
class MaterialGraphScene:public QGraphicsScene {
public:
 explicit MaterialGraphScene(MaterialGraphEditor& editor):m_Editor(editor){}
 void Build(const MaterialGraph& graph,std::uint32_t selected){
  clear();m_Nodes.clear();m_Edges.clear();m_Drag=nullptr;
  for(auto& node:graph.nodes){const auto& type=*MaterialGraph::Type(node.type);
   auto* body=addRect(0,0,Width,Height(type),QPen(node.id==selected?QColor(240,200,90):QColor(20,22,26),node.id==selected?2:1),QBrush(QColor(46,50,58)));
   body->setPos(node.x,node.y);body->setFlags(QGraphicsItem::ItemIsMovable|QGraphicsItem::ItemIsSelectable);body->setData(NodeKey,node.id);body->setZValue(1);
   auto* header=new QGraphicsRectItem(0,0,Width,Header,body);header->setBrush(QColor(node.type=="output"?QColor(110,70,40):QColor(62,78,104)));header->setPen(Qt::NoPen);
   auto* title=new QGraphicsSimpleTextItem(Text(node.type)+"  #"+QString::number(node.id),body);title->setBrush(Qt::white);title->setPos(6,3);
   for(size_t i=0;i<type.inputs.size();++i){const qreal y=Header+Row*qreal(i)+Row/2;
    auto* port=new QGraphicsEllipseItem(-Port,y-Port,2*Port,2*Port,body);port->setBrush(node.values.count(type.inputs[i].name)?QColor(230,190,90):QColor(120,128,140));port->setPen(QPen(Qt::black));port->setData(NodeKey,node.id);port->setData(PortKey,int(i));port->setToolTip("Drag a node output here to link; right-click to unlink.");
    auto* label=new QGraphicsSimpleTextItem(type.inputs[i].name,body);label->setBrush(QColor(210,214,220));label->setPos(10,y-8);}
   if(node.type!="output"){auto* port=new QGraphicsEllipseItem(Width-Port,Header/2-Port,2*Port,2*Port,body);port->setBrush(QColor(140,200,140));port->setPen(QPen(Qt::black));port->setData(NodeKey,node.id);port->setData(PortKey,-1);port->setToolTip("Drag to an input to link.");}
   m_Nodes[node.id]={body,&type};}
  for(auto& node:graph.nodes){const auto& type=*MaterialGraph::Type(node.type);for(size_t i=0;i<type.inputs.size();++i){auto found=node.values.find(type.inputs[i].name);if(found==node.values.end())continue;
   auto* edge=addPath({},QPen(QColor(200,170,90),2));edge->setZValue(0);m_Edges.push_back({std::uint32_t(std::stoul(found->second)),node.id,int(i),edge});}}
  Route();
 }
protected:
 void mousePressEvent(QGraphicsSceneMouseEvent* event)override{
  for(auto* item:items(event->scenePos()))if(item->data(PortKey).isValid()){const auto node=item->data(NodeKey).toUInt();const int index=item->data(PortKey).toInt();
   if(index<0&&event->button()==Qt::LeftButton){m_From=node;m_Start=item->sceneBoundingRect().center();m_Drag=addPath(Curve(m_Start,event->scenePos()),QPen(QColor(240,200,90),2,Qt::DashLine));m_Drag->setZValue(3);return;}
   if(index>=0&&event->button()==Qt::RightButton){m_Editor.Edit([&](MaterialGraph& g){auto* n=g.Node(node);n->values.erase(MaterialGraph::Type(n->type)->inputs[size_t(index)].name);});return;}
   break;}
  QGraphicsScene::mousePressEvent(event);
  for(auto* item:items(event->scenePos())){auto* top=item->topLevelItem();if(top->data(NodeKey).isValid()&&!top->data(PortKey).isValid()){m_Editor.Select(top->data(NodeKey).toUInt());break;}}
 }
 void mouseMoveEvent(QGraphicsSceneMouseEvent* event)override{if(m_Drag){m_Drag->setPath(Curve(m_Start,event->scenePos()));return;}QGraphicsScene::mouseMoveEvent(event);Route();}
 void mouseReleaseEvent(QGraphicsSceneMouseEvent* event)override{
  if(m_Drag){removeItem(m_Drag);delete m_Drag;m_Drag=nullptr;const auto from=m_From;
   for(auto* item:items(event->scenePos()))if(item->data(PortKey).isValid()&&item->data(PortKey).toInt()>=0){const auto node=item->data(NodeKey).toUInt();const auto index=size_t(item->data(PortKey).toInt());
    m_Editor.Edit([&](MaterialGraph& g){auto* n=g.Node(node);n->values[MaterialGraph::Type(n->type)->inputs[index].name]=std::to_string(from);});break;}
   return;}
  QGraphicsScene::mouseReleaseEvent(event);
  std::vector<std::pair<std::uint32_t,QPointF>> moved;for(auto& [id,node]:m_Nodes){auto* n=m_Editor.Graph().Node(id);if(n&&(std::abs(n->x-node.body->x())>.5||std::abs(n->y-node.body->y())>.5))moved.push_back({id,node.body->pos()});}
  if(!moved.empty())m_Editor.Edit([&](MaterialGraph& g){for(auto& [id,p]:moved){g.Node(id)->x=float(std::round(p.x()));g.Node(id)->y=float(std::round(p.y()));}});
 }
private:
 void Route(){for(auto& e:m_Edges){auto from=m_Nodes.find(e.from),to=m_Nodes.find(e.to);if(from==m_Nodes.end()||to==m_Nodes.end())continue;
  e.path->setPath(Curve(from->second.body->pos()+QPointF(Width,Header/2),to->second.body->pos()+QPointF(0,Header+Row*e.index+Row/2)));}}
 struct NodeItem{QGraphicsRectItem* body;const MaterialGraphType* type;};struct Edge{std::uint32_t from,to;int index;QGraphicsPathItem* path;};
 MaterialGraphEditor& m_Editor;std::map<std::uint32_t,NodeItem> m_Nodes;std::vector<Edge> m_Edges;QGraphicsPathItem* m_Drag=nullptr;std::uint32_t m_From=0;QPointF m_Start;
};

MaterialGraphEditor::MaterialGraphEditor(const std::filesystem::path& file,const std::filesystem::path& projectRoot,QWidget* parent):QDialog(parent),m_File(file),m_Root(projectRoot),m_Graph(MaterialGraph::Load(file)){
 setWindowTitle("Material graph - "+QString::fromStdWString(file.filename().wstring()));setObjectName("materialGraphEditor");resize(1280,760);setModal(false);setAttribute(Qt::WA_DeleteOnClose);
 auto* layout=new QVBoxLayout(this);auto* bar=new QHBoxLayout;layout->addLayout(bar);
 m_Add=new QComboBox(this);m_Add->setObjectName("graphNodeType");for(auto& type:MaterialGraph::Types())m_Add->addItem(type.name);bar->addWidget(m_Add);
 auto* add=new QPushButton("Add node",this);add->setObjectName("graphAddNode");bar->addWidget(add);auto* remove=new QPushButton("Delete node",this);remove->setObjectName("graphDeleteNode");bar->addWidget(remove);
 bar->addWidget(new QLabel("Bake size",this));m_Size=new QSpinBox(this);m_Size->setObjectName("graphBakeSize");m_Size->setRange(int(MaterialGraph::MinSize),int(MaterialGraph::MaxSize));m_Size->setValue(int(m_Graph.size));m_Size->setToolTip("Baked texture size per side (16..4096). Larger bakes take longer when the scene loads.");bar->addWidget(m_Size);
 auto* save=new QPushButton("Save",this);save->setObjectName("graphSave");bar->addWidget(save);m_Status=new QLabel(this);m_Status->setObjectName("graphStatus");bar->addWidget(m_Status,1);
 auto* split=new QSplitter(this);layout->addWidget(split,1);m_Scene=new MaterialGraphScene(*this);m_View=new QGraphicsView(m_Scene,split);m_View->setObjectName("graphView");m_View->setRenderHint(QPainter::Antialiasing);m_View->setDragMode(QGraphicsView::RubberBandDrag);m_View->setBackgroundBrush(QColor(30,32,36));
 auto* side=new QWidget(split);auto* sideLayout=new QVBoxLayout(side);m_Preview=new QLabel(side);m_Preview->setObjectName("graphPreview");m_Preview->setFixedSize(192,192);m_Preview->setAlignment(Qt::AlignCenter);sideLayout->addWidget(m_Preview);
 m_Help=new QLabel(side);m_Help->setWordWrap(true);sideLayout->addWidget(m_Help);m_Fields=new QWidget(side);m_Form=new QFormLayout(m_Fields);sideLayout->addWidget(m_Fields);sideLayout->addStretch(1);
 auto* hint=new QLabel("Drag from a node's right port to an input port to link. Right-click an input port to unlink. Unconnected output slots keep the object's own maps.",side);hint->setWordWrap(true);sideLayout->addWidget(hint);
 split->setStretchFactor(0,3);split->setStretchFactor(1,1);
 connect(add,&QPushButton::clicked,this,[this]{const auto type=m_Add->currentText().toStdString();const auto center=m_View->mapToScene(m_View->viewport()->rect().center());std::uint32_t id=m_Graph.NextId();
  if(Edit([&](MaterialGraph& g){g.nodes.push_back({id,type,float(std::round(center.x())),float(std::round(center.y())),{}});}))Select(id);});
 connect(remove,&QPushButton::clicked,this,[this]{const auto id=m_Selected;if(!id)return;Edit([&](MaterialGraph& g){g.nodes.erase(std::remove_if(g.nodes.begin(),g.nodes.end(),[&](auto& n){return n.id==id;}),g.nodes.end());
  for(auto& n:g.nodes){const auto& type=*MaterialGraph::Type(n.type);for(auto& input:type.inputs){auto found=n.values.find(input.name);if(found!=n.values.end()&&found->second==std::to_string(id))n.values.erase(found);}}});m_Selected=0;Panel();});
 connect(m_Size,&QSpinBox::editingFinished,this,[this]{const auto size=std::uint32_t(m_Size->value());if(size!=m_Graph.size)Edit([&](MaterialGraph& g){g.size=size;});});
 connect(save,&QPushButton::clicked,this,[this]{Save();});
 if(auto* output=m_Graph.Output())m_Selected=output->id;Rebuild();
}
bool MaterialGraphEditor::Edit(const std::function<void(MaterialGraph&)>& change){
 auto next=m_Graph;try{change(next);next.Validate();}catch(const std::exception& e){m_Status->setText(QString::fromUtf8(e.what()));return false;}
 m_Graph=std::move(next);m_Dirty=true;m_Status->setText("Unsaved changes");
 // Rebuild after the current scene event finishes (the edit may come from one of its items).
 QMetaObject::invokeMethod(this,[this]{Rebuild();},Qt::QueuedConnection);return true;
}
void MaterialGraphEditor::Select(std::uint32_t node){if(m_Selected==node)return;m_Selected=node;QMetaObject::invokeMethod(this,[this]{Rebuild();},Qt::QueuedConnection);}
void MaterialGraphEditor::Rebuild(){if(!m_Graph.Node(m_Selected))m_Selected=0;m_Scene->Build(m_Graph,m_Selected);Panel();}
void MaterialGraphEditor::Panel(){
 while(m_Form->rowCount())m_Form->removeRow(0);const auto* node=m_Graph.Node(m_Selected);m_Preview->clear();
 if(!node){m_Help->setText("Select a node.");return;}const auto& type=*MaterialGraph::Type(node->type);m_Help->setText("<b>"+Text(node->type)+" #"+QString::number(node->id)+"</b><br>"+QString(type.help).toHtmlEscaped());
 for(auto& input:type.inputs){auto found=node->values.find(input.name);m_Form->addRow(QString(input.name)+" <-",new QLabel(found==node->values.end()?(input.baseUv?"pixel UV":"default"):"#"+Text(found->second),m_Fields));}
 for(auto& parameter:type.parameters){const std::string name=parameter.name;auto found=node->values.find(name);auto* field=new QLineEdit(Text(found==node->values.end()?parameter.defaults:found->second),m_Fields);field->setObjectName(QString("graphParameter_")+parameter.name);
  const auto id=node->id;const std::string defaults=parameter.defaults;
  connect(field,&QLineEdit::editingFinished,this,[this,field,id,name,defaults]{const auto value=field->text().trimmed().toStdString();auto* n=m_Graph.Node(id);if(!n)return;auto old=n->values.find(name);if((old==n->values.end()?defaults:old->second)==value)return;
   Edit([&](MaterialGraph& g){auto& values=g.Node(id)->values;if(value==defaults)values.erase(name);else values[name]=value;});});
  if(name=="path"){auto* row=new QWidget(m_Fields);auto* h=new QHBoxLayout(row);h->setContentsMargins(0,0,0,0);h->addWidget(field,1);auto* browse=new QPushButton("...",row);h->addWidget(browse);
   connect(browse,&QPushButton::clicked,this,[this,field]{auto file=QFileDialog::getOpenFileName(this,"Texture",QString::fromStdWString((m_Root/"Assets").wstring()),"Images (*.png *.jpg *.jpeg *.bmp)");if(file.isEmpty())return;auto relative=QDir(QString::fromStdWString(m_Root.wstring())).relativeFilePath(file);if(!relative.startsWith("Assets/")){m_Status->setText("Choose an image inside the project's Assets folder.");return;}field->setText(relative);field->editingFinished();});
   m_Form->addRow(parameter.name,row);}
  else m_Form->addRow(parameter.name,field);}
 // Preview: the node itself, or for the output node the albedo source.
 std::uint32_t shown=node->id;if(node->type=="output"){auto found=node->values.find("albedo");shown=found==node->values.end()?0:std::uint32_t(std::stoul(found->second));}
 if(!shown){m_Preview->setText("No albedo linked");return;}
 try{const auto pixels=PreviewMaterialGraph(m_Graph,m_Root,shown,96);QImage image(pixels.data(),96,96,96*4,QImage::Format_RGBA8888);m_Preview->setPixmap(QPixmap::fromImage(image.copy()).scaled(192,192));}
 catch(const std::exception& e){m_Preview->setText(QString::fromUtf8(e.what()));}
}
bool MaterialGraphEditor::Save(){try{m_Graph.Save(m_File);}catch(const std::exception& e){m_Status->setText(QString::fromUtf8(e.what()));return false;}m_Dirty=false;m_Status->setText("Saved");if(saved)saved();return true;}
void MaterialGraphEditor::done(int result){
 if(m_Dirty){auto answer=QMessageBox::question(this,"Material graph","Save changes to "+QString::fromStdWString(m_File.filename().wstring())+"?",QMessageBox::Save|QMessageBox::Discard|QMessageBox::Cancel,QMessageBox::Save);
  if(answer==QMessageBox::Cancel||(answer==QMessageBox::Save&&!Save()))return;}
 QDialog::done(result);
}
}
