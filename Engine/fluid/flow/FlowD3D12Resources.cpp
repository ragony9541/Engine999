// Engine999 D3D12 backend for NVIDIA Flow: formats, buffers, textures and samplers.
// Resource pooling, transients and acquires follow Flow's Vulkan backend
// (SPDX-FileCopyrightText: Copyright (c) 2014-2025 NVIDIA CORPORATION & AFFILIATES, BSD-3-Clause).
#include "FlowD3D12.h"
#include <cstring>

namespace NvFlowD3D12
{

/// ********************************* Formats ***************************************

FormatInfo format_info(NvFlowFormat format)
{
    switch (format)
    {
    case eNvFlowFormat_r32g32b32a32_float: return { DXGI_FORMAT_R32G32B32A32_FLOAT, DXGI_FORMAT_R32G32B32A32_TYPELESS, 16u };
    case eNvFlowFormat_r32g32b32a32_uint: return { DXGI_FORMAT_R32G32B32A32_UINT, DXGI_FORMAT_R32G32B32A32_TYPELESS, 16u };
    case eNvFlowFormat_r32g32b32a32_sint: return { DXGI_FORMAT_R32G32B32A32_SINT, DXGI_FORMAT_R32G32B32A32_TYPELESS, 16u };
    case eNvFlowFormat_r32g32b32_float: return { DXGI_FORMAT_R32G32B32_FLOAT, DXGI_FORMAT_R32G32B32_TYPELESS, 12u };
    case eNvFlowFormat_r32g32b32_uint: return { DXGI_FORMAT_R32G32B32_UINT, DXGI_FORMAT_R32G32B32_TYPELESS, 12u };
    case eNvFlowFormat_r32g32b32_sint: return { DXGI_FORMAT_R32G32B32_SINT, DXGI_FORMAT_R32G32B32_TYPELESS, 12u };
    case eNvFlowFormat_r16g16b16a16_float: return { DXGI_FORMAT_R16G16B16A16_FLOAT, DXGI_FORMAT_R16G16B16A16_TYPELESS, 8u };
    case eNvFlowFormat_r16g16b16a16_unorm: return { DXGI_FORMAT_R16G16B16A16_UNORM, DXGI_FORMAT_R16G16B16A16_TYPELESS, 8u };
    case eNvFlowFormat_r16g16b16a16_uint: return { DXGI_FORMAT_R16G16B16A16_UINT, DXGI_FORMAT_R16G16B16A16_TYPELESS, 8u };
    case eNvFlowFormat_r16g16b16a16_snorm: return { DXGI_FORMAT_R16G16B16A16_SNORM, DXGI_FORMAT_R16G16B16A16_TYPELESS, 8u };
    case eNvFlowFormat_r16g16b16a16_sint: return { DXGI_FORMAT_R16G16B16A16_SINT, DXGI_FORMAT_R16G16B16A16_TYPELESS, 8u };
    case eNvFlowFormat_r32g32_float: return { DXGI_FORMAT_R32G32_FLOAT, DXGI_FORMAT_R32G32_TYPELESS, 8u };
    case eNvFlowFormat_r32g32_uint: return { DXGI_FORMAT_R32G32_UINT, DXGI_FORMAT_R32G32_TYPELESS, 8u };
    case eNvFlowFormat_r32g32_sint: return { DXGI_FORMAT_R32G32_SINT, DXGI_FORMAT_R32G32_TYPELESS, 8u };
    case eNvFlowFormat_r10g10b10a2_unorm: return { DXGI_FORMAT_R10G10B10A2_UNORM, DXGI_FORMAT_R10G10B10A2_TYPELESS, 4u };
    case eNvFlowFormat_r10g10b10a2_uint: return { DXGI_FORMAT_R10G10B10A2_UINT, DXGI_FORMAT_R10G10B10A2_TYPELESS, 4u };
    case eNvFlowFormat_r11g11b10_float: return { DXGI_FORMAT_R11G11B10_FLOAT, DXGI_FORMAT_R11G11B10_FLOAT, 4u };
    case eNvFlowFormat_r8g8b8a8_unorm: return { DXGI_FORMAT_R8G8B8A8_UNORM, DXGI_FORMAT_R8G8B8A8_TYPELESS, 4u };
    case eNvFlowFormat_r8g8b8a8_unorm_srgb: return { DXGI_FORMAT_R8G8B8A8_UNORM_SRGB, DXGI_FORMAT_R8G8B8A8_TYPELESS, 4u };
    case eNvFlowFormat_r8g8b8a8_uint: return { DXGI_FORMAT_R8G8B8A8_UINT, DXGI_FORMAT_R8G8B8A8_TYPELESS, 4u };
    case eNvFlowFormat_r8g8b8a8_snorm: return { DXGI_FORMAT_R8G8B8A8_SNORM, DXGI_FORMAT_R8G8B8A8_TYPELESS, 4u };
    case eNvFlowFormat_r8g8b8a8_sint: return { DXGI_FORMAT_R8G8B8A8_SINT, DXGI_FORMAT_R8G8B8A8_TYPELESS, 4u };
    case eNvFlowFormat_r16g16_float: return { DXGI_FORMAT_R16G16_FLOAT, DXGI_FORMAT_R16G16_TYPELESS, 4u };
    case eNvFlowFormat_r16g16_unorm: return { DXGI_FORMAT_R16G16_UNORM, DXGI_FORMAT_R16G16_TYPELESS, 4u };
    case eNvFlowFormat_r16g16_uint: return { DXGI_FORMAT_R16G16_UINT, DXGI_FORMAT_R16G16_TYPELESS, 4u };
    case eNvFlowFormat_r16g16_snorm: return { DXGI_FORMAT_R16G16_SNORM, DXGI_FORMAT_R16G16_TYPELESS, 4u };
    case eNvFlowFormat_r16g16_sint: return { DXGI_FORMAT_R16G16_SINT, DXGI_FORMAT_R16G16_TYPELESS, 4u };
    case eNvFlowFormat_r32_float: return { DXGI_FORMAT_R32_FLOAT, DXGI_FORMAT_R32_TYPELESS, 4u };
    case eNvFlowFormat_r32_uint: return { DXGI_FORMAT_R32_UINT, DXGI_FORMAT_R32_TYPELESS, 4u };
    case eNvFlowFormat_r32_sint: return { DXGI_FORMAT_R32_SINT, DXGI_FORMAT_R32_TYPELESS, 4u };
    case eNvFlowFormat_r8g8_unorm: return { DXGI_FORMAT_R8G8_UNORM, DXGI_FORMAT_R8G8_TYPELESS, 2u };
    case eNvFlowFormat_r8g8_uint: return { DXGI_FORMAT_R8G8_UINT, DXGI_FORMAT_R8G8_TYPELESS, 2u };
    case eNvFlowFormat_r8g8_snorm: return { DXGI_FORMAT_R8G8_SNORM, DXGI_FORMAT_R8G8_TYPELESS, 2u };
    case eNvFlowFormat_r8g8_sint: return { DXGI_FORMAT_R8G8_SINT, DXGI_FORMAT_R8G8_TYPELESS, 2u };
    case eNvFlowFormat_r16_float: return { DXGI_FORMAT_R16_FLOAT, DXGI_FORMAT_R16_TYPELESS, 2u };
    case eNvFlowFormat_r16_unorm: return { DXGI_FORMAT_R16_UNORM, DXGI_FORMAT_R16_TYPELESS, 2u };
    case eNvFlowFormat_r16_uint: return { DXGI_FORMAT_R16_UINT, DXGI_FORMAT_R16_TYPELESS, 2u };
    case eNvFlowFormat_r16_snorm: return { DXGI_FORMAT_R16_SNORM, DXGI_FORMAT_R16_TYPELESS, 2u };
    case eNvFlowFormat_r16_sint: return { DXGI_FORMAT_R16_SINT, DXGI_FORMAT_R16_TYPELESS, 2u };
    case eNvFlowFormat_r8_unorm: return { DXGI_FORMAT_R8_UNORM, DXGI_FORMAT_R8_TYPELESS, 1u };
    case eNvFlowFormat_r8_uint: return { DXGI_FORMAT_R8_UINT, DXGI_FORMAT_R8_TYPELESS, 1u };
    case eNvFlowFormat_r8_snorm: return { DXGI_FORMAT_R8_SNORM, DXGI_FORMAT_R8_TYPELESS, 1u };
    case eNvFlowFormat_r8_sint: return { DXGI_FORMAT_R8_SINT, DXGI_FORMAT_R8_TYPELESS, 1u };
    case eNvFlowFormat_b8g8r8a8_unorm: return { DXGI_FORMAT_B8G8R8A8_UNORM, DXGI_FORMAT_B8G8R8A8_TYPELESS, 4u };
    case eNvFlowFormat_b8g8r8a8_unorm_srgb: return { DXGI_FORMAT_B8G8R8A8_UNORM_SRGB, DXGI_FORMAT_B8G8R8A8_TYPELESS, 4u };
    default: return { DXGI_FORMAT_UNKNOWN, DXGI_FORMAT_UNKNOWN, 0u };
    }
}

/// ********************************* Buffers ***************************************

static NvFlowUint64 buffer_allocationSize(const NvFlowBufferDesc* desc)
{
    // Constant buffer views need 256-byte multiples; never create an empty resource.
    const NvFlowUint64 size = desc->sizeInBytes > 4u ? desc->sizeInBytes : 4u;
    return (size + 255u) & ~NvFlowUint64(255u);
}

static Buffer* buffer_create(Context* context, NvFlowMemoryType memoryType, const NvFlowBufferDesc* desc, const NvFlowInteropHandle* interopHandle)
{
    Device* device = context->deviceQueue->device;
    auto ptr = new Buffer();
    ptr->desc = *desc;
    ptr->memoryType = memoryType;

    D3D12_RESOURCE_DESC resourceDesc = {};
    resourceDesc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    resourceDesc.Width = buffer_allocationSize(desc);
    resourceDesc.Height = 1u;
    resourceDesc.DepthOrArraySize = 1u;
    resourceDesc.MipLevels = 1u;
    resourceDesc.SampleDesc.Count = 1u;
    resourceDesc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;

    D3D12_HEAP_PROPERTIES heap = {};
    D3D12_HEAP_FLAGS heapFlags = D3D12_HEAP_FLAG_NONE;
    if (memoryType == eNvFlowMemoryType_upload)
    {
        heap.Type = D3D12_HEAP_TYPE_UPLOAD;
        ptr->state = D3D12_RESOURCE_STATE_GENERIC_READ;
    }
    else if (memoryType == eNvFlowMemoryType_readback)
    {
        heap.Type = D3D12_HEAP_TYPE_READBACK;
        ptr->state = D3D12_RESOURCE_STATE_COPY_DEST;
    }
    else
    {
        heap.Type = D3D12_HEAP_TYPE_DEFAULT;
        resourceDesc.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
        ptr->state = D3D12_RESOURCE_STATE_COMMON;
        if (device->desc.enableExternalUsage)
        {
            heapFlags = D3D12_HEAP_FLAG_SHARED;
        }
    }

    HRESULT hr = S_OK;
    if (interopHandle)
    {
        hr = device->device->OpenSharedHandle((HANDLE)interopHandle->value, IID_PPV_ARGS(&ptr->resource));
        ptr->external = NV_FLOW_TRUE;
    }
    else
    {
        hr = device->device->CreateCommittedResource(&heap, heapFlags, &resourceDesc, ptr->state, nullptr, IID_PPV_ARGS(&ptr->resource));
    }
    if (FAILED(hr))
    {
        context->logPrint(eNvFlowLogLevel_error, "D3D12 buffer allocation of %llu bytes failed (0x%08x)", (unsigned long long)resourceDesc.Width, (unsigned)hr);
        delete ptr;
        return nullptr;
    }
    ptr->allocationBytes = resourceDesc.Width;
    if (!ptr->external)
    {
        device_reportMemoryAllocate(device, memoryType, ptr->allocationBytes);
    }
    if (memoryType != eNvFlowMemoryType_device)
    {
        D3D12_RANGE noRead = { 0u, 0u };
        ptr->resource->Map(0u, memoryType == eNvFlowMemoryType_readback ? nullptr : &noRead, &ptr->mappedData);
    }
    return ptr;
}

void buffer_destroy(Context* context, Buffer* ptr)
{
    if (ptr->mappedData)
    {
        ptr->resource->Unmap(0u, nullptr);
        ptr->mappedData = nullptr;
    }
    if (!ptr->external && ptr->resource)
    {
        device_reportMemoryFree(context->deviceQueue->device, ptr->memoryType, ptr->allocationBytes);
    }
    delete ptr;
}

static NvFlowBool32 bufferDesc_compare(const NvFlowBufferDesc* a, const NvFlowBufferDesc* b)
{
    return a->usageFlags == b->usageFlags && a->format == b->format && a->sizeInBytes == b->sizeInBytes;
}

NvFlowBuffer* createBuffer(NvFlowContext* contextIn, NvFlowMemoryType memoryType, const NvFlowBufferDesc* desc)
{
    auto context = cast(contextIn);
    for (Buffer* ptr : context->pool_buffers)
    {
        if (ptr && ptr->refCount == 0 && !ptr->external && ptr->memoryType == memoryType && bufferDesc_compare(&ptr->desc, desc))
        {
            ptr->desc = *desc; // structure stride is not part of the match
            ptr->refCount = 1;
            ptr->lastActive = context->deviceQueue->nextFenceValue;
            return cast(ptr);
        }
    }
    auto ptr = buffer_create(context, memoryType, desc, nullptr);
    if (!ptr)
    {
        return nullptr;
    }
    ptr->refCount = 1;
    ptr->lastActive = context->deviceQueue->nextFenceValue;
    context->pool_buffers.push_back(ptr);
    return cast(ptr);
}

NvFlowBuffer* createBufferFromExternalHandle(NvFlowContext* contextIn, const NvFlowBufferDesc* desc, const NvFlowInteropHandle* interopHandle)
{
    auto context = cast(contextIn);
    auto ptr = buffer_create(context, eNvFlowMemoryType_device, desc, interopHandle);
    if (!ptr)
    {
        return nullptr;
    }
    ptr->refCount = 1;
    ptr->lastActive = context->deviceQueue->nextFenceValue;
    context->pool_buffers.push_back(ptr);
    return cast(ptr);
}

void destroyBuffer(NvFlowContext* contextIn, NvFlowBuffer* buffer)
{
    auto context = cast(contextIn);
    auto ptr = cast(buffer);
    if (ptr->refCount <= 0)
    {
        context->logPrint(eNvFlowLogLevel_error, "NvFlowContext::destroyBuffer() called on inactive buffer %p", buffer);
    }
    ptr->refCount--;
    ptr->lastActive = context->deviceQueue->nextFenceValue;
}

void context_destroyBuffers(Context* context)
{
    for (Buffer*& ptr : context->pool_buffers)
    {
        buffer_destroy(context, ptr);
        ptr = nullptr;
    }
    context->pool_buffers.clear();
}

NvFlowBufferTransient* getBufferTransient(NvFlowContext* contextIn, const NvFlowBufferDesc* desc)
{
    auto ptr = cast(contextIn)->bufferTransients.allocate();
    ptr->desc = *desc;
    return cast(ptr);
}

NvFlowBufferTransient* registerBufferAsTransient(NvFlowContext* contextIn, NvFlowBuffer* buffer)
{
    auto ptr = cast(contextIn)->bufferTransients.allocate();
    ptr->desc = cast(buffer)->desc;
    ptr->buffer = cast(buffer);
    return cast(ptr);
}

NvFlowBufferTransient* aliasBufferTransient(NvFlowContext* contextIn, NvFlowBufferTransient* buffer, NvFlowFormat format, NvFlowUint structureStride)
{
    auto ptr = cast(contextIn)->bufferTransients.allocate();
    ptr->desc = cast(buffer)->desc;
    ptr->aliasBuffer = cast(buffer);
    ptr->aliasFormat = format;
    ptr->aliasStructureStride = structureStride;
    return cast(ptr);
}

NvFlowBufferAcquire* enqueueAcquireBuffer(NvFlowContext* contextIn, NvFlowBufferTransient* bufferTransient)
{
    auto ptr = cast(contextIn)->bufferAcquires.allocate();
    ptr->bufferTransient = cast(bufferTransient);
    return cast(ptr);
}

NvFlowBool32 getAcquiredBuffer(NvFlowContext* contextIn, NvFlowBufferAcquire* acquire, NvFlowBuffer** outBuffer)
{
    auto context = cast(contextIn);
    auto ptr = cast(acquire);
    if (ptr->buffer)
    {
        *outBuffer = cast(ptr->buffer);
        context->bufferAcquires.removeSwap(ptr);
        return NV_FLOW_TRUE;
    }
    return NV_FLOW_FALSE;
}

void* mapBuffer(NvFlowContext* context, NvFlowBuffer* buffer)
{
    return cast(buffer)->mappedData;
}

void unmapBuffer(NvFlowContext* context, NvFlowBuffer* buffer)
{
    // persistently mapped
}

NvFlowBufferTransient* getBufferTransientById(NvFlowContext* context, NvFlowUint64 bufferId)
{
    for (const auto& resource : cast(context)->registeredResources)
    {
        if (resource.uid == bufferId && resource.buffer)
        {
            return registerBufferAsTransient(context, resource.buffer);
        }
    }
    return nullptr;
}

void device_getBufferExternalHandle(NvFlowContext* context, NvFlowBuffer* buffer, void* dstHandle, NvFlowUint64 dstHandleSize, NvFlowUint64* pBufferSizeInBytes)
{
    auto ctx = cast(context);
    auto ptr = cast(buffer);
    HANDLE handle = nullptr;
    if (FAILED(ctx->deviceQueue->device->device->CreateSharedHandle(ptr->resource.Get(), nullptr, GENERIC_ALL, nullptr, &handle)))
    {
        ctx->logPrint(eNvFlowLogLevel_error, "D3D12 CreateSharedHandle failed (device created without enableExternalUsage?)");
        handle = nullptr;
    }
    std::memset(dstHandle, 0, size_t(dstHandleSize));
    if (dstHandleSize >= sizeof(handle))
    {
        std::memcpy(dstHandle, &handle, sizeof(handle));
    }
    if (pBufferSizeInBytes)
    {
        *pBufferSizeInBytes = ptr->allocationBytes;
    }
}

void device_closeBufferExternalHandle(NvFlowContext* context, NvFlowBuffer* buffer, const void* srcHandle, NvFlowUint64 srcHandleSize)
{
    HANDLE handle = nullptr;
    if (srcHandleSize >= sizeof(handle))
    {
        std::memcpy(&handle, srcHandle, sizeof(handle));
        if (handle)
        {
            CloseHandle(handle);
        }
    }
}

void getBufferExternalHandle(NvFlowContext* context, NvFlowBuffer* buffer, NvFlowInteropHandle* dstHandle)
{
    dstHandle->type = eNvFlowInteropHandleType_opaqueWin32;
    device_getBufferExternalHandle(context, buffer, &dstHandle->value, sizeof(dstHandle->value), &dstHandle->resourceSizeInBytes);
}

void closeBufferExternalHandle(NvFlowContext* context, NvFlowBuffer* buffer, const NvFlowInteropHandle* srcHandle)
{
    device_closeBufferExternalHandle(context, buffer, &srcHandle->value, sizeof(srcHandle->value));
}

/// ********************************* Textures ***************************************

static Texture* texture_create(Context* context, const NvFlowTextureDesc* desc)
{
    Device* device = context->deviceQueue->device;
    const FormatInfo format = format_info(desc->format);
    if (format.format == DXGI_FORMAT_UNKNOWN)
    {
        context->logPrint(eNvFlowLogLevel_error, "D3D12 texture format %d is not supported", int(desc->format));
        return nullptr;
    }
    auto ptr = new Texture();
    ptr->desc = *desc;
    if (ptr->desc.mipLevels == 0u)
    {
        ptr->desc.mipLevels = 1u;
    }

    D3D12_RESOURCE_DESC resourceDesc = {};
    resourceDesc.Dimension = desc->textureType == eNvFlowTextureType_1d ? D3D12_RESOURCE_DIMENSION_TEXTURE1D :
        desc->textureType == eNvFlowTextureType_2d ? D3D12_RESOURCE_DIMENSION_TEXTURE2D : D3D12_RESOURCE_DIMENSION_TEXTURE3D;
    resourceDesc.Width = desc->width > 0u ? desc->width : 1u;
    resourceDesc.Height = desc->textureType == eNvFlowTextureType_1d ? 1u : (desc->height > 0u ? desc->height : 1u);
    resourceDesc.DepthOrArraySize = UINT16(desc->textureType == eNvFlowTextureType_3d ? (desc->depth > 0u ? desc->depth : 1u) : 1u);
    resourceDesc.MipLevels = UINT16(ptr->desc.mipLevels);
    resourceDesc.Format = format.resource;
    resourceDesc.SampleDesc.Count = 1u;
    resourceDesc.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
    if (desc->usageFlags & eNvFlowTextureUsage_rwTexture)
    {
        resourceDesc.Flags |= D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
    }

    D3D12_HEAP_PROPERTIES heap = {};
    heap.Type = D3D12_HEAP_TYPE_DEFAULT;
    ptr->state = D3D12_RESOURCE_STATE_COMMON;
    const HRESULT hr = device->device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &resourceDesc, ptr->state, nullptr, IID_PPV_ARGS(&ptr->resource));
    if (FAILED(hr))
    {
        context->logPrint(eNvFlowLogLevel_error, "D3D12 texture allocation %ux%ux%u failed (0x%08x)", desc->width, desc->height, desc->depth, (unsigned)hr);
        delete ptr;
        return nullptr;
    }
    ptr->allocationBytes = device->device->GetResourceAllocationInfo(0u, 1u, &resourceDesc).SizeInBytes;
    device_reportMemoryAllocate(device, eNvFlowMemoryType_device, ptr->allocationBytes);
    return ptr;
}

