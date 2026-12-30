// SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "fractalus_controls.hpp"

#include <cmath>

int FractalusControls::pulse(float value) const
{
  // Spread 2-frame pairs across the period to match the 25 Hz flight interrupt
  // without pulsing in long chunks or aliasing against alternating frames.
  static constexpr int ORDER[PERIOD] = {0, 1, 4, 5, 2, 3, 6, 7};
  int const pressed = static_cast<int>(std::lround(std::abs(value) * PERIOD));
  return ORDER[m_count % PERIOD] >= pressed ? 0 : value > 0 ? 1 : -1;
}

PadInput FractalusControls::update(PadState const& pad, bool in_flight)
{
  constexpr float THRUST = 0.5f;
  PadInput input;
  ++m_count;
  int const x = pulse(pad.move_x);
  int const y = pulse(pad.move_y);
  input.joystick = static_cast<uint8_t>(
    (x < 0 ? C64_JOYSTICK_LEFT : 0) | (x > 0 ? C64_JOYSTICK_RIGHT : 0) |
    (y < 0 ? C64_JOYSTICK_DOWN : 0) | (y > 0 ? C64_JOYSTICK_UP : 0) |
    (pad.fire ? C64_JOYSTICK_BTN : 0));
  auto const key = [&](bool down, int code) {
    if (down) {
      input.keys.push_back(code);
    }
  };
  if (in_flight) {
    key(pad.aim_y > THRUST, '.');
    key(pad.aim_y < -THRUST, ',');
    key(pad.up, 'B');    // boosters
    key(pad.down, 'L');  // land
    key(pad.left, 'S');  // systems
    key(pad.right, 'A'); // airlock
  } else {
    key(pad.up, C64_KEY_F3); // level
    key(pad.down, C64_KEY_F5);
  }
  return input;
}
