#include "Editor/qt/ui/LineIcons.h"
#include <QHash>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <functional>
namespace e999 {
namespace {
/* Glyphs are drawn on a 24 x 24 grid with a 1.8 unit rounded stroke (Feather / SF Symbols proportions).
   `fill` marks the few solid shapes (play / stop / record). */
struct Glyph{QColor color;std::function<void(QPainter&)> draw;};
QColor Hex(const char* hex){return QColor(hex);}
const QColor Green=Hex("#32D74B"),Red=Hex("#FF453A"),Blue=Hex("#0A84FF"),Purple=Hex("#BF5AF2"),Yellow=Hex("#FFD60A"),Orange=Hex("#FF9F0A"),
 Cyan=Hex("#64D2FF"),Mint=Hex("#63E6BE"),Indigo=Hex("#7D7AFF"),Pink=Hex("#FF375F"),Grey=Hex("#AEAEB2"),Teal=Hex("#40C8E0");
void Fill(QPainter& p,const QPainterPath& path){p.save();p.setBrush(p.pen().color());p.drawPath(path);p.restore();}
QPainterPath Poly(std::initializer_list<QPointF> points,bool close=true){QPainterPath path;bool first=true;for(auto& point:points){if(first)path.moveTo(point);else path.lineTo(point);first=false;}if(close)path.closeSubpath();return path;}
const QHash<QString,Glyph>& Glyphs(){
 static const QHash<QString,Glyph> glyphs{
  {"run",{Green,[](QPainter& p){Fill(p,Poly({{7,4.5},{19,12},{7,19.5}}));}}},
  {"stop",{Red,[](QPainter& p){QPainterPath path;path.addRoundedRect(QRectF(5.5,5.5,13,13),2.5,2.5);Fill(p,path);}}},
  {"pause",{Orange,[](QPainter& p){p.drawLine(QPointF(9,5),QPointF(9,19));p.drawLine(QPointF(15,5),QPointF(15,19));}}},
  {"save",{Blue,[](QPainter& p){p.drawRoundedRect(QRectF(4,4,16,16),2.5,2.5);p.drawRect(QRectF(8,4,8,5));p.drawRoundedRect(QRectF(7.5,13,9,7),1,1);}}},
  {"open",{Yellow,[](QPainter& p){p.drawPath(Poly({{3,18},{3,6},{9,6},{11,8},{19,8},{19,10}},false));p.drawPath(Poly({{3,18},{6,11},{21,11},{18,18}}));}}},
  {"new",{Grey,[](QPainter& p){p.drawPath(Poly({{6,3},{14,3},{19,8},{19,21},{6,21}}));p.drawPath(Poly({{14,3},{14,8},{19,8}},false));p.drawLine(QPointF(12.5,11),QPointF(12.5,17));p.drawLine(QPointF(9.5,14),QPointF(15.5,14));}}},
  {"script",{Purple,[](QPainter& p){p.drawPath(Poly({{9,5},{7,5},{7,10},{5,12},{7,14},{7,19},{9,19}},false));p.drawPath(Poly({{15,5},{17,5},{17,10},{19,12},{17,14},{17,19},{15,19}},false));}}},
  {"code",{Blue,[](QPainter& p){p.drawPath(Poly({{8,7},{3,12},{8,17}},false));p.drawPath(Poly({{16,7},{21,12},{16,17}},false));p.drawLine(QPointF(13.5,5),QPointF(10.5,19));}}},
  {"refresh",{Teal,[](QPainter& p){QPainterPath arc;arc.arcMoveTo(QRectF(5,5,14,14),60);arc.arcTo(QRectF(5,5,14,14),60,280);p.drawPath(arc);p.drawPath(Poly({{15.5,3.5},{16,6.9},{12.6,7.6}},false));}}},
  {"import",{Blue,[](QPainter& p){p.drawLine(QPointF(12,3),QPointF(12,15));p.drawPath(Poly({{7.5,10.5},{12,15},{16.5,10.5}},false));p.drawPath(Poly({{4,14},{4,20},{20,20},{20,14}},false));}}},
  {"pointLight",{Yellow,[](QPainter& p){p.drawEllipse(QPointF(12,12),4,4);for(int i=0;i<8;++i){p.save();p.translate(12,12);p.rotate(i*45);p.drawLine(QPointF(0,-7),QPointF(0,-9.5));p.restore();}}}},
  {"spotLight",{Orange,[](QPainter& p){p.drawPath(Poly({{9,3},{15,3},{14,8},{10,8}}));p.drawPath(Poly({{10,8},{4,20},{20,20},{14,8}},false));}}},
  {"camera",{Cyan,[](QPainter& p){p.drawRoundedRect(QRectF(3,7,13,10),2,2);p.drawPath(Poly({{16,10.5},{21,7.5},{21,16.5},{16,13.5}}));}}},
  {"decal",{Pink,[](QPainter& p){p.drawPath(Poly({{5,5},{19,5},{19,13},{13,19},{5,19}}));p.drawPath(Poly({{19,13},{13,13},{13,19}},false));}}},
  {"audio",{Mint,[](QPainter& p){p.drawPath(Poly({{4,9.5},{8,9.5},{12,6},{12,18},{8,14.5},{4,14.5}}));QPainterPath wave;wave.arcMoveTo(QRectF(10,8,8,8),-50);wave.arcTo(QRectF(10,8,8,8),-50,100);wave.arcMoveTo(QRectF(8,5,14,14),-50);wave.arcTo(QRectF(8,5,14,14),-50,100);p.drawPath(wave);}}},
  {"group",{Indigo,[](QPainter& p){p.drawRoundedRect(QRectF(3,3,11,11),2,2);p.drawRoundedRect(QRectF(10,10,11,11),2,2);}}},
  {"ungroup",{Indigo,[](QPainter& p){p.drawRoundedRect(QRectF(3,3,9,9),2,2);p.drawRoundedRect(QRectF(12,12,9,9),2,2);}}},
  {"prefab",{Indigo,[](QPainter& p){p.drawPath(Poly({{12,3},{20,7.5},{20,16.5},{12,21},{4,16.5},{4,7.5}}));p.drawPath(Poly({{4,7.5},{12,12},{20,7.5}},false));p.drawLine(QPointF(12,12),QPointF(12,21));}}},
  {"viewCamera",{Cyan,[](QPainter& p){QPainterPath eye;eye.moveTo(2.5,12);eye.quadTo(12,3,21.5,12);eye.quadTo(12,21,2.5,12);p.drawPath(eye);p.drawEllipse(QPointF(12,12),3,3);}}},
  {"freeView",{Cyan,[](QPainter& p){p.drawLine(QPointF(12,3),QPointF(12,21));p.drawLine(QPointF(3,12),QPointF(21,12));for(auto tip:{Poly({{9.5,5.5},{12,3},{14.5,5.5}},false),Poly({{9.5,18.5},{12,21},{14.5,18.5}},false),Poly({{5.5,9.5},{3,12},{5.5,14.5}},false),Poly({{18.5,9.5},{21,12},{18.5,14.5}},false)})p.drawPath(tip);}}},
  {"captureView",{Cyan,[](QPainter& p){for(auto corner:{Poly({{3,8},{3,3},{8,3}},false),Poly({{16,3},{21,3},{21,8}},false),Poly({{21,16},{21,21},{16,21}},false),Poly({{8,21},{3,21},{3,16}},false)})p.drawPath(corner);p.drawEllipse(QPointF(12,12),3.5,3.5);}}},
  {"duplicate",{Grey,[](QPainter& p){p.drawRoundedRect(QRectF(8,8,12,12),2,2);p.drawPath(Poly({{16,8},{16,4},{4,4},{4,16},{8,16}},false));}}},
  {"delete",{Red,[](QPainter& p){p.drawLine(QPointF(4,6.5),QPointF(20,6.5));p.drawPath(Poly({{9,6.5},{9,3.5},{15,3.5},{15,6.5}},false));p.drawPath(Poly({{6,6.5},{7,20.5},{17,20.5},{18,6.5}},false));}}},
  {"focus",{Teal,[](QPainter& p){p.drawEllipse(QPointF(12,12),7,7);p.drawEllipse(QPointF(12,12),2,2);}}},
  {"graphics",{Orange,[](QPainter& p){p.drawEllipse(QPointF(12,12),8.5,8.5);QPainterPath half;half.moveTo(12,3.5);half.arcTo(QRectF(3.5,3.5,17,17),90,180);half.closeSubpath();Fill(p,half);}}},
  {"filter",{Purple,[](QPainter& p){p.drawEllipse(QPointF(9,9),5.5,5.5);p.drawEllipse(QPointF(15,9),5.5,5.5);p.drawEllipse(QPointF(12,14.5),5.5,5.5);}}},
  {"sun",{Yellow,[](QPainter& p){p.drawEllipse(QPointF(12,12),4.5,4.5);for(int i=0;i<8;++i){p.save();p.translate(12,12);p.rotate(i*45);p.drawLine(QPointF(0,-7.5),QPointF(0,-10));p.restore();}}}},
  {"moon",{Indigo,[](QPainter& p){QPainterPath moon;moon.addEllipse(QPointF(12,12),8,8);QPainterPath bite;bite.addEllipse(QPointF(16,8.5),7,7);p.drawPath(moon.subtracted(bite));}}},
  {"rain",{Blue,[](QPainter& p){QPainterPath cloud;cloud.moveTo(6.5,14);cloud.arcTo(QRectF(3,8,7,6),270,-180);cloud.arcTo(QRectF(7,3.5,10,9),180,-160);cloud.arcTo(QRectF(14,7,7,7),60,-150);cloud.closeSubpath();p.drawPath(cloud);for(float x:{8.f,12.f,16.f})p.drawLine(QPointF(x,17),QPointF(x-1,20.5));}}},
  {"snow",{Cyan,[](QPainter& p){for(int i=0;i<3;++i){p.save();p.translate(12,12);p.rotate(i*60);p.drawLine(QPointF(0,-9),QPointF(0,9));p.drawPath(Poly({{-2.5,-7},{0,-5},{2.5,-7}},false));p.drawPath(Poly({{-2.5,7},{0,5},{2.5,7}},false));p.restore();}}}},
  {"water",{Blue,[](QPainter& p){QPainterPath drop;drop.moveTo(12,3);drop.cubicTo(16,9,18.5,12,18.5,15);drop.arcTo(QRectF(5.5,8.5,13,13),0,-180);drop.cubicTo(5.5,12,8,9,12,3);p.drawPath(drop);}}},
  {"timeline",{Orange,[](QPainter& p){p.drawRoundedRect(QRectF(3,5,18,14),2,2);p.drawLine(QPointF(3,10),QPointF(21,10));p.drawLine(QPointF(9,5),QPointF(9,19));Fill(p,Poly({{13,12.5},{17,14.5},{13,16.5}}));}}},
  {"vfx",{Pink,[](QPainter& p){p.drawPath(Poly({{12,3},{14,9.5},{20.5,12},{14,14.5},{12,21},{10,14.5},{3.5,12},{10,9.5}}));}}},
  {"behaviour",{Green,[](QPainter& p){p.drawEllipse(QPointF(12,6),2.5,2.5);p.drawPath(Poly({{12,8.5},{12,14},{8,20}},false));p.drawLine(QPointF(12,14),QPointF(16,20));p.drawLine(QPointF(7,11),QPointF(17,11));}}},
  {"settings",{Grey,[](QPainter& p){p.drawEllipse(QPointF(12,12),3,3);for(int i=0;i<6;++i){p.save();p.translate(12,12);p.rotate(i*60);p.drawLine(QPointF(0,-6.5),QPointF(0,-9.5));p.restore();}p.drawEllipse(QPointF(12,12),6.5,6.5);}}},
  {"scene",{Teal,[](QPainter& p){for(float y:{6.f,12.f,18.f}){p.drawEllipse(QPointF(5,y),1.2,1.2);p.drawLine(QPointF(9,y),QPointF(20,y));}}}},
  {"assets",{Yellow,[](QPainter& p){p.drawRoundedRect(QRectF(3,3,8,8),2,2);p.drawRoundedRect(QRectF(13,3,8,8),2,2);p.drawRoundedRect(QRectF(3,13,8,8),2,2);p.drawRoundedRect(QRectF(13,13,8,8),2,2);}}},
  {"cube",{Teal,[](QPainter& p){p.drawPath(Poly({{12,3},{20,7.5},{20,16.5},{12,21},{4,16.5},{4,7.5}}));p.drawPath(Poly({{4,7.5},{12,12},{20,7.5}},false));p.drawLine(QPointF(12,12),QPointF(12,21));}}},
  {"sphere",{Teal,[](QPainter& p){p.drawEllipse(QPointF(12,12),8.5,8.5);p.drawEllipse(QRectF(3.5,9,17,6));p.drawEllipse(QRectF(9,3.5,6,17));}}},
  {"library",{Green,[](QPainter& p){p.drawRoundedRect(QRectF(4,4,4,16),1,1);p.drawRoundedRect(QRectF(10,4,4,16),1,1);p.save();p.translate(17,4);p.rotate(-12);p.drawRoundedRect(QRectF(0,0,4,16),1,1);p.restore();}}},
  {"project",{Yellow,[](QPainter& p){p.drawPath(Poly({{3,19},{3,5},{9,5},{11,7},{21,7},{21,19}}));}}},
 };
 return glyphs;}
QPixmap Paint(const Glyph& glyph,int size){QPixmap pixmap(size,size);pixmap.fill(Qt::transparent);QPainter p(&pixmap);p.setRenderHint(QPainter::Antialiasing);p.scale(size/24.0,size/24.0);
 QPen pen(glyph.color,size<=18?2.0:1.8,Qt::SolidLine,Qt::RoundCap,Qt::RoundJoin);p.setPen(pen);p.setBrush(Qt::NoBrush);glyph.draw(p);return pixmap;}
}
QIcon LineIcon(const QString& name){
 static QHash<QString,QIcon> cache;auto found=cache.find(name);if(found!=cache.end())return *found;
 QIcon icon;auto glyph=Glyphs().find(name);if(glyph!=Glyphs().end()){for(int size:{16,18,20,24,32,36,40,48,64}){auto normal=Paint(*glyph,size);icon.addPixmap(normal,QIcon::Normal);
  // Disabled: the same glyph in a quiet grey.
  Glyph grey{QColor(110,110,118),glyph->draw};icon.addPixmap(Paint(grey,size),QIcon::Disabled);}}
 cache.insert(name,icon);return icon;}
QStringList LineIconNames(){return Glyphs().keys();}
}
