#include "RasterShader.h"
#include "D3D12Pipeline.h"
#include "D3D12RasterFrame.h"
#include "D3D12CommandContext.h"
#include "Engine/renderer/scene/Visibility.h"
#include "Engine/renderer/resources/Mesh.h"
#include "Engine/renderer/resources/Texture.h"
#include "Engine/world/Scene.h"
#include "Engine/renderer/scene/Camera.h"
#include "Engine/core/Log.h"
#include "Engine/core/Parallel.h"
#include "Engine/core/HardwareProbe.h"
#include "D3D12RaytracingScene.h"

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

namespace e999
{
    namespace
    {
        // hybrid: the DXIL E999_HYBRID build of the same entry (*_6_5, precompiled by DXC).
        Microsoft::WRL::ComPtr<ID3DBlob> CompileShader(bool hybrid,
            const std::filesystem::path& path, const char* entry, const char* target)
        {
            std::string name(target);
            if (hybrid && name.size() > 4 && name.compare(name.size() - 4, 4, "_5_1") == 0) name.replace(name.size() - 4, 4, "_6_5");
            return LoadRasterShader(path,entry,name.c_str());
        }

        // SSR inputs the opaque pass writes beside HDR colour (Cube.hlsl OpaqueOutput): normal / roughness / self-hit
        // flag, reflection weight and the environment reflection a screen hit replaces.
        constexpr DXGI_FORMAT ReflectionFormats[3] = {DXGI_FORMAT_R16G16B16A16_FLOAT, DXGI_FORMAT_R11G11B10_FLOAT, DXGI_FORMAT_R11G11B10_FLOAT};
        // write = false: the targets are declared (bound in the same pass) but this pipeline leaves them untouched.
        D3D12_GRAPHICS_PIPELINE_STATE_DESC ReflectionTargets(D3D12_GRAPHICS_PIPELINE_STATE_DESC desc, bool write)
        {
            desc.NumRenderTargets = 4;
            for (UINT i = 0; i < 3; ++i) desc.RTVFormats[1+i] = ReflectionFormats[i];
            desc.BlendState.IndependentBlendEnable = TRUE;
            for (UINT i = 1; i < 4; ++i)
            {
                desc.BlendState.RenderTarget[i] = desc.BlendState.RenderTarget[0];
                desc.BlendState.RenderTarget[i].BlendEnable = FALSE;
                desc.BlendState.RenderTarget[i].RenderTargetWriteMask = write ? D3D12_COLOR_WRITE_ENABLE_ALL : 0;
            }
            return desc;
        }
    }

