// SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

// How far the new graphics show the landscape

#pragma once

#include <array>
#include <cstddef>
#include <optional>
#include <string_view>

enum class ViewDistance { ORIGINAL, NEAR, MEDIUM, FAR, VERY_FAR };

struct ViewDistanceInfo
{
  std::string_view label;
  std::string_view key; // in files and on the command line
  float cells;          // nothing is visible from here, less than RIFT_FAR
};

/** The original has a square of 3 to 4 cells to each side, see docs/engine.md. The
    distance is only used for it if that has to fade out. */
inline constexpr std::array<ViewDistanceInfo, 5> VIEW_DISTANCES = {{
  {"Original", "original", 4},
  {"Near", "near", 8},
  {"Medium", "medium", 13},
  {"Far", "far", 20},
  {"Very far", "very-far", 35},
}};

constexpr ViewDistanceInfo const& info(ViewDistance distance)
{
  return VIEW_DISTANCES[static_cast<size_t>(distance)];
}

constexpr std::optional<ViewDistance> parse_view_distance(std::string_view key)
{
  for (size_t i = 0; i < VIEW_DISTANCES.size(); ++i) {
    if (VIEW_DISTANCES[i].key == key) {
      return static_cast<ViewDistance>(i);
    }
  }
  return std::nullopt;
}
