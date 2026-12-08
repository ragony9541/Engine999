// API-neutral raster renderer: settings and the CPU half of a frame (RasterRenderer.h).
#include "RasterRenderer.h"
#include "Engine/renderer/scene/Camera.h"
#include "Engine/renderer/scene/Light.h"
#include "Engine/renderer/scene/Visibility.h"
#include "Engine/core/Parallel.h"

#include <cfloat>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <limits>
#include <stdexcept>

namespace e999
{
    RasterRenderer::RasterRenderer(unsigned width, unsigned height) : m_Width(width), m_Height(height)
    {
        if (width == 0 || height == 0)
            throw std::invalid_argument("Invalid pipeline dimensions.");
    }

    void RasterRenderer::SetSun(const DirectX::XMFLOAT3& direction, const DirectX::XMFLOAT3& color)
    {
        const float length = std::sqrt(direction.x*direction.x + direction.y*direction.y + direction.z*direction.z);
        if (!std::isfinite(length) || length < 1e-6f || !std::isfinite(color.x) || !std::isfinite(color.y) || !std::isfinite(color.z) || color.x < 0 || color.y < 0 || color.z < 0)
            throw std::invalid_argument("Invalid raster sun direction or colour.");
        const DirectX::XMFLOAT3 unit{direction.x/length, direction.y/length, direction.z/length};
        if (unit.x == m_SunDirection.x && unit.y == m_SunDirection.y && unit.z == m_SunDirection.z && color.x == m_SunColor.x && color.y == m_SunColor.y && color.z == m_SunColor.z) return;
        m_SunDirection = unit; m_SunColor = color; ResetTaaHistory();
    }

    void RasterRenderer::SetSceneLighting(float environment, float sun)
    {
        if (!std::isfinite(environment) || !std::isfinite(sun) || environment < 0 || sun < 0)
            throw std::invalid_argument("Invalid scene light intensity.");
        m_EnvironmentIntensity=environment;
        m_SunIntensity=sun;
        ResetTaaHistory();
    }

    void RasterRenderer::SetGpuProfiling(bool enabled)
    {
        m_GpuProfiling = enabled;
        m_ProfileFrames = 0;
        m_GpuAccumulated.fill(0);
        m_GpuTimes.fill(0);
        m_ProfileStart = std::chrono::steady_clock::now();
    }

    void RasterRenderer::SetFogDensity(float density)
    {
        if (!std::isfinite(density)) return;
        m_FogDensity = std::clamp(density,0.0f,0.3f);
        ResetTaaHistory();
    }

    void RasterRenderer::SetFogHeight(float height, float falloff)
    {
        if (!std::isfinite(height) || !std::isfinite(falloff)) return;
        m_FogHeight = height;
        m_FogFalloff = std::clamp(falloff,0.0f,4.0f);
        ResetTaaHistory();
    }

    void RasterRenderer::SetFogDistance(float start, float transition)
    {
        if (!std::isfinite(start) || !std::isfinite(transition)) return;
        m_FogStart = std::clamp(start,0.0f,200.0f);
        m_FogTransition = std::clamp(transition,0.0f,200.0f);
        ResetTaaHistory();
    }

    void RasterRenderer::SetFogColor(const DirectX::XMFLOAT3& color)
    {
        if (!std::isfinite(color.x) || !std::isfinite(color.y) || !std::isfinite(color.z)) return;
        m_FogColor = {std::clamp(color.x,0.0f,16.0f),std::clamp(color.y,0.0f,16.0f),std::clamp(color.z,0.0f,16.0f)};
        ResetTaaHistory();
    }

    void RasterRenderer::AdvanceWind(float seconds)
    {
        if (m_WindEnabled && std::isfinite(seconds))
            m_WindTime = std::fmod(m_WindTime + std::clamp(seconds,0.0f,0.1f), 62.83185307179586);
    }

