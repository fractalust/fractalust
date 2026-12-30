// SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

// Colors and light of the rifts, by planet and time of day

#pragma once

#include <array>
#include <cstddef>
#include <optional>
#include <string_view>

enum class Planet {
  ORIGINAL, // the colors that the game has for each rift
  MARS,
  DESERT,
  ICE,
  LAVA,
  TOXIC,
};

enum class TimeOfDay {
  DAY, // the light of the game
  DUSK,
  NIGHT,
  DAWN,
};

struct SceneryInfo
{
  char const* key;   // for settings and scripts
  char const* label; // for the menu
};

inline constexpr std::array<SceneryInfo, 6> PLANETS = {{
  {"original", "Original"},
  {"mars", "Red Mars"},
  {"desert", "Desert"},
  {"ice", "Ice"},
  {"lava", "Lava"},
  {"toxic", "Toxic"},
}};

inline constexpr std::array<SceneryInfo, 4> TIMES_OF_DAY = {{
  {"day", "Day"},
  {"dusk", "Dusk"},
  {"night", "Night"},
  {"dawn", "Dawn"},
}};

constexpr SceneryInfo const& info(Planet planet)
{
  return PLANETS[static_cast<size_t>(planet)];
}

constexpr SceneryInfo const& info(TimeOfDay time)
{
  return TIMES_OF_DAY[static_cast<size_t>(time)];
}

constexpr std::optional<Planet> parse_planet(std::string_view key)
{
  for (size_t i = 0; i < PLANETS.size(); ++i) {
    if (PLANETS[i].key == key) {
      return static_cast<Planet>(i);
    }
  }
  return std::nullopt;
}

constexpr std::optional<TimeOfDay> parse_time_of_day(std::string_view key)
{
  for (size_t i = 0; i < TIMES_OF_DAY.size(); ++i) {
    if (TIMES_OF_DAY[i].key == key) {
      return static_cast<TimeOfDay>(i);
    }
  }
  return std::nullopt;
}

using Rgb = std::array<float, 3>; // 0 to 1

struct Scenery
{
  Rgb ground{};
  Rgb ridge{};
  Rgb lava{};                      // glows in cracks of the ground, black is none

  bool flat_sky = true;            // only the color of the horizon
  Rgb horizon{};
  Rgb zenith{};
  Rgb halo{};                      // around the sun or moon
  Rgb disc{};                      // the sun or moon
  std::array<float, 3> sun{};      // direction to it, east, north, up
  bool stars = false;

  Rgb light = {1, 1, 1};           // on the landscape
  Rgb object_light = {1, 1, 1};    // brighter, to find hulks and the robot
  Rgb enemy_light = {1, 1, 1};     // even more, saucers must stay visible
  Rgb fog{};
  float relief = 0.30f;            // difference between sides in light and shadow
  float lamp = 1;                  // strength of the headlight, for eyes used to the dark
  float lamp_falloff = 0.6f;       // by the square of the distance
  bool lamp_on_objects = false;
};

/** The colors are those of the game for the rift, used for Planet::ORIGINAL */
Scenery make_scenery(Planet planet, TimeOfDay time, Rgb const& ground, Rgb const& ridge,
                     Rgb const& sky);
