// Engine999 D3D12 backend for NVIDIA Flow: pass recording, transient resolution, barriers,
// execution and the GPU timestamp profiler. The node/transient lifetime logic is a port of
// context_flushNodes() in Flow's Vulkan backend
// (SPDX-FileCopyrightText: Copyright (c) 2014-2025 NVIDIA CORPORATION & AFFILIATES, BSD-3-Clause).
#include "FlowD3D12.h"

namespace NvFlowD3D12
{

Context* context_create(DeviceQueue* deviceQueue)
{
    auto ptr = new Context();
    ptr->logPrint = deviceQueue->device->logPrint;
    ptr->deviceQueue = deviceQueue;

    NvFlowSamplerDesc samplerDesc = {};
    samplerDesc.addressModeU = eNvFlowSamplerAddressMode_border;
    samplerDesc.addressModeV = eNvFlowSamplerAddressMode_border;
    samplerDesc.addressModeW = eNvFlowSamplerAddressMode_border;
    samplerDesc.filterMode = eNvFlowSamplerFilterMode_point;
    createSampler(cast(ptr), &samplerDesc); // slot 0: default sampler

    ptr->profiler = new Profiler();

    NvFlowThreadPoolInterface_duplicate(&ptr->threadPoolInterface, NvFlowGetThreadPoolInterface());
    ptr->threadCount = ptr->threadPoolInterface.getDefaultThreadCount();
    ptr->threadPool = ptr->threadPoolInterface.create(ptr->threadCount, 0llu);
    return ptr;
}

void context_destroy(Context* ptr)
{
    if (ptr->threadPool)
    {
        ptr->threadPoolInterface.destroy(ptr->threadPool);
        ptr->threadPool = nullptr;
    }
    delete ptr->profiler;
    context_destroyBuffers(ptr);
    context_destroyTextures(ptr);
    context_destroySamplers(ptr);
    ptr->deferredReleases.clear();
    delete ptr;
}

void context_resetNodes(Context* context)
{
    context->nodeCount = 0u;
}

static ContextNode* context_allocateNode(Context* context, ContextNodeType type)
{
    if (context->nodeCount == context->nodes.size())
    {
        context->nodes.emplace_back();
    }
    ContextNode* node = &context->nodes[context->nodeCount++];
    node->type = type;
    node->params = ContextNodeParams{};
    node->label = "Unknown";
    node->descriptorWrites.clear();
    node->resources.clear();
    return node;
}

static void node_addCopyResources(ContextNode* node, NvFlowDescriptorType srcType, NvFlowResource src, NvFlowDescriptorType dstType, NvFlowResource dst)
{
    NvFlowDescriptorWrite write = {};
    write.type = srcType;
    node->descriptorWrites.push_back(write);
    node->resources.push_back(src);
    write.type = dstType;
    node->descriptorWrites.push_back(write);
    node->resources.push_back(dst);
}

void addPassCompute(NvFlowContext* contextIn, const NvFlowPassComputeParams* params)
{
    ContextNode* node = context_allocateNode(cast(contextIn), eContextNodeType_compute);
    node->params.compute = *params;
    node->descriptorWrites.assign(params->descriptorWrites, params->descriptorWrites + params->numDescriptorWrites);
    node->resources.assign(params->resources, params->resources + params->numDescriptorWrites);
}

void addPassCopyBuffer(NvFlowContext* contextIn, const NvFlowPassCopyBufferParams* params)
{
    ContextNode* node = context_allocateNode(cast(contextIn), eContextNodeType_copyBuffer);
    node->params.copyBuffer = *params;
    NvFlowResource src = {}, dst = {};
    src.bufferTransient = params->src;
    dst.bufferTransient = params->dst;
    node_addCopyResources(node, eNvFlowDescriptorType_bufferCopySrc, src, eNvFlowDescriptorType_bufferCopyDst, dst);
}

void addPassCopyBufferToTexture(NvFlowContext* contextIn, const NvFlowPassCopyBufferToTextureParams* params)
{
    ContextNode* node = context_allocateNode(cast(contextIn), eContextNodeType_copyBufferToTexture);
    node->params.copyBufferToTexture = *params;
    NvFlowResource src = {}, dst = {};
    src.bufferTransient = params->src;
    dst.textureTransient = params->dst;
    node_addCopyResources(node, eNvFlowDescriptorType_bufferCopySrc, src, eNvFlowDescriptorType_textureCopyDst, dst);
}

void addPassCopyTextureToBuffer(NvFlowContext* contextIn, const NvFlowPassCopyTextureToBufferParams* params)
{
    ContextNode* node = context_allocateNode(cast(contextIn), eContextNodeType_copyTextureToBuffer);
    node->params.copyTextureToBuffer = *params;
    NvFlowResource src = {}, dst = {};
    src.textureTransient = params->src;
    dst.bufferTransient = params->dst;
    node_addCopyResources(node, eNvFlowDescriptorType_textureCopySrc, src, eNvFlowDescriptorType_bufferCopyDst, dst);
}

void addPassCopyTexture(NvFlowContext* contextIn, const NvFlowPassCopyTextureParams* params)
{
    ContextNode* node = context_allocateNode(cast(contextIn), eContextNodeType_copyTexture);
    node->params.copyTexture = *params;
    NvFlowResource src = {}, dst = {};
    src.textureTransient = params->src;
    dst.textureTransient = params->dst;
    node_addCopyResources(node, eNvFlowDescriptorType_textureCopySrc, src, eNvFlowDescriptorType_textureCopyDst, dst);
}

/// ********************************* Barriers ***************************************

static D3D12_RESOURCE_STATES required_state(NvFlowDescriptorType type)
{
    switch (type)
    {
    case eNvFlowDescriptorType_constantBuffer: return D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER;
    case eNvFlowDescriptorType_structuredBuffer:
    case eNvFlowDescriptorType_buffer:
    case eNvFlowDescriptorType_texture:
    case eNvFlowDescriptorType_textureSampler: return D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
    case eNvFlowDescriptorType_rwStructuredBuffer:
    case eNvFlowDescriptorType_rwBuffer:
    case eNvFlowDescriptorType_rwTexture: return D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
    case eNvFlowDescriptorType_indirectBuffer: return D3D12_RESOURCE_STATE_INDIRECT_ARGUMENT;
    case eNvFlowDescriptorType_bufferCopySrc:
    case eNvFlowDescriptorType_textureCopySrc: return D3D12_RESOURCE_STATE_COPY_SOURCE;
    case eNvFlowDescriptorType_bufferCopyDst:
    case eNvFlowDescriptorType_textureCopyDst: return D3D12_RESOURCE_STATE_COPY_DEST;
    default: return D3D12_RESOURCE_STATE_COMMON;
    }
}

static bool is_write_state(D3D12_RESOURCE_STATES state)
{
    return (state & (D3D12_RESOURCE_STATE_UNORDERED_ACCESS | D3D12_RESOURCE_STATE_COPY_DEST)) != 0;
}

void context_requireState(Context* context, ID3D12Resource* resource, D3D12_RESOURCE_STATES& current, D3D12_RESOURCE_STATES required)
{
    D3D12_RESOURCE_BARRIER barrier = {};
    if (current == required)
    {
        if (required == D3D12_RESOURCE_STATE_UNORDERED_ACCESS)
        {
            barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
            barrier.UAV.pResource = resource;
            context->barriers.push_back(barrier);
        }
        return;
    }
    barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Transition.pResource = resource;
    barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    barrier.Transition.StateBefore = current;
    barrier.Transition.StateAfter = required;
    context->barriers.push_back(barrier);
    current = required;
}

void context_submitBarriers(Context* context)
{
    if (!context->barriers.empty())
    {
        context->deviceQueue->activeList->ResourceBarrier(UINT(context->barriers.size()), context->barriers.data());
        context->barriers.clear();
    }
}

namespace
{
struct NodeUse
{
    ID3D12Resource* resource;
    D3D12_RESOURCE_STATES* state;
    D3D12_RESOURCE_STATES required;
};
}

// Every resource of a node gets one combined state: read states merge; a write wins.
static void node_barriers(Context* context, ContextNode* node, std::vector<NodeUse>& uses)
{
    uses.clear();
    for (size_t idx = 0u; idx < node->descriptorWrites.size(); idx++)
    {
        const NvFlowResource& resource = node->resources[idx];
        ID3D12Resource* d3dResource = nullptr;
        D3D12_RESOURCE_STATES* state = nullptr;
        if (resource.bufferTransient)
        {
            Buffer* buffer = cast(resource.bufferTransient)->buffer;
            if (!buffer || buffer->memoryType != eNvFlowMemoryType_device)
            {
                continue; // upload heaps stay GENERIC_READ, readback heaps COPY_DEST
            }
            d3dResource = buffer->resource.Get();
            state = &buffer->state;
        }
        else if (resource.textureTransient)
        {
            Texture* texture = cast(resource.textureTransient)->texture;
            if (!texture)
            {
                continue;
            }
            d3dResource = texture->resource.Get();
            state = &texture->state;
        }
        else
        {
            continue;
        }
        const D3D12_RESOURCE_STATES required = required_state(node->descriptorWrites[idx].type);
        bool merged = false;
        for (auto& use : uses)
        {
            if (use.resource == d3dResource)
            {
                if (is_write_state(use.required) || is_write_state(required))
                {
                    if (use.required != required)
                    {
                        context->logPrint(eNvFlowLogLevel_warning, "%s: resource bound for read and write in one pass", node->label);
                    }
                    use.required = is_write_state(required) ? required : use.required;
                }
                else
                {
                    use.required |= required;
                }
                merged = true;
                break;
            }
        }
        if (!merged)
        {
            uses.push_back({ d3dResource, state, required });
        }
    }
    for (auto& use : uses)
    {
        context_requireState(context, use.resource, *use.state, use.required);
    }
    context_submitBarriers(context);
}

/// ********************************* Execution ***************************************

static void node_execute(Context* context, ContextNode* node)
{
    ID3D12GraphicsCommandList* list = context->deviceQueue->activeList;
    switch (node->type)
    {
    case eContextNodeType_compute:
    {
        node->params.compute.descriptorWrites = node->descriptorWrites.data();
        node->params.compute.resources = node->resources.data();
        node->label = node->params.compute.debugLabel;
        computePipeline_dispatch(context, &node->params.compute);
        break;
    }
    case eContextNodeType_copyBuffer:
    {
        const auto& params = node->params.copyBuffer;
        node->label = params.debugLabel;
        if (params.numBytes > 0u)
        {
            list->CopyBufferRegion(cast(params.dst)->buffer->resource.Get(), params.dstOffset, cast(params.src)->buffer->resource.Get(), params.srcOffset, params.numBytes);
        }
        break;
    }
    case eContextNodeType_copyBufferToTexture:
    case eContextNodeType_copyTextureToBuffer:
    {
        const bool toTexture = node->type == eContextNodeType_copyBufferToTexture;
        const auto& params = node->params.copyBufferToTexture; // same layout as copyTextureToBuffer
        node->label = params.debugLabel;
        Buffer* buffer = toTexture ? cast(params.src)->buffer : cast(node->params.copyTextureToBuffer.dst)->buffer;
        Texture* texture = toTexture ? cast(params.dst)->texture : cast(node->params.copyTextureToBuffer.src)->texture;
        if (params.bufferRowPitch % D3D12_TEXTURE_DATA_PITCH_ALIGNMENT != 0u || params.bufferOffset % D3D12_TEXTURE_DATA_PLACEMENT_ALIGNMENT != 0u)
        {
            context->logPrint(eNvFlowLogLevel_error, "%s: D3D12 needs %u-byte row pitch and %u-byte offset for buffer/texture copies",
                node->label ? node->label : "copy", D3D12_TEXTURE_DATA_PITCH_ALIGNMENT, D3D12_TEXTURE_DATA_PLACEMENT_ALIGNMENT);
            break;
        }
        D3D12_TEXTURE_COPY_LOCATION bufferLocation = {};
        bufferLocation.pResource = buffer->resource.Get();
        bufferLocation.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
        bufferLocation.PlacedFootprint.Offset = params.bufferOffset;
        bufferLocation.PlacedFootprint.Footprint.Format = format_info(texture->desc.format).format;
        bufferLocation.PlacedFootprint.Footprint.Width = params.textureExtent.x;
        bufferLocation.PlacedFootprint.Footprint.Height = params.textureExtent.y;
        bufferLocation.PlacedFootprint.Footprint.Depth = params.textureExtent.z;
        bufferLocation.PlacedFootprint.Footprint.RowPitch = params.bufferRowPitch;
        D3D12_TEXTURE_COPY_LOCATION textureLocation = {};
        textureLocation.pResource = texture->resource.Get();
        textureLocation.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        textureLocation.SubresourceIndex = params.textureMipLevel;
        if (toTexture)
        {
            list->CopyTextureRegion(&textureLocation, params.textureOffset.x, params.textureOffset.y, params.textureOffset.z, &bufferLocation, nullptr);
        }
        else
        {
            const D3D12_BOX box = { params.textureOffset.x, params.textureOffset.y, params.textureOffset.z,
                params.textureOffset.x + params.textureExtent.x, params.textureOffset.y + params.textureExtent.y, params.textureOffset.z + params.textureExtent.z };
            list->CopyTextureRegion(&bufferLocation, 0u, 0u, 0u, &textureLocation, &box);
        }
        break;
    }
    case eContextNodeType_copyTexture:
    {
        const auto& params = node->params.copyTexture;
        node->label = params.debugLabel;
        D3D12_TEXTURE_COPY_LOCATION src = {};
        src.pResource = cast(params.src)->texture->resource.Get();
        src.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        src.SubresourceIndex = params.srcMipLevel;
        D3D12_TEXTURE_COPY_LOCATION dst = {};
        dst.pResource = cast(params.dst)->texture->resource.Get();
        dst.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        dst.SubresourceIndex = params.dstMipLevel;
        const D3D12_BOX box = { params.srcOffset.x, params.srcOffset.y, params.srcOffset.z,
            params.srcOffset.x + params.extent.x, params.srcOffset.y + params.extent.y, params.srcOffset.z + params.extent.z };
        list->CopyTextureRegion(&dst, params.dstOffset.x, params.dstOffset.y, params.dstOffset.z, &src, &box);
        break;
    }
    default:
        break;
    }
}

void context_flushNodes(Context* context)
{
    const int nodeCount = int(context->nodeCount);
    DeviceQueue* queue = context->deviceQueue;

    // Buffers decay to COMMON after every ExecuteCommandLists; host textures arrive in the
    // state they were registered with.
    for (Buffer* buffer : context->pool_buffers)
    {
        if (buffer && buffer->memoryType == eNvFlowMemoryType_device)
        {
            buffer->state = D3D12_RESOURCE_STATE_COMMON;
        }
    }
    for (Texture* texture : context->pool_textures)
    {
        if (texture && texture->external)
        {
            texture->state = texture->restoreState;
        }
    }

    // reset lifetimes; already allocated resources begin life at -1 and, if active, live the whole frame
    for (size_t idx = 0u; idx < context->bufferTransients.size; idx++)
    {
        auto transient = context->bufferTransients[idx];
        transient->nodeBegin = nodeCount;
        transient->nodeEnd = -1;
        if (transient->buffer)
        {
            transient->nodeBegin = -1;
            if (transient->buffer->refCount > 0)
            {
                transient->nodeEnd = nodeCount;
            }
        }
    }
    for (size_t idx = 0u; idx < context->textureTransients.size; idx++)
    {
        auto transient = context->textureTransients[idx];
        transient->nodeBegin = nodeCount;
        transient->nodeEnd = -1;
        if (transient->texture)
        {
            transient->nodeBegin = -1;
            if (transient->texture->refCount > 0)
            {
                transient->nodeEnd = nodeCount;
            }
        }
    }
    // compute transient lifetimes
    for (int nodeIdx = 0; nodeIdx < nodeCount; nodeIdx++)
    {
        for (const NvFlowResource& resource : context->nodes[nodeIdx].resources)
        {
            if (resource.bufferTransient)
            {
                BufferTransient* transient = cast(resource.bufferTransient);
                if (nodeIdx < transient->nodeBegin) transient->nodeBegin = nodeIdx;
                if (nodeIdx > transient->nodeEnd) transient->nodeEnd = nodeIdx;
            }
            if (resource.textureTransient)
            {
                TextureTransient* transient = cast(resource.textureTransient);
                if (nodeIdx < transient->nodeBegin) transient->nodeBegin = nodeIdx;
                if (nodeIdx > transient->nodeEnd) transient->nodeEnd = nodeIdx;
            }
        }
    }
    // extend lifetime for acquired
    for (size_t idx = 0u; idx < context->bufferAcquires.size; idx++)
    {
        if (context->bufferAcquires[idx]->bufferTransient)
        {
            context->bufferAcquires[idx]->bufferTransient->nodeEnd = nodeCount;
        }
    }
    for (size_t idx = 0u; idx < context->textureAcquires.size; idx++)
    {
        if (context->textureAcquires[idx]->textureTransient)
        {
            context->textureAcquires[idx]->textureTransient->nodeEnd = nodeCount;
        }
    }

    // scatter transients to per node arrays
    for (int nodeIdx = 0; nodeIdx < nodeCount; nodeIdx++)
    {
        ContextNode* node = &context->nodes[nodeIdx];
        node->bufferTransientsCreate.clear();
        node->textureTransientsCreate.clear();
        node->bufferTransientsDestroy.clear();
        node->textureTransientsDestroy.clear();
    }
    for (size_t idx = 0u; idx < context->bufferTransients.size; idx++)
    {
        auto transient = context->bufferTransients[idx];
        if (transient->nodeBegin >= 0 && transient->nodeBegin < nodeCount)
            context->nodes[transient->nodeBegin].bufferTransientsCreate.push_back(transient);
        if (transient->nodeEnd >= 0 && transient->nodeEnd < nodeCount)
            context->nodes[transient->nodeEnd].bufferTransientsDestroy.push_back(transient);
    }
    for (size_t idx = 0u; idx < context->textureTransients.size; idx++)
    {
        auto transient = context->textureTransients[idx];
        if (transient->nodeBegin >= 0 && transient->nodeBegin < nodeCount)
            context->nodes[transient->nodeBegin].textureTransientsCreate.push_back(transient);
        if (transient->nodeEnd >= 0 && transient->nodeEnd < nodeCount)
            context->nodes[transient->nodeEnd].textureTransientsDestroy.push_back(transient);
    }

    // for node -1, revive already allocated resources if referenced in a different node
    for (size_t idx = 0u; idx < context->bufferTransients.size; idx++)
    {
        auto transient = context->bufferTransients[idx];
        if (transient->buffer && transient->buffer->refCount == 0 && transient->nodeEnd != -1)
        {
            transient->buffer->refCount = 1;
            transient->buffer->lastActive = queue->nextFenceValue;
        }
    }
    for (size_t idx = 0u; idx < context->textureTransients.size; idx++)
    {
        auto transient = context->textureTransients[idx];
        if (transient->texture && transient->texture->refCount == 0 && transient->nodeEnd != -1)
        {
            transient->texture->refCount = 1;
            transient->texture->lastActive = queue->nextFenceValue;
        }
    }
    // resolve transient resources (memory freed at a node's end can be reused by later nodes)
    for (int nodeIdx = 0; nodeIdx < nodeCount; nodeIdx++)
    {
        ContextNode* node = &context->nodes[nodeIdx];
        for (auto transient : node->bufferTransientsCreate)
        {
            if (transient->aliasBuffer)
            {
                transient->buffer = transient->aliasBuffer->buffer;
                if (transient->buffer) transient->buffer->refCount++;
            }
            else
            {
                if (transient->buffer)
                {
                    context->logPrint(eNvFlowLogLevel_error, "NvFlowContext::BufferTransient double create");
                }
                transient->buffer = cast(createBuffer(cast(context), eNvFlowMemoryType_device, &transient->desc));
            }
        }
        for (auto transient : node->textureTransientsCreate)
        {
            if (transient->aliasTexture)
            {
                transient->texture = transient->aliasTexture->texture;
                if (transient->texture) transient->texture->refCount++;
            }
            else
            {
                if (transient->texture)
                {
                    context->logPrint(eNvFlowLogLevel_error, "NvFlowContext::TextureTransient double create");
                }
                transient->texture = cast(createTexture(cast(context), &transient->desc));
            }
        }
        for (auto transient : node->bufferTransientsDestroy)
        {
            if (transient->buffer) destroyBuffer(cast(context), cast(transient->buffer));
        }
        for (auto transient : node->textureTransientsDestroy)
        {
            if (transient->texture) destroyTexture(cast(context), cast(transient->texture));
        }
    }
    // for the final node, allocate resources needed for capture
    for (size_t idx = 0u; idx < context->bufferTransients.size; idx++)
    {
        auto transient = context->bufferTransients[idx];
        if (transient->nodeBegin == nodeCount && transient->nodeEnd == nodeCount)
        {
            transient->buffer = cast(createBuffer(cast(context), eNvFlowMemoryType_device, &transient->desc));
        }
    }
    for (size_t idx = 0u; idx < context->textureTransients.size; idx++)
    {
        auto transient = context->textureTransients[idx];
        if (transient->nodeBegin == nodeCount && transient->nodeEnd == nodeCount)
        {
            transient->texture = cast(createTexture(cast(context), &transient->desc));
        }
    }

    // execute nodes
    ID3D12DescriptorHeap* heaps[2] = { queue->viewHeap.Get(), queue->samplerHeap.Get() };
    queue->activeList->SetDescriptorHeaps(2u, heaps);
    profiler_beginCapture(context, context->profiler, NvFlowUint64(nodeCount));
    std::vector<NodeUse> uses;
    for (int nodeIdx = 0; nodeIdx < nodeCount; nodeIdx++)
    {
        ContextNode* node = &context->nodes[nodeIdx];
        node_barriers(context, node, uses);
        node_execute(context, node);
        profiler_timestamp(context, context->profiler, node->label);
    }
    for (Texture* texture : context->pool_textures)
    {
        if (texture && texture->external && texture->state != texture->restoreState)
        {
            context_requireState(context, texture->resource.Get(), texture->state, texture->restoreState);
        }
    }
    context_submitBarriers(context);
    profiler_endCapture(context, context->profiler);
    profiler_processCaptures(context, context->profiler);

    // process acquires
    for (size_t idx = 0u; idx < context->bufferAcquires.size; idx++)
    {
        auto acquire = context->bufferAcquires[idx];
        if (!acquire->buffer)
        {
            acquire->buffer = acquire->bufferTransient->buffer;
            acquire->bufferTransient = nullptr;
            if (acquire->buffer) acquire->buffer->refCount++;
        }
    }
    for (size_t idx = 0u; idx < context->textureAcquires.size; idx++)
    {
        auto acquire = context->textureAcquires[idx];
        if (!acquire->texture)
        {
            acquire->texture = acquire->textureTransient->texture;
            acquire->textureTransient = nullptr;
            if (acquire->texture) acquire->texture->refCount++;
        }
    }

    // reset transient arrays
    context->bufferTransients.size = 0u;
    context->textureTransients.size = 0u;

    // clean up unused resources
    for (size_t idx = 0u; idx < context->pool_buffers.size(); idx++)
    {
        Buffer* ptr = context->pool_buffers[idx];
        if (ptr->refCount == 0 && (ptr->lastActive + context->minLifetime) <= queue->lastFenceCompleted)
        {
            buffer_destroy(context, ptr);
            context->pool_buffers[idx] = context->pool_buffers.back();
            context->pool_buffers.pop_back();
            idx--;
        }
    }
    for (size_t idx = 0u; idx < context->pool_textures.size(); idx++)
    {
        Texture* ptr = context->pool_textures[idx];
        if (ptr->refCount == 0 && (ptr->lastActive + context->minLifetime) <= queue->lastFenceCompleted)
        {
            texture_destroy(context, ptr);
            context->pool_textures[idx] = context->pool_textures.back();
            context->pool_textures.pop_back();
            idx--;
        }
    }
    size_t keep = 0u;
    for (auto& release : context->deferredReleases)
    {
        if (release.fenceValue > queue->lastFenceCompleted)
        {
            context->deferredReleases[keep++] = std::move(release);
        }
    }
    context->deferredReleases.resize(keep);
}

/// ***************************** Profiler *****************************************************

static NvFlowUint64 cpu_ticks()
{
    LARGE_INTEGER value = {};
    QueryPerformanceCounter(&value);
    return NvFlowUint64(value.QuadPart);
}

static void profilerCapture_init(Context* context, ProfilerCapture* ptr, NvFlowUint64 capacity)
{
    ID3D12Device* device = context->deviceQueue->d3dDevice;
    D3D12_QUERY_HEAP_DESC heapDesc = {};
    heapDesc.Type = D3D12_QUERY_HEAP_TYPE_TIMESTAMP;
    heapDesc.Count = UINT(capacity);
    device->CreateQueryHeap(&heapDesc, IID_PPV_ARGS(&ptr->queryHeap));

    D3D12_HEAP_PROPERTIES heap = {};
    heap.Type = D3D12_HEAP_TYPE_READBACK;
    D3D12_RESOURCE_DESC desc = {};
    desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    desc.Width = capacity * sizeof(NvFlowUint64);
    desc.Height = desc.DepthOrArraySize = desc.MipLevels = desc.SampleDesc.Count = 1u;
    desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc, D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&ptr->queryReadback));
    ptr->capacity = capacity;
    ptr->entries.reserve(size_t(capacity));
}

