#include "Engine/physics/PhysicsWorld.h"
#include "Engine/authoring/ProjectDocument.h"
#include "Engine/authoring/RuntimeScene.h"
#include "Engine/scripting/RubyRunner.h"
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <cmath>
using namespace e999;
static AuthoringSession Scene(){AuthoringSession s;s.playing=true;AuthoringObject floor;floor.id=1;floor.position={0,-.5f,0};floor.scale={20,1,20};floor.body=BodyType::Static;s.objects.push_back(floor);AuthoringObject cube;cube.id=2;cube.position={0,4,0};cube.body=BodyType::Dynamic;s.objects.push_back(cube);return s;}
static void Require(bool condition,const char* message){if(!condition)throw std::runtime_error(message);}
static float Hit(PhysicsWorld& world,AuthoringSession& scene,std::array<float,3> origin,std::uint64_t& id){scene.queryResults.clear();scene.queries.push_back({7,0,origin,{0,-1,0},30,0});world.Step(scene,0);Require(scene.queryResults.size()==1,"Parented query returned no result.");id=scene.queryResults[0].id;return scene.queryResults[0].position[1];}
static void ParentedBodies(){
 AuthoringSession s;s.playing=true;AuthoringObject group;group.id=10;group.position={0,3,0};s.objects.push_back(group);
 AuthoringObject floor;floor.id=1;floor.parent=10;floor.position={0,-.5f,0};floor.scale={20,1,20};floor.body=BodyType::Static;s.objects.push_back(floor);
 AuthoringObject cube;cube.id=2;cube.parent=10;cube.position={0,2,0};cube.body=BodyType::Dynamic;s.objects.push_back(cube);
 AuthoringObject lift;lift.id=3;lift.parent=10;lift.position={30,0,0};lift.scale={2,1,2};lift.body=BodyType::Kinematic;s.objects.push_back(lift);
 PhysicsWorld world;world.SetBackend(PhysicsWorld::Backend::CpuOnly);for(int i=0;i<240;++i)world.Step(s,1.0/120);
 // The floor collides at its world height, and the dynamic child's result is written back as local.
 Require(s.objects[2].position[1]>.4f&&s.objects[2].position[1]<.65f,"Dynamic child did not land on the parented floor.");std::uint64_t id=0;Require(std::abs(Hit(world,s,{5,10,0},id)-3)<.01f&&id==1,"Static child collider is not at its world pose.");
 s.objects[0].position[0]=5;s.Changed();for(int i=0;i<30;++i)world.Step(s,1.0/120);
 Require(std::abs(s.objects[2].position[0]+5)<.05f,"A dynamic child must keep its world position when its parent moves.");Require(std::abs(s.objects[3].position[0]-30)<1e-5f,"Kinematic child transform must stay owned by the hierarchy.");
 Require(std::abs(Hit(world,s,{35,10,0},id)-3.5f)<.01f&&id==3,"Kinematic child did not follow its parent.");
 s.objects[2].position={0,3,0};s.Changed();world.Step(s,1.0/120);Require(s.objects[2].position[1]>2.9f&&std::abs(s.objects[2].position[0])<.05f,"Script move of a dynamic child failed.");
 AuthoringSession scaled;scaled.playing=true;group.position={0,0,0};group.scale={2,2,2};scaled.objects.push_back(group);floor.position={0,0,0};floor.scale={1,1,1};scaled.objects.push_back(floor);PhysicsWorld scaledWorld;scaledWorld.SetBackend(PhysicsWorld::Backend::CpuOnly);scaledWorld.Step(scaled,1.0/120);
 Require(std::abs(Hit(scaledWorld,scaled,{.9f,10,0},id)-1)<.01f,"Child collider ignored its parent's scale.");
 // A spawned multi-part prefab keeps its child bodies.
 const auto root=std::filesystem::temp_directory_path()/(L"EnginePrefabPhysics-"+std::to_wstring(GetCurrentProcessId()));std::filesystem::create_directories(root/"Assets");
 {ProjectDocument source;source.Empty();source.root=root;source.file=root/"Source.e999project";source.Add(0);auto parent=source.session.selected;source.Add(0);auto part=source.session.selected;for(auto& node:source.session.objects){if(node.id==parent||node.id==part){node.position={0,0,0};node.scale={1,1,1};}if(node.id==part){node.position={4,0,0};node.body=BodyType::Static;}}source.SetParent(part,parent);std::ofstream file(root/"Assets/Parts.e999prefab",std::ios::binary);file<<source.PrefabData(parent);}
 AuthoringSession game;game.playing=true;game.assetRoot=root;SpawnPrefab(game,"Assets/Parts.e999prefab",{10,0,0});PhysicsWorld gameWorld;gameWorld.SetBackend(PhysicsWorld::Backend::CpuOnly);gameWorld.Step(game,1.0/120);
 const float top=Hit(gameWorld,game,{14,10,0},id);std::error_code ignored;std::filesystem::remove_all(root,ignored);Require(std::abs(top-.5f)<.01f&&id!=0,"Spawned prefab child has no collider.");
}
static void CpuFallback(){
 ParentedBodies();
 auto scene=Scene();PhysicsWorld world;world.SetBackend(PhysicsWorld::Backend::CpuOnly);
 for(int i=0;i<240;++i)world.Step(scene,1.0/120);
 Require(!world.UsesGpu()&&world.StepCount()==240&&world.ActorCount()==2,"CPU physics backend/counts failed.");
 Require(scene.objects[1].position[1]>.4f&&scene.objects[1].position[1]<.65f&&!scene.collisions.empty(),"CPU gravity/contact failed.");
 scene.queries.push_back({1,2,{0,2,0},{0,-1,0},5,0});world.Step(scene,0);
 Require(scene.queryResults.size()==1&&scene.queryResults[0].id==1,"CPU raycast/self exclusion failed.");
 scene.physicsCommands.push_back({PhysicsCommand::Kind::Impulse,2,{0,5,0}});
 for(int i=0;i<30;++i)world.Step(scene,1.0/120);
 Require(scene.objects[1].position[1]>1,"CPU impulse failed.");
 auto capsule=Scene();capsule.objects[1].position={0,2,0};ColliderSettings config;config.capsule=true;config.radius=.35f;config.height=1.8f;capsule.colliders[2]=config;
 PhysicsWorld capsuleWorld;capsuleWorld.SetBackend(PhysicsWorld::Backend::CpuOnly);
 for(int i=0;i<240;++i)capsuleWorld.Step(capsule,1.0/120);
 Require(capsule.grounded[2]&&capsule.objects[1].position[1]>.8f&&capsule.objects[1].position[1]<1.05f,"CPU capsule grounding failed.");
 capsule.physicsCommands.push_back({PhysicsCommand::Kind::Move,2,{2,0,0}});
 for(int i=0;i<30;++i)capsuleWorld.Step(capsule,1.0/120);
 Require(capsule.objects[1].position[0]>.15f,"CPU character movement failed.");
 auto unavailable=Scene();PhysicsWorld automatic;automatic.SetAdapterLuid(0xffffffffffffffffull);
 for(int i=0;i<240;++i)automatic.Step(unavailable,1.0/120);
 Require(!automatic.UsesGpu()&&automatic.StepCount()==240&&unavailable.objects[1].position[1]<.65f,"Automatic CPU fallback failed.");
 world.Reset();Require(world.ActorCount()==0&&!world.UsesGpu(),"CPU reset failed.");
 std::cout<<"CPU PhysX gravity/contact/query/impulse/capsule/movement and automatic adapter fallback passed.\n";
}
int main(int argc,char** argv){try{
 if(argc>1&&std::string(argv[1])=="--cpu-only"){CpuFallback();return 0;}
 auto paused=Scene();paused.playing=false;PhysicsWorld preview;preview.Step(paused,1);Require(preview.ActorCount()==0&&paused.objects[1].position[1]==4,"Preview simulated physics.");
 auto scene=Scene();PhysicsWorld world;for(int i=0;i<240;++i)world.Step(scene,1.0/120);Require(world.UsesGpu(),"PhysX GPU dynamics/broadphase not active.");Require(world.ActorCount()==2&&world.StepCount()==240,"Actor/fixed-step counts failed.");Require(scene.objects[1].position[1]>.4f&&scene.objects[1].position[1]<.65f,"Body did not rest on floor.");Require(!scene.collisions.empty(),"Collision events missing.");
 scene.queries.push_back({1,2,{0,2,0},{0,-1,0},5,0});scene.queries.push_back({2,0,{0,2,0},{0,-1,0},5,.1f});world.Step(scene,0);Require(scene.queryResults.size()==2&&scene.queryResults[0].id==1&&scene.queryResults[1].id==2,"Ray / sphere cast nearest hit or self exclusion failed.");scene.queryResults.clear();
 scene.physicsCommands.push_back({PhysicsCommand::Kind::Move,2,{2,0,0}});for(int i=0;i<30;++i)world.Step(scene,1.0/120);Require(scene.objects[1].position[0]>.15f,"Character horizontal movement failed.");scene.physicsCommands.push_back({PhysicsCommand::Kind::Jump,2,{0,5,0}});for(int i=0;i<20;++i)world.Step(scene,1.0/120);Require(scene.objects[1].position[1]>1,"Grounded jump failed.");auto height=scene.objects[1].position[1];scene.physicsCommands.push_back({PhysicsCommand::Kind::Jump,2,{0,50,0}});for(int i=0;i<5;++i)world.Step(scene,1.0/120);Require(scene.objects[1].position[1]<height+1,"Air jump was accepted.");for(int i=0;i<150;++i)world.Step(scene,1.0/120);
 scene.physicsCommands.push_back({PhysicsCommand::Kind::Impulse,2,{0,5,0}});for(int i=0;i<30;++i)world.Step(scene,1.0/120);Require(scene.objects[1].position[1]>1,"Impulse failed.");
 auto ledge=Scene();ledge.objects[0].scale={2,1,4};ledge.objects[1].position={.85f,.5f,0};PhysicsWorld ledgeWorld;for(unsigned frame=0;frame<60;++frame)ledgeWorld.Step(ledge,1.0/120);Require(ledge.grounded[2],"Ledge fixture is not grounded.");ledge.physicsCommands.push_back({PhysicsCommand::Kind::Move,2,{6,0,0}});for(unsigned frame=0;frame<20&&ledge.grounded[2];++frame)ledgeWorld.Step(ledge,1.0/120);Require(!ledge.grounded[2],"Character did not leave ledge.");float offHeight=ledge.objects[1].position[1];ledge.physicsCommands.push_back({PhysicsCommand::Kind::Jump,2,{0,5,0}});for(unsigned frame=0;frame<8;++frame)ledgeWorld.Step(ledge,1.0/120);Require(ledge.objects[1].position[1]>offHeight+.1f,"Native coyote jump failed.");
 auto fast=Scene(),slow=Scene();PhysicsWorld a,b;for(int i=0;i<480;++i)a.Step(fast,1.0/240);for(int i=0;i<120;++i)b.Step(slow,1.0/60);Require(std::abs(fast.objects[1].position[1]-slow.objects[1].position[1])<.02f,"Physics depends on rendering rate.");
 auto turning=Scene();PhysicsWorld rotationWorld;turning.physicsCommands.push_back({PhysicsCommand::Kind::Velocity,2,{2,0,0}});rotationWorld.Step(turning,1.0/120);rotationWorld.Step(turning,1.0/120);auto beforeTurn=turning.objects[1].position[0];turning.objects[1].rotation[1]=1;rotationWorld.Step(turning,1.0/120);Require(turning.objects[1].position[0]>beforeTurn+.01f,"Scripted facing rotation rewound physics translation.");
 auto root=std::filesystem::temp_directory_path()/(L"EnginePhysXTests-"+std::to_wstring(GetCurrentProcessId()));std::filesystem::create_directories(root/"Scripts");ProjectDocument document;document.session=Scene();document.session.playing=false;document.Save(root/"Physics.e999project");ProjectDocument loaded;loaded.Load(root/"Physics.e999project");Require(loaded.session.objects[1].body==BodyType::Dynamic,"Physics project roundtrip failed.");loaded.session.queries.push_back({1,2,{0,2,0},{0,-1,0},5,0});loaded.session.queryResults.push_back({1,1,2,{0,0,0},{0,1,0}});loaded.Load(root/"Physics.e999project");Require(loaded.session.queries.empty()&&loaded.session.queryResults.empty(),"Scene load leaked pending physics casts.");
 {std::ofstream file(root/"Scripts/Engine.rb");file<<"def start\n physics.body(1,type: :static)\n physics.body(2,type: :dynamic)\n physics.impulse(2,[0,3,0])\nend\ndef on_collision(a,b)\n puts 'physics-contact'\nend\n";}
 RubyRunner ruby;std::string log;ruby.Start(root,loaded.session);auto begin=GetTickCount64();while(!ruby.Ready()&&GetTickCount64()-begin<3000){Require(ruby.Tick(loaded.session,0,log),"Ruby physics initialization failed.");Sleep(1);}Require(ruby.Ready()&&!loaded.session.physicsCommands.empty(),"Ruby physics API missing.");loaded.session.playing=true;PhysicsWorld integration;for(int i=0;i<480;++i){integration.Step(loaded.session,1.0/120);Require(ruby.Tick(loaded.session,1.0/120,log),"Ruby/PhysX bridge failed.");Sleep(1);}Require(log.find("physics-contact")!=std::string::npos,"Ruby collision callback missing.");Require(loaded.session.objects[1].position[1]<.7f,"Ruby readback reset the physics pose.");ruby.Stop();
 auto unavailable=Scene();PhysicsWorld forbidden;forbidden.SetBackend(PhysicsWorld::Backend::GpuOnly);forbidden.SetAdapterLuid(0xffffffffffffffffull);bool rejected=false;try{forbidden.Step(unavailable,1.0/120);}catch(...){rejected=true;}Require(rejected&&!forbidden.UsesGpu()&&forbidden.StepCount()==0,"Explicit GPU-only mode fell back to CPU.");world.Reset();Require(!world.UsesGpu(),"GPU scene survived reset.");Require(world.ActorCount()==0,"PhysX reset failed.");std::cout<<"PhysX GPU dynamics/broadphase/gravity/contact/impulse/fixed timestep/preview/project/Ruby/GPU-only policy passed.\n";return 0;
 }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
