// Raster frame preparation: LOD, CPU visibility, cascades, lights, constant and argument buffers.
// D3D12Pipeline::DrawScene, split by pass (D3D12RasterFrame.h holds the frame's shared state).
#include "RasterShader.h"
#include "D3D12Pipeline.h"
#include "D3D12CommandContext.h"
#include "Engine/renderer/scene/Visibility.h"
#include "Engine/renderer/resources/Mesh.h"
#include "Engine/renderer/resources/Texture.h"
#include "Engine/world/Scene.h"
#include "Engine/renderer/scene/Camera.h"
#include "Engine/core/Log.h"
#include "Engine/core/Parallel.h"

#include <DirectXMath.h>
#include <d3dcompiler.h>
#include <cstddef>
#include <filesystem>
#include <stdexcept>
#include <string>
#include <cstring>
#include <algorithm>
#include <cmath>
#include <cfloat>
#include <functional>
#include <sstream>
#include <iomanip>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <iostream>
#include "D3D12RasterFrame.h"

namespace e999
{
    void D3D12Pipeline::PrepareFrame(RasterFrame& f)
    {
        using namespace DirectX;
        ID3D12Resource* const backBuffer = f.backBuffer;
        const Scene& scene = f.scene;
        const XMFLOAT4X4& unjitteredViewProjection = f.unjitteredViewProjection;
        const XMFLOAT3& cameraPosition = f.cameraPosition;
        auto& lodSwap = f.lodSwap;
        auto& hidden = f.hidden;
        XMFLOAT4X4& viewProjection = f.viewProjection;
        XMFLOAT2& jitterUv = f.jitterUv;
        auto& cascades = f.cascades;
        auto& frameWorlds = f.frameWorlds;
        auto& frameNormals = f.frameNormals;
        auto& commandLimit = f.commandLimit;
        auto& lightConstants = f.lightConstants;
        UINT& nextShadowSlice = f.nextShadowSlice;
        using DrawCommand = RasterFrame::DrawCommand;
        const auto cpuMark = [&](size_t stage) { CpuMark(f, stage); };
        const auto mark = [&](UINT index) { Mark(f, index); };
        const auto transition = [&](ID3D12Resource* resource, D3D12_RESOURCE_STATES before, D3D12_RESOURCE_STATES after) { Transition(f.list, resource, before, after); };
        const auto& sceneObjects = scene.GetObjects();
        // A selected LOD replaces the object's mesh for this frame only, in place (copying the objects cost
        // ~13 ms per frame for 9000 parts); RasterFrame::LodSwap puts the originals back when the frame ends.
        m_LodCount = m_OcclusionCulled = 0;
        if (m_PreviousScene != &scene) m_LodHistory.clear();
        m_LodHistory.resize(sceneObjects.size());
        for (size_t i=0;i<sceneObjects.size();++i)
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
            for (size_t i=0;i<frameObjects.size();++i)
            {
                hidden[i]=occlusion.Hidden(frameObjects[i],XMLoadFloat4x4(&unjitteredViewProjection),
                    2.f*VisibilityTiles::Width/std::max(1u,m_Width));
                if (hidden[i]) ++m_OcclusionCulled;
            }
        }
        for (size_t i=0;i<frameObjects.size();++i) if (frameObjects[i].hidden) hidden[i]=true;
        cpuMark(0);
        auto& retainedMeshes = m_FrameMeshes[m_ActiveFrame];
        retainedMeshes.clear();
        retainedMeshes.reserve(frameObjects.size());
        for (const auto& object : frameObjects) retainedMeshes.push_back(object.mesh);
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
            const auto halton = [](UINT value, UINT base)
            {
                float result = 0, factor = 1;
                while (value) { factor /= base; result += factor * (value % base); value /= base; }
                return result;
            };
            const UINT index = m_TaaFrame % 8 + 1;
            XMFLOAT4X4 jitter;
            XMStoreFloat4x4(&jitter, XMMatrixIdentity());
            jitter._41 = (halton(index, 2) - 0.5f) * 2.0f / m_Width;
            jitter._42 = -(halton(index, 3) - 0.5f) * 2.0f / m_Height;
            jitterUv = {jitter._41 * .5f, jitter._42 * -.5f};
            XMStoreFloat4x4(&viewProjection, XMLoadFloat4x4(&unjitteredViewProjection) * XMLoadFloat4x4(&jitter));
        }
        const auto targetDesc = backBuffer->GetDesc();
        if (targetDesc.Width != m_Width || targetDesc.Height != m_Height)
            throw std::invalid_argument("Scene target dimensions do not match the HDR buffer.");
        const bool gpuTiming=f.gpuTiming=m_GpuProfiling || m_AutoTiming || (m_DynamicProbeEnabled && m_DynamicProbeFrameBudget>0);
        if (gpuTiming && !m_TimestampHeap)
        {
            D3D12_QUERY_HEAP_DESC query{};
            query.Type = D3D12_QUERY_HEAP_TYPE_TIMESTAMP;
            query.Count = 13;
            Check(m_Device->CreateQueryHeap(&query,IID_PPV_ARGS(m_TimestampHeap.GetAddressOf())), "Timestamp heap failed.");
            D3D12_HEAP_PROPERTIES heap{};
            heap.Type = D3D12_HEAP_TYPE_READBACK;
            D3D12_RESOURCE_DESC buffer{};
            buffer.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
            buffer.Width = 13*sizeof(UINT64);
            buffer.Height = buffer.DepthOrArraySize = buffer.MipLevels = 1;
            buffer.SampleDesc.Count = 1;
            buffer.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
            Check(m_Device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&buffer,D3D12_RESOURCE_STATE_COPY_DEST,
                nullptr,IID_PPV_ARGS(m_TimestampReadback.GetAddressOf())), "Timestamp readback failed.");
        }
        mark(0);
        const auto hdrRtv = f.hdrRtv = m_HdrRtvHeap->GetCPUDescriptorHandleForHeapStart();
        transition(m_HdrColor.Get(), D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_RENDER_TARGET);
        if (m_SsrEnabled) EnsureReflectionTargets();
        PrepareTextureDescriptors(scene);
        m_CurrentMorphs.resize(scene.GetObjects().size());UINT64 objectBytes=0;for(auto& object:scene.GetObjects())objectBytes+=object.skeleton?50176:768;/* 768 + 3 x 256 bones, 256-aligned */
        // Fixed-size raster light table: the most important lights for this viewpoint.
        const auto& rasterLights = f.rasterLights = SelectImportantLights(scene.GetLights(), cameraPosition, Scene::MaxRasterLights);
        UINT shadowPasses = 0;
        for (const Light* light : rasterLights)
            if (light->castsShadow && light->intensity > 0)
                shadowPasses += light->type == LightType::Point ? 6 : 1;
        const UINT64 requiredBytes = std::max<UINT64>(768, objectBytes * (8 + shadowPasses));
        if (m_ObjectConstantCapacity < requiredBytes)
        {
            D3D12_HEAP_PROPERTIES heap{};
            heap.Type = D3D12_HEAP_TYPE_UPLOAD;
            heap.CreationNodeMask = heap.VisibleNodeMask = 1;
            D3D12_RESOURCE_DESC desc{};
            desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
            desc.Width = requiredBytes;
            desc.Height = 1;
            desc.DepthOrArraySize = desc.MipLevels = 1;
            desc.SampleDesc.Count = 1;
            desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
            Check(m_Device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc,
                D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(m_ObjectConstants.ReleaseAndGetAddressOf())),
                "Object constant buffer creation failed.");
            const D3D12_RANGE readRange{ 0, 0 };
            void* mapped = nullptr;
            Check(m_ObjectConstants->Map(0, &readRange, &mapped), "Object constant buffer map failed.");
            m_ObjectConstantData = static_cast<unsigned char*>(mapped);
            m_ObjectConstantCapacity = requiredBytes;
        }

        const float splits[4] = {5.0f, 15.0f, 45.0f, 120.0f};
        const auto inverseCamera = XMMatrixInverse(nullptr, XMLoadFloat4x4(&unjitteredViewProjection));
        const auto lightView = XMMatrixLookToLH(XMVectorZero(), XMVectorSet(-m_SunDirection.x,-m_SunDirection.y,-m_SunDirection.z,0), std::abs(m_SunDirection.y)>0.99f ? XMVectorSet(0,0,1,0) : XMVectorSet(0,1,0,0));
        for (UINT cascade = 0; cascade < 4; ++cascade)
        {
            const float start = cascade == 0 ? 0.1f : splits[cascade-1] - (splits[cascade-1] - (cascade == 1 ? 0.1f : splits[cascade-2])) * 0.15f;
            XMVECTOR corners[8];
            auto center = XMVectorZero();
            for (UINT i = 0; i < 4; ++i)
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
        frameWorlds.resize(frameObjects.size()); frameNormals.resize(frameObjects.size());
        ParallelChunks(frameObjects.size(), 1024, [&](size_t begin, size_t end, size_t)
        {
            for (size_t i = begin; i < end; ++i)
            {
                frameWorlds[i] = frameObjects[i].transform.GetMatrix();
                XMStoreFloat4x4(&frameNormals[i], XMMatrixTranspose(XMMatrixInverse(nullptr,XMLoadFloat4x4(&frameWorlds[i]))));
            }
        });
        // Cloth (P5): simulated vertices of cloth parts go to one upload buffer each frame, drawn through vertex slot 2.
        m_ClothViews.assign(frameObjects.size(),D3D12_VERTEX_BUFFER_VIEW{});m_ClothPreviousViews.assign(frameObjects.size(),D3D12_VERTEX_BUFFER_VIEW{});m_ClothIndexViews.assign(frameObjects.size(),D3D12_INDEX_BUFFER_VIEW{});{UINT64 clothBytes=0;const auto clothFits=[](const SceneObject& o){if(!o.cloth||!o.mesh)return false;const auto view=o.mesh->GetVertexView();return view.StrideInBytes&&o.cloth->positions.size()==view.SizeInBytes/view.StrideInBytes&&o.cloth->normals.size()==o.cloth->positions.size();};
        // Particle clouds (water, blood, sand) use the same stream: each live particle becomes an octahedron of its radius.
        const auto particlesFit=[](const SceneObject& o){if(!o.particles||!o.mesh||o.cloth)return false;const auto view=o.mesh->GetVertexView();const auto& c=*o.particles;return view.StrideInBytes&&size_t(view.SizeInBytes/view.StrideInBytes)==size_t(c.settings.capacity)*6&&c.positions.size()==c.settings.capacity&&c.previous.size()==c.settings.capacity;};
        for(auto& o:frameObjects){if(clothFits(o))clothBytes+=o.cloth->positions.size()*28+o.cloth->indices.size()*4;else if(particlesFit(o))clothBytes+=UINT64(o.particles->settings.capacity)*6*28;}
        if(clothBytes){if(m_ClothCapacity<clothBytes){D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_UPLOAD;heap.CreationNodeMask=heap.VisibleNodeMask=1;D3D12_RESOURCE_DESC desc{};desc.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;desc.Width=clothBytes*2;desc.Height=1;desc.DepthOrArraySize=desc.MipLevels=1;desc.SampleDesc.Count=1;desc.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;Check(m_Device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_GENERIC_READ,nullptr,IID_PPV_ARGS(m_ClothVertices.ReleaseAndGetAddressOf())),"Cloth vertex buffer creation failed.");const D3D12_RANGE none{0,0};void* mapped=nullptr;Check(m_ClothVertices->Map(0,&none,&mapped),"Cloth vertex buffer map failed.");m_ClothVertexData=static_cast<unsigned char*>(mapped);m_ClothCapacity=clothBytes*2;}
          UINT64 offset=0;for(size_t i=0;i<frameObjects.size();++i){const auto& o=frameObjects[i];
            if(particlesFit(o)){static const float axes[6][3]{{1,0,0},{-1,0,0},{0,1,0},{0,-1,0},{0,0,1},{0,0,-1}};static const std::uint32_t octa[6]{0x8000FFFFu,0x80000000u,0xFFFF8000u,0x00008000u,0x80008000u,0xFFFFFFFFu}; // octahedral normals of the six axes
            const auto& c=*o.particles;const float r=c.settings.radius;const size_t count=size_t(c.settings.capacity)*6;auto* out=reinterpret_cast<float*>(m_ClothVertexData+offset);auto* previous=reinterpret_cast<float*>(m_ClothVertexData+offset+count*16);
            for(size_t p=0;p<c.settings.capacity;++p){const auto& q=c.positions[p];const auto& b=c.previous[p];const float k=q.w>0?r:0.f; // free slots collapse to a point
            for(int v=0;v<6;++v){float* x=out+(p*6+v)*4;x[0]=q.x+axes[v][0]*k;x[1]=q.y+axes[v][1]*k;x[2]=q.z+axes[v][2]*k;std::memcpy(x+3,&octa[v],4);float* y=previous+(p*6+v)*3;y[0]=b.x+axes[v][0]*k;y[1]=b.y+axes[v][1]*k;y[2]=b.z+axes[v][2]*k;}}
            m_ClothViews[i]={m_ClothVertices->GetGPUVirtualAddress()+offset,UINT(count*16),16};m_ClothPreviousViews[i]={m_ClothVertices->GetGPUVirtualAddress()+offset+count*16,UINT(count*12),12};offset+=count*28;continue;}
            if(!clothFits(o))continue;const auto& c=*o.cloth;auto* out=reinterpret_cast<std::uint32_t*>(m_ClothVertexData+offset);for(size_t v=0;v<c.positions.size();++v,out+=4){const auto& p=c.positions[v];const auto& n=c.normals[v];std::memcpy(out,&p,12);/* octahedral normal, 16 bits per axis */const float sum=std::abs(n.x)+std::abs(n.y)+std::abs(n.z);float ox=sum>0?n.x/sum:0,oy=sum>0?n.y/sum:0;if(n.z<0){const float tx=(1-std::abs(oy))*(ox>=0?1.f:-1.f),ty=(1-std::abs(ox))*(oy>=0?1.f:-1.f);ox=tx;oy=ty;}const auto q16=[](float f){return std::uint32_t(std::lround((std::clamp(f,-1.f,1.f)*.5f+.5f)*65535.f));};out[3]=q16(ox)|(q16(oy)<<16);}
            /* previous positions (motion vectors) follow, bound in the morph slot 1 for cloth draws */{auto* previous=reinterpret_cast<float*>(m_ClothVertexData+offset+c.positions.size()*16);const bool history=c.previous.size()==c.positions.size();for(size_t v=0;v<c.positions.size();++v){const auto& q=history?c.previous[v]:c.positions[v];previous[3*v]=q.x;previous[3*v+1]=q.y;previous[3*v+2]=q.z;}}
            m_ClothViews[i]={m_ClothVertices->GetGPUVirtualAddress()+offset,UINT(c.positions.size()*16),16};m_ClothPreviousViews[i]={m_ClothVertices->GetGPUVirtualAddress()+offset+c.positions.size()*16,UINT(c.positions.size()*12),12};offset+=c.positions.size()*28;
            /* torn cloth: its own index list (torn triangles degenerate, so counts and order match the mesh) */if(!c.indices.empty()){std::memcpy(m_ClothVertexData+offset,c.indices.data(),c.indices.size()*4);m_ClothIndexViews[i]={m_ClothVertices->GetGPUVirtualAddress()+offset,UINT(c.indices.size()*4),DXGI_FORMAT_R32_UINT};offset+=c.indices.size()*4;}}}}
        m_DrawCount = m_CulledCount = 0;
        // Per-frame caches for the camera passes (motion, depth prepass, opaque, SSR, glass all use the
        // same jittered view-projection): visibility and the uploaded constants are computed once per
        // object, and unchanged pipeline / table / mesh bindings are skipped.
        f.cameraVisible.assign(frameObjects.size(), -1);
        f.cameraConstants.assign(frameObjects.size(), UINT64_MAX);
        // Bindless material maps: every draw binds the table at object 0's maps (shaders add the object's slot).
        f.materialMaps = m_ShadowSrvHeap->GetGPUDescriptorHandleForHeapStart();
        f.materialMaps.ptr += static_cast<UINT64>(m_SrvDescriptorSize) * 6;
        if (m_DrawSignature)
        {
            UINT64 bound = 0;
            for (const auto& object : frameObjects)
                bound += std::max<UINT64>(1, object.mesh ? object.mesh->GetClusters().size() : 0);
            // Four camera passes, four sun cascades, the rain cover map and the local shadow slices.
            commandLimit = bound * (9 + shadowPasses);
            // Each command slot: the 96-byte command in the first part, its 32-byte screen bounds (occlusion cull) in the second.
            const UINT64 bytes = std::max<UINT64>(commandLimit, 64) * (sizeof(DrawCommand) + 32);
            if (m_OcclusionCull) m_OcclusionCull->Reserve(commandLimit, frameObjects.size());
            if (m_DrawCommandCapacity < bytes)
            {
                D3D12_HEAP_PROPERTIES heap{};
                heap.Type = D3D12_HEAP_TYPE_UPLOAD;
                heap.CreationNodeMask = heap.VisibleNodeMask = 1;
                D3D12_RESOURCE_DESC desc{};
                desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
                desc.Width = (bytes + bytes / 4) / (sizeof(DrawCommand) + 32) * (sizeof(DrawCommand) + 32);
                desc.Height = 1;
                desc.DepthOrArraySize = desc.MipLevels = 1;
                desc.SampleDesc.Count = 1;
                desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
                Check(m_Device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc,
                    D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(m_DrawCommands.ReleaseAndGetAddressOf())),
                    "Indirect draw buffer creation failed.");
                const D3D12_RANGE none{0, 0};
                void* mapped = nullptr;
                Check(m_DrawCommands->Map(0, &none, &mapped), "Indirect draw buffer map failed.");
                m_DrawCommandData = static_cast<unsigned char*>(mapped);
                m_DrawCommandCapacity = desc.Width;
            }
        }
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
        lightConstants.options = {m_CascadeDebug ? 1.0f : 0.0f, m_EnvironmentIntensity, m_SunIntensity, m_Environment.IsLocalEnabled() ? 1.0f : 0.0f};lightConstants.sunLight={m_SunDirection.x,m_SunDirection.y,m_SunDirection.z,0};lightConstants.sunTint={m_SunColor.x,m_SunColor.y,m_SunColor.z,1};lightConstants.bakedMinimum={m_BakedMinimum.x,m_BakedMinimum.y,m_BakedMinimum.z,0};lightConstants.bakedMaximum={m_BakedMaximum.x,m_BakedMaximum.y,m_BakedMaximum.z,m_BakedEnabled?1.f:0.f};lightConstants.bakedCells={float(m_BakedCells[0]),float(m_BakedCells[1]),float(m_BakedCells[2]),0};
        {const auto& w=m_Weather;lightConstants.rainMatrix=m_RainMatrix;lightConstants.weatherOptions={w.wetness,w.snowCover,w.rain,w.time};lightConstants.weatherFall={w.rain,w.snow,w.puddles,w.Active()?1.f:0.f};lightConstants.weatherLight={w.light.x,w.light.y,w.light.z,0};lightConstants.weatherLightning=w.lightning;}
        // Stains and the visible water (physics SurfaceEffects, shared through the scene).
        if(const auto* fx=scene.GetSurfaceEffects()){lightConstants.waterOptions={fx->waterHeight,fx->water?1.f:0.f,fx->time,fx->waves};lightConstants.waterArea=fx->waterArea;for(unsigned r=0;r<16;++r)lightConstants.waterRipples[r]=fx->ripples[r];
        lightConstants.stainOptions={float(fx->stainCount),fx->time,0,0};for(unsigned s=0;s<fx->stainCount;++s){lightConstants.stains[s]=fx->stains[s].centerRadius;lightConstants.stainColors[s]=fx->stains[s].colorTime;}}
        lightConstants.probePosition={m_ProbePosition.x,m_ProbePosition.y,m_ProbePosition.z,0};
        lightConstants.aoKernelOptions = {m_PrecomputedSsaoKernel ? 1.0f : 0.0f,static_cast<float>(m_SsaoSamples),static_cast<float>(m_SsrSteps),m_GtaoEnabled ? 1.f : 0.f};
        if(m_GtaoEnabled)
        {
            const UINT slices=m_SsaoSamples>=32 ? 4 : 2;
            for(UINT slice=0;slice<slices;++slice)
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
            auto& output = lightConstants.lights[static_cast<size_t>(lightConstants.count.x++)];
            output.positionRange = {light.position.x, light.position.y, light.position.z, light.range};
            output.colorIntensity = {light.color.x, light.color.y, light.color.z, light.intensity};
            output.directionInner = {direction.x, direction.y, direction.z, std::cos(XMConvertToRadians(light.innerAngle))};
            output.outerType = {std::cos(XMConvertToRadians(light.outerAngle)), light.type == LightType::Spot ? 1.0f : 0.0f, 0, 0};
            if (light.castsShadow && light.intensity > 0)
            {
                const UINT faces = light.type == LightType::Point ? 6 : 1;
                output.outerType.z = static_cast<float>(nextShadowSlice);
                output.outerType.w = static_cast<float>(faces);
                const XMFLOAT3 directions[6] = {{1,0,0},{-1,0,0},{0,1,0},{0,-1,0},{0,0,1},{0,0,-1}};
                const XMFLOAT3 ups[6] = {{0,1,0},{0,1,0},{0,0,-1},{0,0,1},{0,1,0},{0,1,0}};
                const auto projection = XMMatrixPerspectiveFovLH(light.type == LightType::Point
                    ? XM_PIDIV2 : XMConvertToRadians(light.outerAngle * 2), 1, std::min(0.05f, light.range * 0.01f), light.range);
                for (UINT face = 0; face < faces; ++face)
                {
                    const auto forward = XMLoadFloat3(light.type == LightType::Point ? &directions[face] : &direction);
                    const auto up = light.type == LightType::Point ? XMLoadFloat3(&ups[face])
                        : (std::abs(direction.y) > 0.95f ? XMVectorSet(0,0,1,0) : XMVectorSet(0,1,0,0));
                    XMStoreFloat4x4(&lightConstants.matrices[nextShadowSlice++],
                        XMMatrixLookToLH(XMLoadFloat3(&light.position), forward, up) * projection);
                }
            }
        }
        void* lightData = nullptr;
        const D3D12_RANGE noRead{0, 0};
        Check(m_LightConstants->Map(0, &noRead, &lightData), "Light constants map failed.");
        std::memcpy(lightData, &lightConstants, sizeof(lightConstants));
        const D3D12_RANGE lightWritten{0, sizeof(lightConstants)};
        m_LightConstants->Unmap(0, &lightWritten);
        {
            // Projected decals (same packing as the RT renderer): world -> unit box rows, colour,
            // roughness / metallic / normal strength / fade, map slots (2i albedo, 2i+1 normal), U / V axes.
            struct DecalGpu { XMFLOAT4 rows[3]; XMFLOAT4 color, material; XMUINT4 textures; XMFLOAT4 axisU, axisV; };
            static_assert(sizeof(DecalGpu) == 128);
            struct { XMFLOAT4 count; DecalGpu decals[Scene::MaxProjectedDecals]; } decalConstants{};
            const auto& decals = scene.GetProjectedDecals();
            UINT count = 0;
            for (size_t i = 0; i < decals.size() && count < Scene::MaxProjectedDecals; ++i)
            {
                const auto& source = decals[i];
                const auto world = XMLoadFloat4x4(&source.world);
                XMVECTOR determinant;
                const auto inverse = XMMatrixInverse(&determinant, world);
                if (std::abs(XMVectorGetX(determinant)) < 1e-12f) continue;
                XMFLOAT4X4 m;
                XMStoreFloat4x4(&m, XMMatrixTranspose(inverse));
                auto& d = decalConstants.decals[count++];
                d.rows[0] = {m._11, m._12, m._13, m._14}; d.rows[1] = {m._21, m._22, m._23, m._24}; d.rows[2] = {m._31, m._32, m._33, m._34};
                d.color = source.color;
                d.material = {source.roughness, source.metallic, source.normalStrength, std::clamp(source.fade, .001f, .5f)};
                // Slots follow the scene decal index (descriptors are written per index, not per drawn decal).
                d.textures = {source.albedoTexture && i * 2 < DecalMapDescriptors ? UINT(i * 2) : ~0u, source.normalTexture && i * 2 + 1 < DecalMapDescriptors ? UINT(i * 2 + 1) : ~0u, 0, 0};
                XMStoreFloat4(&d.axisU, XMVector3Normalize(world.r[0]));
                XMStoreFloat4(&d.axisV, XMVector3Normalize(world.r[2]));
            }
            decalConstants.count = {float(count), 0, 0, 0};
            void* mapped = nullptr;
            Check(m_DecalConstants[m_ActiveFrame]->Map(0, &noRead, &mapped), "Decal constants map failed.");
            std::memcpy(mapped, &decalConstants, 16 + sizeof(DecalGpu) * std::max(count, 1u));
            m_DecalConstants[m_ActiveFrame]->Unmap(0, nullptr);
        }
    }
}
