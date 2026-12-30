// SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

// How the picture of the C64 fits into the window

#pragma once

#include <array>
#include <cstddef>
#include <optional>
#include <string_view>

enum class PictureSize {
  INTEGER,  // each pixel of the C64 is the same number of whole pixels
  ORIGINAL, // as large as possible without the border of the C64, black beside it
  FULL,     // the same, but the new landscape continues beside it
  COCKPIT,  // full 3D interior of the Scavenger Mk IV Surface Rover
};

struct PictureSizeInfo
{
  std::string_view label;
  std::string_view key; // in files and on the command line
};

inline constexpr std::array<PictureSizeInfo, 4> PICTURE_SIZES = {{
  {"Integer", "integer"},
  {"Original 4:3", "original"},
  {"Full window", "full"},
  {"3D cockpit", "cockpit"},
}};

constexpr PictureSizeInfo const& info(PictureSize size)
{
  return PICTURE_SIZES[static_cast<size_t>(size)];
}

constexpr std::optional<PictureSize> parse_picture_size(std::string_view key)
{
  for (size_t i = 0; i < PICTURE_SIZES.size(); ++i) {
    if (PICTURE_SIZES[i].key == key) {
      return static_cast<PictureSize>(i);
    }
  }
  return std::nullopt;
}
