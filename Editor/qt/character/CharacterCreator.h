#pragma once
#include "Engine/assets/BodyMesh.h"
#include "Engine/assets/HumanBody.h"
#include <QDialog>
#include <filesystem>
#include <functional>
#include <map>
class QLabel;class QListWidget;class QStackedWidget;class QTreeWidget;class QDoubleSpinBox;class QSlider;class QComboBox;class QPushButton;class QTimer;class QLineEdit;
namespace e999 {
class BodyPreview;class MeshPreview;
// Character creator for .e999body files: one page per category. Skeleton (anatomical bones, joint types, ranges of
// motion), Proportions / Torso / Arms / Legs / Hands & feet / Face (sliders inside the team's limits), Materials (skin,
// subsurface, colours), Parts (built-in hair and clothing per slot, file parts, custom base mesh) and Presets (built-in
// and project presets, blend, randomize). The preview shows the generated body in 3D (drag to turn) and the skeleton.
// "Export model" bakes everything into Assets/Characters/<name>.E999; "Export for Blender" writes Blender/<name>.glb.
class CharacterCreator:public QDialog {
public:
 CharacterCreator(const std::filesystem::path& file,const std::filesystem::path& projectRoot,QWidget* parent);
 std::function<void()> saved;
 const HumanBody& Body()const{return m_Body;}
 bool Set(const std::string& key,float value); // false (reason in the status line) when refused
 bool SetColor(const std::string& key,std::array<float,3> srgb);
 bool Apply(HumanBody next,const QString& what); // whole-body change (presets, parts); false when refused
 bool Save();
 std::filesystem::path ExportModel(); // empty when it failed
 std::filesystem::path ExportGlb();
 bool SavePreset(const QString& name);
 bool Dirty()const{return m_Dirty;}
 const CharacterBuild& Preview(); // builds the pending preview now
protected:
 void done(int result)override;
private:
 void Rebuild();void Sync();void ShowBone(int bone);void SchedulePreview();void BuildPreview();void RefreshPresets();
 QWidget* ParameterPage(const std::string& category);QWidget* SkeletonPage();QWidget* MaterialsPage();QWidget* PartsPage();QWidget* PresetsPage();
 float ExportCell()const;
 std::filesystem::path m_File,m_Root;HumanBody m_Body;BodySkeleton m_Skeleton;CharacterBuild m_Build;bool m_Dirty=false,m_Loading=false,m_PreviewPending=true;int m_Bone=-1;
 QListWidget* m_Categories=nullptr;QStackedWidget* m_Pages=nullptr;QTreeWidget* m_Bones=nullptr;QLabel* m_BoneInfo=nullptr;QLabel* m_Status=nullptr;BodyPreview* m_Skeleton2d=nullptr;MeshPreview* m_Mesh=nullptr;
 QComboBox* m_Detail=nullptr;QTimer* m_PreviewTimer=nullptr;QListWidget* m_Presets=nullptr;QListWidget* m_FileParts=nullptr;QLineEdit* m_Base=nullptr;QSlider* m_Blend=nullptr;HumanBody m_BlendFrom;
 std::map<std::string,std::pair<QSlider*,QDoubleSpinBox*>> m_Fields;std::map<std::string,QPushButton*> m_ColorButtons;std::map<std::string,std::pair<QComboBox*,QPushButton*>> m_Slots;
};
}
