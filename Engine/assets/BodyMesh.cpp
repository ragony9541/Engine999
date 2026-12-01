#include "BodyMesh.h"
#include <DirectXMath.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <execution>
#include <fstream>
#include <functional>
#include <iomanip>
#include <map>
#include <memory>
#include <numeric>
#include <set>
#include <sstream>
#include <stdexcept>
namespace e999 {
namespace {
[[noreturn]] void Fail(const std::string& message) { throw std::runtime_error("Character: " + message); }
struct V { float x = 0, y = 0, z = 0; };
V operator+(V a, V b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
V operator-(V a, V b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
V operator*(V a, float s) { return {a.x * s, a.y * s, a.z * s}; }
float Dot(V a, V b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
V Cross(V a, V b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
float Len(V a) { return std::sqrt(Dot(a, a)); }
V Norm(V a, V fallback = {0, 1, 0}) { const float l = Len(a); return l > 1e-12f ? a * (1 / l) : fallback; }
V Lerp(V a, V b, float t) { return a + (b - a) * t; }
V FromX(const DirectX::XMFLOAT3& p) { return {p.x, p.y, p.z}; }
V FromA(const std::array<float, 3>& p) { return {p[0], p[1], p[2]}; }
std::array<float, 3> ToA(V p) { return {p.x, p.y, p.z}; }
float Sign(float v) { return v < 0 ? -1.f : v > 0 ? 1.f : 0.f; }
float SrgbToLinear(float s) { s = std::clamp(s, 0.f, 1.f); return s <= .04045f ? s / 12.92f : std::pow((s + .055f) / 1.055f, 2.4f); }
std::array<float, 4> Linear(std::array<float, 3> srgb) { return {SrgbToLinear(srgb[0]), SrgbToLinear(srgb[1]), SrgbToLinear(srgb[2]), 1}; }

// ---- Implicit anatomy ----------------------------------------------------------------------------------------------
// A mass: a round cone (tapered capsule, optionally squashed across `depth`) or an ellipsoid; added with a smooth
// union of width k, or carved out (smooth subtraction) when `carve` is set.
struct Mass {
 bool ellipsoid = false, carve = false; float k = .01f;
 V a, b; float ra = 0, rb = 0; V depth{0, 0, 1}; float depthScale = 1; // cone
 V c, axis[3]{{1, 0, 0}, {0, 1, 0}, {0, 0, 1}}; float r[3]{}; // ellipsoid
 V lo, hi, coreLo, coreHi; // evaluated bounds (wide blend margin) and where the surface can be
 std::function<float(V)> field; // a designed surface (the head) instead of a primitive; bounds are set by the caller
};
float RoundCone(V p, V a, V b, float r1, float r2) { // after Inigo Quilez
 const V ba = b - a; const float l2 = Dot(ba, ba), rr = r1 - r2, a2 = l2 - rr * rr, il2 = 1 / l2;
 const V pa = p - a; const float y = Dot(pa, ba), z = y - l2; const V xv = pa * l2 - ba * y; const float x2 = Dot(xv, xv), y2 = y * y * l2, z2 = z * z * l2;
 const float k = Sign(rr) * rr * rr * x2;
 if (Sign(z) * a2 * z2 > k) return std::sqrt(x2 + z2) * il2 - r2;
 if (Sign(y) * a2 * y2 < k) return std::sqrt(x2 + y2) * il2 - r1;
 return (std::sqrt(x2 * a2 * il2) + y * rr) * il2 - r1;
}
float Distance(const Mass& m, V p) {
 if (m.field) return m.field(p);
 if (m.ellipsoid) {
  const V q = p - m.c; const float l[3] = {Dot(q, m.axis[0]) / m.r[0], Dot(q, m.axis[1]) / m.r[1], Dot(q, m.axis[2]) / m.r[2]};
  const float k0 = std::sqrt(l[0] * l[0] + l[1] * l[1] + l[2] * l[2]);
  const float k1 = std::sqrt(l[0] * l[0] / (m.r[0] * m.r[0]) + l[1] * l[1] / (m.r[1] * m.r[1]) + l[2] * l[2] / (m.r[2] * m.r[2]));
  return k1 > 1e-9f ? k0 * (k0 - 1) / k1 : -std::min({m.r[0], m.r[1], m.r[2]});
 }
 V q = p; if (m.depthScale != 1) { const float s = Dot(p - m.a, m.depth); q = p - m.depth * (s * (1 - 1 / m.depthScale)); }
 return RoundCone(q, m.a, m.b, m.ra, m.rb) * std::min(1.f, m.depthScale);
}
float SmoothMin(float a, float b, float k) { const float h = std::max(k - std::abs(a - b), 0.f) / k; return std::min(a, b) - h * h * k * .25f; }
float SmoothMax(float a, float b, float k) { return -SmoothMin(-a, -b, k); }
void Bound(Mass& m) {
 // The approximate distances under-estimate away from the surface, so the evaluated box keeps a wide margin (a tight
 // box leaves straight seams where the blend is cut off); the surface itself stays within radius + k.
 const float e = 3 * m.k + .02f, core = m.k + .004f;
 if (m.ellipsoid) { const float r = std::max({m.r[0], m.r[1], m.r[2]}); m.lo = m.c - V{r + e, r + e, r + e}; m.hi = m.c + V{r + e, r + e, r + e}; m.coreLo = m.c - V{r + core, r + core, r + core}; m.coreHi = m.c + V{r + core, r + core, r + core}; }
 else {
  const float r = std::max(m.ra, m.rb) * std::max(1.f, m.depthScale); const V lo{std::min(m.a.x, m.b.x) - r, std::min(m.a.y, m.b.y) - r, std::min(m.a.z, m.b.z) - r}, hi{std::max(m.a.x, m.b.x) + r, std::max(m.a.y, m.b.y) + r, std::max(m.a.z, m.b.z) + r};
  m.lo = lo - V{e, e, e}; m.hi = hi + V{e, e, e}; m.coreLo = lo - V{core, core, core}; m.coreHi = hi + V{core, core, core};
 }
}
Mass Cone(V a, V b, float ra, float rb, float k, float depthScale = 1, V depth = {0, 0, 1}) {
 Mass m; m.a = a; m.b = b; m.k = k; const float length = Len(b - a);
 // keep the radii difference below the length (round-cone validity)
 if (length < 1e-5f) m.b = a + V{0, 1e-5f, 0};
 const float limit = std::max(Len(m.b - m.a) * .98f, 1e-6f); if (std::abs(ra - rb) > limit) { if (ra > rb) rb = ra - limit; else ra = rb - limit; }
 m.ra = ra; m.rb = rb; m.depthScale = depthScale;
 const V axis = Norm(m.b - m.a); m.depth = Norm(depth - axis * Dot(depth, axis), Norm(Cross(axis, {1, 0, 0}), {0, 0, 1})); Bound(m); return m;
}
Mass Ellipsoid(V c, V r, float k, V x = {1, 0, 0}, V y = {0, 1, 0}) {
 Mass m; m.ellipsoid = true; m.c = c; m.k = k; m.r[0] = std::max(r.x, 1e-4f); m.r[1] = std::max(r.y, 1e-4f); m.r[2] = std::max(r.z, 1e-4f);
 m.axis[0] = Norm(x); m.axis[1] = Norm(y - m.axis[0] * Dot(y, m.axis[0])); m.axis[2] = Cross(m.axis[0], m.axis[1]); Bound(m); return m;
}
Mass Carve(Mass m) { m.carve = true; return m; }

struct Grid {
 V origin; float cell = .01f; int nx = 0, ny = 0, nz = 0; std::vector<float> d;
 size_t Index(int i, int j, int k) const { return (size_t(k) * size_t(ny) + size_t(j)) * size_t(nx) + size_t(i); }
 V Point(int i, int j, int k) const { return origin + V{i * cell, j * cell, k * cell}; }
 float At(int i, int j, int k) const { return d[Index(std::clamp(i, 0, nx - 1), std::clamp(j, 0, ny - 1), std::clamp(k, 0, nz - 1))]; }
 float Sample(V p) const {
  const V g = (p - origin) * (1 / cell); const int i = int(std::floor(g.x)), j = int(std::floor(g.y)), k = int(std::floor(g.z)); const float fx = g.x - i, fy = g.y - j, fz = g.z - k;
  auto lerp = [](float a, float b, float t) { return a + (b - a) * t; };
  return lerp(lerp(lerp(At(i, j, k), At(i + 1, j, k), fx), lerp(At(i, j + 1, k), At(i + 1, j + 1, k), fx), fy),
              lerp(lerp(At(i, j, k + 1), At(i + 1, j, k + 1), fx), lerp(At(i, j + 1, k + 1), At(i + 1, j + 1, k + 1), fx), fy), fz);
 }
 V Gradient(V p) const { const float h = cell * .5f; return {Sample(p + V{h, 0, 0}) - Sample(p - V{h, 0, 0}), Sample(p + V{0, h, 0}) - Sample(p - V{0, h, 0}), Sample(p + V{0, 0, h}) - Sample(p - V{0, 0, h})}; }
};
Grid Evaluate(const std::vector<Mass>& masses, V lo, V hi, float cell) {
 Grid grid; grid.cell = cell; grid.origin = lo - V{cell * 2, cell * 2, cell * 2};
 grid.nx = int(std::ceil((hi.x - lo.x) / cell)) + 5; grid.ny = int(std::ceil((hi.y - lo.y) / cell)) + 5; grid.nz = int(std::ceil((hi.z - lo.z) / cell)) + 5;
 if (size_t(grid.nx) * size_t(grid.ny) * size_t(grid.nz) > 64ull * 1024 * 1024) Fail("surface grid too large; use a coarser cell");
 grid.d.assign(size_t(grid.nx) * size_t(grid.ny) * size_t(grid.nz), 1.f);
 for (int pass = 0; pass < 2; ++pass) for (auto& m : masses) {
  if (m.carve != (pass == 1)) continue; // add every mass first, then carve
  const int i0 = std::max(0, int((m.lo.x - grid.origin.x) / cell)), i1 = std::min(grid.nx - 1, int((m.hi.x - grid.origin.x) / cell) + 1);
  const int j0 = std::max(0, int((m.lo.y - grid.origin.y) / cell)), j1 = std::min(grid.ny - 1, int((m.hi.y - grid.origin.y) / cell) + 1);
  const int k0 = std::max(0, int((m.lo.z - grid.origin.z) / cell)), k1 = std::min(grid.nz - 1, int((m.hi.z - grid.origin.z) / cell) + 1);
  if (i0 > i1 || j0 > j1 || k0 > k1) continue;
  std::vector<int> slices(size_t(k1 - k0 + 1)); std::iota(slices.begin(), slices.end(), k0);
  std::for_each(std::execution::par, slices.begin(), slices.end(), [&](int k) {
   for (int j = j0; j <= j1; ++j) for (int i = i0; i <= i1; ++i) {
    float& value = grid.d[grid.Index(i, j, k)]; const float distance = Distance(m, grid.Point(i, j, k));
    value = m.carve ? SmoothMax(value, -distance, m.k) : SmoothMin(value, distance, m.k);
   }
  });
 }
 return grid;
}
float EvaluateAt(const std::vector<Mass>& masses, V p) { // the same composition as Evaluate, at one point
 float value = 1.f;
 for (int pass = 0; pass < 2; ++pass) for (auto& m : masses) {
  if (m.carve != (pass == 1) || p.x < m.lo.x || p.y < m.lo.y || p.z < m.lo.z || p.x > m.hi.x || p.y > m.hi.y || p.z > m.hi.z) continue;
  const float d = Distance(m, p); value = m.carve ? SmoothMax(value, -d, m.k) : SmoothMin(value, d, m.k);
 }
 return value;
}
// Surface nets: one vertex per sign-changing cell (mean of its edge crossings, then projected onto the surface), one
// quad per sign-changing grid edge. Triangles wind so that cross(b - a, c - a) points outward (E999 convention).
void Polygonise(const Grid& g, std::vector<V>& positions, std::vector<V>& normals, std::vector<std::uint32_t>& indices, const std::function<float(V)>& exact = {}) {
 std::vector<int> vertexOf(g.d.size(), -1);
 static const int corner[8][3] = {{0, 0, 0}, {1, 0, 0}, {0, 1, 0}, {1, 1, 0}, {0, 0, 1}, {1, 0, 1}, {0, 1, 1}, {1, 1, 1}};
 static const int edges[12][2] = {{0, 1}, {2, 3}, {4, 5}, {6, 7}, {0, 2}, {1, 3}, {4, 6}, {5, 7}, {0, 4}, {1, 5}, {2, 6}, {3, 7}};
 for (int k = 0; k + 1 < g.nz; ++k) for (int j = 0; j + 1 < g.ny; ++j) for (int i = 0; i + 1 < g.nx; ++i) {
  float v[8]; int mask = 0;
  for (int c = 0; c < 8; ++c) { v[c] = g.d[g.Index(i + corner[c][0], j + corner[c][1], k + corner[c][2])]; if (v[c] < 0) mask |= 1 << c; }
  if (mask == 0 || mask == 255) continue;
  V sum; int count = 0;
  for (auto& e : edges) {
   const float a = v[e[0]], b = v[e[1]]; if ((a < 0) == (b < 0)) continue;
   const float t = a / (a - b); const V pa{float(corner[e[0]][0]), float(corner[e[0]][1]), float(corner[e[0]][2])}, pb{float(corner[e[1]][0]), float(corner[e[1]][1]), float(corner[e[1]][2])};
   sum = sum + Lerp(pa, pb, t); ++count;
  }
  vertexOf[g.Index(i, j, k)] = int(positions.size()); positions.push_back(g.Point(i, j, k) + sum * (g.cell / float(count)));
 }
 // project onto the zero set (two Newton steps on the trilinear field), normals from the field gradient
 normals.resize(positions.size());
 std::vector<size_t> order(positions.size()); std::iota(order.begin(), order.end(), size_t(0));
 std::for_each(std::execution::par, order.begin(), order.end(), [&](size_t n) {
  V p = positions[n]; const V start = p;
  for (int step = 0; step < 2; ++step) { const V grad = g.Gradient(p) * (1 / g.cell); const float gg = Dot(grad, grad); if (gg < 1e-8f) break; p = p - grad * (g.Sample(p) / gg); }
  if (Len(p - start) < g.cell) positions[n] = p; // keep the cell vertex when the projection runs away
  normals[n] = Norm(g.Gradient(positions[n]));
  if (exact) { // refine on the exact field: the trilinear gradient is only C0 across cells (shading terraces)
   const float h = g.cell * .15f;
   auto grad = [&](V q) { return V{exact(q + V{h, 0, 0}) - exact(q - V{h, 0, 0}), exact(q + V{0, h, 0}) - exact(q - V{0, h, 0}), exact(q + V{0, 0, h}) - exact(q - V{0, 0, h})} * (.5f / h); };
   V q = positions[n]; const V before = q;
   for (int step = 0; step < 3; ++step) { const V gr = grad(q); const float gg = Dot(gr, gr); if (gg < 1e-10f) break; q = q - gr * (exact(q) / gg); }
   if (Len(q - before) < g.cell * .75f) positions[n] = q;
   const V gr = grad(positions[n]); if (Dot(gr, gr) > 1e-12f) normals[n] = Norm(gr);
  }
 });
 for (int k = 1; k + 1 < g.nz; ++k) for (int j = 1; j + 1 < g.ny; ++j) for (int i = 1; i + 1 < g.nx; ++i) {
  const float here = g.d[g.Index(i, j, k)];
  for (int axis = 0; axis < 3; ++axis) {
   const int di = axis == 0, dj = axis == 1, dk = axis == 2; const float there = g.d[g.Index(i + di, j + dj, k + dk)];
   if ((here < 0) == (there < 0)) continue;
   // the four cells around the edge (i,j,k) -> +axis
   int quad[4];
   if (axis == 0) { quad[0] = vertexOf[g.Index(i, j, k)]; quad[1] = vertexOf[g.Index(i, j - 1, k)]; quad[2] = vertexOf[g.Index(i, j - 1, k - 1)]; quad[3] = vertexOf[g.Index(i, j, k - 1)]; }
   else if (axis == 1) { quad[0] = vertexOf[g.Index(i, j, k)]; quad[1] = vertexOf[g.Index(i, j, k - 1)]; quad[2] = vertexOf[g.Index(i - 1, j, k - 1)]; quad[3] = vertexOf[g.Index(i - 1, j, k)]; }
   else { quad[0] = vertexOf[g.Index(i, j, k)]; quad[1] = vertexOf[g.Index(i - 1, j, k)]; quad[2] = vertexOf[g.Index(i - 1, j - 1, k)]; quad[3] = vertexOf[g.Index(i, j - 1, k)]; }
   if (quad[0] < 0 || quad[1] < 0 || quad[2] < 0 || quad[3] < 0) continue;
   const V outward{float(di), float(dj), float(dk)}; const V dir = here < 0 ? outward : outward * -1;
   const V& p0 = positions[size_t(quad[0])]; const V& p1 = positions[size_t(quad[1])]; const V& p2 = positions[size_t(quad[2])];
   if (Dot(Cross(p1 - p0, p2 - p0), dir) < 0) std::swap(quad[1], quad[3]);
   const bool diagonal02 = Len(p2 - p0) <= Len(positions[size_t(quad[1])] - positions[size_t(quad[3])]);
   if (diagonal02) indices.insert(indices.end(), {std::uint32_t(quad[0]), std::uint32_t(quad[1]), std::uint32_t(quad[2]), std::uint32_t(quad[0]), std::uint32_t(quad[2]), std::uint32_t(quad[3])});
   else indices.insert(indices.end(), {std::uint32_t(quad[0]), std::uint32_t(quad[1]), std::uint32_t(quad[3]), std::uint32_t(quad[1]), std::uint32_t(quad[2]), std::uint32_t(quad[3])});
  }
 }
}

// Everything the sculpting and the part regions need, from the skeleton and the values.
struct HeadDesign;
struct Anatomy {
 const BodySkeleton& s; const HumanBody& body; float H, u; // stature; head unit (stature x head size)
 V P(const std::string& n) const { const int i = s.Find(n); if (i < 0) Fail("internal: bone " + n); return FromX(s.bones[size_t(i)].head); }
 V T(const std::string& n) const { const int i = s.Find(n); if (i < 0) Fail("internal: bone " + n); return FromX(s.bones[size_t(i)].tail); }
 float v(const char* key) const { return body.Value(key); }
 V craniumCenter, craniumRadii, skullJoint, ribFront; float hipY = 0, waistY = 0, backZ = 0;
 std::shared_ptr<const HeadDesign> head; // set after construction (DesignHead)
};
Anatomy MakeAnatomy(const BodySkeleton& s, const HumanBody& body) {
 Anatomy a{s, body, s.stature, s.stature * body.Value("head")};
 a.skullJoint = a.P("skull"); a.craniumCenter = a.skullJoint + V{0, .046f * a.u, .006f * a.u}; a.craniumRadii = {.044f * a.u, .048f * a.u, .054f * a.u};
 a.hipY = a.P("pelvis").y; a.waistY = a.P("L3").y; a.backZ = a.P("T8").z - .03f * a.H; return a;
}

// ---- Head ------------------------------------------------------------------------------------------------------------
// The head is designed rather than assembled from masses. Units are millimetres on a 205 mm head (chin to vertex) with
// the origin at the skull joint, Y up, Z forward; the design scales with the head size.
//  - Base: horizontal sections lofted along Y. Each section is two superellipse halves around the point of greatest
//    width (front profile, back profile, half width, the depth of the widest point, squareness of each half).
//  - Detail: displacement along the surface normal on the front (brow, temples, orbits, nose with alae, philtrum,
//    lips with the cupid's bow, mouth corners, chin, cheeks, jaw border).
//  - Eyelids: shells over the eyeballs with almond openings (canthal tilt, double-lid crease, lower-lid fullness).
struct Key { float y, v; };
struct Curve {
 std::vector<Key> k; // ascending y
 std::vector<float> dense; float denseLo = 0, step = .5f; // optional Gaussian-smoothed resampling (no shading bands at the keys)
 explicit Curve(std::vector<Key> keys = {}, float smooth = 0) : k(std::move(keys)) {
  std::sort(k.begin(), k.end(), [](const Key& a, const Key& b) { return a.y < b.y; });
  if (smooth > 0 && k.size() > 1) {
   denseLo = k.front().y - 3 * smooth; const int n = int((k.back().y + 3 * smooth - denseLo) / step) + 1; std::vector<float> raw(static_cast<size_t>(n));
   for (int i = 0; i < n; ++i) raw[size_t(i)] = Hermite(denseLo + i * step);
   const int r = int(3 * smooth / step); std::vector<float> w(size_t(2 * r + 1)); float total = 0;
   for (int i = -r; i <= r; ++i) total += w[size_t(i + r)] = std::exp(-.5f * (i * step / smooth) * (i * step / smooth));
   dense.resize(size_t(n));
   for (int i = 0; i < n; ++i) { float s = 0; for (int j = -r; j <= r; ++j) s += w[size_t(j + r)] * raw[size_t(std::clamp(i + j, 0, n - 1))]; dense[size_t(i)] = s / total; }
  }
 }
 float Hermite(float y) const {
  if (k.empty()) return 0; if (y <= k.front().y) return k.front().v; if (y >= k.back().y) return k.back().v;
  size_t i = 1; while (k[i].y < y) ++i;
  auto slope = [&](size_t j) { // non-uniform Catmull-Rom, zero at local extrema (no overshoot)
   if (j == 0 || j + 1 == k.size()) return 0.f;
   const float a = (k[j].v - k[j - 1].v) / (k[j].y - k[j - 1].y), b = (k[j + 1].v - k[j].v) / (k[j + 1].y - k[j].y);
   if (a * b <= 0) return 0.f; return (k[j + 1].v - k[j - 1].v) / (k[j + 1].y - k[j - 1].y);
  };
  const Key &a = k[i - 1], &b = k[i]; const float h = b.y - a.y, t = (y - a.y) / h, t2 = t * t, t3 = t2 * t;
  return (2 * t3 - 3 * t2 + 1) * a.v + (t3 - 2 * t2 + t) * slope(i - 1) * h + (-2 * t3 + 3 * t2) * b.v + (t3 - t2) * slope(i) * h;
 }
 float operator()(float y) const {
  if (dense.empty()) return Hermite(y);
  const float g = std::clamp((y - denseLo) / step, 0.f, float(dense.size() - 1)); const size_t i = std::min(size_t(g), dense.size() - 2); const float f = g - float(i);
  const float p0 = dense[i > 0 ? i - 1 : 0], p1 = dense[i], p2 = dense[i + 1], p3 = dense[std::min(i + 2, dense.size() - 1)]; // uniform Catmull-Rom (C1)
  return p1 + .5f * f * (p2 - p0 + f * (2 * p0 - 5 * p1 + 4 * p2 - p3 + f * (3 * (p1 - p2) + p3 - p0)));
 }
};
float Smooth01(float t) { t = std::clamp(t, 0.f, 1.f); return t * t * (3 - 2 * t); }
float Bump(float dx, float dy, float rx, float ry) { const float d2 = (dx / rx) * (dx / rx) + (dy / ry) * (dy / ry); return d2 >= 1 ? 0 : (1 - d2) * (1 - d2) * (1 - d2); } // C2 at the rim (no shading lines)
float Ridge(float d, float w) { const float t = d / w; return t * t >= 1 ? 0 : (1 - t * t) * (1 - t * t) * (1 - t * t); }
float SegmentDistance2(float px, float py, float ax, float ay, float bx, float by) {
 const float vx = bx - ax, vy = by - ay, t = std::clamp(((px - ax) * vx + (py - ay) * vy) / std::max(vx * vx + vy * vy, 1e-9f), 0.f, 1.f);
 const float dx = px - ax - vx * t, dy = py - ay - vy * t; return std::sqrt(dx * dx + dy * dy);
}
struct HeadDesign {
 float mm = .001f; V J; // metres per design millimetre; skull joint (metres)
 Curve zf, zb, w, zw, nf, nb; float yTop = 142, yBottom = -95;
 V eye[2]; float eyeRadius = 11.9f; // design mm
 Curve noseZ, noseW; float noseTopY = 56, alaX = 11.5f, alaR = 6.4f;
 float mouthHalf = 23.5f, stomionY = -20.5f, lipScale = 1, upperBorder = 7, lowerBorder = 4;
 Curve upperLip, lowerLip, chinMid, upperSkin; float chinScale = 1, chinWidth = 16;
 V nostril{5.4f, 6, 103.5f}, nostrilR{3.4f, 1.9f, 1.3f};
 float brow = 1.5f, glabella = 1, apple = 2.5f, zygoma = 1.5f, aegyo = 1.1f, crease = 1, sex = 0;
 struct Section { float zf, zb, w, zw, nf, nb; };
 Section At(float y) const { return {zf(y), zb(y), std::max(w(y), .3f), zw(y), nf(y), nb(y)}; }
 static float Level(const Section& s, float x, float z, float& r) {
  x = std::abs(x); z -= s.zw; const float D = std::max(z >= 0 ? s.zf - s.zw : s.zw - s.zb, .3f), n = z >= 0 ? s.nf : s.nb;
  r = std::sqrt(x * x + z * z); return std::pow(std::pow(x / s.w, n) + std::pow(std::abs(z) / D, n), 1 / n);
 }
 float Base(V q, const Section& s) const {
  const float y = std::clamp(q.y, yBottom, yTop); float r = 0; const float L = Level(s, q.x, q.z, r);
  if (L < 1e-5f) return -std::min(s.w, s.zf - s.zw);
  float f = r * (1 - 1 / L);
  // the section distance is horizontal: divide by the slope of the surface along Y
  float r0 = 0, r1 = 0; const float L0 = Level(At(y - 1), q.x, q.z, r0), L1 = Level(At(y + 1), q.x, q.z, r1);
  const float slope = (r1 / std::max(L1, 1e-5f) - r0 / std::max(L0, 1e-5f)) * .5f; f /= std::sqrt(1 + slope * slope);
  return std::max({f, q.y - yTop, yBottom - q.y});
 }
 // Lid opening for one eye: local x along the lateral direction, y up (mm from the eye centre).
 void Lids(float x, float& upper, float& lower, float& t) const {
  const float s = eyeRadius / 11.9f, mx = -12 * s, lx = 14.4f * s, my = -1.3f * s, ly = 1.1f * s;
  t = std::clamp((x - mx) / (lx - mx), 0.f, 1.f); const float base = my + (ly - my) * t;
  upper = base + 5.5f * s * std::pow(std::max(0.f, std::sin(3.14159265f * std::pow(t, .78f))), .72f);
  lower = base - 4.9f * s * std::pow(std::max(0.f, std::sin(3.14159265f * std::pow(t, 1.3f))), .85f);
 }
 float Opening(float x, float y) const { // > 0 inside the almond (mm)
  float upper, lower, t; Lids(x, upper, lower, t); const float s = eyeRadius / 11.9f;
  return std::min({upper - y, y - lower, (x + 12 * s) * .7f, (14.4f * s - x) * .7f});
 }
 float LidDetail(float x, float y) const { // displacement of the lid shell (mm)
  float upper, lower, t; Lids(x, upper, lower, t); if (t <= 0 || t >= 1) return 0;
  const float fade = std::pow(std::max(0.f, std::sin(3.14159265f * t)), .5f), creaseY = upper + (.8f + 1.5f * std::pow(std::max(0.f, std::sin(3.14159265f * std::pow(t, .85f))), .6f)) * crease;
  float d = (-.45f * Ridge(y - creaseY, .75f) + .5f * Ridge(y - creaseY - 1.9f, 1.9f)) * fade * crease;
  const float aegyoY = lower - 2.3f; d += (aegyo * Ridge(y - aegyoY, 2.4f) - .3f * aegyo * Ridge(y - aegyoY + 2.7f, .9f)) * std::pow(std::max(0.f, std::sin(3.14159265f * t)), .7f);
  return d;
 }
 // Lip outline at |x| (mm): upper border (cupid's bow), lower border, the line between the lips.
 void LipLines(float ax, float& top, float& bottom, float& mid) const {
  const float t = std::min(ax / mouthHalf, 1.f), peak = .24f; mid = stomionY + .6f * t * t;
  const float h = t < peak ? 8.3f - 1.5f * (1 - t / peak) * (1 - t / peak) : 8.3f * (1 - std::pow(Smooth01((t - peak) / (1 - peak)), 1.25f));
  top = mid + std::max(.15f, h * lipScale); bottom = mid - (9.8f * std::pow(std::max(0.f, 1 - std::pow(t, 2.2f)), .9f) + .25f) * lipScale;
 }
 float Detail(V q, const Section& s) const {
  const float X = q.x, Y = q.y, ax = std::abs(X); if (ax > 75 || Y < -75 || Y > 95) return 0;
  float d = 0;
  // brow ridge, glabella, temples
  d += brow * (Bump(ax - 19, Y - 60, 24, 9)) + glabella * Bump(X, Y - 59, 11, 8) - 1.5f * Bump(ax - 57, Y - 63, 12, 18);
  // orbits (the lid shells cover the eyeballs inside them)
  for (auto& e : eye) d -= 3.5f * Bump(X - e.x + (e.x < 0 ? -2.f : 2.f), Y - e.y - 4, 17, 13);
  // cheeks: soft apple under the eye, zygomatic prominence, nasolabial transition
  d += apple * Bump(ax - 30, Y - 22, 24, 17) + zygoma * Bump(ax - 50, Y - 34, 14, 10);
  d -= .6f * sex * Ridge(SegmentDistance2(ax, Y, 15, 4, 26, -17), 2.6f);
  // (the nose is a solid in Field: NoseDistance)
  // upper lip skin and philtrum, lips, mouth corners, chin: continuous across every outline
  float top, bottom, mid; LipLines(ax, top, bottom, mid); const float lateral = std::pow(std::max(0.f, 1 - std::pow(ax / (mouthHalf * 1.08f), 3.5f)), .8f);
  const float skinSide = std::pow(std::max(0.f, 1 - (ax / 38) * (ax / 38)), 2.f);
  auto skin = [&](float y) { return upperSkin(y) * skinSide; };
  const float atTop = skin(top), atMid = atTop + upperLip(1) * lipScale * lateral, atBottom = atMid + lowerLip(1) * lipScale * lateral;
  if (Y >= top) d += skin(Y);
  else if (Y >= mid) d += atTop + upperLip((top - Y) / std::max(top - mid, .05f)) * lipScale * lateral;
  else if (Y >= bottom) d += atMid + lowerLip((mid - Y) / std::max(mid - bottom, .05f)) * lipScale * lateral;
  else {
   const float dy = bottom - Y, c = std::pow(std::max(0.f, 1 - (ax / (chinWidth * 1.4f)) * (ax / (chinWidth * 1.4f))), 1.3f), v = chinMid(dy);
   d += atBottom * (1 - Smooth01(dy / 6)) + v * c * (v > 0 ? chinScale : 1.f);
  }
  const float px = 5.6f * mouthHalf / 23.5f;
  d += .25f * Ridge(SegmentDistance2(ax, Y, px, top + .3f, 3.6f, 3.5f), 3) - .3f * Ridge(X, 2.2f) * Smooth01((Y - top) / 1.5f) * Smooth01((2 - Y) / 2);
  d -= 1.3f * Bump(ax - mouthHalf, Y - mid - .2f, 2.8f, 2.2f) + .8f * Ridge(Y - mid, .7f) * lateral;
  // jaw border: tuck the surface in below the line from the jaw angle to the chin
  {
   const float zt = std::clamp((q.z - 15) / 70, 0.f, 1.f), border = -27 - 28 * zt; const float below = border - Y;
   if (q.z > 5) d -= (5 + 2 * sex) * Smooth01(below / 5) * Smooth01((q.z - 5) / 15);
  }
  return d;
 }
 float Field(V q) const { // design mm
  const Section s = At(std::clamp(q.y, yBottom, yTop)); float f = Base(q, s);
  const float front = Smooth01((q.z - s.zw - 8) / 22); if (front > 0) f -= Detail(q, s) * front;
  for (int side = 0; side < 2; ++side) {
   const V e = eye[side]; const float sx = e.x < 0 ? -1.f : 1.f, x = (q.x - e.x) * sx, y = q.y - e.y; const float rr = Len(q - e);
   if (rr > eyeRadius * 2.2f) continue;
   const float mx = x > 0 ? 17 : 16.5f, mask = Smooth01((1 - ((x / mx) * (x / mx) + ((y - 1.5f) / 12) * ((y - 1.5f) / 12))) / .6f);
   if (mask > 0) { const float shell = rr - (eyeRadius + .8f + LidDetail(x, y)); f = SmoothMin(f, shell + (1 - mask) * 12, 4.5f); }
   const float open = Opening(x, y); const float region = std::max({-open, (eyeRadius - 1.2f) - rr, e.z - 4 - q.z});
   f = SmoothMax(f, -region, .55f);
  }
  if (std::abs(q.x) < 30 && q.y > -6 && q.y < 62 && q.z > 80) f = SmoothMin(f, NoseDistance(q), 4.5f);
  // nostrils: openings in the underside of the nose, angled from the alar base towards the tip
  if (std::abs(q.x) < 14 && q.y > -2 && q.y < 14 && q.z > 95) for (int side : {-1, 1}) {
   const float sx = float(side); const V c{sx * nostril.x, nostril.y, nostril.z}, L = Norm({-.3f * sx, .45f, .85f}), S = Norm({0, -.85f, .45f}), Wd = Norm(Cross(L, S));
   const V d = q - c; const float l[3] = {Dot(d, L) / nostrilR.x, Dot(d, Wd) / nostrilR.y, Dot(d, S) / nostrilR.z};
   const float k0 = std::sqrt(l[0] * l[0] + l[1] * l[1] + l[2] * l[2]), k1 = std::sqrt(l[0] * l[0] / (nostrilR.x * nostrilR.x) + l[1] * l[1] / (nostrilR.y * nostrilR.y) + l[2] * l[2] / (nostrilR.z * nostrilR.z));
   f = SmoothMax(f, -(k1 > 1e-6f ? k0 * (k0 - 1) / k1 : -1.f), .7f);
  }
  return f;
 }
 // Nose as a solid: dorsum (narrow across), tip lobule, columella and alae, smooth-blended into the face.
 struct Nose { V nasion, supratip, tip, tipR, colTop, colBottom, ala, alaR, pyramid, pyramidR; float rNasion = 5, rSupra = 5, colR0 = 2.9f, colR1 = 3.4f; };
 Nose nose;
 static float EllipsoidDistance(V q, V c, V ax, V ay, V az, V r) {
  const V d = q - c; const float l[3] = {Dot(d, ax) / r.x, Dot(d, ay) / r.y, Dot(d, az) / r.z};
  const float k0 = std::sqrt(l[0] * l[0] + l[1] * l[1] + l[2] * l[2]), k1 = std::sqrt(l[0] * l[0] / (r.x * r.x) + l[1] * l[1] / (r.y * r.y) + l[2] * l[2] / (r.z * r.z));
  return k1 > 1e-6f ? k0 * (k0 - 1) / k1 : -std::min({r.x, r.y, r.z});
 }
 float NoseDistance(V q) const {
  const Nose& n = nose; const V squash{1 / .8f, 1, 1}; // the dorsum is narrower across than deep
  const V sq{q.x * squash.x, q.y, q.z};
  float d = RoundCone(sq, n.nasion, n.supratip, n.rNasion, n.rSupra) * .8f;
  d = SmoothMin(d, EllipsoidDistance(q, n.tip, {1, 0, 0}, {0, 1, 0}, {0, 0, 1}, n.tipR), 3.2f);
  d = SmoothMin(d, RoundCone(q, n.colTop, n.colBottom, n.colR0, n.colR1), 2.2f);
  for (int side : {-1, 1}) {
   const float sx = float(side); const V az = Norm({-sx * .6f, .15f, .79f}), ax = Norm(Cross({0, 1, 0}, az)), ay = Cross(az, ax);
   d = SmoothMin(d, EllipsoidDistance(q, {sx * n.ala.x, n.ala.y, n.ala.z}, ax, ay, az, n.alaR), 4.2f);
  }
  return d;
 } bool Lip(V q) const {
  float top, bottom, mid; LipLines(std::abs(q.x), top, bottom, mid); return std::abs(q.x) < mouthHalf * 1.02f && q.y < top && q.y > bottom && q.z > 80;
 }
 V ToDesign(V p) const { return (p - J) * (1 / mm); }
};
std::shared_ptr<HeadDesign> DesignHead(const Anatomy& A) {
 auto h = std::make_shared<HeadDesign>(); h->J = A.skullJoint; h->mm = A.u * .13f / 205;
 const float m = A.v("sex"), faceWidth = A.v("faceWidth"), jaw = A.v("jaw"), chin = A.v("chin"), chinForward = A.v("chinForward");
 h->sex = m;
 // Sections (feminine; masculine deltas below): y, front, back, half width, widest-point depth, front/back squareness.
 struct Row { float y, zf, zb, w, zw, nf; };
 // Proportions follow 3D measurements of Miss Korea contestants (Korean J Orthod 2017;47:87, scaled to this head):
 // wider face and jaw than the general population mean is not the point -- the face is wide for its height, the lower
 // face is short (subnasale-menton about the nasion-subnasale length), eyes about 31/96/36 mm (width/outer/inner).
 const Row rows[] = {{142, 2, 2, .5f, 2, 2}, {141, 16, -12, 18, 2, 2}, {139, 29, -22, 30, 2, 2}, {136, 42, -33, 40, 2, 2}, {131, 56, -44, 50, 2, 2},
                     {124, 67, -51, 57, 3, 2.1f}, {115, 84, -59, 64, 4, 2.2f}, {104, 93, -65, 68, 5, 2.3f}, {92, 98.5f, -68, 70.5f, 6, 2.4f}, {80, 101, -69, 71, 8, 2.5f},
                     {68, 101.5f, -69, 69.5f, 11, 2.55f}, {58, 100.5f, -67, 68.5f, 14, 2.6f}, {48, 99, -64, 69.5f, 17, 2.6f}, {38, 99.5f, -59, 70.5f, 22, 2.6f}, {28, 100.5f, -54, 69.5f, 24, 2.6f},
                     {16, 101, -49, 66.5f, 24, 2.6f}, {4, 101, -45, 62, 23, 2.5f}, {-8, 99.5f, -41, 58, 22, 2.3f}, {-20, 98, -38, 53, 20, 2.1f}, {-30, 98, -36, 47, 18, 1.9f},
                     {-40, 101, -34, 41, 15, 1.7f}, {-47, 100.5f, -32, 39, 13, 1.6f}, {-53, 93, -30, 39, 12, 1.7f}, {-58, 74, -29, 37, 12, 1.9f}, {-64, 56, -27, 35, 12, 2},
                     {-72, 50, -25, 34, 12, 2}, {-80, 46, -22, 32, 12, 2}, {-95, 40, -18, 28, 12, 2}};
 std::vector<Key> zf, zb, w, zw, nf, nb;
 for (auto r : rows) {
  // face width (cheeks), jaw width and squareness, chin projection, masculine jaw and brow
  const float cheekBand = Smooth01((r.y + 30) / 20) * Smooth01((60 - r.y) / 20), jawBand = Smooth01((r.y + 62) / 14) * Smooth01((5 - r.y) / 20);
  r.w *= 1 + (faceWidth - 1) * cheekBand + (jaw - 1) * jawBand + m * (.03f * cheekBand + .12f * jawBand);
  r.nf += m * .7f * jawBand;
  if (r.y < -36 && r.y > -70) r.zf += (chinForward * 4 + m * 2) * Smooth01((-36 - r.y) / 8);
  zf.push_back({r.y, r.zf}); zb.push_back({r.y, r.zb}); w.push_back({r.y, r.w}); zw.push_back({r.y, r.zw}); nf.push_back({r.y, r.nf}); nb.push_back({r.y, 2});
 }
 h->zf = Curve(zf, 3); h->zb = Curve(zb, 4); h->w = Curve(w, 4); h->zw = Curve(zw, 5); h->nf = Curve(nf, 5); h->nb = Curve(nb, 5);
 for (int side = 0; side < 2; ++side) { const char* n = side ? "eye_R" : "eye_L"; h->eye[side] = h->ToDesign(A.P(n)); h->eyeRadius = A.s.bones[size_t(A.s.Find(n))].radius0 / h->mm; }
 // Nose: front of the profile (absolute depth) and half width by height; noseLength stretches it down from the nasion.
 const float nl = A.v("noseLength"), nw = A.v("noseWidth"), bridge = A.v("noseBridge"), big = 1 + .12f * m;
 const float yN = 51; auto at = [&](float y) { return yN - (yN - y) * nl; };
 const float lift = (bridge - .5f) * 3;
 const float tipLift = 100 * (big - 1); auto tip = [&](float z) { return z * big - tipLift; };
 h->noseZ = Curve({{yN + 2, 100}, {at(54), 101.5f}, {at(46), 103 + lift * .5f}, {at(38), 106.5f + lift}, {at(30), 110.5f + lift}, {at(24), tip(114.5f) + lift}, {at(20), tip(118)},
                   {at(17), tip(120.5f)}, {at(14), tip(119.8f)}, {at(11), tip(116.5f)}, {at(8.5f), 111}, {at(6.5f), 105.5f}, {at(5), 102}, {at(3.5f), 100}});
 h->noseW = Curve({{at(56), 13}, {at(46), 14.5f}, {at(36), 15}, {at(26), 14.5f}, {at(20), 12}, {at(16), 10}, {at(12), 10.5f}, {at(8), 13}, {at(4), 13}}, 1);
 for (auto& k : h->noseW.k) k.v *= nw * big;
 h->noseTopY = yN + 2; h->alaX = 11.5f * nw * big; h->alaR = 6.4f * nw * big;
 {
  auto& n = h->nose; const float W = nw * big;
  n.nasion = {0, at(51), 95.5f + lift * .3f}; n.rNasion = 5.8f * big; n.pyramid = {0, at(27), 98.5f}; n.pyramidR = V{13 * W, 22 * nl, 6.5f};
  n.supratip = {0, at(18), 109.5f * big - 100 * (big - 1) + lift}; n.rSupra = 5 * big;
  n.tip = {0, at(13.5f), 110.5f * big - 100 * (big - 1)}; n.tipR = V{5.4f * W, 5 * big, 5.4f * big};
  n.colTop = {0, at(9), 110.5f * big - 100 * (big - 1)}; n.colBottom = {0, at(1.2f), 101.5f}; n.colR0 = 2.6f * W; n.colR1 = 3.1f * W;
  n.ala = {11.2f * W, at(5.5f), 102.5f}; n.alaR = V{4.8f * W, 4 * big, 6.4f * big};
  h->nostril = {5.6f * W, at(4.6f), 104.5f}; h->nostrilR = V{3.6f, 1.9f, 1.4f} * W;
 }
 // Mouth and chin.
 h->mouthHalf = 22 * A.v("mouthWidth") * (1 + .05f * m); h->lipScale = A.v("lips") * (1 - .25f * m);
 h->upperSkin = Curve({{2, 0}, {-2, .2f}, {-6, .8f}, {-9, 1.5f}, {-11, 2.1f}, {-13, 2.5f}}, 1.5f);
 h->upperLip = Curve({{0, 0}, {.3f, 1.6f}, {.55f, 1.4f}, {.8f, -.8f}, {1, -3.4f}});
 h->lowerLip = Curve({{0, 0}, {.2f, 3.2f}, {.45f, 4.7f}, {.7f, 4.4f}, {.9f, 3}, {1, 2.2f}});
 h->chinMid = Curve({{0, 0}, {3, -1}, {7, -2}, {12, .5f}, {18, 3.4f}, {24, 3.2f}, {29, 1}, {34, -2}, {42, 0}});
 h->chinScale = chin; h->chinWidth = 16 * (1 + .2f * m) * chin;
 h->brow = .8f + 3.5f * A.v("brow") + 1.5f * m; h->glabella = .6f + 1.2f * m; h->apple = 2.2f * (1 - m) + .4f; h->zygoma = .4f + 1.2f * A.v("cheekbones"); h->aegyo = .6f * (1 - m);
 return h;
}
std::vector<Mass> SculptBody(const Anatomy& A) {
 const float H = A.H, u = A.u; std::vector<Mass> m;
 const float sex = A.v("sex"), fem = 1 - sex, muscle = A.v("muscle"), fat = A.v("fat");
 const float fatF = 1 + .35f * (fat - .3f);
 // Torso: rib cage, abdomen, pelvis; the spine sits about 3 cm in front of the back surface.
 const float chest = A.v("chest") * (.94f + .1f * sex), waist = A.v("waist") * (.92f + .18f * sex) * std::pow(fatF, 1.3f);
 const V T1 = A.P("T1"), T12 = A.P("T12"), L5 = A.P("L5"), L3 = A.P("L3");
 // The rib cage is widest high up (under the armpits) and the shoulder girdle mass carries the breadth out to the
 // acromions, so the torso tapers towards the waist instead of bulging like a barrel.
 const float ribDepth = .06f * H * chest * (.96f + .08f * sex);
 const V ribCentre{0, T1.y * .55f + T12.y * .45f, A.P("T7").z - .028f * H + ribDepth};
 m.push_back(Ellipsoid(ribCentre, {.078f * H * chest, (T1.y - T12.y) * .6f, ribDepth * .95f}, .06f * H));
 const V ribFront = ribCentre + V{0, 0, ribDepth * .95f};
 const float acromionX = A.T("clavicle_R").x;
 m.push_back(Ellipsoid({0, A.P("T3").y, A.P("T3").z - .02f * H + .05f * H}, {acromionX * .84f, .04f * H, .048f * H * chest}, .05f * H));
 const float waistDepth = .05f * H * waist * (1 + .25f * A.v("belly") * fatF);
 m.push_back(Ellipsoid({0, (L3.y + A.P("L1").y) * .5f, L3.z - .03f * H + waistDepth}, {.068f * H * waist, (T12.y - L5.y) * .75f, waistDepth}, .06f * H));
 if (A.v("belly") > .02f) m.push_back(Ellipsoid({0, A.P("L4").y - .006f * H, L3.z - .03f * H + 2 * waistDepth - .02f * H}, V{.055f, .045f, .03f} * (H * A.v("belly") * fatF), .03f * H));
 const float hipX = A.P("femur_R").x;
 const float pelvisX = hipX + .041f * H * (1 + .1f * fem) * (1 - .12f * sex) * fatF, pelvisZ = .056f * H * fatF;
 m.push_back(Ellipsoid({0, A.hipY + .035f * H, -.016f * H}, {pelvisX, .062f * H, pelvisZ}, .05f * H));
 const float glutes = A.v("glutes") * (1 + .06f * fem) * (1 - .12f * sex) * fatF * (.92f + .16f * muscle);
 for (int side : {-1, 1}) m.push_back(Ellipsoid({side * .042f * H, A.hipY - .002f * H, -.04f * H}, V{.041f, .047f, .034f} * (H * glutes), .035f * H));
 // Chest muscles, bust, latissimus, trapezius, clavicles, neck.
 const float pecs = (.35f + .9f * muscle) * (.3f + .7f * sex);
 // flat masses are round cones (exact distances blend without creases): pectoralis from the sternum to the shoulder
 for (int side : {-1, 1}) m.push_back(Cone({side * .014f * H, A.P("T4").y - .006f * H, ribFront.z - .024f * H}, {side * .062f * H, A.P("T3").y, ribFront.z - .036f * H}, .024f * H * (.5f + .5f * pecs), .02f * H * (.5f + .5f * pecs), .04f * H));
 const float bust = A.v("bust") * fem;
 if (bust > .02f) for (int side : {-1, 1}) {
  const float size = .6f + .7f * bust;
  m.push_back(Ellipsoid({side * .048f * H, A.P("T5").y - .022f * H, ribFront.z + .002f * H + .014f * H * bust}, V{.04f, .036f, .028f + .012f * bust} * (H * size * .76f), .025f * H, Norm({1, 0, side * .25f})));
 }
 for (int side : {-1, 1}) m.push_back(Cone({side * .05f * H, A.P("T11").y, A.P("T11").z - .012f * H}, {side * .07f * H, A.P("T4").y, A.P("T4").z - .012f * H}, .018f * H * (.6f + .5f * muscle), .026f * H * (.6f + .5f * muscle), .05f * H));
 for (int side : {-1, 1}) {
  const std::string s = side < 0 ? "_L" : "_R"; const V ac = A.T("clavicle" + s), sc = A.P("clavicle" + s);
  m.push_back(Cone(A.P("C6") + V{0, 0, -.006f * H}, ac + V{0, .006f * H, -.008f * H}, .026f * H * (.8f + .45f * muscle) * (.9f + .15f * sex), .014f * H, .025f * H));
  m.push_back(Cone(sc + V{side * .008f * H, 0, 0}, ac, .006f * H, .008f * H, .015f * H));
 }
 const float neck = A.v("neckGirth") * (.91f + .14f * sex) * (.95f + .1f * muscle);
 m.push_back(Cone(A.P("C7") + V{0, -.012f * H, .012f * H}, A.skullJoint + V{0, -.006f * H, .008f * H}, .033f * H * neck, .027f * H * neck, .014f * H, 1.05f));
 // Arms: deltoid cap, upper arm with biceps, forearm (flatter across the palm plane), palm, fingers, thumb.
 const float upper = A.v("upperArm") * (.9f + .2f * muscle) * (1 + .25f * (fat - .3f)) * (.94f + .1f * sex);
 const float fore = A.v("forearmGirth") * (.92f + .15f * muscle) * (.95f + .08f * sex), hand = A.v("hand");
 for (int side : {-1, 1}) {
  const std::string s = side < 0 ? "_L" : "_R"; const float x = float(side);
  const V gh = A.P("humerus" + s), elbow = A.P("forearm" + s), wrist = A.P("hand" + s);
  m.push_back(Ellipsoid(gh + V{x * .01f * H, .004f * H, 0}, V{.034f, .031f, .034f} * (H * (.8f + .35f * muscle) * std::sqrt(upper)), .025f * H));
  m.push_back(Cone(gh, elbow, .032f * H * upper, .024f * H * upper, .025f * H));
  m.push_back(Ellipsoid(Lerp(gh, elbow, .55f) + V{0, -.002f * H, .005f * H}, V{.05f, .018f, .02f} * (H * upper * (.4f + .6f * muscle)), .018f * H));
  m.push_back(Cone(elbow, wrist, .026f * H * fore, .0165f * H * fore, .02f * H, .82f, {0, 1, 0}));
  m.push_back(Ellipsoid(Lerp(elbow, wrist, .25f), V{.05f, .021f, .026f} * (H * fore), .02f * H));
  const V mcp = A.T("middle_metacarpal" + s);
  m.push_back(Ellipsoid(Lerp(wrist, mcp, .55f) + V{0, .001f * H, -.002f * H}, {Len(mcp - wrist) * .56f, .0125f * H * hand, .027f * H * hand}, .006f * H));
  const char* fingers[4] = {"index", "middle", "ring", "little"}; const float scale[4] = {.98f, 1, .95f, .84f};
  for (int f = 0; f < 4; ++f) {
   // finger radii about 8 / 7.5 / 7 mm (stature 1.7 m): narrower than the 2.3 cm finger spacing, so fingers stay apart
   const char* parts[3] = {"_proximal", "_middle", "_distal"}; const float radius[3] = {.0049f, .0045f, .0041f};
   m.push_back(Cone(A.P(std::string(fingers[f]) + "_metacarpal" + s), A.T(std::string(fingers[f]) + "_metacarpal" + s), .0058f * H * hand * scale[f], .0058f * H * hand * scale[f], .004f * H, .8f, {0, 1, 0}));
   for (int k = 0; k < 3; ++k) { const std::string n = std::string(fingers[f]) + parts[k] + s; m.push_back(Cone(A.P(n), A.T(n), radius[k] * H * hand * scale[f], radius[k] * .93f * H * hand * scale[f], k == 0 ? .0018f * H : .0012f * H, .88f, {0, 1, 0})); }
  }
  m.push_back(Cone(A.P("thumb_metacarpal" + s), A.T("thumb_metacarpal" + s), .011f * H * hand, .0075f * H * hand, .006f * H));
  m.push_back(Cone(A.P("thumb_proximal" + s), A.T("thumb_proximal" + s), .0068f * H * hand, .0064f * H * hand, .0025f * H));
  m.push_back(Cone(A.P("thumb_distal" + s), A.T("thumb_distal" + s), .0064f * H * hand, .0058f * H * hand, .0025f * H));
 }
 // Legs: thigh with quadriceps, knee, shank with gastrocnemius, ankle, heel, midfoot, ball, toes.
 const float thigh = A.v("thigh") * (1 + .3f * (fat - .3f)) * (.9f + .2f * muscle) * (1 + .05f * fem), calf = A.v("calf") * (.78f + .4f * muscle), foot = A.v("foot");
 for (int side : {-1, 1}) {
  const std::string s = side < 0 ? "_L" : "_R"; const float x = float(side);
  const V hip = A.P("femur" + s), knee = A.P("tibia" + s), ankle = A.P("talus" + s);
  m.push_back(Cone(hip + V{0, .01f * H, -.004f * H}, knee, .052f * H * thigh, .031f * H * std::sqrt(thigh), .04f * H));
  m.push_back(Ellipsoid(Lerp(hip, knee, .45f) + V{0, 0, .014f * H}, V{.03f, .085f, .024f} * (H * thigh * (.5f + .5f * muscle)), .035f * H));
  m.push_back(Ellipsoid(knee + V{0, .004f * H, .02f * H}, V{.015f, .017f, .008f} * H, .01f * H)); // patella
  m.push_back(Cone(knee, ankle, .031f * H, .018f * H, .012f * H)); // small blend: end-to-end unions bulge by about k / 4
  m.push_back(Ellipsoid(Lerp(knee, ankle, .3f) + V{x * .002f * H, 0, -.012f * H}, V{.028f, .075f, .028f} * (H * calf), .03f * H));
  m.push_back(Ellipsoid(ankle, V{.019f, .02f, .018f} * H, .02f * H));
  const float footLength = .152f * H * foot;
  m.push_back(Ellipsoid({ankle.x, .025f * H, ankle.z - .016f * H}, V{.022f, .024f, .027f} * (H * foot), .012f * H));
  m.push_back(Ellipsoid({ankle.x + x * .002f * H, .022f * H, ankle.z + .22f * footLength}, V{.028f * H * foot, .021f * H * foot, .34f * footLength}, .014f * H));
  const V ball = (A.T("hallux_metatarsal" + s) + A.T("toe5_metatarsal" + s)) * .5f;
  m.push_back(Ellipsoid(ball + V{0, .002f * H, 0}, V{.034f * H * foot, .013f * H * foot, .02f * H * foot}, .008f * H, Norm(A.T("toe5_metatarsal" + s) - A.T("hallux_metatarsal" + s))));
  const char* toes[5] = {"hallux", "toe2", "toe3", "toe4", "toe5"};
  for (int t = 0; t < 5; ++t) {
   const std::string n = toes[t]; const float r = (t == 0 ? .0095f : .0066f - .0004f * t) * H * foot;
   const char* names[3] = {"_proximal", t == 0 ? "_distal" : "_middle", "_distal"}; const int count = t == 0 ? 2 : 3;
   for (int k = 0; k < count; ++k) { const std::string b = n + names[k] + s; m.push_back(Cone(A.P(b), A.T(b), r * (1 - .06f * k), r * (.94f - .06f * k), .0025f * H, .75f, {0, 1, 0})); }
  }
 }
 // Head: the designed surface (DesignHead) and the ears (helix rim, antihelix, concha, tragus, lobe).
 const HeadDesign& head = *A.head; const float mm = head.mm;
 {
  Mass field; field.k = 5 * mm; const HeadDesign* h = &head; field.field = [h](V p) { return h->Field(h->ToDesign(p)) * h->mm; };
  field.lo = field.coreLo = head.J + V{-112, -98, -100} * mm; field.hi = field.coreHi = head.J + V{112, 146, 140} * mm; m.push_back(std::move(field));
 }
 const float ears = A.v("ears");
 for (int side : {-1, 1}) {
  const float sx = float(side); auto D = [&](V q) { return head.J + q * mm; };
  // root on the side of the head behind the jaw, about between the brow and the nose base
  const float rootY = 33, rootZ = 4; const auto s = head.At(rootY); float rx = s.w;
  { const float b = std::abs(rootZ - s.zw) / std::max(rootZ >= s.zw ? s.zf - s.zw : s.zw - s.zb, 1.f); rx = s.w * std::pow(std::max(0.f, 1 - std::pow(b, rootZ >= s.zw ? s.nf : s.nb)), 1 / (rootZ >= s.zw ? s.nf : s.nb)); }
  const V up = Norm({0, .966f, -.259f}), out = Norm({sx * .94f, 0, .34f}), back = Norm(Cross(up, out)) * sx; // ear plane: tilted back, opened forward
  const V root{sx * (rx - 3), rootY, rootZ}; const float e = ears;
  auto P = [&](float b, float a, float o) { return D(root + back * (b * e) + up * (a * e) + out * o); };
  m.push_back(Ellipsoid(P(4, 2, 3.5f), V{13, 25, 3.6f} * (mm * e), 2.2f * mm, back, up));
  const float helix[][2] = {{-6, 17}, {-1, 24}, {6, 27}, {12, 24}, {16, 16}, {17, 6}, {15, -4}, {11, -13}, {6, -19}};
  for (int i = 0; i + 1 < 9; ++i) { const float r0 = 2.5f - .05f * i, r1 = 2.5f - .05f * (i + 1); m.push_back(Cone(P(helix[i][0], helix[i][1], 6.5f), P(helix[i + 1][0], helix[i + 1][1], 6.5f), r0 * mm * e, r1 * mm * e, 1.2f * mm)); }
  const float anti[][2] = {{1, 17}, {6, 15}, {9, 8}, {8, -1}, {4, -8}};
  for (int i = 0; i + 1 < 5; ++i) m.push_back(Cone(P(anti[i][0], anti[i][1], 5.6f), P(anti[i + 1][0], anti[i + 1][1], 5.6f), 1.9f * mm * e, 1.9f * mm * e, 1.4f * mm));
  m.push_back(Ellipsoid(P(2, -22, 4.5f), V{7, 7.5f, 3.4f} * (mm * e), 2 * mm, back, up)); // lobe
  m.push_back(Ellipsoid(P(-9, -2, 5), V{3, 4.2f, 3} * (mm * e), 1.2f * mm, back, up)); // tragus
  m.push_back(Carve(Ellipsoid(P(-1, -1, 8.5f), V{6.5f, 8.5f, 5.2f} * (mm * e), 1.6f * mm, back, up))); // concha
  m.push_back(Carve(Ellipsoid(P(7, 18.5f, 8.2f), V{6, 3.2f, 3} * (mm * e), 1.2f * mm, back, up))); // scapha / fossa
 }
 return m;
}
// Hair volumes over the cranium; a slanted hairline plane keeps the forehead and face clear.
std::vector<Mass> SculptHair(const Anatomy& A, const std::string& style, V& lo, V& hi) {
 const float u = A.u; const V c = A.craniumCenter, r = A.craniumRadii; std::vector<Mass> masses;
 const float thickness = style == "hair_buzz" ? .003f : .009f;
 masses.push_back(Ellipsoid(c + V{0, style == "hair_buzz" ? 0 : .003f * u, -.002f * u}, r + V{thickness, thickness * 1.25f, thickness} * u, .01f * u));
 if (style == "hair_bob" || style == "hair_long") masses.push_back(Ellipsoid(c + V{0, -.032f * u, -.012f * u}, V{.06f, .062f, .058f} * u, .02f * u));
 if (style == "hair_long") {
  const V t6 = A.P("T6");
  masses.push_back(Cone(c + V{0, -.03f * u, -.035f * u}, V{0, t6.y, t6.z - .05f * A.H}, .052f * u, .045f * u, .03f * u, .42f, {0, 0, 1}));
 }
 lo = c - V{.1f * u, .12f * u, .1f * u}; hi = c + V{.1f * u, .1f * u, .1f * u};
 if (style == "hair_long") lo.y = A.P("T7").y - .02f * A.H, lo.z = std::min(lo.z, A.P("T6").z - .12f * A.H);
 return masses;
}
// Keep-out for the face (front of the hairline plane and below it towards the chin).
float HairCut(const Anatomy& A, const std::string& style, V p) {
 const float u = A.u; const V q = p - A.craniumCenter; const V n = Norm({0, 1, -1});
 float cut = -(Dot(q, n) + .02f * u); // positive = outside the hair region (in front of / below the hairline)
 if (style == "hair_bob" || style == "hair_long") {
  // the longer styles also cover the back and the sides below the hairline, but never the face
  const float face = q.z - .028f * u; const float below = (A.skullJoint.y - .045f * u) - p.y;
  float sides = std::max(face, style == "hair_long" ? -1.f : below);
  cut = std::min(cut, sides);
 }
 return cut;
}
Grid EvaluateHair(const Anatomy& A, const std::string& style, float cell) {
 V lo, hi; const auto masses = SculptHair(A, style, lo, hi); Grid g = Evaluate(masses, lo, hi, cell);
 std::vector<int> slices(size_t(g.nz)); std::iota(slices.begin(), slices.end(), 0);
 std::for_each(std::execution::par, slices.begin(), slices.end(), [&](int k) {
  for (int j = 0; j < g.ny; ++j) for (int i = 0; i < g.nx; ++i) { float& d = g.d[g.Index(i, j, k)]; d = SmoothMax(d, HairCut(A, style, g.Point(i, j, k)), .004f * A.u); }
 });
 return g;
}

// ---- Skinning --------------------------------------------------------------------------------------------------------
struct Segment { int bone; V a, b; float r0, r1; };
std::vector<Segment> Segments(const BodySkeleton& s, const std::function<bool(const BodyBone&)>& use) {
 std::vector<Segment> list;
 for (size_t i = 0; i < s.bones.size(); ++i) {
  const auto& b = s.bones[i]; if (!use(b)) continue;
  float r0 = b.radius0, r1 = b.radius1;
  if (r0 <= 0 && r1 <= 0 && b.parent >= 0) { const auto& p = s.bones[size_t(b.parent)]; r0 = r1 = (p.radius0 + p.radius1) * .5f; } // twist helpers
  if (Len(FromX(b.tail) - FromX(b.head)) < 1e-5f) continue;
  list.push_back({int(i), FromX(b.head), FromX(b.tail), r0, r1});
 }
 return list;
}
float SegmentScore(const Segment& s, V p, float& t) {
 const V ab = s.b - s.a; t = std::clamp(Dot(p - s.a, ab) / std::max(Dot(ab, ab), 1e-12f), 0.f, 1.f);
 return Len(p - (s.a + ab * t)) - (s.r0 + (s.r1 - s.r0) * t);
}
void Skin(AssetVertex& vertex, const std::vector<Segment>& segments, float H, int* dominant = nullptr, float* along = nullptr) {
 const V p = FromA(vertex.position); float best = 1e9f, bestRadius = .01f; std::vector<std::pair<float, float>> scores(segments.size());
 for (size_t i = 0; i < segments.size(); ++i) { float t = 0; const float score = SegmentScore(segments[i], p, t); scores[i] = {score, t}; if (score < best) { best = score; bestRadius = segments[i].r0 + (segments[i].r1 - segments[i].r0) * t; } }
 const float sigma = std::clamp(.35f * bestRadius, .0012f * H, .022f * H);
 std::array<std::pair<float, int>, 4> top{}; for (auto& t : top) t = {0.f, -1};
 for (size_t i = 0; i < segments.size(); ++i) {
  const float excess = scores[i].first - best; if (excess > 4 * sigma) continue; const float w = std::exp(-excess / sigma);
  for (int slot = 0; slot < 4; ++slot) if (w > top[size_t(slot)].first) { for (int move = 3; move > slot; --move) top[size_t(move)] = top[size_t(move - 1)]; top[size_t(slot)] = {w, int(i)}; break; }
 }
 float total = 0; for (auto& t : top) if (t.second >= 0) total += t.first;
 for (int slot = 0; slot < 4; ++slot) {
  const auto& t = top[size_t(slot)];
  vertex.joints[size_t(slot)] = t.second >= 0 ? std::uint32_t(segments[size_t(t.second)].bone) : 0; vertex.weights[size_t(slot)] = t.second >= 0 ? t.first / total : 0;
 }
 if (dominant && top[0].second >= 0) { *dominant = segments[size_t(top[0].second)].bone; if (along) *along = scores[size_t(top[0].second)].second; }
}
AssetMesh MakeMesh(const std::string& name, const std::vector<V>& positions, const std::vector<V>& normals, const std::vector<std::uint32_t>& indices, float H) {
 AssetMesh mesh; mesh.name = name; mesh.vertices.resize(positions.size()); mesh.indices = indices;
 for (size_t i = 0; i < positions.size(); ++i) {
  auto& v = mesh.vertices[i]; const V p = positions[i], n = normals[i]; v.position = ToA(p); v.normal = ToA(n);
  v.uv = {std::atan2(p.x, p.z) / 6.2831853f + .5f, 1 - p.y / H};
  const V t = Norm(Cross({0, 1, 0}, n), {1, 0, 0}); v.tangent = {t.x, t.y, t.z, 0};
 }
 return mesh;
}
// Recomputes smooth normals from the triangles (area weighted).
void FaceNormals(AssetMesh& mesh) {
 std::vector<V> n(mesh.vertices.size());
 for (size_t i = 0; i + 2 < mesh.indices.size(); i += 3) {
  const V a = FromA(mesh.vertices[mesh.indices[i]].position), b = FromA(mesh.vertices[mesh.indices[i + 1]].position), c = FromA(mesh.vertices[mesh.indices[i + 2]].position);
  const V f = Cross(b - a, c - a); for (int k = 0; k < 3; ++k) n[mesh.indices[i + size_t(k)]] = n[mesh.indices[i + size_t(k)]] + f;
 }
 for (size_t i = 0; i < n.size(); ++i) mesh.vertices[i].normal = ToA(Norm(n[i], FromA(mesh.vertices[i].normal)));
}
// Splits off the triangles whose three vertices pass `keep` (compacted; the rest stays in `mesh`).
AssetMesh Extract(AssetMesh& mesh, const std::vector<char>& keep, const std::string& name) {
 AssetMesh out; out.name = name; std::vector<std::uint32_t> map(mesh.vertices.size(), UINT32_MAX), rest;
 for (size_t i = 0; i + 2 < mesh.indices.size(); i += 3) {
  const auto a = mesh.indices[i], b = mesh.indices[i + 1], c = mesh.indices[i + 2];
  if (keep[a] && keep[b] && keep[c]) for (auto index : {a, b, c}) { if (map[index] == UINT32_MAX) { map[index] = std::uint32_t(out.vertices.size()); out.vertices.push_back(mesh.vertices[index]); } out.indices.push_back(map[index]); }
  else rest.insert(rest.end(), {a, b, c});
 }
 mesh.indices = std::move(rest); return out;
}
void Compact(AssetMesh& mesh) {
 std::vector<std::uint32_t> map(mesh.vertices.size(), UINT32_MAX); std::vector<AssetVertex> vertices;
 for (auto& index : mesh.indices) { if (map[index] == UINT32_MAX) { map[index] = std::uint32_t(vertices.size()); vertices.push_back(mesh.vertices[index]); } index = map[index]; }
 mesh.vertices = std::move(vertices);
}
void AddSphere(AssetMesh& mesh, V centre, float radius, float maxAngle, std::uint32_t bone, int stacks = 12, int slices = 20) {
 const auto base = std::uint32_t(mesh.vertices.size());
 for (int i = 0; i <= stacks; ++i) {
  const float theta = maxAngle * float(i) / float(stacks);
  for (int j = 0; j <= slices; ++j) {
   const float phi = 6.2831853f * float(j) / float(slices); const V n{std::sin(theta) * std::cos(phi), std::sin(theta) * std::sin(phi), std::cos(theta)}; // pole looks forward (+Z)
   AssetVertex v; v.position = ToA(centre + n * radius); v.normal = ToA(n); v.uv = {float(j) / float(slices), float(i) / float(stacks)};
   const V t = Norm(Cross({0, 1, 0}, n), {1, 0, 0}); v.tangent = {t.x, t.y, t.z, 0}; v.joints = {bone, 0, 0, 0}; v.weights = {1, 0, 0, 0}; mesh.vertices.push_back(v);
  }
 }
 for (int i = 0; i < stacks; ++i) for (int j = 0; j < slices; ++j) {
  const std::uint32_t a = base + std::uint32_t(i * (slices + 1) + j), b = a + std::uint32_t(slices + 1);
  // outward winding: cross(b - a, c - a) along +n
  mesh.indices.insert(mesh.indices.end(), {a, a + 1, b, a + 1, b + 1, b});
 }
}
void FixWinding(AssetMesh& mesh) { // make cross(b - a, c - a) agree with the vertex normals
 for (size_t i = 0; i + 2 < mesh.indices.size(); i += 3) {
  const auto& a = mesh.vertices[mesh.indices[i]]; const auto& b = mesh.vertices[mesh.indices[i + 1]]; const auto& c = mesh.vertices[mesh.indices[i + 2]];
  const V f = Cross(FromA(b.position) - FromA(a.position), FromA(c.position) - FromA(a.position)); const V n = FromA(a.normal) + FromA(b.normal) + FromA(c.normal);
  if (Dot(f, n) < 0) std::swap(mesh.indices[i + 1], mesh.indices[i + 2]);
 }
}

// ---- Clothing regions -----------------------------------------------------------------------------------------------
struct VertexInfo { std::string bone; float t = 0; V p; };
bool Starts(const std::string& s, const char* prefix) { return s.rfind(prefix, 0) == 0; }
bool Covers(const std::string& id, const VertexInfo& v, const Anatomy& A) {
 const std::string& b = v.bone; const float H = A.H;
 const bool spine = Starts(b, "L") || Starts(b, "T") || b == "C7", lowerSpine = b == "L5" || b == "L4";
 const bool torsoTop = (spine && v.p.y >= A.hipY + .045f * H) || b == "clavicle_L" || b == "clavicle_R" || b == "scapula_L" || b == "scapula_R" || (b == "pelvis" && v.p.y >= A.hipY + .045f * H);
 const bool neckLine = v.p.y > A.P("C7").y + .004f * H || (v.p.z > A.P("T2").z + .07f * H && v.p.y > A.P("T3").y); // keep the neck and a modest neckline open
 if (id == "top_tank") { if (neckLine) return false; if (b == "clavicle_L" || b == "clavicle_R" || b == "scapula_L" || b == "scapula_R") return std::abs(v.p.x) < std::abs(A.T("clavicle_R").x) * .72f; return torsoTop; }
 if (id == "top_tshirt") { if (v.p.y > A.P("C7").y - .004f * H || (v.p.z > A.P("T1").z + .06f * H && v.p.y > A.P("T1").y - .01f * H)) return false; return torsoTop || ((b == "humerus_L" || b == "humerus_R") && v.t < .55f); } // crew neck
 if (id == "top_longsleeve") { if (neckLine && v.p.y > A.P("C7").y + .012f * H) return false; return torsoTop || Starts(b, "humerus") || ((Starts(b, "forearm")) && v.t < .96f); }
 const bool waistBand = (lowerSpine || b == "pelvis") && v.p.y <= A.hipY + .075f * H;
 if (id == "bottom_pants") return waistBand || Starts(b, "femur") || (b == "tibia_L" || b == "tibia_R" ? v.t < .93f : false);
 if (id == "bottom_shorts") return waistBand || ((b == "femur_L" || b == "femur_R") && v.t < .55f) || (Starts(b, "femur_twist") && v.t < .1f);
 const bool footBone = Starts(b, "talus") || Starts(b, "calcaneus") || Starts(b, "hallux") || Starts(b, "toe");
 if (id == "shoes") return footBone || ((b == "tibia_L" || b == "tibia_R") && v.t > .9f);
 const bool handBone = Starts(b, "hand_") || Starts(b, "thumb") || Starts(b, "index") || Starts(b, "middle") || Starts(b, "ring") || Starts(b, "little");
 if (id == "gloves") return handBone || ((b == "forearm_L" || b == "forearm_R" || Starts(b, "forearm_twist")) && v.t > .9f);
 return false;
}
float GarmentOffset(const std::string& id, float H) {
 if (id == "gloves") return .0015f * H; if (id == "shoes") return .006f * H; if (Starts(id, "bottom")) return .0035f * H; return .0045f * H; // tops sit over the waistband
}
std::vector<std::vector<std::uint32_t>> Neighbours(const AssetMesh& mesh) {
 std::vector<std::vector<std::uint32_t>> n(mesh.vertices.size());
 for (size_t i = 0; i + 2 < mesh.indices.size(); i += 3) for (int a = 0; a < 3; ++a) for (int b = 0; b < 3; ++b) if (a != b) n[mesh.indices[i + size_t(a)]].push_back(mesh.indices[i + size_t(b)]);
 for (auto& list : n) { std::sort(list.begin(), list.end()); list.erase(std::unique(list.begin(), list.end()), list.end()); }
 return n;
}
AssetMesh Garment(const AssetMesh& body, const std::vector<char>& in, float offset, const std::string& name) {
 AssetMesh source = body; auto keep = in; AssetMesh g = Extract(source, keep, name);
 for (auto& v : g.vertices) { const V p = FromA(v.position) + FromA(v.normal) * offset; v.position = ToA(p); }
 // relax folds in concave places (armpits, crotch) without shrinking the shell much
 const auto n = Neighbours(g);
 for (int pass = 0; pass < 2; ++pass) {
  std::vector<V> next(g.vertices.size());
  for (size_t i = 0; i < g.vertices.size(); ++i) { V sum; for (auto j : n[i]) sum = sum + FromA(g.vertices[j].position); next[i] = n[i].empty() ? FromA(g.vertices[i].position) : Lerp(FromA(g.vertices[i].position), sum * (1.f / float(n[i].size())), .4f); }
  for (size_t i = 0; i < g.vertices.size(); ++i) g.vertices[i].position = ToA(next[i]);
 }
 FaceNormals(g); return g;
}

AssetMaterial MakeMaterial(const std::string& name, std::array<float, 4> color, float roughness) { AssetMaterial m; m.name = name; m.baseColor = color; m.roughness = roughness; return m; }
void AddObject(ModelAsset& model, AssetMesh mesh, const AssetMaterial& material) {
 if (mesh.indices.empty()) return; AssetObject object; object.name = mesh.name; object.mesh = std::uint32_t(model.meshes.size()); object.material = std::uint32_t(model.materials.size());
 model.meshes.push_back(std::move(mesh)); model.materials.push_back(material); model.objects.push_back(object);
}
std::vector<AssetBone> SkeletonBones(const BodySkeleton& skeleton) {
 std::vector<AssetBone> bones;
 for (auto& bone : skeleton.bones) {
  AssetBone out; out.name = bone.name; out.parent = bone.parent; const V parent = bone.parent >= 0 ? FromX(skeleton.bones[size_t(bone.parent)].head) : V{};
  out.position = ToA(FromX(bone.head) - parent); out.inverseBind = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, -bone.head.x, -bone.head.y, -bone.head.z, 1}; bones.push_back(out);
 }
 return bones;
}
V InverseBindHead(const AssetBone& bone) {
 DirectX::XMFLOAT4X4 m; std::memcpy(&m, bone.inverseBind.data(), sizeof(m)); DirectX::XMVECTOR det;
 const auto inverse = DirectX::XMMatrixInverse(&det, DirectX::XMLoadFloat4x4(&m)); DirectX::XMFLOAT4X4 out; DirectX::XMStoreFloat4x4(&out, inverse); return {out._41, out._42, out._43};
}
}

void FitToSkeleton(ModelAsset& model, const BodySkeleton& skeleton) {
 if (model.bones.empty()) Fail("the model has no skeleton (bones named like the creator's are required)");
 std::vector<int> map(model.bones.size(), -1); std::vector<V> oldHead(skeleton.bones.size()); std::vector<char> known(skeleton.bones.size(), 0);
 for (size_t i = 0; i < model.bones.size(); ++i) { map[i] = skeleton.Find(model.bones[i].name); if (map[i] >= 0) { oldHead[size_t(map[i])] = InverseBindHead(model.bones[i]); known[size_t(map[i])] = 1; } }
 // per skeleton bone: old frame -> new frame (rotate the old axis onto the new one, stretch along it)
 struct Fit { V oldHead, newHead, oldAxis, newAxis; float ratio = 1; DirectX::XMFLOAT4 rotation{0, 0, 0, 1}; };
 std::vector<Fit> fits(skeleton.bones.size());
 for (size_t i = 0; i < skeleton.bones.size(); ++i) {
  const auto& b = skeleton.bones[i]; Fit f; f.newHead = FromX(b.head); f.oldHead = known[i] ? oldHead[i] : f.newHead;
  const V newTail = FromX(b.tail); V oldTail = f.oldHead + (newTail - f.newHead);
  for (size_t c = 0; c < skeleton.bones.size(); ++c) if (skeleton.bones[c].parent == int(i) && known[c] && Len(FromX(skeleton.bones[c].head) - newTail) < 1e-4f) { oldTail = oldHead[c]; break; }
  const float oldLength = Len(oldTail - f.oldHead), newLength = Len(newTail - f.newHead);
  f.oldAxis = Norm(oldTail - f.oldHead); f.newAxis = Norm(newTail - f.newHead); f.ratio = oldLength > 1e-5f && newLength > 1e-5f ? newLength / oldLength : 1;
  const V axis = Cross(f.oldAxis, f.newAxis); const float sine = Len(axis), cosine = Dot(f.oldAxis, f.newAxis);
  DirectX::XMStoreFloat4(&f.rotation, sine > 1e-6f ? DirectX::XMQuaternionRotationAxis(DirectX::XMVectorSet(axis.x, axis.y, axis.z, 0), std::atan2(sine, cosine)) : DirectX::XMQuaternionIdentity());
  fits[i] = f;
 }
 auto rotate = [](const DirectX::XMFLOAT4& q, V p) { DirectX::XMFLOAT3 o; DirectX::XMStoreFloat3(&o, DirectX::XMVector3Rotate(DirectX::XMVectorSet(p.x, p.y, p.z, 0), DirectX::XMLoadFloat4(&q))); return V{o.x, o.y, o.z}; };
 for (auto& mesh : model.meshes) for (auto& v : mesh.vertices) {
  V position{}, normal{}; float total = 0;
  for (int k = 0; k < 4; ++k) {
   const float w = v.weights[size_t(k)]; if (w <= 0) continue; const auto joint = v.joints[size_t(k)];
   if (joint >= map.size() || map[joint] < 0) Fail("bone '" + (joint < model.bones.size() ? model.bones[joint].name : std::string("?")) + "' is not in the creator skeleton");
   const Fit& f = fits[size_t(map[joint])]; const V local = FromA(v.position) - f.oldHead; const float along = Dot(local, f.oldAxis);
   const V stretched = local + f.oldAxis * (along * (f.ratio - 1));
   position = position + (f.newHead + rotate(f.rotation, stretched)) * w; normal = normal + rotate(f.rotation, FromA(v.normal)) * w; total += w;
   v.joints[size_t(k)] = std::uint32_t(map[joint]);
  }
  if (total > 0) { v.position = ToA(position * (1 / total)); v.normal = ToA(Norm(normal, FromA(v.normal))); }
 }
 model.bones = SkeletonBones(skeleton); model.clips.clear();
 for (auto& mesh : model.meshes) if (!mesh.morphs.empty() && mesh.morphNode < map.size() && map[mesh.morphNode] >= 0) mesh.morphNode = std::uint32_t(map[mesh.morphNode]); else mesh.morphNode = 0;
}

CharacterBuild BuildCharacter(const HumanBody& body, const CharacterBuildOptions& options) {
 if (!std::isfinite(options.cell) || options.cell < (options.headOnly ? .0008f : .0025f) || options.cell > .03f) Fail("cell must be 0.0025..0.03 m");
 CharacterBuild build; build.skeleton = BuildSkeleton(body); const auto& skeleton = build.skeleton; Anatomy A = MakeAnatomy(skeleton, body); const float H = A.H;
 A.head = DesignHead(A);
 auto& model = build.model; model.bones = SkeletonBones(skeleton);
 // Materials from the values.
 const auto skinLinear = SkinColor(body.Value("skinTone"), body.Value("undertone"));
 AssetMaterial skin = MakeMaterial("Skin", {skinLinear[0], skinLinear[1], skinLinear[2], 1}, body.Value("skinRoughness")); skin.characterType = 1; skin.scatter = body.Value("subsurface"); skin.wetness = .3f;
 const auto lipColor = Linear(body.Color("lips")); AssetMaterial lips = skin; lips.name = "Lips"; for (int c = 0; c < 3; ++c) lips.baseColor[size_t(c)] = skinLinear[size_t(c)] * .45f + lipColor[size_t(c)] * .55f; lips.roughness = std::max(.25f, skin.roughness - .15f);
 // Body: generated, or the custom base fitted onto this skeleton.
 std::vector<AssetMesh> bodyMeshes;
 if (!body.base.empty()) {
  if (options.projectRoot.empty()) Fail("a custom base needs the project folder");
  const auto path = options.projectRoot / std::filesystem::u8path(body.base); if (!std::filesystem::exists(path)) Fail("base mesh not found: " + body.base);
  ModelAsset base = E999File::Load(path); FitToSkeleton(base, skeleton);
  for (auto& object : base.objects) { AssetMesh mesh = base.meshes.at(object.mesh); mesh.name = object.name.empty() ? mesh.name : object.name; bodyMeshes.push_back(std::move(mesh)); }
  build.warnings.push_back("Custom base: proportions follow the sliders, girth and face values do not (they only shape the generated body).");
 } else {
  const auto masses = SculptBody(A); V lo{1e9f, 1e9f, 1e9f}, hi{-1e9f, -1e9f, -1e9f};
  for (auto& m : masses) if (!m.carve) { lo = {std::min(lo.x, m.coreLo.x), std::min(lo.y, m.coreLo.y), std::min(lo.z, m.coreLo.z)}; hi = {std::max(hi.x, m.coreHi.x), std::max(hi.y, m.coreHi.y), std::max(hi.z, m.coreHi.z)}; }
  // Two resolutions: the body at `cell`, the head (face detail is millimetre scale) at a quarter of it, joined in the
  // middle of the neck with a small overlap; both are refined onto the exact surface, so the seam does not show.
  const auto exact = [&](V p) { return EvaluateAt(masses, p); };
  const V J = A.skullJoint; const float mm = A.head->mm, cutY = J.y - 78 * mm, overlap = 1.5f * mm;
  const float headCell = options.headOnly ? options.cell : std::clamp(options.cell * .25f, .001f, .0025f);
  std::vector<V> positions, normals; std::vector<std::uint32_t> indices;
  auto append = [&](const std::vector<V>& p, const std::vector<V>& n, const std::vector<std::uint32_t>& idx, const std::function<bool(float, float)>& keep) {
   const auto base = std::uint32_t(positions.size()); positions.insert(positions.end(), p.begin(), p.end()); normals.insert(normals.end(), n.begin(), n.end());
   for (size_t t = 0; t + 2 < idx.size(); t += 3) {
    const float y0 = p[idx[t]].y, y1 = p[idx[t + 1]].y, y2 = p[idx[t + 2]].y;
    if (keep(std::min({y0, y1, y2}), std::max({y0, y1, y2}))) for (int k = 0; k < 3; ++k) indices.push_back(base + idx[t + size_t(k)]);
   }
  };
  if (!options.headOnly) {
   const Grid grid = Evaluate(masses, lo, hi, options.cell); std::vector<V> p, n; std::vector<std::uint32_t> idx; Polygonise(grid, p, n, idx, exact);
   append(p, n, idx, [&](float minY, float) { return minY < cutY + overlap; });
  }
  {
   const V headLo{J.x - 115 * mm, cutY - 8 * mm, J.z - 105 * mm}, headHi{J.x + 115 * mm, J.y + 148 * mm, J.z + 140 * mm};
   const Grid grid = Evaluate(masses, headLo, headHi, headCell); std::vector<V> p, n; std::vector<std::uint32_t> idx; Polygonise(grid, p, n, idx, exact);
   const float bottom = options.headOnly ? headLo.y + 3 * headCell : cutY - overlap;
   append(p, n, idx, [&](float minY, float maxY) { return maxY > bottom && minY > headLo.y + 3 * headCell; });
  }
  AssetMesh mesh = MakeMesh("Body", positions, normals, indices, H); Compact(mesh);
  const auto segments = Segments(skeleton, [](const BodyBone& b) { return b.name != "eye_L" && b.name != "eye_R"; });
  std::vector<size_t> order(mesh.vertices.size()); std::iota(order.begin(), order.end(), size_t(0));
  std::for_each(std::execution::par, order.begin(), order.end(), [&](size_t i) { Skin(mesh.vertices[i], segments, H); });
  bodyMeshes.push_back(std::move(mesh));
 }
 // Region info (dominant bone, position along it) for every vertex of the main body mesh.
 AssetMesh& main = *std::max_element(bodyMeshes.begin(), bodyMeshes.end(), [](const AssetMesh& a, const AssetMesh& b) { return a.vertices.size() < b.vertices.size(); });
 std::vector<VertexInfo> info(main.vertices.size());
 for (size_t i = 0; i < main.vertices.size(); ++i) {
  const auto& v = main.vertices[i]; int bone = int(v.joints[0]); float w = v.weights[0];
  for (int k = 1; k < 4; ++k) if (v.weights[size_t(k)] > w) { w = v.weights[size_t(k)]; bone = int(v.joints[size_t(k)]); }
  const auto& b = skeleton.bones.at(size_t(bone)); const V a = FromX(b.head), ab = FromX(b.tail) - a; const V p = FromA(v.position);
  info[i] = {b.name, std::clamp(Dot(p - a, ab) / std::max(Dot(ab, ab), 1e-12f), 0.f, 1.f), p};
 }
 // Clothing: shells over the covered regions; the body underneath (away from the garment edges) is removed.
 std::vector<std::pair<AssetMesh, AssetMaterial>> garments; std::vector<char> covered(main.vertices.size(), 0);
 std::vector<std::pair<std::string, BodyPart>> fileParts; std::string hairStyle; const std::array<float, 3> hairColor = body.Color("hair");
 if (options.parts) for (auto& part : body.parts) {
  const auto* builtIn = FindBuiltInPart(part.id);
  if (!builtIn) { fileParts.push_back({part.id.substr(5), part}); continue; }
  if (builtIn->slot == "hair") { hairStyle = part.id; continue; } // coloured by the body's hair colour (brows / future facial hair share it)
  std::vector<char> in(main.vertices.size(), 0); for (size_t i = 0; i < info.size(); ++i) in[i] = Covers(part.id, info[i], A) ? 1 : 0;
  AssetMaterial fabric = MakeMaterial(builtIn->label, Linear(part.color), part.id == "shoes" ? .45f : .85f); fabric.doubleSided = true;
  if (part.id != "shoes") { fabric.sheenColor = {fabric.baseColor[0] * .6f + .1f, fabric.baseColor[1] * .6f + .1f, fabric.baseColor[2] * .6f + .1f}; fabric.sheenRoughness = .5f; }
  garments.push_back({Garment(main, in, GarmentOffset(part.id, H), builtIn->label), fabric});
  for (size_t i = 0; i < in.size(); ++i) covered[i] |= in[i];
 }
 if (std::count(covered.begin(), covered.end(), 1)) {
  const auto n = Neighbours(main); std::vector<char> band(covered.size(), 0);
  for (size_t i = 0; i < covered.size(); ++i) if (covered[i]) for (auto j : n[i]) if (!covered[j]) { band[i] = 1; break; }
  for (int ring = 0; ring < 3; ++ring) { auto next = band; for (size_t i = 0; i < band.size(); ++i) if (band[i]) for (auto j : n[i]) next[j] = 1; band = std::move(next); }
  std::vector<char> hide(covered.size(), 0); for (size_t i = 0; i < covered.size(); ++i) hide[i] = covered[i] && !band[i];
  Extract(main, hide, "Hidden"); Compact(main);
 }
 // Lips: the body triangles over the lip masses.
 if (body.base.empty()) {
  std::vector<char> lip(main.vertices.size(), 0);
  for (size_t i = 0; i < main.vertices.size(); ++i) lip[i] = A.head->Lip(A.head->ToDesign(FromA(main.vertices[i].position))) ? 1 : 0;
  AddObject(model, Extract(main, lip, "Lips"), lips); Compact(main);
 }
 for (auto& mesh : bodyMeshes) { Compact(mesh); AddObject(model, std::move(mesh), skin); }
 // Eyes on the eye bones: sclera, iris (about 12 mm across) and pupil caps.
 if (options.eyes && body.base.empty()) {
  AssetMesh sclera, iris, pupil; sclera.name = "Eyes"; iris.name = "Irises"; pupil.name = "Pupils";
  for (const char* name : {"eye_L", "eye_R"}) {
   const int bone = skeleton.Find(name); const auto& b = skeleton.bones[size_t(bone)]; const V c = FromX(b.head); const float r = b.radius0;
   AddSphere(sclera, c, r, 3.14159265f, std::uint32_t(bone)); AddSphere(iris, c, r * 1.004f, .57f, std::uint32_t(bone), 8); AddSphere(pupil, c, r * 1.008f, .21f, std::uint32_t(bone), 4);
  }
  AssetMaterial white = MakeMaterial("Sclera", Linear({.92f, .9f, .87f}), .12f); white.wetness = .9f;
  AddObject(model, std::move(sclera), white); AddObject(model, std::move(iris), MakeMaterial("Iris", Linear(body.Color("iris")), .1f)); AddObject(model, std::move(pupil), MakeMaterial("Pupil", {.005f, .005f, .005f, 1}, .05f));
  // Brows (a tapered band on the skin) and lashes (curled ribbons on the lid margins) on the designed head.
  const HeadDesign& h = *A.head; const std::uint32_t skull = std::uint32_t(skeleton.Find("skull"));
  auto surface = [&](float x, float y) { // first skin point along -Z (design mm)
   float z = 150; while (z > 0 && h.Field({x, y, z}) > 0) z -= .3f;
   float lo = z, hi = z + .3f; for (int i = 0; i < 14; ++i) { const float m = (lo + hi) * .5f; (h.Field({x, y, m}) > 0 ? hi : lo) = m; } return V{x, y, (lo + hi) * .5f};
  };
  auto normal = [&](V q) { const float e = .25f; return Norm(V{h.Field(q + V{e, 0, 0}) - h.Field(q - V{e, 0, 0}), h.Field(q + V{0, e, 0}) - h.Field(q - V{0, e, 0}), h.Field(q + V{0, 0, e}) - h.Field(q - V{0, 0, e})}, {0, 0, 1}); };
  auto vertex = [&](V design, V n) { AssetVertex v; v.position = ToA(h.J + design * h.mm); v.normal = ToA(n); const V t = Norm(Cross({0, 1, 0}, n), {1, 0, 0}); v.tangent = {t.x, t.y, t.z, 0}; v.joints = {skull, 0, 0, 0}; v.weights = {1, 0, 0, 0}; return v; };
  auto strip = [&](AssetMesh& mesh, int nu, int nv, const std::function<std::pair<V, V>(float, float)>& at) { // grid of (u, v) -> position, normal
   const auto base = std::uint32_t(mesh.vertices.size());
   for (int i = 0; i <= nu; ++i) for (int j = 0; j <= nv; ++j) { const auto [q, n] = at(float(i) / float(nu), float(j) / float(nv)); mesh.vertices.push_back(vertex(q, n)); }
   for (int i = 0; i < nu; ++i) for (int j = 0; j < nv; ++j) { const std::uint32_t a = base + std::uint32_t(i * (nv + 1) + j), b = a + std::uint32_t(nv + 1); mesh.indices.insert(mesh.indices.end(), {a, b, a + 1, a + 1, b, b + 1}); }
  };
  const Curve browY({{0, 10.5f}, {.3f, 13.4f}, {.65f, 15}, {.85f, 14.2f}, {1, 12.4f}}), browT({{0, 6.4f}, {.15f, 6.2f}, {.5f, 4.8f}, {.8f, 3.3f}, {1, 1.4f}});
  const Curve lashL({{0, 1.6f}, {.25f, 4.4f}, {.65f, 6.4f}, {.9f, 6.8f}, {1, 5.2f}}), lowerL({{0, .5f}, {.4f, 1.6f}, {.8f, 2}, {1, 1}});
  AssetMesh brows, lashes; brows.name = "Brows"; lashes.name = "Lashes";
  std::uint32_t seed = 12345; auto random = [&] { seed = seed * 1664525u + 1013904223u; return float(seed >> 8) / 16777216.f; };
  // one hair: a tapered ribbon through `points` (design mm), its width across `side`
  auto hair = [&](AssetMesh& mesh, const std::vector<V>& points, V across, float width) {
   const auto base = std::uint32_t(mesh.vertices.size());
   for (size_t i = 0; i < points.size(); ++i) {
    const float taper = 1 - .8f * float(i) / float(points.size() - 1); const V along = Norm(points[std::min(i + 1, points.size() - 1)] - points[i > 0 ? i - 1 : 0]);
    const V n = Norm(Cross(along, across), {0, 0, 1}); const V w = across * (width * taper * .5f);
    mesh.vertices.push_back(vertex(points[i] - w, n)); mesh.vertices.push_back(vertex(points[i] + w, n));
   }
   for (std::uint32_t i = 0; i + 1 < std::uint32_t(points.size()); ++i) { const std::uint32_t a = base + 2 * i; mesh.indices.insert(mesh.indices.end(), {a, a + 2, a + 1, a + 1, a + 2, a + 3}); }
  };
  for (const V& e : h.eye) {
   const float sx = e.x < 0 ? -1.f : 1.f, r = h.eyeRadius, s = r / 11.9f; const V up{0, 1, 0}, lateral{sx, 0, 0};
   // brows: hairs lying on the skin, rising at the medial head and sweeping out along the arch (herringbone)
   auto browPoint = [&](float u, float v) { const float x = e.x + sx * (-13.5f + 33 * u) * s, y = e.y + browY(u) * s + v * browT(u) * s; return V{x, y, 0}; };
   for (int k = 0; k < 650; ++k) {
    const float u = std::pow(random(), .85f), v = (random() - .5f) * (1 - .3f * std::pow(std::abs(random() - .5f) * 2, 2.f)), headness = 1 - Smooth01(u / .22f);
    const V a = browPoint(u, v), b = browPoint(std::min(1.f, u + .012f), v);
    V dir = Norm(Norm(b - a) * (1 - headness) + up * (headness * 1.2f + (v < 0 ? .25f : -.12f) * (1 - headness)) + lateral * (headness * .25f));
    const float length = (3.2f + 2.6f * random()) * s * (1 - .35f * headness);
    std::vector<V> pts;
    for (int i = 0; i < 4; ++i) { const V p = a + dir * (length * float(i) / 3); const V q = surface(p.x, p.y); pts.push_back(q + normal(q) * (.25f + .12f * float(i))); }
    hair(brows, pts, Norm(Cross(normal(pts[0]), dir), lateral), .5f * s);
   }
   // lashes: curled hairs from the lid margins, longer towards the outer corner
   auto margin = [&](float u, bool upperLid) {
    float upper, lower, t; const float x = -12 * s + 26.4f * s * u; h.Lids(x, upper, lower, t);
    const float y = upperLid ? upper - .15f : lower + .15f, rr = r + .7f; return e + V{sx * x, y, std::sqrt(std::max(0.f, rr * rr - x * x - y * y))};
   };
   for (int k = 0; k < 90; ++k) {
    const float u = .02f + .96f * (float(k) + random()) / 90; const V b = margin(u, true), n = Norm(b - e), tangent = Norm(margin(std::min(1.f, u + .01f), true) - margin(u - .01f, true));
    const float L = lashL(u) * s * (.8f + .4f * random()); std::vector<V> pts;
    V p = b; for (int i = 0; i < 5; ++i) { pts.push_back(p); const float t = float(i) / 4; p = p + Norm(n * (1 - .15f * t) + up * (.0f + .45f * t) + lateral * (.3f * u * t)) * (L / 4); }
    hair(lashes, pts, tangent, .16f * s);
   }
   strip(lashes, 40, 1, [&](float u, float v) { // lash line: a thin dark band along the upper lid margin
    float upper, lower, t; const float x = -12 * s + 26.4f * s * (.02f + .96f * u); h.Lids(x, upper, lower, t);
    const float y = upper - .1f + 1.1f * v * std::pow(std::max(0.f, std::sin(3.14159265f * (.02f + .96f * u))), .4f), rr = r + .85f; const V q = e + V{sx * x, y, std::sqrt(std::max(0.f, rr * rr - x * x - y * y))};
    return std::pair<V, V>{q, Norm(q - e)};
   });
   for (int k = 0; k < 40; ++k) {
    const float u = .08f + .9f * (float(k) + random()) / 40; const V b = margin(u, false), n = Norm(b - e), tangent = Norm(margin(std::min(1.f, u + .01f), false) - margin(u - .01f, false));
    const float L = lowerL(u) * s * (.7f + .5f * random()); std::vector<V> pts;
    V p = b; for (int i = 0; i < 3; ++i) { pts.push_back(p); p = p + Norm(n * .8f - up * .55f + lateral * (.25f * u)) * (L / 2); }
    hair(lashes, pts, tangent, .15f * s);
   }
  }  AssetMaterial browMaterial = MakeMaterial("Brows", Linear({hairColor[0] * .6f + .14f, hairColor[1] * .6f + .1f, hairColor[2] * .6f + .075f}), .8f); browMaterial.doubleSided = true;
  AssetMaterial lashMaterial = MakeMaterial("Lashes", Linear({.03f, .025f, .025f}), .5f); lashMaterial.doubleSided = true;
  AddObject(model, std::move(brows), browMaterial); AddObject(model, std::move(lashes), lashMaterial);
 }
 // Hair.
 if (!hairStyle.empty()) {
  const Grid grid = EvaluateHair(A, hairStyle, std::min(options.cell, .006f));
  std::vector<V> positions, normals; std::vector<std::uint32_t> indices; Polygonise(grid, positions, normals, indices);
  AssetMesh hair = MakeMesh("Hair", positions, normals, indices, H);
  const auto segments = Segments(skeleton, [](const BodyBone& b) { return b.name == "skull" || (b.region == "Cervical spine") || (b.region == "Thoracic spine" && b.head.y > 0); });
  for (auto& v : hair.vertices) {
   if (v.position[1] > A.skullJoint.y - .02f * A.u) { v.joints = {std::uint32_t(skeleton.Find("skull")), 0, 0, 0}; v.weights = {1, 0, 0, 0}; } else Skin(v, segments, H);
  }
  AddObject(model, std::move(hair), MakeMaterial("Hair", Linear(hairColor), body.Value("hairRoughness")));
 }
 for (auto& [mesh, material] : garments) AddObject(model, std::move(mesh), material);
 // File parts: models made on this skeleton, fitted to the current proportions.
 for (auto& [path, part] : fileParts) {
  if (options.projectRoot.empty()) { build.warnings.push_back("File part skipped without a project folder: " + path); continue; }
  const auto full = options.projectRoot / std::filesystem::u8path(path); if (!std::filesystem::exists(full)) { build.warnings.push_back("Part not found: " + path); continue; }
  try {
   ModelAsset asset = E999File::Load(full); FitToSkeleton(asset, skeleton);
   for (auto& object : asset.objects) { AssetMesh mesh = asset.meshes.at(object.mesh); mesh.name = object.name.empty() ? mesh.name : object.name; AddObject(model, std::move(mesh), asset.materials.at(object.material)); }
  } catch (const std::exception& e) { build.warnings.push_back(path + ": " + e.what()); }
 }
 for (auto& mesh : model.meshes) build.triangles += mesh.indices.size() / 3;
 E999File::Validate(model);
 return build;
}

// ---- glTF writer -----------------------------------------------------------------------------------------------------
// E999 is glTF mirrored on Z (E999Converter scales by (1,1,-1) and swaps the winding): undo both here.
void SaveGlb(const std::filesystem::path& path, const ModelAsset& model) {
 E999File::Validate(model);
 std::string bin; std::ostringstream json; json << std::setprecision(9);
 auto align = [&] { while (bin.size() % 4) bin.push_back('\0'); };
 auto append = [&](const void* data, size_t bytes) { align(); const size_t offset = bin.size(); bin.append(static_cast<const char*>(data), bytes); return offset; };
 auto escape = [](const std::string& s) { std::string o; for (char c : s) { if (c == '"' || c == '\\') o.push_back('\\'); if (static_cast<unsigned char>(c) >= 0x20) o.push_back(c); } return o; };
 std::vector<std::string> views, accessors;
 auto view = [&](size_t offset, size_t bytes, int target) { std::ostringstream v; v << "{\"buffer\":0,\"byteOffset\":" << offset << ",\"byteLength\":" << bytes; if (target) v << ",\"target\":" << target; v << '}'; views.push_back(v.str()); return views.size() - 1; };
 auto accessor = [&](size_t viewIndex, int componentType, size_t count, const char* type, const std::string& extra = {}) { std::ostringstream a; a << "{\"bufferView\":" << viewIndex << ",\"componentType\":" << componentType << ",\"count\":" << count << ",\"type\":\"" << type << '"' << extra << '}'; accessors.push_back(a.str()); return accessors.size() - 1; };
 const bool skinned = !model.bones.empty();
 // nodes: bones first (translation with Z negated; rotations mirrored), then one node per object
 std::ostringstream nodes; std::vector<std::vector<size_t>> children(model.bones.size());
 for (size_t i = 0; i < model.bones.size(); ++i) if (model.bones[i].parent >= 0) children[size_t(model.bones[i].parent)].push_back(i);
 for (size_t i = 0; i < model.bones.size(); ++i) {
  const auto& b = model.bones[i]; if (i) nodes << ',';
  nodes << "{\"name\":\"" << escape(b.name) << "\",\"translation\":[" << b.position[0] << ',' << b.position[1] << ',' << -b.position[2] << "],\"rotation\":[" << -b.rotation[0] << ',' << -b.rotation[1] << ',' << b.rotation[2] << ',' << b.rotation[3] << "],\"scale\":[" << b.scale[0] << ',' << b.scale[1] << ',' << b.scale[2] << ']';
  if (!children[i].empty()) { nodes << ",\"children\":["; for (size_t c = 0; c < children[i].size(); ++c) nodes << (c ? "," : "") << children[i][c]; nodes << ']'; }
  nodes << '}';
 }
 std::ostringstream meshes, materials; std::vector<size_t> roots;
 for (size_t i = 0; i < model.bones.size(); ++i) if (model.bones[i].parent < 0) roots.push_back(i);
 for (size_t m = 0; m < model.materials.size(); ++m) {
  const auto& mat = model.materials[m]; if (m) materials << ',';
  materials << "{\"name\":\"" << escape(mat.name) << "\",\"pbrMetallicRoughness\":{\"baseColorFactor\":[" << mat.baseColor[0] << ',' << mat.baseColor[1] << ',' << mat.baseColor[2] << ',' << mat.baseColor[3] << "],\"metallicFactor\":" << mat.metallic << ",\"roughnessFactor\":" << mat.roughness << "},\"doubleSided\":" << (mat.doubleSided ? "true" : "false") << '}';
 }
 for (size_t o = 0; o < model.objects.size(); ++o) {
  const auto& object = model.objects[o]; const auto& mesh = model.meshes.at(object.mesh); const size_t count = mesh.vertices.size();
  std::vector<float> position(count * 3), normal(count * 3), uv(count * 2), weight(count * 4); std::vector<std::uint16_t> joint(count * 4); float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f};
  for (size_t i = 0; i < count; ++i) {
   const auto& v = mesh.vertices[i]; const float p[3] = {v.position[0], v.position[1], -v.position[2]};
   for (int c = 0; c < 3; ++c) { position[i * 3 + size_t(c)] = p[c]; lo[c] = std::min(lo[c], p[c]); hi[c] = std::max(hi[c], p[c]); }
   normal[i * 3] = v.normal[0]; normal[i * 3 + 1] = v.normal[1]; normal[i * 3 + 2] = -v.normal[2]; uv[i * 2] = v.uv[0]; uv[i * 2 + 1] = v.uv[1];
   for (int c = 0; c < 4; ++c) { joint[i * 4 + size_t(c)] = std::uint16_t(v.joints[size_t(c)]); weight[i * 4 + size_t(c)] = v.weights[size_t(c)]; }
  }
  std::vector<std::uint32_t> indices = mesh.indices; for (size_t i = 0; i + 2 < indices.size(); i += 3) std::swap(indices[i + 1], indices[i + 2]);
  std::ostringstream bounds; bounds << ",\"min\":[" << lo[0] << ',' << lo[1] << ',' << lo[2] << "],\"max\":[" << hi[0] << ',' << hi[1] << ',' << hi[2] << ']';
  const auto aPosition = accessor(view(append(position.data(), position.size() * 4), position.size() * 4, 34962), 5126, count, "VEC3", bounds.str());
  const auto aNormal = accessor(view(append(normal.data(), normal.size() * 4), normal.size() * 4, 34962), 5126, count, "VEC3");
  const auto aUv = accessor(view(append(uv.data(), uv.size() * 4), uv.size() * 4, 34962), 5126, count, "VEC2");
  const auto aIndex = accessor(view(append(indices.data(), indices.size() * 4), indices.size() * 4, 34963), 5125, indices.size(), "SCALAR");
  if (o) meshes << ',';
  meshes << "{\"name\":\"" << escape(object.name) << "\",\"primitives\":[{\"attributes\":{\"POSITION\":" << aPosition << ",\"NORMAL\":" << aNormal << ",\"TEXCOORD_0\":" << aUv;
  if (skinned) {
   const auto aJoint = accessor(view(append(joint.data(), joint.size() * 2), joint.size() * 2, 34962), 5123, count, "VEC4");
   const auto aWeight = accessor(view(append(weight.data(), weight.size() * 4), weight.size() * 4, 34962), 5126, count, "VEC4");
   meshes << ",\"JOINTS_0\":" << aJoint << ",\"WEIGHTS_0\":" << aWeight;
  }
  meshes << "},\"indices\":" << aIndex << ",\"material\":" << object.material << "}]}";
 }
 size_t inverseBindAccessor = 0;
 if (skinned) {
  std::vector<float> matrices; for (auto& b : model.bones) for (int i = 0; i < 16; ++i) { const int r = i % 4, c = i / 4; matrices.push_back(b.inverseBind[size_t(i)] * ((r == 2) != (c == 2) ? -1.f : 1.f)); }
  inverseBindAccessor = accessor(view(append(matrices.data(), matrices.size() * 4), matrices.size() * 4, 0), 5126, model.bones.size(), "MAT4");
 }
 const size_t objectBase = model.bones.size();
 for (size_t o = 0; o < model.objects.size(); ++o) { nodes << (objectBase + o ? "," : "") << "{\"name\":\"" << escape(model.objects[o].name) << "\",\"mesh\":" << o; if (skinned) nodes << ",\"skin\":0"; nodes << '}'; roots.push_back(objectBase + o); }
 json << "{\"asset\":{\"version\":\"2.0\",\"generator\":\"Engine999 character creator\"},\"scene\":0,\"scenes\":[{\"nodes\":[";
 for (size_t i = 0; i < roots.size(); ++i) json << (i ? "," : "") << roots[i];
 json << "]}],\"nodes\":[" << nodes.str() << "],\"meshes\":[" << meshes.str() << "],\"materials\":[" << materials.str() << ']';
 if (skinned) { json << ",\"skins\":[{\"inverseBindMatrices\":" << inverseBindAccessor << ",\"joints\":["; for (size_t i = 0; i < model.bones.size(); ++i) json << (i ? "," : "") << i; json << "]"; if (!roots.empty()) json << ",\"skeleton\":" << roots.front(); json << "}]"; }
 align();
 json << ",\"accessors\":["; for (size_t i = 0; i < accessors.size(); ++i) json << (i ? "," : "") << accessors[i];
 json << "],\"bufferViews\":["; for (size_t i = 0; i < views.size(); ++i) json << (i ? "," : "") << views[i];
 json << "],\"buffers\":[{\"byteLength\":" << bin.size() << "}]}";
 std::string text = json.str(); while (text.size() % 4) text.push_back(' ');
 const std::uint32_t total = std::uint32_t(12 + 8 + text.size() + 8 + bin.size());
 auto temporary = path; temporary += ".tmp";
 {
  std::ofstream out(temporary, std::ios::binary | std::ios::trunc); if (!out) Fail("cannot write " + path.u8string());
  auto u32 = [&](std::uint32_t value) { out.write(reinterpret_cast<const char*>(&value), 4); };
  u32(0x46546C67); u32(2); u32(total); u32(std::uint32_t(text.size())); u32(0x4E4F534A); out.write(text.data(), std::streamsize(text.size()));
  u32(std::uint32_t(bin.size())); u32(0x004E4942); out.write(bin.data(), std::streamsize(bin.size())); if (!out) Fail("cannot write " + path.u8string());
 }
 std::filesystem::rename(temporary, path);
}
}