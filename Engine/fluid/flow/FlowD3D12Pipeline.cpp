// Engine999 D3D12 backend for NVIDIA Flow: compute pipelines and dispatch.
// Root signature: parameter 0 is one descriptor table holding every CBV/SRV/UAV binding in
// binding order (filled per dispatch from the frame's descriptor ring); each sampler binding
// gets its own single-descriptor table pointing at the sampler's fixed heap slot.
#include "FlowD3D12.h"

namespace NvFlowD3D12
{

static D3D12_DESCRIPTOR_RANGE_TYPE range_type(NvFlowRegisterHlsl reg)
{
    switch (reg)
    {
    case eNvFlowRegisterHlsl_b: return D3D12_DESCRIPTOR_RANGE_TYPE_CBV;
    case eNvFlowRegisterHlsl_t: return D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
    case eNvFlowRegisterHlsl_u: return D3D12_DESCRIPTOR_RANGE_TYPE_UAV;
    default: return D3D12_DESCRIPTOR_RANGE_TYPE_SAMPLER;
    }
}

NvFlowComputePipeline* createComputePipeline(NvFlowContext* contextIn, const NvFlowComputePipelineDesc* desc)
{
    auto context = cast(contextIn);
    ID3D12Device* device = context->deviceQueue->d3dDevice;
    auto ptr = new ComputePipeline();
    ptr->bindings.assign(desc->bindingDescs, desc->bindingDescs + desc->numBindingDescs);
    ptr->tableSlot.resize(desc->numBindingDescs);

    std::vector<D3D12_DESCRIPTOR_RANGE> viewRanges;
    std::vector<D3D12_DESCRIPTOR_RANGE> samplerRanges;
    for (NvFlowUint idx = 0u; idx < desc->numBindingDescs; idx++)
    {
        const NvFlowBindingDescD3D12& binding = desc->bindingDescs[idx].bindingDesc.d3d12;
        D3D12_DESCRIPTOR_RANGE range = {};
        range.RangeType = range_type(binding.registerHlsl);
        range.NumDescriptors = 1u;
        range.BaseShaderRegister = binding.registerBegin;
        range.RegisterSpace = binding.space;
        if (range.RangeType == D3D12_DESCRIPTOR_RANGE_TYPE_SAMPLER)
        {
            range.OffsetInDescriptorsFromTableStart = 0u;
            ptr->tableSlot[idx] = NvFlowUint(samplerRanges.size());
            samplerRanges.push_back(range);
        }
        else
        {
            range.OffsetInDescriptorsFromTableStart = NvFlowUint(viewRanges.size());
            ptr->tableSlot[idx] = NvFlowUint(viewRanges.size());
            viewRanges.push_back(range);
        }
    }
    ptr->viewCount = NvFlowUint(viewRanges.size());

    std::vector<D3D12_ROOT_PARAMETER> parameters;
    if (!viewRanges.empty())
    {
        D3D12_ROOT_PARAMETER parameter = {};
        parameter.ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        parameter.DescriptorTable.NumDescriptorRanges = UINT(viewRanges.size());
        parameter.DescriptorTable.pDescriptorRanges = viewRanges.data();
        parameter.ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
        parameters.push_back(parameter);
    }
    for (const auto& range : samplerRanges)
    {
        D3D12_ROOT_PARAMETER parameter = {};
        parameter.ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        parameter.DescriptorTable.NumDescriptorRanges = 1u;
        parameter.DescriptorTable.pDescriptorRanges = &range;
        parameter.ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
        parameters.push_back(parameter);
    }
    D3D12_ROOT_SIGNATURE_DESC rootDesc = {};
    rootDesc.NumParameters = UINT(parameters.size());
    rootDesc.pParameters = parameters.data();

    ComPtr<ID3DBlob> serialized;
    ComPtr<ID3DBlob> errors;
    HRESULT hr = D3D12SerializeRootSignature(&rootDesc, D3D_ROOT_SIGNATURE_VERSION_1_0, &serialized, &errors);
    if (SUCCEEDED(hr))
    {
        hr = device->CreateRootSignature(0u, serialized->GetBufferPointer(), serialized->GetBufferSize(), IID_PPV_ARGS(&ptr->rootSignature));
    }
    if (SUCCEEDED(hr))
    {
        D3D12_COMPUTE_PIPELINE_STATE_DESC psoDesc = {};
        psoDesc.pRootSignature = ptr->rootSignature.Get();
        psoDesc.CS.pShaderBytecode = desc->bytecode.data;
        psoDesc.CS.BytecodeLength = SIZE_T(desc->bytecode.sizeInBytes);
        hr = device->CreateComputePipelineState(&psoDesc, IID_PPV_ARGS(&ptr->pipeline));
    }
    if (FAILED(hr))
    {
        context->logPrint(eNvFlowLogLevel_error, "D3D12 Flow compute pipeline creation failed (0x%08x)%s%s", (unsigned)hr,
            errors ? ": " : "", errors ? static_cast<const char*>(errors->GetBufferPointer()) : "");
    }
    return cast(ptr);
}

void destroyComputePipeline(NvFlowContext* contextIn, NvFlowComputePipeline* pipeline)
{
    // The current or an in-flight command list may still reference the PSO: release it once
    // the frame being recorded has completed on the GPU.
    auto context = cast(contextIn);
    auto ptr = cast(pipeline);
    const NvFlowUint64 fenceValue = context->deviceQueue->nextFenceValue;
    context->deferredReleases.push_back({ fenceValue, ptr->pipeline });
    context->deferredReleases.push_back({ fenceValue, ptr->rootSignature });
    delete ptr;
}

static NvFlowUint structure_stride(const BufferTransient* transient)
{
    if (transient->aliasStructureStride)
    {
        return transient->aliasStructureStride;
    }
    return transient->desc.structureStride ? transient->desc.structureStride : 4u;
}

static void write_view(Context* context, const NvFlowDescriptorWrite& write, const NvFlowResource& resource, D3D12_CPU_DESCRIPTOR_HANDLE handle)
{
    ID3D12Device* device = context->deviceQueue->d3dDevice;
    switch (write.type)
    {
    case eNvFlowDescriptorType_constantBuffer:
    {
        Buffer* buffer = cast(resource.bufferTransient)->buffer;
        D3D12_CONSTANT_BUFFER_VIEW_DESC view = {};
        view.BufferLocation = buffer->resource->GetGPUVirtualAddress();
        view.SizeInBytes = UINT(buffer->allocationBytes < 65536u ? buffer->allocationBytes : 65536u);
        device->CreateConstantBufferView(&view, handle);
        break;
    }
    case eNvFlowDescriptorType_structuredBuffer:
    case eNvFlowDescriptorType_buffer:
    {
        const BufferTransient* transient = cast(resource.bufferTransient);
        D3D12_SHADER_RESOURCE_VIEW_DESC view = {};
        view.ViewDimension = D3D12_SRV_DIMENSION_BUFFER;
        view.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        if (write.type == eNvFlowDescriptorType_structuredBuffer)
        {
            view.Buffer.StructureByteStride = structure_stride(transient);
            view.Buffer.NumElements = UINT(transient->desc.sizeInBytes / view.Buffer.StructureByteStride);
        }
        else
        {
            const FormatInfo format = format_info(transient->aliasFormat != eNvFlowFormat_unknown ? transient->aliasFormat : transient->desc.format);
            view.Format = format.format;
            view.Buffer.NumElements = format.sizeInBytes ? UINT(transient->desc.sizeInBytes / format.sizeInBytes) : 0u;
        }
        device->CreateShaderResourceView(view.Buffer.NumElements ? transient->buffer->resource.Get() : nullptr, &view, handle);
        break;
    }
    case eNvFlowDescriptorType_rwStructuredBuffer:
    case eNvFlowDescriptorType_rwBuffer:
    {
        const BufferTransient* transient = cast(resource.bufferTransient);
        D3D12_UNORDERED_ACCESS_VIEW_DESC view = {};
        view.ViewDimension = D3D12_UAV_DIMENSION_BUFFER;
        if (write.type == eNvFlowDescriptorType_rwStructuredBuffer)
        {
            view.Buffer.StructureByteStride = structure_stride(transient);
            view.Buffer.NumElements = UINT(transient->desc.sizeInBytes / view.Buffer.StructureByteStride);
        }
        else
        {
            const FormatInfo format = format_info(transient->aliasFormat != eNvFlowFormat_unknown ? transient->aliasFormat : transient->desc.format);
            view.Format = format.format;
            view.Buffer.NumElements = format.sizeInBytes ? UINT(transient->desc.sizeInBytes / format.sizeInBytes) : 0u;
        }
        device->CreateUnorderedAccessView(view.Buffer.NumElements ? transient->buffer->resource.Get() : nullptr, nullptr, &view, handle);
        break;
    }
    case eNvFlowDescriptorType_texture:
    {
        const TextureTransient* transient = cast(resource.textureTransient);
        const Texture* texture = transient->texture;
        D3D12_SHADER_RESOURCE_VIEW_DESC view = {};
        view.Format = format_info(transient->aliasFormat != eNvFlowFormat_unknown ? transient->aliasFormat : texture->desc.format).format;
        view.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        if (texture->desc.textureType == eNvFlowTextureType_1d)
        {
            view.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE1D;
            view.Texture1D.MipLevels = texture->desc.mipLevels;
        }
        else if (texture->desc.textureType == eNvFlowTextureType_2d)
        {
            view.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
            view.Texture2D.MipLevels = texture->desc.mipLevels;
        }
        else
        {
            view.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE3D;
            view.Texture3D.MipLevels = texture->desc.mipLevels;
        }
        device->CreateShaderResourceView(texture->resource.Get(), &view, handle);
        break;
    }
    case eNvFlowDescriptorType_rwTexture:
    {
        const TextureTransient* transient = cast(resource.textureTransient);
        const Texture* texture = transient->texture;
        D3D12_UNORDERED_ACCESS_VIEW_DESC view = {};
        view.Format = format_info(transient->aliasFormat != eNvFlowFormat_unknown ? transient->aliasFormat : texture->desc.format).format;
        if (texture->desc.textureType == eNvFlowTextureType_1d)
        {
            view.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE1D;
        }
        else if (texture->desc.textureType == eNvFlowTextureType_2d)
        {
            view.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
        }
        else
        {
            view.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE3D;
            view.Texture3D.WSize = UINT(-1);
        }
        device->CreateUnorderedAccessView(texture->resource.Get(), nullptr, &view, handle);
        break;
    }
    default:
        break;
    }
}

// Index of the descriptor write that feeds pipeline binding `bindingIdx` (generated headers keep
// both in the same order; fall back to a register match).
static int find_write(const ComputePipeline* ptr, const NvFlowPassComputeParams* params, NvFlowUint bindingIdx)
{
    const NvFlowBindingDescD3D12& binding = ptr->bindings[bindingIdx].bindingDesc.d3d12;
    auto matches = [&](NvFlowUint idx) {
        const NvFlowDescriptorWriteD3D12& write = params->descriptorWrites[idx].write.d3d12;
        return write.registerHlsl == binding.registerHlsl && write.registerIndex == binding.registerBegin && write.space == binding.space;
    };
    if (bindingIdx < params->numDescriptorWrites && matches(bindingIdx))
    {
        return int(bindingIdx);
    }
    for (NvFlowUint idx = 0u; idx < params->numDescriptorWrites; idx++)
    {
        if (matches(idx))
        {
            return int(idx);
        }
    }
    return -1;
}

void computePipeline_dispatch(Context* context, const NvFlowPassComputeParams* params)
{
    ComputePipeline* ptr = cast(params->pipeline);
    DeviceQueue* queue = context->deviceQueue;
    ID3D12GraphicsCommandList* list = queue->commandList.Get();
    if (!ptr->pipeline)
    {
        return;
    }
    const NvFlowUint3 gridDim = params->gridDim;
    if (gridDim.x == 0u || gridDim.y == 0u || gridDim.z == 0u)
    {
        return;
    }
    if (gridDim.x > 65535u || gridDim.y > 65535u || gridDim.z > 65535u)
    {
        context->logPrint(eNvFlowLogLevel_warning, "Dispatch gridDim of (%d, %d, %d) exceeds maximum gridDim of 65535.", gridDim.x, gridDim.y, gridDim.z);
        return;
    }

    list->SetComputeRootSignature(ptr->rootSignature.Get());
    list->SetPipelineState(ptr->pipeline.Get());

    UINT rootIndex = 0u;
    if (ptr->viewCount > 0u)
    {
        D3D12_CPU_DESCRIPTOR_HANDLE cpu = {};
        D3D12_GPU_DESCRIPTOR_HANDLE gpu = {};
        if (!deviceQueue_allocateViews(queue, ptr->viewCount, &cpu, &gpu))
        {
            return;
        }
        for (NvFlowUint idx = 0u; idx < NvFlowUint(ptr->bindings.size()); idx++)
        {
            if (ptr->bindings[idx].bindingDesc.d3d12.registerHlsl == eNvFlowRegisterHlsl_s)
            {
                continue;
            }
            const int writeIdx = find_write(ptr, params, idx);
            if (writeIdx < 0)
            {
                context->logPrint(eNvFlowLogLevel_error, "%s: no resource for binding %u", params->debugLabel ? params->debugLabel : "Flow pass", idx);
                return;
            }
            D3D12_CPU_DESCRIPTOR_HANDLE handle = cpu;
            handle.ptr += SIZE_T(ptr->tableSlot[idx]) * queue->viewDescriptorSize;
            write_view(context, params->descriptorWrites[writeIdx], params->resources[writeIdx], handle);
        }
        list->SetComputeRootDescriptorTable(rootIndex++, gpu);
    }
    for (NvFlowUint idx = 0u; idx < NvFlowUint(ptr->bindings.size()); idx++)
    {
        if (ptr->bindings[idx].bindingDesc.d3d12.registerHlsl != eNvFlowRegisterHlsl_s)
        {
            continue;
        }
        const int writeIdx = find_write(ptr, params, idx);
        Sampler* sampler = writeIdx >= 0 && params->resources[writeIdx].sampler ? cast(params->resources[writeIdx].sampler) : cast(getDefaultSampler(cast(context)));
        D3D12_GPU_DESCRIPTOR_HANDLE gpu = queue->samplerHeap->GetGPUDescriptorHandleForHeapStart();
        gpu.ptr += UINT64(sampler->slot) * queue->samplerDescriptorSize;
        list->SetComputeRootDescriptorTable(rootIndex + ptr->tableSlot[idx], gpu);
    }
    list->Dispatch(gridDim.x, gridDim.y, gridDim.z);
}

} // end namespace
