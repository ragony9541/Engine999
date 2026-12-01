// Development tool for the character creator: renders every built-in preset (or one .e999body) from the front, the
// side, the back and three-quarter view into one PNG contact sheet (software rasteriser, no GPU).
// Usage: BodySheet <out.png> [cell metres] [file.e999body] [zoom: head|hands|feet]
#include "Engine/assets/BodyMesh.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <cstdio>
#include <filesystem>
#include <iostream>
#include <sstream>
#include <string>
#include <unordered_map>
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
// --- base-mesh sculpt mode: loads the "body" group of an OBJ cage (quads), applies symmetric soft-brush edits from a
// text file, Catmull-Clark subdivides and renders the head. Edit lines (cage units, # comments):
//   move  x y z radius dx dy dz     soft move (mirrored to -x)
//   scale x y z radius sx sy sz     soft scale about the brush centre
//   smooth x y z radius strength    Laplacian smoothing inside the brush
using Poly = std::vector<std::uint32_t>;
struct Cage { std::vector<std::array<float, 3>> v; std::vector<Poly> f; };
Cage LoadObjBody(const std::string& path, const std::string& want = "body", const std::string& edits = "-") {
 Cage c; std::ifstream in(path); std::string line, group;
 std::vector<std::array<float, 3>> all; std::vector<Poly> faces;
 // "target file.target weight" lines in the edits file: MakeHuman sparse offsets (original vertex index, dx dy dz)
 std::vector<std::pair<std::string, float>> targets;
 if (edits != "-") { std::ifstream e(edits); std::string l; while (std::getline(e, l)) { std::istringstream s(l); std::string op, file; float w = 1; if (s >> op >> file >> w && op == "target") targets.push_back({file, w}); } }
 while (std::getline(in, line)) {
  if (line.rfind("v ", 0) == 0) { std::array<float, 3> p{}; std::sscanf(line.c_str() + 2, "%f %f %f", &p[0], &p[1], &p[2]); all.push_back(p); }
  else if (line.rfind("g ", 0) == 0) group = line.substr(2);
  else if (line.rfind("f ", 0) == 0 && group == want) { Poly p; size_t i = 2; while (i < line.size()) { while (i < line.size() && line[i] == ' ') ++i; if (i >= line.size()) break; p.push_back(std::uint32_t(std::stoul(line.substr(i))) - 1); while (i < line.size() && line[i] != ' ') ++i; } faces.push_back(p); }
 }
 const auto dir = std::filesystem::path(path).parent_path();
 for (auto& [file, w] : targets) { std::ifstream t(dir / file); std::string l; while (std::getline(t, l)) { if (l.empty() || l[0] == '#') continue; unsigned i; float d[3]; if (std::sscanf(l.c_str(), "%u %f %f %f", &i, &d[0], &d[1], &d[2]) == 4 && i < all.size()) for (int k = 0; k < 3; ++k) all[i][size_t(k)] += d[k] * w; } }
 std::vector<int> remap(all.size(), -1);
 for (auto& p : faces) for (auto& i : p) { if (remap[i] < 0) { remap[i] = int(c.v.size()); c.v.push_back(all[i]); } i = std::uint32_t(remap[i]); }
 c.f = std::move(faces); return c;
}
Cage CatmullClark(const Cage& c) {
 Cage o; const size_t nv = c.v.size(); o.v = c.v;
 auto add = [](std::array<float, 3> a, const std::array<float, 3>& b, float s) { for (int k = 0; k < 3; ++k) a[size_t(k)] += b[size_t(k)] * s; return a; };
 std::vector<std::array<float, 3>> fp(c.f.size());
 for (size_t i = 0; i < c.f.size(); ++i) { std::array<float, 3> s{}; for (auto v : c.f[i]) s = add(s, c.v[v], 1); fp[i] = add({}, s, 1.f / float(c.f[i].size())); }
 std::unordered_map<std::uint64_t, std::uint32_t> edgeIndex; std::vector<std::array<std::uint32_t, 2>> ev; std::vector<std::vector<std::uint32_t>> ef;
 auto key = [](std::uint32_t a, std::uint32_t b) { return a < b ? (std::uint64_t(a) << 32) | b : (std::uint64_t(b) << 32) | a; };
 for (size_t i = 0; i < c.f.size(); ++i) for (size_t k = 0; k < c.f[i].size(); ++k) { const auto a = c.f[i][k], b = c.f[i][(k + 1) % c.f[i].size()]; auto [it, fresh] = edgeIndex.try_emplace(key(a, b), std::uint32_t(ev.size())); if (fresh) { ev.push_back({a, b}); ef.emplace_back(); } ef[it->second].push_back(std::uint32_t(i)); }
 std::vector<std::array<float, 3>> ep(ev.size()); std::vector<char> boundaryV(nv, 0);
 for (size_t e = 0; e < ev.size(); ++e) {
  auto mid = add(add({}, c.v[ev[e][0]], .5f), c.v[ev[e][1]], .5f);
  if (ef[e].size() == 2) { std::array<float, 3> s = add(add({}, c.v[ev[e][0]], .25f), c.v[ev[e][1]], .25f); s = add(s, fp[ef[e][0]], .25f); ep[e] = add(s, fp[ef[e][1]], .25f); } else { ep[e] = mid; boundaryV[ev[e][0]] = boundaryV[ev[e][1]] = 1; }
 }
 std::vector<std::array<float, 3>> F(nv), R(nv), B(nv); std::vector<int> nF(nv), nE(nv), nB(nv);
 for (size_t i = 0; i < c.f.size(); ++i) for (auto v : c.f[i]) { F[v] = add(F[v], fp[i], 1); ++nF[v]; }
 for (size_t e = 0; e < ev.size(); ++e) { const auto mid = add(add({}, c.v[ev[e][0]], .5f), c.v[ev[e][1]], .5f); for (auto v : ev[e]) { R[v] = add(R[v], mid, 1); ++nE[v]; if (ef[e].size() != 2) { B[v] = add(B[v], mid, 1); ++nB[v]; } } }
 for (size_t v = 0; v < nv; ++v) {
  if (boundaryV[v]) { if (nB[v] == 2) o.v[v] = add(add({}, c.v[v], .5f), B[v], .25f); continue; }
  const float n = float(nF[v]); if (nF[v] < 3) continue; std::array<float, 3> p = add({}, F[v], 1 / (n * n)); p = add(p, R[v], 2 / (n * float(nE[v]))); o.v[v] = add(p, c.v[v], (n - 3) / n);
 }
 const auto fBase = std::uint32_t(o.v.size()); o.v.insert(o.v.end(), fp.begin(), fp.end()); const auto eBase = std::uint32_t(o.v.size()); o.v.insert(o.v.end(), ep.begin(), ep.end());
 for (size_t i = 0; i < c.f.size(); ++i) { const auto& p = c.f[i]; const size_t n = p.size(); for (size_t k = 0; k < n; ++k) { const auto prev = p[(k + n - 1) % n], cur = p[k], next = p[(k + 1) % n]; o.f.push_back({cur, eBase + edgeIndex[key(cur, next)], fBase + std::uint32_t(i), eBase + edgeIndex[key(prev, cur)]}); } }
 return o;
}
void Sculpt(Cage& c, const std::string& path) {
 std::ifstream in(path); std::string line;
 std::vector<std::vector<std::uint32_t>> nbr(c.v.size());
 for (auto& p : c.f) for (size_t k = 0; k < p.size(); ++k) { nbr[p[k]].push_back(p[(k + 1) % p.size()]); nbr[p[k]].push_back(p[(k + p.size() - 1) % p.size()]); }
 while (std::getline(in, line)) {
  const auto hash = line.find('#'); if (hash != std::string::npos) line.resize(hash);
  std::istringstream s(line); std::string op; float x, y, z, r, a = 0, b = 0, d = 0; if (!(s >> op >> x >> y >> z >> r)) continue; s >> a >> b >> d;
  for (int side = 0; side < (x == 0 ? 1 : 2); ++side) {
   const float cx = side ? -x : x, sa = side ? -1.f : 1.f; const auto old = c.v;
   for (size_t i = 0; i < c.v.size(); ++i) {
    auto& p = c.v[i]; const float dx = old[i][0] - cx, dy = old[i][1] - y, dz = old[i][2] - z, t = (dx * dx + dy * dy + dz * dz) / (r * r); if (t >= 1) continue;
    const float w = (1 - t) * (1 - t) * (1 - t);
    if (op == "move") { p[0] += sa * a * w; p[1] += b * w; p[2] += d * w; }
    else if (op == "scale") { p[0] += dx * (a - 1) * w; p[1] += dy * (b - 1) * w; p[2] += dz * (d - 1) * w; }
    else if (op == "smooth" && !nbr[i].empty()) { std::array<float, 3> m{}; for (auto j : nbr[i]) for (int k = 0; k < 3; ++k) m[size_t(k)] += old[j][size_t(k)]; for (int k = 0; k < 3; ++k) p[size_t(k)] += (m[size_t(k)] / float(nbr[i].size()) - old[i][size_t(k)]) * a * w; }
   }
  }
 }
}
void AppendCage(ModelAsset& m, const Cage& c, float metres, std::array<float, 3> colour, float roughness) {
 AssetMesh mesh; mesh.vertices.resize(c.v.size());
 for (size_t i = 0; i < c.v.size(); ++i) for (int k = 0; k < 3; ++k) mesh.vertices[i].position[size_t(k)] = c.v[i][size_t(k)] * metres;
 std::vector<std::array<float, 3>> n(c.v.size());
 for (auto& p : c.f) for (size_t k = 1; k + 1 < p.size(); ++k) {
  mesh.indices.insert(mesh.indices.end(), {p[0], p[k], p[k + 1]});
  const auto &a = c.v[p[0]], &b = c.v[p[k]], &d = c.v[p[k + 1]]; const float u[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]}, v[3] = {d[0] - a[0], d[1] - a[1], d[2] - a[2]};
  const float cr[3] = {u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0]}; for (auto i : {p[0], p[k], p[k + 1]}) for (int j = 0; j < 3; ++j) n[i][size_t(j)] += cr[j];
 }
 for (size_t i = 0; i < n.size(); ++i) { const float l = std::sqrt(n[i][0] * n[i][0] + n[i][1] * n[i][1] + n[i][2] * n[i][2]) + 1e-12f; for (int k = 0; k < 3; ++k) mesh.vertices[i].normal[size_t(k)] = n[i][size_t(k)] / l; }
 AssetMaterial mat; mat.baseColor = {colour[0], colour[1], colour[2], 1}; mat.roughness = roughness; AssetObject o; o.mesh = std::uint32_t(m.meshes.size()); o.material = std::uint32_t(m.materials.size()); m.meshes.push_back(std::move(mesh)); m.materials.push_back(mat); m.objects.push_back(o);
}
int RunObj(int argc, char** argv) {
 // BodySheet out.png obj base.obj [edits.txt|-] [levels] [view: face|close|body]
 const std::string edits = argc > 4 ? argv[4] : "-"; Cage cage = LoadObjBody(argv[3], "body", edits); if (argc > 4 && std::string(argv[4]) != "-") Sculpt(cage, argv[4]);
 const int levels = argc > 5 ? std::stoi(argv[5]) : 2; for (int i = 0; i < levels; ++i) cage = CatmullClark(cage);
 const std::string view = argc > 6 ? argv[6] : "face";
 const float metres = .1f; ModelAsset model; AppendCage(model, cage, metres, {.8f, .6f, .5f}, .55f);
 for (const char* eye : {"helper-l-eye", "helper-r-eye"}) {
  Cage e = LoadObjBody(argv[3], eye, edits); if (e.f.empty()) continue; if (argc > 4 && std::string(argv[4]) != "-") Sculpt(e, argv[4]); for (int i = 0; i < 2; ++i) e = CatmullClark(e);
  std::array<float, 3> c{}; for (auto& v : e.v) for (int k = 0; k < 3; ++k) c[size_t(k)] += v[size_t(k)] / float(e.v.size());
  Cage part[3]; for (auto& p : part) p.v = e.v;
  for (auto& f : e.f) { std::array<float, 3> m{}; for (auto i : f) for (int k = 0; k < 3; ++k) m[size_t(k)] += (e.v[i][size_t(k)] - c[size_t(k)]) / float(f.size()); const float l = std::sqrt(m[0] * m[0] + m[1] * m[1] + m[2] * m[2]) + 1e-9f, cz = m[2] / l; part[cz > .965f ? 2 : cz > .86f ? 1 : 0].f.push_back(f); }
  AppendCage(model, part[0], metres, {.85f, .83f, .8f}, .2f); AppendCage(model, part[1], metres, {.22f, .12f, .07f}, .15f); AppendCage(model, part[2], metres, {.02f, .02f, .02f}, .1f);
 }
 float top = -1e9f; for (auto& v : cage.v) top = std::max(top, v[1] * metres);
 float zFront = -1e9f; for (auto& v : cage.v) if (v[1] * metres > top - .25f) zFront = std::max(zFront, v[2] * metres);
 float lo = top - .25f, hi = top + .01f, cz = zFront - .09f;
 if (view == "close") { lo = top - .2f; hi = top - .08f; cz = zFront - .04f; }
 if (view == "body") { lo = 0; hi = top + .02f; for (auto& v : cage.v) lo = std::min(lo, v[1] * metres); cz = 0; }
 const int tile = 720, columns = 3, W = tile * columns, H = tile;
 std::vector<std::uint8_t> rgb(size_t(W) * size_t(H) * 3); std::vector<float> depth(size_t(W) * size_t(H), -1e30f);
 for (int y = 0; y < H; ++y) for (int x = 0; x < W; ++x) { const auto g = std::uint8_t(40 + 20 * float(y) / H); for (int k = 0; k < 3; ++k) rgb[(size_t(y) * size_t(W) + size_t(x)) * 3 + size_t(k)] = std::uint8_t(g + (x / tile % 2) * 6); }
 const float yaws[3] = {0, .55f, 1.5707963f}; for (int c = 0; c < 3; ++c) Draw(model, yaws[c], lo, hi, 0, cz, c * tile, 0, tile, W, rgb, depth);
 std::cout << cage.v.size() << " vertices, top " << top << " m, front z " << zFront << '\n';
 WritePng(argv[1], W, H, rgb); return 0;
}
}int main(int argc, char** argv) {
 if (argc < 2) { std::cerr << "usage: BodySheet out.png [cell] [file.e999body] [zoom head|hands|feet]\n"; return 2; }
 try {
  if (argc > 3 && std::string(argv[2]) == "obj") return RunObj(argc, argv);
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
