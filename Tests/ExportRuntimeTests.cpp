// Game export keeps the NVIDIA runtimes a project can use. Presets turn DLSS SR and ray
// reconstruction on, so a script that only picks a preset must still ship them (a game without
// nvngx_dlssd.dll falls back to NRD and looks far noisier than the editor preview).
#include "Editor/qt/export/ExportService.h"
#include "Engine/renderer/resources/TextureCooking.h"
#include <DirectXTex.h>
#include <wincodec.h>
#include <windows.h>
#include <iostream>
#include <stdexcept>
#include <string>
using namespace e999;
static void Need(bool ok,const std::string& message){if(!ok)throw std::runtime_error(message);}
static std::string Describe(const RuntimeUse& u){return std::string("nrc=")+(u.nrc?"1":"0")+" dlss="+(u.dlss?"1":"0")+" rr="+(u.rayReconstruction?"1":"0")+" fg="+(u.frameGeneration?"1":"0");}
static void Expect(const std::string& script,bool nrc,bool dlss,bool rr,bool fg){
    const auto use=ExportService::UsedRuntimes(script);
    Need(use.nrc==nrc&&use.dlss==dlss&&use.rayReconstruction==rr&&use.frameGeneration==fg,"Script\n"+script+"\n-> "+Describe(use));
}
int main(){try{
    // Default project script: preset only.
    Expect("graphics.preset = :ultra\n",false,true,true,false);
    Expect("",false,true,true,false);
    // Default per-line template: every option written out (frame_multiplier only counts with frame_generation).
    Expect("graphics.use_rt = true\ngraphics.rt.nrc = false\ngraphics.rt.ray_reconstruction = true\ngraphics.rt.dlss = true\ngraphics.rt.dlss_quality = :quality\ngraphics.rt.frame_generation = false\ngraphics.rt.frame_multiplier = 2\n",false,true,true,false);
    // Comments never count.
    Expect("graphics.preset = :ultra\n# graphics.rt.dlss = false\n# graphics.rt.nrc = true\n",false,true,true,false);
    // Explicitly off.
    Expect("graphics.rt.dlss = false\n",false,false,false,false);
    Expect("graphics.rt.ray_reconstruction = false\n",false,true,false,false);
    Expect("graphics.dlss_quality = :off\n",false,false,false,false);
    // Off somewhere, on elsewhere (or a variable): keep.
    Expect("graphics.rt.dlss = false\nif fast\n graphics.rt.dlss = true\nend\n",false,true,true,false);
    Expect("graphics.rt.ray_reconstruction = false\ngraphics.rt.ray_reconstruction = wanted\n",false,true,true,false);
    // Opt-in runtimes.
    Expect("graphics.rt.nrc = true\ngraphics.rt.frame_generation = true\n",true,true,true,true);
    Expect("graphics.frame_multiplier = 3\n",false,true,true,true);
    Expect("graphics.rt.frame_generation = false\ngraphics.frame_multiplier = 1\n",false,true,true,false);
    // Export cooks the BC7 companion of a texture the scene uses, once.
    {CoInitializeEx(nullptr,COINIT_MULTITHREADED);wchar_t temp[MAX_PATH]{};GetTempPathW(MAX_PATH,temp);const auto root=std::filesystem::path(temp)/(L"e999-cook-"+std::to_wstring(GetCurrentProcessId()));
     std::filesystem::remove_all(root);std::filesystem::create_directories(root/"Assets/Textures");const auto png=root/"Assets/Textures/T.png";
     DirectX::ScratchImage image;Need(SUCCEEDED(image.Initialize2D(DXGI_FORMAT_R8G8B8A8_UNORM,64,64,1,1)),"Test image allocation failed");for(size_t i=0;i<image.GetPixelsSize();++i)image.GetPixels()[i]=static_cast<std::uint8_t>(i*7);
     Need(SUCCEEDED(DirectX::SaveToWICFile(*image.GetImage(0,0,0),DirectX::WIC_FLAGS_NONE,GUID_ContainerFormatPng,png.c_str())),"Test PNG write failed");
     AuthoringObject cube;cube.id=1;cube.albedo="Assets/Textures/T.png";const unsigned first=ExportService::CookTextures(root,{cube}),second=ExportService::CookTextures(root,{cube});
     const bool fresh=texturecook::IsFresh(png,texturecook::CompanionPath(png,TextureColorSpace::SRGB,0));std::filesystem::remove_all(root);
     Need(first==1&&second==0&&fresh,"Export texture cooking: first "+std::to_string(first)+", second "+std::to_string(second));}
    std::cout<<"Export runtime selection: preset defaults keep DLSS SR / RR, explicit off drops them, NRC / FG opt-in; export BC7 cooking passed.\n";return 0;
}catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}}
