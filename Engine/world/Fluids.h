#pragma once
#include <array>
#include <cmath>
#include <string>
namespace e999 {
// NVIDIA Flow smoke/fire emitter declared by scripts (fluid.emitter). Engine units: metres,
// metres per second, world space (y up). FluidSimulation converts to Flow's units.
struct FluidEmitterSettings {
 static constexpr unsigned MaxEmitters=32;
 std::array<float,3> position{0,0,0},velocity{0,2,0};
 float radius=.15f;     // 0.01..10 m
 float temperature=.5f; // 0..10; heat drives buoyancy and ignites fuel
 float fuel=.8f;        // 0..10; burns into heat and smoke
 float smoke=0;         // 0..10; smoke emitted directly
 float rate=2;          // 0..100; how strongly the emitter overrides the fluid inside it (1/s)
 bool enabled=true;
 bool operator==(const FluidEmitterSettings& o)const{return position==o.position&&velocity==o.velocity&&radius==o.radius&&temperature==o.temperature&&fuel==o.fuel&&smoke==o.smoke&&rate==o.rate&&enabled==o.enabled;}
 bool operator!=(const FluidEmitterSettings& o)const{return !(*this==o);}
 bool Valid()const{
  for(float v:position)if(!std::isfinite(v)||std::abs(v)>1000000)return false;
  for(float v:velocity)if(!std::isfinite(v)||std::abs(v)>1000)return false;
  return std::isfinite(radius)&&radius>=.01f&&radius<=10&&temperature>=0&&temperature<=10&&fuel>=0&&fuel<=10&&smoke>=0&&smoke<=10&&rate>=0&&rate<=100;
 }
};
}
