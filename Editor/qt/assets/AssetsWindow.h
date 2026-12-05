#pragma once
#include "Engine/authoring/ProjectDocument.h"
#include <QHash>
#include <QIcon>
#include <QSet>
#include <QWidget>
#include <utility>
class QTreeWidget;class QTreeWidgetItem;class QListWidget;class QListWidgetItem;class QTabWidget;class QLineEdit;class QSlider;class QLabel;
namespace e999 {
class SceneTools;
/* 1.4: the separate Assets window (a second top-level window beside the viewport window).
   Browse: folder tree | thumbnail grid | refine pane. The refine pane is the SceneTools asset panel (large preview,
   info, animation clips, camera tools) with its flat list hidden: that list stays the selection model, so the
   right-click menu, double-click and every asset action behave as before. Drag grid items onto the viewport to place them.
   Import: drop zone and import / reimport / link source. Materials: material graphs and textures to assign to the selection. */
class AssetsWindow:public QWidget {
public:
 AssetsWindow(SceneTools& tools,ProjectDocument& project,QWidget* assetPanel,QWidget* parent);
 // Rebuilds folders and grids from the asset list (SceneTools::assetsChanged).
 void Rebuild();
 // Folder shown in the grid ("Assets", "Assets/Models", ...).
 void ShowFolder(const QString& folder);
 const QString& Folder()const{return m_Folder;}
 // Selects an asset (relative path) in the shared selection; false when it is not listed.
 bool Select(const QString& reference);
 QTabWidget* Tabs()const{return m_Tabs;}
 // Restores the saved place, or puts the window over the right part of the main window the first time.
 void Restore(const QRect& mainWindow);
 void Save()const;
protected:
 void closeEvent(QCloseEvent*)override;
private:
 void Folders();void Grid();void Materials();void Synced();
 QIcon Icon(const QString& reference);
 SceneTools& m_Tools;ProjectDocument& m_Project;QTreeWidget* m_Source=nullptr;QTabWidget* m_Tabs=nullptr;
 QTreeWidget* m_Folders=nullptr;QListWidget* m_Grid=nullptr;QListWidget* m_Graphs=nullptr;QListWidget* m_Textures=nullptr;QSlider* m_Size=nullptr;QLineEdit* m_Filter=nullptr;QLabel* m_Path=nullptr;
 QString m_Folder="Assets";QSet<QString> m_Expanded;QHash<QString,std::pair<qint64,QIcon>> m_Thumbnails;bool m_Syncing=false;
};
}
