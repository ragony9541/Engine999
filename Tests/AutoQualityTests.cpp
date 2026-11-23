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
 std::puts("Auto quality ladder, hysteresis, CPU-bound guard, merge and oscillation guard passed.");return 0;
}catch(const std::exception& e){std::printf("AutoQualityTests failed: %s\n",e.what());return 1;}}
