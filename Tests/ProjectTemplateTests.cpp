// New-project templates: every template creates <folder>/<name>.e999project that loads, carries the
// latest Scripts/Engine.rb (and its own scripts / assets), and creation refuses a non-empty folder.
#include "Editor/qt/project/ProjectCreation.h"
#include "Engine/authoring/ProjectDocument.h"
#include <QCoreApplication>
#include <windows.h>
#include <fstream>
#include <iostream>
#include <stdexcept>
static void Check(bool ok,const std::string& text){if(!ok)throw std::runtime_error(text);}
int main(int argc,char** argv){QCoreApplication app(argc,argv);try{
 const auto bin=std::filesystem::path(QCoreApplication::applicationDirPath().toStdWString());
 const auto root=std::filesystem::temp_directory_path()/(L"E999ProjectTemplates-"+std::to_wstring(GetCurrentProcessId()));std::filesystem::remove_all(root);
 struct Cleanup{std::filesystem::path path;~Cleanup(){std::error_code e;std::filesystem::remove_all(path,e);}} cleanup{root};
 for(const auto& t:e999::ProjectTemplates()){
  const auto name=t.id.toStdWString();const auto file=root/(L"새 프로젝트 "+name)/(name+L".e999project");e999::CreateProjectFromTemplate(bin,file,t.id);
  e999::ProjectDocument document;document.Load(file);document.ValidateAssets();
  Check(std::filesystem::is_regular_file(file.parent_path()/"Scripts/Engine.rb"),"Template without Engine.rb: "+t.id.toStdString());
  for(auto book:{"AGENTS.md","CLAUDE.md",".claude/skills/engine999-scripting/SKILL.md",".github/copilot-instructions.md"})Check(std::filesystem::is_regular_file(file.parent_path()/book),"Template without the AI skill book: "+t.id.toStdString()+" "+book);
  for(const auto& object:document.session.objects)if(!object.script.empty())Check(std::filesystem::is_regular_file(file.parent_path()/"Scripts"/object.script),"Template script missing: "+t.id.toStdString()+" "+object.script);
  std::cout<<t.id.toStdString()<<": "<<document.session.objects.size()<<" objects\n";}
 // A folder holding other files is refused and left untouched.
 const auto busy=root/L"busy";std::filesystem::create_directories(busy);std::ofstream(busy/"keep.txt")<<"user";bool refused=false;
 try{e999::CreateProjectFromTemplate(bin,busy/L"busy.e999project","empty");}catch(const std::exception&){refused=true;}
 Check(refused&&!std::filesystem::exists(busy/L"busy.e999project"),"Created a project in a non-empty folder.");
 // Adding the skill book to an existing project keeps the owner's own AGENTS.md and only fills the missing files.
 std::ofstream(busy/"AGENTS.md")<<"mine";const int added=e999::AddAiSkillBook(bin,busy);
 {std::ifstream own(busy/"AGENTS.md");std::string text;std::getline(own,text);Check(text=="mine"&&added==3&&std::filesystem::is_regular_file(busy/"CLAUDE.md"),"AI skill book overwrote a file or missed one.");}
 Check(e999::AddAiSkillBook(bin,busy)==0,"AI skill book copied twice.");
 std::cout<<"Project templates: "<<e999::ProjectTemplates().size()<<" templates create loadable projects with scripts and assets; non-empty folder refused.\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