void texture_destroy(Context* context, Texture* ptr)
{
    if (!ptr->external && ptr->resource)
    {
        device_reportMemoryFree(context->deviceQueue->device, eNvFlowMemoryType_device, ptr->allocationBytes);
    }
    delete ptr;
}

static NvFlowBool32 textureDesc_compare(const NvFlowTextureDesc* a, const NvFlowTextureDesc* b)
{
    return a->textureType == b->textureType && a->usageFlags == b->usageFlags && a->format == b->format &&
        a->width == b->width && a->height == b->height && a->depth == b->depth &&
        (a->mipLevels > 0u ? a->mipLevels : 1u) == (b->mipLevels > 0u ? b->mipLevels : 1u);
}

NvFlowTexture* createTexture(NvFlowContext* contextIn, const NvFlowTextureDesc* desc)
{
    auto context = cast(contextIn);
    for (Texture* ptr : context->pool_textures)
    {
        if (ptr && ptr->refCount == 0 && !ptr->external && textureDesc_compare(&ptr->desc, desc))
        {
            ptr->refCount = 1;
            ptr->lastActive = context->deviceQueue->nextFenceValue;
            return cast(ptr);
        }
    }
    auto ptr = texture_create(context, desc);
    if (!ptr)
    {
        return nullptr;
    }
    ptr->refCount = 1;
    ptr->lastActive = context->deviceQueue->nextFenceValue;
    context->pool_textures.push_back(ptr);
    return cast(ptr);
}

