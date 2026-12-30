// SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "legend.hpp"

#include <algorithm>

namespace {

constexpr uint16_t SYSTEM_TABLE = 0x95ff;
constexpr uint16_t RACE_TABLE = 0xc740;
constexpr uint32_t TABLES_HASH = 0x3de02cf8; // to not show something else as symbols

constexpr int race(int i)
{
  return SYSTEM_ICONS + i;
}

} // namespace

bool read_icons(uint8_t const* ram, Icons& icons)
{
  Icons result;
  uint32_t hash = 0x811c9dc5; // FNV-1a
  for (int i = 0; i < ICON_COUNT; ++i) {
    int const addr = i < SYSTEM_ICONS ? SYSTEM_TABLE + i * 8 : RACE_TABLE + (i - SYSTEM_ICONS) * 8;
    for (int y = 0; y < 8; ++y) {
      uint8_t const value = ram[addr + y];
      hash = (hash ^ value) * 0x01000193;
      result[static_cast<size_t>(i)][static_cast<size_t>(y)] = static_cast<uint8_t>(~value);
    }
  }
  if (hash != TABLES_HASH) {
    return false;
  }
  icons = result;
  return true;
}

std::vector<LegendEntry> const& systems_legend(Game game)
{
  static std::vector<LegendEntry> const fractalus = {
    {{}, "INSTRUMENTS"},
    {{}, "Top: messages, score, compass"},
    {{}, "Yellow bar: space beside the wings"},
    {{}, "AH horizon, A altitude: red is the ground, light blue the ship above it"},
    {{}, "Scope: enemies and downed pilots ahead. Its lights go on while a gun locks on"},
    {{}, "E energy: refilled by pilots and the mother ship"},
    {{}, "LR scanner: a dot is a downed pilot, turn until it is at the top"},
    {{}, "R range to that pilot, E destroyed enemies, P pilots still to rescue"},
    {{}, "Lights left: thrust, and too low. Right: shields, mother ship, airlock"},
  };
  static std::vector<LegendEntry> const eidolon = {
    {{}, "INSTRUMENTS"},
    {{}, "Left gauge C-H: heat, the dragon is near"},
    {{}, "Below it: the jewels you have"},
    {{}, "Clock: the time runs out. The lamps around it are the colors of your "
         "fireballs, the selected one blinks"},
    {{}, "Right gauge: energy. Shots need it, hits take it"},
    {{}, "Number at the right: level, 1 to 8"},
    {{}, "FIREBALLS"},
    {{}, "Red: deadly, evade it or shoot it"},
    {{}, "Gold: capture it for energy"},
    {{}, "Green, blue: other effects on creatures, try them"},
  };
  if (game == Game::FRACTALUS) {
    return fractalus;
  }
  if (game == Game::EIDOLON) {
    return eidolon;
  }
  static std::vector<LegendEntry> const legend = {
    {{}, "SYSTEMS"},
    {{0}, "Laser, best against a shield of a very different color"},
    {{1}, "Shield, best against a laser of its own color"},
    {{2}, "Generator, power for all systems"},
    {{6}, "Power reserve, energy for the laser"},
    {{3}, "Drive, speed on any terrain"},
    {{5}, "Radar, finds hulks or other things"},
    {{4}, "ECM, makes you harder to detect"},
    {{7, 8, 9, 10, 11, 12}, "Not identified by the manual, try them"},
    {{}, "DISPLAYS, LEFT TO RIGHT"},
    {{}, "1 Direction: turn until the dot is at the top, the nearest hulk is ahead"},
    {{}, "2 and 5: used by modules, like maps"},
    {{}, "3 Drive: red if stalled, below it the speed"},
    {{}, "4 Power reserve, right of it the energy for a shot"},
    {{}, "6 Shield for each color. If a bar is black the next hit is the last"},
  };
  return legend;
}

std::vector<LegendEntry> const& races_legend(Game game)
{
  static std::vector<LegendEntry> const fractalus = {
    {{}, "RESCUE A PILOT"},
    {{}, "1 Follow the scanner until R is 0 or 1, fly slow and low"},
    {{}, "2 L: land"},
    {{}, "3 S: systems off, or the pilot cannot come near"},
    {{}, "4 A: open the airlock after a knock. Not for green helmets, those are Jaggi!"},
    {{}, "5 S: systems on, then thrust"},
    {{}, "With enough pilots, B: boosters back to the mother ship"},
    {{}, "KEYS"},
    {{}, ", and . thrust"},
    {{}, "L land, S systems, A airlock, B boosters"},
    {{}, "Space pause"},
    {{}, "Title: F3 F5 level, fire launches, F7 demo"},
  };
  static std::vector<LegendEntry> const eidolon = {
    {{}, "THROUGH THE CAVES"},
    {{}, "1 Each guardian has a jewel. Shoot it, then capture the jewel"},
    {{}, "2 The rock glows in the color of the jewel that opens the barrier"},
    {{}, "3 Defeat the dragon behind it, and drive on to the next level"},
    {{}, "KEYS"},
    {{}, "1 red, 2 gold, 3 green, 4 blue fireballs"},
    {{}, "Fire shoots"},
    {{}, "Space captures what is straight ahead"},
    {{}, "P pause"},
    {{}, "Title: fire, then F1"},
  };
  if (game == Game::FRACTALUS) {
    return fractalus;
  }
  if (game == Game::EIDOLON) {
    return eidolon;
  }
  static std::vector<LegendEntry> const legend = {
    {{}, "ANCIENT RACES"},
    {{race(0)}, "Standard equipment of the rover"},
    {{race(10)}, "Like plants, live on water and light"},
    {{race(15)}, "Flying omnivores, quick, sharp ears"},
    {{race(23)}, "Old race, strategists, poor fighters"},
    {{race(12)}, "Reptiles, used to radiation, tough"},
    {{race(4)}, "Plants with leaves that reflect"},
    {{race(7)}, "Large herbivores, underground"},
    {{race(2)}, "Mammals, hunters of reptiles"},
    {{race(1)}, "Skilled hunters, know terrain and cover"},
    {{race(22)}, "Blind, sense magnetic fields"},
    {{race(5)}, "Swimmers, laser experts"},
    {{race(8)}, "Peaceful, some psychic powers"},
    {{race(28)}, "Six legs, carnivores, quick"},
    {{race(20)}, "Spin webs, very sharp eyes"},
  };
  return legend;
}

std::vector<std::string> wrap_text(std::string_view text, int width)
{
  auto const limit = static_cast<size_t>(std::max(width, 1));
  std::vector<std::string> lines;
  while (text.size() > limit) {
    size_t const space = text.rfind(' ', limit);
    bool const at_space = space != text.npos && space > 0;
    size_t const length = at_space ? space : limit;
    lines.emplace_back(text.substr(0, length));
    text.remove_prefix(at_space ? length + 1 : length);
  }
  lines.emplace_back(text);
  return lines;
}
