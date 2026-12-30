// SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "rift.hpp"

#include <algorithm>
#include <cmath>
#include <iterator>

#include "eidolon.hpp"
#include "fractalus.hpp"
#include "shapes.hpp"

namespace {

constexpr double PI = 3.14159265358979323846;

constexpr float lerp_f(float a, float b, float t)
{
  return a + t * (b - a);
}

constexpr double CELL_HEIGHT = 128; // height units in the size of a cell
constexpr int HULK_HEIGHT = 32;
constexpr double NEAR = RIFT_NEAR;
constexpr double FAR = RIFT_FAR;
constexpr int VIEW_ROW = 6;         // first character row of the 3D view

constexpr uint16_t HEIGHT_TILE = 0x0400;
constexpr uint16_t ALTITUDE = 0xff5d;
constexpr uint16_t HULK_COLOR = 0x7802;
constexpr uint16_t HULK_EXISTS = 0x35fc;
constexpr uint16_t HULK_LAST = 0x77d9;
constexpr uint16_t HULK_X = 0x77da;
constexpr uint16_t HULK_Y = 0x77e2;
constexpr uint16_t RIFT_MAP = 0x780a;
constexpr uint16_t RIFT_MAP_SIZE = 0x190; // up to the last row, 47
constexpr uint16_t SCREEN = 0x8000;
constexpr uint16_t TILT_SLOPE = 0xfb75;
constexpr uint16_t TILT_TABLE = 0xfb55; // 32 entries from left to right
constexpr uint16_t CAMERA_HEADING = 0xfe8f;
constexpr uint16_t CAMERA_X = 0xfea3;
constexpr uint16_t CAMERA_Y = 0xfea5;
constexpr uint16_t CAMERA_HEIGHT = 0xfea8;
constexpr uint16_t ENEMIES = 0xff21; // negative during an attack
constexpr uint16_t FLASH_COUNT = 0xff6a;
constexpr uint16_t FLASH_COLOR = 0xff6c;
constexpr uint16_t SKY_COLOR = 0xff8b;
constexpr uint16_t PAUSED = 0xffec;
constexpr uint16_t SPRITE_2_POINTER = 0xff8c;

// One byte for each of the four objects: two saucers, hulk, robot
constexpr uint16_t OBJECT_ACTIVE = 0xf908;
constexpr uint16_t OBJECT_COLOR = 0xf90c;
constexpr uint16_t OBJECT_SHAPE = 0xf911;
constexpr uint16_t OBJECT_X_FRACTION = 0xf915;
constexpr uint16_t OBJECT_X = 0xf919;
constexpr uint16_t OBJECT_Y_FRACTION = 0xf91d;
constexpr uint16_t OBJECT_Y = 0xf921;
constexpr uint16_t OBJECT_EXPLOSION = 0xf977;
constexpr uint16_t OBJECT_LINES = 0xf97f;

int word(uint8_t const* ram, uint16_t addr)
{
  return ram[addr] | ram[addr + 1] << 8;
}

double mix(double a, double b, double t)
{
  return a + (b - a) * t;
}

double mix_angle(double a, double b, double t)
{
  return a + std::remainder(b - a, 2 * PI) * t;
}

RiftCamera mix(RiftCamera const& a, RiftCamera const& b, double t)
{
  return {mix(a.x, b.x, t),           mix(a.y, b.y, t),       mix_angle(a.heading, b.heading, t),
          mix(a.height, b.height, t), mix(a.tilt, b.tilt, t), mix(a.roll, b.roll, t),
          b.lines};
}

RiftObject mix(RiftObject const& a, RiftObject const& b, double t)
{
  constexpr double MAX_STEP = 1; // cells, anything else is a different object
  if (!a.visible || !b.visible || a.kind != b.kind || std::abs(a.x - b.x) > MAX_STEP ||
      std::abs(a.y - b.y) > MAX_STEP) {
    return b;
  }
  RiftObject object = b;
  object.x = mix(a.x, b.x, t);
  object.y = mix(a.y, b.y, t);
  object.lines = mix(a.lines, b.lines, t);
  object.dissolved = mix(a.dissolved, b.dissolved, t);
  return object;
}

RiftView mix(RiftView const& a, RiftView const& b, double t)
{
  RiftView view;
  view.camera = mix(a.camera, b.camera, t);
  for (size_t i = 0; i < view.objects.size(); ++i) {
    view.objects[i] = mix(a.objects[i], b.objects[i], t);
  }
  return view;
}

/** One of the objects the game shows itself */
RiftObject read_object(uint8_t const* ram, int i)
{
  constexpr int LINES_HIDDEN = 0x3c;    // saucer above the window
  constexpr int EXPLOSION_START = 0x28; // counts down
  constexpr int EXPLOSION_DUST = 0x1e;  // only particles from here
  constexpr int ALTITUDE_HIDDEN = 0x74; // too high for objects

  RiftObject object;
  int const explosion = ram[OBJECT_EXPLOSION + i];
  object.kind = i == 2   ? RiftObject::Kind::HULK
                : i == 3 ? RiftObject::Kind::ROBOT
                         : RiftObject::Kind::SAUCER;
  object.visible = ram[OBJECT_ACTIVE + i] && (!explosion || explosion >= EXPLOSION_DUST) &&
                   ram[ALTITUDE] < ALTITUDE_HIDDEN;
  object.x = ram[OBJECT_X + i];
  object.y = ram[OBJECT_Y + i];
  if (object.kind != RiftObject::Kind::HULK) {
    object.x += ram[OBJECT_X_FRACTION + i] / 256.0;
    object.y += ram[OBJECT_Y_FRACTION + i] / 256.0;
    object.lines = static_cast<int8_t>(ram[OBJECT_LINES + i]);
    object.visible &= ram[OBJECT_LINES + i] != LINES_HIDDEN;
  }
  if (explosion) {
    object.lines += explosion - EXPLOSION_START;
    object.dissolved = static_cast<double>(EXPLOSION_START - explosion) /
                       (EXPLOSION_START - EXPLOSION_DUST + 1);
  }
  object.shape = ram[OBJECT_SHAPE + i] & 15;
  object.color = ram[OBJECT_COLOR + i] & 15;
  return object;
}

using EdgeOffsets = std::array<float, Landscape::DETAIL + 1>;

/** Split an edge between two cells like the game does, $10C5. The sum of the
    height bytes decides if the middle moves, and is the height byte for the next
    split. That makes it look random, but it only depends on both ends. */
void split_edge(EdgeOffsets& offsets, int from, int to, uint8_t from_height, uint8_t to_height,
                float amount)
{
  if (to - from < 2) {
    return;
  }
  int const middle = (from + to) / 2;
  int const sum = from_height + to_height + 1;
  float offset = (offsets[static_cast<size_t>(from)] + offsets[static_cast<size_t>(to)]) / 2;
  if (sum & 0x80) {
    offset += static_cast<float>(sum & 0x100 ? to - from : from - to) * amount;
  }
  offsets[static_cast<size_t>(middle)] = offset;
  auto const height = static_cast<uint8_t>(sum);
  split_edge(offsets, from, middle, from_height, height, amount);
  split_edge(offsets, middle, to, height, to_height, amount);
}

/** The same for The Eidolon, $99AA. There the middle only moves up, which makes the
    arches of the caves. */
void raise_edge(EdgeOffsets& offsets, int from, int to, uint8_t from_flags, uint8_t to_flags,
                float amount)
{
  constexpr int SPIKE = 0xfc; // the game draws a gap in the ceiling
  if (to - from < 2) {
    return;
  }
  int const middle = (from + to) / 2;
  auto const flags = static_cast<uint8_t>(from_flags + to_flags);
  float offset = (offsets[static_cast<size_t>(from)] + offsets[static_cast<size_t>(to)]) / 2;
  if (flags & 0x80) {
    offset += static_cast<float>(to - from) * amount * (flags >= SPIKE ? 1.5f : 1.0f);
  }
  offsets[static_cast<size_t>(middle)] = offset;
  raise_edge(offsets, from, middle, from_flags, flags, amount);
  raise_edge(offsets, middle, to, flags, to_flags, amount);
}

} // namespace

