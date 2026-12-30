// SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

// Tests what is read from The Eidolon, on made up memory of the game

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <iterator>
#include <memory>

#include "eidolon.hpp"
#include "eidolon_controls.hpp"
#include "legend.hpp"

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

} // namespace

int main()
{
  auto const sys = std::make_unique<c64_t>();
  uint8_t* const ram = sys->ram;
  GameMemory const memory(ram, Game::EIDOLON);
  CHECK(!is_rift_code(memory));
  constexpr uint8_t BEGIN[] = {0xad, 0x37, 0x88, 0x30};
  constexpr uint8_t DONE[] = {0xa9, 0x01, 0x8d, 0x52, 0x88};
  std::copy(std::begin(BEGIN), std::end(BEGIN), ram + 0x4a03);
  std::copy(std::begin(DONE), std::end(DONE), ram + eidolon::FRAME_DONE_1);
  CHECK(is_rift_code(memory) && !is_rift_code(ram));

  // Title, play, pause. The last level is dark, at its end there is nothing to see.
  CHECK(!eidolon::is_play(ram));
  ram[0x8839] = ram[0xcec5] = ram[0x883c] = 0xff;
  CHECK(eidolon::is_play(ram) && !is_rift_paused(memory));
  ram[0x883a] = 0x80;
  CHECK(is_rift_paused(memory));
  ram[0x883a] = 0;
  ram[0xcec5] = 0;
  CHECK(eidolon::is_play(ram));
  ram[0x883c] = 0;
  CHECK(!eidolon::is_play(ram));
  ram[0xcec5] = 0xff;
  CHECK(eidolon::is_play(ram));

  ram[0x885b] = 0x0c;
  ram[0x9fdc] = 0x06;
  CHECK(eidolon::rock_color(ram) == 12 && eidolon::line_color(ram) == 0);
  ram[0xcec5] = 0; // the rock is black
  CHECK(eidolon::line_color(ram) == 6);
  ram[0xcec5] = 0xff;

  // A corridor to the north with a barrier, a fireball and a jewel
  constexpr int X = 8;
  auto const cell = [&](int x, int y) -> uint8_t& { return ram[eidolon::MAP + y * 16 + x]; };
  for (int y = 1; y < 8; ++y) {
    cell(X, y) = 0x80;
  }
  cell(X, 3) = 0xf1;
  cell(X, 5) = 0x40;
  cell(X, 7) = 0xe3;
  constexpr uint8_t COLORS[] = {0x0a, 0x07, 0x0d, 0x0e};
  std::copy(std::begin(COLORS), std::end(COLORS), ram + 0x9192);
  CHECK(rift_cell_height(memory, X, 1) == 0xa0 && rift_cell_height(memory, X + 1, 1) == 0);
  CHECK(rift_cell_height(memory, X, -1) == 0 && rift_cell_height(memory, 16, 1) == 0);
  ram[eidolon::NOISE + 2 * 16 + X] = 0x3e;
  CHECK(rift_cell_height(memory, X, 2) == 0xbe);
  auto const items = eidolon::read_items(ram);
  using ItemKind = eidolon::Item::Kind;
  CHECK(items.size() == 3);
  CHECK(items[0].kind == ItemKind::FIREBALL && items[0].y == 3 && items[0].color == 7);
  CHECK(near(items[0].height, 112));
  CHECK(items[1].kind == ItemKind::BARRIER && items[1].y == 5);
  CHECK(items[2].kind == ItemKind::JEWEL && items[2].x == X && items[2].color == 14);

  // The ceiling is an arch, closed at both sides and symmetric
  Landscape landscape;
  CHECK(landscape.update(memory) && !landscape.update(memory));
  CHECK(!landscape.periodic());
  CHECK(near(landscape.height_at(X, 4), 0xa0) && near(landscape.height_at(X - 1, 4), 0));
  CHECK(near(landscape.height_at(X + 0.5, 4), 0xa0 / 2.0 + 64));
  CHECK(near(landscape.height_at(X + 0.25, 4), landscape.height_at(X - 0.25, 4)));
  CHECK(near(landscape.height_at(-3, 4), 0) && near(landscape.height_at(X + 3, 4), 0));
  for (double x = X - 0.43; x <= X + 0.43; x += 0.01) { // where the game lets one drive
    CHECK(landscape.height_at(x, 3.7) > eidolon::EYE_HEIGHT + 20);
  }
  // Collecting something does not change the rock, opening it does
  cell(X, 3) = 0x80;
  CHECK(!landscape.update(memory));
  cell(X + 1, 3) = 0x80;
  CHECK(landscape.update(memory));

  // Camera, a red fireball, and a creature that is not in the view
  ram[0x8827] = 0x80;
  ram[0x8828] = X;
  ram[0x882a] = 1;
  ram[0x882f] = 0x40;
  std::fill_n(ram + 0x8728, 12, uint8_t{0xff});
  ram[0x8728 + 2] = 0;
  ram[0x86bc + 2] = 5;
  ram[0x86c8 + 2] = 0x40;
  ram[0x8728 + 8] = 0;
  ram[0x8668 + 8] = 0xff;
  RiftFrame frame = eidolon::read_frame(*sys);
  RiftCamera const& camera = frame.view.camera;
  CHECK(near(camera.x, 8.5) && near(camera.y, 1) && near(camera.heading, std::acos(-1) / 2));
  CHECK(near(camera.height, eidolon::EYE_HEIGHT) && camera.lines == 96);
  using Kind = RiftObject::Kind;
  RiftObject const& fireball = frame.view.objects[2];
  CHECK(fireball.visible && fireball.kind == Kind::FIREBALL && fireball.color == 10);
  CHECK(near(fireball.x, 5) && near(fireball.y, 0.25) && !frame.view.objects[1].visible);
  CHECK(frame.view.objects[8].kind == Kind::CREATURE && !frame.view.objects[8].visible);
  CHECK(!eidolon::is_attack(ram));
  ram[0x8668 + 8] = 1;
  ram[0x8698 + 8] = 0x80;
  frame = eidolon::read_frame(*sys);
  CHECK(frame.view.objects[8].visible && !frame.view.objects[8].is_fixed());
  CHECK(is_rift_attack(memory));

  // A part of a creature, 2 bytes wide and 2 lines high
  constexpr int SHAPE = 0xd800; // RAM below the I/O chips
  constexpr uint8_t PART[] = {2, 2, 0xff, 1, 0, 0, 0x40, 0x03, 0x00, 0xb0};
  std::copy(std::begin(PART), std::end(PART), ram + SHAPE);
  ram[0x879b] = 8;
  ram[0xbe] = 0x13; // for a creature in the middle of the view
  ram[0xbf] = 0x41;
  ram[0xd2] = SHAPE & 0xff;
  ram[0xd3] = SHAPE >> 8;
  eidolon::Artist artist;
  auto const draw = [&] {
    artist.on_instruction(0x5e7b, *sys);
    artist.on_instruction(0xd78e, *sys);
    artist.finish(ram);
    artist.show();
    return artist.drawing().creatures[0];
  };
  sys->cpu_port = 0x24;
  using eidolon::Picture;
  auto const pixel = [](Picture const& picture, int x, int line) {
    return picture.pixels[static_cast<size_t>((line + Picture::ABOVE) * Picture::WIDTH +
                                              Picture::WIDTH / 2 + x)];
  };
  Picture picture = draw();
  CHECK(picture.visible && !artist.drawing().creatures[1].visible);
  CHECK(std::count(picture.pixels.begin(), picture.pixels.end(), 0) ==
        static_cast<int>(picture.pixels.size()) - 4);
  CHECK(pixel(picture, -8, 0x40) == 1 && pixel(picture, -1, 0x40) == 3);
  CHECK(pixel(picture, -4, 0x41) == 2 && pixel(picture, -3, 0x41) == 3);
  ram[0xc0] = 0x80; // the other way around
  picture = draw();
  CHECK(pixel(picture, -4, 0x40) == 3 && pixel(picture, 3, 0x40) == 1);
  CHECK(pixel(picture, -2, 0x41) == 3 && pixel(picture, -1, 0x41) == 2);
  CHECK(std::count(picture.pixels.begin(), picture.pixels.end(), 0) ==
        static_cast<int>(picture.pixels.size()) - 4);
  sys->cpu_port = 0x25; // something else at that address
  CHECK(!draw().visible);

  // Points of the beam, but not those of the fireballs before it
  sys->cpu.X = 0x80;
  sys->cpu.Y = 0x50;
  artist.on_instruction(0x5e7b, *sys);
  artist.on_instruction(0x5ddb, *sys);
  artist.on_instruction(0x61bc, *sys);
  artist.on_instruction(0x5ddb, *sys);
  sys->cpu.X = 0x10; // outside
  artist.on_instruction(0x5ddb, *sys);
  CHECK(artist.drawing().points.empty());
  artist.finish(ram);
  artist.show();
  auto const& points = artist.drawing().points;
  CHECK(points.size() == 1 && points[0].x == 80 && points[0].y == 16);

  // Gamepad
  EidolonControls const controls;
  PadState pad;
  PadInput input = controls.update(pad, ram);
  CHECK(input.joystick == 0 && input.keys.empty());
  pad.move_x = -1;
  pad.move_y = 1;
  pad.fire = pad.up = pad.action = true;
  input = controls.update(pad, ram);
  CHECK(input.joystick == (C64_JOYSTICK_LEFT | C64_JOYSTICK_UP | C64_JOYSTICK_BTN));
  CHECK((input.keys == std::vector<int>{C64_KEY_SPACE, '2'}));
  ram[0x8839] = 0;
  input = controls.update(pad, ram);
  CHECK(input.keys == std::vector<int>{C64_KEY_F1});

  CHECK(systems_legend(Game::EIDOLON).size() > 5 && races_legend(Game::EIDOLON).size() > 5);
  return EXIT_SUCCESS;
}
