#pragma once
#include "Engine/authoring/AuthoringSession.h"
#include <cctype>
#include <filesystem>
namespace e999 {
class ProjectDocument {
public:
 AuthoringSession session;
 std::filesystem::path root,file;
 bool dirty=false;
 void Starter();void Gallery();
 void Save(const std::filesystem::path&);
 void Load(const std::filesystem::path&);
 std::string Serialize()const;void LoadText(const std::string&,const std::filesystem::path&);
 void Commit();void Undo();void Redo();
 // An asset file changed outside the scene (2D tile painting): one undo step that writes `before` back to the file
 // (project-relative reference) on Undo and `after` on Redo.
 void CommitFile(const std::string& file,std::string before,std::string after);
 AuthoringObject* Selected();
 AuthoringObject* Find(std::uint64_t id){for(auto& object:session.objects)if(object.id==id)return &object;return nullptr;}
 // position (world; new nodes have no parent): where the editor wants it, e.g. in front of the view. null = default spot.
 void Add(unsigned primitive,const std::array<float,3>* position=nullptr);void Remove();
 // Copies the selected subtree in place (same transform) and selects the copy.
 void Duplicate();
 // keepPlacement keeps the root's world position (copy / paste); prefabs store it at the origin.
 std::string PrefabData(std::uint64_t,bool keepPlacement=false)const;
 // Inserts a copied subtree (PrefabData with keepPlacement) at its original world placement and selects it.
 void Paste(const std::string& data);void Instantiate(const std::string&,const std::string&,std::array<float,3> position={0,0,0});void RefreshPrefab(std::uint64_t,const std::string&);
 // position / rotation (stored Euler radians) replace the default placement when given.
 // kind 4..10: lights, camera, decal, audio source, sprite (9), tilemap (10).
 void AddNode(unsigned kind,const std::array<float,3>* position=nullptr,const std::array<float,3>* rotation=nullptr);void SetPrimaryCamera(std::uint64_t);
 // 2D scene mode and its background colour (sRGB 0..1), undoable.
 void SetScene2D(bool enabled,const std::array<float,3>* background=nullptr);
 // 2D ambient light colour (sRGB 0..1, used when the 2D scene has lights), undoable.
 void SetAmbient2D(const std::array<float,3>& ambient);
 void AddGroup(const std::vector<std::uint64_t>&);void SetParent(std::uint64_t,std::uint64_t);void Ungroup();
 void Empty();void AddModel(const std::string& relativePath);
 static bool AssetPath(const std::string&);
 static bool AudioAsset(const std::string& reference){auto extension=std::filesystem::u8path(reference).extension().u8string();for(auto& c:extension)c=char(std::tolower(static_cast<unsigned char>(c)));return extension==".wav"||extension==".ogg"||extension==".mp3"||extension==".m4a"||extension==".wma";}
 // AuthoringObject::scriptParams: "name=value" lines, name a Ruby identifier (lowercase start), at most 16 KB.
 static bool ValidScriptParams(const std::string& text){if(text.size()>16384||text.find('\r')!=std::string::npos)return false;size_t start=0;while(start<text.size()){auto end=text.find('\n',start);if(end==std::string::npos)end=text.size();auto line=text.substr(start,end-start);auto equals=line.find('=');if(equals==std::string::npos||equals==0||!(std::islower(static_cast<unsigned char>(line[0]))||line[0]=='_'))return false;for(size_t i=0;i<equals;++i){auto c=static_cast<unsigned char>(line[i]);if(!std::isalnum(c)&&c!='_')return false;}start=end+1;}return true;}
 void ValidateAssets()const;
 bool UsesAsset(const std::string&)const;void RemapAsset(const std::string&,const std::string&);
private:
 struct Snapshot {std::vector<AuthoringObject> objects;bool gallery=false;std::uint64_t selected=0;bool defaultLights=true;bool scene2D=false;std::array<float,3> background{.16f,.18f,.22f};std::array<float,3> ambient2D{.4f,.4f,.45f};std::string file,before,after;};
 void WriteAsset(const std::string& file,const std::string& text)const;
 std::vector<Snapshot> m_Undo,m_Redo;
 Snapshot m_Saved;
};
}

