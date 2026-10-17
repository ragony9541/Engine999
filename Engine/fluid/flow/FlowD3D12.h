// Engine999 D3D12 device backend for NVIDIA Flow 2.x.
//
// Upstream Flow 2 ships only Vulkan and CPU backends. This backend implements the same
// NvFlowDeviceInterface / NvFlowContextInterface on D3D12 and follows the structure of
// Flow's Vulkan backend (NVIDIA, BSD-3-Clause): recorded pass nodes, transient resources
// resolved at flush time and pooled resources recycled after minLifetime frames.
// D3D12 specifics: explicit resource states (buffers decay to COMMON after every
// ExecuteCommandLists), per-dispatch descriptor tables from a ring in a shader-visible heap,
// one root descriptor table per sampler pointing at its fixed slot in the sampler heap.
#pragma once

#define NV_FLOW_SWAPCHAIN_DESC 1
#include <windows.h>
#include <d3d12.h>
#include <dxgi1_6.h>
#include <wrl/client.h>
#include <memory>
#include <vector>

#include "NvFlowExt.h"
#include "FlowD3D12Api.h"

namespace NvFlowD3D12
{
using Microsoft::WRL::ComPtr;

constexpr NvFlowUint kMaxFramesInFlight = 3u;
constexpr NvFlowUint kDescriptorsPerFrame = 65536u;
constexpr NvFlowUint kMaxSamplers = 256u;

struct DeviceManager;
struct Device;
struct DeviceSemaphore;
struct DeviceQueue;
struct Swapchain;
struct Context;
struct Buffer;
struct BufferTransient;
struct BufferAcquire;
struct Texture;
struct TextureTransient;
struct TextureAcquire;
struct Sampler;
struct ComputePipeline;

NV_FLOW_CAST_PAIR(NvFlowDeviceManager, DeviceManager)
NV_FLOW_CAST_PAIR(NvFlowDevice, Device)
NV_FLOW_CAST_PAIR(NvFlowDeviceSemaphore, DeviceSemaphore)
NV_FLOW_CAST_PAIR(NvFlowDeviceQueue, DeviceQueue)
NV_FLOW_CAST_PAIR(NvFlowSwapchain, Swapchain)
NV_FLOW_CAST_PAIR(NvFlowContext, Context)
NV_FLOW_CAST_PAIR(NvFlowBuffer, Buffer)
NV_FLOW_CAST_PAIR(NvFlowBufferTransient, BufferTransient)
NV_FLOW_CAST_PAIR(NvFlowBufferAcquire, BufferAcquire)
NV_FLOW_CAST_PAIR(NvFlowTexture, Texture)
NV_FLOW_CAST_PAIR(NvFlowTextureTransient, TextureTransient)
NV_FLOW_CAST_PAIR(NvFlowTextureAcquire, TextureAcquire)
NV_FLOW_CAST_PAIR(NvFlowSampler, Sampler)
NV_FLOW_CAST_PAIR(NvFlowComputePipeline, ComputePipeline)

// Pointer pool with stable addresses: objects past `size` stay allocated for reuse.
template<class T> struct Pool
{
    std::vector<std::unique_ptr<T>> items;
    size_t size = 0u;
    T* allocate()
    {
        if (size == items.size()) items.emplace_back(new T());
        T* ptr = items[size++].get();
        *ptr = T();
        return ptr;
    }
    void removeSwap(T* ptr)
    {
        for (size_t idx = 0u; idx < size; idx++)
        {
            if (items[idx].get() == ptr) { std::swap(items[idx], items[size - 1u]); size--; return; }
        }
    }
    T* operator[](size_t idx) const { return items[idx].get(); }
};

/// ********************************* Formats ***************************************

struct FormatInfo
{
    DXGI_FORMAT format;       // view format
    DXGI_FORMAT resource;     // resource format (typeless family when one exists)
    NvFlowUint sizeInBytes;
};
FormatInfo format_info(NvFlowFormat format);

/// ********************************* Device ***************************************

struct DeviceManager
{
    ComPtr<IDXGIFactory4> factory;
    std::vector<ComPtr<IDXGIAdapter1>> adapters;
    std::vector<NvFlowPhysicalDeviceDesc> physicalDeviceDescs;
    NvFlowBool32 enableValidation = NV_FLOW_FALSE;
};

NvFlowDeviceManager* createDeviceManager(NvFlowBool32 enableValidationOnDebugBuild, NvFlowThreadPoolInterface* threadPoolInterface, NvFlowUint threadCount);
void destroyDeviceManager(NvFlowDeviceManager* manager);
NvFlowBool32 enumerateDevices(NvFlowDeviceManager* manager, NvFlowUint deviceIndex, NvFlowPhysicalDeviceDesc* pDesc);

struct Device
{
    NvFlowDeviceDesc desc = {};
    NvFlowLogPrint_t logPrint = nullptr;
    DeviceManager* deviceManager = nullptr;
    ComPtr<ID3D12Device> device;
    ComPtr<ID3D12CommandQueue> queue;
    NvFlowBool32 external = NV_FLOW_FALSE;
    DeviceQueue* deviceQueue = nullptr;
    NvFlowDeviceMemoryStats memoryStats = {};
};

NvFlowDevice* createDevice(NvFlowDeviceManager* manager, const NvFlowDeviceDesc* desc);
void destroyDevice(NvFlowDeviceManager* manager, NvFlowDevice* device);
NvFlowDeviceQueue* getDeviceQueue(NvFlowDevice* device);
void getMemoryStats(NvFlowDevice* device, NvFlowDeviceMemoryStats* dstStats);
void device_reportMemoryAllocate(Device* device, NvFlowMemoryType type, NvFlowUint64 bytes);
void device_reportMemoryFree(Device* device, NvFlowMemoryType type, NvFlowUint64 bytes);

// Binary-semaphore semantics on a fence: each signal increments the value that the next wait uses.
struct DeviceSemaphore
{
    Device* device = nullptr;
    ComPtr<ID3D12Fence> fence;
    NvFlowUint64 value = 0u;
};

NvFlowDeviceSemaphore* createSemaphore(NvFlowDevice* device);
void destroySemaphore(NvFlowDeviceSemaphore* semaphore);
void getSemaphoreExternalHandle(NvFlowDeviceSemaphore* semaphore, void* dstHandle, NvFlowUint64 dstHandleSize);
void closeSemaphoreExternalHandle(NvFlowDeviceSemaphore* semaphore, const void* srcHandle, NvFlowUint64 srcHandleSize);

struct DeviceQueue
{
    Device* device = nullptr;
    ID3D12Device* d3dDevice = nullptr;
    ID3D12CommandQueue* queue = nullptr;