NvFlowTexture* createTextureExternal(NvFlowContext* contextIn, const NvFlowTextureDesc* desc, ID3D12Resource* resource, D3D12_RESOURCE_STATES state)
{
    auto context = cast(contextIn);
    auto ptr = new Texture();
    ptr->desc = *desc;
    ptr->resource = resource;
    ptr->state = state;
    ptr->restoreState = state;
    ptr->external = NV_FLOW_TRUE;
    ptr->refCount = 1;
    ptr->lastActive = context->deviceQueue->nextFenceValue;
    context->pool_textures.push_back(ptr);
    return cast(ptr);
}

void destroyTexture(NvFlowContext* contextIn, NvFlowTexture* texture)
{
    auto context = cast(contextIn);
    auto ptr = cast(texture);
    if (ptr->refCount <= 0)
    {
        context->logPrint(eNvFlowLogLevel_error, "NvFlowContext::destroyTexture() called on inactive texture %p", texture);
    }
    ptr->refCount--;
    ptr->lastActive = context->deviceQueue->nextFenceValue;
}

void context_destroyTextures(Context* context)
{
    for (Texture*& ptr : context->pool_textures)
    {
        texture_destroy(context, ptr);
        ptr = nullptr;
    }
    context->pool_textures.clear();
}

NvFlowTextureTransient* getTextureTransient(NvFlowContext* contextIn, const NvFlowTextureDesc* desc)
{
    auto ptr = cast(contextIn)->textureTransients.allocate();
    ptr->desc = *desc;
    return cast(ptr);
}

