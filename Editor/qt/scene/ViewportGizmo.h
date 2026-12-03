#pragma once
#include "Engine/authoring/ProjectDocument.h"
#include "Engine/core/EngineControls.h"
#include <QWidget>
#include <QPointF>
#include <QPolygonF>
#include <QPainterPath>
#include <QColor>
#include <QStringList>
#include "Engine/core/ViewportOverlay.h"
#include "Engine/authoring/AssetBounds.h"
#include "Editor/qt/scene/ScenePick.h"
#include <functional>
#include <map>
#include <optional>
namespace e999 {
class ViewportGizmo:public QWidget {
public:
 ViewportGizmo(ProjectDocument&,QWidget* owner);
 // mode: 0 Move (W), 1 Rotate (E), 2 Scale (R), 3 Move + Rotate (Y). Handle codes (Pick / Begin): 0..2 axis arrow
 // (rotate mode: axis ring), 3 centre, 4..6 plane (YZ / ZX / XY), 7..9 axis ring in Move + Rotate, 10 view ring.
 int mode=0;bool snap=false;double moveStep=1,angleStep=15,scaleStep=.1;
 bool objectAxes=true;bool showColliders=false;
 bool nativeComposite=false;ViewportOverlay RenderOverlay(unsigned width,unsigned height);void Draw(QPainter&);
 std::function<void()> changed,settled;std::function<void(const QString&)> error;
 std::function<void(const QStringList&,QPointF)> dropped;std::function<void(int,QPointF,int)> navigation;
 // Drop point: the surface under the cursor (ScenePicker), else the y = 0 ground plane.
 bool Placement(QPointF,std::array<float,3>&)const;
 // Left click on no handle / icon: picks the surface under the cursor; select(id, ctrl) gets the target (0 = empty space).
 std::function<void(std::uint64_t,bool)> select;ScenePicker& Picker(){return m_Picker;}
 // Surface under a viewport point (widget coordinates), as a click would pick it.
 std::optional<SurfaceHit> SurfaceAt(QPointF point)const{std::array<float,3> origin,direction;if(!Ray(point,origin,direction))return std::nullopt;return m_Picker.Cast(origin,direction);}
 bool RayAt(QPointF point,std::array<float,3>& origin,std::array<float,3>& direction)const{return Ray(point,origin,direction);}
 size_t SymbolCount()const{return m_Symbols.size();}
 void Update(const EngineStatus&,QWidget* viewport,bool enabled);void Cancel();
 QPointF RotationPoint(int axis,int quarter)const{return m_Rings[axis].value(quarter*16,m_Pivot);}
 QPointF RotationSample(int axis,int sample)const{return m_Rings[axis].value(sample,m_Pivot);}
 QPointF Handle(int axis)const{return m_Axis[axis];}QPointF Pivot()const{return m_Pivot;}
 bool Begin(int axis,QPointF point);void Drag(QPointF point);void Finish();
 bool Pointer(int type,QPointF point);bool Dragging()const{return m_Drag>=0;}
 int Pick(QPointF point)const;void Hover(QPointF point);int Hovered()const{return m_Hover;}
 QPointF ViewRingSample(int sample)const{return m_ViewRing.value(sample,m_Pivot);}
 bool RingSampleFront(int axis,int sample)const{return sample>=0&&size_t(sample)<m_RingFront[axis].size()&&m_RingFront[axis][sample];}
protected:
 void paintEvent(QPaintEvent*)override;void mousePressEvent(QMouseEvent*)override;void mouseMoveEvent(QMouseEvent*)override;void mouseReleaseEvent(QMouseEvent*)override;void wheelEvent(QWheelEvent*)override;void keyPressEvent(QKeyEvent*)override;bool event(QEvent*)override;bool eventFilter(QObject*,QEvent*)override;
 void dragEnterEvent(QDragEnterEvent*)override;void dropEvent(QDropEvent*)override;
private:
 QRect m_OverlayBounds;void HitRegion(const QRegion& region){m_OverlayBounds=region.boundingRect();if(!nativeComposite)setMask(region);}
 ViewportOverlay NativeOverlay(unsigned,unsigned);std::shared_ptr<const std::vector<std::uint8_t>> m_LabelPixels;double m_LabelScaleX=0,m_LabelScaleY=0;unsigned m_LabelWidth=0,m_LabelHeight=0;
 ViewportOverlay m_CachedOverlay;unsigned m_CachedWidth=0,m_CachedHeight=0;std::uint64_t m_BuildVersion=0,m_PixelVersion=~std::uint64_t(0),m_UpdateRevision=0,m_UpdateSelected=0;int m_UpdateMode=-1,m_UpdateDrag=-2;bool m_UpdateAxes=false;
 bool Project(const std::array<float,3>& world,QPointF&)const;void Rebuild();
 bool Ray(QPointF,std::array<float,3>& origin,std::array<float,3>& direction)const;void SurfaceClick(QPointF);
 bool PlaneHit(QPointF,std::array<float,3>&)const;
 std::array<float,3> m_WorldPivot{},m_MoveAxes[3]{},m_PlaneNormal{},m_PlaneOrigin{},m_HitStart{},m_StartWorld{},m_CenterLocal{};
 std::uint64_t m_CenterId=0;QPolygonF m_Planes[3];
 std::array<float,3> m_DisplayAxes[3]{},m_LocalAxes[3]{};std::uint64_t m_AxesId=0;
 struct Symbol {std::uint64_t id;QColor color;QPainterPath path;};std::vector<Symbol> m_Symbols;void Symbols(QRegion&);bool m_HandleValid=false;std::array<float,16> m_OriginalWorld{};QPointF m_RotationPivot;bool m_RotationRay=false;
 std::map<std::string,std::optional<AssetBounds>> m_ModelBounds;std::uint64_t m_BoundsAssets=0;bool m_UpdateColliders=false;
 int m_Hover=-1,m_DragCode=-1;std::vector<bool> m_RingFront[3];QPolygonF m_ViewRing;std::array<float,3> m_RotationAxis{};QPointF m_RotationTangent;double m_RotationScale=100;
 bool Hot(int code)const{return m_Drag>=0?m_DragCode==code:m_Hover==code;}
 ProjectDocument& m_Project;QWidget* m_Owner;EngineStatus m_Status;QPointF m_Pivot,m_Axis[3],m_Start;QPolygonF m_Rings[3];float m_Length=1;int m_Drag=-1,m_Operation=0;std::uint64_t m_Id=0;AuthoringObject m_Before;bool m_WasDirty=false;QPointF m_Direction;double m_RotationStart=0;bool m_Valid=false;
 ScenePicker m_Picker;
};
}
