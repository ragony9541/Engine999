#include "Cloth.h"
#include "ClothGpu.h"
#include <algorithm>
#include <cmath>
#include <map>
#include <unordered_map>
#include <stdexcept>
#include <utility>
namespace e999 {
namespace {
using Vec=std::array<float,3>;
Vec Add(const Vec& a,const Vec& b){return {a[0]+b[0],a[1]+b[1],a[2]+b[2]};}
Vec Sub(const Vec& a,const Vec& b){return {a[0]-b[0],a[1]-b[1],a[2]-b[2]};}
Vec Mul(const Vec& a,float s){return {a[0]*s,a[1]*s,a[2]*s};}
float Dot(const Vec& a,const Vec& b){return a[0]*b[0]+a[1]*b[1]+a[2]*b[2];}
float Length(const Vec& a){return std::sqrt(Dot(a,a));}
bool Finite(const Vec& a){return std::isfinite(a[0])&&std::isfinite(a[1])&&std::isfinite(a[2])&&std::abs(a[0])<1e6f&&std::abs(a[1])<1e6f&&std::abs(a[2])<1e6f;}
void Validate(const ClothSettings& s){
 auto in=[](float v,float lo,float hi){return std::isfinite(v)&&v>=lo&&v<=hi;};
 if(!in(s.stretchCompliance,0,1)||!in(s.maxStretch,1,10)||!in(s.bendCompliance,0,10)||!in(s.attachCompliance,0,10)||!in(s.damping,0,1)||!in(s.thickness,0,1)||!in(s.friction,0,1)||!in(s.grabCompliance,0,10)||s.substeps<1||s.substeps>64||!Finite(s.gravity)||!Finite(s.wind)||!in(s.groundHeight,-1e6f,1e6f)||!in(s.selfDistance,0,1)||!in(s.surfaceDepth,0,1)||!in(s.pressure,0,10)||!in(s.volumeCompliance,0,1)||!(s.tearStretch==0||in(s.tearStretch,1.01f,100)))
  throw std::invalid_argument("Invalid cloth settings.");
}
}
ClothSolver::ClothSolver()=default;ClothSolver::~ClothSolver()=default;ClothSolver::ClothSolver(ClothSolver&&) noexcept=default;ClothSolver& ClothSolver::operator=(ClothSolver&&) noexcept=default;
void ClothSolver::SetGpuDevice(ID3D12Device* device){ClothGpu::SetDevice(device);}
bool ClothSolver::GpuAvailable(){return ClothGpu::Available();}
void ClothSolver::Build(const std::vector<Vec>& positions,const std::vector<std::uint32_t>& triangles,const std::vector<float>& strength,const ClothSettings& settings){
 Validate(settings);const size_t count=positions.size();
 if(count<3||count>1000000||triangles.empty()||triangles.size()%3||(!strength.empty()&&strength.size()!=count))throw std::invalid_argument("Cloth needs at least one triangle and one strength per particle.");
 for(auto& p:positions)if(!Finite(p))throw std::invalid_argument("Cloth positions must be finite.");
 for(float s:strength)if(!std::isfinite(s)||s<0||s>1)throw std::invalid_argument("Cloth attach strength must be 0..1.");
 m_Settings=settings;m_Rest=positions;m_X=positions;m_Previous=positions;m_Target=positions;m_V.assign(count,{0,0,0});m_Strength=strength.empty()?std::vector<float>(count,0.f):strength;
 m_InverseMass.resize(count);for(size_t i=0;i<count;++i)m_InverseMass[i]=m_Strength[i]>=.999f?0.f:1.f;
 // Unique edges (stretch) and, for every edge shared by two triangles, the two opposite vertices (bend).
 std::map<std::pair<std::uint32_t,std::uint32_t>,std::vector<std::uint32_t>> edges;
 for(size_t t=0;t<triangles.size();t+=3){for(int k=0;k<3;++k){auto a=triangles[t+k],b=triangles[t+(k+1)%3],c=triangles[t+(k+2)%3];if(a>=count||b>=count||c>=count)throw std::invalid_argument("Cloth triangle index out of range.");if(a==b)continue;edges[{std::min(a,b),std::max(a,b)}].push_back(c);}}
 m_Stretch.clear();m_Bend.clear();m_BendEdges.clear();m_Triangles=triangles;
 m_EdgeTriangles.clear();m_TornTriangles.clear();std::map<std::pair<std::uint32_t,std::uint32_t>,std::vector<std::uint32_t>> edgeTriangles;for(size_t t=0;t+2<triangles.size();t+=3)for(int k=0;k<3;++k){const auto a=triangles[t+k],b=triangles[t+(k+1)%3];if(a!=b)edgeTriangles[{std::min(a,b),std::max(a,b)}].push_back(std::uint32_t(t/3));}
 for(auto& [edge,opposite]:edges){const float rest=Length(Sub(positions[edge.first],positions[edge.second]));if(rest<=1e-7f)continue;m_Stretch.push_back({edge.first,edge.second,rest});m_EdgeTriangles.push_back(edgeTriangles[edge]);
  if(opposite.size()==2&&opposite[0]!=opposite[1]){const float span=Length(Sub(positions[opposite[0]],positions[opposite[1]]));if(span>1e-7f){m_Bend.push_back({opposite[0],opposite[1],span});m_BendEdges.push_back({edge.first,edge.second});}}}
 if(m_Stretch.empty())throw std::invalid_argument("Cloth has no edges.");
 // Rest neighbours (one and two edges away) never self-collide.
 {std::vector<std::vector<std::uint32_t>> direct(count);for(auto& l:m_Stretch){direct[l.a].push_back(l.b);direct[l.b].push_back(l.a);}m_Neighbours.assign(count,{});for(size_t i=0;i<count;++i){auto& n=m_Neighbours[i];for(auto a:direct[i]){n.push_back(a);for(auto b:direct[a])n.push_back(b);}std::sort(n.begin(),n.end());n.erase(std::unique(n.begin(),n.end()),n.end());}}
 m_Grab=-1;m_Gpu.reset();
 m_Points.clear();m_PointRadius=0;
 m_RestVolume=0;for(size_t t=0;t+2<m_Triangles.size();t+=3){const Vec& a=positions[m_Triangles[t]];const Vec& b=positions[m_Triangles[t+1]];const Vec& c=positions[m_Triangles[t+2]];m_RestVolume+=(a[0]*(b[1]*c[2]-b[2]*c[1])+a[1]*(b[2]*c[0]-b[0]*c[2])+a[2]*(b[0]*c[1]-b[1]*c[0]))/6;}
 if(m_WantGpu&&count>=m_GpuMinimum&&settings.pressure<=0&&settings.tearStretch<=0&&ClothGpu::Available()){/* volume preservation runs on the CPU */try{std::vector<ClothGpu::LinkData> stretch,bend;for(auto& l:m_Stretch)stretch.push_back({l.a,l.b,l.rest,0});for(auto& l:m_Bend)bend.push_back({l.a,l.b,l.rest,1});m_Gpu=std::make_unique<ClothGpu>(m_X,m_InverseMass,m_Strength,std::move(stretch),std::move(bend),m_Triangles,m_Neighbours);}catch(const std::exception&){m_Gpu.reset();}}
}
void ClothSolver::SetSettings(const ClothSettings& settings){Validate(settings);m_Settings=settings;}
void ClothSolver::SetTargets(const std::vector<Vec>& targets){
 if(targets.size()!=m_X.size())throw std::invalid_argument("Cloth targets must match the particle count.");
 for(auto& p:targets)if(!Finite(p))throw std::invalid_argument("Cloth targets must be finite.");
 m_Target=targets;
 {m_TargetNormal.assign(m_X.size(),{0,0,0});for(size_t t=0;t+2<m_Triangles.size();t+=3){const auto a=m_Triangles[t],b=m_Triangles[t+1],c=m_Triangles[t+2];const Vec e1=Sub(m_Target[b],m_Target[a]),e2=Sub(m_Target[c],m_Target[a]);Vec n{e1[1]*e2[2]-e1[2]*e2[1],e1[2]*e2[0]-e1[0]*e2[2],e1[0]*e2[1]-e1[1]*e2[0]};if(m_Settings.flipSurface)n=Mul(n,-1);for(auto i:{a,b,c})m_TargetNormal[i]=Add(m_TargetNormal[i],n);}
  for(auto& n:m_TargetNormal){const float l=Length(n);n=l>1e-12f?Mul(n,1/l):Vec{0,0,0};}}
}
bool ClothSolver::Grab(std::uint32_t particle,const Vec& point){if(particle>=m_X.size()||m_InverseMass[particle]==0||!Finite(point))return false;m_Grab=int(particle);m_GrabPoint=point;return true;}
void ClothSolver::MoveGrab(const Vec& point){if(m_Grab>=0&&Finite(point))m_GrabPoint=point;}
void ClothSolver::Release(){m_Grab=-1;}
int ClothSolver::Pick(const Vec& origin,const Vec& direction,float radius)const{
 int best=-1;float bestDistance=radius,bestDepth=1e30f;
 for(size_t i=0;i<m_X.size();++i){const Vec to=Sub(m_X[i],origin);const float t=Dot(to,direction);if(t<0)continue;const float d=Length(Sub(to,Mul(direction,t)));
  if(d<bestDistance-1e-6f||(d<=bestDistance+1e-6f&&t<bestDepth)){if(d<=radius){best=int(i);bestDistance=d;bestDepth=t;}}}
 return best;
}
void ClothSolver::Reset(){m_X=m_Target;m_Previous=m_X;m_V.assign(m_X.size(),{0,0,0});if(m_Gpu){try{m_Gpu->Teleport(m_X);}catch(const std::exception&){m_Gpu.reset();}}}
float ClothSolver::MaxStrain()const{float worst=0;for(auto& l:m_Stretch)worst=std::max(worst,Length(Sub(m_X[l.a],m_X[l.b]))/l.rest);return worst;}
void ClothSolver::Step(float seconds){
 if(!std::isfinite(seconds)||seconds<0||seconds>1)throw std::invalid_argument("Cloth step must be 0..1 s.");
 if(seconds==0||m_X.empty())return;
 // GPU: the whole step there; on failure this cloth continues on the CPU from the last positions, at rest.
 if(m_Gpu){try{m_Gpu->Step(seconds,m_Settings,m_Target,m_TargetNormal,m_Capsules,m_Boxes,m_Grab,m_GrabPoint,m_X);return;}catch(const std::exception&){m_Gpu.reset();m_Previous=m_X;m_V.assign(m_X.size(),{0,0,0});}}
 const float dt=seconds/float(m_Settings.substeps);const bool windy=m_Settings.wind[0]!=0||m_Settings.wind[1]!=0||m_Settings.wind[2]!=0;
 for(unsigned s=0;s<m_Settings.substeps;++s){
  // Kinematic particles move to their targets this substep (interpolated would need two poses; the solver substeps are short).
  // Wind: each triangle is pushed along its normal by the normal component of (wind - its velocity), 1 m/s^2 per m/s,
  // shared by its three corners (a sail fills, a sheet edge-on to the wind barely moves).
  if(windy){m_WindAcceleration.assign(m_X.size(),{0,0,0});for(size_t t=0;t+2<m_Triangles.size();t+=3){const auto a=m_Triangles[t],b=m_Triangles[t+1],c=m_Triangles[t+2];const Vec e1=Sub(m_X[b],m_X[a]),e2=Sub(m_X[c],m_X[a]);Vec n{e1[1]*e2[2]-e1[2]*e2[1],e1[2]*e2[0]-e1[0]*e2[2],e1[0]*e2[1]-e1[1]*e2[0]};const float length=Length(n);if(length<1e-12f)continue;n=Mul(n,1/length);
   const Vec velocity=Mul(Add(Add(m_V[a],m_V[b]),m_V[c]),1.f/3);const Vec push=Mul(n,Dot(Sub(m_Settings.wind,velocity),n)/3);for(auto i:{a,b,c})m_WindAcceleration[i]=Add(m_WindAcceleration[i],push);}}
  for(size_t i=0;i<m_X.size();++i){m_Previous[i]=m_X[i];if(m_InverseMass[i]==0){m_X[i]=m_Target[i];continue;}m_V[i]=Add(m_V[i],Mul(m_Settings.gravity,dt));if(windy)m_V[i]=Add(m_V[i],Mul(m_WindAcceleration[i],dt));m_X[i]=Add(m_X[i],Mul(m_V[i],dt));}
  Solve(dt);if(!m_Points.empty())CollidePoints();if(m_Settings.pressure>0)PreserveVolume(dt);if(m_Settings.tearStretch>0)Tear();if(m_Settings.selfDistance>0)SelfCollide();
  const float keep=std::pow(1-m_Settings.damping,dt*60); // damping = velocity lost per 1/60 s, whatever the substep
  for(size_t i=0;i<m_X.size();++i){if(m_InverseMass[i]==0){m_V[i]={0,0,0};continue;}m_V[i]=Mul(Sub(m_X[i],m_Previous[i]),keep/dt);if(!Finite(m_X[i])||!Finite(m_V[i])){m_X[i]=m_Target[i];m_Previous[i]=m_X[i];m_V[i]={0,0,0};}}
 }
}
void ClothSolver::Solve(float dt){
 const float inverseDt2=1/(dt*dt);
 // XPBD distance constraint with one iteration per substep (lambda starts at 0): dx = -C / (w + compliance / dt^2).
 auto link=[&](std::uint32_t a,std::uint32_t b,float rest,float compliance){const float wa=m_InverseMass[a],wb=m_InverseMass[b],w=wa+wb;if(w==0)return;Vec d=Sub(m_X[a],m_X[b]);const float length=Length(d);if(length<1e-9f)return;const float c=length-rest;const float lambda=-c/(w+compliance*inverseDt2);const Vec n=Mul(d,1/length);m_X[a]=Add(m_X[a],Mul(n,wa*lambda));m_X[b]=Sub(m_X[b],Mul(n,wb*lambda));};
 auto tether=[&](size_t i,const Vec& target,float compliance){const float w=m_InverseMass[i];if(w==0)return;Vec d=Sub(m_X[i],target);const float length=Length(d);if(length<1e-9f)return;const float lambda=-length/(w+compliance*inverseDt2);m_X[i]=Add(m_X[i],Mul(d,w*lambda/length));};
 // Attachments: strength s -> compliance attach * (1 - s) / s (0 = no tether).
 for(size_t i=0;i<m_X.size();++i){const float s=m_Strength[i];if(s<=0||m_InverseMass[i]==0||int(i)==m_Grab)continue;tether(i,m_Target[i],m_Settings.attachCompliance*(1-s)/s);}
 if(m_Grab>=0)tether(size_t(m_Grab),m_GrabPoint,m_Settings.grabCompliance);
 for(auto& l:m_Stretch)link(l.a,l.b,l.rest,m_Settings.stretchCompliance);
 for(auto& l:m_Bend)link(l.a,l.b,l.rest,m_Settings.bendCompliance);
 // Strain limit: no edge longer than rest x maxStretch, whatever pulls (hard projection, after the soft constraints).
 const float limit=m_Settings.maxStretch;
 for(auto& l:m_Stretch){const float wa=m_InverseMass[l.a],wb=m_InverseMass[l.b],w=wa+wb;if(w==0)continue;Vec d=Sub(m_X[l.a],m_X[l.b]);const float length=Length(d);const float most=l.rest*limit;if(length<=most||length<1e-9f)continue;const Vec n=Mul(d,1/length);const float c=length-most;m_X[l.a]=Sub(m_X[l.a],Mul(n,c*wa/w));m_X[l.b]=Add(m_X[l.b],Mul(n,c*wb/w));}
 // Collisions last: push out of capsules / ground; friction removes part of the tangential motion of this substep.
 const float thickness=m_Settings.thickness,friction=m_Settings.friction;
 for(size_t i=0;i<m_X.size();++i){if(m_InverseMass[i]==0)continue;Vec& x=m_X[i];
  for(auto& capsule:m_Capsules){const Vec ab=Sub(capsule.b,capsule.a);const float ab2=Dot(ab,ab);float t=ab2>1e-12f?std::clamp(Dot(Sub(x,capsule.a),ab)/ab2,0.f,1.f):0.f;const Vec closest=Add(capsule.a,Mul(ab,t));Vec d=Sub(x,closest);float length=Length(d);const float reach=capsule.radius+thickness;if(length>=reach)continue;
   Vec n=length>1e-7f?Mul(d,1/length):Vec{0,1,0};x=Add(closest,Mul(n,reach));Vec moved=Sub(x,m_Previous[i]);Vec tangential=Sub(moved,Mul(n,Dot(moved,n)));x=Sub(x,Mul(tangential,friction));}
  if(m_Settings.surfaceDepth>0&&i<m_TargetNormal.size()&&int(i)!=m_Grab){const Vec& nt=m_TargetNormal[i];const float d=Dot(Sub(x,m_Target[i]),nt);if(d<-m_Settings.surfaceDepth)x=Add(x,Mul(nt,-m_Settings.surfaceDepth-d));}
  for(auto& box:m_Boxes){const Vec local=Sub(x,box.center);float best=1e30f;int axis=-1;float side=1;bool inside=true;for(int a=0;a<3;++a){const float p=Dot(local,box.axes[a]),room=box.half[a]+thickness-std::abs(p);if(room<=0){inside=false;break;}if(room<best){best=room;axis=a;side=p<0?-1.f:1.f;}}
   if(!inside||axis<0)continue;const Vec n=Mul(box.axes[axis],side);x=Add(x,Mul(n,best));Vec moved=Sub(x,m_Previous[i]);Vec tangential=Sub(moved,Mul(n,Dot(moved,n)));x=Sub(x,Mul(tangential,friction));}
  if(m_Contact){Vec n;float depth=0;if(m_Contact(x,thickness,n,depth)&&depth>0&&Finite(n)){x=Add(x,Mul(n,depth));Vec moved=Sub(x,m_Previous[i]);Vec tangential=Sub(moved,Mul(n,Dot(moved,n)));x=Sub(x,Mul(tangential,friction));}}
  if(m_Settings.ground&&x[1]<m_Settings.groundHeight+thickness){x[1]=m_Settings.groundHeight+thickness;Vec moved=Sub(x,m_Previous[i]);x[0]-=moved[0]*friction;x[2]-=moved[2]*friction;}}
}
void ClothSolver::SelfCollide(){
 const float d=m_Settings.selfDistance,d2=d*d;const float inverse=1/d;
 auto key=[](long long x,long long y,long long z){return (std::uint64_t(x&0x1fffff)<<42)|(std::uint64_t(y&0x1fffff)<<21)|std::uint64_t(z&0x1fffff);};
 // Cells are binned once per substep into a reused sorted array (no per-substep hash map allocations); inside a cell the
 // particles stay in ascending order, so corrections are applied in the same order as with the former hash map.
 auto& cells=m_SelfCells;cells.resize(m_X.size());
 for(std::uint32_t i=0;i<m_X.size();++i)cells[i]={key((long long)std::floor(m_X[i][0]*inverse),(long long)std::floor(m_X[i][1]*inverse),(long long)std::floor(m_X[i][2]*inverse)),i};
 std::sort(cells.begin(),cells.end());
 for(std::uint32_t i=0;i<m_X.size();++i){const long long cx=(long long)std::floor(m_X[i][0]*inverse),cy=(long long)std::floor(m_X[i][1]*inverse),cz=(long long)std::floor(m_X[i][2]*inverse);
  for(long long x=cx-1;x<=cx+1;++x)for(long long y=cy-1;y<=cy+1;++y)for(long long z=cz-1;z<=cz+1;++z){const auto k=key(x,y,z);
   for(auto it=std::lower_bound(cells.begin(),cells.end(),std::pair<std::uint64_t,std::uint32_t>{k,0});it!=cells.end()&&it->first==k;++it){const auto j=it->second;if(j<=i)continue;const float wi=m_InverseMass[i],wj=m_InverseMass[j],w=wi+wj;if(w==0)continue;Vec delta=Sub(m_X[i],m_X[j]);const float length2=Dot(delta,delta);if(length2>=d2||length2<1e-14f)continue;
    if(std::binary_search(m_Neighbours[i].begin(),m_Neighbours[i].end(),j))continue;const float length=std::sqrt(length2);const Vec n=Mul(delta,1/length);const float c=d-length;m_X[i]=Add(m_X[i],Mul(n,c*wi/w));m_X[j]=Sub(m_X[j],Mul(n,c*wj/w));}}}
}
// XPBD volume constraint C = V - pressure x V0 over the closed, outward-wound triangle mesh (gradient of V at a vertex = the
// sum over its triangles of (cross of the other two corners) / 6). A mesh that is not closed has a meaningless volume.
void ClothSolver::PreserveVolume(float dt){
 if(std::abs(m_RestVolume)<1e-9f)return;
 std::vector<Vec> gradient(m_X.size(),Vec{0,0,0});float volume=0;
 for(size_t t=0;t+2<m_Triangles.size();t+=3){const auto ia=m_Triangles[t],ib=m_Triangles[t+1],ic=m_Triangles[t+2];const Vec& a=m_X[ia];const Vec& b=m_X[ib];const Vec& c=m_X[ic];
  auto cross=[](const Vec& p,const Vec& q){return Vec{p[1]*q[2]-p[2]*q[1],p[2]*q[0]-p[0]*q[2],p[0]*q[1]-p[1]*q[0]};};
  volume+=Dot(a,cross(b,c))/6;gradient[ia]=Add(gradient[ia],Mul(cross(b,c),1.f/6));gradient[ib]=Add(gradient[ib],Mul(cross(c,a),1.f/6));gradient[ic]=Add(gradient[ic],Mul(cross(a,b),1.f/6));}
 float denominator=m_Settings.volumeCompliance/(dt*dt);for(size_t i=0;i<m_X.size();++i)denominator+=m_InverseMass[i]*Dot(gradient[i],gradient[i]);if(denominator<1e-12f)return;
 const float lambda=-(volume-m_Settings.pressure*m_RestVolume)/denominator;
 for(size_t i=0;i<m_X.size();++i)if(m_InverseMass[i]>0)m_X[i]=Add(m_X[i],Mul(gradient[i],m_InverseMass[i]*lambda));
}
void ClothSolver::DropGpu(){if(!m_Gpu)return;m_Gpu.reset();m_Previous=m_X;m_V.assign(m_X.size(),{0,0,0});}
void ClothSolver::SetPointColliders(std::vector<Vec> points,float radius){
 if(!std::isfinite(radius)||radius<0||radius>1)throw std::invalid_argument("Cloth point collider radius must be 0..1 m.");
 m_Points=std::move(points);m_PointRadius=radius;m_PointCellsReach=-1;if(!m_Points.empty())DropGpu();
}
// Other cloths' particles: hashed in cells of the contact distance; each particle is pushed out of the nearest ones.
void ClothSolver::CollidePoints(){
 const float reach=m_PointRadius+m_Settings.thickness;if(reach<=0)return;const float inverse=1/reach;
 auto key=[](long long x,long long y,long long z){return (std::uint64_t(x&0x1fffff)<<42)|(std::uint64_t(y&0x1fffff)<<21)|std::uint64_t(z&0x1fffff);};
 // The points do not move during a Step: their sorted cells and bounds are built once per SetPointColliders (not every
 // substep), and a particle outside the points' bounds (+ reach) skips the cell lookups. Same contacts, same order.
 if(m_PointCellsReach!=reach){m_PointCellsReach=reach;m_PointCells.resize(m_Points.size());m_PointMin={1e30f,1e30f,1e30f};m_PointMax={-1e30f,-1e30f,-1e30f};
  for(std::uint32_t j=0;j<m_Points.size();++j){m_PointCells[j]={key((long long)std::floor(m_Points[j][0]*inverse),(long long)std::floor(m_Points[j][1]*inverse),(long long)std::floor(m_Points[j][2]*inverse)),j};for(int k=0;k<3;++k){m_PointMin[k]=std::min(m_PointMin[k],m_Points[j][k]-reach);m_PointMax[k]=std::max(m_PointMax[k],m_Points[j][k]+reach);}}
  std::sort(m_PointCells.begin(),m_PointCells.end());}
 const auto& cells=m_PointCells;
 for(size_t i=0;i<m_X.size();++i){if(m_InverseMass[i]==0||int(i)==m_Grab)continue;Vec& x=m_X[i];
  if(x[0]<m_PointMin[0]||x[1]<m_PointMin[1]||x[2]<m_PointMin[2]||x[0]>m_PointMax[0]||x[1]>m_PointMax[1]||x[2]>m_PointMax[2])continue;
  const long long cx=(long long)std::floor(x[0]*inverse),cy=(long long)std::floor(x[1]*inverse),cz=(long long)std::floor(x[2]*inverse);
  for(long long a=cx-1;a<=cx+1;++a)for(long long b=cy-1;b<=cy+1;++b)for(long long c=cz-1;c<=cz+1;++c){const auto k=key(a,b,c);
   for(auto it=std::lower_bound(cells.begin(),cells.end(),std::pair<std::uint64_t,std::uint32_t>{k,0});it!=cells.end()&&it->first==k;++it){const auto j=it->second;const Vec d=Sub(x,m_Points[j]);const float l2=Dot(d,d);if(l2>=reach*reach||l2<1e-14f)continue;const float l=std::sqrt(l2);const Vec n=Mul(d,1/l);x=Add(m_Points[j],Mul(n,reach));const Vec moved=Sub(x,m_Previous[i]);x=Sub(x,Mul(Sub(moved,Mul(n,Dot(moved,n))),m_Settings.friction));}}}
}
// Tearing: an over-stretched edge loses its stretch link (and bend links through it stay; the cloth parts once the strain limit
// no longer holds it). The triangles on that edge are reported as torn (the renderer drops them).
void ClothSolver::Tear(){
 for(size_t k=0;k<m_Stretch.size();){const auto& l=m_Stretch[k];if(Length(Sub(m_X[l.a],m_X[l.b]))<=l.rest*m_Settings.tearStretch){++k;continue;}
  for(auto t:m_EdgeTriangles[k])if(std::find(m_TornTriangles.begin(),m_TornTriangles.end(),t)==m_TornTriangles.end())m_TornTriangles.push_back(t);
  const std::pair<std::uint32_t,std::uint32_t> torn{std::min(l.a,l.b),std::max(l.a,l.b)};for(size_t b=0;b<m_Bend.size();)if(m_BendEdges[b]==torn){m_Bend[b]=m_Bend.back();m_Bend.pop_back();m_BendEdges[b]=m_BendEdges.back();m_BendEdges.pop_back();}else ++b;
  m_Stretch[k]=m_Stretch.back();m_Stretch.pop_back();m_EdgeTriangles[k]=m_EdgeTriangles.back();m_EdgeTriangles.pop_back();}
}
}