NvFlowTextureTransient* registerTextureAsTransient(NvFlowContext* contextIn, NvFlowTexture* texture)
{
    auto ptr = cast(contextIn)->textureTransients.allocate();
    ptr->desc = cast(texture)->desc;
    ptr->texture = cast(texture);
    return cast(ptr);
}

NvFlowTextureTransient* aliasTextureTransient(NvFlowContext* contextIn, NvFlowTextureTransient* texture, NvFlowFormat format)
{
    auto ptr = cast(contextIn)->textureTransients.allocate();
    ptr->desc = cast(texture)->desc;
    ptr->aliasTexture = cast(texture);
    ptr->aliasFormat = format;
    return cast(ptr);
}

NvFlowTextureAcquire* enqueueAcquireTexture(NvFlowContext* contextIn, NvFlowTextureTransient* textureTransient)
{
    auto ptr = cast(contextIn)->textureAcquires.allocate();
    ptr->textureTransient = cast(textureTransient);
    return cast(ptr);
}

NvFlowBool32 getAcquiredTexture(NvFlowContext* contextIn, NvFlowTextureAcquire* acquire, NvFlowTexture** outTexture)
{
    auto context = cast(contextIn);
    auto ptr = cast(acquire);
    if (ptr->texture)
    {
        *outTexture = cast(ptr->texture);
        context->textureAcquires.removeSwap(ptr);
        return NV_FLOW_TRUE;
    }
    return NV_FLOW_FALSE;
}

