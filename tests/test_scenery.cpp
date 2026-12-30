// SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <set>

#include "scenery.hpp"

#define CHECK(condition) \
  do { \
    if (!(condition)) { \
      fprintf(stderr, "%s:%d: failed: %s\n", __FILE__, __LINE__, #condition); \
      return EXIT_FAILURE; \
    } \
  } while (false)

int main()
{
  constexpr Rgb GROUND = {0.1f, 0.2f, 0.3f};
  constexpr Rgb RIDGE = {0.4f, 0.5f, 0.6f};
  constexpr Rgb SKY = {0.7f, 0.8f, 0.9f};
  auto const make = [&](Planet planet, TimeOfDay time) {
    return make_scenery(planet, time, GROUND, RIDGE, SKY);
  };

  // The game's version is not changed
  Scenery const original = make(Planet::ORIGINAL, TimeOfDay::DAY);
  CHECK(original.ground == GROUND && original.ridge == RIDGE && original.horizon == SKY);
  CHECK(original.flat_sky && !original.lamp_on_objects && original.lava == Rgb{});
  CHECK((original.light == Rgb{1, 1, 1} && original.enemy_light == Rgb{1, 1, 1}));

  std::set<std::array<Rgb, 4>> looks;
  for (size_t p = 0; p < PLANETS.size(); ++p) {
    auto const planet = static_cast<Planet>(p);
    CHECK(parse_planet(info(planet).key) == planet);
    for (size_t t = 0; t < TIMES_OF_DAY.size(); ++t) {
      auto const time = static_cast<TimeOfDay>(t);
      CHECK(parse_time_of_day(info(time).key) == time);
      Scenery const scenery = make(planet, time);
      looks.insert({scenery.ground, scenery.horizon, scenery.zenith, scenery.light});
      auto const [x, y, z] = scenery.sun;
      CHECK(std::abs(std::hypot(x, y, z) - 1) < 1e-4f && z > 0);
      for (size_t i = 0; i < 3; ++i) { // hulks and saucers are never harder to see
        CHECK(scenery.object_light[i] >= scenery.light[i]);
        CHECK(scenery.enemy_light[i] >= scenery.object_light[i]);
      }
    }
  }
  CHECK(looks.size() == PLANETS.size() * TIMES_OF_DAY.size());
  CHECK(!parse_planet("x") && !parse_time_of_day("x"));
  return EXIT_SUCCESS;
}
