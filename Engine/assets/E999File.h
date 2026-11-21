#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace e999
{
    constexpr unsigned MaxMorphTargets=12;
    struct AssetVertex
    {
        std::array<std::uint32_t,4> joints{};std::array<float,4> weights{};
        std::array<float, 3> position{};
        std::array<float, 3> normal{ 0, 1, 0 };
        std::array<float, 4> tangent{ 1, 0, 0, 1 };
        std::array<float, 2> uv{};
        std::array<float, 4> color{ 1, 1, 1, 1 };
    };

    struct AssetMorph {std::string name;float weight=0;std::vector<std::array<float,3>> positions,normals;};
    struct AssetMesh
    {
        std::string name;
        std::vector<AssetVertex> vertices;
        std::vector<std::uint32_t> indices;std::vector<AssetMorph> morphs;std::uint32_t morphNode=0;
    };

    struct AssetMaterial
    {
        std::string name;unsigned characterType=0;float scatter=.5f,wetness=.4f,anisotropy=.8f;
        std::array<float, 4> baseColor{ 1, 1, 1, 1 };
        std::array<float, 2> uvScale{ 1, 1 };
        float roughness = 0.5f;
        float metallic = 0;
        float normalStrength = 1;
        float alphaCutoff = 0.5f;
        float indexOfRefraction = 1.5f;
        float transmission = 0.96f;
        float thickness = 0.35f;
        bool alphaMasked = false;
        bool alphaBlend = false; // flag bit 8: glTF BLEND
        bool doubleSided = false;
        bool glass = false;
        std::string albedoTexture;
        std::string normalTexture;
        std::string roughnessTexture;
        std::string metallicTexture;
        // Version 5: emission (linear colour 0..1 x strength 0..1000, optional sRGB map) and
        // ambient occlusion (linear map, red channel, strength 0..1, indirect diffuse only).
        std::array<float, 3> emissive{ 0, 0, 0 };
        float emissiveStrength = 1;
        std::string emissiveTexture;
        std::string occlusionTexture;
        float occlusionStrength = 1;
        // Version 6 (C-4): clear coat layer (KHR_materials_clearcoat factors, 0..1) and sheen
        // (KHR_materials_sheen colour 0..1 and roughness 0..1).
        float clearcoat = 0, clearcoatRoughness = 0.03f;
        std::array<float, 3> sheenColor{ 0, 0, 0 };
        float sheenRoughness = 0.3f;
        // Version 8: height map (linear red channel, white = high) for parallax occlusion mapping; heightScale is the
        // relief depth in UV units 0..0.2 (0 = off). E999Converter derives both from the normal map.
        std::string heightTexture;
        float heightScale = 0;
        // Version 9: layer maps from the glTF extensions, packed by E999Converter (all linear):
        // coat = R clear coat x factor, G coat roughness x factor (KHR_materials_clearcoat);
        // sheen = RGB sheen colour (linear), A sheen roughness (KHR_materials_sheen);
        // anisotropy = RG direction in tangent space (0..1 -> -1..1), B strength (KHR_materials_anisotropy).
        // anisotropyStrength 0..1 and anisotropyRotation (radians, around the normal from the tangent).
        std::string coatTexture, sheenTexture, anisotropyTexture;
        float anisotropyStrength = 0, anisotropyRotation = 0;
        // Version 10: coatNormal = the coat map's BA hold the clear coat normal XY in tangent space (0..1 -> -1..1, scale baked in).
        bool coatNormal = false;
        // Terrain (B-4): generated from a .e999terrain descriptor, never written to E999 files.
        // The RGBA splat map weights layers 0..3 (tiled every layerMeters, own roughness).
        bool terrain = false;
        std::string splatTexture;
        std::array<std::string, 4> layerAlbedo, layerNormal;
        std::array<float, 4> layerMeters{ 1, 1, 1, 1 }, layerRoughness{ 1, 1, 1, 1 };
        std::array<float, 2> terrainSize{ 1, 1 };
        // Every texture reference (import copy, rename, export and validation walk these).
        std::array<std::string*, 19> TexturePaths() { return { &albedoTexture, &normalTexture, &roughnessTexture, &metallicTexture, &emissiveTexture, &occlusionTexture, &splatTexture, &layerAlbedo[0], &layerAlbedo[1], &layerAlbedo[2], &layerAlbedo[3], &layerNormal[0], &layerNormal[1], &layerNormal[2], &layerNormal[3], &heightTexture, &coatTexture, &sheenTexture, &anisotropyTexture }; }
        std::array<const std::string*, 19> TexturePaths() const { return { &albedoTexture, &normalTexture, &roughnessTexture, &metallicTexture, &emissiveTexture, &occlusionTexture, &splatTexture, &layerAlbedo[0], &layerAlbedo[1], &layerAlbedo[2], &layerAlbedo[3], &layerNormal[0], &layerNormal[1], &layerNormal[2], &layerNormal[3], &heightTexture, &coatTexture, &sheenTexture, &anisotropyTexture }; }
    };

    struct AssetObject
    {
        std::string name;
        std::uint32_t mesh = 0;
        std::uint32_t material = 0;
        std::array<float, 3> position{};
        std::array<float, 3> rotation{};
        std::array<float, 3> scale{ 1, 1, 1 };
        bool castsShadow = true;
    };

    struct AssetBone {std::string name;int parent=-1;std::array<float,3> position{},scale{1,1,1};std::array<float,4> rotation{0,0,0,1};std::array<float,16> inverseBind{};};
    struct AssetKey {float time=0;std::array<float,MaxMorphTargets> value{};};
    struct AssetTrack {std::uint32_t bone=0,channel=0;bool step=false;std::vector<AssetKey> keys;};
    struct AssetClip {std::string name;float duration=0;std::vector<AssetTrack> tracks;};
    struct ModelAsset
    {
        std::vector<AssetBone> bones;std::vector<AssetClip> clips;
        std::vector<AssetMesh> meshes;
        std::vector<AssetMaterial> materials;
        std::vector<AssetObject> objects;
    };

    class E999File
    {
    public:
        // Version 7 (C-10): tangents are UV tangents (glTF or MikkTSpace) when w is +-1 and absent when
        // w is 0. Earlier files load with w = 0, so their old fallback axes are never used.
        static constexpr std::uint32_t Version = 10;
        static void Save(const std::filesystem::path& path, const ModelAsset& asset);
        static ModelAsset Load(const std::filesystem::path& path);
        static void Validate(const ModelAsset& asset);
    };
}
