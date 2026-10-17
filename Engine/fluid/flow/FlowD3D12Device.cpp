// Engine999 D3D12 backend for NVIDIA Flow: device manager, device, queue and interfaces.
// Frame/fence bookkeeping mirrors Flow's Vulkan backend: frame IDs are fence values,
// three command allocators rotate and flush() blocks only when an allocator is still in flight.
#include "FlowD3D12.h"
#include <cstdarg>
#include <cstdio>
#include <cstring>

namespace NvFlowD3D12
{

/// ********************************* DeviceManager ***************************************

NvFlowDeviceManager* createDeviceManager(NvFlowBool32 enableValidationOnDebugBuild, NvFlowThreadPoolInterface* threadPoolInterface, NvFlowUint threadCount)
{
    auto ptr = new DeviceManager();
#if defined(_DEBUG)
    ptr->enableValidation = enableValidationOnDebugBuild;
#endif
    if (FAILED(CreateDXGIFactory2(0u, IID_PPV_ARGS(&ptr->factory))))
    {
        return cast(ptr); // no adapters; external devices still work
    }
    ComPtr<IDXGIAdapter1> adapter;
    for (UINT idx = 0u; ptr->factory->EnumAdapters1(idx, &adapter) != DXGI_ERROR_NOT_FOUND; idx++)
    {
        DXGI_ADAPTER_DESC1 desc = {};
        adapter->GetDesc1(&desc);
        if (desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE)
        {
            continue;
        }
        if (FAILED(D3D12CreateDevice(adapter.Get(), D3D_FEATURE_LEVEL_12_0, __uuidof(ID3D12Device), nullptr)))
        {
            continue;
        }
        NvFlowPhysicalDeviceDesc physical = {};
        static_assert(sizeof(physical.deviceLUID) == sizeof(desc.AdapterLuid), "LUID size");
        std::memcpy(physical.deviceLUID, &desc.AdapterLuid, sizeof(desc.AdapterLuid));
        physical.deviceLUIDValid = NV_FLOW_TRUE;
        physical.deviceNodeMask = 1u;
        ptr->adapters.push_back(adapter);
        ptr->physicalDeviceDescs.push_back(physical);
    }
    return cast(ptr);
}

void destroyDeviceManager(NvFlowDeviceManager* manager)
{
    delete cast(manager);
}

NvFlowBool32 enumerateDevices(NvFlowDeviceManager* manager, NvFlowUint deviceIndex, NvFlowPhysicalDeviceDesc* pDesc)
{
    auto ptr = cast(manager);
    if (deviceIndex < ptr->physicalDeviceDescs.size())
    {
        *pDesc = ptr->physicalDeviceDescs[deviceIndex];
        return NV_FLOW_TRUE;
    }
    return NV_FLOW_FALSE;
}

/// ********************************* Device ***************************************

static void logDefault(NvFlowLogLevel level, const char* format, ...)
{
    if (level == eNvFlowLogLevel_info)
    {
        return;
    }
    va_list args;
    va_start(args, format);
    std::fprintf(stderr, level == eNvFlowLogLevel_error ? "FlowError: " : "FlowWarn: ");
    std::vfprintf(stderr, format, args);
    std::fprintf(stderr, "\n");
    va_end(args);
}

static Device* device_finish(Device* ptr)
{
    ptr->deviceQueue = deviceQueue_create(ptr);
    if (!ptr->deviceQueue)
    {
        delete ptr;
        return nullptr;
    }
    return ptr;
}

NvFlowDevice* createDevice(NvFlowDeviceManager* managerIn, const NvFlowDeviceDesc* desc)
{
    auto manager = cast(managerIn);
    if (desc->deviceIndex >= manager->adapters.size())
    {
        return nullptr;
    }
    if (manager->enableValidation)
    {
        ComPtr<ID3D12Debug> debug;
        if (SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug))))
        {
            debug->EnableDebugLayer();
        }
    }
    auto ptr = new Device();
    ptr->desc = *desc;
    ptr->logPrint = desc->logPrint ? desc->logPrint : logDefault;
    ptr->deviceManager = manager;
    if (FAILED(D3D12CreateDevice(manager->adapters[desc->deviceIndex].Get(), D3D_FEATURE_LEVEL_12_0, IID_PPV_ARGS(&ptr->device))))
    {
        ptr->logPrint(eNvFlowLogLevel_error, "D3D12CreateDevice failed");
        delete ptr;
        return nullptr;
    }
    D3D12_COMMAND_QUEUE_DESC queueDesc = {};
    queueDesc.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
    if (FAILED(ptr->device->CreateCommandQueue(&queueDesc, IID_PPV_ARGS(&ptr->queue))))
    {
        ptr->logPrint(eNvFlowLogLevel_error, "D3D12 CreateCommandQueue failed");
        delete ptr;
        return nullptr;
    }
    return cast(device_finish(ptr));
}

