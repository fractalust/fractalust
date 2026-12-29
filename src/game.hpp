// SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com>

// The games that are supported, both use the same fractal landscapes

#pragma once

#include <cstdint>

enum class Game : uint32_t {
  KORONIS_RIFT = 0, // the numbers are in saved states
  FRACTALUS = 1,    // Rescue on Fractalus!
};

struct GameInfo
{
  char const* title;
  char const* program; // to start, PETSCII
  bool port2;          // for the joystick
};

constexpr GameInfo info(Game game)
{
  return game == Game::FRACTALUS ? GameInfo{"Rescue on Fractalus!", "RESCUE ON FRACT.", true}
                                 : GameInfo{"Koronis Rift", "KORONIS RIFT+", false};
}
