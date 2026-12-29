// SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com>

// Gamepad for Rescue on Fractalus!. The game has a digital joystick to fly and keys for
// everything else.

#pragma once

#include <cstdint>
#include <vector>

#include "rift_controls.hpp"

class FractalusControls
{
public:
  struct Input
  {
    uint8_t joystick = 0;
    std::vector<int> keys; // held down, of the C64
  };

  /** To be called for each picture. In flight the D-pad is for the systems of the ship,
      before that it selects the level. */
  Input update(PadState const& pad, bool in_flight);

private:
  static constexpr int PERIOD = 8; // pictures

  /** Direction to press now. That is only a part of the time for a stick that is not at
      its end, so the ship turns slower. */
  int pulse(float value) const;

  unsigned m_count = 0;
};
