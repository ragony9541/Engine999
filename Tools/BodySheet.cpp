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
// Per-pixel normals: a warm key light from the upper left, a cool fill, a rim, and cavity darkening from the mesh.
void Draw(const ModelAsset& model, float yaw, float frameLo, float frameHi, float centreX, float centreZ, int ox, int oy, int s, int W, std::vector<std::uint8_t>& rgb, std::vector<float>& depth) {
 const float scale = float(s) * .94f / (frameHi - frameLo), cy = (frameLo + frameHi) * .5f, sy = std::sin(yaw), cyaw = std::cos(yaw);
 for (auto& object : model.objects) {
  const auto& mesh = model.meshes[object.mesh]; const auto& m = model.materials[object.material]; const float albedo[3] = {m.baseColor[0], m.baseColor[1], m.baseColor[2]};
  // cavity: how far each vertex sits below the mean of its neighbours (along its normal)
  std::vector<float> cavity(mesh.vertices.size(), 0.f); std::vector<int> count(mesh.vertices.size(), 0); std::vector<std::array<float, 3>> mean(mesh.vertices.size(), {0, 0, 0});
  for (size_t t = 0; t + 2 < mesh.indices.size(); t += 3) for (int a = 0; a < 3; ++a) for (int b = 0; b < 3; ++b) if (a != b) { const auto i = mesh.indices[t + size_t(a)], j = mesh.indices[t + size_t(b)]; for (int k = 0; k < 3; ++k) mean[i][size_t(k)] += mesh.vertices[j].position[size_t(k)]; ++count[i]; }
  float edge = 0; size_t edges = 0;
  for (size_t t = 0; t + 2 < mesh.indices.size() && edges < 2000; t += 3, ++edges) { const auto& a = mesh.vertices[mesh.indices[t]].position; const auto& b = mesh.vertices[mesh.indices[t + 1]].position; edge += std::sqrt((a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) + (a[2] - b[2]) * (a[2] - b[2])); }
  edge = edges ? edge / float(edges) : .001f;
  for (size_t i = 0; i < mesh.vertices.size(); ++i) if (count[i]) { const auto& v = mesh.vertices[i]; float d = 0; for (int k = 0; k < 3; ++k) d += (mean[i][size_t(k)] / float(count[i]) - v.position[size_t(k)]) * v.normal[size_t(k)]; cavity[i] = std::clamp(d / edge * 2.5f, -1.f, 1.f); }
  struct P { float x, y, z, nx, ny, nz, cav; };
  std::vector<P> p(mesh.vertices.size());
  for (size_t i = 0; i < p.size(); ++i) {
   const auto& v = mesh.vertices[i]; const float x = v.position[0] - centreX, z = v.position[2] - centreZ;
   const float rx = x * cyaw + z * sy, rz = -x * sy + z * cyaw, nx = v.normal[0] * cyaw + v.normal[2] * sy, nz = -v.normal[0] * sy + v.normal[2] * cyaw;
   p[i] = {float(ox) + s * .5f - rx * scale, float(oy) + s * .5f - (v.position[1] - cy) * scale, rz, -nx, v.normal[1], nz, cavity[i]};
  }
  for (size_t t = 0; t + 2 < mesh.indices.size(); t += 3) {
   const auto &a = p[mesh.indices[t]], &b = p[mesh.indices[t + 1]], &c = p[mesh.indices[t + 2]]; const float area = (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x); if (std::abs(area) < 1e-9f) continue;
   const int x0 = std::max(ox, int(std::floor(std::min({a.x, b.x, c.x})))), x1 = std::min(ox + s - 1, int(std::ceil(std::max({a.x, b.x, c.x}))));
   const int y0 = std::max(oy, int(std::floor(std::min({a.y, b.y, c.y})))), y1 = std::min(oy + s - 1, int(std::ceil(std::max({a.y, b.y, c.y}))));
   for (int y = y0; y <= y1; ++y) for (int x = x0; x <= x1; ++x) {
    const float px = x + .5f, py = y + .5f, w0 = ((b.x - px) * (c.y - py) - (b.y - py) * (c.x - px)) / area, w1 = ((c.x - px) * (a.y - py) - (c.y - py) * (a.x - px)) / area, w2 = 1 - w0 - w1;
    if (w0 < 0 || w1 < 0 || w2 < 0) continue; const float z = w0 * a.z + w1 * b.z + w2 * c.z; float& stored = depth[size_t(y) * size_t(W) + size_t(x)]; if (z <= stored) continue; stored = z;
    float n[3] = {w0 * a.nx + w1 * b.nx + w2 * c.nx, w0 * a.ny + w1 * b.ny + w2 * c.ny, w0 * a.nz + w1 * b.nz + w2 * c.nz}; const float l = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]) + 1e-9f; for (auto& k : n) k /= l;
    if (n[2] < 0 && m.doubleSided) for (auto& k : n) k = -k;
    const float cav = w0 * a.cav + w1 * b.cav + w2 * c.cav, occlusion = std::clamp(1 - .9f * std::max(0.f, cav), .25f, 1.f);
    const float key[3] = {-.5f, .55f, .67f}, fill[3] = {.6f, .1f, .79f};
    const float dk = std::max(0.f, n[0] * key[0] + n[1] * key[1] + n[2] * key[2]), df = std::max(0.f, n[0] * fill[0] + n[1] * fill[1] + n[2] * fill[2]);
    const float wrap = std::max(0.f, (n[0] * key[0] + n[1] * key[1] + n[2] * key[2] + .35f) / 1.35f), rim = std::pow(1 - std::clamp(n[2], 0.f, 1.f), 4.f) * .25f;
    const float hx = key[0], hy = key[1], hz = key[2] + 1, hl = std::sqrt(hx * hx + hy * hy + hz * hz), spec = std::pow(std::max(0.f, (n[0] * hx + n[1] * hy + n[2] * hz) / hl), 40.f) * (1 - m.roughness) * .35f;
    const float lightC[3] = {1.f, .96f, .9f}, fillC[3] = {.55f, .62f, .75f};
    for (int k = 0; k < 3; ++k) {
     const float diffuse = albedo[k] * (lightC[k] * (.75f * dk + .25f * wrap) * 1.1f + fillC[k] * .35f * df + .12f) * occlusion;
     rgb[(size_t(y) * size_t(W) + size_t(x)) * 3 + size_t(k)] = std::uint8_t(255 * ToSrgb(diffuse + spec * occlusion + rim * albedo[k]));
    }
   }
  }
 }
}
}int main(int argc, char** argv) {
 if (argc < 2) { std::cerr << "usage: BodySheet out.png [cell] [file.e999body] [zoom head|hands|feet]\n"; return 2; }
 try {
  CharacterBuildOptions options; options.cell = argc > 2 ? std::stof(argv[2]) : .006f; const std::string zoom = argc > 4 ? argv[4] : ""; const bool faceZoom = zoom == "face" || zoom == "facehair" || zoom == "close"; options.headOnly = faceZoom; if (zoom != "facehair") options.parts = options.parts && !faceZoom;
  std::vector<std::pair<std::string, HumanBody>> bodies;
  if (argc > 3 && std::string(argv[3]) != "-") bodies.push_back({argv[3], HumanBody::Load(argv[3])}); else for (auto& preset : BodyPresets()) bodies.push_back({preset.name, preset.body});
  if (argc > 5) bodies.resize(std::min(bodies.size(), size_t(std::stoi(argv[5]))));
  const int tile = faceZoom ? 720 : 400, columns = faceZoom ? 3 : 4, W = tile * columns, Hh = tile * int(bodies.size());
  std::vector<std::uint8_t> rgb(size_t(W) * size_t(Hh) * 3); std::vector<float> depth(size_t(W) * size_t(Hh), -1e30f);
  for (int y = 0; y < Hh; ++y) for (int x = 0; x < W; ++x) { const auto g = std::uint8_t(40 + 20 * float(y % tile) / tile); for (int k = 0; k < 3; ++k) rgb[(size_t(y) * size_t(W) + size_t(x)) * 3 + size_t(k)] = std::uint8_t(g + (x / tile % 2) * 6); }
  for (size_t row = 0; row < bodies.size(); ++row) {
   const auto build = BuildCharacter(bodies[row].second, options); const auto& s = build.skeleton;
   std::cout << bodies[row].first << ": " << build.triangles << " triangles\n";
   float lo = 0, hi = s.stature + .02f, cx = 0, cz = 0;
   auto bone = [&](const char* n) { return s.bones[size_t(s.Find(n))].head; };
   if (zoom == "face" || zoom == "facehair") { const auto h = bone("skull"); lo = h.y - .085f; hi = h.y + .16f; cz = h.z + .03f; }
   if (zoom == "close") { const auto h = bone("skull"); lo = h.y - .03f; hi = h.y + .07f; cz = h.z + .06f; }
   if (zoom == "head") { const auto h = bone("skull"); lo = h.y - .1f; hi = h.y + .17f; cz = h.z; }
   if (zoom == "hands") { const auto h = bone("hand_R"); lo = h.y - .12f; hi = h.y + .12f; cx = h.x + .08f; cz = h.z; }
   if (zoom == "torso") { lo = bone("femur_R").y - .22f; hi = bone("T1").y + .14f; cz = bone("T8").z + .05f; }
   if (zoom == "feet") { const auto h = bone("talus_R"); lo = -.03f; hi = .25f; cx = h.x; cz = h.z + .05f; }
   float yaws[4] = {0, 1.5707963f, 3.14159265f, .6f}; if (faceZoom) { yaws[1] = .55f; yaws[2] = 1.5707963f; }
   for (int c = 0; c < columns; ++c) Draw(build.model, yaws[c], lo, hi, cx, cz, c * tile, int(row) * tile, tile, W, rgb, depth);
  }
  WritePng(argv[1], W, Hh, rgb); std::cout << "wrote " << argv[1] << '\n';
 } catch (const std::exception& e) { std::cerr << "error: " << e.what() << '\n'; return 1; }
 return 0;
}
