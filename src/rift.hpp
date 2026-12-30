// SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

// The game's data while driving in a rift, see docs/engine.md

#pragma once

#include <array>
#include <cstdint>
#include <vector>

#include "chips.h"
#include "game.hpp"

constexpr uint16_t RIFT_FRAME_DONE = 0x08ce;  // main loop asks to show the picture
constexpr uint16_t RIFT_FRAME_SHOWN = 0x2267; // interrupt has done so

/** Window of the 3D view in the picture of Koronis Rift */
constexpr int VIEW_X = 32;
constexpr int VIEW_Y = 84;
constexpr int VIEW_WIDTH = 320;
constexpr int VIEW_HEIGHT = 96;

struct ViewWindow
{
  int x, y, width, height;
  int block_width, block_height; // of the pixels the game draws with
  double lines;                  // per up/depth, see RiftCamera

  constexpr int bottom() const { return y + height; }
};

constexpr ViewWindow view_window(Game game)
{
  switch (game) {
  case Game::FRACTALUS: return {VIEW_X, 60, VIEW_WIDTH, 88, 2, 2, 192};
  case Game::EIDOLON: return {VIEW_X, 41, VIEW_WIDTH, 128, 2, 1, 96};
  case Game::KORONIS_RIFT: break;
  }
  return {VIEW_X, VIEW_Y, VIEW_WIDTH, VIEW_HEIGHT, 4, 1, 96};
}

/** The RAM of one of the games */
struct GameMemory
{
  uint8_t const* ram;
  Game game = Game::KORONIS_RIFT;

  GameMemory(uint8_t const* ram_, Game game_ = Game::KORONIS_RIFT) : ram(ram_), game(game_) {}
  bool is_fractalus() const { return game == Game::FRACTALUS; }
  bool is_eidolon() const { return game == Game::EIDOLON; }
};

/** Depth range in cells of all projections */
constexpr double RIFT_NEAR = 0.03;
constexpr double RIFT_FAR = 40;

/** Distance in lines from which the picture has the same angles as the scene of
    rift_scene_matrix(). One unit of side/depth is 192 pixels. */
constexpr double RIFT_FOCAL_PIXELS = 192;
constexpr double RIFT_FOCAL_LENGTH = RIFT_FOCAL_PIXELS * 0.9365;

struct RiftCamera
{
  double x = 0; // cells
  double y = 0;
  double heading = 0; // radians, 0 is +y, clockwise
  double height = 0;  // height units, 128 are the size of a cell
  double tilt = 0;    // lines the horizon is moved up
  double roll = 0;    // additional lines per side/depth
  double lines = 96;  // per up/depth, it is different in the two games
};

/** Robot, saucer or hulk. Fractalus has guns, wrecks of ships, and explosions. The
    Eidolon has flying fireballs, guardians, and a dragon. */
struct RiftObject
{
  enum class Kind { ROBOT, SAUCER, HULK, GUN, WRECK, BLAST, FIREBALL, CREATURE, DRAGON };

  bool visible = false;
  Kind kind = Kind::HULK;
  double x = 0; // cells
  double y = 0;
  double lines = 0; // moved up on the screen. Height of its place in the other games.
  int shape = 0;
  uint8_t color = 0; // C64 color
  double dissolved = 0; // part of the pixels lost in an explosion

  /** Stands on the landscape and does not move */
  bool is_fixed() const { return kind >= Kind::HULK && kind <= Kind::BLAST; }
};

/** What there is to see */
struct RiftView
{
  static constexpr int GAME_OBJECTS = 4; // the others are hulks further away

  RiftCamera camera;
  std::array<RiftObject, GAME_OBJECTS + 8> objects;
};

struct RiftFrame
{
  unsigned serial = 0; // counts the pictures, 0 is none
  double time = 0;     // when it became visible
  RiftView view;
  bool robot_sprites = false; // sprites 1 and 2 are the robot, not shots
  uint8_t ground_color = 0; // C64 colors
  uint8_t ridge_color = 0;  // also distant mountains
  bool beam = false;        // a gun of Fractalus fires
};

/** The main loop of a rift is in memory */
bool is_rift_code(GameMemory memory);
bool is_rift_paused(GameMemory memory);
bool is_rift_attack(GameMemory memory); // by saucers or guns

RiftFrame read_rift_frame(c64_t const& sys);
uint8_t rift_sky_color(GameMemory memory);
bool is_rift_sky_flash(GameMemory memory); // the sky has another color for a moment

/** Wind as it reaches the rover. The game has none, this is for sounds and fog. */
struct RiftWind
{
  float ahead = 1;     // direction it comes from, 1 is ahead and -1 behind
  float right = 0;     // 1 is from the right, -1 from the left
  float enclosed = 0;  // 0 on open ground, 1 with mountains all around
  float sheltered = 0; // the same, but only for the side the wind comes from
  float gust = 0.5f;   // 0 to 1, slow changes of the strength
};

