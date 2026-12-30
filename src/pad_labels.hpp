// SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

// What is printed on the buttons of a gamepad. SDL knows it for the four face
// buttons, the names of the others depend on the type. SDL has no pictures of
// them, Overlay draws its own.

#pragma once

#include <string>

#include <SDL3/SDL_gamepad.h>

struct PadLabels
{
  SDL_GamepadButtonLabel south = SDL_GAMEPAD_BUTTON_LABEL_A;
  SDL_GamepadButtonLabel west = SDL_GAMEPAD_BUTTON_LABEL_X;
  SDL_GamepadButtonLabel north = SDL_GAMEPAD_BUTTON_LABEL_Y;
  bool colored = true; // the face buttons
  std::string left_shoulder = "LB";
  std::string right_shoulder = "RB";
  std::string trigger = "RT";
  std::string start = "Start";
  std::string back = "Back";
};

/** For all gamepads of a type, unknown ones are like those of the Xbox 360 */
PadLabels pad_labels(SDL_GamepadType type);

/** For a connected gamepad, may be null */
PadLabels pad_labels(SDL_Gamepad* pad);
