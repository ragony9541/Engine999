#pragma once
#include "Engine/assets/E999File.h"
#include "Tools/E999Converter/ImageCodec.h"
namespace e999 {
struct EyeModelSettings {
    float radius=.012f;
    float pupilRadius=.002f;
    std::array<float,3> irisColor{.12f,.35f,.2f};
    unsigned radialSegments=32,angularSegments=64;
};
ModelAsset BuildAnatomicalEye(const EyeModelSettings& settings={});
ConverterImage BuildIrisTexture(const EyeModelSettings& settings={},unsigned size=256);
}
