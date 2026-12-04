#include "D3D12RaytracingScene.h"
#include "RtSceneLimits.h"
#include "Engine/core/Parallel.h"
#include "D3D12CommandContext.h"
#include "D3D12Omm.h"
#include "D3D12Lss.h"
#include "Engine/renderer/resources/Mesh.h"
#include "Engine/world/Scene.h"
#include "Engine/core/Log.h"
#include <unordered_map>
#include <stdexcept>
#include <chrono>
#include <iostream>
#include <cstring>
#include <cmath>
#include <string>
#include <filesystem>
#include <d3dcompiler.h>
#include <algorithm>
#include <atomic>

namespace e999
{
    namespace {
    // Opaque materials (no alpha test, no glass) skip the any-hit style candidate loop: the hardware
    // commits their hits directly on every primary, bounce and shadow ray. Glass and alpha-masked stay
    // non-opaque; queries that must see candidates (skin random walk) force non-opaque per ray.
    UINT InstanceFlags(const Material& material) {
        return (material.doubleSided ? D3D12_RAYTRACING_INSTANCE_FLAG_TRIANGLE_CULL_DISABLE : 0)
            | (!material.glass && !material.AlphaTested() ? D3D12_RAYTRACING_INSTANCE_FLAG_FORCE_OPAQUE : 0);
    }
    }
    namespace
    {
        bool CurveEligible(const SceneObject& object){auto emission=object.material.emissiveColor;return object.mesh&&object.mesh->HasNativeCurves()&&object.material.characterType==3&&!object.material.AlphaTested()&&!object.material.glass&&!object.skeleton&&object.mesh->GetMorphView().StrideInBytes==0&&emission.x==0&&emission.y==0&&emission.z==0;}
        std::vector<uint64_t> OmmMaterials(const Scene& scene){std::vector<uint64_t> result;result.reserve(scene.GetObjects().size()+16);for(const auto& object:scene.GetObjects()){const auto& material=object.material;result.push_back(material.AlphaTested());if(!material.AlphaTested())continue;result.push_back(material.glass);result.push_back(reinterpret_cast<uintptr_t>(material.albedoTexture.get()));for(float value:{material.baseColor.w,material.uvScale.x,material.uvScale.y,material.alphaCutoff}){uint32_t bits;std::memcpy(&bits,&value,sizeof(bits));result.push_back(bits);}}return result;}
        Microsoft::WRL::ComPtr<ID3D12Resource> Buffer(ID3D12Device* device, UINT64 bytes,
            D3D12_RESOURCE_STATES state, bool upload = false)
        {
            if (!bytes) throw std::runtime_error("Empty DXR allocation.");
            D3D12_HEAP_PROPERTIES heap{};
            heap.Type = upload ? D3D12_HEAP_TYPE_UPLOAD : D3D12_HEAP_TYPE_DEFAULT;
            heap.CreationNodeMask = heap.VisibleNodeMask = 1;
            D3D12_RESOURCE_DESC desc{};
            desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
            desc.Width = bytes;
            desc.Height = desc.SampleDesc.Count = 1;
            desc.DepthOrArraySize = desc.MipLevels = 1;
            desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
            desc.Flags = upload ? D3D12_RESOURCE_FLAG_NONE : D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
            Microsoft::WRL::ComPtr<ID3D12Resource> result;
            // Acceleration structures and scratch are fully written by the GPU: no zero fill.
            if (FAILED(device->CreateCommittedResource(&heap,upload?D3D12_HEAP_FLAG_NONE:D3D12_HEAP_FLAG_CREATE_NOT_ZEROED,&desc,state,nullptr,
                IID_PPV_ARGS(result.GetAddressOf())))) throw std::runtime_error("DXR allocation failed.");
            return result;
        }
    }

