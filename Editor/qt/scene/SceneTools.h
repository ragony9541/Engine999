#pragma once
#include "Engine/authoring/ProjectDocument.h"
#include "Editor/qt/assets/BuiltInAssets.h"
#include <QObject>
#include <QStringList>
#include <QHash>
#include <QMap>
#include <vector>
#include <QIcon>
#include <utility>
#include <functional>
#include <optional>
class QWidget;class QPoint;class QTreeWidget;class QLineEdit;class QDoubleSpinBox;class QComboBox;class QCheckBox;class QSpinBox;class QLabel;class QPushButton;class QAction;
namespace e999 {
// `param :speed, 5.0, 0..20` lines of an object script (Worker.rb StudioBehaviour#param): the Inspector shows one row each.
struct ScriptParam{enum Kind{Integer,Float,Bool,Text} kind=Float;QString name,defaultValue;bool ranged=false;double min=0,max=0;};
std::vector<ScriptParam> ParseScriptParams(const QString& source);
// AuthoringObject::scriptParams ("name=value" lines) <-> map.
QMap<QString,QString> ScriptParamValues(const std::string& text);std::string ScriptParamText(const QMap<QString,QString>& values);
class SceneTools:public QObject {
public:
 SceneTools(ProjectDocument&,QWidget* hierarchy,QWidget* inspector,QWidget* assets);
 std::function<void(const QString&)> error;std::function<void(bool)> changed;std::function<void(const std::string&)> preview;std::function<void()> focus;
 std::function<void(std::uint64_t)> cameraView;std::function<AuthoringObject()> captureView;
 // Inspector script row: New... (template dialog in the app) and Open (VS Code).
 std::function<void()> newScript;std::function<void(const QString&)> openScript;
 // Cutscene timeline (.e999seq) and effect (.e999fx) editors, opened by the app with its viewport hooks.
 std::function<void(const QString&)> openSequence,openEffect;
 // Called after the asset list is rebuilt (the Assets window mirrors it). ShowAssetMenu: the asset right-click menu at a screen point.
 std::function<void()> assetsChanged;void ShowAssetMenu(const QPoint& global);
 // Attaches Scripts/<file> to the selection (every selected object), one undo step.
 void AttachScript(const QString& file);
 // World point a little in front of the editor view (new lights / primitives appear there); empty before the first frame.
 std::function<std::optional<std::array<float,3>>()> spawnPoint;
 void SavePrefab();void UpdatePrefab();void ApplyPrefab();void UnlinkPrefab();
 void Node(unsigned);void CaptureCamera();
 // Places a built-in pack item (Assets/Studio/Library): at a viewport drop point, or in front of the view.
 void AddBuiltIn(const BuiltInAsset&,const std::array<float,3>* position=nullptr);
 // Copies Assets/Studio/Behaviours/<file> into Scripts/ (never over an existing file) and attaches it to the selection.
 void AttachBehaviour(const QString& file);
 // Script values: rebuilt when the selection, its stored values or the script file (VS Code save) change.
 void RefreshScriptParams(){ScriptParams(false);}
 // Sets (or with reset, clears) one value on the selection and every selected object using the same script.
 void SetParam(const ScriptParam&,const QString& value,bool reset=false);
 void Group();void Ungroup();
 /* 1.4: the panels carry no command buttons. Scene commands (add light / camera / decal / audio, group, prefab,
    camera view) are actions the app puts in the Scene menu with shortcuts and the object list's right-click menu;
    asset commands sit in the asset list's right-click menu. Ready-made objects (cameras, lights, shapes) come from
    the built-in pack: the Assets browser's Built-in folder and the object list's right-click menu. */
 std::vector<QAction*> sceneActions,assetActions,cameraActions;
 // 2D (V4): Add sprite, Add tilemap, the 2D scene switch and its background colour (the app puts them in the Scene menu).
 std::vector<QAction*> actions2D;
 // Tile painting: the tile index the viewport paints into the selected tilemap (-1 erases), or -2 when off.
 std::function<void(int)> tilePaint;
 // App commands (duplicate, delete, focus, copy / paste) shown in the object list's right-click menu.
 std::vector<QAction*> objectMenuExtras;
 void Sync(bool playing,bool force=false,bool previewing=false);void RefreshAssets();void ImportFiles(const QStringList&);void EditScene();void Add(unsigned);void Duplicate();void Remove();void Undo();void Redo();void Place();void PlaceAt(const QString&,const std::array<float,3>&,bool rest=false);void Apply(bool live=false);
private:
 QIcon AssetIcon(const QString& absolute,const QString& relative);QHash<QString,std::pair<qint64,QIcon>> m_Icons;
 static void CopyChanged(const AuthoringObject& before,const AuthoringObject& after,AuthoringObject& target);
 // Hierarchy search (Ctrl+F): hides objects whose name, type and script miss the text; ancestors of a match stay visible.
 void FilterObjects();QLineEdit* m_Search=nullptr;
 void ScriptParams(bool force);QWidget* m_ParamsBox=nullptr;QWidget* m_ParamsPanel=nullptr;QString m_ParamsKey="\x01";QString ParamsKey(const AuthoringObject&)const;
 void Guard(const std::function<void()>&);void Selected();void Commit();void AssetSelected();void Assign(int);void Rename();void Delete();void CreateTerrain();void CreateGraph();void OpenGraph(const QString&);void CreateBody();void OpenBody(const QString&);
 void CreateDocument(const QString& title,const QString& base,const QString& folder,const QString& extension,const QByteArray& content,const std::function<void(const QString&)>& open);
 ProjectDocument& m_Project;QWidget* m_HierarchyHost;QWidget* m_InspectorHost;QWidget* m_AssetsHost;
 QTreeWidget* m_Objects=nullptr;QTreeWidget* m_Assets=nullptr;QLineEdit* m_Filter=nullptr;QLineEdit* m_Name=nullptr;QLabel* m_Id=nullptr;QLabel* m_AssetInfo=nullptr;QLabel* m_Thumbnail=nullptr;QLabel* m_Mode=nullptr;
 QDoubleSpinBox* m_Position[3]{};QDoubleSpinBox* m_Rotation[3]{};QDoubleSpinBox* m_Scale[3]{};QDoubleSpinBox* m_Color[3]{};QDoubleSpinBox* m_Roughness=nullptr;QDoubleSpinBox* m_Metallic=nullptr;QDoubleSpinBox* m_Mass=nullptr;QDoubleSpinBox* m_Friction=nullptr;QDoubleSpinBox* m_Restitution=nullptr;QSpinBox* m_Layer=nullptr;QCheckBox* m_Trigger=nullptr;
 QAction* m_DefaultLights=nullptr;QCheckBox* m_Enabled=nullptr;QCheckBox* m_Shadow=nullptr;QCheckBox* m_Primary=nullptr;QDoubleSpinBox* m_Intensity=nullptr;QDoubleSpinBox* m_Range=nullptr;QDoubleSpinBox* m_Inner=nullptr;QDoubleSpinBox* m_Outer=nullptr;QDoubleSpinBox* m_Fov=nullptr;
 QComboBox* m_Parent=nullptr;QComboBox* m_Body=nullptr;QComboBox* m_Script=nullptr;QComboBox* m_Model=nullptr;QComboBox* m_Maps[5]{};QDoubleSpinBox* m_HeightScale=nullptr;QComboBox* m_Graph=nullptr;QPushButton* m_EditGraph=nullptr;QCheckBox* m_Override=nullptr;
 QDoubleSpinBox* m_Emissive[3]{};QDoubleSpinBox* m_NormalStrength=nullptr;QDoubleSpinBox* m_AlphaCutoff=nullptr;QDoubleSpinBox* m_UvScale[2]{};QComboBox* m_AlphaMode=nullptr;QCheckBox* m_DoubleSided=nullptr;QCheckBox* m_MeshShadow=nullptr;
 /* Inspector Behaviour row: presets from Assets/Studio/Behaviours (header "# Behaviour: Title | camera/model/light | text").
    Picking one copies the script into the project (never over an existing file) and attaches it; the first item detaches. */
 QComboBox* m_Behaviour=nullptr;void FillBehaviour(const AuthoringObject&);void PickBehaviour(int index);
 QComboBox* m_SpriteImage=nullptr;QComboBox* m_Tilemap=nullptr;QPushButton* m_NewTilemap=nullptr;QPushButton* m_FitImage=nullptr;QDoubleSpinBox* m_SpriteAlpha=nullptr;QDoubleSpinBox* m_Pivot[2]{};QDoubleSpinBox* m_AnimFps=nullptr;QDoubleSpinBox* m_OrthoSize=nullptr;
 QSpinBox* m_Columns=nullptr;QSpinBox* m_Rows=nullptr;QSpinBox* m_Frame=nullptr;QSpinBox* m_AnimFirst=nullptr;QSpinBox* m_AnimCount=nullptr;QSpinBox* m_SortLayer=nullptr;QSpinBox* m_SortOrder=nullptr;QSpinBox* m_PaintTile=nullptr;
 QCheckBox* m_FlipX=nullptr;QCheckBox* m_FlipY=nullptr;QCheckBox* m_PixelArt=nullptr;QCheckBox* m_AnimLoop=nullptr;QCheckBox* m_Paint=nullptr;QWidget* m_SheetRow=nullptr;QWidget* m_AnimRow=nullptr;QWidget* m_PivotRow=nullptr;QWidget* m_FlipRow=nullptr;QWidget* m_SortRow=nullptr;QWidget* m_PaintRow=nullptr;QAction* m_Scene2D=nullptr;
 QDoubleSpinBox* m_Parallax[2]{};QDoubleSpinBox* m_Slice[4]{};QDoubleSpinBox* m_SliceUnits=nullptr;QWidget* m_ParallaxRow=nullptr;QWidget* m_SliceRow=nullptr;QCheckBox* m_Lit2D=nullptr;QCheckBox* m_Shadow2D=nullptr;QWidget* m_LightingRow=nullptr;
 void FitImage();void NewTilemap();
 QComboBox* m_AudioClip=nullptr;QDoubleSpinBox* m_AudioVolume=nullptr;QCheckBox* m_AudioLoop=nullptr;QCheckBox* m_AudioSpatial=nullptr;QCheckBox* m_AudioAutoplay=nullptr;QComboBox* m_AudioBus=nullptr;
 bool m_LivePending=false;bool m_Loading=false,m_Playing=false,m_Previewing=false;std::uint64_t m_InspectorRefresh=0,m_Revision=0,m_Structure=0,m_AssetsRevision=0,m_Selected=~std::uint64_t(0);std::filesystem::path m_Root;QString m_SelectedAsset;
};
}
