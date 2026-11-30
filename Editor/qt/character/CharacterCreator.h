#pragma once
#include "Engine/assets/HumanBody.h"
#include <QDialog>
#include <filesystem>
#include <functional>
#include <map>
class QLabel;class QListWidget;class QStackedWidget;class QTreeWidget;class QDoubleSpinBox;class QSlider;
namespace e999 {
class BodyPreview;
// Character creator (stage 1) for .e999body files: one page per category (Skeleton, Proportions, Torso, Arms, Legs,
// Hands & feet; Face / Materials / Parts / Presets come with later stages). Values stay inside the ranges the team
// defined in BodyParameters(); the preview shows the anatomical skeleton from the front and the side. "Export model"
// writes the skeleton and a preview mannequin to Assets/Characters/<name>.E999 (3D preview / Place in the scene).
class CharacterCreator:public QDialog {
public:
 CharacterCreator(const std::filesystem::path& file,const std::filesystem::path& projectRoot,QWidget* parent);
 std::function<void()> saved;
 const HumanBody& Body()const{return m_Body;}
 bool Set(const std::string& key,float value); // false (reason in the status line) when refused
 bool Save();
 std::filesystem::path ExportModel(); // empty when it failed
 bool Dirty()const{return m_Dirty;}
protected:
 void done(int result)override;
private:
 void Rebuild();void Sync();void ShowBone(int bone);
 QWidget* ParameterPage(const std::string& category);QWidget* SkeletonPage();QWidget* PlannedPage(const QString& text);
 std::filesystem::path m_File,m_Root;HumanBody m_Body;BodySkeleton m_Skeleton;bool m_Dirty=false,m_Loading=false;int m_Bone=-1;
 QListWidget* m_Categories=nullptr;QStackedWidget* m_Pages=nullptr;QTreeWidget* m_Bones=nullptr;QLabel* m_BoneInfo=nullptr;QLabel* m_Status=nullptr;BodyPreview* m_Preview=nullptr;
 std::map<std::string,std::pair<QSlider*,QDoubleSpinBox*>> m_Fields;
};
}