void destroyDevice(NvFlowDeviceManager* manager, NvFlowDevice* device)
{
    auto ptr = cast(device);
    if (ptr)
    {
        deviceQueue_destroy(ptr->deviceQueue);
        delete ptr;
    }
}

NvFlowDeviceQueue* getDeviceQueue(NvFlowDevice* device)
{
    return cast(cast(device)->deviceQueue);
}

void getMemoryStats(NvFlowDevice* device, NvFlowDeviceMemoryStats* dstStats)
{
    *dstStats = cast(device)->memoryStats;
}

static NvFlowUint64* memory_counter(Device* device, NvFlowMemoryType type)
{
    switch (type)
    {
    case eNvFlowMemoryType_device: return &device->memoryStats.deviceMemoryBytes;
    case eNvFlowMemoryType_upload: return &device->memoryStats.uploadMemoryBytes;
    case eNvFlowMemoryType_readback: return &device->memoryStats.readbackMemoryBytes;
    default: return &device->memoryStats.otherMemoryBytes;
    }
}

void device_reportMemoryAllocate(Device* device, NvFlowMemoryType type, NvFlowUint64 bytes)
{
    *memory_counter(device, type) += bytes;
}

void device_reportMemoryFree(Device* device, NvFlowMemoryType type, NvFlowUint64 bytes)
{
    *memory_counter(device, type) -= bytes;
}

/// ********************************* Semaphores ***************************************

NvFlowDeviceSemaphore* createSemaphore(NvFlowDevice* deviceIn)
{
    auto device = cast(deviceIn);
    auto ptr = new DeviceSemaphore();
    ptr->device = device;
    const D3D12_FENCE_FLAGS flags = device->desc.enableExternalUsage ? D3D12_FENCE_FLAG_SHARED : D3D12_FENCE_FLAG_NONE;
    device->device->CreateFence(0u, flags, IID_PPV_ARGS(&ptr->fence));
    return cast(ptr);
}

void destroySemaphore(NvFlowDeviceSemaphore* semaphore)
{
    delete cast(semaphore);
}

void getSemaphoreExternalHandle(NvFlowDeviceSemaphore* semaphoreIn, void* dstHandle, NvFlowUint64 dstHandleSize)
{
    auto ptr = cast(semaphoreIn);
    HANDLE handle = nullptr;
    if (FAILED(ptr->device->device->CreateSharedHandle(ptr->fence.Get(), nullptr, GENERIC_ALL, nullptr, &handle)))
    {
        handle = nullptr;
    }
    std::memset(dstHandle, 0, size_t(dstHandleSize));
    if (dstHandleSize >= sizeof(handle))
    {
        std::memcpy(dstHandle, &handle, sizeof(handle));
    }
}

void closeSemaphoreExternalHandle(NvFlowDeviceSemaphore* semaphore, const void* srcHandle, NvFlowUint64 srcHandleSize)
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

/// ********************************* DeviceQueue ***************************************

// resetList is false for host-recorded frames: Flow's own list stays open and unused.
static void deviceQueue_beginFrame(DeviceQueue* ptr, bool resetList = true)
{
    ptr->frameIdx = (ptr->frameIdx + 1u) % kMaxFramesInFlight;
    // block only if this slot's previous frame (allocator, descriptor ring) is still on the GPU
    deviceQueue_updateFence(ptr);
    if (ptr->allocatorFenceValues[ptr->frameIdx] > ptr->lastFenceCompleted)
    {
        waitForFrame(cast(ptr), ptr->allocatorFenceValues[ptr->frameIdx]);
    }
    if (resetList)
    {
        ptr->allocators[ptr->frameIdx]->Reset();
        ptr->commandList->Reset(ptr->allocators[ptr->frameIdx].Get(), nullptr);
    }
    ptr->activeList = ptr->commandList.Get();
    ptr->viewHeapOffset = 0u;
    if (ptr->context)
    {
        context_resetNodes(ptr->context);
    }
}

