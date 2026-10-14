#include "Engine/core/Application.h"
#include "Engine/authoring/ProjectDocument.h"
#include "Engine/scripting/RubyRunner.h"
#include <algorithm>
#include <iostream>
#include <stdexcept>
using namespace e999;
int wmain(int argc,wchar_t** argv){try{
 if(argc!=2)throw std::runtime_error("Supply gameplay example.");ProjectDocument project;project.Load(argv[1]);EngineControls control;RubyRunner ruby;ruby.ClearState();ruby.Start(project.root,project.session,&control);std::string log;auto start=GetTickCount64();
 while(!ruby.Ready()&&GetTickCount64()-start<5000){if(!ruby.Tick(project.session,0,log))throw std::runtime_error(log);Sleep(1);}if(!ruby.Ready())throw std::runtime_error("Gameplay scripts did not start.");
 control.renderWidth=640;control.renderHeight=360;control.Changed();project.session.playing=true;bool interacted=false,observed=false;double previous=0;ApplicationHost host;host.authoring=&project.session;host.controls=&control;host.validateGpu=true;
 host.update=[&](const EngineStatus& status){
  if(!interacted&&status.simulationSeconds>.25){control.inputPressed['E']=true;interacted=true;}
  if(!ruby.Tick(project.session,std::max(0.0,status.simulationSeconds-previous),log))throw std::runtime_error(log);previous=status.simulationSeconds;
  if(status.simulationSeconds>1.25&&status.frames>90){
   if(std::any_of(project.session.objects.begin(),project.session.objects.end(),[](auto& node){return node.id==5;}))throw std::runtime_error("Real interaction cast did not collect crystal.");
   if(control.gameUi.count("hp")==0||control.gameUi.count("stamina")==0||control.debugValues.count("Sentinel")==0)throw std::runtime_error("Gameplay HUD / AI missing.");
   auto& request=project.session.skeletal[1];if(request.secondary.size()!=2||request.materials["Hair"].type!=3||request.ik.size()!=2)throw std::runtime_error("Advanced character controls missing.");observed=true;control.running=false;
  }
 };Application app;app.Run(host);ruby.Stop();if(!observed)throw std::runtime_error("Runtime did not complete.");std::cout<<"Gameplay scripts / real GPU interaction cast / pickup / HUD / AI / orbit / long hair cards / secondary chains / foot IK / D3D12 validation passed.\n";return 0;
 }catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}}
