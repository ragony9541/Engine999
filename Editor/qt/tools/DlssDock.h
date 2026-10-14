#pragma once
#include "Engine/core/EngineControls.h"
#include "Engine/authoring/ProjectDocument.h"
#include <QDockWidget>
#include <functional>
namespace e999 {
QDockWidget* CreateDlssDock(QWidget*,ProjectDocument&,EngineControls&,std::function<bool()> playing,std::function<void(const QString&)> report,std::function<void()> savePending,std::function<void(const std::filesystem::path&,const QByteArray&,const QByteArray&)> writeFile);
void UpdateDlssDock(QDockWidget*,const EngineStatus&,const EngineControls&,bool playing);
}