bool is_rift_code(GameMemory memory)
{
  uint8_t const* const ram = memory.ram;
  if (memory.is_fractalus()) {
    return fractalus::is_code(ram);
  }
  if (memory.is_eidolon()) {
    return eidolon::is_code(ram);
  }
  constexpr uint8_t FRAME_BEGIN[] = {0x20, 0xcb, 0x1a};             // jsr move_rover
  constexpr uint8_t FRAME_DONE[] = {0x8d, 0xb9, 0xfe};              // sta swap_request
  return std::equal(std::begin(FRAME_BEGIN), std::end(FRAME_BEGIN), ram + 0x0890) &&
         std::equal(std::begin(FRAME_DONE), std::end(FRAME_DONE), ram + RIFT_FRAME_DONE);
}

bool is_rift_paused(GameMemory memory)
{
  switch (memory.game) {
  case Game::FRACTALUS: return fractalus::is_waiting(memory.ram);
  case Game::EIDOLON: return eidolon::is_paused(memory.ram);
  case Game::KORONIS_RIFT: break;
  }
  return memory.ram[PAUSED] != 0;
}

bool is_rift_attack(GameMemory memory)
{
  switch (memory.game) {
  case Game::FRACTALUS: return fractalus::is_attack(memory.ram);
  case Game::EIDOLON: return eidolon::is_attack(memory.ram);
  case Game::KORONIS_RIFT: break;
  }
  return memory.ram[ENEMIES] & 0x80;
}

