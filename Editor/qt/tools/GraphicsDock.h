#pragma once
#include "Engine/core/EngineControls.h"
#include "Engine/authoring/ProjectDocument.h"
#include <QDockWidget>
#include <functional>
namespace e999 {
// Graphics panel beside the viewport: every change applies to the preview / running game at once.
// Quality presets (graphics.preset) and "Save" write Scripts/Engine.rb (Run hot-reloads it);
// light baking for the high preset; final-quality editor preview.
QDockWidget* CreateGraphicsDock(QWidget*,ProjectDocument&,EngineControls&,std::function<void(const QString&)> report,std::function<void()> savePending,
 std::function<void(const std::filesystem::path&,const QByteArray&,const QByteArray&)> writeFile,std::function<void()> engineScriptChanged);
void UpdateGraphicsDock(QDockWidget*,const EngineStatus&,const EngineControls&);
// Writes `graphics.preset = :name` (and optional graphics.<scope>.key = value overrides) into
// configure_graphics; returns the new source. Exposed for tests.
// Per-line scripts (no active preset line) get the preset's values written into each option line.
QString WritePreset(QString source,const QString& preset);
// Preset table mirrored from Worker.rb (one "name scope key=value..." row per preset and scope).
const char* GraphicsPresets();
// Finds configure_graphics in Engine.rb source ([start, end) = its body); adds an empty one when there is none;
// throws a message with the line number when it is there but not editable.
void ConfigureGraphicsBody(QString& source,int& start,int& end,QString& indent);
QString WriteGraphicsLines(QString source,const QString& scope,const QList<QPair<QString,QString>>& values);
}
