// SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

// The photo of the whole rift from orbit

#pragma once

#include <array>
#include <cstddef>
#include <optional>
#include <string_view>

/** What the photo shows besides the rover */
enum class Minimap {
  OFF,     // there is no photo
  TERRAIN, // only the landscape
  OBJECTS, // also hulks, saucers and the robot
};

struct MinimapInfo
{
  std::string_view label;
  std::string_view key; // in files and on the command line
};

inline constexpr std::array<MinimapInfo, 3> MINIMAPS = {{
  {"Off", "off"},
  {"Terrain", "terrain"},
  {"Terrain and objects", "objects"},
}};

constexpr MinimapInfo const& info(Minimap minimap)
{
  return MINIMAPS[static_cast<size_t>(minimap)];
}

constexpr std::optional<Minimap> parse_minimap(std::string_view key)
{
  for (size_t i = 0; i < MINIMAPS.size(); ++i) {
    if (MINIMAPS[i].key == key) {
      return static_cast<Minimap>(i);
    }
  }
  return std::nullopt;
}
