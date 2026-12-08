#include "RasterShader.h"
#include "D3D12Pipeline.h"
#include "D3D12CommandContext.h"
#include "Engine/world/Scene.h"
#include "Engine/renderer/resources/HdrImage.h"
#include <DirectXPackedVector.h>
#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <d3dcompiler.h>

namespace e999
{
struct D3D12Pipeline::DynamicProbe
{
    DirectX::XMFLOAT3 position{},minimum{},maximum{};
    int index=-1;
    UINT face=0,published=0;
    Scene snapshot;
    std::shared_ptr<D3D12Pipeline> capture;
    std::unique_ptr<D3D12CommandContext> context;
    Microsoft::WRL::ComPtr<ID3D12Resource> target,staging,cubes[2];
    Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> rtvs,srv;
    Microsoft::WRL::ComPtr<ID3D12RootSignature> root;
    Microsoft::WRL::ComPtr<ID3D12PipelineState> filter;
    Microsoft::WRL::ComPtr<ID3D12CommandAllocator> allocator;
    Microsoft::WRL::ComPtr<ID3D12GraphicsCommandList> list;
    Microsoft::WRL::ComPtr<ID3D12Fence> fence;
    UINT64 fenceValue=0;
    std::chrono::steady_clock::time_point lastSubmission{};
};

void D3D12Pipeline::ConfigureDynamicProbe(const DirectX::XMFLOAT3& position,
    const DirectX::XMFLOAT3& minimum,const DirectX::XMFLOAT3& maximum,int probeIndex)
{
    const auto valid=[](float p,float lo,float hi){return std::isfinite(p)&&std::isfinite(lo)&&std::isfinite(hi)&&lo<p&&p<hi;};
    if (probeIndex< -1 || probeIndex>63 || !valid(position.x,minimum.x,maximum.x)
        || !valid(position.y,minimum.y,maximum.y) || !valid(position.z,minimum.z,maximum.z))
        throw std::invalid_argument("Invalid dynamic reflection probe bounds/index.");
    auto probe=std::make_shared<DynamicProbe>();
    probe->position=position; probe->minimum=minimum; probe->maximum=maximum; probe->index=probeIndex;
    m_DynamicProbe=std::move(probe); m_DynamicProbeUpdates=0;
}

void D3D12Pipeline::UpdateDynamicProbe(const GraphicsDevice& graphicsDevice,const Scene& scene,bool asynchronous)
{
    const auto& device=D3D12Device::From(graphicsDevice);
    if (!m_DynamicProbeEnabled || !m_DynamicProbe) return;
    if(asynchronous && m_DynamicProbeFrameBudget>0)
    {
        double renderTime=0;
        for(double time:m_GpuTimes) renderTime+=time;
        if(renderTime>m_DynamicProbeFrameBudget && std::chrono::steady_clock::now()-m_DynamicProbe->lastSubmission<std::chrono::milliseconds(75)) return;
    }
    using namespace DirectX;
    using Microsoft::WRL::ComPtr;
    constexpr UINT size=256,mips=9;
    auto& probe=*m_DynamicProbe;
    if (probe.fence && probe.fence->GetCompletedValue()<probe.fenceValue)
    {
        if (asynchronous) return;
        probe.context->WaitForGpu();
    }
    auto* gpu=device.GetDevice();
    const auto check=[](HRESULT hr){if(FAILED(hr))throw std::runtime_error("Dynamic reflection probe GPU operation failed.");};
    if (!probe.capture)
    {
        probe.capture=std::make_shared<D3D12Pipeline>(device,size,size,&m_Environment);
        auto& capture=*probe.capture;
        capture.m_ProbeCapture=true; capture.SetLocalReflectionEnabled(false);
        capture.SetTaaEnabled(false); capture.SetSsrEnabled(false); capture.SetSsaoEnabled(false);
        capture.SetFogEnabled(false); capture.SetAutoExposureEnabled(false); capture.SetBloomEnabled(false);
        probe.context=std::make_unique<D3D12CommandContext>(device);
        D3D12_HEAP_PROPERTIES heap{}; heap.Type=D3D12_HEAP_TYPE_DEFAULT;
        auto desc=capture.m_HdrColor->GetDesc();
        check(gpu->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_COMMON,nullptr,IID_PPV_ARGS(&probe.target)));
        desc.DepthOrArraySize=6; desc.MipLevels=1; desc.Flags=D3D12_RESOURCE_FLAG_NONE;
        check(gpu->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,nullptr,IID_PPV_ARGS(&probe.staging)));
        desc.MipLevels=mips; desc.Flags=D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
        for (auto& cube:probe.cubes)
            check(gpu->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,nullptr,IID_PPV_ARGS(&cube)));
        D3D12_DESCRIPTOR_HEAP_DESC hd{}; hd.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV; hd.NumDescriptors=1+2*6*mips;
        check(gpu->CreateDescriptorHeap(&hd,IID_PPV_ARGS(&probe.rtvs)));
        auto rtv=probe.rtvs->GetCPUDescriptorHandleForHeapStart(); const UINT stride=gpu->GetDescriptorHandleIncrementSize(hd.Type);
        gpu->CreateRenderTargetView(probe.target.Get(),nullptr,rtv); rtv.ptr+=stride;
        for (auto& cube:probe.cubes) for(UINT face=0;face<6;++face) for(UINT mip=0;mip<mips;++mip)
        {
            D3D12_RENDER_TARGET_VIEW_DESC view{}; view.Format=DXGI_FORMAT_R16G16B16A16_FLOAT;
            view.ViewDimension=D3D12_RTV_DIMENSION_TEXTURE2DARRAY;
            view.Texture2DArray.MipSlice=mip; view.Texture2DArray.FirstArraySlice=face; view.Texture2DArray.ArraySize=1;
            gpu->CreateRenderTargetView(cube.Get(),&view,rtv); rtv.ptr+=stride;
        }
        hd.Type=D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV; hd.NumDescriptors=1; hd.Flags=D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
        check(gpu->CreateDescriptorHeap(&hd,IID_PPV_ARGS(&probe.srv)));
        D3D12_SHADER_RESOURCE_VIEW_DESC view{}; view.Format=DXGI_FORMAT_R16G16B16A16_FLOAT;
        view.ViewDimension=D3D12_SRV_DIMENSION_TEXTURECUBE; view.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        view.TextureCube.MipLevels=1;
        gpu->CreateShaderResourceView(probe.staging.Get(),&view,probe.srv->GetCPUDescriptorHandleForHeapStart());
        D3D12_DESCRIPTOR_RANGE range{}; range.RangeType=D3D12_DESCRIPTOR_RANGE_TYPE_SRV; range.NumDescriptors=1; range.BaseShaderRegister=5;
        D3D12_ROOT_PARAMETER parameters[2]{};
        parameters[0].ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        parameters[0].DescriptorTable={1,&range}; parameters[0].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
        parameters[1].ParameterType=D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
        parameters[1].Constants={1,0,20}; parameters[1].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
        D3D12_STATIC_SAMPLER_DESC sampler{}; sampler.Filter=D3D12_FILTER_MIN_MAG_MIP_LINEAR;
        sampler.AddressU=sampler.AddressV=sampler.AddressW=D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
        sampler.ShaderRegister=2; sampler.MaxLOD=D3D12_FLOAT32_MAX; sampler.ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
        D3D12_ROOT_SIGNATURE_DESC root{}; root.NumParameters=2; root.pParameters=parameters;
        root.NumStaticSamplers=1; root.pStaticSamplers=&sampler;
        ComPtr<ID3DBlob> blob,error;
        check(D3D12SerializeRootSignature(&root,D3D_ROOT_SIGNATURE_VERSION_1,&blob,&error));
        check(gpu->CreateRootSignature(0,blob->GetBufferPointer(),blob->GetBufferSize(),IID_PPV_ARGS(&probe.root)));
        wchar_t executable[32768]{}; GetModuleFileNameW(nullptr,executable,32768);
        const auto shader=std::filesystem::path(executable).parent_path()/L"Shaders"/L"Cube.hlsl";
        ComPtr<ID3DBlob> vs,ps;
        vs=LoadRasterShader(shader,"SkyVS","vs_5_1");
        error.Reset();
        ps=LoadRasterShader(shader,"ProbeFilterPS","ps_5_1");
        D3D12_GRAPHICS_PIPELINE_STATE_DESC state{}; state.pRootSignature=probe.root.Get();
        state.VS={vs->GetBufferPointer(),vs->GetBufferSize()}; state.PS={ps->GetBufferPointer(),ps->GetBufferSize()};
        state.RasterizerState.FillMode=D3D12_FILL_MODE_SOLID; state.RasterizerState.CullMode=D3D12_CULL_MODE_NONE;
        state.RasterizerState.DepthClipEnable=TRUE;
        auto& blend=state.BlendState.RenderTarget[0]; blend.SrcBlend=blend.SrcBlendAlpha=D3D12_BLEND_ONE;
        blend.DestBlend=blend.DestBlendAlpha=D3D12_BLEND_ZERO; blend.BlendOp=blend.BlendOpAlpha=D3D12_BLEND_OP_ADD;
        blend.LogicOp=D3D12_LOGIC_OP_NOOP; blend.RenderTargetWriteMask=D3D12_COLOR_WRITE_ENABLE_ALL;
        state.DepthStencilState.DepthFunc=D3D12_COMPARISON_FUNC_ALWAYS;
        state.DepthStencilState.StencilReadMask=state.DepthStencilState.StencilWriteMask=D3D12_DEFAULT_STENCIL_READ_MASK;
        state.DepthStencilState.FrontFace={D3D12_STENCIL_OP_KEEP,D3D12_STENCIL_OP_KEEP,D3D12_STENCIL_OP_KEEP,D3D12_COMPARISON_FUNC_ALWAYS};
        state.DepthStencilState.BackFace=state.DepthStencilState.FrontFace;
        state.SampleMask=UINT_MAX; state.PrimitiveTopologyType=D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        state.NumRenderTargets=1; state.RTVFormats[0]=DXGI_FORMAT_R16G16B16A16_FLOAT; state.SampleDesc.Count=1;
        check(gpu->CreateGraphicsPipelineState(&state,IID_PPV_ARGS(&probe.filter)));
        check(gpu->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,IID_PPV_ARGS(&probe.allocator)));
        check(gpu->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,probe.allocator.Get(),nullptr,IID_PPV_ARGS(&probe.list)));
        check(probe.list->Close());
        check(gpu->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&probe.fence)));
    }
    if (probe.face==0)
    {
        probe.snapshot=Scene();
        for (const auto& object:scene.GetObjects())
            if (probe.index<0 ? object.visibleInReflectionProbe : object.reflectionProbe!=probe.index) probe.snapshot.Add(object);
        for (const auto& light:scene.GetLights()) probe.snapshot.AddLight(light);
        for (const auto& decal:scene.GetDecals()) probe.snapshot.AddDecal(decal);
        probe.capture->SetSceneLighting(m_EnvironmentIntensity,m_SunIntensity);
        probe.capture->SetHdriEnabled(m_Environment.IsHdriEnabled());
        probe.capture->SetWindEnabled(m_WindEnabled);
        probe.capture->SetSubsurfaceEnabled(m_SubsurfaceEnabled);
        probe.capture->SetDecalsEnabled(m_DecalsEnabled);
        probe.capture->SetOrderIndependentTransparency(m_OitEnabled);
        probe.capture->m_WindTime=m_WindTime;
    }
    const XMFLOAT3 directions[]={{1,0,0},{-1,0,0},{0,1,0},{0,-1,0},{0,0,1},{0,0,-1}};
    const XMFLOAT3 ups[]={{0,1,0},{0,1,0},{0,0,-1},{0,0,1},{0,1,0},{0,1,0}};
    const auto perspective=XMMatrixPerspectiveFovLH(XM_PIDIV2,1,.1f,300);
    const bool captureFace=probe.face<6;
    if(captureFace)
    {
    XMFLOAT4X4 vp;
    XMStoreFloat4x4(&vp,XMMatrixLookToLH(XMLoadFloat3(&probe.position),XMLoadFloat3(&directions[probe.face]),XMLoadFloat3(&ups[probe.face]))*perspective);
    const float clear[4]={0,0,0,1};
    probe.context->RenderScene(probe.target.Get(),probe.rtvs->GetCPUDescriptorHandleForHeapStart(),clear,*probe.capture,probe.snapshot,vp,probe.position,asynchronous);
    }
    check(probe.allocator->Reset()); check(probe.list->Reset(probe.allocator.Get(),nullptr));
    auto* list=probe.list.Get();
    const auto transition=[&](ID3D12Resource* resource,D3D12_RESOURCE_STATES before,D3D12_RESOURCE_STATES after)
    {
        D3D12_RESOURCE_BARRIER barrier{}; barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barrier.Transition={resource,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,before,after}; list->ResourceBarrier(1,&barrier);
    };
    D3D12_TEXTURE_COPY_LOCATION from{},to{};
    from.Type=to.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    if(captureFace)
    {
    transition(probe.target.Get(),D3D12_RESOURCE_STATE_COMMON,D3D12_RESOURCE_STATE_COPY_SOURCE);
    transition(probe.staging.Get(),D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_COPY_DEST);
    from.pResource=probe.target.Get(); from.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    to.pResource=probe.staging.Get(); to.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX; to.SubresourceIndex=probe.face;
    list->CopyTextureRegion(&to,0,0,0,&from,nullptr);
    transition(probe.target.Get(),D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_COMMON);
    transition(probe.staging.Get(),D3D12_RESOURCE_STATE_COPY_DEST,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    ++probe.face;
    }
    const bool filtering=!captureFace || (!asynchronous && probe.face==6);
    const UINT firstFace=captureFace ? 0 : (probe.face-6)*3;
    const UINT endFace=captureFace ? 6 : firstFace+3;
    const bool completed=filtering && endFace==6;
    const UINT output=1-probe.published;
    if (filtering)
    {
        transition(probe.staging.Get(),D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_COPY_SOURCE);
        transition(probe.cubes[output].Get(),D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_COPY_DEST);
        for (UINT face=firstFace;face<endFace;++face)
        {
            from.pResource=probe.staging.Get(); from.SubresourceIndex=face;
            to.pResource=probe.cubes[output].Get(); to.SubresourceIndex=face*mips;
            list->CopyTextureRegion(&to,0,0,0,&from,nullptr);
        }
        transition(probe.staging.Get(),D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        transition(probe.cubes[output].Get(),D3D12_RESOURCE_STATE_COPY_DEST,D3D12_RESOURCE_STATE_RENDER_TARGET);
        list->SetGraphicsRootSignature(probe.root.Get()); list->SetPipelineState(probe.filter.Get());
        ID3D12DescriptorHeap* heaps[]={probe.srv.Get()}; list->SetDescriptorHeaps(1,heaps);
        list->SetGraphicsRootDescriptorTable(0,probe.srv->GetGPUDescriptorHandleForHeapStart());
        list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        for (UINT face=firstFace;face<endFace;++face) for (UINT mip=1;mip<mips;++mip)
        {
            const UINT extent=size>>mip;
            D3D12_VIEWPORT viewport{0,0,float(extent),float(extent),0,1}; D3D12_RECT scissor{0,0,LONG(extent),LONG(extent)};
            list->RSSetViewports(1,&viewport); list->RSSetScissorRects(1,&scissor);
            struct Constants { XMFLOAT4X4 inverse; XMFLOAT4 camera; } constants{};
            XMStoreFloat4x4(&constants.inverse,XMMatrixInverse(nullptr,XMMatrixLookToLH(XMVectorZero(),XMLoadFloat3(&directions[face]),XMLoadFloat3(&ups[face]))*perspective));
            constants.camera.w=float(mip)/(mips-1);
            list->SetGraphicsRoot32BitConstants(1,20,&constants,0);
            auto rtv=probe.rtvs->GetCPUDescriptorHandleForHeapStart();
            rtv.ptr+=gpu->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV)*(1+output*6*mips+face*mips+mip);
            list->OMSetRenderTargets(1,&rtv,FALSE,nullptr); list->DrawInstanced(3,1,0,0);
        }
        list->OMSetRenderTargets(0,nullptr,FALSE,nullptr);
        transition(probe.cubes[output].Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        if(!captureFace) ++probe.face;
    }
    check(list->Close()); ID3D12CommandList* lists[]={list}; device.GetCommandQueue()->ExecuteCommandLists(1,lists);
    check(device.GetCommandQueue()->Signal(probe.fence.Get(),++probe.fenceValue));
    probe.lastSubmission=std::chrono::steady_clock::now();
    if (!asynchronous) probe.context->WaitForGpu();
    if (completed)
    {
        if (probe.index<0)
        {
            m_Environment.SetLocalCubemap(probe.cubes[output]);
            m_ProbePosition=probe.position; m_ProbeMinimum=probe.minimum; m_ProbeMaximum=probe.maximum;
        }
        else
        {
            if (m_ObjectProbes.size()<=size_t(probe.index)) m_ObjectProbes.resize(probe.index+1);
            if (!m_ObjectProbes[probe.index]) m_ObjectProbes[probe.index]=std::make_shared<EnvironmentMap>(m_Environment);
            m_ObjectProbes[probe.index]->SetLocalCubemap(probe.cubes[output]);
            if (!m_Environment.IsLocalEnabled())
            {
                m_Environment.SetLocalCubemap(probe.cubes[output]);
                m_ProbePosition=probe.position; m_ProbeMinimum=probe.minimum; m_ProbeMaximum=probe.maximum;
            }
        }
        probe.face=0; probe.published=output; ++m_DynamicProbeUpdates;
        // Lighting changes are handled by temporal neighborhood clipping.
        // Resetting the whole screen here exposes raster jitter every publication.
        InvalidateTextureDescriptors();
    }
}

void D3D12Pipeline::CaptureReflectionProbe(const GraphicsDevice& graphicsDevice, const Scene& scene,
    const DirectX::XMFLOAT3& position, const DirectX::XMFLOAT3& minimum, const DirectX::XMFLOAT3& maximum, int probeIndex)
{
    const auto& device=D3D12Device::From(graphicsDevice);
    using namespace DirectX;
    using Microsoft::WRL::ComPtr;
    const auto check=[](HRESULT hr) { if (FAILED(hr)) throw std::runtime_error("Reflection probe capture failed."); };
    const auto validAxis=[](float p,float lo,float hi) { return std::isfinite(p) && std::isfinite(lo) && std::isfinite(hi) && lo<p && p<hi; };
    if (!validAxis(position.x,minimum.x,maximum.x) || !validAxis(position.y,minimum.y,maximum.y) || !validAxis(position.z,minimum.z,maximum.z))
        throw std::invalid_argument("Reflection probe must be inside finite bounds.");
    if (probeIndex < -1 || probeIndex > 63) throw std::invalid_argument("Reflection probe index is out of range.");
    constexpr UINT size=256;
    Scene room;
    for (const auto& object:scene.GetObjects()) if(probeIndex<0 ? object.visibleInReflectionProbe : object.reflectionProbe!=probeIndex) room.Add(object);
    for (const auto& light:scene.GetLights()) room.AddLight(light);
    for (const auto& decal:scene.GetDecals()) room.AddDecal(decal);
    D3D12Pipeline capture(device,size,size,&m_Environment);
    capture.m_ProbeCapture=true;
    capture.SetLocalReflectionEnabled(false);
    capture.SetSceneLighting(m_EnvironmentIntensity,m_SunIntensity);
    capture.SetTaaEnabled(false);
    capture.SetSsrEnabled(false);
    capture.SetSsaoEnabled(false);
    capture.SetFogEnabled(false);
    capture.SetAutoExposureEnabled(false);
    capture.SetBloomEnabled(false);
    D3D12CommandContext context(device);
    auto* gpu=device.GetDevice();
    D3D12_HEAP_PROPERTIES heap{}; heap.Type=D3D12_HEAP_TYPE_DEFAULT;
    D3D12_RESOURCE_DESC desc{};
    desc.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D; desc.Width=size; desc.Height=size;
    desc.DepthOrArraySize=1; desc.MipLevels=1; desc.Format=DXGI_FORMAT_R16G16B16A16_FLOAT;
    desc.SampleDesc.Count=1; desc.Flags=D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
    ComPtr<ID3D12Resource> target,readback;
    check(gpu->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_COMMON,nullptr,IID_PPV_ARGS(&target)));
    D3D12_DESCRIPTOR_HEAP_DESC hd{}; hd.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV; hd.NumDescriptors=1;
    ComPtr<ID3D12DescriptorHeap> rtvs;
    check(gpu->CreateDescriptorHeap(&hd,IID_PPV_ARGS(&rtvs)));
    auto rtv=rtvs->GetCPUDescriptorHandleForHeapStart(); gpu->CreateRenderTargetView(target.Get(),nullptr,rtv);
    D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint{}; UINT64 bytes=0;
    gpu->GetCopyableFootprints(&desc,0,1,0,&footprint,nullptr,nullptr,&bytes);
    heap.Type=D3D12_HEAP_TYPE_READBACK;
    D3D12_RESOURCE_DESC buffer{}; buffer.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;
    buffer.Width=bytes; buffer.Height=1; buffer.DepthOrArraySize=1; buffer.MipLevels=1;
    buffer.SampleDesc.Count=1; buffer.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    check(gpu->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&buffer,D3D12_RESOURCE_STATE_COPY_DEST,nullptr,IID_PPV_ARGS(&readback)));
    ComPtr<ID3D12CommandAllocator> allocator;
    ComPtr<ID3D12GraphicsCommandList> list;
    check(gpu->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,IID_PPV_ARGS(&allocator)));
    check(gpu->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,allocator.Get(),nullptr,IID_PPV_ARGS(&list)));
    check(list->Close());
    const XMFLOAT3 directions[]={{1,0,0},{-1,0,0},{0,1,0},{0,-1,0},{0,0,1},{0,0,-1}};
    const XMFLOAT3 ups[]={{0,1,0},{0,1,0},{0,0,-1},{0,0,1},{0,1,0},{0,1,0}};
    std::array<std::vector<float>,6> faces;
    const float clear[4]={0,0,0,1};
    for(UINT face=0;face<6;++face)
    {
        XMFLOAT4X4 vp;
        XMStoreFloat4x4(&vp,XMMatrixLookToLH(XMLoadFloat3(&position),XMLoadFloat3(&directions[face]),XMLoadFloat3(&ups[face]))*XMMatrixPerspectiveFovLH(XM_PIDIV2,1,.1f,100));
        context.RenderScene(target.Get(),rtv,clear,capture,room,vp,position);
        check(allocator->Reset()); check(list->Reset(allocator.Get(),nullptr));
        D3D12_RESOURCE_BARRIER barrier{}; barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barrier.Transition.pResource=target.Get(); barrier.Transition.Subresource=D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        barrier.Transition.StateBefore=D3D12_RESOURCE_STATE_COMMON; barrier.Transition.StateAfter=D3D12_RESOURCE_STATE_COPY_SOURCE;
        list->ResourceBarrier(1,&barrier);
        D3D12_TEXTURE_COPY_LOCATION from{},to{};
        from.pResource=target.Get(); from.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        to.pResource=readback.Get(); to.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT; to.PlacedFootprint=footprint;
        list->CopyTextureRegion(&to,0,0,0,&from,nullptr);
        std::swap(barrier.Transition.StateBefore,barrier.Transition.StateAfter); list->ResourceBarrier(1,&barrier);
        check(list->Close()); ID3D12CommandList* lists[]={list.Get()}; device.GetCommandQueue()->ExecuteCommandLists(1,lists); context.WaitForGpu();
        void* mapped=nullptr; D3D12_RANGE range{0,static_cast<SIZE_T>(bytes)}; check(readback->Map(0,&range,&mapped));
        faces[face].resize(size*size*3);
        for(UINT y=0;y<size;++y) for(UINT x=0;x<size;++x) for(UINT c=0;c<3;++c)
        {
            const auto* row=reinterpret_cast<const PackedVector::HALF*>(static_cast<const unsigned char*>(mapped)+footprint.Offset+y*footprint.Footprint.RowPitch);
            faces[face][(y*size+x)*3+c]=PackedVector::XMConvertHalfToFloat(row[x*4+c]);
        }
        D3D12_RANGE empty{0,0}; readback->Unmap(0,&empty);
    }
    HdrImage panorama; panorama.width=1024; panorama.height=512; panorama.pixels.resize(1024*512*3);
    for(int y=0;y<panorama.height;++y) for(int x=0;x<panorama.width;++x)
    {
        float theta=(y+.5f)/panorama.height*XM_PI, phi=((x+.5f)/panorama.width-.5f)*XM_2PI;
        float dx=std::sin(theta)*std::cos(phi),dy=std::cos(theta),dz=std::sin(theta)*std::sin(phi);
        float ax=std::abs(dx),ay=std::abs(dy),az=std::abs(dz),u,v; UINT face;
        if(ax>=ay && ax>=az) { face=dx>0?0:1; u=(dx>0?-dz:dz)/ax; v=-dy/ax; }
        else if(ay>=az) { face=dy>0?2:3; u=dx/ay; v=(dy>0?dz:-dz)/ay; }
        else { face=dz>0?4:5; u=(dz>0?dx:-dx)/az; v=-dy/az; }
        float fx=std::clamp((u*.5f+.5f)*size-.5f,0.f,float(size-1)),fy=std::clamp((v*.5f+.5f)*size-.5f,0.f,float(size-1));
        UINT x0=UINT(fx),y0=UINT(fy),x1=std::min(x0+1,size-1),y1=std::min(y0+1,size-1);
        float tx=fx-x0,ty=fy-y0;
        for(UINT c=0;c<3;++c) panorama.pixels[(y*panorama.width+x)*3+c]=
            ((1-tx)*faces[face][(y0*size+x0)*3+c]+tx*faces[face][(y0*size+x1)*3+c])*(1-ty)+
            ((1-tx)*faces[face][(y1*size+x0)*3+c]+tx*faces[face][(y1*size+x1)*3+c])*ty;
    }
    if (probeIndex < 0)
    {
        m_Environment.BuildLocalReflection(device,panorama);
        m_ProbePosition=position; m_ProbeMinimum=minimum; m_ProbeMaximum=maximum;
    }
    else
    {
        auto probe=std::make_shared<EnvironmentMap>(m_Environment);
        probe->BuildLocalReflection(device,panorama);
        if (m_ObjectProbes.size()<=static_cast<size_t>(probeIndex)) m_ObjectProbes.resize(probeIndex+1);
        m_ObjectProbes[probeIndex]=std::move(probe);
    }
    InvalidateTextureDescriptors(); ResetTaaHistory();
}
}