RiftFrame read_rift_frame(c64_t const& sys)
{
  uint8_t const* ram = sys.ram;
  RiftFrame frame;
  RiftCamera& camera = frame.view.camera;
  camera.x = word(ram, CAMERA_X) / 256.0;
  camera.y = word(ram, CAMERA_Y) / 256.0;
  camera.heading = ram[CAMERA_HEADING] * PI / 128;
  camera.height = ram[CAMERA_HEIGHT];
  camera.tilt = (static_cast<int8_t>(ram[TILT_TABLE + 15]) +
                 static_cast<int8_t>(ram[TILT_TABLE + 16])) /
                2.0;
  // The table has a step for every 8 of 96 units
  camera.roll = static_cast<int16_t>(word(ram, TILT_SLOPE)) / 256.0 * 12;
  frame.ridge_color = ram[SCREEN + VIEW_ROW * 40] >> 4;
  frame.ground_color = sys.color_ram[VIEW_ROW * 40] & 15;

  auto& objects = frame.view.objects;
  for (int i = 0; i < RiftView::GAME_OBJECTS; ++i) {
    objects[static_cast<size_t>(i)] = read_object(ram, i);
  }
  // The game only knows the hulk that is next to the rover
  for (int i = 0; i <= std::min<int>(ram[HULK_LAST], 7); ++i) {
    RiftObject& hulk = objects[static_cast<size_t>(RiftView::GAME_OBJECTS + i)];
    hulk.x = ram[HULK_X + i];
    hulk.y = ram[HULK_Y + i];
    hulk.shape = 8 + i;
    hulk.color = ram[HULK_COLOR + i] & 15;
    bool const active = ram[OBJECT_ACTIVE + 2] && ram[OBJECT_X + 2] == ram[HULK_X + i] &&
                        ram[OBJECT_Y + 2] == ram[HULK_Y + i];
    hulk.visible = ram[HULK_EXISTS + i] && !active;
  }
  frame.robot_sprites = ram[SPRITE_2_POINTER] == 0x15;
  return frame;
}

uint8_t rift_sky_color(GameMemory memory)
{
  uint8_t const* const ram = memory.ram;
  if (memory.is_fractalus()) {
    return fractalus::sky_color(ram);
  }
  if (memory.is_eidolon()) {
    return 0; // there is none
  }
  return ram[is_rift_sky_flash(ram) ? FLASH_COLOR : SKY_COLOR] & 15;
}

bool is_rift_sky_flash(GameMemory memory)
{
  if (memory.is_eidolon()) {
    return false;
  }
  return memory.is_fractalus() ? fractalus::is_flash(memory.ram) : memory.ram[FLASH_COUNT] != 0;
}

namespace {

/** World (x, y, height) to camera space (side, up, depth), with up scaled to
    RIFT_FOCAL_LENGTH. With shear, tilt and roll are C64 line offsets; otherwise
    they are pitch and roll rotations around the camera axes. */
void camera_axes(RiftCamera const& camera, bool shear, double side[4], double up[4],
                 double depth[4])
{
  double const s = std::sin(camera.heading);
  double const c = std::cos(camera.heading);
  double const raw_side[4] = {c, -s, 0, -camera.x * c + camera.y * s};
  double const raw_depth[4] = {s, c, 0, -camera.x * s - camera.y * c};
  double const up_scale = camera.lines / (CELL_HEIGHT * RIFT_FOCAL_LENGTH);
  double const raw_up[4] = {0, 0, up_scale, -camera.height * up_scale};

  if (shear) {
    double const tilt = camera.tilt / RIFT_FOCAL_LENGTH;
    double const roll = camera.roll / RIFT_FOCAL_LENGTH;
    for (int i = 0; i < 4; ++i) {
      side[i] = raw_side[i];
      up[i] = raw_up[i] + tilt * raw_depth[i] + roll * raw_side[i];
      depth[i] = raw_depth[i];
    }
    return;
  }

  double const pitch = std::atan(camera.tilt / RIFT_FOCAL_LENGTH);
  double const roll = std::atan(camera.roll / RIFT_FOCAL_LENGTH);
  double const cp = std::cos(pitch);
  double const sp = std::sin(pitch);
  double const cr = std::cos(roll);
  double const sr = std::sin(roll);
  for (int i = 0; i < 4; ++i) {
    double const pitched_up = cp * raw_up[i] + sp * raw_depth[i];
    double const pitched_depth = -sp * raw_up[i] + cp * raw_depth[i];
    side[i] = cr * raw_side[i] - sr * pitched_up;
    up[i] = sr * raw_side[i] + cr * pitched_up;
    depth[i] = pitched_depth;
  }
}

void project_point(RiftCamera const& camera, bool shear, double x, double y, double height,
                   double& out_side, double& out_up, double& out_depth)
{
  double side[4];
  double up[4];
  double depth[4];
  camera_axes(camera, shear, side, up, depth);
  out_side = side[0] * x + side[1] * y + side[2] * height + side[3];
  out_up = up[0] * x + up[1] * y + up[2] * height + up[3];
  out_depth = depth[0] * x + depth[1] * y + depth[2] * height + depth[3];
}

} // namespace