static void profilerCapture_timestamp(Context* context, ProfilerCapture* ptr, const char* label)
{
    if (ptr->state == 1u && ptr->entries.size() < ptr->capacity)
    {
        context->deviceQueue->activeList->EndQuery(ptr->queryHeap.Get(), D3D12_QUERY_TYPE_TIMESTAMP, UINT(ptr->entries.size()));
        ptr->entries.push_back({ label ? label : "Unknown", cpu_ticks(), 0u });
    }
}

void profiler_beginCapture(Context* context, Profiler* ptr, NvFlowUint64 numEntries)
{
    if (!ptr->reportEntries)
    {
        return;
    }
    numEntries += 2u; // implicit begin/end
    size_t captureIndex = 0u;
    for (; captureIndex < ptr->captures.size(); captureIndex++)
    {
        if (ptr->captures[captureIndex]->state == 0u)
        {
            break;
        }
    }
    if (captureIndex == ptr->captures.size())
    {
        ptr->captures.emplace_back(new ProfilerCapture());
    }
    ptr->currentCaptureIndex = captureIndex;
    ProfilerCapture* capture = ptr->captures[captureIndex].get();
    if (capture->capacity < numEntries)
    {
        NvFlowUint64 capacity = 128u;
        while (capacity < numEntries) capacity *= 2u;
        *capture = ProfilerCapture();
        profilerCapture_init(context, capture, capacity);
    }
    context->deviceQueue->queue->GetTimestampFrequency(&capture->queryFrequency);
    LARGE_INTEGER frequency = {};
    QueryPerformanceFrequency(&frequency);
    capture->cpuFreq = NvFlowUint64(frequency.QuadPart);
    capture->entries.clear();
    capture->captureID = ++ptr->currentCaptureID;
    capture->state = 1u;
    profilerCapture_timestamp(context, capture, "BeginCapture");
}

