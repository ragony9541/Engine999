#include "Editor/qt/scene/ScenePick.h"
#include "Engine/assets/E999File.h"
#include "Engine/assets/Skeleton.h"
#include "Engine/authoring/Hierarchy.h"
#include "Engine/world/Transform.h"
#include <DirectXMath.h>
#include <algorithm>
#include <cmath>
namespace e999 {
using namespace DirectX;
namespace {
using Vec=std::array<float,3>;
const ScenePicker::Mesh& UnitCube(){
 static const ScenePicker::Mesh cube=[]{ScenePicker::Mesh m;
  for(int i=0;i<8;++i)m.positions.push_back({i&1?.5f:-.5f,i&2?.5f:-.5f,i&4?.5f:-.5f});
  m.indices={0,2,1,1,2,3, 4,5,6,5,7,6, 0,1,4,1,5,4, 2,6,3,3,6,7, 0,4,2,2,4,6, 1,3,5,3,7,5};
  m.lo={-.5f,-.5f,-.5f};m.hi={.5f,.5f,.5f};return m;}();
 return cube;}
bool Surface(const AuthoringObject& o){return o.primitive==0||o.primitive==1||(o.primitive==2&&!o.model.empty());}
// Slab test of the object-space box; returns the entry distance or -1.
float BoxEntry(const XMFLOAT3& o,const XMFLOAT3& d,const Vec& lo,const Vec& hi,float maxT){
 float t0=0,t1=maxT;const float origin[]={o.x,o.y,o.z},dir[]={d.x,d.y,d.z};
 for(int a=0;a<3;++a){if(std::abs(dir[a])<1e-12f){if(origin[a]<lo[a]||origin[a]>hi[a])return -1;continue;}
  float n=(lo[a]-origin[a])/dir[a],f=(hi[a]-origin[a])/dir[a];if(n>f)std::swap(n,f);t0=std::max(t0,n);t1=std::min(t1,f);if(t0>t1)return -1;}
 return t0;}
}
std::shared_ptr<const ScenePicker::Mesh> ScenePicker::Model(const std::string& reference)const{
 std::error_code error;const auto file=m_Project.root/std::filesystem::u8path(reference);const auto time=std::filesystem::last_write_time(file,error);if(error)return nullptr;
 if(auto cached=m_Cache.find(reference);cached!=m_Cache.end()&&cached->second.first==time)return cached->second.second;
 std::shared_ptr<const Mesh> result;
 try{auto source=std::make_shared<ModelAsset>(E999File::Load(file));const auto& asset=*source;auto pose=asset.bones.empty()?std::shared_ptr<SkeletonPose>{}:std::make_shared<SkeletonPose>(source);
  auto mesh=std::make_shared<Mesh>();mesh->lo={1e30f,1e30f,1e30f};mesh->hi={-1e30f,-1e30f,-1e30f};
  for(auto& object:asset.objects){
   if(object.mesh>=asset.meshes.size())continue;const auto& part=asset.meshes[object.mesh];
   Transform transform;transform.position={object.position[0],object.position[1],object.position[2]};transform.rotation={object.rotation[0],object.rotation[1],object.rotation[2]};transform.scale={object.scale[0],object.scale[1],object.scale[2]};
   const auto matrix=transform.GetMatrix();const auto m=XMLoadFloat4x4(&matrix);const auto base=std::uint32_t(mesh->positions.size());
   for(auto& vertex:part.vertices){const auto p=pose?SkinPosition(vertex,*pose):vertex.position;XMFLOAT3 w;XMStoreFloat3(&w,XMVector3TransformCoord(XMVectorSet(p[0],p[1],p[2],1),m));
    mesh->positions.push_back({w.x,w.y,w.z});const float v[]={w.x,w.y,w.z};for(int a=0;a<3;++a){mesh->lo[a]=std::min(mesh->lo[a],v[a]);mesh->hi[a]=std::max(mesh->hi[a],v[a]);}}
   for(size_t i=0;i+2<part.indices.size();i+=3){const auto a=part.indices[i],b=part.indices[i+1],c=part.indices[i+2];if(a>=part.vertices.size()||b>=part.vertices.size()||c>=part.vertices.size())continue;mesh->indices.insert(mesh->indices.end(),{base+a,base+b,base+c});}}
  if(!mesh->indices.empty())result=mesh;}catch(const std::exception&){}
 m_Cache[reference]={time,result};return result;}
std::optional<SurfaceHit> ScenePicker::Cast(const Vec& origin,const Vec& direction,float maxDistance,const std::function<bool(std::uint64_t)>& skip)const{
 const float length=std::sqrt(direction[0]*direction[0]+direction[1]*direction[1]+direction[2]*direction[2]);if(!(length>1e-8f)||m_Project.session.gallery)return std::nullopt;
 const auto worldOrigin=XMVectorSet(origin[0],origin[1],origin[2],1),worldDirection=XMVectorScale(XMVectorSet(direction[0],direction[1],direction[2],0),1/length);
 hierarchy::WorldTable worlds(m_Project.session.objects);std::optional<SurfaceHit> best;float bestT=maxDistance;
 for(const auto& object:m_Project.session.objects){
  if(!Surface(object)||(skip&&skip(object.id)))continue;
  std::shared_ptr<const Mesh> model;const Mesh* mesh=nullptr;
  if(object.primitive==2){model=Model(object.model);if(!model)continue;mesh=model.get();}else mesh=&UnitCube();
  const auto world=worlds.World(object.id);XMVECTOR determinant;const auto inverse=XMMatrixInverse(&determinant,world);if(std::abs(XMVectorGetX(determinant))<1e-20f)continue;
  XMFLOAT3 o,d;XMStoreFloat3(&o,XMVector3TransformCoord(worldOrigin,inverse));XMStoreFloat3(&d,XMVector3TransformNormal(worldDirection,inverse));
  if(BoxEntry(o,d,mesh->lo,mesh->hi,bestT)<0)continue;
  float hitT=-1;XMFLOAT3 normal{};
  if(object.primitive==1){// sphere radius 0.5 in object space
   const float b=o.x*d.x+o.y*d.y+o.z*d.z,a=d.x*d.x+d.y*d.y+d.z*d.z,c=o.x*o.x+o.y*o.y+o.z*o.z-.25f,disc=b*b-a*c;if(disc<0)continue;
   float t=(-b-std::sqrt(disc))/a;if(t<0)t=(-b+std::sqrt(disc))/a;if(t<0||t>=bestT)continue;hitT=t;normal={o.x+d.x*t,o.y+d.y*t,o.z+d.z*t};}
  else{
   const auto& p=mesh->positions;
   for(size_t i=0;i+2<mesh->indices.size();i+=3){
    const auto& a=p[mesh->indices[i]];const auto& b=p[mesh->indices[i+1]];const auto& c=p[mesh->indices[i+2]];
    const float e1[]={b[0]-a[0],b[1]-a[1],b[2]-a[2]},e2[]={c[0]-a[0],c[1]-a[1],c[2]-a[2]};
    const float h[]={d.y*e2[2]-d.z*e2[1],d.z*e2[0]-d.x*e2[2],d.x*e2[1]-d.y*e2[0]};const float det=e1[0]*h[0]+e1[1]*h[1]+e1[2]*h[2];if(std::abs(det)<1e-12f)continue;
    const float inv=1/det,s[]={o.x-a[0],o.y-a[1],o.z-a[2]};const float u=inv*(s[0]*h[0]+s[1]*h[1]+s[2]*h[2]);if(u<0||u>1)continue;
    const float q[]={s[1]*e1[2]-s[2]*e1[1],s[2]*e1[0]-s[0]*e1[2],s[0]*e1[1]-s[1]*e1[0]};const float v=inv*(d.x*q[0]+d.y*q[1]+d.z*q[2]);if(v<0||u+v>1)continue;
    const float t=inv*(e2[0]*q[0]+e2[1]*q[1]+e2[2]*q[2]);if(t<0||t>=bestT||(hitT>=0&&t>=hitT))continue;
    hitT=t;normal={e1[1]*e2[2]-e1[2]*e2[1],e1[2]*e2[0]-e1[0]*e2[2],e1[0]*e2[1]-e1[1]*e2[0]};}}
  if(hitT<0||hitT>=bestT)continue;
  bestT=hitT;SurfaceHit hit;hit.id=object.id;hit.distance=hitT;
  for(int a=0;a<3;++a)hit.point[a]=origin[a]+direction[a]/length*hitT;
  XMFLOAT3 n;XMStoreFloat3(&n,XMVector3Normalize(XMVector3TransformNormal(XMLoadFloat3(&normal),XMMatrixTranspose(inverse))));hit.normal={n.x,n.y,n.z};
  if(hit.normal[0]*direction[0]+hit.normal[1]*direction[1]+hit.normal[2]*direction[2]>0)for(auto& v:hit.normal)v=-v;
  best=hit;}
 return best;}
std::optional<WorldBox> ScenePicker::Bounds(std::uint64_t id)const{
 const auto& objects=m_Project.session.objects;hierarchy::WorldTable worlds(objects);if(!worlds.Node(id))return std::nullopt;
 WorldBox box{{1e30f,1e30f,1e30f},{-1e30f,-1e30f,-1e30f}};bool found=false;
 for(const auto& object:objects){
  if(!Surface(object)||!hierarchy::Descendant(objects,object.id,id))continue;
  std::shared_ptr<const Mesh> model;Vec lo{-.5f,-.5f,-.5f},hi{.5f,.5f,.5f};if(object.primitive==2){model=Model(object.model);if(!model)continue;lo=model->lo;hi=model->hi;}
  const auto world=worlds.World(object.id);
  for(int corner=0;corner<8;++corner){XMFLOAT3 w;XMStoreFloat3(&w,XMVector3TransformCoord(XMVectorSet(corner&1?hi[0]:lo[0],corner&2?hi[1]:lo[1],corner&4?hi[2]:lo[2],1),world));
   const float v[]={w.x,w.y,w.z};for(int a=0;a<3;++a){box.lo[a]=std::min(box.lo[a],v[a]);box.hi[a]=std::max(box.hi[a],v[a]);}}
  found=true;}
 if(!found)return std::nullopt;return box;}
std::uint64_t ScenePicker::ClickTarget(std::uint64_t hit,std::uint64_t selected)const{
 const auto& objects=m_Project.session.objects;hierarchy::WorldTable table(objects);if(!table.Node(hit))return 0;
 std::uint64_t root=hit;for(std::uint64_t current=table.Node(hit)->parent;current;){const auto* node=table.Node(current);if(!node)break;if(node->primitive==3||!node->prefab.empty())root=current;current=node->parent;}
 if(root==hit||(selected&&table.Node(selected)&&hierarchy::Descendant(objects,selected,root)))return hit;
 return root;}
std::vector<std::uint64_t> ScenePicker::DropToGround(std::vector<std::uint64_t> ids){
 auto& objects=m_Project.session.objects;std::vector<std::pair<float,std::uint64_t>> order;
 for(auto id:ids)if(auto box=Bounds(id))order.push_back({box->lo[1],id});
 std::sort(order.begin(),order.end());std::vector<std::uint64_t> moved;
 for(auto& [unused,id]:order){
  const auto box=Bounds(id);if(!box)continue;const float middle=(box->lo[1]+box->hi[1])*.5f;
  const float xs[]={(box->lo[0]+box->hi[0])*.5f,box->lo[0]*.9f+box->hi[0]*.1f,box->lo[0]*.1f+box->hi[0]*.9f},zs[]={(box->lo[2]+box->hi[2])*.5f,box->lo[2]*.9f+box->hi[2]*.1f,box->lo[2]*.1f+box->hi[2]*.9f};
  std::optional<float> ground;auto skip=[&](std::uint64_t other){return hierarchy::Descendant(objects,other,id);};
  for(int i=0;i<3;++i)for(int k=0;k<3;++k){if(auto hit=Cast({xs[i],middle,zs[k]},{0,-1,0},100000,skip);hit&&(!ground||hit->point[1]>*ground))ground=hit->point[1];}
  if(!ground&&box->lo[1]>0)ground=0.f;
  if(!ground)continue;const float dy=*ground-box->lo[1];if(std::abs(dy)<1e-5f)continue;
  auto& object=*std::find_if(objects.begin(),objects.end(),[&](auto& o){return o.id==id;});
  if(!object.parent)object.position[1]+=dy;
  else{hierarchy::WorldTable worlds(objects);XMVECTOR determinant;const auto parent=XMMatrixInverse(&determinant,worlds.World(object.parent));XMFLOAT3 local;XMStoreFloat3(&local,XMVector3TransformNormal(XMVectorSet(0,dy,0,0),parent));object.position[0]+=local.x;object.position[1]+=local.y;object.position[2]+=local.z;}
  moved.push_back(id);}
 return moved;}
}
