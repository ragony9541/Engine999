#pragma once
#include "Engine/core/EngineControls.h"
#include "Engine/authoring/ProjectDocument.h"
#include <QDockWidget>
#include <functional>
#include <memory>
#include <deque>
class QTreeWidget;class QLabel;class QCheckBox;
class QJsonObject;
namespace e999 {
class PerformanceDock:public QDockWidget {
public:
 PerformanceDock(QWidget* parent);
 void Sample(const EngineStatus&,bool playing,EngineControls&);
private:
 struct SampleRow {double frame=0,gpu=0,presented=0;std::array<double,12> passes{};};
 std::deque<SampleRow> m_Samples;std::array<double,12> m_Baseline{};bool m_HasBaseline=false,m_Mode=false;
 unsigned m_Width=0,m_Height=0;RendererMode m_Renderer=RendererMode::Raster;QString m_Memory,m_Physics;
 QTreeWidget* m_Tree=nullptr;QLabel* m_Summary=nullptr;QCheckBox* m_Record=nullptr;QWidget* m_Graph=nullptr;bool m_OwnProfiling=false;
 std::uint64_t m_Frame=0,m_LastPresented=0,m_RefreshTime=0;unsigned m_Warmup=0;
 void Refresh();
};
QDockWidget* CreateAnimationDock(QWidget* parent,ProjectDocument& project,
 std::function<bool()> locked,std::function<void(const std::filesystem::path&,const SkeletalRequest&)> preview,
 std::function<void()> changed,std::function<void(const QString&)> report);
QString MotionBehaviour(const std::string& clip,float duration,const QJsonObject& settings);
}
