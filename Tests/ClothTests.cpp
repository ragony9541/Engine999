// Cloth solver (P5): hanging under gravity with a strain limit, pinned rows follow their targets, capsules stop the cloth,
// a grabbed tethered cloth stretches and snaps back after release, picking, invalid input.
#include "Engine/physics/Cloth.h"
#include "Engine/renderer/D3D12/D3D12Device.h"
#include <chrono>
#include <cmath>
#include <iostream>
#include <stdexcept>
#include <string>
using namespace e999;
using Vec=std::array<float,3>;
static void Require(bool condition,const char* message){if(!condition)throw std::runtime_error(message);}
// n x n grid of size metres; vertical (XY at z = 0) or horizontal (XZ at height y).
static void Grid(unsigned n,float size,bool vertical,float y,std::vector<Vec>& positions,std::vector<std::uint32_t>& triangles){
 positions.clear();triangles.clear();
 for(unsigned r=0;r<n;++r)for(unsigned c=0;c<n;++c){const float u=size*c/(n-1)-size*.5f,v=size*r/(n-1);positions.push_back(vertical?Vec{u,y-v,0}:Vec{u,y,v-size*.5f});}
 for(unsigned r=0;r+1<n;++r)for(unsigned c=0;c+1<n;++c){const std::uint32_t a=r*n+c,b=a+1,d=a+n,e=d+1;for(auto i:{a,d,b,b,d,e})triangles.push_back(i);}
}
static float Distance(const Vec& a,const Vec& b){return std::sqrt((a[0]-b[0])*(a[0]-b[0])+(a[1]-b[1])*(a[1]-b[1])+(a[2]-b[2])*(a[2]-b[2]));}
static bool g_Gpu=false; // second pass: every scenario on the GPU solver
static ClothSolver& Use(ClothSolver& cloth){cloth.SetGpu(g_Gpu,0);return cloth;}
static void Run(ClothSolver& cloth,float seconds){Require(cloth.OnGpu()==g_Gpu,"Cloth did not run on the requested solver.");for(float t=0;t<seconds;t+=1.f/60)cloth.Step(1.f/60);}
static bool AllFinite(const ClothSolver& cloth){for(auto& p:cloth.Positions())for(float v:p)if(!std::isfinite(v))return false;return true;}
static void Scenarios(){
 const unsigned n=21;std::vector<Vec> positions;std::vector<std::uint32_t> triangles;
 // Body surface: a weakly tethered sheet sags under gravity, but never more than surfaceDepth behind its targets.
 {auto sag=[&](float depth){std::vector<Vec> p;std::vector<std::uint32_t> tri;Grid(n,1,false,1,p,tri);std::vector<float> strength(p.size(),.1f);ClothSettings settings;settings.surfaceDepth=depth;ClothSolver cloth;Use(cloth).Build(p,tri,strength,settings);cloth.SetTargets(p);Run(cloth,1);float lowest=1e9f;for(auto& x:cloth.Positions())lowest=std::min(lowest,x[1]);return 1-lowest;};
  const float free=sag(0),held=sag(.004f);Require(free>.006f&&held<.0045f,("Body surface depth must stop the sag (free "+std::to_string(free)+" m, held "+std::to_string(held)+" m).").c_str());}
 // Soft body: a closed ball dropped on the ground keeps its volume with pressure (it squashes, then rounds out again);
 // without pressure the same skin slumps. CPU only (pressure keeps it off the GPU).
 if(!g_Gpu){auto ball=[&](float pressure){std::vector<Vec> p;std::vector<std::uint32_t> tri;const unsigned rings=10,segments=20;const float r=.2f;
   p.push_back({0,1+r,0});for(unsigned i=1;i<rings;++i){const float th=3.14159265f*i/rings;for(unsigned j=0;j<segments;++j){const float ph=6.2831853f*j/segments;p.push_back({r*std::sin(th)*std::cos(ph),1+r*std::cos(th),r*std::sin(th)*std::sin(ph)});}}p.push_back({0,1-r,0});
   auto ring=[&](unsigned i,unsigned j){return std::uint32_t(1+(i-1)*segments+j%segments);};const std::uint32_t bottom=std::uint32_t(p.size()-1);
   for(unsigned j=0;j<segments;++j){for(auto i:{0u,ring(1,j+1),ring(1,j)})tri.push_back(i);for(auto i:{bottom,ring(rings-1,j),ring(rings-1,j+1)})tri.push_back(i);}
   for(unsigned i=1;i+1<rings;++i)for(unsigned j=0;j<segments;++j){const auto a=ring(i,j),b=ring(i,j+1),c=ring(i+1,j),d=ring(i+1,j+1);for(auto k:{a,b,c,b,d,c})tri.push_back(k);}
   auto volume=[&](const std::vector<Vec>& x){float v=0;for(size_t t=0;t<tri.size();t+=3){const Vec& a=x[tri[t]];const Vec& b=x[tri[t+1]];const Vec& c=x[tri[t+2]];v+=(a[0]*(b[1]*c[2]-b[2]*c[1])+a[1]*(b[2]*c[0]-b[0]*c[2])+a[2]*(b[0]*c[1]-b[1]*c[0]))/6;}return v;};
   ClothSettings settings;settings.ground=true;settings.groundHeight=0;settings.stretchCompliance=1e-4f;settings.maxStretch=2;settings.bendCompliance=1e-1f;settings.pressure=pressure;ClothSolver cloth;Use(cloth).Build(p,tri,{},settings);Require(!cloth.OnGpu(),"Pressure must keep the cloth on the CPU.");
   for(float t=0;t<2;t+=1.f/60)cloth.Step(1.f/60);Require(AllFinite(cloth),"Soft body became non-finite.");return volume(cloth.Positions())/volume(p);};
  const float held=ball(1),slumped=ball(0);std::cout<<"soft body: volume kept "<<held<<" with pressure, "<<slumped<<" without\n";
  Require(held>.9f&&held<1.1f&&slumped<held-.1f,"Pressure did not hold the soft body's volume.");}
 // Tearing: a sheet pinned along its top rips when its middle is pulled far (tear 1.3); the same pull without tear only stretches.
 // Cloth on cloth: a free sheet dropped on another (pinned) cloth's particles rests on them.
 if(!g_Gpu){auto pull=[&](float tear){std::vector<Vec> p;std::vector<std::uint32_t> tri;Grid(n,1,true,2,p,tri);std::vector<float> strength(p.size(),0.f);for(unsigned c=0;c<n;++c)strength[c]=1;ClothSettings settings;settings.tearStretch=tear;settings.maxStretch=tear>0?tear+.3f:1.6f;settings.gravity={0,0,0};
   ClothSolver cloth;Use(cloth).Build(p,tri,strength,settings);const std::uint32_t middle=(n-1)*n+n/2;Vec away=p[middle];away[1]-=3;cloth.Grab(middle,away);Run(cloth,1.5f);Require(AllFinite(cloth),"Torn cloth became non-finite.");return cloth.TornTriangles().size();};
  const size_t ripped=pull(1.3f),whole=pull(0);std::cout<<"tear: "<<ripped<<" triangles torn (none without tear: "<<whole<<")\n";Require(ripped>0&&whole==0,"Tearing did not rip an over-stretched cloth.");
  std::vector<Vec> top,bottom;std::vector<std::uint32_t> tt,bt;Grid(n,.5f,false,1,top,tt);Grid(n,.5f,false,.5f,bottom,bt);ClothSolver lying;ClothSettings settings;Use(lying).Build(top,tt,{},settings);lying.SetPointColliders(bottom,.01f);Run(lying,1.5f);
  float lowest=1e9f;for(auto& x:lying.Positions())lowest=std::min(lowest,x[1]);std::cout<<"cloth on cloth: lowest "<<lowest<<" m over the other cloth at 0.5 m\n";Require(lowest>.5f+.012f,"A cloth fell through the other cloth's particles.");}
 // Self-collision: a free sheet dropped onto a pinned sheet of the same cloth rests on it (off: it falls through).
 {auto drop=[&](float self){std::vector<Vec> top,bottom;std::vector<std::uint32_t> tt,bt;Grid(n,.5f,false,1,top,tt);Grid(n,.5f,false,.5f,bottom,bt);std::vector<Vec> all=top;all.insert(all.end(),bottom.begin(),bottom.end());std::vector<std::uint32_t> tri=tt;for(auto i:bt)tri.push_back(i+std::uint32_t(top.size()));
   std::vector<float> strength(all.size(),0.f);for(size_t i=top.size();i<all.size();++i)strength[i]=1;ClothSettings settings;settings.selfDistance=self;ClothSolver cloth;Use(cloth).Build(all,tri,strength,settings);Run(cloth,1.5f);float lowest=1e9f;for(size_t i=0;i<top.size();++i)lowest=std::min(lowest,cloth.Positions()[i][1]);Require(AllFinite(cloth),"Self-collision produced non-finite positions.");return lowest;};
  const float on=drop(.03f),through=drop(0);Require(on>.5f+.015f&&through<.4f,("Self-collision must stop the sheet on the sheet below (lowest "+std::to_string(on)+" with, "+std::to_string(through)+" without).").c_str());}
 // A flag hanging from its top row: it falls, stays finite and never exceeds the strain limit.
 {Grid(n,1,false,2,positions,triangles);std::vector<float> strength(positions.size(),0.f);for(unsigned c=0;c<n;++c)strength[c]=1;ClothSettings settings;settings.maxStretch=1.1f;ClothSolver cloth;Use(cloth).Build(positions,triangles,strength,settings);
  Require(cloth.Particles()==n*n&&cloth.Edges()>2*n*(n-1),"Cloth edges were not built.");Run(cloth,2);Require(AllFinite(cloth),"Cloth produced non-finite positions.");
  float lowest=1e9f;for(auto& p:cloth.Positions())lowest=std::min(lowest,p[1]);Require(lowest<2-.8f,"A cloth pinned at one edge must hang down.");Require(cloth.MaxStrain()<=1.1f+1e-3f,"Strain limit exceeded.");
  for(unsigned c=0;c<n;++c)Require(Distance(cloth.Positions()[c],positions[c])<1e-5f,"Pinned particles must stay on their targets.");
  // Moving the targets carries the pinned row.
  auto targets=positions;for(auto& t:targets)t[0]+=.5f;cloth.SetTargets(targets);Run(cloth,.5f);for(unsigned c=0;c<n;++c)Require(Distance(cloth.Positions()[c],targets[c])<1e-5f,"Pinned particles must follow moved targets.");
  std::cout<<"hanging: lowest "<<lowest<<" m, max strain "<<cloth.MaxStrain()<<"\n";}
 // Wind across a hanging flag blows it downwind.
 {Grid(n,1,false,2,positions,triangles);std::vector<float> strength(positions.size(),0.f);for(unsigned c=0;c<n;++c)strength[c]=1;ClothSettings settings;ClothSolver calm,windy;Use(calm).Build(positions,triangles,strength,settings);settings.wind={0,0,6};Use(windy).Build(positions,triangles,strength,settings);Run(calm,2);Run(windy,2);
  auto meanZ=[](const ClothSolver& c){float z=0;for(auto& p:c.Positions())z+=p[2];return z/float(c.Particles());};Require(meanZ(windy)>meanZ(calm)+.1f,"Wind must blow the cloth downwind.");std::cout<<"wind: mean z "<<meanZ(calm)<<" -> "<<meanZ(windy)<<"\n";}
 // A free cloth dropped on a capsule drapes over it without entering it.
 {Grid(n,1,false,1,positions,triangles);ClothSettings settings;ClothSolver cloth;Use(cloth).Build(positions,triangles,{},settings);const ClothCapsule bar{{-1,.5f,0},{1,.5f,0},.2f};cloth.SetColliders({bar});Run(cloth,1.5f);Require(AllFinite(cloth),"Draped cloth became non-finite.");
  float inside=1e9f,lowest=1e9f;for(auto& p:cloth.Positions()){const float d=std::sqrt((p[1]-.5f)*(p[1]-.5f)+p[2]*p[2]);if(std::abs(p[0])<1)inside=std::min(inside,d);lowest=std::min(lowest,p[1]);}
  Require(inside>=.2f-2e-3f,"Cloth entered the capsule.");Require(lowest<.4f,"Cloth must drape down over the capsule.");std::cout<<"drape: closest "<<inside<<" m from the capsule axis, lowest "<<lowest<<" m\n";}
 // A free cloth dropped on a table-sized box rests on its top and hangs over the sides without entering it.
 {Grid(n,1,false,1,positions,triangles);ClothSolver cloth;Use(cloth).Build(positions,triangles,{},ClothSettings{});ClothBox table;table.center={0,.4f,0};table.half={.3f,.1f,.3f};cloth.SetBoxes({table});Run(cloth,1.5f);Require(AllFinite(cloth),"Box drape became non-finite.");
  float top=1e9f,lowest=1e9f;for(auto& p:cloth.Positions()){if(std::abs(p[0])<.29f&&std::abs(p[2])<.29f)top=std::min(top,p[1]);lowest=std::min(lowest,p[1]);}
  Require(top>.5f-3e-3f,"Cloth entered the box.");Require(lowest<.4f,"Cloth must hang over the box sides.");std::cout<<"box: lowest over the top "<<top<<" m, lowest "<<lowest<<" m\n";}
 // Stocking hem: every particle weakly tethered to its rest pose, no gravity. Grabbing pulls it out (stretching within the
 // limit); after release it snaps back onto the targets.
 {Grid(n,.4f,true,1,positions,triangles);std::vector<float> strength(positions.size(),.05f);ClothSettings settings;settings.gravity={0,0,0};settings.maxStretch=2.5f;settings.stretchCompliance=2e-5f;ClothSolver cloth;Use(cloth).Build(positions,triangles,strength,settings);
  const std::uint32_t middle=(n/2)*n+n/2;Vec point=positions[middle];point[2]+=.3f;Require(cloth.Grab(middle,point),"Grab failed.");Run(cloth,1);
  const float pulled=Distance(cloth.Positions()[middle],positions[middle]);Require(pulled>.15f,"A grabbed weakly tethered cloth must stretch towards the grab point.");Require(cloth.MaxStrain()<=2.5f+1e-3f,"Grab exceeded the strain limit.");
  cloth.Release();Run(cloth,2);float worst=0;for(size_t i=0;i<positions.size();++i)worst=std::max(worst,Distance(cloth.Positions()[i],positions[i]));Require(worst<.02f,"Released cloth must snap back onto its targets.");
  std::cout<<"grab: pulled "<<pulled<<" m, back within "<<worst<<" m after release\n";
  const int picked=cloth.Pick({positions[middle][0],positions[middle][1],-5},{0,0,1},.01f);Require(picked==int(middle),"Pick must return the particle on the ray.");Require(cloth.Pick({5,5,-5},{0,0,1},.01f)==-1,"Pick away from the cloth must return -1.");}
 // Invalid input.
 {bool rejected=false;try{ClothSolver bad;Use(bad).Build({{0,0,0},{1,0,0}},{0,1},{});}catch(const std::invalid_argument&){rejected=true;}Require(rejected,"Too few particles must be rejected.");
  rejected=false;try{Grid(3,1,true,0,positions,triangles);triangles[0]=99;ClothSolver bad;Use(bad).Build(positions,triangles);}catch(const std::invalid_argument&){rejected=true;}Require(rejected,"Out-of-range triangle index must be rejected.");
  rejected=false;try{ClothSettings bad;bad.maxStretch=.5f;Grid(3,1,true,0,positions,triangles);ClothSolver cloth;Use(cloth).Build(positions,triangles,{},bad);}catch(const std::invalid_argument&){rejected=true;}Require(rejected,"Strain limit below 1 must be rejected.");}
 {for(unsigned size:{32u,64u,128u,256u}){Grid(size,1,false,2,positions,triangles);std::vector<float> strength(positions.size(),0.f);for(unsigned c=0;c<size;++c)strength[c]=1;ClothSettings settings;ClothSolver cloth;Use(cloth).Build(positions,triangles,strength,settings);cloth.SetColliders({ClothCapsule{{-1,1.5f,.2f},{1,1.5f,.2f},.1f}});
  Run(cloth,.25f);const auto t0=std::chrono::steady_clock::now();Run(cloth,.5f);const double ms=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-t0).count()/30;std::cout<<"perf: "<<cloth.Particles()<<" particles "<<ms<<" ms per 1/60 s step\n";}}
 std::cout<<(g_Gpu?"GPU":"CPU")<<": cloth hanging / strain limit / pinned targets / capsule drape / box / grab and snap back / pick / self-collision / body surface / validation passed.\n";
}
int main(){try{
 Scenarios();
 // The same scenarios on the GPU solver (skipped without a D3D12 device and the ClothCompute shader).
 std::unique_ptr<D3D12Device> device;try{device=std::make_unique<D3D12Device>();}catch(const std::exception&){}
 if(device){ClothSolver::SetGpuDevice(device->GetDevice());if(ClothSolver::GpuAvailable()){g_Gpu=true;Scenarios();}else std::cout<<"GPU cloth shader unavailable; GPU pass skipped.\n";ClothSolver::SetGpuDevice(nullptr);}else std::cout<<"No D3D12 device; GPU pass skipped.\n";
 return 0;
}catch(const std::exception& e){std::cerr<<(g_Gpu?"GPU: ":"CPU: ")<<e.what()<<'\n';return 1;}}