/** Each rift has its own direction of the wind. time is that of the machine. */
RiftWind rift_wind(GameMemory memory, RiftCamera const& camera, double time);

/** Heading the wind comes from */
double rift_wind_from(GameMemory memory);

/** Cells the air has moved since the time 0, faster in gusts */
double rift_wind_travel(double time);

/** Column major matrix for (x, y, height, 1) that gives the picture the same
    projection as the game in a view of that height. shear uses the C64's line
    offsets for tilt and roll instead of a 3D rotation. */
void rift_matrix(RiftCamera const& camera, float matrix[16], int view_height = VIEW_HEIGHT,
                 bool shear = false);

/** Column major matrix for (x, y, height, 1) that gives cells to the right, up and
    back from the camera. This is not distorted: seen from the camera, everything
    is in the direction in which the picture shows it. */
void rift_scene_matrix(RiftCamera const& camera, double matrix[16]);

/** Where the picture of an object is, in normalized device coordinates */
struct RiftSprite
{
  float left, right, bottom, top;
  float z;     // for the depth test
  float depth; // cells
};

/** Returns false if the object is not in front of the camera */
bool rift_sprite(RiftCamera const& camera, RiftObject const& object, RiftSprite& sprite,
                 int view_height = VIEW_HEIGHT, bool shear = false);

/** Where the solid model of an object is. It has the size of the picture. */
struct RiftModel
{
  float x, y, height;        // center of the bottom, as in the landscape
  float column, row;         // size of the picture's pixels in cells and height units
  float right_x, right_y;    // where the right side of the picture points to
  float lean_x, lean_y;      // rows it gets higher per column in these directions
  float nearer;              // to subtract from z for the depth test
  float depth;               // cells
};

/** Saucers spin with the time in seconds. Returns false if the object is not in
    front of the camera, or too close if the view is all around. The depth is then
    the distance. */
bool rift_model(RiftCamera const& camera, RiftObject const& object, double time,
                RiftModel& model, bool all_around = false);

/** Moves camera and objects smoothly from one of the game's pictures to the next */
class RiftMotion
{
public:
  /** View for the given time, frame is the latest picture of the game */
  RiftView update(RiftFrame const& frame, double time);
  void reset() { m_serial = 0; }

private:
  unsigned m_serial = 0;
  double m_start_time = 0;
  double m_duration = 0;
  double m_frame_time = 0;
  RiftView m_from;
  RiftView m_to;
  RiftView m_shown;
};

/** Mesh of a whole rift, or of the world of Fractalus that repeats in all directions. For
    The Eidolon it is the ceiling of the caves, which is 0 in the rock around them. */
class Landscape
{
public:
  static constexpr int DETAIL = 16;     // vertices per cell, a power of two
  static constexpr int CHUNK = 8;       // cells per chunk
  static constexpr int MIN_X = 56;      // the map is 64 to 127
  static constexpr int MIN_Y = -9;      // the map is -1 to 46
  static constexpr int CAVE_MARGIN = 8; // cells of rock around those of The Eidolon
  static constexpr int CHUNKS_X = 10;
  static constexpr int CHUNKS_Y = 8;
  static constexpr int WIDTH = CHUNKS_X * CHUNK * DETAIL + 1; // of a rift
  static constexpr int HEIGHT = CHUNKS_Y * CHUNK * DETAIL + 1;

  /** Rebuild if map or hulks are different, returns true if so */
  bool update(GameMemory memory);

  /** Vertices in a row, and rows. Those at the other side of a cell are not there
      twice if the world repeats. */
  int width() const { return m_periodic ? m_cells_x * DETAIL : m_cells_x * DETAIL + 1; }
  int height() const { return m_periodic ? m_cells_y * DETAIL : m_cells_y * DETAIL + 1; }
  int min_x() const { return m_min_x; }
  int min_y() const { return m_min_y; }
  bool periodic() const { return m_periodic; }

  /** Height at any place, between the vertices as well */
  double height_at(double x, double y) const;

  /** width() * height() heights, row by row */
  std::vector<float> const& heights() const { return m_heights; }

  /** For each height how steep it is towards +x and +y, 1 is 45 degrees. Averaged
      over a part of a cell, without the small dents. */
  std::vector<std::array<float, 2>> const& slopes() const { return m_slopes; }

private:
  void build(GameMemory memory);
  void build_slopes();

  int m_min_x = MIN_X;
  int m_min_y = MIN_Y;
  int m_cells_x = CHUNKS_X * CHUNK;
  int m_cells_y = CHUNKS_Y * CHUNK;
  bool m_periodic = false;
  std::vector<uint8_t> m_source;
  std::vector<float> m_heights;
  std::vector<std::array<float, 2>> m_slopes;
};

/** Height of a map cell as used by the game */
int rift_cell_height(GameMemory memory, int x, int y);
