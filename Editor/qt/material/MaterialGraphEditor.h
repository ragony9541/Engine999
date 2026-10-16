#pragma once
#include "Engine/assets/MaterialGraph.h"
#include <QDialog>
#include <filesystem>
#include <functional>
class QGraphicsView;class QLabel;class QComboBox;class QFormLayout;class QWidget;class QSpinBox;
namespace e999 {
class MaterialGraphScene;
// Node editor for .e999matgraph files (B-5). Drag from a node's right port to another node's
// left port to link; right-click an input port to unlink. The panel edits the selected node's
// parameters and shows its preview. Save writes the file and calls saved() so the scene re-bakes.
class MaterialGraphEditor:public QDialog {
public:
 MaterialGraphEditor(const std::filesystem::path& file,const std::filesystem::path& projectRoot,QWidget* parent);
 std::function<void()> saved;
 const MaterialGraph& Graph()const{return m_Graph;}
 // Applies an edit to a copy, validates it and rebuilds the view; false (with the reason shown) if invalid.
 bool Edit(const std::function<void(MaterialGraph&)>& change);
 void Select(std::uint32_t node);
 bool Save();
 bool Dirty()const{return m_Dirty;}
protected:
 void done(int result)override;
private:
 void Rebuild();void Panel();
 std::filesystem::path m_File,m_Root;MaterialGraph m_Graph;std::uint32_t m_Selected=0;bool m_Dirty=false;
 MaterialGraphScene* m_Scene=nullptr;QGraphicsView* m_View=nullptr;QLabel* m_Status=nullptr;QLabel* m_Preview=nullptr;QLabel* m_Help=nullptr;QComboBox* m_Add=nullptr;QFormLayout* m_Form=nullptr;QWidget* m_Fields=nullptr;QSpinBox* m_Size=nullptr;
 friend class MaterialGraphScene;
};
}
