// Engine999 native game module API: per-project engine optimisation in C++.
//
// Ruby writes the game. A native module is only for engine-level problems that Ruby cannot solve and that appear only in
// this game (for example: this map's characters are too many to animate every frame far away, or this level needs its
// own culling rule). It reads the frame (camera, objects, timings) and applies optimisation decisions: cull objects from
// rendering, slow down far characters' animation, change engine / graphics settings. It does not move objects or run
// game rules; game state stays in Ruby.
//
// A project may contain Native/*.cpp. When the game runs (editor Run or Engine.exe), the engine compiles them with the
// installed Visual Studio C++ tools into Native/bin/Game.dll (only when a source is newer than the DLL) and calls the
// module every frame after the Ruby tick. The interface is plain C (function tables), so a module keeps working while
// the engine keeps the same E999_GAME_API_VERSION.
#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

#define E999_GAME_API_VERSION 2u

// The last frame the engine rendered (read-only).
typedef struct E999FrameStats {
 float camera_position[3], camera_forward[3];
 double frame_milliseconds;   // CPU frame time
 double gpu_milliseconds;     // 0 unless graphics.gpu_profiling = true
 double gpu_passes[12];       // RT: acceleration update, emissive / caches, path tracing, GI, ReSTIR PT, denoise, upscale, post, ...
 uint32_t render_objects;     // render parts (a model is several parts)
 uint32_t skinned_objects;    // parts with a skeleton
 uint32_t hidden_objects;     // parts culled by set_hidden
} E999FrameStats;

// Engine services. `context` is passed back to every function.
typedef struct E999Api {
 uint32_t version;  // E999_GAME_API_VERSION of the engine
 uint32_t size;     // sizeof(E999Api) of the engine (newer engines only append functions)
 void* context;
 void (*log)(void* context, const char* text);           // game log (editor Output / Engine.exe console), UTF-8
 double (*time)(void* context);                          // seconds of game time since Run started
 void (*frame_stats)(void* context, E999FrameStats* out);
 // Scene objects (the same ids as Ruby's entity.id / find(name).id), read-only.
 uint32_t (*object_count)(void* context);
 uint64_t (*object_id)(void* context, uint32_t index);
 uint64_t (*find)(void* context, const char* name);      // first object with this name, 0 when none
 const char* (*object_name)(void* context, uint64_t id); // valid until the next call; "" when unknown
 int (*world_position)(void* context, uint64_t id, float out[3]); // 0 when the id is unknown
 int (*is_character)(void* context, uint64_t id);         // 1 when the object plays skeletal animation
 // Optimisation decisions (runtime only, never saved; game state is untouched):
 // hidden = not drawn, not ray traced, no shadow (Ruby still sees and moves the object).
 int (*set_hidden)(void* context, uint64_t id, int hidden);
 // Advance this character's animation every `frames` frames with the accumulated time (1 = every frame, up to 60).
 int (*set_animation_interval)(void* context, uint64_t id, uint32_t frames);
 // Graphics / engine settings with the wire keys of Engine.rb (graphics.lod -> "lod", graphics.rt.mega_geometry_error ->
 // "rt_mega_geometry_error", graphics.rt.bounces -> "rt_bounces", graphics.resolution -> "width" / "height" ...) and the
 // value as text ("true", "0.5", ...). Returns 0 and sets last_error when the key or value is invalid.
 int (*set_graphics)(void* context, const char* key, const char* value);
 const char* (*last_error)(void* context); // "" when none
} E999Api;

// The module's entry points (any may be null).
typedef struct E999GameModule {
 uint32_t version; // E999_GAME_API_VERSION the module was built with
 uint32_t size;    // sizeof(E999GameModule)
 void (*start)(const E999Api* api);
 void (*update)(const E999Api* api, double dt);
 void (*stop)(const E999Api* api);
} E999GameModule;

// Exported by Game.dll. Return null to refuse an engine API version you do not support.
typedef const E999GameModule* (*E999GetGameModuleFunction)(uint32_t engine_api_version);
#define E999_GAME_MODULE_EXPORT extern "C" __declspec(dllexport)

#ifdef __cplusplus
}
#endif
