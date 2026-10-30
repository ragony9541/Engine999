// Ruby worker protocol at scale (A-7): with 20000 entities a tick round trip must not grow
// with the entity count. Engine->Ruby sends only changed entities/world positions,
// Ruby->engine only script-changed entities; engine edits survive, removals propagate.
#include "Engine/scripting/RubyRunner.h"
#include <chrono>
#include <cmath>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
using namespace e999;
static void Need(bool ok,const std::string& message){if(!ok)throw std::runtime_error(message);}
int main(){try{
    std::cout.setf(std::ios::unitbuf);
    wchar_t temp[MAX_PATH]{};GetTempPathW(MAX_PATH,temp);auto root=std::filesystem::path(temp)/(L"e999-ruby-scale-"+std::to_wstring(GetCurrentProcessId()));std::filesystem::remove_all(root);std::filesystem::create_directories(root/"Scripts");
    struct Cleanup{std::filesystem::path path;~Cleanup(){std::error_code e;std::filesystem::remove_all(path,e);}} cleanup{root};
    {std::ofstream(root/"Scripts"/"Engine.rb")<<"def start\n raise 'find failed' unless find('\xEB\xAC\xB8').id==6&&find_all('Object').size==19999&&find('none').nil?&&entity_by_id(6).name=='\xEB\xAC\xB8'\n find('\xEB\xAC\xB8').position[1]=42\n physics.particle_system('sparks', capacity: 512, radius: 0.02, emissive: 20, lifetime: 1)\n fluid.emitter('torch', position: [0,0.5,0], radius: 0.2, fuel: 1.2, velocity: [0,3,0])\n fluid.emitter('gone', position: [1,0,0])\n fluid.clear\nend\ndef update(dt)\n fluid.remove('gone')\n physics.emit_particles('sparks', position: [0,1,0], velocity: [0,2,0], count: 4)\nend\n";}
    {std::ofstream(root/"Scripts"/"Mover.rb")<<"def update(dt)\n entity.position[0]+=1.0\nend\n";}
    AuthoringSession session;session.assetRoot=root;const unsigned count=20000;
    for(unsigned i=0;i<count;++i){AuthoringObject o;o.id=i+1;o.position={float(i%200),0,float(i/200)};if(i==0)o.script="Mover.rb";if(i==5)o.name="\xEB\xAC\xB8";session.objects.push_back(o);}
    EngineControls controls;RubyRunner ruby;ruby.ClearState();ruby.Start(root,session,&controls);std::string log;
    auto wait=[&](double limitMs){auto start=std::chrono::steady_clock::now();do{if(!ruby.Tick(session,0,log))throw std::runtime_error("Ruby tick failed: "+log);Sleep(0);}while(ruby.Pending()&&std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count()<limitMs);
        Need(!ruby.Pending(),"Ruby reply timed out: "+log);return std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();};
    const double startup=wait(60000);Need(ruby.Ready(),"Ruby worker did not start: "+log);
    // Steady ticks: one scripted entity moves, 19999 are static.
    double total=0,worst=0;const unsigned ticks=60;
    for(unsigned i=0;i<ticks;++i){if(!ruby.Tick(session,1.0/60,log))throw std::runtime_error(log);const double ms=wait(10000);total+=ms;worst=std::max(worst,ms);}
    const float moved=session.objects[0].position[0];
    std::cout<<count<<" entities: startup "<<startup<<" ms, tick round trip mean "<<total/ticks<<" ms, worst "<<worst<<" ms, scripted x "<<moved<<'\n';
    Need(moved>=ticks-1,"Script changes did not reach the engine");Need(session.objects[1].position[0]==1&&session.objects[19999].position[2]==99,"Unscripted entities changed");
    Need(total/ticks<25,"Tick round trip scales with the entity count");
    // find() located the object by its Korean name and the script's change reached it.
    Need(session.objects[5].position[1]==42,"Object found by name did not move: "+log);
    // Particle commands from Ruby reach the session (physics would consume them while playing).
    Need(session.particleSystems.count("sparks")&&session.particleSystems.at("sparks").capacity==512&&session.particleSystems.at("sparks").emissive==20,"Ruby particle system did not reach the engine");
    Need(!session.particleEmits.empty()&&session.particleEmits.back().count==4&&session.particleEmits.back().velocity[1]==2,"Ruby particle emits did not reach the engine");session.particleEmits.clear();
    // Fluid emitters (NVIDIA Flow): add, remove and clear reach the session.
    Need(session.fluidEmitters.size()==1&&session.fluidEmitters.count("torch")&&session.fluidEmitters.at("torch").radius==.2f&&session.fluidEmitters.at("torch").fuel==1.2f&&session.fluidEmitters.at("torch").velocity[1]==3,"Ruby fluid emitters did not reach the engine");
    Need(session.fluidReset,"Ruby fluid.clear did not reach the engine");session.fluidReset=false;
    // Engine edits on unscripted entities persist; the scripted entity keeps moving.
    session.objects[1].position[1]=7;for(unsigned i=0;i<3;++i){ruby.Tick(session,1.0/60,log);wait(10000);}
    Need(session.objects[1].position[1]==7&&session.objects[0].position[0]>moved,"Engine edit was overwritten or script stopped");
    // Removing objects (including the scripted one) must not break the worker.
    session.objects.erase(session.objects.begin(),session.objects.begin()+2);for(unsigned i=0;i<3;++i){if(!ruby.Tick(session,1.0/60,log))throw std::runtime_error(log);wait(10000);}
    Need(log.find("rror")==std::string::npos,"Ruby reported an error: "+log);
    ruby.Stop();std::cout<<"Ruby delta protocol: scale, script updates, engine edits and removals passed.\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
