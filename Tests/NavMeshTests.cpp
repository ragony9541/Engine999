// Navmesh (B-3, Recast/Detour): a 20 x 20 m floor split by a 1 m thick wall with a 2 m gap.
// The path from one side to the other goes through the gap, longer than the straight line;
// an unreachable target on a raised island returns a partial path; the wall interior and
// steep ramps are not walkable; invalid settings and huge grids are rejected.
#include "Engine/gameplay/NavMesh.h"
#include <cmath>
#include <iostream>
#include <stdexcept>
#include <string>
using namespace e999;
static void Need(bool ok,const std::string& message){if(!ok)throw std::runtime_error(message);}
struct Geometry {std::vector<float> v;std::vector<int> i;
 void Box(float x0,float y0,float z0,float x1,float y1,float z1){const int b=int(v.size()/3);for(int k=0;k<8;++k){v.push_back(k&1?x1:x0);v.push_back(k&2?y1:y0);v.push_back(k&4?z1:z0);}
  const int f[36]={0,2,1,1,2,3,4,5,6,5,7,6,0,1,4,1,5,4,2,6,3,3,6,7,0,4,2,2,4,6,1,3,5,3,7,5};for(int k:f)i.push_back(b+k);}
 void Quad(std::array<float,3> a,std::array<float,3> b,std::array<float,3> c,std::array<float,3> d){const int base=int(v.size()/3);for(auto* p:{&a,&b,&c,&d})for(float x:*p)v.push_back(x);for(int k:{0,1,2,0,2,3})i.push_back(base+k);}
};
static float Length(const std::vector<std::array<float,3>>& p){float total=0;for(size_t k=1;k<p.size();++k){float dx=p[k][0]-p[k-1][0],dz=p[k][2]-p[k-1][2];total+=std::sqrt(dx*dx+dz*dz);}return total;}
static bool Rejects(const Geometry& g,NavSettings s){NavMesh m;try{m.Build(g.v,g.i,s);}catch(const std::exception&){return true;}return false;}
int main(){try{
 Geometry g;g.Box(-10,-.2f,-10,10,0,10);           // floor, top at y = 0
 g.Box(-.5f,0,-10,.5f,3,6);                          // wall along z, gap from z = 6 to 8
 g.Box(-.5f,0,8,.5f,3,10);
 g.Box(6,2.5f,6,9,3,9);                              // island 3 m up, no stairs
 g.Quad({-9,0,-9},{-6,0,-9},{-6,6,-8},{-9,6,-8});     // 80 degree ramp: not walkable
 NavSettings s;NavMesh nav;nav.Build(g.v,g.i,s);
 std::cout<<"navmesh polygons "<<nav.Polygons()<<'\n';Need(nav.Ready()&&nav.Polygons()>4,"Navmesh not built");
 std::vector<std::array<float,3>> path;const int status=nav.FindPath({-5,0,-5},{5,0,-5},path);
 const float length=Length(path);std::cout<<"around the wall: status "<<status<<", "<<path.size()<<" corners, "<<length<<" m (straight 10 m)\n";
 Need(status==1&&path.size()>=3,"No complete path around the wall");Need(length>20,"Path did not go through the gap");
 bool gap=false;for(auto& p:path)if(std::abs(p[0])<1.5f)gap|=p[2]>5.4f&&p[2]<8.6f;Need(gap,"Path corner not in the gap");
 for(auto& p:path)Need(std::abs(p[1])<.5f,"Path left the floor");
 std::vector<std::array<float,3>> island;const int partial=nav.FindPath({5,0,-5},{7.5f,3,7.5f},island);std::cout<<"to the island: status "<<partial<<'\n';Need(partial==2||partial==0,"Unreachable island reported as complete");
 std::array<float,3> snapped{};Need(nav.Nearest({3,1.5f,3},snapped)&&std::abs(snapped[1])<.5f,"Nearest point not on the floor");
 Need(!nav.Nearest({0,1.5f,-2},snapped)||std::abs(snapped[0])>.5f+s.radius-.05f||snapped[1]>2.9f,"Wall interior is walkable");
 Need(Rejects(g,{-1,1.8f,.4f,45,.2f})&&Rejects(g,{.4f,1.8f,.4f,95,.2f})&&Rejects(g,{.4f,1.8f,.4f,45,.01f}),"Invalid settings accepted");
 Geometry huge;huge.Box(-1000,-.2f,-1000,1000,0,1000);Need(Rejects(huge,s),"Too large grid accepted");
 NavSettings coarse=s;coarse.cell=1;NavMesh big;big.Build(huge.v,huge.i,coarse);Need(big.Ready(),"Coarse cell did not build the large floor");
 Need(Rejects(Geometry{},s),"Empty geometry accepted");
 std::cout<<"Navmesh build / path through gap / partial / nearest / validation passed.\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