void rift_matrix(RiftCamera const& camera, float matrix[16], int view_height, bool shear)
{
  double side[4];
  double up[4];
  double depth[4];
  camera_axes(camera, shear, side, up, depth);

  // x = 48 * side / depth of 40 columns, y = 96 or 192 * up / depth of half the lines
  for (int i = 0; i < 4; ++i) {
    double const w = i == 3 ? 1 : 0;
    matrix[i * 4 + 0] = static_cast<float>(48.0 / 40.0 * side[i]);
    matrix[i * 4 + 1] = static_cast<float>(up[i] * RIFT_FOCAL_LENGTH / (view_height / 2.0));
    matrix[i * 4 + 2] = static_cast<float>((FAR + NEAR) / (FAR - NEAR) * depth[i] -
                                           2 * FAR * NEAR / (FAR - NEAR) * w);
    matrix[i * 4 + 3] = static_cast<float>(depth[i]);
  }
}

void rift_scene_matrix(RiftCamera const& camera, double matrix[16])
{
  double side[4];
  double up[4];
  double depth[4];
  camera_axes(camera, false, side, up, depth);
  for (int i = 0; i < 4; ++i) {
    matrix[i * 4 + 0] = side[i];
    matrix[i * 4 + 1] = up[i];
    matrix[i * 4 + 2] = -depth[i];
    matrix[i * 4 + 3] = i == 3 ? 1 : 0;
  }
}

namespace {

/** Size and place of the game's picture of an object */
struct Placement
{
  double scale;  // 1 if all pixels of the shape are shown
  double lines;  // from the horizon to the bottom
  double nearer; // factor for the depth to not vanish in the ground
};

Placement place_object(RiftCamera const& camera, RiftObject const& object, double distance,
                       double depth)
{
  constexpr double MAX_SIZE = 62; // all pixels of the shape are shown

  // The game has this as table, $5A3B
  double size = 50 / (distance + 0.25);
  double lines = object.lines;
  double nearer = 1;
  switch (object.kind) {
  case RiftObject::Kind::HULK:
    // Stands on the ground, a bit lower as legs are in front of the center
    lines += 96 * (HULK_HEIGHT - camera.height) / CELL_HEIGHT / depth - std::min(size / 10, 3.0);
    nearer = 0.8;
    break;
  case RiftObject::Kind::SAUCER:
    // Always at the height of the camera, the distance to the horizon is that
    // of its size
    lines += std::min(size, 124.0) / 2 + 1;
    nearer = 0.95;
    break;
  case RiftObject::Kind::ROBOT:
    size /= 2;
    nearer = 0.5;
    break;
  default: // place_fixed()
    break;
  }
  return {std::min(size, MAX_SIZE) / MAX_SIZE, lines, nearer};
}

constexpr double MIN_OBJECT_DEPTH = 0.05;

/** The objects of Fractalus have a size in the world. Only the smallest ones are
    shown larger, the game has a dot of a few pixels for them. */
bool is_of_fractalus(RiftObject const& object)
{
  return object.kind == RiftObject::Kind::GUN || object.kind == RiftObject::Kind::WRECK ||
         object.kind == RiftObject::Kind::BLAST;
}

double fixed_scale(RiftObject const& object, double distance)
{
  constexpr double MIN_COLUMNS = 4; // of 160 in the view, for the whole shape
  if (object.kind == RiftObject::Kind::BLAST) {
    return 4;
  }
  return std::max(1.0, MIN_COLUMNS / 96 * distance / (SHAPE_WIDTH * fractalus::SHAPE_COLUMN));
}

constexpr double FIXED_NEARER = 0.97;

} // namespace

