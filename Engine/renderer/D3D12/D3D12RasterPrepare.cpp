// Raster frame preparation: the CPU plan (RasterRenderer::PlanVisibility / PlanView), then the D3D12 side:
// timestamps, constant and argument buffers, cloth and particle vertices, light and decal constant uploads.
// D3D12Pipeline::DrawScene, split by pass (D3D12RasterFrame.h holds the frame's shared state).
#include "RasterShader.h"
#include "D3D12Pipeline.h"
#include "D3D12CommandContext.h"
#include "Engine/renderer/resources/Mesh.h"
#include "Engine/renderer/resources/Texture.h"
#include "Engine/world/Scene.h"
#include "Engine/core/Log.h"

#include <DirectXMath.h>
#include <cstddef>
#include <stdexcept>
#include <cstring>
#include <algorithm>
#include <cmath>
#include "D3D12RasterFrame.h"

namespace e999
{
    void D3D12Pipeline::PrepareFrame(RasterFrame& f)
    {
        using namespace DirectX;
        ID3D12Resource* const backBuffer = f.backBuffer;
        const Scene& scene = f.scene;
        auto& commandLimit = f.commandLimit;
        using DrawCommand = RasterFrame::DrawCommand;
        const auto mark = [&](UINT index) { Mark(f, index); };
        const auto transition = [&](ID3D12Resource* resource, D3D12_RESOURCE_STATES before, D3D12_RESOURCE_STATES after) { Transition(f.list, resource, before, after); };
        PlanVisibility(f);
        CpuMark(f, 0);
        const auto& frameObjects = f.frameObjects;
        auto& retainedMeshes = m_FrameMeshes[m_ActiveFrame];
        retainedMeshes.clear();
        retainedMeshes.reserve(frameObjects.size());
        for (const auto& object : frameObjects) retainedMeshes.push_back(object.mesh);
        PlanView(f);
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
        f.hdrRtv = m_HdrRtvHeap->GetCPUDescriptorHandleForHeapStart();
        transition(m_HdrColor.Get(), D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_RENDER_TARGET);
        if (m_SsrEnabled) EnsureReflectionTargets();
        PrepareTextureDescriptors(scene);
        m_CurrentMorphs.resize(scene.GetObjects().size());UINT64 objectBytes=0;for(auto& object:scene.GetObjects())objectBytes+=object.skeleton?50176:768;/* 768 + 3 x 256 bones, 256-aligned */
        const UINT shadowPasses = f.shadowPasses;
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
        void* lightData = nullptr;
        const D3D12_RANGE noRead{0, 0};
        Check(m_LightConstants->Map(0, &noRead, &lightData), "Light constants map failed.");
        std::memcpy(lightData, &f.lightConstants, sizeof(f.lightConstants));
        const D3D12_RANGE lightWritten{0, sizeof(f.lightConstants)};
        m_LightConstants->Unmap(0, &lightWritten);
        void* mapped = nullptr;
        Check(m_DecalConstants[m_ActiveFrame]->Map(0, &noRead, &mapped), "Decal constants map failed.");
        std::memcpy(mapped, &f.projectedDecals, f.ProjectedDecalBytes());
        m_DecalConstants[m_ActiveFrame]->Unmap(0, nullptr);
    }
}