    void RasterRenderer::SetExposureDeltaTime(float seconds)
    {
        if (!std::isfinite(seconds)) throw std::invalid_argument("Exposure delta time must be finite.");
        m_ExposureDeltaTime = std::clamp(seconds, 0.0f, 0.1f);
    }

    void RasterRenderer::SetBloomStrength(float value)
    {
        if (!std::isfinite(value)) throw std::invalid_argument("Bloom strength must be finite.");
        m_BloomStrength = std::clamp(value, 0.0f, 2.0f);
    }

    void RasterRenderer::SetExposureEV(float value)
    {
        if (!std::isfinite(value)) throw std::invalid_argument("Exposure must be finite.");
        m_ExposureEV = std::clamp(value, -10.0f, 10.0f);
        m_AutoExposure = false;
    }

    void RasterRenderer::SetExposureCompensation(float ev)
    {
        if (!std::isfinite(ev)) throw std::invalid_argument("Exposure compensation must be finite.");
        m_ExposureCompensation=std::clamp(ev,-5.f,5.f);
    }

    void RasterRenderer::SetColorGrade(float temperature,float tint,float saturation,float contrast)
    {
        if (!std::isfinite(temperature) || !std::isfinite(tint) || !std::isfinite(saturation) || !std::isfinite(contrast))
            throw std::invalid_argument("Color grade must be finite.");
        m_ColorGrade={std::clamp(temperature,-1.f,1.f),std::clamp(tint,-1.f,1.f),std::clamp(saturation,0.f,2.f),std::clamp(contrast,.5f,2.f)};
    }

    void RasterRenderer::SetFilters(float vignette,float grain,float chromaticAberration,float sharpen)
    {
        if (!std::isfinite(vignette) || !std::isfinite(grain) || !std::isfinite(chromaticAberration) || !std::isfinite(sharpen))
            throw std::invalid_argument("Raster filters must be finite.");
        m_Filters={std::clamp(vignette,0.f,1.f),std::clamp(grain,0.f,1.f),std::clamp(chromaticAberration,0.f,1.f),std::clamp(sharpen,0.f,1.f)};
    }

    void RasterRenderer::CpuMark(RasterPlan& f, std::size_t stage)
    {
        static const bool cpuProfile = std::getenv("E999_FRAME_PROFILE") != nullptr;
        static std::array<double,6> cpuSum{}; static unsigned cpuFrames = 0; static auto cpuStart = std::chrono::steady_clock::now();
        auto& cpuLast = f.cpuLast;
        if (!cpuProfile) return;
        const auto now = std::chrono::steady_clock::now();
        cpuSum[stage] += std::chrono::duration<double,std::milli>(now-cpuLast).count(); cpuLast = now;
        if (stage != cpuSum.size()-1) return;
        ++cpuFrames;
        if (now-cpuStart < std::chrono::seconds(2)) return;
        static const char* names[] = {"lod+occlusion","setup","shadows","camera","post","history"};
        std::cout << "[raster cpu] " << cpuFrames << " frames:";
        for (std::size_t i=0;i<cpuSum.size();++i) std::cout << ' ' << names[i] << ' ' << cpuSum[i]/cpuFrames;
        std::cout << " ms, draws " << m_DrawCount << ", lod objects " << m_LodCount << std::endl;
        cpuSum = {}; cpuFrames = 0; cpuStart = now;
    }

