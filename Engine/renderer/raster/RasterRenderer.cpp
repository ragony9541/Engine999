// API-neutral raster renderer: settings and the CPU half of a frame (RasterRenderer.h).
#include "RasterRenderer.h"
#include "Engine/renderer/scene/Camera.h"
#include "Engine/renderer/scene/Light.h"
#include "Engine/renderer/scene/Visibility.h"
#include "Engine/core/Parallel.h"
#include "Engine/renderer/resources/Mesh.h"
#include "Engine/world/Particles.h"
#include "Engine/renderer/resources/HdrImage.h"
#include <algorithm>
#include <cmath>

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

    namespace
    {
        // Cube array slot of a grid node (its index modulo the grid size, so a moving window reuses slots in place).
        unsigned ProbeGridSlotOf(const DirectX::XMINT3& node)
        {
            const auto wrap = [](int value, int size) { return unsigned(((value % size) + size) % size); };
            return wrap(node.x, ProbeGridX) + ProbeGridX * (wrap(node.y, ProbeGridY) + ProbeGridY * wrap(node.z, ProbeGridZ));
        }
        DirectX::XMFLOAT3 ProbeGridPosition(const DirectX::XMINT3& node)
        {
            return {node.x * ProbeGridSpacing[0], node.y * ProbeGridSpacing[1] + ProbeGridLift, node.z * ProbeGridSpacing[2]};
        }
        bool SameNode(const DirectX::XMINT3& a, const DirectX::XMINT3& b) { return a.x == b.x && a.y == b.y && a.z == b.z; }
    }

    unsigned RasterRenderer::GetProbeGridReady() const
    {
        unsigned ready = 0;
        if (!m_GridPlaced) return 0;
        for (int z = 0; z < ProbeGridZ; ++z) for (int y = 0; y < ProbeGridY; ++y) for (int x = 0; x < ProbeGridX; ++x)
        {
            const DirectX::XMINT3 node{m_GridBase.x + x, m_GridBase.y + y, m_GridBase.z + z};
            const auto& slot = m_GridSlots[ProbeGridSlotOf(node)];
            if (slot.valid && SameNode(slot.node, node)) ++ready;
        }
        return ready;
    }

    void RasterRenderer::UpdateProbeGrid(const GraphicsDevice& device, const Scene& scene, const DirectX::XMFLOAT3& camera)
    {
        if (!ProbeGridActive() || !std::isfinite(camera.x) || !std::isfinite(camera.y) || !std::isfinite(camera.z)) return;
        ++m_GridFrame;
        // Window: two cells each side horizontally, one layer below the camera's and one above. It moves only once the
        // camera is 0.75 cells off its centre, so standing on a cell border does not recapture a slab every frame.
        const float cx = camera.x / ProbeGridSpacing[0], cy = (camera.y - ProbeGridLift) / ProbeGridSpacing[1], cz = camera.z / ProbeGridSpacing[2];
        const auto clampCell = [](float v) { return int(std::clamp(v, -1e6f, 1e6f)); };
        if (!m_GridPlaced || std::abs(cx - float(m_GridBase.x + 2)) > .75f) m_GridBase.x = clampCell(std::round(cx)) - 2;
        if (!m_GridPlaced || cy < float(m_GridBase.y) + .75f || cy > float(m_GridBase.y) + 2.25f) m_GridBase.y = clampCell(std::floor(cy)) - 1;
        if (!m_GridPlaced || std::abs(cz - float(m_GridBase.z + 2)) > .75f) m_GridBase.z = clampCell(std::round(cz)) - 2;
        m_GridPlaced = true;
        const auto inWindow = [&](const DirectX::XMINT3& n) { return n.x >= m_GridBase.x && n.x < m_GridBase.x + ProbeGridX && n.y >= m_GridBase.y
            && n.y < m_GridBase.y + ProbeGridY && n.z >= m_GridBase.z && n.z < m_GridBase.z + ProbeGridZ; };
        if (m_GridSlot >= 0 && !inWindow(m_GridNode)) m_GridSlot = -1; // left the window half captured
        // Lighting or scene changes make every captured probe stale (it stays in use until recaptured).
        {
            const auto& w = m_Weather;
            const std::array<float, 14> lighting{m_SunDirection.x, m_SunDirection.y, m_SunDirection.z, m_SunColor.x, m_SunColor.y, m_SunColor.z,
                m_EnvironmentIntensity, m_SunIntensity, m_BakedEnabled ? 1.f : 0.f, m_BakedMinimum.x + m_BakedMaximum.y, w.wetness, w.snowCover, m_NightStars,
                IsHdriEnabled() ? 1.f : 0.f};
            bool changed = scene.GetObjects().size() != m_GridObjects;
            for (std::size_t i = 0; i < lighting.size() && !changed; ++i) changed = std::abs(lighting[i] - m_GridLighting[i]) > 1e-3f * std::max(1.f, std::abs(lighting[i]));
            if (changed) for (auto& slot : m_GridSlots) slot.stale = slot.valid;
            m_GridLighting = lighting; m_GridObjects = scene.GetObjects().size();
        }
        const auto start = std::chrono::steady_clock::now();
        for (unsigned faces = 0; faces < m_GridFaceBudget; )
        {
            const auto holds = [&](int slot) { return m_GridSlots[slot].valid && SameNode(m_GridSlots[slot].node, m_GridNode); };
            // The nearest node whose slot does not hold it yet; with none left, a stale probe (oldest first) one face every
            // other call. A recapture gives way to nodes not captured yet.
            bool select = m_GridSlot < 0;
            if (!select && holds(m_GridSlot))
            {
                if (faces > 0 || m_GridFrame % 2 != 0) break;
                for (int z = 0; z < ProbeGridZ && !select; ++z) for (int y = 0; y < ProbeGridY && !select; ++y) for (int x = 0; x < ProbeGridX && !select; ++x)
                {
                    const DirectX::XMINT3 node{m_GridBase.x + x, m_GridBase.y + y, m_GridBase.z + z};
                    const auto& slot = m_GridSlots[ProbeGridSlotOf(node)];
                    select = !(slot.valid && SameNode(slot.node, node));
                }
            }
            if (select)
            {
                float best = FLT_MAX; std::uint64_t oldest = UINT64_MAX; DirectX::XMINT3 refresh{};
                for (int z = 0; z < ProbeGridZ; ++z) for (int y = 0; y < ProbeGridY; ++y) for (int x = 0; x < ProbeGridX; ++x)
                {
                    const DirectX::XMINT3 node{m_GridBase.x + x, m_GridBase.y + y, m_GridBase.z + z};
                    const auto& slot = m_GridSlots[ProbeGridSlotOf(node)];
                    if (slot.valid && SameNode(slot.node, node)) { if (slot.stale && slot.frame < oldest) { oldest = slot.frame; refresh = node; } continue; }
                    const auto p = ProbeGridPosition(node);
                    const float d = (p.x - camera.x) * (p.x - camera.x) + (p.y - camera.y) * (p.y - camera.y) + (p.z - camera.z) * (p.z - camera.z);
                    if (d < best) { best = d; m_GridNode = node; }
                }
                if (best == FLT_MAX)
                {
                    if (faces > 0 || m_GridFrame % 2 != 0 || oldest == UINT64_MAX) break;
                    m_GridNode = refresh;
                }
                m_GridSlot = int(ProbeGridSlotOf(m_GridNode)); m_GridFace = 0;
            }
            CaptureProbeGridFace(device, scene, m_GridFace, ProbeGridPosition(m_GridNode));
            ++m_GridFaces; ++faces;
            if (++m_GridFace == 6)
            {
                FilterProbeGrid(unsigned(m_GridSlot));
                m_GridSlots[m_GridSlot] = {m_GridNode, true, false, m_GridFrame};
                m_GridSlot = -1;
            }
            if (m_GridTimeBudget > 0 && std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - start).count() > m_GridTimeBudget) break;
        }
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
            if (!m_LodEnabled || (m_ProbeCapture && !m_ProbeGridCapture) || object.lods.empty()) continue; // grid probes (96 px faces) take LODs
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
        if (m_OcclusionCulling && (!m_ProbeCapture || m_ProbeGridCapture))
        {
            for (const auto& object:frameObjects) occlusion.Add(object,XMLoadFloat4x4(&unjitteredViewProjection));
            for (std::size_t i=0;i<frameObjects.size();++i)
            {
                hidden[i]=occlusion.Hidden(frameObjects[i],XMLoadFloat4x4(&unjitteredViewProjection),
                    2.f*VisibilityTiles::Width/std::max(1u,m_Width));
                if (hidden[i]) ++m_OcclusionCulled;
            }
        }
        for (std::size_t i=0;i<frameObjects.size();++i) if (frameObjects[i].hidden || (m_ProbeGridCapture && !frameObjects[i].visibleInReflectionProbe)) hidden[i]=true;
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
            const float texel = 2.0f * radius / m_ShadowSize;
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
        {constexpr float extent=96,range=300;const float step=extent/float(m_ShadowSize);const float cx=std::floor(cameraPosition.x/step)*step,cz=std::floor(cameraPosition.z/step)*step,top=std::floor(cameraPosition.y/4)*4+150;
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
        // Hybrid tier: what the shaders trace this frame (nothing unless the backend's rays are ready); the noise turns
        // each frame only while TAA averages it.
        // The frame number also turns the soft-shadow (PCSS) taps.
        {const bool rays = HybridActive();
         lightConstants.hybridOptions = {(rays && m_HybridShadows ? 1.f : 0.f) + (GiActive() ? (ScreenGiActive() ? 6.f : 2.f) : 0.f), rays ? m_HybridAoRadius : 0.f, rays && m_HybridReflections ? 1.f : 0.f, m_TaaEnabled ? float(m_HybridSerial++ % 64u) : 0.f};}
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
        // Probe grid: window origin (base node position, w = on), spacing (w = last mip), base node index and the slots
        // that hold the node the window gives them.
        {lightConstants.probeGridOrigin = {}; lightConstants.probeGridMask = {};
         if (ProbeGridActive() && m_GridPlaced)
         {
             for (int z = 0; z < ProbeGridZ; ++z) for (int y = 0; y < ProbeGridY; ++y) for (int x = 0; x < ProbeGridX; ++x)
             {
                 const XMINT3 node{m_GridBase.x + x, m_GridBase.y + y, m_GridBase.z + z};
                 const unsigned index = ProbeGridSlotOf(node);
                 if (m_GridSlots[index].valid && SameNode(m_GridSlots[index].node, node))
                     (index < 32 ? lightConstants.probeGridMask.x : index < 64 ? lightConstants.probeGridMask.y : lightConstants.probeGridMask.z) |= 1u << (index % 32);
             }
             const auto origin = ProbeGridPosition(m_GridBase);
             const bool any = lightConstants.probeGridMask.x | lightConstants.probeGridMask.y | lightConstants.probeGridMask.z;
             lightConstants.probeGridOrigin = {origin.x, origin.y, origin.z, any ? 1.f : 0.f};
         }
         lightConstants.probeGridSpacing = {ProbeGridSpacing[0], ProbeGridSpacing[1], ProbeGridSpacing[2], float(ProbeGridMips - 1)};
         lightConstants.probeGridBase = {m_GridBase.x, m_GridBase.y, m_GridBase.z, 0};}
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

    void RasterRenderer::WriteObjectConstants(const RasterPlan& f, const SceneObject& object, std::size_t objectIndex, const DirectX::XMMATRIX& objectWorld,
        const DirectX::XMMATRIX& objectToClip, bool clothDraw, bool objectProbe, unsigned materialSlot, bool screenSpace, unsigned char* destination)
    {
        using namespace DirectX;
        const XMFLOAT3& cameraPosition = f.cameraPosition;
        const XMFLOAT4X4& viewProjection = f.viewProjection;
        const XMMATRIX lightViewProjection = XMLoadFloat4x4(&f.lightViewProjection);
        const auto& frameNormals = f.frameNormals;
        const auto& material = object.material;
        struct ObjectConstants
        {
            XMFLOAT4X4 transform;
            XMFLOAT4X4 normalTransform;
            XMFLOAT4X4 shadowTransform;
            XMFLOAT4X4 world;
            XMFLOAT4 baseColor;
            XMFLOAT4 textureSettings;
            XMFLOAT4 materialSettings;
            XMFLOAT4 cameraPosition;
            XMFLOAT4 glassSettings;
            XMFLOAT4X4 sceneViewProjection;
            XMFLOAT4 emissive;
            XMFLOAT4X4 previousWorldViewProjection;
            XMFLOAT4 subsurface;
            XMFLOAT4 wind;
            XMFLOAT4 characterSettings,morphWeights[3],previousMorphWeights[3];XMFLOAT4 mapSettings;XMFLOAT4 characterPadding[8];
        } constants;std::memset(&constants,0,768);
        static_assert(sizeof(ObjectConstants) == 768);
        XMStoreFloat4x4(&constants.transform, objectToClip);
        constants.normalTransform = frameNormals[objectIndex];
        XMStoreFloat4x4(&constants.shadowTransform, objectWorld * lightViewProjection);
        XMStoreFloat4x4(&constants.world, objectWorld);
        // Pixel shaders always have a valid profile record, including ordinary static draws.
        constants.characterSettings={float(material.characterType),material.characterType>=4?material.scatter:m_SubsurfaceEnabled?material.scatter:0.f,material.wetness,material.anisotropy};
        constants.mapSettings={std::clamp(material.occlusionStrength,0.f,1.f),std::isfinite(material.heightScale)?std::clamp(material.heightScale,0.f,.2f):0.f,0,0};
        constants.characterPadding[0].x=clothDraw?1.f:0.f; // cloth: vertex slot 2 holds the simulated vertices
        constants.characterPadding[0].y=material.characterType==4?std::clamp(material.outline,0.f,.02f):0.f; // toon outline width (m)
        constants.characterPadding[0].z=material.characterType==4&&material.toonFace?(material.toonFaceSdf&&material.heightTexture?2.f:1.f):0.f; // 2: face shadow map in the height slot
        constants.characterPadding[1]={material.sheerSkin.x,material.sheerSkin.y,material.sheerSkin.z,0}; // sheer fabric: skin colour under it
        constants.characterPadding[5]={float(material.detail),material.detailScale,std::clamp(material.detailStrength,0.f,1.f),0}; // procedural micro normal
        {// Layer lobes (Raster): [6] clear coat, coat roughness, sheen roughness, sheen colour (R8G8B8 bits); [7] anisotropy strength,
         // rotation, detail map repeats, detail map strength; [5].w wrinkle weight; [1].w layer map flags (1 coat, 2 sheen, 4 anisotropy, 8 detail, 16 wrinkle).
         UINT sheen=0;for(int c=0;c<3;++c)sheen|=UINT(std::lround(std::clamp((&material.sheenColor.x)[c],0.f,1.f)*255))<<(8*c);float sheenBits;std::memcpy(&sheenBits,&sheen,4);
         constants.characterPadding[6]={std::clamp(material.clearcoat,0.f,1.f),std::clamp(material.clearcoatRoughness,0.f,1.f),std::clamp(material.sheenRoughness,.07f,1.f),sheenBits};
         constants.characterPadding[7]={std::clamp(material.anisotropyStrength,0.f,1.f),std::isfinite(material.anisotropyRotation)?material.anisotropyRotation:0.f,std::clamp(material.detailMapScale,.01f,10000.f),std::clamp(material.detailMapStrength,0.f,1.f)};
         constants.characterPadding[5].w=std::clamp(material.wrinkleWeight,0.f,1.f);
         constants.characterPadding[1].w=float((material.coatTexture?1:0)|(material.sheenTexture?2:0)|(material.anisotropyTexture?4:0)|(material.detailTexture?8:0)|(material.wrinkleTexture?16:0)|(material.coatTexture&&material.coatNormal?32:0));}
        constants.characterPadding[0].w=material.characterType==4&&material.toonHair?1.f:0.f;if(material.characterType==4&&material.toonFace){constants.characterPadding[2]=material.faceCenter;constants.characterPadding[3]={material.faceForward.x,material.faceForward.y,material.faceForward.z,0};constants.characterPadding[4]={material.faceUp.x,material.faceUp.y,material.faceUp.z,0};}
        constants.baseColor = material.baseColor;
        constants.wind = {static_cast<float>(m_WindTime),
            static_cast<float>(m_MotionHistoryValid ? m_PreviousWindTime : m_WindTime),
            m_WindEnabled ? std::clamp(material.windStrength,0.0f,0.5f) : 0.0f, material.windPhase};
        constants.subsurface = {std::clamp(material.subsurfaceColor.x,0.0f,1.0f),
            std::clamp(material.subsurfaceColor.y,0.0f,1.0f), std::clamp(material.subsurfaceColor.z,0.0f,1.0f),
            m_SubsurfaceEnabled ? std::clamp(material.subsurfaceStrength,0.0f,1.0f) : 0.0f};
        const UINT textureFlags = (material.albedoTexture ? 1u : 0u) | (material.normalTexture ? 2u : 0u)
            | (material.roughnessTexture ? 4u : 0u) | (material.metallicTexture ? 8u : 0u) | (material.alphaMasked ? 16u : 0u) | (objectProbe ? 64u : 0u) | (object.receivesDecals ? 128u : 0u) | (material.characterType?1024u:0u) | (material.emissiveTexture?4096u:0u) | (material.occlusionTexture?8192u:0u) | (material.heightTexture&&material.heightScale>0?16384u:0u);
        constants.textureSettings = { material.uvScale.x, material.uvScale.y, static_cast<float>(textureFlags), screenSpace && m_SsaoEnabled ? 1.0f : 0.0f };
        if(screenSpace && m_DepthPrepassReuse && (m_SsaoEnabled || m_SsaoDebug || m_SsrEnabled) && !material.alphaBlend)
            constants.textureSettings.z=static_cast<float>(textureFlags|512u);
        constants.materialSettings = { std::clamp(material.roughness, 0.045f, 1.0f),
            std::clamp(material.metallic, 0.0f, 1.0f), std::max(0.0f, material.normalStrength), std::clamp(material.alphaCutoff, 0.001f, 1.0f) };
        constants.cameraPosition = { cameraPosition.x, cameraPosition.y, cameraPosition.z, 1 };
        constants.glassSettings = { std::clamp(material.indexOfRefraction, 1.0f, 2.5f),
            std::clamp(material.transmission, 0.0f, 1.0f), std::max(0.0f, material.thickness),
            (m_MotionHistoryValid && m_PreviousMeshes[objectIndex]!=object.mesh.get()) ? 2.0f : material.Transparent() ? 1.0f : 0.0f };
        constants.sceneViewProjection = viewProjection;
        constants.emissive = {material.emissiveColor.x, material.emissiveColor.y, material.emissiveColor.z, static_cast<float>(objectIndex+1)*(object.allowSelfReflection ? -1.0f : 1.0f)};
        const auto previousWorld = m_MotionHistoryValid ? XMLoadFloat4x4(&m_PreviousWorlds[objectIndex]) : objectWorld;
        const auto previousCamera = XMLoadFloat4x4(m_MotionHistoryValid ? &m_PreviousViewProjection : &viewProjection);
        XMStoreFloat4x4(&constants.previousWorldViewProjection, previousWorld * previousCamera);
        std::memcpy(&constants.characterPadding[3].w,&materialSlot,4); // material slot (D3D12 bindless table)
        std::memcpy(destination,&constants,sizeof(constants));
        if(object.skeleton){const auto bytes=object.skeleton->asset->bones.size()*sizeof(XMFLOAT4X4);std::memcpy(destination+768,object.skeleton->matrices.data(),bytes);const auto& previous=(m_MotionHistoryValid&&objectIndex<m_PreviousBones.size()&&m_PreviousMeshes[objectIndex]==object.mesh.get())?m_PreviousBones[objectIndex]:object.skeleton->matrices;std::memcpy(destination+768+256*sizeof(XMFLOAT4X4),previous.data(),bytes);std::memcpy(destination+768+512*sizeof(XMFLOAT4X4),object.skeleton->normalMatrices.data(),bytes);std::array<float,MaxMorphTargets> weights=object.morphDefaults;auto animated=object.skeleton->animatedMorphs.find(object.morphNode);if(animated!=object.skeleton->animatedMorphs.end())weights=animated->second;for(unsigned m=0;m<MaxMorphTargets;++m){auto override=object.skeleton->morphs.find(object.morphNames[m]);if(override!=object.skeleton->morphs.end())weights[m]=override->second;}std::memcpy(destination+528,weights.data(),MaxMorphTargets*4);auto previousMorph=objectIndex<m_PreviousMorphs.size()&&m_MotionHistoryValid&&m_PreviousMeshes[objectIndex]==object.mesh.get()?m_PreviousMorphs[objectIndex]:weights;std::memcpy(destination+576,previousMorph.data(),MaxMorphTargets*4);m_CurrentMorphs[objectIndex]=weights;}
    }

    void RasterRenderer::FinishHistory(RasterPlan& f)
    {
        const auto& frameObjects = f.frameObjects;
        m_PreviousWorlds.resize(frameObjects.size());
        m_PreviousMorphs=m_CurrentMorphs;m_PreviousMeshes.resize(frameObjects.size());m_PreviousBones.resize(frameObjects.size());
        for (std::size_t i = 0; i < frameObjects.size(); ++i)
        {
            m_PreviousWorlds[i] = f.frameWorlds[i];
            m_PreviousMeshes[i] = frameObjects[i].mesh.get();if(frameObjects[i].skeleton)m_PreviousBones[i]=frameObjects[i].skeleton->matrices;
        }
        m_PreviousViewProjection = f.viewProjection;
        m_PreviousJitterUv = f.jitterUv;
        m_PreviousUnjittered = f.unjitteredViewProjection;
        m_PreviousCamera = f.cameraPosition;
        m_PreviousScene = &f.scene;
        m_PreviousWindTime = m_WindTime;
        m_MotionHistoryValid = m_TaaEnabled || m_MotionDebug;
        m_TaaHistoryValid = m_TaaEnabled;
        if (m_TaaEnabled) ++m_TaaFrame;
    }

    std::uint64_t RasterRenderer::ShadowCasterSignature(const RasterPlan& f) const
    {
        const Scene& scene = f.scene;
        const auto& frameObjects = f.frameObjects;
        const auto& frameWorlds = f.frameWorlds;
        std::uint64_t casterSignature = 14695981039346656037ull;
        // Eight bytes per step (byte-wise FNV cost ~1 ms a frame on 9000 casters).
        const auto hashBytes = [&](const void* data, size_t size)
        {
            const auto* bytes=static_cast<const unsigned char*>(data);
            size_t i=0;
            for (;i+8<=size;i+=8) { std::uint64_t word; std::memcpy(&word,bytes+i,8); casterSignature=(casterSignature^word)*1099511628211ull; casterSignature^=casterSignature>>29; }
            for (;i<size;++i) { casterSignature^=bytes[i]; casterSignature*=1099511628211ull; }
        };
        const auto hashCaster = [&](const auto& value) { hashBytes(&value, sizeof(value)); };
        hashCaster(reinterpret_cast<std::uintptr_t>(&scene));
        for (size_t i=0;i<frameObjects.size();++i)
        {
            const auto& object=frameObjects[i];
            if (!object.castsShadow || object.hidden || object.material.glass) continue;
            const auto& material=object.material;
            hashCaster(i);
            hashCaster(reinterpret_cast<std::uintptr_t>(object.mesh.get()));
            hashCaster(frameWorlds[i]);
            hashCaster(material.doubleSided); hashCaster(material.AlphaTested());
            if (material.AlphaTested())
            {
                hashCaster(reinterpret_cast<std::uintptr_t>(material.albedoTexture.get()));
                hashCaster(material.baseColor.w); hashCaster(material.alphaCutoff); hashCaster(material.uvScale);
            }
            const float wind=m_WindEnabled ? material.windStrength : 0;
            hashCaster(wind);
            if (wind>0) { hashCaster(material.windPhase); hashCaster(m_WindTime); }
            if (object.cloth) hashCaster(object.cloth->revision);
            if (object.particles) hashCaster(object.particles->revision);
            if (object.skeleton)
            {
                hashBytes(object.skeleton->matrices.data(), object.skeleton->matrices.size()*sizeof(object.skeleton->matrices[0]));
                for (const auto& [name,weight] : object.skeleton->morphs) hashCaster(weight);
                for (const auto& [node,weights] : object.skeleton->animatedMorphs) hashBytes(weights.data(), sizeof(weights));
            }
        }
        return casterSignature;
    }

    void RasterRenderer::AdaptExposure(float* samples, std::size_t count, float deltaTime)
    {
        if (!m_AutoExposure || count < 10) return;
        const std::size_t first = count / 10, last = count * 9 / 10;
        std::nth_element(samples, samples + first, samples + count);
        std::nth_element(samples + first, samples + last, samples + count);
        float sum = 0;
        for (std::size_t i = first; i < last; ++i) sum += samples[i];
        const float target = std::clamp(std::log2(0.18f) - sum / static_cast<float>(last - first), -6.0f, 6.0f);
        const float speed = target < m_ExposureEV ? 3.0f : 1.0f;
        m_ExposureEV += (target - m_ExposureEV) * (1.0f - std::exp(-speed * deltaTime));
    }

    std::uint64_t RasterRenderer::PlanDeformedStreams(const std::vector<SceneObject>& objects, std::vector<DeformedStream>& streams)
    {
        streams.assign(objects.size(), DeformedStream{});
        std::uint64_t bytes = 0;
        for (std::size_t i = 0; i < objects.size(); ++i)
        {
            const auto& o = objects[i];
            if (!o.mesh) continue;
            const std::size_t meshVertices = o.mesh->GetVertexCount();
            auto& stream = streams[i];
            if (o.cloth)
            {
                // Cloth (P5): one simulated vertex per mesh vertex.
                const auto& c = *o.cloth;
                if (c.positions.empty() || c.positions.size() != meshVertices || c.normals.size() != c.positions.size()) continue;
                stream.vertices = static_cast<unsigned>(c.positions.size());
                stream.indices = static_cast<unsigned>(c.indices.size());
            }
            else if (o.particles)
            {
                // Particle clouds (water, blood, sand): the template mesh holds six vertices per particle slot.
                const auto& c = *o.particles;
                const std::size_t count = std::size_t(c.settings.capacity) * 6;
                if (!count || meshVertices != count || c.positions.size() != c.settings.capacity || c.previous.size() != c.settings.capacity) continue;
                stream.vertices = static_cast<unsigned>(count);
            }
            else continue;
            stream.offset = bytes;
            bytes += std::uint64_t(stream.vertices) * 28 + std::uint64_t(stream.indices) * 4;
        }
        return bytes;
    }

    void RasterRenderer::PackDeformedStreams(const std::vector<SceneObject>& objects, const std::vector<DeformedStream>& streams, unsigned char* destination)
    {
        // Octahedral normals of the six axes (particle octahedra).
        static const float axes[6][3]{{1,0,0},{-1,0,0},{0,1,0},{0,-1,0},{0,0,1},{0,0,-1}};
        static const std::uint32_t octa[6]{0x8000FFFFu, 0x80000000u, 0xFFFF8000u, 0x00008000u, 0x80008000u, 0xFFFFFFFFu};
        for (std::size_t i = 0; i < objects.size(); ++i)
        {
            const auto& stream = streams[i];
            if (!stream.vertices) continue;
            const auto& o = objects[i];
            unsigned char* base = destination + stream.offset;
            float* previous = reinterpret_cast<float*>(base + std::size_t(stream.vertices) * 16);
            if (!o.cloth)
            {
                const auto& c = *o.particles;
                const float r = c.settings.radius;
                auto* out = reinterpret_cast<float*>(base);
                for (std::size_t p = 0; p < c.settings.capacity; ++p)
                {
                    const auto& q = c.positions[p];
                    const auto& b = c.previous[p];
                    const float k = q.w > 0 ? r : 0.f; // free slots collapse to a point
                    for (int v = 0; v < 6; ++v)
                    {
                        float* x = out + (p * 6 + v) * 4;
                        x[0] = q.x + axes[v][0] * k; x[1] = q.y + axes[v][1] * k; x[2] = q.z + axes[v][2] * k;
                        std::memcpy(x + 3, &octa[v], 4);
                        float* y = previous + (p * 6 + v) * 3;
                        y[0] = b.x + axes[v][0] * k; y[1] = b.y + axes[v][1] * k; y[2] = b.z + axes[v][2] * k;
                    }
                }
                continue;
            }
            const auto& c = *o.cloth;
            auto* out = reinterpret_cast<std::uint32_t*>(base);
            const auto q16 = [](float f) { return std::uint32_t(std::lround((std::clamp(f, -1.f, 1.f) * .5f + .5f) * 65535.f)); };
            for (std::size_t v = 0; v < c.positions.size(); ++v, out += 4)
            {
                const auto& p = c.positions[v];
                const auto& n = c.normals[v];
                std::memcpy(out, &p, 12);
                // Octahedral normal, 16 bits per axis.
                const float sum = std::abs(n.x) + std::abs(n.y) + std::abs(n.z);
                float ox = sum > 0 ? n.x / sum : 0, oy = sum > 0 ? n.y / sum : 0;
                if (n.z < 0)
                {
                    const float tx = (1 - std::abs(oy)) * (ox >= 0 ? 1.f : -1.f), ty = (1 - std::abs(ox)) * (oy >= 0 ? 1.f : -1.f);
                    ox = tx; oy = ty;
                }
                out[3] = q16(ox) | (q16(oy) << 16);
            }
            const bool history = c.previous.size() == c.positions.size();
            for (std::size_t v = 0; v < c.positions.size(); ++v)
            {
                const auto& q = history ? c.previous[v] : c.positions[v];
                previous[3 * v] = q.x; previous[3 * v + 1] = q.y; previous[3 * v + 2] = q.z;
            }
            // Torn cloth: its own index list (torn triangles degenerate, so counts and order match the mesh).
            if (stream.indices) std::memcpy(base + std::size_t(stream.vertices) * 28, c.indices.data(), std::size_t(stream.indices) * 4);
        }
    }

    DirectX::XMMATRIX RasterRenderer::ProbeFaceView(const DirectX::XMFLOAT3& position, unsigned face)
    {
        using namespace DirectX;
        static const XMFLOAT3 directions[] = {{1,0,0},{-1,0,0},{0,1,0},{0,-1,0},{0,0,1},{0,0,-1}};
        static const XMFLOAT3 ups[] = {{0,1,0},{0,1,0},{0,0,-1},{0,0,1},{0,1,0},{0,1,0}};
        return XMMatrixLookToLH(XMLoadFloat3(&position), XMLoadFloat3(&directions[face]), XMLoadFloat3(&ups[face]));
    }

    void RasterRenderer::CubeFacesToPanorama(const std::array<std::vector<float>, 6>& faces, unsigned size, HdrImage& panorama)
    {
        using namespace DirectX;
        panorama.width = 1024; panorama.height = 512; panorama.pixels.assign(1024 * 512 * 3, 0.0f);
        for (int y = 0; y < panorama.height; ++y)
            for (int x = 0; x < panorama.width; ++x)
            {
                const float theta = (y + .5f) / panorama.height * XM_PI, phi = ((x + .5f) / panorama.width - .5f) * XM_2PI;
                const float dx = std::sin(theta) * std::cos(phi), dy = std::cos(theta), dz = std::sin(theta) * std::sin(phi);
                const float ax = std::abs(dx), ay = std::abs(dy), az = std::abs(dz);
                float u, v; unsigned face;
                if (ax >= ay && ax >= az) { face = dx > 0 ? 0 : 1; u = (dx > 0 ? -dz : dz) / ax; v = -dy / ax; }
                else if (ay >= az) { face = dy > 0 ? 2 : 3; u = dx / ay; v = (dy > 0 ? dz : -dz) / ay; }
                else { face = dz > 0 ? 4 : 5; u = (dz > 0 ? dx : -dx) / az; v = -dy / az; }
                const float fx = std::clamp((u * .5f + .5f) * size - .5f, 0.f, float(size - 1)), fy = std::clamp((v * .5f + .5f) * size - .5f, 0.f, float(size - 1));
                const unsigned x0 = unsigned(fx), y0 = unsigned(fy), x1 = std::min(x0 + 1, size - 1), y1 = std::min(y0 + 1, size - 1);
                const float tx = fx - x0, ty = fy - y0;
                const auto& f = faces[face];
                for (unsigned c = 0; c < 3; ++c)
                    panorama.pixels[(std::size_t(y) * panorama.width + x) * 3 + c] =
                        ((1 - tx) * f[(y0 * size + x0) * 3 + c] + tx * f[(y0 * size + x1) * 3 + c]) * (1 - ty) +
                        ((1 - tx) * f[(y1 * size + x0) * 3 + c] + tx * f[(y1 * size + x1) * 3 + c]) * ty;
            }
    }}
