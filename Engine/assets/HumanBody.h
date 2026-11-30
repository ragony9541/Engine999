#pragma once
#include "E999File.h"
#include <DirectXMath.h>
#include <filesystem>
#include <map>
#include <string>
#include <vector>
namespace e999 {
// Character creator base (stage 1: anatomical skeleton). A .e999body file holds the creator's values; the
// skeleton is rebuilt from them: real bone names (24 vertebrae, clavicle + scapula, radius/ulna twist,
// metacarpals, finger and toe phalanges), joint centres placed from published segment proportions and each
// joint's type and range of motion from clinical norms. Sources (cited per joint as `source`):
//  - segment lengths / landmark heights as fractions of stature H: Drillis & Contini (1966), tabulated in
//    D. A. Winter, Biomechanics and Motor Control of Human Movement (4th ed. 2009), fig. 4.1;
//  - joint ranges: AAOS, Joint Motion: Method of Measuring and Recording (1965) / Greene & Heckman (1994);
//  - per-level spinal ranges: White & Panjabi, Clinical Biomechanics of the Spine (2nd ed. 1990);
//  - shoulder: scapulohumeral rhythm about 2:1 after the first 30 degrees, Inman et al. (1944).
// The values are population averages to start from; ANSUR II percentile ranges replace the slider limits later.
// Axes: +Y up, +Z forward (the body faces +Z), +X is the body's right; bind pose is a T-pose, palms down.
enum class JointKind { Root, Fixed, Ball, Hinge, Saddle, Condyloid, Pivot, Plane };
const char* JointKindName(JointKind);
// One degree of freedom in degrees from the bind pose: positive / negative motion names and their limits.
struct JointMotion { std::string positive, negative; float maxPositive = 0, maxNegative = 0; };
struct BodyBone {
 std::string name, anatomy, region; int parent = -1; JointKind kind = JointKind::Fixed;
 std::vector<JointMotion> motions; std::string source, note;
 DirectX::XMFLOAT3 head{}, tail{}; // joint centre (bind, world, metres) and the segment's far end
 float radius0 = 0, radius1 = 0, depthScale = 1; // preview mannequin cross-section (metres) at head / tail; depth = radius x depthScale
};
// A creator value: editor category (tab), slider limits and the standard value.
struct BodyParameter { std::string key, label, category, unit, note; float minimum = 0, maximum = 1, standard = 0; };
const std::vector<BodyParameter>& BodyParameters();
const BodyParameter* FindBodyParameter(const std::string& key);
// Editor tabs in order (the last ones are placeholders until their stage lands).
const std::vector<std::string>& BodyCategories();
struct HumanBody {
 static constexpr unsigned Version = 1;
 std::string name = "Body"; std::map<std::string, float> values; // missing key = standard value
 float Value(const std::string& key) const;
 void Set(const std::string& key, float value); // throws outside the parameter's range
 void Validate() const;
 std::string Serialize() const; static HumanBody Parse(const std::string& text);
 void Save(const std::filesystem::path&) const; static HumanBody Load(const std::filesystem::path&);
};
struct BodySkeleton {
 std::vector<BodyBone> bones; float stature = 0; // parents always precede their children
 int Find(const std::string& name) const;
};
BodySkeleton BuildSkeleton(const HumanBody&);
// Skinned preview mannequin (one ellipsoid per segment, rigidly bound) with the skeleton as E999 bones.
ModelAsset BuildPreviewModel(const BodySkeleton&);
}
