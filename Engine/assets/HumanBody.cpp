#include "HumanBody.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <stdexcept>
namespace e999 {
namespace {
[[noreturn]] void Fail(const std::string& message) { throw std::runtime_error("Body: " + message); }
using DirectX::XMFLOAT3;
XMFLOAT3 Add(XMFLOAT3 a, XMFLOAT3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
XMFLOAT3 Scale(XMFLOAT3 a, float s) { return {a.x * s, a.y * s, a.z * s}; }
XMFLOAT3 Sub(XMFLOAT3 a, XMFLOAT3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
float Length(XMFLOAT3 a) { return std::sqrt(a.x * a.x + a.y * a.y + a.z * a.z); }
XMFLOAT3 Normalize(XMFLOAT3 a) { const float l = Length(a); return l > 1e-8f ? Scale(a, 1 / l) : XMFLOAT3{0, 1, 0}; }
constexpr const char* Winter = "Drillis & Contini 1966 (Winter 2009 fig. 4.1)";
constexpr const char* Aaos = "AAOS 1965 / Greene & Heckman 1994";
constexpr const char* Panjabi = "White & Panjabi 1990 (per level)";
}
const char* JointKindName(JointKind kind) {
 switch (kind) {
 case JointKind::Root: return "root"; case JointKind::Fixed: return "fixed"; case JointKind::Ball: return "ball";
 case JointKind::Hinge: return "hinge"; case JointKind::Saddle: return "saddle"; case JointKind::Condyloid: return "condyloid";
 case JointKind::Pivot: return "pivot"; case JointKind::Plane: return "plane";
 }
 return "?";
}
const std::vector<std::string>& BodyCategories() {
 static const std::vector<std::string> categories{"Skeleton", "Proportions", "Torso", "Arms", "Legs", "Hands & feet", "Face", "Materials", "Parts", "Presets"};
 return categories;
}
const std::vector<BodyParameter>& BodyParameters() {
 static const std::vector<BodyParameter> parameters{
  {"stature", "Stature", "Proportions", "m", "Standing height, floor to the top of the head.", 1.40f, 2.10f, 1.70f},
  {"head", "Head size", "Proportions", "x", "Head height and breadth (standard: chin to vertex 0.130 H).", .85f, 1.15f, 1},
  {"neck", "Neck length", "Proportions", "x", "Cervical spine length (standard 0.07 H).", .80f, 1.25f, 1},
  {"torso", "Torso length", "Proportions", "x", "Lumbar + thoracic spine and pelvis height (standard 0.235 H).", .90f, 1.12f, 1},
  {"arms", "Arm length", "Proportions", "x", "Upper arm + forearm (standard 0.186 H + 0.146 H).", .90f, 1.10f, 1},
  {"legs", "Leg length", "Proportions", "x", "Thigh + shank (standard 0.245 H + 0.246 H).", .90f, 1.10f, 1},
  {"shoulders", "Shoulder width", "Torso", "x", "Biacromial breadth (standard 0.23 H).", .85f, 1.18f, 1},
  {"hips", "Hip width", "Torso", "x", "Hip joint centre spacing and pelvis breadth (standard 0.10 H between joint centres).", .85f, 1.20f, 1},
  {"lordosis", "Lumbar lordosis", "Torso", "x", "Forward curve of the lower back (0 = straight).", 0, 2, 1},
  {"kyphosis", "Thoracic kyphosis", "Torso", "x", "Backward curve of the upper back (0 = straight).", 0, 2, 1},
  {"forearm", "Forearm : upper arm", "Arms", "x", "Forearm share of the arm (1 = 0.146 : 0.186).", .90f, 1.10f, 1},
  {"hand", "Hand size", "Arms", "x", "Hand length (standard 0.108 H) and breadth.", .85f, 1.15f, 1},
  {"shank", "Shank : thigh", "Legs", "x", "Shank share of the leg (1 = 0.246 : 0.245).", .90f, 1.10f, 1},
  {"foot", "Foot size", "Legs", "x", "Foot length (standard 0.152 H) and breadth.", .85f, 1.15f, 1},
  {"fingers", "Finger length", "Hands & feet", "x", "Phalanx lengths of the four fingers.", .90f, 1.10f, 1},
  {"thumb", "Thumb length", "Hands & feet", "x", "Thumb metacarpal and phalanges.", .90f, 1.10f, 1},
  {"toes", "Toe length", "Hands & feet", "x", "Toe phalanx lengths.", .85f, 1.15f, 1},
  // Soft tissue (stage 2): girths scale the generated body's cross-sections; sex / muscle / fat shape the whole figure.
  {"sex", "Body type", "Proportions", "", "0 = feminine (narrower shoulders, wider hips, bust) .. 1 = masculine (broader shoulders and jaw, brow ridge).", 0, 1, .5f},
  {"muscle", "Muscle", "Proportions", "", "Muscle definition: deltoids, chest, back, arms, thighs, calves.", 0, 1, .4f},
  {"fat", "Body fat", "Proportions", "", "Subcutaneous fat: waist, belly, hips, thighs, upper arms.", 0, 1, .3f},
  {"neckGirth", "Neck girth", "Torso", "x", "Neck circumference.", .85f, 1.25f, 1},
  {"chest", "Chest girth", "Torso", "x", "Rib cage breadth and depth.", .85f, 1.2f, 1},
  {"bust", "Bust", "Torso", "", "Breast volume (feminine body types).", 0, 1, .4f},
  {"waist", "Waist", "Torso", "x", "Waist breadth and depth.", .8f, 1.3f, 1},
  {"belly", "Belly", "Torso", "", "Lower abdomen fullness.", 0, 1, .2f},
  {"glutes", "Glutes", "Torso", "x", "Buttock volume.", .8f, 1.3f, 1},
  {"upperArm", "Upper arm girth", "Arms", "x", "Biceps / triceps cross-section.", .8f, 1.3f, 1},
  {"forearmGirth", "Forearm girth", "Arms", "x", "Forearm cross-section.", .8f, 1.25f, 1},
  {"thigh", "Thigh girth", "Legs", "x", "Thigh cross-section.", .8f, 1.3f, 1},
  {"calf", "Calf girth", "Legs", "x", "Calf (gastrocnemius) cross-section.", .8f, 1.3f, 1},
  // Face (craniofacial proportions after Farkas, Anthropometry of the Head and Face, 1994; 1 = average adult).
  {"faceWidth", "Face width", "Face", "x", "Bizygomatic (cheekbone) breadth.", .9f, 1.1f, 1},
  {"jaw", "Jaw width", "Face", "x", "Bigonial (jaw angle) breadth.", .85f, 1.2f, 1},
  {"chin", "Chin length", "Face", "x", "Lower face height to the chin.", .85f, 1.2f, 1},
  {"chinForward", "Chin projection", "Face", "", "-1 = receding .. 1 = prominent.", -1, 1, 0},
  {"cheekbones", "Cheekbones", "Face", "", "Zygomatic prominence.", 0, 1, .5f},
  {"brow", "Brow ridge", "Face", "", "Supraorbital ridge (larger on masculine faces).", 0, 1, .5f},
  {"eyeSize", "Eye size", "Face", "x", "Eyeball and socket size (average eyeball 24 mm).", .85f, 1.2f, 1},
  {"eyeSpacing", "Eye spacing", "Face", "x", "Interpupillary distance (average 0.037 H).", .92f, 1.08f, 1},
  {"noseLength", "Nose length", "Face", "x", "Nasal bridge to tip.", .85f, 1.15f, 1},
  {"noseWidth", "Nose width", "Face", "x", "Alar (nostril wing) breadth.", .8f, 1.25f, 1},
  {"noseBridge", "Nose bridge", "Face", "", "Bridge and tip projection.", 0, 1, .5f},
  {"lips", "Lip fullness", "Face", "x", "Vermilion height.", .7f, 1.4f, 1},
  {"mouthWidth", "Mouth width", "Face", "x", "Cheilion to cheilion.", .9f, 1.12f, 1},
  {"ears", "Ear size", "Face", "x", "Ear length.", .85f, 1.2f, 1},
  // Materials (colours are separate slots).
  {"skinTone", "Skin tone", "Materials", "", "0 = very light .. 1 = deep.", 0, 1, .2f},
  {"undertone", "Undertone", "Materials", "", "-1 = cool / pink .. 1 = warm / olive.", -1, 1, .2f},
  {"skinRoughness", "Skin roughness", "Materials", "", "Specular roughness of the skin.", .3f, .8f, .5f},
  {"subsurface", "Subsurface", "Materials", "", "Light scattering under the skin.", 0, 1, .6f},
  {"hairRoughness", "Hair roughness", "Materials", "", "Shine of the hair.", .2f, .8f, .4f}};
 return parameters;
}
const std::vector<BuiltInPart>& BodyBuiltInParts() {
 static const std::vector<BuiltInPart> parts{
  {"hair_buzz", "Buzz cut", "hair", {.06f, .05f, .045f}}, {"hair_short", "Short", "hair", {.06f, .05f, .045f}},
  {"hair_bob", "Bob", "hair", {.06f, .05f, .045f}}, {"hair_long", "Long", "hair", {.06f, .05f, .045f}},
  {"top_tank", "Tank top", "top", {.85f, .85f, .82f}}, {"top_tshirt", "T-shirt", "top", {.85f, .85f, .82f}}, {"top_longsleeve", "Long sleeve", "top", {.2f, .22f, .28f}},
  {"bottom_shorts", "Shorts", "bottom", {.12f, .14f, .2f}}, {"bottom_pants", "Pants", "bottom", {.12f, .14f, .2f}},
  {"shoes", "Shoes", "feet", {.1f, .09f, .08f}}, {"gloves", "Gloves", "hands", {.1f, .09f, .08f}}};
 return parts;
}
const BuiltInPart* FindBuiltInPart(const std::string& id) {
 for (auto& part : BodyBuiltInParts()) if (part.id == id) return &part;
 return nullptr;
}
const std::vector<std::string>& BodyColorKeys() { static const std::vector<std::string> keys{"iris", "hair", "lips"}; return keys; }
std::array<float, 3> DefaultBodyColor(const std::string& key) {
 if (key == "iris") return {.28f, .17f, .1f};
 if (key == "hair") return {.06f, .05f, .045f};
 if (key == "lips") return {.72f, .42f, .42f};
 Fail("unknown colour '" + key + "'");
}
std::array<float, 3> SkinColor(float tone, float undertone) {
 // sRGB skin albedos from light to deep (approximate spectrophotometric skin colour), then linearised.
 static const float palette[6][3] = {{.96f, .84f, .76f}, {.90f, .74f, .64f}, {.80f, .60f, .48f}, {.64f, .45f, .33f}, {.45f, .30f, .21f}, {.28f, .19f, .14f}};
 const float f = std::clamp(tone, 0.f, 1.f) * 5; const int i = std::min(int(f), 4); const float w = f - float(i);
 std::array<float, 3> srgb{}; for (int c = 0; c < 3; ++c) srgb[c] = palette[i][c] * (1 - w) + palette[i + 1][c] * w;
 const float u = std::clamp(undertone, -1.f, 1.f); // warm: more yellow (less blue); cool: pinker (more red / blue, less green)
 if (u > 0) { srgb[1] *= 1 + .025f * u; srgb[2] *= 1 - .12f * u; } else { srgb[0] *= 1 - .02f * u; srgb[1] *= 1 + .05f * u; srgb[2] *= 1 - .03f * u; }
 std::array<float, 3> linear{}; for (int c = 0; c < 3; ++c) { const float s = std::clamp(srgb[c], 0.f, 1.f); linear[c] = s <= .04045f ? s / 12.92f : std::pow((s + .055f) / 1.055f, 2.4f); }
 return linear;
}
const BodyParameter* FindBodyParameter(const std::string& key) {
 for (auto& parameter : BodyParameters()) if (parameter.key == key) return &parameter;
 return nullptr;
}
float HumanBody::Value(const std::string& key) const {
 const auto* parameter = FindBodyParameter(key); if (!parameter) Fail("unknown value '" + key + "'");
 const auto found = values.find(key); return found == values.end() ? parameter->standard : found->second;
}
void HumanBody::Set(const std::string& key, float value) {
 const auto* parameter = FindBodyParameter(key); if (!parameter) Fail("unknown value '" + key + "'");
 if (!std::isfinite(value) || value < parameter->minimum - 1e-6f || value > parameter->maximum + 1e-6f) {
  std::ostringstream message; message << parameter->label << " must be " << parameter->minimum << ".." << parameter->maximum << (parameter->unit == "x" || parameter->unit.empty() ? std::string() : " " + parameter->unit);
  Fail(message.str());
 }
 values[key] = std::clamp(value, parameter->minimum, parameter->maximum);
}
std::array<float, 3> HumanBody::Color(const std::string& key) const {
 const auto fallback = DefaultBodyColor(key); const auto found = colors.find(key); return found == colors.end() ? fallback : found->second;
}
void HumanBody::SetColor(const std::string& key, std::array<float, 3> srgb) {
 DefaultBodyColor(key); // throws for an unknown slot
 for (float c : srgb) if (!std::isfinite(c) || c < 0 || c > 1) Fail("colour channels must be 0..1");
 colors[key] = srgb;
}
namespace {
bool SafeAssetPath(const std::string& path) {
 if (path.empty() || path.size() > 260 || path.find("..") != std::string::npos || path.find_first_of("\r\n\":*?<>|") != std::string::npos || path[0] == '/' || path[0] == '\\') return false;
 if (path.rfind("Assets/", 0) != 0) return false;
 const auto dot = path.rfind('.'); if (dot == std::string::npos) return false;
 std::string extension = path.substr(dot); for (auto& c : extension) c = char(std::tolower(static_cast<unsigned char>(c)));
 return extension == ".e999";
}
}
void HumanBody::Validate() const {
 if (name.empty() || name.size() > 128 || name.find_first_of("\r\n\"") != std::string::npos) Fail("name must be 1..128 characters without quotes or line breaks");
 for (auto& [key, value] : values) {
  const auto* parameter = FindBodyParameter(key); if (!parameter) Fail("unknown value '" + key + "'");
  if (!std::isfinite(value) || value < parameter->minimum - 1e-6f || value > parameter->maximum + 1e-6f) Fail(parameter->label + " is out of range");
 }
 for (auto& [key, color] : colors) { DefaultBodyColor(key); for (float c : color) if (!std::isfinite(c) || c < 0 || c > 1) Fail("colour '" + key + "' is out of range"); }
 if (parts.size() > 32) Fail("at most 32 parts");
 std::vector<std::string> slots;
 for (auto& part : parts) {
  for (float c : part.color) if (!std::isfinite(c) || c < 0 || c > 1) Fail("part colour is out of range");
  if (const auto* builtIn = FindBuiltInPart(part.id)) {
   if (std::find(slots.begin(), slots.end(), builtIn->slot) != slots.end()) Fail("two built-in parts in the " + builtIn->slot + " slot");
   slots.push_back(builtIn->slot);
  } else if (part.id.rfind("file:", 0) != 0 || !SafeAssetPath(part.id.substr(5))) Fail("unknown part '" + part.id + "' (built-in id or file:Assets/...E999)");
 }
 if (!base.empty() && !SafeAssetPath(base)) Fail("base mesh must be a project path Assets/...E999");
}
std::string HumanBody::Serialize() const {
 Validate(); std::ostringstream out; out << "E999BODY " << Version << "\nname " << std::quoted(name) << '\n' << std::setprecision(9);
 for (auto& [key, value] : values) out << "value " << key << ' ' << value << '\n';
 for (auto& [key, c] : colors) out << "color " << key << ' ' << c[0] << ' ' << c[1] << ' ' << c[2] << '\n';
 for (auto& part : parts) out << "part " << std::quoted(part.id) << ' ' << part.color[0] << ' ' << part.color[1] << ' ' << part.color[2] << '\n';
 if (!base.empty()) out << "base " << std::quoted(base) << '\n';
 return out.str();
}
HumanBody HumanBody::Parse(const std::string& text) {
 std::istringstream in(text); std::string magic; unsigned version = 0;
 if (!(in >> magic >> version) || magic != "E999BODY") Fail("not an E999BODY file");
 if (version < 1 || version > Version) Fail("unsupported version " + std::to_string(version));
 HumanBody body; body.values.clear(); std::string line; std::getline(in, line);
 while (std::getline(in, line)) {
  if (!line.empty() && line.back() == '\r') line.pop_back(); if (line.empty()) continue;
  std::istringstream fields(line); std::string tag; fields >> tag;
  if (tag == "name") { if (!(fields >> std::quoted(body.name))) Fail("bad name line"); }
  else if (tag == "value") { std::string key; float value = 0; if (!(fields >> key >> value)) Fail("bad value line: " + line); body.Set(key, value); }
  else if (tag == "color" && version >= 2) { std::string key; std::array<float, 3> c{}; if (!(fields >> key >> c[0] >> c[1] >> c[2])) Fail("bad color line: " + line); body.SetColor(key, c); }
  else if (tag == "part" && version >= 2) { BodyPart part; if (!(fields >> std::quoted(part.id) >> part.color[0] >> part.color[1] >> part.color[2])) Fail("bad part line: " + line); body.parts.push_back(part); }
  else if (tag == "base" && version >= 2) { if (!(fields >> std::quoted(body.base))) Fail("bad base line"); }
  else Fail("unknown line: " + line);
 }
 body.Validate(); return body;
}
const std::vector<BodyPreset>& BodyPresets() {
 static const std::vector<BodyPreset> presets = [] {
  auto make = [](const std::string& name, std::initializer_list<std::pair<const char*, float>> values, std::vector<std::string> parts) {
   HumanBody body; body.name = name; for (auto& [key, value] : values) body.Set(key, value);
   for (auto& id : parts) body.parts.push_back({id, FindBuiltInPart(id)->color});
   return body;
  };
  std::vector<BodyPreset> list;
  // Idealised looks: legs about 5% longer than average (Sorokowski et al. 2008), a slightly smaller head (about 7.6
  // heads tall), waist-to-hip near 0.7 (feminine) and shoulder-to-waist near 1.5 (masculine).
  list.push_back({"Ideal feminine", "Idealised feminine figure: long legs, waist-to-hip about 0.7, soft features.",
                  make("Ideal feminine", {{"stature", 1.66f}, {"sex", .05f}, {"head", .95f}, {"legs", 1.05f}, {"shoulders", .94f}, {"hips", 1.04f}, {"waist", .86f}, {"bust", .55f}, {"glutes", 1.08f},
                                          {"muscle", .3f}, {"fat", .32f}, {"neckGirth", .9f}, {"upperArm", .9f}, {"forearmGirth", .9f}, {"thigh", 1.0f}, {"calf", .95f}, {"chest", .95f}, {"belly", .1f},
                                          {"jaw", .9f}, {"chin", .95f}, {"faceWidth", .96f}, {"eyeSize", 1.08f}, {"noseWidth", .9f}, {"noseLength", .95f}, {"lips", 1.15f}, {"brow", .15f}, {"cheekbones", .6f}, {"hand", .95f}, {"foot", .95f}},
                       {"hair_long"})});
  list.push_back({"Ideal masculine", "Idealised masculine figure: long legs, broad shoulders (shoulder-to-waist about 1.5), defined jaw.",
                  make("Ideal masculine", {{"stature", 1.80f}, {"sex", .95f}, {"head", .95f}, {"legs", 1.05f}, {"shoulders", 1.1f}, {"hips", .95f}, {"waist", .94f}, {"chest", 1.1f}, {"bust", 0},
                                           {"muscle", .62f}, {"fat", .18f}, {"neckGirth", 1.06f}, {"upperArm", 1.1f}, {"forearmGirth", 1.06f}, {"thigh", 1.05f}, {"calf", 1.05f}, {"belly", .05f},
                                           {"jaw", 1.1f}, {"chin", 1.05f}, {"chinForward", .3f}, {"brow", .6f}, {"cheekbones", .6f}, {"noseBridge", .65f}},
                       {"hair_short"})});
  list.push_back({"Athletic masculine", "Very muscular build.",
                  make("Athletic masculine", {{"stature", 1.82f}, {"sex", 1}, {"legs", 1.03f}, {"shoulders", 1.16f}, {"chest", 1.18f}, {"waist", .96f}, {"muscle", .9f}, {"fat", .12f}, {"neckGirth", 1.18f},
                                              {"upperArm", 1.25f}, {"forearmGirth", 1.18f}, {"thigh", 1.18f}, {"calf", 1.15f}, {"glutes", 1.05f}, {"jaw", 1.15f}, {"brow", .7f}}, {"hair_buzz"})});
  list.push_back({"Slim feminine", "Slender, petite build.",
                  make("Slim feminine", {{"stature", 1.58f}, {"sex", 0}, {"head", .97f}, {"legs", 1.04f}, {"shoulders", .9f}, {"hips", .98f}, {"waist", .82f}, {"bust", .35f}, {"muscle", .2f}, {"fat", .2f},
                                         {"neckGirth", .87f}, {"upperArm", .85f}, {"forearmGirth", .86f}, {"thigh", .9f}, {"calf", .9f}, {"jaw", .88f}, {"eyeSize", 1.1f}, {"brow", .1f}}, {"hair_bob"})});
  list.push_back({"Stylized feminine (8 heads)", "Game-style exaggeration: 8 heads tall, very long legs.",
                  make("Stylized feminine (8 heads)", {{"stature", 1.70f}, {"sex", 0}, {"head", .88f}, {"legs", 1.1f}, {"neck", 1.1f}, {"shoulders", .92f}, {"hips", 1.05f}, {"waist", .82f}, {"bust", .6f},
                                                       {"muscle", .3f}, {"fat", .3f}, {"neckGirth", .88f}, {"jaw", .87f}, {"eyeSize", 1.15f}, {"lips", 1.2f}, {"brow", .1f}}, {"hair_long"})});
  list.push_back({"Stylized masculine (8 heads)", "Game-style exaggeration: 8 heads tall, heroic shoulders.",
                  make("Stylized masculine (8 heads)", {{"stature", 1.85f}, {"sex", 1}, {"head", .88f}, {"legs", 1.08f}, {"shoulders", 1.15f}, {"chest", 1.12f}, {"waist", .92f}, {"muscle", .7f}, {"fat", .15f},
                                                        {"neckGirth", 1.1f}, {"upperArm", 1.12f}, {"thigh", 1.08f}, {"jaw", 1.12f}, {"brow", .65f}}, {"hair_short"})});
  list.push_back({"Reference (average)", "Literature averages (Drillis & Contini, Winter, Farkas): a plausibility check, not a look.", make("Reference (average)", {}, {})});
  return list;
 }();
 return presets;
}
HumanBody IdealBody() { return BodyPresets().front().body; }
HumanBody BlendBodies(const HumanBody& a, const HumanBody& b, float t) {
 t = std::clamp(t, 0.f, 1.f); HumanBody out = t < .5f ? a : b; out.name = a.name; out.values.clear(); out.colors.clear();
 for (auto& parameter : BodyParameters()) { const float v = a.Value(parameter.key) * (1 - t) + b.Value(parameter.key) * t; if (std::abs(v - parameter.standard) > 1e-6f) out.values[parameter.key] = std::clamp(v, parameter.minimum, parameter.maximum); }
 for (auto& key : BodyColorKeys()) { const auto ca = a.Color(key), cb = b.Color(key); out.colors[key] = {ca[0] * (1 - t) + cb[0] * t, ca[1] * (1 - t) + cb[1] * t, ca[2] * (1 - t) + cb[2] * t}; }
 return out;
}
HumanBody RandomizeBody(const HumanBody& body, unsigned seed, float amount) {
 amount = std::clamp(amount, 0.f, 1.f); HumanBody out = body; std::uint32_t state = seed * 747796405u + 2891336453u;
 auto next = [&] { state = state * 747796405u + 2891336453u; std::uint32_t word = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u; word = (word >> 22u) ^ word; return float(word) / 4294967295.f; };
 for (auto& parameter : BodyParameters()) {
  if (parameter.key == "stature" || parameter.category == "Materials") continue; // keep height and the chosen look
  const float range = parameter.maximum - parameter.minimum, offset = (next() + next() - 1) * .5f * range * amount; // triangular around the current value
  out.Set(parameter.key, std::clamp(body.Value(parameter.key) + offset, parameter.minimum, parameter.maximum));
 }
 return out;
}
void HumanBody::Save(const std::filesystem::path& path) const {
 const auto text = Serialize(); auto temporary = path; temporary += ".tmp";
 { std::ofstream out(temporary, std::ios::binary | std::ios::trunc); out << text; if (!out) Fail("cannot write " + path.u8string()); }
 std::filesystem::rename(temporary, path);
}
HumanBody HumanBody::Load(const std::filesystem::path& path) {
 std::ifstream in(path, std::ios::binary); if (!in) Fail("cannot open " + path.u8string());
 return Parse(std::string((std::istreambuf_iterator<char>(in)), {}));
}
int BodySkeleton::Find(const std::string& name) const {
 for (size_t i = 0; i < bones.size(); ++i) if (bones[i].name == name) return int(i);
 return -1;
}
BodySkeleton BuildSkeleton(const HumanBody& body) {
 body.Validate();
 const float head = body.Value("head"), neck = body.Value("neck"), torso = body.Value("torso"), arms = body.Value("arms"), legs = body.Value("legs");
 // Body type moves the girdles: biacromial breadth about 12% and pelvic breadth about 8% apart between the sexes.
 const float sex = body.Value("sex"), shoulders = body.Value("shoulders") * (.94f + .12f * sex), hips = body.Value("hips") * (1.04f - .08f * sex), lordosis = body.Value("lordosis"), kyphosis = body.Value("kyphosis");
 const float forearmShare = body.Value("forearm"), hand = body.Value("hand"), shankShare = body.Value("shank"), foot = body.Value("foot");
 const float fingers = body.Value("fingers"), thumb = body.Value("thumb"), toes = body.Value("toes");
 BodySkeleton skeleton;
 // Built in units of stature H (Winter fig. 4.1 landmarks), then scaled so the vertex lands at the chosen stature.
 auto add = [&](const std::string& name, const std::string& anatomy, const std::string& parent, const std::string& region, JointKind kind,
                XMFLOAT3 position, std::vector<JointMotion> motions, const char* source, std::string note = {}) -> BodyBone& {
  BodyBone bone; bone.name = name; bone.anatomy = anatomy; bone.region = region; bone.kind = kind; bone.head = position; bone.tail = position;
  bone.motions = std::move(motions); bone.source = source; bone.note = std::move(note);
  if (!parent.empty()) { bone.parent = skeleton.Find(parent); if (bone.parent < 0) Fail("internal: parent " + parent + " missing"); }
  skeleton.bones.push_back(std::move(bone)); return skeleton.bones.back();
 };
 auto at = [&](const std::string& name) -> BodyBone& { const int i = skeleton.Find(name); if (i < 0) Fail("internal: bone " + name + " missing"); return skeleton.bones[size_t(i)]; };
 // Legs: ankle 0.039 H, shank 0.246 H, thigh 0.245 H (knee 0.285 H, hip joint centre ~0.53 H).
 const float ankleY = .039f * foot, legLength = (.245f + .246f) * legs;
 const float shank = legLength * .246f * shankShare / (.245f + .246f * shankShare), thigh = legLength - shank;
 const float kneeY = ankleY + shank, hipY = kneeY + thigh;
 // Pelvis: hip joint centres 0.10 H apart (about 36% of the ASIS breadth medial to each ASIS), sacrum 0.07 H above them.
 const float hipX = .05f * hips;
 add("pelvis", "Pelvis (os coxae + sacrum)", "", "Pelvis", JointKind::Root, {0, hipY, 0}, {}, Winter, "Root of the skeleton; moves the whole body.")
  .radius0 = .085f * hips;
 // Spine, bottom to top: L5..L1 (0.020 H each), T12..T1 (0.01375 H), C7..C1 (0.010 H). Each bone's head is the disc
 // (joint) below that vertebra. Sagittal curve: lumbar lordosis forward, thoracic kyphosis back, cervical lordosis forward.
 struct Level { std::string name, region; float height; JointMotion flexion, lateral, rotation; };
 std::vector<Level> levels;
 auto level = [&](const std::string& name, const std::string& region, float height, float flexExt, float lateral, float rotation) {
  levels.push_back({name, region, height, {"flexion", "extension", flexExt * .6f, flexExt * .4f}, {"lateral flexion right", "lateral flexion left", lateral, lateral}, {"rotation right", "rotation left", rotation, rotation}});
 };
 const float lumbarRom[5][3] = {{20, 3, 1}, {16, 6, 2}, {14, 8, 2}, {13, 6, 2}, {12, 6, 2}}; // L5-S1 .. L1-L2: flexion+extension, lateral each side, axial each side
 for (int i = 0; i < 5; ++i) level("L" + std::to_string(5 - i), "Lumbar spine", .020f * torso, lumbarRom[i][0], lumbarRom[i][1], lumbarRom[i][2]);
 for (int i = 12; i >= 1; --i) {
  const float flexExt = i >= 11 ? 10.f : i >= 6 ? 5.f : 4.f, lateral = i >= 11 ? 8.f : 6.f, rotation = i >= 11 ? 2.f : i >= 6 ? 7.f : 9.f;
  level("T" + std::to_string(i), "Thoracic spine", .01375f * torso, flexExt, lateral, rotation);
 }
 for (int i = 7; i >= 2; --i) level("C" + std::to_string(i), "Cervical spine", .010f * neck, 12, 7, 3.5f); // C2-C7 share the remaining cervical range
 levels.push_back({"C1", "Cervical spine", .010f * neck, {"flexion", "extension", 0, 0}, {"lateral flexion right", "lateral flexion left", 0, 0}, {"rotation right", "rotation left", 40, 40}}); // atlanto-axial: about half of all neck rotation
 const float lumbarSpan = .10f * torso, thoracicSpan = .165f * torso, cervicalSpan = .07f * neck;
 XMFLOAT3 joint{0, hipY + .07f * torso, -.035f};
 std::string parent = "pelvis"; float travelled = 0;
 for (size_t i = 0; i < levels.size(); ++i) {
  auto& l = levels[i]; float z = -.035f + .015f * (travelled / (lumbarSpan + thoracicSpan + cervicalSpan));
  if (l.region == "Lumbar spine") z += .012f * lordosis * std::sin(3.14159265f * std::clamp(travelled / lumbarSpan, 0.f, 1.f));
  else if (l.region == "Thoracic spine") z -= .018f * kyphosis * std::sin(3.14159265f * std::clamp((travelled - lumbarSpan) / thoracicSpan, 0.f, 1.f));
  else z += .008f * std::sin(3.14159265f * std::clamp((travelled - lumbarSpan - thoracicSpan) / cervicalSpan, 0.f, 1.f));
  joint.z = z;
  const bool atlas = l.name == "C1";
  auto& bone = add(l.name, (atlas ? "Atlas (C1), atlanto-axial joint" : l.name + " vertebra, intervertebral disc below"), parent, l.region,
                   atlas ? JointKind::Pivot : JointKind::Plane, joint, {l.flexion, l.lateral, l.rotation}, atlas ? Aaos : Panjabi,
                   atlas ? "Pivot on the dens of C2: about half of all neck rotation." : "Range shared with its neighbours: the region bends as a curve.");
  bone.radius0 = l.region == "Cervical spine" ? .028f : l.region == "Lumbar spine" ? .075f : .07f + .015f * std::sin(3.14159265f * std::clamp((travelled - lumbarSpan) / thoracicSpan, 0.f, 1.f));
  bone.depthScale = l.region == "Cervical spine" ? 1.1f : .75f;
  joint.y += l.height; travelled += l.height; parent = l.name;
 }
 // Head: atlanto-occipital joint ("yes" nod) on C1; vertex 0.09 H above it (chin 0.87 H, C1 about 0.91 H).
 const XMFLOAT3 skullJoint{0, joint.y, joint.z + .005f};
 auto& skull = add("skull", "Cranium, atlanto-occipital joint", "C1", "Head", JointKind::Condyloid, skullJoint,
                   {{"flexion (nod)", "extension", 15, 10}, {"lateral flexion right", "lateral flexion left", 5, 5}}, Aaos, "Nodding joint; turning the head happens at C1-C2.");
 skull.tail = Add(skullJoint, {0, .09f * head, .015f * head}); skull.radius0 = .046f * head; skull.radius1 = .046f * head; skull.depthScale = 1.3f;
 auto& jaw = add("jaw", "Mandible, temporomandibular joint", "skull", "Head", JointKind::Hinge, Add(skullJoint, {0, .008f * head, .018f * head}),
                 {{"depression (open)", "elevation", 30, 0}, {"lateral right", "lateral left", 7, 7}}, Aaos, "About 45-50 mm opening; also glides forward (protrusion).");
 jaw.tail = Add(jaw.head, {0, -.035f * head, .045f * head}); jaw.radius0 = .02f * head; jaw.radius1 = .014f * head;
 for (int side : {-1, 1}) {
  const float eyeSize = body.Value("eyeSize"), spacing = body.Value("eyeSpacing");
  auto& eye = add(side < 0 ? "eye_L" : "eye_R", "Eyeball", "skull", "Head", JointKind::Ball, Add(skullJoint, {side * .0185f * head * spacing, .028f * head, (.0545f - .007f * (eyeSize - 1)) * head}),
                  {{"look right", "look left", 45, 45}, {"look up", "look down", 35, 45}}, Aaos, "Interpupillary distance about 0.037 H.");
  eye.tail = Add(eye.head, {0, 0, .007f * head * eyeSize}); eye.radius0 = eye.radius1 = .007f * head * eyeSize;
 }
 // Shoulder girdle on T1: sternoclavicular joint in front, acromioclavicular joint at the shoulder tip, glenohumeral joint below it.
 const BodyBone& t1 = at("T1"); const float shoulderY = t1.head.y, spineZ = t1.head.z;
 const float armLength = (.186f + .146f) * arms, forearm = armLength * .146f * forearmShare / (.186f + .146f * forearmShare), upperArm = armLength - forearm;
 const float handLength = .108f * hand, handWidth = .052f * hand; // metacarpal breadth about 0.05 H; finger centres about 2.3 cm apart
 for (int side : {-1, 1}) {
  const std::string s = side < 0 ? "_L" : "_R"; const float x = float(side);
  const XMFLOAT3 sc{x * .012f, shoulderY - .006f, spineZ + .07f}, ac{x * .115f * shoulders, shoulderY + .004f, spineZ + .02f}, gh{x * .104f * shoulders, shoulderY - .012f, spineZ + .028f};
  auto& clavicle = add("clavicle" + s, "Clavicle, sternoclavicular joint", "T1", "Shoulder", JointKind::Saddle, sc,
                       {{"elevation", "depression", 45, 5}, {"protraction", "retraction", 15, 15}, {"posterior rotation", "anterior rotation", 45, 5}}, Aaos, "Shrug and reach; moves the whole shoulder girdle.");
  clavicle.tail = ac; clavicle.radius0 = clavicle.radius1 = .008f;
  auto& scapula = add("scapula" + s, "Scapula, acromioclavicular joint", "clavicle" + s, "Shoulder", JointKind::Plane, ac,
                      {{"upward rotation", "downward rotation", 60, 10}, {"internal tilt", "external tilt", 15, 15}}, "Inman et al. 1944",
                      "Scapulohumeral rhythm: after 30 degrees, arm elevation is shared about 2:1 between the glenohumeral joint and the scapula.");
  scapula.tail = gh; scapula.radius0 = scapula.radius1 = .012f;
  auto& humerus = add("humerus" + s, "Humerus, glenohumeral joint", "scapula" + s, "Arm", JointKind::Ball, gh,
                      {{"flexion", "extension", 120, 50}, {"abduction", "adduction", 120, 45}, {"external rotation", "internal rotation", 90, 70}}, Aaos,
                      "Glenohumeral share; with the scapula the arm reaches 180 degrees of flexion and abduction.");
  const XMFLOAT3 elbow = Add(gh, {x * upperArm, 0, 0}), wrist = Add(elbow, {x * forearm, 0, 0});
  humerus.tail = elbow; humerus.radius0 = .026f; humerus.radius1 = .02f;
  add("humerus_twist" + s, "Humerus twist (helper)", "humerus" + s, "Arm", JointKind::Fixed, Add(gh, {x * upperArm * .5f, 0, 0}), {}, Aaos, "Carries part of the upper-arm rotation for skinning.").tail = elbow;
  auto& radius = add("forearm" + s, "Radius and ulna, elbow (humeroulnar hinge)", "humerus" + s, "Arm", JointKind::Hinge, elbow,
                     {{"flexion", "hyperextension", 150, 5}}, Aaos, "Carrying angle about 10-15 degrees in the anatomical position.");
  radius.tail = wrist; radius.radius0 = .021f; radius.radius1 = .015f; radius.depthScale = .8f;
  add("forearm_twist" + s, "Radioulnar joints (pronation / supination)", "forearm" + s, "Arm", JointKind::Pivot, Add(elbow, {x * forearm * .5f, 0, 0}),
      {{"supination", "pronation", 80, 80}}, Aaos, "The radius turns around the ulna; this helper takes the twist so the wrist does not candy-wrap.").tail = wrist;
  auto& carpus = add("hand" + s, "Carpus, radiocarpal (wrist) joint", "forearm" + s, "Hand", JointKind::Condyloid, wrist,
                     {{"extension (dorsiflexion)", "flexion", 70, 80}, {"radial deviation", "ulnar deviation", 20, 30}}, Aaos);
  carpus.tail = Add(wrist, {x * .15f * handLength, 0, 0}); carpus.radius0 = .018f * hand; carpus.radius1 = .02f * hand; carpus.depthScale = .45f;
  // Fingers: metacarpal from the carpus, then proximal / middle / distal phalanges (shares of hand length .38 / .22 / .14 / .11).
  struct Finger { const char* name; float z, metacarpal, phalanges, cupping; };
  const Finger list[4] = {{"index", .39f, 1.f, .92f, 2}, {"middle", .13f, .97f, 1.f, 2}, {"ring", -.13f, .90f, .95f, 10}, {"little", -.39f, .82f, .78f, 20}};
  for (auto& f : list) {
   const std::string n = f.name;
   const XMFLOAT3 cmc = Add(wrist, {x * .15f * handLength, 0, f.z * handWidth * .7f});
   const XMFLOAT3 mcp = Add(wrist, {x * (.15f + .38f * f.metacarpal) * handLength, 0, f.z * handWidth});
   auto& metacarpal = add(n + "_metacarpal" + s, "Metacarpal (" + n + "), carpometacarpal joint", "hand" + s, "Hand", JointKind::Plane, cmc,
                          {{"flexion (cupping)", "extension", f.cupping, 0}}, Aaos, "Ring and little metacarpals flex to cup the palm.");
   metacarpal.tail = mcp; metacarpal.radius0 = metacarpal.radius1 = .009f * hand; metacarpal.depthScale = .7f;
   const float lengths[3] = {.22f, .14f, .11f}; XMFLOAT3 cursor = mcp; std::string p = n + "_metacarpal" + s;
   const char* names[3] = {"_proximal", "_middle", "_distal"};
   for (int k = 0; k < 3; ++k) {
    const float length = lengths[k] * handLength * f.phalanges * fingers; const XMFLOAT3 end = Add(cursor, {x * length, 0, 0});
    std::vector<JointMotion> motion = k == 0 ? std::vector<JointMotion>{{"flexion", "hyperextension", 90, 45}, {"abduction", "adduction", 20, 20}}
                                     : k == 1 ? std::vector<JointMotion>{{"flexion", "extension", 100, 0}} : std::vector<JointMotion>{{"flexion", "hyperextension", 90, 10}};
    auto& phalanx = add(n + names[k] + s, std::string(k == 0 ? "Proximal phalanx, metacarpophalangeal joint" : k == 1 ? "Middle phalanx, proximal interphalangeal joint" : "Distal phalanx, distal interphalangeal joint") + " (" + n + ")",
                        p, "Hand", k == 0 ? JointKind::Condyloid : JointKind::Hinge, cursor, motion, Aaos);
    phalanx.tail = end; phalanx.radius0 = .0085f * hand - k * .001f; phalanx.radius1 = phalanx.radius0 * .9f; phalanx.depthScale = .85f;
    cursor = end; p = n + names[k] + s;
   }
  }
  // Thumb: saddle-shaped trapeziometacarpal joint, set forward and below the palm, pointing out and forward.
  const XMFLOAT3 thumbDirection = Normalize({x * .70f, -.15f, .70f}); XMFLOAT3 thumbJoint = Add(wrist, {x * .06f * handLength, -.006f * hand, .30f * handWidth});
  const float thumbLengths[3] = {.28f, .20f, .17f}; std::string p = "hand" + s;
  const char* thumbNames[3] = {"thumb_metacarpal", "thumb_proximal", "thumb_distal"};
  for (int k = 0; k < 3; ++k) {
   const XMFLOAT3 end = Add(thumbJoint, Scale(thumbDirection, thumbLengths[k] * handLength * thumb));
   std::vector<JointMotion> motion = k == 0 ? std::vector<JointMotion>{{"abduction", "adduction", 70, 0}, {"flexion (opposition)", "extension", 15, 20}}
                                    : k == 1 ? std::vector<JointMotion>{{"flexion", "extension", 50, 0}} : std::vector<JointMotion>{{"flexion", "hyperextension", 80, 20}};
   auto& bone = add(std::string(thumbNames[k]) + s, k == 0 ? "Thumb metacarpal, trapeziometacarpal (saddle) joint" : k == 1 ? "Thumb proximal phalanx, metacarpophalangeal joint" : "Thumb distal phalanx, interphalangeal joint",
                    p, "Hand", k == 0 ? JointKind::Saddle : JointKind::Hinge, thumbJoint, motion, Aaos, k == 0 ? "The saddle joint lets the thumb oppose the fingers." : "");
   bone.tail = end; bone.radius0 = .011f * hand - k * .0012f; bone.radius1 = bone.radius0 * .9f;
   thumbJoint = end; p = std::string(thumbNames[k]) + s;
  }
 }
 // Legs: hip joint centre, knee (slightly inward: the mechanical axis runs hip-knee-ankle), ankle, subtalar joint, metatarsals, toes.
 const float footLength = .152f * foot, footWidth = .055f * foot;
 for (int side : {-1, 1}) {
  const std::string s = side < 0 ? "_L" : "_R"; const float x = float(side);
  const XMFLOAT3 hip{x * hipX, hipY, 0}, knee{x * (.047f + (hipX - .05f) * .5f), kneeY, .005f}, ankle{x * (.046f + (hipX - .05f) * .4f), ankleY, -.005f};
  auto& femur = add("femur" + s, "Femur, hip (acetabulofemoral) joint", "pelvis", "Leg", JointKind::Ball, hip,
                    {{"flexion", "extension", 120, 30}, {"abduction", "adduction", 45, 30}, {"external rotation", "internal rotation", 45, 45}}, Aaos);
  femur.tail = knee; femur.radius0 = .046f * (.6f + .4f * hips); femur.radius1 = .03f;
  add("femur_twist" + s, "Femur twist (helper)", "femur" + s, "Leg", JointKind::Fixed, Scale(Add(hip, knee), .5f), {}, Aaos, "Carries part of the thigh rotation for skinning.").tail = knee;
  auto& tibia = add("tibia" + s, "Tibia and fibula, knee (tibiofemoral) joint", "femur" + s, "Leg", JointKind::Hinge, knee,
                    {{"flexion", "hyperextension", 135, 5}, {"external rotation", "internal rotation", 30, 10}}, Aaos, "Rotation only when the knee is bent (about 30 / 10 degrees at 90 degrees of flexion).");
  tibia.tail = ankle; tibia.radius0 = .033f; tibia.radius1 = .02f;
  auto& talus = add("talus" + s, "Talus, ankle (talocrural) joint", "tibia" + s, "Foot", JointKind::Hinge, ankle,
                    {{"dorsiflexion", "plantarflexion", 20, 50}}, Aaos);
  talus.tail = Add(ankle, {0, -.012f * foot, .04f * footLength}); talus.radius0 = talus.radius1 = .02f * foot;
  auto& calcaneus = add("calcaneus" + s, "Calcaneus and midfoot, subtalar joint", "talus" + s, "Foot", JointKind::Plane, Add(ankle, {0, -.012f * foot, -.01f}),
                        {{"inversion", "eversion", 35, 15}}, Aaos, "Tilts the sole inward / outward on uneven ground.");
  calcaneus.tail = Add(ankle, {0, -.02f * foot, .2f * footLength}); calcaneus.radius0 = .026f * foot; calcaneus.radius1 = .028f * foot; calcaneus.depthScale = .7f;
  // Metatarsal heads (the ball of the foot) at 0.46-0.56 of foot length ahead of the ankle; the first ray is medial.
  struct Ray { const char* name; float x, head, scale; int phalanges; };
  const Ray rays[5] = {{"hallux", -.35f, .55f, 1.f, 2}, {"toe2", -.12f, .56f, .95f, 3}, {"toe3", .05f, .53f, .9f, 3}, {"toe4", .20f, .50f, .85f, 3}, {"toe5", .35f, .46f, .8f, 3}};
  for (auto& r : rays) {
   const std::string n = r.name; const float medial = -x; // medial is toward the body's midline
   const XMFLOAT3 base{ankle.x - medial * r.x * footWidth * .7f, ankleY * .7f, ankle.z + .2f * footLength};
   const XMFLOAT3 headPoint{ankle.x - medial * r.x * footWidth, .012f * foot, ankle.z + r.head * footLength};
   auto& metatarsal = add(n + "_metatarsal" + s, "Metatarsal (" + n + "), tarsometatarsal joint", "calcaneus" + s, "Foot", JointKind::Plane, base,
                          {{"plantarflexion", "dorsiflexion", 10, 10}}, Aaos, "Keeps the forefoot arch flexible.");
   metatarsal.tail = headPoint; metatarsal.radius0 = metatarsal.radius1 = (n == "hallux" ? .011f : .0075f) * foot;
   const float lengths[3] = {n == "hallux" ? .13f : .085f, n == "hallux" ? .10f : .045f, .035f};
   XMFLOAT3 cursor = headPoint; std::string p = n + "_metatarsal" + s;
   const char* names[3] = {"_proximal", r.phalanges == 2 ? "_distal" : "_middle", "_distal"};
   for (int k = 0; k < r.phalanges; ++k) {
    const XMFLOAT3 end = Add(cursor, {0, 0, lengths[k] * footLength * r.scale * toes});
    std::vector<JointMotion> motion = k == 0 ? std::vector<JointMotion>{{"extension (dorsiflexion)", "flexion", n == "hallux" ? 70.f : 40.f, n == "hallux" ? 45.f : 40.f}}
                                     : std::vector<JointMotion>{{"flexion", "extension", n == "hallux" ? 90.f : k == 1 ? 35.f : 60.f, 0}};
    auto& phalanx = add(n + names[k] + s, std::string(k == 0 ? "Proximal phalanx, metatarsophalangeal joint" : "Phalanx, interphalangeal joint") + " (" + n + ")", p, "Foot",
                        k == 0 ? JointKind::Condyloid : JointKind::Hinge, cursor, motion, Aaos);
    phalanx.tail = end; phalanx.radius0 = (n == "hallux" ? .01f : .0065f) * foot - k * .0008f; phalanx.radius1 = phalanx.radius0 * .9f;
    cursor = end; p = n + names[k] + s;
   }
  }
 }
 // Spine segment ends meet the next vertebra; the pelvis spans the hip joints to the sacrum.
 for (size_t i = 0; i < skeleton.bones.size(); ++i) {
  auto& bone = skeleton.bones[i];
  if (bone.region.find("spine") != std::string::npos) {
   for (size_t j = i + 1; j < skeleton.bones.size(); ++j) if (skeleton.bones[j].parent == int(i) && skeleton.bones[j].region.find("spine") != std::string::npos) { bone.tail = skeleton.bones[j].head; break; }
   if (bone.name == "C1") bone.tail = skullJoint;
   bone.radius1 = bone.radius0;
  }
 }
 at("pelvis").tail = at("L5").head; at("pelvis").radius1 = .075f; at("pelvis").depthScale = .8f;
 // Scale H units to the stature: the skull's tail is the vertex, the top of the body.
 const float topY = at("skull").tail.y, scale = body.Value("stature") / topY;
 for (auto& bone : skeleton.bones) { bone.head = Scale(bone.head, scale); bone.tail = Scale(bone.tail, scale); bone.radius0 *= scale; bone.radius1 *= scale; }
 skeleton.stature = topY * scale;
 return skeleton;
}
ModelAsset BuildPreviewModel(const BodySkeleton& skeleton) {
 if (skeleton.bones.empty() || skeleton.bones.size() > 256) Fail("skeleton must have 1..256 bones");
 ModelAsset model; AssetMesh mesh; mesh.name = "BodyPreview";
 for (size_t i = 0; i < skeleton.bones.size(); ++i) {
  const auto& bone = skeleton.bones[i]; AssetBone out; out.name = bone.name; out.parent = bone.parent;
  const XMFLOAT3 parentHead = bone.parent >= 0 ? skeleton.bones[size_t(bone.parent)].head : XMFLOAT3{0, 0, 0}; const XMFLOAT3 local = Sub(bone.head, parentHead);
  out.position = {local.x, local.y, local.z};
  out.inverseBind = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, -bone.head.x, -bone.head.y, -bone.head.z, 1}; // row-major (DirectX row vectors): translation(-head)
  model.bones.push_back(out);
  if (bone.radius0 <= 0 && bone.radius1 <= 0) continue; // helpers (twist bones) carry no shape
  // Tapered ellipsoid from head to tail: along-axis half length + caps, cross-section lerps radius0 -> radius1.
  const XMFLOAT3 axisVector = Sub(bone.tail, bone.head); const float length = Length(axisVector);
  const XMFLOAT3 axis = length > 1e-6f ? Scale(axisVector, 1 / length) : XMFLOAT3{0, 1, 0};
  const XMFLOAT3 helper = std::abs(axis.y) < .9f ? XMFLOAT3{0, 1, 0} : XMFLOAT3{0, 0, 1};
  // depth axis: the body's forward direction projected off the bone axis (so torso slices are wider than deep)
  XMFLOAT3 depth = Sub({0, 0, 1}, Scale(axis, axis.z)); if (Length(depth) < .2f) depth = Sub(helper, Scale(axis, axis.x * helper.x + axis.y * helper.y + axis.z * helper.z));
  depth = Normalize(depth);
  const XMFLOAT3 width = Normalize({axis.y * depth.z - axis.z * depth.y, axis.z * depth.x - axis.x * depth.z, axis.x * depth.y - axis.y * depth.x});
  const XMFLOAT3 centre = Scale(Add(bone.head, bone.tail), .5f); const float half = length * .5f + std::max(bone.radius0, bone.radius1) * .35f;
  constexpr int Rings = 10, Sides = 14; const auto base = std::uint32_t(mesh.vertices.size());
  for (int r = 0; r <= Rings; ++r) {
   const float v = float(r) / Rings, angle = 3.14159265f * v, along = -std::cos(angle) * half, ring = std::sin(angle);
   const float radius = bone.radius0 + (bone.radius1 - bone.radius0) * v;
   for (int k = 0; k <= Sides; ++k) {
    const float u = float(k) / Sides, phi = 6.2831853f * u; const float cw = std::cos(phi) * radius * ring, cd = std::sin(phi) * radius * bone.depthScale * ring;
    AssetVertex vertex; const XMFLOAT3 p = Add(Add(centre, Scale(axis, along)), Add(Scale(width, cw), Scale(depth, cd)));
    const XMFLOAT3 n = Normalize(Add(Scale(axis, -std::cos(angle) / std::max(half, 1e-5f)), Add(Scale(width, std::cos(phi) * ring / std::max(radius, 1e-5f)), Scale(depth, std::sin(phi) * ring / std::max(radius * bone.depthScale, 1e-5f)))));
    vertex.position = {p.x, p.y, p.z}; vertex.normal = {n.x, n.y, n.z}; vertex.uv = {u, v}; vertex.tangent = {width.x, width.y, width.z, 0};
    vertex.joints = {std::uint32_t(i), 0, 0, 0}; vertex.weights = {1, 0, 0, 0}; mesh.vertices.push_back(vertex);
   }
  }
  for (int r = 0; r < Rings; ++r) for (int k = 0; k < Sides; ++k) {
   const std::uint32_t a = base + std::uint32_t(r * (Sides + 1) + k), b = a + Sides + 1;
   mesh.indices.insert(mesh.indices.end(), {a, b, a + 1, a + 1, b, b + 1});
  }
 }
 model.meshes.push_back(std::move(mesh));
 AssetMaterial material; material.name = "BodyPreview"; material.baseColor = {.78f, .74f, .70f, 1}; material.roughness = .6f; material.doubleSided = true; model.materials.push_back(material);
 AssetObject object; object.name = "Body"; object.mesh = 0; object.material = 0; model.objects.push_back(object);
 return model;
}
}
