// GPU game UI (B-8/B-10). Draws a panel, a button, Korean text, a custom font label, a
// progress bar and an image through D3D11On12/Direct2D into the UI layer, composites it onto a
// back-buffer-like target in a D3D12 command list and reads the pixels back. Also checks the
// letterboxed hit testing, redraw caching and removal.
#include "Engine/gameplay/GameUiRenderer.h"
#include "Engine/renderer/D3D12/D3D12CommandContext.h"
#include <d3d12sdklayers.h>
#include <cmath>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
using namespace e999;
using Microsoft::WRL::ComPtr;
static void Check(HRESULT hr){if(FAILED(hr))throw std::runtime_error("Game UI test D3D12 operation failed");}
static void Need(bool ok,const std::string& message){if(!ok)throw std::runtime_error(message);}
static GameUiNode Node(const char* kind,unsigned order,std::array<float,4> rect,std::array<float,4> color,std::string text={}){GameUiNode n;n.kind=kind;n.order=order;n.rect=rect;n.color=color;n.text=std::move(text);return n;}
int main(){try{
    std::cout.setf(std::ios::unitbuf);
    ComPtr<ID3D12Debug> debug;Check(D3D12GetDebugInterface(IID_PPV_ARGS(&debug)));debug->EnableDebugLayer();
    D3D12Device device;ComPtr<ID3D12InfoQueue> messages;Check(device.GetDevice()->QueryInterface(IID_PPV_ARGS(&messages)));D3D12CommandContext context(device);
    wchar_t temp[MAX_PATH]{};GetTempPathW(MAX_PATH,temp);auto root=std::filesystem::path(temp)/(L"e999-ui-"+std::to_wstring(GetCurrentProcessId()));std::filesystem::remove_all(root);std::filesystem::create_directories(root/"Assets/Fonts");std::filesystem::create_directories(root/"Assets/UI");
    struct Cleanup{std::filesystem::path path;~Cleanup(){std::error_code e;std::filesystem::remove_all(path,e);}} cleanup{root};
    // 2x2 BMP: solid magenta-free orange image.
    {const unsigned w=4,h=4,stride=w*3;std::vector<std::uint8_t> b(54+stride*h,0);auto u32=[&](size_t at,std::uint32_t v){for(int i=0;i<4;++i)b[at+i]=std::uint8_t(v>>(8*i));};b[0]='B';b[1]='M';u32(2,std::uint32_t(b.size()));u32(10,54);u32(14,40);u32(18,w);u32(22,h);b[26]=1;b[28]=24;for(unsigned i=0;i<w*h;++i){b[54+i*3]=0;b[55+i*3]=128;b[56+i*3]=255;}std::ofstream(root/"Assets/UI/orange.bmp",std::ios::binary).write(reinterpret_cast<const char*>(b.data()),b.size());}
    std::vector<std::string> fonts;{wchar_t windows[MAX_PATH]{};GetWindowsDirectoryW(windows,MAX_PATH);auto malgun=std::filesystem::path(windows)/"Fonts/malgun.ttf";if(std::filesystem::exists(malgun)){std::filesystem::copy_file(malgun,root/"Assets/Fonts/malgun.ttf");fonts.push_back("Assets/Fonts/malgun.ttf");}}
    std::map<std::string,GameUiNode> nodes;
    nodes["panel"]=Node("panel",0,{0,0,640,720},{0,0,.8f,1});
    nodes["save"]=Node("button",1,{100,100,300,80},{1,0,0,1},"Save");
    nodes["korean"]=Node("label",2,{700,100,500,80},{0,0,0,0},"\xEC\x95\x88\xEB\x85\x95\xED\x95\x98\xEC\x84\xB8\xEC\x9A\x94");nodes["korean"].textColor={1,1,1,1};nodes["korean"].fontSize=48;nodes["korean"].font=fonts.empty()?"":"Malgun Gothic";
    nodes["bar"]=Node("progress",3,{700,300,400,40},{0,1,0,1});nodes["bar"].value=.5f;
    nodes["logo"]=Node("image",4,{700,450,200,200},{1,1,1,1});nodes["logo"].image="Assets/UI/orange.bmp";
    nodes["hidden"]=Node("button",5,{100,400,300,80},{1,1,0,1},"Hidden");nodes["hidden"].visible=false;
    // 1920x1080 target: scale 1.5, no letterbox.
    const UINT width=1920,height=1080;GameUiRenderer ui(device,context.Queue());ui.Prepare(nodes,width,height,root,fonts);Need(ui.Visible()&&ui.Count()==6&&ui.Draws()==1,"UI layer was not drawn");
    ui.Prepare(nodes,width,height,root,fonts);Need(ui.Draws()==1,"Unchanged UI was redrawn");
    auto hit=ui.HitTest(250*1.5f,140*1.5f);Need(hit.consumed&&hit.button=="save","Button hit test failed");
    hit=ui.HitTest(50*1.5f,600*1.5f);Need(hit.consumed&&hit.button.empty(),"Panel did not block the click");
    hit=ui.HitTest(250*1.5f,440*1.5f);Need(hit.consumed&&hit.button.empty(),"Hidden button received a click");
    hit=ui.HitTest(1250*1.5f,700*1.5f);Need(!hit.consumed,"Empty area consumed the click");
    // Composite onto a black target and read back.
    D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_DEFAULT;D3D12_RESOURCE_DESC desc{};desc.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;desc.Width=width;desc.Height=height;desc.DepthOrArraySize=desc.MipLevels=1;desc.Format=DXGI_FORMAT_R8G8B8A8_UNORM;desc.SampleDesc.Count=1;desc.Flags=D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
    D3D12_CLEAR_VALUE clear{};clear.Format=desc.Format;ComPtr<ID3D12Resource> back;Check(device.GetDevice()->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_PRESENT,&clear,IID_PPV_ARGS(&back)));
    D3D12_PLACED_SUBRESOURCE_FOOTPRINT layout{};UINT64 bytes=0;device.GetDevice()->GetCopyableFootprints(&desc,0,1,0,&layout,nullptr,nullptr,&bytes);D3D12_HEAP_PROPERTIES rb{};rb.Type=D3D12_HEAP_TYPE_READBACK;D3D12_RESOURCE_DESC buffer{};buffer.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;buffer.Width=bytes;buffer.Height=buffer.DepthOrArraySize=buffer.MipLevels=buffer.SampleDesc.Count=1;buffer.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    ComPtr<ID3D12Resource> readback;Check(device.GetDevice()->CreateCommittedResource(&rb,D3D12_HEAP_FLAG_NONE,&buffer,D3D12_RESOURCE_STATE_COPY_DEST,nullptr,IID_PPV_ARGS(&readback)));
    context.ExecuteCompute([&](ID3D12GraphicsCommandList* list){ui.Record(list,back.Get(),true);D3D12_RESOURCE_BARRIER b{};b.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;b.Transition={back.Get(),0,D3D12_RESOURCE_STATE_PRESENT,D3D12_RESOURCE_STATE_COPY_SOURCE};list->ResourceBarrier(1,&b);
        D3D12_TEXTURE_COPY_LOCATION dst{};dst.pResource=readback.Get();dst.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;dst.PlacedFootprint=layout;D3D12_TEXTURE_COPY_LOCATION src{};src.pResource=back.Get();src.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;list->CopyTextureRegion(&dst,0,0,0,&src,nullptr);std::swap(b.Transition.StateBefore,b.Transition.StateAfter);list->ResourceBarrier(1,&b);});
    context.WaitForGpu();Need(ui.Hudless()!=nullptr,"HUD-less copy was not made for frame generation");
    void* mapped=nullptr;D3D12_RANGE read{0,SIZE_T(bytes)};Check(readback->Map(0,&read,&mapped));
    auto pixel=[&](float x,float y){auto* p=static_cast<const std::uint8_t*>(mapped)+layout.Offset+size_t(y*1.5f)*layout.Footprint.RowPitch+size_t(x*1.5f)*4;return std::array<int,3>{p[0],p[1],p[2]};};
    auto count=[&](float x0,float y0,float x1,float y1,auto test){unsigned n=0;for(float y=y0;y<y1;y+=1)for(float x=x0;x<x1;x+=1)n+=test(pixel(x,y));return n;};
    const auto panel=pixel(50,600),button=pixel(110,110),bar=pixel(750,320),barEmpty=pixel(1050,320),logo=pixel(800,550),empty=pixel(1250,700);
    const unsigned saveText=count(100,100,400,180,[](auto c){return c[1]>200&&c[2]>200;}),koreanText=count(700,100,1200,180,[](auto c){return c[0]>200&&c[1]>200&&c[2]>200;});
    D3D12_RANGE none{0,0};readback->Unmap(0,&none);
    std::cout<<"panel "<<panel[2]<<" button "<<button[0]<<" bar "<<bar[1]<<"/"<<barEmpty[1]<<" logo "<<logo[0]<<','<<logo[1]<<','<<logo[2]<<" empty "<<empty[0]<<" text pixels Save "<<saveText<<" Korean "<<koreanText<<" fonts "<<fonts.size()<<'\n';
    Need(panel[2]>200&&panel[0]<10&&button[0]>200&&button[2]<10,"Panel / button colours were not composited");
    Need(bar[1]>200&&barEmpty[1]<40,"Progress bar was not drawn to its value");Need(logo[0]>200&&std::abs(logo[1]-128)<20&&logo[2]<20,"Image node was not drawn");Need(empty[0]==0&&empty[1]==0&&empty[2]==0,"UI covered an empty area");
    Need(saveText>50,"Button text was not drawn");Need(koreanText>200,"Korean text was not drawn");
    // Loading screen path (Application waits for RT pipelines): an overlay-only frame covers the
    // whole back buffer, including the area outside the 16:9 canvas.
    {std::map<std::string,GameUiNode> loading;GameUiNode cover;cover.kind="panel";cover.rect={-6000,-6000,14000,14000};cover.color={0,0,1,1};loading["cover"]=cover;
     ui.Prepare(loading,width,height,root,fonts);context.SetFrameOverlay(&ui);context.RenderOverlay(back.Get());context.SetFrameOverlay(nullptr);
     context.ExecuteCompute([&](ID3D12GraphicsCommandList* list){D3D12_RESOURCE_BARRIER b{};b.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;b.Transition={back.Get(),0,D3D12_RESOURCE_STATE_PRESENT,D3D12_RESOURCE_STATE_COPY_SOURCE};list->ResourceBarrier(1,&b);
        D3D12_TEXTURE_COPY_LOCATION dst{};dst.pResource=readback.Get();dst.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;dst.PlacedFootprint=layout;D3D12_TEXTURE_COPY_LOCATION src{};src.pResource=back.Get();src.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;list->CopyTextureRegion(&dst,0,0,0,&src,nullptr);std::swap(b.Transition.StateBefore,b.Transition.StateAfter);list->ResourceBarrier(1,&b);});
     Check(readback->Map(0,&read,&mapped));const auto corner=pixel(0,0),centre=pixel(640,360),edge=pixel(1279,719);readback->Unmap(0,&none);
     Need(corner[2]>200&&centre[2]>200&&edge[2]>200&&corner[0]<10,"Overlay-only loading frame did not cover the back buffer");}
    // Text fields ("input") take clicks like buttons; canvas mapping matches the letterboxed layer.
    {std::map<std::string,GameUiNode> fields;GameUiNode field;field.kind="input";field.text="Name|";field.rect={100,100,300,40};fields["field"]=field;ui.Prepare(fields,width,height,root,fonts);
     const auto hit=ui.HitTest(250*1.5f,120*1.5f);Need(hit.consumed&&hit.button=="field","Text field did not take the click");
     const auto centre=GameUiRenderer::CanvasPoint(960,540,1920,1080),wide=GameUiRenderer::CanvasPoint(1280,540,2560,1080);
     Need(std::abs(centre[0]-640)<.01f&&std::abs(centre[1]-360)<.01f&&std::abs(wide[0]-640)<.01f&&std::abs(wide[1]-360)<.01f,"UI canvas point mapping wrong");}
    // Removal hides the layer.
    nodes.clear();ui.Prepare(nodes,width,height,root,fonts);Need(!ui.Visible()&&!ui.HitTest(250*1.5f,140*1.5f).consumed,"Cleared UI still visible");
    context.WaitForGpu();for(UINT64 i=0;i<messages->GetNumStoredMessagesAllowedByRetrievalFilter();++i){SIZE_T size=0;messages->GetMessage(i,nullptr,&size);std::vector<unsigned char> storage(size);auto* message=reinterpret_cast<D3D12_MESSAGE*>(storage.data());Check(messages->GetMessage(i,message,&size));// D3D11On12 probes every wrapped D3D12 resource with ReflectSharedProperties first; the
        // debug layer reports that probe for resources D3D11 did not create (expected, not a fault).
        if(message->Severity<=D3D12_MESSAGE_SEVERITY_ERROR&&std::string(message->pDescription).rfind("ID3D12CompatibilityDevice::ReflectSharedProperties",0)!=0)throw std::runtime_error(message->pDescription);}
    std::cout<<"GPU game UI: Direct2D layer, Korean/custom font text, image, progress, composite, HUD-less copy and hit testing passed.\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
