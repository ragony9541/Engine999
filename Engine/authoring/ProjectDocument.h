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
 AuthoringObject* Selected();
 AuthoringObject* Find(std::uint64_t id){for(auto& object:session.objects)if(object.id==id)return &object;return nullptr;}
 void Add(unsigned primitive);void Remove();void Duplicate();
 std::string PrefabData(std::uint64_t)const;void Instantiate(const std::string&,const std::string&,std::array<float,3> position={0,0,0});void RefreshPrefab(std::uint64_t,const std::string&);
 void AddNode(unsigned);void SetPrimaryCamera(std::uint64_t);
 void AddGroup(const std::vector<std::uint64_t>&);void SetParent(std::uint64_t,std::uint64_t);void Ungroup();
 void Empty();void AddModel(const std::string& relativePath);
 static bool AssetPath(const std::string&);
 static bool AudioAsset(const std::string& reference){auto extension=std::filesystem::u8path(reference).extension().u8string();for(auto& c:extension)c=char(std::tolower(static_cast<unsigned char>(c)));return extension==".wav"||extension==".ogg"||extension==".mp3"||extension==".m4a"||extension==".wma";}
 void ValidateAssets()const;
 bool UsesAsset(const std::string&)const;void RemapAsset(const std::string&,const std::string&);
private:
 struct Snapshot {std::vector<AuthoringObject> objects;bool gallery=false;std::uint64_t selected=0;bool defaultLights=true;};
 std::vector<Snapshot> m_Undo,m_Redo;
 Snapshot m_Saved;
};
}

