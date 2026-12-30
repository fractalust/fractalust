// SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "fractalus.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <iterator>
#include <vector>

namespace fractalus {

namespace {

constexpr double PI = 3.14159265358979323846;

constexpr uint16_t MAIN_LOOP = 0x1bce;
constexpr uint16_t CONTENTS = 0x0400; // for each of the heights, what is in the cell

constexpr uint16_t ROLL = 0x25;          // 8.8 signed, -5 to 5
constexpr uint16_t PITCH = 0x28;         // 8.8 signed, -12 to 12
constexpr uint16_t ALTITUDE = 0x31;      // 16 bits, << 2 for 8.8 height units
constexpr uint16_t PILOT = 0x3b;
constexpr uint16_t SYSTEMS_OFF = 0x3c;
constexpr uint16_t FLASH = 0x3f;
constexpr uint16_t PAUSED = 0x41;
constexpr uint16_t FLIGHT_MODE = 0x48;   // 2 while flying
constexpr uint16_t SHIP_HEADING = 0x996; // 14 bits
constexpr uint16_t SHIP_X = 0x998;       // 16 bits, 4096 per cell
constexpr uint16_t SHIP_Y = 0x99a;
constexpr uint16_t NORMAL_BACKGROUND = 0xd7; // by altitude, without a flash
constexpr uint16_t NORMAL_SCREEN = 0xd8;
constexpr uint16_t VISIBLE_BUFFER = 0xfa; // for $D018
constexpr uint16_t BACKGROUND = 0xdc;     // for $D021
constexpr uint16_t SCENE = 0xc7;          // 0 while flying
constexpr uint16_t LOCK_ON = 0x74;        // lights of the indicator, 1 to 7
constexpr uint16_t SAUCER = 0x5e;         // distance, negative without one
constexpr uint16_t SCREEN_1 = 0x5c78;     // colors of the view in both buffers
constexpr uint16_t SCREEN_2 = 0x8078;
constexpr uint16_t LEVEL = 0x68;

// Set for each picture from the state of the ship, which goes on meanwhile
constexpr uint16_t CAMERA_X = 0x87; // 1/256 cells, cell
constexpr uint16_t CAMERA_Y = 0x89;
constexpr uint16_t CAMERA_HEIGHT = 0x8b;
constexpr uint16_t CAMERA_SIN = 0xa0; // 2048 is 1
constexpr uint16_t CAMERA_COS = 0xa2;
constexpr uint16_t TILT_SLOPE = 0xa4;  // big endian, per 8 of 160 columns
constexpr uint16_t TILT_CENTER = 0xa6; // at column 82, 2 lines

constexpr uint16_t BEAM = 0x0a26; // distance of a gun that fires in this picture

constexpr uint16_t SHAPE_GUN_DATA = 0x8c81;
constexpr uint16_t SHAPE_WRECK_DATA = 0x8d79;
constexpr uint16_t BLAST_DATA_LOW = 0x8d71; // 4 stages
constexpr uint16_t BLAST_DATA_HIGH = 0x8d75;

// Contents of a cell
constexpr int FIRST_BLAST = 0xfa;

// The horizon is this much below the middle of the view
constexpr double CENTER_LINES = 3;

int word(uint8_t const* ram, uint16_t addr)
{
  return ram[addr] | ram[addr + 1] << 8;
}

int signed_word(uint8_t const* ram, uint16_t addr)
{
  return static_cast<int16_t>(word(ram, addr));
}

/** The place with the same coordinate in the repeating world that is closest */
double closest(double value, double to)
{
  return value + WORLD_SIZE * std::round((to - value) / WORLD_SIZE);
}

uint8_t screen_colors(uint8_t const* ram)
{
  return ram[ram[VISIBLE_BUFFER] == 0x78 ? SCREEN_1 : SCREEN_2];
}

} // namespace

bool is_code(uint8_t const* ram)
{
  constexpr uint8_t CODE[] = {0x20, 0x87, 0x2a, 0x20, 0x00, 0x89}; // set_camera, transform
  return std::equal(std::begin(CODE), std::end(CODE), ram + MAIN_LOOP);
}

bool is_flight(uint8_t const* ram)
{
  return ram[SCENE] == 0;
}

bool is_waiting(uint8_t const* ram)
{
  return ram[PILOT] >= static_cast<uint8_t>(PilotState::RUNNING) || ram[SYSTEMS_OFF] != 0 ||
         ram[PAUSED] != 0;
}

bool is_live_flight(uint8_t const* ram)
{
  return is_flight(ram) && !is_waiting(ram) && ram[PILOT] == 0 && ram[FLIGHT_MODE] == 2;
}

std::array<float, 4> pilot_area(uint8_t const* ram)
{
  constexpr uint16_t COLUMN = 0x3d; // of the middle, like the X of vertices
  constexpr uint16_t LINE = 0x3e;   // of the top, like their Y
  constexpr uint16_t STEP = 0x50;   // rows of the figure per 2 lines
  constexpr float FIRST_COLUMN = 0x30;
  constexpr float TOP = 0x97;
  constexpr float COLUMNS = 12;
  constexpr float ROWS = 18;
  if (ram[PILOT] < static_cast<uint8_t>(PilotState::RUNNING)) {
    return {};
  }
  float const scale = 256.0f / static_cast<float>(std::max(word(ram, STEP), 0x40));
  float const x = 2 * (static_cast<float>(ram[COLUMN]) - FIRST_COLUMN);
  float const y = 2 * (TOP - static_cast<float>(ram[LINE]));
  float const half_width = COLUMNS * scale + 4;
  return {x - half_width, y - 2, x + half_width, y + 2 * ROWS * scale + 4};
}

bool is_attack(uint8_t const* ram)
{
  return !(ram[SAUCER] & 0x80) || (ram[LOCK_ON] > 1 && ram[LOCK_ON] < 0x80);
}

uint8_t sky_color(uint8_t const* ram)
{
  return screen_colors(ram) >> 4;
}

uint8_t ridge_color(uint8_t const* ram)
{
  return screen_colors(ram) & 15;
}

uint8_t ground_color(uint8_t const* ram)
{
  return ram[BACKGROUND] & 15;
}

bool is_flash(uint8_t const* ram)
{
  // Also set for the change back to the normal colors
  return ram[FLASH] != 0 && (screen_colors(ram) != ram[NORMAL_SCREEN] ||
                             ground_color(ram) != (ram[NORMAL_BACKGROUND] & 15));
}

int cell_height(uint8_t const* ram, int x, int y)
{
  return ram[HEIGHTS + (y & 15) * 16 + (x & 15)];
}

int level(uint8_t const* ram)
{
  return ram[LEVEL];
}

RiftFrame read_frame(c64_t const& sys, RiftFrame const& previous)
{
  // Things further away are too small to see
  constexpr double MAX_DISTANCE = 9;
  constexpr double MAX_POSITION = 128; // to keep the precision of the shaders

  uint8_t const* const ram = sys.ram;
  RiftFrame frame;
  RiftCamera& camera = frame.view.camera;
  RiftCamera const& last = previous.view.camera;
  bool const far_away = std::abs(last.x) > MAX_POSITION || std::abs(last.y) > MAX_POSITION;
  camera.x = closest(word(ram, CAMERA_X) / 256.0, far_away ? 0 : last.x);
  camera.y = closest(word(ram, CAMERA_Y) / 256.0, far_away ? 0 : last.y);
  camera.heading = std::atan2(signed_word(ram, CAMERA_SIN), signed_word(ram, CAMERA_COS));
  if (camera.heading < 0) {
    camera.heading += 2 * PI;
  }
  camera.height = word(ram, CAMERA_HEIGHT) / 256.0;
  double const slope = static_cast<int16_t>(ram[TILT_SLOPE] << 8 | ram[TILT_SLOPE + 1]) / 256.0;
  camera.tilt = 2 * (static_cast<int8_t>(ram[TILT_CENTER]) - slope / 2) - CENTER_LINES;
  camera.roll = 2 * slope * 96 / 8;
  camera.lines = 192;
  frame.ground_color = ground_color(ram);
  frame.ridge_color = ridge_color(ram);
  frame.beam = ram[BEAM] != 0;

  // The closest objects. A cell can be there more than once.
  std::vector<std::pair<double, RiftObject>> found;
  int const reach = static_cast<int>(MAX_DISTANCE);
  int const cell_x = static_cast<int>(std::floor(camera.x));
  int const cell_y = static_cast<int>(std::floor(camera.y));
  for (int y = cell_y - reach; y <= cell_y + reach; ++y) {
    for (int x = cell_x - reach; x <= cell_x + reach; ++x) {
      int const content = ram[CONTENTS + (y & 15) * 16 + (x & 15)];
      double const distance = std::hypot(x - camera.x, y - camera.y);
      if (content == 0 || distance > MAX_DISTANCE) {
        continue;
      }
      RiftObject object;
      object.visible = true;
      object.x = x;
      object.y = y;
      int const height = cell_height(ram, x, y);
      object.lines = height;
      object.color = sys.color_ram[3 * 40] & 15;
      if (content >= FIRST_BLAST) {
        object.kind = RiftObject::Kind::BLAST;
        object.shape = SHAPE_BLAST + (content & 3);
      } else if (height >= 0x80) {
        object.kind = RiftObject::Kind::GUN;
        object.shape = SHAPE_GUN;
      } else {
        object.kind = RiftObject::Kind::WRECK;
        object.shape = height & 1 ? SHAPE_WRECK_MIRRORED : SHAPE_WRECK;
        object.color = frame.ridge_color;
      }
      found.emplace_back(distance, object);
    }
  }
  auto const count = std::min(found.size(), frame.view.objects.size());
  std::partial_sort(found.begin(), found.begin() + static_cast<std::ptrdiff_t>(count),
                    found.end(), [](auto const& a, auto const& b) { return a.first < b.first; });
  for (size_t i = 0; i < count; ++i) {
    frame.view.objects[i] = found[i].second;
  }
  return frame;
}

RiftCamera read_live_camera(uint8_t const* ram, RiftCamera const& reference)
{
  RiftCamera camera;
  camera.x = closest(word(ram, SHIP_X) / 4096.0, reference.x);
  camera.y = closest(word(ram, SHIP_Y) / 4096.0, reference.y);
  camera.heading = (word(ram, SHIP_HEADING) & 0x3fff) * (2 * PI / 16384.0);
  camera.height = std::min(word(ram, ALTITUDE) / 64.0, 255.996);
  double const roll = signed_word(ram, ROLL) / 256.0;
  double const pitch = signed_word(ram, PITCH) / 256.0;
  camera.tilt = 2 * (6 - 4 * pitch) - CENTER_LINES;
  camera.roll = roll * 12;
  camera.lines = 192;
  return camera;
}

Shape read_shape(uint8_t const* ram, int number)
{
  // 32x12 square pixels of one bit, from the bottom to the top. A pixel of a shape is
  // wider than high, so this is the same size in other steps.
  constexpr int COLUMNS = 32;
  constexpr int ROWS = 12;
  constexpr double EPSILON = 1e-6; // keeps it symmetric
  int const rows = static_cast<int>(
    std::lround(ROWS * (static_cast<double>(SHAPE_WIDTH) / COLUMNS) * 4 * 0.9365));

  Shape shape{};
  if (number < 0 || number > SHAPE_BLAST + 3) {
    return shape;
  }
  int const blast = number - SHAPE_BLAST;
  int const data = number == SHAPE_GUN   ? SHAPE_GUN_DATA
                   : number < SHAPE_BLAST ? SHAPE_WRECK_DATA
                                          : ram[BLAST_DATA_LOW + blast] |
                                              ram[BLAST_DATA_HIGH + blast] << 8;
  for (int y = 0; y < rows; ++y) {
    for (int x = 0; x < SHAPE_WIDTH; ++x) {
      double const place = (x + 0.5) * COLUMNS / SHAPE_WIDTH;
      int column = static_cast<int>(x < SHAPE_WIDTH / 2 ? place : place - EPSILON);
      if (number == SHAPE_WRECK_MIRRORED) {
        column = COLUMNS - 1 - column;
      }
      int const row = static_cast<int>((y + 0.5) * ROWS / rows);
      if (ram[data + row * 4 + column / 8] & 0x80 >> (column & 7)) {
        shape[static_cast<size_t>(y * SHAPE_WIDTH + x)] = 2;
      }
    }
  }
  return shape;
}

} // namespace fractalus
