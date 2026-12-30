// SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

// Tools to build the 3D cockpits, see cockpit.hpp

#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

#include "cockpit.hpp"

namespace cockpit_builder {

inline constexpr double PI = 3.14159265358979323846;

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

inline Vec3 operator+(Vec3 a, Vec3 b) { return {a[0] + b[0], a[1] + b[1], a[2] + b[2]}; }
inline Vec3 operator-(Vec3 a, Vec3 b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
inline Vec3 operator*(Vec3 a, float s) { return {a[0] * s, a[1] * s, a[2] * s}; }

inline float dot(Vec3 a, Vec3 b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }

inline Vec3 cross(Vec3 a, Vec3 b)
{
  return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
}

inline Vec3 normalize(Vec3 v)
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
inline Frame make_frame(Vec3 origin, float yaw_deg, float pitch_deg)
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

inline void add_screen(std::vector<CockpitScreenVertex>& out, Frame const& f, float x0, float x1,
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

} // namespace cockpit_builder