DeviceQueue* deviceQueue_create(Device* device)
{
    auto ptr = new DeviceQueue();
    ptr->device = device;
    ptr->d3dDevice = device->device.Get();
    ptr->queue = device->queue.Get();

    HRESULT hr = S_OK;
    for (NvFlowUint idx = 0u; idx < kMaxFramesInFlight && SUCCEEDED(hr); idx++)
    {
        hr = ptr->d3dDevice->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&ptr->allocators[idx]));
    }
    if (SUCCEEDED(hr)) hr = ptr->d3dDevice->CreateCommandList(0u, D3D12_COMMAND_LIST_TYPE_DIRECT, ptr->allocators[0].Get(), nullptr, IID_PPV_ARGS(&ptr->commandList));
    if (SUCCEEDED(hr)) hr = ptr->commandList->Close();
    if (SUCCEEDED(hr)) hr = ptr->d3dDevice->CreateFence(ptr->lastFenceCompleted, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&ptr->fence));

    D3D12_DESCRIPTOR_HEAP_DESC heapDesc = {};
    heapDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
    heapDesc.NumDescriptors = kDescriptorsPerFrame * kMaxFramesInFlight;
    heapDesc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
    if (SUCCEEDED(hr)) hr = ptr->d3dDevice->CreateDescriptorHeap(&heapDesc, IID_PPV_ARGS(&ptr->viewHeap));
    heapDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER;
    heapDesc.NumDescriptors = kMaxSamplers;
    if (SUCCEEDED(hr)) hr = ptr->d3dDevice->CreateDescriptorHeap(&heapDesc, IID_PPV_ARGS(&ptr->samplerHeap));
    if (FAILED(hr))
    {
        device->logPrint(eNvFlowLogLevel_error, "D3D12 Flow queue creation failed (0x%08x)", (unsigned)hr);
        delete ptr;
        return nullptr;
    }
    ptr->viewDescriptorSize = ptr->d3dDevice->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
    ptr->samplerDescriptorSize = ptr->d3dDevice->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER);
    ptr->fenceEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    ptr->frameIdx = kMaxFramesInFlight - 1u;

    deviceQueue_beginFrame(ptr);
    ptr->context = context_create(ptr);
    return ptr;
}

void deviceQueue_destroy(DeviceQueue* ptr)
{
    if (!ptr)
    {
        return;
    }
    // Submit what is recorded so the command list is closed, then wait: context teardown
    // releases every resource.
    NvFlowUint64 flushed = 0u;
    flush(cast(ptr), &flushed, nullptr, nullptr);
    waitIdle(cast(ptr));
    ptr->commandList->Close();
    context_destroy(ptr->context);
    ptr->context = nullptr;
    if (ptr->fenceEvent)
    {
        CloseHandle(ptr->fenceEvent);
    }
    delete ptr;
}

void deviceQueue_updateFence(DeviceQueue* ptr)
{
    const NvFlowUint64 completed = ptr->fence->GetCompletedValue();
    if (completed != UINT64_MAX && completed > ptr->lastFenceCompleted)
    {
        ptr->lastFenceCompleted = completed;
    }
}

NvFlowBool32 deviceQueue_allocateViews(DeviceQueue* ptr, NvFlowUint count, D3D12_CPU_DESCRIPTOR_HANDLE* cpu, D3D12_GPU_DESCRIPTOR_HANDLE* gpu)
{
    if (ptr->viewHeapOffset + count > kDescriptorsPerFrame)
    {
        if (!ptr->viewHeapOverflowReported)
        {
            ptr->device->logPrint(eNvFlowLogLevel_error, "D3D12 Flow backend: more than %u descriptors in one frame", kDescriptorsPerFrame);
            ptr->viewHeapOverflowReported = NV_FLOW_TRUE;
        }
        return NV_FLOW_FALSE;
    }
    const NvFlowUint index = ptr->frameIdx * kDescriptorsPerFrame + ptr->viewHeapOffset;
    ptr->viewHeapOffset += count;
    *cpu = ptr->viewHeap->GetCPUDescriptorHandleForHeapStart();
    cpu->ptr += SIZE_T(index) * ptr->viewDescriptorSize;
    *gpu = ptr->viewHeap->GetGPUDescriptorHandleForHeapStart();
    gpu->ptr += UINT64(index) * ptr->viewDescriptorSize;
    return NV_FLOW_TRUE;
}

