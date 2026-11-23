#define NOMINMAX
#include "Engine/gameplay/GameServices.h"
#include "Engine/scripting/RubyRunner.h"
#include "Engine/physics/PhysicsWorld.h"
#include "Engine/core/Application.h"
#include "Engine/assets/E999File.h"
#include "Engine/authoring/ProjectDocument.h"
#include <fstream>
#include <iostream>
#include <cmath>
#include <stdexcept>
using namespace e999;
void Need(bool ok,const char* message){if(!ok)throw std::runtime_error(message);}
void Write(const std::filesystem::path& path,const std::string& text){std::ofstream out(path,std::ios::binary);out<<text;Need(bool(out),"Fixture write failed.");}
void Wave(const std::filesystem::path& path){std::ofstream out(path,std::ios::binary);auto word=[&](unsigned value,unsigned count){for(unsigned i=0;i<count;++i)out.put(char(value>>(i*8)));};unsigned samples=24000;out.write("RIFF",4);word(36+samples*2,4);out.write("WAVEfmt ",8);word(16,4);word(1,2);word(1,2);word(24000,4);word(48000,4);word(2,2);word(16,2);out.write("data",4);word(samples*2,4);for(unsigned i=0;i<samples;++i)word(unsigned(short(std::sin(i*440*6.2831853/24000)*1500)),2);}
// Mono 16-bit 48 kHz tone of the given length (streaming fixtures).
void Tone(const std::filesystem::path& path,double seconds){std::ofstream out(path,std::ios::binary);auto word=[&](unsigned value,unsigned count){for(unsigned i=0;i<count;++i)out.put(char(value>>(i*8)));};const unsigned samples=unsigned(seconds*48000);out.write("RIFF",4);word(36+samples*2,4);out.write("WAVEfmt ",8);word(16,4);word(1,2);word(1,2);word(48000,4);word(96000,4);word(2,2);word(16,2);out.write("data",4);word(samples*2,4);for(unsigned i=0;i<samples;++i)word(unsigned(short(std::sin(i*220*6.2831853/48000)*6000)),2);}
void Pump(RubyRunner& ruby,AuthoringSession& scene,double seconds){auto start=GetTickCount64();bool sent=false;while(GetTickCount64()-start<4000){std::string log;Need(ruby.Tick(scene,sent?0:seconds,log),log.c_str());sent=true;if(ruby.Ready()&&!ruby.Pending())return;Sleep(1);}throw std::runtime_error("Ruby fixture timed out.");}
int main(int argc,char** argv){try{const bool cpuPhysics=argc>1&&std::string(argv[1])=="--cpu-physics";
 auto root=std::filesystem::temp_directory_path()/(L"Engine999-game-services-"+std::to_wstring(GetCurrentProcessId()));std::filesystem::create_directories(root/L"Scripts");std::filesystem::create_directories(root/L"Assets/Audio");Wave(root/L"Assets/Audio/beep.wav");
 AuthoringSession scene;scene.assetRoot=root;scene.sceneName="Project.e999project";AuthoringObject object;object.id=1;object.position={0,0,0};scene.objects.push_back(object);EngineControls controls;
 Write(root/L"Scripts/Engine.rb",R"(def start
 state['visits']=(state['visits']||0)+1
 state['health']=87
 state.save('test')
 raise 'State load failed' unless state.load('test')&&state['health']==87
 ui.label('title','Hello 한국어')
 ui.button('save','Save',rect:[20,70,160,40])
 ui.progress('health',0.87)
 audio.play('Assets/Audio/beep.wav',loop:true,position:[1,0,0])
 audio.volume(:music,0.5)
 audio.preload('Assets/Audio/beep.wav')
 animation.clip('move',duration:1,tracks:[{id:1,channel: :position,keys:[[0,[0,0,0]],[1,[2,0,0]]]}])
 animation.play('move',loop:false,fade:0)
end
 def update(dt)
   state['clicked']=true if ui.clicked?('save')
   debug.watch('visits',state['visits'])
   debug.watch('clicked',state['clicked'])
 end
)");
 RubyRunner ruby;ruby.Start(root,scene,&controls);Pump(ruby,scene,0);Need(controls.gameUi.size()==3&&controls.audioCommands.size()==3&&controls.audioCommands[0].bus=="sfx"&&controls.audioCommands[0].stream==2&&controls.audioCommands[1].kind=="bus"&&controls.audioCommands[1].path=="music"&&controls.audioCommands[2].kind=="preload","Ruby game UI/audio was not emitted.");controls.uiClicks.push_back("save");for(int i=0;i<5;++i)Pump(ruby,scene,.1);Need(std::abs(scene.objects[0].position[0]-1)<.001,"Keyframe interpolation failed.");Need(controls.debugValues["clicked"]=="true","Ruby UI click event missing.");ruby.Stop();controls=EngineControls{};ruby.Start(root,scene,&controls);Pump(ruby,scene,0);Need(controls.debugValues["visits"]=="2","Scene transition lost in-memory state.");ruby.Stop();
 // Real native controls: resize-independent layout, click dispatch and removal.
 // The GPU UI layer, its hit testing and clicks are covered by GameUiTests.
 GameAudio audio;std::map<std::uint64_t,AudioMeter> meters;controls.audioCommands[0].pitch=4;audio.Update(root,controls.audioCommands,{0,0,0},{1,0,0},false,nullptr,&meters);Need(meters.size()==1&&meters.begin()->second.amplitude>.025f&&meters.begin()->second.amplitude<.04f,"WAV RMS meter failed.");Sleep(30);std::vector<AudioCommand> meterCommands;audio.Update(root,meterCommands,{0,0,0},{1,0,0},true,nullptr,&meters);Need(meters.begin()->second.amplitude==0,"Paused lip meter was active.");Need(audio.Voices()==1,"XAudio2 voice did not start.");{const auto id=meters.begin()->first;auto blocked=[](const std::array<float,3>&,const std::array<float,3>&){return true;};for(int i=0;i<30;++i){std::vector<AudioCommand> none;audio.Update(root,none,{0,0,0},{1,0,0},false,nullptr,nullptr,blocked);Sleep(20);}Need(audio.Occlusion(id)>.9f,"Blocked spatial sound was not occluded.");
  std::vector<AudioCommand> settings(2);settings[0].kind="occlusion";settings[0].volume=0;settings[1].kind="reverb";settings[1].path="hall";settings[1].volume=.4f;audio.Update(root,settings,{0,0,0},{1,0,0},false,nullptr,nullptr,blocked);for(int i=0;i<30;++i){std::vector<AudioCommand> none;audio.Update(root,none,{0,0,0},{1,0,0},false,nullptr,nullptr,blocked);Sleep(20);}Need(audio.Occlusion(id)<.1f,"audio.occlusion=false did not clear occlusion.");
  std::vector<AudioCommand> dry(1);dry[0].kind="reverb";dry[0].path="off";audio.Update(root,dry,{0,0,0},{1,0,0},false);}std::vector<AudioCommand> commands;AudioCommand stop;stop.kind="stop_all";commands.push_back(stop);audio.Update(root,commands,{0,0,0},{1,0,0},true);Need(audio.Voices()==0,"Audio did not stop.");
 // Audio line: streamed voices (worker refill, loop, end of stream), clip cache, voice stealing, fades and buses.
 {Tone(root/L"Assets/Audio/long.wav",6);Tone(root/L"Assets/Audio/short.wav",.4);GameAudio line;std::vector<std::uint64_t> finished;std::map<std::uint64_t,AudioMeter> meters;
  auto run=[&](std::vector<AudioCommand> batch,int milliseconds){auto start=GetTickCount64();do{line.Update(root,batch,{0,0,0},{1,0,0},false,&finished,&meters);batch.clear();Sleep(15);}while(GetTickCount64()-start<unsigned(milliseconds));};
  auto play=[](std::uint64_t id,const char* path,int stream,bool loop,const char* bus="sfx"){AudioCommand c;c.kind="play";c.id=id;c.path=path;c.stream=stream;c.loop=loop;c.bus=bus;return c;};
  run({play(1,"Assets/Audio/long.wav",1,false,"music"),play(2,"Assets/Audio/short.wav",1,true)},1200);
  Need(line.StreamingVoices()==2&&meters.count(1)&&meters[1].seconds>.8&&meters[1].seconds<2&&meters[1].amplitude>.05f,"Streamed music did not play from the worker.");
  Need(meters.count(2)&&meters[2].seconds<.41&&std::find(finished.begin(),finished.end(),2u)==finished.end(),"Looping stream stopped or did not wrap.");
  {AudioCommand c;c.kind="fade";c.id=2;c.volume=0;c.pitch=.2f;c.loop=true;run({c},700);}Need(std::find(finished.begin(),finished.end(),2u)!=finished.end(),"Fade-out stop did not finish the voice.");
  {AudioCommand bus;bus.kind="bus";bus.path="music";bus.volume=.5f;run({bus,play(3,"Assets/Audio/short.wav",1,false)},1300);}Need(std::find(finished.begin(),finished.end(),3u)!=finished.end(),"Stream end was not reported.");
  {std::vector<AudioCommand> many;for(std::uint64_t id=10;id<90;++id)many.push_back(play(id,"Assets/Audio/beep.wav",0,true));run(many,100);}
  Need(line.ActiveVoices()<=64&&line.CachedClips()==1&&line.CachedBytes()==48000&&finished.size()>=16,"Voice stealing / clip cache failed.");
  {AudioCommand all;all.kind="stop_all";run({all},30);}Need(line.Voices()==0,"Audio line did not stop.");}
 // Capsule rests on floor, climbs a step and camera sweep stops at a wall.
 AuthoringSession physics;physics.playing=true;physics.assetRoot=root;AuthoringObject floor;floor.id=1;floor.position={0,-.5f,0};floor.scale={20,1,20};floor.body=BodyType::Static;AuthoringObject player;player.id=2;player.position={0,2,0};player.body=BodyType::Dynamic;player.friction=0;AuthoringObject step;step.id=3;step.position={0,.1f,1.5f};step.scale={3,.2f,1};step.body=BodyType::Static;AuthoringObject wall;wall.id=4;wall.position={0,2,-2};wall.scale={4,4,.25f};wall.body=BodyType::Static;physics.objects={floor,player,step,wall};ColliderSettings capsule;capsule.capsule=true;physics.colliders[2]=capsule;PhysicsWorld world;world.SetBackend(cpuPhysics?PhysicsWorld::Backend::CpuOnly:PhysicsWorld::Backend::GpuPreferred);for(int i=0;i<240;++i)world.Step(physics,1.0/120);Need((cpuPhysics?!world.UsesGpu():world.UsesGpu())&&physics.grounded[2],"Capsule did not settle on GPU floor.");Need(std::abs(physics.objects[1].position[1]-.9f)<.12f,"Capsule height is wrong.");auto camera=world.ResolveCamera({0,1,0},{0,1,-5},.2f,2);Need(camera[2]>-1.8f&&camera[2]<-1.5f,"Camera penetrated wall.");for(int i=0;i<160;++i){physics.physicsCommands.push_back({PhysicsCommand::Kind::Move,2,{0,0,2}});world.Step(physics,1.0/120);}Need(physics.objects[1].position[2]>1.4f,"Capsule failed to climb step.");
 // Static imported model uses triangles, not its bounding box.
 ModelAsset ramp;AssetMesh mesh;for(auto p:std::vector<std::array<float,3>>{{-3,0,4},{-3,0,8},{3,1,8},{3,1,4}}){AssetVertex vertex;vertex.position=p;mesh.vertices.push_back(vertex);}mesh.indices={0,1,2,0,2,3};ramp.meshes.push_back(mesh);ramp.materials.push_back(AssetMaterial{});ramp.objects.push_back(AssetObject{});E999File::Save(root/L"Assets/Ramp.E999",ramp);AuthoringSession triangle;triangle.assetRoot=root;triangle.playing=true;AuthoringObject model;model.id=1;model.primitive=2;model.model="Assets/Ramp.E999";model.body=BodyType::Static;model.position={0,0,0};player.position={-2,3,6};triangle.objects={model,player};ColliderSettings surface;surface.mesh=true;triangle.colliders[1]=surface;triangle.colliders[2]=capsule;PhysicsWorld triangles;triangles.SetBackend(cpuPhysics?PhysicsWorld::Backend::CpuOnly:PhysicsWorld::Backend::GpuPreferred);for(int i=0;i<150;++i)triangles.Step(triangle,1.0/120);Need((cpuPhysics?!triangles.UsesGpu():triangles.UsesGpu())&&triangle.objects[1].position[1]<1.5f&&triangle.objects[1].position[1]>.7f,"Triangle collision used model bounding box.");
 // Same services are consumed by the actual engine render loop.
 controls=EngineControls{};scene.playing=true;scene.objects[0].position={0,1,0};ruby.ClearState();ruby.Start(root,scene,&controls);Pump(ruby,scene,0);controls.renderWidth=320;controls.renderHeight=180;controls.bloom=false;controls.gtao=false;controls.Changed();ApplicationHost host;host.controls=&controls;host.authoring=&scene;bool observed=false;double last=0;host.update=[&](const EngineStatus& status){std::string log;Need(ruby.Tick(scene,std::max(0.0,status.simulationSeconds-last),log),log.c_str());last=status.simulationSeconds;if(status.frames>5){Need(status.audioVoices==1&&status.gameUiNodes==3,"Actual engine game services missing.");observed=true;controls.running=false;}};Application app;app.Run(host);ruby.Stop();Need(observed,"Native runtime test did not run.");
 std::cout<<"Game save / scene persistence / keyframes / native UI click / XAudio2 / GPU capsule / stairs / camera collision / engine integration passed.\n";return 0;
}catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}}

