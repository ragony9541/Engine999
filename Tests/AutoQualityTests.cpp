// graphics.auto_quality controller: level ladder, hysteresis, CPU-bound frames and script ceilings.
#include "Engine/core/AutoQuality.h"
#include <cstdio>
#include <stdexcept>
#include <string>
using namespace e999;
static void Need(bool ok,const char* what){if(!ok)throw std::runtime_error(what);}
// Feeds seconds of frames at a constant cost; returns the number of level changes.
static int Run(AutoQuality& q,double seconds,double gpuMs,double frameMs,double targetMs){int changes=0;const double dt=frameMs/1000;for(double t=0;t<seconds;t+=dt)changes+=q.Update(dt,gpuMs,frameMs,targetMs);return changes;}
int main(){try{
 EngineControls c;c.dlssQuality=2;c.rtBounces=3;c.rtReStirPt=true;c.rtReStirGi=true;c.rtAdvancedVolume=true;c.ssr=true;c.ssrSteps=72;c.aoSamples=32;c.halfFog=false;c.gtao=true;
 const auto user=AutoQualityFields::From(c);float scale=0;
 // Level 0 is the script itself.
 Need(ReduceQuality(user,0,true,true,scale)==user&&scale==1,"level 0 changed settings");
 // RT with DLSS: quality -> balanced -> performance -> ultra performance; never higher than the script.
 Need(ReduceQuality(user,1,true,true,scale).dlssQuality==3&&scale==1,"RT L1 DLSS");
 Need(ReduceQuality(user,2,true,true,scale).dlssQuality==4,"RT L2 DLSS");
 {auto f=ReduceQuality(user,3,true,true,scale);Need(f.rtBounces==2&&!f.rtReStirPt&&!f.rtAdvancedVolume&&f.rtReStirGi,"RT L3");}
 Need(ReduceQuality(user,4,true,true,scale).dlssQuality==5,"RT L4 DLSS");
 {auto f=ReduceQuality(user,5,true,true,scale);Need(f.rtBounces==1&&!f.rtReStirGi&&!f.rtGiMotionSpatial,"RT L5");}
 {auto u=user;u.dlssQuality=4;Need(ReduceQuality(u,1,true,true,scale).dlssQuality==4,"lowered DLSS above the script");}
 {auto u=user;u.dlssQuality=0;Need(ReduceQuality(u,1,true,true,scale).dlssQuality==3,"native RT did not pick DLSS balanced");}
 // RT without DLSS uses the render scale.
 ReduceQuality(user,1,true,false,scale);Need(scale==.85f,"RT L1 scale");ReduceQuality(user,2,true,false,scale);Need(scale==.7f,"RT L2 scale");ReduceQuality(user,4,true,false,scale);Need(scale==.5f,"RT L4 scale");
 {auto f=ReduceQuality(user,1,true,false,scale);Need(f.dlssQuality==user.dlssQuality,"no-DLSS lever changed DLSS");}
 // Raster ladder.
 {auto f=ReduceQuality(user,1,false,true,scale);Need(f.ssrSteps==48&&f.aoSamples==16&&f.halfFog&&f.ssr&&scale==1,"Raster L1");}
 ReduceQuality(user,2,false,true,scale);Need(scale==.85f,"Raster L2 scale");
 {auto f=ReduceQuality(user,3,false,true,scale);Need(!f.ssr&&!f.sunScattering&&scale==.85f,"Raster L3");}
 ReduceQuality(user,4,false,true,scale);Need(scale==.7f,"Raster L4 scale");
 {auto f=ReduceQuality(user,5,false,true,scale);Need(!f.gtao&&!f.ao&&!f.transmission&&scale==.6f,"Raster L5");}
 // Merge: a field the script changed after the controller wrote it becomes the new ceiling; others keep the script value.
 {auto written=ReduceQuality(user,2,true,true,scale);EngineControls live;written.To(live);live.rtBounces=6;auto merged=user;merged.Merge(live,written);
  Need(merged.rtBounces==6&&merged.dlssQuality==user.dlssQuality,"merge lost script change or adopted a reduction");}
 // Controller: over budget steps down, under budget for 6 s steps up, a stable frame stays.
 const double target=1000.0/60;AutoQuality q;q.Reset(0);
 Need(Run(q,10,12,12.5,target)==0&&q.Level()==0,"stable frame changed level");
 q.Reset(0);Run(q,4,25,25,target);Need(q.Level()==0,"judged the first 3 s");Run(q,2,25,25,target);Need(q.Level()>=1,"slow GPU did not lower quality");
 q.Reset(0);Need(Run(q,10,8,30,target)==0,"CPU-bound frame lowered quality");
 q.Reset(3);Run(q,12,6,6.5,target);Need(q.Level()==2,"headroom did not raise one level after 6 s");
 // Oscillation guard: raised, then slow again within 10 s -> stays at that level.
 q.Reset(2);Run(q,10,6,6.5,target);Need(q.Level()==1,"raise for oscillation test");Run(q,3.5,25,25,target);Need(q.Level()==2,"did not lower after raise");
 Run(q,30,6,6.5,target);Need(q.Level()==2,"oscillated back up after an overload");
 // Unknown GPU time falls back to the frame time.
 q.Reset(0);Run(q,6,0,30,target);Need(q.Level()>=1,"frame-time fallback did not lower quality");
 // Upper bound.
 q.Reset(5);Need(Run(q,6,40,40,target)==0&&q.Level()==5,"went past the last level");
 // Hardware tiers: RTX 5090 / 4070 high, RTX 2080 Ti / 3090 / Radeon mid, 4 GB cards low, integrated graphics last.
 constexpr std::uint64_t GiB=1ull<<30;
 Need(HardwareTier({32*GiB,false,true})==0&&HardwareTier({12*GiB,false,true})==0,"Ada tier");
 Need(HardwareTier({11*GiB,false,false})==1&&HardwareTier({24*GiB,false,false})==1&&HardwareTier({8*GiB,false,true})==1,"mid tier");
 Need(HardwareTier({4*GiB,false,false})==2,"low tier");
 Need(HardwareTier({512ull<<20,true,false})==3&&HardwareTier({4*GiB,true,false})==3&&HardwareTier({1*GiB,false,false})==3,"integrated tier");
 Need(HardwareTier({8*GiB,false,false,false})==4&&HardwareTier({512ull<<20,true,false,false})==4&&std::string(HardwareTierName(4))=="legacy","legacy tier (no D3D12 feature level 12_0)");
 Need(StartLevel(4,false,false)==3&&PreviewStartLevel(4)==3&&StartLevel(4,true,true)==5,"legacy start levels");
 Need(StartLevel(0,true,true)==0&&StartLevel(0,true,false)==1&&StartLevel(1,true,true)==1&&StartLevel(2,true,true)==3&&StartLevel(3,true,true)==5,"RT start levels");
 Need(StartLevel(0,false,true)==0&&StartLevel(1,false,false)==0&&StartLevel(2,false,false)==1&&StartLevel(3,false,false)==2,"raster start levels");
 Need(PreviewStartLevel(3)==2&&PreviewScale(0)==1&&PreviewScale(2)==.7f&&PreviewScale(9)==.5f,"preview scale");
 std::puts("Auto quality ladder, hysteresis, CPU-bound guard, merge, oscillation guard and hardware tiers passed.");return 0;
}catch(const std::exception& e){std::printf("AutoQualityTests failed: %s\n",e.what());return 1;}}
