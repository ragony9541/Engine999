#pragma once
#include <QDialog>
#include <QJsonObject>
#include <filesystem>
#include <functional>
class QListWidget;class QFormLayout;class QWidget;class QLabel;
namespace e999 {
// Editor for Assets/FX/*.e999fx effects (JSON version 1): particles (preset or custom system), flash light, camera
// shake, NVIDIA Flow fire burst and sound. The game plays them with fx.play('Assets/FX/<name>.e999fx', position: p)
// (Assets/Studio/GameServices.rb StudioFx). Preview runs the project and repeats the effect in front of the view.
class VfxEditor:public QDialog {
public:
 VfxEditor(const std::filesystem::path& file,QWidget* parent);
 std::function<void(const QString& reference)> preview;
 bool Save();
 bool Dirty()const{return m_Dirty;}
 QJsonObject& Data(){return m_Data;}
 // Replaces the effect with a built-in preset (same values as StudioFx::PRESETS).
 void ApplyPreset(const QString& name);
 static QStringList Presets();
 static QJsonObject Preset(const QString& name);
 // Sections in the list: "general", "particles:<n>", "flash", "shake", "fire", "sound".
 void Show(const QString& section);
 void AddParticles();
 void Changed();
protected:
 void done(int result)override;
private:
 void Sections();
 std::filesystem::path m_File;QJsonObject m_Data;QString m_Section="general";bool m_Dirty=false;
 QListWidget* m_List=nullptr;QWidget* m_Fields=nullptr;QFormLayout* m_Form=nullptr;QLabel* m_Status=nullptr;
};
}
