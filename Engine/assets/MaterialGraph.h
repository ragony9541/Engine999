#pragma once
#include <array>
#include <cstdint>
#include <filesystem>
#include <map>
#include <string>
#include <vector>
namespace e999 {
// Material graph (B-5): a node graph saved as text (.e999matgraph) and baked on the CPU into the
// ordinary material texture slots, so Raster and RT shade the same maps. Every node outputs an
// RGBA float; inputs reference other nodes by id and unconnected inputs use their defaults.
//
//   E999MATGRAPH 1
//   size 512
//   node 1 uv 20 40 scale=4,4
//   node 2 bricks 200 40 uv=1 rows=8 columns=4 mortar=0.06
//   node 9 output 600 40 albedo=3 roughness=4
//
// The single output node maps inputs to slots: albedo, normal, roughness, metallic, emissive,
// occlusion, height (Material::TextureSlot order).
struct MaterialGraphNode {
 std::uint32_t id=0;std::string type;float x=0,y=0;
 std::map<std::string,std::string> values; // parameters (numbers, "a,b,c" vectors, quoted paths) and input ids
};
struct MaterialGraphParameter{const char* name;const char* defaults;}; // defaults: "1", "4,4", "" (string)
struct MaterialGraphInput{const char* name;float defaults[4];bool baseUv;}; // baseUv: unconnected = the pixel UV
struct MaterialGraphType{const char* name;std::vector<MaterialGraphInput> inputs;std::vector<MaterialGraphParameter> parameters;const char* help;};
class MaterialGraph {
public:
 static constexpr std::uint32_t Version=1,MaxNodes=256,MinSize=16,MaxSize=4096;
 static constexpr std::array<const char*,7> Slots{"albedo","normal","roughness","metallic","emissive","occlusion","height"};
 static const std::vector<MaterialGraphType>& Types();
 static const MaterialGraphType* Type(const std::string& name);
 static MaterialGraph Parse(const std::string& text);
 static MaterialGraph Load(const std::filesystem::path&);
 // A starter graph: tiled bricks with a noise-varied colour, roughness and height-derived normal.
 static MaterialGraph Starter();
 std::string Serialize()const;
 void Save(const std::filesystem::path&)const;
 // Throws on unknown types / parameters, bad numbers, dangling or cyclic links, more than one output node.
 void Validate()const;
 const MaterialGraphNode* Node(std::uint32_t id)const;
 MaterialGraphNode* Node(std::uint32_t id);
 const MaterialGraphNode* Output()const;
 std::uint32_t NextId()const;
 // Texture paths used by texture nodes (project-relative, under Assets/).
 std::vector<std::string> TexturePaths()const;
 bool operator==(const MaterialGraph& o)const;
 std::uint32_t size=512;std::vector<MaterialGraphNode> nodes;
};
// Baked RGBA8 maps (size x size) in Material::TextureSlot order; an empty map = output unconnected.
// Albedo and emissive are sRGB encoded; the others are linear (normal packed as n * 0.5 + 0.5).
struct MaterialGraphBake {
 std::uint32_t size=0;std::array<std::vector<std::uint8_t>,7> maps;
 bool Has(unsigned slot)const{return !maps[slot].empty();}
};
// root: project directory that texture-node paths are relative to. size 0 keeps the graph size.
MaterialGraphBake BakeMaterialGraph(const MaterialGraph&,const std::filesystem::path& root,std::uint32_t size=0);
// Linear RGBA value of one node at a UV (diagnostics, tests and editor previews).
std::array<float,4> EvaluateMaterialGraph(const MaterialGraph&,const std::filesystem::path& root,std::uint32_t node,float u,float v);
// size x size sRGB RGBA8 preview of one node (alpha forced to 255).
std::vector<std::uint8_t> PreviewMaterialGraph(const MaterialGraph&,const std::filesystem::path& root,std::uint32_t node,std::uint32_t size);
}