bool rift_sprite(RiftCamera const& camera, RiftObject const& object, RiftSprite& sprite,
                 int view_height, bool shear)
{
  double const WINDOW_LINES = view_height / 2.0;
  constexpr double WINDOW_COLUMNS = 40;

  double const dx = object.x - camera.x;
  double const dy = object.y - camera.y;
  double const s = std::sin(camera.heading);
  double const c = std::cos(camera.heading);
  double const raw_depth = dx * s + dy * c;
  if (raw_depth < MIN_OBJECT_DEPTH) {
    return false;
  }
  double const raw_ratio = (dx * c - dy * s) / raw_depth;
  if (is_of_fractalus(object)) {
    double const scale = fixed_scale(object, std::hypot(dx, dy));
    double proj_side = 0;
    double proj_up = 0;
    double proj_depth = 0;
    project_point(camera, shear, object.x, object.y, object.lines, proj_side, proj_up, proj_depth);
    if (proj_depth < MIN_OBJECT_DEPTH) {
      return false;
    }
    double const x = 48 * (proj_side / proj_depth) / WINDOW_COLUMNS;
    double const half_width =
      48 * scale * fractalus::SHAPE_COLUMN * SHAPE_WIDTH / 2 / proj_depth / WINDOW_COLUMNS;
    double const line = camera.lines / CELL_HEIGHT / proj_depth;
    double const bottom = proj_up * RIFT_FOCAL_LENGTH / proj_depth;
    sprite.left = static_cast<float>(x - half_width);
    sprite.right = static_cast<float>(x + half_width);
    sprite.bottom = static_cast<float>(bottom / WINDOW_LINES);
    sprite.top = static_cast<float>(
      (bottom + SHAPE_HEIGHT * scale * fractalus::SHAPE_ROW * line) / WINDOW_LINES);
    sprite.z = static_cast<float>((FAR + NEAR) / (FAR - NEAR) -
                                  2 * FAR * NEAR / (FAR - NEAR) / (proj_depth * FIXED_NEARER));
    sprite.depth = static_cast<float>(proj_depth);
    return true;
  }
  Placement const place = place_object(camera, object, std::hypot(dx, dy), raw_depth);
  double const world_height = camera.height + place.lines * CELL_HEIGHT * raw_depth / camera.lines;
  double proj_side = 0;
  double proj_up = 0;
  double proj_depth = 0;
  if (shear) {
    proj_side = dx * c - dy * s;
    proj_depth = raw_depth;
    proj_up = (place.lines + camera.tilt + camera.roll * raw_ratio) * raw_depth / RIFT_FOCAL_LENGTH;
  } else {
    project_point(camera, false, object.x, object.y, world_height, proj_side, proj_up, proj_depth);
    if (proj_depth < MIN_OBJECT_DEPTH) {
      return false;
    }
  }
  double const lines = proj_up * RIFT_FOCAL_LENGTH / proj_depth;
  double const x = 48 * (proj_side / proj_depth) / WINDOW_COLUMNS;
  double const half_width = place.scale * SHAPE_WIDTH / 2 / WINDOW_COLUMNS;
  sprite.left = static_cast<float>(x - half_width);
  sprite.right = static_cast<float>(x + half_width);
  sprite.bottom = static_cast<float>(lines / WINDOW_LINES);
  sprite.top = static_cast<float>((lines + place.scale * SHAPE_HEIGHT) / WINDOW_LINES);
  sprite.z = static_cast<float>((FAR + NEAR) / (FAR - NEAR) -
                                2 * FAR * NEAR / (FAR - NEAR) / (proj_depth * place.nearer));
  sprite.depth = static_cast<float>(proj_depth);
  return true;
}

bool rift_model(RiftCamera const& camera, RiftObject const& object, double time,
                RiftModel& model, bool all_around)
{
  constexpr double SPIN = 0.9;   // radians per second
  constexpr double WOBBLE = 2.1;
  constexpr double LEAN = 0.07;

  double const dx = object.x - camera.x;
  double const dy = object.y - camera.y;
  double const distance = std::hypot(dx, dy);
  double const depth =
    all_around ? distance : dx * std::sin(camera.heading) + dy * std::cos(camera.heading);
  if (depth < MIN_OBJECT_DEPTH) {
    return false;
  }
  if (is_of_fractalus(object)) {
    double const scale = fixed_scale(object, distance);
    double const angle = std::fmod(object.x * 2.399963 + object.y * 4.1, 2 * PI);
    model.x = static_cast<float>(object.x);
    model.y = static_cast<float>(object.y);
    model.height = static_cast<float>(object.lines);
    model.column = static_cast<float>(scale * fractalus::SHAPE_COLUMN);
    model.row = static_cast<float>(scale * fractalus::SHAPE_ROW);
    model.nearer =
      static_cast<float>(2 * FAR * NEAR / (FAR - NEAR) * (1 / FIXED_NEARER - 1));
    model.depth = static_cast<float>(depth);
    model.lean_x = model.lean_y = 0;
    model.right_x = static_cast<float>(std::sin(angle));
    model.right_y = static_cast<float>(std::cos(angle));
    return true;
  }
  // The same place for each heading of the camera, the picture is only like that
  // in the middle of the view
  Placement const place = place_object(camera, object, distance, distance);
  double const line = distance * CELL_HEIGHT / 96;
  model.x = static_cast<float>(object.x);
  model.y = static_cast<float>(object.y);
  model.height = static_cast<float>(camera.height + place.lines * line);
  model.column = static_cast<float>(place.scale * distance / 48);
  model.row = static_cast<float>(place.scale * line);
  model.nearer =
    static_cast<float>(2 * FAR * NEAR / (FAR - NEAR) * (1 / place.nearer - 1));
  model.depth = static_cast<float>(depth);

  double angle = 0; // of the right side, clockwise from +y
  model.lean_x = model.lean_y = 0;
  switch (object.kind) {
  case RiftObject::Kind::HULK:
    // Any direction, but always the same one. The first hulk of the game shows
    // its side.
    angle = std::fmod(object.x * 2.399963 + object.y * 4.1 + 5.1, 2 * PI);
    break;
  case RiftObject::Kind::SAUCER:
    angle = time * SPIN;
    model.lean_x = static_cast<float>(LEAN * std::cos(time * WOBBLE));
    model.lean_y = static_cast<float>(LEAN * std::sin(time * WOBBLE));
    break;
  case RiftObject::Kind::ROBOT:
    // There are pictures for both directions, so it is always seen from the front
    angle = std::atan2(dx, dy) + PI / 2;
    break;
  default:
    break;
  }
  model.right_x = static_cast<float>(std::sin(angle));
  model.right_y = static_cast<float>(std::cos(angle));
  return true;
}

