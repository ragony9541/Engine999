#pragma once
#include "ProjectDocument.h"
#include "Engine/physics/Fracture.h"
#include <algorithm>
#include <fstream>
#include <sstream>
namespace e999 {
inline std::string ReadSceneFile(const std::filesystem::path& path){if(!std::filesystem::is_regular_file(path)||std::filesystem::file_size(path)>256ull*1024*1024)throw std::runtime_error("Scene/prefab is missing or exceeds 256MB.");std::ifstream input(path,std::ios::binary);std::ostringstream data;data<<input.rdbuf();if(!input)throw std::runtime_error("Cannot read scene/prefab.");return data.str();}
inline std::filesystem::path ScenePath(const std::filesystem::path& root,const std::string& name){auto path=std::filesystem::u8path(name);if(path.filename()!=path||path.extension()!=L".e999project")throw std::runtime_error("Scene name must be a project filename in the project folder.");return root/path;}
inline std::uint64_t SpawnPrefab(AuthoringSession& session,const std::string& reference,std::array<float,3> position){if(!ProjectDocument::AssetPath(reference)||std::filesystem::u8path(reference).extension()!=L".e999prefab")throw std::runtime_error("Invalid prefab path.");ProjectDocument document;document.root=session.assetRoot;document.file=document.root/"Runtime.e999project";document.session=session;document.Instantiate(reference,ReadSceneFile(document.root/std::filesystem::u8path(reference)),position);auto id=document.session.selected;session.objects=std::move(document.session.objects);session.Changed(true);return id;}
inline void DestroyObject(AuthoringSession& session,std::uint64_t id){for(auto& o:session.objects)session.nextId=std::max(session.nextId,o.id+1);ProjectDocument document;document.session=session;if(!document.Selected()){document.session.selected=id;}else document.session.selected=id;if(!document.Selected())throw std::runtime_error("Destroy targets a missing object.");document.Remove();session.objects=std::move(document.session.objects);session.physicsCommands.erase(std::remove_if(session.physicsCommands.begin(),session.physicsCommands.end(),[&](auto& command){return command.id&&std::none_of(session.objects.begin(),session.objects.end(),[&](auto& o){return o.id==command.id;});}),session.physicsCommands.end());for(auto it=session.skeletal.begin();it!=session.skeletal.end();)if(std::none_of(session.objects.begin(),session.objects.end(),[&](auto& o){return o.id==it->first;}))it=session.skeletal.erase(it);else ++it;for(auto it=session.colliders.begin();it!=session.colliders.end();)if(std::none_of(session.objects.begin(),session.objects.end(),[&](auto& o){return o.id==it->first;}))it=session.colliders.erase(it);else ++it;for(auto it=session.grounded.begin();it!=session.grounded.end();)if(std::none_of(session.objects.begin(),session.objects.end(),[&](auto& o){return o.id==it->first;}))it=session.grounded.erase(it);else ++it;session.Changed(true);}
// Runtime fracture of a model node: its pieces (cached beside the model as <stem>__fracture_<pieces>_<seed>_<i>.E999, reused
// next time) become dynamic convex bodies under a group at the node's place, taking its motion; the node is removed.
inline std::uint64_t FractureObject(AuthoringSession& session,std::uint64_t id,unsigned pieces,unsigned seed){
 auto node=std::find_if(session.objects.begin(),session.objects.end(),[&](auto& o){return o.id==id;});
 if(node==session.objects.end()||node->primitive!=2||node->model.empty()||!ProjectDocument::AssetPath(node->model))throw std::runtime_error("Fracture needs a model node.");
 const auto relative=std::filesystem::u8path(node->model);const auto folder=relative.parent_path();const auto stem=relative.stem().u8string();std::vector<std::string> files;
 auto name=[&](unsigned i){return folder/std::filesystem::u8path(stem+"__fracture_"+std::to_string(pieces)+"_"+std::to_string(seed)+"_"+std::to_string(i)+".E999");};
 for(unsigned i=0;std::filesystem::is_regular_file(session.assetRoot/name(i));++i)files.push_back(name(i).generic_u8string());
 if(files.empty()){const auto parts=FractureModel(E999File::Load(session.assetRoot/relative),pieces,seed);for(unsigned i=0;i<parts.size();++i){E999File::Save(session.assetRoot/name(i),parts[i]);files.push_back(name(i).generic_u8string());}}
 if(files.empty())throw std::runtime_error("Fracture produced no pieces.");
 for(auto& o:session.objects)session.nextId=std::max(session.nextId,o.id+1);
 AuthoringObject root;root.id=session.nextId++;root.parent=node->parent;root.primitive=3;root.name=node->name+" pieces";root.position=node->position;root.rotation=node->rotation;root.scale=node->scale;
 std::vector<AuthoringObject> created{root};const float mass=std::max(node->mass/float(files.size()),.05f);
 for(size_t i=0;i<files.size();++i){AuthoringObject piece;piece.id=session.nextId++;piece.parent=root.id;piece.primitive=2;piece.model=files[i];piece.name=node->name+" piece "+std::to_string(i+1);piece.body=BodyType::Dynamic;piece.mass=mass;piece.friction=node->friction;piece.restitution=node->restitution;BodyOptions options;options.shape=1;session.bodyOptions[piece.id]=options;created.push_back(piece);}
 session.inheritMotion[root.id]=id;DestroyObject(session,id);for(auto& o:created)session.objects.push_back(o);session.Changed(true);return root.id;
}
}