    ComPtr<ID3D12CommandAllocator> allocators[kMaxFramesInFlight];
    NvFlowUint64 allocatorFenceValues[kMaxFramesInFlight] = {};
    ComPtr<ID3D12GraphicsCommandList> commandList;
    // List that passes are recorded into: commandList, or the host's list during
    // NvFlowD3D12FlushToCommandList (the host then submits it and calls NvFlowD3D12Submitted).
    ID3D12GraphicsCommandList* activeList = nullptr;
    NvFlowBool32 externalPending = NV_FLOW_FALSE;
    NvFlowUint frameIdx = 0u;
    ComPtr<ID3D12Fence> fence;
    HANDLE fenceEvent = nullptr;

    NvFlowUint64 lastFenceCompleted = 1u;
    NvFlowUint64 nextFenceValue = 2u;

    // Shader-visible heaps: CBV/SRV/UAV ring (one slice per frame in flight), fixed sampler slots.
    ComPtr<ID3D12DescriptorHeap> viewHeap;
    ComPtr<ID3D12DescriptorHeap> samplerHeap;
    UINT viewDescriptorSize = 0u;
    UINT samplerDescriptorSize = 0u;
    NvFlowUint viewHeapOffset = 0u;
    NvFlowBool32 viewHeapOverflowReported = NV_FLOW_FALSE;

