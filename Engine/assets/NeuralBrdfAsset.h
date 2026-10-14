#pragma once
#include <array>
#include <cstdint>
#include <filesystem>
#include <vector>

namespace e999 {
// RTXNS 1.5's portable FP16 Disney network, before GPU layout conversion.
// This loader intentionally accepts the supported 30->32->32->32->4 model only.
struct NeuralBrdfAsset {
    struct Layer { std::uint32_t inputs=0,outputs=0,weightOffset=0,biasOffset=0; };
    std::array<Layer,4> layers{};
    std::vector<std::uint8_t> parameters;
    static NeuralBrdfAsset Load(const std::filesystem::path&);
};
}
