#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "GameUiRenderer.h"
#include "Engine/renderer/D3D11/D3D11Device.h"
#include <d3d11on12.h>
#include <d2d1_3.h>
#include <dwrite_3.h>
#include <wincodec.h>
#include <d3dcompiler.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <stdexcept>
#include <tuple>
using Microsoft::WRL::ComPtr;
namespace e999 {
namespace {
void Check(HRESULT hr,const char* what){if(FAILED(hr))throw std::runtime_error(std::string("Game UI: ")+what+" failed (HRESULT "+std::to_string(unsigned(hr))+").");}
std::wstring Wide(const std::string& value){int n=MultiByteToWideChar(CP_UTF8,0,value.data(),int(value.size()),nullptr,0);std::wstring result(n,0);MultiByteToWideChar(CP_UTF8,0,value.data(),int(value.size()),result.data(),n);return result;}
D2D1_COLOR_F Color(const std::array<float,4>& c){return D2D1::ColorF(c[0],c[1],c[2],c[3]);}
constexpr float CanvasWidth=1280,CanvasHeight=720;
const char* CompositeShader=R"(
float4 Vertex(uint id:SV_VertexID):SV_Position{float2 p=float2((id<<1)&2,id&2);return float4(p*float2(2,-2)+float2(-1,1),0,1);}
Texture2D<float4> layer:register(t0);
cbuffer Hdr:register(b0){float paperScale;};
float4 Pixel(float4 position:SV_Position):SV_Target{return layer.Load(int3(position.xy,0));}
float3 Decode(float3 c){return lerp(c/12.92,pow(max(c+.055,0)/1.055,2.4),step(.04045,c));}
float4 PixelHdr(float4 position:SV_Position):SV_Target{float4 c=layer.Load(int3(position.xy,0));if(c.a<=0)return 0;return float4(Decode(saturate(c.rgb/c.a))*c.a*paperScale,c.a);}
)";
}
struct GameUiRenderer::Impl{
 // WIC needs COM on this thread; the engine thread may not have initialised it.
 struct Com{HRESULT result=CoInitializeEx(nullptr,COINIT_MULTITHREADED);~Com(){if(SUCCEEDED(result))CoUninitialize();}} com;
 ID3D12Device* device=nullptr;ComPtr<ID3D11Device> d11;ComPtr<ID3D11DeviceContext> context;ComPtr<ID3D11On12Device> on12;
 ComPtr<ID2D1Factory3> d2dFactory;ComPtr<ID2D1Device2> d2dDevice;ComPtr<ID2D1DeviceContext2> d2d;ComPtr<IDWriteFactory5> dwrite;ComPtr<IWICImagingFactory> wic;
 ComPtr<IDWriteFontCollection1> customFonts;std::vector<std::string> fontFiles;std::filesystem::path root;
 std::map<std::filesystem::path,ComPtr<ID2D1Bitmap1>> images;std::map<std::tuple<std::wstring,float,unsigned,bool>,ComPtr<IDWriteTextFormat>> formats;
 ComPtr<ID3D12Resource> layer,hudless;ComPtr<ID3D11Resource> wrapped;ComPtr<ID2D1Bitmap1> target;UINT width=0,height=0;
 std::map<std::string,GameUiNode> drawn;bool visible=false;std::uint64_t draws=0;D3D12_RESOURCE_STATES hudlessState=D3D12_RESOURCE_STATE_COMMON;
 ComPtr<ID3D12RootSignature> root12;ComPtr<ID3D12PipelineState> pso,psoHdr;float paperScale=2.5f;ComPtr<ID3D12DescriptorHeap> srvHeap,rtvHeap;
 // D3D11 backend (on12 null): the layer is a D3D11 texture drawn and composited on the immediate context.
 ComPtr<ID3D11Texture2D> layer11;ComPtr<ID3D11ShaderResourceView> layerView11;ComPtr<ID3D11VertexShader> vs11;ComPtr<ID3D11PixelShader> ps11,psHdr11;
 ComPtr<ID3D11BlendState> blend11;ComPtr<ID3D11RasterizerState> raster11;ComPtr<ID3D11DepthStencilState> depth11;ComPtr<ID3D11Buffer> constants11;
 struct Box{std::string id;bool button;unsigned order;D2D1_RECT_F rect;};std::vector<Box> boxes;
 IDWriteTextFormat* Format(const std::string& family,float size,unsigned align,bool wrap){
  auto name=family.empty()?std::wstring(L"Segoe UI"):Wide(family);auto key=std::make_tuple(name,size,align,wrap);auto found=formats.find(key);if(found!=formats.end())return found->second.Get();
  IDWriteFontCollection* collection=nullptr;UINT32 index=0;BOOL exists=FALSE;if(customFonts&&SUCCEEDED(customFonts->FindFamilyName(name.c_str(),&index,&exists))&&exists)collection=customFonts.Get();
  ComPtr<IDWriteTextFormat> format;Check(dwrite->CreateTextFormat(name.c_str(),collection,DWRITE_FONT_WEIGHT_NORMAL,DWRITE_FONT_STYLE_NORMAL,DWRITE_FONT_STRETCH_NORMAL,size,L"",&format),"text format");
  format->SetTextAlignment(align==1?DWRITE_TEXT_ALIGNMENT_CENTER:align==2?DWRITE_TEXT_ALIGNMENT_TRAILING:DWRITE_TEXT_ALIGNMENT_LEADING);format->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);format->SetWordWrapping(wrap?DWRITE_WORD_WRAPPING_WRAP:DWRITE_WORD_WRAPPING_NO_WRAP);
  ComPtr<IDWriteInlineObject> ellipsis;if(SUCCEEDED(dwrite->CreateEllipsisTrimmingSign(format.Get(),&ellipsis))){DWRITE_TRIMMING trimming{DWRITE_TRIMMING_GRANULARITY_CHARACTER,0,0};format->SetTrimming(&trimming,ellipsis.Get());}
  if(formats.size()>256)formats.clear();return formats.emplace(key,format).first->second.Get();}
 ID2D1Bitmap1* Image(const std::string& reference){
  auto path=root/std::filesystem::u8path(reference);auto found=images.find(path);if(found!=images.end())return found->second.Get();
  ComPtr<IWICBitmapDecoder> decoder;Check(wic->CreateDecoderFromFilename(path.c_str(),nullptr,GENERIC_READ,WICDecodeMetadataCacheOnLoad,&decoder),"UI image open");ComPtr<IWICBitmapFrameDecode> frame;Check(decoder->GetFrame(0,&frame),"UI image frame");
  ComPtr<IWICFormatConverter> converter;Check(wic->CreateFormatConverter(&converter),"UI image converter");Check(converter->Initialize(frame.Get(),GUID_WICPixelFormat32bppPBGRA,WICBitmapDitherTypeNone,nullptr,0,WICBitmapPaletteTypeMedianCut),"UI image conversion");
  ComPtr<ID2D1Bitmap1> bitmap;Check(d2d->CreateBitmapFromWicBitmap(converter.Get(),nullptr,&bitmap),"UI image upload");if(images.size()>256)images.clear();return images.emplace(path,bitmap).first->second.Get();}
 void Resize(UINT w,UINT h){
  target.Reset();wrapped.Reset();layer.Reset();hudless.Reset();layer11.Reset();layerView11.Reset();width=w;height=h;hudlessState=D3D12_RESOURCE_STATE_COMMON;context->Flush();
  if(!on12){D3D11_TEXTURE2D_DESC desc{};desc.Width=w;desc.Height=h;desc.MipLevels=desc.ArraySize=1;desc.Format=DXGI_FORMAT_B8G8R8A8_UNORM;desc.SampleDesc.Count=1;desc.BindFlags=D3D11_BIND_RENDER_TARGET|D3D11_BIND_SHADER_RESOURCE;
   Check(d11->CreateTexture2D(&desc,nullptr,&layer11),"UI layer allocation");Check(d11->CreateShaderResourceView(layer11.Get(),nullptr,&layerView11),"UI layer view");wrapped=layer11;
   ComPtr<IDXGISurface> surface;Check(layer11.As(&surface),"UI surface");auto properties=D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_TARGET|D2D1_BITMAP_OPTIONS_CANNOT_DRAW,D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM,D2D1_ALPHA_MODE_PREMULTIPLIED));Check(d2d->CreateBitmapFromDxgiSurface(surface.Get(),&properties,&target),"UI target");
   drawn.clear();return;}
  D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_DEFAULT;D3D12_RESOURCE_DESC desc{};desc.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;desc.Width=w;desc.Height=h;desc.DepthOrArraySize=desc.MipLevels=1;desc.Format=DXGI_FORMAT_B8G8R8A8_UNORM;desc.SampleDesc.Count=1;desc.Flags=D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
  Check(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,nullptr,IID_PPV_ARGS(&layer)),"UI layer allocation");layer->SetName(L"Game UI layer");
  D3D11_RESOURCE_FLAGS flags{D3D11_BIND_RENDER_TARGET};Check(on12->CreateWrappedResource(layer.Get(),&flags,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,IID_PPV_ARGS(&wrapped)),"UI layer wrap");
  ComPtr<IDXGISurface> surface;Check(wrapped.As(&surface),"UI surface");auto properties=D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_TARGET|D2D1_BITMAP_OPTIONS_CANNOT_DRAW,D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM,D2D1_ALPHA_MODE_PREMULTIPLIED));Check(d2d->CreateBitmapFromDxgiSurface(surface.Get(),&properties,&target),"UI target");
  D3D12_SHADER_RESOURCE_VIEW_DESC view{};view.Format=DXGI_FORMAT_B8G8R8A8_UNORM;view.ViewDimension=D3D12_SRV_DIMENSION_TEXTURE2D;view.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;view.Texture2D.MipLevels=1;device->CreateShaderResourceView(layer.Get(),&view,srvHeap->GetCPUDescriptorHandleForHeapStart());
  drawn.clear();}
 void Draw(const std::map<std::string,GameUiNode>& nodes){
  const float scale=std::min(width/CanvasWidth,height/CanvasHeight),ox=(width-CanvasWidth*scale)*.5f,oy=(height-CanvasHeight*scale)*.5f;
  std::vector<std::pair<std::string,const GameUiNode*>> order;for(auto& pair:nodes)if(pair.second.visible)order.push_back({pair.first,&pair.second});std::stable_sort(order.begin(),order.end(),[](auto& a,auto& b){return a.second->order<b.second->order;});
  boxes.clear();ID3D11Resource* resources[]={wrapped.Get()};if(on12)on12->AcquireWrappedResources(resources,1);d2d->SetTarget(target.Get());d2d->BeginDraw();d2d->Clear(D2D1::ColorF(0,0,0,0));d2d->SetTransform(D2D1::Matrix3x2F::Scale(scale,scale)*D2D1::Matrix3x2F::Translation(ox,oy));d2d->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
  ComPtr<ID2D1SolidColorBrush> brush;Check(d2d->CreateSolidColorBrush(D2D1::ColorF(0,0,0,0),&brush),"UI brush");
  for(auto& [id,node]:order){const auto& r=node->rect;const D2D1_RECT_F rect=D2D1::RectF(r[0],r[1],r[0]+r[2],r[1]+r[3]);
   boxes.push_back({id,node->kind=="button"||node->kind=="input",node->order,D2D1::RectF(ox+rect.left*scale,oy+rect.top*scale,ox+rect.right*scale,oy+rect.bottom*scale)});
   if(node->kind=="image"){if(!node->image.empty()){try{auto* bitmap=Image(node->image);d2d->DrawBitmap(bitmap,rect,node->color[3],D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);}catch(const std::exception&){brush->SetColor(D2D1::ColorF(1,0,1,1));d2d->FillRectangle(rect,brush.Get());}}continue;}
   if(node->kind=="progress"){brush->SetColor(D2D1::ColorF(24/255.f,24/255.f,28/255.f,node->color[3]));d2d->FillRectangle(rect,brush.Get());auto filled=rect;filled.right=rect.left+(rect.right-rect.left)*std::clamp(node->value,0.f,1.f);brush->SetColor(Color(node->color));d2d->FillRectangle(filled,brush.Get());}
   else if(node->color[3]>0){brush->SetColor(Color(node->color));if(node->kind=="button"||node->kind=="input")d2d->FillRoundedRectangle(D2D1::RoundedRect(rect,4,4),brush.Get());else d2d->FillRectangle(rect,brush.Get());}
   if(!node->text.empty()&&node->textColor[3]>0){const float size=node->fontSize>0?node->fontSize:std::max(12.f,r[3]*.45f);const auto text=Wide(node->text);const bool wrap=text.find(L'\n')!=std::wstring::npos;
    auto* format=Format(node->font,size,node->align,wrap);brush->SetColor(Color(node->textColor));auto inner=rect;inner.left+=8;inner.right-=8;d2d->DrawText(text.c_str(),UINT32(text.size()),format,inner,brush.Get(),D2D1_DRAW_TEXT_OPTIONS_CLIP|D2D1_DRAW_TEXT_OPTIONS_ENABLE_COLOR_FONT);}
  }
  const HRESULT result=d2d->EndDraw();d2d->SetTarget(nullptr);if(on12){on12->ReleaseWrappedResources(resources,1);context->Flush();}Check(result,"UI draw");++draws;}
};
GameUiRenderer::GameUiRenderer(const D3D12Device& device,ID3D12CommandQueue* queue):m_Impl(std::make_unique<Impl>()){
 auto& m=*m_Impl;m.device=device.GetDevice();IUnknown* queues[]={queue};
 Check(D3D11On12CreateDevice(m.device,D3D11_CREATE_DEVICE_BGRA_SUPPORT,nullptr,0,queues,1,0,&m.d11,&m.context,nullptr),"D3D11On12 device");Check(m.d11.As(&m.on12),"D3D11On12 interface");
 D2D1_FACTORY_OPTIONS options{};Check(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED,__uuidof(ID2D1Factory3),&options,reinterpret_cast<void**>(m.d2dFactory.GetAddressOf())),"Direct2D factory");
 ComPtr<IDXGIDevice> dxgi;Check(m.d11.As(&dxgi),"DXGI device");Check(m.d2dFactory->CreateDevice(dxgi.Get(),&m.d2dDevice),"Direct2D device");Check(m.d2dDevice->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE,&m.d2d),"Direct2D context");
 Check(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED,__uuidof(IDWriteFactory5),reinterpret_cast<IUnknown**>(m.dwrite.GetAddressOf())),"DirectWrite factory");
 Check(CoCreateInstance(CLSID_WICImagingFactory,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&m.wic)),"WIC factory");
 D3D12_DESCRIPTOR_HEAP_DESC srv{D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV,1,D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE,0};Check(m.device->CreateDescriptorHeap(&srv,IID_PPV_ARGS(&m.srvHeap)),"UI SRV heap");
 D3D12_DESCRIPTOR_HEAP_DESC rtv{D3D12_DESCRIPTOR_HEAP_TYPE_RTV,1,D3D12_DESCRIPTOR_HEAP_FLAG_NONE,0};Check(m.device->CreateDescriptorHeap(&rtv,IID_PPV_ARGS(&m.rtvHeap)),"UI RTV heap");
 D3D12_DESCRIPTOR_RANGE range{D3D12_DESCRIPTOR_RANGE_TYPE_SRV,1,0,0,0};D3D12_ROOT_PARAMETER parameters[2]{};parameters[0].ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;parameters[0].DescriptorTable={1,&range};parameters[0].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
 parameters[1].ParameterType=D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;parameters[1].Constants={0,0,1};parameters[1].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
 D3D12_ROOT_SIGNATURE_DESC rootDesc{2,parameters,0,nullptr,D3D12_ROOT_SIGNATURE_FLAG_NONE};ComPtr<ID3DBlob> blob,errors;Check(D3D12SerializeRootSignature(&rootDesc,D3D_ROOT_SIGNATURE_VERSION_1,&blob,&errors),"UI root serialization");Check(m.device->CreateRootSignature(0,blob->GetBufferPointer(),blob->GetBufferSize(),IID_PPV_ARGS(&m.root12)),"UI root signature");
 ComPtr<ID3DBlob> vs,ps;Check(D3DCompile(CompositeShader,strlen(CompositeShader),"GameUi",nullptr,nullptr,"Vertex","vs_5_0",D3DCOMPILE_OPTIMIZATION_LEVEL3,0,&vs,&errors),"UI vertex shader");Check(D3DCompile(CompositeShader,strlen(CompositeShader),"GameUi",nullptr,nullptr,"Pixel","ps_5_0",D3DCOMPILE_OPTIMIZATION_LEVEL3,0,&ps,&errors),"UI pixel shader");
 D3D12_GRAPHICS_PIPELINE_STATE_DESC pso{};pso.pRootSignature=m.root12.Get();pso.VS={vs->GetBufferPointer(),vs->GetBufferSize()};pso.PS={ps->GetBufferPointer(),ps->GetBufferSize()};
 auto& blend=pso.BlendState.RenderTarget[0];blend.BlendEnable=TRUE;blend.SrcBlend=D3D12_BLEND_ONE;blend.DestBlend=D3D12_BLEND_INV_SRC_ALPHA;blend.BlendOp=D3D12_BLEND_OP_ADD;blend.SrcBlendAlpha=D3D12_BLEND_ONE;blend.DestBlendAlpha=D3D12_BLEND_INV_SRC_ALPHA;blend.BlendOpAlpha=D3D12_BLEND_OP_ADD;blend.RenderTargetWriteMask=D3D12_COLOR_WRITE_ENABLE_ALL;
 pso.SampleMask=UINT_MAX;pso.RasterizerState.FillMode=D3D12_FILL_MODE_SOLID;pso.RasterizerState.CullMode=D3D12_CULL_MODE_NONE;pso.RasterizerState.DepthClipEnable=TRUE;pso.PrimitiveTopologyType=D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;pso.NumRenderTargets=1;pso.RTVFormats[0]=DXGI_FORMAT_R8G8B8A8_UNORM;pso.SampleDesc.Count=1;
 Check(m.device->CreateGraphicsPipelineState(&pso,IID_PPV_ARGS(&m.pso)),"UI pipeline");
 ComPtr<ID3DBlob> hdr;Check(D3DCompile(CompositeShader,strlen(CompositeShader),"GameUi",nullptr,nullptr,"PixelHdr","ps_5_0",D3DCOMPILE_OPTIMIZATION_LEVEL3,0,&hdr,&errors),"UI HDR pixel shader");pso.PS={hdr->GetBufferPointer(),hdr->GetBufferSize()};pso.RTVFormats[0]=DXGI_FORMAT_R16G16B16A16_FLOAT;Check(m.device->CreateGraphicsPipelineState(&pso,IID_PPV_ARGS(&m.psoHdr)),"UI HDR pipeline");
}
GameUiRenderer::GameUiRenderer(const D3D11Device& device):m_Impl(std::make_unique<Impl>()){
 auto& m=*m_Impl;m.d11=device.GetDevice();m.context=device.GetContext();
 D2D1_FACTORY_OPTIONS options{};Check(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED,__uuidof(ID2D1Factory3),&options,reinterpret_cast<void**>(m.d2dFactory.GetAddressOf())),"Direct2D factory");
 ComPtr<IDXGIDevice> dxgi;Check(m.d11.As(&dxgi),"DXGI device");Check(m.d2dFactory->CreateDevice(dxgi.Get(),&m.d2dDevice),"Direct2D device");Check(m.d2dDevice->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE,&m.d2d),"Direct2D context");
 Check(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED,__uuidof(IDWriteFactory5),reinterpret_cast<IUnknown**>(m.dwrite.GetAddressOf())),"DirectWrite factory");
 Check(CoCreateInstance(CLSID_WICImagingFactory,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&m.wic)),"WIC factory");
 ComPtr<ID3DBlob> vs,ps,hdr,errors;Check(D3DCompile(CompositeShader,strlen(CompositeShader),"GameUi",nullptr,nullptr,"Vertex","vs_5_0",D3DCOMPILE_OPTIMIZATION_LEVEL3,0,&vs,&errors),"UI vertex shader");
 Check(D3DCompile(CompositeShader,strlen(CompositeShader),"GameUi",nullptr,nullptr,"Pixel","ps_5_0",D3DCOMPILE_OPTIMIZATION_LEVEL3,0,&ps,&errors),"UI pixel shader");
 Check(D3DCompile(CompositeShader,strlen(CompositeShader),"GameUi",nullptr,nullptr,"PixelHdr","ps_5_0",D3DCOMPILE_OPTIMIZATION_LEVEL3,0,&hdr,&errors),"UI HDR pixel shader");
 Check(m.d11->CreateVertexShader(vs->GetBufferPointer(),vs->GetBufferSize(),nullptr,&m.vs11),"UI vertex shader");Check(m.d11->CreatePixelShader(ps->GetBufferPointer(),ps->GetBufferSize(),nullptr,&m.ps11),"UI pixel shader");Check(m.d11->CreatePixelShader(hdr->GetBufferPointer(),hdr->GetBufferSize(),nullptr,&m.psHdr11),"UI HDR pixel shader");
 D3D11_BLEND_DESC blend{};auto& rt=blend.RenderTarget[0];rt.BlendEnable=TRUE;rt.SrcBlend=D3D11_BLEND_ONE;rt.DestBlend=D3D11_BLEND_INV_SRC_ALPHA;rt.BlendOp=D3D11_BLEND_OP_ADD;rt.SrcBlendAlpha=D3D11_BLEND_ONE;rt.DestBlendAlpha=D3D11_BLEND_INV_SRC_ALPHA;rt.BlendOpAlpha=D3D11_BLEND_OP_ADD;rt.RenderTargetWriteMask=D3D11_COLOR_WRITE_ENABLE_ALL;Check(m.d11->CreateBlendState(&blend,&m.blend11),"UI blend");
 D3D11_RASTERIZER_DESC raster{};raster.FillMode=D3D11_FILL_SOLID;raster.CullMode=D3D11_CULL_NONE;raster.DepthClipEnable=TRUE;Check(m.d11->CreateRasterizerState(&raster,&m.raster11),"UI rasterizer");
 D3D11_DEPTH_STENCIL_DESC depth{};depth.DepthEnable=FALSE;depth.DepthWriteMask=D3D11_DEPTH_WRITE_MASK_ZERO;depth.DepthFunc=D3D11_COMPARISON_ALWAYS;Check(m.d11->CreateDepthStencilState(&depth,&m.depth11),"UI depth");
 D3D11_BUFFER_DESC constants{16,D3D11_USAGE_DYNAMIC,D3D11_BIND_CONSTANT_BUFFER,D3D11_CPU_ACCESS_WRITE,0,0};Check(m.d11->CreateBuffer(&constants,nullptr,&m.constants11),"UI constants");
}
void GameUiRenderer::Composite(ID3D11RenderTargetView* targetView,bool hdr){
 auto& m=*m_Impl;if(!m.visible||!m.layer11||!targetView)return;auto* c=m.context.Get();
 D3D11_MAPPED_SUBRESOURCE mapped{};Check(c->Map(m.constants11.Get(),0,D3D11_MAP_WRITE_DISCARD,0,&mapped),"UI constants map");const float values[4]{m.paperScale,0,0,0};std::memcpy(mapped.pData,values,sizeof(values));c->Unmap(m.constants11.Get(),0);
 const float factor[4]{};D3D11_VIEWPORT viewport{0,0,float(m.width),float(m.height),0,1};c->OMSetRenderTargets(1,&targetView,nullptr);c->OMSetBlendState(m.blend11.Get(),factor,0xFFFFFFFF);c->OMSetDepthStencilState(m.depth11.Get(),0);c->RSSetState(m.raster11.Get());c->RSSetViewports(1,&viewport);
 c->IASetInputLayout(nullptr);c->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);c->VSSetShader(m.vs11.Get(),nullptr,0);c->PSSetShader(hdr?m.psHdr11.Get():m.ps11.Get(),nullptr,0);
 ID3D11ShaderResourceView* view=m.layerView11.Get();c->PSSetShaderResources(0,1,&view);ID3D11Buffer* buffer=m.constants11.Get();c->PSSetConstantBuffers(0,1,&buffer);c->Draw(3,0);
 ID3D11ShaderResourceView* none=nullptr;c->PSSetShaderResources(0,1,&none);ID3D11RenderTargetView* noTarget=nullptr;c->OMSetRenderTargets(1,&noTarget,nullptr);c->OMSetBlendState(nullptr,factor,0xFFFFFFFF);}
