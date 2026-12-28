#pragma once
#include "AuthoringSession.h"
#include "Engine/world/Scene.h"
#include "Engine/assets/ModelLoader.h"
#include <chrono>
#include <functional>
#include <future>
#include <map>
#include <set>
namespace e999 {
class PhysicsWorld;class GraphicsDevice;class GraphicsContext;class Texture;class TextureStreamer;
/* Models and textures kept resident across engine sessions on one device (editor preview <-> Run <-> scene switches):
   the editor owns one and hands it to every Application, so a huge level loads once and stays in memory. Models are
   reused while their file is unchanged; a changed model (reimport) also drops the textures. Another device or asset
   root starts over. */
struct AuthoredResidentAssets {const GraphicsDevice* device=nullptr;std::filesystem::path root;std::shared_ptr<TextureStreamer> streamer;
 std::map<std::filesystem::path,std::pair<std::filesystem::file_time_type,Scene>> models;};
class AuthoredScene {
public:
 void SetResident(std::shared_ptr<AuthoredResidentAssets> resident){m_Resident=std::move(resident);}
 void AdvanceAnimations(AuthoringSession&,double dt,PhysicsWorld* physics=nullptr);
 // Also uploads streamed textures that finished decoding (TextureStreamer) within the
 // per-call budget; returns true when the scene changed, including texture arrivals.
 bool Update(const GraphicsDevice&,GraphicsContext&,const AuthoringSession&,std::shared_ptr<const Mesh> cube,std::shared_ptr<const Mesh> sphere);
 // True when the last Update rebuilt the scene or textures arrived (renderers must re-register meshes and
 // textures); false when it only moved nodes or changed material values and lights, which RT refits per frame.
 bool LastUpdateRebuilt()const{return m_LastRebuilt;}
 // Streaming is on by default: materials render untextured until their texture arrives.
 // Alpha-tested albedo is always loaded synchronously (OMM baking reads it).
 void SetTextureStreaming(bool enabled){m_Streaming=enabled;}
 void SetStreamingBudget(double milliseconds){m_StreamBudget=milliseconds;}
 // Textures that arrived with fewer mips because video memory was near its budget.
 std::size_t TexturesReduced()const;
 // Waits for every queued texture and applies it (loading screens, tests). True if any arrived.
 bool FlushTextures(const GraphicsDevice&,GraphicsContext&,const std::function<void(std::size_t,std::size_t)>& progress={});
 std::size_t PendingTextures()const;
 std::size_t PendingModels()const{return m_ModelReads.size();}
 std::size_t ResidentTextures()const;
 const Scene& Get()const{return m_Scene;}
 // Replace only the live render material, never the project or resident model.
 bool SetCinemaTexture(std::uint64_t id,const std::shared_ptr<const Texture>& texture){
  bool found=false;
  for(size_t i=0;i<m_Bindings.size();++i)if(m_Bindings[i].id==id){
   m_Scene.ObjectAt(i).material.albedoTexture=texture;
   found=true;
  }
  return found;
 }
 std::uint64_t Pick(DirectX::FXMVECTOR origin,DirectX::FXMVECTOR direction)const;
 bool Bounds(std::uint64_t,DirectX::XMFLOAT3& center,float& radius)const;
 bool GizmoAxes(std::uint64_t,std::array<float,9>&)const;
private:
 void Lights(Scene&,const AuthoringSession&);
 // Decal nodes (primitive 7) become RT projected decals; their maps load synchronously.
 void Decals(Scene&,const AuthoringSession&,const GraphicsDevice&,GraphicsContext&);
 std::map<std::pair<std::filesystem::path,int>,std::shared_ptr<const Texture>> m_DecalTextures;
 // Material graphs (B-5) bake once per file version into textures for every slot they output.
 struct BakedGraph {std::filesystem::file_time_type time{};std::array<std::shared_ptr<const Texture>,7> textures;float emissive=1;};
 const BakedGraph& Graph(const GraphicsDevice&,GraphicsContext&,const std::filesystem::path&);
 static void ApplyGraph(Material&,const BakedGraph&);
 std::map<std::filesystem::path,BakedGraph> m_Graphs;
 TextureStreamer& Streamer();
 void KeepResident(const std::filesystem::path&,const Scene&);
 bool ApplyStreamed();
 // Current weight of the named morph target on binding i's character (script override, then the playing clip, then default).
 float MorphWeight(size_t binding,const std::string& name)const;
 struct Binding {std::uint64_t id;Transform local;Material material;bool castsShadow=true;unsigned part=0;};
 std::vector<AuthoringObject> m_Nodes;Scene m_Scene;std::vector<Binding> m_Bindings;
 std::map<std::filesystem::path,Scene> m_Models;
 // After the first build, models new to the scene (spawned or placed) are read and decoded on a
 // worker thread; their nodes render once the GPU meshes are built on the render thread.
 std::map<std::filesystem::path,std::shared_future<ModelSource>> m_ModelReads;std::set<std::uint64_t> m_PendingModelNodes;bool m_AsyncModels=false;
 bool ApplyModelReads(const GraphicsDevice&,GraphicsContext&,bool wait);
 std::shared_ptr<TextureStreamer> m_Streamer;std::shared_ptr<AuthoredResidentAssets> m_Resident;bool m_Streaming=true;double m_StreamBudget=4;
 // Particle clouds published by physics become RT objects; a changed set rebuilds the scene.
 std::map<unsigned,std::shared_ptr<const Mesh>> m_ParticleMeshes;std::string m_ParticleSignature;
 // Visible water surface (physics.water visible: true): one quad over the area at y 0, moved to the water height each update.
 std::shared_ptr<const Mesh> m_WaterMesh;std::string m_WaterMeshKey;int m_WaterObject=-1;bool m_Flashing=false;
 std::uint64_t m_Structure=0,m_Revision=0,m_Assets=0;bool m_LastRebuilt=false;bool m_TexturesWaiting=false;std::chrono::steady_clock::time_point m_TextureRebuild{};
 std::filesystem::path m_Root;
 // Characters advanced every N frames (AuthoringSession::RuntimeHint): frames skipped and time accumulated per pose.
 std::map<const SkeletonPose*,std::pair<unsigned,double>> m_AnimationSkip;
};
}