    void D3D12Pipeline::SetBakedLighting(const GraphicsDevice& graphicsDevice, const BakedLighting* lighting)
    {
        const auto& device = D3D12Device::From(graphicsDevice);
        m_TextureDescriptorsReady = false; ResetTaaHistory();
        if (!lighting) { m_BakedEnabled = false; for (auto& texture : m_Baked) texture.Reset(); return; }
        lighting->Validate();
        D3D12CommandContext context(device);
        const std::vector<DirectX::XMFLOAT4>* channels[3] = { &lighting->red, &lighting->green, &lighting->blue };
        for (unsigned c = 0; c < 3; ++c)
        {
            D3D12_HEAP_PROPERTIES heap{}; heap.Type = D3D12_HEAP_TYPE_DEFAULT;
            D3D12_RESOURCE_DESC desc{}; desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE3D; desc.Width = lighting->nx; desc.Height = lighting->ny; desc.DepthOrArraySize = UINT16(lighting->nz); desc.MipLevels = 1; desc.Format = DXGI_FORMAT_R32G32B32A32_FLOAT; desc.SampleDesc.Count = 1;
            Check(m_Device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc, D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(m_Baked[c].ReleaseAndGetAddressOf())), "Baked lighting volume allocation failed.");
            std::vector<D3D12_PLACED_SUBRESOURCE_FOOTPRINT> footprints(1); UINT64 bytes = 0; m_Device->GetCopyableFootprints(&desc, 0, 1, 0, footprints.data(), nullptr, nullptr, &bytes);
            heap.Type = D3D12_HEAP_TYPE_UPLOAD; D3D12_RESOURCE_DESC buffer{}; buffer.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER; buffer.Width = bytes; buffer.Height = buffer.DepthOrArraySize = buffer.MipLevels = buffer.SampleDesc.Count = 1; buffer.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
            Microsoft::WRL::ComPtr<ID3D12Resource> upload; Check(m_Device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &buffer, D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(&upload)), "Baked lighting upload allocation failed.");
            unsigned char* mapped = nullptr; D3D12_RANGE none{ 0, 0 }; Check(upload->Map(0, &none, reinterpret_cast<void**>(&mapped)), "Baked lighting upload map failed.");
            const auto& footprint = footprints[0].Footprint;
            for (unsigned z = 0; z < lighting->nz; ++z) for (unsigned y = 0; y < lighting->ny; ++y)
                std::memcpy(mapped + footprints[0].Offset + (size_t(z) * footprint.Height + y) * footprint.RowPitch, channels[c]->data() + (size_t(z) * lighting->ny + y) * lighting->nx, size_t(lighting->nx) * sizeof(DirectX::XMFLOAT4));
            upload->Unmap(0, nullptr);
            context.UploadTexture(m_Baked[c].Get(), upload.Get(), footprints);
            context.WaitForGpu();
        }
        m_BakedMinimum = lighting->minimum; m_BakedMaximum = lighting->maximum; m_BakedCells[0] = lighting->nx; m_BakedCells[1] = lighting->ny; m_BakedCells[2] = lighting->nz; m_BakedEnabled = true;
    }
    D3D12Pipeline::D3D12Pipeline(const D3D12Device& device, UINT width, UINT height, const EnvironmentMap* sharedEnvironment, bool hybrid, bool probeGridCapture)
        : RasterRenderer(width, height), m_Environment(sharedEnvironment ? *sharedEnvironment : EnvironmentMap(device)), m_Device(device.GetDevice())
    {
        if (probeGridCapture) { m_ProbeGridCapture = true; m_ShadowSize = ProbeCaptureShadowSize; m_LocalShadowSize = ProbeCaptureLocalShadowSize; }
        m_Hybrid = hybrid && HybridSupported(device);

        wchar_t executable[32768]{};
        const DWORD length = GetModuleFileNameW(nullptr, executable, 32768);
        if (length == 0 || length >= 32768)
            throw std::runtime_error("Executable path query failed.");
        Check(device.GetCommandQueue()->GetTimestampFrequency(&m_TimestampFrequency), "GPU timestamp frequency unavailable.");
        const auto shaderPath = std::filesystem::path(executable).parent_path() / L"Shaders" / L"Cube.hlsl";
        const auto vs = CompileShader(m_Hybrid, shaderPath, "VSMain", "vs_5_1");
        const auto ps = CompileShader(m_Hybrid, shaderPath, "PSMain", "ps_5_1");
        const auto fastPs = CompileShader(m_Hybrid, shaderPath, "FastPS", "ps_5_1");
        const auto shadowPs = CompileShader(m_Hybrid, shaderPath, "ShadowPS", "ps_5_1");
        const auto shadowVs = CompileShader(m_Hybrid, shaderPath, "ShadowVS", "vs_5_1");
        const auto shadowMaskPs = CompileShader(m_Hybrid, shaderPath, "ShadowMaskPS", "ps_5_1");
        const auto glassPs = CompileShader(m_Hybrid, shaderPath, "GlassPS", "ps_5_1");
        const auto skyVs = CompileShader(m_Hybrid, shaderPath, "SkyVS", "vs_5_1");
        const auto skyPs = CompileShader(m_Hybrid, shaderPath, "SkyPS", "ps_5_1");

        D3D12_ROOT_PARAMETER parameter{};
        parameter.ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;

        parameter.Descriptor.ShaderRegister = 0;
        parameter.ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
        D3D12_ROOT_SIGNATURE_DESC root{};
        D3D12_DESCRIPTOR_RANGE range{};
        range.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
        range.NumDescriptors = 1;
        range.BaseShaderRegister = 0;
        D3D12_ROOT_PARAMETER parameters[11] = { parameter };
        parameters[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        parameters[1].DescriptorTable.NumDescriptorRanges = 1;
        parameters[1].DescriptorTable.pDescriptorRanges = &range;
        parameters[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
        // Bindless material maps (t0.., space2): one unbounded table starting at object 0's maps
        // (MaterialDescriptors per object); shaders index it with the object's first slot from its
        // constants, so every draw shares the table and camera passes can run as ExecuteIndirect.
        D3D12_DESCRIPTOR_RANGE albedoRanges[1] = { range };
        albedoRanges[0].BaseShaderRegister = 0;
        albedoRanges[0].RegisterSpace = 2;
        albedoRanges[0].NumDescriptors = ~0u; // unbounded
        parameters[2] = parameters[1];
        parameters[2].DescriptorTable.NumDescriptorRanges = 1;
        parameters[2].DescriptorTable.pDescriptorRanges = albedoRanges;
        D3D12_DESCRIPTOR_RANGE environmentRange = range;
        environmentRange.BaseShaderRegister = 5;
        environmentRange.NumDescriptors = 3;
        parameters[3] = parameters[1];
        parameters[3].DescriptorTable.pDescriptorRanges = &environmentRange;
        parameters[4].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
        parameters[4].Constants.ShaderRegister = 1;
        parameters[4].Constants.Num32BitValues = 20;
        parameters[4].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
        D3D12_DESCRIPTOR_RANGE sceneRange = range;
        sceneRange.BaseShaderRegister = 8;
        sceneRange.NumDescriptors = 2;
        parameters[5] = parameters[1];
        parameters[5].DescriptorTable.pDescriptorRanges = &sceneRange;
        D3D12_STATIC_SAMPLER_DESC sampler{};
        sampler.Filter = D3D12_FILTER_COMPARISON_MIN_MAG_LINEAR_MIP_POINT;
        sampler.AddressU = D3D12_TEXTURE_ADDRESS_MODE_BORDER;
        sampler.AddressV = D3D12_TEXTURE_ADDRESS_MODE_BORDER;
        sampler.AddressW = D3D12_TEXTURE_ADDRESS_MODE_BORDER;
        sampler.ComparisonFunc = D3D12_COMPARISON_FUNC_LESS_EQUAL;
        sampler.BorderColor = D3D12_STATIC_BORDER_COLOR_OPAQUE_WHITE;
        sampler.MaxLOD = D3D12_FLOAT32_MAX;
        sampler.MaxAnisotropy = 1;
        sampler.ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
        D3D12_STATIC_SAMPLER_DESC samplers[3] = { sampler, sampler, sampler };
        samplers[1].Filter = D3D12_FILTER_ANISOTROPIC;
        samplers[1].MaxAnisotropy = 16;
        samplers[1].AddressU = D3D12_TEXTURE_ADDRESS_MODE_WRAP;
        samplers[1].AddressV = D3D12_TEXTURE_ADDRESS_MODE_WRAP;
        samplers[1].AddressW = D3D12_TEXTURE_ADDRESS_MODE_WRAP;
        samplers[1].ComparisonFunc = D3D12_COMPARISON_FUNC_ALWAYS;
        samplers[1].ShaderRegister = 1;
        samplers[2].Filter = D3D12_FILTER_MIN_MAG_MIP_LINEAR;
        samplers[2].AddressU = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
        samplers[2].AddressV = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
        samplers[2].AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
        samplers[2].ComparisonFunc = D3D12_COMPARISON_FUNC_ALWAYS;
        samplers[2].ShaderRegister = 2;
        root.NumStaticSamplers = 3;
        root.pStaticSamplers = samplers;
        parameters[6] = parameter;
        parameters[6].Descriptor.ShaderRegister = 2;
        parameters[6].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
        D3D12_DESCRIPTOR_RANGE localShadowRange = range;
        localShadowRange.BaseShaderRegister = 10;
        parameters[7] = parameters[1];
        parameters[7].DescriptorTable.pDescriptorRanges = &localShadowRange;
        D3D12_DESCRIPTOR_RANGE fogRange = range;
        fogRange.BaseShaderRegister = 11;
        parameters[8] = parameters[1];
        parameters[8].DescriptorTable.pDescriptorRanges = &fogRange;
        D3D12_DESCRIPTOR_RANGE aoRange = range;
        aoRange.BaseShaderRegister = 12;
        aoRange.NumDescriptors = 3;
        parameters[9] = parameters[1];
        parameters[9].DescriptorTable.pDescriptorRanges = &aoRange;
        // Baked lighting (high preset): SH irradiance volumes t18..t20 (red, green, blue).
        D3D12_DESCRIPTOR_RANGE bakedRange = range;
        bakedRange.BaseShaderRegister = 18;
        bakedRange.NumDescriptors = 3;
        parameters[10] = parameters[1];
        parameters[10].DescriptorTable.pDescriptorRanges = &bakedRange;
        // Projected decal maps (t0..t31, space1) and their constants (b3).
        D3D12_DESCRIPTOR_RANGE decalRange = range;
        decalRange.BaseShaderRegister = 0;
        decalRange.RegisterSpace = 1;
        decalRange.NumDescriptors = DecalMapDescriptors;
        // SSR inputs of the opaque pass (t21..t23), read by the full-screen SsrComposePS.
        D3D12_DESCRIPTOR_RANGE reflectionRange = range;
        reflectionRange.BaseShaderRegister = 21;
        reflectionRange.NumDescriptors = 3;
        // Hybrid hit shading: mesh vertices (space3) and indices (space4) as unbounded tables, hit materials (t41).
        D3D12_DESCRIPTOR_RANGE hybridVertexRange = range, hybridIndexRange = range;
        hybridVertexRange.NumDescriptors = hybridIndexRange.NumDescriptors = ~0u;
        hybridVertexRange.RegisterSpace = 3; hybridIndexRange.RegisterSpace = 4;
        // Ray traced GI: its history / filtered textures (t42..t43) and the HybridFrame constants (b4).
        D3D12_DESCRIPTOR_RANGE giRange = range;
        giRange.BaseShaderRegister = 42;
        giRange.NumDescriptors = 3;
        // Reflection probe grid: the cube array (t45).
        D3D12_DESCRIPTOR_RANGE probeGridRange = range;
        probeGridRange.BaseShaderRegister = 45;
        D3D12_ROOT_PARAMETER extended[21];
        std::copy(std::begin(parameters), std::end(parameters), extended);
        extended[11] = parameters[1];
        extended[11].DescriptorTable.pDescriptorRanges = &decalRange;
        extended[12] = parameter;
        extended[12].Descriptor.ShaderRegister = 3;
        extended[12].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
        extended[13] = parameters[1];
        extended[13].DescriptorTable.pDescriptorRanges = &reflectionRange;
        // Hybrid tier: the scene acceleration structure (t40), bound only by frames that trace rays.
        extended[14] = parameter;
        extended[14].ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV;
        extended[14].Descriptor.ShaderRegister = 40;
        extended[14].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
        extended[15] = parameters[1];
        extended[15].DescriptorTable.pDescriptorRanges = &hybridVertexRange;
        extended[16] = parameters[1];
        extended[16].DescriptorTable.pDescriptorRanges = &hybridIndexRange;
        extended[17] = extended[14];
        extended[17].Descriptor.ShaderRegister = 41;
        extended[18] = parameter;
        extended[18].Descriptor.ShaderRegister = 4;
        extended[18].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
        extended[19] = parameters[1];
        extended[19].DescriptorTable.pDescriptorRanges = &giRange;
        extended[20] = parameters[1];
        extended[20].DescriptorTable.pDescriptorRanges = &probeGridRange;
        root.NumParameters = 21;
        root.pParameters = extended;
        root.Flags = D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT;
        Microsoft::WRL::ComPtr<ID3DBlob> serialized;
        Microsoft::WRL::ComPtr<ID3DBlob> errors;
        Check(D3D12SerializeRootSignature(&root, D3D_ROOT_SIGNATURE_VERSION_1,
            serialized.GetAddressOf(), errors.GetAddressOf()), "Root signature serialization failed.");
        Check(device.GetDevice()->CreateRootSignature(0, serialized->GetBufferPointer(),
            serialized->GetBufferSize(), IID_PPV_ARGS(m_RootSignature.GetAddressOf())),
            "Root signature creation failed.");
        {
            // One indirect draw: object constants (root b0), three vertex streams, index buffer, DrawIndexed.
            D3D12_INDIRECT_ARGUMENT_DESC arguments[6]{};
            arguments[0].Type = D3D12_INDIRECT_ARGUMENT_TYPE_CONSTANT_BUFFER_VIEW;
            arguments[0].ConstantBufferView.RootParameterIndex = 0;
            for (UINT slot = 0; slot < 3; ++slot)
            {
                arguments[1+slot].Type = D3D12_INDIRECT_ARGUMENT_TYPE_VERTEX_BUFFER_VIEW;
                arguments[1+slot].VertexBuffer.Slot = slot;
            }
            arguments[4].Type = D3D12_INDIRECT_ARGUMENT_TYPE_INDEX_BUFFER_VIEW;
            arguments[5].Type = D3D12_INDIRECT_ARGUMENT_TYPE_DRAW_INDEXED;
            D3D12_COMMAND_SIGNATURE_DESC signature{};
            signature.ByteStride = 96;
            signature.NumArgumentDescs = 6;
            signature.pArgumentDescs = arguments;
            const char* indirect = std::getenv("E999_RASTER_INDIRECT");
            if (!indirect || std::string(indirect) != "0")
                Check(device.GetDevice()->CreateCommandSignature(&signature, m_RootSignature.Get(),
                    IID_PPV_ARGS(m_DrawSignature.GetAddressOf())), "Indirect draw signature creation failed.");
            const char* gpuCull = std::getenv("E999_RASTER_GPU_CULL");
            if (m_DrawSignature && (!gpuCull || std::string(gpuCull) != "0"))
                m_OcclusionCull = std::make_unique<D3D12OcclusionCull>(device.GetDevice(), shaderPath.parent_path());
        }

        const D3D12_INPUT_ELEMENT_DESC elements[] = {
            { "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, static_cast<UINT>(offsetof(MeshVertex, position)), D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
            { "COLOR", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, static_cast<UINT>(offsetof(MeshVertex, color)), D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
            { "NORMAL", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, static_cast<UINT>(offsetof(MeshVertex, normal)), D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
            { "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, static_cast<UINT>(offsetof(MeshVertex, uv)), D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
            { "BLENDINDICES",0,DXGI_FORMAT_R32G32B32A32_UINT,0,static_cast<UINT>(offsetof(MeshVertex,joints)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0 },
            { "BLENDWEIGHT",0,DXGI_FORMAT_R32G32B32A32_FLOAT,0,static_cast<UINT>(offsetof(MeshVertex,weights)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0 },
            { "TANGENT",0,DXGI_FORMAT_R32G32B32A32_FLOAT,0,static_cast<UINT>(offsetof(MeshVertex,tangent)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0 },
        };
        std::vector<D3D12_INPUT_ELEMENT_DESC> inputs(std::begin(elements),std::end(elements));
        /* Cloth stream (slot 2, the 32nd vertex input): simulated position bits + octahedral 16:16 normal, 16-byte records; ordinary draws bind their own vertices there and ignore it */inputs.push_back({"CLOTH",0,DXGI_FORMAT_R32G32B32A32_UINT,2,0,D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0});
        for(unsigned morph=0;morph<MaxMorphTargets;++morph){inputs.push_back({"MORPHPOS",morph,DXGI_FORMAT_R32G32B32_FLOAT,1,morph*12,D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0});inputs.push_back({"MORPHNORMAL",morph,DXGI_FORMAT_R32G32B32_FLOAT,1,MaxMorphTargets*12+morph*12,D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0});}

        D3D12_GRAPHICS_PIPELINE_STATE_DESC pipeline{};
        pipeline.pRootSignature = m_RootSignature.Get();
        pipeline.VS = { vs->GetBufferPointer(), vs->GetBufferSize() };
        pipeline.PS = { ps->GetBufferPointer(), ps->GetBufferSize() };
        pipeline.InputLayout = { inputs.data(), static_cast<UINT>(inputs.size()) };
        pipeline.SampleMask = UINT_MAX;
        pipeline.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
        pipeline.RasterizerState.CullMode = D3D12_CULL_MODE_BACK;
        pipeline.RasterizerState.DepthClipEnable = TRUE;
        auto& blend = pipeline.BlendState.RenderTarget[0];
        blend.SrcBlend = D3D12_BLEND_ONE;
        blend.DestBlend = D3D12_BLEND_ZERO;
        blend.BlendOp = D3D12_BLEND_OP_ADD;
        blend.SrcBlendAlpha = D3D12_BLEND_ONE;
        blend.DestBlendAlpha = D3D12_BLEND_ZERO;
        blend.BlendOpAlpha = D3D12_BLEND_OP_ADD;
        blend.LogicOp = D3D12_LOGIC_OP_NOOP;
        blend.RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
        pipeline.DepthStencilState.DepthEnable = TRUE;
        pipeline.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ALL;
        pipeline.DepthStencilState.DepthFunc = D3D12_COMPARISON_FUNC_LESS;
        pipeline.DepthStencilState.StencilReadMask = D3D12_DEFAULT_STENCIL_READ_MASK;
        pipeline.DepthStencilState.StencilWriteMask = D3D12_DEFAULT_STENCIL_WRITE_MASK;
        pipeline.DepthStencilState.FrontFace = { D3D12_STENCIL_OP_KEEP, D3D12_STENCIL_OP_KEEP, D3D12_STENCIL_OP_KEEP, D3D12_COMPARISON_FUNC_ALWAYS };
        pipeline.DepthStencilState.BackFace = pipeline.DepthStencilState.FrontFace;
        pipeline.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        pipeline.NumRenderTargets = 1;
        pipeline.RTVFormats[0] = DXGI_FORMAT_R16G16B16A16_FLOAT;
        pipeline.DSVFormat = DXGI_FORMAT_D32_FLOAT;
        pipeline.SampleDesc.Count = 1;
        // Opaque pipelines also write the SSR inputs (targets 1..3, see SsrComposePS); blended / glass / sky stay single-target.
        const auto opaquePipeline = ReflectionTargets(pipeline, true);
        Check(device.GetDevice()->CreateGraphicsPipelineState(&opaquePipeline,
            IID_PPV_ARGS(m_State.GetAddressOf())), "Cube pipeline creation failed.");
        m_ShaderPath = shaderPath; m_Inputs = inputs; m_MainVs = vs; m_OpaqueDesc = pipeline;
        m_OpaqueDesc.InputLayout = { m_Inputs.data(), static_cast<UINT>(m_Inputs.size()) };
        auto depthReusePipeline=opaquePipeline;
        depthReusePipeline.DepthStencilState.DepthFunc=D3D12_COMPARISON_FUNC_LESS_EQUAL;
        depthReusePipeline.DepthStencilState.DepthWriteMask=D3D12_DEPTH_WRITE_MASK_ZERO;
        Check(device.GetDevice()->CreateGraphicsPipelineState(&depthReusePipeline,IID_PPV_ARGS(&m_DepthReuseState)),"Depth reuse PSO failed.");
        depthReusePipeline.RasterizerState.CullMode=D3D12_CULL_MODE_NONE;
        Check(device.GetDevice()->CreateGraphicsPipelineState(&depthReusePipeline,IID_PPV_ARGS(&m_DepthReuseDoubleSidedState)),"Double-sided depth reuse PSO failed.");

        auto glassPipeline = pipeline;
        glassPipeline.PS = { glassPs->GetBufferPointer(), glassPs->GetBufferSize() };
        glassPipeline.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
        Check(device.GetDevice()->CreateGraphicsPipelineState(&glassPipeline,
            IID_PPV_ARGS(m_GlassState.GetAddressOf())), "Glass pipeline creation failed.");
        const auto oitPs=CompileShader(m_Hybrid, shaderPath,"GlassOitPS","ps_5_1");
        auto oitPipeline=glassPipeline;
        oitPipeline.PS={oitPs->GetBufferPointer(),oitPs->GetBufferSize()};
        oitPipeline.NumRenderTargets=2;
        oitPipeline.RTVFormats[1]=DXGI_FORMAT_R16_FLOAT;
        oitPipeline.BlendState.IndependentBlendEnable=TRUE;
        auto& accumulation=oitPipeline.BlendState.RenderTarget[0];
        accumulation.BlendEnable=TRUE;
        accumulation.SrcBlend=accumulation.DestBlend=accumulation.SrcBlendAlpha=accumulation.DestBlendAlpha=D3D12_BLEND_ONE;
        auto& revealage=oitPipeline.BlendState.RenderTarget[1];
        revealage=accumulation;
        revealage.SrcBlend=revealage.SrcBlendAlpha=D3D12_BLEND_ZERO;
        revealage.DestBlend=revealage.DestBlendAlpha=D3D12_BLEND_INV_SRC_ALPHA;
        Check(m_Device->CreateGraphicsPipelineState(&oitPipeline,IID_PPV_ARGS(m_OitState.GetAddressOf())),"OIT pipeline failed.");
        oitPipeline.RasterizerState.CullMode=D3D12_CULL_MODE_NONE;
        Check(m_Device->CreateGraphicsPipelineState(&oitPipeline,IID_PPV_ARGS(m_OitDoubleSidedState.GetAddressOf())),"Two-sided OIT pipeline failed.");
        // Toon outlines: inverted hull (front faces culled) drawn after the opaque pass.
        {const auto outlineVs=CompileShader(m_Hybrid, shaderPath,"OutlineVS","vs_5_1"),outlinePs=CompileShader(m_Hybrid, shaderPath,"OutlinePS","ps_5_1");auto outline=ReflectionTargets(pipeline,false);outline.VS={outlineVs->GetBufferPointer(),outlineVs->GetBufferSize()};outline.PS={outlinePs->GetBufferPointer(),outlinePs->GetBufferSize()};outline.RasterizerState.CullMode=D3D12_CULL_MODE_FRONT;
         Check(device.GetDevice()->CreateGraphicsPipelineState(&outline,IID_PPV_ARGS(m_OutlineState.GetAddressOf())),"Toon outline pipeline creation failed.");}
        auto doubleSidedPipeline = opaquePipeline;
        doubleSidedPipeline.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
        Check(device.GetDevice()->CreateGraphicsPipelineState(&doubleSidedPipeline,
            IID_PPV_ARGS(m_DoubleSidedState.GetAddressOf())), "Double-sided pipeline creation failed.");
        auto fastPipeline = opaquePipeline;
        fastPipeline.PS = {fastPs->GetBufferPointer(),fastPs->GetBufferSize()};
        Check(device.GetDevice()->CreateGraphicsPipelineState(&fastPipeline,
            IID_PPV_ARGS(m_FastState.GetAddressOf())), "Fast pipeline creation failed.");
        fastPipeline.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
        Check(device.GetDevice()->CreateGraphicsPipelineState(&fastPipeline,
            IID_PPV_ARGS(m_FastDoubleSidedState.GetAddressOf())), "Fast double-sided pipeline creation failed.");
        auto skyPipeline = pipeline;
        skyPipeline.VS = { skyVs->GetBufferPointer(), skyVs->GetBufferSize() };
        skyPipeline.PS = { skyPs->GetBufferPointer(), skyPs->GetBufferSize() };
        skyPipeline.InputLayout = { nullptr, 0 };
        skyPipeline.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
        skyPipeline.DepthStencilState.DepthEnable = FALSE;
        skyPipeline.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
        Check(device.GetDevice()->CreateGraphicsPipelineState(&skyPipeline,
            IID_PPV_ARGS(m_SkyState.GetAddressOf())), "Sky pipeline creation failed.");
        {
            const auto composePs = CompileShader(m_Hybrid, shaderPath, "SsrComposePS", "ps_5_1");
            auto composePipeline = skyPipeline;
            composePipeline.PS = { composePs->GetBufferPointer(), composePs->GetBufferSize() };
            Check(m_Device->CreateGraphicsPipelineState(&composePipeline, IID_PPV_ARGS(m_SsrComposeState.GetAddressOf())), "SSR compose pipeline failed.");
            // Null targets 1..3 for the opaque pass while SSR is off (its pipelines always declare them).
            D3D12_DESCRIPTOR_HEAP_DESC heap{};
            heap.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
            heap.NumDescriptors = 6;
            Check(m_Device->CreateDescriptorHeap(&heap, IID_PPV_ARGS(m_ReflectionRtv.GetAddressOf())), "SSR RTV heap failed.");
            auto handle = m_ReflectionRtv->GetCPUDescriptorHandleForHeapStart();
            handle.ptr += 3 * static_cast<SIZE_T>(m_Device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV));
            for (const auto format : ReflectionFormats)
            {
                D3D12_RENDER_TARGET_VIEW_DESC view{};
                view.Format = format;
                view.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE2D;
                m_Device->CreateRenderTargetView(nullptr, &view, handle);
                handle.ptr += m_Device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
            }
        }
        const auto fogPs = CompileShader(m_Hybrid, shaderPath, "FogPS", "ps_5_1");
        auto fogPipeline = skyPipeline;
        auto& fogBlend=fogPipeline.BlendState.RenderTarget[0];
        fogBlend.BlendEnable=TRUE;
        fogBlend.SrcBlend=D3D12_BLEND_ONE; fogBlend.DestBlend=D3D12_BLEND_SRC_ALPHA;
        fogBlend.BlendOp=D3D12_BLEND_OP_ADD;
        fogBlend.SrcBlendAlpha=D3D12_BLEND_ZERO; fogBlend.DestBlendAlpha=D3D12_BLEND_ONE;
        fogBlend.BlendOpAlpha=D3D12_BLEND_OP_ADD;
        fogPipeline.PS = {fogPs->GetBufferPointer(),fogPs->GetBufferSize()};
        Check(m_Device->CreateGraphicsPipelineState(&fogPipeline,
            IID_PPV_ARGS(m_FogState.GetAddressOf())), "Fog pipeline creation failed.");
        const auto fogHalfPs = CompileShader(m_Hybrid, shaderPath,"FogHalfPS","ps_5_1");
        fogBlend.BlendEnable=FALSE;
        fogPipeline.PS = {fogHalfPs->GetBufferPointer(),fogHalfPs->GetBufferSize()};
        Check(m_Device->CreateGraphicsPipelineState(&fogPipeline,IID_PPV_ARGS(m_FogHalfState.GetAddressOf())),"Half fog PSO failed.");
        const auto fogComposePs = CompileShader(m_Hybrid, shaderPath,"FogComposePS","ps_5_1");
        fogBlend.BlendEnable=TRUE;
        fogPipeline.PS = {fogComposePs->GetBufferPointer(),fogComposePs->GetBufferSize()};
        Check(m_Device->CreateGraphicsPipelineState(&fogPipeline,IID_PPV_ARGS(m_FogComposeState.GetAddressOf())),"Fog compose PSO failed.");
        fogBlend.BlendEnable=FALSE;
        const auto fogReferencePs=CompileShader(m_Hybrid, shaderPath,"FogReferencePS","ps_5_1");
        fogPipeline.PS={fogReferencePs->GetBufferPointer(),fogReferencePs->GetBufferSize()};
        Check(m_Device->CreateGraphicsPipelineState(&fogPipeline,IID_PPV_ARGS(&m_FogReferenceState)),"Fog reference PSO failed.");
        const auto fogComposeReferencePs=CompileShader(m_Hybrid, shaderPath,"FogComposeReferencePS","ps_5_1");
        fogPipeline.PS={fogComposeReferencePs->GetBufferPointer(),fogComposeReferencePs->GetBufferSize()};
        Check(m_Device->CreateGraphicsPipelineState(&fogPipeline,IID_PPV_ARGS(&m_FogComposeReferenceState)),"Fog compose reference PSO failed.");
        {const auto precipitationPs=CompileShader(m_Hybrid, shaderPath,"PrecipitationPS","ps_5_1");fogBlend.BlendEnable=TRUE;fogBlend.SrcBlend=D3D12_BLEND_ONE;fogBlend.DestBlend=D3D12_BLEND_INV_SRC_ALPHA;
         fogPipeline.PS={precipitationPs->GetBufferPointer(),precipitationPs->GetBufferSize()};Check(m_Device->CreateGraphicsPipelineState(&fogPipeline,IID_PPV_ARGS(&m_PrecipitationState)),"Precipitation PSO failed.");
         fogBlend.SrcBlend=D3D12_BLEND_ONE;fogBlend.DestBlend=D3D12_BLEND_SRC_ALPHA;fogBlend.BlendEnable=FALSE;}
        auto aoPipeline = skyPipeline;
        aoPipeline.DSVFormat = DXGI_FORMAT_UNKNOWN;
        aoPipeline.RTVFormats[0] = DXGI_FORMAT_R16_FLOAT;
        const auto aoPs = CompileShader(m_Hybrid, shaderPath,"SsaoPS","ps_5_1");
        aoPipeline.PS = {aoPs->GetBufferPointer(),aoPs->GetBufferSize()};
        Check(m_Device->CreateGraphicsPipelineState(&aoPipeline,IID_PPV_ARGS(m_AoState.GetAddressOf())),"AO PSO failed.");
        const auto aoBlurPs = CompileShader(m_Hybrid, shaderPath,"SsaoBlurPS","ps_5_1");
        aoPipeline.PS = {aoBlurPs->GetBufferPointer(),aoBlurPs->GetBufferSize()};
        Check(m_Device->CreateGraphicsPipelineState(&aoPipeline,IID_PPV_ARGS(m_AoBlurState.GetAddressOf())),"AO blur PSO failed.");
        {
            // GI (half resolution, RGBA16F): trace (rays or screen-space) + temporal, then the depth / normal filter.
            auto giPipeline = aoPipeline;
            giPipeline.RTVFormats[0] = DXGI_FORMAT_R16G16B16A16_FLOAT;
            const auto giPs = CompileShader(m_Hybrid, shaderPath, "HybridGiPS", "ps_5_1");
            giPipeline.PS = {giPs->GetBufferPointer(), giPs->GetBufferSize()};
            Check(m_Device->CreateGraphicsPipelineState(&giPipeline, IID_PPV_ARGS(m_HybridGiState.GetAddressOf())), "Hybrid GI PSO failed.");
            const auto giBlurPs = CompileShader(m_Hybrid, shaderPath, "HybridGiBlurPS", "ps_5_1");
            giPipeline.PS = {giBlurPs->GetBufferPointer(), giBlurPs->GetBufferSize()};
            Check(m_Device->CreateGraphicsPipelineState(&giPipeline, IID_PPV_ARGS(m_HybridGiBlurState.GetAddressOf())), "Hybrid GI blur PSO failed.");
        }
        const auto aoDebugPs = CompileShader(m_Hybrid, shaderPath,"SsaoDebugPS","ps_5_1");
        aoPipeline.PS = {aoDebugPs->GetBufferPointer(),aoDebugPs->GetBufferSize()};
        aoPipeline.RTVFormats[0] = DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
        Check(m_Device->CreateGraphicsPipelineState(&aoPipeline,IID_PPV_ARGS(m_AoDebugState.GetAddressOf())),"AO debug PSO failed.");
        auto shadowPipeline = pipeline;
        shadowPipeline.PS = { shadowPs->GetBufferPointer(), shadowPs->GetBufferSize() };
        shadowPipeline.NumRenderTargets = 0;
        shadowPipeline.RTVFormats[0] = DXGI_FORMAT_UNKNOWN;
        shadowPipeline.RasterizerState.DepthBias = 500;
        shadowPipeline.RasterizerState.SlopeScaledDepthBias = 1.0f;
        {
            // Shadow casters: slim vertex shader; alpha-masked casters clip, opaque ones are depth-only.
            // Casters are never back-face culled: a one-sided ceiling or wall faces the room, so the sun
            // sees its back face; culling it let sunlight through (RT occludes with either side).
            auto caster = shadowPipeline;
            caster.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
            caster.VS = { shadowVs->GetBufferPointer(), shadowVs->GetBufferSize() };
            caster.PS = { shadowMaskPs->GetBufferPointer(), shadowMaskPs->GetBufferSize() };
            Check(device.GetDevice()->CreateGraphicsPipelineState(&caster,
                IID_PPV_ARGS(m_ShadowState.GetAddressOf())), "Shadow pipeline creation failed.");
            caster.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
            Check(device.GetDevice()->CreateGraphicsPipelineState(&caster,
                IID_PPV_ARGS(m_DoubleSidedShadowState.GetAddressOf())), "Double-sided shadow pipeline creation failed.");
            caster.PS = {};
            Check(device.GetDevice()->CreateGraphicsPipelineState(&caster,
                IID_PPV_ARGS(m_ShadowOpaqueDoubleSidedState.GetAddressOf())), "Double-sided depth-only shadow pipeline failed.");
            Check(device.GetDevice()->CreateGraphicsPipelineState(&caster,
                IID_PPV_ARGS(m_ShadowOpaqueState.GetAddressOf())), "Depth-only shadow pipeline failed.");
        }
        shadowPipeline.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;

        shadowPipeline.PS = {};
        shadowPipeline.NumRenderTargets = 1;
        shadowPipeline.RTVFormats[0] = AoGeometryFormat;
        shadowPipeline.RasterizerState.DepthBias = 0;
        shadowPipeline.RasterizerState.SlopeScaledDepthBias = 0;
        shadowPipeline.RasterizerState.CullMode = pipeline.RasterizerState.CullMode;
        {
            // Depth / normal (+ motion) prepass: slim PrepassVS; alpha-masked materials clip, the rest get early depth.
            const auto prepassVs = CompileShader(m_Hybrid, shaderPath, "PrepassVS", "vs_5_1");
            const char* entries[2][2] = {{"PrepassSolidPS", "PrepassSolidMotionPS"}, {"PrepassMaskPS", "PrepassMaskMotionPS"}};
            for (int mask = 0; mask < 2; ++mask)
                for (int motion = 0; motion < 2; ++motion)
                {
                    const auto ps = CompileShader(m_Hybrid, shaderPath, entries[mask][motion], "ps_5_1");
                    auto prepass = shadowPipeline;
                    prepass.VS = {prepassVs->GetBufferPointer(), prepassVs->GetBufferSize()};
                    prepass.PS = {ps->GetBufferPointer(), ps->GetBufferSize()};
                    prepass.NumRenderTargets = motion ? 2 : 1;
                    prepass.RTVFormats[1] = motion ? DXGI_FORMAT_R16G16B16A16_FLOAT : DXGI_FORMAT_UNKNOWN;
                    for (int doubleSided = 0; doubleSided < 2; ++doubleSided)
                    {
                        prepass.RasterizerState.CullMode = doubleSided ? D3D12_CULL_MODE_NONE : pipeline.RasterizerState.CullMode;
                        Check(m_Device->CreateGraphicsPipelineState(&prepass, IID_PPV_ARGS(m_Prepass[mask][motion][doubleSided].GetAddressOf())), "Depth prepass failed.");
                    }
                }
        }

        const auto motionPs = CompileShader(m_Hybrid, shaderPath, "MotionPS", "ps_5_1");
        auto motionPipeline = shadowPipeline;
        motionPipeline.NumRenderTargets = 1;
        motionPipeline.RTVFormats[0] = DXGI_FORMAT_R16G16B16A16_FLOAT;
        motionPipeline.PS = {motionPs->GetBufferPointer(), motionPs->GetBufferSize()};
        Check(m_Device->CreateGraphicsPipelineState(&motionPipeline,
            IID_PPV_ARGS(m_MotionState.GetAddressOf())), "Motion pipeline failed.");
        motionPipeline.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
        Check(m_Device->CreateGraphicsPipelineState(&motionPipeline,
            IID_PPV_ARGS(m_MotionDoubleSidedState.GetAddressOf())), "Double-sided motion pipeline failed.");
        {
            // Glass motion after the merged prepass: tested against, but not written to, opaque depth.
            auto glassMotion = motionPipeline;
            glassMotion.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
            Check(m_Device->CreateGraphicsPipelineState(&glassMotion, IID_PPV_ARGS(m_MotionGlassDoubleSidedState.GetAddressOf())), "Glass motion pipeline failed.");
            glassMotion.RasterizerState.CullMode = pipeline.RasterizerState.CullMode;
            Check(m_Device->CreateGraphicsPipelineState(&glassMotion, IID_PPV_ARGS(m_MotionGlassState.GetAddressOf())), "Glass motion pipeline failed.");
        }

        D3D12_DESCRIPTOR_HEAP_DESC heap{};
        heap.Type = D3D12_DESCRIPTOR_HEAP_TYPE_DSV;
        heap.NumDescriptors = 1;
        Check(device.GetDevice()->CreateDescriptorHeap(&heap,
            IID_PPV_ARGS(m_DsvHeap.GetAddressOf())), "Depth descriptor heap creation failed.");
        D3D12_HEAP_PROPERTIES properties{};
        properties.Type = D3D12_HEAP_TYPE_DEFAULT;
        properties.CreationNodeMask = 1;
        properties.VisibleNodeMask = 1;
        D3D12_RESOURCE_DESC depth{};
        depth.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        depth.Width = width;
        depth.Height = height;
        depth.DepthOrArraySize = 1;
        depth.MipLevels = 1;
        depth.Format = DXGI_FORMAT_D32_FLOAT;
        depth.SampleDesc.Count = 1;
        depth.Flags = D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;
        D3D12_CLEAR_VALUE clear{};
        clear.Format = depth.Format;
        clear.DepthStencil.Depth = 1.0f;
        Check(device.GetDevice()->CreateCommittedResource(&properties, D3D12_HEAP_FLAG_NONE,
            &depth, D3D12_RESOURCE_STATE_DEPTH_WRITE, &clear,
            IID_PPV_ARGS(m_Depth.GetAddressOf())), "Depth buffer creation failed.");
        device.GetDevice()->CreateDepthStencilView(m_Depth.Get(), nullptr,
            m_DsvHeap->GetCPUDescriptorHandleForHeapStart());
        heap.NumDescriptors = 5; // four sun cascades + the top-down rain cover map
        Check(device.GetDevice()->CreateDescriptorHeap(&heap,
            IID_PPV_ARGS(m_ShadowDsvHeap.GetAddressOf())), "Shadow depth heap creation failed.");
        heap.NumDescriptors = 4;
        heap.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
        heap.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
        Check(device.GetDevice()->CreateDescriptorHeap(&heap,
            IID_PPV_ARGS(m_ShadowSrvHeap.GetAddressOf())), "Shadow shader heap creation failed.");
        depth.DepthOrArraySize = 5;
        depth.Width = m_ShadowSize;
        depth.Height = m_ShadowSize;
        depth.Format = DXGI_FORMAT_R32_TYPELESS;
        Check(device.GetDevice()->CreateCommittedResource(&properties, D3D12_HEAP_FLAG_NONE,
            &depth, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, &clear,
            IID_PPV_ARGS(m_ShadowMap.GetAddressOf())), "Shadow map creation failed.");
        D3D12_DEPTH_STENCIL_VIEW_DESC shadowDsv{};
        shadowDsv.Format = DXGI_FORMAT_D32_FLOAT;
        shadowDsv.ViewDimension = D3D12_DSV_DIMENSION_TEXTURE2DARRAY;
        shadowDsv.Texture2DArray.ArraySize = 1;
        auto cascadeDsv = m_ShadowDsvHeap->GetCPUDescriptorHandleForHeapStart();
        for (UINT cascade = 0; cascade < 5; ++cascade)
        {
            shadowDsv.Texture2DArray.FirstArraySlice = cascade;
            m_Device->CreateDepthStencilView(m_ShadowMap.Get(), &shadowDsv, cascadeDsv);
            cascadeDsv.ptr += m_Device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_DSV);
        }
        D3D12_SHADER_RESOURCE_VIEW_DESC shadowSrv{};
        shadowSrv.Format = DXGI_FORMAT_R32_FLOAT;
        shadowSrv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2DARRAY;
        shadowSrv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        shadowSrv.Texture2DArray.MipLevels = 1;
        shadowSrv.Texture2DArray.ArraySize = 5;
        device.GetDevice()->CreateShaderResourceView(m_ShadowMap.Get(), &shadowSrv,
            m_ShadowSrvHeap->GetCPUDescriptorHandleForHeapStart());
        auto localDepth = depth;
        localDepth.Width = localDepth.Height = m_LocalShadowSize;
        localDepth.DepthOrArraySize = LocalShadowSlices;
        Check(m_Device->CreateCommittedResource(&properties, D3D12_HEAP_FLAG_NONE,
            &localDepth, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, &clear,
            IID_PPV_ARGS(m_LocalShadowMap.GetAddressOf())), "Local shadow array failed.");
        D3D12_DESCRIPTOR_HEAP_DESC localHeap{};
        localHeap.Type = D3D12_DESCRIPTOR_HEAP_TYPE_DSV;
        localHeap.NumDescriptors = LocalShadowSlices;
        Check(m_Device->CreateDescriptorHeap(&localHeap,
            IID_PPV_ARGS(m_LocalShadowDsvHeap.GetAddressOf())), "Local shadow DSV heap failed.");
        auto localHandle = m_LocalShadowDsvHeap->GetCPUDescriptorHandleForHeapStart();
        for (UINT slice = 0; slice < LocalShadowSlices; ++slice)
        {
            D3D12_DEPTH_STENCIL_VIEW_DESC view{};
            view.Format = DXGI_FORMAT_D32_FLOAT;
            view.ViewDimension = D3D12_DSV_DIMENSION_TEXTURE2DARRAY;
            view.Texture2DArray.FirstArraySlice = slice;
            view.Texture2DArray.ArraySize = 1;
            m_Device->CreateDepthStencilView(m_LocalShadowMap.Get(), &view, localHandle);
            localHandle.ptr += m_Device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_DSV);
        }
        m_SrvDescriptorSize = device.GetDevice()->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        D3D12_RESOURCE_DESC sceneCopy{};
        sceneCopy.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        sceneCopy.Width = width;
        sceneCopy.Height = height;
        sceneCopy.DepthOrArraySize = sceneCopy.MipLevels = 1;
        sceneCopy.SampleDesc.Count = 1;
        sceneCopy.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
        Check(device.GetDevice()->CreateCommittedResource(&properties, D3D12_HEAP_FLAG_NONE,
            &sceneCopy, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, nullptr,
            IID_PPV_ARGS(m_SceneColor.GetAddressOf())), "Scene color copy creation failed.");
        sceneCopy.Format = DXGI_FORMAT_R32_TYPELESS;
        Check(device.GetDevice()->CreateCommittedResource(&properties, D3D12_HEAP_FLAG_NONE,
            &sceneCopy, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, nullptr,
            IID_PPV_ARGS(m_SceneDepth.GetAddressOf())), "Scene depth copy creation failed.");
        D3D12_RESOURCE_DESC hdr = sceneCopy;
        hdr.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
        hdr.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
        Check(m_Device->CreateCommittedResource(&properties, D3D12_HEAP_FLAG_NONE,
            &hdr, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, nullptr,
            IID_PPV_ARGS(m_HdrColor.GetAddressOf())), "HDR color buffer creation failed.");
        D3D12_DESCRIPTOR_HEAP_DESC hdrHeap{};
        hdrHeap.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
        hdrHeap.NumDescriptors = 1;
        Check(m_Device->CreateDescriptorHeap(&hdrHeap, IID_PPV_ARGS(m_HdrRtvHeap.GetAddressOf())), "HDR RTV heap creation failed.");
        m_Device->CreateRenderTargetView(m_HdrColor.Get(), nullptr, m_HdrRtvHeap->GetCPUDescriptorHandleForHeapStart());
        auto aoHeap = hdrHeap;
        aoHeap.NumDescriptors = 3;
        Check(m_Device->CreateDescriptorHeap(&aoHeap,IID_PPV_ARGS(m_AoRtv.GetAddressOf())),"AO RTV heap failed.");
        auto aoRtv = m_AoRtv->GetCPUDescriptorHandleForHeapStart();
        auto aoDesc = hdr;
        aoDesc.Format = AoGeometryFormat;
        D3D12_CLEAR_VALUE aoClear{};
        aoClear.Format = aoDesc.Format;
        Check(m_Device->CreateCommittedResource(&properties,D3D12_HEAP_FLAG_NONE,&aoDesc,
            D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,&aoClear,IID_PPV_ARGS(m_AoGeometry.GetAddressOf())),"AO geometry failed.");
        m_Device->CreateRenderTargetView(m_AoGeometry.Get(),nullptr,aoRtv);
        aoDesc.Format = DXGI_FORMAT_R16_FLOAT;
        aoDesc.Width = (width+1)/2;
        aoDesc.Height = (height+1)/2;
        aoClear.Format = aoDesc.Format;
        aoClear.Color[0] = 1;
        for (auto& target : m_Ao)
        {
            aoRtv.ptr += m_Device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
            Check(m_Device->CreateCommittedResource(&properties,D3D12_HEAP_FLAG_NONE,&aoDesc,
                D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,&aoClear,IID_PPV_ARGS(target.GetAddressOf())),"AO target failed.");
            m_Device->CreateRenderTargetView(target.Get(),nullptr,aoRtv);
        }
        auto halfDesc = hdr;
        halfDesc.Width = (width+1)/2;
        halfDesc.Height = (height+1)/2;
        Check(m_Device->CreateCommittedResource(&properties,D3D12_HEAP_FLAG_NONE,&halfDesc,
            D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,nullptr,IID_PPV_ARGS(m_HalfFogTexture.GetAddressOf())),"Half fog texture failed.");
        Check(m_Device->CreateDescriptorHeap(&hdrHeap,IID_PPV_ARGS(m_HalfFogRtv.GetAddressOf())),"Half fog RTV failed.");
        m_Device->CreateRenderTargetView(m_HalfFogTexture.Get(),nullptr,m_HalfFogRtv->GetCPUDescriptorHandleForHeapStart());
        hdrHeap.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
        hdrHeap.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
        hdrHeap.NumDescriptors = 6;
        Check(m_Device->CreateDescriptorHeap(&hdrHeap, IID_PPV_ARGS(m_PostSrvHeap.GetAddressOf())), "Post-process SRV heap creation failed.");
        D3D12_SHADER_RESOURCE_VIEW_DESC hdrSrv{};
        hdrSrv.Format = hdr.Format;
        hdrSrv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
        hdrSrv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        hdrSrv.Texture2D.MipLevels = 1;
        m_Device->CreateShaderResourceView(m_HdrColor.Get(), &hdrSrv, m_PostSrvHeap->GetCPUDescriptorHandleForHeapStart());
        D3D12_DESCRIPTOR_RANGE hdrRange{};
        hdrRange.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
        hdrRange.NumDescriptors = 1;
        D3D12_ROOT_PARAMETER postParameters[5]{};
        postParameters[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        postParameters[0].DescriptorTable.NumDescriptorRanges = 1;
        postParameters[0].DescriptorTable.pDescriptorRanges = &hdrRange;
        postParameters[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
        postParameters[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
        postParameters[1].Constants.Num32BitValues = 20;
        postParameters[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
        D3D12_ROOT_SIGNATURE_DESC postRoot{};
        D3D12_DESCRIPTOR_RANGE bloomRange = hdrRange;
        bloomRange.BaseShaderRegister = 1;
        postParameters[2] = postParameters[0];
        postParameters[2].DescriptorTable.pDescriptorRanges = &bloomRange;
        D3D12_STATIC_SAMPLER_DESC postSampler{};
        postSampler.Filter = D3D12_FILTER_MIN_MAG_MIP_LINEAR;
        postSampler.AddressU = postSampler.AddressV = postSampler.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
        postSampler.ComparisonFunc = D3D12_COMPARISON_FUNC_ALWAYS;
        postSampler.MaxAnisotropy = 1;
        postSampler.MaxLOD = D3D12_FLOAT32_MAX;
        postSampler.ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
        postRoot.NumStaticSamplers = 1;
        postRoot.pStaticSamplers = &postSampler;
        D3D12_DESCRIPTOR_RANGE motionRange = hdrRange, historyRange = hdrRange;
        motionRange.BaseShaderRegister = 2;
        historyRange.BaseShaderRegister = 3;
        postParameters[3] = postParameters[0];
        postParameters[3].DescriptorTable.pDescriptorRanges = &motionRange;
        postParameters[4] = postParameters[0];
        postParameters[4].DescriptorTable.pDescriptorRanges = &historyRange;
        postRoot.NumParameters = 5;
        postRoot.pParameters = postParameters;
        Check(D3D12SerializeRootSignature(&postRoot, D3D_ROOT_SIGNATURE_VERSION_1,
            serialized.ReleaseAndGetAddressOf(), errors.ReleaseAndGetAddressOf()), "Post-process root serialization failed.");
        Check(m_Device->CreateRootSignature(0, serialized->GetBufferPointer(), serialized->GetBufferSize(),
            IID_PPV_ARGS(m_PostRootSignature.GetAddressOf())), "Post-process root creation failed.");
        const auto postPath = shaderPath.parent_path() / L"PostProcess.hlsl";
        const auto postVs = CompileShader(m_Hybrid, postPath, "PostVS", "vs_5_1");
        const auto postPs = CompileShader(m_Hybrid, postPath, "PostPS", "ps_5_1");
        auto postPipeline = skyPipeline;
        postPipeline.pRootSignature = m_PostRootSignature.Get();
        postPipeline.VS = {postVs->GetBufferPointer(), postVs->GetBufferSize()};
        postPipeline.PS = {postPs->GetBufferPointer(), postPs->GetBufferSize()};
        postPipeline.RTVFormats[0] = DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
        postPipeline.DSVFormat = DXGI_FORMAT_UNKNOWN;
        Check(m_Device->CreateGraphicsPipelineState(&postPipeline, IID_PPV_ARGS(m_PostState.GetAddressOf())),
            "Post-process pipeline creation failed.");
        const auto extractPs = CompileShader(m_Hybrid, postPath, "BloomExtractPS", "ps_5_1");
        const auto blurPs = CompileShader(m_Hybrid, postPath, "BloomBlurPS", "ps_5_1");
        postPipeline.RTVFormats[0] = DXGI_FORMAT_R16G16B16A16_FLOAT;
        const auto oitComposePs=CompileShader(m_Hybrid, postPath,"OitComposePS","ps_5_1");
        postPipeline.PS={oitComposePs->GetBufferPointer(),oitComposePs->GetBufferSize()};
        Check(m_Device->CreateGraphicsPipelineState(&postPipeline,IID_PPV_ARGS(m_OitComposeState.GetAddressOf())),"OIT composition failed.");
        postPipeline.PS = {extractPs->GetBufferPointer(), extractPs->GetBufferSize()};
        Check(m_Device->CreateGraphicsPipelineState(&postPipeline, IID_PPV_ARGS(m_BloomExtractState.GetAddressOf())), "Bloom extraction pipeline failed.");
        postPipeline.PS = {blurPs->GetBufferPointer(), blurPs->GetBufferSize()};
        Check(m_Device->CreateGraphicsPipelineState(&postPipeline, IID_PPV_ARGS(m_BloomBlurState.GetAddressOf())), "Bloom blur pipeline failed.");
        m_BloomWidth = std::max(1u, (width + 1) / 2);
        m_BloomHeight = std::max(1u, (height + 1) / 2);
        hdr.Width = m_BloomWidth; hdr.Height = m_BloomHeight;
        hdrHeap.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
        hdrHeap.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
        hdrHeap.NumDescriptors = 2;
        Check(m_Device->CreateDescriptorHeap(&hdrHeap, IID_PPV_ARGS(m_BloomRtvHeap.GetAddressOf())), "Bloom RTV heap failed.");
        auto bloomRtv = m_BloomRtvHeap->GetCPUDescriptorHandleForHeapStart();
        auto bloomSrv = m_PostSrvHeap->GetCPUDescriptorHandleForHeapStart();
        for (auto& resource : m_Bloom)
        {
            Check(m_Device->CreateCommittedResource(&properties, D3D12_HEAP_FLAG_NONE,
                &hdr, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, nullptr,
                IID_PPV_ARGS(resource.GetAddressOf())), "Bloom buffer creation failed.");
            m_Device->CreateRenderTargetView(resource.Get(), nullptr, bloomRtv);
            bloomSrv.ptr += m_SrvDescriptorSize;
            m_Device->CreateShaderResourceView(resource.Get(), &hdrSrv, bloomSrv);
            bloomRtv.ptr += m_Device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
        }
        const auto meterPs = CompileShader(m_Hybrid, postPath, "MeterPS", "ps_5_1");
        postPipeline.RTVFormats[0] = DXGI_FORMAT_R32_FLOAT;
        postPipeline.PS = {meterPs->GetBufferPointer(), meterPs->GetBufferSize()};
        Check(m_Device->CreateGraphicsPipelineState(&postPipeline, IID_PPV_ARGS(m_MeterState.GetAddressOf())), "Exposure pipeline failed.");
        hdr.Width = hdr.Height = 64;
        hdr.Format = DXGI_FORMAT_R32_FLOAT;
        Check(m_Device->CreateCommittedResource(&properties, D3D12_HEAP_FLAG_NONE,
            &hdr, D3D12_RESOURCE_STATE_COPY_SOURCE, nullptr,
            IID_PPV_ARGS(m_Meter.GetAddressOf())), "Exposure meter failed.");
        hdrHeap.NumDescriptors = 1;
        Check(m_Device->CreateDescriptorHeap(&hdrHeap, IID_PPV_ARGS(m_MeterRtv.GetAddressOf())), "Exposure RTV failed.");
        m_Device->CreateRenderTargetView(m_Meter.Get(), nullptr, m_MeterRtv->GetCPUDescriptorHandleForHeapStart());
        m_Device->GetCopyableFootprints(&hdr, 0, 1, 0, &m_MeterFootprint, nullptr, nullptr, &m_MeterBytes);
        D3D12_HEAP_PROPERTIES readbackHeap{};
        readbackHeap.Type = D3D12_HEAP_TYPE_READBACK;
        D3D12_RESOURCE_DESC readback{};
        readback.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
        readback.Width = m_MeterBytes;
        readback.Height = readback.DepthOrArraySize = readback.MipLevels = 1;
        readback.SampleDesc.Count = 1;
        readback.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        Check(m_Device->CreateCommittedResource(&readbackHeap, D3D12_HEAP_FLAG_NONE,
            &readback, D3D12_RESOURCE_STATE_COPY_DEST, nullptr,
            IID_PPV_ARGS(m_MeterReadback.GetAddressOf())), "Exposure readback failed.");
        const auto taaPs = CompileShader(m_Hybrid, postPath, "TaaPS", "ps_5_1");
        postPipeline.RTVFormats[0] = DXGI_FORMAT_R16G16B16A16_FLOAT;
        postPipeline.PS = {taaPs->GetBufferPointer(), taaPs->GetBufferSize()};
        Check(m_Device->CreateGraphicsPipelineState(&postPipeline,
            IID_PPV_ARGS(m_TaaState.GetAddressOf())), "TAA pipeline failed.");
        hdr.Width = width; hdr.Height = height;
        hdr.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
        hdrHeap.NumDescriptors = 3;
        Check(m_Device->CreateDescriptorHeap(&hdrHeap, IID_PPV_ARGS(m_TaaRtvHeap.GetAddressOf())), "TAA RTV heap failed.");
        Microsoft::WRL::ComPtr<ID3D12Resource>* taaResources[] = {&m_Motion, &m_TaaHistory[0], &m_TaaHistory[1]};
        auto taaRtv = m_TaaRtvHeap->GetCPUDescriptorHandleForHeapStart();
        auto taaSrv = m_PostSrvHeap->GetCPUDescriptorHandleForHeapStart();
        taaSrv.ptr += static_cast<SIZE_T>(m_SrvDescriptorSize) * 3;
        hdrSrv.Format = hdr.Format;
        for (auto* resource : taaResources)
        {
            Check(m_Device->CreateCommittedResource(&properties, D3D12_HEAP_FLAG_NONE,
                &hdr, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, nullptr,
                IID_PPV_ARGS(resource->GetAddressOf())), "TAA buffer failed.");
            m_Device->CreateRenderTargetView(resource->Get(), nullptr, taaRtv);
            m_Device->CreateShaderResourceView(resource->Get(), &hdrSrv, taaSrv);
            taaRtv.ptr += m_Device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
            taaSrv.ptr += m_SrvDescriptorSize;
        }
        D3D12_HEAP_PROPERTIES lightHeap{};
        lightHeap.Type = D3D12_HEAP_TYPE_UPLOAD;
        D3D12_RESOURCE_DESC lightBuffer{};
        lightBuffer.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
        lightBuffer.Width = RasterLightBufferBytes;
        lightBuffer.Height = lightBuffer.DepthOrArraySize = lightBuffer.MipLevels = 1;
        lightBuffer.SampleDesc.Count = 1;
        lightBuffer.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        Check(m_Device->CreateCommittedResource(&lightHeap, D3D12_HEAP_FLAG_NONE,
            &lightBuffer, D3D12_RESOURCE_STATE_GENERIC_READ, nullptr,
            IID_PPV_ARGS(m_LightConstants.GetAddressOf())), "Light constant buffer failed.");
        lightBuffer.Width = 16 + 128 * Scene::MaxProjectedDecals;
        for (auto& buffer : m_DecalConstants)
            Check(m_Device->CreateCommittedResource(&lightHeap, D3D12_HEAP_FLAG_NONE,
                &lightBuffer, D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(buffer.GetAddressOf())), "Decal constant buffer failed.");
        Log::Info("TAA and per-object motion vectors ready.");
        Log::Info("HDR and half-resolution Bloom ready.");
    }

    void D3D12Pipeline::CompleteGpuProfile()
    {
        if (!m_ProfilePending) return;
        m_ProfilePending = false;
        void* mapped = nullptr;
        D3D12_RANGE read{0,13*sizeof(UINT64)};
        Check(m_TimestampReadback->Map(0,&read,&mapped), "GPU timings map failed.");
        const auto* timestamps = static_cast<const UINT64*>(mapped);
        for (size_t i = 0; i < m_GpuTimes.size(); ++i)
        {
            m_GpuTimes[i] = timestamps[i+1] >= timestamps[i] ?
                static_cast<double>(timestamps[i+1]-timestamps[i])*1000.0/static_cast<double>(m_TimestampFrequency) : 0;
            m_GpuAccumulated[i] += m_GpuTimes[i];
        }
        D3D12_RANGE written{0,0};
        m_TimestampReadback->Unmap(0,&written);
        if(!m_GpuProfiling) return;
        ++m_ProfileFrames;
        const auto now = std::chrono::steady_clock::now();
        if (now-m_ProfileStart < std::chrono::seconds(1)) return;
        const char* names[] = {"CSM","Local shadows","Prepass","SSAO","Opaque","SSR","Glass","Fog","TAA","Exposure","Bloom","Tone map"};
        std::ostringstream output;
        output << std::fixed << std::setprecision(3) << "GPU ms (" << m_ProfileFrames << " frames): ";
        double total = 0;
        for (size_t i = 0; i < m_GpuTimes.size(); ++i)
        {
            const double average = m_GpuAccumulated[i]/m_ProfileFrames;
            total += average;
            output << names[i] << '=' << average << "  ";
        }
        output << "Total=" << total;
        Log::Info(output.str().c_str());
        m_GpuAccumulated.fill(0);
        m_ProfileFrames = 0;
        m_ProfileStart = now;
    }


    void D3D12Pipeline::CompleteExposure()
    {
        if (!m_MeterPending) return;
        m_MeterPending = false;
        unsigned char* data = nullptr;
        D3D12_RANGE range{0, static_cast<SIZE_T>(m_MeterBytes)};
        Check(m_MeterReadback->Map(0, &range, reinterpret_cast<void**>(&data)), "Exposure readback map failed.");
        std::array<float, 4096> samples{};
        size_t count = 0;
        for (UINT y = 0; y < 64; ++y)
            for (UINT x = 0; x < 64; ++x)
            {
                float value;
                std::memcpy(&value, data + m_MeterFootprint.Offset + y * m_MeterFootprint.Footprint.RowPitch + x * sizeof(float), sizeof(float));
                if (std::isfinite(value)) samples[count++] = value;
            }
        D3D12_RANGE written{0, 0};
        m_MeterReadback->Unmap(0, &written);
        AdaptExposure(samples.data(), count, m_MeterDeltaTime);
    }

    void D3D12Pipeline::EnsureOitTargets()
    {
        if (m_OitAccumulation) return;
        D3D12_HEAP_PROPERTIES heap{}; heap.Type=D3D12_HEAP_TYPE_DEFAULT;
        auto desc=m_HdrColor->GetDesc();
        Check(m_Device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,nullptr,
            IID_PPV_ARGS(m_OitAccumulation.GetAddressOf())),"OIT accumulation allocation failed.");
        desc.Format=DXGI_FORMAT_R16_FLOAT;
        Check(m_Device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,nullptr,
            IID_PPV_ARGS(m_OitRevealage.GetAddressOf())),"OIT revealage allocation failed.");
        D3D12_DESCRIPTOR_HEAP_DESC descriptors{}; descriptors.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV; descriptors.NumDescriptors=2;
        Check(m_Device->CreateDescriptorHeap(&descriptors,IID_PPV_ARGS(m_OitRtv.GetAddressOf())),"OIT RTV failed.");
        auto rtv=m_OitRtv->GetCPUDescriptorHandleForHeapStart();
        m_Device->CreateRenderTargetView(m_OitAccumulation.Get(),nullptr,rtv);
        rtv.ptr+=m_Device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
        m_Device->CreateRenderTargetView(m_OitRevealage.Get(),nullptr,rtv);
        descriptors.Type=D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV; descriptors.NumDescriptors=3; descriptors.Flags=D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
        Check(m_Device->CreateDescriptorHeap(&descriptors,IID_PPV_ARGS(m_OitSrv.GetAddressOf())),"OIT SRV failed.");
        auto srv=m_OitSrv->GetCPUDescriptorHandleForHeapStart();
        m_Device->CreateShaderResourceView(m_SceneColor.Get(),nullptr,srv); srv.ptr+=m_SrvDescriptorSize;
        m_Device->CreateShaderResourceView(m_OitAccumulation.Get(),nullptr,srv); srv.ptr+=m_SrvDescriptorSize;
        m_Device->CreateShaderResourceView(m_OitRevealage.Get(),nullptr,srv);
    }
    void D3D12Pipeline::EnsureDecalStates()
    {
        if (m_DecalState) return;
        const auto main = CompileShader(m_Hybrid, m_ShaderPath, "PSMainDecals", "ps_5_1"), fast = CompileShader(m_Hybrid, m_ShaderPath, "FastDecalsPS", "ps_5_1");
        const auto desc = ReflectionTargets(m_OpaqueDesc, true);
        const auto build = [&](ID3DBlob* ps, bool twoSided, bool reuse, Microsoft::WRL::ComPtr<ID3D12PipelineState>& state)
        {
            auto d = desc;
            d.PS = { ps->GetBufferPointer(), ps->GetBufferSize() };
            if (twoSided) d.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
            if (reuse) { d.DepthStencilState.DepthFunc = D3D12_COMPARISON_FUNC_LESS_EQUAL; d.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO; }
            Check(m_Device->CreateGraphicsPipelineState(&d, IID_PPV_ARGS(state.ReleaseAndGetAddressOf())), "Decal surface pipeline failed.");
        };
        build(main.Get(), false, false, m_DecalState); build(main.Get(), true, false, m_DecalDoubleSidedState);
        build(main.Get(), false, true, m_DecalDepthReuseState); build(main.Get(), true, true, m_DecalDepthReuseDoubleSidedState);
        build(fast.Get(), false, false, m_DecalFastState); build(fast.Get(), true, false, m_DecalFastDoubleSidedState);
    }

    // SSR input targets at the render size, made the first frame SSR is on (and after a resize); their SRVs live in
    // the scene table (PrepareTextureDescriptors), so creating them rewrites it.
    void D3D12Pipeline::EnsureReflectionTargets()
    {
        if (m_Reflection[0]) return;
        D3D12_HEAP_PROPERTIES heap{};
        heap.Type = D3D12_HEAP_TYPE_DEFAULT;
        D3D12_RESOURCE_DESC desc{};
        desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        desc.Width = m_Width;
        desc.Height = m_Height;
        desc.DepthOrArraySize = 1;
        desc.MipLevels = 1;
        desc.SampleDesc.Count = 1;
        desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
        auto rtv = m_ReflectionRtv->GetCPUDescriptorHandleForHeapStart();
        for (UINT i = 0; i < 3; ++i)
        {
            desc.Format = ReflectionFormats[i];
            D3D12_CLEAR_VALUE clear{};
            clear.Format = desc.Format;
            Check(m_Device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
                &clear, IID_PPV_ARGS(m_Reflection[i].ReleaseAndGetAddressOf())), "SSR input target creation failed.");
            m_Device->CreateRenderTargetView(m_Reflection[i].Get(), nullptr, rtv);
            rtv.ptr += m_Device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
        }
        m_TextureDescriptorsReady = false;
        for (auto& frame : m_Frames) frame.descriptorsReady = false;
    }

    // Alpha blending (glTF BLEND): opaque shading with straight alpha over HDR colour, the destination
    // alpha kept; built the first time a scene has a blended material.
    void D3D12Pipeline::EnsureBlendStates()
    {
        if (m_BlendState) return;
        auto blendPipeline = m_OpaqueDesc;
        auto& target = blendPipeline.BlendState.RenderTarget[0];
        target.BlendEnable = TRUE;
        target.SrcBlend = D3D12_BLEND_SRC_ALPHA;
        target.DestBlend = D3D12_BLEND_INV_SRC_ALPHA;
        target.SrcBlendAlpha = D3D12_BLEND_ZERO;
        target.DestBlendAlpha = D3D12_BLEND_ONE;
        blendPipeline.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
        Check(m_Device->CreateGraphicsPipelineState(&blendPipeline, IID_PPV_ARGS(m_BlendState.GetAddressOf())), "Alpha blend pipeline failed.");
        blendPipeline.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
        Check(m_Device->CreateGraphicsPipelineState(&blendPipeline, IID_PPV_ARGS(m_BlendDoubleSidedState.GetAddressOf())), "Two-sided alpha blend pipeline failed.");
    }

    void D3D12Pipeline::PrepareTextureDescriptors(const Scene& scene)
    {
        if (scene.GetObjects().size() > (D3D12_MAX_SHADER_VISIBLE_DESCRIPTOR_HEAP_SIZE_TIER_1 - 18 - DecalMapDescriptors - m_ObjectProbes.size()*3) / MaterialDescriptors)
            throw std::runtime_error("Too many scene texture descriptors.");
        const bool hdri = m_Environment.IsHdriEnabled();
        // Compare with the cached textures in place first: copying ~100k shared pointers every frame
        // (atomic reference counts) cost about a millisecond on 9000-object scenes.
        if (m_TextureDescriptorsReady && m_CachedHdri == hdri && m_HybridDescriptorsFor == m_RayScene.get()
            && m_CachedTextures.size() == scene.GetObjects().size()*MaterialDescriptors + scene.GetProjectedDecals().size()*2)
        {
            const std::shared_ptr<const Texture>* cached = m_CachedTextures.data();
            bool same = true;
            for (const auto& object : scene.GetObjects())
            {
                const auto& m = object.material;
                const Texture* now[MaterialDescriptors] = {m.albedoTexture.get(), m.normalTexture.get(), m.roughnessTexture.get(), m.metallicTexture.get(),
                    m.emissiveTexture.get(), m.occlusionTexture.get(), m.heightTexture.get(), m.coatTexture.get(), m.sheenTexture.get(),
                    m.anisotropyTexture.get(), m.detailTexture.get(), m.wrinkleTexture.get()};
                for (UINT slot = 0; slot < MaterialDescriptors; ++slot) if (cached[slot].get() != now[slot]) { same = false; break; }
                if (!same) break;
                cached += MaterialDescriptors;
            }
            for (const auto& decal : scene.GetProjectedDecals())
            {
                if (!same) break;
                same = cached[0].get() == decal.albedoTexture.get() && cached[1].get() == decal.normalTexture.get();
                cached += 2;
            }
            if (same) return;
        }
        std::vector<std::shared_ptr<const Texture>> descriptorTextures;
        descriptorTextures.reserve(scene.GetObjects().size()*MaterialDescriptors);
        for (const auto& object : scene.GetObjects())
        {
            descriptorTextures.push_back(object.material.albedoTexture);
            descriptorTextures.push_back(object.material.normalTexture);
            descriptorTextures.push_back(object.material.roughnessTexture);
            descriptorTextures.push_back(object.material.metallicTexture);
            descriptorTextures.push_back(object.material.emissiveTexture);
            descriptorTextures.push_back(object.material.occlusionTexture);
            descriptorTextures.push_back(object.material.heightTexture);
            for (const auto* layer : {&object.material.coatTexture, &object.material.sheenTexture, &object.material.anisotropyTexture, &object.material.detailTexture, &object.material.wrinkleTexture}) descriptorTextures.push_back(*layer);
        }
        for (const auto& decal : scene.GetProjectedDecals())
        {
            descriptorTextures.push_back(decal.albedoTexture);
            descriptorTextures.push_back(decal.normalTexture);
        }
        if (m_TextureDescriptorsReady && m_CachedHdri == hdri && m_HybridDescriptorsFor == m_RayScene.get() && m_CachedTextures == descriptorTextures) return;
        // SRV descriptors do not own their resources. Retain the exact probe
        // versions until this frame slot's fence retires before rewriting them.
        auto& environments=m_FrameEnvironments[m_ActiveFrame];
        environments.clear();
        environments.push_back(m_Environment);
        for (const auto& probe:m_ObjectProbes) if(probe) environments.push_back(*probe);
        m_BakedDescriptor = static_cast<UINT>(scene.GetObjects().size()) * MaterialDescriptors + 11 + static_cast<UINT>(m_ObjectProbes.size())*3; m_DecalDescriptor = m_BakedDescriptor + 3; m_ReflectionDescriptor = m_DecalDescriptor + DecalMapDescriptors; m_GiDescriptor = m_ReflectionDescriptor + 3; m_ProbeGridDescriptor = m_GiDescriptor + GiDescriptors; m_HybridDescriptor = m_ProbeGridDescriptor + 1; m_HybridMeshes = m_RayScene ? m_RayScene->GetMeshCount() : 0; const UINT required = m_HybridDescriptor + 2 * std::max(m_HybridMeshes, 1u);
        if (m_ShadowSrvHeap->GetDesc().NumDescriptors < required)
        {
    D3D12_DESCRIPTOR_HEAP_DESC heap{};
            heap.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
            heap.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
            heap.NumDescriptors = required;
            Check(m_Device->CreateDescriptorHeap(&heap, IID_PPV_ARGS(m_ShadowSrvHeap.ReleaseAndGetAddressOf())),
                "Scene texture descriptor heap creation failed.");
        }
        auto handle = m_ShadowSrvHeap->GetCPUDescriptorHandleForHeapStart();
        D3D12_SHADER_RESOURCE_VIEW_DESC srv{};
        srv.Format = DXGI_FORMAT_R32_FLOAT;
        srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
        srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        srv.Texture2D.MipLevels = 1;
        srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2DARRAY;
        srv.Texture2DArray.MipLevels = 1;
        srv.Texture2DArray.ArraySize = 5; // 4 sun cascades + the rain cover map
        m_Device->CreateShaderResourceView(m_ShadowMap.Get(), &srv, handle);
        srv = {};
        srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
        srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        srv.Texture2D.MipLevels = 1;
        handle.ptr += m_SrvDescriptorSize;
        m_Environment.CreateViews(m_Device.Get(), handle, m_SrvDescriptorSize);
        handle.ptr += static_cast<SIZE_T>(m_SrvDescriptorSize) * 3;
        srv.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
        m_Device->CreateShaderResourceView(m_SceneColor.Get(), &srv, handle);
        handle.ptr += m_SrvDescriptorSize;
        srv.Format = DXGI_FORMAT_R32_FLOAT;
        m_Device->CreateShaderResourceView(m_SceneDepth.Get(), &srv, handle);
        srv.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        for (const auto& object : scene.GetObjects())
        {
            const std::shared_ptr<const Texture> textures[MaterialDescriptors] = {
                object.material.albedoTexture, object.material.normalTexture,
                object.material.roughnessTexture, object.material.metallicTexture,
                object.material.emissiveTexture, object.material.occlusionTexture, object.material.heightTexture,
                object.material.coatTexture, object.material.sheenTexture, object.material.anisotropyTexture, object.material.detailTexture, object.material.wrinkleTexture
            };
            for (UINT slot = 0; slot < MaterialDescriptors; ++slot)
            {
                const auto& texture = textures[slot];
                if (slot > 0 && slot != 4 && texture && texture->GetViewFormat() != DXGI_FORMAT_R8G8B8A8_UNORM && texture->GetViewFormat() != DXGI_FORMAT_BC7_UNORM)
                    throw std::invalid_argument("Normal, roughness, metallic, occlusion and height textures must use Linear color space.");
                handle.ptr += m_SrvDescriptorSize;
                srv.Format = texture ? texture->GetViewFormat() : DXGI_FORMAT_R8G8B8A8_UNORM;
                srv.Texture2D.MipLevels = texture ? texture->GetMipCount() : 1;
                m_Device->CreateShaderResourceView(texture ? texture->GetResource() : nullptr, &srv, handle);
            }
        }
        handle.ptr += m_SrvDescriptorSize;
        D3D12_SHADER_RESOURCE_VIEW_DESC localSrv{};
        localSrv.Format = DXGI_FORMAT_R32_FLOAT;
        localSrv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2DARRAY;
        localSrv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        localSrv.Texture2DArray.MipLevels = 1;
        localSrv.Texture2DArray.ArraySize = LocalShadowSlices;
        m_Device->CreateShaderResourceView(m_LocalShadowMap.Get(), &localSrv, handle);
        handle.ptr += m_SrvDescriptorSize;
        srv.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
        srv.Texture2D.MipLevels = 1;
        m_Device->CreateShaderResourceView(m_HalfFogTexture.Get(),&srv,handle);
        handle.ptr += m_SrvDescriptorSize;
        srv.Format = AoGeometryFormat;
        m_Device->CreateShaderResourceView(m_AoGeometry.Get(),&srv,handle);
        srv.Format = DXGI_FORMAT_R16_FLOAT;
        for (const auto& target : m_Ao)
        {
            handle.ptr += m_SrvDescriptorSize;
            m_Device->CreateShaderResourceView(target.Get(),&srv,handle);
        }
        for (const auto& probe : m_ObjectProbes)
        {
            handle.ptr += m_SrvDescriptorSize;
            (probe ? *probe : m_Environment).CreateViews(m_Device.Get(),handle,m_SrvDescriptorSize);
            handle.ptr += static_cast<SIZE_T>(m_SrvDescriptorSize)*2;
        }
        {auto baked=m_ShadowSrvHeap->GetCPUDescriptorHandleForHeapStart();baked.ptr+=static_cast<SIZE_T>(m_SrvDescriptorSize)*m_BakedDescriptor;
         D3D12_SHADER_RESOURCE_VIEW_DESC volume{};volume.Format=DXGI_FORMAT_R32G32B32A32_FLOAT;volume.ViewDimension=D3D12_SRV_DIMENSION_TEXTURE3D;volume.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;volume.Texture3D.MipLevels=1;
         for(auto& texture:m_Baked){m_Device->CreateShaderResourceView(m_BakedEnabled?texture.Get():nullptr,&volume,baked);baked.ptr+=m_SrvDescriptorSize;}}
        {auto decal=m_ShadowSrvHeap->GetCPUDescriptorHandleForHeapStart();decal.ptr+=static_cast<SIZE_T>(m_SrvDescriptorSize)*m_DecalDescriptor;
         D3D12_SHADER_RESOURCE_VIEW_DESC view{};view.ViewDimension=D3D12_SRV_DIMENSION_TEXTURE2D;view.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
         const auto& decals=scene.GetProjectedDecals();
         for(UINT slot=0;slot<DecalMapDescriptors;++slot){const size_t index=slot/2;const std::shared_ptr<const Texture>* map=index<decals.size()?(slot%2?&decals[index].normalTexture:&decals[index].albedoTexture):nullptr;const auto* texture=map&&*map?map->get():nullptr;
          view.Format=texture?texture->GetViewFormat():DXGI_FORMAT_R8G8B8A8_UNORM;view.Texture2D.MipLevels=texture?texture->GetMipCount():1;m_Device->CreateShaderResourceView(texture?texture->GetResource():nullptr,&view,decal);decal.ptr+=m_SrvDescriptorSize;}}
        {auto reflection=m_ShadowSrvHeap->GetCPUDescriptorHandleForHeapStart();reflection.ptr+=static_cast<SIZE_T>(m_SrvDescriptorSize)*m_ReflectionDescriptor;
         D3D12_SHADER_RESOURCE_VIEW_DESC view{};view.ViewDimension=D3D12_SRV_DIMENSION_TEXTURE2D;view.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;view.Texture2D.MipLevels=1;
         for(UINT i=0;i<3;++i){view.Format=ReflectionFormats[i];m_Device->CreateShaderResourceView(m_Reflection[i].Get(),&view,reflection);reflection.ptr+=m_SrvDescriptorSize;}}
        // GI textures: table 2p + t = {gi p, filtered, TAA output t} (null views until the GI targets exist).
        {auto gi=m_ShadowSrvHeap->GetCPUDescriptorHandleForHeapStart();gi.ptr+=static_cast<SIZE_T>(m_SrvDescriptorSize)*m_GiDescriptor;
         D3D12_SHADER_RESOURCE_VIEW_DESC view{};view.ViewDimension=D3D12_SRV_DIMENSION_TEXTURE2D;view.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;view.Format=DXGI_FORMAT_R16G16B16A16_FLOAT;view.Texture2D.MipLevels=1;
         for(UINT table=0;table<4;++table){for(ID3D12Resource* resource:{m_HybridGiTargets[table/2].Get(),m_HybridGiTargets[2].Get(),m_TaaHistory[table%2].Get()}){m_Device->CreateShaderResourceView(resource,&view,gi);gi.ptr+=m_SrvDescriptorSize;}}}
        // Reflection probe grid cube array (a null view until the grid exists).
        {auto grid=m_ShadowSrvHeap->GetCPUDescriptorHandleForHeapStart();grid.ptr+=static_cast<SIZE_T>(m_SrvDescriptorSize)*m_ProbeGridDescriptor;
         D3D12_SHADER_RESOURCE_VIEW_DESC view{};view.Format=DXGI_FORMAT_R11G11B10_FLOAT;view.ViewDimension=D3D12_SRV_DIMENSION_TEXTURECUBEARRAY;view.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
         view.TextureCubeArray.MipLevels=ProbeGridMips;view.TextureCubeArray.NumCubes=ProbeGridSlots;
         m_Device->CreateShaderResourceView(ProbeGridCubes(),&view,grid);}
        // Hybrid hit shading: each ray traced mesh's bind-pose vertices (raw) and indices (typed), null views without a scene.
        {auto hybrid=m_ShadowSrvHeap->GetCPUDescriptorHandleForHeapStart();hybrid.ptr+=static_cast<SIZE_T>(m_SrvDescriptorSize)*m_HybridDescriptor;
         const UINT meshes=std::max(m_HybridMeshes,1u);
         D3D12_SHADER_RESOURCE_VIEW_DESC view{};view.ViewDimension=D3D12_SRV_DIMENSION_BUFFER;view.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
         for(UINT mesh=0;mesh<meshes;++mesh){
          ID3D12Resource* vertices=m_RayScene&&mesh<m_HybridMeshes?m_RayScene->BindPoseVertices(mesh):nullptr;
          view.Format=DXGI_FORMAT_R32_TYPELESS;view.Buffer.Flags=D3D12_BUFFER_SRV_FLAG_RAW;view.Buffer.NumElements=vertices?UINT(vertices->GetDesc().Width/4):1;
          m_Device->CreateShaderResourceView(vertices,&view,hybrid);
          auto indexHandle=hybrid;indexHandle.ptr+=static_cast<SIZE_T>(m_SrvDescriptorSize)*meshes;
          const auto indices=m_RayScene&&mesh<m_HybridMeshes?m_RayScene->Indices(mesh):D3D12RaytracingScene::IndexSource{};
          view.Format=indices.resource?indices.format:DXGI_FORMAT_R32_UINT;view.Buffer.Flags=D3D12_BUFFER_SRV_FLAG_NONE;view.Buffer.NumElements=indices.resource?indices.count:1;
          m_Device->CreateShaderResourceView(indices.resource,&view,indexHandle);
          hybrid.ptr+=m_SrvDescriptorSize;}
         m_HybridDescriptorsFor=m_RayScene.get();}
        m_CachedTextures = std::move(descriptorTextures);
        m_CachedHdri = hdri;
        m_TextureDescriptorsReady = true;
    }

    void D3D12Pipeline::DrawScene(
        ID3D12GraphicsCommandList* list, ID3D12Resource* backBuffer, D3D12_CPU_DESCRIPTOR_HANDLE rtv,
        const Scene& scene, const DirectX::XMFLOAT4X4& unjitteredViewProjection, const DirectX::XMFLOAT3& cameraPosition,
        const float (&clearColor)[4])
    {
        using namespace DirectX;
        // One raster frame (D3D12RasterFrame.h): CPU preparation (LOD, visibility, cascades, lights, constants), then
        // the shadow maps, the camera passes (motion, prepass, SSAO, opaque, SSR, glass, blend), post, and the history
        // the next frame reads. The pass functions live in D3D12Raster*.cpp.
        (void)clearColor;
        // Hybrid tier: refit the acceleration structure to this frame's transforms, poses, cloth and wind before the
        // LOD swap (the rays always see the full-detail meshes; shaders push their origins off by the LOD error).
        m_HybridFrame = false;
        if (m_Hybrid && m_RayScene && m_RaySource == &scene && (m_HybridShadows || m_HybridAoRadius > 0 || m_HybridReflections))
        {
            try
            {
                m_RayScene->Update(list, scene, m_ActiveFrame, static_cast<float>(m_WindTime), m_WindEnabled);
                D3D12_RESOURCE_BARRIER built{};
                built.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
                built.UAV.pResource = m_RayScene->GetResource();
                list->ResourceBarrier(1, &built);
                m_HybridFrame = m_RayScene->GetAddress() != 0;
            }
            catch (const std::exception& error)
            {
                Log::Info((std::string("Hybrid ray tracing disabled: ") + error.what()).c_str());
                m_RetiredRayScene = std::move(m_RayScene); m_RaySource = m_RayBuiltFor = nullptr; m_HybridFailed = true;
            }
        }
        // GI: rays in the hybrid tier, else screen-space with GTAO (it reads last frame's TAA output).
        const bool rayGi = m_HybridFrame && m_HybridGi;
        m_GiScreen = !rayGi && m_ScreenGi && m_GtaoEnabled && m_SsaoEnabled && m_TaaEnabled && !m_ProbeCapture;
        m_GiFrame = (rayGi || m_GiScreen) && m_HybridGiState && EnsureHybridGi();
        if (!m_GiFrame) m_GiHistoryValid = false;
        m_HybridGeometry = m_HybridFrame && (m_HybridReflections || (m_GiFrame && rayGi));
        if (m_HybridGeometry || m_GiFrame) WriteHybridObjects(scene, m_HybridGeometry);
        RasterFrame f(list, backBuffer, rtv, scene, unjitteredViewProjection, cameraPosition);
        PrepareFrame(f);
        RecordShadows(f);
        RecordCameraPasses(f);
        m_GiPreviousViewProjection = unjitteredViewProjection; m_GiHistoryValid = m_GiFrame;
        if (!RecordPost(f)) return; // reflection probe capture ends after the lit HDR scene
        FinishFrame(f);
    }

    D3D12Pipeline::~D3D12Pipeline() = default;

    bool D3D12Pipeline::HybridSupported(const D3D12Device& device)
    {
        if (const char* value = std::getenv("E999_HYBRID"); value && std::string(value) == "0") return false;
        if (ForcedHardwareTier() >= 2) return false;
        if (device.GetRaytracingTier() < D3D12_RAYTRACING_TIER_1_1) return false;
        const auto& adapter = device.Adapter();
        // GeForce GTX 10 / 16 expose DXR through the driver on shader cores: per-pixel rays would cost more than the frame.
        if (adapter.vendorId == 0x10DE && adapter.name.find("GTX") != std::string::npos) return false;
        return true;
    }

    bool D3D12Pipeline::PrepareHybrid(const D3D12Device& device, D3D12CommandContext& context, const Scene& scene)
    {
        m_RaySource = nullptr;
        if (!m_Hybrid || m_HybridFailed || scene.GetObjects().empty()) return false;
        if (m_RayScene && m_RayBuiltFor == &scene && m_RayScene->CanUpdate(scene, true)) { m_RaySource = &scene; return true; }
        // A scene whose objects keep changing (spawning) is rebuilt at most once a second; frames between use the shadow
        // maps and screen-space effects alone.
        const auto now = std::chrono::steady_clock::now();
        if (m_RayScene && now - m_RayBuildTime < std::chrono::seconds(1)) return false;
        try
        {
            auto next = std::make_unique<D3D12RaytracingScene>();
            m_RayBuildTime = now;
            if (!next->Build(device, context, scene, true)) { m_RayScene.reset(); m_RayBuiltFor = nullptr; return false; }
            m_RetiredRayScene = std::move(m_RayScene); m_RayScene = std::move(next); m_RayBuiltFor = m_RaySource = &scene;
            return true;
        }
        catch (const std::exception& error)
        {
            Log::Info((std::string("Hybrid ray tracing unavailable for this scene: ") + error.what()).c_str());
            m_RayScene.reset(); m_RayBuiltFor = nullptr; m_HybridFailed = true;
            return false;
        }
    }

    void D3D12Pipeline::ReleaseHybrid() { if (m_RayScene) m_RetiredRayScene = std::move(m_RayScene); m_RaySource = m_RayBuiltFor = nullptr; m_HybridFrame = m_HybridGeometry = false; }

    UINT D3D12Pipeline::HybridInstances() const { return m_RayScene ? m_RayScene->GetInstanceCount() : 0; }

    void D3D12Pipeline::BindHybrid(ID3D12GraphicsCommandList* list) const
    {
        if (m_HybridFrame) list->SetGraphicsRootShaderResourceView(14, m_RayScene->GetAddress());
    }

    // Hit materials for the reflection / GI rays, indexed by InstanceID (= scene object index, as the material maps):
    // base colour, emission + roughness, UV scale, mesh table index, flags (1 albedo map, 4 mesh geometry readable,
    // 4096 emission map), metallic. 64 bytes per object, rewritten each frame (editing changes materials in place).
    void D3D12Pipeline::WriteHybridObjects(const Scene& scene, bool writeObjects)
    {
        struct HybridObjectGpu { DirectX::XMFLOAT4 color, emissiveRoughness; float uvScale[2]; UINT mesh, flags; DirectX::XMFLOAT4 options; };
        static_assert(sizeof(HybridObjectGpu) == 64);
        const auto& objects = scene.GetObjects();
        const UINT64 bytes = 256 + std::max<UINT64>(writeObjects ? objects.size() : 0, 1) * sizeof(HybridObjectGpu); // HybridFrame (b4) first
        auto& buffer = m_HybridObjects[m_ActiveFrame];
        if (m_HybridObjectBytes[m_ActiveFrame] < bytes)
        {
            D3D12_HEAP_PROPERTIES heap{}; heap.Type = D3D12_HEAP_TYPE_UPLOAD;
            D3D12_RESOURCE_DESC desc{}; desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER; desc.Width = bytes + bytes / 4; desc.Height = 1;
            desc.DepthOrArraySize = desc.MipLevels = 1; desc.SampleDesc.Count = 1; desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
            Check(m_Device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc, D3D12_RESOURCE_STATE_GENERIC_READ, nullptr,
                IID_PPV_ARGS(buffer.ReleaseAndGetAddressOf())), "Hybrid hit material buffer creation failed.");
            m_HybridObjectBytes[m_ActiveFrame] = desc.Width;
        }
        void* mapped = nullptr; const D3D12_RANGE none{0, 0};
        Check(buffer->Map(0, &none, &mapped), "Hybrid hit material buffer map failed.");
        struct HybridFrameGpu { DirectX::XMFLOAT4X4 previousViewProjection; DirectX::XMFLOAT4 giOptions; } frame{m_GiPreviousViewProjection, {m_GiHistoryValid ? 1.f : 0.f, m_GiScreen ? 1.f : 0.f, m_TaaHistoryValid ? 1.f : 0.f, 0}};
        std::memcpy(mapped, &frame, sizeof(frame));
        auto* out = reinterpret_cast<HybridObjectGpu*>(static_cast<unsigned char*>(mapped) + 256);
        for (size_t i = 0; writeObjects && i < objects.size(); ++i)
        {
            const auto& m = objects[i].material;
            const UINT mesh = m_RayScene->ObjectMeshIndex(static_cast<UINT>(i));
            const bool geometry = mesh != UINT_MAX && m_RayScene->BindPoseVertices(mesh) != nullptr;
            HybridObjectGpu o{};
            o.color = m.baseColor;
            o.emissiveRoughness = {m.emissiveColor.x, m.emissiveColor.y, m.emissiveColor.z, std::clamp(m.roughness, 0.045f, 1.0f)};
            o.uvScale[0] = m.uvScale.x; o.uvScale[1] = m.uvScale.y;
            o.mesh = geometry ? mesh : 0;
            o.flags = (m.albedoTexture ? 1u : 0u) | (geometry ? 4u : 0u) | (m.emissiveTexture ? 4096u : 0u);
            o.options = {std::clamp(m.metallic, 0.0f, 1.0f), 0, 0, 0};
            out[i] = o;
        }
        buffer->Unmap(0, nullptr);
    }

    void D3D12Pipeline::BindHybridGeometry(ID3D12GraphicsCommandList* list) const
    {
        if (!m_HybridGeometry || m_HybridDescriptorsFor != m_RayScene.get()) return;
        auto maps = m_ShadowSrvHeap->GetGPUDescriptorHandleForHeapStart();
        maps.ptr += static_cast<UINT64>(m_SrvDescriptorSize) * 6; // material maps of object 0 (hit albedo / emission)
        list->SetGraphicsRootDescriptorTable(2, maps);
        auto table = m_ShadowSrvHeap->GetGPUDescriptorHandleForHeapStart();
        table.ptr += static_cast<UINT64>(m_SrvDescriptorSize) * m_HybridDescriptor;
        list->SetGraphicsRootDescriptorTable(15, table);
        table.ptr += static_cast<UINT64>(m_SrvDescriptorSize) * std::max(m_HybridMeshes, 1u);
        list->SetGraphicsRootDescriptorTable(16, table);
        list->SetGraphicsRootShaderResourceView(17, m_HybridObjects[m_ActiveFrame]->GetGPUVirtualAddress() + 256);
    }

    // Ray traced GI targets at half the render size (recreated after a resize; the descriptors follow).
    bool D3D12Pipeline::EnsureHybridGi()
    {
        const UINT width = (m_Width + 1) / 2, height = (m_Height + 1) / 2;
        if (m_HybridGiTargets[0] && m_HybridGiTargets[0]->GetDesc().Width == width && m_HybridGiTargets[0]->GetDesc().Height == height) return true;
        if (!m_HybridGiRtv)
        {
            D3D12_DESCRIPTOR_HEAP_DESC heap{}; heap.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV; heap.NumDescriptors = 3;
            Check(m_Device->CreateDescriptorHeap(&heap, IID_PPV_ARGS(m_HybridGiRtv.GetAddressOf())), "Hybrid GI RTV heap failed.");
        }
        D3D12_HEAP_PROPERTIES properties{}; properties.Type = D3D12_HEAP_TYPE_DEFAULT;
        D3D12_RESOURCE_DESC desc{}; desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D; desc.Width = width; desc.Height = height;
        desc.DepthOrArraySize = desc.MipLevels = 1; desc.Format = DXGI_FORMAT_R16G16B16A16_FLOAT; desc.SampleDesc.Count = 1;
        desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
        D3D12_CLEAR_VALUE clear{}; clear.Format = desc.Format;
        auto rtv = m_HybridGiRtv->GetCPUDescriptorHandleForHeapStart();
        const UINT stride = m_Device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
        for (auto& target : m_HybridGiTargets)
        {
            Check(m_Device->CreateCommittedResource(&properties, D3D12_HEAP_FLAG_NONE, &desc, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, &clear,
                IID_PPV_ARGS(target.ReleaseAndGetAddressOf())), "Hybrid GI target failed.");
            m_Device->CreateRenderTargetView(target.Get(), nullptr, rtv);
            rtv.ptr += stride;
        }
        m_HybridDescriptorsFor = nullptr; m_TextureDescriptorsReady = false; // rewrite the GI views
        m_GiHistoryValid = false;
        return true;
    }

    // Trace + temporal into this frame's history target, then the filter into the shared result. Runs in the camera pass
    // after the AO passes (half-resolution viewport set, scene heap, sky constants and depth / geometry tables bound).
    void D3D12Pipeline::RecordHybridGi(ID3D12GraphicsCommandList* list)
    {
        const UINT previous = m_GiCurrent, current = m_GiCurrent ^ 1u;
        const UINT previousColor = 1u - m_TaaWrite; // last frame's TAA output
        auto table = [&](UINT pair) { auto h = m_ShadowSrvHeap->GetGPUDescriptorHandleForHeapStart(); h.ptr += static_cast<UINT64>(m_SrvDescriptorSize) * (m_GiDescriptor + 3 * (pair * 2 + previousColor)); return h; };
        auto barrier = [&](ID3D12Resource* resource, D3D12_RESOURCE_STATES before, D3D12_RESOURCE_STATES after)
        {
            D3D12_RESOURCE_BARRIER b{}; b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            b.Transition = {resource, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, before, after};
            list->ResourceBarrier(1, &b);
        };
        const UINT stride = m_Device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
        auto rtv = [&](UINT target) { auto h = m_HybridGiRtv->GetCPUDescriptorHandleForHeapStart(); h.ptr += static_cast<SIZE_T>(stride) * target; return h; };
        BindHybridGeometry(list);
        list->SetGraphicsRootConstantBufferView(18, m_HybridObjects[m_ActiveFrame]->GetGPUVirtualAddress());
        // Trace: history is last frame's target (t42).
        barrier(m_HybridGiTargets[current].Get(), D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_RENDER_TARGET);
        auto target = rtv(current);
        list->OMSetRenderTargets(1, &target, FALSE, nullptr);
        list->SetGraphicsRootDescriptorTable(19, table(previous));
        list->SetPipelineState(m_HybridGiState.Get());
        list->DrawInstanced(3, 1, 0, 0);
        barrier(m_HybridGiTargets[current].Get(), D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        // Filter: reads this frame's target (t42), writes the shared result the opaque pass reads (t43).
        barrier(m_HybridGiTargets[2].Get(), D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_RENDER_TARGET);
        target = rtv(2);
        list->OMSetRenderTargets(1, &target, FALSE, nullptr);
        list->SetGraphicsRootDescriptorTable(19, table(current));
        list->SetPipelineState(m_HybridGiBlurState.Get());
        list->DrawInstanced(3, 1, 0, 0);
        barrier(m_HybridGiTargets[2].Get(), D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        list->OMSetRenderTargets(0, nullptr, FALSE, nullptr);
        m_GiCurrent = current;
    }

    void D3D12Pipeline::BindProbeGrid(ID3D12GraphicsCommandList* list) const
    {
        auto h = m_ShadowSrvHeap->GetGPUDescriptorHandleForHeapStart();
        h.ptr += static_cast<UINT64>(m_SrvDescriptorSize) * m_ProbeGridDescriptor;
        list->SetGraphicsRootDescriptorTable(20, h);
    }

    void D3D12Pipeline::BindHybridGi(ID3D12GraphicsCommandList* list) const
    {
        if (!m_GiFrame) return;
        auto h = m_ShadowSrvHeap->GetGPUDescriptorHandleForHeapStart();
        h.ptr += static_cast<UINT64>(m_SrvDescriptorSize) * m_GiDescriptor; // t43 = filtered
        list->SetGraphicsRootDescriptorTable(19, h);
    }
}