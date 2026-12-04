#pragma once
// New projects: a project is always <location>/<name>/<name>.e999project. The dialog asks for the
// name and the parent folder (default Documents/Engine999 Projects) and creates the folder, so the
// user no longer has to prepare an empty folder; Save As of a temporary project uses the same dialog.
#include <QString>
#include <QWidget>
#include <filesystem>
#include <vector>
class QListWidget;
namespace e999 {
struct ProjectTemplate {QString id,name,description;};
const std::vector<ProjectTemplate>& ProjectTemplates();
// Shows the name / location (/ template) dialog. Returns false when cancelled. `file` is the
// project file to create; its folder does not exist yet or is empty.
bool ChooseProjectLocation(QWidget* parent,const QString& title,const QString& defaultName,std::filesystem::path& file,QString* templateId=nullptr,const QString& preselected={});
// Writes the template into `file`'s folder (scene, its scripts and assets, latest Scripts/Engine.rb).
void CreateProjectFromTemplate(const std::filesystem::path& bin,const std::filesystem::path& file,const QString& templateId);
// AI skill book (Assets/Studio/AiSkillBook: AGENTS.md, CLAUDE.md, .claude/skills, .github/copilot-instructions.md):
// copies the files the project does not have yet (existing files are never changed). Returns how many were added.
int AddAiSkillBook(const std::filesystem::path& bin,const std::filesystem::path& folder);
QString DefaultProjectLocation();
// <location>/<name>/<name>.e999project.
std::filesystem::path ProjectFileFor(const QString& name,const QString& location);
// Plain-word reason the name / location cannot be used, or empty when it can.
QString ProjectLocationProblem(const QString& name,const QString& location);
// defaultName, or defaultName2, 3… when that folder already holds files.
QString SuggestedProjectName(const QString& defaultName,const QString& location);
// Fills `list` with one card per template (name + description) and selects `preselected` (Starter by default).
void ShowTemplateCards(QListWidget* list,const QString& preselected={});
}
