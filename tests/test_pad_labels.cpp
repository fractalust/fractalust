// SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#include <cstdio>
#include <cstdlib>

#include "pad_labels.hpp"

#define CHECK(expr)                                                      \
  do {                                                                   \
    if (!(expr)) {                                                       \
      fprintf(stderr, "%s:%d: failed: %s\n", __FILE__, __LINE__, #expr); \
      return EXIT_FAILURE;                                               \
    }                                                                    \
  } while (false)

int main()
{
  PadLabels const none = pad_labels(nullptr);
  CHECK(none.south == SDL_GAMEPAD_BUTTON_LABEL_A && none.start == "Start");
  PadLabels const unknown = pad_labels(SDL_GAMEPAD_TYPE_UNKNOWN);
  CHECK(unknown.south == SDL_GAMEPAD_BUTTON_LABEL_A && unknown.right_shoulder == "RB");

  PadLabels const ps5 = pad_labels(SDL_GAMEPAD_TYPE_PS5);
  CHECK(ps5.south == SDL_GAMEPAD_BUTTON_LABEL_CROSS);
  CHECK(ps5.west == SDL_GAMEPAD_BUTTON_LABEL_SQUARE);
  CHECK(ps5.north == SDL_GAMEPAD_BUTTON_LABEL_TRIANGLE);
  CHECK(ps5.left_shoulder == "L1" && ps5.right_shoulder == "R1");
  CHECK(ps5.trigger == "R2" && ps5.start == "Options" && ps5.back == "Create");

  // The same places, but other letters
  PadLabels const nintendo = pad_labels(SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_PRO);
  CHECK(nintendo.south == SDL_GAMEPAD_BUTTON_LABEL_B);
  CHECK(nintendo.west == SDL_GAMEPAD_BUTTON_LABEL_Y);
  CHECK(nintendo.north == SDL_GAMEPAD_BUTTON_LABEL_X);
  CHECK(nintendo.trigger == "ZR" && !nintendo.colored);
  return EXIT_SUCCESS;
}
