#include "D3D12DisplayScaler.h"
#include "RasterShader.h"
#include <algorithm>
#include <stdexcept>
#include <cstring>
namespace e999 {
static void CheckDisplay(HRESULT result){if(FAILED(result))throw std::runtime_error("Display scaler GPU operation failed.");}
D3D12DisplayScaler::D3D12DisplayScaler(const D3D12Device& device):m_Device(device.GetDevice()) {
 D3D12_DESCRIPTOR_RANGE ranges[3]{}; ranges[0]={D3D12_DESCRIPTOR_RANGE_TYPE_SRV,1,0,0,0}; ranges[1]={D3D12_DESCRIPTOR_RANGE_TYPE_UAV,1,0,0,1};
 ranges[2]={D3D12_DESCRIPTOR_RANGE_TYPE_SRV,1,1,0,2};
 D3D12_ROOT_PARAMETER parameters[2]{}; parameters[0].ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE; parameters[0].DescriptorTable={3,ranges}; parameters[1].ParameterType=D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS; parameters[1].Constants={0,0,16};
 D3D12_STATIC_SAMPLER_DESC sampler{}; sampler.Filter=D3D12_FILTER_MIN_MAG_MIP_LINEAR; sampler.AddressU=sampler.AddressV=sampler.AddressW=D3D12_TEXTURE_ADDRESS_MODE_CLAMP; sampler.MaxAnisotropy=1;sampler.MaxLOD=D3D12_FLOAT32_MAX; sampler.ComparisonFunc=D3D12_COMPARISON_FUNC_ALWAYS;
 D3D12_ROOT_SIGNATURE_DESC root{2,parameters,1,&sampler,D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT}; Microsoft::WRL::ComPtr<ID3DBlob> blob,error;
 CheckDisplay(D3D12SerializeRootSignature(&root,D3D_ROOT_SIGNATURE_VERSION_1,&blob,&error)); CheckDisplay(m_Device->CreateRootSignature(0,blob->GetBufferPointer(),blob->GetBufferSize(),IID_PPV_ARGS(&m_Root)));
 wchar_t executable[32768]{}; GetModuleFileNameW(nullptr,executable,32768);
 auto shader=LoadRasterShader(std::filesystem::path(executable).parent_path()/L"Shaders"/L"Display.hlsl","CSMain","cs_5_1");
 D3D12_COMPUTE_PIPELINE_STATE_DESC state{}; state.pRootSignature=m_Root.Get();state.CS={shader->GetBufferPointer(),shader->GetBufferSize()}; CheckDisplay(m_Device->CreateComputePipelineState(&state,IID_PPV_ARGS(&m_State)));
 D3D12_DESCRIPTOR_HEAP_DESC heap{}; heap.Type=D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;heap.NumDescriptors=3;heap.Flags=D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;CheckDisplay(m_Device->CreateDescriptorHeap(&heap,IID_PPV_ARGS(&m_Heap)));m_Stride=m_Device->GetDescriptorHandleIncrementSize(heap.Type);D3D12_SHADER_RESOURCE_VIEW_DESC empty{};empty.Format=DXGI_FORMAT_R8G8B8A8_UNORM;empty.ViewDimension=D3D12_SRV_DIMENSION_TEXTURE2D;empty.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;empty.Texture2D.MipLevels=1;auto nullHandle=m_Heap->GetCPUDescriptorHandleForHeapStart();nullHandle.ptr+=m_Stride*2;m_Device->CreateShaderResourceView(nullptr,&empty,nullHandle);
 auto vs=LoadRasterShader(std::filesystem::path(executable).parent_path()/L"Shaders"/L"Display.hlsl","VSOverlay","vs_5_1"),ps=LoadRasterShader(std::filesystem::path(executable).parent_path()/L"Shaders"/L"Display.hlsl","PSOverlay","ps_5_1");
 D3D12_INPUT_ELEMENT_DESC elements[]={{"POSITION",0,DXGI_FORMAT_R32G32_FLOAT,0,0,D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},{"COLOR",0,DXGI_FORMAT_R32G32B32A32_FLOAT,0,8,D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},{"TEXCOORD",0,DXGI_FORMAT_R32G32_FLOAT,0,24,D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},{"TEXCOORD",1,DXGI_FORMAT_R32G32_FLOAT,0,32,D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0}};
 D3D12_GRAPHICS_PIPELINE_STATE_DESC overlay{};overlay.pRootSignature=m_Root.Get();overlay.VS={vs->GetBufferPointer(),vs->GetBufferSize()};overlay.PS={ps->GetBufferPointer(),ps->GetBufferSize()};overlay.InputLayout={elements,4};overlay.PrimitiveTopologyType=D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;overlay.NumRenderTargets=1;overlay.RTVFormats[0]=DXGI_FORMAT_R8G8B8A8_UNORM;overlay.SampleDesc.Count=1;overlay.SampleMask=UINT_MAX;overlay.RasterizerState.FillMode=D3D12_FILL_MODE_SOLID;overlay.RasterizerState.CullMode=D3D12_CULL_MODE_NONE;overlay.RasterizerState.DepthClipEnable=TRUE;overlay.DepthStencilState.DepthEnable=FALSE;overlay.DepthStencilState.DepthFunc=D3D12_COMPARISON_FUNC_ALWAYS;overlay.DepthStencilState.DepthWriteMask=D3D12_DEPTH_WRITE_MASK_ZERO;overlay.DepthStencilState.StencilEnable=FALSE;
 auto& blend=overlay.BlendState.RenderTarget[0];blend.BlendEnable=TRUE;blend.SrcBlend=D3D12_BLEND_ONE;blend.DestBlend=D3D12_BLEND_INV_SRC_ALPHA;blend.BlendOp=D3D12_BLEND_OP_ADD;blend.SrcBlendAlpha=D3D12_BLEND_ONE;blend.DestBlendAlpha=D3D12_BLEND_INV_SRC_ALPHA;blend.BlendOpAlpha=D3D12_BLEND_OP_ADD;blend.RenderTargetWriteMask=D3D12_COLOR_WRITE_ENABLE_ALL;CheckDisplay(m_Device->CreateGraphicsPipelineState(&overlay,IID_PPV_ARGS(&m_OverlayState)));overlay.RTVFormats[0]=DXGI_FORMAT_R16G16B16A16_FLOAT;CheckDisplay(m_Device->CreateGraphicsPipelineState(&overlay,IID_PPV_ARGS(&m_OverlayHdrState)));
 heap.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV;heap.NumDescriptors=1;heap.Flags=D3D12_DESCRIPTOR_HEAP_FLAG_NONE;CheckDisplay(m_Device->CreateDescriptorHeap(&heap,IID_PPV_ARGS(&m_Rtv)));CheckDisplay(m_Device->CreateDescriptorHeap(&heap,IID_PPV_ARGS(&m_OverlayRtv)));
}
void D3D12DisplayScaler::Resize(UINT rw,UINT rh,UINT dw,UINT dh) {
 if(!rw||!rh||!dw||!dh)throw std::invalid_argument("Zero render/display resolution.");
 if(rw!=m_RenderWidth||rh!=m_RenderHeight) {
  D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_DEFAULT;
  D3D12_RESOURCE_DESC d{};d.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;d.Width=rw;d.Height=rh;d.DepthOrArraySize=d.MipLevels=1;d.Format=m_Hdr?DXGI_FORMAT_R16G16B16A16_FLOAT:DXGI_FORMAT_R8G8B8A8_TYPELESS;d.SampleDesc.Count=1;d.Flags=D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
  Microsoft::WRL::ComPtr<ID3D12Resource> source;CheckDisplay(m_Device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&d,D3D12_RESOURCE_STATE_COMMON,nullptr,IID_PPV_ARGS(&source)));m_Source=std::move(source);for(auto& frame:m_OverlayFrames)frame.pixels.reset();
  D3D12_RENDER_TARGET_VIEW_DESC rtv{};rtv.Format=m_Hdr?DXGI_FORMAT_R16G16B16A16_FLOAT:DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;rtv.ViewDimension=D3D12_RTV_DIMENSION_TEXTURE2D;m_Device->CreateRenderTargetView(m_Source.Get(),&rtv,m_Rtv->GetCPUDescriptorHandleForHeapStart());
  D3D12_SHADER_RESOURCE_VIEW_DESC view{};view.Format=m_Hdr?DXGI_FORMAT_R16G16B16A16_FLOAT:DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;view.ViewDimension=D3D12_SRV_DIMENSION_TEXTURE2D;view.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;view.Texture2D.MipLevels=1;m_Device->CreateShaderResourceView(m_Source.Get(),&view,m_Heap->GetCPUDescriptorHandleForHeapStart());
  m_RenderWidth=rw;m_RenderHeight=rh;
 }
 ResizeDisplay(dw,dh);
}
void D3D12DisplayScaler::SetHdr(bool enabled,float paperScale){
 if(!(paperScale>0))throw std::invalid_argument("HDR paper white scale must be positive.");m_PaperScale=paperScale;if(enabled==m_Hdr)return;m_Hdr=enabled;
 const UINT rw=m_RenderWidth,rh=m_RenderHeight,dw=m_DisplayWidth,dh=m_DisplayHeight;m_RenderWidth=m_RenderHeight=m_DisplayWidth=m_DisplayHeight=0;for(auto& frame:m_OverlayFrames){frame.readable=false;frame.pixels.reset();}if(rw&&rh&&dw&&dh)Resize(rw,rh,dw,dh);}
