#pragma once

#include "Transform.h"
#include "Particles.h"
#include "SurfaceEffects.h"
#include "Engine/assets/Skeleton.h"
#include "Engine/renderer/scene/Light.h"
#include "Engine/renderer/resources/Material.h"
#include <memory>
#include <vector>
#include <cstddef>

namespace e999
{
    class Mesh;

    struct MeshLod
    {
        std::shared_ptr<const Mesh> mesh;
        float maximumPixelDiameter = 0;
    };
    // A projector box; local X/Z are decal UVs and local Y is projection depth.
    struct Decal
    {
        Transform transform;
        DirectX::XMFLOAT4 color{1,1,1,1};
        float roughness = 0.5f, metallic = 0;
        unsigned pattern = 0; // 0 disk, 1 stripe, 2 crack
        bool enabled = true;
    };

    // Textured projector decal (C-7, RT and Raster). world maps the unit cube to the decal box; it
    // projects along local -Y (the box height is the projection depth, fading towards its faces)
    // and local X/Z are texture U/V. Later decals draw over earlier ones.
    struct ProjectedDecal
    {
        DirectX::XMFLOAT4X4 world{ 1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1 };
        DirectX::XMFLOAT4 color{ 1, 1, 1, 1 }; // multiplies the albedo map; alpha is opacity
        float roughness = 0.5f, metallic = 0, normalStrength = 1, fade = 0.25f;
        std::shared_ptr<const Texture> albedoTexture, normalTexture;
    };

    struct SceneObject
    {
        std::shared_ptr<SkeletonPose> skeleton;std::array<std::string,MaxMorphTargets> morphNames;std::array<float,MaxMorphTargets> morphDefaults{};unsigned morphNode=0;
        std::shared_ptr<const Mesh> mesh;
        Material material;
        Transform transform;
        bool castsShadow = true;
        // Runtime culling (native game module): not drawn, not traced and casts no shadow; game state is untouched.
        bool hidden = false;
        bool visibleInReflectionProbe = true;
        bool allowSelfReflection = true;
        int reflectionProbe = -1;
        std::vector<MeshLod> lods;
        // Only solid, opaque box meshes may be marked as occluders.
        bool boxOccluder = false;
        bool receivesDecals = true;
        // Particle cloud (B-3): mesh is a capacity-sized octahedron template; RT expands live
        // particles every frame and rebuilds the BLAS, Raster draws them from a per-frame vertex stream.
        std::shared_ptr<const ParticleCloud> particles;
        // Cloth (P5): when set, the part is drawn from these simulated vertices (not skinned).
        std::shared_ptr<const ClothDeformation> cloth;
    };

    class Scene
    {
    public:
        // RT consumes every light (RT_MAX_LIGHTS); raster draws the most important MaxRasterLights.
        static constexpr std::size_t MaxLights = 16384;
        static constexpr std::size_t MaxRasterLights = 8;
        // Render objects (model parts). Matches RT_MAX_OBJECTS; RtSceneLimits.h asserts it.
        static constexpr std::size_t MaxObjects = 65536;
        std::size_t AddLight(Light light);
        void ClearLights(){m_Lights.clear();}
        Light& LightAt(std::size_t index);
        const std::vector<Light>& GetLights() const { return m_Lights; }
        std::size_t Add(SceneObject object);
        SceneObject& ObjectAt(std::size_t index);
        const std::vector<SceneObject>& GetObjects() const { return m_Objects; }
        static constexpr std::size_t MaxDecals = 16;
        std::size_t AddDecal(Decal decal);
        Decal& DecalAt(std::size_t index) { return m_Decals.at(index); }
        const std::vector<Decal>& GetDecals() const { return m_Decals; }
        static constexpr std::size_t MaxProjectedDecals = 64; // RT_MAX_DECALS, Raster TexturedDecals[64]
        void SetProjectedDecals(std::vector<ProjectedDecal> decals);
        const std::vector<ProjectedDecal>& GetProjectedDecals() const { return m_ProjectedDecals; }
        // Stains and the visible water surface (physics updates them in place; null = none).
        void SetSurfaceEffects(std::shared_ptr<const SurfaceEffects> effects) { m_SurfaceEffects = std::move(effects); }
        const SurfaceEffects* GetSurfaceEffects() const { return m_SurfaceEffects.get(); }

    private:
        std::vector<SceneObject> m_Objects;
        std::vector<Light> m_Lights;
        std::vector<Decal> m_Decals;
        std::vector<ProjectedDecal> m_ProjectedDecals;
        std::shared_ptr<const SurfaceEffects> m_SurfaceEffects;
    };
}


