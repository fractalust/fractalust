// SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

// The data of The Eidolon while driving in the caves, see docs/eidolon.md

#pragma once

#include <array>
#include <cstdint>
#include <vector>

#include "rift.hpp"

namespace eidolon {

/** The game draws into two buffers, each has its own copy of the main loop */
constexpr uint16_t FRAME_DONE_1 = 0x4ab9;
constexpr uint16_t FRAME_DONE_2 = 0x4b4c;
constexpr uint16_t FRAME_SHOWN = 0x63ca; // interrupt switches the buffers
constexpr uint16_t SET_ROCK_COLOR = 0x6320; // interrupt, every frame of the VIC

constexpr int WORLD_SIZE = 16; // cells
constexpr uint16_t MAP = 0xcd8d;    // 16x16 bytes, 0 is rock
constexpr uint16_t NOISE = 0xcecc;  // the same size, for the height of the ceiling
constexpr int MAP_SIZE = WORLD_SIZE * WORLD_SIZE;

constexpr double EYE_HEIGHT = 64; // above the floor, height units

/** Slots of the moving things, the same as in RiftView::objects */
constexpr int FIRST_CREATURE = 8; // fireballs before that
constexpr int DRAGON = 11;

/** The main loop is in memory */
bool is_code(uint8_t const* ram);

/** Driving in a cave, not the title or the end */
bool is_play(uint8_t const* ram);

bool is_paused(uint8_t const* ram);

/** A guardian or the dragon is in front of the machine */
bool is_attack(uint8_t const* ram);

int level(uint8_t const* ram); // 1 to 8

uint8_t rock_color(uint8_t const* ram); // also flashes and the glow of the barrier
uint8_t line_color(uint8_t const* ram);

RiftFrame read_frame(c64_t const& sys);

/** Height of the ceiling, 0 is rock down to the floor */
int cell_height(uint8_t const* ram, int x, int y);

/** The byte that decides about the form of the edges next to this cell */
uint8_t cell_flags(uint8_t const* ram, int x, int y);

/** What does not move, from the map */
struct Item
{
  enum class Kind { FIREBALL, JEWEL, BARRIER };

  Kind kind;
  int x, y;
  uint8_t color; // C64 color
  double height; // height units
};
std::vector<Item> read_items(uint8_t const* ram);

/** Picture of a creature, as large as the game shows it at any distance */
struct Picture
{
  static constexpr int WIDTH = 128; // pixels, twice as wide as high. The middle is its place.
  static constexpr int HEIGHT = 160;
  static constexpr int ABOVE = 16;  // lines above the view

  /** 0 transparent, 1 black, 2 white, 3 color of the creature */
  std::array<uint8_t, size_t{WIDTH} * HEIGHT> pixels{};
  bool visible = false;

  bool operator==(Picture const&) const = default;
};

/** What the game has drawn into one of its pictures besides the cave */
struct Drawing
{
  struct Point
  {
    uint8_t x, y; // of 160x128 pixels
  };

  std::array<Picture, 4> creatures; // the last one is the dragon
  uint8_t creature_color = 0;
  std::vector<Point> points; // of beam and explosions
};

/** Collects a Drawing while the game draws */
class Artist
{
public:
  void on_instruction(uint16_t addr, c64_t const& sys);

  /** To be called for FRAME_DONE and FRAME_SHOWN */
  void finish(uint8_t const* ram);
  void show() { m_shown = m_finished; }
  void reset() { *this = {}; }

  Drawing const& drawing() const { return m_shown; }

private:
  void draw_part(uint8_t const* ram);

  bool m_effects = false;
  Drawing m_current;
  Drawing m_finished;
  Drawing m_shown;
};

} // namespace eidolon
