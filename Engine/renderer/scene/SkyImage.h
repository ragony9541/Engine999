#pragma once
#include "Atmosphere.h"
#include "Engine/renderer/resources/HdrImage.h"
#include <DirectXMath.h>
#include <vector>
namespace e999 {
// Sky images shared by the two renderers.
// Raster: the physical sky as an equirect panorama (u = atan2(z,x)/2pi + .5, v = acos(y)/pi),
// sun disk excluded (the sun is the raster directional light), for the HDRI IBL path.
HdrImage AtmosphereEquirect(const AtmosphereState& atmosphere,unsigned width=512,float clouds=0);
// Procedural cloud deck (coverage 0..1) over the sky dome: fBm value noise on a flat layer, lit by
// the sun irradiance (sunset colour, night dark) with forward scattering, plus sky ambient.
// Returns the sky radiance with clouds blended in for direction d (y up).
DirectX::XMFLOAT3 CloudySky(const AtmosphereState& atmosphere,const DirectX::XMFLOAT3& sky,double dx,double dy,double dz,float clouds);
// RT sky LUT at width x height with the cloud deck (the 128x64 atmosphere LUT is too coarse for clouds).
std::vector<DirectX::XMFLOAT4> CloudySkyLut(const AtmosphereState& atmosphere,float clouds,unsigned width,unsigned height);
// RT: an equirect HDRI resampled into the RT sky LUT layout (sqrt latitude spacing, see
// AtmosphereLutDirection), scaled by intensity and rotated about +Y by rotation degrees.
std::vector<DirectX::XMFLOAT4> HdriSkyLut(const HdrImage& image,unsigned width,unsigned height,float intensity=1,float rotation=0);
// Bilinear resize of an RT sky LUT (same sqrt-latitude mapping at any size).
std::vector<DirectX::XMFLOAT4> ResizeSkyLut(const std::vector<DirectX::XMFLOAT4>& lut,unsigned width,unsigned height,unsigned newWidth,unsigned newHeight);
// Same equirect rotation/intensity for the raster IBL source.
HdrImage TransformHdri(const HdrImage& image,float intensity,float rotation);
}
