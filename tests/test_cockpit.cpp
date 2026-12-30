// SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

// Checks the geometry, alignment and live screen mapping of the 3D rover cockpit

#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <vector>

#include "cockpit.hpp"
#include "rift.hpp"

#define CHECK(expr)                                                      \
  do {                                                                   \
    if (!(expr)) {                                                       \
      fprintf(stderr, "%s:%d: failed: %s\n", __FILE__, __LINE__, #expr); \
      return EXIT_FAILURE;                                               \
    }                                                                    \
  } while (false)

namespace {

using Vec3 = std::array<double, 3>;

Vec3 sub(Vec3 const& a, Vec3 const& b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
double dot(Vec3 const& a, Vec3 const& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
Vec3 cross(Vec3 const& a, Vec3 const& b)
{
  return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
}

struct Triangle
{
  Vec3 corner, side1, side2;
};

bool hits(Triangle const& t, Vec3 const& from, Vec3 const& direction)
{
  constexpr double EDGE = 1e-6; // do not slip through between two triangles
  Vec3 const p = cross(direction, t.side2);
  double const det = dot(t.side1, p);
  if (std::abs(det) < 1e-14) {
    return false;
  }
  Vec3 const s = sub(from, t.corner);
  double const u = dot(s, p) / det;
  if (u < -EDGE || u > 1 + EDGE) {
    return false;
  }
  Vec3 const q = cross(s, t.side1);
  double const v = dot(direction, q) / det;
  return v >= -EDGE && u + v <= 1 + EDGE && dot(t.side2, q) / det > 0;
}

/** Look from places in the cabin in all directions, count where neither hull nor window is */
int count_leaks(CockpitMesh const& mesh)
{
  std::vector<Triangle> triangles;
  for (auto const* vertices : {&mesh.solid, &mesh.glass}) {
    for (size_t i = 0; i + 2 < vertices->size(); i += 3) {
      auto const corner = [&](size_t k) {
        CockpitVertex const& v = (*vertices)[i + k];
        return Vec3{v.x, v.y, v.z};
      };
      triangles.push_back({corner(0), sub(corner(1), corner(0)), sub(corner(2), corner(0))});
    }
  }

  constexpr int DIRECTIONS = 6000;
  int leaks = 0;
  for (double x : {-0.4, 0.0, 0.4}) {
    for (double y : {-0.2, 0.0, 0.35}) {
      for (double z : {-0.4, 0.0, 0.3}) {
        for (int i = 0; i < DIRECTIONS; ++i) { // spiral on a sphere
          double const up = 1 - 2 * (i + 0.5) / DIRECTIONS;
          double const flat = std::sqrt(1 - up * up);
          double const angle = i * 2.399963229728653;
          Vec3 const direction = {flat * std::cos(angle), up, flat * std::sin(angle)};
          bool closed = false;
          for (Triangle const& t : triangles) {
            if (hits(t, {x, y, z}, direction)) {
              closed = true;
              break;
            }
          }
          if (!closed) {
            if (leaks < 10) {
              fprintf(stderr, "leak from %g %g %g to %g %g %g\n", x, y, z, direction[0],
                      direction[1], direction[2]);
            }
            ++leaks;
          }
        }
      }
    }
  }
  return leaks;
}

} // namespace

int main()
{
  CockpitMesh const mesh = build_cockpit();
  CHECK(!mesh.solid.empty() && mesh.solid.size() % 3 == 0);
  CHECK(!mesh.glass.empty() && mesh.glass.size() % 3 == 0);
  CHECK(!mesh.shutters.empty() && mesh.shutters.size() % 3 == 0);
  CHECK(!mesh.stick.empty() && mesh.stick.size() % 3 == 0);
  CHECK(!mesh.throttle.empty() && mesh.throttle.size() % 3 == 0);

  // 6 overhead CRTs + 1 message LCD + 4 upper option lamps + 6*(2 icons + 1 selection bar) = 29 quads
  CHECK(mesh.screens.size() == 29 * 6);

  auto const check_solid = [](std::vector<CockpitVertex> const& verts) {
    for (CockpitVertex const& v : verts) {
      if (!std::isfinite(v.x) || !std::isfinite(v.y) || !std::isfinite(v.z)) {
        return false;
      }
      float const nlen = std::sqrt(v.nx * v.nx + v.ny * v.ny + v.nz * v.nz);
      if (std::abs(nlen - 1.0f) >= 1e-3f) {
        return false;
      }
      if (v.ao < 0.0f || v.ao > 1.0f) {
        return false;
      }
    }
    return true;
  };
  CHECK(check_solid(mesh.solid));
  CHECK(check_solid(mesh.glass));
  CHECK(check_solid(mesh.shutters));
  CHECK(check_solid(mesh.stick));
  CHECK(check_solid(mesh.throttle));

  // The outside is visible only through the windows
  CHECK(count_leaks(mesh) == 0);

  // Verify every live display quad maps inside the valid C64 cockpit area, never overlaps
  // the front aiming viewport, and stays completely inside the desktop frustum at all
  // common window aspect ratios.
  constexpr double VIEW_TAN_X = (VIEW_WIDTH / 2.0) * 0.9365 / RIFT_FOCAL_LENGTH;
  constexpr double VIEW_TAN_Y = (VIEW_HEIGHT / 2.0) / RIFT_FOCAL_LENGTH;
  std::array<vr::Eye, 4> const eyes = {{
    cockpit_desktop_eye(1024, 768),   // 4:3
    cockpit_desktop_eye(1199, 800),   // default window
    cockpit_desktop_eye(1920, 1080),  // 16:9
    cockpit_desktop_eye(2560, 1080),  // 21:9
  }};

  int crt_count = 0, lcd_count = 0, icon_count = 0, led_count = 0;
  for (size_t i = 0; i < mesh.screens.size(); i += 6) {
    CockpitScreenVertex const& q = mesh.screens[i];
    if (q.kind < 0.5f) { ++crt_count; }
    else if (q.kind < 1.5f) { ++lcd_count; }
    else if (q.kind < 2.5f) { ++icon_count; }
    else { ++led_count; }

    // C64 coordinates within the active screen
    CHECK(q.area_x >= VIEW_X && q.area_x + q.area_w <= VIEW_X + VIEW_WIDTH);
    CHECK(q.area_y >= 36 && q.area_y + q.area_h <= 236);

    for (size_t k = 0; k < 6; ++k) {
      CockpitScreenVertex const& v = mesh.screens[i + k];
      CHECK(v.z < -0.5f); // in front of the pilot
      double const tx = v.x / (-v.z);
      double const ty = v.y / (-v.z);
      // Must never cover the aiming viewport
      CHECK(std::abs(ty) > VIEW_TAN_Y || std::abs(tx) > VIEW_TAN_X);
      // Must be completely visible in every desktop aspect ratio
      for (vr::Eye const& eye : eyes) {
        CHECK(tx >= eye.left && tx <= eye.right);
        CHECK(ty >= eye.bottom && ty <= eye.top);
      }
    }
  }
  CHECK(crt_count == 6);
  CHECK(lcd_count == 1);
  CHECK(icon_count == 12);
  CHECK(led_count == 10); // 4 upper option lamps + 6 lower module selection bars

  // Dynamic state decoding
  std::array<uint8_t, 65536> ram{};
  ram[0xfee1] = 0x80; // center crosshair X
  ram[0xfee2] = 0x30; // center crosshair Y
  ram[0xfeba] = 0xff; // joystick idle (active low)
  CockpitState s = read_cockpit_state(ram.data(), false);
  CHECK(std::abs(s.stick_x) < 1e-5f && std::abs(s.stick_y) < 1e-5f);
  CHECK(s.throttle == 0.0f && !s.attack && !s.headlight && !s.firing);

  ram[0xfe8d] = 0xff; // reverse gear
  ram[0xff21] = 0x80; // saucer attack
  ram[0xfeba] = 0xef; // fire pressed
  ram[0xfee1] = 0xd0; // full right
  ram[0xfee2] = 0x5b; // full up
  s = read_cockpit_state(ram.data(), true);
  CHECK(s.throttle < -0.9f && s.attack && s.headlight && s.firing);
  CHECK(s.stick_x > 0.95f && s.stick_y > 0.95f);

  // The fighter
  CockpitMesh const valkyrie = build_cockpit(Game::FRACTALUS);
  for (auto const* part : {&valkyrie.solid, &valkyrie.glass, &valkyrie.shutters, &valkyrie.stick,
                           &valkyrie.throttle}) {
    CHECK(!part->empty() && part->size() % 3 == 0 && check_solid(*part));
  }
  CHECK(count_leaks(valkyrie) == 0);
  constexpr ViewWindow VIEW = view_window(Game::FRACTALUS);
  int lamps = 0;
  CHECK(valkyrie.screens.size() == (11 + 2 + 16 + 3 + 1) * 6);
  for (size_t i = 0; i < valkyrie.screens.size(); ++i) {
    CockpitScreenVertex const& v = valkyrie.screens[i];
    lamps += v.kind == 7;
    CHECK(v.area_x >= VIEW.x && v.area_x + v.area_w <= static_cast<float>(VIEW.x + VIEW.width));
    CHECK(v.area_y >= 36 && v.area_y + v.area_h <= 236);
    CHECK(v.area_y + v.area_h <= static_cast<float>(VIEW.y) ||
          v.area_y >= static_cast<float>(VIEW.bottom()));
    double const tx = v.x / (-v.z);
    double const ty = v.y / (-v.z);
    CHECK(v.z < -0.5f && std::abs(ty) > VIEW.height / 2.0 / RIFT_FOCAL_LENGTH);
    for (vr::Eye const& eye : eyes) {
      CHECK(tx >= eye.left && tx <= eye.right && ty >= eye.bottom && ty <= eye.top);
    }
  }
  CHECK(lamps == 19 * 6);

  ram.fill(0);
  ram[0xd5] = 0x0f; // fire
  ram[0x26] = 5;
  ram[0x29] = 0xf4;
  ram[0x22] = 0xff;
  ram[0x5e] = 0xff; // no saucer
  s = read_cockpit_state({ram.data(), Game::FRACTALUS}, false);
  CHECK(s.stick_x == 1 && s.stick_y == -1 && s.throttle == 1 && s.firing && !s.attack);

  return EXIT_SUCCESS;
}
