#include "Editor/qt/tools/CommandPalette.h"
#include <QEvent>
#include <QHeaderView>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <algorithm>
namespace e999 {
namespace {
bool WordStart(const QString& original,int i){
 if(i==0)return true;const QChar previous=original[i-1],current=original[i];
 return !previous.isLetterOrNumber()||(current.isUpper()&&previous.isLower())||(current.isDigit()&&!previous.isDigit());}
int TokenScore(const QString& token,const QString& original,const QString& lower){
 if(const int at=lower.indexOf(token);at>=0)return 100-std::min(at,50)+(WordStart(original,at)?40:0)+int(token.size())*4;
 int score=0,j=0,last=-2;
 for(int i=0;i<lower.size()&&j<token.size();++i){
  if(lower[i]!=token[j])continue;
  score+=1+(WordStart(original,i)?6:0)+(last==i-1?4:0);last=i;++j;}
 return j==token.size()?score:-1;}
}
int PaletteScore(const QString& query,const QString& text){
 const auto tokens=query.toLower().split(' ',Qt::SkipEmptyParts);if(tokens.isEmpty())return 0;
 const QString lower=text.toLower();int total=0;
 for(const auto& token:tokens){const int s=TokenScore(token,text,lower);if(s<0)return -1;total+=s;}
 return std::max(0,total-int(text.size())/6);}
std::vector<int> PaletteRank(const std::vector<PaletteEntry>& entries,const QString& rawQuery,const QStringList& recent,int limit){
 QString query=rawQuery.trimmed();QString only;
 if(query.startsWith('>')){only="Command";query=query.mid(1).trimmed();}else if(query.startsWith('@')){only="Object";query=query.mid(1).trimmed();}
 std::vector<std::pair<int,int>> ranked;
 for(int i=0;i<int(entries.size());++i){
  const auto& e=entries[size_t(i)];if(!only.isEmpty()&&e.kind!=only)continue;
  const int position=int(recent.indexOf(PaletteKey(e)));
  if(query.isEmpty()){
   // Recent first (most recent highest), then commands in menu order; other kinds need a query.
   if(position>=0)ranked.push_back({100000-position,i});else if(e.kind=="Command"||!only.isEmpty())ranked.push_back({-i,i});
   continue;}
  int score=PaletteScore(query,e.text);
  if(score<0){const int detail=PaletteScore(query,e.detail);if(detail>=0)score=detail/2;}
  if(score<0)continue;
  if(position>=0)score+=30-std::min(position,29);
  ranked.push_back({score,i});}
 std::stable_sort(ranked.begin(),ranked.end(),[](auto& a,auto& b){return a.first>b.first;});
 std::vector<int> result;for(auto& r:ranked){if(int(result.size())>=limit)break;result.push_back(r.second);}
 return result;}
CommandPalette::CommandPalette(QWidget* parent,std::vector<PaletteEntry> entries,QStringList recent):QDialog(parent,Qt::Popup|Qt::FramelessWindowHint),m_Entries(std::move(entries)),m_Recent(std::move(recent)){
 setObjectName("commandPalette");setAttribute(Qt::WA_DeleteOnClose,false);
 auto* layout=new QVBoxLayout(this);layout->setContentsMargins(6,6,6,6);layout->setSpacing(4);
 m_Edit=new QLineEdit(this);m_Edit->setObjectName("commandPaletteSearch");m_Edit->setClearButtonEnabled(true);
 m_Edit->setPlaceholderText("Search commands, objects, scripts, scenes, assets   (> commands only, @ objects only)");layout->addWidget(m_Edit);
 m_List=new QTreeWidget(this);m_List->setObjectName("commandPaletteList");m_List->setColumnCount(3);m_List->setHeaderHidden(true);m_List->setRootIsDecorated(false);
 m_List->setUniformRowHeights(true);m_List->setFocusPolicy(Qt::NoFocus);m_List->header()->setStretchLastSection(false);
 m_List->header()->setSectionResizeMode(0,QHeaderView::Stretch);m_List->header()->setSectionResizeMode(1,QHeaderView::ResizeToContents);m_List->header()->setSectionResizeMode(2,QHeaderView::ResizeToContents);
 layout->addWidget(m_List);
 auto* hint=new QLabel("Enter: run   Up/Down: move   Esc: close",this);hint->setEnabled(false);layout->addWidget(hint);
 m_Edit->installEventFilter(this);
 connect(m_Edit,&QLineEdit::textChanged,this,[this]{Filter();});
 connect(m_List,&QTreeWidget::itemClicked,this,[this](QTreeWidgetItem*,int){Choose();});
 if(parent){const auto area=parent->geometry();const int width=std::min(720,std::max(420,area.width()*2/3));resize(width,420);
  move(parent->mapToGlobal(QPoint((parent->width()-width)/2,60)));}
 Filter();m_Edit->setFocus();}
int CommandPalette::Rows()const{return m_List->topLevelItemCount();}
void CommandPalette::Filter(){
 m_List->clear();
 for(int index:PaletteRank(m_Entries,m_Edit->text(),m_Recent)){
  const auto& e=m_Entries[size_t(index)];
  auto* item=new QTreeWidgetItem(m_List,{e.text,e.detail,e.kind});item->setData(0,Qt::UserRole,index);item->setToolTip(0,e.text+(e.detail.isEmpty()?"":"\n"+e.detail));
  item->setForeground(1,palette().brush(QPalette::Disabled,QPalette::Text));item->setForeground(2,palette().brush(QPalette::Disabled,QPalette::Text));}
 if(m_List->topLevelItemCount())m_List->setCurrentItem(m_List->topLevelItem(0));}
void CommandPalette::Choose(){
 auto* item=m_List->currentItem();if(!item)return;
 m_Chosen=item->data(0,Qt::UserRole).toInt();accept();}
bool CommandPalette::eventFilter(QObject* object,QEvent* event){
 if(object==m_Edit&&event->type()==QEvent::KeyPress){
  auto* key=static_cast<QKeyEvent*>(event);const int rows=m_List->topLevelItemCount();
  const int row=m_List->currentItem()?m_List->indexOfTopLevelItem(m_List->currentItem()):-1;
  auto go=[&](int target){if(rows){m_List->setCurrentItem(m_List->topLevelItem(std::clamp(target,0,rows-1)));}return true;};
  switch(key->key()){
   case Qt::Key_Down:return go(row+1);
   case Qt::Key_Up:return go(row-1);
   case Qt::Key_PageDown:return go(row+10);
   case Qt::Key_PageUp:return go(row-10);
   case Qt::Key_Return:case Qt::Key_Enter:Choose();return true;
   case Qt::Key_Escape:reject();return true;
   default:break;}}
 return QDialog::eventFilter(object,event);}
}
