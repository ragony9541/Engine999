// Engine999 D3D12 extensions to NVIDIA Flow, exported from nvflowext.dll next to the standard
// NvFlowGetDeviceInterface(eNvFlowContextApi_d3d12). Resolve them with NvFlowGetProcAddress.
#pragma once
#include "NvFlowExt.h"

struct ID3D12Device;
struct ID3D12CommandQueue;
struct ID3D12Resource;

// Runs Flow on an existing device and queue (the engine's), so simulation passes are ordered
// with the engine's own work on that queue. Destroy it with NvFlowDeviceInterface::destroyDevice.
typedef NvFlowDevice*(NV_FLOW_ABI* PFN_NvFlowD3D12CreateDeviceExternal)(NvFlowDeviceManager* manager, ID3D12Device* device, ID3D12CommandQueue* queue, const NvFlowDeviceDesc* desc);
NV_FLOW_API NvFlowDevice* NvFlowD3D12CreateDeviceExternal(NvFlowDeviceManager* manager, ID3D12Device* device, ID3D12CommandQueue* queue, const NvFlowDeviceDesc* desc);

// Underlying resources of acquired Flow buffers and textures. After a flush they are left in
// D3D12_RESOURCE_STATE_COMMON (buffers) / the state reported here (textures).
typedef ID3D12Resource*(NV_FLOW_ABI* PFN_NvFlowD3D12GetBufferResource)(NvFlowBuffer* buffer);
NV_FLOW_API ID3D12Resource* NvFlowD3D12GetBufferResource(NvFlowBuffer* buffer);
typedef ID3D12Resource*(NV_FLOW_ABI* PFN_NvFlowD3D12GetTextureResource)(NvFlowTexture* texture, int* pState);
NV_FLOW_API ID3D12Resource* NvFlowD3D12GetTextureResource(NvFlowTexture* texture, int* pState);
