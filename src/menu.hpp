// SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

// The menu of the pause, without drawing and input devices

#pragma once

#include <array>
#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "minimap.hpp"
#include "picture_size.hpp"
#include "savestates.hpp"
#include "scenery.hpp"
#include "view_distance.hpp"

inline constexpr std::array<char const*, 3> JAGGED_LABELS = {"Original", "More", "Most"};

enum class HeadsetMode { OFF, ON, AUTO };
inline constexpr std::array<char const*, 3> HEADSET_MODE_LABELS = {"Off", "On", "Auto"};

struct Settings
{
  bool original = false;          // the graphics of the game, not saved
  bool fullscreen = false;
  PictureSize picture_size = PictureSize::ORIGINAL;
  Minimap minimap = Minimap::TERRAIN; // while its button is held
  Planet planet = Planet::ORIGINAL; // colors of the rifts
  TimeOfDay time_of_day = TimeOfDay::DAY;
  ViewDistance view_distance = ViewDistance::FAR;
  bool solid_objects = false;     // models instead of pictures
  bool c64_style = false;         // flat colors and large pixels
  bool smooth_colors = false;     // landscape without light and steps
  bool smooth_shading = false;    // of the caves, without edges of triangles
  bool grid_lines = true;         // outlines of the cells
  bool ground_light = false;      // subtle light on the landscape
  bool haze = false;              // larger range of colors from near to far
  int jagged = 0;                 // additional bumps, index of JAGGED_LABELS
  bool headlight = false;         // the rover lights the ground
  bool ground_fog = false;        // drifts with the wind
  bool ground_texture = false;    // patches on the ground, layers on slopes
  bool small_rocks = false;       // on the ground near the rover
  bool shadows = false;           // of saucers and hulks on the ground
  bool reverse = false;           // the rover can drive backwards
  bool music = false;             // in a rift, not from the game
  bool atmosphere = false;        // wind and distant noises in a rift
  bool black_surroundings = false; // headset: see the rift only through the window
  bool head_aim = false;          // headset: aim where the head points
};

class Menu
{
public:
  enum class Input { UP, DOWN, LEFT, RIGHT, CONFIRM, BACK };
  enum class Page { MAIN, SAVE, OVERWRITE, LOAD, CONTROLS, DISPLAY, GRAPHICS, SOUND, HEADSET,
                    SYMBOLS, QUIT };

  /** Settings for a headset are only shown with vr_available */
  Menu(SaveStates states, Machine& machine, Settings& settings, bool vr_available = false,
       HeadsetMode headset = HeadsetMode::OFF);

  void open();
  void close() { m_open = false; }
  bool is_open() const { return m_open; }
  void input(Input input);

  /** Show settings that were changed by something else */
  void refresh();

  /** The machine is a different one since the last call */
  bool take_loaded();

  /** A headset mode chosen in the menu since the last call */
  std::optional<HeadsetMode> take_headset_request();

  /** Apply the active headset mode and optional status message */
  void set_headset_mode(HeadsetMode mode, std::string message = {});

  /** The user wants to leave the program */
  bool quit_requested() const { return m_quit; }

  Page page() const { return m_page; }
  Settings const& settings() const { return m_settings; }
  bool has_headset() const { return m_headset != HeadsetMode::OFF; }
  HeadsetMode headset_mode() const { return m_headset; }
  std::string title() const;
  std::vector<std::string> const& items() const { return m_items; }
  int selected() const { return m_selected; }
  std::string const& message() const { return m_message; }

private:
  void show(Page page, int selected = 0);
  void confirm();
  void back();
  /** Change the selected setting. The step is 1 or -1 and only matters for those
      with more than two values. */
  void change(int step);

  /** An item of a page: opens another page or is a setting */
  struct Item
  {
    std::string label;
    std::function<void(int step)> change; // empty if it is not a setting
    std::optional<Page> page;
  };
  std::vector<Item> make_items(Page page);

  SaveStates m_states;
  Machine& m_machine;
  Settings& m_settings;
  bool m_vr_available;
  HeadsetMode m_headset;
  std::optional<HeadsetMode> m_headset_request;
  bool m_open = false;
  bool m_loaded = false;
  bool m_quit = false;
  Page m_page = Page::MAIN;
  int m_selected = 0;
  std::vector<std::string> m_items;
  std::vector<Item> m_actions; // of the items, empty for pages with savegames
  std::vector<SaveStates::Entry> m_entries; // of the pages SAVE and LOAD
  SaveStates::Entry m_overwrite;
  std::string m_message;
};