int flush(NvFlowDeviceQueue* queueIn, NvFlowUint64* flushedFrameID, NvFlowDeviceSemaphore* waitSemaphore, NvFlowDeviceSemaphore* signalSemaphore)
{
    auto ptr = cast(queueIn);
    *flushedFrameID = ptr->nextFenceValue;

    if (ptr->context)
    {
        context_flushNodes(ptr->context);
    }
    HRESULT hr = ptr->commandList->Close();
    if (waitSemaphore)
    {
        auto semaphore = cast(waitSemaphore);
        ptr->queue->Wait(semaphore->fence.Get(), semaphore->value);
    }
    if (SUCCEEDED(hr))
    {
        ID3D12CommandList* lists[] = { ptr->commandList.Get() };
        ptr->queue->ExecuteCommandLists(1u, lists);
    }
    else
    {
        ptr->device->logPrint(eNvFlowLogLevel_error, "D3D12 Flow command list close failed (0x%08x)", (unsigned)hr);
    }
    if (signalSemaphore)
    {
        auto semaphore = cast(signalSemaphore);
        semaphore->value++;
        ptr->queue->Signal(semaphore->fence.Get(), semaphore->value);
    }
    ptr->queue->Signal(ptr->fence.Get(), ptr->nextFenceValue);
    ptr->allocatorFenceValues[ptr->frameIdx] = ptr->nextFenceValue;
    ptr->nextFenceValue++;

    const HRESULT removed = ptr->d3dDevice->GetDeviceRemovedReason();
    deviceQueue_beginFrame(ptr);
    return FAILED(removed) ? 1 : 0;
}

void waitForFrame(NvFlowDeviceQueue* queueIn, NvFlowUint64 frameID)
{
    auto ptr = cast(queueIn);
    if (frameID >= ptr->nextFenceValue)
    {
        return; // avoid waiting on future frames
    }
    deviceQueue_updateFence(ptr);
    if (ptr->lastFenceCompleted < frameID)
    {
        ptr->fence->SetEventOnCompletion(frameID, ptr->fenceEvent);
        WaitForSingleObject(ptr->fenceEvent, INFINITE);
        deviceQueue_updateFence(ptr);
    }
}

void waitIdle(NvFlowDeviceQueue* queueIn)
{
    auto ptr = cast(queueIn);
    waitForFrame(queueIn, ptr->nextFenceValue - 1u);
}

NvFlowUint64 getLastFrameCompleted(NvFlowDeviceQueue* queueIn)
{
    auto ptr = cast(queueIn);
    deviceQueue_updateFence(ptr);
    return ptr->lastFenceCompleted;
}

NvFlowContextInterface* getContextInterface(NvFlowDeviceQueue* queue)
{
    return getContextInterfaceD3D12();
}

NvFlowContext* getContext(NvFlowDeviceQueue* queue)
{
    return cast(cast(queue)->context);
}

/// ********************************* Swapchain ***************************************

NvFlowSwapchain* createSwapchain(NvFlowDeviceQueue* queue, const NvFlowSwapchainDesc* desc)
{
    cast(queue)->device->logPrint(eNvFlowLogLevel_warning, "D3D12 Flow backend has no swapchain; render Flow output with the host renderer");
    return nullptr;
}
void destroySwapchain(NvFlowSwapchain* swapchain) {}
void resizeSwapchain(NvFlowSwapchain* swapchain, NvFlowUint width, NvFlowUint height) {}
int presentSwapchain(NvFlowSwapchain* swapchain, NvFlowBool32 vsync, NvFlowUint64* flushedFrameID) { return 0; }
NvFlowTexture* getSwapchainFrontTexture(NvFlowSwapchain* swapchain) { return nullptr; }

/// ********************************* Interfaces ***************************************

static void getContextConfig(NvFlowContext* context, NvFlowContextConfig* config)
{
    config->api = eNvFlowContextApi_d3d12;
    config->textureBinding = eNvFlowTextureBindingType_separateSampler;
}

