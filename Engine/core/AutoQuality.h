#pragma once
#include "EngineControls.h"
#include <algorithm>
#include <cstdint>
#include <vector>
namespace e999 {
// graphics.auto_quality: in Run (and exported games) when the GPU misses graphics.target_fps the engine lowers quality one
// level at a time, and raises it again after sustained headroom. Level 0 is the script's own settings;
// the controller never goes above them. Levels (cumulative):
//  RT      1 DLSS balanced (or 85% render scale without DLSS)  2 DLSS performance (70%)
//          3 bounces <= 2, ReSTIR PT and advanced volume off    4 DLSS ultra performance (50%)
//          5 one bounce, ReSTIR GI and moving GI spatial reuse off
//  Raster  1 SSR 48 steps, AO 16 samples, half-res fog, no dynamic probe   2 85% render scale
//          3 SSR and light scattering off                                  4 70% render scale
//          5 60% render scale, AO and transmission off
// Only GPU-bound frames lower quality (a CPU-bound game is not helped by fewer pixels).
// In the editor preview only the render scale changes (PreviewScale), so editing settings stay exact.
struct AutoQualityFields {
 unsigned dlssQuality=0,rtBounces=3,ssrSteps=48,aoSamples=16;
 bool rtReStirPt=false,rtReStirGi=false,rtAdvancedVolume=false,rtGiMotionSpatial=true;
 bool halfFog=true,dynamicProbe=false,ssr=false,sunScattering=false,localScattering=false,gtao=true,ao=false,transmission=true;
#define E999_AUTO_QUALITY_FIELDS(X) X(dlssQuality) X(rtBounces) X(ssrSteps) X(aoSamples) X(rtReStirPt) X(rtReStirGi) X(rtAdvancedVolume) X(rtGiMotionSpatial) \
 X(halfFog) X(dynamicProbe) X(ssr) X(sunScattering) X(localScattering) X(gtao) X(ao) X(transmission)
 static AutoQualityFields From(const EngineControls& c){AutoQualityFields f;
#define E999_AUTO_READ(n) f.n=c.n;
  E999_AUTO_QUALITY_FIELDS(E999_AUTO_READ)
#undef E999_AUTO_READ
  return f;}
 void To(EngineControls& c)const{
#define E999_AUTO_WRITE(n) c.n=n;
  E999_AUTO_QUALITY_FIELDS(E999_AUTO_WRITE)
#undef E999_AUTO_WRITE
 }
 // A value that differs from what the controller last wrote was set by the script: it becomes the new ceiling.
 void Merge(const EngineControls& c,const AutoQualityFields& written){
#define E999_AUTO_MERGE(n) if(c.n!=written.n)n=c.n;
  E999_AUTO_QUALITY_FIELDS(E999_AUTO_MERGE)
#undef E999_AUTO_MERGE
 }
 bool operator==(const AutoQualityFields& o)const{
#define E999_AUTO_SAME(n) if(n!=o.n)return false;
  E999_AUTO_QUALITY_FIELDS(E999_AUTO_SAME)
#undef E999_AUTO_SAME
  return true;}
};
// dlss: DLSS Super Resolution can be used as the resolution lever (otherwise the render scale is).
inline AutoQualityFields ReduceQuality(const AutoQualityFields& user,int level,bool rt,bool dlss,float& scale){
 auto f=user;scale=1;level=std::clamp(level,0,5);if(!level)return f;
 if(rt){
  if(dlss){const unsigned base=user.dlssQuality?user.dlssQuality:1u;f.dlssQuality=std::max(base,level>=4?5u:level>=2?4u:3u);}
  else scale=level>=4?.5f:level>=2?.7f:.85f;
  if(level>=3){f.rtBounces=std::min(f.rtBounces,2u);f.rtReStirPt=false;f.rtAdvancedVolume=false;}
  if(level>=5){f.rtBounces=1;f.rtReStirGi=false;f.rtGiMotionSpatial=false;}
 }else{
  f.ssrSteps=48;f.aoSamples=16;f.halfFog=true;f.dynamicProbe=false;
  if(level>=2)scale=.85f;
  if(level>=3){f.ssr=false;f.sunScattering=false;f.localScattering=false;}
  if(level>=4)scale=.7f;
  if(level>=5){scale=.6f;f.gtao=false;f.ao=false;f.transmission=false;}
 }
 return f;}
// Hardware tier of the GPU the engine runs on (read once at startup; it only picks the level auto quality
// starts from, the controller then moves by measurement):
//  0 High        Ada or newer (opacity micromaps) with >= 10 GiB    RT 0, raster 0
//  1 Mid         other discrete GPUs with >= 6 GiB (RTX 20/30, Radeon, Arc)   RT 1, raster 0
//  2 Low         discrete GPUs with less than 6 GiB (GTX 16, RTX 3050 4 GB)    RT 3, raster 1
//  3 Integrated  shared-memory GPUs (Intel / AMD integrated graphics) or < 2 GiB   RT 5, raster 2
//  4 Legacy      no D3D12 feature level 12_0 (Kepler, Haswell / Broadwell graphics, GCN 1.0, TeraScale): the D3D11
//                raster renderer (no RT, CPU-issued draws)                         raster 3
// RT without DLSS Super Resolution starts at level 1 or lower.
// d3d12: the GPU has a D3D12 feature level 12_0 device (false = it runs the D3D11 renderer because it must).
struct HardwareProfile { std::uint64_t dedicatedBytes=0; bool uma=false, ada=false, d3d12=true; };
inline int HardwareTier(const HardwareProfile& h){
 constexpr std::uint64_t GiB=1ull<<30;
 if(!h.d3d12)return 4;
 if(h.uma||h.dedicatedBytes<2*GiB)return 3;
 if(h.dedicatedBytes<6*GiB)return 2;
 if(!h.ada||h.dedicatedBytes<10*GiB)return 1;
 return 0;}
constexpr int HardwareTiers=5;
inline const char* HardwareTierName(int tier){static const char* names[]{"high","mid","low","integrated","legacy"};return names[std::clamp(tier,0,HardwareTiers-1)];}
inline int StartLevel(int tier,bool rt,bool dlss){
 tier=std::clamp(tier,0,HardwareTiers-1);
 if(rt){static constexpr int levels[]{0,1,3,5,5};return std::max(levels[tier],dlss?0:1);}
 static constexpr int levels[]{0,0,1,2,3};return levels[tier];}
// Editor preview (no game running): only the render scale moves, the scene's settings are never touched.
inline int PreviewStartLevel(int tier){static constexpr int levels[]{0,0,1,2,3};return levels[std::clamp(tier,0,HardwareTiers-1)];}
inline float PreviewScale(int level){static constexpr float scales[]{1.f,.85f,.7f,.6f,.5f,.5f};return scales[std::clamp(level,0,5)];}
class AutoQuality {
public:
 static constexpr int MaxLevel=5;
 int Level()const{return m_Level;}
 // Medians of the last 1.5 s window and how many windows were judged (E999_AUTO_QUALITY_LOG=1 prints them).
 double LastGpu()const{return m_LastGpu;}double LastFrame()const{return m_LastFrame;}unsigned Evaluations()const{return m_Evaluations;}
 // The first 3 s after Run starts are not judged (shader warm-up, streaming and the first scene setup hitch).
 void Reset(int level){m_Level=std::clamp(level,0,MaxLevel);m_Gpu.clear();m_Frame.clear();m_Window=0;m_Settle=3;m_Good=0;m_Floor=0;m_SinceRaise=1e9;}
 // Call once per rendered frame. gpuMs = GPU time of the frame (0 = unknown, the frame time is used),
 // frameMs = whole frame, targetMs = 1000 / target_fps. Returns true when the level changed.
 bool Update(double dt,double gpuMs,double frameMs,double targetMs){
  if(!(dt>0)||!(targetMs>0))return false;
  m_SinceRaise+=dt;
  // Skip the frames right after a change: history resets and pipeline switches cost extra once.
  if(m_Settle>0){m_Settle-=dt;return false;}
  m_Gpu.push_back(gpuMs>0?gpuMs:frameMs);m_Frame.push_back(frameMs);m_Window+=dt;
  if(m_Window<1.5||m_Gpu.size()<8)return false;
  const double gpu=Median(m_Gpu),frame=Median(m_Frame),window=m_Window;m_Gpu.clear();m_Frame.clear();m_Window=0;m_LastGpu=gpu;m_LastFrame=frame;++m_Evaluations;
  const bool gpuBound=gpuMs<=0||gpu>=frame*.75;
  if(gpu>targetMs*1.1&&gpuBound&&m_Level<MaxLevel){
   // Raised less than 10 s ago and already too slow again: stay at this level from now on.
   if(m_SinceRaise<10)m_Floor=m_Level+1;
   ++m_Level;m_Good=0;m_Settle=1.5;return true;}
  if(gpu<targetMs*.65&&m_Level>m_Floor){m_Good+=window;if(m_Good>=6){--m_Level;m_Good=0;m_Settle=1.5;m_SinceRaise=0;return true;}}
  else m_Good=0;
  return false;}
private:
 static double Median(std::vector<double>& v){auto middle=v.begin()+v.size()/2;std::nth_element(v.begin(),middle,v.end());return *middle;}
 unsigned m_Evaluations=0;double m_LastGpu=0,m_LastFrame=0;
 int m_Level=0,m_Floor=0;double m_Window=0,m_Settle=1.5,m_Good=0,m_SinceRaise=1e9;std::vector<double> m_Gpu,m_Frame;
};
}