void profiler_timestamp(Context* context, Profiler* ptr, const char* label)
{
    if (ptr->reportEntries && ptr->currentCaptureIndex < ptr->captures.size())
    {
        profilerCapture_timestamp(context, ptr->captures[ptr->currentCaptureIndex].get(), label);
    }
}

void profiler_endCapture(Context* context, Profiler* ptr)
{
    if (!ptr->reportEntries || ptr->currentCaptureIndex >= ptr->captures.size())
    {
        return;
    }
    ProfilerCapture* capture = ptr->captures[ptr->currentCaptureIndex].get();
    profilerCapture_timestamp(context, capture, "EndCapture");
    if (capture->state == 1u)
    {
        context->deviceQueue->activeList->ResolveQueryData(capture->queryHeap.Get(), D3D12_QUERY_TYPE_TIMESTAMP, 0u, UINT(capture->entries.size()), capture->queryReadback.Get(), 0u);
        capture->readbackFenceValue = context->deviceQueue->nextFenceValue;
        capture->state = 2u;
    }
    ptr->currentCaptureIndex = ~size_t(0);
}

void profiler_processCaptures(Context* context, Profiler* ptr)
{
    if (!ptr->reportEntries)
    {
        return;
    }
    for (auto& captureOwner : ptr->captures)
    {
        ProfilerCapture* capture = captureOwner.get();
        if (capture->state != 2u || capture->readbackFenceValue > context->deviceQueue->lastFenceCompleted)
        {
            continue;
        }
        void* mapped = nullptr;
        const D3D12_RANGE range = { 0u, SIZE_T(capture->entries.size() * sizeof(NvFlowUint64)) };
        if (SUCCEEDED(capture->queryReadback->Map(0u, &range, &mapped)))
        {
            const NvFlowUint64* values = static_cast<const NvFlowUint64*>(mapped);
            for (size_t idx = 0u; idx < capture->entries.size(); idx++)
            {
                capture->entries[idx].gpuValue = values[idx];
            }
            const D3D12_RANGE noWrite = { 0u, 0u };
            capture->queryReadback->Unmap(0u, &noWrite);
        }
        capture->deltaEntries.resize(capture->entries.size());
        ProfilerEntry prev = capture->entries.empty() ? ProfilerEntry{} : capture->entries[0];
        for (size_t idx = 0u; idx < capture->entries.size(); idx++)
        {
            const ProfilerEntry& entry = capture->entries[idx];
            capture->deltaEntries[idx].label = entry.label;
            capture->deltaEntries[idx].cpuDeltaTime = float(double(entry.cpuValue - prev.cpuValue) / double(capture->cpuFreq));
            capture->deltaEntries[idx].gpuDeltaTime = capture->queryFrequency ? float(double(entry.gpuValue - prev.gpuValue) / double(capture->queryFrequency)) : 0.f;
            prev = entry;
        }
        ptr->reportEntries(ptr->userdata, capture->captureID, NvFlowUint(capture->deltaEntries.size()), capture->deltaEntries.data());
        capture->state = 0u;
    }
}

