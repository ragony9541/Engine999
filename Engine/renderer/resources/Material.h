#pragma once

#include <DirectXMath.h>
#include <memory>
#include <string>

namespace e999
{
    class Texture;

    struct Material
    {
        std::string name;unsigned characterType=0;float scatter=.5f,wetness=.4f,anisotropy=.8f;
        DirectX::XMFLOAT4 baseColor{ 1, 1, 1, 1 };
        std::shared_ptr<const Texture> albedoTexture;
        DirectX::XMFLOAT2 uvScale{ 1, 1 };
        DirectX::XMFLOAT3 emissiveColor{ 0, 0, 0 };
        DirectX::XMFLOAT3 subsurfaceColor{1, 1, 1};
        float subsurfaceStrength = 0.0f;
        float windStrength = 0.0f;
        float windPhase = 0.0f;
        float roughness = 0.5f;
        float metallic = 0.0f;
        float normalStrength = 1.0f;
        bool alphaMasked = false;
        bool doubleSided = false;
        float alphaCutoff = 0.5f;
        bool glass = false;
        float indexOfRefraction = 1.5f;
        float transmission = 0.96f;
        float thickness = 0.35f;
        std::shared_ptr<const Texture> normalTexture;
        std::shared_ptr<const Texture> roughnessTexture;
        std::shared_ptr<const Texture> metallicTexture;
    };
}