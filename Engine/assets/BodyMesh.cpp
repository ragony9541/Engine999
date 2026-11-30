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
// Surface nets: one vertex per sign-changing cell (mean of its edge crossings, then projected onto the surface), one
// quad per sign-changing grid edge. Triangles wind so that cross(b - a, c - a) points outward (E999 convention).
void Polygonise(const Grid& g, std::vector<V>& positions, std::vector<V>& normals, std::vector<std::uint32_t>& indices) {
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
struct Anatomy {
 const BodySkeleton& s; const HumanBody& body; float H, u; // stature; head unit (stature x head size)
 V P(const std::string& n) const { const int i = s.Find(n); if (i < 0) Fail("internal: bone " + n); return FromX(s.bones[size_t(i)].head); }
 V T(const std::string& n) const { const int i = s.Find(n); if (i < 0) Fail("internal: bone " + n); return FromX(s.bones[size_t(i)].tail); }
 float v(const char* key) const { return body.Value(key); }
 V craniumCenter, craniumRadii, skullJoint, ribFront; float hipY = 0, waistY = 0, backZ = 0;
};
Anatomy MakeAnatomy(const BodySkeleton& s, const HumanBody& body) {
 Anatomy a{s, body, s.stature, s.stature * body.Value("head")};
 a.skullJoint = a.P("skull"); a.craniumCenter = a.skullJoint + V{0, .046f * a.u, .006f * a.u}; a.craniumRadii = {.044f * a.u, .048f * a.u, .054f * a.u};
 a.hipY = a.P("pelvis").y; a.waistY = a.P("L3").y; a.backZ = a.P("T8").z - .03f * a.H; return a;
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
 const float neck = A.v("neckGirth") * (.93f + .12f * sex) * (.95f + .1f * muscle);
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
 // Head: cranium, face mass, jaw line and chin, cheekbones, brow ridge, nose, lips, ears; then the eye sockets and
 // the mouth line are carved.
 // Facial thirds (Farkas): brow line about J + .043 u, nose base about J - .002 u, chin about J - .038 u; the eyes sit at
 // the head's vertical middle, one eye-width apart; the mouth a third of the way from the nose base to the chin.
 const V J = A.skullJoint; const float faceWidth = A.v("faceWidth"), jaw = A.v("jaw") * (.93f + .1f * sex), chin = A.v("chin"), chinForward = A.v("chinForward");
 m.push_back(Ellipsoid(A.craniumCenter, A.craniumRadii, .02f * u));
 m.push_back(Ellipsoid(J + V{0, .018f * u, .028f * u}, V{.036f * faceWidth, .034f, .035f} * u, .022f * u)); // mid-face
 m.push_back(Ellipsoid(J + V{0, -.012f * u * chin, .03f * u}, V{.026f * jaw, .024f * chin, .03f} * u, .016f * u)); // lower face
 const V chinPoint = J + V{0, -.034f * u * chin, (.055f + .007f * chinForward) * u};
 for (int side : {-1, 1}) m.push_back(Cone(J + V{side * .029f * u * jaw, .002f * u, .006f * u}, chinPoint + V{side * .009f * u, .002f * u, -.006f * u}, .0055f * u * (.9f + .2f * sex), .0055f * u, .012f * u));
 m.push_back(Ellipsoid(chinPoint, V{.011f * (.9f + .2f * sex), .008f, .008f} * u, .01f * u));
 for (int side : {-1, 1}) m.push_back(Ellipsoid(J + V{side * .023f * u * faceWidth, .012f * u, .048f * u}, V{.011f, .01f, .01f} * (u * (1.05f - .15f * sex)), .014f * u)); // cheeks (soft tissue)
 const float cheek = .5f + .8f * A.v("cheekbones");
 for (int side : {-1, 1}) m.push_back(Ellipsoid(J + V{side * .031f * u * faceWidth, .014f * u, .04f * u}, V{.009f, .005f, .008f} * (u * cheek), .012f * u));
 const float brow = A.v("brow");
 m.push_back(Cone(J + V{-.024f * u, .042f * u, .057f * u}, J + V{.024f * u, .042f * u, .057f * u}, .0045f * u * (.5f + .8f * brow), .0045f * u * (.5f + .8f * brow), .018f * u));
 const float noseLength = A.v("noseLength"), noseWidth = A.v("noseWidth"), bridge = A.v("noseBridge");
 const V noseTop = J + V{0, .034f * u, .06f * u}, noseTip = J + V{0, (.034f - .029f * noseLength) * u, (.074f + .008f * (bridge - .5f)) * u};
 m.push_back(Cone(noseTop, noseTip, .0038f * u * (.85f + .3f * bridge), .005f * u * noseWidth, .007f * u, .8f, {1, 0, 0}));
 for (int side : {-1, 1}) m.push_back(Ellipsoid(noseTip + V{side * .0072f * u * noseWidth, -.0012f * u, -.0072f * u}, V{.0045f, .0038f, .0048f} * (u * noseWidth), .004f * u));
 const float noseBase = noseTip.y - .004f * u, chinBottom = chinPoint.y - .006f * u;
 const float lips = A.v("lips"), mouth = A.v("mouthWidth"), mouthY = noseBase + (chinBottom - noseBase) * .34f;
 m.push_back(Ellipsoid({0, mouthY + .0028f * u, J.z + .0635f * u}, V{.0125f * mouth, .0025f * lips, .0034f} * u, .004f * u));
 m.push_back(Ellipsoid({0, mouthY - .0032f * u, J.z + .062f * u}, V{.011f * mouth, .0031f * lips, .0037f} * u, .004f * u));
 const float ears = A.v("ears");
 for (int side : {-1, 1}) m.push_back(Ellipsoid(J + V{side * .045f * u, .021f * u, -.004f * u}, V{.005f, .02f * ears, .011f * ears} * u, .005f * u, Norm({1, 0, side * -.35f})));
 // Eyelid openings: almond-shaped cuts in front of each eyeball (the skin covers the rest of the ball), with a soft
 // upper-lid fold above.
 for (int side : {-1, 1}) {
  const char* name = side < 0 ? "eye_L" : "eye_R"; const V eye = A.P(name); const float r = A.s.bones[size_t(A.s.Find(name))].radius0;
  m.push_back(Ellipsoid(eye + V{0, .72f * r, .45f * r}, V{1.25f * r, .32f * r, .75f * r}, .004f * u, Norm({1, side * .06f, 0})));
  m.push_back(Carve(Ellipsoid(eye + V{side * .05f * r, .05f * r, .9f * r}, V{1.42f * r, .58f * r, .95f * r}, .0025f * u, Norm({1, side * .08f, 0}))));
 }
 m.push_back(Carve(Ellipsoid({0, mouthY, J.z + .071f * u}, V{.0142f * mouth, .0006f, .008f} * u, .0012f * u)));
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
 if (!std::isfinite(options.cell) || options.cell < .0025f || options.cell > .03f) Fail("cell must be 0.0025..0.03 m");
 CharacterBuild build; build.skeleton = BuildSkeleton(body); const auto& skeleton = build.skeleton; const Anatomy A = MakeAnatomy(skeleton, body); const float H = A.H;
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
  const Grid grid = Evaluate(masses, lo, hi, options.cell);
  std::vector<V> positions, normals; std::vector<std::uint32_t> indices; Polygonise(grid, positions, normals, indices);
  AssetMesh mesh = MakeMesh("Body", positions, normals, indices, H);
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
  const V J = A.skullJoint; const float u = A.u; std::vector<char> lip(main.vertices.size(), 0);
  const float noseBase = J.y + (.034f - .029f * body.Value("noseLength")) * u - .004f * u, chinBottom = J.y - .034f * u * body.Value("chin") - .006f * u; // as in SculptBody
  const float mouthY = noseBase + (chinBottom - noseBase) * .34f, mouth = body.Value("mouthWidth"), lipsValue = body.Value("lips");
  for (size_t i = 0; i < main.vertices.size(); ++i) {
   const V p = FromA(main.vertices[i].position); if (p.z < J.z + .058f * u) continue;
   const float dx = p.x / (.0118f * u * mouth), dy = (p.y - mouthY + .0003f * u) / (.006f * u * lipsValue);
   lip[i] = dx * dx + dy * dy < 1 ? 1 : 0;
  }
  AddObject(model, Extract(main, lip, "Lips"), lips); Compact(main);
 }
 for (auto& mesh : bodyMeshes) { Compact(mesh); AddObject(model, std::move(mesh), skin); }
 // Eyes on the eye bones: sclera, iris (about 12 mm across) and pupil caps.
 if (options.eyes && body.base.empty()) {
  AssetMesh sclera, iris, pupil; sclera.name = "Eyes"; iris.name = "Irises"; pupil.name = "Pupils";
  for (const char* name : {"eye_L", "eye_R"}) {
   const int bone = skeleton.Find(name); const auto& b = skeleton.bones[size_t(bone)]; const V c = FromX(b.head); const float r = b.radius0;
   AddSphere(sclera, c, r, 3.14159265f, std::uint32_t(bone)); AddSphere(iris, c, r * 1.004f, .52f, std::uint32_t(bone), 6); AddSphere(pupil, c, r * 1.008f, .2f, std::uint32_t(bone), 3);
  }
  AssetMaterial white = MakeMaterial("Sclera", Linear({.92f, .9f, .87f}), .12f); white.wetness = .9f;
  AddObject(model, std::move(sclera), white); AddObject(model, std::move(iris), MakeMaterial("Iris", Linear(body.Color("iris")), .1f)); AddObject(model, std::move(pupil), MakeMaterial("Pupil", {.005f, .005f, .005f, 1}, .05f));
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
