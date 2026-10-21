// Game export keeps the NVIDIA runtimes a project can use. Presets turn DLSS SR and ray
// reconstruction on, so a script that only picks a preset must still ship them (a game without
// nvngx_dlssd.dll falls back to NRD and looks far noisier than the editor preview).
#include "Editor/qt/export/ExportService.h"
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
    std::cout<<"Export runtime selection: preset defaults keep DLSS SR / RR, explicit off drops them, NRC / FG opt-in passed.\n";return 0;
}catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}}
