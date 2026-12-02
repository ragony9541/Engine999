// Engine999 native game module API (C++ side of a project; Ruby stays for light game logic).
//
// A project may contain Native/*.cpp. When the game runs (editor Run or Engine.exe), the engine compiles them with the
// installed Visual Studio C++ tools into Native/bin/Game.dll (only when a source is newer than the DLL) and loads it next
// to the Ruby scripts. The module runs inside the engine process every frame, after the Ruby tick, so it can take over
// heavy or engine-level work: object transforms, visibility, graphics / engine settings (the same keys as Engine.rb,
// e.g. LOD error, culling, render resolution), and messages with Ruby (native.send / on_native).
//
// The interface is plain C (function tables, no C++ types cross the boundary), so a module keeps working when the engine
// is updated with the same E999_GAME_API_VERSION.
#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

#define E999_GAME_API_VERSION 1u

// Engine services for the module. `context` is passed back to every function.
typedef struct E999Api {
 uint32_t version;  // E999_GAME_API_VERSION of the engine
 uint32_t size;     // sizeof(E999Api) of the engine (newer engines only append functions)
 void* context;
 // Text to the game log (editor Output / Engine.exe console). UTF-8.
 void (*log)(void* context, const char* text);
 // Seconds of game time since Run started.
 double (*time)(void* context);
 // Scene objects (the same ids as Ruby's entity.id / find(name).id).
 uint32_t (*object_count)(void* context);
 uint64_t (*object_id)(void* context, uint32_t index);
 uint64_t (*find)(void* context, const char* name); // first object with this name, 0 when none
 const char* (*object_name)(void* context, uint64_t id); // valid until the next call; "" when unknown
 // Transform relative to the parent, like Ruby's entity.position / rotation / scale. Return 0 when the id is unknown.
 int (*get_position)(void* context, uint64_t id, float out[3]);
 int (*set_position)(void* context, uint64_t id, const float value[3]);
 int (*get_rotation)(void* context, uint64_t id, float out[3]);
 int (*set_rotation)(void* context, uint64_t id, const float value[3]);
 int (*get_scale)(void* context, uint64_t id, float out[3]);
 int (*set_scale)(void* context, uint64_t id, const float value[3]);
 // Shown / hidden (the Inspector's Enabled flag).
 int (*get_enabled)(void* context, uint64_t id);
 int (*set_enabled)(void* context, uint64_t id, int enabled);
 // Graphics and engine settings with the wire keys of Engine.rb (graphics.rt.lens -> "rt_lens", graphics.lod -> "lod",
 // graphics.rt.mega_geometry_error -> "rt_mega_geometry_error", graphics.resolution -> "width" / "height" ...) and
 // the value as text ("true", "0.5", "vintage"). Returns 0 and sets last_error when the key or value is invalid.
 int (*set_graphics)(void* context, const char* key, const char* value);
 // Keyboard state by Windows virtual-key code (VK_SPACE = 0x20, 'W' = 0x57): held now / pressed since the last frame.
 int (*key_down)(void* context, int virtual_key);
 // Message to Ruby: Engine.rb / object scripts receive on_native(event, payload) on their next tick.
 void (*send)(void* context, const char* event, const char* payload);
 // Last error text of a failed call ("" when none).
 const char* (*last_error)(void* context);
} E999Api;

// The module's entry points. Any of them may be null.
typedef struct E999GameModule {
 uint32_t version; // E999_GAME_API_VERSION the module was built with
 uint32_t size;    // sizeof(E999GameModule)
 void (*start)(const E999Api* api);
 void (*update)(const E999Api* api, double dt);
 void (*stop)(const E999Api* api);
 // Ruby's native.send(event, payload).
 void (*message)(const E999Api* api, const char* event, const char* payload);
} E999GameModule;

// Exported by Game.dll. Return null to refuse an engine API version you do not support.
typedef const E999GameModule* (*E999GetGameModuleFunction)(uint32_t engine_api_version);
#define E999_GAME_MODULE_EXPORT extern "C" __declspec(dllexport)

#ifdef __cplusplus
}
#endif
