#include "Engine/physics/PhysicsWorld.h"
#include "Engine/authoring/ProjectDocument.h"
#include "Engine/authoring/RuntimeScene.h"
#include "Engine/scripting/RubyRunner.h"
#include "Engine/assets/Skeleton.h"
#include "Engine/assets/E999File.h"
#include <chrono>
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
// P1 rigid-body features: triggers, contact details and end, layers, locks, overlap, time scale, convex hulls, Ruby API.
static void Features(PhysicsWorld::Backend backend){
 auto make=[&]{auto s=Scene();return s;};auto run=[&](PhysicsWorld& world,AuthoringSession& s,int steps){for(int i=0;i<steps;++i)world.Step(s,1.0/120);};
 auto count=[](const AuthoringSession& s,PhysicsEvent::Kind kind,std::uint64_t a,std::uint64_t b){return std::count_if(s.physicsEvents.begin(),s.physicsEvents.end(),[&](auto& e){return e.kind==kind&&e.first==a&&e.second==b;});};
 // A static trigger box between the falling cube and the floor: enter then exit, never a contact with the trigger.
 {auto s=make();AuthoringObject zone;zone.id=3;zone.position={0,2,0};zone.scale={3,.4f,3};zone.body=BodyType::Static;s.objects.push_back(zone);BodyOptions trigger;trigger.trigger=true;s.bodyOptions[3]=trigger;PhysicsWorld world;world.SetBackend(backend);
  std::vector<PhysicsEvent> all;std::vector<PhysicsCollision> hits;for(int i=0;i<240;++i){world.Step(s,1.0/120);all.insert(all.end(),s.physicsEvents.begin(),s.physicsEvents.end());s.physicsEvents.clear();hits.insert(hits.end(),s.collisions.begin(),s.collisions.end());s.collisions.clear();}
  s.physicsEvents=all;Require(count(s,PhysicsEvent::Kind::TriggerEnter,3,2)==1&&count(s,PhysicsEvent::Kind::TriggerExit,3,2)==1,"Trigger must report one enter and one exit.");
  Require(std::none_of(hits.begin(),hits.end(),[](auto& c){return c.first==3||c.second==3;}),"A trigger must not collide.");Require(s.objects[1].position[1]<.65f,"A body must fall through a trigger.");
  auto landing=std::find_if(hits.begin(),hits.end(),[](auto& c){return (c.first==1&&c.second==2)||(c.first==2&&c.second==1);});Require(landing!=hits.end()&&landing->impulse>.05f&&std::abs(std::abs(landing->normal[1])-1)<.05f&&std::abs(landing->point[1])<.1f,"Contact must report point, normal and impulse.");
  s.queries.push_back({9,0,{0,5,0},{0,-1,0},10,0});world.Step(s,0);Require(s.queryResults.size()==1&&s.queryResults[0].id==2,"Rays must pass through triggers.");
  s.physicsCommands.push_back({PhysicsCommand::Kind::Teleport,2,{0,6,0}});s.physicsEvents.clear();run(world,s,2);Require(count(s,PhysicsEvent::Kind::ContactEnd,1,2)+count(s,PhysicsEvent::Kind::ContactEnd,2,1)==1,"Leaving the floor must end the contact.");}
 std::cout<<"  trigger/contact ok\n"<<std::flush;
 // Layers: floor on 1, cube on 2; layers 1 and 2 do not collide, so the cube falls through. Queries can skip layers.
 {auto s=make();BodyOptions floor;floor.layer=1;BodyOptions cube;cube.layer=2;s.bodyOptions[1]=floor;s.bodyOptions[2]=cube;s.layerMasks[1]&=~(1u<<2);s.layerMasks[2]&=~(1u<<1);PhysicsWorld world;world.SetBackend(backend);run(world,s,180);Require(s.objects[1].position[1]<-2,"Non-colliding layers must pass through.");
  s.queries.push_back({1,0,{0,5,0},{0,-1,0},10,0,~(1u<<1)});world.Step(s,0);Require(s.queryResults.size()==1&&s.queryResults[0].id!=1,"A ray layer mask must skip the floor layer.");
  s.layerMasks.fill(~0u);s.physicsCommands.push_back({PhysicsCommand::Kind::Teleport,2,{0,3,0}});run(world,s,240);Require(s.objects[1].position[1]>.4f&&s.objects[1].position[1]<.65f,"Re-enabled layers must collide again.");}
 // Inspector layer / trigger (project format 12): a trigger floor lets the cube fall through, and the fields survive save / load.
 {auto s=make();s.objects[0].trigger=true;s.objects[0].physicsLayer=5;PhysicsWorld world;world.SetBackend(backend);run(world,s,180);Require(s.objects[1].position[1]<-2,"An Inspector trigger must not collide.");
  auto folder=std::filesystem::temp_directory_path()/(L"EngineLayers-"+std::to_wstring(GetCurrentProcessId()));std::filesystem::create_directories(folder);ProjectDocument document;document.session=make();document.session.playing=false;document.session.objects[0].trigger=true;document.session.objects[0].physicsLayer=5;document.Save(folder/"Layers.e999project");
  ProjectDocument loaded;loaded.Load(folder/"Layers.e999project");std::error_code ignored;std::filesystem::remove_all(folder,ignored);Require(loaded.session.objects[0].trigger&&loaded.session.objects[0].physicsLayer==5&&!loaded.session.objects[1].trigger,"Layer / trigger must survive save and load.");}
 std::cout<<"  layers ok\n"<<std::flush;
 // Position / rotation locks, damping, time scale and overlap.
 {auto s=make();BodyOptions locked;locked.lockPosition={true,false,true};locked.lockRotation={true,true,true};s.bodyOptions[2]=locked;PhysicsWorld world;world.SetBackend(backend);s.physicsCommands.push_back({PhysicsCommand::Kind::Velocity,2,{3,0,3}});run(world,s,120);
  Require(std::abs(s.objects[1].position[0])<1e-3f&&std::abs(s.objects[1].position[2])<1e-3f&&s.objects[1].position[1]<.65f,"Locked axes must not move while gravity still acts.");
  s.physicsTimeScale=0;auto frozen=s.objects[1].position;s.physicsCommands.push_back({PhysicsCommand::Kind::Teleport,2,{0,3,0}});run(world,s,1);frozen=s.objects[1].position;run(world,s,60);Require(std::abs(s.objects[1].position[1]-frozen[1])<1e-4f,"Time scale 0 must freeze physics.");
  s.physicsTimeScale=.25f;run(world,s,60);const float slow=3-s.objects[1].position[1];Require(slow>.02f&&slow<.2f,"Time scale 0.25 must slow the fall (expected ~0.08 m in 0.5 s).");s.physicsTimeScale=1;
  s.overlaps.push_back({4,0,{0,0,0},1.5f});run(world,s,1);Require(s.overlapResults.size()==1&&s.overlapResults[0].ids==std::vector<std::uint64_t>{1},"Overlap must find the floor only.");
  auto damped=make();BodyOptions heavy;heavy.linearDamping=50;damped.bodyOptions[2]=heavy;PhysicsWorld dampedWorld;dampedWorld.SetBackend(backend);run(dampedWorld,damped,60);Require(damped.objects[1].position[1]>3.5f,"Strong linear damping must slow the fall.");}
 std::cout<<"  locks/time/overlap/damping ok\n"<<std::flush;
 // Convex hull of a model: a tilted cube model lands on a face (bounding-box colliders of rotated models would not).
 {const auto assets=std::filesystem::path(__FILE__).parent_path().parent_path()/"Assets";if(std::filesystem::is_regular_file(assets/"DemoCube.E999")){auto s=make();s.assetRoot=assets;s.objects[1].primitive=2;s.objects[1].model="DemoCube.E999";s.objects[1].rotation={.3f,0,.2f};BodyOptions hull;hull.shape=1;s.bodyOptions[2]=hull;PhysicsWorld world;world.SetBackend(backend);run(world,s,480);
   Require(s.objects[1].position[1]>.2f&&s.objects[1].position[1]<1.2f,"Convex model must rest on the floor.");BodyOptions bad;bad.shape=1;auto flat=make();flat.bodyOptions[1]=bad;PhysicsWorld rejectWorld;rejectWorld.SetBackend(backend);bool rejected=false;try{rejectWorld.Step(flat,1.0/120);}catch(const std::exception&){rejected=true;}Require(rejected,"A convex collider without a model must be rejected.");}}
 // Cloth (P5) on a model part: attaching rebuilds the scene structure, the pinned top stays, the rest falls; a grab drags
 // a particle; removal drops the deformation.
 {const auto assets=std::filesystem::path(__FILE__).parent_path().parent_path()/"Assets";if(std::filesystem::is_regular_file(assets/"DemoCube.E999")){auto s=make();s.assetRoot=assets;s.objects[1].primitive=2;s.objects[1].model="DemoCube.E999";s.objects[1].body=BodyType::None;s.objects[1].position={0,3,0};
   ClothRequest request;request.pin=.02f;request.stretchCompliance=.05f;request.maxStretch=1.6f;s.clothRequests[2]=request;PhysicsWorld world;world.SetBackend(backend);const auto structure=s.structure;world.Step(s,1.0/120);Require(s.structure>structure&&s.cloths.count(2)&&s.cloths[2].count(0),"Attaching cloth must publish a deformation and rebuild the scene.");
   auto cloth=s.cloths[2][0];const auto rest=cloth->positions;float top=-1e9f;for(auto& p:rest)top=std::max(top,p.y);run(world,s,120);Require(cloth->revision>0&&cloth->positions.size()==rest.size(),"Cloth must publish every step.");
   float lowest=1e9f;for(size_t i=0;i<rest.size();++i){if(rest[i].y>=top-1e-4f)Require(std::abs(cloth->positions[i].y-rest[i].y)<1e-3f,"Pinned cloth vertices must stay.");lowest=std::min(lowest,cloth->positions[i].y);}/* the cube welds into one closed cloth: the free bottom sags until its edges hit the 1.2x strain limit */Require(lowest<-.55f,("Unpinned cloth must sag (part space lowest "+std::to_string(lowest)+").").c_str());
   for(auto& n:cloth->normals)Require(std::abs(n.x*n.x+n.y*n.y+n.z*n.z-1)<1e-3f,"Cloth normals must be unit length.");
   s.clothGrabs.push_back({0,2,{0,3-2.5f,0},10});run(world,s,1);s.clothGrabs.push_back({1,2,{2,2.5f,0},1});run(world,s,60);float farthest=-1e9f;for(auto& p:cloth->positions)farthest=std::max(farthest,p.x);Require(farthest>.8f,"A dragged cloth particle must follow the grab point.");
   s.clothGrabs.push_back({2,2,{0,0,0},1});s.clothRequests.erase(2);const auto before=s.structure;run(world,s,1);Require(!s.cloths.count(2)&&s.structure>before,"Removing cloth must drop its deformation and rebuild the scene.");}}
 // Cloth against boxes: with the ground plane off, a free cloth lands on a static box table (PhysX shape queries) and
 // rests higher than the same cloth landing on the floor box below it.
 {const auto assets=std::filesystem::path(__FILE__).parent_path().parent_path()/"Assets";if(std::filesystem::is_regular_file(assets/"DemoCube.E999")){auto drop=[&](bool table){auto s=make();s.assetRoot=assets;s.objects[1].primitive=2;s.objects[1].model="DemoCube.E999";s.objects[1].body=BodyType::None;s.objects[1].position={0,3,0};s.objects[1].scale={.5f,.5f,.5f};
    if(table){AuthoringObject top;top.id=3;top.position={0,1,0};top.scale={8,.2f,8};top.body=BodyType::Static;s.objects.push_back(top);}ClothRequest request;request.pin=0;request.ground=false;request.selfDistance=.01f;s.clothRequests[2]=request;PhysicsWorld world;world.SetBackend(backend);run(world,s,240);
    float lowest=1e9f;for(auto& p:s.cloths[2][0]->positions)lowest=std::min(lowest,p.y);run(world,s,30);float later=1e9f;for(auto& p:s.cloths[2][0]->positions)later=std::min(later,p.y);Require(std::abs(later-lowest)<.02f,"Cloth must stop on boxes, not sink through.");return lowest;};
   const float onFloor=drop(false),onTable=drop(true);Require(onTable-onFloor>2,("Cloth must rest on the table box, above the floor (part-space lowest "+std::to_string(onTable)+" vs "+std::to_string(onFloor)+").").c_str());}} // Skinned cloth: targets follow the skin matrices handed over by ClothPose (strength 1 = exactly on the skinned
 // vertices); a tethered cloth (strength 0.5) is pulled away along a ray grab and springs back after release.
 {const auto models=std::filesystem::path(__FILE__).parent_path().parent_path()/"Assets/SkeletalDemo/Assets/Models";if(std::filesystem::is_regular_file(models/"Mannequin.E999")){
   auto asset=std::make_shared<ModelAsset>(E999File::Load(models/"Mannequin.E999"));SkeletonPose pose(asset);for(size_t b=0;b<asset->bones.size();++b)DirectX::XMStoreFloat4x4(&pose.matrices[b],DirectX::XMMatrixTranslation(0,1,0));
   const auto& mesh=asset->meshes.at(asset->objects.at(0).mesh);auto s=make();s.assetRoot=models;s.objects[1].primitive=2;s.objects[1].model="Mannequin.E999";s.objects[1].body=BodyType::None;s.objects[1].position={0,0,0};
   ClothRequest request;request.pin=0;request.strength=1;request.ground=false;s.clothRequests[2]=request;PhysicsWorld world;world.SetBackend(backend);world.ClothPose(2,pose);run(world,s,2);
   auto cloth=s.cloths[2][0];float worst=0;for(size_t i=0;i<mesh.vertices.size();++i){const auto& v=mesh.vertices[i];if(v.weights[0]+v.weights[1]+v.weights[2]+v.weights[3]<=0)continue;worst=std::max({worst,std::abs(cloth->positions[i].x-v.position[0]),std::abs(cloth->positions[i].y-(v.position[1]+1)),std::abs(cloth->positions[i].z-v.position[2])});}
   Require(worst<1e-3f,("Fully attached skinned cloth must sit on the skinned vertices (worst "+std::to_string(worst)+" m).").c_str());
   request.strength=.5f;request.bones={{asset->bones.at(1).name,.02f}};/* grab test pulls through the body: no skin depth */request.surfaceDepth=0;s.clothRequests[2]=request;run(world,s,60);cloth=s.cloths[2][0];const auto rest=cloth->positions;
   // Ray grab along +z through the first vertex (world = part space here: node at the origin, unscaled).
   const auto& first=rest[0];ClothGrab grab;grab.id=2;grab.kind=3;grab.point={first.x,first.y,first.z-5};grab.direction={0,0,1};grab.radius=.05f;s.clothGrabs.push_back(grab);run(world,s,1);
   /* pull outwards along the surface normal: cloth cannot be dragged into the body (skin depth) */const auto out=cloth->normals[0];grab.kind=4;grab.point={first.x+out.x*.5f,first.y+out.y*.5f,first.z-5+out.z*.5f};s.clothGrabs.push_back(grab);run(world,s,60);auto moved=[&](size_t i){const float dx=cloth->positions[i].x-rest[i].x,dy=cloth->positions[i].y-rest[i].y,dz=cloth->positions[i].z-rest[i].z;return std::sqrt(dx*dx+dy*dy+dz*dz);};float pulled=0;for(size_t i=0;i<rest.size();++i)pulled=std::max(pulled,moved(i));Require(pulled>.3f,("A ray-grabbed skinned cloth must stretch towards the drag (moved "+std::to_string(pulled)+" m).").c_str());
   grab.kind=2;s.clothGrabs.push_back(grab);run(world,s,240);float back=0;for(size_t i=0;i<rest.size();++i)back=std::max(back,moved(i));Require(back<.05f,("Released skinned cloth must spring back to the body (still "+std::to_string(back)+" m off).").c_str());}} // Joints (P2): a hinged door holds against gravity and turns about its hinge; a rope keeps a body within its length; a
 // fixed joint weaker than the body's weight breaks once (event); a spring settles mg/k below its anchor; removal drops it.
 {auto door=make();door.objects[1].position={.5f,2,0};door.objects[1].scale={1,2,.1f};JointRequest hinge;hinge.type=1;hinge.first=2;hinge.anchor={0,2,0};hinge.axis={0,1,0};door.joints[1]=hinge;PhysicsWorld world;world.SetBackend(backend);run(world,door,120);
  Require(std::abs(door.objects[1].position[1]-2)<.05f,"A hinged door must not fall.");door.physicsCommands.push_back({PhysicsCommand::Kind::Impulse,2,{0,0,2}});run(world,door,60);const auto& p=door.objects[1].position;
  Require(std::abs(std::hypot(p[0],p[2])-.5f)<.05f&&std::abs(p[2])>.05f,"A hinged door must swing about its hinge.");}
 {auto hanging=make();JointRequest rope;rope.type=4;rope.first=2;rope.anchor={0,6,0};rope.low=0;rope.high=1;hanging.objects[1].position={0,5.5f,0};hanging.joints[7]=rope;PhysicsWorld world;world.SetBackend(backend);run(world,hanging,240);
  const auto& p=hanging.objects[1].position;Require(std::sqrt(p[0]*p[0]+(p[1]-6)*(p[1]-6)+p[2]*p[2])<1.05f,"A rope must hold its body within its length.");
  hanging.joints.erase(7);run(world,hanging,240);Require(hanging.objects[1].position[1]<1,"Removing the rope must let the body fall.");}
 {auto weak=make();JointRequest fixed;fixed.type=0;fixed.first=2;fixed.anchor={0,4,0};fixed.breakForce=2;weak.joints[3]=fixed;PhysicsWorld world;world.SetBackend(backend);std::vector<PhysicsEvent> events;for(int i=0;i<240;++i){world.Step(weak,1.0/120);events.insert(events.end(),weak.physicsEvents.begin(),weak.physicsEvents.end());weak.physicsEvents.clear();}
  Require(std::count_if(events.begin(),events.end(),[](auto& e){return e.kind==PhysicsEvent::Kind::JointBreak&&e.first==3;})==1&&weak.brokenJoints.count(3),"A fixed joint weaker than the weight must break once.");Require(weak.objects[1].position[1]<1,"A body must fall after its joint breaks.");}
 {auto springy=make();JointRequest spring;spring.type=5;spring.first=2;spring.anchor={0,4,0};spring.low=0;spring.high=0;spring.stiffness=100;spring.damping=20;springy.joints[4]=spring;PhysicsWorld world;world.SetBackend(backend);run(world,springy,480);
  const float sag=4-springy.objects[1].position[1];Require(sag>.04f&&sag<.25f,"A spring must settle about m g / k below its anchor (0.1 m).");}
 // A motorised slider pushes its body along +axis at motorSpeed while holding it against gravity.
 {auto rail=make();rail.objects[1].position={0,3,0};JointRequest slider;slider.type=2;slider.first=2;slider.anchor={0,3,0};slider.axis={1,0,0};slider.motorSpeed=1;slider.motorForce=1000;rail.joints[5]=slider;PhysicsWorld world;world.SetBackend(backend);run(world,rail,120);
  const auto& p=rail.objects[1].position;Require(p[0]>.7f&&p[0]<1.3f&&std::abs(p[1]-3)<.05f&&std::abs(p[2])<.05f,("A slider motor must move its body ~1 m along +axis in 1 s (x="+std::to_string(p[0])+").").c_str());}
 // Breakable pieces: dynamic children of a spawned group inherit the replaced body's velocity.
 {auto s=make();s.objects[1].position={0,3,0};PhysicsWorld world;world.SetBackend(backend);s.physicsCommands.push_back({PhysicsCommand::Kind::Velocity,2,{5,0,0}});run(world,s,1);const float x0=s.objects[1].position[0];
  AuthoringObject group=s.objects[1];group.id=10;group.body=BodyType::None;group.scale={1,1,1};AuthoringObject left;left.id=11;left.parent=10;left.position={-.3f,0,0};left.scale={.4f,.4f,.4f};left.body=BodyType::Dynamic;AuthoringObject right=left;right.id=12;right.position={.3f,0,0};
  s.objects.erase(s.objects.begin()+1);s.objects.push_back(group);s.objects.push_back(left);s.objects.push_back(right);s.inheritMotion[10]=2;s.Changed(true);run(world,s,12);Require(s.inheritMotion.empty(),"Inherited motion must be consumed by the sync.");
  for(auto& o:s.objects)if(o.id==11||o.id==12){/* children publish local positions; the group stays at x0 */const float moved=o.position[0]-(o.id==11?-.3f:.3f);(void)x0;Require(moved>.35f&&moved<.65f,"Pieces must keep the broken body's velocity (~0.5 m in 0.1 s).");}}
 // Environment (P7) and moving platforms (P3).
 {auto blast=make();PhysicsWorld world;world.SetBackend(backend);run(world,blast,240);const auto rest=blast.objects[1].position;blast.explosions.push_back({{.6f,0,0},3,10,.5f});run(world,blast,30);const auto& p=blast.objects[1].position;
  Require(p[1]>rest[1]+.3f&&p[0]<rest[0]-.1f,"An explosion must throw a nearby body away and up.");blast.explosions.push_back({{50,0,0},3,10,.5f});const auto before=blast.objects[1].position;run(world,blast,1);Require(std::abs(blast.objects[1].position[0]-before[0])<.2f,"A distant explosion must not push the body.");}
 {auto pool=make();pool.water={true,2,1000,2};PhysicsWorld world;world.SetBackend(backend);run(world,pool,600);Require(pool.objects[1].position[1]>2.1f&&pool.objects[1].position[1]<3,"A light body must float at the water surface.");
  auto stone=make();stone.objects[1].mass=2000;stone.water={true,2,1000,2};PhysicsWorld stoneWorld;stoneWorld.SetBackend(backend);run(stoneWorld,stone,600);Require(stone.objects[1].position[1]<.7f,"A body denser than water must sink.");}
 {auto ride=make();AuthoringObject platform;platform.id=3;platform.position={0,.25f,0};platform.scale={4,.5f,4};platform.body=BodyType::Kinematic;ride.objects.push_back(platform);ride.objects[1].position={0,1.5f,0};ColliderSettings capsule;capsule.capsule=true;ride.colliders[2]=capsule;
  PhysicsWorld world;world.SetBackend(backend);run(world,ride,120);const float start=ride.objects[1].position[0];for(int i=0;i<120;++i){ride.objects[2].position[0]+=1.f/120;ride.Changed();ride.physicsCommands.push_back({PhysicsCommand::Kind::Move,2,{0,0,0}});world.Step(ride,1.0/120);}
  Require(ride.objects[1].position[0]-start>.6f,"A character standing on a moving platform must ride along.");}
 // Vehicles (P8): a 1.2 t raycast car settles on its springs, drives forward upright, turns right with steer +1, brakes.
 {auto car=make();car.objects[0].scale={400,1,400};car.objects[1].position={0,1.2f,0};car.objects[1].scale={2,.8f,4};car.objects[1].mass=1200;VehicleRequest v;v.wheels={{-.9f,-.3f,1.4f},{.9f,-.3f,1.4f},{-.9f,-.3f,-1.4f},{.9f,-.3f,-1.4f}};v.suspension=.35f;car.vehicles[2]=v;PhysicsWorld world;world.SetBackend(backend);run(world,car,120);
  const auto& c=car.objects[1];Require(car.vehicleGrounded[2]==4&&c.position[1]>.7f&&c.position[1]<1.1f,"A vehicle must rest on its four springs.");const float startZ=c.position[2];
  car.vehicleInputs[2]={1,0,0};run(world,car,240);Require(c.position[2]-startZ>3&&std::abs(c.rotation[0])<.2f&&std::abs(c.rotation[2])<.2f,"Throttle must drive the car forward (+Z) upright.");
  car.vehicleInputs[2]={.5f,1,0};run(world,car,240);Require(c.rotation[1]>.3f,"Steer +1 must turn the car right (yaw towards +X).");
  car.vehicleInputs[2]={0,0,1};run(world,car,240);const auto parked=c.position;run(world,car,60);Require(std::hypot(c.position[0]-parked[0],c.position[2]-parked[2])<.05f,"Braking must stop the car.");}
 // P10 stability: 600 boxes dropped in a 10 x 6 x 10 block settle on the floor without tunnelling, NaN or explosion.
 {AuthoringSession pile;pile.playing=true;AuthoringObject floor;floor.id=1;floor.position={0,-.5f,0};floor.scale={60,1,60};floor.body=BodyType::Static;pile.objects.push_back(floor);std::uint64_t id=2;
  for(int y=0;y<6;++y)for(int z=0;z<10;++z)for(int x=0;x<10;++x){AuthoringObject box;box.id=id++;box.position={(x-4.5f)*1.05f,1+y*1.1f,(z-4.5f)*1.05f};box.scale={.9f,.9f,.9f};box.body=BodyType::Dynamic;pile.objects.push_back(box);}
  PhysicsWorld world;world.SetBackend(backend);const auto begin=std::chrono::steady_clock::now();run(world,pile,480);const double ms=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-begin).count()/480;
  float lowest=1e9f,highest=-1e9f;for(size_t i=1;i<pile.objects.size();++i){for(float v:pile.objects[i].position)Require(std::isfinite(v),"Pile produced a non-finite position.");lowest=std::min(lowest,pile.objects[i].position[1]);highest=std::max(highest,pile.objects[i].position[1]);}
  Require(lowest>.3f&&highest<8,"600 stacked boxes must rest on the floor without tunnelling or flying away.");std::cout<<"pile: 600 boxes, "<<ms<<" ms per 1/120 s step, heights "<<lowest<<".."<<highest<<"\n";}
 std::cout<<"Triggers / contact details and end / layers / locks / damping / time scale / overlap / convex / cloth / joints / explosion / water / platforms / vehicles / pile passed.\n";
}
static void RubyFeatures(PhysicsWorld::Backend backend){
 auto root=std::filesystem::temp_directory_path()/(L"EnginePhysXFeatures-"+std::to_wstring(GetCurrentProcessId()));std::filesystem::create_directories(root/"Scripts");ProjectDocument document;document.session=Scene();document.session.playing=false;
 {AuthoringObject zone;zone.id=3;zone.position={0,2,0};zone.scale={3,.4f,3};document.session.objects.push_back(zone);document.session.objects[1].script="Cube.rb";}document.Save(root/"Physics.e999project");ProjectDocument loaded;loaded.Load(root/"Physics.e999project");
 {std::ofstream file(root/"Scripts/Engine.rb");file<<"def start\n physics.body(1,type: :static,layer: 1)\n physics.body(3,type: :static,trigger: true)\n physics.time_scale=1\n skeletal.material(1,'*',type: :toon,outline: 0.003,face: true)\n skeletal.material(1,'Legs',type: :sheer,denier: 40,skin: [0.9,0.7,0.6])\n skeletal.material(1,'Shirt',type: :generic,wet: 0.5,detail: :weave,detail_scale: 250,detail_strength: 0.4)\n cloth.grab_ray(2,[0,5,-5],[0,0,1],radius: 0.1)\n cloth.drag_ray(2,[0,5,-5],[0,0,2])\n cloth.grab_mouse(2)\n cloth.drag_mouse(2)\n cloth.release(2)\n @probe=nil\n @joint=physics.fixed(2,nil,break_force: 1)\nend\ndef update(dt)\n @probe||=physics.overlap([0,0,0],1.5,layers: [1])\n if @probe.ready? && !@said\n  puts \"overlap #{@probe.ids.inspect}\"\n  @said=true\n end\nend\ndef on_trigger_enter(t,o)\n puts \"engine-enter #{t} #{o}\"\nend\ndef on_trigger_exit(t,o)\n puts \"engine-exit #{t} #{o}\"\nend\ndef on_joint_break(h)\n puts \"joint-break #{h} #{physics.joint_broken?(h)}\"\nend\n";}
 {std::ofstream file(root/"Scripts/Cube.rb");file<<"def start\n physics.body(entity.id,type: :dynamic,layer: 2,lock_rotation: [true,true,true])\nend\ndef on_collision(other, contact)\n puts \"hit #{other} #{contact.impulse > 0} #{contact.normal[1] > 0.9}\" unless @hit\n @hit=true\nend\ndef on_trigger_enter(trigger)\n puts \"cube-enter #{trigger}\"\nend\n";}
 // Pre-fractured pieces for physics.breakable: a group of two dynamic cubes.
 {std::filesystem::create_directories(root/"Assets");ProjectDocument source;source.Empty();source.root=root;source.file=root/"Pieces.e999project";source.Add(0);auto group=source.session.selected;source.Add(0);auto left=source.session.selected;source.Add(0);auto right=source.session.selected;
  for(auto& node:source.session.objects){node.scale={.5f,.5f,.5f};if(node.id==group){node.position={0,0,0};node.scale={1,1,1};}if(node.id==left){node.position={-.3f,0,0};node.body=BodyType::Dynamic;}if(node.id==right){node.position={.3f,0,0};node.body=BodyType::Dynamic;}}
  source.SetParent(left,group);source.SetParent(right,group);std::ofstream file(root/"Assets/Pieces.e999prefab",std::ios::binary);file<<source.PrefabData(group);}
 {std::ofstream file(root/"Scripts/Engine.rb",std::ios::app);file<<"def on_break(id,pieces)\n puts \"broke #{id}\"\nend\n";}
 {std::ofstream file(root/"Scripts/Cube.rb",std::ios::app);file<<"physics.breakable(entity.id,prefab: 'Assets/Pieces.e999prefab',impulse: 0.5) if entity\n";}
 RubyRunner ruby;std::string log;ruby.Start(root,loaded.session);auto begin=GetTickCount64();while(!ruby.Ready()&&GetTickCount64()-begin<5000){Require(ruby.Tick(loaded.session,0,log),"Ruby physics feature initialization failed.");Sleep(1);}Require(ruby.Ready(),"Ruby physics feature start timed out.");
 loaded.session.playing=true;PhysicsWorld world;world.SetBackend(backend);for(int i=0;i<360;++i){world.Step(loaded.session,1.0/120);Require(ruby.Tick(loaded.session,1.0/120,log),("Ruby physics feature bridge failed: "+log).c_str());Sleep(1);}ruby.Stop();
 std::error_code ignored;std::filesystem::remove_all(root,ignored);
 for(const char* expected:{"engine-enter 3 2","engine-exit 3 2","cube-enter 3","hit 1 true true","overlap [1]","joint-break 1 true","broke 2"})if(log.find(expected)==std::string::npos){std::cerr<<log<<'\n';throw std::runtime_error(std::string("Ruby physics feature missing: ")+expected);}
 {auto& toon=loaded.session.skeletal[1].materials["*"];Require(toon.type==4&&std::abs(toon.outline-.003f)<1e-6f&&toon.face&&std::abs(toon.scatter-.55f)<1e-6f,"Ruby toon material (type, outline, face, shade default) was not bridged.");auto& shirt=loaded.session.skeletal[1].materials["Shirt"];Require(shirt.type==0&&std::abs(shirt.wet-.5f)<1e-6f&&shirt.detail==1&&std::abs(shirt.detailScale-250)<1e-3f&&std::abs(shirt.detailStrength-.4f)<1e-6f,"Ruby wet / detail material options were not bridged.");auto& sheer=loaded.session.skeletal[1].materials["Legs"];Require(sheer.type==5&&std::abs(sheer.scatter-(1-std::exp(-1.6f)))<1e-4f&&std::abs(sheer.skin[0]-.9f)<1e-6f&&std::abs(sheer.skin[2]-.6f)<1e-6f,"Ruby sheer material (denier, skin) was not bridged.");}Require(loaded.session.bodyOptions[1].layer==1&&loaded.session.bodyOptions[3].trigger&&loaded.session.bodyOptions[2].lockRotation[0],"Ruby body options were not applied.");
 std::cout<<"Ruby trigger / contact / overlap / body options passed.\n";
}
static void CpuFallback(){
 Features(PhysicsWorld::Backend::CpuOnly);RubyFeatures(PhysicsWorld::Backend::CpuOnly);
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
 Features(PhysicsWorld::Backend::GpuOnly);RubyFeatures(PhysicsWorld::Backend::GpuOnly);
 auto unavailable=Scene();PhysicsWorld forbidden;forbidden.SetBackend(PhysicsWorld::Backend::GpuOnly);forbidden.SetAdapterLuid(0xffffffffffffffffull);bool rejected=false;try{forbidden.Step(unavailable,1.0/120);}catch(...){rejected=true;}Require(rejected&&!forbidden.UsesGpu()&&forbidden.StepCount()==0,"Explicit GPU-only mode fell back to CPU.");world.Reset();Require(!world.UsesGpu(),"GPU scene survived reset.");Require(world.ActorCount()==0,"PhysX reset failed.");std::cout<<"PhysX GPU dynamics/broadphase/gravity/contact/impulse/fixed timestep/preview/project/Ruby/GPU-only policy passed.\n";return 0;
 }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