RiftView RiftMotion::update(RiftFrame const& frame, double time)
{
  constexpr double MAX_DURATION = 0.4;
  constexpr double MAX_STEP = 2; // cells, anything else is a new place

  if (frame.serial != m_serial) {
    RiftCamera const& camera = frame.view.camera;
    bool const jump = m_serial == 0 || std::abs(camera.x - m_to.camera.x) > MAX_STEP ||
                      std::abs(camera.y - m_to.camera.y) > MAX_STEP;
    // Take as long as the game took for its last picture, and a bit more to not
    // stop when the next one is late
    m_duration = std::min((frame.time - m_frame_time) * 1.1, MAX_DURATION);
    m_from = jump ? frame.view : m_shown;
    m_to = frame.view;
    m_start_time = time;
    m_frame_time = frame.time;
    m_serial = frame.serial;
  }
  double const t = m_duration > 0 ? (time - m_start_time) / m_duration : 1;
  m_shown = mix(m_from, m_to, std::clamp(t, 0.0, 1.0));
  return m_shown;
}

int rift_cell_height(GameMemory memory, int x, int y)
{
  uint8_t const* const ram = memory.ram;
  if (memory.is_fractalus()) {
    return fractalus::cell_height(ram, x, y);
  }
  if (memory.is_eidolon()) {
    return eidolon::cell_height(ram, x, y);
  }
  uint8_t const value = ram[HEIGHT_TILE + ((x + 4 + 16 * (y + 4)) & 0xff)];
  bool mountain = true; // around the map
  if (x >= 64 && x < 128 && y >= -1 && y <= 46) {
    int const bit = y * 64 + x;
    mountain = ram[RIFT_MAP + (bit >> 3)] & 0x80 >> (bit & 7);
  }
  return mountain ? 0x80 | (value | 0xc0) >> 1 : (value & 0x7f) >> 1;
}

namespace {

/** The strength of the wind is a sum of waves that do not repeat together */
struct GustWave
{
  double amount;
  double period; // seconds
  double phase;
};
constexpr GustWave GUSTS[] = {{0.25, 13, 0}, {0.15, 7.3, 1}, {0.1, 29, 2}};

} // namespace

double rift_wind_from(GameMemory memory)
{
  uint16_t addr = RIFT_MAP;
  int size = RIFT_MAP_SIZE;
  if (memory.is_fractalus()) {
    addr = fractalus::HEIGHTS;
    size = fractalus::HEIGHTS_SIZE;
  } else if (memory.is_eidolon()) {
    addr = eidolon::NOISE; // the map changes when something is collected
    size = eidolon::MAP_SIZE;
  }
  uint8_t const* const map = memory.ram + addr;
  uint32_t hash = 2166136261;
  for (int i = 0; i < size; ++i) {
    hash = (hash ^ map[i]) * 16777619;
  }
  return (hash >> 16) * 2 * PI / 65536;
}

double rift_wind_travel(double time)
{
  constexpr double SPEED = 0.25; // cells per second, half to one and a half of it
  // The integral of 0.5 + gust
  double sum = time;
  for (GustWave const& wave : GUSTS) {
    double const frequency = 2 * PI / wave.period;
    sum -= wave.amount / frequency * std::cos(frequency * time + wave.phase);
  }
  return sum * SPEED;
}

