#pragma once
#include "E999File.h"
namespace e999 {
struct HairCurveEndpoint {std::array<float,3> position{};float radius=0;};
struct HairCurveData {AssetMaterial material;std::vector<HairCurveEndpoint> endpoints;};
HairCurveData ReadHairCurveData(const std::filesystem::path& path);
std::filesystem::path HairCurveSidecar(const std::filesystem::path& model);
ModelAsset LoadHairCurves(const std::filesystem::path& path);
}
