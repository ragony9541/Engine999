#include "Engine/assets/Skeleton.h"
#include "Engine/physics/PhysicsWorld.h"
#include "Engine/assets/E999File.h"
#include "Engine/authoring/ProjectDocument.h"
#include "Engine/scripting/RubyRunner.h"
#include "Engine/core/Application.h"
#include "Tools/E999Converter/Converter.h"
#include "Engine/assets/ModelLoader.h"
#include "Engine/authoring/AssetBounds.h"
#include "Engine/renderer/D3D12/D3D12Pipeline.h"
#include "Engine/renderer/D3D12/D3D12CommandContext.h"
#include "Engine/renderer/scene/Camera.h"
#include <algorithm>
#include <cstring>
#include <fstream>
#include <iostream>
#include <cmath>
using namespace e999;using Microsoft::WRL::ComPtr;
static void Check(HRESULT hr) { if (FAILED(hr)) throw std::runtime_error("Benchmark D3D12 operation failed."); }

static std::vector<unsigned char> Pixels(const D3D12Device& device, D3D12CommandContext& context, ID3D12Resource* target)
{
    context.WaitForGpu();
    auto desc = target->GetDesc();
    D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint{};
    UINT64 bytes = 0;
    device.GetDevice()->GetCopyableFootprints(&desc, 0, 1, 0, &footprint, nullptr, nullptr, &bytes);
    D3D12_HEAP_PROPERTIES heap{}; heap.Type = D3D12_HEAP_TYPE_READBACK;
    D3D12_RESOURCE_DESC buffer{};
    buffer.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER; buffer.Width = bytes;
    buffer.Height = buffer.DepthOrArraySize = buffer.MipLevels = 1;
    buffer.SampleDesc.Count = 1; buffer.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    ComPtr<ID3D12Resource> readback;
    ComPtr<ID3D12CommandAllocator> allocator;
    ComPtr<ID3D12GraphicsCommandList> list;
    Check(device.GetDevice()->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &buffer,
        D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(readback.GetAddressOf())));
    Check(device.GetDevice()->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(allocator.GetAddressOf())));
    Check(device.GetDevice()->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, allocator.Get(), nullptr, IID_PPV_ARGS(list.GetAddressOf())));
    D3D12_RESOURCE_BARRIER barrier{};
    barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION; barrier.Transition.pResource = target;
    barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_COMMON; barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_SOURCE;
    list->ResourceBarrier(1, &barrier);
    D3D12_TEXTURE_COPY_LOCATION from{}, to{};
    from.pResource = target; from.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    to.pResource = readback.Get(); to.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT; to.PlacedFootprint = footprint;
    list->CopyTextureRegion(&to, 0, 0, 0, &from, nullptr);
    std::swap(barrier.Transition.StateBefore, barrier.Transition.StateAfter); list->ResourceBarrier(1, &barrier);
    Check(list->Close()); ID3D12CommandList* lists[] = {list.Get()}; device.GetCommandQueue()->ExecuteCommandLists(1, lists);
    context.WaitForGpu();
    void* data = nullptr; D3D12_RANGE range{0, static_cast<SIZE_T>(bytes)};
    Check(readback->Map(0, &range, &data));
    const size_t row = static_cast<size_t>(desc.Width) * 4;
    std::vector<unsigned char> pixels(row * desc.Height);
    for (UINT y = 0; y < desc.Height; ++y)
        std::memcpy(pixels.data() + y * row, static_cast<unsigned char*>(data) + footprint.Offset + y * footprint.Footprint.RowPitch, row);
    D3D12_RANGE written{0,0}; readback->Unmap(0, &written);
    return pixels;
}

