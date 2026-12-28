// SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com>

// Checks the geometry, alignment and live screen mapping of the 3D rover cockpit

#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>

#include "cockpit.hpp"
#include "rift.hpp"

#define CHECK(expr)                                                      \
  do {                                                                   \
    if (!(expr)) {                                                       \
      fprintf(stderr, "%s:%d: failed: %s\n", __FILE__, __LINE__, #expr); \
      return EXIT_FAILURE;                                               \
    }                                                                    \
  } while (false)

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

  return EXIT_SUCCESS;
}