    Context* context = nullptr;
};

int flush(NvFlowDeviceQueue* queue, NvFlowUint64* flushedFrameID, NvFlowDeviceSemaphore* waitSemaphore, NvFlowDeviceSemaphore* signalSemaphore);
NvFlowUint64 getLastFrameCompleted(NvFlowDeviceQueue* queue);
void waitForFrame(NvFlowDeviceQueue* queue, NvFlowUint64 frameID);
void waitIdle(NvFlowDeviceQueue* queue);
NvFlowContextInterface* getContextInterface(NvFlowDeviceQueue* queue);
NvFlowContext* getContext(NvFlowDeviceQueue* queue);

DeviceQueue* deviceQueue_create(Device* device);
void deviceQueue_destroy(DeviceQueue* deviceQueue);
void deviceQueue_updateFence(DeviceQueue* ptr);
NvFlowBool32 deviceQueue_allocateViews(DeviceQueue* ptr, NvFlowUint count, D3D12_CPU_DESCRIPTOR_HANDLE* cpu, D3D12_GPU_DESCRIPTOR_HANDLE* gpu);

// D3D12 has no presentation path in this backend: the engine renders Flow output itself.
struct Swapchain
{
    DeviceQueue* deviceQueue = nullptr;
};

NvFlowSwapchain* createSwapchain(NvFlowDeviceQueue* queue, const NvFlowSwapchainDesc* desc);
void destroySwapchain(NvFlowSwapchain* swapchain);
void resizeSwapchain(NvFlowSwapchain* swapchain, NvFlowUint width, NvFlowUint height);
int presentSwapchain(NvFlowSwapchain* swapchain, NvFlowBool32 vsync, NvFlowUint64* flushedFrameID);
NvFlowTexture* getSwapchainFrontTexture(NvFlowSwapchain* swapchain);

/// ********************************* Resources ***************************************

struct Buffer
{
    int refCount = 0;
    NvFlowUint64 lastActive = 0u;
    NvFlowBufferDesc desc = {};
    NvFlowMemoryType memoryType = eNvFlowMemoryType_device;
    NvFlowUint64 allocationBytes = 0u;
    ComPtr<ID3D12Resource> resource;
    void* mappedData = nullptr;
    D3D12_RESOURCE_STATES state = D3D12_RESOURCE_STATE_COMMON;
    NvFlowBool32 external = NV_FLOW_FALSE;
};

struct BufferTransient
{
    NvFlowBufferDesc desc = {};
    Buffer* buffer = nullptr;
    BufferTransient* aliasBuffer = nullptr;
    NvFlowFormat aliasFormat = eNvFlowFormat_unknown;
    NvFlowUint aliasStructureStride = 0u;
    int nodeBegin = 0;
    int nodeEnd = 0;
};

struct BufferAcquire
{
    BufferTransient* bufferTransient = nullptr;
    Buffer* buffer = nullptr;
};

NvFlowBuffer* createBuffer(NvFlowContext* context, NvFlowMemoryType memoryType, const NvFlowBufferDesc* desc);
void destroyBuffer(NvFlowContext* context, NvFlowBuffer* buffer);
NvFlowBufferTransient* getBufferTransient(NvFlowContext* context, const NvFlowBufferDesc* desc);
NvFlowBufferTransient* registerBufferAsTransient(NvFlowContext* context, NvFlowBuffer* buffer);
NvFlowBufferTransient* aliasBufferTransient(NvFlowContext* context, NvFlowBufferTransient* buffer, NvFlowFormat format, NvFlowUint structureStride);
NvFlowBufferAcquire* enqueueAcquireBuffer(NvFlowContext* context, NvFlowBufferTransient* buffer);
NvFlowBool32 getAcquiredBuffer(NvFlowContext* context, NvFlowBufferAcquire* acquire, NvFlowBuffer** outBuffer);
void* mapBuffer(NvFlowContext* context, NvFlowBuffer* buffer);
void unmapBuffer(NvFlowContext* context, NvFlowBuffer* buffer);
NvFlowBufferTransient* getBufferTransientById(NvFlowContext* context, NvFlowUint64 bufferId);
void getBufferExternalHandle(NvFlowContext* context, NvFlowBuffer* buffer, NvFlowInteropHandle* dstHandle);
void closeBufferExternalHandle(NvFlowContext* context, NvFlowBuffer* buffer, const NvFlowInteropHandle* srcHandle);
NvFlowBuffer* createBufferFromExternalHandle(NvFlowContext* context, const NvFlowBufferDesc* desc, const NvFlowInteropHandle* interopHandle);
void device_getBufferExternalHandle(NvFlowContext* context, NvFlowBuffer* buffer, void* dstHandle, NvFlowUint64 dstHandleSize, NvFlowUint64* pBufferSizeInBytes);
void device_closeBufferExternalHandle(NvFlowContext* context, NvFlowBuffer* buffer, const void* srcHandle, NvFlowUint64 srcHandleSize);
void buffer_destroy(Context* context, Buffer* buffer);
void context_destroyBuffers(Context* context);

struct Texture
{
    int refCount = 0;
    NvFlowUint64 lastActive = 0u;
    NvFlowTextureDesc desc = {};
    NvFlowUint64 allocationBytes = 0u;
    ComPtr<ID3D12Resource> resource;
    D3D12_RESOURCE_STATES state = D3D12_RESOURCE_STATE_COMMON;
    NvFlowBool32 external = NV_FLOW_FALSE;
    // Host textures go back to the state the host expects at the end of every flush.
    D3D12_RESOURCE_STATES restoreState = D3D12_RESOURCE_STATE_COMMON;
};

struct TextureTransient
{
    NvFlowTextureDesc desc = {};
    Texture* texture = nullptr;
    TextureTransient* aliasTexture = nullptr;
    NvFlowFormat aliasFormat = eNvFlowFormat_unknown;
    int nodeBegin = 0;
    int nodeEnd = 0;
};

struct TextureAcquire
{
    TextureTransient* textureTransient = nullptr;
    Texture* texture = nullptr;
};

NvFlowTexture* createTexture(NvFlowContext* context, const NvFlowTextureDesc* desc);
NvFlowTexture* createTextureExternal(NvFlowContext* context, const NvFlowTextureDesc* desc, ID3D12Resource* resource, D3D12_RESOURCE_STATES state);
void destroyTexture(NvFlowContext* context, NvFlowTexture* texture);
NvFlowTextureTransient* getTextureTransient(NvFlowContext* context, const NvFlowTextureDesc* desc);
NvFlowTextureTransient* registerTextureAsTransient(NvFlowContext* context, NvFlowTexture* texture);
NvFlowTextureTransient* aliasTextureTransient(NvFlowContext* context, NvFlowTextureTransient* texture, NvFlowFormat format);
NvFlowTextureAcquire* enqueueAcquireTexture(NvFlowContext* context, NvFlowTextureTransient* texture);
NvFlowBool32 getAcquiredTexture(NvFlowContext* context, NvFlowTextureAcquire* acquire, NvFlowTexture** outTexture);
NvFlowTextureTransient* getTextureTransientById(NvFlowContext* context, NvFlowUint64 textureId);
void texture_destroy(Context* context, Texture* texture);
void context_destroyTextures(Context* context);

struct Sampler
{
    NvFlowBool32 isActive = NV_FLOW_FALSE;
    NvFlowUint64 lastActive = 0u; // slot is rewritten only after the GPU finished this frame
    NvFlowUint slot = 0u;
};

NvFlowSampler* createSampler(NvFlowContext* context, const NvFlowSamplerDesc* desc);
NvFlowSampler* getDefaultSampler(NvFlowContext* context);
void destroySampler(NvFlowContext* context, NvFlowSampler* sampler);
void context_destroySamplers(Context* context);

/// ********************************* Pipelines ***************************************

struct ComputePipeline
{
    ComPtr<ID3D12RootSignature> rootSignature;
    ComPtr<ID3D12PipelineState> pipeline;
    // Per binding: root table index for samplers, or offset into the view table.
    std::vector<NvFlowBindingDesc> bindings;
    std::vector<NvFlowUint> tableSlot;
    NvFlowUint viewCount = 0u;
};

NvFlowComputePipeline* createComputePipeline(NvFlowContext* context, const NvFlowComputePipelineDesc* desc);
void destroyComputePipeline(NvFlowContext* context, NvFlowComputePipeline* pipeline);
void computePipeline_dispatch(Context* context, const NvFlowPassComputeParams* params);

/// ********************************* Profiler ***************************************

struct ProfilerEntry
{
    const char* label;
    NvFlowUint64 cpuValue;
    NvFlowUint64 gpuValue;
};

struct ProfilerCapture
{
    ComPtr<ID3D12QueryHeap> queryHeap;
    ComPtr<ID3D12Resource> queryReadback;
    NvFlowUint64 capacity = 0u;
    NvFlowUint64 queryFrequency = 0u;
    NvFlowUint64 readbackFenceValue = ~0llu;
    NvFlowUint state = 0u;
    NvFlowUint64 captureID = 0u;
    NvFlowUint64 cpuFreq = 0u;
    std::vector<ProfilerEntry> entries;
    std::vector<NvFlowProfilerEntry> deltaEntries;
};

struct Profiler
{
    std::vector<std::unique_ptr<ProfilerCapture>> captures;
    size_t currentCaptureIndex = ~size_t(0);
    NvFlowUint64 currentCaptureID = 0u;
    void* userdata = nullptr;
    void(NV_FLOW_ABI* reportEntries)(void* userdata, NvFlowUint64 captureID, NvFlowUint numEntries, NvFlowProfilerEntry* entries) = nullptr;
};

void profiler_beginCapture(Context* context, Profiler* ptr, NvFlowUint64 numEntries);
void profiler_timestamp(Context* context, Profiler* ptr, const char* label);
void profiler_endCapture(Context* context, Profiler* ptr);
void profiler_processCaptures(Context* context, Profiler* ptr);
void enableProfiler(NvFlowContext* context, void* userdata, void(NV_FLOW_ABI* reportEntries)(void* userdata, NvFlowUint64 captureID, NvFlowUint numEntries, NvFlowProfilerEntry* entries));
void disableProfiler(NvFlowContext* context);

/// ********************************* Context ***************************************

enum ContextNodeType
{
    eContextNodeType_unknown = 0,
    eContextNodeType_compute = 1,
    eContextNodeType_copyBuffer = 2,
    eContextNodeType_copyBufferToTexture = 3,
    eContextNodeType_copyTextureToBuffer = 4,
    eContextNodeType_copyTexture = 5,
};

union ContextNodeParams
{
    NvFlowPassComputeParams compute;
    NvFlowPassCopyBufferParams copyBuffer;
    NvFlowPassCopyBufferToTextureParams copyBufferToTexture;
    NvFlowPassCopyTextureToBufferParams copyTextureToBuffer;
    NvFlowPassCopyTextureParams copyTexture;
    unsigned char memory[128u];
};

struct ContextNode
{
    ContextNodeType type = eContextNodeType_unknown;
    ContextNodeParams params = {};
    const char* label = "Unknown";
    std::vector<NvFlowDescriptorWrite> descriptorWrites;
    std::vector<NvFlowResource> resources;
    std::vector<BufferTransient*> bufferTransientsCreate;
    std::vector<TextureTransient*> textureTransientsCreate;
    std::vector<BufferTransient*> bufferTransientsDestroy;
    std::vector<TextureTransient*> textureTransientsDestroy;
};

struct RegisteredResource
{
    NvFlowBuffer* buffer;
    NvFlowTexture* texture;
    NvFlowUint64 uid;
};

struct Context
{
    DeviceQueue* deviceQueue = nullptr;