    bool D3D12RaytracingScene::Build(const D3D12Device& device, D3D12CommandContext& context, const Scene& scene, bool includeGlass,bool megaGeometry,bool omm,UINT ommLevel,bool nativeHair)
    {
        if (!device.SupportsRaytracing()) return false;for(auto& object:scene.GetObjects())if(object.skeleton&&!includeGlass)throw std::runtime_error("Animated RT is supported by the independent ray renderer.");
        Microsoft::WRL::ComPtr<ID3D12Device5> rayDevice;
        if (FAILED(device.GetDevice()->QueryInterface(IID_PPV_ARGS(rayDevice.GetAddressOf()))))
            throw std::runtime_error("DXR device interface unavailable.");
        if (scene.GetObjects().size() > 0xFFFFFFu) throw std::invalid_argument("Too many DXR instances.");
        if(nativeHair&&!D3D12Lss::Supported(device.GetDevice()))throw std::runtime_error("Native LSS is not supported by this GPU/driver.");
        D3D12RaytracingScene next;next.m_RayDevice=rayDevice;next.m_LodError=m_LodError;next.m_LodBuiltError=megaGeometry?m_LodError:0;next.m_ViewEye=m_ViewEye;next.m_ViewScale=m_ViewScale;next.m_LodRebuilds=m_LodRebuilds;next.m_NativeHair=nativeHair;next.m_MegaGeometry=megaGeometry;next.m_Omm=omm;next.m_OmmLevel=ommLevel;if(omm)next.m_OmmMaterials=OmmMaterials(scene);
        next.m_ObjectMeshes.resize(scene.GetObjects().size(),UINT_MAX);
        std::unordered_map<const Mesh*,size_t> meshIds,curveIds;
        std::vector<D3D12_RAYTRACING_INSTANCE_DESC> instances;
        for (size_t i=0;i<scene.GetObjects().size();++i)
        {
            const auto& object = scene.GetObjects()[i];
            if (!object.mesh) throw std::invalid_argument("DXR object requires a mesh.");
            if ((!includeGlass && (object.material.glass || object.material.AlphaTested())) || (!includeGlass&&(object.material.windStrength != 0||object.particles)))
            {
                ++next.m_ExcludedCount;
                continue;
            }
            const bool curve=nativeHair&&CurveEligible(object);auto& selectedIds=curve?curveIds:meshIds;auto found=selectedIds.find(object.mesh.get());
            const bool dynamic=includeGlass&&(object.skeleton||object.mesh->GetMorphView().StrideInBytes!=0||object.material.windStrength!=0||object.particles||object.cloth);
            size_t meshIndex;
            if (dynamic || (omm&&object.material.AlphaTested()) || found == selectedIds.end())
            {
                const size_t index = next.m_Meshes.size();
                next.m_Meshes.push_back(object.mesh);next.m_CurveMeshes.push_back(curve);if(curve){auto view=object.mesh->GetNativeCurveView();next.m_CurveSegments+=view.SizeInBytes/view.StrideInBytes/2;}
                next.m_BakeObjects.push_back(UINT(i));
                meshIndex=index;next.m_DynamicObjects.push_back(dynamic?int(i):-1);next.m_ParticleMeshes.push_back(includeGlass&&bool(object.particles));
                if(!dynamic&&!(omm&&object.material.AlphaTested()))selectedIds.emplace(object.mesh.get(),index);
            }else meshIndex=found->second;
            next.m_ObjectMeshes[i]=UINT(meshIndex);
            D3D12_RAYTRACING_INSTANCE_DESC instance{};
            const auto matrix = object.transform.GetMatrix();
            for (unsigned row=0;row<3;++row)
                for (unsigned column=0;column<4;++column)
                {
                    const float value = matrix.m[column][row];
                    if (!std::isfinite(value)) throw std::invalid_argument("Non-finite DXR transform.");
                    instance.Transform[row][column] = value;
                }
            instance.InstanceID = static_cast<UINT>(i);
            instance.InstanceMask = object.hidden ? 0 : object.castsShadow ? 3 : 1;
            instance.InstanceContributionToHitGroupIndex = 0;
            instance.Flags = InstanceFlags(object.material);
            instance.AccelerationStructure = meshIndex;
            instances.push_back(instance);next.m_InstanceMeshes.push_back(object.mesh.get());
        }
        if (instances.empty())
        {
            context.WaitForGpu();
            *this = std::move(next);
            Log::Info("DXR scene has no eligible opaque instances.");
            return true;
        }
        if(includeGlass&&next.m_Meshes.size()>RT_MAX_MESHES)throw std::runtime_error("RT mesh table exceeds "+std::to_string(RT_MAX_MESHES)+" entries including animated instances.");
        const bool timed=[]{wchar_t v[4]{};return GetEnvironmentVariableW(L"E999_FRAME_PROFILE",v,4)>0&&v[0]!=L'0';}();auto buildStart=std::chrono::steady_clock::now();auto stage=[&](const char* name){if(!timed)return;std::cout<<"[rt build] "<<name<<' '<<std::chrono::duration<double>(std::chrono::steady_clock::now()-buildStart).count()<<" s\n"<<std::flush;};
        next.InitializeDeformation(device,context,scene);
        next.m_Geometry.resize(next.m_Meshes.size());auto& geometry=next.m_Geometry;next.m_LodMeshes.assign(next.m_Meshes.size(),nullptr);next.m_BlasScratch.resize(geometry.size());next.m_OmmBackends.resize(geometry.size());
        std::vector<D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_DESC> builds;stage("deformation");
        std::vector<Microsoft::WRL::ComPtr<ID3D12Resource>> scratch;std::vector<std::pair<size_t,UINT64>> pooledScratch;
        for (size_t i=0;i<geometry.size();++i)
        {
            const auto vertices = next.VertexView(UINT(i));
            const auto indices = next.m_Meshes[i]->GetIndexView();
            auto& item = geometry[i];
            item.Type = D3D12_RAYTRACING_GEOMETRY_TYPE_TRIANGLES;
            item.Flags = includeGlass?D3D12_RAYTRACING_GEOMETRY_FLAG_NONE:D3D12_RAYTRACING_GEOMETRY_FLAG_OPAQUE;
            item.Triangles.VertexBuffer = {vertices.BufferLocation,vertices.StrideInBytes};
            item.Triangles.VertexCount = vertices.SizeInBytes/vertices.StrideInBytes;
            item.Triangles.VertexFormat = DXGI_FORMAT_R32G32B32_FLOAT;
            item.Triangles.IndexBuffer = indices.BufferLocation;
            item.Triangles.IndexCount = next.m_Meshes[i]->GetIndexCount();
            item.Triangles.IndexFormat = indices.Format;
            const auto& material=scene.GetObjects()[next.m_BakeObjects[i]].material;
            if(next.m_CurveMeshes[i]){auto info=D3D12Lss::Prebuild(rayDevice.Get(),vertices,next.m_DynamicObjects[i]>=0);next.m_Bottom.push_back(Buffer(rayDevice.Get(),info.ResultDataMaxSizeInBytes,D3D12_RESOURCE_STATE_RAYTRACING_ACCELERATION_STRUCTURE));auto workspace=Buffer(rayDevice.Get(),std::max(info.ScratchDataSizeInBytes,info.UpdateScratchDataSizeInBytes),D3D12_RESOURCE_STATE_UNORDERED_ACCESS);if(next.m_DynamicObjects[i]>=0)next.m_BlasScratch[i]=workspace;context.ExecuteCompute([&](ID3D12GraphicsCommandList* list){Microsoft::WRL::ComPtr<ID3D12GraphicsCommandList4> rayList;if(FAILED(list->QueryInterface(IID_PPV_ARGS(&rayList))))throw std::runtime_error("LSS command list4 unavailable");D3D12Lss::RecordBlas(rayList.Get(),vertices,next.m_Bottom.back()->GetGPUVirtualAddress(),workspace->GetGPUVirtualAddress(),next.m_DynamicObjects[i]>=0);D3D12_RESOURCE_BARRIER barrier{};barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_UAV;list->ResourceBarrier(1,&barrier);});continue;}
            if(omm&&material.AlphaTested()&&!material.glass){auto backend=D3D12Omm::BakeMesh(device,context,*next.m_Meshes[i],material,ommLevel);auto info=backend->Prebuild(rayDevice.Get(),item.Triangles,next.m_DynamicObjects[i]>=0);next.m_Bottom.push_back(Buffer(rayDevice.Get(),info.ResultDataMaxSizeInBytes,D3D12_RESOURCE_STATE_RAYTRACING_ACCELERATION_STRUCTURE));auto workspace=Buffer(rayDevice.Get(),std::max(info.ScratchDataSizeInBytes,info.UpdateScratchDataSizeInBytes),D3D12_RESOURCE_STATE_UNORDERED_ACCESS);if(next.m_DynamicObjects[i]>=0)next.m_BlasScratch[i]=workspace;context.ExecuteCompute([&](ID3D12GraphicsCommandList* list){Microsoft::WRL::ComPtr<ID3D12GraphicsCommandList4> rayList;if(FAILED(list->QueryInterface(IID_PPV_ARGS(&rayList))))throw std::runtime_error("OMM command list4 unavailable");backend->RecordBlas(rayList.Get(),item.Triangles,next.m_Bottom.back()->GetGPUVirtualAddress(),workspace->GetGPUVirtualAddress(),next.m_DynamicObjects[i]>=0);D3D12_RESOURCE_BARRIER barrier{};barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_UAV;list->ResourceBarrier(1,&barrier);});next.m_OpacityMicromaps+=backend->Micromaps();next.m_OmmBackends[i]=std::move(backend);continue;}
            if(next.m_DynamicObjects[i]<0&&!next.m_CurveMeshes[i]&&next.LodEligible(scene.GetObjects()[next.m_BakeObjects[i]],*next.m_Meshes[i],megaGeometry,omm)){next.m_LodMeshes[i]=std::make_shared<D3D12ClusterLodMesh>(device,context,*next.m_Meshes[i]);next.m_ClusterCount+=next.m_LodMeshes[i]->Clusters();next.m_Bottom.push_back(nullptr);continue;}
            if(megaGeometry&&next.m_DynamicObjects[i]<0){auto cluster=std::make_shared<D3D12MegaGeometry>();next.m_Bottom.push_back(cluster->Build(device,context,*next.m_Meshes[i]));next.m_ClusterCount+=cluster->ClusterCount();next.m_ClusterBackends.push_back(std::move(cluster));continue;}
            D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_DESC build{};
            build.Inputs.Type = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL;
            // Particle clouds are rebuilt every time they move: refitting exploding/merging clouds degrades traversal.
            build.Inputs.Flags = next.m_ParticleMeshes[i]?D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PREFER_FAST_BUILD:D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PREFER_FAST_TRACE|(next.m_DynamicObjects[i]>=0?D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_ALLOW_UPDATE:D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_NONE);
            build.Inputs.DescsLayout = D3D12_ELEMENTS_LAYOUT_ARRAY;
            build.Inputs.NumDescs = 1;
            build.Inputs.pGeometryDescs = &item;
            D3D12_RAYTRACING_ACCELERATION_STRUCTURE_PREBUILD_INFO info{};
            rayDevice->GetRaytracingAccelerationStructurePrebuildInfo(&build.Inputs,&info);
            next.m_Bottom.push_back(Buffer(rayDevice.Get(),info.ResultDataMaxSizeInBytes,D3D12_RESOURCE_STATE_RAYTRACING_ACCELERATION_STRUCTURE));
            build.DestAccelerationStructureData = next.m_Bottom.back()->GetGPUVirtualAddress();
            // Static BLAS scratch is only needed during this build: share large blocks instead of one buffer each.
            if(next.m_DynamicObjects[i]>=0){scratch.push_back(Buffer(rayDevice.Get(),std::max(info.ScratchDataSizeInBytes,info.UpdateScratchDataSizeInBytes),D3D12_RESOURCE_STATE_UNORDERED_ACCESS));next.m_BlasScratch[i]=scratch.back();build.ScratchAccelerationStructureData=scratch.back()->GetGPUVirtualAddress();}
            else pooledScratch.push_back({builds.size(),(std::max<UINT64>(info.ScratchDataSizeInBytes,1)+255)&~255ull});
            builds.push_back(build);
        }
        // LOD instances own a BLAS built from their first cut (current view, or finest before one).
        next.m_LodInstances.assign(instances.size(),nullptr);bool anyLod=false;
        for(size_t k=0;k<instances.size();++k){const auto mesh=static_cast<size_t>(instances[k].AccelerationStructure);if(next.m_LodMeshes[mesh]){next.m_LodInstances[k]=std::make_shared<D3D12ClusterLodInstance>(next.m_LodMeshes[mesh]);anyLod=true;}else instances[k].AccelerationStructure=next.m_Bottom[mesh]->GetGPUVirtualAddress();}
        if(anyLod)context.ExecuteCompute([&](ID3D12GraphicsCommandList* list){Microsoft::WRL::ComPtr<ID3D12GraphicsCommandList4> rayList;if(FAILED(list->QueryInterface(IID_PPV_ARGS(&rayList))))throw std::runtime_error("Cluster LOD command list unavailable");
            for(size_t k=0;k<instances.size();++k)if(auto& lod=next.m_LodInstances[k]){if(next.m_ViewScale>0&&next.m_LodError>0)lod->Select(next.ObjectCamera(scene.GetObjects()[instances[k].InstanceID]),next.m_ViewScale,next.m_LodError);else lod->SelectFinest();instances[k].AccelerationStructure=lod->Build(rayDevice.Get(),rayList.Get(),0);}});
        auto upload = Buffer(rayDevice.Get(),instances.size()*sizeof(instances[0]),D3D12_RESOURCE_STATE_GENERIC_READ,true);
        void* mapped = nullptr;
        const D3D12_RANGE read{0,0};
        if (FAILED(upload->Map(0,&read,&mapped))) throw std::runtime_error("DXR instance upload failed.");
        std::memcpy(mapped,instances.data(),instances.size()*sizeof(instances[0]));
        upload->Unmap(0,nullptr);
        D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_DESC top{};
        top.Inputs.Type = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL;
        top.Inputs.Flags = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PREFER_FAST_TRACE|(includeGlass?D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_ALLOW_UPDATE:D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_NONE);
        top.Inputs.DescsLayout = D3D12_ELEMENTS_LAYOUT_ARRAY;
        top.Inputs.NumDescs = static_cast<UINT>(instances.size());
        top.Inputs.InstanceDescs = upload->GetGPUVirtualAddress();
        D3D12_RAYTRACING_ACCELERATION_STRUCTURE_PREBUILD_INFO info{};
        rayDevice->GetRaytracingAccelerationStructurePrebuildInfo(&top.Inputs,&info);
        next.m_Top = Buffer(rayDevice.Get(),info.ResultDataMaxSizeInBytes,D3D12_RESOURCE_STATE_RAYTRACING_ACCELERATION_STRUCTURE);
        scratch.push_back(Buffer(rayDevice.Get(),info.ScratchDataSizeInBytes,D3D12_RESOURCE_STATE_UNORDERED_ACCESS));
        top.DestAccelerationStructureData = next.m_Top->GetGPUVirtualAddress();
        top.ScratchAccelerationStructureData = scratch.back()->GetGPUVirtualAddress();
        builds.push_back(top);
        {UINT64 block=0,used=0;D3D12_GPU_VIRTUAL_ADDRESS base=0;const UINT64 blockSize=256ull<<20;
         for(auto& [build,bytes]:pooledScratch){if(!block||used+bytes>block){block=std::max(blockSize,bytes);used=0;scratch.push_back(Buffer(rayDevice.Get(),block,D3D12_RESOURCE_STATE_UNORDERED_ACCESS));base=scratch.back()->GetGPUVirtualAddress();}builds[build].ScratchAccelerationStructureData=base+used;used+=bytes;}}
        stage("blas resources");        context.BuildAccelerationStructures(builds);stage("blas build");
        next.m_Instances=instances;next.m_ObjectCount=scene.GetObjects().size();
        if(includeGlass){next.m_UpdateScratch=Buffer(rayDevice.Get(),info.UpdateScratchDataSizeInBytes,D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
        next.m_PreviousTop=Buffer(rayDevice.Get(),info.ResultDataMaxSizeInBytes,D3D12_RESOURCE_STATE_RAYTRACING_ACCELERATION_STRUCTURE);
        next.m_PreviousScratch=Buffer(rayDevice.Get(),info.ScratchDataSizeInBytes,D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
        next.m_PreviousBottom.resize(next.m_Bottom.size());
        for(size_t i=0;i<next.m_Bottom.size();++i)if(next.m_DynamicObjects[i]>=0)next.m_PreviousBottom[i]=Buffer(rayDevice.Get(),next.m_Bottom[i]->GetDesc().Width,D3D12_RESOURCE_STATE_RAYTRACING_ACCELERATION_STRUCTURE);
        for(auto& frame:next.m_PreviousUpload)frame=Buffer(rayDevice.Get(),instances.size()*sizeof(instances[0]),D3D12_RESOURCE_STATE_GENERIC_READ,true);
        for(auto& frame:next.m_InstanceUpload)frame=Buffer(rayDevice.Get(),instances.size()*sizeof(instances[0]),D3D12_RESOURCE_STATE_GENERIC_READ,true);}
        next.m_InstanceCount = static_cast<UINT>(instances.size());
        *this = std::move(next);
        const std::string message = "DXR snapshot built: " + std::to_string(GetMeshCount()) + " BLAS, "
            + std::to_string(GetInstanceCount()) + " instances; " + std::to_string(GetExcludedCount())
            + " glass/wind objects excluded.";
        Log::Info(message.c_str());
        return true;
    }
    bool D3D12RaytracingScene::CanUpdate(const Scene& scene,bool includeGlass,bool megaGeometry,bool omm,UINT ommLevel,bool nativeHair)const {
        if(m_NativeHair!=nativeHair||m_Omm!=omm||m_OmmLevel!=ommLevel||(omm&&m_OmmMaterials!=OmmMaterials(scene))||m_MegaGeometry!=megaGeometry||(megaGeometry&&(m_LodError>0)!=(m_LodBuiltError>0))||!m_Top||!m_UpdateScratch||scene.GetObjects().size()!=m_ObjectCount)return false;size_t eligible=0;
        const auto same=[&](size_t id,size_t instance){const auto& object=scene.GetObjects()[id];if(instance>=m_Instances.size()||m_Instances[instance].InstanceID!=id||m_InstanceMeshes[instance]!=object.mesh.get())return false;auto mesh=m_ObjectMeshes[id];if(m_CurveMeshes[mesh]!=(nativeHair&&CurveEligible(object)))return false;if((m_DynamicObjects[mesh]>=0)!=(includeGlass&&(object.skeleton||object.mesh->GetMorphView().StrideInBytes!=0||object.material.windStrength!=0||object.particles||object.cloth)))return false;if(object.cloth&&m_ClothUpload.size()>mesh&&!m_ClothUpload[mesh][0])return false;return true;};
        // With glass every object is an instance (instance == object id): large scenes check 8192-object chunks in
        // parallel (NeedsPrepare runs this every frame; 65536 objects took 0.56 ms on one thread, 2026-12-02).
        if(includeGlass){const size_t count=scene.GetObjects().size();if(count!=m_Instances.size())return false;std::atomic<bool> ok{true};
            ParallelChunks(count,8192,[&](size_t begin,size_t end,size_t){for(size_t id=begin;id<end&&ok.load(std::memory_order_relaxed);++id)if(!same(id,id)){ok=false;return;}});return ok;}
        for(size_t id=0;id<scene.GetObjects().size();++id){const auto& object=scene.GetObjects()[id];if((object.material.glass||object.material.AlphaTested())||(object.material.windStrength!=0||object.particles))continue;if(!same(id,eligible))return false;++eligible;}return eligible==m_Instances.size();
    }
    bool D3D12RaytracingScene::Update(ID3D12GraphicsCommandList* list,const Scene& scene,UINT slot,float windTime,bool windEnabled){
        if(slot>=m_InstanceUpload.size())throw std::out_of_range("DXR frame slot");CapturePrevious(list,slot);bool changed=Deform(list,scene,slot,windTime,windEnabled);
        // Cluster LOD: re-cut instances whose screen error changed and rebuild their BLAS (<= 64 per frame).
        std::vector<UINT> lodChanged;
        if(m_ViewScale>0&&m_LodError>0&&!m_LodInstances.empty()){Microsoft::WRL::ComPtr<ID3D12GraphicsCommandList4> rayList;
            for(UINT k=0;k<UINT(m_LodInstances.size())&&lodChanged.size()<64;++k)if(auto& lod=m_LodInstances[k]){if(!lod->Select(ObjectCamera(scene.GetObjects().at(m_Instances[k].InstanceID)),m_ViewScale,m_LodError))continue;
                if(!rayList&&FAILED(list->QueryInterface(IID_PPV_ARGS(&rayList))))throw std::runtime_error("Cluster LOD command list unavailable");m_Instances[k].AccelerationStructure=lod->Build(m_RayDevice.Get(),rayList.Get(),slot);lodChanged.push_back(k);++m_LodRebuilds;}}
        // Only changed instance descs are copied into this slot's upload buffer (A-6); the
        // first refit of each slot after a build copies the whole array.
        if(m_InstanceDirtyFlag[0].size()!=m_Instances.size())for(UINT s=0;s<2;++s){m_InstanceDirtyFlag[s].assign(m_Instances.size(),0);m_InstanceDirty[s].clear();m_InstanceFull[s]=true;}
        constexpr size_t instanceChunk=4096;std::vector<std::vector<UINT>> changedChunks((m_Instances.size()+instanceChunk-1)/instanceChunk);
        ParallelChunks(m_Instances.size(),instanceChunk,[&](size_t begin,size_t end,size_t chunk){
        for(UINT index=UINT(begin);index<UINT(end);++index){auto& instance=m_Instances[index];const auto& object=scene.GetObjects().at(instance.InstanceID);auto matrix=object.transform.GetMatrix();bool instanceChanged=false;for(unsigned row=0;row<3;++row)for(unsigned column=0;column<4;++column){float value=matrix.m[column][row];if(!std::isfinite(value))throw std::runtime_error("Non-finite DXR update transform");if(instance.Transform[row][column]!=value){instance.Transform[row][column]=value;instanceChanged=true;}}UINT mask=object.hidden?0:object.castsShadow?3:1,flags=InstanceFlags(object.material);if(instance.InstanceMask!=mask||instance.Flags!=flags){instance.InstanceMask=mask;instance.Flags=flags;instanceChanged=true;}
            if(instanceChanged)changedChunks[chunk].push_back(index);}});
        changedChunks.push_back(std::move(lodChanged));
        for(auto& chunk:changedChunks)for(UINT index:chunk){changed=true;for(UINT s=0;s<2;++s)if(!m_InstanceDirtyFlag[s][index]){m_InstanceDirtyFlag[s][index]=1;m_InstanceDirty[s].push_back(index);}}
        if(!changed)return false;void* mapped=nullptr;D3D12_RANGE read{0,0};if(FAILED(m_InstanceUpload[slot]->Map(0,&read,&mapped)))throw std::runtime_error("DXR update map failed");
        if(m_InstanceFull[slot]){std::memcpy(mapped,m_Instances.data(),m_Instances.size()*sizeof(m_Instances[0]));m_InstanceFull[slot]=false;}
        else for(UINT index:m_InstanceDirty[slot])std::memcpy(static_cast<unsigned char*>(mapped)+SIZE_T(index)*sizeof(m_Instances[0]),&m_Instances[index],sizeof(m_Instances[0]));
        for(UINT index:m_InstanceDirty[slot])m_InstanceDirtyFlag[slot][index]=0;m_InstanceDirty[slot].clear();m_InstanceUpload[slot]->Unmap(0,nullptr);
        Microsoft::WRL::ComPtr<ID3D12GraphicsCommandList4> commands;if(FAILED(list->QueryInterface(IID_PPV_ARGS(&commands))))throw std::runtime_error("DXR command list unavailable");D3D12_RESOURCE_BARRIER barrier{};barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_UAV;commands->ResourceBarrier(1,&barrier);
        D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_DESC build{};build.Inputs.Type=D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL;build.Inputs.Flags=D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PREFER_FAST_TRACE|D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_ALLOW_UPDATE|D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PERFORM_UPDATE;build.Inputs.DescsLayout=D3D12_ELEMENTS_LAYOUT_ARRAY;build.Inputs.NumDescs=UINT(m_Instances.size());build.Inputs.InstanceDescs=m_InstanceUpload[slot]->GetGPUVirtualAddress();build.SourceAccelerationStructureData=build.DestAccelerationStructureData=m_Top->GetGPUVirtualAddress();build.ScratchAccelerationStructureData=m_UpdateScratch->GetGPUVirtualAddress();commands->BuildRaytracingAccelerationStructure(&build,0,nullptr);commands->ResourceBarrier(1,&barrier);return true;
    }

    bool D3D12RaytracingScene::LodEligible(const SceneObject& object,const Mesh& mesh,bool megaGeometry,bool omm)const{
        const auto& m=object.material;return megaGeometry&&m_LodError>0&&mesh.SourceVertices()&&mesh.SourceIndices()&&mesh.GetIndexCount()/3>=Mesh::LodMinimumTriangles&&!(omm&&m.AlphaTested())&&!m.AlphaTested()&&m.emissiveColor.x<=0&&m.emissiveColor.y<=0&&m.emissiveColor.z<=0&&!object.skeleton&&!object.particles;}
    DirectX::XMFLOAT3 D3D12RaytracingScene::ObjectCamera(const SceneObject& object)const{using namespace DirectX;const auto matrix=object.transform.GetMatrix();XMVECTOR determinant;const auto inverse=XMMatrixInverse(&determinant,XMLoadFloat4x4(&matrix));XMFLOAT3 local;XMStoreFloat3(&local,XMVector3TransformCoord(XMLoadFloat3(&m_ViewEye),inverse));return local;}
    D3D12RaytracingScene::IndexSource D3D12RaytracingScene::Indices(UINT mesh)const{if(mesh<m_LodMeshes.size()&&m_LodMeshes[mesh])return {m_LodMeshes[mesh]->IndexResource(),m_LodMeshes[mesh]->IndexCount(),DXGI_FORMAT_R32_UINT};const auto& source=*m_Meshes.at(mesh);return {source.GetIndexResource(),source.GetIndexCount(),source.GetIndexView().Format};}
    UINT D3D12RaytracingScene::LodInstances()const{UINT count=0;for(auto& lod:m_LodInstances)count+=lod?1:0;return count;}
    UINT D3D12RaytracingScene::LodTriangles()const{UINT count=0;for(auto& lod:m_LodInstances)if(lod)count+=lod->SelectedTriangles();return count;}
    void D3D12RaytracingScene::CapturePrevious(ID3D12GraphicsCommandList* list,UINT slot){
        if(!m_PreviousTop)return;
        Microsoft::WRL::ComPtr<ID3D12GraphicsCommandList4> commands;
        if(FAILED(list->QueryInterface(IID_PPV_ARGS(&commands))))throw std::runtime_error("Previous-frame DXR commands unavailable");
        D3D12_RESOURCE_BARRIER sync{};sync.Type=D3D12_RESOURCE_BARRIER_TYPE_UAV;
        commands->ResourceBarrier(1,&sync);
        if(!m_SkinState){
            // Static BLAS addresses remain valid; cloning only the TLAS preserves old transforms.
            commands->CopyRaytracingAccelerationStructure(m_PreviousTop->GetGPUVirtualAddress(),m_Top->GetGPUVirtualAddress(),D3D12_RAYTRACING_ACCELERATION_STRUCTURE_COPY_MODE_CLONE);
        }else{
            auto instances=m_Instances;
            for(size_t i=0;i<m_PreviousBottom.size();++i)if(m_PreviousBottom[i])
                commands->CopyRaytracingAccelerationStructure(m_PreviousBottom[i]->GetGPUVirtualAddress(),m_Bottom[i]->GetGPUVirtualAddress(),D3D12_RAYTRACING_ACCELERATION_STRUCTURE_COPY_MODE_CLONE);
            commands->ResourceBarrier(1,&sync);
            for(auto& instance:instances){auto mesh=m_ObjectMeshes.at(instance.InstanceID);if(m_PreviousBottom[mesh])instance.AccelerationStructure=m_PreviousBottom[mesh]->GetGPUVirtualAddress();}
            void* mapped=nullptr;D3D12_RANGE read{0,0};
            if(FAILED(m_PreviousUpload[slot]->Map(0,&read,&mapped)))throw std::runtime_error("Previous-frame instance upload failed");
            std::memcpy(mapped,instances.data(),instances.size()*sizeof(instances[0]));m_PreviousUpload[slot]->Unmap(0,nullptr);
            D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_DESC build{};
            build.Inputs.Type=D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL;
            build.Inputs.Flags=D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PREFER_FAST_TRACE|D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_ALLOW_UPDATE;
            build.Inputs.DescsLayout=D3D12_ELEMENTS_LAYOUT_ARRAY;build.Inputs.NumDescs=UINT(instances.size());
            build.Inputs.InstanceDescs=m_PreviousUpload[slot]->GetGPUVirtualAddress();
            build.DestAccelerationStructureData=m_PreviousTop->GetGPUVirtualAddress();build.ScratchAccelerationStructureData=m_PreviousScratch->GetGPUVirtualAddress();
            commands->BuildRaytracingAccelerationStructure(&build,0,nullptr);
        }
        commands->ResourceBarrier(1,&sync);
    }

    ID3D12Resource* D3D12RaytracingScene::SourceVertexResource(UINT mesh)const{return m_CurveMeshes[mesh]?m_Meshes[mesh]->GetNativeCurveResource():m_Meshes[mesh]->GetVertexResource();}
    D3D12_VERTEX_BUFFER_VIEW D3D12RaytracingScene::SourceVertexView(UINT mesh)const{return m_CurveMeshes[mesh]?m_Meshes[mesh]->GetNativeCurveView():m_Meshes[mesh]->GetVertexView();}
    ID3D12Resource* D3D12RaytracingScene::VertexResource(UINT mesh)const{return m_Deformed[mesh]?m_Deformed[mesh].Get():SourceVertexResource(mesh);}
    D3D12_VERTEX_BUFFER_VIEW D3D12RaytracingScene::VertexView(UINT mesh)const{auto v=SourceVertexView(mesh);if(m_Deformed[mesh]){v.SizeInBytes=(v.SizeInBytes/v.StrideInBytes)*RT_DEFORMED_VERTEX_STRIDE;v.StrideInBytes=RT_DEFORMED_VERTEX_STRIDE;v.BufferLocation=m_Deformed[mesh]->GetGPUVirtualAddress();}return v;}
    void D3D12RaytracingScene::InitializeDeformation(const D3D12Device& device,D3D12CommandContext& context,const Scene& scene){
        const size_t count=m_Meshes.size();m_Deformed.resize(count);m_BoneUpload.resize(count);m_LastBones.resize(count);m_LastNormals.resize(count);m_LastMorphs.resize(count);m_LastWind.resize(count);m_DeformedReadable.resize(count,false);
        if(std::none_of(m_DynamicObjects.begin(),m_DynamicObjects.end(),[](int id){return id>=0;}))return;
        D3D12_ROOT_PARAMETER roots[5]{};for(unsigned i=0;i<3;++i){roots[i].ParameterType=D3D12_ROOT_PARAMETER_TYPE_SRV;roots[i].Descriptor.ShaderRegister=i;}roots[3].ParameterType=D3D12_ROOT_PARAMETER_TYPE_UAV;roots[4].ParameterType=D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;roots[4].Constants={0,0,36};D3D12_ROOT_SIGNATURE_DESC signature{5,roots,0,nullptr,D3D12_ROOT_SIGNATURE_FLAG_NONE};Microsoft::WRL::ComPtr<ID3DBlob> blob,error;
        if(FAILED(D3D12SerializeRootSignature(&signature,D3D_ROOT_SIGNATURE_VERSION_1,&blob,&error))||FAILED(device.GetDevice()->CreateRootSignature(0,blob->GetBufferPointer(),blob->GetBufferSize(),IID_PPV_ARGS(&m_SkinRoot))))throw std::runtime_error("RT deformation root failed");wchar_t executable[32768]{};GetModuleFileNameW(nullptr,executable,32768);if(FAILED(D3DReadFileToBlob((std::filesystem::path(executable).parent_path()/L"Shaders/RtSkin.cso").c_str(),&blob)))throw std::runtime_error("RT skin shader missing");D3D12_COMPUTE_PIPELINE_STATE_DESC pipeline{};pipeline.pRootSignature=m_SkinRoot.Get();pipeline.CS={blob->GetBufferPointer(),blob->GetBufferSize()};if(FAILED(device.GetDevice()->CreateComputePipelineState(&pipeline,IID_PPV_ARGS(&m_SkinState))))throw std::runtime_error("RT skin pipeline failed");
        m_ClothUpload.resize(count);m_ClothRevision.assign(count,~0ull);m_ClothTopology.assign(count,0);m_ClothIndices.resize(count);m_ClothRebuild.assign(count,false);m_ParticleMeshes.resize(count,false);m_ParticleStill.assign(count,false);m_ParticleRevision.assign(count,~0ull);m_ParticleUpload.resize(count);
        if(std::any_of(m_ParticleMeshes.begin(),m_ParticleMeshes.end(),[](bool particle){return particle;})){
            D3D12_ROOT_PARAMETER particleRoots[3]{};particleRoots[0].ParameterType=D3D12_ROOT_PARAMETER_TYPE_SRV;particleRoots[1].ParameterType=D3D12_ROOT_PARAMETER_TYPE_UAV;particleRoots[2].ParameterType=D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;particleRoots[2].Constants={0,0,4};
            D3D12_ROOT_SIGNATURE_DESC particleSignature{3,particleRoots,0,nullptr,D3D12_ROOT_SIGNATURE_FLAG_NONE};Microsoft::WRL::ComPtr<ID3DBlob> particleBlob,particleError;
            if(FAILED(D3D12SerializeRootSignature(&particleSignature,D3D_ROOT_SIGNATURE_VERSION_1,&particleBlob,&particleError))||FAILED(device.GetDevice()->CreateRootSignature(0,particleBlob->GetBufferPointer(),particleBlob->GetBufferSize(),IID_PPV_ARGS(&m_ParticleRoot))))throw std::runtime_error("RT particle root failed");
            if(FAILED(D3DReadFileToBlob((std::filesystem::path(executable).parent_path()/L"Shaders/RtParticles.cso").c_str(),&particleBlob)))throw std::runtime_error("RT particle shader missing");
            D3D12_COMPUTE_PIPELINE_STATE_DESC particlePipeline{};particlePipeline.pRootSignature=m_ParticleRoot.Get();particlePipeline.CS={particleBlob->GetBufferPointer(),particleBlob->GetBufferSize()};if(FAILED(device.GetDevice()->CreateComputePipelineState(&particlePipeline,IID_PPV_ARGS(&m_ParticleState))))throw std::runtime_error("RT particle pipeline failed");
        }
        for(size_t i=0;i<count;++i)if(m_DynamicObjects[i]>=0){auto vertices=SourceVertexView(UINT(i));m_Deformed[i]=Buffer(device.GetDevice(),UINT64(vertices.SizeInBytes/vertices.StrideInBytes)*RT_DEFORMED_VERTEX_STRIDE,D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
            if(m_ParticleMeshes[i]){const auto capacity=scene.GetObjects().at(m_DynamicObjects[i]).particles->settings.capacity;for(auto& b:m_ParticleUpload[i])b=Buffer(device.GetDevice(),UINT64(capacity)*32,D3D12_RESOURCE_STATE_GENERIC_READ,true);}
            else for(auto& b:m_BoneUpload[i])b=Buffer(device.GetDevice(),4*256*sizeof(DirectX::XMFLOAT4X4),D3D12_RESOURCE_STATE_GENERIC_READ,true);
            if(scene.GetObjects().at(m_DynamicObjects[i]).cloth)for(auto& b:m_ClothUpload[i])b=Buffer(device.GetDevice(),UINT64(vertices.SizeInBytes/vertices.StrideInBytes)*48,D3D12_RESOURCE_STATE_GENERIC_READ,true);}
        context.ExecuteCompute([&](ID3D12GraphicsCommandList* list){Deform(list,scene,0);});
    }
    bool D3D12RaytracingScene::DeformParticles(ID3D12GraphicsCommandList* list,const SceneObject& object,size_t i,UINT slot){
        const auto& cloud=*object.particles;const UINT capacity=cloud.settings.capacity;
        if(cloud.positions.size()!=capacity||cloud.previous.size()!=capacity)throw std::runtime_error("Particle cloud size changed without a scene rebuild.");
        // New simulation data: expand with its previous positions; unchanged data: expand once more
        // with previous = current so motion vectors settle, then skip until the next step.
        const bool fresh=cloud.revision!=m_ParticleRevision[i];if(!fresh&&m_ParticleStill[i]&&m_DeformedReadable[i])return false;
        void* data=nullptr;D3D12_RANGE read{0,0};if(FAILED(m_ParticleUpload[i][slot]->Map(0,&read,&data)))throw std::runtime_error("RT particle upload map failed");
        auto* packed=static_cast<DirectX::XMFLOAT4*>(data);for(UINT p=0;p<capacity;++p){packed[p*2]=cloud.positions[p];packed[p*2+1]=cloud.previous[p];}m_ParticleUpload[i][slot]->Unmap(0,nullptr);
        D3D12_RESOURCE_BARRIER barrier{};barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;barrier.Transition={m_Deformed[i].Get(),D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_UNORDERED_ACCESS};if(m_DeformedReadable[i])list->ResourceBarrier(1,&barrier);
        struct Parameters{UINT capacity;float radius;UINT still,padding;} parameters{capacity,cloud.settings.radius,fresh?0u:1u,0};
        list->SetComputeRootSignature(m_ParticleRoot.Get());list->SetPipelineState(m_ParticleState.Get());list->SetComputeRootShaderResourceView(0,m_ParticleUpload[i][slot]->GetGPUVirtualAddress());list->SetComputeRootUnorderedAccessView(1,m_Deformed[i]->GetGPUVirtualAddress());list->SetComputeRoot32BitConstants(2,4,&parameters,0);list->Dispatch((capacity*6+63)/64,1,1);
        std::swap(barrier.Transition.StateBefore,barrier.Transition.StateAfter);list->ResourceBarrier(1,&barrier);m_DeformedReadable[i]=true;m_ParticleRevision[i]=cloud.revision;m_ParticleStill[i]=!fresh;
        if(i<m_Bottom.size()){Microsoft::WRL::ComPtr<ID3D12GraphicsCommandList4> commands;if(FAILED(list->QueryInterface(IID_PPV_ARGS(&commands))))throw std::runtime_error("RT particle DXR commands unavailable");
            D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_DESC build{};build.Inputs.Type=D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL;build.Inputs.DescsLayout=D3D12_ELEMENTS_LAYOUT_ARRAY;build.Inputs.NumDescs=1;build.Inputs.pGeometryDescs=&m_Geometry[i];build.Inputs.Flags=D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PREFER_FAST_BUILD;
            build.DestAccelerationStructureData=m_Bottom[i]->GetGPUVirtualAddress();build.ScratchAccelerationStructureData=m_BlasScratch[i]->GetGPUVirtualAddress();D3D12_RESOURCE_BARRIER uav{};uav.Type=D3D12_RESOURCE_BARRIER_TYPE_UAV;commands->ResourceBarrier(1,&uav);commands->BuildRaytracingAccelerationStructure(&build,0,nullptr);commands->ResourceBarrier(1,&uav);}
        return true;
    }
    void D3D12RaytracingScene::RefitBottom(ID3D12GraphicsCommandList* list,size_t i){
        if(i>=m_Bottom.size()||!m_Bottom[i])return;Microsoft::WRL::ComPtr<ID3D12GraphicsCommandList4> commands;if(FAILED(list->QueryInterface(IID_PPV_ARGS(&commands))))throw std::runtime_error("RT refit DXR commands unavailable");
        D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_DESC build{};build.Inputs.Type=D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL;build.Inputs.DescsLayout=D3D12_ELEMENTS_LAYOUT_ARRAY;build.Inputs.NumDescs=1;build.Inputs.pGeometryDescs=&m_Geometry[i];
        build.Inputs.Flags=D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_ALLOW_UPDATE|D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PERFORM_UPDATE|D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PREFER_FAST_TRACE;build.SourceAccelerationStructureData=build.DestAccelerationStructureData=m_Bottom[i]->GetGPUVirtualAddress();if(i<m_ClothRebuild.size()&&m_ClothRebuild[i]){build.Inputs.Flags&=~D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PERFORM_UPDATE;build.SourceAccelerationStructureData=0;m_ClothRebuild[i]=false;}build.ScratchAccelerationStructureData=m_BlasScratch[i]->GetGPUVirtualAddress();
        D3D12_RESOURCE_BARRIER uav{};uav.Type=D3D12_RESOURCE_BARRIER_TYPE_UAV;commands->ResourceBarrier(1,&uav);if(m_OmmBackends[i])m_OmmBackends[i]->RecordBlas(commands.Get(),m_Geometry[i].Triangles,build.DestAccelerationStructureData,build.ScratchAccelerationStructureData,true,true);else commands->BuildRaytracingAccelerationStructure(&build,0,nullptr);commands->ResourceBarrier(1,&uav);
    }
    bool D3D12RaytracingScene::DeformCloth(ID3D12GraphicsCommandList* list,const SceneObject& object,size_t i,UINT slot){
        const auto& cloth=*object.cloth;auto vertices=SourceVertexView(UINT(i));const UINT count=vertices.SizeInBytes/vertices.StrideInBytes;
        if(cloth.positions.size()!=count||cloth.previous.size()!=count||cloth.normals.size()!=count)throw std::runtime_error("Cloth vertex count does not match its mesh.");
        // Unchanged simulation: one more pass with previous = current so motion vectors settle, then skip.
        // Torn cloth: a new index list (same count, torn triangles degenerate) and a full BLAS build instead of a refit.
        if(cloth.topology!=m_ClothTopology[i]&&!cloth.indices.empty()&&cloth.indices.size()==m_Geometry[i].Triangles.IndexCount){m_ClothTopology[i]=cloth.topology;if(m_ClothIndices[i])m_RetiredClothIndices.push_back(m_ClothIndices[i]);Microsoft::WRL::ComPtr<ID3D12Device> device;if(FAILED(list->GetDevice(IID_PPV_ARGS(&device))))throw std::runtime_error("RT torn cloth device unavailable");m_ClothIndices[i]=Buffer(device.Get(),UINT64(cloth.indices.size())*4,D3D12_RESOURCE_STATE_GENERIC_READ,true);void* mapped=nullptr;D3D12_RANGE none{0,0};if(FAILED(m_ClothIndices[i]->Map(0,&none,&mapped)))throw std::runtime_error("RT torn cloth index map failed");std::memcpy(mapped,cloth.indices.data(),cloth.indices.size()*4);m_ClothIndices[i]->Unmap(0,nullptr);
         m_Geometry[i].Triangles.IndexBuffer=m_ClothIndices[i]->GetGPUVirtualAddress();m_Geometry[i].Triangles.IndexFormat=DXGI_FORMAT_R32_UINT;m_ClothRebuild[i]=true;m_ParticleStill[i]=false;}
        const bool fresh=cloth.revision!=m_ClothRevision[i];if(!fresh&&m_DeformedReadable[i]&&m_ParticleStill[i])return false;
        void* data=nullptr;D3D12_RANGE read{0,0};if(FAILED(m_ClothUpload[i][slot]->Map(0,&read,&data)))throw std::runtime_error("RT cloth upload map failed");auto* packed=static_cast<DirectX::XMFLOAT4*>(data);
        for(UINT v=0;v<count;++v){const auto& p=cloth.positions[v];const auto& q=fresh?cloth.previous[v]:p;const auto& n=cloth.normals[v];packed[v*3]={p.x,p.y,p.z,1};packed[v*3+1]={q.x,q.y,q.z,1};packed[v*3+2]={n.x,n.y,n.z,0};}m_ClothUpload[i][slot]->Unmap(0,nullptr);
        D3D12_RESOURCE_BARRIER barrier{};barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;barrier.Transition={m_Deformed[i].Get(),D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_UNORDERED_ACCESS};if(m_DeformedReadable[i])list->ResourceBarrier(1,&barrier);
        // RtSkin.cso cloth mode: morph = 2 reads the uploaded records from the morph slot; no skin, no wind.
        struct Parameters{UINT count,morph,skin,padding;std::array<float,12> weights,previous;DirectX::XMFLOAT4 wind,oldWind;} parameters{count,2u,0u,0,{},{},{0,0,0,0},{0,0,0,0}};static_assert(sizeof(parameters)==144);
        list->SetComputeRootSignature(m_SkinRoot.Get());list->SetPipelineState(m_SkinState.Get());list->SetComputeRootShaderResourceView(0,SourceVertexResource(UINT(i))->GetGPUVirtualAddress());list->SetComputeRootShaderResourceView(1,m_ClothUpload[i][slot]->GetGPUVirtualAddress());list->SetComputeRootShaderResourceView(2,m_BoneUpload[i][slot]->GetGPUVirtualAddress());list->SetComputeRootUnorderedAccessView(3,m_Deformed[i]->GetGPUVirtualAddress());list->SetComputeRoot32BitConstants(4,36,&parameters,0);list->Dispatch((count+63)/64,1,1);
        std::swap(barrier.Transition.StateBefore,barrier.Transition.StateAfter);list->ResourceBarrier(1,&barrier);m_DeformedReadable[i]=true;m_ClothRevision[i]=cloth.revision;m_ParticleStill[i]=!fresh;RefitBottom(list,i);return true;
    }
    // Skinned / morphed / wind meshes, batched (2026-12-02, huge-map benchmark: 64 walking characters cost ~9 ms GPU and
    // ~6 ms CPU when every mesh ran skin -> barrier -> BLAS refit -> barrier on its own): all skin dispatches run between
    // one pair of barrier batches, then every BLAS refit back to back between two global UAV barriers, so the GPU
    // overlaps them. A mesh whose pose, morphs and wind did not change is skipped, after one extra pass that makes its
    // previous-frame positions equal to the current ones (motion vectors settle to zero). Only used bones are uploaded.
    bool D3D12RaytracingScene::Deform(ID3D12GraphicsCommandList* list,const Scene& scene,UINT slot,float windTime,bool windEnabled){
        if(!std::isfinite(windTime))throw std::invalid_argument("Non-finite RT wind time");
        if(!m_SkinState)return false;bool anyChanged=false;
        if(m_DeformSettling.size()!=m_Meshes.size())m_DeformSettling.assign(m_Meshes.size(),0);
        struct Job{size_t mesh;bool refit;};std::vector<Job> jobs;std::vector<D3D12_RESOURCE_BARRIER> toWrite,toRead;
        std::array<DirectX::XMFLOAT4X4,256> current,normal;
        for(size_t i=0;i<m_Meshes.size();++i)if(m_DynamicObjects[i]>=0){const auto& object=scene.GetObjects().at(m_DynamicObjects[i]);
            if(m_ParticleMeshes[i]){if(DeformParticles(list,object,i,slot))anyChanged=true;continue;}
            if(object.cloth){if(DeformCloth(list,object,i,slot))anyChanged=true;continue;}
            size_t bones=0;
            if(object.skeleton){bones=object.skeleton->asset->bones.size();if(bones>256)throw std::runtime_error("RT bone capacity exceeded");std::copy_n(object.skeleton->matrices.begin(),bones,current.begin());std::copy_n(object.skeleton->normalMatrices.begin(),bones,normal.begin());}
            auto weights=object.morphDefaults;if(object.skeleton){auto animated=object.skeleton->animatedMorphs.find(object.morphNode);if(animated!=object.skeleton->animatedMorphs.end())weights=animated->second;for(unsigned m=0;m<12;++m){auto value=object.skeleton->morphs.find(object.morphNames[m]);if(value!=object.skeleton->morphs.end())weights[m]=value->second;}}
            if(!std::isfinite(object.material.windStrength)||!std::isfinite(object.material.windPhase))throw std::invalid_argument("Non-finite RT wind material");
            DirectX::XMFLOAT4 wind{windTime,m_DeformedReadable[i]?m_LastWind[i].x:windTime,windEnabled?std::clamp(object.material.windStrength,0.f,.5f):0.f,object.material.windPhase};
            // Bones past the skeleton stay identity (the shader indexes only used bones; the stored copies are compared).
            const size_t used=object.skeleton?bones:0;auto& lastBones=m_LastBones[i];auto& lastNormals=m_LastNormals[i];
            const bool posed=!m_DeformedReadable[i]||std::memcmp(current.data(),lastBones.data(),sizeof(DirectX::XMFLOAT4X4)*used)!=0||std::memcmp(normal.data(),lastNormals.data(),sizeof(DirectX::XMFLOAT4X4)*used)!=0;
            const bool changed=(wind.z>0&&wind.x!=wind.y)||wind.z!=m_LastWind[i].z||wind.w!=m_LastWind[i].w||posed||std::memcmp(weights.data(),m_LastMorphs[i].data(),sizeof(weights));anyChanged|=changed;
            // Unchanged now and settled last frame: the deformed buffer already holds current = previous.
            if(!changed&&!m_DeformSettling[i])continue;m_DeformSettling[i]=changed?1:0;
            const bool readable=m_DeformedReadable[i];auto previousWeights=readable?m_LastMorphs[i]:weights;
            void* data=nullptr;D3D12_RANGE read{0,0};if(FAILED(m_BoneUpload[i][slot]->Map(0,&read,&data)))throw std::runtime_error("RT bone upload map failed");
            auto* pose=static_cast<DirectX::XMFLOAT4X4*>(data);const size_t upload=std::max<size_t>(used,1);
            if(!object.skeleton){const auto identity=[]{DirectX::XMFLOAT4X4 m;DirectX::XMStoreFloat4x4(&m,DirectX::XMMatrixIdentity());return m;}();for(size_t block=0;block<4;++block)pose[block*256]=identity;}
            else{std::memcpy(pose,current.data(),sizeof(DirectX::XMFLOAT4X4)*upload);std::memcpy(pose+256,(readable?lastBones:current).data(),sizeof(DirectX::XMFLOAT4X4)*upload);std::memcpy(pose+512,normal.data(),sizeof(DirectX::XMFLOAT4X4)*upload);std::memcpy(pose+768,(readable?lastNormals:normal).data(),sizeof(DirectX::XMFLOAT4X4)*upload);}
            m_BoneUpload[i][slot]->Unmap(0,nullptr);
            auto vertices=SourceVertexView(UINT(i));struct Parameters{UINT count,morph,skin,padding;std::array<float,12> weights,previous;DirectX::XMFLOAT4 wind,oldWind;} parameters{vertices.SizeInBytes/vertices.StrideInBytes,m_Meshes[i]->GetMorphView().StrideInBytes?1u:0u,object.skeleton?1u:0u,0,weights,previousWeights,wind,readable?DirectX::XMFLOAT4{m_LastWind[i].x,m_LastWind[i].z,m_LastWind[i].w,0}:DirectX::XMFLOAT4{wind.x,wind.z,wind.w,0}};static_assert(sizeof(parameters)==144);
            m_SkinParameters.resize(std::max(m_SkinParameters.size(),jobs.size()+1));std::memcpy(&m_SkinParameters[jobs.size()],&parameters,sizeof(parameters));
            D3D12_RESOURCE_BARRIER barrier{};barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;barrier.Transition={m_Deformed[i].Get(),D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_UNORDERED_ACCESS};if(readable)toWrite.push_back(barrier);
            std::swap(barrier.Transition.StateBefore,barrier.Transition.StateAfter);toRead.push_back(barrier);
            m_DeformedReadable[i]=true;std::copy_n(current.begin(),used,lastBones.begin());std::copy_n(normal.begin(),used,lastNormals.begin());m_LastMorphs[i]=weights;m_LastWind[i]=wind;
            jobs.push_back({i,changed&&i<m_Bottom.size()});
        }
        if(jobs.empty())return anyChanged;
        if(!toWrite.empty())list->ResourceBarrier(UINT(toWrite.size()),toWrite.data());
        list->SetComputeRootSignature(m_SkinRoot.Get());list->SetPipelineState(m_SkinState.Get());
        for(size_t j=0;j<jobs.size();++j){const size_t i=jobs[j].mesh;const UINT count=SourceVertexView(UINT(i)).SizeInBytes/SourceVertexView(UINT(i)).StrideInBytes;
            list->SetComputeRootShaderResourceView(0,SourceVertexResource(UINT(i))->GetGPUVirtualAddress());list->SetComputeRootShaderResourceView(1,m_Meshes[i]->GetMorphResource()->GetGPUVirtualAddress());list->SetComputeRootShaderResourceView(2,m_BoneUpload[i][slot]->GetGPUVirtualAddress());list->SetComputeRootUnorderedAccessView(3,m_Deformed[i]->GetGPUVirtualAddress());list->SetComputeRoot32BitConstants(4,36,&m_SkinParameters[j],0);list->Dispatch((count+63)/64,1,1);}
        list->ResourceBarrier(UINT(toRead.size()),toRead.data());
        bool refits=false;for(auto& job:jobs)refits|=job.refit;if(!refits)return anyChanged;
        Microsoft::WRL::ComPtr<ID3D12GraphicsCommandList4> commands;if(FAILED(list->QueryInterface(IID_PPV_ARGS(&commands))))throw std::runtime_error("RT deform DXR commands unavailable");
        D3D12_RESOURCE_BARRIER uav{};uav.Type=D3D12_RESOURCE_BARRIER_TYPE_UAV;commands->ResourceBarrier(1,&uav);
        for(auto& job:jobs)if(job.refit){const size_t i=job.mesh;D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_DESC build{};build.Inputs.Type=D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL;build.Inputs.DescsLayout=D3D12_ELEMENTS_LAYOUT_ARRAY;build.Inputs.NumDescs=1;build.Inputs.pGeometryDescs=&m_Geometry[i];build.Inputs.Flags=D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_ALLOW_UPDATE|D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PERFORM_UPDATE|D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PREFER_FAST_TRACE;build.SourceAccelerationStructureData=build.DestAccelerationStructureData=m_Bottom[i]->GetGPUVirtualAddress();build.ScratchAccelerationStructureData=m_BlasScratch[i]->GetGPUVirtualAddress();
            if(m_CurveMeshes[i])D3D12Lss::RecordBlas(commands.Get(),VertexView(UINT(i)),build.DestAccelerationStructureData,build.ScratchAccelerationStructureData,true,true);else if(m_OmmBackends[i])m_OmmBackends[i]->RecordBlas(commands.Get(),m_Geometry[i].Triangles,build.DestAccelerationStructureData,build.ScratchAccelerationStructureData,true,true);else commands->BuildRaytracingAccelerationStructure(&build,0,nullptr);}
        commands->ResourceBarrier(1,&uav);
        return anyChanged;
    }

}





