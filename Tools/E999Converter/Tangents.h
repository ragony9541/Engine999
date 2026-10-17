#pragma once
#include "Engine/assets/E999File.h"
#include <cstdint>
#include <vector>
namespace e999 {
// Fills AssetVertex::tangent (xyz unit, w = +-1) with MikkTSpace from positions, normals and
// UVs, splitting vertices whose corners need different tangents. False if generation failed.
bool GenerateTangents(std::vector<AssetVertex>& vertices,std::vector<std::uint32_t>& indices);
}
