#pragma once
#include <QDialog>
#include <QJsonObject>
#include <array>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
class QLabel;class QDoubleSpinBox;class QCheckBox;class QFormLayout;class QWidget;class QTimer;class QPushButton;
namespace e999 {
class SequenceTimeline;
// Timeline editor for Assets/Cutscenes/*.e999seq (JSON version 1). The game reads the same file with
// sequencer.play('<name>') (Assets/Studio/GameServices.rb StudioSequencer#define_from).
// Rows: camera shots (ranges), one row per keyed object, then clips, skeletal clips, sounds, subtitles, fades,
// signals (on_cue), effects (fx.play) and camera shakes. Click the ruler to scrub (the viewport camera and keyed
// objects follow), drag items to move them in time, edit the selected item on the right.
class SequenceEditor:public QDialog {
public:
 SequenceEditor(const std::filesystem::path& file,QWidget* parent);
 ~SequenceEditor()override;
 // App hooks. viewPose: editor eye and a point 5 m ahead. previewCamera: put the viewport camera there.
 // object: position, rotation (rad), scale of a scene object. selectedObject: 0 = none.
 // previewObjects: temporary transforms by id while scrubbing; an empty map restores the scene.
 // play: Run the project and start this sequence.
 std::function<std::optional<std::array<float,6>>()> viewPose;
 std::function<void(const std::array<float,3>&,const std::array<float,3>&)> previewCamera;
 std::function<std::optional<std::array<float,9>>(std::uint64_t)> object;
 std::function<std::uint64_t()> selectedObject;
 std::function<QString(std::uint64_t)> objectName;
 std::function<void(const std::map<std::uint64_t,std::array<float,9>>&)> previewObjects;
 std::function<void(const QString&)> play;
 bool Save();
 bool Dirty()const{return m_Dirty;}
 QJsonObject& Data(){return m_Data;}
 // Selection: section ("shots", "keys", "signals", ...), entry index, key index inside a "keys" entry (-1 otherwise).
 struct Selection{QString section;int entry=-1,key=-1;bool operator==(const Selection& o)const{return section==o.section&&entry==o.entry&&key==o.key;}};
 void Select(const Selection&);
 const Selection& Selected()const{return m_Selected;}
 void SetTime(double seconds,bool preview=true);
 double Time()const{return m_Time;}
 double Duration()const;
 // Item at the selection as a JSON object (key object for "keys").
 QJsonObject Item(const Selection&)const;
 void SetItem(const Selection&,const QJsonObject&);
 // Camera pose of the sequence at time t (eye, target), as the game computes it; nullopt outside every shot.
 std::optional<std::pair<std::array<float,3>,std::array<float,3>>> CameraAt(double t)const;
 // Keyed object transforms at time t (channels without keys keep the object's own value).
 std::map<std::uint64_t,std::array<float,9>> ObjectsAt(double t)const;
 void Add(const QString& kind);
 void RemoveSelected();
 void Changed();
 static QJsonObject Starter(double duration);
protected:
 void done(int result)override;
private:
 void Panel();void Preview();void Header();
 std::filesystem::path m_File;QJsonObject m_Data;Selection m_Selected;double m_Time=0;bool m_Dirty=false,m_Previewed=false;
 SequenceTimeline* m_Timeline=nullptr;QWidget* m_Fields=nullptr;QFormLayout* m_Form=nullptr;QLabel* m_Status=nullptr;QLabel* m_Clock=nullptr;
 QDoubleSpinBox* m_Duration=nullptr;QCheckBox* m_Letterbox=nullptr;QCheckBox* m_Skippable=nullptr;QTimer* m_Player=nullptr;QPushButton* m_PlayButton=nullptr;
 friend class SequenceTimeline;
};
}
