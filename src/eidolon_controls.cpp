// SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "eidolon_controls.hpp"

#include "eidolon.hpp"

PadInput EidolonControls::update(PadState const& pad, uint8_t const* ram) const
{
  constexpr float THRESHOLD = 0.4f;
  PadInput input;
  float const turn = pad.move_x + pad.aim_x; // one of the sticks
  input.joystick = static_cast<uint8_t>((turn < -THRESHOLD ? C64_JOYSTICK_LEFT : 0) |
                                        (turn > THRESHOLD ? C64_JOYSTICK_RIGHT : 0) |
                                        (pad.move_y < -THRESHOLD ? C64_JOYSTICK_DOWN : 0) |
                                        (pad.move_y > THRESHOLD ? C64_JOYSTICK_UP : 0) |
                                        (pad.fire ? C64_JOYSTICK_BTN : 0));
  auto const key = [&](bool down, int code) {
    if (down) {
      input.keys.push_back(code);
    }
  };
  if (eidolon::is_code(ram) && eidolon::is_play(ram)) {
    key(pad.action, C64_KEY_SPACE); // capture
    key(pad.left, '1');             // red
    key(pad.up, '2');               // gold
    key(pad.right, '3');            // green
    key(pad.down, '4');             // blue
  } else {
    key(pad.fire, C64_KEY_F1);
  }
  return input;
}
