// SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "eidolon.hpp"

#include <algorithm>
#include <cmath>
#include <iterator>

namespace eidolon {

namespace {

constexpr double PI = 3.14159265358979323846;

constexpr uint16_t MAIN_LOOP = 0x4a03;

constexpr uint16_t CAMERA_X = 0x8827; // 1/256 cells, cell
constexpr uint16_t CAMERA_Y = 0x8829;
constexpr uint16_t HEADING = 0x882f; // 256 are a full turn
constexpr uint16_t LEVEL = 0x8834;
constexpr uint16_t PLAYING = 0x8839;  // negative
constexpr uint16_t PAUSED = 0x883a;   // negative
constexpr uint16_t DRAGON_ALIVE = 0x883c; // negative
constexpr uint16_t NOT_LAST_LEVEL = 0xcec5; // negative, the last one has black rock
constexpr uint16_t ROCK_COLOR = 0x885b; // for $D021
constexpr uint16_t VIEW_COLOR = 0x9fdc; // the last one written to the color RAM

// One byte for each of the 12 slots
constexpr uint16_t OBJECT_ZONE = 0x8668;     // $FF: not in the view
constexpr uint16_t OBJECT_COLOR = 0x8680;
constexpr uint16_t OBJECT_SCREEN_X = 0x8698; // the middle is $80, 0: not visible
constexpr uint16_t OBJECT_X_FRACTION = 0x86b0;
constexpr uint16_t OBJECT_X = 0x86bc;
constexpr uint16_t OBJECT_Y_FRACTION = 0x86c8;
constexpr uint16_t OBJECT_Y = 0x86d4;
constexpr uint16_t OBJECT_ACTIVE = 0x8728;   // negative: none

constexpr uint16_t COLORS = 0x9192; // of fireballs and jewels

constexpr int BARRIER = 0x40;
constexpr int JEWEL = 0xe0;
constexpr int FIREBALL = 0xf0;

// Subroutines of the game
constexpr uint16_t DRAW_OBJECTS = 0x5e7b;
constexpr uint16_t DRAW_EFFECTS = 0x61bc; // beam and explosion
constexpr uint16_t PLOT = 0x5ddb;         // X, Y: point
constexpr uint16_t DRAW_PART = 0xd78e;    // of a creature

constexpr uint16_t SLOT = 0x879b;
constexpr int FIRST_COLUMN = 0x30; // left side of the view
constexpr int FIRST_LINE = 0x40;

// Fireballs that fly are this much above the eyes: $5DAB
constexpr double FLIGHT_HEIGHT = 44;

int word(uint8_t const* ram, uint16_t addr)
{
  return ram[addr] | ram[addr + 1] << 8;
}

bool is_negative(uint8_t value)
{
  return value & 0x80;
}

uint8_t map_cell(uint8_t const* ram, int x, int y)
{
  bool const inside = x >= 0 && x < WORLD_SIZE && y >= 0 && y < WORLD_SIZE;
  return inside ? ram[MAP + y * WORLD_SIZE + x] : 0;
}

uint8_t item_color(uint8_t const* ram, int number)
{
  return ram[COLORS + (number & 3)] & 15;
}

} // namespace

bool is_code(uint8_t const* ram)
{
  constexpr uint8_t BEGIN[] = {0xad, 0x37, 0x88, 0x30};       // lda $8837, bmi
  constexpr uint8_t DONE[] = {0xa9, 0x01, 0x8d, 0x52, 0x88};  // lda #1, sta swap_request
  return std::equal(std::begin(BEGIN), std::end(BEGIN), ram + MAIN_LOOP) &&
         std::equal(std::begin(DONE), std::end(DONE), ram + FRAME_DONE_1);
}

bool is_play(uint8_t const* ram)
{
  // At the end of the last level there is only darkness, $4A4E
  return is_negative(ram[PLAYING]) &&
         (is_negative(ram[NOT_LAST_LEVEL]) || is_negative(ram[DRAGON_ALIVE]));
}

bool is_paused(uint8_t const* ram)
{
  return is_play(ram) && is_negative(ram[PAUSED]);
}

bool is_attack(uint8_t const* ram)
{
  for (int i = FIRST_CREATURE; i <= DRAGON; ++i) {
    if (ram[OBJECT_ZONE + i] != 0xff && ram[OBJECT_SCREEN_X + i] != 0) {
      return true;
    }
  }
  return false;
}

int level(uint8_t const* ram)
{
  return ram[LEVEL];
}

uint8_t rock_color(uint8_t const* ram)
{
  return ram[ROCK_COLOR] & 15;
}

uint8_t line_color(uint8_t const* ram)
{
  // The game mixes black with the color of the creature. In the last level the rock is
  // black as well.
  return (ram[NOT_LAST_LEVEL] & 0x80) == 0 ? ram[VIEW_COLOR] & 15 : 0;
}

uint8_t cell_flags(uint8_t const* ram, int x, int y)
{
  int const noise =
    ram[NOISE + (y & (WORLD_SIZE - 1)) * WORLD_SIZE + (x & (WORLD_SIZE - 1))] >> 1;
  return static_cast<uint8_t>(map_cell(ram, x, y) ? (0x80 | noise) & 0xbf : noise & 0x0f);
}

int cell_height(uint8_t const* ram, int x, int y)
{
  // Rock ends at the floor. Units are the same as those of the game: $DBDC
  return map_cell(ram, x, y) ? (cell_flags(ram, x, y) << 1 & 0xff) | 0xa0 : 0;
}

RiftFrame read_frame(c64_t const& sys)
{
  uint8_t const* const ram = sys.ram;
  RiftFrame frame;
  RiftCamera& camera = frame.view.camera;
  camera.x = word(ram, CAMERA_X) / 256.0;
  camera.y = word(ram, CAMERA_Y) / 256.0;
  camera.heading = ram[HEADING] * PI / 128;
  camera.height = EYE_HEIGHT;
  camera.lines = view_window(Game::EIDOLON).lines;
  frame.ground_color = rock_color(ram);
  frame.ridge_color = line_color(ram);

  auto& objects = frame.view.objects;
  static_assert(std::tuple_size_v<std::remove_reference_t<decltype(objects)>> == DRAGON + 1);
  for (int i = 0; i <= DRAGON; ++i) {
    RiftObject& object = objects[static_cast<size_t>(i)];
    object.x = ram[OBJECT_X + i] + ram[OBJECT_X_FRACTION + i] / 256.0;
    object.y = ram[OBJECT_Y + i] + ram[OBJECT_Y_FRACTION + i] / 256.0;
    object.shape = i;
    object.visible = !is_negative(ram[OBJECT_ACTIVE + i]);
    if (i < FIRST_CREATURE) {
      object.kind = RiftObject::Kind::FIREBALL;
      object.color = item_color(ram, ram[OBJECT_COLOR + i]);
      object.lines = EYE_HEIGHT + FLIGHT_HEIGHT;
    } else {
      object.kind = i == DRAGON ? RiftObject::Kind::DRAGON : RiftObject::Kind::CREATURE;
      object.color = ram[VIEW_COLOR] & 15;
      object.visible &= ram[OBJECT_ZONE + i] != 0xff && ram[OBJECT_SCREEN_X + i] != 0;
    }
  }
  return frame;
}

std::vector<Item> read_items(uint8_t const* ram)
{
  std::vector<Item> items;
  for (int y = 0; y < WORLD_SIZE; ++y) {
    for (int x = 0; x < WORLD_SIZE; ++x) {
      int const cell = map_cell(ram, x, y);
      // In the middle between the eyes and the ceiling: $56FA
      double const height = (EYE_HEIGHT + cell_height(ram, x, y)) / 2;
      if (cell >= FIREBALL) {
        items.push_back({Item::Kind::FIREBALL, x, y, item_color(ram, cell), height});
      } else if (cell >= JEWEL) {
        items.push_back({Item::Kind::JEWEL, x, y, item_color(ram, cell), height});
      } else if (cell == BARRIER) {
        items.push_back({Item::Kind::BARRIER, x, y, 1, 0});
      }
    }
  }
  return items;
}

void Artist::on_instruction(uint16_t addr, c64_t const& sys)
{
  switch (addr) {
  case DRAW_OBJECTS:
    if (is_code(sys.ram)) {
      m_current = {};
      m_effects = false;
    }
    break;
  case DRAW_EFFECTS:
    m_effects = is_code(sys.ram);
    break;
  case PLOT:
    if (m_effects) {
      int const x = sys.cpu.X - FIRST_COLUMN;
      int const y = sys.cpu.Y - FIRST_LINE;
      if (x >= 0 && x < 160 && y >= 0 && y < 128) {
        m_current.points.push_back({static_cast<uint8_t>(x), static_cast<uint8_t>(y)});
      }
    }
    break;
  case DRAW_PART:
    if (is_code(sys.ram) && !(sys.cpu_port & 3)) { // RAM under the I/O chips
      draw_part(sys.ram);
    }
    break;
  default:
    break;
  }
}

void Artist::finish(uint8_t const* ram)
{
  m_effects = false;
  m_current.creature_color = ram[VIEW_COLOR] & 15;
  m_finished = m_current;
}

void Artist::draw_part(uint8_t const* ram)
{
  // In bytes and lines: place, size, offset, and where the next part begins. Then the
  // pixels, two bits for each.
  constexpr int HEADER = 6;
  int const slot = ram[SLOT];
  if (slot < FIRST_CREATURE || slot > DRAGON) {
    return;
  }
  uint8_t const x = ram[0xbe];
  uint8_t const y = ram[0xbf];
  bool const mirrored = is_negative(ram[0xc0]);
  auto const shape = static_cast<uint16_t>(word(ram, 0xd2));
  auto const data = [&](int i) { return ram[static_cast<uint16_t>(shape + i)]; };
  int const width = data(0);
  int const height = data(1);
  auto const left = static_cast<int8_t>(mirrored ? x + 1 - data(2) - width : x + data(2));
  auto const top = static_cast<int8_t>(y - data(3));

  // The game only draws at whole bytes
  int const anchor = (ram[OBJECT_SCREEN_X + slot] + 2) / 4 - 0x0d;
  Picture& picture = m_current.creatures[static_cast<size_t>(slot - FIRST_CREATURE)];
  picture.visible = true;
  for (int row = 0; row < height; ++row) {
    int const line = top + row + Picture::ABOVE;
    for (int column = 0; column < width * 4; ++column) {
      int const place = (left - anchor - 1) * 4 + Picture::WIDTH / 2 + column;
      int const source = mirrored ? width * 4 - 1 - column : column;
      int const bits = data(HEADER + row * width + source / 4) >> (6 - 2 * (source % 4)) & 3;
      if (bits && line >= 0 && line < Picture::HEIGHT && place >= 0 && place < Picture::WIDTH) {
        picture.pixels[static_cast<size_t>(line * Picture::WIDTH + place)] =
          static_cast<uint8_t>(bits);
      }
    }
  }
}

} // namespace eidolon