static NvFlowBool32 isFeatureSupported(NvFlowContext* context, NvFlowContextFeature feature)
{
    if (feature == eNvFlowContextFeature_aliasResourceFormats)
    {
        return NV_FLOW_TRUE;
    }
    if (feature == eNvFlowContextFeature_bufferExternalHandle)
    {
        return cast(context)->deviceQueue->device->desc.enableExternalUsage;
    }
    return NV_FLOW_FALSE;
}

static NvFlowUint64 getCurrentFrame(NvFlowContext* context)
{
    return cast(context)->deviceQueue->nextFenceValue;
}

static NvFlowUint64 getLastFrameCompletedContext(NvFlowContext* context)
{
    return cast(context)->deviceQueue->lastFenceCompleted;
}

static NvFlowLogPrint_t getLogPrint(NvFlowContext* context)
{
    return cast(context)->logPrint;
}

static void executeTasks(NvFlowContext* contextIn, NvFlowUint taskCount, NvFlowUint taskGranularity, NvFlowContextThreadPoolTask_t task, void* userdata)
{
    auto context = cast(contextIn);
    context->threadPoolInterface.execute(context->threadPool, taskCount, taskGranularity, task, userdata);
}

NvFlowContextInterface* getContextInterfaceD3D12()
{
    static NvFlowContextInterface iface = { NV_FLOW_REFLECT_INTERFACE_INIT(NvFlowContextInterface) };
    iface.getContextConfig = getContextConfig;
    iface.isFeatureSupported = isFeatureSupported;
    iface.getCurrentFrame = getCurrentFrame;
    iface.getLastFrameCompleted = getLastFrameCompletedContext;
    iface.getCurrentGlobalFrame = getCurrentFrame;
    iface.getLastGlobalFrameCompleted = getLastFrameCompletedContext;
    iface.getLogPrint = getLogPrint;
    iface.executeTasks = executeTasks;
    iface.createBuffer = createBuffer;
    iface.destroyBuffer = destroyBuffer;
    iface.getBufferTransient = getBufferTransient;
    iface.registerBufferAsTransient = registerBufferAsTransient;
    iface.aliasBufferTransient = aliasBufferTransient;
    iface.enqueueAcquireBuffer = enqueueAcquireBuffer;
    iface.getAcquiredBuffer = getAcquiredBuffer;
    iface.mapBuffer = mapBuffer;
    iface.unmapBuffer = unmapBuffer;
    iface.getBufferTransientById = getBufferTransientById;
    iface.getBufferExternalHandle = getBufferExternalHandle;
    iface.closeBufferExternalHandle = closeBufferExternalHandle;
    iface.createBufferFromExternalHandle = createBufferFromExternalHandle;
    iface.createTexture = createTexture;
    iface.destroyTexture = destroyTexture;
    iface.getTextureTransient = getTextureTransient;
    iface.registerTextureAsTransient = registerTextureAsTransient;
    iface.aliasTextureTransient = aliasTextureTransient;
    iface.enqueueAcquireTexture = enqueueAcquireTexture;
    iface.getAcquiredTexture = getAcquiredTexture;
    iface.getTextureTransientById = getTextureTransientById;
    iface.createSampler = createSampler;
    iface.getDefaultSampler = getDefaultSampler;
    iface.destroySampler = destroySampler;
    iface.createComputePipeline = createComputePipeline;
    iface.destroyComputePipeline = destroyComputePipeline;
    iface.addPassCompute = addPassCompute;
    iface.addPassCopyBuffer = addPassCopyBuffer;
    iface.addPassCopyBufferToTexture = addPassCopyBufferToTexture;
    iface.addPassCopyTextureToBuffer = addPassCopyTextureToBuffer;
    iface.addPassCopyTexture = addPassCopyTexture;
    return &iface;
}

} // end namespace