RiftWind rift_wind(GameMemory memory, RiftCamera const& camera, double time)
{
  constexpr int REACH = 4;       // cells
  constexpr double DENSE = 0.35; // part of mountains that counts as all around

  double const from = rift_wind_from(memory);
  double const from_x = std::sin(from);
  double const from_y = std::cos(from);

  double all = 0;
  double all_mountains = 0;
  double upwind = 0;
  double upwind_mountains = 0;
  int const cell_x = static_cast<int>(std::floor(camera.x));
  int const cell_y = static_cast<int>(std::floor(camera.y));
  for (int y = cell_y - REACH; y <= cell_y + REACH + 1; ++y) {
    for (int x = cell_x - REACH; x <= cell_x + REACH + 1; ++x) {
      double const dx = x - camera.x;
      double const dy = y - camera.y;
      double const distance = std::hypot(dx, dy);
      // Nothing changes suddenly while driving
      double const weight = std::max(0.0, 1 - distance / REACH) / (1 + distance);
      double const facing =
        weight * std::max(0.0, (dx * from_x + dy * from_y) / std::max(distance, 0.5));
      bool const mountain = rift_cell_height(memory, x, y) >= 0x80;
      all += weight;
      upwind += facing;
      all_mountains += mountain ? weight : 0;
      upwind_mountains += mountain ? facing : 0;
    }
  }
  double gust = 0.5;
  for (GustWave const& wave : GUSTS) {
    gust += wave.amount * std::sin(2 * PI / wave.period * time + wave.phase);
  }
  RiftWind wind;
  wind.gust = static_cast<float>(gust);
  wind.ahead = static_cast<float>(std::cos(from - camera.heading));
  wind.right = static_cast<float>(std::sin(from - camera.heading));
  wind.enclosed = static_cast<float>(std::min(all_mountains / all / DENSE, 1.0));
  wind.sheltered = static_cast<float>(std::min(upwind_mountains / upwind / DENSE, 1.0));
  if (memory.is_eidolon()) { // only a draft in the caves
    wind.enclosed = wind.sheltered = 1;
  }
  return wind;
}

bool Landscape::update(GameMemory memory)
{
  uint8_t const* const ram = memory.ram;
  std::vector<uint8_t> source{static_cast<uint8_t>(memory.game)};
  auto const add = [&](uint16_t addr, int size) {
    source.insert(source.end(), ram + addr, ram + addr + size);
  };
  if (memory.is_fractalus()) {
    add(fractalus::HEIGHTS, fractalus::HEIGHTS_SIZE);
  } else if (memory.is_eidolon()) {
    // Not what is in the cells, that changes often
    for (int y = 0; y < eidolon::WORLD_SIZE; ++y) {
      for (int x = 0; x < eidolon::WORLD_SIZE; ++x) {
        source.push_back(static_cast<uint8_t>(eidolon::cell_height(ram, x, y)));
        source.push_back(eidolon::cell_flags(ram, x, y));
      }
    }
  } else {
    add(HEIGHT_TILE, 0x100);
    add(RIFT_MAP, RIFT_MAP_SIZE);
    add(HULK_LAST, 1 + 8 + 8);
    add(HULK_EXISTS, 8);
  }
  if (source == m_source) {
    return false;
  }
  m_source = std::move(source);
  build(memory);
  build_slopes();
  return true;
}

double Landscape::height_at(double x, double y) const
{
  double const column = (x - min_x()) * DETAIL;
  double const row = (y - min_y()) * DETAIL;
  int const i = static_cast<int>(std::floor(column));
  int const j = static_cast<int>(std::floor(row));
  auto const at = [&](int cx, int cy) {
    cx = m_periodic ? cx & (width() - 1) : std::clamp(cx, 0, width() - 1);
    cy = m_periodic ? cy & (height() - 1) : std::clamp(cy, 0, height() - 1);
    return static_cast<double>(m_heights[static_cast<size_t>(cy * width() + cx)]);
  };
  double const u = column - i;
  double const v = row - j;
  return (at(i, j) * (1 - u) + at(i + 1, j) * u) * (1 - v) +
         (at(i, j + 1) * (1 - u) + at(i + 1, j + 1) * u) * v;
}

void Landscape::build_slopes()
{
  constexpr int REACH = DETAIL / 2;
  int const columns = width();
  int const rows = this->height();
  auto const height = [&](int x, int y) {
    // Both are powers of two if the world repeats
    x = m_periodic ? x & (columns - 1) : std::clamp(x, 0, columns - 1);
    y = m_periodic ? y & (rows - 1) : std::clamp(y, 0, rows - 1);
    return m_heights[static_cast<size_t>(y) * static_cast<size_t>(columns) +
                     static_cast<size_t>(x)];
  };
  constexpr float SCALE = static_cast<float>(DETAIL / (2.0 * REACH * CELL_HEIGHT) / 4);
  m_slopes.resize(m_heights.size());
  for (int y = 0; y < rows; ++y) {
    for (int x = 0; x < columns; ++x) {
      // Sobel filter
      float const sw = height(x - REACH, y - REACH);
      float const se = height(x + REACH, y - REACH);
      float const nw = height(x - REACH, y + REACH);
      float const ne = height(x + REACH, y + REACH);
      float const across = 2 * (height(x + REACH, y) - height(x - REACH, y));
      float const along = 2 * (height(x, y + REACH) - height(x, y - REACH));
      m_slopes[static_cast<size_t>(y) * static_cast<size_t>(columns) + static_cast<size_t>(x)] = {
        (se - sw + ne - nw + across) * SCALE, (nw - sw + ne - se + along) * SCALE};
    }
  }
}

