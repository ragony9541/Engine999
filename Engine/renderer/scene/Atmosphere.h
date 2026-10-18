#pragma once
#include <DirectXMath.h>
#include <vector>
namespace e999 {
// Physical sky and sun for the RT renderer (B-6). The sun follows time of day at a latitude;
// sky radiance is Rayleigh + Mie + ozone single scattering, tabulated in a lat-long LUT
// (RT samples it bilinearly). Units match the renderer: a white diffuse surface facing a
// zenith sun at intensity 1 reflects roughly radiance 1.
struct AtmosphereSettings {
 bool enabled=false;
 float timeOfDay=10;   // hours 0..24
 float azimuth=0;      // degrees 0..360: rotates the sun path (0 = north is +Z, east is +X)
 float latitude=40;    // degrees -89..89
 float sunIntensity=1; // 0..100
 float haze=1;         // Mie aerosol density multiplier 0..10
 float sunSize=.53f;   // apparent sun diameter in degrees 0.1..5 (soft shadows)
 float clouds=0;       // procedural cloud deck coverage 0..1 (0 = clear sky); drawn into the sky, no cloud shadows
 bool operator==(const AtmosphereSettings& o)const{return enabled==o.enabled&&timeOfDay==o.timeOfDay&&azimuth==o.azimuth&&latitude==o.latitude&&sunIntensity==o.sunIntensity&&haze==o.haze&&sunSize==o.sunSize&&clouds==o.clouds;}
 bool operator!=(const AtmosphereSettings& o)const{return !(*this==o);}
};
struct AtmosphereState {
 static constexpr unsigned LutWidth=128,LutHeight=64;
 DirectX::XMFLOAT3 sunDirection{0,1,0}; // towards the sun
 DirectX::XMFLOAT3 sunIrradiance{};     // at the ground, after atmospheric transmittance
 float sunCosine=1;                     // cosine of the sun's angular radius
 std::vector<DirectX::XMFLOAT4> lut;    // LutWidth x LutHeight sky radiance (sun disk excluded)
};
void ValidateAtmosphere(const AtmosphereSettings&);
DirectX::XMFLOAT3 SunDirection(float timeOfDay,float azimuth,float latitude);
AtmosphereState ComputeAtmosphere(const AtmosphereSettings&);
// LUT texel centre direction (the shader inverts this mapping).
DirectX::XMFLOAT3 AtmosphereLutDirection(unsigned x,unsigned y);
}
