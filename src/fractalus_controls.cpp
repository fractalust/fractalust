// SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com>

#include "fractalus_controls.hpp"

#include <cmath>

int FractalusControls::pulse(float value) const
{
  // 0 to all of the period
  int const pressed = static_cast<int>(std::lround(std::abs(value) * PERIOD));
  return static_cast<int>(m_count % PERIOD) >= pressed ? 0 : value > 0 ? 1 : -1;
}

FractalusControls::Input FractalusControls::update(PadState const& pad, bool in_flight)
{
  constexpr float THRUST = 0.5f;
  Input input;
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