static void SaveBmp(const std::filesystem::path& path, UINT width, UINT height, std::vector<unsigned char> pixels)
{
    for (size_t i = 0; i < pixels.size(); i += 4) std::swap(pixels[i], pixels[i+2]);
    BITMAPFILEHEADER file{}; file.bfType = 0x4d42;
    file.bfOffBits = sizeof(file) + sizeof(BITMAPINFOHEADER); file.bfSize = file.bfOffBits + static_cast<DWORD>(pixels.size());
    BITMAPINFOHEADER info{}; info.biSize = sizeof(info); info.biWidth = static_cast<LONG>(width);
    info.biHeight = -static_cast<LONG>(height); info.biPlanes = 1; info.biBitCount = 32; info.biCompression = BI_RGB;
    std::ofstream stream(path, std::ios::binary);
    stream.write(reinterpret_cast<const char*>(&file), sizeof(file));
    stream.write(reinterpret_cast<const char*>(&info), sizeof(info));
    stream.write(reinterpret_cast<const char*>(pixels.data()), static_cast<std::streamsize>(pixels.size()));
    if (!stream) throw std::runtime_error("Capture write failed.");
}
void Need(bool ok,const char* text){if(!ok)throw std::runtime_error(text);}
int wmain(int argc,wchar_t** argv){try{const bool cpuPhysics=argc>2&&std::wstring(argv[2])==L"--cpu-physics";Need(argc==2||argc==3,"Supply source mannequin GLB.");auto root=std::filesystem::temp_directory_path()/(L"EngineSkeletonTest-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64()));std::filesystem::create_directories(root/"Assets/Models");std::filesystem::create_directories(root/"Scripts");auto model=root/"Assets/Models/Character.E999";ConvertGlb(argv[1],model);auto asset=std::make_shared<ModelAsset>(E999File::Load(model));Need(asset->bones.size()>10&&asset->clips.size()==4,"Skin / clips lost on import.");SkeletonPose pose(asset),other(asset);for(size_t i=0;i<13;++i)Need(std::abs(pose.matrices[i]._11-1)<.001&&std::abs(pose.matrices[i]._42)<.001,"Bind pose is not identity.");SkeletalRequest request;request.clip="Walk";request.fade=0;request.revision=1;pose.Update(&request,.25);Need(std::abs(pose.matrices[9]._23)>.1,"Quaternion clip did not animate bone.");Need(std::abs(other.matrices[9]._23)<.001,"Character instances share playback state.");auto saved=pose.matrices;pose.Update(&request,0);Need(std::abs(saved[9]._23-pose.matrices[9]._23)<.00001,"Paused skeleton advanced.");request.clip="Run";request.fade=.2f;++request.revision;pose.Update(&request,.1);Need(pose.blend>.49f&&pose.blend<.51f,"Skeletal crossfade failed.");auto interrupted=pose.matrices[9];request.clip="Idle";++request.revision;pose.Update(&request,0);Need(std::abs(interrupted._23-pose.matrices[9]._23)<.00001,"Interrupted transition popped.");

 Need(asset->meshes.size()==4&&asset->meshes[0].morphs.size()==(argc==3?MaxMorphTargets:4),"Expression / material parts lost on import.");
 if(argc==3){auto copy=*asset;AssetClip clip;clip.name="LastExpression";clip.duration=1;AssetTrack track;track.bone=asset->meshes[0].morphNode;track.channel=3;AssetKey first,last;first.time=0;last.time=1;last.value[11]=1;track.keys={first,last};clip.tracks.push_back(track);copy.clips.push_back(clip);auto path=root/"MorphTwelve.E999";E999File::Save(path,copy);auto loaded=std::make_shared<ModelAsset>(E999File::Load(path));SkeletonPose lastSlot(loaded);SkeletalRequest finalExpression;finalExpression.clip="LastExpression";finalExpression.fade=0;finalExpression.revision=1;lastSlot.Update(&finalExpression,.5);Need(std::abs(lastSlot.animatedMorphs[track.bone][11]-.5f)<.001f,"Twelfth animated morph failed v4 roundtrip.");}
 SkeletonPose expressionClip(asset);SkeletalRequest facial;facial.clip="Idle";facial.fade=0;facial.revision=1;expressionClip.Update(&facial,1);Need(expressionClip.animatedMorphs.count(asset->meshes[0].morphNode)&&std::abs(expressionClip.animatedMorphs[asset->meshes[0].morphNode][0]-1)<.001f,"GLB animated morph weights lost on import.");
 SkeletonPose leg(asset);LimbIK ik;ik.root="Hip_L";ik.middle="Knee_L";ik.tip="Foot_L";ik.target={-.12f,-.76f,.2f};ik.pole={0,0,1};leg.SolveIK(ik);auto foot=leg.globals[leg.Bone("Foot_L")];Need(std::abs(foot._41-ik.target[0])+std::abs(foot._42-ik.target[1])+std::abs(foot._43-ik.target[2])<.003f,"Analytic IK did not reach target.");
 SkeletalRequest bindModifiers;bindModifiers.ik["foot"]=ik;leg.Update(&bindModifiers,1.0/60);Need(std::abs(leg.globals[leg.Bone("Foot_L")]._42+.86f)<.001f,"Bind pose modifiers accumulated instead of reevaluating base pose.");
 auto motionAsset=*asset;AssetClip motionClip;motionClip.name="RootTravel";motionClip.duration=1;AssetTrack motionTrack;motionTrack.bone=0;motionTrack.channel=0;motionTrack.keys={{0,{0,0,0,0}},{1,{1,0,0,0}}};motionClip.tracks.push_back(motionTrack);motionAsset.clips.push_back(motionClip);SkeletonPose motion(std::make_shared<ModelAsset>(motionAsset));SkeletalRequest motionRequest;motionRequest.clip="RootTravel";motionRequest.rootMotion="Pelvis";motionRequest.fade=0;motionRequest.revision=1;motion.Update(&motionRequest,.9);Need(std::abs(motion.rootDelta[0]-.9f)<.001f&&std::abs(motion.matrices[0]._41)<.001f,"Root motion duplicated visual translation.");motion.Update(&motionRequest,.2);Need(std::abs(motion.rootDelta[0]-.2f)<.001f,"Root motion loop jumped.");motionRequest.speed=16;motion.Update(&motionRequest,.1);Need(std::abs(motion.rootDelta[0]-1.6f)<.001f,"Root motion lost multiple loops.");motionRequest.seek=.6;motion.Update(&motionRequest,0);Need(std::abs(motion.time-.6)<.001,"Motion preview seek failed.");
 {AuthoringSession physicsSession;physicsSession.playing=true;AuthoringObject ground;ground.id=10;ground.position={0,-.5f,0};ground.scale={10,1,10};ground.body=BodyType::Static;physicsSession.objects.push_back(ground);AuthoringObject character;character.id=20;character.primitive=2;character.model="Assets/Models/Character.E999";character.body=BodyType::Dynamic;character.position={0,2,0};character.mass=70;physicsSession.assetRoot=root;physicsSession.objects.push_back(character);physicsSession.colliders[20].capsule=true;PhysicsWorld physics;physics.SetBackend(cpuPhysics?PhysicsWorld::Backend::CpuOnly:PhysicsWorld::Backend::GpuPreferred);physics.Step(physicsSession,0);DirectX::XMFLOAT4X4 world;DirectX::XMStoreFloat4x4(&world,DirectX::XMMatrixTranslation(0,2,0));SkeletonPose physical(asset);SkeletalRequest rag;rag.ragdoll=true;rag.jointLimits["Knee_L"]={-.1f,.1f,.2f,1.4f};rag.impulses.push_back({"Spine",{1,2,0}});physics.Character(20,physical,rag,world);Need((cpuPhysics?!physics.UsesGpu():physics.UsesGpu())&&physics.ActorCount()>10,"GPU ragdoll bodies missing.");float height=physical.globals[0]._42;for(unsigned frame=0;frame<90;++frame){physics.Step(physicsSession,1.0/120);physical.Update(&rag,1.0/120);physics.Character(20,physical,rag,world);}Need(physical.globals[0]._42<height-.1f,"Ragdoll did not fall under GPU gravity.");Need(physics.PrepareRecovery(physicsSession,20,physical),"Safe ragdoll recovery placement failed.");Need(physicsSession.objects[1].position[1]<1.1f,"Recovery capsule remained at old airborne position.");rag.ragdoll=false;physics.Character(20,physical,rag,world);Need(physics.ActorCount()==2,"Ragdoll bodies leaked on removal.");physical.Update(&rag,.1);Need(physical.blend<1,"Ragdoll recovery did not blend.");rag.secondary["hair"]={{"HairRoot","HairMid","HairTip"},18,6,.035f};physics.Character(20,physical,rag,world);Need(physics.ActorCount()>=5,"Secondary GPU chain missing.");for(unsigned frame=0;frame<30;++frame){physics.Step(physicsSession,1.0/120);physical.Update(&rag,1.0/120);physics.Character(20,physical,rag,world);}rag.secondary.clear();physics.Character(20,physical,rag,world);Need(physics.ActorCount()==2,"Secondary actors leaked.");std::array<float,3> point,normal;Need(physics.Ground({0,1,0},2,20,point,normal)&&std::abs(point[1])<.01f,"IK ground query failed.");
  // Active ragdoll: motors toward the animation plus follow keep it standing where a limp ragdoll fell; a partial ragdoll moves
  // only the struck limb (the pelvis keeps animating and the character keeps its capsule).
  {SkeletonPose active(asset);SkeletalRequest standing;standing.ragdoll=true;standing.ragdollDrive=1;standing.ragdollFollow=1;physics.Character(20,active,standing,world);const float start=active.globals[0]._42;
   for(unsigned frame=0;frame<90;++frame){physics.Step(physicsSession,1.0/120);active.Update(&standing,1.0/120);physics.Character(20,active,standing,world);}
   std::cout<<"active ragdoll: pelvis "<<start<<" -> "<<active.globals[0]._42<<'\n';Need(active.globals[0]._42>start-.08f,"Active ragdoll did not hold the animated pose.");standing.ragdoll=false;physics.Character(20,active,standing,world);Need(physics.ActorCount()==2,"Active ragdoll bodies leaked.");}
  {SkeletonPose partial(asset),reference(asset);SkeletalRequest limb;limb.ragdoll=true;limb.ragdollDrive=.3f;limb.ragdollBones={"Knee_L"};limb.impulses.push_back({"Knee_L",{0,0,6}});physics.Character(20,partial,limb,world);Need(physics.ActorCount()>2,"Partial ragdoll bodies missing.");
   const unsigned knee=unsigned(partial.Bone("Knee_L"));for(unsigned frame=0;frame<20;++frame){physics.Step(physicsSession,1.0/120);partial.Update(&limb,1.0/120);reference.Update(&limb,1.0/120);physics.Character(20,partial,limb,world);}
   const auto& a=partial.globals[knee];const auto& b=reference.globals[knee];const float kneeMoved=std::abs(a._11-b._11)+std::abs(a._12-b._12)+std::abs(a._13-b._13)+std::abs(a._21-b._21)+std::abs(a._22-b._22)+std::abs(a._23-b._23)+std::abs(a._31-b._31)+std::abs(a._32-b._32)+std::abs(a._33-b._33),pelvisMoved=std::abs(partial.globals[0]._42-reference.globals[0]._42);std::cout<<"partial ragdoll: knee rotation off the animation by "<<kneeMoved<<", pelvis "<<pelvisMoved<<" m\n";
   Need(kneeMoved>.02f&&pelvisMoved<1e-4f&&!partial.physicalActive,"Partial ragdoll must move only the struck limb.");limb.ragdoll=false;physics.Character(20,partial,limb,world);Need(physics.ActorCount()==2,"Partial ragdoll bodies leaked.");}}
 {D3D12Device device;D3D12CommandContext context(device);auto scene=ModelLoader::Load(device,context,model);for(unsigned part=0;part<scene.GetObjects().size();++part)scene.ObjectAt(part).material.characterType=part==0?1:part==1?2:part==2?3:0;Light light;light.position={-2,3,-3};light.intensity=35;scene.AddLight(light);D3D12Pipeline pipeline(device,320,320);pipeline.SetTaaEnabled(false);pipeline.SetBloomEnabled(false);pipeline.SetFogEnabled(false);Camera camera;camera.LookAt({-1.8f,1,argc==3?3.f:-3.f},{0,0,0});D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_DEFAULT;D3D12_RESOURCE_DESC desc{};desc.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;desc.Width=desc.Height=320;desc.DepthOrArraySize=desc.MipLevels=1;desc.SampleDesc.Count=1;desc.Format=DXGI_FORMAT_R8G8B8A8_UNORM;desc.Flags=D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;ComPtr<ID3D12Resource> target;Check(device.GetDevice()->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_COMMON,nullptr,IID_PPV_ARGS(&target)));D3D12_DESCRIPTOR_HEAP_DESC h{};h.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV;h.NumDescriptors=1;ComPtr<ID3D12DescriptorHeap> rtvs;Check(device.GetDevice()->CreateDescriptorHeap(&h,IID_PPV_ARGS(&rtvs)));auto rtv=rtvs->GetCPUDescriptorHandleForHeapStart();device.GetDevice()->CreateRenderTargetView(target.Get(),nullptr,rtv);const float clear[4]={.02f,.02f,.02f,1};context.RenderScene(target.Get(),rtv,clear,pipeline,scene,camera.GetViewProjection(1),camera.GetPosition());auto bind=Pixels(device,context,target.Get());SkeletalRequest walk;walk.clip="Walk";walk.fade=0;walk.revision=1;scene.ObjectAt(0).skeleton->Update(&walk,.25);context.RenderScene(target.Get(),rtv,clear,pipeline,scene,camera.GetViewProjection(1),camera.GetPosition());auto changed=Pixels(device,context,target.Get());unsigned difference=0;for(size_t i=0;i<bind.size();i+=4)if(std::abs(int(bind[i])-int(changed[i]))+std::abs(int(bind[i+1])-int(changed[i+1]))+std::abs(int(bind[i+2])-int(changed[i+2]))>12)++difference;Need(difference>100,"GPU skinning did not change visible pixels.");wchar_t exe[32768]{};GetModuleFileNameW(nullptr,exe,32768);auto bin=std::filesystem::path(exe).parent_path();SaveBmp(bin/"SkeletonBind.bmp",320,320,bind);SaveBmp(bin/"SkeletonWalk.bmp",320,320,changed);SkeletalRequest expression;expression.morphs[argc==3?"CheekRaise":"MouthOpen"]=1;scene.ObjectAt(0).skeleton->Update(&expression,0);context.RenderScene(target.Get(),rtv,clear,pipeline,scene,camera.GetViewProjection(1),camera.GetPosition());auto face=Pixels(device,context,target.Get());unsigned faceDifference=0;for(size_t i=0;i<face.size();i+=4)if(std::abs(int(face[i])-int(changed[i]))+std::abs(int(face[i+1])-int(changed[i+1]))+std::abs(int(face[i+2])-int(changed[i+2]))>12)++faceDifference;Need(faceDifference>10,"GPU morph did not change visible pixels.");SaveBmp(bin/"SkeletonExpression.bmp",320,320,face);context.WaitForGpu();}
 auto scaled=*asset;scaled.bones[0].scale={.01f,.01f,.01f};auto scaledFile=root/"Assets/Models/Scaled.E999";E999File::Save(scaledFile,scaled);auto bounds=AssetBounds::Load(scaledFile);Need(bounds.extent[1]<.02f,"Skin bind bounds ignore rig scale.");auto wide=*asset;while(wide.bones.size()<256){AssetBone bone;bone.name="Helper_"+std::to_string(wide.bones.size());for(int i:{0,5,10,15})bone.inverseBind[i]=1;wide.bones.push_back(bone);}AssetClip edge;edge.name="LastBone";edge.duration=1;AssetTrack track;track.bone=255;track.channel=1;track.keys={{0,{0,0,0,1}},{1,{.70710678f,0,0,.70710678f}}};edge.tracks.push_back(track);wide.clips.push_back(edge);E999File::Validate(wide);SkeletonPose boundary(std::make_shared<ModelAsset>(wide));SkeletalRequest lastBone;lastBone.clip="LastBone";lastBone.fade=0;lastBone.revision=1;boundary.Update(&lastBone,.5);Need(std::abs(boundary.matrices[255]._23)>.5f,"256th rig node is not animated.");
 ProjectDocument project;project.root=root;project.session.assetRoot=root;AuthoringObject node;node.id=1;node.primitive=2;node.model="Assets/Models/Character.E999";node.position={0,.92f,0};project.session.objects.push_back(node);AuthoringObject floor;floor.id=2;floor.position={0,-.5f,0};floor.scale={20,1,20};floor.body=BodyType::Static;project.session.objects.push_back(floor);project.Save(root/"Project.e999project");{std::ofstream script(root/"Scripts/Engine.rb");script<<"def configure_graphics\n graphics.resolution=[640,360]\nend\ndef start\n skeletal.play(1,'Walk',fade:0)\n physics.body(1,type: :dynamic,mass:80,friction:0,restitution:0)\n physics.capsule(1,radius:0.3,height:1.8)\n skeletal.material(1,'Body',type: :skin)\n skeletal.material(1,'Eyes',type: :eye)\n skeletal.material(1,'Hair',type: :hair)\n skeletal.secondary(1,'hair',bones:['HairRoot','HairMid','HairTip'])\n skeletal.secondary(1,'cloth',bones:['SkirtRoot','SkirtMid','SkirtTip'])\n skeletal.ik(1,'footL',root:'Hip_L',middle:'Knee_L',tip:'Foot_L',ground:true,pole:[0,0,1])\n skeletal.ik(1,'footR',root:'Hip_R',middle:'Knee_R',tip:'Foot_R',ground:true,pole:[0,0,1])\n camera.look_at([0,1,-3],[0,0,0])\nend\n";}
 EngineControls control;RubyRunner ruby;ruby.Start(root,project.session,&control);std::string log;auto start=GetTickCount64();while(!ruby.Ready()&&GetTickCount64()-start<3000){Need(ruby.Tick(project.session,0,log),log.c_str());Sleep(1);}Need(project.session.skeletal[1].clip=="Walk","Ruby skeletal command missing.");project.session.playing=true;ApplicationHost host;host.authoring=&project.session;host.controls=&control;host.validateGpu=true;double last=0;host.update=[&](const EngineStatus& status){std::string log;Need(ruby.Tick(project.session,status.simulationSeconds-last,log),log.c_str());last=status.simulationSeconds;if(status.simulationSeconds>1&&status.frames>60)control.running=false;};Application app;app.Run(host);ruby.Stop();std::cout<<"GLB skin / E999 v3 / morph / IK / root motion / GPU ragdoll / secondary / bind pose / quaternion interpolation / instance isolation / pause / crossfade / Ruby / GPU raster and shadows passed.\n";return 0;
 }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}

