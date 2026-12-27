// SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com>

// The menu of the pause, without drawing and input devices

#pragma once

#include <array>
#include <string>
#include <vector>

#include "savestates.hpp"
#include "view_distance.hpp"

inline constexpr std::array<char const*, 3> JAGGED_LABELS = {"Original", "More", "Most"};

struct Settings
{
  ViewDistance view_distance = ViewDistance::FAR;
  bool solid_objects = false;     // models instead of pictures
  bool c64_style = false;         // flat colors and large pixels
  bool smooth_colors = false;     // landscape without light and steps
  bool grid_lines = true;         // outlines of the cells
  bool ground_light = false;      // subtle light on the landscape
  bool haze = false;              // larger range of colors from near to far
  int jagged = 0;                 // additional bumps, index of JAGGED_LABELS
  bool headlight = false;         // the rover lights the ground
  bool ground_fog = false;        // drifts with the wind
  bool music = false;             // in a rift, not from the game
  bool atmosphere = false;        // wind and distant noises in a rift
  bool black_surroundings = false; // headset: see the rift only through the window
  bool head_aim = false;          // headset: aim where the head points
};

class Menu
{
public:
  enum class Input { UP, DOWN, LEFT, RIGHT, CONFIRM, BACK };
  enum class Page { MAIN, SAVE, OVERWRITE, LOAD, SYMBOLS };

  /** Settings for a headset are only shown with vr */
  Menu(SaveStates states, Machine& machine, Settings& settings, bool vr = false);

  void open();
  void close() { m_open = false; }
  bool is_open() const { return m_open; }
  void input(Input input);

  /** The machine is a different one since the last call */
  bool take_loaded();

  Page page() const { return m_page; }
  std::string title() const;
  std::vector<std::string> const& items() const { return m_items; }
  int selected() const { return m_selected; }
  std::string const& message() const { return m_message; }

private:
  void show(Page page, int selected = 0);
  void confirm();
  void back();
  void change(int step);

  SaveStates m_states;
  Machine& m_machine;
  Settings& m_settings;
  bool m_vr;
  bool m_open = false;
  bool m_loaded = false;
  Page m_page = Page::MAIN;
  int m_selected = 0;
  std::vector<std::string> m_items;
  std::vector<SaveStates::Entry> m_entries; // of the pages SAVE and LOAD
  SaveStates::Entry m_overwrite;
  std::string m_message;
};
