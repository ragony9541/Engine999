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

namespace e999
{
    namespace
    {
        // Material SRVs per object: albedo, normal, roughness, metallic, emission, occlusion.
        constexpr UINT MaterialDescriptors = 12;
        void Check(HRESULT result, const char* message)
        {
            if (FAILED(result))
                throw std::runtime_error(message);
        }

        Microsoft::WRL::ComPtr<ID3DBlob> CompileShader(
            const std::filesystem::path& path, const char* entry, const char* target)
        {
            return LoadRasterShader(path,entry,target);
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

    void D3D12Pipeline::SetBakedLighting(const D3D12Device& device, const BakedLighting* lighting)
    {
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
    }    void D3D12Pipeline::SetSun(const DirectX::XMFLOAT3& direction, const DirectX::XMFLOAT3& color)
    {
        const float length = std::sqrt(direction.x*direction.x + direction.y*direction.y + direction.z*direction.z);
        if (!std::isfinite(length) || length < 1e-6f || !std::isfinite(color.x) || !std::isfinite(color.y) || !std::isfinite(color.z) || color.x < 0 || color.y < 0 || color.z < 0)
            throw std::invalid_argument("Invalid raster sun direction or colour.");
        const DirectX::XMFLOAT3 unit{direction.x/length, direction.y/length, direction.z/length};
        if (unit.x == m_SunDirection.x && unit.y == m_SunDirection.y && unit.z == m_SunDirection.z && color.x == m_SunColor.x && color.y == m_SunColor.y && color.z == m_SunColor.z) return;
        m_SunDirection = unit; m_SunColor = color; ResetTaaHistory();
    }
    void D3D12Pipeline::SetSceneLighting(float environment, float sun)
    {
        if (!std::isfinite(environment) || !std::isfinite(sun) || environment < 0 || sun < 0)
            throw std::invalid_argument("Invalid scene light intensity.");
        m_EnvironmentIntensity=environment;
        m_SunIntensity=sun;
        ResetTaaHistory();
    }

    D3D12Pipeline::D3D12Pipeline(const D3D12Device& device, UINT width, UINT height, const EnvironmentMap* sharedEnvironment)
        : m_Environment(sharedEnvironment ? *sharedEnvironment : EnvironmentMap(device)), m_Device(device.GetDevice()), m_Width(width), m_Height(height)
    {
        if (width == 0 || height == 0)
            throw std::invalid_argument("Invalid pipeline dimensions.");

        wchar_t executable[32768]{};
        const DWORD length = GetModuleFileNameW(nullptr, executable, 32768);
        if (length == 0 || length >= 32768)
            throw std::runtime_error("Executable path query failed.");
        Check(device.GetCommandQueue()->GetTimestampFrequency(&m_TimestampFrequency), "GPU timestamp frequency unavailable.");
        const auto shaderPath = std::filesystem::path(executable).parent_path() / L"Shaders" / L"Cube.hlsl";
        const auto vs = CompileShader(shaderPath, "VSMain", "vs_5_1");
        const auto ps = CompileShader(shaderPath, "PSMain", "ps_5_1");
        const auto fastPs = CompileShader(shaderPath, "FastPS", "ps_5_1");
        const auto shadowPs = CompileShader(shaderPath, "ShadowPS", "ps_5_1");
        const auto shadowVs = CompileShader(shaderPath, "ShadowVS", "vs_5_1");
        const auto shadowMaskPs = CompileShader(shaderPath, "ShadowMaskPS", "ps_5_1");
        const auto glassPs = CompileShader(shaderPath, "GlassPS", "ps_5_1");
        const auto skyVs = CompileShader(shaderPath, "SkyVS", "vs_5_1");
        const auto skyPs = CompileShader(shaderPath, "SkyPS", "ps_5_1");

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
        D3D12_ROOT_PARAMETER extended[14];
        std::copy(std::begin(parameters), std::end(parameters), extended);
        extended[11] = parameters[1];
        extended[11].DescriptorTable.pDescriptorRanges = &decalRange;
        extended[12] = parameter;
        extended[12].Descriptor.ShaderRegister = 3;
        extended[12].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
        extended[13] = parameters[1];
        extended[13].DescriptorTable.pDescriptorRanges = &reflectionRange;
        root.NumParameters = 14;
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
        const auto oitPs=CompileShader(shaderPath,"GlassOitPS","ps_5_1");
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
        {const auto outlineVs=CompileShader(shaderPath,"OutlineVS","vs_5_1"),outlinePs=CompileShader(shaderPath,"OutlinePS","ps_5_1");auto outline=ReflectionTargets(pipeline,false);outline.VS={outlineVs->GetBufferPointer(),outlineVs->GetBufferSize()};outline.PS={outlinePs->GetBufferPointer(),outlinePs->GetBufferSize()};outline.RasterizerState.CullMode=D3D12_CULL_MODE_FRONT;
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
            const auto composePs = CompileShader(shaderPath, "SsrComposePS", "ps_5_1");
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
        const auto fogPs = CompileShader(shaderPath, "FogPS", "ps_5_1");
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
        const auto fogHalfPs = CompileShader(shaderPath,"FogHalfPS","ps_5_1");
        fogBlend.BlendEnable=FALSE;
        fogPipeline.PS = {fogHalfPs->GetBufferPointer(),fogHalfPs->GetBufferSize()};
        Check(m_Device->CreateGraphicsPipelineState(&fogPipeline,IID_PPV_ARGS(m_FogHalfState.GetAddressOf())),"Half fog PSO failed.");
        const auto fogComposePs = CompileShader(shaderPath,"FogComposePS","ps_5_1");
        fogBlend.BlendEnable=TRUE;
        fogPipeline.PS = {fogComposePs->GetBufferPointer(),fogComposePs->GetBufferSize()};
        Check(m_Device->CreateGraphicsPipelineState(&fogPipeline,IID_PPV_ARGS(m_FogComposeState.GetAddressOf())),"Fog compose PSO failed.");
        fogBlend.BlendEnable=FALSE;
        const auto fogReferencePs=CompileShader(shaderPath,"FogReferencePS","ps_5_1");
        fogPipeline.PS={fogReferencePs->GetBufferPointer(),fogReferencePs->GetBufferSize()};
        Check(m_Device->CreateGraphicsPipelineState(&fogPipeline,IID_PPV_ARGS(&m_FogReferenceState)),"Fog reference PSO failed.");
        const auto fogComposeReferencePs=CompileShader(shaderPath,"FogComposeReferencePS","ps_5_1");
        fogPipeline.PS={fogComposeReferencePs->GetBufferPointer(),fogComposeReferencePs->GetBufferSize()};
        Check(m_Device->CreateGraphicsPipelineState(&fogPipeline,IID_PPV_ARGS(&m_FogComposeReferenceState)),"Fog compose reference PSO failed.");
        {const auto precipitationPs=CompileShader(shaderPath,"PrecipitationPS","ps_5_1");fogBlend.BlendEnable=TRUE;fogBlend.SrcBlend=D3D12_BLEND_ONE;fogBlend.DestBlend=D3D12_BLEND_INV_SRC_ALPHA;
         fogPipeline.PS={precipitationPs->GetBufferPointer(),precipitationPs->GetBufferSize()};Check(m_Device->CreateGraphicsPipelineState(&fogPipeline,IID_PPV_ARGS(&m_PrecipitationState)),"Precipitation PSO failed.");
         fogBlend.SrcBlend=D3D12_BLEND_ONE;fogBlend.DestBlend=D3D12_BLEND_SRC_ALPHA;fogBlend.BlendEnable=FALSE;}
        auto aoPipeline = skyPipeline;
        aoPipeline.DSVFormat = DXGI_FORMAT_UNKNOWN;
        aoPipeline.RTVFormats[0] = DXGI_FORMAT_R16_FLOAT;
        const auto aoPs = CompileShader(shaderPath,"SsaoPS","ps_5_1");
        aoPipeline.PS = {aoPs->GetBufferPointer(),aoPs->GetBufferSize()};
        Check(m_Device->CreateGraphicsPipelineState(&aoPipeline,IID_PPV_ARGS(m_AoState.GetAddressOf())),"AO PSO failed.");
        const auto aoBlurPs = CompileShader(shaderPath,"SsaoBlurPS","ps_5_1");
        aoPipeline.PS = {aoBlurPs->GetBufferPointer(),aoBlurPs->GetBufferSize()};
        Check(m_Device->CreateGraphicsPipelineState(&aoPipeline,IID_PPV_ARGS(m_AoBlurState.GetAddressOf())),"AO blur PSO failed.");
        const auto aoDebugPs = CompileShader(shaderPath,"SsaoDebugPS","ps_5_1");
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
        shadowPipeline.RTVFormats[0] = DXGI_FORMAT_R32G32B32A32_FLOAT;
        shadowPipeline.RasterizerState.DepthBias = 0;
        shadowPipeline.RasterizerState.SlopeScaledDepthBias = 0;
        shadowPipeline.RasterizerState.CullMode = pipeline.RasterizerState.CullMode;
        {
            // Depth / normal (+ motion) prepass: slim PrepassVS; alpha-masked materials clip, the rest get early depth.
            const auto prepassVs = CompileShader(shaderPath, "PrepassVS", "vs_5_1");
            const char* entries[2][2] = {{"PrepassSolidPS", "PrepassSolidMotionPS"}, {"PrepassMaskPS", "PrepassMaskMotionPS"}};
            for (int mask = 0; mask < 2; ++mask)
                for (int motion = 0; motion < 2; ++motion)
                {
                    const auto ps = CompileShader(shaderPath, entries[mask][motion], "ps_5_1");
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

        const auto motionPs = CompileShader(shaderPath, "MotionPS", "ps_5_1");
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
        depth.Width = ShadowSize;
        depth.Height = ShadowSize;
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
        localDepth.Width = localDepth.Height = LocalShadowSize;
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
        aoDesc.Format = DXGI_FORMAT_R32G32B32A32_FLOAT;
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
        const auto postVs = CompileShader(postPath, "PostVS", "vs_5_1");
        const auto postPs = CompileShader(postPath, "PostPS", "ps_5_1");
        auto postPipeline = skyPipeline;
        postPipeline.pRootSignature = m_PostRootSignature.Get();
        postPipeline.VS = {postVs->GetBufferPointer(), postVs->GetBufferSize()};
        postPipeline.PS = {postPs->GetBufferPointer(), postPs->GetBufferSize()};
        postPipeline.RTVFormats[0] = DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
        postPipeline.DSVFormat = DXGI_FORMAT_UNKNOWN;
        Check(m_Device->CreateGraphicsPipelineState(&postPipeline, IID_PPV_ARGS(m_PostState.GetAddressOf())),
            "Post-process pipeline creation failed.");
        const auto extractPs = CompileShader(postPath, "BloomExtractPS", "ps_5_1");
        const auto blurPs = CompileShader(postPath, "BloomBlurPS", "ps_5_1");
        postPipeline.RTVFormats[0] = DXGI_FORMAT_R16G16B16A16_FLOAT;
        const auto oitComposePs=CompileShader(postPath,"OitComposePS","ps_5_1");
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
        const auto meterPs = CompileShader(postPath, "MeterPS", "ps_5_1");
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
        const auto taaPs = CompileShader(postPath, "TaaPS", "ps_5_1");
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
        lightBuffer.Width = 9216;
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

    void D3D12Pipeline::SetGpuProfiling(bool enabled)
    {
        m_GpuProfiling = enabled;
        m_ProfileFrames = 0;
        m_GpuAccumulated.fill(0);
        m_GpuTimes.fill(0);
        m_ProfileStart = std::chrono::steady_clock::now();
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

    void D3D12Pipeline::SetFogDensity(float density)
    {
        if (!std::isfinite(density)) return;
        m_FogDensity = std::clamp(density,0.0f,0.3f);
        ResetTaaHistory();
    }

    void D3D12Pipeline::SetFogHeight(float height, float falloff)
    {
        if (!std::isfinite(height) || !std::isfinite(falloff)) return;
        m_FogHeight = height;
        m_FogFalloff = std::clamp(falloff,0.0f,4.0f);
        ResetTaaHistory();
    }

    void D3D12Pipeline::SetFogDistance(float start, float transition)
    {
        if (!std::isfinite(start) || !std::isfinite(transition)) return;
        m_FogStart = std::clamp(start,0.0f,200.0f);
        m_FogTransition = std::clamp(transition,0.0f,200.0f);
        ResetTaaHistory();
    }

    void D3D12Pipeline::SetFogColor(const DirectX::XMFLOAT3& color)
    {
        if (!std::isfinite(color.x) || !std::isfinite(color.y) || !std::isfinite(color.z)) return;
        m_FogColor = {std::clamp(color.x,0.0f,16.0f),std::clamp(color.y,0.0f,16.0f),std::clamp(color.z,0.0f,16.0f)};
        ResetTaaHistory();
    }

    void D3D12Pipeline::AdvanceWind(float seconds)
    {
        if (m_WindEnabled && std::isfinite(seconds))
            m_WindTime = std::fmod(m_WindTime + std::clamp(seconds,0.0f,0.1f), 62.83185307179586);
    }

    void D3D12Pipeline::SetExposureDeltaTime(float seconds)
    {
        if (!std::isfinite(seconds)) throw std::invalid_argument("Exposure delta time must be finite.");
        m_ExposureDeltaTime = std::clamp(seconds, 0.0f, 0.1f);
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
        if (!m_AutoExposure || count < 10) return;
        const size_t first = count / 10, last = count * 9 / 10;
        std::nth_element(samples.begin(),samples.begin()+first,samples.begin()+count);
        std::nth_element(samples.begin()+first,samples.begin()+last,samples.begin()+count);
        float sum = 0;
        for (size_t i = first; i < last; ++i) sum += samples[i];
        const float target = std::clamp(std::log2(0.18f) - sum / static_cast<float>(last - first), -6.0f, 6.0f);
        const float speed = target < m_ExposureEV ? 3.0f : 1.0f;
        m_ExposureEV += (target - m_ExposureEV) * (1.0f - std::exp(-speed * m_MeterDeltaTime));
    }

    void D3D12Pipeline::SetBloomStrength(float value)
    {
        if (!std::isfinite(value)) throw std::invalid_argument("Bloom strength must be finite.");
        m_BloomStrength = std::clamp(value, 0.0f, 2.0f);
    }

    void D3D12Pipeline::SetExposureEV(float value)
    {
        if (!std::isfinite(value)) throw std::invalid_argument("Exposure must be finite.");
        m_ExposureEV = std::clamp(value, -10.0f, 10.0f);
        m_AutoExposure = false;
    }

    void D3D12Pipeline::SetExposureCompensation(float ev)
    {
        if (!std::isfinite(ev)) throw std::invalid_argument("Exposure compensation must be finite.");
        m_ExposureCompensation=std::clamp(ev,-5.f,5.f);
    }
    void D3D12Pipeline::SetColorGrade(float temperature,float tint,float saturation,float contrast)
    {
        if (!std::isfinite(temperature) || !std::isfinite(tint) || !std::isfinite(saturation) || !std::isfinite(contrast))
            throw std::invalid_argument("Color grade must be finite.");
        m_ColorGrade={std::clamp(temperature,-1.f,1.f),std::clamp(tint,-1.f,1.f),std::clamp(saturation,0.f,2.f),std::clamp(contrast,.5f,2.f)};
    }
    void D3D12Pipeline::SetFilters(float vignette,float grain,float chromaticAberration,float sharpen)
    {
        if (!std::isfinite(vignette) || !std::isfinite(grain) || !std::isfinite(chromaticAberration) || !std::isfinite(sharpen))
            throw std::invalid_argument("Raster filters must be finite.");
        m_Filters={std::clamp(vignette,0.f,1.f),std::clamp(grain,0.f,1.f),std::clamp(chromaticAberration,0.f,1.f),std::clamp(sharpen,0.f,1.f)};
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
        const auto main = CompileShader(m_ShaderPath, "PSMainDecals", "ps_5_1"), fast = CompileShader(m_ShaderPath, "FastDecalsPS", "ps_5_1");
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
        if (scene.GetObjects().size() > (D3D12_MAX_SHADER_VISIBLE_DESCRIPTOR_HEAP_SIZE_TIER_1 - 17 - DecalMapDescriptors - m_ObjectProbes.size()*3) / MaterialDescriptors)
            throw std::runtime_error("Too many scene texture descriptors.");
        const bool hdri = m_Environment.IsHdriEnabled();
        // Compare with the cached textures in place first: copying ~100k shared pointers every frame
        // (atomic reference counts) cost about a millisecond on 9000-object scenes.
        if (m_TextureDescriptorsReady && m_CachedHdri == hdri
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
        if (m_TextureDescriptorsReady && m_CachedHdri == hdri && m_CachedTextures == descriptorTextures) return;
        // SRV descriptors do not own their resources. Retain the exact probe
        // versions until this frame slot's fence retires before rewriting them.
        auto& environments=m_FrameEnvironments[m_ActiveFrame];
        environments.clear();
        environments.push_back(m_Environment);
        for (const auto& probe:m_ObjectProbes) if(probe) environments.push_back(*probe);
        m_BakedDescriptor = static_cast<UINT>(scene.GetObjects().size()) * MaterialDescriptors + 11 + static_cast<UINT>(m_ObjectProbes.size())*3; m_DecalDescriptor = m_BakedDescriptor + 3; m_ReflectionDescriptor = m_DecalDescriptor + DecalMapDescriptors; const UINT required = m_ReflectionDescriptor + 3;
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
        srv.Format = DXGI_FORMAT_R32G32B32A32_FLOAT;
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
        // E999_FRAME_PROFILE: CPU time of the recording stages, printed every 2 s.
        static const bool cpuProfile = std::getenv("E999_FRAME_PROFILE") != nullptr;
        static std::array<double,6> cpuSum{}; static unsigned cpuFrames = 0; static auto cpuStart = std::chrono::steady_clock::now();
        auto cpuLast = std::chrono::steady_clock::now();
        const auto cpuMark = [&](size_t stage)
        {
            if (!cpuProfile) return;
            const auto now = std::chrono::steady_clock::now();
            cpuSum[stage] += std::chrono::duration<double,std::milli>(now-cpuLast).count(); cpuLast = now;
            if (stage != cpuSum.size()-1) return;
            ++cpuFrames;
            if (now-cpuStart < std::chrono::seconds(2)) return;
            static const char* names[] = {"lod+occlusion","setup","shadows","camera","post","history"};
            std::cout << "[raster cpu] " << cpuFrames << " frames:";
            for (size_t i=0;i<cpuSum.size();++i) std::cout << ' ' << names[i] << ' ' << cpuSum[i]/cpuFrames;
            std::cout << " ms, draws " << m_DrawCount << ", lod objects " << m_LodCount << std::endl;
            cpuSum = {}; cpuFrames = 0; cpuStart = now;
        };
        const auto& sceneObjects = scene.GetObjects();
        // A selected LOD replaces the object's mesh for this frame only, in place (copying the objects cost
        // ~13 ms per frame for 9000 parts); the originals come back when Render leaves, also on an exception.
        struct LodSwap
        {
            std::vector<std::pair<SceneObject*, std::shared_ptr<const Mesh>>> originals;
            ~LodSwap() { for (auto& [object, mesh] : originals) object->mesh = std::move(mesh); }
        } lodSwap;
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
        std::vector<bool> hidden(frameObjects.size());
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
        XMFLOAT4X4 viewProjection = unjitteredViewProjection;
        XMFLOAT2 jitterUv{};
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
        const auto transition = [&](ID3D12Resource* resource, D3D12_RESOURCE_STATES before, D3D12_RESOURCE_STATES after)
        {
            D3D12_RESOURCE_BARRIER change{};
            change.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            change.Transition.pResource = resource;
            change.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
            change.Transition.StateBefore = before;
            change.Transition.StateAfter = after;
            list->ResourceBarrier(1, &change);
        };
        const bool gpuTiming=m_GpuProfiling || m_AutoTiming || (m_DynamicProbeEnabled && m_DynamicProbeFrameBudget>0);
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
        const auto mark = [&](UINT index)
        {
            if (gpuTiming) list->EndQuery(m_TimestampHeap.Get(),D3D12_QUERY_TYPE_TIMESTAMP,index);
        };
        mark(0);
        const auto hdrRtv = m_HdrRtvHeap->GetCPUDescriptorHandleForHeapStart();
        transition(m_HdrColor.Get(), D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_RENDER_TARGET);
        (void)clearColor;
        if (m_SsrEnabled) EnsureReflectionTargets();
        PrepareTextureDescriptors(scene);
        m_CurrentMorphs.resize(scene.GetObjects().size());UINT64 objectBytes=0;for(auto& object:scene.GetObjects())objectBytes+=object.skeleton?50176:768;/* 768 + 3 x 256 bones, 256-aligned */
        // Fixed-size raster light table: the most important lights for this viewpoint.
        const auto rasterLights = SelectImportantLights(scene.GetLights(), cameraPosition, Scene::MaxRasterLights);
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
        XMFLOAT4X4 cascades[4];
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
        const auto lightViewProjection = XMLoadFloat4x4(&cascades[0]);
        std::vector<XMFLOAT4X4> frameWorlds(frameObjects.size()), frameNormals(frameObjects.size());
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
       bool cameraPass = false;
        // Per-frame caches for the camera passes (motion, depth prepass, opaque, SSR, glass all use the
        // same jittered view-projection): visibility and the uploaded constants are computed once per
        // object, and unchanged pipeline / table / mesh bindings are skipped.
        std::vector<signed char> cameraVisible(frameObjects.size(), -1);
        std::vector<UINT64> cameraConstants(frameObjects.size(),UINT64_MAX);
        ID3D12PipelineState* boundState = nullptr;
        UINT64 boundMaterial = 0, boundReflection = 0, boundConstants = 0;
        const Mesh* boundMesh = nullptr;
        const auto resetBindings = [&] { boundState = nullptr; boundMaterial = boundReflection = boundConstants = 0; boundMesh = nullptr; };
        const auto visible = [&](const SceneObject& object, size_t objectIndex, CXMMATRIX objectToClip)
        {
            if (cameraPass && cameraVisible[objectIndex] >= 0) return cameraVisible[objectIndex] != 0;
            bool result = true;
            if (cameraPass && !object.skeleton && !object.cloth && !object.particles && hidden[objectIndex]) result = false;
            else if (m_FrustumCulling && !object.skeleton && !object.cloth && !object.particles && !object.mesh->IsVisible(objectToClip,
                m_WindEnabled ? object.material.windStrength : 0.0f)) result = false;
            if (cameraPass) cameraVisible[objectIndex] = result ? 1 : 0;
            return result;
        };
        // Object constants are appended from several threads in the indirect camera passes.
        std::atomic<UINT64> constantCursor{0};
        // Bindless material maps: every draw binds the table at object 0's maps (shaders add the object's slot).
        auto materialMaps = m_ShadowSrvHeap->GetGPUDescriptorHandleForHeapStart();
        materialMaps.ptr += static_cast<UINT64>(m_SrvDescriptorSize) * 6;
        const auto objectProbeOf = [&](const SceneObject& object)
        {
            return m_Environment.IsLocalEnabled() && object.reflectionProbe>=0
                && static_cast<size_t>(object.reflectionProbe)<m_ObjectProbes.size() && m_ObjectProbes[object.reflectionProbe] != nullptr;
        };
        const auto reflectionTable = [&](const SceneObject& object)
        {
            auto handle=m_ShadowSrvHeap->GetGPUDescriptorHandleForHeapStart();
            handle.ptr+=static_cast<UINT64>(m_SrvDescriptorSize)*(objectProbeOf(object) ? 11+frameObjects.size()*MaterialDescriptors+object.reflectionProbe*3 : 1);
            return handle;
        };
        // Writes one object's constants and returns their GPU address (safe for different objects in parallel).
        const auto writeConstants = [&](const SceneObject& object, size_t objectIndex, const XMMATRIX& objectWorld,
            const XMMATRIX& objectToClip) -> UINT64
        {
            const auto& material = object.material;
            const bool objectProbe = objectProbeOf(object);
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
            constants.characterPadding[0].x=m_ClothViews[objectIndex].SizeInBytes?1.f:0.f; // cloth: vertex slot 2 holds the simulated vertices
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
            constants.textureSettings = { material.uvScale.x, material.uvScale.y, static_cast<float>(textureFlags), m_SsaoEnabled ? 1.0f : 0.0f };
            if(m_DepthPrepassReuse && (m_SsaoEnabled || m_SsaoDebug || m_SsrEnabled) && !material.alphaBlend)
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
            {const UINT slot=static_cast<UINT>(objectIndex*MaterialDescriptors);std::memcpy(&constants.characterPadding[3].w,&slot,4);} // bindless material slot
            const UINT64 constantOffset=constantCursor.fetch_add(object.skeleton?50176:768);
            auto destination=m_ObjectConstantData+constantOffset;std::memcpy(destination,&constants,sizeof(constants));
            if(object.skeleton){const auto bytes=object.skeleton->asset->bones.size()*sizeof(XMFLOAT4X4);std::memcpy(destination+768,object.skeleton->matrices.data(),bytes);const auto& previous=(m_MotionHistoryValid&&objectIndex<m_PreviousBones.size()&&m_PreviousMeshes[objectIndex]==object.mesh.get())?m_PreviousBones[objectIndex]:object.skeleton->matrices;std::memcpy(destination+768+256*sizeof(XMFLOAT4X4),previous.data(),bytes);std::memcpy(destination+768+512*sizeof(XMFLOAT4X4),object.skeleton->normalMatrices.data(),bytes);std::array<float,MaxMorphTargets> weights=object.morphDefaults;auto animated=object.skeleton->animatedMorphs.find(object.morphNode);if(animated!=object.skeleton->animatedMorphs.end())weights=animated->second;for(unsigned m=0;m<MaxMorphTargets;++m){auto override=object.skeleton->morphs.find(object.morphNames[m]);if(override!=object.skeleton->morphs.end())weights[m]=override->second;}std::memcpy(destination+528,weights.data(),MaxMorphTargets*4);auto previousMorph=objectIndex<m_PreviousMorphs.size()&&m_MotionHistoryValid&&m_PreviousMeshes[objectIndex]==object.mesh.get()?m_PreviousMorphs[objectIndex]:weights;std::memcpy(destination+576,previousMorph.data(),MaxMorphTargets*4);m_CurrentMorphs[objectIndex]=weights;}
            return m_ObjectConstants->GetGPUVirtualAddress() + constantOffset;
        };
        // Camera passes share one constant record per object.
        const auto objectConstants = [&](const SceneObject& object, size_t objectIndex, const XMMATRIX& objectWorld,
            const XMMATRIX& objectToClip) -> UINT64
        {
            if (!cameraPass) return writeConstants(object, objectIndex, objectWorld, objectToClip);
            UINT64& cached = cameraConstants[objectIndex];
            if (cached == UINT64_MAX) cached = writeConstants(object, objectIndex, objectWorld, objectToClip);
            return cached;
        };
        // state / material: pipeline and material table for this draw (null state keeps the current one;
        // any material handle binds the shared bindless table).
        const auto drawObject = [&](const SceneObject& object, CXMMATRIX cameraViewProjection,
            ID3D12PipelineState* state = nullptr, D3D12_GPU_DESCRIPTOR_HANDLE materialTable = {})
        {
            if (!object.mesh)
                throw std::invalid_argument("Scene object requires a mesh.");
            const size_t objectIndex = static_cast<size_t>(&object - frameObjects.data());
            const auto objectWorld = XMLoadFloat4x4(&frameWorlds[objectIndex]);
            const auto objectToClip = objectWorld*cameraViewProjection;
            if (!visible(object, objectIndex, objectToClip))
            {
                ++m_CulledCount;
                return;
            }
            ++m_DrawCount;
            if (state && state != boundState) { list->SetPipelineState(state); boundState = state; }
            if (materialTable.ptr && materialMaps.ptr != boundMaterial) { list->SetGraphicsRootDescriptorTable(2, materialMaps); boundMaterial = materialMaps.ptr; }
            const auto reflectionHandle = reflectionTable(object);
            if (reflectionHandle.ptr != boundReflection) { list->SetGraphicsRootDescriptorTable(3,reflectionHandle); boundReflection = reflectionHandle.ptr; }
            const UINT64 address = objectConstants(object, objectIndex, objectWorld, objectToClip);
            if (address != boundConstants) { list->SetGraphicsRootConstantBufferView(0, address); boundConstants = address; }
            const bool clothDraw = m_ClothViews[objectIndex].SizeInBytes != 0;
            if (object.mesh.get() != boundMesh || clothDraw)
            {
                const D3D12_VERTEX_BUFFER_VIEW vertices[]={object.mesh->GetVertexView(),clothDraw?m_ClothPreviousViews[objectIndex]:object.mesh->GetMorphView(),clothDraw?m_ClothViews[objectIndex]:object.mesh->GetVertexView()};
                const auto indices = clothDraw && m_ClothIndexViews[objectIndex].SizeInBytes ? m_ClothIndexViews[objectIndex] : object.mesh->GetIndexView();
                list->IASetVertexBuffers(0, 3, vertices);
                list->IASetIndexBuffer(&indices);
                boundMesh = clothDraw ? nullptr : object.mesh.get();
            }
            // Particle clouds draw through the per-frame stream above (none = nothing to draw).
            if (object.particles && !clothDraw) return;
            const auto& clusters = object.mesh->GetClusters();
            if (clusters.empty() || object.skeleton || clothDraw || !m_FrustumCulling)
            {
                list->DrawIndexedInstanced(object.mesh->GetIndexCount(), 1, 0, 0, 0);
                return;
            }
            // Large static meshes: draw only the visible clusters, merging consecutive ones.
            const float windStrength = m_WindEnabled ? object.material.windStrength : 0.0f;
            UINT first = 0, count = 0;
            for (const auto& cluster : clusters)
            {
                if (!object.mesh->IsClusterVisible(cluster, objectToClip, windStrength)) continue;
                if (count && first + count == cluster.firstIndex) { count += cluster.indexCount; continue; }
                if (count) list->DrawIndexedInstanced(count, 1, first, 0, 0);
                first = cluster.firstIndex; count = cluster.indexCount;
            }
            if (count) list->DrawIndexedInstanced(count, 1, first, 0, 0);
        };
        // GPU-driven camera passes: worker threads test visibility, write constants and draw arguments;
        // the GPU then reads the arguments with one ExecuteIndirect per pipeline / reflection table instead
        // of ~6 API calls per object. The argument buffer holds four camera passes of every object's draws
        // (clusters drawn separately at most).
        struct DrawCommand
        {
            D3D12_GPU_VIRTUAL_ADDRESS constants;
            D3D12_VERTEX_BUFFER_VIEW vertices[3];
            D3D12_INDEX_BUFFER_VIEW indices;
            D3D12_DRAW_INDEXED_ARGUMENTS draw;
            UINT padding;
        };
        static_assert(sizeof(DrawCommand) == 96, "Matches the indirect command signature stride.");
        UINT64 commandCursor = 0, commandLimit = 0;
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
        // stateFor(objectIndex) returns the object's pipeline, or null to leave it out of the pass.
        // Returns false when indirect drawing is off (the caller records per-draw calls).
        // Screen box (pixels) and nearest depth of a local box for the GPU occlusion cull; y of the second value = 1
        // keeps the draw (deforming meshes, boxes crossing the near plane).
        const auto screenBox = [&](const XMFLOAT3& low, const XMFLOAT3& high, CXMMATRIX toClip, bool keep, UINT width, UINT height, XMFLOAT4* out)
        {
            out[0] = {}; out[1] = {0, 1, 0, 0};
            if (keep) return;
            float x0 = FLT_MAX, y0 = FLT_MAX, x1 = -FLT_MAX, y1 = -FLT_MAX, nearest = FLT_MAX;
            for (unsigned corner = 0; corner < 8; ++corner)
            {
                XMFLOAT4 p;
                XMStoreFloat4(&p, XMVector4Transform(XMVectorSet(corner&1 ? high.x : low.x, corner&2 ? high.y : low.y, corner&4 ? high.z : low.z, 1), toClip));
                if (!(p.w > 1e-4f)) return;
                const float x = (p.x/p.w*.5f+.5f)*width, y = (-p.y/p.w*.5f+.5f)*height, z = p.z/p.w;
                x0 = std::min(x0, x); x1 = std::max(x1, x); y0 = std::min(y0, y); y1 = std::max(y1, y); nearest = std::min(nearest, z);
            }
            if (!(nearest >= 0) || !std::isfinite(x0 + x1 + y0 + y1)) return;
            out[0] = {x0, y0, x1, y1}; out[1] = {nearest, 0, 0, 0};
        };
        // cull (GPU occlusion cull, D3D12OcclusionCull): CullOpaque tests the commands against the finished depth
        // prepass (tiles built by the caller); CullPrepass draws the prepass in two phases, objects the opaque pass saw
        // last frame first, then betweenPhases() (depth tiles of what is drawn), then the others that pass the test.
        // CullShadow tests against the tiles of a shadow map slice (ShadowSize texels square), without a record.
        enum : unsigned { CullNone, CullOpaque, CullPrepass, CullShadow };
        // meshes (optional): the mesh to draw per object instead of object.mesh (shadow LODs), filled by stateFor.
        const auto drawIndirect = [&](CXMMATRIX cameraViewProjection, const auto& stateFor, unsigned cull = CullNone,
            const std::function<void()>& betweenPhases = {}, const std::vector<const Mesh*>* meshes = nullptr) -> bool
        {
            if (!m_DrawSignature) return false;
            const bool gpuCull = cull != CullNone && m_OcclusionCull;
            const UINT boxWidth = cull == CullShadow ? ShadowSize : m_Width, boxHeight = cull == CullShadow ? ShadowSize : m_Height;
            struct Batch { ID3D12PipelineState* state; UINT64 reflection; std::vector<DrawCommand> commands; std::vector<XMFLOAT4> bounds; };
            constexpr size_t chunk = 256;
            const size_t objectCount = frameObjects.size();
            std::vector<std::vector<Batch>> chunkBatches((objectCount + chunk - 1) / chunk);
            std::vector<UINT> drawn(chunkBatches.size()), culled(chunkBatches.size());
            ParallelChunks(objectCount, chunk, [&](size_t begin, size_t end, size_t id)
            {
                auto& batches = chunkBatches[id];
                for (size_t i = begin; i < end; ++i)
                {
                    ID3D12PipelineState* state = stateFor(i);
                    if (!state) continue;
                    const auto& object = frameObjects[i];
                    if (!object.mesh)
                        throw std::invalid_argument("Scene object requires a mesh.");
                    const Mesh* mesh = meshes && (*meshes)[i] ? (*meshes)[i] : object.mesh.get();
                    const auto objectWorld = XMLoadFloat4x4(&frameWorlds[i]);
                    const auto objectToClip = objectWorld*cameraViewProjection;
                    if (!visible(object, i, objectToClip)) { ++culled[id]; continue; }
                    ++drawn[id];
                    DrawCommand command{};
                    command.constants = objectConstants(object, i, objectWorld, objectToClip);
                    // Particle clouds draw through the per-frame stream above (none = nothing to draw).
                    if (object.particles && m_ClothViews[i].SizeInBytes == 0) continue;
                    const UINT64 reflection = reflectionTable(object).ptr;
                    Batch* batch = nullptr;
                    for (auto& candidate : batches)
                        if (candidate.state == state && candidate.reflection == reflection) { batch = &candidate; break; }
                    if (!batch) { batches.push_back({state, reflection, {}}); batch = &batches.back(); }
                    const bool clothDraw = m_ClothViews[i].SizeInBytes != 0;
                    command.vertices[0] = mesh->GetVertexView();
                    command.vertices[1] = clothDraw ? m_ClothPreviousViews[i] : mesh->GetMorphView();
                    command.vertices[2] = clothDraw ? m_ClothViews[i] : mesh->GetVertexView();
                    command.indices = clothDraw && m_ClothIndexViews[i].SizeInBytes ? m_ClothIndexViews[i] : mesh->GetIndexView();
                    command.draw.InstanceCount = 1;
                    const auto& clusters = mesh->GetClusters();
                    const float windStrength = m_WindEnabled ? object.material.windStrength : 0.0f;
                    // Meshes whose drawn shape leaves their bind-pose box are never occlusion culled.
                    const bool keep = object.skeleton || clothDraw || object.particles || windStrength > 0
                        || mesh->GetMorphView().StrideInBytes != 0;
                    const auto push = [&](const XMFLOAT3& low, const XMFLOAT3& high)
                    {
                        batch->commands.push_back(command);
                        if (!gpuCull) return;
                        XMFLOAT4 box[2];
                        screenBox(low, high, objectToClip, keep, boxWidth, boxHeight, box);
                        const UINT objectIndex = static_cast<UINT>(i); // the cull's per-object visibility record
                        std::memcpy(&box[1].z, &objectIndex, sizeof(objectIndex));
                        batch->bounds.insert(batch->bounds.end(), box, box + 2);
                    };
                    if (clusters.empty() || object.skeleton || clothDraw || !m_FrustumCulling)
                    {
                        command.draw.IndexCountPerInstance = mesh->GetIndexCount();
                        push(mesh->GetMinimum(), mesh->GetMaximum());
                        continue;
                    }
                    // Large static meshes: only the visible clusters, consecutive ones merged.
                    UINT first = 0, count = 0;
                    XMFLOAT3 low{}, high{};
                    const auto emit = [&]
                    {
                        if (!count) return;
                        command.draw.StartIndexLocation = first;
                        command.draw.IndexCountPerInstance = count;
                        push(low, high);
                    };
                    for (const auto& cluster : clusters)
                    {
                        if (!mesh->IsClusterVisible(cluster, objectToClip, windStrength)) continue;
                        if (count && first + count == cluster.firstIndex)
                        {
                            count += cluster.indexCount;
                            low = {std::min(low.x, cluster.minimum.x), std::min(low.y, cluster.minimum.y), std::min(low.z, cluster.minimum.z)};
                            high = {std::max(high.x, cluster.maximum.x), std::max(high.y, cluster.maximum.y), std::max(high.z, cluster.maximum.z)};
                            continue;
                        }
                        emit();
                        first = cluster.firstIndex; count = cluster.indexCount; low = cluster.minimum; high = cluster.maximum;
                    }
                    emit();
                }
            });
            std::vector<Batch> merged;
            for (auto& batches : chunkBatches)
                for (auto& batch : batches)
                {
                    auto found = std::find_if(merged.begin(), merged.end(), [&](const Batch& b)
                        { return b.state == batch.state && b.reflection == batch.reflection; });
                    if (found == merged.end()) merged.push_back(std::move(batch));
                    else
                    {
                        found->commands.insert(found->commands.end(), batch.commands.begin(), batch.commands.end());
                        found->bounds.insert(found->bounds.end(), batch.bounds.begin(), batch.bounds.end());
                    }
                }
            for (size_t id = 0; id < drawn.size(); ++id) { m_DrawCount += drawn[id]; m_CulledCount += culled[id]; }
            // Upload every batch; with the cull, its compute pass compacts each batch into the same range of the
            // cull's argument buffer and counts it in slot = batch number.
            const UINT64 boundsBase = m_DrawCommandCapacity / (sizeof(DrawCommand) + 32) * sizeof(DrawCommand);
            std::vector<UINT64> cursors(merged.size());
            std::vector<bool> culledBatch(merged.size());
            unsigned cullSlot = 0;
            using CullMode = D3D12OcclusionCull::Mode;
            if (gpuCull && cull == CullPrepass) m_OcclusionCull->BeginFrame(list);
            for (size_t b = 0; b < merged.size(); ++b)
            {
                const auto& batch = merged[b];
                if (batch.commands.empty()) continue;
                if (commandCursor + batch.commands.size() > commandLimit)
                    throw std::logic_error("Indirect draw buffer overflow.");
                std::memcpy(m_DrawCommandData + commandCursor*sizeof(DrawCommand), batch.commands.data(), batch.commands.size()*sizeof(DrawCommand));
                cursors[b] = commandCursor;
                if (gpuCull && cullSlot < D3D12OcclusionCull::MaxBatches)
                {
                    std::memcpy(m_DrawCommandData + boundsBase + commandCursor*32, batch.bounds.data(), batch.bounds.size()*sizeof(XMFLOAT4));
                    m_OcclusionCull->Cull(list, m_DrawCommands->GetGPUVirtualAddress(), m_DrawCommands->GetGPUVirtualAddress() + boundsBase,
                        commandCursor, static_cast<UINT>(batch.commands.size()), cullSlot++,
                        cull == CullPrepass ? CullMode::Previous : cull == CullShadow ? CullMode::Shadow : CullMode::Test);
                    culledBatch[b] = true;
                }
                commandCursor += batch.commands.size();
            }
            if (gpuCull) m_OcclusionCull->Finish(list);
            list->SetGraphicsRootDescriptorTable(2, materialMaps);
            // phase 0: every batch (culled ones through the counts); phase 1 (prepass): the culled batches' rest.
            for (unsigned phase = 0; phase < (gpuCull && cull == CullPrepass && cullSlot ? 2u : 1u); ++phase)
            {
                if (phase)
                {
                    betweenPhases();
                    cullSlot = 0;
                    for (size_t b = 0; b < merged.size(); ++b)
                        if (culledBatch[b])
                            m_OcclusionCull->Cull(list, m_DrawCommands->GetGPUVirtualAddress(), m_DrawCommands->GetGPUVirtualAddress() + boundsBase,
                                cursors[b], static_cast<UINT>(merged[b].commands.size()), cullSlot++, CullMode::Rest);
                    m_OcclusionCull->Finish(list);
                    list->SetGraphicsRootDescriptorTable(2, materialMaps);
                }
                cullSlot = 0;
                for (size_t b = 0; b < merged.size(); ++b)
                {
                    const auto& batch = merged[b];
                    if (batch.commands.empty() || (phase && !culledBatch[b])) continue;
                    list->SetPipelineState(batch.state);
                    list->SetGraphicsRootDescriptorTable(3, D3D12_GPU_DESCRIPTOR_HANDLE{batch.reflection});
                    if (culledBatch[b])
                        list->ExecuteIndirect(m_DrawSignature.Get(), static_cast<UINT>(batch.commands.size()),
                            m_OcclusionCull->Commands(), cursors[b]*sizeof(DrawCommand), m_OcclusionCull->Counts(), UINT64(cullSlot++)*4);
                    else
                        list->ExecuteIndirect(m_DrawSignature.Get(), static_cast<UINT>(batch.commands.size()),
                            m_DrawCommands.Get(), cursors[b]*sizeof(DrawCommand), nullptr, 0);
                }
            }
            // Indirect commands leave the constants, vertex and index bindings undefined.
            resetBindings();
            return true;
        };
        struct GpuLight { XMFLOAT4 positionRange, colorIntensity, directionInner, outerType; };
        struct GpuDecal { XMFLOAT4X4 worldToDecal; XMFLOAT4 color,settings; };
        struct LightConstants { XMFLOAT4 count; GpuLight lights[Scene::MaxRasterLights]; XMFLOAT4X4 matrices[LocalShadowSlices]; XMFLOAT4X4 cascades[4]; XMFLOAT4 splits; XMFLOAT4 options; XMFLOAT4 fogColorDensity; XMFLOAT4 fogHeight; XMFLOAT4 fogDistance; XMFLOAT4X4 frameViewProjection; XMFLOAT4 probePosition, probeMinimum, probeMaximum; XMFLOAT4 aoKernelOptions; XMFLOAT4 aoKernel[64]; XMFLOAT4 decalCount; GpuDecal decals[Scene::MaxDecals]; XMFLOAT4 sunLight, sunTint, bakedMinimum, bakedMaximum, bakedCells; XMFLOAT4X4 rainMatrix; XMFLOAT4 weatherOptions, weatherFall, weatherLight; XMFLOAT4 waterOptions, waterArea, waterRipples[16], stainOptions, stains[64], stainColors[64], weatherLightning; } lightConstants{};
        static_assert(sizeof(LightConstants) == 9200); // the light buffer holds 9216 bytes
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
        UINT nextShadowSlice = 0;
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
        list->SetGraphicsRootSignature(m_RootSignature.Get());
        list->SetGraphicsRootConstantBufferView(6, m_LightConstants->GetGPUVirtualAddress());
        list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        D3D12_RESOURCE_BARRIER barrier{};
        barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barrier.Transition.pResource = m_ShadowMap.Get();
        barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
        barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_DEPTH_WRITE;
        list->ResourceBarrier(1, &barrier);
        const D3D12_VIEWPORT shadowViewport{ 0, 0, static_cast<float>(ShadowSize), static_cast<float>(ShadowSize), 0, 1 };
        const D3D12_RECT shadowScissor{ 0, 0, ShadowSize, ShadowSize };
        auto shadowDsv = m_ShadowDsvHeap->GetCPUDescriptorHandleForHeapStart();
        list->RSSetViewports(1, &shadowViewport);
        list->RSSetScissorRects(1, &shadowScissor);
        ID3D12DescriptorHeap* shadowHeaps[] = { m_ShadowSrvHeap.Get() };
        list->SetDescriptorHeaps(1, shadowHeaps);{auto bakedHandle=m_ShadowSrvHeap->GetGPUDescriptorHandleForHeapStart();bakedHandle.ptr+=static_cast<UINT64>(m_SrvDescriptorSize)*m_BakedDescriptor;list->SetGraphicsRootDescriptorTable(10,bakedHandle);bakedHandle.ptr+=static_cast<UINT64>(m_SrvDescriptorSize)*3;list->SetGraphicsRootDescriptorTable(11,bakedHandle);list->SetGraphicsRootConstantBufferView(12,m_DecalConstants[m_ActiveFrame]->GetGPUVirtualAddress());}
        // Shadow casters: everything that changes a shadow depth map (meshes, transforms, alpha masks,
        // wind, skinned poses). Cascades and local shadow slices are re-rendered only when it or their
        // matrix changed.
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
        const auto shadowState = [&](const SceneObject& object)
        {
            const auto& material = object.material;
            if (material.AlphaTested()) return material.doubleSided ? m_DoubleSidedShadowState.Get() : m_ShadowState.Get();
            return material.doubleSided ? m_ShadowOpaqueDoubleSidedState.Get() : m_ShadowOpaqueState.Get();
        };
        // One shadow depth map: GPU-driven like the camera passes (worker threads cull and write the draws). Orthographic
        // maps (cascades, rain cover) skip casters smaller than a texel there and draw the others with the automatic LOD
        // that fits the map's texels. With the GPU occlusion cull they draw in two phases: the large casters (floors,
        // roofs, walls), then the tiles of that depth, then the rest tested against it on the GPU (a caster hidden behind
        // depth already written adds nothing to the map, so the map is unchanged). Skinned, cloth and particle casters
        // are drawn in the first phase without a size test.
        constexpr float ShadowCasterMinimumTexels = 1.0f, ShadowOccluderTexels = 256.0f;
        const auto drawShadowCasters = [&](const XMFLOAT4X4& matrix, bool orthographic, bool rainCover, int slice)
        {
            const auto lightViewProjection = XMLoadFloat4x4(&matrix);
            std::vector<const Mesh*> meshes(frameObjects.size());
            const bool occlusion = orthographic && slice >= 0 && m_OcclusionCulling && m_OcclusionCull && m_DrawSignature;
            unsigned phase = 0; // 0: every caster, 1: large casters, 2: the others
            const auto stateFor = [&](size_t i) -> ID3D12PipelineState*
            {
                const auto& object = frameObjects[i];
                if (object.hidden || object.material.glass || (rainCover ? object.particles != nullptr : !object.castsShadow)) return nullptr;
                if (orthographic && !object.skeleton && !object.cloth && !object.particles)
                {
                    const auto lo = object.mesh->GetMinimum(), hi = object.mesh->GetMaximum();
                    const auto toClip = XMLoadFloat4x4(&frameWorlds[i]) * lightViewProjection;
                    float x0 = FLT_MAX, y0 = FLT_MAX, x1 = -FLT_MAX, y1 = -FLT_MAX;
                    for (unsigned corner = 0; corner < 8; ++corner)
                    {
                        XMFLOAT4 p;
                        XMStoreFloat4(&p, XMVector4Transform(XMVectorSet(corner&1 ? hi.x : lo.x, corner&2 ? hi.y : lo.y, corner&4 ? hi.z : lo.z, 1), toClip));
                        x0 = std::min(x0, p.x); x1 = std::max(x1, p.x); y0 = std::min(y0, p.y); y1 = std::max(y1, p.y);
                    }
                    const float texels = std::max(x1 - x0, y1 - y0) * .5f * ShadowSize;
                    if (texels < ShadowCasterMinimumTexels) return nullptr;
                    if ((phase == 1 && texels < ShadowOccluderTexels) || (phase == 2 && texels >= ShadowOccluderTexels)) return nullptr;
                    // Shadow LOD: the coarsest automatic LOD whose error stays under the camera bound in texels of this map.
                    if (m_LodEnabled && !m_ProbeCapture)
                        for (const auto& lod : object.lods)
                            if (texels < lod.maximumPixelDiameter) meshes[i] = lod.mesh.get();
                }
                else if (phase == 2) return nullptr;
                return shadowState(object);
            };
            if (occlusion)
            {
                phase = 1;
                drawIndirect(lightViewProjection, stateFor, CullNone, {}, &meshes);
                // Tiles of what phase 1 wrote: this slice readable by compute meanwhile (the others stay depth targets).
                D3D12_RESOURCE_BARRIER read{};
                read.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                read.Transition.pResource = m_ShadowMap.Get();
                read.Transition.Subresource = static_cast<UINT>(slice);
                read.Transition.StateBefore = D3D12_RESOURCE_STATE_DEPTH_WRITE;
                read.Transition.StateAfter = D3D12_RESOURCE_STATE_DEPTH_READ | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
                list->ResourceBarrier(1, &read);
                m_OcclusionCull->BuildTiles(list, m_ShadowSrvHeap->GetGPUDescriptorHandleForHeapStart(), ShadowSize, ShadowSize, slice);
                std::swap(read.Transition.StateBefore, read.Transition.StateAfter);
                list->ResourceBarrier(1, &read);
                phase = 2;
                drawIndirect(lightViewProjection, stateFor, CullShadow, {}, &meshes);
                return;
            }
            if (drawIndirect(lightViewProjection, stateFor, CullNone, {}, &meshes)) return;
            auto materialHandle = m_ShadowSrvHeap->GetGPUDescriptorHandleForHeapStart();
            materialHandle.ptr += static_cast<UINT64>(m_SrvDescriptorSize) * 6;
            resetBindings();
            for (size_t i = 0; i < frameObjects.size(); ++i)
                if (auto* state = stateFor(i)) drawObject(frameObjects[i], lightViewProjection, state, materialHandle);
        };
        cpuMark(1);
        const bool sunShadows = m_SunIntensity > 0 || m_CascadeDebug;
        // E999_SHADOW_NO_CACHE (development): re-render every cascade each frame, the cost of a moving camera.
        static const bool shadowNoCache = std::getenv("E999_SHADOW_NO_CACHE") != nullptr;
        for (UINT cascade = 0; cascade < (sunShadows ? 4u : 0u); ++cascade)
        {
            const bool cached = !shadowNoCache && m_CascadeCacheValid[cascade] && m_CascadeSignature[cascade]==casterSignature
                && std::memcmp(&m_CascadeMatrices[cascade], &cascades[cascade], sizeof(XMFLOAT4X4))==0;
            if (!cached)
            {
                list->ClearDepthStencilView(shadowDsv, D3D12_CLEAR_FLAG_DEPTH, 1, 0, 0, nullptr);
                list->OMSetRenderTargets(0, nullptr, FALSE, &shadowDsv);
                drawShadowCasters(cascades[cascade], true, false, static_cast<int>(cascade));
                m_CascadeMatrices[cascade] = cascades[cascade];
                m_CascadeSignature[cascade] = casterSignature;
                m_CascadeCacheValid[cascade] = true;
                ++m_CascadeRenders;
            }
            shadowDsv.ptr += m_Device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_DSV);
        }
        // Rain cover map (slice 4): what the sky sees straight down, for dry ground under roofs. Re-rendered when the
        // casters or the (snapped) camera window change, and only while there is weather.
        if (m_Weather.Active())
        {
            const bool cached = m_RainCacheValid && m_RainSignature==casterSignature && std::memcmp(&m_RainRendered, &m_RainMatrix, sizeof(XMFLOAT4X4))==0;
            if (!cached)
            {
                auto rainDsv = m_ShadowDsvHeap->GetCPUDescriptorHandleForHeapStart();
                rainDsv.ptr += 4 * m_Device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_DSV);
                list->ClearDepthStencilView(rainDsv, D3D12_CLEAR_FLAG_DEPTH, 1, 0, 0, nullptr);
                list->OMSetRenderTargets(0, nullptr, FALSE, &rainDsv);
                drawShadowCasters(m_RainMatrix, true, true, 4);
                m_RainRendered = m_RainMatrix; m_RainSignature = casterSignature; m_RainCacheValid = true;
            }
        }
        else m_RainCacheValid = false;        barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_DEPTH_WRITE;
        barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
        list->ResourceBarrier(1, &barrier);

        mark(1);
        std::uint64_t shadowSignature = casterSignature;
        const auto hashShadowValue = [&](const auto& value)
        {
            const auto* bytes=reinterpret_cast<const unsigned char*>(&value);
            for (size_t i=0;i<sizeof(value);++i) { shadowSignature^=bytes[i]; shadowSignature*=1099511628211ull; }
        };
        hashShadowValue(nextShadowSlice);
        for (UINT slice=0;slice<nextShadowSlice;++slice) hashShadowValue(lightConstants.matrices[slice]);
        const bool updateLocalShadows = !m_LocalShadowCaching || !m_LocalShadowCacheValid || shadowSignature!=m_LocalShadowSignature;
        if (nextShadowSlice > 0 && updateLocalShadows)
        {
            list->OMSetRenderTargets(0, nullptr, FALSE, nullptr);
            transition(m_LocalShadowMap.Get(), D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_DEPTH_WRITE);
            const D3D12_VIEWPORT localViewport{0, 0, static_cast<float>(LocalShadowSize), static_cast<float>(LocalShadowSize), 0, 1};
            const D3D12_RECT localScissor{0, 0, LocalShadowSize, LocalShadowSize};
            list->RSSetViewports(1, &localViewport);
            list->RSSetScissorRects(1, &localScissor);
            auto localDsv = m_LocalShadowDsvHeap->GetCPUDescriptorHandleForHeapStart();
            for (UINT slice = 0; slice < nextShadowSlice; ++slice)
            {
                list->ClearDepthStencilView(localDsv, D3D12_CLEAR_FLAG_DEPTH, 1, 0, 0, nullptr);
                list->OMSetRenderTargets(0, nullptr, FALSE, &localDsv);
                drawShadowCasters(lightConstants.matrices[slice], false, false, -1);
                localDsv.ptr += m_Device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_DSV);
            }
            list->OMSetRenderTargets(0, nullptr, FALSE, nullptr);
            transition(m_LocalShadowMap.Get(), D3D12_RESOURCE_STATE_DEPTH_WRITE, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
            m_LocalShadowSignature=shadowSignature; m_LocalShadowCacheValid=true;
        }
        if (nextShadowSlice==0) m_LocalShadowCacheValid=false;
        auto localShadowHandle = m_ShadowSrvHeap->GetGPUDescriptorHandleForHeapStart();
        localShadowHandle.ptr += static_cast<UINT64>(m_SrvDescriptorSize) * (6 + frameObjects.size() * MaterialDescriptors);
        list->SetGraphicsRootDescriptorTable(7, localShadowHandle);

        const D3D12_VIEWPORT viewport{ 0, 0, static_cast<float>(m_Width), static_cast<float>(m_Height), 0, 1 };
        const D3D12_RECT scissor{ 0, 0, static_cast<LONG>(m_Width), static_cast<LONG>(m_Height) };
        mark(2);
        cpuMark(2);
        cameraPass = true;
        const auto dsv = m_DsvHeap->GetCPUDescriptorHandleForHeapStart();
        list->RSSetViewports(1, &viewport);
        list->RSSetScissorRects(1, &scissor);
        list->ClearDepthStencilView(dsv, D3D12_CLEAR_FLAG_DEPTH, 1, 0, 0, nullptr);
        const bool motionVectors = m_TaaEnabled || m_MotionDebug;
        const bool geometryPrepass = m_SsaoEnabled || m_SsaoDebug || m_SsrEnabled;
        // With a geometry prepass the motion vectors are written by it (one geometry pass instead of two).
        const bool mergedMotion = motionVectors && geometryPrepass;
        const auto motionRtv = m_TaaRtvHeap->GetCPUDescriptorHandleForHeapStart();
        const float motionClear[4] = {0, 0, -1, 0};
        if (motionVectors && !mergedMotion)
        {
            transition(m_Motion.Get(), D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_RENDER_TARGET);
            list->ClearRenderTargetView(motionRtv, motionClear, 0, nullptr);
            list->OMSetRenderTargets(1, &motionRtv, FALSE, &dsv);
            auto motionMaterial = m_ShadowSrvHeap->GetGPUDescriptorHandleForHeapStart();
            motionMaterial.ptr += static_cast<UINT64>(m_SrvDescriptorSize) * 6;
            resetBindings();
            if (!drawIndirect(XMLoadFloat4x4(&viewProjection), [&](size_t i) -> ID3D12PipelineState*
                { return frameObjects[i].material.doubleSided ? m_MotionDoubleSidedState.Get() : m_MotionState.Get(); }))
            for (const auto& object : frameObjects)
            {
                drawObject(object, XMLoadFloat4x4(&viewProjection), object.material.doubleSided ? m_MotionDoubleSidedState.Get() : m_MotionState.Get(), motionMaterial);
                motionMaterial.ptr += static_cast<UINT64>(m_SrvDescriptorSize) * MaterialDescriptors;
            }
            list->OMSetRenderTargets(0, nullptr, FALSE, nullptr);
            transition(m_Motion.Get(), D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
            list->ClearDepthStencilView(dsv, D3D12_CLEAR_FLAG_DEPTH, 1, 0, 0, nullptr);
        }
        struct SkyConstants
        {
            XMFLOAT4X4 inverseViewProjection;
            XMFLOAT4 cameraPosition;
        } skyConstants;
        XMStoreFloat4x4(&skyConstants.inverseViewProjection, XMMatrixInverse(nullptr, XMLoadFloat4x4(&viewProjection)));
        skyConstants.cameraPosition = { cameraPosition.x, cameraPosition.y, cameraPosition.z, m_NightStars };
        list->SetGraphicsRoot32BitConstants(4, 20, &skyConstants, 0);
        auto aoHandle = m_ShadowSrvHeap->GetGPUDescriptorHandleForHeapStart();
        aoHandle.ptr += static_cast<UINT64>(m_SrvDescriptorSize)*(8+frameObjects.size()*MaterialDescriptors);
        list->SetGraphicsRootDescriptorTable(9,aoHandle);
        auto aoDepthHandle = m_ShadowSrvHeap->GetGPUDescriptorHandleForHeapStart();
        aoDepthHandle.ptr += static_cast<UINT64>(m_SrvDescriptorSize)*4;
        list->SetGraphicsRootDescriptorTable(5,aoDepthHandle);
        const bool reuseDepth=m_DepthPrepassReuse && (m_SsaoEnabled || m_SsaoDebug || m_SsrEnabled);
        bool opaqueCull = false;
        if (m_SsaoEnabled || m_SsaoDebug || m_SsrEnabled)
        {
            transition(m_AoGeometry.Get(),D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_RENDER_TARGET);
            auto aoRtv = m_AoRtv->GetCPUDescriptorHandleForHeapStart();
            const float zero[4] = {};
            list->ClearRenderTargetView(aoRtv,zero,0,nullptr);
            const D3D12_CPU_DESCRIPTOR_HANDLE prepassTargets[] = {aoRtv, motionRtv};
            if (mergedMotion)
            {
                transition(m_Motion.Get(), D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_RENDER_TARGET);
                list->ClearRenderTargetView(motionRtv, motionClear, 0, nullptr);
            }
            list->OMSetRenderTargets(mergedMotion ? 2 : 1, prepassTargets, FALSE, &dsv);
            const bool gpuOcclusion = m_OcclusionCull && m_OcclusionCulling && !m_ProbeCapture;
            // Copies the depth to sceneDepth and, with the GPU cull, builds its depth tiles.
            const auto depthTiles = [&]
            {
                transition(m_Depth.Get(), D3D12_RESOURCE_STATE_DEPTH_WRITE, D3D12_RESOURCE_STATE_COPY_SOURCE);
                transition(m_SceneDepth.Get(), D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_COPY_DEST);
                list->CopyResource(m_SceneDepth.Get(), m_Depth.Get());
                transition(m_Depth.Get(), D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_DEPTH_WRITE);
                if (!gpuOcclusion)
                {
                    transition(m_SceneDepth.Get(), D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
                    return;
                }
                transition(m_SceneDepth.Get(), D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
                auto sceneDepthSrv = m_ShadowSrvHeap->GetGPUDescriptorHandleForHeapStart();
                sceneDepthSrv.ptr += static_cast<UINT64>(m_SrvDescriptorSize) * 5;
                m_OcclusionCull->BuildTiles(list, sceneDepthSrv, m_Width, m_Height);
                transition(m_SceneDepth.Get(), D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
            };
            auto materialHandle = m_ShadowSrvHeap->GetGPUDescriptorHandleForHeapStart();
            materialHandle.ptr += static_cast<UINT64>(m_SrvDescriptorSize) * 6;
            resetBindings();
            const auto prepassState = [&](const auto& material) -> ID3D12PipelineState*
            {
                if (material.Transparent()) return nullptr;
                return m_Prepass[material.alphaMasked ? 1 : 0][mergedMotion ? 1 : 0][material.doubleSided ? 1 : 0].Get();
            };
            if (!drawIndirect(XMLoadFloat4x4(&viewProjection), [&](size_t i) { return prepassState(frameObjects[i].material); },
                gpuOcclusion ? CullPrepass : CullNone, [&]
                {
                    // Depth tiles of the phase-1 draws (the bindings come back for phase 2).
                    list->OMSetRenderTargets(0, nullptr, FALSE, nullptr);
                    depthTiles();
                    list->OMSetRenderTargets(mergedMotion ? 2 : 1, prepassTargets, FALSE, &dsv);
                }))
            for (const auto& object : frameObjects)
            {
                if (auto* state = prepassState(object.material))
                    drawObject(object, XMLoadFloat4x4(&viewProjection), state, materialHandle);
                materialHandle.ptr += static_cast<UINT64>(m_SrvDescriptorSize) * MaterialDescriptors;
            }
            if (mergedMotion)
            {
                // Glass in front of opaque surfaces still owns the motion there (transparent history).
                list->OMSetRenderTargets(1, &motionRtv, FALSE, &dsv);
                materialHandle = m_ShadowSrvHeap->GetGPUDescriptorHandleForHeapStart();
                materialHandle.ptr += static_cast<UINT64>(m_SrvDescriptorSize) * 6;
                for (const auto& object : frameObjects)
                {
                    if (object.material.Transparent())
                        drawObject(object, XMLoadFloat4x4(&viewProjection), object.material.doubleSided ? m_MotionGlassDoubleSidedState.Get() : m_MotionGlassState.Get(), materialHandle);
                    materialHandle.ptr += static_cast<UINT64>(m_SrvDescriptorSize) * MaterialDescriptors;
                }
                list->OMSetRenderTargets(0, nullptr, FALSE, nullptr);
                transition(m_Motion.Get(), D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
            }
            list->OMSetRenderTargets(0, nullptr, FALSE, nullptr);
            mark(3);
            // The prepass depth is the opaque pass's final depth: opaque draws behind it are culled on the GPU.
            depthTiles();
            opaqueCull = gpuOcclusion;
            transition(m_AoGeometry.Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
            const D3D12_VIEWPORT aoViewport{0,0,static_cast<float>((m_Width+1)/2),static_cast<float>((m_Height+1)/2),0,1};
            const D3D12_RECT aoScissor{0,0,static_cast<LONG>((m_Width+1)/2),static_cast<LONG>((m_Height+1)/2)};
            list->RSSetViewports(1,&aoViewport); list->RSSetScissorRects(1,&aoScissor);
            for (UINT pass=0;pass<((m_SsaoEnabled || m_SsaoDebug) ? 2u : 0u);++pass)
            {
                aoRtv.ptr += m_Device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
                transition(m_Ao[pass].Get(),D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_RENDER_TARGET);
                list->OMSetRenderTargets(1,&aoRtv,FALSE,nullptr);
                list->SetPipelineState(pass == 0 ? m_AoState.Get() : m_AoBlurState.Get());
                list->DrawInstanced(3,1,0,0);
                list->OMSetRenderTargets(0,nullptr,FALSE,nullptr);
                transition(m_Ao[pass].Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
            }
            if(!reuseDepth) list->ClearDepthStencilView(dsv, D3D12_CLEAR_FLAG_DEPTH, 1, 0, 0, nullptr);
            list->RSSetViewports(1,&viewport); list->RSSetScissorRects(1,&scissor);
        }
        else mark(3); // timestamp 3 closes "Prepass" (geometry) and opens "SSAO" (the AO kernel)
        mark(4);
        const auto copySceneDepth=[&]
        {
            // Read-only opaque/SSR/glass passes leave prepass depth unchanged.
            if(reuseDepth) return;
            transition(m_Depth.Get(),D3D12_RESOURCE_STATE_DEPTH_WRITE,D3D12_RESOURCE_STATE_COPY_SOURCE);
            transition(m_SceneDepth.Get(),D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_COPY_DEST);
            list->CopyResource(m_SceneDepth.Get(),m_Depth.Get());
            transition(m_Depth.Get(),D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_DEPTH_WRITE);
            transition(m_SceneDepth.Get(),D3D12_RESOURCE_STATE_COPY_DEST,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        };
        auto depthHandle = m_ShadowSrvHeap->GetGPUDescriptorHandleForHeapStart();
        depthHandle.ptr += static_cast<UINT64>(m_SrvDescriptorSize) * 4;
        list->SetGraphicsRootDescriptorTable(5, depthHandle);
        list->OMSetRenderTargets(1, &hdrRtv, FALSE, &dsv);
        ID3D12DescriptorHeap* heaps[] = { m_ShadowSrvHeap.Get() };
        list->SetDescriptorHeaps(1, heaps);{auto bakedHandle=m_ShadowSrvHeap->GetGPUDescriptorHandleForHeapStart();bakedHandle.ptr+=static_cast<UINT64>(m_SrvDescriptorSize)*m_BakedDescriptor;list->SetGraphicsRootDescriptorTable(10,bakedHandle);bakedHandle.ptr+=static_cast<UINT64>(m_SrvDescriptorSize)*3;list->SetGraphicsRootDescriptorTable(11,bakedHandle);list->SetGraphicsRootConstantBufferView(12,m_DecalConstants[m_ActiveFrame]->GetGPUVirtualAddress());}
        list->SetGraphicsRootDescriptorTable(1, m_ShadowSrvHeap->GetGPUDescriptorHandleForHeapStart());
        auto environmentHandle = m_ShadowSrvHeap->GetGPUDescriptorHandleForHeapStart();
        environmentHandle.ptr += m_SrvDescriptorSize;
        list->SetGraphicsRootDescriptorTable(3, environmentHandle);
        list->SetPipelineState(m_SkyState.Get());
        list->DrawInstanced(3, 1, 0, 0);
        // Opaque pipelines declare the SSR input targets 1..3: the real ones with SSR (weight cleared = no reflection
        // where nothing opaque is drawn), null views without.
        {
            const UINT rtvStride = m_Device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
            auto reflectionRtv = m_ReflectionRtv->GetCPUDescriptorHandleForHeapStart();
            if (!m_SsrEnabled) reflectionRtv.ptr += 3 * static_cast<SIZE_T>(rtvStride);
            D3D12_CPU_DESCRIPTOR_HANDLE targets[4] = {hdrRtv};
            for (UINT i = 0; i < 3; ++i) { targets[1+i] = reflectionRtv; reflectionRtv.ptr += rtvStride; }
            if (m_SsrEnabled)
            {
                for (auto& target : m_Reflection) transition(target.Get(), D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_RENDER_TARGET);
                const float zero[4] = {};
                list->ClearRenderTargetView(targets[2], zero, 0, nullptr);
            }
            list->OMSetRenderTargets(4, targets, FALSE, &dsv);
        }
        list->SetPipelineState(m_State.Get());
        auto albedoHandle = m_ShadowSrvHeap->GetGPUDescriptorHandleForHeapStart();
        albedoHandle.ptr += static_cast<UINT64>(m_SrvDescriptorSize) * 6;
        std::vector<std::size_t> glassObjects, blendObjects;
        const auto& objects = frameObjects;
        const bool fastSurface = m_SunIntensity == 0 && !m_SsaoEnabled && !m_SsrEnabled
            && !m_LocalVolumetricEnabled && !m_CascadeDebug && m_SsaoSamples < 32;
        resetBindings(); boundState = m_State.Get();
        const bool decalSurfaces = !scene.GetProjectedDecals().empty();
        if (decalSurfaces) EnsureDecalStates();
        for (std::size_t i = 0; i < objects.size(); ++i)
        {
            const auto& object = objects[i];
            if (object.material.glass) glassObjects.push_back(i); else if (object.material.alphaBlend) blendObjects.push_back(i);
        }
        const auto opaqueState = [&](std::size_t i) -> ID3D12PipelineState*
        {
            const auto& material = objects[i].material;
            if (material.glass || material.alphaBlend) return nullptr;
            return decalSurfaces
                ? (reuseDepth
                    ? (material.doubleSided ? m_DecalDepthReuseDoubleSidedState.Get() : m_DecalDepthReuseState.Get())
                    : fastSurface
                    ? (material.doubleSided ? m_DecalFastDoubleSidedState.Get() : m_DecalFastState.Get())
                    : (material.doubleSided ? m_DecalDoubleSidedState.Get() : m_DecalState.Get()))
                : reuseDepth
                ? (material.doubleSided ? m_DepthReuseDoubleSidedState.Get() : m_DepthReuseState.Get())
                : fastSurface
                ? (material.doubleSided ? m_FastDoubleSidedState.Get() : m_FastState.Get())
                : (material.doubleSided ? m_DoubleSidedState.Get() : m_State.Get());
        };
        if (!drawIndirect(XMLoadFloat4x4(&viewProjection), opaqueState, opaqueCull ? CullOpaque : CullNone))
            for (std::size_t i = 0; i < objects.size(); ++i)
            {
                if (auto* state = opaqueState(i)) drawObject(objects[i], XMLoadFloat4x4(&viewProjection), state, albedoHandle);
                albedoHandle.ptr += static_cast<UINT64>(m_SrvDescriptorSize) * MaterialDescriptors;
            }
        // Toon outlines (inverted hull) for opaque toon materials with an outline width.
        if (m_OutlineState)
        {
            auto outlineHandle = m_ShadowSrvHeap->GetGPUDescriptorHandleForHeapStart();
            outlineHandle.ptr += static_cast<UINT64>(m_SrvDescriptorSize) * 6;
            for (std::size_t i = 0; i < objects.size(); ++i, outlineHandle.ptr += static_cast<UINT64>(m_SrvDescriptorSize) * MaterialDescriptors)
            {
                const auto& material = objects[i].material;
                if (material.characterType == 4 && material.outline > 0 && !material.glass && !material.alphaBlend && !objects[i].particles)
                    drawObject(objects[i], XMLoadFloat4x4(&viewProjection), m_OutlineState.Get(), outlineHandle);
            }
        }
        mark(5);
        list->OMSetRenderTargets(0, nullptr, FALSE, nullptr);
        if (m_SsrEnabled)
        {
            // One full-screen pass over the opaque pass's SSR inputs (it replaced a second draw of every opaque object).
            for (auto& target : m_Reflection) transition(target.Get(), D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
            transition(m_HdrColor.Get(), D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_COPY_SOURCE);
            transition(m_SceneColor.Get(), D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_COPY_DEST);
            list->CopyResource(m_SceneColor.Get(), m_HdrColor.Get());
            transition(m_HdrColor.Get(), D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_RENDER_TARGET);
            transition(m_SceneColor.Get(), D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
            copySceneDepth();
            list->OMSetRenderTargets(1, &hdrRtv, FALSE, nullptr);
            auto sceneHandle = m_ShadowSrvHeap->GetGPUDescriptorHandleForHeapStart();
            sceneHandle.ptr += static_cast<UINT64>(m_SrvDescriptorSize) * 4;
            list->SetGraphicsRootDescriptorTable(5, sceneHandle);
            auto reflectionHandle = m_ShadowSrvHeap->GetGPUDescriptorHandleForHeapStart();
            reflectionHandle.ptr += static_cast<UINT64>(m_SrvDescriptorSize) * m_ReflectionDescriptor;
            list->SetGraphicsRootDescriptorTable(13, reflectionHandle);
            list->SetPipelineState(m_SsrComposeState.Get());
            list->DrawInstanced(3, 1, 0, 0);
            resetBindings();
        }
        list->OMSetRenderTargets(1, &hdrRtv, FALSE, &dsv);
        mark(6);
        if (!glassObjects.empty() && !m_OitEnabled)
        {
            const auto distanceSquared = [&](std::size_t index)
            {
                const auto& p = objects[index].transform.position;
                const float x = p.x - cameraPosition.x, y = p.y - cameraPosition.y, z = p.z - cameraPosition.z;
                return x*x + y*y + z*z;
            };
            std::stable_sort(glassObjects.begin(), glassObjects.end(), [&](std::size_t a, std::size_t b)
                { return distanceSquared(a) > distanceSquared(b); });
            list->OMSetRenderTargets(0, nullptr, FALSE, nullptr);
            copySceneDepth();
            for (auto index : glassObjects)
            {
                list->OMSetRenderTargets(0, nullptr, FALSE, nullptr);
                transition(m_HdrColor.Get(), D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_COPY_SOURCE);
                transition(m_SceneColor.Get(), D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_COPY_DEST);
                list->CopyResource(m_SceneColor.Get(), m_HdrColor.Get());
                transition(m_HdrColor.Get(), D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_RENDER_TARGET);
                transition(m_SceneColor.Get(), D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
                list->OMSetRenderTargets(1, &hdrRtv, FALSE, &dsv);
                auto sceneHandle = m_ShadowSrvHeap->GetGPUDescriptorHandleForHeapStart();
                sceneHandle.ptr += static_cast<UINT64>(m_SrvDescriptorSize) * 4;
                list->SetGraphicsRootDescriptorTable(5, sceneHandle);
                auto materialHandle = m_ShadowSrvHeap->GetGPUDescriptorHandleForHeapStart();
                materialHandle.ptr += static_cast<UINT64>(m_SrvDescriptorSize) * (6 + index * MaterialDescriptors);
                resetBindings();
                drawObject(objects[index], XMLoadFloat4x4(&viewProjection), m_GlassState.Get(), materialHandle);
            }
        }
        if (!glassObjects.empty() && m_OitEnabled)
        {
            EnsureOitTargets();
            list->OMSetRenderTargets(0,nullptr,FALSE,nullptr);
            copySceneDepth();
            transition(m_HdrColor.Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_SOURCE);
            transition(m_SceneColor.Get(),D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_COPY_DEST);
            list->CopyResource(m_SceneColor.Get(),m_HdrColor.Get());
            transition(m_HdrColor.Get(),D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_RENDER_TARGET);
            transition(m_SceneColor.Get(),D3D12_RESOURCE_STATE_COPY_DEST,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
            transition(m_OitAccumulation.Get(),D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_RENDER_TARGET);
            transition(m_OitRevealage.Get(),D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_RENDER_TARGET);
            auto a=m_OitRtv->GetCPUDescriptorHandleForHeapStart(),r=a;
            r.ptr+=m_Device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
            const float zero[4]={},one[4]={1,1,1,1};
            list->ClearRenderTargetView(a,zero,0,nullptr); list->ClearRenderTargetView(r,one,0,nullptr);
            D3D12_CPU_DESCRIPTOR_HANDLE targets[]={a,r}; list->OMSetRenderTargets(2,targets,FALSE,&dsv);
            auto sceneHandle=m_ShadowSrvHeap->GetGPUDescriptorHandleForHeapStart(); sceneHandle.ptr+=m_SrvDescriptorSize*4;
            list->SetGraphicsRootDescriptorTable(5,sceneHandle);
            for (auto index:glassObjects)
            {
                auto material=m_ShadowSrvHeap->GetGPUDescriptorHandleForHeapStart(); material.ptr+=m_SrvDescriptorSize*(6+index*MaterialDescriptors);
                resetBindings();
                drawObject(objects[index],XMLoadFloat4x4(&viewProjection),objects[index].material.doubleSided?m_OitDoubleSidedState.Get():m_OitState.Get(),material);
            }
            list->OMSetRenderTargets(0,nullptr,FALSE,nullptr);
            transition(m_OitAccumulation.Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
            transition(m_OitRevealage.Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
            ID3D12DescriptorHeap* oitHeaps[]={m_OitSrv.Get()}; list->SetDescriptorHeaps(1,oitHeaps);
            list->SetGraphicsRootSignature(m_PostRootSignature.Get()); list->SetPipelineState(m_OitComposeState.Get());
            auto srv=m_OitSrv->GetGPUDescriptorHandleForHeapStart(); list->SetGraphicsRootDescriptorTable(0,srv);
            srv.ptr+=m_SrvDescriptorSize; list->SetGraphicsRootDescriptorTable(2,srv);
            srv.ptr+=m_SrvDescriptorSize; list->SetGraphicsRootDescriptorTable(3,srv);
            list->OMSetRenderTargets(1,&hdrRtv,FALSE,nullptr); list->DrawInstanced(3,1,0,0);
            list->SetDescriptorHeaps(1,heaps); list->SetGraphicsRootSignature(m_RootSignature.Get());{auto bakedHandle=m_ShadowSrvHeap->GetGPUDescriptorHandleForHeapStart();bakedHandle.ptr+=static_cast<UINT64>(m_SrvDescriptorSize)*m_BakedDescriptor;list->SetGraphicsRootDescriptorTable(10,bakedHandle);bakedHandle.ptr+=static_cast<UINT64>(m_SrvDescriptorSize)*3;list->SetGraphicsRootDescriptorTable(11,bakedHandle);list->SetGraphicsRootConstantBufferView(12,m_DecalConstants[m_ActiveFrame]->GetGPUVirtualAddress());}
            list->SetGraphicsRootConstantBufferView(6,m_LightConstants->GetGPUVirtualAddress());
            list->SetGraphicsRootDescriptorTable(1,m_ShadowSrvHeap->GetGPUDescriptorHandleForHeapStart());
            list->SetGraphicsRootDescriptorTable(3,environmentHandle);
            list->SetGraphicsRootDescriptorTable(5,sceneHandle);
            list->SetGraphicsRootDescriptorTable(7,localShadowHandle);
            list->SetGraphicsRootDescriptorTable(9,aoHandle);
            list->SetGraphicsRoot32BitConstants(4,20,&skyConstants,0);
        }
        if (!blendObjects.empty())
        {
            // Alpha-blended surfaces (glTF BLEND): lit like opaque ones, composited back to front over the
            // finished opaque / glass image, depth tested but not written.
            const auto distanceSquared = [&](std::size_t index)
            {
                const auto& p = objects[index].transform.position;
                const float x = p.x - cameraPosition.x, y = p.y - cameraPosition.y, z = p.z - cameraPosition.z;
                return x*x + y*y + z*z;
            };
            std::stable_sort(blendObjects.begin(), blendObjects.end(), [&](std::size_t a, std::size_t b) { return distanceSquared(a) > distanceSquared(b); });
            EnsureBlendStates();
            list->OMSetRenderTargets(1, &hdrRtv, FALSE, &dsv);
            resetBindings();
            for (auto index : blendObjects)
            {
                auto material = m_ShadowSrvHeap->GetGPUDescriptorHandleForHeapStart();
                material.ptr += static_cast<UINT64>(m_SrvDescriptorSize) * (6 + index * MaterialDescriptors);
                drawObject(objects[index], XMLoadFloat4x4(&viewProjection), objects[index].material.doubleSided ? m_BlendDoubleSidedState.Get() : m_BlendState.Get(), material);
            }
        }
        mark(7);
        cpuMark(3);
        if (m_FogEnabled && m_FogDensity > 0 && !m_CascadeDebug && !m_MotionDebug)
        {
            list->OMSetRenderTargets(0,nullptr,FALSE,nullptr);
            if(!m_FogBlending)
            {
                transition(m_HdrColor.Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_SOURCE);
                transition(m_SceneColor.Get(),D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_COPY_DEST);
                list->CopyResource(m_SceneColor.Get(),m_HdrColor.Get());
                transition(m_HdrColor.Get(),D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_RENDER_TARGET);
                transition(m_SceneColor.Get(),D3D12_RESOURCE_STATE_COPY_DEST,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
            }
            copySceneDepth();
            list->OMSetRenderTargets(1,&hdrRtv,FALSE,nullptr);
            auto fogHandle = m_ShadowSrvHeap->GetGPUDescriptorHandleForHeapStart();
            fogHandle.ptr += static_cast<UINT64>(m_SrvDescriptorSize)*4;
            list->SetGraphicsRootDescriptorTable(5,fogHandle);
            if (m_HalfFog && (m_VolumetricEnabled || m_LocalVolumetricEnabled))
            {
                const UINT fogScale=m_Width>=3200 ? 4 : 2;
                const D3D12_VIEWPORT halfViewport{0,0,static_cast<float>((m_Width+fogScale-1)/fogScale),static_cast<float>((m_Height+fogScale-1)/fogScale),0,1};
                const D3D12_RECT halfScissor{0,0,static_cast<LONG>((m_Width+fogScale-1)/fogScale),static_cast<LONG>((m_Height+fogScale-1)/fogScale)};
                transition(m_HalfFogTexture.Get(),D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_RENDER_TARGET);
                auto halfRtv = m_HalfFogRtv->GetCPUDescriptorHandleForHeapStart();
                list->OMSetRenderTargets(1,&halfRtv,FALSE,nullptr);
                list->RSSetViewports(1,&halfViewport);
                list->RSSetScissorRects(1,&halfScissor);
                list->SetPipelineState(m_FogHalfState.Get());
                list->DrawInstanced(3,1,0,0);
                list->OMSetRenderTargets(0,nullptr,FALSE,nullptr);
                transition(m_HalfFogTexture.Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
                auto halfHandle = m_ShadowSrvHeap->GetGPUDescriptorHandleForHeapStart();
                halfHandle.ptr += static_cast<UINT64>(m_SrvDescriptorSize)*(7+frameObjects.size()*MaterialDescriptors);
                list->SetGraphicsRootDescriptorTable(8,halfHandle);
                list->OMSetRenderTargets(1,&hdrRtv,FALSE,nullptr);
                list->RSSetViewports(1,&viewport);
                list->RSSetScissorRects(1,&scissor);
                list->SetPipelineState(m_FogBlending ? m_FogComposeState.Get() : m_FogComposeReferenceState.Get());
            }
            else list->SetPipelineState(m_FogBlending ? m_FogState.Get() : m_FogReferenceState.Get());
            list->DrawInstanced(3,1,0,0);
        }
        // Falling rain / snow over the lit scene (premultiplied, behind scene depth), before TAA and post.
        if ((m_Weather.rain > 0 || m_Weather.snow > 0) && !m_CascadeDebug && !m_MotionDebug && !m_ProbeCapture)
        {
            list->OMSetRenderTargets(0,nullptr,FALSE,nullptr);
            copySceneDepth();
            list->OMSetRenderTargets(1,&hdrRtv,FALSE,nullptr);
            auto depthTable = m_ShadowSrvHeap->GetGPUDescriptorHandleForHeapStart();
            depthTable.ptr += static_cast<UINT64>(m_SrvDescriptorSize)*4;
            list->SetGraphicsRootDescriptorTable(5,depthTable);
            list->SetPipelineState(m_PrecipitationState.Get());
            list->DrawInstanced(3,1,0,0);
        }        list->OMSetRenderTargets(0, nullptr, FALSE, nullptr);
        if (m_ProbeCapture)
        {
            transition(m_HdrColor.Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_SOURCE);
            transition(backBuffer,D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_DEST);
            list->CopyResource(backBuffer,m_HdrColor.Get());
            transition(backBuffer,D3D12_RESOURCE_STATE_COPY_DEST,D3D12_RESOURCE_STATE_RENDER_TARGET);
            transition(m_HdrColor.Get(),D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
            return;
        }
        transition(m_HdrColor.Get(), D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        // Volumetric fluids (NVIDIA Flow) composite into the lit HDR scene before TAA, bloom and
        // tone mapping; the post pass below rebinds heaps, root signature and PSO.
        if(m_FluidPass&&!m_CascadeDebug&&!m_MotionDebug)
        {
            copySceneDepth();
            FluidPassTarget target;target.color=m_HdrColor.Get();target.colorState=D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
            target.depth=m_SceneDepth.Get();target.depthState=D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
            target.width=target.depthWidth=m_Width;target.height=target.depthHeight=m_Height;
            m_FluidPass(list,target);
        }
        list->OMSetRenderTargets(1, &rtv, FALSE, nullptr);
        list->SetGraphicsRootSignature(m_PostRootSignature.Get());
        list->SetPipelineState(m_PostState.Get());
        ID3D12DescriptorHeap* postHeaps[] = {m_PostSrvHeap.Get()};
        list->SetDescriptorHeaps(1, postHeaps);
        auto hdrHandle = m_PostSrvHeap->GetGPUDescriptorHandleForHeapStart();
        auto motionHandle = m_PostSrvHeap->GetGPUDescriptorHandleForHeapStart();
        motionHandle.ptr += static_cast<UINT64>(m_SrvDescriptorSize) * 3;
        list->SetGraphicsRootDescriptorTable(3, motionHandle);
        mark(8);
        if (m_TaaEnabled)
        {
            auto previousHandle = motionHandle;
            previousHandle.ptr += static_cast<UINT64>(m_SrvDescriptorSize) * (1 + (1 - m_TaaWrite));
            auto taaRtv = m_TaaRtvHeap->GetCPUDescriptorHandleForHeapStart();
            taaRtv.ptr += static_cast<SIZE_T>(1 + m_TaaWrite) * m_Device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
            transition(m_TaaHistory[m_TaaWrite].Get(), D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_RENDER_TARGET);
            list->OMSetRenderTargets(1, &taaRtv, FALSE, nullptr);
            list->SetPipelineState(m_TaaState.Get());
            list->SetGraphicsRootDescriptorTable(0, hdrHandle);
            list->SetGraphicsRootDescriptorTable(4, previousHandle);
            // TAA history lives on the unjittered output grid. Motion vectors
            // still connect the current and previous jittered raster grids.
            const float taaConstants[7] = {m_TaaHistoryValid ? 1.0f : 0.0f, 0,
                m_PreviousJitterUv.x, m_PreviousJitterUv.y, jitterUv.x, jitterUv.y, 0};
            list->SetGraphicsRoot32BitConstants(1, 7, taaConstants, 0);
            list->DrawInstanced(3, 1, 0, 0);
            list->OMSetRenderTargets(0, nullptr, FALSE, nullptr);
            transition(m_TaaHistory[m_TaaWrite].Get(), D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
            hdrHandle = motionHandle;
            hdrHandle.ptr += static_cast<UINT64>(m_SrvDescriptorSize) * (1 + m_TaaWrite);
        }
        mark(9);
        if (m_AutoExposure)
        {
            const D3D12_VIEWPORT meterViewport{0, 0, 64, 64, 0, 1};
            const D3D12_RECT meterScissor{0, 0, 64, 64};
            list->RSSetViewports(1, &meterViewport);
            list->RSSetScissorRects(1, &meterScissor);
            transition(m_Meter.Get(), D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_RENDER_TARGET);
            const auto meterRtv = m_MeterRtv->GetCPUDescriptorHandleForHeapStart();
            list->OMSetRenderTargets(1, &meterRtv, FALSE, nullptr);
            list->SetPipelineState(m_MeterState.Get());
            list->SetGraphicsRootDescriptorTable(0, hdrHandle);
            list->DrawInstanced(3, 1, 0, 0);
            list->OMSetRenderTargets(0, nullptr, FALSE, nullptr);
            transition(m_Meter.Get(), D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_COPY_SOURCE);
            D3D12_TEXTURE_COPY_LOCATION source{};
            source.pResource = m_Meter.Get();
            source.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
            D3D12_TEXTURE_COPY_LOCATION destination{};
            destination.pResource = m_MeterReadback.Get();
            destination.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
            destination.PlacedFootprint = m_MeterFootprint;
            list->CopyTextureRegion(&destination, 0, 0, 0, &source, nullptr);
            m_MeterPending = true;
            m_MeterDeltaTime = m_ExposureDeltaTime;
        }
        mark(10);
        auto bloomHandle = m_PostSrvHeap->GetGPUDescriptorHandleForHeapStart();
        bloomHandle.ptr += m_SrvDescriptorSize;
        struct PostConstants { float exposure, strength, threshold, knee, stepX, stepY, motionDebug, filmic; XMFLOAT4 grade; XMFLOAT4 filters; XMFLOAT4 extra; };
        PostConstants post{std::exp2(m_ExposureEV+m_ExposureCompensation), m_BloomEnabled ? m_BloomStrength : 0.0f, 1.0f, 0.5f, 0, 0, m_MotionDebug ? 1.0f : 0.0f,m_FilmicToneMapping?1.f:0.f,m_ColorGrade,m_Filters,{float(m_PostFrame++%4096),0,0,0}};
        if (post.strength > 0)
        {
            const D3D12_VIEWPORT bloomViewport{0,0,static_cast<float>(m_BloomWidth),static_cast<float>(m_BloomHeight),0,1};
            const D3D12_RECT bloomScissor{0,0,static_cast<LONG>(m_BloomWidth),static_cast<LONG>(m_BloomHeight)};
            list->RSSetViewports(1, &bloomViewport);
            list->RSSetScissorRects(1, &bloomScissor);
            const auto pass = [&](UINT destination, D3D12_GPU_DESCRIPTOR_HANDLE source, ID3D12PipelineState* state)
            {
                auto target = m_BloomRtvHeap->GetCPUDescriptorHandleForHeapStart();
                target.ptr += static_cast<SIZE_T>(destination) * m_Device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
                transition(m_Bloom[destination].Get(), D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_RENDER_TARGET);
                list->OMSetRenderTargets(1, &target, FALSE, nullptr);
                list->SetPipelineState(state);
                list->SetGraphicsRootDescriptorTable(0, source);
                list->SetGraphicsRoot32BitConstants(1, 7, &post, 0);
                list->DrawInstanced(3, 1, 0, 0);
                list->OMSetRenderTargets(0, nullptr, FALSE, nullptr);
                transition(m_Bloom[destination].Get(), D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
            };
            pass(0, hdrHandle, m_BloomExtractState.Get());
            post.stepX = 2.0f / m_BloomWidth;
            pass(1, bloomHandle, m_BloomBlurState.Get());
            auto horizontalHandle = bloomHandle;
            horizontalHandle.ptr += m_SrvDescriptorSize;
            post.stepX = 0; post.stepY = 2.0f / m_BloomHeight;
            pass(0, horizontalHandle, m_BloomBlurState.Get());
        }
        mark(11);
        list->RSSetViewports(1, &viewport);
        list->RSSetScissorRects(1, &scissor);
        list->OMSetRenderTargets(1, &rtv, FALSE, nullptr);
        list->SetPipelineState(m_PostState.Get());
        list->SetGraphicsRootDescriptorTable(0, hdrHandle);
        list->SetGraphicsRootDescriptorTable(2, bloomHandle);
        list->SetGraphicsRoot32BitConstants(1, 20, &post, 0);
        list->DrawInstanced(3, 1, 0, 0);
        if (m_SsaoDebug)
        {
            ID3D12DescriptorHeap* aoHeaps[] = {m_ShadowSrvHeap.Get()};
            list->SetDescriptorHeaps(1,aoHeaps);
            list->SetGraphicsRootSignature(m_RootSignature.Get());{auto bakedHandle=m_ShadowSrvHeap->GetGPUDescriptorHandleForHeapStart();bakedHandle.ptr+=static_cast<UINT64>(m_SrvDescriptorSize)*m_BakedDescriptor;list->SetGraphicsRootDescriptorTable(10,bakedHandle);bakedHandle.ptr+=static_cast<UINT64>(m_SrvDescriptorSize)*3;list->SetGraphicsRootDescriptorTable(11,bakedHandle);list->SetGraphicsRootConstantBufferView(12,m_DecalConstants[m_ActiveFrame]->GetGPUVirtualAddress());}
            list->SetGraphicsRootDescriptorTable(9,aoHandle);
            list->SetPipelineState(m_AoDebugState.Get());
            list->DrawInstanced(3,1,0,0);
        }
        mark(12);
        cpuMark(4);
        if (gpuTiming)
        {
            list->ResolveQueryData(m_TimestampHeap.Get(),D3D12_QUERY_TYPE_TIMESTAMP,0,13,m_TimestampReadback.Get(),0);
            m_ProfilePending = true;
        }
        m_PreviousWorlds.resize(frameObjects.size());
        m_PreviousMorphs=m_CurrentMorphs;m_PreviousMeshes.resize(frameObjects.size());m_PreviousBones.resize(frameObjects.size());
        for (size_t i = 0; i < frameObjects.size(); ++i)
        {
            m_PreviousWorlds[i] = frameWorlds[i];
            m_PreviousMeshes[i] = frameObjects[i].mesh.get();if(frameObjects[i].skeleton)m_PreviousBones[i]=frameObjects[i].skeleton->matrices;
        }
        m_PreviousViewProjection = viewProjection;
        m_PreviousJitterUv = jitterUv;
        m_PreviousUnjittered = unjitteredViewProjection;
        m_PreviousCamera = cameraPosition;
        m_PreviousScene = &scene;
        m_PreviousWindTime = m_WindTime;
        m_MotionHistoryValid = m_TaaEnabled || m_MotionDebug;
        m_TaaHistoryValid = m_TaaEnabled;
        if (m_TaaEnabled) { ++m_TaaFrame; m_TaaWrite = 1 - m_TaaWrite; }
        cpuMark(5);
    }
}


