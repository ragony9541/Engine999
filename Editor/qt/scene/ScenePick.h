#pragma once
#include "Engine/authoring/ProjectDocument.h"
#include <array>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <vector>
namespace e999 {
// Surface under a ray: the object, world distance, world point and the world normal facing the ray.
struct SurfaceHit{std::uint64_t id=0;float distance=0;std::array<float,3> point{},normal{};};
struct WorldBox{std::array<float,3> lo{},hi{};};
// Editor ray picking against the authored scene (no physics needed): model triangles (bind pose, cached per file
// and write time), unit cubes and spheres. Groups, lights, cameras, decals and audio sources are not surfaces.
class ScenePicker {
public:
 explicit ScenePicker(ProjectDocument& project):m_Project(project){}
 // Nearest surface along origin + t * direction (direction need not be unit length; distance is in world metres).
 std::optional<SurfaceHit> Cast(const std::array<float,3>& origin,const std::array<float,3>& direction,float maxDistance=100000,const std::function<bool(std::uint64_t)>& skip={})const;
 // World box around an object and its descendants' surfaces; empty for a group with no meshes, a light or a camera.
 std::optional<WorldBox> Bounds(std::uint64_t id)const;
 // Viewport click: the object to select for a surface hit. The outermost group / prefab root is picked first;
 // once that root (or something inside it) is selected, the clicked object itself.
 std::uint64_t ClickTarget(std::uint64_t hit,std::uint64_t selected)const;
 // Moves each object straight down or up (world Y) so its lowest point rests on the surface below its middle
 // (other objects only; the y = 0 ground when nothing is below and it is above 0). Lower objects go first so
 // stacked selections land on each other. Returns the ids moved; does not Commit.
 std::vector<std::uint64_t> DropToGround(std::vector<std::uint64_t> ids);
 struct Mesh{std::vector<std::array<float,3>> positions;std::vector<std::uint32_t> indices;std::array<float,3> lo{},hi{};};
 std::shared_ptr<const Mesh> Model(const std::string& reference)const;
private:
 ProjectDocument& m_Project;
 mutable std::map<std::string,std::pair<std::filesystem::file_time_type,std::shared_ptr<const Mesh>>> m_Cache;
};
}
