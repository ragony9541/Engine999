#pragma once
#include <array>
#include <filesystem>
namespace e999 {
struct AssetBounds {std::array<float,3> center{},extent{};static AssetBounds Load(const std::filesystem::path&);};
}
