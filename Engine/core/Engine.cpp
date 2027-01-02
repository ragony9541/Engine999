#include "Application.h"
#include "Engine/authoring/ProjectDocument.h"
#include "Engine/authoring/RuntimeScene.h"
#include "Engine/scripting/RubyRunner.h"
#include "CrashReport.h"
#include <iostream>
#include <algorithm>
#include <chrono>
#include <optional>
#include <wincodec.h>
#include <wrl/client.h>
// Development capture (--capture file.png): the client area of the game window after --capture-seconds of
// simulation, saved as PNG. Used to judge the default look of scenes without a person at the screen.
static void SavePixelsPng(const std::wstring& path,int width,int height,std::vector<unsigned char>& pixels){
 using Microsoft::WRL::ComPtr;auto check=[](HRESULT hr){if(FAILED(hr))throw std::runtime_error("PNG capture write failed.");};struct ComScope{HRESULT result=CoInitializeEx(nullptr,COINIT_MULTITHREADED);~ComScope(){if(SUCCEEDED(result))CoUninitialize();}} scope;
 ComPtr<IWICImagingFactory> factory;check(CoCreateInstance(CLSID_WICImagingFactory,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&factory)));ComPtr<IWICStream> stream;check(factory->CreateStream(&stream));check(stream->InitializeFromFilename(path.c_str(),GENERIC_WRITE));
 ComPtr<IWICBitmapEncoder> encoder;check(factory->CreateEncoder(GUID_ContainerFormatPng,nullptr,&encoder));check(encoder->Initialize(stream.Get(),WICBitmapEncoderNoCache));ComPtr<IWICBitmapFrameEncode> frame;check(encoder->CreateNewFrame(&frame,nullptr));check(frame->Initialize(nullptr));
 check(frame->SetSize(UINT(width),UINT(height)));/* PNG has no 32bpp BGR: write BGRA with opaque alpha (GDI leaves it 0), or the encoder silently switches to 24bpp. */for(size_t i=3;i<pixels.size();i+=4)pixels[i]=255;
 WICPixelFormatGUID format=GUID_WICPixelFormat32bppBGRA;check(frame->SetPixelFormat(&format));if(format!=GUID_WICPixelFormat32bppBGRA)throw std::runtime_error("PNG encoder refused 32bpp BGRA.");check(frame->WritePixels(UINT(height),UINT(width)*4,UINT(pixels.size()),pixels.data()));check(frame->Commit());check(encoder->Commit());
}
static void SaveWindowPng(HWND window,const std::wstring& path){
 const auto dpi=SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);struct RestoreDpi{DPI_AWARENESS_CONTEXT context;~RestoreDpi(){SetThreadDpiAwarenessContext(context);}} restore{dpi};
 RECT client{};GetClientRect(window,&client);const int width=client.right,height=client.bottom;if(width<=0||height<=0)throw std::runtime_error("Capture window has no size.");
 HDC source=GetDC(window);HDC memory=CreateCompatibleDC(source);BITMAPINFO info{};info.bmiHeader.biSize=sizeof(info.bmiHeader);info.bmiHeader.biWidth=width;info.bmiHeader.biHeight=-height;info.bmiHeader.biPlanes=1;info.bmiHeader.biBitCount=32;
 void* bits=nullptr;HBITMAP bitmap=CreateDIBSection(source,&info,DIB_RGB_COLORS,&bits,nullptr,0);auto previous=SelectObject(memory,bitmap);
 const bool printed=bits&&PrintWindow(window,memory,PW_CLIENTONLY|PW_RENDERFULLCONTENT);GdiFlush();std::vector<unsigned char> pixels;
 if(printed)pixels.assign(static_cast<unsigned char*>(bits),static_cast<unsigned char*>(bits)+size_t(width)*height*4);
 SelectObject(memory,previous);DeleteObject(bitmap);DeleteDC(memory);ReleaseDC(window,source);if(!printed)throw std::runtime_error("PrintWindow capture failed.");
 SavePixelsPng(path,width,height,pixels);
}
#include "CinemaJob.h"
int wmain(int argc,wchar_t** argv){e999::crash::Install(L"Engine");try{
 CinemaJob job;bool hasLastFrame=false;
 e999::EngineControls controls;e999::ProjectDocument project;e999::RubyRunner ruby;bool smoke=false,loaded=false,bake=false,bakeStarted=false;auto bakeBegin=std::chrono::steady_clock::now();std::wstring capture;double captureSeconds=3;int windowWidth=1280,windowHeight=720;bool captured=false;int captureFrames=1,capturedFrames=0;for(int i=1;i<argc;++i){std::wstring arg=argv[i];if(arg==L"--project"&&i+1<argc){project.Load(argv[++i]);loaded=true;}else if(arg==L"--runtime-smoke")smoke=true;else if(arg==L"--capture"&&i+1<argc)capture=argv[++i];else if(arg==L"--capture-seconds"&&i+1<argc)captureSeconds=std::stod(argv[++i]);else if(arg==L"--capture-frames"&&i+1<argc)captureFrames=std::clamp(std::stoi(argv[++i]),1,240);else if(arg==L"--bake-lighting")bake=true;else if(arg==L"--window"&&i+2<argc){windowWidth=std::stoi(argv[++i]);windowHeight=std::stoi(argv[++i]);}else if(arg==L"--cinema"&&i+1<argc)job.dir=argv[++i];
 else if(arg==L"--sequence"&&i+1<argc)job.sequence=argv[++i];
 else if(arg==L"--frames"&&i+1<argc)job.frames=std::stoi(argv[++i]);
 else if(arg==L"--fps"&&i+1<argc)job.fps=std::stoi(argv[++i]);
 else if(arg==L"--rr")job.rr=true;
 else if(arg==L"--dlaa")job.dlaa=true;
 else if(arg==L"--samples"&&i+1<argc)job.samples=std::stoi(argv[++i]);
 else if(arg==L"--size"&&i+2<argc){job.width=std::stoi(argv[++i]);job.height=std::stoi(argv[++i]);}
 else if(arg==L"--start-frame"&&i+1<argc)job.first=std::stoi(argv[++i]);
 else if(arg==L"--end-frame"&&i+1<argc){const int last=std::stoi(argv[++i]);if(last<0)throw std::runtime_error("Invalid end frame.");job.last=unsigned(last);hasLastFrame=true;}
 else if(arg==L"--screen"&&i+2<argc){job.plane=std::filesystem::path(argv[++i]).u8string();job.media=argv[++i];}
 else if(arg==L"--passes")job.passes=true;
 else if(arg==L"--lens-radius"&&i+1<argc)job.lens=std::stof(argv[++i]);
 else if(arg==L"--exr")job.exr=true;
 else if(arg==L"--resume")job.resume=true;
 else throw std::runtime_error("Unknown Engine argument.");}
 const bool cinema=!job.dir.empty();
 if(cinema){
  if(smoke||bake||!capture.empty())throw std::runtime_error("Choose one capture mode.");
  if(!job.sequence.empty()&&(!loaded||!std::filesystem::is_regular_file(project.root/"Assets"/"Cutscenes"/(job.sequence+L".e999seq"))))
   throw std::runtime_error("Cutscene not found.");
  if(!hasLastFrame)job.last=job.frames-1;
  SetEnvironmentVariableW(L"E999_CINEMA_SEED",L"999");
  job.prepare(loaded?project.file:std::filesystem::path("Gallery"));
 }
 auto root=project.root;std::uint64_t totalFrames=0;double totalSimulation=0;unsigned switches=0;auto switchTime=GetTickCount64();bool next=false;std::optional<e999::Window> window;
 do{next=false;controls=e999::EngineControls{};e999::ApplicationHost host;double lastSimulation=0;
 if(loaded){project.ValidateAssets();host.controls=&controls;host.authoring=project.session.gallery?nullptr:&project.session;ruby.Start(root,project.session,&controls);std::string log;while(!ruby.Ready()){if(!ruby.Tick(project.session,0,log))throw std::runtime_error(log);Sleep(1);}if(cinema&&log.find("Autoplay failed:")!=std::string::npos)throw std::runtime_error(log);std::cout<<log;project.session.playing=true;}
 if(cinema){
  job.configure(controls);host.controls=&controls;
  host.cinemaRR=job.rr;
  host.cinemaWrite=[&](auto& ctx,auto* color,auto* linear){job.write(ctx,color,linear);};
  host.frameReady=[&](const auto&){if(++job.index>job.last)controls.running=false;};
 }
 if(smoke)host.viewportReady=[](HWND window){if(GetParent(window))throw std::runtime_error("Runtime must have an independent window.");};
 host.update=[&](const e999::EngineStatus& status){if(cinema){
   host.cinemaStep=job.index?1.0/job.fps:0;
   if(loaded&&job.index){
    std::string log;
    if(!ruby.Tick(project.session,host.cinemaStep,log))throw std::runtime_error(log);
    while(ruby.Pending()){if(!ruby.Tick(project.session,0,log))throw std::runtime_error(log);Sleep(1);}
    if(!log.empty())std::cout<<log;
    if(!controls.requestedScene.empty())throw std::runtime_error("Render each scene as a separate shot.");
   }
   job.configure(controls);
   if(!job.media.empty()){
    host.cinemaPlane=0;
    for(const auto& node:project.session.objects)if(node.name==job.plane){
     if(host.cinemaPlane)throw std::runtime_error("Duplicate screen name.");
     host.cinemaPlane=node.id;
    }
    if(!host.cinemaPlane||!host.authoring)throw std::runtime_error("Screen object not found.");
    host.cinemaTexture=job.texture();
   }
   host.cinemaGuides={};
   if(job.needGuides())host.cinemaGuides=[&](auto& ctx,auto* a,auto* z,auto* n,auto* v){job.guides(ctx,a,z,n,v);};
   host.cinemaSamples=job.index<job.first||job.ready(job.output())?1:job.samples;
   return;
  }
  totalSimulation+=std::max(0.0,status.simulationSeconds-lastSimulation);if(loaded){std::string log;if(!ruby.Tick(project.session,std::max(0.0,status.simulationSeconds-lastSimulation),log))throw std::runtime_error(log);if(!log.empty())std::cout<<log;lastSimulation=status.simulationSeconds;if(!controls.requestedScene.empty()){auto path=e999::ScenePath(root,controls.requestedScene);if(path!=project.file){next=true;controls.running=false;}else controls.requestedScene.clear();}}else lastSimulation=status.simulationSeconds;
 // --bake-lighting (development): bake Lighting/<scene>.e999light like Graphics > Bake lighting, print the time, quit.
 if(bake&&loaded){if(!bakeStarted){bakeStarted=true;bakeBegin=std::chrono::steady_clock::now();controls.bakedLighting=true;controls.bakeLighting=true;}
  else if(status.bakeProgress<0||status.bakeProgress>=1){std::cout<<"Bake "<<(status.bakeProgress>=1?"finished":"stopped")<<" after "<<std::chrono::duration<double>(std::chrono::steady_clock::now()-bakeBegin).count()<<" s: "<<status.message<<"\n";controls.running=false;next=false;}}
 // --capture-frames N (development): N consecutive frames as file_0.png .. file_<N-1>.png (temporal noise checks).
 if(!capture.empty()&&!captured&&totalSimulation>=captureSeconds&&window){std::wstring path=capture;if(captureFrames>1){const auto dot=capture.find_last_of(L'.');path=capture.substr(0,dot)+L"_"+std::to_wstring(capturedFrames)+(dot==std::wstring::npos?L"":capture.substr(dot));}
  SaveWindowPng(window->GetNativeHandle(),path);if(++capturedFrames>=captureFrames){captured=true;std::cout<<"Captured "<<capturedFrames<<" frame(s) "<<status.renderWidth<<"x"<<status.renderHeight<<" after "<<totalSimulation<<" s.\n";controls.running=false;next=false;}}
 if(smoke&&++totalFrames>=60&&totalSimulation>=.3){/* resolution :window (0 x 0) follows the window */if(status.renderer!=controls.renderer||status.renderWidth!=(controls.renderWidth?controls.renderWidth:std::clamp(status.width,64u,7680u))||status.renderHeight!=(controls.renderHeight?controls.renderHeight:std::clamp(status.height,64u,4320u)))throw std::runtime_error("Runtime graphics configuration was not applied.");if(controls.rtNtc){if(status.rtNtcTextures&&!status.rtNtcFrames)throw std::runtime_error("Runtime NTC did not dispatch its material path.");std::cout<<"Standalone NTC compressed textures="<<status.rtNtcTextures<<" material frames="<<status.rtNtcFrames<<".\n";}if(controls.rtHairReconstruction&&controls.rtNativeHair){if(!status.rtHairReconstructionActive||!status.rtHairResolveDispatches)throw std::runtime_error("Runtime hair reconstruction did not execute.");std::cout<<"Standalone hair reconstruction dispatches="<<status.rtHairResolveDispatches<<".\n";}if(controls.rtNativeHair)std::cout<<"Standalone native LSS hair segments="<<status.rtNativeHairSegments<<".\n";if(controls.rtOmm){if(!status.rtOmmActive)throw std::runtime_error("Runtime native OMM renderer did not execute.");std::cout<<"Standalone OMM native micromaps="<<status.rtOpacityMicromaps<<".\n";}if(controls.rtSer){if(!status.rtSerDispatches)throw std::runtime_error("Runtime SER did not execute.");std::cout<<"Standalone SER DispatchRays="<<status.rtSerDispatches<<".\n";}if(controls.rtNrc&&controls.rtGi&&controls.rtBounces>1){if(!status.rtNrcFrames)throw std::runtime_error("Runtime NRC query/train did not execute.");std::cout<<"Standalone NRC query/train frames="<<status.rtNrcFrames<<".\n";}if(controls.rtSharc&&controls.rtGi&&controls.rtBounces>1){if(!status.rtSharcActive||!status.rtSharcDispatches)throw std::runtime_error("Runtime SHaRC configuration did not execute.");std::cout<<"Standalone SHaRC dispatches="<<status.rtSharcDispatches<<", resets="<<status.rtSharcResets<<".\n";}if(controls.rtReStirGi)std::cout<<"Standalone moving GI spatial dispatches="<<status.rtGiMotionSpatialDispatches<<".\n";controls.running=false;next=false;}};
 if(smoke)host.controls=&controls;if(!window)window.emplace(windowWidth,windowHeight,L"Engine999");host.window=&*window;e999::Application application;application.Run(host);ruby.Stop();if(window->ShouldClose())next=false;
 if(next){if(GetTickCount64()-switchTime>5000){switches=0;switchTime=GetTickCount64();}if(++switches>10)throw std::runtime_error("Scene switch loop detected.");project.Load(e999::ScenePath(root,controls.requestedScene));}
 }while(next);if(cinema&&job.index!=job.last+1)throw std::runtime_error("Cinema interrupted. Use --resume.");if(smoke)std::cout<<"Standalone runtime / authored scene passed.\n";return 0;
 }catch(const std::exception& e){std::cerr<<e999::crash::Describe(e.what())<<'\n';return 1;}}
