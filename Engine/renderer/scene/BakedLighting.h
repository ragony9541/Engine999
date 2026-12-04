#pragma once
#include <DirectXMath.h>
#include <array>
#include <filesystem>
#include <vector>
namespace e999 {
// Precomputed (baked) diffuse lighting for the raster renderer: a grid of irradiance probes over
// the scene bounds. Each probe stores, per colour channel, order-1 spherical-harmonic
// coefficients (a, bx, by, bz) such that cosine-convolved radiance / pi = a + b . n, the same
// quantity the raster irradiance cube map holds (diffuse = albedo x value). Probes are baked by
// path tracing cube maps with the RT renderer (indirect + sky; the sun disk is clipped so the
// raster sun light is not counted twice).
struct BakedLighting {
 static constexpr unsigned MaxProbesPerAxis=64;
 DirectX::XMFLOAT3 minimum{},maximum{};unsigned nx=0,ny=0,nz=0;
 std::vector<DirectX::XMFLOAT4> red,green,blue; // nx*ny*nz, x fastest
 size_t Count()const{return size_t(nx)*ny*nz;}
 DirectX::XMFLOAT3 Probe(unsigned x,unsigned y,unsigned z)const;
 void Validate()const;
 void Save(const std::filesystem::path& file)const; // E999LIGHT binary, version 1
 static BakedLighting Load(const std::filesystem::path& file);
 // Trilinear irradiance / pi for a world position and unit normal (tests / CPU checks).
 DirectX::XMFLOAT3 Evaluate(const DirectX::XMFLOAT3& position,const DirectX::XMFLOAT3& normal)const;
};
// Probes inside walls / pillars see only back faces and come out black; trilinear sampling then darkens
// every surface next to them. A probe below 3% of the brightest of its 26 neighbours, or below 15% of
// their median, is treated as buried and replaced by the average of its valid neighbours (repeated so
// buried clusters fill from their edges). Genuinely dark areas have dark neighbours and stay unchanged.
// Also applied when a bake file is loaded (files baked before the median test). Returns the count.
unsigned RepairBuriedProbes(BakedLighting& lighting);
// True when scene bounds lie within the probe grid plus 1.25 cells (at least 0.5 m) on every side. A bake made before the
// scene moved or grew misses part of it (raster then lit that part with the open sky); the editor re-bakes it.
bool BakeCoversScene(const BakedLighting& lighting,DirectX::XMFLOAT3 sceneMinimum,DirectX::XMFLOAT3 sceneMaximum);
// Grid that covers bounds with about `spacing` metres between probes (at least 2 and at most
// MaxProbesPerAxis per axis, at most maxProbes in total).
BakedLighting BakedLightingGrid(DirectX::XMFLOAT3 minimum,DirectX::XMFLOAT3 maximum,float spacing,unsigned maxProbes=4096);
// Same with a spacing per axis (all three grow together while the probe count exceeds maxProbes).
BakedLighting BakedLightingGrid(DirectX::XMFLOAT3 minimum,DirectX::XMFLOAT3 maximum,DirectX::XMFLOAT3 spacing,unsigned maxProbes=4096);
// Per-axis bake spacing for scene bounds: `spacing`, but at least 4 probe cells across thin axes.
DirectX::XMFLOAT3 BakeAxisSpacing(DirectX::XMFLOAT3 minimum,DirectX::XMFLOAT3 maximum,float spacing);
// SH L1 coefficients of a cube map capture: faces +X,-X,+Y,-Y,+Z,-Z (D3D cube orientation), each
// size x size linear RGB, row 0 at the top. Texel luminance is clipped to `clip`.
std::array<DirectX::XMFLOAT4,3> ProjectCubeToSh(const std::array<std::vector<DirectX::XMFLOAT3>,6>& faces,unsigned size,float clip=64);
// Direction of a cube texel centre (same face order and orientation as ProjectCubeToSh).
DirectX::XMFLOAT3 CubeTexelDirection(unsigned face,unsigned x,unsigned y,unsigned size);
// Camera forward / up for each cube face.
void CubeFaceBasis(unsigned face,DirectX::XMFLOAT3& forward,DirectX::XMFLOAT3& up);
}
