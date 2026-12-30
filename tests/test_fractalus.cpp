// SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

// Tests what is read from Rescue on Fractalus!, on made up memory of the game

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <memory>

#include "fractalus.hpp"
#include "fractalus_controls.hpp"

#define CHECK(expr)                                                      \
  do {                                                                   \
    if (!(expr)) {                                                       \
      fprintf(stderr, "%s:%d: failed: %s\n", __FILE__, __LINE__, #expr); \
      return EXIT_FAILURE;                                               \
    }                                                                    \
  } while (false)

namespace {

bool near(double a, double b, double tolerance = 1e-4)
{
  return std::abs(a - b) < tolerance;
}

void set_word(uint8_t* ram, int addr, int value)
{
  ram[addr] = static_cast<uint8_t>(value);
  ram[addr + 1] = static_cast<uint8_t>(value >> 8);
}

} // namespace

int main()
{
  auto const sys = std::make_unique<c64_t>();
  uint8_t* const ram = sys->ram;
  GameMemory const memory(ram, Game::FRACTALUS);
  CHECK(!is_rift_code(memory));
  constexpr uint8_t CODE[] = {0x20, 0x87, 0x2a, 0x20, 0x00, 0x89};
  std::copy(std::begin(CODE), std::end(CODE), ram + 0x1bce);
  CHECK(is_rift_code(memory) && !is_rift_code(ram));

  // Colors: sky, outlines, ground
  ram[0xfa] = 0x78;
  ram[0x5c78] = ram[0xd8] = 0x70;
  ram[0x8078] = 0x36;
  ram[0xdc] = ram[0xd7] = 9;
  CHECK(rift_sky_color(memory) == 7 && fractalus::ridge_color(ram) == 0);
  CHECK(fractalus::ground_color(ram) == 9 && !is_rift_sky_flash(memory));
  ram[0x3f] = 0x01; // already back to the normal ones
  CHECK(!is_rift_sky_flash(memory));
  ram[0xdc] = 8;
  CHECK(is_rift_sky_flash(memory));
  ram[0xdc] = 9;
  ram[0x3f] = 0;

  // Camera in cell 15, 3 to the east
  set_word(ram, 0x87, 0x0f80);
  set_word(ram, 0x89, 0x0340);
  set_word(ram, 0x8b, 0x5080);
  set_word(ram, 0xa0, 2048);
  ram[0xa6] = 6;
  ram[0xa4] = 0x01; // slope of 1
  ram[0x5e] = 0xff;
  // A gun on a mountain across the border of the world, a wreck, an explosion
  ram[0x0200 + 3 * 16 + 1] = 0xa0;
  ram[0x0400 + 3 * 16 + 1] = 0x64;
  ram[0x0200 + 4 * 16 + 14] = 0x21;
  ram[0x0400 + 4 * 16 + 14] = 0xc8;
  ram[0x0200 + 9 * 16 + 14] = 0x90;
  ram[0x0400 + 9 * 16 + 14] = 0xfb;
  RiftFrame frame = fractalus::read_frame(*sys, {});
  RiftCamera const& camera = frame.view.camera;
  CHECK(near(camera.x, -0.5) && near(camera.y, 3.25) && near(camera.height, 80.5));
  CHECK(near(camera.heading, std::acos(-1) / 2) && camera.lines == 192);
  CHECK(near(camera.tilt, 2 * (6 - 0.5) - 3) && near(camera.roll, 24));

  // Live 25 Hz flight state matches the ship coordinates and attitude
  ram[0xc7] = 0;
  ram[0x3b] = 0;
  ram[0x3c] = 0;
  ram[0x41] = 0;
  ram[0x48] = 2;
  CHECK(fractalus::is_live_flight(ram));
  set_word(ram, 0x998, 0xf800); // 15.5 cells
  set_word(ram, 0x99a, 0x3400); // 3.25 cells
  set_word(ram, 0x31, 0x1420);  // 80.5 height units
  set_word(ram, 0x996, 0x1000); // 90 degrees
  set_word(ram, 0x25, 0x0200);  // roll +2.0
  set_word(ram, 0x28, 0xfe00);  // pitch -2.0
  RiftCamera const live = fractalus::read_live_camera(ram, camera);
  CHECK(near(live.x, -0.5) && near(live.y, 3.25) && near(live.height, 80.5));
  CHECK(near(live.heading, std::acos(-1) / 2) && live.lines == 192);
  CHECK(near(live.roll, 24) && near(live.tilt, 2 * (6 - 4 * -2) - 3));
  set_word(ram, 0x31, 0x4500);
  CHECK(near(fractalus::read_live_camera(ram, camera).height, 255.996));
  ram[0x3b] = 2;
  CHECK(!fractalus::is_live_flight(ram));
  ram[0x3b] = 0;
  using Kind = RiftObject::Kind;
  auto const& objects = frame.view.objects;
  // The closest first, all in the copy of the world around the camera
  CHECK(objects[0].kind == Kind::GUN && objects[0].x == 1 && objects[0].y == 3 &&
        objects[0].lines == 0xa0 && objects[0].shape == fractalus::SHAPE_GUN);
  CHECK(objects[1].kind == Kind::WRECK && objects[1].x == -2 && objects[1].y == 4 &&
        objects[1].shape == fractalus::SHAPE_WRECK_MIRRORED);
  CHECK(objects[2].kind == Kind::BLAST && objects[2].shape == fractalus::SHAPE_BLAST + 3);

  // The camera never jumps when the game's coordinates start again
  RiftFrame previous;
  previous.view.camera.x = 47.9;
  previous.view.camera.y = -28.9;
  set_word(ram, 0x87, 0x0010);
  frame = fractalus::read_frame(*sys, previous);
  CHECK(near(frame.view.camera.x, 48.0625) && near(frame.view.camera.y, -28.75));
  previous.view.camera.x = 130; // except far away, where floats are not exact
  CHECK(near(fractalus::read_frame(*sys, previous).view.camera.x, 0.0625));

  // The same projection as the game: 128 height units are a cell, as wide as high
  RiftCamera level;
  level.lines = 192;
  level.height = 100;
  RiftObject gun = objects[0];
  gun.x = 0;
  gun.y = 1;
  gun.lines = 100;
  RiftSprite sprite;
  CHECK(rift_sprite(level, gun, sprite, 88) && near(sprite.bottom, 0));
  CHECK(near(sprite.left, -sprite.right) && sprite.right > 0);
  gun.lines = 100 + 128 * 44 / 192.0;
  CHECK(rift_sprite(level, gun, sprite, 88) && near(sprite.bottom, 1));
  RiftModel model;
  CHECK(rift_model(level, gun, 0, model));
  CHECK(near(model.height, gun.lines, 1e-3) && near(model.x, 0) && near(model.y, 1));
  CHECK(near(SHAPE_WIDTH * model.column, 1 / 24.0)); // a 24th of a cell in the game
  gun.y = 8;
  CHECK(rift_model(level, gun, 0, model) && SHAPE_WIDTH * model.column > 1 / 24.0);

  // Landscape without an end
  Landscape landscape;
  CHECK(landscape.update(memory) && !landscape.update(memory));
  CHECK(landscape.periodic() && landscape.width() == 256 && landscape.height() == 256);
  CHECK(near(landscape.height_at(1, 3), 0xa0) && near(landscape.height_at(17, -13), 0xa0));
  CHECK(near(landscape.height_at(14, 4), 0x21));
  CHECK(near(landscape.height_at(15.999, 7.5), landscape.height_at(0, 7.5), 0.5));
  ram[0x0200] = 0x80;
  CHECK(landscape.update(memory) && near(landscape.height_at(16, 16), 0x80));

  // Shapes have one bit per pixel and fill the width
  ram[0x8c81] = 0x80;
  ram[0x8c84] = 0x01;
  Shape const shape = fractalus::read_shape(ram, fractalus::SHAPE_GUN);
  CHECK(shape[0] == 2 && shape[SHAPE_WIDTH - 1] == 2 && shape[SHAPE_WIDTH / 2] == 0);
  ram[0x8d79] = 0x80;
  CHECK(fractalus::read_shape(ram, fractalus::SHAPE_WRECK)[0] == 2);
  CHECK(fractalus::read_shape(ram, fractalus::SHAPE_WRECK_MIRRORED)[SHAPE_WIDTH - 1] == 2);
  CHECK(fractalus::read_shape(ram, 100) == Shape{});

  // Landed with systems off, or paused, stops the main loop without a pilot outside
  CHECK(!is_rift_paused(memory) && fractalus::pilot_area(ram)[2] == 0);
  ram[0x3b] = 2;
  ram[0x3c] = 1;
  CHECK(is_rift_paused(memory) && fractalus::pilot_area(ram)[2] == 0);
  ram[0x3c] = 0;
  ram[0x41] = 1;
  CHECK(is_rift_paused(memory) && fractalus::pilot_area(ram)[2] == 0);
  ram[0x41] = 0;

  // A pilot runs to the ship
  ram[0x3b] = 3;
  ram[0x3d] = 0x80;
  ram[0x3e] = 0x82;
  set_word(ram, 0x50, 0x0100);
  auto const [left, top, right, bottom] = fractalus::pilot_area(ram);
  CHECK(is_rift_paused(memory) && left < 160 - 12 && right > 160 + 12);
  CHECK(top <= 42 && bottom >= 42 + 36 && bottom < 42 + 50);

  CHECK(!is_rift_attack(memory));
  ram[0x5e] = 0x20; // saucer
  CHECK(is_rift_attack(memory));

  // Gamepad: a stick that is moved a bit presses for a part of the time
  FractalusControls controls;
  auto const presses = [&](float x) {
    PadState pad;
    pad.move_x = x;
    int count = 0;
    for (int i = 0; i < 80; ++i) {
      count += (controls.update(pad, true).joystick & (x < 0 ? C64_JOYSTICK_LEFT
                                                             : C64_JOYSTICK_RIGHT)) != 0;
    }
    return count;
  };
  CHECK(presses(0) == 0 && presses(1) == 80 && presses(-1) == 80);
  CHECK(presses(0.5f) == 40 && presses(-0.25f) == 20);
  PadState pad;
  pad.aim_y = 1;
  pad.down = true;
  pad.fire = true;
  auto const flying = controls.update(pad, true);
  CHECK(flying.joystick == C64_JOYSTICK_BTN && (flying.keys == std::vector<int>{'.', 'L'}));
  CHECK((controls.update(pad, false).keys == std::vector<int>{C64_KEY_F5}));
  return EXIT_SUCCESS;
}
