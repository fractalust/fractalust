// SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com>

#include "pad_labels.hpp"

namespace {

void set_label(SDL_GamepadButtonLabel& label, SDL_GamepadButtonLabel value)
{
  if (value != SDL_GAMEPAD_BUTTON_LABEL_UNKNOWN) {
    label = value;
  }
}

} // namespace

PadLabels pad_labels(SDL_GamepadType type)
{
  PadLabels labels;
  set_label(labels.south, SDL_GetGamepadButtonLabelForType(type, SDL_GAMEPAD_BUTTON_SOUTH));
  set_label(labels.west, SDL_GetGamepadButtonLabelForType(type, SDL_GAMEPAD_BUTTON_WEST));
  set_label(labels.north, SDL_GetGamepadButtonLabelForType(type, SDL_GAMEPAD_BUTTON_NORTH));

  auto const names = [&](char const* shoulder, char const* trigger, char const* start,
                         char const* back) {
    labels.shoulder = shoulder;
    labels.trigger = trigger;
    labels.start = start;
    labels.back = back;
  };
  switch (type) {
  case SDL_GAMEPAD_TYPE_XBOXONE: names("RB", "RT", "Menu", "View"); break;
  case SDL_GAMEPAD_TYPE_PS3: names("R1", "R2", "Start", "Select"); break;
  case SDL_GAMEPAD_TYPE_PS4: names("R1", "R2", "Options", "Share"); break;
  case SDL_GAMEPAD_TYPE_PS5: names("R1", "R2", "Options", "Create"); break;
  case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_PRO:
  case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_PAIR:
    names("R", "ZR", "+", "-");
    labels.colored = false;
    break;
  default: break;
  }
  return labels;
}

PadLabels pad_labels(SDL_Gamepad* pad)
{
  if (!pad) {
    return {};
  }
  PadLabels labels = pad_labels(SDL_GetGamepadType(pad));
  // The mapping of a single gamepad can differ from its type
  set_label(labels.south, SDL_GetGamepadButtonLabel(pad, SDL_GAMEPAD_BUTTON_SOUTH));
  set_label(labels.west, SDL_GetGamepadButtonLabel(pad, SDL_GAMEPAD_BUTTON_WEST));
  set_label(labels.north, SDL_GetGamepadButtonLabel(pad, SDL_GAMEPAD_BUTTON_NORTH));
  return labels;
}
