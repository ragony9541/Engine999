// Character creator stage 1: anatomical skeleton from the .e999body values.
#include "Engine/assets/HumanBody.h"
#include <cmath>
#include <filesystem>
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
 } catch (const std::exception& error) { std::cerr << "FAIL: exception " << error.what() << '\n'; return 1; }
 if (failures) { std::cerr << failures << " failure(s)\n"; return 1; }
 std::cout << "HumanBodyTests passed\n"; return 0;
}
