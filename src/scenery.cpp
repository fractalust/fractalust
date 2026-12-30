// SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "scenery.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace {

constexpr Rgb rgb(uint32_t color)
{
  return {static_cast<float>(color >> 16 & 0xff) / 255.0f,
          static_cast<float>(color >> 8 & 0xff) / 255.0f, static_cast<float>(color & 0xff) / 255.0f};
}

Rgb mix(Rgb const& a, Rgb const& b, float amount)
{
  Rgb result{};
  for (size_t i = 0; i < result.size(); ++i) {
    result[i] = a[i] + (b[i] - a[i]) * amount;
  }
  return result;
}

Rgb multiply(Rgb const& a, Rgb const& b)
{
  return {a[0] * b[0], a[1] * b[1], a[2] * b[2]};
}

struct Air
{
  uint32_t horizon, zenith, halo, light;
};

struct Colors
{
  uint32_t ground, ridge, lava;
  std::array<Air, TIMES_OF_DAY.size()> air; // day, dusk, night, dawn
};

constexpr std::array<Colors, PLANETS.size() - 1> COLORS = {{
  // Mars: the dust makes the sky red by day and blue around a low sun
  {0x9c4a2a, 0xd08050, 0x000000, {{{0xd9a878, 0xa8785a, 0x403020, 0xfff4e8},
                                  {0x8a6a62, 0x3a2c34, 0x5080b0, 0xb08078},
                                  {0x1a0e10, 0x050308, 0x18100c, 0x3c3440},
                                  {0xb08a80, 0x5a4448, 0x4878a0, 0xb09a98}}}},
  // Desert
  {0xc8965a, 0xf0cc90, 0x000000, {{{0xc8dcec, 0x3f7cc4, 0x40382c, 0xfffaf0},
                                  {0xe88a48, 0x4a3868, 0x804018, 0xe09468},
                                  {0x101830, 0x02040e, 0x101828, 0x344060},
                                  {0xf0b0a0, 0x5878b0, 0x70401c, 0xd0a8a0}}}},
  // Ice
  {0xa8c4dc, 0xeef8ff, 0x000000, {{{0xd4e8f4, 0x5c9cd8, 0x303030, 0xffffff},
                                  {0xc890b8, 0x403870, 0x703848, 0xb090b8},
                                  {0x0c2434, 0x020816, 0x103028, 0x384c68},
                                  {0xe8c8d0, 0x7098d0, 0x604038, 0xc0b4cc}}}},
  // Lava: ash in the air, lit from below
  {0x3a2a26, 0xa04420, 0xff5a10, {{{0x8a4424, 0x2c1614, 0x602008, 0xe8d0c4},
                                  {0xa03010, 0x1c0a10, 0x701800, 0xb08070},
                                  {0x2c0a06, 0x060204, 0x401004, 0x504048},
                                  {0x90504a, 0x2c2030, 0x602810, 0xb89890}}}},
  // Toxic
  {0x5c6c28, 0xa8c040, 0x000000, {{{0xb8c850, 0x5c7c30, 0x303808, 0xf4ffe0},
                                  {0xa08030, 0x2c3c34, 0x605008, 0xb0a070},
                                  {0x0c2014, 0x020a08, 0x083018, 0x2c4838},
                                  {0xc0d090, 0x407868, 0x405020, 0xa8c0a0}}}},
}};

} // namespace

Scenery make_scenery(Planet planet, TimeOfDay time, Rgb const& ground, Rgb const& ridge,
                     Rgb const& sky)
{
  Scenery result;
  Rgb day_sky = sky;
  if (planet == Planet::ORIGINAL) {
    result.ground = ground;
    result.ridge = ridge;
    switch (time) {
    case TimeOfDay::DAY:
      result.horizon = result.zenith = sky;
      break;
    case TimeOfDay::DUSK:
      result.horizon = mix(sky, rgb(0xe07838), 0.7f);
      result.zenith = mix(sky, rgb(0x201838), 0.8f);
      result.halo = rgb(0x803810);
      result.light = rgb(0xc88868);
      break;
    case TimeOfDay::NIGHT:
      result.horizon = mix(rgb(0x04060e), sky, 0.05f);
      result.zenith = mix(rgb(0x010207), sky, 0.01f);
      result.halo = rgb(0x101828);
      result.light = {0.20f, 0.25f, 0.36f};
      break;
    case TimeOfDay::DAWN:
      result.horizon = mix(sky, rgb(0xf0b0a8), 0.7f);
      result.zenith = mix(sky, rgb(0x485890), 0.7f);
      result.halo = rgb(0x70401c);
      result.light = rgb(0xc0a0a8);
      break;
    }
  } else {
    Colors const& colors = COLORS[static_cast<size_t>(planet) - 1];
    Air const& air = colors.air[static_cast<size_t>(time)];
    result.ground = rgb(colors.ground);
    result.ridge = rgb(colors.ridge);
    result.lava = rgb(colors.lava);
    result.horizon = rgb(air.horizon);
    result.zenith = rgb(air.zenith);
    result.halo = rgb(air.halo);
    result.light = rgb(air.light);
    day_sky = rgb(colors.air[static_cast<size_t>(TimeOfDay::DAY)].horizon);
  }
  result.flat_sky = planet == Planet::ORIGINAL && time == TimeOfDay::DAY;

  // The side the light comes from is that of the game's version by day, and the
  // opposite one in the morning
  float const side = time == TimeOfDay::DAWN ? -1.0f : 1.0f;
  float up = 0.8f;
  switch (time) {
  case TimeOfDay::DAY:
    result.disc = {1, 1, 0.95f};
    break;
  case TimeOfDay::DUSK:
  case TimeOfDay::DAWN:
    up = 0.14f; // just above the mountains
    result.disc = planet == Planet::MARS ? Rgb{0.85f, 0.95f, 1} : Rgb{1, 0.85f, 0.6f};
    result.object_light = mix(result.light, {1, 1, 1}, 0.3f);
    result.enemy_light = mix(result.light, {1, 1, 1}, 0.6f);
    result.relief = 0.5f;
    result.lamp = 1.3f;
    result.lamp_falloff = 0.35f;
    result.lamp_on_objects = true;
    break;
  case TimeOfDay::NIGHT:
    up = 0.3f;
    result.disc = {0.80f, 0.82f, 0.85f};
    result.stars = true;
    result.object_light = mix(result.light, {1, 1, 1}, 0.08f);
    result.enemy_light = {0.75f, 0.80f, 0.90f};
    result.lamp = 1.7f;
    result.lamp_falloff = 0.15f;
    result.lamp_on_objects = true;
    break;
  }
  if (!result.flat_sky) {
    // Bright ground would be only white in the headlight
    auto const [r, g, b] = result.ground;
    result.lamp *= std::min(1.0f, 0.3f / std::max(0.3f * r + 0.6f * g + 0.1f * b, 0.01f));
  }
  float const length = std::hypot(1.0f, up);
  result.sun = {-0.8f * side / length, 0.6f * side / length, up / length};

  // Gray with some of the sky
  constexpr float GRAY = 0.7f;
  result.fog = multiply(mix({GRAY, GRAY, GRAY}, day_sky, 0.45f), result.light);
  return result;
}