void Landscape::build(GameMemory memory)
{
  uint8_t const* const ram = memory.ram;
  m_periodic = memory.is_fractalus();
  bool const cave = memory.is_eidolon();
  if (cave) {
    m_min_x = m_min_y = -CAVE_MARGIN;
    m_cells_x = m_cells_y = eidolon::WORLD_SIZE + 2 * CAVE_MARGIN;
  } else {
    m_min_x = m_periodic ? 0 : MIN_X;
    m_min_y = m_periodic ? 0 : MIN_Y;
    m_cells_x = m_periodic ? fractalus::WORLD_SIZE : CHUNKS_X * CHUNK;
    m_cells_y = m_periodic ? fractalus::WORLD_SIZE : CHUNKS_Y * CHUNK;
  }
  int const CELLS_X = m_cells_x;
  int const CELLS_Y = m_cells_y;
  int const CORNERS_X = CELLS_X + 1;
  int const CORNERS_Y = CELLS_Y + 1;
  // The middle of an edge moves by a quarter of the edge's columns, in lines. That is
  // 1/8 of the length, or 1/4 with the wider columns and larger heights of Fractalus.
  // The caves have half of the length.
  float const amount = static_cast<float>(CELL_HEIGHT) / (cave ? 2 : m_periodic ? 4 : 8) / DETAIL;

  std::vector<uint8_t> corners(static_cast<size_t>(CORNERS_X * CORNERS_Y));
  auto const corner = [&](int x, int y) -> uint8_t& {
    return corners[static_cast<size_t>(y * CORNERS_X + x)];
  };
  for (int y = 0; y < CORNERS_Y; ++y) {
    for (int x = 0; x < CORNERS_X; ++x) {
      corner(x, y) = static_cast<uint8_t>(rift_cell_height(memory, min_x() + x, min_y() + y));
    }
  }
  for (int i = 0; !m_periodic && !cave && i <= std::min<int>(ram[HULK_LAST], 7); ++i) {
    int const x = ram[HULK_X + i] - MIN_X;
    int const y = ram[HULK_Y + i] - MIN_Y;
    if (ram[HULK_EXISTS + i] && x >= 0 && x < CORNERS_X && y >= 0 && y < CORNERS_Y) {
      corner(x, y) = HULK_HEIGHT;
    }
  }

  auto const edge = [&](int x0, int y0, int x1, int y1) {
    EdgeOffsets offsets{};
    if (cave) {
      raise_edge(offsets, 0, DETAIL, eidolon::cell_flags(ram, min_x() + x0, min_y() + y0),
                 eidolon::cell_flags(ram, min_x() + x1, min_y() + y1), amount);
    } else {
      split_edge(offsets, 0, DETAIL, corner(x0, y0), corner(x1, y1), amount);
    }
    return offsets;
  };

  int const columns = width();
  int const rows = height();
  m_heights.assign(static_cast<size_t>(columns * rows), 0);
  for (int y = 0; y < CELLS_Y; ++y) {
    for (int x = 0; x < CELLS_X; ++x) {
      EdgeOffsets const south = edge(x, y, x + 1, y);
      EdgeOffsets const north = edge(x, y + 1, x + 1, y + 1);
      EdgeOffsets const west = edge(x, y, x, y + 1);
      EdgeOffsets const east = edge(x + 1, y, x + 1, y + 1);
      // Neighbors calculate the same values for the edge they share
      for (int j = 0; j <= DETAIL; ++j) {
        for (int i = 0; i <= DETAIL; ++i) {
          float const u = static_cast<float>(i) / DETAIL;
          float const v = static_cast<float>(j) / DETAIL;
          float const flat = lerp_f(lerp_f(float(corner(x, y)), float(corner(x + 1, y)), u),
                                    lerp_f(float(corner(x, y + 1)),
                                           float(corner(x + 1, y + 1)), u),
                                    v);
          // The game has nothing between the edges, blend to the nearest ones
          auto const si = static_cast<size_t>(i);
          auto const sj = static_cast<size_t>(j);
          float const along_x = lerp_f(south[si], north[si], v);
          float const along_y = lerp_f(west[sj], east[sj], u);
          float const du = std::min(u, 1 - u);
          float const dv = std::min(v, 1 - v);
          float const offset = du + dv > 0 ? (along_x * du + along_y * dv) / (du + dv) : 0;
          int const column = x * DETAIL + i;
          int const row = y * DETAIL + j;
          if (column < columns && row < rows) {
            m_heights[static_cast<size_t>(row * columns + column)] = flat + offset;
          }
        }
      }
    }
  }
}
