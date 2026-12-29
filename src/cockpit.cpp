// SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com>

#include "cockpit.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <iterator>
#include <utility>

#include "rift.hpp"

namespace {

constexpr double PI = 3.14159265358979323846;

using Vec3 = std::array<float, 3>;
using Color = std::array<float, 3>;

struct Mat
{
  Color color;
  float rough;
  float metal;
  float ao = 1.0f;
  float emissive = 0.0f;
};

// Scavenger Mk IV palette: weathered industrial slate-blue steel echoing the original
// C64 rover cockpit, paired with dark gunmetal armor framing, charcoal anti-glare surfaces,
// brushed alloy fasteners, and cyan/amber indicator accents.
constexpr Mat MAT_HULL_BLUE = {{0.24f, 0.27f, 0.44f}, 0.58f, 0.35f, 1.0f, 0.0f};
constexpr Mat MAT_HULL_DARK = {{0.14f, 0.16f, 0.26f}, 0.62f, 0.42f, 1.0f, 0.0f};
constexpr Mat MAT_ARMOR = {{0.16f, 0.18f, 0.22f}, 0.52f, 0.58f, 1.0f, 0.0f};
constexpr Mat MAT_FRAME = {{0.11f, 0.12f, 0.16f}, 0.46f, 0.68f, 1.0f, 0.0f};
constexpr Mat MAT_COAMING = {{0.08f, 0.09f, 0.11f}, 0.85f, 0.12f, 1.0f, 0.0f};
constexpr Mat MAT_RECESSED = {{0.05f, 0.055f, 0.075f}, 0.82f, 0.20f, 0.55f, 0.0f};
constexpr Mat MAT_STEEL = {{0.42f, 0.46f, 0.52f}, 0.34f, 0.82f, 1.0f, 0.0f};
constexpr Mat MAT_CYAN_TRIM = {{0.30f, 0.58f, 0.60f}, 0.38f, 0.55f, 1.0f, 0.0f};
constexpr Mat MAT_FLOOR = {{0.09f, 0.10f, 0.12f}, 0.72f, 0.45f, 0.75f, 0.0f};
constexpr Mat MAT_SEAT = {{0.12f, 0.11f, 0.13f}, 0.90f, 0.05f, 0.85f, 0.0f};
constexpr Mat MAT_GRIP = {{0.09f, 0.09f, 0.10f}, 0.78f, 0.15f, 1.0f, 0.0f};
constexpr Mat MAT_CAUTION = {{0.68f, 0.50f, 0.12f}, 0.55f, 0.15f, 1.0f, 0.0f};
constexpr Mat MAT_TRIGGER = {{0.76f, 0.14f, 0.12f}, 0.35f, 0.20f, 1.0f, 0.35f};
constexpr Mat MAT_LED_CYAN = {{0.28f, 0.85f, 0.92f}, 0.25f, 0.10f, 1.0f, 0.95f};
constexpr Mat MAT_LED_GREEN = {{0.24f, 0.88f, 0.38f}, 0.25f, 0.10f, 1.0f, 0.90f};
constexpr Mat MAT_LED_AMBER = {{0.95f, 0.58f, 0.12f}, 0.25f, 0.10f, 1.0f, 0.90f};
// Special emissive channels handled dynamically in the cockpit shader:
// emissive > 1.5 -> tactical alert strip (cyan normal, pulsing red during saucer attack)
// emissive > 2.5 -> headlight status lamp (dim off, warm white when headlight is on)
constexpr Mat MAT_ALERT_STRIP = {{0.25f, 0.80f, 0.88f}, 0.25f, 0.10f, 1.0f, 2.0f};
constexpr Mat MAT_HEADLIGHT_LED = {{0.95f, 0.90f, 0.72f}, 0.25f, 0.10f, 1.0f, 3.0f};
constexpr Mat MAT_GLASS = {{0.65f, 0.78f, 0.88f}, 0.08f, 0.10f, 1.0f, 0.0f};

Vec3 operator+(Vec3 a, Vec3 b) { return {a[0] + b[0], a[1] + b[1], a[2] + b[2]}; }
Vec3 operator-(Vec3 a, Vec3 b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
Vec3 operator*(Vec3 a, float s) { return {a[0] * s, a[1] * s, a[2] * s}; }

float dot(Vec3 a, Vec3 b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }

Vec3 cross(Vec3 a, Vec3 b)
{
  return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
}

Vec3 normalize(Vec3 v)
{
  float const len = std::sqrt(dot(v, v));
  return len > 1e-6f ? v * (1.0f / len) : Vec3{0, 1, 0};
}

/** Local right-handed basis for placing tilted panels and boxes */
struct Frame
{
  Vec3 origin{0, 0, 0};
  Vec3 right{1, 0, 0};
  Vec3 up{0, 1, 0};
  Vec3 forward{0, 0, 1}; // points toward the pilot (+Z) by default

  Vec3 point(float x, float y, float z) const
  {
    return origin + right * x + up * y + forward * z;
  }

  Vec3 dir(float x, float y, float z) const { return normalize(right * x + up * y + forward * z); }
};

/** Yaw around +Y (positive turns right side toward -Z) then pitch around local +X
    (positive tilts top edge toward -Z, facing upward toward the pilot). */
Frame make_frame(Vec3 origin, float yaw_deg, float pitch_deg)
{
  float const y = yaw_deg * static_cast<float>(PI / 180.0);
  float const p = pitch_deg * static_cast<float>(PI / 180.0);
  float const cy = std::cos(y);
  float const sy = std::sin(y);
  float const cp = std::cos(p);
  float const sp = std::sin(p);
  Vec3 const right = {cy, 0, -sy};
  Vec3 const back0 = {sy, 0, cy};
  Vec3 const up = {back0[0] * (-sp), cp, back0[2] * (-sp)};
  Vec3 const forward = {back0[0] * cp, sp, back0[2] * cp};
  return {origin, right, up, forward};
}

class Builder
{
public:
  explicit Builder(std::vector<CockpitVertex>& out) : m_out(out) {}

  void tri(Vec3 a, Vec3 b, Vec3 c, Vec3 n, Mat const& m, std::array<float, 2> ua,
           std::array<float, 2> ub, std::array<float, 2> uc, float ao_a = 1, float ao_b = 1,
           float ao_c = 1, std::array<float, 2> size = {0, 0})
  {
    auto const push = [&](Vec3 p, std::array<float, 2> uv, float ao) {
      m_out.push_back({p[0], p[1], p[2], n[0], n[1], n[2], m.color[0], m.color[1], m.color[2],
                       m.rough, m.metal, m.ao * ao, m.emissive, uv[0], uv[1], size[0], size[1]});
    };
    push(a, ua, ao_a);
    push(b, ub, ao_b);
    push(c, uc, ao_c);
  }

  /** Counterclockwise quad as seen from the side the normal points to */
  void quad(Vec3 p00, Vec3 p10, Vec3 p11, Vec3 p01, Mat const& m, float ao_bot = 1, float ao_top = 1)
  {
    Vec3 const n = normalize(cross(p10 - p00, p01 - p00));
    float const w = std::sqrt(dot(p10 - p00, p10 - p00));
    float const h = std::sqrt(dot(p01 - p00, p01 - p00));
    tri(p00, p10, p11, n, m, {0, 0}, {w, 0}, {w, h}, ao_bot, ao_bot, ao_top, {w, h});
    tri(p00, p11, p01, n, m, {0, 0}, {w, h}, {0, h}, ao_bot, ao_top, ao_top, {w, h});
  }

  /** Quad of a round surface, n0 is the normal at p00 and p01, n1 at the others */
  void round_quad(Vec3 p00, Vec3 p10, Vec3 p11, Vec3 p01, Vec3 n0, Vec3 n1, Mat const& m)
  {
    size_t const first = m_out.size();
    quad(p00, p10, p11, p01, m);
    std::array<Vec3, 6> const normals = {n0, n1, n1, n0, n1, n0};
    for (size_t i = 0; i < normals.size(); ++i) {
      CockpitVertex& v = m_out[first + i];
      v.nx = normals[i][0];
      v.ny = normals[i][1];
      v.nz = normals[i][2];
      v.width = v.height = 0;
    }
  }

  /** Axis-aligned box in a local frame: [x0..x1] x [y0..y1] x [z0..z1] */
  void box(Frame const& f, float x0, float x1, float y0, float y1, float z0, float z1,
           Mat const& m, unsigned skip_faces = 0)
  {
    Vec3 const v000 = f.point(x0, y0, z0);
    Vec3 const v100 = f.point(x1, y0, z0);
    Vec3 const v110 = f.point(x1, y1, z0);
    Vec3 const v010 = f.point(x0, y1, z0);
    Vec3 const v001 = f.point(x0, y0, z1);
    Vec3 const v101 = f.point(x1, y0, z1);
    Vec3 const v111 = f.point(x1, y1, z1);
    Vec3 const v011 = f.point(x0, y1, z1);
    if (!(skip_faces & 1u)) { quad(v001, v101, v111, v011, m); } // +z (front/toward pilot)
    if (!(skip_faces & 2u)) { quad(v100, v000, v010, v110, m); } // -z (back)
    if (!(skip_faces & 4u)) { quad(v011, v111, v110, v010, m); } // +y (top)
    if (!(skip_faces & 8u)) { quad(v000, v100, v101, v001, m); } // -y (bottom)
    if (!(skip_faces & 16u)) { quad(v101, v100, v110, v111, m); } // +x (right)
    if (!(skip_faces & 32u)) { quad(v000, v001, v011, v010, m); } // -x (left)
  }

  /** Tapered frustum/prism connecting a back rectangle (z0) to a front rectangle (z1) */
  void frustum(Frame const& f, float bx0, float bx1, float by0, float by1, float z0,
               float fx0, float fx1, float fy0, float fy1, float z1, Mat const& m,
               unsigned skip_faces = 0)
  {
    Vec3 const b00 = f.point(bx0, by0, z0);
    Vec3 const b10 = f.point(bx1, by0, z0);
    Vec3 const b11 = f.point(bx1, by1, z0);
    Vec3 const b01 = f.point(bx0, by1, z0);
    Vec3 const f00 = f.point(fx0, fy0, z1);
    Vec3 const f10 = f.point(fx1, fy0, z1);
    Vec3 const f11 = f.point(fx1, fy1, z1);
    Vec3 const f01 = f.point(fx0, fy1, z1);
    if (!(skip_faces & 1u)) { quad(f00, f10, f11, f01, m); }
    if (!(skip_faces & 2u)) { quad(b10, b00, b01, b11, m); }
    if (!(skip_faces & 4u)) { quad(f01, f11, b11, b01, m); }
    if (!(skip_faces & 8u)) { quad(b00, b10, f10, f00, m); }
    if (!(skip_faces & 16u)) { quad(f10, b10, b11, f11, m); }
    if (!(skip_faces & 32u)) { quad(b00, f00, f01, b01, m); }
  }

  /** Hollow rectangular bezel frame around an inner opening in the +Z plane */
  void bezel(Frame const& f, float outer_x0, float outer_x1, float outer_y0, float outer_y1,
             float inner_x0, float inner_x1, float inner_y0, float inner_y1,
             float z_back, float z_front, Mat const& outer_mat, Mat const& recess_mat)
  {
    // Four front bezel strips
    box(f, outer_x0, outer_x1, inner_y1, outer_y1, z_back, z_front, outer_mat, 2u);
    box(f, outer_x0, outer_x1, outer_y0, inner_y0, z_back, z_front, outer_mat, 2u);
    box(f, outer_x0, inner_x0, inner_y0, inner_y1, z_back, z_front, outer_mat, 2u);
    box(f, inner_x1, outer_x1, inner_y0, inner_y1, z_back, z_front, outer_mat, 2u);

    // Dark recessed inner walls facing the opening
    Vec3 const b00 = f.point(inner_x0, inner_y0, z_back);
    Vec3 const b10 = f.point(inner_x1, inner_y0, z_back);
    Vec3 const b11 = f.point(inner_x1, inner_y1, z_back);
    Vec3 const b01 = f.point(inner_x0, inner_y1, z_back);
    Vec3 const f00 = f.point(inner_x0, inner_y0, z_front);
    Vec3 const f10 = f.point(inner_x1, inner_y0, z_front);
    Vec3 const f11 = f.point(inner_x1, inner_y1, z_front);
    Vec3 const f01 = f.point(inner_x0, inner_y1, z_front);
    quad(b01, b11, f11, f01, recess_mat, 0.55f, 0.9f); // top inner wall (faces down)
    quad(f00, f10, b10, b00, recess_mat, 0.9f, 0.55f); // bottom inner wall (faces up)
    quad(f00, b00, b01, f01, recess_mat, 0.55f, 0.9f); // left inner wall (faces right)
    quad(b10, f10, f11, b11, recess_mat, 0.55f, 0.9f); // right inner wall (faces left)
  }

  /** Cylinder along local +Y in frame f, from y0 to y1 */
  void cylinder_y(Frame const& f, float cx, float cz, float y0, float y1, float r0, float r1,
                  int sides, Mat const& m, bool cap_top = true, bool cap_bot = true)
  {
    float const step = 2.0f * static_cast<float>(PI) / static_cast<float>(sides);
    for (int i = 0; i < sides; ++i) {
      float const a0 = static_cast<float>(i) * step;
      float const a1 = static_cast<float>(i + 1) * step;
      float const c0 = std::cos(a0), s0 = std::sin(a0);
      float const c1 = std::cos(a1), s1 = std::sin(a1);
      Vec3 const p00 = f.point(cx + r0 * c0, y0, cz + r0 * s0);
      Vec3 const p10 = f.point(cx + r0 * c1, y0, cz + r0 * s1);
      Vec3 const p11 = f.point(cx + r1 * c1, y1, cz + r1 * s1);
      Vec3 const p01 = f.point(cx + r1 * c0, y1, cz + r1 * s0);
      float const slope = (r0 - r1) / (y1 - y0);
      round_quad(p10, p00, p01, p11, f.dir(c1, slope, s1), f.dir(c0, slope, s0), m);
      if (cap_top && r1 > 1e-4f) {
        Vec3 const top_c = f.point(cx, y1, cz);
        Vec3 const n = f.dir(0, 1, 0);
        tri(top_c, p11, p01, n, m, {0, 0}, {r1 * c1, r1 * s1}, {r1 * c0, r1 * s0});
      }
      if (cap_bot && r0 > 1e-4f) {
        Vec3 const bot_c = f.point(cx, y0, cz);
        Vec3 const n = f.dir(0, -1, 0);
        tri(bot_c, p00, p10, n, m, {0, 0}, {r0 * c0, r0 * s0}, {r0 * c1, r0 * s1});
      }
    }
  }

  /** Cylinder along local +Z in frame f (for pipes, conduits, push-buttons) */
  void cylinder_z(Frame const& f, float cx, float cy, float z0, float z1, float r, int sides,
                  Mat const& m)
  {
    float const step = 2.0f * static_cast<float>(PI) / static_cast<float>(sides);
    for (int i = 0; i < sides; ++i) {
      float const a0 = static_cast<float>(i) * step;
      float const a1 = static_cast<float>(i + 1) * step;
      float const c0 = std::cos(a0), s0 = std::sin(a0);
      float const c1 = std::cos(a1), s1 = std::sin(a1);
      Vec3 const p00 = f.point(cx + r * c0, cy + r * s0, z0);
      Vec3 const p10 = f.point(cx + r * c1, cy + r * s1, z0);
      Vec3 const p11 = f.point(cx + r * c1, cy + r * s1, z1);
      Vec3 const p01 = f.point(cx + r * c0, cy + r * s0, z1);
      round_quad(p00, p10, p11, p01, f.dir(c0, s0, 0), f.dir(c1, s1, 0), m);
    }
  }

  /** Row of small metallic rivets along local X */
  void rivet_row(Frame const& f, float x0, float x1, int count, float y, float z, float size,
                 Mat const& m)
  {
    for (int i = 0; i < count; ++i) {
      float const t = count > 1 ? static_cast<float>(i) / static_cast<float>(count - 1) : 0.5f;
      float const x = x0 + (x1 - x0) * t;
      box(f, x - size, x + size, y - size, y + size, z, z + size * 0.9f, m, 2u);
    }
  }

  /** A solid structural strut connecting two rectangles in world/seat space */
  void beam(Vec3 a0, Vec3 a1, Vec3 a2, Vec3 a3, Vec3 b0, Vec3 b1, Vec3 b2, Vec3 b3, Mat const& m,
            bool cap_a = true, bool cap_b = true)
  {
    quad(a0, a1, b1, b0, m);
    quad(a1, a2, b2, b1, m);
    quad(a2, a3, b3, b2, m);
    quad(a3, a0, b0, b3, m);
    if (cap_a) { quad(a3, a2, a1, a0, m); }
    if (cap_b) { quad(b0, b1, b2, b3, m); }
  }

private:
  std::vector<CockpitVertex>& m_out;
};

void add_screen(std::vector<CockpitScreenVertex>& out, Frame const& f, float x0, float x1,
                float y0, float y1, float z, int area_x, int area_y, int area_w, int area_h,
                int kind)
{
  Vec3 const bl = f.point(x0, y0, z);
  Vec3 const br = f.point(x1, y0, z);
  Vec3 const tr = f.point(x1, y1, z);
  Vec3 const tl = f.point(x0, y1, z);
  auto const ax = static_cast<float>(area_x);
  auto const ay = static_cast<float>(area_y);
  auto const aw = static_cast<float>(area_w);
  auto const ah = static_cast<float>(area_h);
  auto const k = static_cast<float>(kind);
  // v=0 is top of the C64 area, v=1 is bottom
  auto const v = [&](Vec3 p, float u, float tv) {
    return CockpitScreenVertex{p[0], p[1], p[2], u, tv, ax, ay, aw, ah, k};
  };
  out.push_back(v(bl, 0, 1));
  out.push_back(v(br, 1, 1));
  out.push_back(v(tr, 1, 0));
  out.push_back(v(bl, 0, 1));
  out.push_back(v(tr, 1, 0));
  out.push_back(v(tl, 0, 0));
}

void build_overhead_console(Builder& b, std::vector<CockpitScreenVertex>& screens)
{
  // Overhead riveted bulkhead beam above the windshield (bottom edge stays above y/d = +0.275)
  Frame const brow = make_frame({0.0f, 0.340f, -0.800f}, 0.0f, -15.5f);

  // Main overhead armor backing & brow flange (recessed behind all 6 CRT screen planes)
  b.box(brow, -0.765f, 0.765f, -0.095f, 0.112f, -0.145f, -0.024f, MAT_HULL_BLUE, 2u);
  // Heavy top sun-hood visor overhanging the 6 CRTs
  b.frustum(brow, -0.775f, 0.775f, 0.094f, 0.125f, -0.145f,
            -0.745f, 0.745f, 0.096f, 0.122f, 0.032f, MAT_ARMOR);
  // Lower riveted flange framing the top of the windshield
  b.box(brow, -0.775f, 0.775f, -0.106f, -0.088f, -0.110f, 0.012f, MAT_FRAME);
  b.rivet_row(brow, -0.700f, 0.700f, 18, -0.097f, 0.012f, 0.0045f, MAT_STEEL);

  // Iconic central vertical ribbed cable spine (between left 3 and right 3 CRTs)
  b.box(brow, -0.036f, 0.036f, -0.092f, 0.098f, -0.015f, 0.010f, MAT_HULL_DARK, 2u);
  b.cylinder_y(brow, -0.014f, 0.006f, -0.085f, 0.094f, 0.008f, 0.008f, 12, MAT_STEEL, false, false);
  b.cylinder_y(brow, +0.014f, 0.006f, -0.085f, 0.094f, 0.008f, 0.008f, 12, MAT_STEEL, false, false);
  for (int i = 0; i < 6; ++i) {
    float const y = -0.068f + static_cast<float>(i) * 0.027f;
    b.box(brow, -0.026f, 0.026f, y - 0.004f, y + 0.004f, 0.004f, 0.016f, MAT_FRAME, 2u);
  }

  // Corner tactical alert strips tucked at the outer edges of the overhead brow
  for (float side : {-1.0f, 1.0f}) {
    float const x0 = side < 0 ? -0.738f : 0.706f;
    float const x1 = side < 0 ? -0.706f : 0.738f;
    b.box(brow, x0, x1, -0.075f, 0.075f, -0.016f, 0.002f, MAT_FRAME, 2u);
    b.box(brow, x0 + 0.008f, x1 - 0.008f, -0.055f, 0.055f, 0.001f, 0.008f, MAT_ALERT_STRIP, 2u);
  }

  // Six overhead CRT Video Display Units:
  // 0: Directional (K), 1: Aux 1 (X), 2: Drive Status (M/N),
  // 3: Power Reserve (O/P/Q), 4: Aux 2 (X), 5: Chromo-Quantized Shields (R)
  constexpr std::array<int, 6> MONITOR_X = {12, 60, 108, 172, 220, 268};
  constexpr std::array<float, 6> MONITOR_CX = {-0.578f, -0.365f, -0.152f, 0.152f, 0.365f, 0.578f};
  constexpr std::array<float, 6> MONITOR_YAW = {6.0f, 3.0f, 0.5f, -0.5f, -3.0f, -6.0f};
  constexpr std::array<float, 6> MONITOR_DZ = {0.018f, 0.007f, 0.000f, 0.000f, 0.007f, 0.018f};

  for (size_t i = 0; i < 6; ++i) {
    Vec3 const pos = brow.point(MONITOR_CX[i], 0.008f, MONITOR_DZ[i]);
    Frame const mf = make_frame(pos, MONITOR_YAW[i], -15.5f);

    // Outer metallic housing + dark recessed CRT shroud
    constexpr float HW = 0.098f; // outer half-width
    constexpr float HH = 0.075f; // outer half-height
    constexpr float SW = 0.086f; // screen half-width  (0.172 m)
    constexpr float SH = 0.064f; // screen half-height (0.128 m -> aspect 1.344 == C64 40*0.9365/28)
    b.bezel(mf, -HW, HW, -HH, HH, -SW, SW, -SH, SH, -0.016f, 0.006f, MAT_ARMOR, MAT_RECESSED);
    // Subtle light cyan/steel trim strip along the top/bottom CRT bezel edges
    b.box(mf, -SW, SW, SH + 0.002f, SH + 0.006f, 0.005f, 0.008f, MAT_CYAN_TRIM, 2u);
    b.box(mf, -SW, SW, -SH - 0.006f, -SH - 0.002f, 0.005f, 0.008f, MAT_STEEL, 2u);
    // Recessed sun-hood brow over each individual CRT
    b.frustum(mf, -HW, HW, HH - 0.006f, HH + 0.006f, -0.018f,
              -HW + 0.004f, HW - 0.004f, HH - 0.004f, HH + 0.005f, 0.022f, MAT_FRAME);

    // 3 chunky control keys below each CRT (echoing the 3 black buttons under each C64 monitor)
    for (int k = -1; k <= 1; ++k) {
      float const kx = static_cast<float>(k) * 0.036f;
      b.box(mf, kx - 0.013f, kx + 0.013f, -HH - 0.015f, -HH - 0.003f, -0.018f, 0.004f,
            MAT_COAMING, 2u);
    }

    // Live C64 CRT display quad (in front of backing box, recessed cleanly inside bezel)
    add_screen(screens, mf, -SW, SW, -SH, SH, -0.010f, VIEW_X + MONITOR_X[i], 42, 40, 28, 0);
  }
}

void build_lower_console(Builder& b, std::vector<CockpitScreenVertex>& screens)
{
  // Anti-glare dash coaming right below the windshield (top stays below y/d = -0.275,
  // seals cleanly into both A-pillars with zero light leaks)
  Frame const dash = make_frame({0.0f, -0.238f, -0.865f}, 0.0f, 0.0f);
  b.frustum(dash, -0.870f, 0.870f, -0.016f, 0.000f, -0.075f,
            -0.840f, 0.840f, -0.012f, 0.000f, 0.012f, MAT_COAMING);
  // Subtle structural hood ribs across the glare shield
  for (float x : {-0.54f, -0.27f, 0.0f, 0.27f, 0.54f}) {
    b.box(dash, x - 0.010f, x + 0.010f, -0.002f, 0.004f, -0.060f, 0.008f, MAT_FRAME, 8u);
  }

  // Upper option indicator strip + wide backlit message/option LCD bar
  Frame const msg_f = make_frame({0.0f, -0.290f, -0.822f}, 0.0f, 22.0f);
  constexpr float MSG_HW = 0.680f; // 1.360 m wide -> exact alignment for 4 option lamps + text
  // Backing housing under the glare shield, extending cleanly out to the side walls
  b.box(msg_f, -0.850f, 0.850f, -0.056f, 0.048f, -0.100f, -0.012f, MAT_HULL_DARK, 2u);
  // Wide bezel around the backlit LCD message strip
  b.bezel(msg_f, -MSG_HW - 0.018f, MSG_HW + 0.018f, -0.032f, 0.014f,
          -MSG_HW, MSG_HW, -0.024f, 0.010f, -0.010f, 0.006f, MAT_ARMOR, MAT_RECESSED);
  // Live Message/Option Readout LCD (x = 32..352, y = 188..196)
  add_screen(screens, msg_f, -MSG_HW, MSG_HW, -0.024f, 0.010f, -0.005f, VIEW_X, 188, VIEW_WIDTH, 8,
             1);

  // 4 upper option selection lamps directly above their option labels (clearly below coaming!)
  constexpr std::array<int, 4> OPT_X = {40, 112, 192, 264};
  for (int opt_x : OPT_X) {
    float const u0 = static_cast<float>(opt_x) / static_cast<float>(VIEW_WIDTH);
    float const u1 = static_cast<float>(opt_x + 16) / static_cast<float>(VIEW_WIDTH);
    float const lx0 = -MSG_HW + u0 * (2.0f * MSG_HW);
    float const lx1 = -MSG_HW + u1 * (2.0f * MSG_HW);
    b.bezel(msg_f, lx0 - 0.012f, lx1 + 0.012f, 0.017f, 0.036f,
            lx0, lx1, 0.020f, 0.033f, -0.010f, 0.006f, MAT_CYAN_TRIM, MAT_RECESSED);
    add_screen(screens, msg_f, lx0, lx1, 0.020f, 0.033f, -0.004f, VIEW_X + opt_x, 183, 16, 4, 3);
  }

  // Central console spine & cyan power bus bar between Slots 2 and 3 (echoing c64.png)
  Frame const spine_f = make_frame({0.0f, -0.370f, -0.785f}, 0.0f, 34.0f);
  b.box(spine_f, -0.044f, 0.044f, -0.048f, 0.042f, -0.100f, 0.006f, MAT_HULL_BLUE, 2u);
  b.box(spine_f, -0.018f, 0.018f, -0.044f, 0.040f, 0.004f, 0.012f, MAT_CYAN_TRIM, 2u);
  b.box(spine_f, -0.005f, 0.005f, -0.042f, 0.038f, 0.010f, 0.015f, MAT_STEEL, 2u);

  // Lower console under-structure & front bulkhead (stays cleanly behind message LCD & all 6 bays)
  Frame const deck_base = make_frame({0.0f, -0.525f, -0.820f}, 0.0f, 0.0f);
  // Sealed front firewall behind the entire lower dashboard (prevents any exterior gaps)
  b.box(deck_base, -0.920f, 0.920f, -0.200f, 0.285f, -0.180f, -0.085f, MAT_HULL_DARK, 2u);
  // Lower knee bolsters tucked underneath the 6 stepped module bays (y <= -0.435)
  b.box(deck_base, -0.860f, -0.135f, -0.200f, 0.090f, -0.095f, 0.045f, MAT_HULL_DARK, 2u);
  b.box(deck_base, 0.135f, 0.860f, -0.200f, 0.090f, -0.095f, 0.045f, MAT_HULL_DARK, 2u);
  // Central recessed footwell bay under the spine (houses the control stick)
  b.box(deck_base, -0.140f, 0.140f, -0.200f, 0.140f, -0.140f, -0.060f, MAT_RECESSED, 2u);
  // Pedestal mount for the joystick emerging cleanly from the central tunnel
  b.frustum(deck_base, -0.095f, 0.095f, -0.200f, -0.010f, -0.065f,
            -0.072f, 0.072f, -0.200f, 0.000f, 0.180f, MAT_ARMOR);
  b.cylinder_y(deck_base, 0.0f, 0.160f, -0.005f, 0.022f, 0.050f, 0.032f, 20, MAT_COAMING);

  // Six-slot stepped wraparound Modular Equipment Deck (Scavenger Mk IV Module Area)
  struct ModuleSlot
  {
    int icon_a_x;
    int icon_b_x;
    int icon_y;
    int sel_x;
    int sel_y;
    float cx, cy, cz;
    float yaw;
  };
  constexpr std::array<ModuleSlot, 6> SLOTS = {{
    {  8,  32, 220,  18, 232, -0.576f, -0.406f, -0.730f,  13.0f},
    { 56,  80, 212,  66, 224, -0.378f, -0.388f, -0.762f,   7.0f},
    {104, 128, 204, 114, 216, -0.164f, -0.370f, -0.785f,   2.0f},
    {176, 200, 204, 186, 216,  0.164f, -0.370f, -0.785f,  -2.0f},
    {224, 248, 212, 234, 224,  0.378f, -0.388f, -0.762f,  -7.0f},
    {272, 296, 220, 282, 232,  0.576f, -0.406f, -0.730f, -13.0f},
  }};

  for (ModuleSlot const& s : SLOTS) {
    Frame const mf = make_frame({s.cx, s.cy, s.cz}, s.yaw, 34.0f);
    constexpr float HW = 0.098f;
    constexpr float HH = 0.048f;

    // Rugged Mk IV modular bay casing (front face recessed behind the icon & lamp planes)
    b.box(mf, -HW, HW, -HH, HH, -0.125f, -0.010f, MAT_HULL_BLUE, 2u);
    // Top ribbed locking deck plate
    b.box(mf, -HW - 0.003f, HW + 0.003f, HH - 0.004f, HH + 0.008f, -0.115f, 0.008f, MAT_ARMOR);
    // Side vertical cartridge clamp rails
    b.box(mf, -HW - 0.004f, -HW + 0.008f, -HH, HH, -0.025f, 0.010f, MAT_FRAME);
    b.box(mf, HW - 0.008f, HW + 0.004f, -HH, HH, -0.025f, 0.010f, MAT_FRAME);
    // Lower riveted skirt connecting down toward the knee bolster
    b.box(mf, -HW + 0.004f, HW - 0.004f, -HH - 0.042f, -HH, -0.095f, -0.004f, MAT_HULL_DARK, 2u);
    b.rivet_row(mf, -HW + 0.020f, HW - 0.020f, 4, -HH - 0.014f, -0.004f, 0.0035f, MAT_STEEL);

    // Two recessed icon windows: Left = System Type, Right = Ancient Maker Insignia
    // Each is 0.072 m wide x 0.038 m tall (aspect 1.89 == C64 16*0.9365 / 8 = 1.873)
    constexpr float IW = 0.072f;
    constexpr float IH = 0.038f;
    constexpr float GAP = 0.012f;
    constexpr float IY0 = 0.001f;
    constexpr float IY1 = IY0 + IH;
    // Left icon socket
    float const ax0 = -GAP * 0.5f - IW;
    float const ax1 = -GAP * 0.5f;
    b.bezel(mf, ax0 - 0.006f, ax1 + 0.006f, IY0 - 0.005f, IY1 + 0.005f,
            ax0, ax1, IY0, IY1, -0.010f, 0.007f, MAT_CYAN_TRIM, MAT_RECESSED);
    add_screen(screens, mf, ax0, ax1, IY0, IY1, -0.003f, VIEW_X + s.icon_a_x, s.icon_y, 16, 8, 2);

    // Right icon socket
    float const bx0 = GAP * 0.5f;
    float const bx1 = GAP * 0.5f + IW;
    b.bezel(mf, bx0 - 0.006f, bx1 + 0.006f, IY0 - 0.005f, IY1 + 0.005f,
            bx0, bx1, IY0, IY1, -0.010f, 0.007f, MAT_CYAN_TRIM, MAT_RECESSED);
    add_screen(screens, mf, bx0, bx1, IY0, IY1, -0.003f, VIEW_X + s.icon_b_x, s.icon_y, 16, 8, 2);

    // Selection indicator light bar directly beneath the two icons (lights bright orange!)
    constexpr float BW = 0.054f; // half-width (0.108 m wide x 0.018 m tall)
    constexpr float BY0 = -0.036f;
    constexpr float BY1 = -0.018f;
    b.bezel(mf, -BW - 0.007f, BW + 0.007f, BY0 - 0.005f, BY1 + 0.005f,
            -BW, BW, BY0, BY1, -0.010f, 0.007f, MAT_STEEL, MAT_RECESSED);
    add_screen(screens, mf, -BW, BW, BY0, BY1, -0.003f, VIEW_X + s.sel_x, s.sel_y, 20, 4, 3);
  }
}

void build_canopy_and_hull(Builder& b, Builder& glass, Builder& shutters)
{
  // --- Front A-Pillars framing the armored windshield ---
  // Kept outside |x|/(-z) > 0.86 so the game's aiming viewport is 100% clear.
  for (float side : {-1.0f, 1.0f}) {
    auto const sx = [&](float v) { return side * v; };
    // Four corners of A-pillar cross-section at bottom (dash level) and top (overhead brow level)
    Vec3 const bot[4] = {
      {sx(0.755f), -0.242f, -0.865f}, // inner-front
      {sx(0.845f), -0.242f, -0.825f}, // outer-front
      {sx(0.845f), -0.242f, -0.745f}, // outer-back
      {sx(0.765f), -0.242f, -0.790f}, // inner-back
    };
    Vec3 const top[4] = {
      {sx(0.735f), 0.255f, -0.825f},
      {sx(0.835f), 0.270f, -0.775f},
      {sx(0.835f), 0.270f, -0.700f},
      {sx(0.745f), 0.255f, -0.745f},
    };
    if (side > 0) {
      b.beam(bot[0], bot[1], bot[2], bot[3], top[0], top[1], top[2], top[3], MAT_FRAME);
    } else {
      b.beam(bot[3], bot[2], bot[1], bot[0], top[3], top[2], top[1], top[0], MAT_FRAME);
    }

    // Interior structural grab handle mounted along each A-pillar
    Frame const grip_f = make_frame({sx(0.758f), 0.01f, -0.750f}, side * (-28.0f), 0.0f);
    b.cylinder_y(grip_f, 0.0f, 0.022f, -0.105f, 0.105f, 0.011f, 0.011f, 14, MAT_STEEL);
    b.box(grip_f, -0.014f, 0.014f, 0.095f, 0.118f, -0.015f, 0.026f, MAT_ARMOR);
    b.box(grip_f, -0.014f, 0.014f, -0.118f, -0.095f, -0.015f, 0.026f, MAT_ARMOR);

    // --- Mid B-Pillars separating armored side quarter-windows from rear hull ---
    Vec3 const b_bot[4] = {
      {sx(0.880f), -0.220f, -0.140f},
      {sx(0.980f), -0.220f, -0.140f},
      {sx(0.980f), -0.220f,  0.000f},
      {sx(0.880f), -0.220f,  0.000f},
    };
    Vec3 const b_top[4] = {
      {sx(0.790f), 0.440f, -0.120f},
      {sx(0.900f), 0.440f, -0.120f},
      {sx(0.900f), 0.440f,  0.020f},
      {sx(0.790f), 0.440f,  0.020f},
    };
    if (side > 0) {
      b.beam(b_bot[0], b_bot[1], b_bot[2], b_bot[3], b_top[0], b_top[1], b_top[2], b_top[3],
             MAT_ARMOR);
    } else {
      b.beam(b_bot[3], b_bot[2], b_bot[1], b_bot[0], b_top[3], b_top[2], b_top[1], b_top[0],
             MAT_ARMOR);
    }

    // Upper canopy rail connecting A-pillar top to B-pillar top (top frame of side window)
    Vec3 const r_a[4] = {
      {sx(0.735f), 0.255f, -0.825f},
      {sx(0.835f), 0.270f, -0.775f},
      {sx(0.820f), 0.455f, -0.765f},
      {sx(0.735f), 0.445f, -0.785f},
    };
    Vec3 const r_b[4] = {
      {sx(0.820f), 0.340f, -0.120f},
      {sx(0.915f), 0.340f, -0.120f},
      {sx(0.900f), 0.460f, -0.120f},
      {sx(0.780f), 0.460f, -0.120f},
    };
    if (side > 0) {
      b.beam(r_a[0], r_a[1], r_a[2], r_a[3], r_b[0], r_b[1], r_b[2], r_b[3], MAT_HULL_BLUE);
    } else {
      b.beam(r_a[3], r_a[2], r_a[1], r_a[0], r_b[3], r_b[2], r_b[1], r_b[0], MAT_HULL_BLUE);
    }

    // Lower side window sill rail connecting A-pillar base to B-pillar base
    Vec3 const s_a[4] = {
      {sx(0.755f), -0.242f, -0.865f},
      {sx(0.845f), -0.242f, -0.825f},
      {sx(0.860f), -0.175f, -0.825f},
      {sx(0.770f), -0.180f, -0.845f},
    };
    Vec3 const s_b[4] = {
      {sx(0.880f), -0.242f, -0.140f},
      {sx(0.980f), -0.242f, -0.140f},
      {sx(0.980f), -0.175f, -0.140f},
      {sx(0.880f), -0.175f, -0.140f},
    };
    if (side > 0) {
      b.beam(s_a[0], s_a[1], s_a[2], s_a[3], s_b[0], s_b[1], s_b[2], s_b[3], MAT_FRAME);
    } else {
      b.beam(s_a[3], s_a[2], s_a[1], s_a[0], s_b[3], s_b[2], s_b[1], s_b[0], MAT_FRAME);
    }

    // Armored side window glass pane & optional blast shutter (for VR black_surroundings)
    Vec3 const g00 = {sx(0.825f), -0.180f, -0.790f};
    Vec3 const g10 = {sx(0.920f), -0.180f, -0.140f};
    Vec3 const g11 = {sx(0.860f),  0.345f, -0.120f};
    Vec3 const g01 = {sx(0.785f),  0.270f, -0.760f};
    if (side > 0) {
      glass.quad(g00, g10, g11, g01, MAT_GLASS);
      shutters.quad(g00, g10, g11, g01, MAT_ARMOR);
    } else {
      glass.quad(g10, g00, g01, g11, MAT_GLASS);
      shutters.quad(g10, g00, g01, g11, MAT_ARMOR);
    }

    // --- Side Consoles (sloping down from the side window sill to the floor) ---
    Frame const side_f = make_frame({sx(0.775f), -0.340f, -0.450f}, side * (-90.0f), 26.0f);
    // Main side console body
    b.box(side_f, -0.390f, 0.390f, -0.140f, 0.115f, -0.190f, 0.015f, MAT_HULL_DARK, 2u);
    // Upper slate-blue armor trim strip
    b.box(side_f, -0.390f, 0.390f, 0.088f, 0.122f, -0.020f, 0.026f, MAT_HULL_BLUE, 2u);
    b.rivet_row(side_f, -0.340f, 0.340f, 10, 0.105f, 0.026f, 0.004f, MAT_STEEL);
    // Lower side wall down to floor
    Frame const wall_f = make_frame({sx(0.865f), -0.560f, -0.450f}, side * (-90.0f), 0.0f);
    b.box(wall_f, -0.440f, 0.440f, -0.170f, 0.150f, -0.080f, 0.005f, MAT_ARMOR, 2u);

    // Forward-visible side instrument panels (visible in 16:9 / ultrawide & VR!)
    // For side < 0 (left console): +X in side_f points toward -Z (forward)!
    // For side > 0 (right console): -X in side_f points toward -Z (forward)!
    float const fwd = side < 0 ? 1.0f : -1.0f;

    if (side < 0) {
      // LEFT SIDE CONSOLE: Drive Throttle Quadrant, Headlight Switch, Rad Ventilation Grille
      // Slotted throttle track box (forward portion of left console, visible on 16:9!)
      b.box(side_f, fwd * 0.10f, fwd * 0.30f, -0.035f, 0.075f, 0.012f, 0.030f, MAT_ARMOR, 2u);
      b.box(side_f, fwd * 0.12f, fwd * 0.28f, 0.008f, 0.030f, 0.028f, 0.033f, MAT_RECESSED, 2u);
      // Throttle detent markers (FWD / STOP / REV)
      b.box(side_f, fwd * 0.265f, fwd * 0.280f, 0.038f, 0.060f, 0.029f, 0.034f, MAT_LED_GREEN, 2u);
      b.box(side_f, fwd * 0.195f, fwd * 0.205f, 0.038f, 0.060f, 0.029f, 0.034f, MAT_STEEL, 2u);
      b.box(side_f, fwd * 0.125f, fwd * 0.140f, 0.038f, 0.060f, 0.029f, 0.034f, MAT_LED_AMBER, 2u);

      // Headlight power switch + dynamic indicator lamp
      b.box(side_f, fwd * 0.315f, fwd * 0.370f, -0.030f, 0.070f, 0.012f, 0.028f, MAT_FRAME, 2u);
      b.box(side_f, fwd * 0.326f, fwd * 0.358f, 0.024f, 0.054f, 0.026f, 0.034f, MAT_HEADLIGHT_LED,
            2u);
      b.box(side_f, fwd * 0.332f, fwd * 0.352f, -0.018f, 0.010f, 0.026f, 0.040f, MAT_STEEL, 2u);

      // Rear-left circuit breaker bank & ventilation louvers
      for (int k = 0; k < 5; ++k) {
        float const lx = -0.32f + static_cast<float>(k) * 0.048f;
        b.box(side_f, lx, lx + 0.032f, -0.040f, 0.055f, 0.012f, 0.025f, MAT_FRAME, 2u);
        b.box(side_f, lx + 0.008f, lx + 0.024f, 0.018f, 0.040f, 0.024f, 0.030f,
              (k == 1 || k == 3) ? MAT_LED_CYAN : MAT_COAMING, 2u);
      }
    } else {
      // RIGHT SIDE CONSOLE: RT-Robot Telemetry, Psytek Comms Grill & Auxiliary Switches
      // Notice: for right console, fwd = -1, so x0 < x1 means [fwd*0.36, fwd*0.10]
      b.box(side_f, -0.365f, -0.105f, -0.035f, 0.075f, 0.012f, 0.028f, MAT_ARMOR, 2u);
      // Status LED bar (RT Robot Ready / Psytek Link / Hull Rad Seal)
      b.box(side_f, -0.345f, -0.290f, 0.034f, 0.056f, 0.026f, 0.033f, MAT_LED_CYAN, 2u);
      b.box(side_f, -0.275f, -0.220f, 0.034f, 0.056f, 0.026f, 0.033f, MAT_LED_GREEN, 2u);
      b.box(side_f, -0.205f, -0.150f, 0.034f, 0.056f, 0.026f, 0.033f, MAT_LED_AMBER, 2u);
      // Tactile toggle switch row
      for (int k = 0; k < 5; ++k) {
        float const sx_t = -0.340f + static_cast<float>(k) * 0.046f;
        b.box(side_f, sx_t, sx_t + 0.020f, -0.018f, 0.014f, 0.026f, 0.042f, MAT_STEEL, 2u);
      }
      // Psytek audio comm grille (further back on right console)
      b.box(side_f, -0.040f, 0.240f, -0.038f, 0.068f, 0.012f, 0.026f, MAT_FRAME, 2u);
      for (int slat = 0; slat < 6; ++slat) {
        float const sy = -0.024f + static_cast<float>(slat) * 0.015f;
        b.box(side_f, -0.025f, 0.225f, sy, sy + 0.006f, 0.024f, 0.031f, MAT_RECESSED, 2u);
      }
      // Caution accent stripe along lower right console edge
      b.box(side_f, -0.365f, -0.105f, -0.055f, -0.040f, 0.014f, 0.022f, MAT_CAUTION, 2u);
    }

    // --- Rear Armored Side Walls (from B-pillar back to rear bulkhead z=+0.72) ---
    Frame const rear_side = make_frame({sx(0.880f), 0.020f, 0.360f}, side * (-90.0f), 0.0f);
    b.box(rear_side, -0.380f, 0.380f, -0.740f, 0.470f, -0.080f, 0.010f, MAT_HULL_DARK, 2u);
    // Horizontal armor ribbing on rear side walls
    for (float ry : {-0.30f, 0.00f, 0.28f}) {
      b.box(rear_side, -0.360f, 0.360f, ry - 0.025f, ry + 0.025f, 0.008f, 0.028f, MAT_ARMOR, 2u);
    }
    // Overhead longitudinal cable conduit running back to the rear bulkhead
    b.cylinder_z(make_frame({sx(0.680f), 0.475f, 0.0f}, 0.0f, 0.0f), 0.0f, 0.0f, -0.76f, 0.72f,
                 0.018f, 14, MAT_STEEL);
    // Clamps that hold it below the roof
    for (float cz : {-0.70f, -0.34f, 0.06f, 0.44f}) {
      Frame const clamp = make_frame({sx(0.680f), 0.475f, cz}, 0.0f, 0.0f);
      b.box(clamp, -0.024f, 0.024f, -0.024f, 0.070f, -0.014f, 0.014f, MAT_FRAME);
    }

    // Sloped cove between side walls and roof. All its edges are inside of the canopy
    // rail, the walls and the roof, so that nothing of the outside is visible there.
    Vec3 const c_a[4] = {
      {sx(0.800f), 0.430f, -0.880f},
      {sx(0.960f), 0.430f, -0.880f},
      {sx(0.960f), 0.570f, -0.880f},
      {sx(0.700f), 0.570f, -0.880f},
    };
    std::array<Vec3, 4> c_b{};
    std::transform(std::begin(c_a), std::end(c_a), c_b.begin(),
                   [](Vec3 p) { return Vec3{p[0], p[1], 0.760f}; });
    if (side > 0) {
      b.beam(c_a[0], c_a[1], c_a[2], c_a[3], c_b[0], c_b[1], c_b[2], c_b[3], MAT_HULL_BLUE);
    } else {
      b.beam(c_a[3], c_a[2], c_a[1], c_a[0], c_b[3], c_b[2], c_b[1], c_b[0], MAT_HULL_BLUE);
    }

    // Wall below the B-pillar, closes the hull between side console and rear wall
    Frame const kick = make_frame({sx(0.920f), 0.0f, 0.0f}, 0.0f, 0.0f);
    b.box(kick, -0.056f, 0.056f, -0.740f, -0.170f, -0.170f, 0.030f, MAT_HULL_DARK);
    // and between side console and window sill
    b.box(kick, -0.035f, 0.060f, -0.420f, -0.190f, -0.500f, -0.100f, MAT_HULL_DARK);

    // Rubber seal around the side window
    std::array<Vec3, 4> const pane = {{{sx(0.822f), -0.172f, -0.770f},
                                       {sx(0.916f), -0.172f, -0.120f},
                                       {sx(0.862f), 0.342f, -0.120f},
                                       {sx(0.788f), 0.268f, -0.745f}}};
    for (size_t i = 0; i < pane.size(); ++i) {
      Vec3 const from = pane[i];
      Vec3 const to = pane[(i + 1) % pane.size()];
      Vec3 const middle = (pane[0] + pane[1] + pane[2] + pane[3]) * 0.25f;
      Vec3 const inward = {sx(-0.012f), 0, 0};
      // Wider at the B-pillar, which covers a part of it
      auto const width = [](Vec3 p) { return p[2] > -0.5f ? 0.055f : 0.020f; };
      Vec3 const from_in = normalize(middle - from) * width(from);
      Vec3 const to_in = normalize(middle - to) * width(to);
      b.beam(from, from + from_in, from + from_in + inward, from + inward,
             to, to + to_in, to + to_in + inward, to + inward, MAT_COAMING);
    }
  }

  // --- Front Armored Windshield Glass Pane (subtle tint & specular reflection) ---
  // Larger than the opening, its edges are behind the frame.
  glass.quad({-0.800f, -0.250f, -0.871f}, {0.800f, -0.250f, -0.871f},
             {0.790f, 0.275f, -0.829f}, {-0.790f, 0.275f, -0.829f}, MAT_GLASS);

  // --- Overhead Canopy Roof & Structural Ribs ---
  Frame const roof = make_frame({0.0f, 0.540f, -0.020f}, 0.0f, 0.0f);
  b.box(roof, -0.860f, 0.860f, 0.000f, 0.070f, -0.800f, 0.760f, MAT_HULL_DARK, 4u);
  // Sloped transition panel from overhead monitor brow up to roof ceiling
  b.quad({-0.860f, 0.440f, -0.800f}, {0.860f, 0.440f, -0.800f},
         {0.860f, 0.545f, -0.569f}, {-0.860f, 0.545f, -0.569f}, MAT_ARMOR, 0.8f, 0.9f);
  // Insulation pads between the ribs
  for (auto const& [z0, z1] : {std::pair{-0.49f, -0.19f}, {-0.09f, 0.21f}, {0.31f, 0.57f}}) {
    for (float x : {-0.42f, 0.0f, 0.42f}) {
      b.frustum(make_frame({x, 0.540f, 0.5f * (z0 + z1)}, 0.0f, 90.0f),
                -0.195f, 0.195f, -0.5f * (z1 - z0), 0.5f * (z1 - z0), 0.0f,
                -0.180f, 0.180f, 0.015f - 0.5f * (z1 - z0), 0.5f * (z1 - z0) - 0.015f, -0.018f,
                MAT_SEAT, 2u);
    }
  }
  // Overhead switch panel in front of the pilot
  Frame const overhead = make_frame({0.0f, 0.492f, -0.685f}, 0.0f, -65.4f);
  b.box(overhead, -0.200f, 0.200f, -0.075f, 0.075f, -0.010f, 0.012f, MAT_FRAME);
  for (int row = 0; row < 2; ++row) {
    float const y = row == 0 ? -0.036f : 0.036f;
    for (int k = 0; k < 8; ++k) {
      float const x = -0.161f + static_cast<float>(k) * 0.046f;
      b.box(overhead, x - 0.014f, x + 0.014f, y - 0.022f, y + 0.022f, 0.010f, 0.015f,
            MAT_COAMING);
      b.box(overhead, x - 0.005f, x + 0.005f, y - 0.012f, y + 0.004f, 0.014f, 0.030f, MAT_STEEL);
      b.box(overhead, x - 0.004f, x + 0.004f, y + 0.011f, y + 0.017f, 0.014f, 0.018f,
            (k * 3 + row) % 5 == 0 ? MAT_LED_AMBER
            : (k + row) % 3 == 0   ? MAT_LED_GREEN
                                   : MAT_COAMING);
    }
  }
  // Transverse structural steel roof ribs
  for (float rz : {-0.54f, -0.14f, 0.26f, 0.62f}) {
    b.box(roof, -0.840f, 0.840f, -0.042f, 0.005f, rz - 0.032f, rz + 0.032f, MAT_FRAME, 4u);
  }
  // Overhead cabin dome light strip
  b.box(roof, -0.180f, 0.180f, -0.025f, 0.000f, -0.050f, 0.090f, MAT_ARMOR, 4u);
  b.box(roof, -0.140f, 0.140f, -0.028f, -0.020f, -0.025f, 0.065f, MAT_LED_CYAN, 4u);

  // --- Cabin Floor Deck & Grated Treadplate ---
  Frame const floor_f = make_frame({0.0f, -0.720f, -0.080f}, 0.0f, 0.0f);
  b.box(floor_f, -0.920f, 0.920f, -0.060f, 0.000f, -0.900f, 0.840f, MAT_FLOOR, 8u);
  for (int i = 0; i < 8; ++i) {
    float const fz = -0.72f + static_cast<float>(i) * 0.18f;
    b.box(floor_f, -0.680f, 0.680f, 0.000f, 0.009f, fz - 0.022f, fz + 0.022f, MAT_ARMOR, 8u);
  }
  // Foot pedals in the central footwell
  for (float px : {-0.10f, 0.10f}) {
    Frame const ped = make_frame({px, -0.665f, -0.740f}, 0.0f, 38.0f);
    b.box(ped, -0.036f, 0.036f, -0.055f, 0.055f, -0.010f, 0.010f, MAT_STEEL);
  }

  // --- Pilot Seat Frame & Side Bolsters (behind the eyes for VR immersion) ---
  Frame const seat = make_frame({0.0f, -0.350f, 0.340f}, 0.0f, 0.0f);
  b.box(seat, -0.280f, 0.280f, -0.370f, -0.240f, -0.340f, 0.140f, MAT_SEAT); // cushion
  b.box(seat, -0.270f, 0.270f, -0.250f, 0.280f, 0.060f, 0.160f, MAT_SEAT);   // backrest
  // Side shoulder bolsters
  for (float side : {-1.0f, 1.0f}) {
    b.box(seat, side * 0.270f - 0.045f, side * 0.270f + 0.045f, -0.240f, 0.200f, -0.040f, 0.140f,
          MAT_ARMOR);
  }

  // --- Rear Armored Bulkhead & Repo-Tech (RT) Robot Bay Hatch (visible when looking back in VR) ---
  Frame const rear = make_frame({0.0f, -0.090f, 0.720f}, 180.0f, 0.0f);
  b.box(rear, -0.920f, 0.920f, -0.640f, 0.640f, -0.080f, 0.000f, MAT_HULL_BLUE, 2u);
  // Central recessed RT-Robot deployment bay hatch with caution striping
  b.bezel(rear, -0.360f, 0.360f, -0.520f, 0.220f, -0.290f, 0.290f, -0.450f, 0.150f,
          -0.010f, 0.035f, MAT_ARMOR, MAT_RECESSED);
  b.box(rear, -0.280f, 0.280f, -0.440f, 0.140f, -0.010f, 0.018f, MAT_HULL_DARK, 2u);
  b.box(rear, -0.270f, 0.270f, 0.155f, 0.195f, 0.034f, 0.040f, MAT_CAUTION, 2u);
  b.box(rear, -0.270f, 0.270f, -0.495f, -0.455f, 0.034f, 0.040f, MAT_CAUTION, 2u);
  // Locking wheel/latch on RT-Robot hatch
  b.cylinder_z(rear, 0.0f, -0.150f, 0.015f, 0.055f, 0.075f, 20, MAT_STEEL);
  b.box(rear, -0.090f, 0.090f, -0.165f, -0.135f, 0.045f, 0.062f, MAT_FRAME, 2u);
  // Status beacon above the hatch
  b.box(rear, -0.110f, 0.110f, 0.280f, 0.330f, 0.000f, 0.025f, MAT_FRAME, 2u);
  b.box(rear, -0.085f, 0.085f, 0.292f, 0.318f, 0.024f, 0.032f, MAT_LED_AMBER, 2u);
  // Left & right rear structural vertical ribs
  for (float rx : {-0.58f, 0.58f}) {
    b.box(rear, rx - 0.045f, rx + 0.045f, -0.620f, 0.620f, 0.000f, 0.045f, MAT_FRAME, 2u);
  }
}

void build_joystick(Builder& b)
{
  // Built around local origin (0, 0, 0) = pivot point inside central footwell boot
  Frame const f{};
  // Shaft emerging from rubber boot
  b.cylinder_y(f, 0.0f, 0.0f, -0.015f, 0.058f, 0.014f, 0.013f, 16, MAT_STEEL);
  // Lower collar & contoured grip body
  b.cylinder_y(f, 0.0f, 0.0f, 0.052f, 0.118f, 0.022f, 0.019f, 16, MAT_GRIP);
  // Sculpted upper head with thumb rest & forward laser trigger
  b.frustum(f, -0.022f, 0.022f, 0.105f, 0.136f, -0.024f,
            -0.024f, 0.024f, 0.110f, 0.142f, 0.022f, MAT_ARMOR);
  // Glowing red fire trigger on top-center & front face
  b.box(f, -0.009f, 0.009f, 0.138f, 0.150f, -0.008f, 0.010f, MAT_TRIGGER);
  b.box(f, -0.007f, 0.007f, 0.095f, 0.120f, -0.032f, -0.018f, MAT_TRIGGER);
  // Side cyan trim accent on grip head
  b.box(f, -0.026f, -0.021f, 0.116f, 0.134f, -0.012f, 0.012f, MAT_CYAN_TRIM);
  b.box(f, 0.021f, 0.026f, 0.116f, 0.134f, -0.012f, 0.012f, MAT_CYAN_TRIM);
}

void build_throttle(Builder& b)
{
  // Built around local origin (0, 0, 0) = pivot inside the left console throttle track
  Frame const f{};
  // Lever arm rising out of the track
  b.box(f, -0.008f, 0.008f, 0.000f, 0.068f, -0.010f, 0.010f, MAT_STEEL);
  // Chunky horizontal T-bar rover drive handle
  b.box(f, -0.012f, 0.062f, 0.060f, 0.092f, -0.022f, 0.022f, MAT_GRIP);
  b.box(f, 0.056f, 0.066f, 0.064f, 0.088f, -0.018f, 0.018f, MAT_CAUTION);
  b.box(f, 0.010f, 0.045f, 0.090f, 0.098f, -0.010f, 0.010f, MAT_CYAN_TRIM);
}

} // namespace

CockpitMesh build_cockpit()
{
  CockpitMesh mesh;
  Builder solid(mesh.solid);
  Builder glass(mesh.glass);
  Builder shutters(mesh.shutters);
  Builder stick(mesh.stick);
  Builder throttle(mesh.throttle);

  build_overhead_console(solid, mesh.screens);
  build_lower_console(solid, mesh.screens);
  build_canopy_and_hull(solid, glass, shutters);
  build_joystick(stick);
  build_throttle(throttle);

  // Stick emerges from central footwell pedestal below bays 2 & 3 (never blocks them)
  mesh.stick_pivot = {0.0f, -0.520f, -0.660f};
  // Throttle sits on the left side console track
  mesh.throttle_pivot = {-0.770f, -0.320f, -0.640f};
  return mesh;
}

CockpitState read_cockpit_state(uint8_t const* ram, bool headlight)
{
  constexpr uint16_t DRIVING = 0xfe8d;
  constexpr uint16_t SPEED = 0xfe94;
  constexpr uint16_t CROSSHAIR_X = 0xfee1;
  constexpr uint16_t CROSSHAIR_Y = 0xfee2;
  constexpr uint16_t JOYSTICK = 0xfeba;

  CockpitState state;
  // Crosshair ranges: X in [0x30..0xD0] (center 0x80), Y in [0x05..0x5B] (center 0x30)
  state.stick_x = std::clamp((static_cast<float>(ram[CROSSHAIR_X]) - 128.0f) / 80.0f, -1.0f, 1.0f);
  state.stick_y = std::clamp((static_cast<float>(ram[CROSSHAIR_Y]) - 48.0f) / 43.0f, -1.0f, 1.0f);

  uint8_t const driving = ram[DRIVING];
  if (driving == 0xff) {
    state.throttle = -1.0f;
  } else if (driving != 0) {
    float const sp = static_cast<float>(ram[SPEED]) / 255.0f;
    state.throttle = 0.45f + 0.55f * sp;
  } else {
    state.throttle = 0.0f;
  }

  state.attack = is_rift_attack(ram);
  state.headlight = headlight;
  state.firing = (ram[JOYSTICK] & 0x10) == 0;
  return state;
}

vr::Eye cockpit_desktop_eye(int width, int height)
{
  // Guaranteed vertical & horizontal tangents from seat (0, 0, 0) so that all 6
  // overhead CRT monitors, all 6 lower module bays, and both front A-pillars stay
  // completely visible at any aspect ratio, while keeping the front viewport's
  // angular projection aligned with RIFT_FOCAL_LENGTH.
  constexpr double MIN_TOP = 0.585;
  constexpr double MIN_BOTTOM = -0.660;
  constexpr double MIN_HALF_X = 0.960;

  double const aspect =
    static_cast<double>(std::max(width, 1)) / static_cast<double>(std::max(height, 1));
  double const center_y = 0.5 * (MIN_TOP + MIN_BOTTOM);
  double const min_half_y = 0.5 * (MIN_TOP - MIN_BOTTOM);

  double half_x = min_half_y * aspect;
  double half_y = min_half_y;
  if (half_x < MIN_HALF_X) {
    half_x = MIN_HALF_X;
    half_y = half_x / aspect;
  }

  vr::Eye eye;
  eye.view = vr::pose(0, 0, 0, 1, {0, 0, 0});
  eye.left = -half_x;
  eye.right = half_x;
  eye.top = center_y + half_y;
  eye.bottom = center_y - half_y;
  return eye;
}
