// SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

// The games that are supported, all use the same fractal landscapes

#pragma once

#include <cstdint>

enum class Game : uint32_t {
  KORONIS_RIFT = 0, // the numbers are in saved states
  FRACTALUS = 1,    // Rescue on Fractalus!
  EIDOLON = 2,
};
constexpr uint32_t GAME_COUNT = 3;

struct GameInfo
{
  char const* title;
  char const* directory; // of its saves
  char const* program; // to start, PETSCII
  bool port2;          // for the joystick
};

constexpr GameInfo info(Game game)
{
  switch (game) {
  case Game::FRACTALUS: return {"Rescue on Fractalus!", "fractalus", "RESCUE ON FRACT.", true};
  case Game::EIDOLON: return {"The Eidolon", "eidolon", "THE EIDOLON", false};
  case Game::KORONIS_RIFT: break;
  }
  return {"Koronis Rift", "koronis-rift", "KORONIS RIFT+", false};
}
