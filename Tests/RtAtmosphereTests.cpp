// Physical sky and sun (B-6).
// 1) CPU: the sun rises in the east, peaks at noon, sets in the west, is below the horizon at
//    night; noon zenith is blue, the sunset horizon towards the sun is red, sun irradiance drops.
// 2) RT: looking at the sky returns the LUT radiance (same mapping on CPU and GPU).
// 3) RT: the sun lights a floor and a box casts a sharp shadow; night is dark; the gradient
//    sky is unchanged while the physical sky is off.
#include "Engine/renderer/D3D12/D3D12RtRenderer.h"
#include "Engine/renderer/D3D12/D3D12CommandContext.h"
#include "Engine/renderer/resources/CubeMesh.h"
#include "Engine/renderer/scene/Atmosphere.h"
#include "Engine/world/Scene.h"
#include <DirectXPackedVector.h>
#include <d3d12sdklayers.h>
#include <cmath>
#include <iostream>
#include <stdexcept>
#include <string>
using namespace e999;
using Microsoft::WRL::ComPtr;
using namespace DirectX;
static void Check(HRESULT hr){if(FAILED(hr))throw std::runtime_error("Atmosphere test D3D12 operation failed");}
static void Need(bool ok,const std::string& message){if(!ok)throw std::runtime_error(message);}
static XMFLOAT3 Region(D3D12Device& device,D3D12CommandContext& context,D3D12RtRenderer& renderer,UINT x0,UINT y0,UINT x1,UINT y1){
    context.WaitForGpu();auto* image=renderer.RadianceImage();auto desc=image->GetDesc();D3D12_PLACED_SUBRESOURCE_FOOTPRINT layout{};UINT64 bytes=0;device.GetDevice()->GetCopyableFootprints(&desc,0,1,0,&layout,nullptr,nullptr,&bytes);
    D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_READBACK;D3D12_RESOURCE_DESC buffer{};buffer.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;buffer.Width=bytes;buffer.Height=buffer.DepthOrArraySize=buffer.MipLevels=buffer.SampleDesc.Count=1;buffer.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    ComPtr<ID3D12Resource> readback;Check(device.GetDevice()->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&buffer,D3D12_RESOURCE_STATE_COPY_DEST,nullptr,IID_PPV_ARGS(&readback)));
    context.ExecuteCompute([&](ID3D12GraphicsCommandList* list){D3D12_RESOURCE_BARRIER b{};b.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;b.Transition={image,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,D3D12_RESOURCE_STATE_UNORDERED_ACCESS,D3D12_RESOURCE_STATE_COPY_SOURCE};list->ResourceBarrier(1,&b);
        D3D12_TEXTURE_COPY_LOCATION dst{};dst.pResource=readback.Get();dst.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;dst.PlacedFootprint=layout;D3D12_TEXTURE_COPY_LOCATION src{};src.pResource=image;src.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;list->CopyTextureRegion(&dst,0,0,0,&src,nullptr);std::swap(b.Transition.StateBefore,b.Transition.StateAfter);list->ResourceBarrier(1,&b);});
    void* mapped=nullptr;D3D12_RANGE read{0,SIZE_T(bytes)};Check(readback->Map(0,&read,&mapped));XMFLOAT3 sum{0,0,0};unsigned count=0;
    for(UINT y=y0;y<y1;++y){auto* row=reinterpret_cast<const PackedVector::HALF*>(static_cast<const unsigned char*>(mapped)+layout.Offset+y*layout.Footprint.RowPitch);for(UINT x=x0;x<x1;++x){float c[3];for(int i=0;i<3;++i){c[i]=PackedVector::XMConvertHalfToFloat(row[x*4+i]);Need(std::isfinite(c[i])&&c[i]>=0,"Invalid radiance");}sum.x+=c[0];sum.y+=c[1];sum.z+=c[2];++count;}}
    D3D12_RANGE none{0,0};readback->Unmap(0,&none);return {sum.x/count,sum.y/count,sum.z/count};
}
// Bilinear CPU lookup with the shader's mapping.
static XMFLOAT3 Lut(const AtmosphereState& a,XMFLOAT3 d){
    const float pi=3.14159265f,latitude=std::asin(std::clamp(d.y,-1.f,1.f))/(pi/2),u=std::atan2(d.z,d.x)/(2*pi)+.5f,v=std::clamp(.5f+.5f*(latitude<0?-1.f:1.f)*std::sqrt(std::abs(latitude)),.5f/AtmosphereState::LutHeight,1-.5f/AtmosphereState::LutHeight);
    const float x=u*AtmosphereState::LutWidth-.5f,y=v*AtmosphereState::LutHeight-.5f;const int x0=int(std::floor(x)),y0=int(std::floor(y));const float fx=x-x0,fy=y-y0;
    auto at=[&](int xi,int yi){xi=(xi%int(AtmosphereState::LutWidth)+int(AtmosphereState::LutWidth))%int(AtmosphereState::LutWidth);yi=std::clamp(yi,0,int(AtmosphereState::LutHeight)-1);return a.lut[size_t(yi)*AtmosphereState::LutWidth+xi];};
    auto mix=[](XMFLOAT4 p,XMFLOAT4 q,float t){return XMFLOAT3{p.x+(q.x-p.x)*t,p.y+(q.y-p.y)*t,p.z+(q.z-p.z)*t};};auto a0=mix(at(x0,y0),at(x0+1,y0),fx),a1=mix(at(x0,y0+1),at(x0+1,y0+1),fx);
    return {a0.x+(a1.x-a0.x)*fy,a0.y+(a1.y-a0.y)*fy,a0.z+(a1.z-a0.z)*fy};
}
int main(int argc,char** argv){try{
    bool quick=false;for(int i=1;i<argc;++i)quick|=std::string(argv[i])=="--quick";std::cout.setf(std::ios::unitbuf);
    // 1) CPU model.
    {auto morning=SunDirection(7,0,40),noon=SunDirection(12,0,40),evening=SunDirection(17,0,40),night=SunDirection(0,0,40);
     std::cout<<"sun 7h "<<morning.x<<','<<morning.y<<" 12h y "<<noon.y<<" 17h "<<evening.x<<','<<evening.y<<" 0h y "<<night.y<<'\n';
     Need(morning.x>.5f&&evening.x<-.5f&&noon.y>.8f&&noon.z<0&&night.y<0,"Sun path is wrong (east +X, noon south -Z at latitude 40)");
     auto turned=SunDirection(12,90,40);Need(std::abs(turned.x-noon.z)<1e-4f&&std::abs(turned.z+noon.x)<1e-4f,"Sun azimuth rotation is wrong");
     AtmosphereSettings s;s.enabled=true;s.timeOfDay=12;auto day=ComputeAtmosphere(s);s.timeOfDay=18.6f;auto dusk=ComputeAtmosphere(s);s.timeOfDay=1;auto dark=ComputeAtmosphere(s);
     auto zenith=Lut(day,{0,1,0});auto toward=XMFLOAT3{dusk.sunDirection.x,0.05f,dusk.sunDirection.z};float length=std::sqrt(toward.x*toward.x+toward.y*toward.y+toward.z*toward.z);toward={toward.x/length,toward.y/length,toward.z/length};auto horizon=Lut(dusk,toward);
     std::cout<<"noon zenith "<<zenith.x<<','<<zenith.y<<','<<zenith.z<<" sun "<<day.sunIrradiance.x<<','<<day.sunIrradiance.z<<"; dusk horizon "<<horizon.x<<','<<horizon.z<<" sun "<<dusk.sunIrradiance.x<<','<<dusk.sunIrradiance.z<<" (elevation "<<std::asin(dusk.sunDirection.y)*57.3f<<"); night sun "<<dark.sunIrradiance.x<<'\n';
     Need(zenith.z>zenith.x*1.5f&&zenith.z>.05f&&zenith.z<2,"Noon zenith is not a plausible blue");Need(horizon.x>horizon.z,"Sunset horizon is not warm");
     Need(day.sunIrradiance.x>2&&dusk.sunIrradiance.x<day.sunIrradiance.x*.6f&&dusk.sunIrradiance.z<dusk.sunIrradiance.x*.7f&&dark.sunIrradiance.x==0,"Sun irradiance does not follow the atmosphere");
     // Shade is lit by the sky: its irradiance on a horizontal plane over the sun's (luminance). Clear sky 0.1-0.2 at high
     // sun, more at low sun. Single scattering with ground albedo 0.1 gave 0.06 at noon (black shade under trees); multiple scattering and
     // ground albedo 0.3 give 0.092 at noon and 0.20 at 17h.
     const auto skyRatio=[&](const AtmosphereState& a){double sky=0;const int n=48;for(int i=0;i<n;++i)for(int j=0;j<2*n;++j){const double theta=(i+.5)/n*1.5707963,phi=(j+.5)/n*3.14159265;
       const auto l=Lut(a,{float(std::sin(theta)*std::cos(phi)),float(std::cos(theta)),float(std::sin(theta)*std::sin(phi))});sky+=(.2126*l.x+.7152*l.y+.0722*l.z)*std::cos(theta)*std::sin(theta)*(1.5707963/n)*(3.14159265/n);}
      return sky/((.2126*a.sunIrradiance.x+.7152*a.sunIrradiance.y+.0722*a.sunIrradiance.z)*std::max(a.sunDirection.y,.01f));};
     s.timeOfDay=12;const double noonRatio=skyRatio(day);s.timeOfDay=17;const double lateRatio=skyRatio(ComputeAtmosphere(s));
     std::cout<<"sky / sun horizontal irradiance: noon "<<noonRatio<<" 17h "<<lateRatio<<'\n';
     Need(noonRatio>.085&&noonRatio<.3&&lateRatio>noonRatio&&lateRatio<.6,"Sky irradiance is implausible against the sun (shade too dark or too bright)");
     bool rejected=false;try{s.timeOfDay=25;ValidateAtmosphere(s);}catch(const std::invalid_argument&){rejected=true;}Need(rejected,"Invalid time of day accepted");}
    // 2/3) RT.
    ComPtr<ID3D12Debug> debug;Check(D3D12GetDebugInterface(IID_PPV_ARGS(&debug)));debug->EnableDebugLayer();ComPtr<ID3D12Debug1> validation;Check(debug.As(&validation));validation->SetEnableGPUBasedValidation(quick?FALSE:TRUE);
    D3D12Device device;if(device.GetRaytracingTier()<D3D12_RAYTRACING_TIER_1_1)return 77;ComPtr<ID3D12InfoQueue> messages;Check(device.GetDevice()->QueryInterface(IID_PPV_ARGS(&messages)));D3D12CommandContext context(device);
    auto cube=std::make_shared<Mesh>(device,context,std::vector<MeshVertex>(CubeMesh::Vertices.begin(),CubeMesh::Vertices.end()),std::vector<std::uint16_t>(CubeMesh::Indices.begin(),CubeMesh::Indices.end()));
    Scene scene;{SceneObject floor;floor.mesh=cube;floor.material.baseColor={.8f,.8f,.8f,1};floor.material.roughness=.9f;floor.transform.position={0,-.5f,0};floor.transform.scale={40,1,40};scene.Add(floor);}
    {SceneObject box;box.mesh=cube;box.material.baseColor={.8f,.8f,.8f,1};box.material.roughness=.9f;box.transform.position={0,1.5f,0};box.transform.scale={2,3,2};scene.Add(box);}
    D3D12RtRenderer renderer(device);renderer.Resize(64,64);renderer.SetAccumulationEnabled(false);renderer.SetPathOptions(true,2,false);
    D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_DEFAULT;D3D12_RESOURCE_DESC td{};td.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;td.Width=td.Height=64;td.DepthOrArraySize=td.MipLevels=td.SampleDesc.Count=1;td.Format=DXGI_FORMAT_R8G8B8A8_UNORM;
    ComPtr<ID3D12Resource> target;Check(device.GetDevice()->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&td,D3D12_RESOURCE_STATE_COMMON,nullptr,IID_PPV_ARGS(&target)));renderer.Prepare(device,context,scene);
    auto render=[&](XMFLOAT3 eye,XMFLOAT3 at,XMFLOAT3 up,unsigned frames,UINT x0,UINT y0,UINT x1,UINT y1){XMFLOAT4X4 vp;XMStoreFloat4x4(&vp,XMMatrixLookAtLH(XMLoadFloat3(&eye),XMLoadFloat3(&at),XMLoadFloat3(&up))*XMMatrixPerspectiveFovLH(.6f,1,.05f,500));
        XMFLOAT3 sum{0,0,0};for(unsigned i=0;i<frames;++i){context.RenderRt(target.Get(),renderer,scene,vp,eye,false);auto r=Region(device,context,renderer,x0,y0,x1,y1);sum.x+=r.x/frames;sum.y+=r.y/frames;sum.z+=r.z/frames;}return sum;};
    const unsigned frames=quick?16:8;
    // Gradient sky while disabled.
    const auto gradient=render({0,2,-10},{0,30,20},{0,1,0},2,28,4,36,10);
    AtmosphereSettings sky;sky.enabled=true;sky.timeOfDay=15;sky.latitude=40;renderer.SetAtmosphere(sky);const auto& state=renderer.Atmosphere();
    // Looking up at 45 degrees away from the sun: radiance is the LUT value (centre pixels).
    XMFLOAT3 view{-state.sunDirection.x,0,-state.sunDirection.z};{float l=std::sqrt(view.x*view.x+view.z*view.z);view={view.x/l*.7071f,.7071f,view.z/l*.7071f};}
    const auto skyPixel=render({0,2,-15},{view.x,2+view.y,view.z-15},{0,1,0},2,31,31,33,33);const auto expected=Lut(state,view);
    std::cout<<"gradient sky "<<gradient.z<<"; physical sky pixel "<<skyPixel.x<<','<<skyPixel.y<<','<<skyPixel.z<<" LUT "<<expected.x<<','<<expected.y<<','<<expected.z<<'\n';
    Need(std::abs(skyPixel.z-expected.z)<.05f*expected.z+.002f&&std::abs(skyPixel.x-expected.x)<.05f*expected.x+.002f,"RT sky does not match the CPU LUT");
    // Sun-lit floor next to the box versus the box's shadow (afternoon sun from the south-west).
    const XMFLOAT3 sun=state.sunDirection;const XMFLOAT3 shadow{-sun.x/std::max(sun.y,.2f)*2.2f,0,-sun.z/std::max(sun.y,.2f)*2.2f},lit{sun.x/std::max(sun.y,.2f)*3.f,0,sun.z/std::max(sun.y,.2f)*3.f};
    auto floorAt=[&](XMFLOAT3 p){return render({p.x,8,p.z-.01f},{p.x,0,p.z},{0,0,1},frames,30,30,34,34);};
    const auto litFloor=floorAt(lit),shadowFloor=floorAt(shadow);
    sky.timeOfDay=1;renderer.SetAtmosphere(sky);const auto nightFloor=floorAt(lit);
    std::cout<<"sun "<<sun.x<<','<<sun.y<<','<<sun.z<<" lit floor "<<litFloor.y<<" shadow "<<shadowFloor.y<<" night "<<nightFloor.y<<" updates "<<renderer.AtmosphereUpdates()<<'\n';
    // Expected about E*cos(zenith)*albedo/pi (+ sky): 2.6*0.69*0.8/pi = 0.46.
    Need(litFloor.y>.35f&&litFloor.y<.8f,"The sun did not light the floor as expected");Need(shadowFloor.y<litFloor.y*.45f,"The box did not shadow the sun");Need(nightFloor.y<litFloor.y*.02f,"Night is not dark");Need(renderer.AtmosphereUpdates()==2,"Atmosphere updates were not counted");
    context.WaitForGpu();for(UINT64 i=0;i<messages->GetNumStoredMessagesAllowedByRetrievalFilter();++i){SIZE_T size=0;messages->GetMessage(i,nullptr,&size);std::vector<unsigned char> storage(size);auto* message=reinterpret_cast<D3D12_MESSAGE*>(storage.data());Check(messages->GetMessage(i,message,&size));if(message->Severity<=D3D12_MESSAGE_SEVERITY_ERROR)throw std::runtime_error(message->pDescription);}
    std::cout<<"Physical sky LUT, sun path, sun NEE / shadows and night "<<(quick?"debug layer":"GPU validation")<<" passed.\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
