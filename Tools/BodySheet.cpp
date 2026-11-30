// Development tool for the character creator: renders every built-in preset (or one .e999body) from the front, the
// side, the back and three-quarter view into one PNG contact sheet (software rasteriser, no GPU).
// Usage: BodySheet <out.png> [cell metres] [file.e999body] [zoom: head|hands|feet]
#include "Engine/assets/BodyMesh.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>
using namespace e999;
namespace {
std::uint32_t Crc(const std::uint8_t* data, size_t size, std::uint32_t crc = 0xffffffffu) {
 static std::uint32_t table[256]; static bool ready = false;
 if (!ready) { for (std::uint32_t n = 0; n < 256; ++n) { std::uint32_t c = n; for (int k = 0; k < 8; ++k) c = c & 1 ? 0xedb88320u ^ (c >> 1) : c >> 1; table[n] = c; } ready = true; }
 for (size_t i = 0; i < size; ++i) crc = table[(crc ^ data[i]) & 0xff] ^ (crc >> 8);
 return crc;
}
void WritePng(const std::string& path, int w, int h, const std::vector<std::uint8_t>& rgb) {
 std::vector<std::uint8_t> raw; for (int y = 0; y < h; ++y) { raw.push_back(0); raw.insert(raw.end(), rgb.begin() + size_t(y) * size_t(w) * 3, rgb.begin() + size_t(y + 1) * size_t(w) * 3); }
 std::vector<std::uint8_t> z{0x78, 0x01}; std::uint32_t a = 1, b = 0;
 for (size_t i = 0; i < raw.size(); i += 65535) { const size_t n = std::min<size_t>(65535, raw.size() - i); z.push_back(i + n == raw.size()); z.push_back(std::uint8_t(n)); z.push_back(std::uint8_t(n >> 8)); z.push_back(std::uint8_t(~n)); z.push_back(std::uint8_t(~n >> 8)); z.insert(z.end(), raw.begin() + std::ptrdiff_t(i), raw.begin() + std::ptrdiff_t(i + n)); }
 for (auto c : raw) { a = (a + c) % 65521; b = (b + a) % 65521; } const std::uint32_t adler = (b << 16) | a; for (int s = 24; s >= 0; s -= 8) z.push_back(std::uint8_t(adler >> s));
 std::ofstream out(path, std::ios::binary); out.write("\x89PNG\r\n\x1a\n", 8);
 auto chunk = [&](const char* type, const std::vector<std::uint8_t>& data) { std::vector<std::uint8_t> body(type, type + 4); body.insert(body.end(), data.begin(), data.end());
  for (int s = 24; s >= 0; s -= 8) out.put(char(std::uint8_t(data.size() >> s))); out.write(reinterpret_cast<const char*>(body.data()), std::streamsize(body.size())); const std::uint32_t crc = ~Crc(body.data(), body.size()); for (int s = 24; s >= 0; s -= 8) out.put(char(std::uint8_t(crc >> s))); };
 std::vector<std::uint8_t> header; for (int v : {w, h}) for (int s = 24; s >= 0; s -= 8) header.push_back(std::uint8_t(v >> s)); header.insert(header.end(), {8, 2, 0, 0, 0});
 chunk("IHDR", header); chunk("IDAT", z); chunk("IEND", {});
}
float ToSrgb(float l) { l = std::clamp(l, 0.f, 1.f); return l <= .0031308f ? l * 12.92f : 1.055f * std::pow(l, 1 / 2.4f) - .055f; }
// Draws `model` into the tile at (ox, oy) of size s, turned by yaw around Y; [lo, hi] (y) is the framed height band.
void Draw(const ModelAsset& model, float yaw, float frameLo, float frameHi, float centreX, float centreZ, int ox, int oy, int s, int W, std::vector<std::uint8_t>& rgb, std::vector<float>& depth) {
 const float scale = float(s) * .94f / (frameHi - frameLo), cy = (frameLo + frameHi) * .5f, sy = std::sin(yaw), cyaw = std::cos(yaw); const float light[3] = {-.45f, .62f, .64f};
 for (auto& object : model.objects) {
  const auto& mesh = model.meshes[object.mesh]; const auto& m = model.materials[object.material]; const float albedo[3] = {ToSrgb(m.baseColor[0]), ToSrgb(m.baseColor[1]), ToSrgb(m.baseColor[2])};
  std::vector<std::array<float, 6>> p(mesh.vertices.size());
  for (size_t i = 0; i < p.size(); ++i) {
   const auto& v = mesh.vertices[i]; const float x = v.position[0] - centreX, z = v.position[2] - centreZ;
   const float rx = x * cyaw + z * sy, rz = -x * sy + z * cyaw, nx = v.normal[0] * cyaw + v.normal[2] * sy, nz = -v.normal[0] * sy + v.normal[2] * cyaw, ny = v.normal[1];
   const float facing = nz < 0 && m.doubleSided ? -1.f : 1.f; const float d = std::max(0.f, facing * (-nx * light[0] + ny * light[1] + nz * light[2])), rim = std::pow(1 - std::clamp(facing * nz, 0.f, 1.f), 3.f) * .2f;
   p[i] = {float(ox) + s * .5f - rx * scale, float(oy) + s * .5f - (v.position[1] - cy) * scale, rz, 0, 0, 0}; for (int c = 0; c < 3; ++c) p[i][size_t(3 + c)] = std::min(1.f, albedo[c] * (.24f + .85f * d) + rim);
  }
  for (size_t t = 0; t + 2 < mesh.indices.size(); t += 3) {
   const auto &a = p[mesh.indices[t]], &b = p[mesh.indices[t + 1]], &c = p[mesh.indices[t + 2]]; const float area = (b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0]); if (std::abs(area) < 1e-6f) continue;
   const int x0 = std::max(ox, int(std::floor(std::min({a[0], b[0], c[0]})))), x1 = std::min(ox + s - 1, int(std::ceil(std::max({a[0], b[0], c[0]}))));
   const int y0 = std::max(oy, int(std::floor(std::min({a[1], b[1], c[1]})))), y1 = std::min(oy + s - 1, int(std::ceil(std::max({a[1], b[1], c[1]}))));
   for (int y = y0; y <= y1; ++y) for (int x = x0; x <= x1; ++x) {
    const float px = x + .5f, py = y + .5f, w0 = ((b[0] - px) * (c[1] - py) - (b[1] - py) * (c[0] - px)) / area, w1 = ((c[0] - px) * (a[1] - py) - (c[1] - py) * (a[0] - px)) / area, w2 = 1 - w0 - w1;
    if (w0 < 0 || w1 < 0 || w2 < 0) continue; const float z = w0 * a[2] + w1 * b[2] + w2 * c[2]; float& stored = depth[size_t(y) * size_t(W) + size_t(x)]; if (z <= stored) continue; stored = z;
    for (int k = 0; k < 3; ++k) rgb[(size_t(y) * size_t(W) + size_t(x)) * 3 + size_t(k)] = std::uint8_t(255 * (w0 * a[size_t(3 + k)] + w1 * b[size_t(3 + k)] + w2 * c[size_t(3 + k)]));
   }
  }
 }
}
}
int main(int argc, char** argv) {
 if (argc < 2) { std::cerr << "usage: BodySheet out.png [cell] [file.e999body] [zoom head|hands|feet]\n"; return 2; }
 try {
  CharacterBuildOptions options; options.cell = argc > 2 ? std::stof(argv[2]) : .006f; const std::string zoom = argc > 4 ? argv[4] : "";
  std::vector<std::pair<std::string, HumanBody>> bodies;
  if (argc > 3 && std::string(argv[3]) != "-") bodies.push_back({argv[3], HumanBody::Load(argv[3])}); else for (auto& preset : BodyPresets()) bodies.push_back({preset.name, preset.body});
  if (argc > 5) bodies.resize(std::min(bodies.size(), size_t(std::stoi(argv[5]))));
  const int tile = 400, columns = 4, W = tile * columns, Hh = tile * int(bodies.size());
  std::vector<std::uint8_t> rgb(size_t(W) * size_t(Hh) * 3); std::vector<float> depth(size_t(W) * size_t(Hh), -1e30f);
  for (int y = 0; y < Hh; ++y) for (int x = 0; x < W; ++x) { const auto g = std::uint8_t(40 + 20 * float(y % tile) / tile); for (int k = 0; k < 3; ++k) rgb[(size_t(y) * size_t(W) + size_t(x)) * 3 + size_t(k)] = std::uint8_t(g + (x / tile % 2) * 6); }
  for (size_t row = 0; row < bodies.size(); ++row) {
   const auto build = BuildCharacter(bodies[row].second, options); const auto& s = build.skeleton;
   std::cout << bodies[row].first << ": " << build.triangles << " triangles\n"; for (auto& w : build.warnings) std::cout << "  warning " << w << '\n';
   float lo = 0, hi = s.stature + .02f, cx = 0, cz = 0;
   auto bone = [&](const char* n) { return s.bones[size_t(s.Find(n))].head; };
   if (zoom == "head") { const auto h = bone("skull"); lo = h.y - .1f; hi = h.y + .17f; cz = h.z; }
   if (zoom == "hands") { const auto h = bone("hand_R"); lo = h.y - .12f; hi = h.y + .12f; cx = h.x + .08f; cz = h.z; }
   if (zoom == "torso") { lo = bone("femur_R").y - .22f; hi = bone("T1").y + .14f; cz = bone("T8").z + .05f; }
   if (zoom == "feet") { const auto h = bone("talus_R"); lo = -.03f; hi = .25f; cx = h.x; cz = h.z + .05f; }
   const float yaws[4] = {0, 1.5707963f, 3.14159265f, .6f};
   for (int c = 0; c < columns; ++c) Draw(build.model, yaws[c], lo, hi, cx, cz, c * tile, int(row) * tile, tile, W, rgb, depth);
  }
  WritePng(argv[1], W, Hh, rgb); std::cout << "wrote " << argv[1] << '\n';
 } catch (const std::exception& e) { std::cerr << "error: " << e.what() << '\n'; return 1; }
 return 0;
}
