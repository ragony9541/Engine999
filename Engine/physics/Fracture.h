#pragma once
#include "Engine/assets/E999File.h"
#include <vector>
namespace e999 {
// Runtime fracture: the model (all parts, their transforms baked) is split into `pieces` Voronoi cells around seeded points
// inside it. Every source triangle is clipped to each cell (attributes interpolated, original materials), and each cut face is
// capped where it lies inside the model's convex hull (an extra "inside" material, planar UVs one repeat per metre).
// Returns one model per non-empty piece, in the source model's space. Concave models get caps across their concavities.
std::vector<ModelAsset> FractureModel(const ModelAsset& source, unsigned pieces, unsigned seed);
}
