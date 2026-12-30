// SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

// Tests projection, camera motion and mesh with made up data

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <numbers>
#include <vector>

#include "rift.hpp"
#include "shapes.hpp"

#define CHECK(expr)                                                   \
  do {                                                                \
    if (!(expr)) {                                                    \
      fprintf(stderr, "%s:%d: failed: %s\n", __FILE__, __LINE__, #expr); \
      return EXIT_FAILURE;                                            \
    }                                                                 \
  } while (false)

namespace {

bool near(double a, double b)
{
  return std::abs(a - b) < 0.01;
}

struct Point
{
  double x, y; // in the game's units, 128/128 is the center
};

Point project(RiftCamera const& camera, double x, double y, double height, bool shear = false)
{
  float m[16];
  rift_matrix(camera, m, VIEW_HEIGHT, shear);
  double out[4];
  for (int i = 0; i < 4; ++i) {
    out[i] = m[i] * x + m[4 + i] * y + m[8 + i] * height + m[12 + i];
  }
  return {128 + 40 * out[0] / out[3], 128 + 48 * out[1] / out[3]};
}

} // namespace

int main()
{
  // x = 128 + 48 * side / depth, y = 128 + 96 * up / depth, up is 1/128 cells
  RiftCamera camera;
  camera.x = 70;
  camera.y = 35;
  camera.height = 50;
  Point p = project(camera, 71, 37, 50 + 64);
  CHECK(near(p.x, 128 + 24) && near(p.y, 128 + 24));

  // Heading 90 degrees looks along +x, -y is right
  camera.heading = std::numbers::pi / 2;
  p = project(camera, 72, 34, 50);
  CHECK(near(p.x, 128 + 24) && near(p.y, 128));

  // With shear, the horizon goes up by tilt, and by roll for each side/depth
  camera.tilt = 5;
  camera.roll = 8;
  p = project(camera, 72, 34, 50, true);
  CHECK(near(p.x, 128 + 24) && near(p.y, 128 + 5 + 4));

  // Without shear, roll rotates both axes so vertical features tilt with the horizon
  RiftCamera banked;
  banked.lines = 192;
  banked.roll = 60;
  Point const h0 = project(banked, 0, 10, 0);
  Point const h1 = project(banked, 1, 10, 0);
  Point const v1 = project(banked, 0, 10, 128);
  double const hx = (h1.x - h0.x) * 4 * 0.9365;
  double const hy = h1.y - h0.y;
  double const vx = (v1.x - h0.x) * 4 * 0.9365;
  double const vy = v1.y - h0.y;
  CHECK(hy > 0 && vx < 0);
  CHECK(std::abs(hx * vx + hy * vy) < 1e-2);

  // Motion: starts at the first picture, then is continuous
  RiftMotion motion;
  RiftFrame frame;
  frame.serial = 1;
  frame.time = 10;
  frame.view.camera.x = 70;
  frame.view.camera.heading = 2 * std::numbers::pi * 250 / 256;
  CHECK(near(motion.update(frame, 10).camera.x, 70));
  frame.serial = 2;
  frame.time = 10.2;
  frame.view.camera.x = 70.5;
  frame.view.camera.heading = 2 * std::numbers::pi * 6 / 256;
  CHECK(near(motion.update(frame, 10.2).camera.x, 70));
  RiftCamera const half = motion.update(frame, 10.2 + 0.11).camera;
  CHECK(near(half.x, 70.25));
  CHECK(near(std::remainder(half.heading, 2 * std::numbers::pi), 0)); // the short way
  frame.serial = 3;
  frame.time = 10.31;
  frame.view.camera.x = 71;
  CHECK(near(motion.update(frame, 10.31).camera.x, 70.25));
  CHECK(near(motion.update(frame, 12).camera.x, 71));
  frame.serial = 4;
  frame.view.camera.x = 100; // a new place is not a motion
  CHECK(near(motion.update(frame, 12).camera.x, 100));

  // Objects move with the picture, unless it is another one
  RiftObject& object = frame.view.objects[0];
  object = {true, RiftObject::Kind::SAUCER, 100, 40, 60, 3, 6};
  frame.serial = 5;
  frame.time = 20;
  CHECK(near(motion.update(frame, 20).objects[0].x, 100));
  object.x = 100.5;
  object.lines = 40;
  frame.serial = 6;
  frame.time = 20.2;
  motion.update(frame, 20.2);
  RiftObject const moving = motion.update(frame, 20.2 + 0.11).objects[0];
  CHECK(near(moving.x, 100.25) && near(moving.lines, 50));
  object.x = 104;
  frame.serial = 7;
  CHECK(near(motion.update(frame, 20.4).objects[0].x, 104));

  // Hulk: size of the game's table, bottom three lines below its cell
  RiftCamera level;
  level.x = 70;
  level.y = 35;
  level.height = 40;
  RiftObject hulk{true, RiftObject::Kind::HULK, 70, 36, 0, 8, 2};
  RiftSprite sprite;
  CHECK(rift_sprite(level, hulk, sprite));
  CHECK(near((sprite.top - sprite.bottom) * 48, 42 * 40 / 62.0));
  CHECK(near((sprite.right - sprite.left) * 40, 24 * 40 / 62.0));
  CHECK(near(sprite.bottom * 48, 96 * (32 - 40) / 128.0 - 3));
  CHECK(near(sprite.left, -sprite.right));
  hulk.y = 34;
  CHECK(!rift_sprite(level, hulk, sprite));

  // Models have the size and place of the picture in the middle of the view
  hulk.y = 36;
  RiftModel model;
  CHECK(rift_sprite(level, hulk, sprite) && rift_model(level, hulk, 0, model));
  p = project(level, model.x + 12 * model.column, model.y, model.height + 42 * model.row);
  CHECK(near((p.x - 128) / 40, sprite.right) && near((p.y - 128) / 48, sprite.top));
  CHECK(near(project(level, model.x, model.y, model.height).y, 128 + 48 * sprite.bottom));
  CHECK(near(std::hypot(model.right_x, model.right_y), 1));

  // They do not turn or change with the camera, unlike robot and saucers
  RiftModel turned;
  RiftCamera other = level;
  other.heading = 0.5;
  CHECK(rift_model(other, hulk, 9, turned));
  CHECK(near(turned.right_x, model.right_x) && near(turned.column, model.column) &&
        near(turned.height, model.height));
  RiftObject const saucer{true, RiftObject::Kind::SAUCER, 70, 36, 0, 3, 2};
  CHECK(rift_model(level, saucer, 0, model) && rift_model(level, saucer, 1, turned));
  CHECK(!near(turned.right_x, model.right_x));
  RiftObject const robot{true, RiftObject::Kind::ROBOT, 70, 36, 0, 1, 2};
  CHECK(rift_model(level, robot, 1, model));
  CHECK(near(model.right_x, 1) && near(model.right_y, 0));
  hulk.y = 34;
  CHECK(!rift_model(level, hulk, 0, model));

  // Shape: a run, three single pixels, broken data ends somewhere
  std::vector<uint8_t> packed(0x10000);
  packed[0x36b7 + 8 * 2 + 1] = 0x50;
  packed[0x5000] = 2;
  packed[0x5002] = 4 << 2 | 2;            // five pixels of color 2
  packed[0x5001] = 0x80 | 1 << 4 | 3 << 2; // 1, 3, 0
  Shape shape = read_shape(packed.data(), 8);
  CHECK(shape[0] == 2 && shape[4] == 2 && shape[5] == 1 && shape[6] == 3 && shape[7] == 0);
  CHECK(shape.back() == 0);
  std::fill(packed.begin() + 0x5000, packed.begin() + 0x5100, 0x7f);
  shape = read_shape(packed.data(), 8);
  CHECK(shape.back() == 3);
  CHECK(smooth_shape(shape).size() == SHAPE_WIDTH * SHAPE_SCALE_X * SHAPE_HEIGHT * SHAPE_SCALE_Y * 4);

  // Mesh: same corners as the game's grid, mountains around the map
  std::vector<uint8_t> ram(0x10000);
  for (int i = 0; i < 256; ++i) {
    ram[0x0400 + i] = static_cast<uint8_t>(i * 37);
  }
  ram[0x780a + (10 * 64 + 70) / 8] = 0x80 >> (70 & 7);
  ram[0x77da] = 80; // hulk
  ram[0x77e2] = 20;
  ram[0x35fc] = 1;
  CHECK(rift_cell_height(ram.data(), 70, 10) >= 224);
  CHECK(rift_cell_height(ram.data(), 71, 10) < 64);
  CHECK(rift_cell_height(ram.data(), 63, 10) >= 224);
  Landscape landscape;
  CHECK(landscape.update(ram.data()));
  CHECK(!landscape.update(ram.data()));
  auto const height = [&](int x, int y) {
    return landscape.heights()[static_cast<size_t>((y - Landscape::MIN_Y) * Landscape::DETAIL *
                                                     Landscape::WIDTH +
                                                   (x - Landscape::MIN_X) * Landscape::DETAIL)];
  };
  CHECK(near(height(70, 10), rift_cell_height(ram.data(), 70, 10)));
  CHECK(near(height(71, 10), rift_cell_height(ram.data(), 71, 10)));
  CHECK(near(height(80, 20), 32));

  // Slopes: up to a mountain that is alone in the ground, from all sides
  std::fill(ram.begin() + 0x0400, ram.begin() + 0x0500, 0);
  CHECK(landscape.update(ram.data()));
  auto const slope = [&](double x, double y) {
    return landscape.slopes()[static_cast<size_t>((y - Landscape::MIN_Y) * Landscape::DETAIL) *
                                Landscape::WIDTH +
                              static_cast<size_t>((x - Landscape::MIN_X) * Landscape::DETAIL)];
  };
  CHECK(landscape.slopes().size() == landscape.heights().size());
  CHECK(slope(69.5, 10)[0] > 0.5f && slope(70.5, 10)[0] < -0.5f);
  CHECK(slope(70, 9.5)[1] > 0.5f && slope(70, 10.5)[1] < -0.5f);
  CHECK(near(slope(75, 10)[0], 0) && near(slope(75, 10)[1], 0));

  // Edges are split like in the game: between mountains of 224 the sums are
  // 0x1c1, up by 16, then 0x1a2, up by 8. Ground of 63 stays, then goes down.
  std::fill(ram.begin() + 0x0400, ram.begin() + 0x0500, 0);
  ram[0x0400 + ((90 + 4 + 16 * (30 + 4)) & 0xff)] = 0x7f;
  ram[0x0400 + ((91 + 4 + 16 * (30 + 4)) & 0xff)] = 0x7f;
  CHECK(landscape.update(ram.data()));
  auto const along = [&](int x, int y, int step) {
    return landscape.heights()[static_cast<size_t>((y - Landscape::MIN_Y) * Landscape::DETAIL *
                                                     Landscape::WIDTH +
                                                   (x - Landscape::MIN_X) * Landscape::DETAIL +
                                                   step * Landscape::DETAIL / 4)];
  };
  CHECK(near(along(58, 20, 2), 224 + 16));
  CHECK(near(along(58, 20, 1), 224 + 8 + 8));
  CHECK(near(along(90, 30, 2), 63));
  CHECK(near(along(90, 30, 1), 63 - 8));
  ram[0x35fc] = 0;
  CHECK(landscape.update(ram.data()));
  CHECK(near(height(80, 20), rift_cell_height(ram.data(), 80, 20)));

  // Wind: it turns with the rover, mountains shelter only on its side
  std::vector<uint8_t> wind_ram(0x10000);
  camera = {};
  camera.x = 96;
  camera.y = 24;
  RiftWind wind = rift_wind(wind_ram.data(), camera, 0);
  CHECK(wind.enclosed == 0 && wind.sheltered == 0);
  double const from = std::atan2(wind.right, wind.ahead);
  camera.heading = from;
  wind = rift_wind(wind_ram.data(), camera, 0);
  CHECK(near(wind.ahead, 1) && near(wind.right, 0));
  CHECK(near(std::remainder(rift_wind_from(wind_ram.data()) - from, 2 * std::numbers::pi), 0));
  // Fog moves as fast as the gusts are strong
  for (double time = 0; time < 60; time += 0.7) {
    double const speed = (rift_wind_travel(time + 0.01) - rift_wind_travel(time - 0.01)) / 0.02;
    float const gust = rift_wind(wind_ram.data(), camera, time).gust;
    CHECK(gust >= 0 && gust <= 1 && near(speed, 0.25 * (0.5 + double(gust))));
  }
  camera.heading = from - std::numbers::pi / 2;
  wind = rift_wind(wind_ram.data(), camera, 0);
  CHECK(near(wind.ahead, 0) && near(wind.right, 1));
  std::fill_n(wind_ram.begin() + 0x780a, 0x190, uint8_t{0xff});
  wind = rift_wind(wind_ram.data(), camera, 0);
  CHECK(wind.enclosed == 1 && wind.sheltered == 1);
  // Only the mountains in the east, their map decides where the wind is from
  for (int i = 0; i < 0x190; ++i) {
    wind_ram[static_cast<size_t>(0x780a + i)] = i % 8 >= 4 ? 0xff : 0;
  }
  camera.x = 94;
  camera.heading = std::numbers::pi / 2;
  wind = rift_wind(wind_ram.data(), camera, 0);
  CHECK(wind.enclosed > 0 && wind.enclosed < 1 && (wind.sheltered > wind.enclosed) == (wind.ahead > 0));
  return EXIT_SUCCESS;
}