    void RasterRenderer::PlanVisibility(RasterPlan& f)
    {
        using namespace DirectX;
        const Scene& scene = f.scene;
        const XMFLOAT4X4& unjitteredViewProjection = f.unjitteredViewProjection;
        auto& lodSwap = f.lodSwap;
        auto& hidden = f.hidden;
        const auto& sceneObjects = scene.GetObjects();
        // A selected LOD replaces the object's mesh for this frame only, in place (copying the objects cost
        // ~13 ms per frame for 9000 parts); RasterPlan::LodSwap puts the originals back when the frame ends.
        m_LodCount = m_OcclusionCulled = 0;
        if (m_PreviousScene != &scene) m_LodHistory.clear();
        m_LodHistory.resize(sceneObjects.size());
        for (std::size_t i=0;i<sceneObjects.size();++i)
        {
            const auto& object=sceneObjects[i];
            if (!m_LodEnabled || m_ProbeCapture || object.lods.empty()) continue;
            const float diameter=VisibilityTiles::PixelDiameter(object,XMLoadFloat4x4(&unjitteredViewProjection),m_Width,m_Height);
            unsigned selected=0;
            float previousThreshold=std::numeric_limits<float>::infinity();
            for (unsigned j=0;j<object.lods.size();++j)
            {
                const auto& lod=object.lods[j];
                if (!lod.mesh || !std::isfinite(lod.maximumPixelDiameter) || lod.maximumPixelDiameter<=0 || lod.maximumPixelDiameter>=previousThreshold)
                    throw std::invalid_argument("LOD thresholds must be positive and strictly descending.");
                previousThreshold=lod.maximumPixelDiameter;
                const float threshold=lod.maximumPixelDiameter*(m_LodHistory[i]>=j+1 ? 1.15f : .85f);
                if (diameter<threshold) selected=j+1;
            }
            m_LodHistory[i]=selected;
            if (selected)
            {
                // The scene's objects are not const objects (Scene owns them); only this frame sees the swap.
                auto& target = const_cast<SceneObject&>(object);
                lodSwap.originals.emplace_back(&target, target.mesh);
                target.mesh = object.lods[selected-1].mesh;
                ++m_LodCount;
            }
        }
        const auto& frameObjects = sceneObjects;
        VisibilityTiles occlusion;
        hidden.assign(frameObjects.size(), false);
        if (m_OcclusionCulling && !m_ProbeCapture)
        {
            for (const auto& object:frameObjects) occlusion.Add(object,XMLoadFloat4x4(&unjitteredViewProjection));
            for (std::size_t i=0;i<frameObjects.size();++i)
            {
                hidden[i]=occlusion.Hidden(frameObjects[i],XMLoadFloat4x4(&unjitteredViewProjection),
                    2.f*VisibilityTiles::Width/std::max(1u,m_Width));
                if (hidden[i]) ++m_OcclusionCulled;
            }
        }
        for (std::size_t i=0;i<frameObjects.size();++i) if (frameObjects[i].hidden) hidden[i]=true;
    }

