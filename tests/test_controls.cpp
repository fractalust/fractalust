// SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

// Tests gamepad and headset controls on made up memory of the game

#include <cstdio>
#include <cstdlib>
#include <memory>

#include "rift_controls.hpp"

#define CHECK(expr)                                                      \
  do {                                                                   \
    if (!(expr)) {                                                       \
      fprintf(stderr, "%s:%d: failed: %s\n", __FILE__, __LINE__, #expr); \
      return EXIT_FAILURE;                                               \
    }                                                                    \
  } while (false)

int main()
{
  auto const sys = std::make_unique<c64_t>();
  uint8_t* ram = sys->ram;
  RiftControls controls;

  // Not in a rift: the gamepad is a joystick
  PadState pad;
  pad.move_y = 1;
  pad.left = true;
  pad.action = true;
  CHECK(controls.set_pad(pad, ram) ==
        (C64_JOYSTICK_UP | C64_JOYSTICK_LEFT | C64_JOYSTICK_BTN));

  ram[0x0890] = 0x20; // main loop
  ram[0x0891] = 0xcb;
  ram[0x0892] = 0x1a;
  ram[0x08ce] = 0x8d;
  ram[0x08cf] = 0xb9;
  ram[0x08d0] = 0xfe;
  uint8_t& fire_latch = ram[0xfe8e];
  uint8_t& joystick = ram[0xfeba];
  uint8_t& mode = ram[0xfee7];
  uint8_t& upper = ram[0xfee8];
  uint8_t& lower = ram[0xfee9];
  ram[0xfebb] = 4;    // turn rate
  ram[0xfee1] = 0x80; // crosshair
  ram[0xfee2] = 0x30;
  ram[0xfeea] = 1; // last buttons
  ram[0xfeeb] = 5;
  std::optional<RiftAim> head;
  // One run of the interrupt, returns the mode in which fire was pressed or -1
  auto const tick = [&] {
    joystick = static_cast<uint8_t>(~sys->joy_joy1_mask);
    controls.on_instruction(0x22e9, *sys, head);
    controls.on_instruction(0x22ec, *sys, head);
    if (mode == 0) {
      controls.on_instruction(0x3f7b, *sys, head);
    }
    controls.on_instruction(0x22ef, *sys, head);
    int const pressed = fire_latch == 0xff && !(joystick & C64_JOYSTICK_BTN) ? mode : -1;
    controls.on_instruction(0x22f2, *sys, head);
    return pressed;
  };
  auto const steer = [&] {
    ram[0xfe94] = 40; // the game has calculated the speed
    controls.on_instruction(0x1be2, *sys, head);
  };

  // The first menu of the ship, before the game sets the flag for it
  mode = 0x80;
  controls.on_instruction(0x22e9, *sys);
  CHECK(mode == 0x80);
  CHECK(controls.set_pad(pad, ram) != 0);
  controls.on_instruction(0x0890, *sys);

  // Untouched as long as no gamepad is used
  RiftControls unused;
  unused.on_instruction(0x0890, *sys);
  CHECK(unused.set_pad({}, ram) == 0);
  mode = 0x80;
  unused.on_instruction(0x22e9, *sys);
  CHECK(mode == 0x80);

  // Drive, turn and aim at once
  pad = {};
  pad.move_x = -1;
  pad.move_y = 0.35f;
  pad.aim_x = 1;
  CHECK(controls.set_pad(pad, ram) == 0);
  CHECK(tick() == -1);
  steer();
  CHECK(mode == 0);
  CHECK(ram[0xfe92] == 0xfc && ram[0xfe8d] == 1 && ram[0xfe94] == 19);
  CHECK(ram[0xfee1] == 0x84 && ram[0xfee2] == 0x30);
  for (int i = 0; i < 100; ++i) {
    tick();
  }
  CHECK(ram[0xfee1] == 0xd0);
  controls.set_pad({}, ram);
  tick();
  steer();
  CHECK(ram[0xfe92] == 0 && ram[0xfe8d] == 0 && ram[0xfe94] == 0);
  CHECK(ram[0xfee1] == 0xd0);

  // Buttons: one step for each press, one action for each press
  pad = {};
  pad.right = true;
  controls.set_pad(pad, ram);
  tick();
  tick();
  CHECK(upper == 1);
  pad = {};
  pad.action = true;
  controls.set_pad(pad, ram);
  CHECK(tick() == 0x80);
  CHECK(mode == 0);
  fire_latch = 0;
  CHECK(tick() == -1);
  controls.set_pad({}, ram);
  tick();

  // While saucers attack only the lower row can be used
  ram[0xff21] = 0x80;
  controls.set_pad(pad, ram);
  CHECK(tick() == -1);
  pad.action = false;
  pad.down = true;
  controls.set_pad(pad, ram);
  tick();
  pad.down = false;
  pad.right = true;
  controls.set_pad(pad, ram);
  tick();
  CHECK(lower == 1 && upper == 1);
  pad.right = false;
  pad.action = true;
  controls.set_pad(pad, ram);
  CHECK(tick() == 1);

  // The ship needs the cursor on its buttons
  ram[0xffcb] = 1;
  mode = 0x80;
  tick();
  CHECK(mode == 0x80);
  ram[0xffcb] = 0;

  // The joystick takes over
  controls.set_pad({}, ram);
  controls.release();
  controls.set_pad({}, ram);
  tick();
  mode = 0x80;
  tick();
  CHECK(mode == 0x80);

  // Looking at the edge without a gamepad moves only the crosshair.
  head = RiftAim{0xd0, 0x5b};
  mode = 0;
  ram[0xfee3] = ram[0xfee4] = 10;
  tick();
  steer();
  CHECK(ram[0xfee1] == 0xd0 && ram[0xfee2] == 0x5b);
  CHECK(ram[0xfee3] == 0 && ram[0xfee4] == 0);
  CHECK(ram[0xfe92] == 0 && ram[0xfe8d] == 0);
  sys->joy_joy1_mask = C64_JOYSTICK_UP | C64_JOYSTICK_LEFT;
  steer();
  CHECK(ram[0xfe92] == 0xfc && ram[0xfe94] == 40);

  // The left stick still drives. Fire sees the head position even when
  // the right stick is held. Switching back resumes relative movement.
  head = RiftAim{0x60, 0x20};
  pad = {};
  pad.aim_x = 1;
  pad.move_x = 1;
  pad.fire = true;
  fire_latch = 0xff;
  sys->joy_joy1_mask = controls.set_pad(pad, ram);
  CHECK(tick() == 0);
  CHECK(ram[0xfee1] == 0x60 && ram[0xfee2] == 0x20);
  steer();
  CHECK(ram[0xfe92] == 4);
  head.reset();
  tick();
  CHECK(ram[0xfee1] == 0x64 && ram[0xfee2] == 0x20);

  // Backwards only if it is allowed, and not when the stick is almost level
  auto const drive = [&](bool reverse) {
    ram[0xfe94] = 40;
    controls.on_instruction(0x1be2, *sys, head, reverse);
    return ram[0xfe8d];
  };
  pad = {};
  pad.move_y = -1;
  controls.set_pad(pad, ram);
  CHECK(drive(false) == 0 && ram[0xfe94] == 0);
  CHECK(drive(true) == 0xff && ram[0xfe94] == 40);

  // The slope and hulks count in the direction of the movement
  sys->cpu.X = 0x7c;
  controls.on_instruction(0x1b6a, *sys, head, false);
  CHECK(sys->cpu.X == 0x7c);
  controls.on_instruction(0x1b6a, *sys, head, true);
  CHECK(sys->cpu.X == 0x84);
  ram[0xf90a] = 1;    // hulk
  ram[0xf933] = 0x20; // distance
  ram[0xfef3] = 0x10; // heading
  auto const blocked = [&](uint8_t bearing, uint8_t carry) {
    ram[0xf93b] = bearing;
    sys->cpu.P = carry;
    controls.on_instruction(0x1b92, *sys, head, true);
    return (sys->cpu.P & 1) != 0;
  };
  CHECK(!blocked(0x10, 1) && blocked(0x90, 0));
  ram[0xf937] = 1;
  CHECK(!blocked(0x90, 0));

  // On a mountain that goes up behind the rover it is moved ahead
  ram[0xfea8] = 0x60; // height
  ram[0xfecf] = 0x10;
  ram[0xfb77] = 0x1f;
  ram[0xfea3] = 0x02; // camera at 0x4802, 0x4900, behind it 0x47fe, 0x48fc
  ram[0xfea4] = 0x48;
  ram[0xfea5] = 0x00;
  ram[0xfea6] = 0x49;
  ram[0xfec7] = 0xfe;
  ram[0xfec8] = 0x47;
  ram[0xfec9] = 0xfc;
  ram[0xfeca] = 0x48;
  controls.on_instruction(0x1b6a, *sys, head, true);
  CHECK(ram[0xfe9a] == 0x06 && ram[0xfe9b] == 0x48);
  CHECK(ram[0xfe9c] == 0x04 && ram[0xfe9d] == 0x49);

  pad.move_x = 1;
  pad.move_y = -0.2f;
  controls.set_pad(pad, ram);
  CHECK(drive(true) == 0);

  // Joystick: only while down is held and the crosshair is at the bottom
  controls.set_pad({}, ram);
  controls.release();
  tick();
  controls.set_pad({}, ram);
  sys->joy_joy1_mask = C64_JOYSTICK_DOWN;
  ram[0xfe8d] = 0;
  ram[0xfee2] = 0x10;
  CHECK(drive(true) == 0);
  ram[0xfee2] = 0x05;
  CHECK(drive(false) == 0 && drive(true) == 0xff);
  sys->joy_joy1_mask = 0;
  CHECK(drive(true) == 0);
  ram[0xfe8d] = 1; // forwards continues
  CHECK(drive(true) == 1);
  head = RiftAim{0x80, 0x30};
  ram[0xfee2] = 0x30;
  sys->joy_joy1_mask = C64_JOYSTICK_DOWN;
  CHECK(drive(false) == 0 && drive(true) == 0xff);

  ram[0xfee1] = 0x64;
  ram[0xfee2] = 0x20;
  ram[0xffca] = 1;
  head = RiftAim{0x80, 0x30};
  tick();
  CHECK(ram[0xfee1] == 0x64 && ram[0xfee2] == 0x20);
  return EXIT_SUCCESS;
}
