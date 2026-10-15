#pragma once
#include "AuthoringSession.h"
#include "Engine/world/Transform.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <stdexcept>
#include <unordered_map>
#include <vector>
namespace e999::hierarchy {
// Editor scene capacity. Lights are nodes: RT renders all of them (Scene::MaxLights),
// raster the most important eight. Render objects are capped by Scene::MaxObjects
// (RT_MAX_OBJECTS). Per-frame loops over all nodes must use WorldTable: Find/World
// are linear lookups and would make large scenes quadratic.
constexpr unsigned MaxSceneNodes=65536;
constexpr unsigned MaxSceneLights=1024;
class WorldTable{
public:
 explicit WorldTable(const std::vector<AuthoringObject>& objects):m_Objects(objects),m_World(objects.size()),m_State(objects.size(),0){m_Index.reserve(objects.size());for(size_t i=0;i<objects.size();++i)if(!m_Index.emplace(objects[i].id,i).second)throw std::runtime_error("Duplicate hierarchy object id.");}
 const AuthoringObject* Node(std::uint64_t id)const{auto found=m_Index.find(id);return found==m_Index.end()?nullptr:&m_Objects[found->second];}
 // Each node's matrix is computed once; the parent chain is walked iteratively.
 DirectX::XMMATRIX World(std::uint64_t id){
  using namespace DirectX;if(!id)return XMMatrixIdentity();
  std::vector<size_t> chain;std::uint64_t current=id;size_t done=SIZE_MAX;
  while(current){auto found=m_Index.find(current);if(found==m_Index.end())throw std::runtime_error("Missing hierarchy object.");size_t i=found->second;if(m_State[i]==2){done=i;break;}if(m_State[i]==1)throw std::runtime_error("Hierarchy cycle.");m_State[i]=1;chain.push_back(i);current=m_Objects[i].parent;}
  XMMATRIX parent=done==SIZE_MAX?XMMatrixIdentity():XMLoadFloat4x4(&m_World[done]);
  for(auto it=chain.rbegin();it!=chain.rend();++it){auto& o=m_Objects[*it];Transform t;t.position={o.position[0],o.position[1],o.position[2]};t.rotation={o.rotation[0],o.rotation[1],o.rotation[2]};t.scale={o.scale[0],o.scale[1],o.scale[2]};auto local=t.GetMatrix();parent=XMLoadFloat4x4(&local)*parent;XMStoreFloat4x4(&m_World[*it],parent);m_State[*it]=2;}
  return parent;
 }
private:
 const std::vector<AuthoringObject>& m_Objects;std::unordered_map<std::uint64_t,size_t> m_Index;std::vector<DirectX::XMFLOAT4X4> m_World;std::vector<unsigned char> m_State;
};
inline const AuthoringObject& Find(const std::vector<AuthoringObject>& objects,std::uint64_t id){auto it=std::find_if(objects.begin(),objects.end(),[&](auto& o){return o.id==id;});if(it==objects.end())throw std::runtime_error("Missing hierarchy object.");return *it;}
inline bool Descendant(const std::vector<AuthoringObject>& objects,std::uint64_t id,std::uint64_t ancestor){for(size_t i=0;id&&i<=objects.size();++i){if(id==ancestor)return true;id=Find(objects,id).parent;}if(id)throw std::runtime_error("Hierarchy cycle.");return false;}
inline DirectX::XMMATRIX World(const std::vector<AuthoringObject>& objects,std::uint64_t id,unsigned depth=0){using namespace DirectX;if(!id)return XMMatrixIdentity();if(depth>objects.size())throw std::runtime_error("Hierarchy cycle.");auto& o=Find(objects,id);Transform t;t.position={o.position[0],o.position[1],o.position[2]};t.rotation={o.rotation[0],o.rotation[1],o.rotation[2]};t.scale={o.scale[0],o.scale[1],o.scale[2]};auto local=t.GetMatrix();return XMLoadFloat4x4(&local)*World(objects,o.parent,depth+1);}
inline void Validate(const std::vector<AuthoringObject>& objects){unsigned lights=0,cameras=0;WorldTable worlds(objects);for(auto& o:objects){if(o.parent&&!worlds.Node(o.parent))throw std::runtime_error("Missing hierarchy object.");worlds.World(o.id);if((o.parent||o.primitive>=3)&&o.body!=BodyType::None)throw std::runtime_error("Physics bodies must be root mesh objects.");if(o.primitive==4||o.primitive==5)++lights;if(o.primitive==6&&o.primaryCamera)++cameras;if(o.primaryCamera&&o.primitive!=6)throw std::runtime_error("Start camera must be a camera node.");for(float value:{o.lightIntensity,o.lightRange,o.innerAngle,o.outerAngle,o.cameraFov})if(!std::isfinite(value))throw std::runtime_error("Invalid light/camera value.");if(o.lightIntensity<0||o.lightIntensity>100000||o.lightRange<.1f||o.lightRange>10000||o.innerAngle<.1f||o.innerAngle>o.outerAngle||o.outerAngle>=89||o.cameraFov<10||o.cameraFov>120)throw std::runtime_error("Light/camera property out of range.");}if(lights>MaxSceneLights||cameras>1)throw std::runtime_error("Scene supports 1024 lights and one start camera.");}
inline void Local(AuthoringObject& o,DirectX::FXMMATRIX matrix){using namespace DirectX;XMVECTOR scale,rotation,position;if(!XMMatrixDecompose(&scale,&rotation,&position,matrix))throw std::runtime_error("Cannot preserve a sheared transform. Use uniform parent scale.");XMFLOAT3 s,p;XMFLOAT4X4 r;XMStoreFloat3(&s,scale);XMStoreFloat3(&p,position);XMStoreFloat4x4(&r,XMMatrixRotationQuaternion(rotation));auto original=o;o.scale={s.x,s.y,s.z};o.position={p.x,p.y,p.z};o.rotation={std::asin(std::clamp(-r._32,-1.f,1.f)),std::atan2(r._31,r._33),std::atan2(r._12,r._22)};for(float v:o.scale)if(v<.01f||v>10000)throw std::runtime_error("Hierarchy scale is outside supported range.");Transform t;t.position=p;t.scale=s;t.rotation={o.rotation[0],o.rotation[1],o.rotation[2]};auto rebuilt=t.GetMatrix();XMFLOAT4X4 requested;XMStoreFloat4x4(&requested,matrix);for(int a=0;a<4;++a)for(int b=0;b<4;++b)if(std::abs(rebuilt.m[a][b]-requested.m[a][b])>.002f*std::max(1.f,std::abs(requested.m[a][b]))){o=original;throw std::runtime_error("Cannot preserve shear when changing parent. Use uniform parent scale.");}}
inline void Parent(std::vector<AuthoringObject>& objects,std::uint64_t id,std::uint64_t parent){if(id==parent||(parent&&Descendant(objects,parent,id)))throw std::runtime_error("Parent would create a hierarchy cycle.");auto it=std::find_if(objects.begin(),objects.end(),[&](auto& o){return o.id==id;});if(it==objects.end())throw std::runtime_error("Missing selected object.");if(parent&&it->body!=BodyType::None)throw std::runtime_error("Detach physics bodies from parents; GPU bodies use world transforms.");auto world=World(objects,id);auto local=world*DirectX::XMMatrixInverse(nullptr,World(objects,parent));auto candidate=*it;Local(candidate,local);candidate.parent=parent;*it=candidate;}
}