    std::vector<Buffer*> pool_buffers;
    std::vector<Texture*> pool_textures;
    std::vector<std::unique_ptr<Sampler>> pool_samplers;

    Pool<BufferTransient> bufferTransients;
    Pool<TextureTransient> textureTransients;
    Pool<BufferAcquire> bufferAcquires;
    Pool<TextureAcquire> textureAcquires;

    std::vector<ContextNode> nodes;
    size_t nodeCount = 0u;

    std::vector<D3D12_RESOURCE_BARRIER> barriers;
    struct DeferredRelease { NvFlowUint64 fenceValue; ComPtr<IUnknown> object; };
    std::vector<DeferredRelease> deferredReleases;

    Profiler* profiler = nullptr;
    NvFlowUint64 minLifetime = 60u;
    NvFlowUint64 registeredResourceCounter = 0u;
    std::vector<RegisteredResource> registeredResources;

    NvFlowLogPrint_t logPrint = nullptr;
    NvFlowThreadPoolInterface threadPoolInterface = {};
    NvFlowThreadPool* threadPool = nullptr;
    NvFlowUint threadCount = 0u;
};

void addPassCompute(NvFlowContext* context, const NvFlowPassComputeParams* params);
void addPassCopyBuffer(NvFlowContext* context, const NvFlowPassCopyBufferParams* params);
void addPassCopyBufferToTexture(NvFlowContext* context, const NvFlowPassCopyBufferToTextureParams* params);
void addPassCopyTextureToBuffer(NvFlowContext* context, const NvFlowPassCopyTextureToBufferParams* params);
void addPassCopyTexture(NvFlowContext* context, const NvFlowPassCopyTextureParams* params);

NvFlowUint64 registerBufferId(NvFlowContext* context, NvFlowBuffer* buffer);
NvFlowUint64 registerTextureId(NvFlowContext* context, NvFlowTexture* texture);
void unregisterBufferId(NvFlowContext* context, NvFlowUint64 bufferId);
void unregisterTextureId(NvFlowContext* context, NvFlowUint64 textureId);
void setResourceMinLifetime(NvFlowContext* context, NvFlowUint64 minLifetime);

Context* context_create(DeviceQueue* deviceQueue);
void context_destroy(Context* context);
void context_resetNodes(Context* context);
void context_flushNodes(Context* context);

// Records a state transition (or a UAV barrier when the resource stays in UAV state).
void context_requireState(Context* context, ID3D12Resource* resource, D3D12_RESOURCE_STATES& current, D3D12_RESOURCE_STATES required);
void context_submitBarriers(Context* context);

NvFlowContextInterface* getContextInterfaceD3D12();
}
