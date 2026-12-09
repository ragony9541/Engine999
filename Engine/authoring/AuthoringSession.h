#pragma once
#include <array>
#include "Engine/assets/Skeleton.h"
#include "Engine/world/Particles.h"
#include "Engine/world/Fluids.h"
#include "Engine/world/SurfaceEffects.h"
#include <vector>
#include <string>
#include <cstdint>
#include <filesystem>
#include <map>
#include <set>
namespace e999 {
enum class BodyType : unsigned { None, Static, Dynamic, Kinematic };
struct PhysicsCommand {enum class Kind { Force, Impulse, Velocity, Teleport, Gravity, Move, Jump };Kind kind;std::uint64_t id=0;std::array<float,3> value{};};
// Query shape: 0 sphere (radius; a ray when 0), 1 box (half extents), 2 capsule (radius, half height along its Y); rotation = Euler radians.
struct QueryShape {std::uint32_t shape=0;std::array<float,3> half{.5f,.5f,.5f},rotation{};};
struct PhysicsQuery {std::uint64_t token=0,ignore=0;std::array<float,3> origin{},direction{};float distance=1,radius=0;std::uint32_t layers=~0u;QueryShape shape;};
struct PhysicsHit {std::uint64_t token=0,id=0;float distance=0;std::array<float,3> position{},normal{};};
struct ColliderSettings {bool capsule=false,mesh=false;float radius=.35f,height=1.8f,step=.3f,slope=50;};
// Contact begin (CONTACT) with the first contact point, its normal (from first towards second) and the summed impulse (N s).
struct PhysicsCollision {std::uint64_t first=0,second=0;std::array<float,3> point{},normal{};float impulse=0;};
// Per-body options set by scripts (physics.body extras / layer / trigger): rebuilt with the actor when they change.
// shape 0 automatic (cube/model box, sphere), 1 convex hull of the model. Layers 0..31.
struct BodyOptions {
 unsigned layer=0,shape=0;bool trigger=false,ccd=true,sleep=true;float linearDamping=0,angularDamping=.05f;std::array<bool,3> lockPosition{},lockRotation{};
 bool operator==(const BodyOptions& o)const{return layer==o.layer&&shape==o.shape&&trigger==o.trigger&&ccd==o.ccd&&sleep==o.sleep&&linearDamping==o.linearDamping&&angularDamping==o.angularDamping&&lockPosition==o.lockPosition&&lockRotation==o.lockRotation;}
 bool operator!=(const BodyOptions& o)const{return !(*this==o);}
};
// Contact end / trigger enter / trigger exit (first = the trigger for trigger events).
// JointBreak: first = the joint handle.
struct PhysicsEvent {enum class Kind {ContactEnd,TriggerEnter,TriggerExit,JointBreak};Kind kind=Kind::ContactEnd;std::uint64_t first=0,second=0;};
struct PhysicsOverlap {std::uint64_t token=0,ignore=0;std::array<float,3> center{};float radius=1;std::uint32_t layers=~0u;QueryShape shape;};
struct PhysicsOverlapResult {std::uint64_t token=0;std::vector<std::uint64_t> ids;};
// Cloth (P5) on one part of a model node (cloth.attach). Particles in the top `pin` fraction of the part's height follow
// the node with pinStrength; the rest are tethered to their rest pose with strength (0 = free cloth, 0.05 = a stocking that
// pulls away and snaps back). Bodies with capsule / sphere colliders and the ground push the cloth out.
struct ClothRequest {
 unsigned part=0;float pin=.05f,pinStrength=1,strength=0,maxStretch=1.2f,stretchCompliance=1e-6f,bendCompliance=1e-3f,damping=.02f,thickness=.01f,friction=.3f;bool ground=true;float selfDistance=0,surfaceDepth=-1; // surfaceDepth < 0 = auto (3 mm on skinned models)
 // Soft body: particles skinned to softBones (or their children) jiggle on a tether of strength softStiffness x weight, the rest
 // follow the skin; pressure > 0 holds a closed mesh at pressure x its rest volume (volumeCompliance 0 = stiff).
 std::vector<std::string> softBones;float softStiffness=.3f,pressure=0,volumeCompliance=0;
 // pinUv > 0: particles with UV v <= pinUv are pinned (strand roots of hair / rope models); < 0: v >= 1 + pinUv.
 // Anchors: particles within radius of a world point (at attach time) follow node `to` (0 = stay at that point).
 struct Anchor {std::array<float,3> at{};float radius=.03f;std::uint64_t to=0;bool operator==(const Anchor& o)const{return at==o.at&&radius==o.radius&&to==o.to;}};
 float pinUv=0;std::vector<Anchor> anchors;
 // tear > 0: an edge stretched beyond tear x rest length rips (CPU); collideCloth: other cloths' particles push this one out.
 float tear=0;bool collideCloth=true;
 bool gpu=true; // cloths of 8192+ particles solve on the GPU when available (boxes / spheres / capsules collide there; convex hulls and meshes need gpu = false)
 // Skinned models: capsules around named bones (bone to its first child, radius in metres) that push the cloth out.
 std::vector<std::pair<std::string,float>> bones;
 bool operator==(const ClothRequest& o)const{return part==o.part&&pin==o.pin&&pinStrength==o.pinStrength&&strength==o.strength&&maxStretch==o.maxStretch&&stretchCompliance==o.stretchCompliance&&bendCompliance==o.bendCompliance&&damping==o.damping&&thickness==o.thickness&&friction==o.friction&&ground==o.ground&&bones==o.bones&&selfDistance==o.selfDistance&&surfaceDepth==o.surfaceDepth&&gpu==o.gpu&&softBones==o.softBones&&softStiffness==o.softStiffness&&pressure==o.pressure&&volumeCompliance==o.volumeCompliance&&pinUv==o.pinUv&&anchors==o.anchors&&tear==o.tear&&collideCloth==o.collideCloth;}
 bool operator!=(const ClothRequest& o)const{return !(*this==o);}
};
// Joints (P2) between two bodies (second = 0: the world). anchor and axis are in world space at creation.
// type: 0 fixed, 1 hinge (rotates about axis; limits low..high radians), 2 slider (moves along axis; low..high metres),
// 3 ball (cone limit high radians), 4 rope / distance (low..high metres apart), 5 spring (distance spring towards low).
// motorSpeed (rad/s or m/s) with motorForce > 0 drives hinges and sliders. Break force / torque 0 = unbreakable.
struct JointRequest {
 unsigned type=0;std::uint64_t first=0,second=0;std::array<float,3> anchor{},axis{0,1,0};float low=0,high=0;bool limited=false;float motorSpeed=0,motorForce=0,stiffness=0,damping=0,breakForce=0,breakTorque=0;bool collide=false;
 bool operator==(const JointRequest& o)const{return type==o.type&&first==o.first&&second==o.second&&anchor==o.anchor&&axis==o.axis&&low==o.low&&high==o.high&&limited==o.limited&&motorSpeed==o.motorSpeed&&motorForce==o.motorForce&&stiffness==o.stiffness&&damping==o.damping&&breakForce==o.breakForce&&breakTorque==o.breakTorque&&collide==o.collide;}
 bool operator!=(const JointRequest& o)const{return !(*this==o);}
};
// Environment (P7): radial explosions (impulse falls off linearly to 0 at radius, plus an upward share), a water plane
// that floats bodies by their submerged bounding volume and slows them, and wind that pushes cloth.
struct PhysicsExplosion {std::array<float,3> center{};float radius=5,impulse=50,up=.3f;};
// visible: draw the surface (both renderers: refraction / reflection, waves strength 0..2, clarity = metres seen into it) over
// area x0 z0 x1 z1 (bodies float only inside it); splash: fast entries throw spray into the "water_splash" particle system.
struct WaterSettings {bool enabled=false;float height=0,density=1000,drag=1;bool visible=false,splash=true;std::array<float,4> area{-1000,-1000,1000,1000};std::array<float,3> color{.1f,.42f,.45f};float clarity=4,waves=.5f;
 bool operator==(const WaterSettings& o)const{return enabled==o.enabled&&height==o.height&&density==o.density&&drag==o.drag&&visible==o.visible&&splash==o.splash&&area==o.area&&color==o.color&&clarity==o.clarity&&waves==o.waves;}};
// Vehicles (P8): a raycast vehicle on a dynamic body. Wheels are mount points in the body's local space (forward = +Z,
// wheels with z > 0 steer); each casts down suspension + radius. drive 0 rear, 1 front, 2 all wheels.
struct VehicleRequest {
 std::vector<std::array<float,3>> wheels;float radius=.35f,suspension=.3f,stiffness=30000,damping=3000,engine=4000,brake=8000,steer=.6f,grip=1.2f;unsigned drive=2;
 // type 0 car, 1 tank (skid steering: steer drives the left / right wheels apart, no steering angle), 2 motorcycle (balance
 // assist that leans into turns by lean 0..1). torque > 0 (N m at the crank) switches engine force to an engine + automatic
 // gearbox: torque curve peaking at 60% of maxRpm, gears (ratios; empty = 3.5 2.1 1.4 1 .8) x finalDrive, reverse below 1 m/s.
 // antiRoll (N/m) couples the suspension of wheels on one axle (same z, opposite sides).
 unsigned type=0;std::vector<float> gears;float torque=0,finalDrive=3.6f,maxRpm=6500,idleRpm=900,antiRoll=0,lean=.5f;
 bool operator==(const VehicleRequest& o)const{return wheels==o.wheels&&radius==o.radius&&suspension==o.suspension&&stiffness==o.stiffness&&damping==o.damping&&engine==o.engine&&brake==o.brake&&steer==o.steer&&grip==o.grip&&drive==o.drive&&type==o.type&&gears==o.gears&&torque==o.torque&&finalDrive==o.finalDrive&&maxRpm==o.maxRpm&&idleRpm==o.idleRpm&&antiRoll==o.antiRoll&&lean==o.lean;}
};
struct VehicleInput {float throttle=0,steer=0,brake=0;};
struct VehicleTelemetry {float rpm=0,speed=0;int gear=0;unsigned grounded=0;}; // speed m/s along the body forward; gear -1 reverse
// Grab (kind 0: the particle nearest point within radius), drag (1: move the grab to point), release (2).
// kind 0 grab the particle nearest point, 1 drag to point, 2 release, 3 grab the particle nearest the ray point + t direction,
// 4 drag along that ray at the grabbed depth (mouse grabs: the engine fills the cursor ray).
struct ClothGrab {unsigned kind=0;std::uint64_t id=0;std::array<float,3> point{};float radius=.2f;std::array<float,3> direction{0,0,1};};
// Navigation (B-3): scripts bake a navmesh from the static colliders and ask for paths.
struct NavBuild {std::uint64_t token=0;float radius=.4f,height=1.8f,climb=.4f,slope=45,cell=.2f;};
struct NavBuildResult {std::uint64_t token=0;bool ok=false;unsigned polygons=0,triangles=0;std::string error;};
struct NavQuery {std::uint64_t token=0;std::array<float,3> from{},to{};};
struct NavPathResult {std::uint64_t token=0;int status=0;std::vector<std::array<float,3>> points;}; // status 0 none, 1 complete, 2 partial
struct AuthoringObject {
 std::uint64_t id=0,parent=0;
 std::string name="Object",script;
 unsigned primitive=0; // cube=0, sphere=1, model=2, group=3, point light=4, spot light=5, camera=6, decal=7, audio source=8, sprite=9, tilemap=10
 std::string model,albedo,normal,roughnessMap,metallicMap,prefab;std::uint64_t prefabNode=0;
 // C-9: height map (Raster parallax occlusion mapping) and relief depth in UV units 0..0.2.
 std::string heightMap;float heightScale=.04f;
 // B-5: material graph (.e999matgraph) baked into the texture slots; explicit maps above override it.
 std::string materialGraph;
 bool overrideMaterial=false;
 std::array<float,3> position{0,1,0},rotation{0,0,0},scale{1,1,1};
 std::array<float,3> color{.3f,.65f,.9f};
 float roughness=.35f,metallic=0;
 // Material extras (project format 10), applied with the colour / roughness / metallic above: primitives
 // always, models when overrideMaterial is set. Emissive is linear HDR radiance (0..1000).
 std::array<float,3> emissive{0,0,0};float normalStrength=1,alphaCutoff=.5f;bool alphaMask=false,alphaBlend=false,doubleSided=false;std::array<float,2> uvScale{1,1};
 // Audio source (primitive 8, project format 11): clip under Assets, volume 0..4, bus 0 sfx / 1 music / 2 voice / 3 ui.
 // Run plays autoplay sources; spatial ones sit at the node and follow it.
 std::string audio;float audioVolume=1;bool audioLoop=true,audioSpatial=true,audioAutoplay=true;unsigned audioBus=0;
 // Collision layer 0..31 and trigger flag (project format 12, Inspector): the defaults a script's physics.body options replace.
 unsigned physicsLayer=0;bool trigger=false;
 // Inspector script values (project format 13): "name=value" lines for the script's param :name, default declarations;
 // only values changed in the Inspector are stored. Run passes them to the script (Worker.rb StudioBehaviour#param).
 std::string scriptParams;
 // 2D (project format 14): sprite (primitive 9) and tilemap (primitive 10) nodes, drawn by the 2D pipeline in a 2D scene
 // (AuthoringSession::scene2D). A sprite is a scale.x by scale.y quad around pivot (0..1 of the quad), image `albedo`
 // cut into spriteColumns x spriteRows frames (row-major from the top left) showing spriteFrame, or with animFps > 0
 // animCount frames from animFirst (animLoop, else it holds the last one). Tint = color with spriteAlpha; pixelArt =
 // nearest-texel sampling. Higher sortLayer (-1000..1000), then higher sortOrder, draws on top; the Z rotation turns it.
 // Tilemap nodes draw the .e999tilemap `tilemap`, each tile scale.x by scale.y. Cameras in a 2D scene are orthographic:
 // orthoSize = half the view height in world units.
 std::string tilemap;std::array<float,2> pivot{.5f,.5f};float spriteAlpha=1,animFps=0,orthoSize=5;
 unsigned spriteColumns=1,spriteRows=1,spriteFrame=0,animFirst=0,animCount=0;int sortLayer=0,sortOrder=0;bool flipX=false,flipY=false,pixelArt=true,animLoop=true;
 // Format 15: parallax = how far the node moves with the 2D camera (1 = normal, 0 = fixed on screen, 0.5 = far
 // background; 0..4 per axis). slice = 9-slice borders of a sprite in image pixels (left, right, top, bottom; all 0 = off):
 // the corners keep their size (sliceUnits image pixels per world unit), the edges and centre stretch to the quad.
 std::array<float,2> parallax{1,1};std::array<float,4> slice{};float sliceUnits=16;
 bool Extras2D15()const{const AuthoringObject d;return parallax!=d.parallax||slice!=d.slice||sliceUnits!=d.sliceUnits;}
 // Format 16: lit2D = lit by 2D lights (off for sky, UI-like or glowing sprites); shadow2D = casts 2D shadows (a sprite by
 // its image alpha, a tilemap by its solid and one-way tiles). A sprite's `normal` image is its normal map (+Y up).
 bool lit2D=true,shadow2D=false;
 bool Extras2D16()const{return !lit2D||shadow2D;}
 bool Sliced()const{return slice[0]>0||slice[1]>0||slice[2]>0||slice[3]>0;}
 bool Extras2D()const{const AuthoringObject d;return Extras2D15()||Extras2D16()||!tilemap.empty()||pivot!=d.pivot||spriteAlpha!=d.spriteAlpha||animFps!=d.animFps||orthoSize!=d.orthoSize||spriteColumns!=d.spriteColumns||spriteRows!=d.spriteRows||spriteFrame!=d.spriteFrame||animFirst!=d.animFirst||animCount!=d.animCount||sortLayer!=d.sortLayer||sortOrder!=d.sortOrder||flipX!=d.flipX||flipY!=d.flipY||pixelArt!=d.pixelArt||animLoop!=d.animLoop;}
 bool MaterialExtras()const{const AuthoringObject d;return emissive!=d.emissive||normalStrength!=d.normalStrength||alphaCutoff!=d.alphaCutoff||alphaMask!=d.alphaMask||alphaBlend!=d.alphaBlend||doubleSided!=d.doubleSided||uvScale!=d.uvScale;}
 bool enabled=true,castsShadow=true,primaryCamera=false;float lightIntensity=35,lightRange=25,innerAngle=18,outerAngle=28,cameraFov=45;
 BodyType body=BodyType::None;float mass=1,friction=.5f,restitution=.1f;
 bool operator==(const AuthoringObject& o)const{return id==o.id&&parent==o.parent&&name==o.name&&script==o.script&&primitive==o.primitive&&model==o.model&&albedo==o.albedo&&normal==o.normal&&roughnessMap==o.roughnessMap&&metallicMap==o.metallicMap&&overrideMaterial==o.overrideMaterial&&position==o.position&&rotation==o.rotation&&scale==o.scale&&color==o.color&&roughness==o.roughness&&metallic==o.metallic&&body==o.body&&mass==o.mass&&friction==o.friction&&restitution==o.restitution&&enabled==o.enabled&&castsShadow==o.castsShadow&&primaryCamera==o.primaryCamera&&lightIntensity==o.lightIntensity&&lightRange==o.lightRange&&innerAngle==o.innerAngle&&outerAngle==o.outerAngle&&cameraFov==o.cameraFov&&prefab==o.prefab&&prefabNode==o.prefabNode&&heightMap==o.heightMap&&heightScale==o.heightScale&&materialGraph==o.materialGraph&&emissive==o.emissive&&normalStrength==o.normalStrength&&alphaCutoff==o.alphaCutoff&&alphaMask==o.alphaMask&&alphaBlend==o.alphaBlend&&doubleSided==o.doubleSided&&uvScale==o.uvScale&&audio==o.audio&&audioVolume==o.audioVolume&&audioLoop==o.audioLoop&&audioSpatial==o.audioSpatial&&audioAutoplay==o.audioAutoplay&&audioBus==o.audioBus&&physicsLayer==o.physicsLayer&&trigger==o.trigger&&scriptParams==o.scriptParams&&tilemap==o.tilemap&&pivot==o.pivot&&spriteAlpha==o.spriteAlpha&&animFps==o.animFps&&orthoSize==o.orthoSize&&spriteColumns==o.spriteColumns&&spriteRows==o.spriteRows&&spriteFrame==o.spriteFrame&&animFirst==o.animFirst&&animCount==o.animCount&&sortLayer==o.sortLayer&&sortOrder==o.sortOrder&&flipX==o.flipX&&flipY==o.flipY&&pixelArt==o.pixelArt&&animLoop==o.animLoop&&parallax==o.parallax&&slice==o.slice&&sliceUnits==o.sliceUnits&&lit2D==o.lit2D&&shadow2D==o.shadow2D;}
};
struct AuthoringSession {
 std::filesystem::path assetRoot;std::string sceneName;
 std::vector<AuthoringObject> objects;
 std::map<std::uint64_t,SkeletalRequest> skeletal;
 std::map<std::uint64_t,ColliderSettings> colliders;std::map<std::uint64_t,bool> grounded;
 std::vector<PhysicsQuery> queries;std::vector<PhysicsHit> queryResults;
 std::vector<NavBuild> navBuilds;std::vector<NavBuildResult> navBuildResults;std::vector<NavQuery> navQueries;std::vector<NavPathResult> navResults;std::vector<PhysicsCommand> physicsCommands;std::vector<PhysicsCollision> collisions;
 std::map<std::uint64_t,JointRequest> joints;std::set<std::uint64_t> brokenJoints;
 std::vector<PhysicsExplosion> explosions;WaterSettings water;std::array<float,3> wind{};
 std::map<std::uint64_t,VehicleRequest> vehicles;std::map<std::uint64_t,VehicleInput> vehicleInputs;std::map<std::uint64_t,unsigned> vehicleGrounded;std::map<std::uint64_t,VehicleTelemetry> vehicleTelemetry;
 // Spawned prefab root -> body it replaces (breakables): the next physics sync gives the new dynamic bodies that body's motion.
 std::map<std::uint64_t,std::uint64_t> inheritMotion;
 std::map<std::uint64_t,ClothRequest> clothRequests;std::vector<ClothGrab> clothGrabs;std::map<std::uint64_t,std::map<unsigned,std::shared_ptr<ClothDeformation>>> cloths;
 std::map<std::uint64_t,BodyOptions> bodyOptions;std::vector<PhysicsEvent> physicsEvents;std::vector<PhysicsOverlap> overlaps;std::vector<PhysicsOverlapResult> overlapResults;
 // layerMasks[a] bit b: layers a and b collide (kept symmetric). timeScale 0..4 scales physics time (slow motion).
 std::array<std::uint32_t,32> layerMasks=[]{std::array<std::uint32_t,32> all{};all.fill(~0u);return all;}();float physicsTimeScale=1;
 std::vector<std::pair<std::uint64_t,std::uint64_t>> spawnReplies;
 // Particles: scripts declare systems and emit/clear; physics publishes clouds for rendering.
 std::map<std::string,ParticleSystemSettings> particleSystems;std::vector<ParticleEmit> particleEmits;std::vector<std::string> particleClears;
 std::map<std::string,std::shared_ptr<ParticleCloud>> particles;
 // Stains and the water surface for the renderers (physics updates it in place); stainClear wipes the stains.
 std::shared_ptr<SurfaceEffects> effects=std::make_shared<SurfaceEffects>();bool stainClear=false;
 // Short-lived point lights from scripts (fx.play explosions, muzzle flashes; FLASH command): start / duration on the effects
 // clock, intensity falls off as (1 - age / duration)^2. At most 64; expired ones are dropped when a new one arrives.
 struct FlashLight{std::array<float,3> position{},color{1,1,1};float intensity=0,range=1,start=0,duration=0;};std::vector<FlashLight> flashes;
 // Fluids (NVIDIA Flow): emitters by name from fluid.emitter; fluid.clear sets fluidReset.
 std::map<std::string,FluidEmitterSettings> fluidEmitters;bool fluidReset=false;
 std::uint64_t structure=1,revision=1,selected=0;
 std::uint64_t assets=1,nextId=1;
 bool playing=false,gallery=false,defaultLights=true;
 // 2D scene (project format 14): the 2D pipeline draws sprite and tilemap nodes over the background colour (sRGB) with an
 // orthographic camera instead of the 3D renderer; physics keeps bodies in the XY plane.
 bool scene2D=false;std::array<float,3> background{.16f,.18f,.22f};
 // 2D lighting (format 16): with at least one enabled point / spot light in a 2D scene, lit sprites and tiles show
 // ambient2D (sRGB) plus the lights; without lights everything draws at full brightness as before.
 std::array<float,3> ambient2D{.4f,.4f,.45f};
 // Runtime 2D state (never saved): animation start times on the effects clock (sprite.play) and tile changes
 // (tilemap.set: node -> row * columns + column -> tile).
 std::map<std::uint64_t,float> spriteStarts;std::map<std::uint64_t,std::map<std::uint32_t,int>> tileEdits;std::uint64_t tileRevision=0;
 // Runtime-only optimisation hints from the native game module (never saved): hidden = not rendered (culled),
 // animationInterval = advance this character's skeleton every N frames with the accumulated time (1 = every frame).
 struct RuntimeHint{bool hidden=false;unsigned animationInterval=1;};std::map<std::uint64_t,RuntimeHint> runtimeHints;
 void Changed(bool topology=false){++revision;if(topology)++structure;}
};
}

