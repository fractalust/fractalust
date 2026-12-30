// SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

// Gamepad for The Eidolon. The game has a digital joystick to drive and shoot, and keys
// for the color of the fireballs and to capture things.

#pragma once

#include "rift_controls.hpp"

class EidolonControls
{
public:
  /** In a cave the D-pad selects the color, otherwise the fire button also starts it */
  PadInput update(PadState const& pad, uint8_t const* ram) const;
};