void enableProfiler(NvFlowContext* contextIn, void* userdata, void(NV_FLOW_ABI* reportEntries)(void* userdata, NvFlowUint64 captureID, NvFlowUint numEntries, NvFlowProfilerEntry* entries))
{
    auto context = cast(contextIn);
    context->profiler->userdata = userdata;
    context->profiler->reportEntries = reportEntries;
}

void disableProfiler(NvFlowContext* contextIn)
{
    cast(contextIn)->profiler->reportEntries = nullptr;
}

/// ***************************** Resource Register *****************************************************

static NvFlowUint64 registerResourceId(NvFlowContext* contextIn, NvFlowBuffer* buffer, NvFlowTexture* texture)
{
    auto context = cast(contextIn);
    for (const auto& resource : context->registeredResources)
    {
        if (resource.buffer == buffer && resource.texture == texture)
        {
            return resource.uid;
        }
    }
    context->registeredResourceCounter++;
    context->registeredResources.push_back({ buffer, texture, context->registeredResourceCounter });
    return context->registeredResourceCounter;
}

static void unregisterResourceId(NvFlowContext* contextIn, NvFlowUint64 resourceId)
{
    auto& resources = cast(contextIn)->registeredResources;
    size_t dst = 0u;
    for (size_t src = 0u; src < resources.size(); src++)
    {
        if (resources[src].uid != resourceId)
        {
            resources[dst++] = resources[src];
        }
    }
    resources.resize(dst);
}

NvFlowUint64 registerBufferId(NvFlowContext* context, NvFlowBuffer* buffer) { return registerResourceId(context, buffer, nullptr); }
NvFlowUint64 registerTextureId(NvFlowContext* context, NvFlowTexture* texture) { return registerResourceId(context, nullptr, texture); }
void unregisterBufferId(NvFlowContext* context, NvFlowUint64 bufferId) { unregisterResourceId(context, bufferId); }
void unregisterTextureId(NvFlowContext* context, NvFlowUint64 textureId) { unregisterResourceId(context, textureId); }
void setResourceMinLifetime(NvFlowContext* context, NvFlowUint64 minLifetime) { cast(context)->minLifetime = minLifetime; }

} // end namespace