void D3D12DisplayScaler::ResizeDisplay(UINT width,UINT height) {
 if(width==m_DisplayWidth && height==m_DisplayHeight)return;
 D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_DEFAULT;
 D3D12_RESOURCE_DESC d{};d.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;d.Width=width;d.Height=height;d.DepthOrArraySize=d.MipLevels=1;d.Format=m_Hdr?DXGI_FORMAT_R16G16B16A16_FLOAT:DXGI_FORMAT_R8G8B8A8_UNORM;d.SampleDesc.Count=1;d.Flags=D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS|D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
 Microsoft::WRL::ComPtr<ID3D12Resource> output;CheckDisplay(m_Device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&d,D3D12_RESOURCE_STATE_UNORDERED_ACCESS,nullptr,IID_PPV_ARGS(&output)));m_Scaled=std::move(output);m_Device->CreateRenderTargetView(m_Scaled.Get(),nullptr,m_OverlayRtv->GetCPUDescriptorHandleForHeapStart());for(auto& frame:m_OverlayFrames)frame.pixels.reset();
 D3D12_UNORDERED_ACCESS_VIEW_DESC uav{};uav.Format=d.Format;uav.ViewDimension=D3D12_UAV_DIMENSION_TEXTURE2D;auto handle=m_Heap->GetCPUDescriptorHandleForHeapStart();handle.ptr+=m_Stride;m_Device->CreateUnorderedAccessView(m_Scaled.Get(),nullptr,&uav,handle);m_DisplayWidth=width;m_DisplayHeight=height;
}
ID3D12DescriptorHeap* D3D12DisplayScaler::UploadOverlay(ID3D12GraphicsCommandList* list){
 if(!m_Overlay.width||!m_Overlay.height||m_Overlay.Pixels().empty()){if(m_Overlay.vertices&&!m_Overlay.vertices->empty())++m_OverlayIndex;return m_Heap.Get();}
 if((!m_Overlay.vertices&&(m_Overlay.x+m_Overlay.width>m_DisplayWidth||m_Overlay.y+m_Overlay.height>m_DisplayHeight))||m_Overlay.Pixels().size()!=size_t(m_Overlay.width)*m_Overlay.height*4)throw std::runtime_error("Invalid editor overlay bounds/pixels.");
 auto& frame=m_OverlayFrames[m_OverlayIndex++%2];if(frame.readable&&m_Overlay.cachedPixels&&frame.pixels==m_Overlay.cachedPixels)return frame.heap.Get();
 if(!frame.texture||frame.width<m_Overlay.width||frame.height<m_Overlay.height){
  frame.width=std::max(frame.width,(m_Overlay.width+63)&~63u);frame.height=std::max(frame.height,(m_Overlay.height+63)&~63u);frame.pitch=(frame.width*4+255)&~255u;
  D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_DEFAULT;D3D12_RESOURCE_DESC desc{};desc.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;desc.Width=frame.width;desc.Height=frame.height;desc.DepthOrArraySize=desc.MipLevels=1;desc.Format=DXGI_FORMAT_R8G8B8A8_UNORM;desc.SampleDesc.Count=1;
  CheckDisplay(m_Device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_COPY_DEST,nullptr,IID_PPV_ARGS(frame.texture.ReleaseAndGetAddressOf())));frame.readable=false;frame.pixels.reset();
  heap.Type=D3D12_HEAP_TYPE_UPLOAD;desc={};desc.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;desc.Width=UINT64(frame.pitch)*frame.height;desc.Height=1;desc.DepthOrArraySize=desc.MipLevels=1;desc.SampleDesc.Count=1;desc.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;CheckDisplay(m_Device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_GENERIC_READ,nullptr,IID_PPV_ARGS(frame.upload.ReleaseAndGetAddressOf())));
 }
 if(!frame.heap){D3D12_DESCRIPTOR_HEAP_DESC desc{};desc.Type=D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;desc.NumDescriptors=3;desc.Flags=D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;CheckDisplay(m_Device->CreateDescriptorHeap(&desc,IID_PPV_ARGS(&frame.heap)));}
 D3D12_SHADER_RESOURCE_VIEW_DESC sceneView{};sceneView.Format=m_Hdr?DXGI_FORMAT_R16G16B16A16_FLOAT:DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;sceneView.ViewDimension=D3D12_SRV_DIMENSION_TEXTURE2D;sceneView.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;sceneView.Texture2D.MipLevels=1;m_Device->CreateShaderResourceView(m_Source.Get(),&sceneView,frame.heap->GetCPUDescriptorHandleForHeapStart());D3D12_UNORDERED_ACCESS_VIEW_DESC sceneOutput{};sceneOutput.Format=m_Hdr?DXGI_FORMAT_R16G16B16A16_FLOAT:DXGI_FORMAT_R8G8B8A8_UNORM;sceneOutput.ViewDimension=D3D12_UAV_DIMENSION_TEXTURE2D;auto outputHandle=frame.heap->GetCPUDescriptorHandleForHeapStart();outputHandle.ptr+=m_Stride;m_Device->CreateUnorderedAccessView(m_Scaled.Get(),nullptr,&sceneOutput,outputHandle);
 D3D12_SHADER_RESOURCE_VIEW_DESC view{};view.Format=DXGI_FORMAT_R8G8B8A8_UNORM;view.ViewDimension=D3D12_SRV_DIMENSION_TEXTURE2D;view.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;view.Texture2D.MipLevels=1;auto handle=frame.heap->GetCPUDescriptorHandleForHeapStart();handle.ptr+=m_Stride*2;m_Device->CreateShaderResourceView(frame.texture.Get(),&view,handle);
 void* mapped=nullptr;D3D12_RANGE none{0,0};CheckDisplay(frame.upload->Map(0,&none,&mapped));for(unsigned y=0;y<m_Overlay.height;++y)std::memcpy(static_cast<unsigned char*>(mapped)+size_t(y)*frame.pitch,m_Overlay.Pixels().data()+size_t(y)*m_Overlay.width*4,size_t(m_Overlay.width)*4);frame.upload->Unmap(0,nullptr);
 D3D12_RESOURCE_BARRIER barrier{};barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;barrier.Transition={frame.texture.Get(),D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE|D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_COPY_DEST};if(frame.readable)list->ResourceBarrier(1,&barrier);
 D3D12_TEXTURE_COPY_LOCATION from{};from.pResource=frame.upload.Get();from.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;from.PlacedFootprint.Footprint={DXGI_FORMAT_R8G8B8A8_UNORM,frame.width,frame.height,1,frame.pitch};D3D12_TEXTURE_COPY_LOCATION to{};to.pResource=frame.texture.Get();to.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;D3D12_BOX box{0,0,0,m_Overlay.width,m_Overlay.height,1};list->CopyTextureRegion(&to,0,0,0,&from,&box);
 barrier.Transition.StateBefore=D3D12_RESOURCE_STATE_COPY_DEST;barrier.Transition.StateAfter=D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE|D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;list->ResourceBarrier(1,&barrier);frame.readable=true;frame.pixels=m_Overlay.cachedPixels;return frame.heap.Get();
}
void D3D12DisplayScaler::Record(ID3D12GraphicsCommandList* list,ID3D12Resource* back,bool aspect) {
 const auto desc=back->GetDesc();if(desc.Width!=m_DisplayWidth||desc.Height!=m_DisplayHeight)throw std::runtime_error("Display size mismatch.");
 auto transition=[&](ID3D12Resource* p,D3D12_RESOURCE_STATES from,D3D12_RESOURCE_STATES to){D3D12_RESOURCE_BARRIER b{};b.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;b.Transition={p,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,from,to};list->ResourceBarrier(1,&b);};
 if(m_RenderWidth==m_DisplayWidth&&m_RenderHeight==m_DisplayHeight&&m_Overlay.Pixels().empty()&&(!m_Overlay.vertices||m_Overlay.vertices->empty())) {
  transition(m_Source.Get(),D3D12_RESOURCE_STATE_COMMON,D3D12_RESOURCE_STATE_COPY_SOURCE);transition(back,D3D12_RESOURCE_STATE_PRESENT,D3D12_RESOURCE_STATE_COPY_DEST);
  list->CopyResource(back,m_Source.Get());transition(back,D3D12_RESOURCE_STATE_COPY_DEST,D3D12_RESOURCE_STATE_PRESENT);transition(m_Source.Get(),D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_COMMON);return;
 }
 transition(m_Source.Get(),D3D12_RESOURCE_STATE_COMMON,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
 float fitWidth=float(m_DisplayWidth),fitHeight=float(m_DisplayHeight);
 if(aspect){const float scale=std::min(fitWidth/m_RenderWidth,fitHeight/m_RenderHeight);fitWidth=m_RenderWidth*scale;fitHeight=m_RenderHeight*scale;}
 float values[16]={(m_DisplayWidth-fitWidth)*.5f,(m_DisplayHeight-fitHeight)*.5f,fitWidth,fitHeight,float(m_DisplayWidth),float(m_DisplayHeight),float(m_RenderWidth),float(m_RenderHeight),float(m_Overlay.x),float(m_Overlay.y),m_Overlay.vertices?0.f:float(m_Overlay.width),m_Overlay.vertices?0.f:float(m_Overlay.height),1,1,m_Hdr?1.f:0.f,m_PaperScale};
 auto* overlayHeap=UploadOverlay(list);if(m_Overlay.vertices){auto& frame=m_OverlayFrames[(m_OverlayIndex-1)%2];values[12]=frame.width?float(m_Overlay.width)/frame.width:1.f;values[13]=frame.height?float(m_Overlay.height)/frame.height:1.f;}ID3D12DescriptorHeap* heaps[]={overlayHeap};list->SetDescriptorHeaps(1,heaps);list->SetComputeRootSignature(m_Root.Get());list->SetPipelineState(m_State.Get());list->SetComputeRootDescriptorTable(0,overlayHeap->GetGPUDescriptorHandleForHeapStart());list->SetComputeRoot32BitConstants(1,16,values,0);list->Dispatch((m_DisplayWidth+7)/8,(m_DisplayHeight+7)/8,1);
 if(m_Overlay.vertices&&!m_Overlay.vertices->empty()){transition(m_Scaled.Get(),D3D12_RESOURCE_STATE_UNORDERED_ACCESS,D3D12_RESOURCE_STATE_RENDER_TARGET);DrawOverlay(list,overlayHeap,values);transition(m_Scaled.Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_UNORDERED_ACCESS);}
 transition(m_Source.Get(),D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_COMMON);
 transition(m_Scaled.Get(),D3D12_RESOURCE_STATE_UNORDERED_ACCESS,D3D12_RESOURCE_STATE_COPY_SOURCE);transition(back,D3D12_RESOURCE_STATE_PRESENT,D3D12_RESOURCE_STATE_COPY_DEST);list->CopyResource(back,m_Scaled.Get());transition(back,D3D12_RESOURCE_STATE_COPY_DEST,D3D12_RESOURCE_STATE_PRESENT);transition(m_Scaled.Get(),D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
}
}



namespace e999 {
void D3D12DisplayScaler::DrawOverlay(ID3D12GraphicsCommandList* list,ID3D12DescriptorHeap* heap,const float* constants){
 auto& frame=m_OverlayFrames[(m_OverlayIndex-1)%2];size_t bytes=m_Overlay.vertices->size()*sizeof(ViewportOverlayVertex);if(bytes>UINT_MAX)throw std::runtime_error("Editor overlay vertex limit exceeded.");
 if(frame.vertexCapacity<bytes){D3D12_HEAP_PROPERTIES properties{};properties.Type=D3D12_HEAP_TYPE_UPLOAD;D3D12_RESOURCE_DESC desc{};desc.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;desc.Width=(bytes+65535)&~size_t(65535);desc.Height=1;desc.DepthOrArraySize=desc.MipLevels=1;desc.SampleDesc.Count=1;desc.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;CheckDisplay(m_Device->CreateCommittedResource(&properties,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_GENERIC_READ,nullptr,IID_PPV_ARGS(frame.vertices.ReleaseAndGetAddressOf())));frame.vertexCapacity=desc.Width;frame.vertexData.reset();}
 if(frame.vertexData!=m_Overlay.vertices){void* mapped=nullptr;D3D12_RANGE none{0,0};CheckDisplay(frame.vertices->Map(0,&none,&mapped));std::memcpy(mapped,m_Overlay.vertices->data(),bytes);frame.vertices->Unmap(0,nullptr);frame.vertexData=m_Overlay.vertices;}
 auto target=m_OverlayRtv->GetCPUDescriptorHandleForHeapStart();list->OMSetRenderTargets(1,&target,FALSE,nullptr);D3D12_VIEWPORT viewport{0,0,float(m_DisplayWidth),float(m_DisplayHeight),0,1};D3D12_RECT scissor{0,0,LONG(m_DisplayWidth),LONG(m_DisplayHeight)};list->RSSetViewports(1,&viewport);list->RSSetScissorRects(1,&scissor);list->SetGraphicsRootSignature(m_Root.Get());list->SetPipelineState(m_Hdr?m_OverlayHdrState.Get():m_OverlayState.Get());list->SetGraphicsRootDescriptorTable(0,heap->GetGPUDescriptorHandleForHeapStart());list->SetGraphicsRoot32BitConstants(1,16,constants,0);list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);D3D12_VERTEX_BUFFER_VIEW vertices{frame.vertices->GetGPUVirtualAddress(),UINT(bytes),sizeof(ViewportOverlayVertex)};list->IASetVertexBuffers(0,1,&vertices);list->DrawInstanced(UINT(m_Overlay.vertices->size()),1,0,0);
}
}
