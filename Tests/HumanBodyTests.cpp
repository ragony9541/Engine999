// Character creator stage 1: anatomical skeleton from the .e999body values.
#include "Engine/assets/HumanBody.h"
#include "Engine/assets/BodyMesh.h"
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <set>
#include <stdexcept>
#include <string>
using namespace e999;
namespace {
int failures = 0;
void Expect(bool ok, const std::string& what) { if (!ok) { ++failures; std::cerr << "FAIL: " << what << '\n'; } }
float Ratio(const BodySkeleton& s, const std::string& bone) { return s.bones.at(size_t(s.Find(bone))).head.y / s.stature; }
}
int main() {
 try {
  HumanBody body; const auto skeleton = BuildSkeleton(body);
  std::cout << "bones " << skeleton.bones.size() << ", stature " << skeleton.stature << " m\n";
  Expect(skeleton.bones.size() > 100 && skeleton.bones.size() <= 256, "bone count fits the 256-bone skeleton limit");
  Expect(std::abs(skeleton.stature - 1.70f) < 1e-4f, "standard stature is 1.70 m");
  std::set<std::string> names; int vertebrae = 0;
  for (size_t i = 0; i < skeleton.bones.size(); ++i) {
   const auto& bone = skeleton.bones[i];
   Expect(names.insert(bone.name).second, "unique bone name " + bone.name);
   Expect(bone.parent < int(i), "parent precedes child: " + bone.name);
   Expect((bone.parent < 0) == (bone.name == "pelvis"), "only the pelvis is the root: " + bone.name);
   Expect(!bone.anatomy.empty() && !bone.source.empty(), "anatomy name and source: " + bone.name);
   const bool helper = bone.kind == JointKind::Fixed || bone.kind == JointKind::Root;
   if (!helper && bone.name != "C1") Expect(!bone.motions.empty(), "range of motion for " + bone.name);
   for (auto& motion : bone.motions) Expect(motion.maxPositive >= 0 && motion.maxNegative >= 0 && motion.maxPositive <= 180 && motion.maxNegative <= 180, "motion limits 0..180 for " + bone.name);
   if (bone.region.find("spine") != std::string::npos) ++vertebrae;
   // Mirror: every _L bone has an _R twin at -x.
   if (bone.name.size() > 2 && bone.name.compare(bone.name.size() - 2, 2, "_L") == 0) {
    const int twin = skeleton.Find(bone.name.substr(0, bone.name.size() - 2) + "_R");
    Expect(twin >= 0, "right twin of " + bone.name);
    if (twin >= 0) { const auto& r = skeleton.bones[size_t(twin)].head; Expect(std::abs(r.x + bone.head.x) < 1e-5f && std::abs(r.y - bone.head.y) < 1e-5f && std::abs(r.z - bone.head.z) < 1e-5f, "mirror position " + bone.name); }
   }
  }
  Expect(vertebrae == 24, "24 vertebrae (7 cervical, 12 thoracic, 5 lumbar)");
  // Landmark heights against Winter fig. 4.1 (fractions of stature).
  Expect(std::abs(Ratio(skeleton, "tibia_R") - .285f) < .02f, "knee height ~0.285 H");
  Expect(std::abs(Ratio(skeleton, "talus_R") - .039f) < .01f, "ankle height ~0.039 H");
  Expect(std::abs(Ratio(skeleton, "femur_R") - .53f) < .03f, "hip joint height ~0.53 H");
  Expect(std::abs(Ratio(skeleton, "humerus_R") - .818f) < .03f, "shoulder height ~0.818 H");
  const auto& gh = skeleton.bones[size_t(skeleton.Find("humerus_R"))], &elbow = skeleton.bones[size_t(skeleton.Find("forearm_R"))], &wrist = skeleton.bones[size_t(skeleton.Find("hand_R"))];
  Expect(std::abs((elbow.head.x - gh.head.x) / skeleton.stature - .186f) < .01f, "upper arm ~0.186 H");
  Expect(std::abs((wrist.head.x - elbow.head.x) / skeleton.stature - .146f) < .01f, "forearm ~0.146 H");
  Expect(gh.head.x > 0, "the body's right is +X");
  // Values change the skeleton, out-of-range values are refused, files round-trip.
  HumanBody tall; tall.name = "Tall"; tall.Set("stature", 1.9f); tall.Set("legs", 1.08f);
  const auto tallSkeleton = BuildSkeleton(tall);
  Expect(std::abs(tallSkeleton.stature - 1.9f) < 1e-4f, "stature follows the value");
  Expect(Ratio(tallSkeleton, "tibia_R") > Ratio(skeleton, "tibia_R"), "longer legs raise the knee share");
  bool refused = false; try { tall.Set("stature", 3); } catch (const std::exception&) { refused = true; } Expect(refused, "out-of-range stature is refused");
  refused = false; try { tall.Set("wings", 1); } catch (const std::exception&) { refused = true; } Expect(refused, "unknown value is refused");
  const auto copy = HumanBody::Parse(tall.Serialize());
  Expect(copy.name == "Tall" && std::abs(copy.Value("stature") - 1.9f) < 1e-6f && std::abs(copy.Value("legs") - 1.08f) < 1e-6f, "e999body round trip");
  refused = false; try { HumanBody::Parse("E999BODY 1\nvalue stature 9\n"); } catch (const std::exception&) { refused = true; } Expect(refused, "parse refuses out-of-range values");
  // Every parameter belongs to an editor category.
  for (auto& parameter : BodyParameters()) { bool found = false; for (auto& c : BodyCategories()) found |= c == parameter.category; Expect(found, "category of " + parameter.key); }
  // Preview model: valid E999 that saves and loads with every bone.
  const auto model = BuildPreviewModel(tallSkeleton); E999File::Validate(model);
  const auto file = std::filesystem::temp_directory_path() / "HumanBodyTests.E999"; E999File::Save(file, model);
  const auto loaded = E999File::Load(file); std::filesystem::remove(file);
  Expect(loaded.bones.size() == tallSkeleton.bones.size() && !loaded.meshes.empty() && !loaded.meshes[0].vertices.empty(), "preview model round trip");
  float top = -1e9f; for (auto& v : model.meshes[0].vertices) top = std::max(top, v.position[1]);
  Expect(top > 1.85f && top < 1.97f, "preview mannequin reaches about the stature");
  // ---- Stage 2+: file v2, presets, generated body, parts, fitting, glTF. ----
  HumanBody dressed = IdealBody(); dressed.name = "Dressed"; dressed.SetColor("iris", {.1f, .3f, .5f});
  dressed.parts = {{"hair_bob", {.3f, .2f, .1f}}, {"top_tshirt", {.9f, .1f, .1f}}, {"bottom_pants", {.1f, .1f, .4f}}, {"shoes", {.1f, .1f, .1f}}};
  const auto dressedCopy = HumanBody::Parse(dressed.Serialize());
  Expect(dressedCopy.parts == dressed.parts && dressedCopy.Color("iris") == dressed.Color("iris") && dressedCopy.values == dressed.values, "e999body v2 round trip (colours, parts)");
  Expect(HumanBody::Parse("E999BODY 1\nname \"Old\"\nvalue stature 1.8\n").name == "Old", "version 1 files still load");
  refused = false; try { auto twoHair = dressed; twoHair.parts.push_back({"hair_long", {0, 0, 0}}); twoHair.Validate(); } catch (const std::exception&) { refused = true; } Expect(refused, "two parts in one slot are refused");
  refused = false; try { auto escape = dressed; escape.parts = {{"file:Assets/../../x.E999", {0, 0, 0}}}; escape.Validate(); } catch (const std::exception&) { refused = true; } Expect(refused, "part paths outside the project are refused");
  refused = false; try { HumanBody b; b.base = "C:/x.E999"; b.Validate(); } catch (const std::exception&) { refused = true; } Expect(refused, "absolute base paths are refused");
  for (auto& preset : BodyPresets()) { bool ok = true; try { preset.body.Validate(); BuildSkeleton(preset.body); } catch (const std::exception&) { ok = false; } Expect(ok, "preset " + preset.name + " is valid"); }
  Expect(IdealBody().Value("legs") > 1.02f, "the ideal preset has longer than average legs");
  const auto half = BlendBodies(BodyPresets()[0].body, BodyPresets()[1].body, .5f);
  Expect(std::abs(half.Value("sex") - (BodyPresets()[0].body.Value("sex") + BodyPresets()[1].body.Value("sex")) * .5f) < 1e-5f, "blend halves the values");
  const auto r1 = RandomizeBody(IdealBody(), 7, .5f), r2 = RandomizeBody(IdealBody(), 7, .5f), r3 = RandomizeBody(IdealBody(), 8, .5f);
  Expect(r1.values == r2.values && r1.values != r3.values, "randomize is deterministic per seed");
  { bool valid = true; try { r1.Validate(); } catch (const std::exception&) { valid = false; } Expect(valid, "randomized values stay in range"); }
  auto meshNamed = [](const ModelAsset& m, const std::string& name) -> const AssetMesh* { for (auto& o : m.objects) if (o.name == name) return &m.meshes[o.mesh]; return nullptr; };
  CharacterBuildOptions preview; preview.cell = .009f;
  HumanBody nude = IdealBody(); nude.parts.clear();
  const auto built = BuildCharacter(nude, preview); const auto* skin = meshNamed(built.model, "Body");
  std::cout << "generated body: " << built.triangles << " triangles, " << built.model.objects.size() << " objects\n";
  Expect(skin && built.triangles > 8000 && meshNamed(built.model, "Eyes") && meshNamed(built.model, "Irises") && meshNamed(built.model, "Lips"), "generated body with eyes and lips");
  if (skin) {
   float lo = 1e9f, hi = -1e9f; size_t left = 0, right = 0; bool weightsOk = true;
   for (auto& v : skin->vertices) {
    lo = std::min(lo, v.position[1]); hi = std::max(hi, v.position[1]); (v.position[0] < 0 ? left : right) += 1;
    float total = 0; for (int k = 0; k < 4; ++k) { total += v.weights[size_t(k)]; if (v.joints[size_t(k)] >= built.model.bones.size()) weightsOk = false; } if (std::abs(total - 1) > 1e-3f) weightsOk = false;
   }
   Expect(lo > -.015f && lo < .02f, "feet stand on the floor (lowest " + std::to_string(lo) + ")");
   Expect(std::abs(hi - built.skeleton.stature) < .03f, "top of the head at the stature (" + std::to_string(hi) + ")");
   Expect(std::abs(float(left) - float(right)) < .04f * float(left + right), "left / right halves match");
   Expect(weightsOk, "skin weights are normalised over valid bones");
   // a fingertip follows its own finger
   const auto& tip = built.skeleton.bones[size_t(built.skeleton.Find("middle_distal_R"))]; const int tipBone = built.skeleton.Find("middle_distal_R"); float bestDistance = 1e9f; const AssetVertex* nearest = nullptr;
   for (auto& v : skin->vertices) { const float dx = v.position[0] - tip.tail.x, dy = v.position[1] - tip.tail.y, dz = v.position[2] - tip.tail.z, d = dx * dx + dy * dy + dz * dz; if (d < bestDistance) { bestDistance = d; nearest = &v; } }
   float own = 0; if (nearest) for (int k = 0; k < 4; ++k) if (int(nearest->joints[size_t(k)]) == tipBone) own += nearest->weights[size_t(k)];
   Expect(own > .6f, "fingertip skinned to its distal phalanx (" + std::to_string(own) + ")");
  }
  // sliders change the surface: waist breadth at waist height
  auto waistWidth = [&](float value) { HumanBody b = nude; b.Set("waist", value); const auto r = BuildCharacter(b, preview); const auto* m = meshNamed(r.model, "Body"); const float y = r.skeleton.bones[size_t(r.skeleton.Find("L3"))].head.y; float w = 0;
   for (auto& v : m->vertices) if (std::abs(v.position[1] - y) < .01f) w = std::max(w, std::abs(v.position[0])); return w; };
  Expect(waistWidth(1.25f) > waistWidth(.85f) + .01f, "the waist slider widens the waist");
  // clothing hides the body underneath and adds garments
  const auto clothed = BuildCharacter(dressed, preview); const auto* clothedSkin = meshNamed(clothed.model, "Body");
  Expect(meshNamed(clothed.model, "T-shirt") && meshNamed(clothed.model, "Pants") && meshNamed(clothed.model, "Shoes") && meshNamed(clothed.model, "Hair"), "built-in parts are generated");
  Expect(clothedSkin && skin && clothedSkin->indices.size() < skin->indices.size() * 3 / 4, "the body under clothing is removed");
  for (auto& warning : clothed.warnings) std::cout << "warning: " << warning << '\n';
  // E999 and glTF round trip of the finished character
  const auto characterFile = std::filesystem::temp_directory_path() / "HumanBodyTests-character.E999"; E999File::Save(characterFile, clothed.model);
  Expect(E999File::Load(characterFile).objects.size() == clothed.model.objects.size(), "character saves as E999"); std::filesystem::remove(characterFile);
  const auto glb = std::filesystem::temp_directory_path() / "HumanBodyTests-character.glb"; SaveGlb(glb, clothed.model);
  { std::ifstream in(glb, std::ios::binary); std::uint32_t header[3]{}; in.read(reinterpret_cast<char*>(header), 12); Expect(header[0] == 0x46546C67 && header[1] == 2 && header[2] == std::filesystem::file_size(glb), "glTF binary header"); }
  std::filesystem::remove(glb);
  // fitting a model made on one body onto another skeleton follows the proportions
  HumanBody taller = nude; taller.Set("stature", 1.9f); const auto tallSkel = BuildSkeleton(taller); ModelAsset fitted = built.model; FitToSkeleton(fitted, tallSkel);
  float fittedTop = -1e9f; for (auto& v : fitted.meshes[fitted.objects[0].mesh].vertices) fittedTop = std::max(fittedTop, v.position[1]);
  float originalTop = -1e9f; for (auto& v : built.model.meshes[built.model.objects[0].mesh].vertices) originalTop = std::max(originalTop, v.position[1]);
  Expect(fittedTop > originalTop + .1f, "fitted model grows with the taller skeleton");
  ModelAsset stranger = built.model; stranger.bones[0].name = "not_a_bone"; refused = false; try { FitToSkeleton(stranger, tallSkel); } catch (const std::exception&) { refused = true; }
  Expect(refused, "fitting refuses unknown bones");
 } catch (const std::exception& error) { std::cerr << "FAIL: exception " << error.what() << '\n'; return 1; }
 if (failures) { std::cerr << failures << " failure(s)\n"; return 1; }
 std::cout << "HumanBodyTests passed\n"; return 0;
}
