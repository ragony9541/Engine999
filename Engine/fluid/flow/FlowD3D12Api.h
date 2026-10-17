// Engine999 D3D12 extensions to NVIDIA Flow, exported from nvflowext.dll next to the standard
// NvFlowGetDeviceInterface(eNvFlowContextApi_d3d12). Resolve them with NvFlowGetProcAddress.
#pragma once
#include "NvFlowExt.h"

struct ID3D12Device;
struct ID3D12CommandQueue;
struct ID3D12Resource;
struct ID3D12GraphicsCommandList;

// Runs Flow on an existing device and queue (the engine's), so simulation passes are ordered
// with the engine's own work on that queue. Destroy it with NvFlowDeviceInterface::destroyDevice.
typedef NvFlowDevice*(NV_FLOW_ABI* PFN_NvFlowD3D12CreateDeviceExternal)(NvFlowDeviceManager* manager, ID3D12Device* device, ID3D12CommandQueue* queue, const NvFlowDeviceDesc* desc);
NV_FLOW_API NvFlowDevice* NvFlowD3D12CreateDeviceExternal(NvFlowDeviceManager* manager, ID3D12Device* device, ID3D12CommandQueue* queue, const NvFlowDeviceDesc* desc);

// Host-recorded frames: records every pass queued since the last flush into the host's open
// command list (Flow binds its own descriptor heaps; the host rebinds its own afterwards).
// After the host has executed that list on the device's queue it calls NvFlowD3D12Submitted,
// which signals Flow's frame fence on the queue and returns the frame ID. Do not mix with
// NvFlowDeviceInterface::flush on the same queue.
typedef void(NV_FLOW_ABI* PFN_NvFlowD3D12FlushToCommandList)(NvFlowDeviceQueue* queue, ID3D12GraphicsCommandList* list);
NV_FLOW_API void NvFlowD3D12FlushToCommandList(NvFlowDeviceQueue* queue, ID3D12GraphicsCommandList* list);
typedef NvFlowUint64(NV_FLOW_ABI* PFN_NvFlowD3D12Submitted)(NvFlowDeviceQueue* queue);
NV_FLOW_API NvFlowUint64 NvFlowD3D12Submitted(NvFlowDeviceQueue* queue);

// Wraps a host texture (scene colour, depth) as a Flow texture. `state` is the D3D12 resource
// state the host keeps it in between flushes; every flush returns it to that state.
// Release with NvFlowContextInterface::destroyTexture.
typedef NvFlowTexture*(NV_FLOW_ABI* PFN_NvFlowD3D12RegisterTexture)(NvFlowContext* context, ID3D12Resource* resource, const NvFlowTextureDesc* desc, int state);
NV_FLOW_API NvFlowTexture* NvFlowD3D12RegisterTexture(NvFlowContext* context, ID3D12Resource* resource, const NvFlowTextureDesc* desc, int state);

// Underlying resources of acquired Flow buffers and textures. After a flush they are left in
// D3D12_RESOURCE_STATE_COMMON (buffers) / the state reported here (textures).
typedef ID3D12Resource*(NV_FLOW_ABI* PFN_NvFlowD3D12GetBufferResource)(NvFlowBuffer* buffer);
NV_FLOW_API ID3D12Resource* NvFlowD3D12GetBufferResource(NvFlowBuffer* buffer);
typedef ID3D12Resource*(NV_FLOW_ABI* PFN_NvFlowD3D12GetTextureResource)(NvFlowTexture* texture, int* pState);
NV_FLOW_API ID3D12Resource* NvFlowD3D12GetTextureResource(NvFlowTexture* texture, int* pState);