NvFlowTextureTransient* getTextureTransientById(NvFlowContext* context, NvFlowUint64 textureId)
{
    for (const auto& resource : cast(context)->registeredResources)
    {
        if (resource.uid == textureId && resource.texture)
        {
            return registerTextureAsTransient(context, resource.texture);
        }
    }
    return nullptr;
}

/// ********************************* Samplers ***************************************

static D3D12_TEXTURE_ADDRESS_MODE sampler_address(NvFlowSamplerAddressMode mode)
{
    switch (mode)
    {
    case eNvFlowSamplerAddressMode_wrap: return D3D12_TEXTURE_ADDRESS_MODE_WRAP;
    case eNvFlowSamplerAddressMode_clamp: return D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    case eNvFlowSamplerAddressMode_mirror: return D3D12_TEXTURE_ADDRESS_MODE_MIRROR;
    default: return D3D12_TEXTURE_ADDRESS_MODE_BORDER;
    }
}

NvFlowSampler* createSampler(NvFlowContext* contextIn, const NvFlowSamplerDesc* desc)
{
    auto context = cast(contextIn);
    DeviceQueue* queue = context->deviceQueue;
    Sampler* ptr = nullptr;
    for (auto& sampler : context->pool_samplers)
    {
        if (!sampler->isActive && sampler->lastActive <= queue->lastFenceCompleted)
        {
            ptr = sampler.get();
            break;
        }
    }
    if (!ptr)
    {
        if (context->pool_samplers.size() >= kMaxSamplers)
        {
            context->logPrint(eNvFlowLogLevel_error, "D3D12 Flow backend: more than %u samplers", kMaxSamplers);
            return getDefaultSampler(contextIn);
        }
        context->pool_samplers.emplace_back(new Sampler());
        ptr = context->pool_samplers.back().get();
        ptr->slot = NvFlowUint(context->pool_samplers.size() - 1u);
    }

    D3D12_SAMPLER_DESC samplerDesc = {};
    samplerDesc.Filter = desc->filterMode == eNvFlowSamplerFilterMode_linear ? D3D12_FILTER_MIN_MAG_MIP_LINEAR : D3D12_FILTER_MIN_MAG_MIP_POINT;
    samplerDesc.AddressU = sampler_address(desc->addressModeU);
    samplerDesc.AddressV = sampler_address(desc->addressModeV);
    samplerDesc.AddressW = sampler_address(desc->addressModeW);
    samplerDesc.MaxAnisotropy = 1u;
    samplerDesc.ComparisonFunc = D3D12_COMPARISON_FUNC_NEVER;
    samplerDesc.MaxLOD = D3D12_FLOAT32_MAX;
    D3D12_CPU_DESCRIPTOR_HANDLE handle = queue->samplerHeap->GetCPUDescriptorHandleForHeapStart();
    handle.ptr += SIZE_T(ptr->slot) * queue->samplerDescriptorSize;
    queue->d3dDevice->CreateSampler(&samplerDesc, handle);

    ptr->isActive = NV_FLOW_TRUE;
    ptr->lastActive = queue->nextFenceValue;
    return cast(ptr);
}

NvFlowSampler* getDefaultSampler(NvFlowContext* contextIn)
{
    return cast(cast(contextIn)->pool_samplers[0u].get());
}

void destroySampler(NvFlowContext* contextIn, NvFlowSampler* sampler)
{
    auto context = cast(contextIn);
    auto ptr = cast(sampler);
    ptr->isActive = NV_FLOW_FALSE;
    ptr->lastActive = context->deviceQueue->nextFenceValue;
}

void context_destroySamplers(Context* context)
{
    context->pool_samplers.clear();
}

} // end namespace