GameUiRenderer::~GameUiRenderer(){if(m_Impl&&m_Impl->context){m_Impl->target.Reset();m_Impl->wrapped.Reset();m_Impl->context->Flush();}}
void GameUiRenderer::Prepare(const std::map<std::string,GameUiNode>& nodes,UINT width,UINT height,const std::filesystem::path& assetRoot,const std::vector<std::string>& fonts){
 auto& m=*m_Impl;bool any=false;for(auto& pair:nodes)any|=pair.second.visible;m.visible=any&&width&&height;if(!m.visible){m.boxes.clear();m.drawn.clear();return;}
 if(assetRoot!=m.root){m.root=assetRoot;m.images.clear();}
 if(fonts!=m.fontFiles){m.fontFiles=fonts;m.customFonts.Reset();m.formats.clear();m.drawn.clear();
  if(!fonts.empty()){ComPtr<IDWriteFontSetBuilder1> builder;ComPtr<IDWriteFontSetBuilder> base;Check(m.dwrite->CreateFontSetBuilder(&base),"font set builder");Check(base.As(&builder),"font set builder 1");
   for(auto& font:fonts){ComPtr<IDWriteFontFile> file;if(SUCCEEDED(m.dwrite->CreateFontFileReference((assetRoot/std::filesystem::u8path(font)).c_str(),nullptr,&file)))builder->AddFontFile(file.Get());}
   ComPtr<IDWriteFontSet> set;Check(builder->CreateFontSet(&set),"font set");Check(m.dwrite->CreateFontCollectionFromFontSet(set.Get(),&m.customFonts),"font collection");}}
 if(width!=m.width||height!=m.height)m.Resize(width,height);
 if(nodes==m.drawn)return;m.Draw(nodes);m.drawn=nodes;
}
bool GameUiRenderer::Visible()const{return m_Impl->visible&&(m_Impl->layer||m_Impl->layer11);}
void GameUiRenderer::Record(ID3D12GraphicsCommandList* list,ID3D12Resource* back,bool keepHudless){
 auto& m=*m_Impl;if(!Visible())return;const auto desc=back->GetDesc();if(desc.Width!=m.width||desc.Height!=m.height)return;
 D3D12_RESOURCE_BARRIER barriers[2]{};auto transition=[&](D3D12_RESOURCE_BARRIER& b,ID3D12Resource* r,D3D12_RESOURCE_STATES from,D3D12_RESOURCE_STATES to){b.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;b.Transition={r,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,from,to};};
 if(keepHudless){
  if(!m.hudless){D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_DEFAULT;auto hd=desc;hd.Flags=D3D12_RESOURCE_FLAG_NONE;Check(m.device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&hd,D3D12_RESOURCE_STATE_COPY_DEST,nullptr,IID_PPV_ARGS(&m.hudless)),"HUD-less copy");m.hudlessState=D3D12_RESOURCE_STATE_COPY_DEST;}
  transition(barriers[0],back,D3D12_RESOURCE_STATE_PRESENT,D3D12_RESOURCE_STATE_COPY_SOURCE);UINT count=1;if(m.hudlessState!=D3D12_RESOURCE_STATE_COPY_DEST){transition(barriers[1],m.hudless.Get(),m.hudlessState,D3D12_RESOURCE_STATE_COPY_DEST);count=2;}list->ResourceBarrier(count,barriers);
  list->CopyResource(m.hudless.Get(),back);transition(barriers[0],back,D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_RENDER_TARGET);transition(barriers[1],m.hudless.Get(),D3D12_RESOURCE_STATE_COPY_DEST,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE|D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);list->ResourceBarrier(2,barriers);m.hudlessState=D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE|D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
 }else{transition(barriers[0],back,D3D12_RESOURCE_STATE_PRESENT,D3D12_RESOURCE_STATE_RENDER_TARGET);list->ResourceBarrier(1,barriers);}
 const bool hdr=desc.Format==DXGI_FORMAT_R16G16B16A16_FLOAT;D3D12_RENDER_TARGET_VIEW_DESC view{};view.Format=hdr?DXGI_FORMAT_R16G16B16A16_FLOAT:DXGI_FORMAT_R8G8B8A8_UNORM;view.ViewDimension=D3D12_RTV_DIMENSION_TEXTURE2D;const auto rtv=m.rtvHeap->GetCPUDescriptorHandleForHeapStart();m.device->CreateRenderTargetView(back,&view,rtv);
 ID3D12DescriptorHeap* heaps[]={m.srvHeap.Get()};list->SetDescriptorHeaps(1,heaps);list->SetGraphicsRootSignature(m.root12.Get());list->SetGraphicsRootDescriptorTable(0,m.srvHeap->GetGPUDescriptorHandleForHeapStart());list->SetGraphicsRoot32BitConstants(1,1,&m.paperScale,0);list->SetPipelineState(hdr?m.psoHdr.Get():m.pso.Get());
 D3D12_VIEWPORT viewport{0,0,float(m.width),float(m.height),0,1};D3D12_RECT scissor{0,0,LONG(m.width),LONG(m.height)};list->RSSetViewports(1,&viewport);list->RSSetScissorRects(1,&scissor);list->OMSetRenderTargets(1,&rtv,FALSE,nullptr);list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);list->DrawInstanced(3,1,0,0);
 transition(barriers[0],back,D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_PRESENT);list->ResourceBarrier(1,barriers);
}
ID3D12Resource* GameUiRenderer::Hudless()const{return m_Impl->hudless.Get();}
ID3D12Resource* GameUiRenderer::Layer()const{return m_Impl->layer.Get();}
// Boxes are kept in draw order, so the last box under the point is the topmost one.
std::array<float,2> GameUiRenderer::CanvasPoint(float x,float y,UINT width,UINT height){const float scale=std::min(width/CanvasWidth,height/CanvasHeight),ox=(width-CanvasWidth*scale)*.5f,oy=(height-CanvasHeight*scale)*.5f;return {(x-ox)/scale,(y-oy)/scale};}
GameUiRenderer::Hit GameUiRenderer::HitTest(float x,float y)const{Hit hit;if(!m_Impl->visible)return hit;const Impl::Box* top=nullptr;for(auto& box:m_Impl->boxes)if(x>=box.rect.left&&x<box.rect.right&&y>=box.rect.top&&y<box.rect.bottom)top=&box;if(top){hit.consumed=true;if(top->button)hit.button=top->id;}return hit;}
void GameUiRenderer::SetPaperWhiteScale(float scale){if(!(scale>0))throw std::invalid_argument("UI paper white scale must be positive.");m_Impl->paperScale=scale;}
unsigned GameUiRenderer::Count()const{return unsigned(m_Impl->drawn.size());}
std::uint64_t GameUiRenderer::Draws()const{return m_Impl->draws;}
}
