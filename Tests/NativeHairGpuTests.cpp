#include "Engine/renderer/D3D12/D3D12RtRenderer.h"
#include "Engine/renderer/D3D12/D3D12CommandContext.h"
#include "Engine/renderer/resources/CubeMesh.h"
#include "Engine/world/Scene.h"
#include "Engine/assets/ModelLoader.h"
#include <DirectXPackedVector.h>
#include <d3d12sdklayers.h>
#include "Engine/renderer/resources/Texture.h"
#include <iostream>
#include <fstream>
#include <stdexcept>
#include <cstring>
#include <cmath>
using namespace e999;
using Microsoft::WRL::ComPtr;
using namespace DirectX;
static void Check(HRESULT hr){if(FAILED(hr))throw std::runtime_error("Material test D3D12 operation failed");}
static void Need(bool valid,const char* message){if(!valid)throw std::runtime_error(message);}
static ComPtr<ID3D12Resource> Readback(ID3D12Device* device,UINT64 bytes){
    D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_READBACK;
    D3D12_RESOURCE_DESC desc{};desc.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;desc.Width=bytes;
    desc.Height=desc.DepthOrArraySize=desc.MipLevels=desc.SampleDesc.Count=1;desc.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    ComPtr<ID3D12Resource> result;Check(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_COPY_DEST,nullptr,IID_PPV_ARGS(&result)));return result;
}
static std::vector<float> Pixels(D3D12Device& device,D3D12CommandContext& context,D3D12RtRenderer& renderer,bool motion=false,bool resolved=false){
    context.WaitForGpu();auto* image=motion?renderer.MotionImage():(resolved?renderer.ResolvedImage():renderer.RadianceImage());auto desc=image->GetDesc();D3D12_PLACED_SUBRESOURCE_FOOTPRINT layout{};UINT64 bytes=0;
    device.GetDevice()->GetCopyableFootprints(&desc,0,1,0,&layout,nullptr,nullptr,&bytes);auto buffer=Readback(device.GetDevice(),bytes);
    context.ExecuteCompute([&](ID3D12GraphicsCommandList* list){D3D12_RESOURCE_BARRIER b{};b.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        b.Transition={image,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,D3D12_RESOURCE_STATE_UNORDERED_ACCESS,D3D12_RESOURCE_STATE_COPY_SOURCE};list->ResourceBarrier(1,&b);
        D3D12_TEXTURE_COPY_LOCATION dst{};dst.pResource=buffer.Get();dst.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;dst.PlacedFootprint=layout;
        D3D12_TEXTURE_COPY_LOCATION src{};src.pResource=image;src.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;list->CopyTextureRegion(&dst,0,0,0,&src,nullptr);
        std::swap(b.Transition.StateBefore,b.Transition.StateAfter);list->ResourceBarrier(1,&b);});
    void* mapped=nullptr;D3D12_RANGE read{0,SIZE_T(bytes)};Check(buffer->Map(0,&read,&mapped));std::vector<float> pixels;
    for(UINT y=0;y<desc.Height;++y){auto* row=reinterpret_cast<const PackedVector::HALF*>(static_cast<const unsigned char*>(mapped)+layout.Offset+y*layout.Footprint.RowPitch);
        for(UINT x=0;x<desc.Width;++x)for(UINT c=0;c<(motion?2u:3u);++c){float f=PackedVector::XMConvertHalfToFloat(row[x*(motion?2:4)+c]);Need(std::isfinite(f)&&(motion||f>=0),"Nonfinite/negative cache radiance");pixels.push_back(f);}}
    D3D12_RANGE none{0,0};buffer->Unmap(0,&none);return pixels;
}
int main(int argc,char** argv){try{
 Need(argc>=2,"Pass an E999 hair model with its curve companion.");bool quick=argc>=3&&std::string(argv[2])=="--quick";std::cout.setf(std::ios::unitbuf);
 ComPtr<ID3D12Debug> debug;Check(D3D12GetDebugInterface(IID_PPV_ARGS(&debug)));debug->EnableDebugLayer();ComPtr<ID3D12Debug1> validation;Check(debug.As(&validation));validation->SetEnableGPUBasedValidation(!quick);
 D3D12Device device;D3D12CommandContext context(device);ComPtr<ID3D12InfoQueue> messages;Check(device.GetDevice()->QueryInterface(IID_PPV_ARGS(&messages)));
 Scene hair=ModelLoader::Load(device,context,std::filesystem::path(argv[1]));Need(hair.GetObjects().size()==1&&hair.ObjectAt(0).mesh->HasNativeCurves(),"Hair companion was not loaded into actual GPU endpoints.");
 Light light;light.position={1,1,-2};light.range=30;light.intensity=20;light.castsShadow=true;hair.AddLight(light);
 D3D12RtRenderer renderer(device);renderer.Resize(64,64);renderer.SetAccumulationEnabled(true);renderer.SetPathOptions(true,4,false);
 D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_DEFAULT;D3D12_RESOURCE_DESC td{};td.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;td.Width=td.Height=64;td.DepthOrArraySize=1;td.MipLevels=1;td.SampleDesc.Count=1;td.Format=DXGI_FORMAT_R8G8B8A8_UNORM;ComPtr<ID3D12Resource> target;Check(device.GetDevice()->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&td,D3D12_RESOURCE_STATE_COMMON,nullptr,IID_PPV_ARGS(&target)));
 XMFLOAT3 eye{0,0,-2};XMFLOAT4X4 vp;auto camera=[&]{XMStoreFloat4x4(&vp,XMMatrixLookAtLH(XMLoadFloat3(&eye),XMVectorSet(0,0,0,1),XMVectorSet(0,1,0,0))*XMMatrixPerspectiveFovLH(1,1,.1f,300));};camera();
 auto render=[&]{context.RenderRt(target.Get(),renderer,hair,vp,eye,false);};auto measure=[&]{for(unsigned frame=0;frame<64;++frame)render();auto pixels=Pixels(device,context,renderer);double sum=0;for(float value:pixels)sum+=value;return sum/pixels.size();};
 renderer.Prepare(device,context,hair);double triangle=measure();renderer.SetNativeHairEnabled(context,true);renderer.Prepare(device,context,hair);Need(renderer.NativeHairSegments()>0,"Native LSS BLAS was not built.");double native=measure();Need(native>.001&&std::abs(native-triangle)/std::max(triangle,.001)<.6,"Native hair radiance differs excessively from tube fallback.");
 hair.ObjectAt(0).transform.position.x=.1f;eye.x=.05f;camera();render();auto motion=Pixels(device,context,renderer,true);double motionPeak=0;for(float value:motion)motionPeak=std::max(motionPeak,double(std::abs(value)));Need(motionPeak>1e-5&&motionPeak<1,"Native hair did not produce finite nonzero motion guides.");double moved=measure();Need(moved>.001,"Moving native hair produced no radiance.");
 hair.ObjectAt(0).material.windStrength=.05f;renderer.Prepare(device,context,hair);renderer.AdvanceWind(.3f);double wind=measure();Need(wind>.001&&std::isfinite(wind),"Native LSS wind/refit failed.");
 renderer.SetNrdEnabled(context,true);measure();Need(renderer.NrdDispatchCount()>0,"Native hair NRD guide/reconstruction did not execute.");renderer.SetNrdEnabled(context,false);
 renderer.SetSerEnabled(context,true);measure();Need(renderer.SerDispatches()>0,"Native LSS SER did not execute.");renderer.SetSerEnabled(context,false);
 renderer.SetAccumulationEnabled(false);auto variance=[&](bool resolvedImage){std::vector<double> sum(64*64*3),square(sum.size());for(unsigned frame=0;frame<24;++frame){render();auto values=Pixels(device,context,renderer,false,resolvedImage);Need(values.size()==sum.size(),"Reconstruction variance dimensions mismatch");for(size_t i=0;i<values.size();++i){sum[i]+=values[i];square[i]+=double(values[i])*values[i];}}double total=0;for(size_t i=0;i<sum.size();++i)total+=std::max(0.0,square[i]/24-(sum[i]/24)*(sum[i]/24));return total/sum.size();};double nativeVariance=variance(false);
 renderer.SetHairReconstruction(context,true);double reconstructedVariance=variance(true);Need(reconstructedVariance<nativeVariance*.85,"Four-ray hair reconstruction did not reduce measured temporal variance");std::cout<<"Hair native variance="<<nativeVariance<<" four-ray reconstruction="<<reconstructedVariance<<".\n";renderer.SetAccumulationEnabled(true);measure();Need(renderer.InputWidth()==128&&renderer.InputHeight()==128&&renderer.HairResolveDispatches()>0,"Hair reconstruction did not trace four real samples per output pixel.");auto high=Pixels(device,context,renderer),resolved=Pixels(device,context,renderer,false,true);Need(resolved.size()==64*64*3,"Hair HDR resolve size mismatch");for(unsigned y=0;y<64;++y)for(unsigned x=0;x<64;++x)for(unsigned c=0;c<3;++c){float reference=0;for(unsigned dy=0;dy<2;++dy)for(unsigned dx=0;dx<2;++dx)reference+=high[((y*2+dy)*128+x*2+dx)*3+c]*.25f;Need(std::abs(reference-resolved[(y*64+x)*3+c])<.001f*(1+reference),"Hair reconstruction changed the linear HDR sample average");}renderer.SetNrdEnabled(context,true);measure();Need(renderer.HairResolveDispatches()>64,"NRD hair resolve did not execute");renderer.SetNrdEnabled(context,false);renderer.SetSerEnabled(context,true);measure();renderer.SetSerEnabled(context,false);renderer.SetNrcEnabled(context,true,64,.1f,4,.01f);measure();Need(renderer.NrcFrames()>0,"NRC hair reconstruction did not execute");renderer.SetNrcEnabled(context,false);renderer.SetHairReconstruction(context,false);Need(renderer.InputWidth()==64,"Hair reconstruction OFF did not restore resolution");
 renderer.SetNativeHairEnabled(context,false);renderer.Prepare(device,context,hair);Need(renderer.NativeHairSegments()==0,"Native hair OFF did not restore triangles.");measure();
 context.WaitForGpu();for(UINT64 index=0;index<messages->GetNumStoredMessagesAllowedByRetrievalFilter();++index){SIZE_T size=0;messages->GetMessage(index,nullptr,&size);std::vector<unsigned char> data(size);auto* message=reinterpret_cast<D3D12_MESSAGE*>(data.data());Check(messages->GetMessage(index,message,&size));if(message->Severity<=D3D12_MESSAGE_SEVERITY_ERROR)throw std::runtime_error(message->pDescription);}
 std::cout<<"Native hair triangle="<<triangle<<" LSS="<<native<<" moved="<<moved<<" wind="<<wind<<"; actual BLAS/shading/current-previous/wind-refit/NRD/SER/toggle "<<(quick?"debug layer":"GPU validation")<<" passed.\n";return 0;
}catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}}


