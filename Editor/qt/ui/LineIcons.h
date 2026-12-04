#pragma once
#include <QIcon>
#include <QString>
#include <QStringList>
namespace e999 {
/* Editor icons in a macOS-like style: rounded line glyphs (no image files) painted in one accent colour per kind:
   run green, stop red, save / code blue, scripts purple, lights yellow / orange, camera cyan, audio mint,
   groups and prefabs indigo. Unknown names give an empty icon. Painted once per name and cached. */
QIcon LineIcon(const QString& name);
// Names LineIcon knows (for tests and the icon preview).
QStringList LineIconNames();
}