    void RasterRenderer::PlanView(RasterPlan& f)
    {
        using namespace DirectX;
        const Scene& scene = f.scene;
        const auto& frameObjects = f.frameObjects;
        const XMFLOAT4X4& unjitteredViewProjection = f.unjitteredViewProjection;
        const XMFLOAT3& cameraPosition = f.cameraPosition;
        XMFLOAT4X4& viewProjection = f.viewProjection;
        auto& cascades = f.cascades;
        auto& lightConstants = f.lightConstants;
        unsigned& nextShadowSlice = f.nextShadowSlice;
        if (m_PreviousScene != &scene || m_PreviousWorlds.size() != frameObjects.size()) ResetTaaHistory();
        if (m_MotionHistoryValid)
        {
            const float dx = cameraPosition.x - m_PreviousCamera.x;
            const float dy = cameraPosition.y - m_PreviousCamera.y;
            const float dz = cameraPosition.z - m_PreviousCamera.z;
            float matrixDifference = 0;
            const float* now = &unjitteredViewProjection._11;
            const float* old = &m_PreviousUnjittered._11;
            for (int i = 0; i < 16; ++i) matrixDifference = std::max(matrixDifference, std::abs(now[i] - old[i]));
            if (dx*dx + dy*dy + dz*dz > 1.0f || matrixDifference > 0.75f) ResetTaaHistory();
        }
        viewProjection = unjitteredViewProjection;
        if (m_TaaEnabled)
        {
            const auto halton = [](unsigned value, unsigned base)
            {
                float result = 0, factor = 1;
                while (value) { factor /= base; result += factor * (value % base); value /= base; }
                return result;
            };
            const unsigned index = m_TaaFrame % 8 + 1;
            XMFLOAT4X4 jitter;
            XMStoreFloat4x4(&jitter, XMMatrixIdentity());
            jitter._41 = (halton(index, 2) - 0.5f) * 2.0f / m_Width;
            jitter._42 = -(halton(index, 3) - 0.5f) * 2.0f / m_Height;
            f.jitterUv = {jitter._41 * .5f, jitter._42 * -.5f};
            XMStoreFloat4x4(&viewProjection, XMLoadFloat4x4(&unjitteredViewProjection) * XMLoadFloat4x4(&jitter));
        }
        // Fixed-size raster light table: the most important lights for this viewpoint.
        const auto& rasterLights = f.rasterLights = SelectImportantLights(scene.GetLights(), cameraPosition, Scene::MaxRasterLights);
        f.shadowPasses = 0;
        for (const Light* light : rasterLights)
            if (light->castsShadow && light->intensity > 0)
                f.shadowPasses += light->type == LightType::Point ? 6 : 1;

        const float splits[4] = {5.0f, 15.0f, 45.0f, 120.0f};
        const auto inverseCamera = XMMatrixInverse(nullptr, XMLoadFloat4x4(&unjitteredViewProjection));
        const auto lightView = XMMatrixLookToLH(XMVectorZero(), XMVectorSet(-m_SunDirection.x,-m_SunDirection.y,-m_SunDirection.z,0), std::abs(m_SunDirection.y)>0.99f ? XMVectorSet(0,0,1,0) : XMVectorSet(0,1,0,0));
        for (unsigned cascade = 0; cascade < 4; ++cascade)
        {
            const float start = cascade == 0 ? 0.1f : splits[cascade-1] - (splits[cascade-1] - (cascade == 1 ? 0.1f : splits[cascade-2])) * 0.15f;
            XMVECTOR corners[8];
            auto center = XMVectorZero();
            for (unsigned i = 0; i < 4; ++i)
            {
                const float x = (i & 1) ? 1.0f : -1.0f;
                const float y = (i & 2) ? 1.0f : -1.0f;
                const auto nearPoint = XMVector3TransformCoord(XMVectorSet(x,y,0,1), inverseCamera);
                const auto farPoint = XMVector3TransformCoord(XMVectorSet(x,y,1,1), inverseCamera);
                const float clipRange = Camera::FarPlane - Camera::NearPlane;
                corners[i] = XMVectorLerp(nearPoint, farPoint, (start-Camera::NearPlane)/clipRange);
                corners[i+4] = XMVectorLerp(nearPoint, farPoint, (splits[cascade]-Camera::NearPlane)/clipRange);
                center += corners[i] + corners[i+4];
            }
            center /= 8.0f;
            float radius = 0;
            for (const auto& corner : corners)
                radius = std::max(radius, XMVectorGetX(XMVector3Length(corner-center)));
            radius = std::ceil(radius * 16.0f) / 16.0f + 0.05f;
            // Far cascades snap their centre to 1/8 of the radius (and grow by 3/4 of that step so the
            // slice still fits): they then keep the same matrix, and their cached depth, while the camera
            // moves a few metres. Near cascades snap to texels.
            const float coarse = cascade >= 2 ? radius / 8.0f : 0.0f;
            radius += coarse * 0.75f;
            XMFLOAT3 lightCenter;
            XMStoreFloat3(&lightCenter, XMVector3TransformCoord(center, lightView));
            const float texel = 2.0f * radius / ShadowSize;
            const float grid = cascade >= 2 ? coarse : texel;
            lightCenter.x = std::floor(lightCenter.x / grid) * grid;
            lightCenter.y = std::floor(lightCenter.y / grid) * grid;
            lightCenter.z = std::floor(lightCenter.z / grid) * grid;
            const auto projection = XMMatrixOrthographicOffCenterLH(lightCenter.x-radius, lightCenter.x+radius,
                lightCenter.y-radius, lightCenter.y+radius, lightCenter.z-radius-100.0f, lightCenter.z+radius+100.0f);
            XMStoreFloat4x4(&cascades[cascade], lightView * projection);
        }
        f.lightViewProjection = cascades[0];
        auto& frameWorlds = f.frameWorlds;
        auto& frameNormals = f.frameNormals;
        frameWorlds.resize(frameObjects.size()); frameNormals.resize(frameObjects.size());
        ParallelChunks(frameObjects.size(), 1024, [&](std::size_t begin, std::size_t end, std::size_t)
        {
            for (std::size_t i = begin; i < end; ++i)
            {
                frameWorlds[i] = frameObjects[i].transform.GetMatrix();
                XMStoreFloat4x4(&frameNormals[i], XMMatrixTranspose(XMMatrixInverse(nullptr,XMLoadFloat4x4(&frameWorlds[i]))));
            }
        });
        m_DrawCount = m_CulledCount = 0;
        // Rain cover map: 96 m top-down depth around the camera (texel-snapped), shadow array slice 4.
        {constexpr float extent=96,range=300;const float step=extent/float(ShadowSize);const float cx=std::floor(cameraPosition.x/step)*step,cz=std::floor(cameraPosition.z/step)*step,top=std::floor(cameraPosition.y/4)*4+150;
        const auto view=XMMatrixLookAtLH(XMVectorSet(cx,top,cz,1),XMVectorSet(cx,top-1,cz,1),XMVectorSet(0,0,1,0));XMStoreFloat4x4(&m_RainMatrix,view*XMMatrixOrthographicLH(extent,extent,0,range));}
        if (m_DecalsEnabled)
            for (const auto& decal:scene.GetDecals())
            {
                if (!decal.enabled) continue;
                const auto world=decal.transform.GetMatrix();
                XMVECTOR determinant;
                const auto inverse=XMMatrixInverse(&determinant,XMLoadFloat4x4(&world));
                if (!std::isfinite(XMVectorGetX(determinant)) || std::abs(XMVectorGetX(determinant))<1e-8f)
                    throw std::invalid_argument("Decal projector must be invertible.");
                auto& gpu=lightConstants.decals[static_cast<unsigned>(lightConstants.decalCount.x++)];
                XMStoreFloat4x4(&gpu.worldToDecal,inverse);
                gpu.color=decal.color;
                gpu.settings={std::clamp(decal.roughness,0.045f,1.f),std::clamp(decal.metallic,0.f,1.f),float(decal.pattern),0};
            }
        static const auto aoKernel = []
        {
            std::array<XMFLOAT4,64> kernel{};
            for (unsigned i = 0; i < kernel.size(); ++i)
            {
                const float fraction = (i + .5f) / 64.0f;
                const float angle = i * 2.39996323f;
                const float value = (i + .5f) * .754877666f;
                const float z = .15f + .85f * (value - std::floor(value));
                const float r = std::sqrt(1-z*z);
                kernel[i] = {std::cos(angle)*r, std::sin(angle)*r, z, .15f+.85f*std::sqrt(fraction)};
            }
            return kernel;
        }();
        std::memcpy(lightConstants.aoKernel, aoKernel.data(), sizeof(lightConstants.aoKernel));
        std::memcpy(lightConstants.cascades, cascades, sizeof(cascades));
        lightConstants.splits = {splits[0], splits[1], splits[2], splits[3]};
        lightConstants.options = {m_CascadeDebug ? 1.0f : 0.0f, m_EnvironmentIntensity, m_SunIntensity, IsLocalReflectionEnabled() ? 1.0f : 0.0f};lightConstants.sunLight={m_SunDirection.x,m_SunDirection.y,m_SunDirection.z,0};lightConstants.sunTint={m_SunColor.x,m_SunColor.y,m_SunColor.z,1};lightConstants.bakedMinimum={m_BakedMinimum.x,m_BakedMinimum.y,m_BakedMinimum.z,0};lightConstants.bakedMaximum={m_BakedMaximum.x,m_BakedMaximum.y,m_BakedMaximum.z,m_BakedEnabled?1.f:0.f};lightConstants.bakedCells={float(m_BakedCells[0]),float(m_BakedCells[1]),float(m_BakedCells[2]),0};
        {const auto& w=m_Weather;lightConstants.rainMatrix=m_RainMatrix;lightConstants.weatherOptions={w.wetness,w.snowCover,w.rain,w.time};lightConstants.weatherFall={w.rain,w.snow,w.puddles,w.Active()?1.f:0.f};lightConstants.weatherLight={w.light.x,w.light.y,w.light.z,0};lightConstants.weatherLightning=w.lightning;}
        // Stains and the visible water (physics SurfaceEffects, shared through the scene).
        if(const auto* fx=scene.GetSurfaceEffects()){lightConstants.waterOptions={fx->waterHeight,fx->water?1.f:0.f,fx->time,fx->waves};lightConstants.waterArea=fx->waterArea;for(unsigned r=0;r<16;++r)lightConstants.waterRipples[r]=fx->ripples[r];
        lightConstants.stainOptions={float(fx->stainCount),fx->time,0,0};for(unsigned s=0;s<fx->stainCount;++s){lightConstants.stains[s]=fx->stains[s].centerRadius;lightConstants.stainColors[s]=fx->stains[s].colorTime;}}
        lightConstants.probePosition={m_ProbePosition.x,m_ProbePosition.y,m_ProbePosition.z,0};
        lightConstants.aoKernelOptions = {m_PrecomputedSsaoKernel ? 1.0f : 0.0f,static_cast<float>(m_SsaoSamples),static_cast<float>(m_SsrSteps),m_GtaoEnabled ? 1.f : 0.f};
        if(m_GtaoEnabled)
        {
            const unsigned slices=m_SsaoSamples>=32 ? 4 : 2;
            for(unsigned slice=0;slice<slices;++slice)
            {
                const float angle=(slice+.5f)/slices*XM_PI;
                lightConstants.aoKernel[slice]={std::cos(angle),std::sin(angle),.5f,0};
            }
        }
        lightConstants.probeMinimum={m_ProbeMinimum.x,m_ProbeMinimum.y,m_ProbeMinimum.z,0};
        lightConstants.probeMaximum={m_ProbeMaximum.x,m_ProbeMaximum.y,m_ProbeMaximum.z,0};
        lightConstants.fogColorDensity = {m_FogColor.x,m_FogColor.y,m_FogColor.z,m_FogEnabled ? m_FogDensity : 0.0f};
        lightConstants.fogHeight = {m_FogHeight,m_FogFalloff,200.0f,(m_VolumetricEnabled ? 1.0f : 0.0f) + (m_LocalVolumetricEnabled ? 2.0f : 0.0f)};
        lightConstants.fogDistance = {m_FogStart,m_FogTransition,m_Width>=3200 ? 4.f : 2.f,0};
        lightConstants.frameViewProjection = viewProjection;
        for (const Light* selected : rasterLights)
        {
            const Light& light = *selected;
            const float values[] = {light.position.x, light.position.y, light.position.z,
                light.color.x, light.color.y, light.color.z, light.intensity, light.range,
                light.direction.x, light.direction.y, light.direction.z, light.innerAngle, light.outerAngle};
            for (float value : values)
                if (!std::isfinite(value)) throw std::invalid_argument("Light values must be finite.");
            if (light.range <= 0 || light.intensity < 0 || light.color.x < 0 || light.color.y < 0 || light.color.z < 0)
                throw std::invalid_argument("Invalid light range, intensity or color.");
            if (light.type != LightType::Point && light.type != LightType::Spot)
                throw std::invalid_argument("Unknown light type.");
            XMFLOAT3 direction{0, 0, 1};
            if (light.type == LightType::Spot)
            {
                const auto d = XMLoadFloat3(&light.direction);
                if (XMVectorGetX(XMVector3LengthSq(d)) < 0.000001f || light.innerAngle < 0
                    || light.outerAngle <= light.innerAngle || light.outerAngle >= 90)
                    throw std::invalid_argument("Invalid spotlight direction or cone.");
                XMStoreFloat3(&direction, XMVector3Normalize(d));
            }
            auto& output = lightConstants.lights[static_cast<std::size_t>(lightConstants.count.x++)];
            output.positionRange = {light.position.x, light.position.y, light.position.z, light.range};
            output.colorIntensity = {light.color.x, light.color.y, light.color.z, light.intensity};
            output.directionInner = {direction.x, direction.y, direction.z, std::cos(XMConvertToRadians(light.innerAngle))};
            output.outerType = {std::cos(XMConvertToRadians(light.outerAngle)), light.type == LightType::Spot ? 1.0f : 0.0f, 0, 0};
            if (light.castsShadow && light.intensity > 0)
            {
                const unsigned faces = light.type == LightType::Point ? 6 : 1;
                output.outerType.z = static_cast<float>(nextShadowSlice);
                output.outerType.w = static_cast<float>(faces);
                const XMFLOAT3 directions[6] = {{1,0,0},{-1,0,0},{0,1,0},{0,-1,0},{0,0,1},{0,0,-1}};
                const XMFLOAT3 ups[6] = {{0,1,0},{0,1,0},{0,0,-1},{0,0,1},{0,1,0},{0,1,0}};
                const auto projection = XMMatrixPerspectiveFovLH(light.type == LightType::Point
                    ? XM_PIDIV2 : XMConvertToRadians(light.outerAngle * 2), 1, std::min(0.05f, light.range * 0.01f), light.range);
                for (unsigned face = 0; face < faces; ++face)
                {
                    const auto forward = XMLoadFloat3(light.type == LightType::Point ? &directions[face] : &direction);
                    const auto up = light.type == LightType::Point ? XMLoadFloat3(&ups[face])
                        : (std::abs(direction.y) > 0.95f ? XMVectorSet(0,0,1,0) : XMVectorSet(0,1,0,0));
                    XMStoreFloat4x4(&lightConstants.matrices[nextShadowSlice++],
                        XMMatrixLookToLH(XMLoadFloat3(&light.position), forward, up) * projection);
                }
            }
        }
        // Projected decals: slots follow the scene decal index (map descriptors are written per index, not per drawn decal).
        const auto& decals = scene.GetProjectedDecals();
        unsigned count = 0;
        for (std::size_t i = 0; i < decals.size() && count < Scene::MaxProjectedDecals; ++i)
        {
            const auto& source = decals[i];
            const auto world = XMLoadFloat4x4(&source.world);
            XMVECTOR determinant;
            const auto inverse = XMMatrixInverse(&determinant, world);
            if (std::abs(XMVectorGetX(determinant)) < 1e-12f) continue;
            XMFLOAT4X4 m;
            XMStoreFloat4x4(&m, XMMatrixTranspose(inverse));
            auto& d = f.projectedDecals.decals[count++];
            d.rows[0] = {m._11, m._12, m._13, m._14}; d.rows[1] = {m._21, m._22, m._23, m._24}; d.rows[2] = {m._31, m._32, m._33, m._34};
            d.color = source.color;
            d.material = {source.roughness, source.metallic, source.normalStrength, std::clamp(source.fade, .001f, .5f)};
            d.textures = {source.albedoTexture && i * 2 < DecalMapDescriptors ? unsigned(i * 2) : ~0u, source.normalTexture && i * 2 + 1 < DecalMapDescriptors ? unsigned(i * 2 + 1) : ~0u, 0, 0};
            XMStoreFloat4(&d.axisU, XMVector3Normalize(world.r[0]));
            XMStoreFloat4(&d.axisV, XMVector3Normalize(world.r[2]));
        }
        f.projectedDecals.count = {float(count), 0, 0, 0};
        f.projectedDecalCount = count;
    }
}
