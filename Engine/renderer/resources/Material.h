#pragma once

#include "ImageData.h"
#include <DirectXMath.h>
#include <array>
#include <filesystem>
#include <memory>
#include <string>

namespace e999
{
    class Texture;

    // Source of a material texture slot. Streaming fills the slot when the texture is resident.
    struct TextureRequest
    {
        std::filesystem::path path;
        TextureColorSpace colorSpace = TextureColorSpace::SRGB;
        float alphaCutoff = 0.0f;
        bool Empty() const { return path.empty(); }
        bool operator<(const TextureRequest& o) const { return path != o.path ? path < o.path : colorSpace != o.colorSpace ? colorSpace < o.colorSpace : alphaCutoff < o.alphaCutoff; }
        bool operator==(const TextureRequest& o) const { return path == o.path && colorSpace == o.colorSpace && alphaCutoff == o.alphaCutoff; }
    };

    struct Material
    {
        std::string name;unsigned characterType=0;float scatter=.5f,wetness=.4f,anisotropy=.8f;
        // Toon (characterType 4): scatter = shade (ambient lift), wetness = ramp softness, anisotropy = rim; outline width in metres (Raster).
        float outline=0;bool toonFace=false; // toonFace: no cast shadows on the toon ramp (anime faces)
        // Sheer fabric (characterType 5): scatter = opacity where the fabric faces the eye, sheerSkin = colour showing through.
        DirectX::XMFLOAT3 sheerSkin{.85f,.62f,.52f};
        // Toon hair angel ring; toon face shading from the head bone (centre xyz + half width w, w = 0 none, forward, up; world).
        // toonFaceSdf: heightTexture holds the toon face shadow threshold map (heightScale 0, no parallax).
        bool toonHair=false,toonFaceSdf=false;DirectX::XMFLOAT4 faceCenter{0,0,0,0};DirectX::XMFLOAT3 faceForward{0,0,-1},faceUp{0,1,0};
        // Wet surfaces (both renderers: base colour and roughness are adjusted on the CPU) and a procedural micro normal
        // (Raster): detail 1 = fabric weave, 2 = skin pores, detailScale repeats per UV unit, detailStrength 0..1.
        float wet=0;unsigned detail=0;float detailScale=300,detailStrength=.3f;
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
        // Alpha blending (glTF BLEND): Raster draws it sorted back to front after the opaque pass;
        // shadows and RT treat it as alpha tested at alphaCutoff.
        bool alphaBlend = false;
        bool AlphaTested() const { return alphaMasked || alphaBlend; }
        bool Transparent() const { return glass || alphaBlend; }
        bool doubleSided = false;
        float alphaCutoff = 0.5f;
        bool glass = false;
        float indexOfRefraction = 1.5f;
        float transmission = 0.96f;
        float thickness = 0.35f;
        std::shared_ptr<const Texture> normalTexture;
        std::shared_ptr<const Texture> roughnessTexture;
        std::shared_ptr<const Texture> metallicTexture;
        // Emission map (sRGB, multiplies emissiveColor) and ambient occlusion map (linear red
        // channel, darkens indirect diffuse only, blended by occlusionStrength 0..1).
        std::shared_ptr<const Texture> emissiveTexture;
        std::shared_ptr<const Texture> occlusionTexture;
        float occlusionStrength = 1.0f;
        // C-9 height map (linear red channel, white = high): Raster parallax occlusion mapping.
        // heightScale is the full relief depth in UV units (0..0.2); 0 disables it.
        std::shared_ptr<const Texture> heightTexture;
        float heightScale = 0.04f;
        // C-4 (RT): clear coat layer over the base (IOR 1.5 GGX, own roughness) and a Charlie sheen lobe.
        float clearcoat = 0.0f, clearcoatRoughness = 0.03f;
        DirectX::XMFLOAT3 sheenColor{ 0, 0, 0 };
        float sheenRoughness = 0.3f;
        // Layer maps (E999 v9, linear): coat R clear coat / G coat roughness; sheen RGB colour / A roughness; anisotropy RG
        // tangent-space direction (0..1 -> -1..1) / B strength. anisotropyStrength 0..1, rotation (radians) of the direction.
        std::shared_ptr<const Texture> coatTexture, sheenTexture, anisotropyTexture;
        float anisotropyStrength = 0, anisotropyRotation = 0;
        bool coatNormal = false; // coatTexture BA = clear coat normal XY (tangent space, E999 v10)
        // Authored detail normal map tiled detailMapScale times per UV unit, blended by detailMapStrength 0..1 (script).
        // Wrinkle normal map (base UVs) blended in by wrinkleWeight 0..1, e.g. a facial expression weight (script).
        std::shared_ptr<const Texture> detailTexture, wrinkleTexture;
        float detailMapScale = 8, detailMapStrength = .5f, wrinkleWeight = 0;
        // Terrain (B-4): RT blends up to four tiled layers by the RGBA splat map; raster draws
        // albedoTexture, a macro colour map baked from the splat and the layers' mean colours.
        bool terrain = false;
        unsigned terrainLayers = 0;
        std::shared_ptr<const Texture> terrainSplat;
        std::array<std::shared_ptr<const Texture>, 4> terrainAlbedo, terrainNormal;
        std::array<float, 4> terrainRepeats{ 1, 1, 1, 1 }, terrainRoughness{ 1, 1, 1, 1 }; // repeats across the terrain width
        float terrainAspect = 1; // depth / width
        static constexpr unsigned TextureSlots = 12;
        // albedo, normal, roughness, metallic, emissive, occlusion, height, coat, sheen, anisotropy, detail, wrinkle sources;
        // a slot whose texture is null is still streaming.
        std::array<TextureRequest, TextureSlots> textureRequests;
        std::shared_ptr<const Texture>& TextureSlot(unsigned slot) { return slot == 0 ? albedoTexture : slot == 1 ? normalTexture : slot == 2 ? roughnessTexture : slot == 3 ? metallicTexture : slot == 4 ? emissiveTexture : slot == 5 ? occlusionTexture : slot == 6 ? heightTexture : slot == 7 ? coatTexture : slot == 8 ? sheenTexture : slot == 9 ? anisotropyTexture : slot == 10 ? detailTexture : wrinkleTexture; }
    };
}