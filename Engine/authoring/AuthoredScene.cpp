#include "AuthoredScene.h"
#include <unordered_map>
#include <optional>
#include <set>
#include "Engine/physics/PhysicsWorld.h"
#include "ProjectDocument.h"
#include "Hierarchy.h"
#include "Engine/assets/ModelLoader.h"
#include "Engine/assets/MaterialGraph.h"
#include "Engine/renderer/D3D12/D3D12CommandContext.h"
#include "Engine/renderer/resources/Mesh.h"
#include "Engine/renderer/resources/Texture.h"
#include "Engine/renderer/resources/TextureStreamer.h"
#include "Engine/renderer/resources/ParticleMesh.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <set>
#include <stdexcept>
namespace e999 {
static bool RuntimeHidden(const AuthoringSession& s,std::uint64_t id){auto h=s.runtimeHints.find(id);return h!=s.runtimeHints.end()&&h->second.hidden;}
static unsigned AnimationInterval(const AuthoringSession& s,std::uint64_t id){auto h=s.runtimeHints.find(id);return h==s.runtimeHints.end()?1u:std::max(1u,h->second.animationInterval);}
void AuthoredScene::AdvanceAnimations(AuthoringSession& session,double dt,PhysicsWorld* physics){
 using namespace DirectX;
 // Ids with a skinned part, once (the check per request scanned every binding: requests x render objects).
 std::set<std::uint64_t> skinned;if(!session.skeletal.empty())for(size_t i=0;i<m_Bindings.size();++i)if(m_Scene.ObjectAt(i).skeleton)skinned.insert(m_Bindings[i].id);
 for(auto& entry:session.skeletal){if(m_PendingModelNodes.count(entry.first))continue; // model still loading
  const bool supported=skinned.count(entry.first)>0;auto& r=entry.second;if(!supported&&(!r.clip.empty()||!r.morphs.empty()||!r.ik.empty()||!r.rootMotion.empty()||r.ragdoll||!r.secondary.empty()))throw std::runtime_error("Character animation requires an imported skeletal model.");}
 std::vector<SkeletonPose*> seen;std::optional<hierarchy::WorldTable> worlds;if(!session.skeletal.empty())worlds.emplace(session.objects);
 for(size_t i=0;i<m_Bindings.size();++i){auto& object=m_Scene.ObjectAt(i);auto found=session.skeletal.find(m_Bindings[i].id);auto* request=found==session.skeletal.end()?nullptr:&found->second;
  if(request){auto& material=object.material;auto setting=request->materials.find(material.name);if(setting==request->materials.end())setting=request->materials.find("*");if(setting!=request->materials.end()){auto& value=setting->second;material.characterType=value.type;material.scatter=value.scatter;material.wetness=value.wetness;material.anisotropy=value.anisotropy;material.outline=value.outline;material.toonFace=value.face;material.sheerSkin={value.skin[0],value.skin[1],value.skin[2]};material.toonHair=value.hair;material.detail=value.detail;material.detailScale=value.detailScale;material.detailStrength=value.detailStrength;/* wet: darker albedo, glossier, from the imported values (never compounding) */if(value.wet>0||material.wet>0){const auto& dry=m_Bindings[i].material;const float darken=1-.5f*value.wet;material.baseColor={dry.baseColor.x*darken,dry.baseColor.y*darken,dry.baseColor.z*darken,dry.baseColor.w};material.roughness=dry.roughness+(std::min(dry.roughness,.08f)-dry.roughness)*value.wet;material.wet=value.wet;}/* scripted detail / wrinkle normal maps (slots 10 / 11), restored to the imported ones when cleared */{auto& dry=m_Bindings[i].material;auto layer=[&](unsigned slot,const std::string& path){if(path.empty()){if(!(material.textureRequests[slot]==dry.textureRequests[slot])){material.textureRequests[slot]=dry.textureRequests[slot];material.TextureSlot(slot)=dry.TextureSlot(slot);}return;}const TextureRequest map{session.assetRoot/std::filesystem::u8path(path),TextureColorSpace::Linear,0};if(!(material.textureRequests[slot]==map)){material.textureRequests[slot]=map;material.TextureSlot(slot)=nullptr;Streamer().Request(map);}};layer(10,value.detailMap);layer(11,value.wrinkleMap);if(!value.detailMap.empty()||!value.wrinkleMap.empty())Streamer().Apply(material);material.detailMapScale=value.detailMapScale;material.detailMapStrength=value.detailMapStrength;material.wrinkleWeight=value.wrinkleMap.empty()?0.f:value.wrinkle*(value.wrinkleMorph.empty()?1.f:MorphWeight(i,value.wrinkleMorph));}material.faceCenter.w=0;/* toon face shadow map: a threshold texture in the height slot (parallax off for that part) */{const auto& dry=m_Bindings[i].material;if(value.type==4&&value.face&&!value.faceSdf.empty()){const TextureRequest sdf{session.assetRoot/std::filesystem::u8path(value.faceSdf),TextureColorSpace::Linear,0};if(!(material.textureRequests[6]==sdf)){material.textureRequests[6]=sdf;material.heightTexture=nullptr;Streamer().Request(sdf);}Streamer().Apply(material);material.heightScale=0;material.toonFaceSdf=true;}else if(material.toonFaceSdf){material.textureRequests[6]=dry.textureRequests[6];material.heightTexture=dry.heightTexture;material.heightScale=dry.heightScale;material.toonFaceSdf=false;}}/* toon face: head bone frame for the moving shadow edge */if(value.type==4&&value.face&&object.skeleton){const auto& skeleton=*object.skeleton;int head=-1;for(size_t b=0;b<skeleton.asset->bones.size()&&head<0;++b){const auto& bone=skeleton.asset->bones[b].name;if(bone.size()>=4&&bone.compare(bone.size()-4,4,"Head")==0)head=int(b);}if(head>=0&&size_t(head)<skeleton.globals.size()){const auto frame=XMLoadFloat4x4(&skeleton.globals[head])*[&]{const auto local=m_Bindings[i].local.GetMatrix();return XMLoadFloat4x4(&local);}()*hierarchy::World(session.objects,m_Bindings[i].id);XMFLOAT3 centre,forward,up;XMStoreFloat3(&centre,XMVector3TransformCoord(XMVectorZero(),frame));XMStoreFloat3(&forward,XMVector3Normalize(XMVector3TransformNormal(XMVectorSet(0,0,-1,0),frame)));XMStoreFloat3(&up,XMVector3Normalize(XMVector3TransformNormal(XMVectorSet(0,1,0,0),frame)));const float scale=XMVectorGetX(XMVector3Length(XMVector3TransformNormal(XMVectorSet(1,0,0,0),frame)));material.faceCenter={centre.x,centre.y,centre.z,.075f*scale};material.faceForward=forward;material.faceUp=up;}}material.subsurfaceStrength=value.type==1?value.scatter:m_Bindings[i].material.subsurfaceStrength;if(value.type==1)material.subsurfaceColor={1,.45f,.3f};}}
  auto pose=object.skeleton;if(!pose||std::find(seen.begin(),seen.end(),pose.get())!=seen.end())continue;seen.push_back(pose.get());if(physics&&request&&pose->physicalActive&&!request->ragdoll&&dt>0&&!physics->PrepareRecovery(session,m_Bindings[i].id,*pose))request->ragdoll=true;/* runtime hint: advance every N frames with the accumulated time (far / hidden characters, native module) */double step=dt;if(const unsigned every=AnimationInterval(session,m_Bindings[i].id);every>1&&dt>0){auto& skip=m_AnimationSkip[pose.get()];skip.second+=dt;if(++skip.first<every)continue;step=skip.second;skip={0u,0.0};}pose->Update(request,step);if(!request)continue;for(auto& morph:request->morphs){bool exists=false;for(auto& mesh:pose->asset->meshes)for(auto& target:mesh.morphs)exists=exists||target.name==morph.first;if(!exists)throw std::runtime_error("Unknown expression morph: "+morph.first);}
  if(dt==0&&request->seek<0)continue;auto world=worlds->World(m_Bindings[i].id);auto inverse=XMMatrixInverse(nullptr,world);
  if(physics&&!request->ragdoll&&!request->rootMotion.empty()&&dt>0){auto& node=hierarchy::Find(session.objects,m_Bindings[i].id);if(node.body!=BodyType::Dynamic)throw std::runtime_error("Root motion requires a dynamic character body.");XMFLOAT3 velocity;XMStoreFloat3(&velocity,XMVector3TransformNormal(XMVectorSet(pose->rootDelta[0],0,pose->rootDelta[2],0),world)/float(dt));session.physicsCommands.push_back({PhysicsCommand::Kind::Move,node.id,{velocity.x,0,velocity.z}});}
  std::vector<LimbIK> constraints;float pelvis=0;bool feet=false;/* partial ragdoll (hit reactions): the rest of the body keeps its IK pose, and the struck limb is driven back toward it */if(!request->ragdoll||!request->ragdollBones.empty())for(auto& entry:request->ik){auto ik=entry.second;if(ik.weight<=0){pose->plantedFeet.erase(entry.first);continue;}if(ik.ground){if(!physics)continue;auto& matrix=pose->globals[pose->Bone(ik.tip)];XMFLOAT3 foot;XMStoreFloat3(&foot,XMVector3TransformCoord(XMVectorSet(matrix._41,matrix._42,matrix._43,1),world));std::array<float,3> target,normal;if(!physics->Ground({foot.x,foot.y+ik.reach,foot.z},ik.reach*2,m_Bindings[i].id,target,normal)){pose->plantedFeet.erase(entry.first);continue;}target[1]+=ik.sole;feet=true;pelvis=std::min(pelvis,std::clamp(target[1]-foot.y,-.2f,0.f));
    auto lock=pose->plantedFeet.find(entry.first);float gap=std::abs(foot.y-target[1]);if(!ik.plant||gap>.15f){pose->plantedFeet.erase(entry.first);}else if(lock!=pose->plantedFeet.end()){float x=foot.x-lock->second.x,z=foot.z-lock->second.z;if(x*x+z*z<.025f){target={lock->second.x,lock->second.y,lock->second.z};}else pose->plantedFeet.erase(entry.first);}else pose->plantedFeet[entry.first]={target[0],target[1],target[2]};XMFLOAT3 local;XMStoreFloat3(&local,XMVector3TransformCoord(XMVectorSet(target[0],target[1],target[2],1),inverse));ik.target={local.x,local.y,local.z};XMStoreFloat3(&local,XMVector3Normalize(XMVector3TransformNormal(XMVectorSet(normal[0],normal[1],normal[2],0),inverse)));ik.normal={local.x,local.y,local.z};}
   constraints.push_back(ik);
  }
  if(!request->ragdoll||!request->ragdollBones.empty()){pose->pelvisOffset+=std::clamp((feet?pelvis:0)-pose->pelvisOffset,-float(dt)*.8f,float(dt)*.8f);if(!constraints.empty()&&std::abs(pose->pelvisOffset)>.00001f){XMFLOAT3 offset;XMStoreFloat3(&offset,XMVector3TransformNormal(XMVectorSet(0,pose->pelvisOffset,0,0),inverse));pose->currentLocal[0][0]+=offset.x;pose->currentLocal[0][1]+=offset.y;pose->currentLocal[0][2]+=offset.z;pose->Rebuild();}for(auto& ik:constraints)pose->SolveIK(ik);}
  if(physics){XMFLOAT4X4 matrix;XMStoreFloat4x4(&matrix,world);physics->Character(m_Bindings[i].id,*pose,*request,matrix);}request->seek=-1;
 }
 // Skinned cloth targets: every model node with a cloth request hands its animated pose to physics (cloth parts drop
 // their own skeleton, another part of the same model keeps the shared pose).
 if(physics&&!session.clothRequests.empty()){std::set<std::uint64_t> sent;for(size_t i=0;i<m_Bindings.size();++i){const auto id=m_Bindings[i].id;auto& object=m_Scene.ObjectAt(i);if(!object.skeleton||sent.count(id)||!session.clothRequests.count(id))continue;sent.insert(id);physics->ClothPose(id,*object.skeleton);}}
}
// Authored material values: primitives always, models only with "Override imported material";
// otherwise the imported part material is restored (an override can be switched off again).
static void NodeMaterial(Material& material,const Material& imported,const AuthoringObject& node){
 if(node.primitive!=2||node.overrideMaterial){
  material.baseColor={node.color[0],node.color[1],node.color[2],1};material.roughness=node.roughness;material.metallic=node.metallic;
  material.emissiveColor={node.emissive[0],node.emissive[1],node.emissive[2]};material.normalStrength=node.normalStrength;
  material.alphaMasked=node.alphaMask;material.alphaBlend=node.alphaBlend;material.alphaCutoff=node.alphaCutoff;material.doubleSided=node.doubleSided;material.uvScale={node.uvScale[0],node.uvScale[1]};
 }else{
  material.baseColor=imported.baseColor;material.roughness=imported.roughness;material.metallic=imported.metallic;material.emissiveColor=imported.emissiveColor;material.normalStrength=imported.normalStrength;
  material.alphaMasked=imported.alphaMasked;material.alphaBlend=imported.alphaBlend;material.alphaCutoff=imported.alphaCutoff;material.doubleSided=imported.doubleSided;material.uvScale=imported.uvScale;
 }
}
void AuthoredScene::Lights(Scene& scene,const AuthoringSession& document){std::vector<Light> lights;if(document.defaultLights){Light key;key.position={-3,6,-4};key.intensity=35;key.range=25;key.color={1,.92f,.8f};lights.push_back(key);key.position={4,4,2};key.intensity=22;key.color={.65f,.8f,1};lights.push_back(key);}hierarchy::WorldTable worlds(document.objects);for(auto& node:document.objects)if(node.primitive==4||node.primitive==5){Light light;auto world=worlds.World(node.id);DirectX::XMFLOAT4X4 matrix;DirectX::XMStoreFloat4x4(&matrix,world);light.position={matrix._41,matrix._42,matrix._43};DirectX::XMStoreFloat3(&light.direction,DirectX::XMVector3Normalize(DirectX::XMVector3TransformNormal(DirectX::XMVectorSet(0,0,1,0),world)));light.type=node.primitive==5?LightType::Spot:LightType::Point;light.color={node.color[0],node.color[1],node.color[2]};light.intensity=node.lightIntensity;light.range=node.lightRange;light.innerAngle=node.innerAngle;light.outerAngle=node.outerAngle;light.enabled=node.enabled;light.castsShadow=node.castsShadow;lights.push_back(light);}
 {const float now=document.effects->time;for(auto& f:document.flashes){const float age=now-f.start;if(age<0||age>f.duration)continue;const float k=1-age/f.duration;Light light;light.position={f.position[0],f.position[1],f.position[2]};light.type=LightType::Point;light.color={f.color[0],f.color[1],f.color[2]};light.intensity=f.intensity*k*k;light.range=f.range;light.castsShadow=false;lights.push_back(light);}}
 if(lights.size()>Scene::MaxLights)throw std::runtime_error("Scene light limit is 16384.");scene.ClearLights();for(auto& light:lights)scene.AddLight(light);}
void AuthoredScene::Decals(Scene& scene,const AuthoringSession& document,const D3D12Device& device,D3D12CommandContext& context){
 auto map=[&](const std::string& reference,bool linear)->std::shared_ptr<const Texture>{if(reference.empty())return {};if(!ProjectDocument::AssetPath(reference))throw std::runtime_error("Invalid decal texture reference.");auto path=document.assetRoot/std::filesystem::u8path(reference);auto& slot=m_DecalTextures[{path,linear?1:0}];
  if(!slot){const TextureRequest request{path,linear?TextureColorSpace::Linear:TextureColorSpace::SRGB,0};slot=m_Streaming?Streamer().Load(device,context,request):Texture::LoadFromFile(device,context,path,request.colorSpace);}return slot;};
 std::vector<ProjectedDecal> decals;hierarchy::WorldTable worlds(document.objects);
 for(auto& node:document.objects){if(node.primitive!=7||!node.enabled)continue;if(decals.size()>=Scene::MaxProjectedDecals)throw std::runtime_error("Scene projected decal limit is 64.");ProjectedDecal decal;DirectX::XMStoreFloat4x4(&decal.world,worlds.World(node.id));
  decal.color={node.color[0],node.color[1],node.color[2],1};decal.roughness=node.roughness;decal.metallic=node.metallic;decal.albedoTexture=map(node.albedo,false);decal.normalTexture=map(node.normal,true);decals.push_back(std::move(decal));}
 scene.SetProjectedDecals(std::move(decals));
}
bool AuthoredScene::Update(const D3D12Device& device,D3D12CommandContext& context,const AuthoringSession& document,std::shared_ptr<const Mesh> cube,std::shared_ptr<const Mesh> sphere){
 const bool arrived=m_Streamer&&m_Streamer->Pump(device,context,m_StreamBudget)&&ApplyStreamed();
 /* Texture arrivals make the RT renderer re-register the whole scene (a full Prepare that waits for the GPU). On a huge level
    textures arrive nearly every frame for many seconds, which held the editor near 2 fps while loading: arrivals are applied
    to materials at once but reported as a rebuild at most once a second, and once more when streaming finishes. */
 m_TexturesWaiting|=arrived;const auto now=std::chrono::steady_clock::now();
 const bool texturesRebuilt=m_TexturesWaiting&&(!m_Streamer||m_Streamer->Pending()==0||now-m_TextureRebuild>=std::chrono::seconds(1));
 if(texturesRebuilt){m_TexturesWaiting=false;m_TextureRebuild=now;}m_LastRebuilt=texturesRebuilt;bool changed=arrived||texturesRebuilt;
 ApplyModelReads(device,context,false);
 {std::string signature;for(auto& pair:document.particles)signature+=pair.first+'\t'+std::to_string(pair.second->settings.capacity)+'\t'+std::to_string(reinterpret_cast<std::uintptr_t>(pair.second.get()))+'\n';{const auto& w=document.water;if(w.enabled&&w.visible){signature+="water";for(float v:w.area)signature+=' '+std::to_string(v);for(float v:w.color)signature+=' '+std::to_string(v);signature+=' '+std::to_string(w.clarity)+' '+std::to_string(w.waves);}}
  if(signature!=m_ParticleSignature){m_ParticleSignature=signature;m_Structure=0;}}
 if(m_Scene.GetSurfaceEffects()!=document.effects.get())m_Scene.SetSurfaceEffects(document.effects); // the session may be replaced (Run, scene.load)
 if(m_WaterObject>=0&&size_t(m_WaterObject)<m_Scene.GetObjects().size()){auto& water=m_Scene.ObjectAt(size_t(m_WaterObject));if(water.transform.worldOverride._42!=document.water.height){water.transform.worldOverride._42=water.transform.position.y=document.water.height;changed=true;}}
 {const float now=document.effects->time;const bool flashing=std::any_of(document.flashes.begin(),document.flashes.end(),[now](auto& f){return now-f.start<=f.duration;});
  if((flashing||m_Flashing)&&m_Structure==document.structure){Lights(m_Scene,document);changed=true;}m_Flashing=flashing;} // fx flash lights fade every frame
 if(m_Revision==document.revision&&m_Structure==document.structure&&m_Root==document.assetRoot)return changed;
 if(m_Assets!=document.assets||m_Root!=document.assetRoot){context.WaitForGpu();m_Models.clear();m_DecalTextures.clear();m_Graphs.clear();
  if(m_Resident){auto& resident=*m_Resident;bool reset=resident.device!=&device||resident.root!=document.assetRoot;
   // Same device and root: keep everything whose model file is unchanged. A changed model may come with new textures.
   if(!reset)for(auto entry=resident.models.begin();entry!=resident.models.end();){std::error_code error;const auto time=std::filesystem::last_write_time(entry->first,error);if(error||time!=entry->second.first){entry=resident.models.erase(entry);reset=true;}else ++entry;}
   // Kept models only re-find their textures in the streamer, so dropping the textures drops every kept model too.
   if(reset){if(resident.streamer)resident.streamer->Clear();resident.models.clear();resident.device=&device;resident.root=document.assetRoot;}
   m_Streamer=nullptr;Streamer();}
  else if(m_Streamer)m_Streamer->Clear();m_ModelReads.clear();m_PendingModelNodes.clear();m_AsyncModels=false;m_Structure=0;m_Assets=document.assets;m_Root=document.assetRoot;}
 if(m_Structure==document.structure){hierarchy::WorldTable worlds(document.objects);for(size_t i=0;i<m_Bindings.size();++i){auto& binding=m_Bindings[i];auto* found=worlds.Node(binding.id);if(!found)throw std::runtime_error("Invalid scene revision.");auto& node=*found;Transform parent;parent.position={node.position[0],node.position[1],node.position[2]};parent.rotation={node.rotation[0],node.rotation[1],node.rotation[2]};parent.scale={node.scale[0],node.scale[1],node.scale[2]};auto local=binding.local.GetMatrix();DirectX::XMFLOAT4X4 world;DirectX::XMStoreFloat4x4(&world,worlds.World(node.id));auto& object=m_Scene.ObjectAt(i);if(object.cloth){/* a removed cloth needs a structure rebuild; a live one is updated in place */auto cloths=document.cloths.find(binding.id);if(cloths==document.cloths.end()||!cloths->second.count(binding.part))throw std::runtime_error("Cloth removed without a scene rebuild.");}DirectX::XMStoreFloat4x4(&object.transform.worldOverride,DirectX::XMLoadFloat4x4(&local)*DirectX::XMLoadFloat4x4(&world));object.transform.position={object.transform.worldOverride._41,object.transform.worldOverride._42,object.transform.worldOverride._43};NodeMaterial(object.material,binding.material,node);object.castsShadow=binding.castsShadow&&node.castsShadow;object.hidden=RuntimeHidden(document,binding.id);object.material.heightScale=node.heightScale;if(!node.materialGraph.empty()){auto baked=m_Graphs.find(document.assetRoot/std::filesystem::u8path(node.materialGraph));if(baked!=m_Graphs.end())ApplyGraph(object.material,baked->second);}}Lights(m_Scene,document);Decals(m_Scene,document,device,context);m_Revision=document.revision;m_Nodes=document.objects;return true;}
 context.WaitForGpu();Scene next;std::vector<Binding> bindings;m_PendingModelNodes.clear();
 // Node texture overrides replace the slot's request; streamed slots stay empty until arrival.
 auto texture=[&](Material& material,unsigned slot,const std::string& reference){if(reference.empty())return;if(!ProjectDocument::AssetPath(reference))throw std::runtime_error("Invalid texture reference.");TextureRequest request{document.assetRoot/std::filesystem::u8path(reference),slot==0?TextureColorSpace::SRGB:TextureColorSpace::Linear,0};material.textureRequests[slot]=request;auto& target=material.TextureSlot(slot);if(!m_Streaming){target=Streamer().Load(device,context,request);return;}target=Streamer().Find(request);if(!target)Streamer().Request(request);};
 hierarchy::WorldTable worlds(document.objects);
 for(auto& node:document.objects){if(node.primitive>=3)continue;std::vector<SceneObject> parts;
  if(node.primitive==2){if(!ProjectDocument::AssetPath(node.model))throw std::runtime_error("Invalid model reference.");auto path=document.assetRoot/std::filesystem::u8path(node.model);auto found=m_Models.find(path);
    if(found==m_Models.end()&&m_Resident){if(auto kept=m_Resident->models.find(path);kept!=m_Resident->models.end()){std::error_code error;if(std::filesystem::last_write_time(path,error)==kept->second.first&&!error)found=m_Models.emplace(path,kept->second.second).first;}}
    if(found==m_Models.end()&&m_AsyncModels){if(!m_ModelReads.count(path))m_ModelReads.emplace(path,std::async(std::launch::async,[path]{return ModelLoader::Read(path);}).share());m_PendingModelNodes.insert(node.id);continue;}
    if(found==m_Models.end()){found=m_Models.emplace(path,ModelLoader::Load(device,context,path,m_Streaming?&Streamer():nullptr)).first;KeepResident(path,found->second);}parts=found->second.GetObjects();if(!parts.empty()&&parts.front().skeleton){auto pose=std::make_shared<SkeletonPose>(parts.front().skeleton->asset);for(auto& part:parts)part.skeleton=pose;}}
  else {SceneObject object;object.mesh=node.primitive==1?sphere:cube;parts.push_back(object);}
  Transform parent;parent.position={node.position[0],node.position[1],node.position[2]};parent.rotation={node.rotation[0],node.rotation[1],node.rotation[2]};parent.scale={node.scale[0],node.scale[1],node.scale[2]};DirectX::XMFLOAT4X4 parentMatrix;DirectX::XMStoreFloat4x4(&parentMatrix,worlds.World(node.id));
  unsigned partIndex=0;for(auto& part:parts){if(next.GetObjects().size()>=Scene::MaxObjects)throw std::runtime_error("Scene render mesh limit is "+std::to_string(Scene::MaxObjects)+".");part.hidden=RuntimeHidden(document,node.id);bindings.push_back({node.id,part.transform,part.material,part.castsShadow,partIndex});/* cloth (P5): simulated vertices replace the part, unskinned */{auto cloths=document.cloths.find(node.id);if(cloths!=document.cloths.end()){auto cloth=cloths->second.find(partIndex);if(cloth!=cloths->second.end()){part.cloth=cloth->second;part.skeleton=nullptr;}}}++partIndex;part.castsShadow=part.castsShadow&&node.castsShadow;
   auto local=part.transform.GetMatrix();part.transform.hasWorldOverride=true;DirectX::XMStoreFloat4x4(&part.transform.worldOverride,DirectX::XMLoadFloat4x4(&local)*DirectX::XMLoadFloat4x4(&parentMatrix));part.transform.position={part.transform.worldOverride._41,part.transform.worldOverride._42,part.transform.worldOverride._43};
   NodeMaterial(part.material,bindings.back().material,node);
   if(!node.materialGraph.empty()){if(!ProjectDocument::AssetPath(node.materialGraph))throw std::runtime_error("Invalid material graph reference.");const auto& baked=Graph(device,context,document.assetRoot/std::filesystem::u8path(node.materialGraph));for(unsigned slot=0;slot<baked.textures.size();++slot)if(baked.textures[slot]){part.material.textureRequests[slot]={};part.material.TextureSlot(slot)=baked.textures[slot];}ApplyGraph(part.material,baked);}
   texture(part.material,0,node.albedo);texture(part.material,1,node.normal);texture(part.material,2,node.roughnessMap);texture(part.material,3,node.metallicMap);texture(part.material,6,node.heightMap);part.material.heightScale=node.heightScale;
   if(m_Streamer)m_Streamer->Apply(part.material);
   part.receivesDecals=false;next.Add(std::move(part));
  }
 }
 for(auto& pair:document.particles){const auto& cloud=pair.second;const auto& s=cloud->settings;auto& mesh=m_ParticleMeshes[s.capacity];if(!mesh)mesh=CreateParticleMesh(device,context,s.capacity);
  if(next.GetObjects().size()>=Scene::MaxObjects)throw std::runtime_error("Scene render mesh limit is "+std::to_string(Scene::MaxObjects)+".");
  SceneObject object;object.mesh=mesh;object.particles=cloud;object.receivesDecals=false;object.material.name="particles:"+pair.first;object.material.baseColor={s.color[0],s.color[1],s.color[2],1};object.material.roughness=s.roughness;object.material.metallic=s.metallic;
  object.material.emissiveColor={s.color[0]*s.emissive,s.color[1]*s.emissive,s.color[2]*s.emissive};object.material.doubleSided=true;next.Add(std::move(object));}
 // Water surface: glass with the IOR of water, tinted by its colour over `clarity` metres, procedural moving waves (detail 3)
 // whose UVs are world X / Z metres. Rings and spray come from physics (SurfaceEffects).
 m_WaterObject=-1;{const auto& w=document.water;if(w.enabled&&w.visible){
  const std::string key=std::to_string(w.area[0])+' '+std::to_string(w.area[1])+' '+std::to_string(w.area[2])+' '+std::to_string(w.area[3]);
  if(!m_WaterMesh||m_WaterMeshKey!=key){std::vector<MeshVertex> vertices(4);const float xs[4]{w.area[0],w.area[2],w.area[2],w.area[0]},zs[4]{w.area[1],w.area[1],w.area[3],w.area[3]};
   for(int v=0;v<4;++v){auto& vertex=vertices[size_t(v)];vertex.position[0]=xs[v];vertex.position[1]=0;vertex.position[2]=zs[v];for(float& c:vertex.color)c=1;vertex.normal[1]=1;vertex.uv[0]=xs[v];vertex.uv[1]=zs[v];vertex.tangent[0]=1;vertex.tangent[3]=1;}
   m_WaterMesh=std::make_shared<Mesh>(device,context,vertices,std::vector<std::uint32_t>{0,2,1,0,3,2});m_WaterMeshKey=key;}
  if(next.GetObjects().size()>=Scene::MaxObjects)throw std::runtime_error("Scene render mesh limit is "+std::to_string(Scene::MaxObjects)+".");
  SceneObject object;object.mesh=m_WaterMesh;object.castsShadow=false;object.receivesDecals=false;object.visibleInReflectionProbe=false;object.transform.hasWorldOverride=true;object.transform.worldOverride._42=object.transform.position.y=w.height;
  auto& m=object.material;m.name="water";m.glass=true;m.indexOfRefraction=1.33f;m.transmission=.98f;m.thickness=w.clarity;m.baseColor={w.color[0],w.color[1],w.color[2],1};m.roughness=.02f;m.metallic=0;m.doubleSided=true;
  m.detail=3;m.detailScale=1;m.detailStrength=std::min(1.f,w.waves*.5f);m_WaterObject=int(next.GetObjects().size());next.Add(std::move(object));}}
 next.SetSurfaceEffects(document.effects);
 Lights(next,document);Decals(next,document,device,context);
 m_Scene=std::move(next);m_Bindings=std::move(bindings);m_Structure=document.structure;m_Revision=document.revision;m_Nodes=document.objects;m_AsyncModels=m_Streaming;m_LastRebuilt=true;return true;
}
bool AuthoredScene::ApplyModelReads(const D3D12Device& device,D3D12CommandContext& context,bool wait){
 bool built=false;
 for(auto read=m_ModelReads.begin();read!=m_ModelReads.end();){
  if(!wait&&read->second.wait_for(std::chrono::seconds(0))!=std::future_status::ready){++read;continue;}
  const auto path=read->first;const auto source=read->second;read=m_ModelReads.erase(read);
  auto model=m_Models.emplace(path,ModelLoader::Build(device,context,path,source.get(),m_Streaming?&Streamer():nullptr)).first;KeepResident(path,model->second);built=true;
 }
 if(built)m_Structure=0; // rebuild: the waiting nodes now have meshes
 return built;
}
TextureStreamer& AuthoredScene::Streamer(){if(!m_Streamer){if(m_Resident){if(!m_Resident->streamer)m_Resident->streamer=std::make_shared<TextureStreamer>();m_Streamer=m_Resident->streamer;}else m_Streamer=std::make_shared<TextureStreamer>();}return *m_Streamer;}
void AuthoredScene::KeepResident(const std::filesystem::path& path,const Scene& model){if(!m_Resident)return;std::error_code error;const auto time=std::filesystem::last_write_time(path,error);if(!error)m_Resident->models.insert_or_assign(path,std::make_pair(time,model));}
// Fills arrived textures into the live scene, the bindings and the cached models (rebuilds copy them).
std::size_t AuthoredScene::TexturesReduced()const{return m_Streamer?m_Streamer->Reduced():0;}
float AuthoredScene::MorphWeight(size_t binding,const std::string& name)const{const auto& self=m_Scene.GetObjects()[binding];if(!self.skeleton)return 0;const auto& pose=*self.skeleton;if(auto s=pose.morphs.find(name);s!=pose.morphs.end())return std::clamp(s->second,0.f,1.f);for(const auto& o:m_Scene.GetObjects()){if(o.skeleton!=self.skeleton)continue;for(unsigned m=0;m<MaxMorphTargets;++m)if(o.morphNames[m]==name){auto a=pose.animatedMorphs.find(o.morphNode);return std::clamp(a!=pose.animatedMorphs.end()?a->second[m]:o.morphDefaults[m],0.f,1.f);}}return 0;}
bool AuthoredScene::ApplyStreamed(){bool changed=false;for(size_t i=0;i<m_Scene.GetObjects().size();++i)changed|=m_Streamer->Apply(m_Scene.ObjectAt(i).material);for(auto& binding:m_Bindings)m_Streamer->Apply(binding.material);for(auto& model:m_Models)for(size_t i=0;i<model.second.GetObjects().size();++i)m_Streamer->Apply(model.second.ObjectAt(i).material);return changed;}
const AuthoredScene::BakedGraph& AuthoredScene::Graph(const D3D12Device& device,D3D12CommandContext& context,const std::filesystem::path& path){
 const auto time=std::filesystem::last_write_time(path);auto& entry=m_Graphs[path];if(entry.textures!=decltype(entry.textures){}&&entry.time==time)return entry;
 const auto graph=MaterialGraph::Load(path);const auto bake=BakeMaterialGraph(graph,m_Root.empty()?path.parent_path():m_Root);BakedGraph next;next.time=time;
 for(unsigned slot=0;slot<bake.maps.size();++slot)if(bake.Has(slot))next.textures[slot]=std::make_shared<Texture>(device,context,bake.size,bake.size,bake.maps[slot],slot==0||slot==4?TextureColorSpace::SRGB:TextureColorSpace::Linear);
 if(const auto* output=graph.Output()){auto found=output->values.find("emissive_strength");if(found!=output->values.end())next.emissive=std::stof(found->second);}
 entry=std::move(next);return entry;
}
// Graph roughness / metallic maps carry the full value; emission is the map x emissive_strength.
void AuthoredScene::ApplyGraph(Material& material,const BakedGraph& baked){if(baked.textures[2])material.roughness=1;if(baked.textures[3])material.metallic=1;if(baked.textures[4])material.emissiveColor={baked.emissive,baked.emissive,baked.emissive};}
bool AuthoredScene::FlushTextures(const D3D12Device& device,D3D12CommandContext& context,const std::function<void(std::size_t,std::size_t)>& progress){const bool models=ApplyModelReads(device,context,true);if(!m_Streamer)return models;m_Streamer->Flush(device,context,progress);return ApplyStreamed()||models;}
std::size_t AuthoredScene::PendingTextures()const{return m_Streamer?m_Streamer->Pending():0;}
std::size_t AuthoredScene::ResidentTextures()const{return m_Streamer?m_Streamer->Resident():0;}
std::uint64_t AuthoredScene::Pick(DirectX::FXMVECTOR origin,DirectX::FXMVECTOR direction)const{
 using namespace DirectX;float closest=1e9f;std::uint64_t selected=0;
 for(size_t i=0;i<m_Bindings.size();++i){auto& object=m_Scene.GetObjects()[i];auto matrix=object.transform.GetMatrix();auto inverse=XMMatrixInverse(nullptr,XMLoadFloat4x4(&matrix));XMFLOAT3 o,d;XMStoreFloat3(&o,XMVector3TransformCoord(origin,inverse));XMStoreFloat3(&d,XMVector3TransformNormal(direction,inverse));auto lo=object.mesh->GetMinimum(),hi=object.mesh->GetMaximum();float hitNear=0,hitFar=closest;float origins[]={o.x,o.y,o.z},directions[]={d.x,d.y,d.z},minimum[]={lo.x,lo.y,lo.z},maximum[]={hi.x,hi.y,hi.z};bool hit=true;
  for(int axis=0;axis<3;++axis){if(std::abs(directions[axis])<1e-8f){if(origins[axis]<minimum[axis]||origins[axis]>maximum[axis])hit=false;}else{auto a=(minimum[axis]-origins[axis])/directions[axis],b=(maximum[axis]-origins[axis])/directions[axis];if(a>b)std::swap(a,b);hitNear=std::max(hitNear,a);hitFar=std::min(hitFar,b);if(hitNear>hitFar)hit=false;}}
  if(hit&&hitNear<closest){closest=hitNear;selected=m_Bindings[i].id;}
 }return selected;
}
bool AuthoredScene::GizmoAxes(std::uint64_t id,std::array<float,9>& axes)const{using namespace DirectX;auto world=hierarchy::World(m_Nodes,id);for(size_t i=0;i<m_Bindings.size();++i)if(m_Bindings[i].id==id){auto matrix=m_Scene.GetObjects()[i].transform.GetMatrix();world=XMLoadFloat4x4(&matrix);break;}for(int i=0;i<3;++i){XMFLOAT3 direction;XMStoreFloat3(&direction,XMVector3Normalize(XMVector3TransformNormal(XMVectorSet(i==0?1.f:0.f,i==1?1.f:0.f,i==2?1.f:0.f,0),world)));axes[i*3]=direction.x;axes[i*3+1]=direction.y;axes[i*3+2]=direction.z;}return true;}
bool AuthoredScene::Bounds(std::uint64_t id,DirectX::XMFLOAT3& center,float& radius)const{auto node=std::find_if(m_Nodes.begin(),m_Nodes.end(),[&](auto& n){return n.id==id;});if(node!=m_Nodes.end()&&node->primitive>=4){DirectX::XMFLOAT4X4 matrix;DirectX::XMStoreFloat4x4(&matrix,hierarchy::World(m_Nodes,id));center={matrix._41,matrix._42,matrix._43};radius=.5f;return true;}
 using namespace DirectX;XMFLOAT3 lo{1e9f,1e9f,1e9f},hi{-1e9f,-1e9f,-1e9f};bool found=false;
 // Parent map once (hierarchy::Descendant searched the node list per binding: O(objects^2), 1.8 ms at 3 400 nodes).
 std::unordered_map<std::uint64_t,std::uint64_t> parents;parents.reserve(m_Nodes.size());for(auto& n:m_Nodes)parents.emplace(n.id,n.parent);
 auto inside=[&](std::uint64_t node){for(size_t depth=0;node&&depth<=m_Nodes.size();++depth){if(node==id)return true;auto p=parents.find(node);if(p==parents.end())return false;node=p->second;}return false;};
 for(size_t i=0;i<m_Bindings.size();++i)if(inside(m_Bindings[i].id)){auto& object=m_Scene.GetObjects()[i];auto minimum=object.mesh->GetMinimum(),maximum=object.mesh->GetMaximum();auto matrix=object.transform.GetMatrix();for(unsigned corner=0;corner<8;++corner){XMFLOAT3 p;XMStoreFloat3(&p,XMVector3TransformCoord(XMVectorSet(corner&1?maximum.x:minimum.x,corner&2?maximum.y:minimum.y,corner&4?maximum.z:minimum.z,1),XMLoadFloat4x4(&matrix)));lo={std::min(lo.x,p.x),std::min(lo.y,p.y),std::min(lo.z,p.z)};hi={std::max(hi.x,p.x),std::max(hi.y,p.y),std::max(hi.z,p.z)};}found=true;}
 center={(lo.x+hi.x)*.5f,(lo.y+hi.y)*.5f,(lo.z+hi.z)*.5f};radius=found?std::max(.1f,.5f*std::sqrt((hi.x-lo.x)*(hi.x-lo.x)+(hi.y-lo.y)*(hi.y-lo.y)+(hi.z-lo.z)*(hi.z-lo.z))):0;return found;
}
}