NvFlowDeviceInterface* NvFlowGetDeviceInterface_d3d12()
{
    using namespace NvFlowD3D12;
    static NvFlowDeviceInterface iface = { NV_FLOW_REFLECT_INTERFACE_INIT(NvFlowDeviceInterface) };
    iface.createDeviceManager = createDeviceManager;
    iface.destroyDeviceManager = destroyDeviceManager;
    iface.enumerateDevices = enumerateDevices;
    iface.createDevice = createDevice;
    iface.destroyDevice = destroyDevice;
    iface.getMemoryStats = getMemoryStats;
    iface.createSemaphore = createSemaphore;
    iface.destroySemaphore = destroySemaphore;
    iface.getSemaphoreExternalHandle = getSemaphoreExternalHandle;
    iface.closeSemaphoreExternalHandle = closeSemaphoreExternalHandle;
    iface.getDeviceQueue = getDeviceQueue;
    iface.flush = flush;
    iface.getLastFrameCompleted = getLastFrameCompleted;
    iface.waitForFrame = waitForFrame;
    iface.waitIdle = waitIdle;
    iface.getContextInterface = getContextInterface;
    iface.getContext = getContext;
    iface.createSwapchain = createSwapchain;
    iface.destroySwapchain = destroySwapchain;
    iface.resizeSwapchain = resizeSwapchain;
    iface.presentSwapchain = presentSwapchain;
    iface.getSwapchainFrontTexture = getSwapchainFrontTexture;
    iface.enableProfiler = enableProfiler;
    iface.disableProfiler = disableProfiler;
    iface.registerBufferId = registerBufferId;
    iface.registerTextureId = registerTextureId;
    iface.unregisterBufferId = unregisterBufferId;
    iface.unregisterTextureId = unregisterTextureId;
    iface.setResourceMinLifetime = setResourceMinLifetime;
    iface.getBufferExternalHandle = device_getBufferExternalHandle;
    iface.closeBufferExternalHandle = device_closeBufferExternalHandle;
    return &iface;
}

NV_FLOW_API NvFlowDevice* NvFlowD3D12CreateDeviceExternal(NvFlowDeviceManager* manager, ID3D12Device* device, ID3D12CommandQueue* queue, const NvFlowDeviceDesc* desc)
{
    using namespace NvFlowD3D12;
    if (!device || !queue)
    {
        return nullptr;
    }
    auto ptr = new Device();
    ptr->desc = *desc;
    ptr->logPrint = desc->logPrint ? desc->logPrint : logDefault;
    ptr->deviceManager = cast(manager);
    ptr->device = device;
    ptr->queue = queue;
    ptr->external = NV_FLOW_TRUE;
    return cast(device_finish(ptr));
}

NV_FLOW_API void NvFlowD3D12FlushToCommandList(NvFlowDeviceQueue* queue, ID3D12GraphicsCommandList* list)
{
    using namespace NvFlowD3D12;
    auto ptr = cast(queue);
    ptr->activeList = list;
    context_flushNodes(ptr->context);
    ptr->activeList = ptr->commandList.Get();
    ptr->externalPending = NV_FLOW_TRUE;
}

NV_FLOW_API NvFlowUint64 NvFlowD3D12Submitted(NvFlowDeviceQueue* queue)
{
    using namespace NvFlowD3D12;
    auto ptr = cast(queue);
    const NvFlowUint64 frameID = ptr->nextFenceValue;
    ptr->queue->Signal(ptr->fence.Get(), frameID);
    ptr->allocatorFenceValues[ptr->frameIdx] = frameID;
    ptr->nextFenceValue++;
    ptr->externalPending = NV_FLOW_FALSE;
    deviceQueue_beginFrame(ptr, false);
    return frameID;
}

NV_FLOW_API NvFlowTexture* NvFlowD3D12RegisterTexture(NvFlowContext* context, ID3D12Resource* resource, const NvFlowTextureDesc* desc, int state)
{
    return resource ? NvFlowD3D12::createTextureExternal(context, desc, resource, D3D12_RESOURCE_STATES(state)) : nullptr;
}

NV_FLOW_API ID3D12Resource* NvFlowD3D12GetBufferResource(NvFlowBuffer* buffer)
{
    return buffer ? NvFlowD3D12::cast(buffer)->resource.Get() : nullptr;
}

NV_FLOW_API ID3D12Resource* NvFlowD3D12GetTextureResource(NvFlowTexture* texture, int* pState)
{
    if (!texture)
    {
        return nullptr;
    }
    auto ptr = NvFlowD3D12::cast(texture);
    if (pState)
    {
        *pState = int(ptr->state);
    }
    return ptr->resource.Get();
}
