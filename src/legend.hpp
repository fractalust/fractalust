// SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

// Explains the symbols on the modules and the displays of the rover, after the
// manual. The symbols themselves are taken from the memory of the game.

#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "game.hpp"

constexpr int SYSTEM_ICONS = 13;
constexpr int RACE_ICONS = 32;
constexpr int ICON_COUNT = SYSTEM_ICONS + RACE_ICONS;

/** 8x8 pixels, highest bit is left */
using Icon = std::array<uint8_t, 8>;
using Icons = std::array<Icon, ICON_COUNT>;

/** Returns false if they are not in memory, that is before the game has started */
bool read_icons(uint8_t const* ram, Icons& icons);

struct LegendEntry
{
  std::vector<int> icons; // one is left of the text, several are above
  std::string_view text;  // a heading if there are no icons
};

// Left and right part. For Fractalus these are the instruments, and how to play.
std::vector<LegendEntry> const& systems_legend(Game game = Game::KORONIS_RIFT);
std::vector<LegendEntry> const& races_legend(Game game = Game::KORONIS_RIFT);

/** Break into lines of at most width characters */
std::vector<std::string> wrap_text(std::string_view text, int width);
