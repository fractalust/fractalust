// SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "menu.hpp"

#include <algorithm>
#include <exception>
#include <utility>

namespace {

/** Next or previous value of an enum or index with the given number of values */
template<typename T>
void step_value(T& value, size_t count, int step)
{
  int const size = static_cast<int>(count);
  value = static_cast<T>((static_cast<int>(value) + step + size) % size);
}

} // namespace

Menu::Menu(SaveStates states, Machine& machine, Settings& settings, bool vr_available,
           HeadsetMode headset)
  : m_states(std::move(states)), m_machine(machine), m_settings(settings),
    m_vr_available(vr_available), m_headset(headset)
{}

void Menu::open()
{
  m_open = true;
  m_message.clear();
  show(Page::MAIN);
}

bool Menu::take_loaded()
{
  return std::exchange(m_loaded, false);
}

std::optional<HeadsetMode> Menu::take_headset_request()
{
  return std::exchange(m_headset_request, std::nullopt);
}

void Menu::set_headset_mode(HeadsetMode mode, std::string message)
{
  m_headset = mode;
  if (m_open && !m_actions.empty()) {
    show(m_page, m_selected);
    if (m_selected >= static_cast<int>(m_items.size())) {
      m_selected = std::max(0, static_cast<int>(m_items.size()) - 1);
    }
  }
  if (!message.empty()) {
    m_message = std::move(message);
  }
}

void Menu::refresh()
{
  if (m_open && !m_actions.empty()) {
    show(m_page, m_selected);
  }
}

std::string Menu::title() const
{
  switch (m_page) {
  case Page::MAIN: return "PAUSE";
  case Page::SAVE: return "SAVE";
  case Page::OVERWRITE: return m_overwrite.label;
  case Page::LOAD: return "LOAD";
  case Page::CONTROLS: return "CONTROLS";
  case Page::DISPLAY: return "DISPLAY";
  case Page::GRAPHICS: return "GRAPHICS";
  case Page::SOUND: return "SOUND";
  case Page::HEADSET: return "HEADSET";
  case Page::SYMBOLS:
    return m_machine.game() == Game::KORONIS_RIFT ? "SYMBOLS" : "INSTRUMENTS";
  case Page::QUIT: return "QUIT THE GAME?";
  }
  return {};
}

std::vector<Menu::Item> Menu::make_items(Page page)
{
  auto const link = [](char const* label, Page target) { return Item{label, {}, target}; };
  auto const choice = [](char const* name, bool& value, char const* off, char const* on) {
    return Item{std::string(name) + ": " + (value ? on : off),
                [&value](int) { value = !value; }, {}};
  };
  auto const toggle = [&](char const* name, bool& value) {
    return choice(name, value, "Off", "On");
  };
  auto const list = [](char const* name, auto& value, size_t count, std::string_view label) {
    return Item{std::string(name) + ": " + std::string(label),
                [&value, count](int step) { step_value(value, count, step); }, {}};
  };

  Settings& s = m_settings;
  bool const koronis = m_machine.game() == Game::KORONIS_RIFT;
  bool const eidolon = m_machine.game() == Game::EIDOLON;
  switch (page) {
  case Page::MAIN: {
    std::vector<Item> items = {{"Resume", {}, {}},
                               link("Save...", Page::SAVE),
                               link("Load...", Page::LOAD)};
    if (koronis) {
      items.push_back(link("Controls...", Page::CONTROLS));
    }
    items.push_back(link("Display...", Page::DISPLAY));
    items.push_back(link("Graphics...", Page::GRAPHICS));
    items.push_back(link("Sound...", Page::SOUND));
    if (m_vr_available) {
      items.push_back(link("Headset...", Page::HEADSET));
    }
    items.push_back(link(koronis ? "Symbols..." : "Instruments...", Page::SYMBOLS));
    items.push_back(link("Quit...", Page::QUIT));
    return items;
  }
  case Page::CONTROLS:
    return {toggle("Reverse gear", s.reverse)};
  case Page::DISPLAY:
    if (eidolon) { // there are no planets below the ground
      return {toggle("Fullscreen", s.fullscreen),
              list("Picture", s.picture_size, PICTURE_SIZES.size(),
                   s.picture_size == PictureSize::COCKPIT ? "Floating panel"
                                                          : info(s.picture_size).label),
              list("Map", s.minimap, MINIMAPS.size(), info(s.minimap).label),
              choice("3D view", s.original, "New", "Original")};
    }
    return {toggle("Fullscreen", s.fullscreen),
            list("Picture", s.picture_size, PICTURE_SIZES.size(), info(s.picture_size).label),
            list("Minimap", s.minimap, MINIMAPS.size(), info(s.minimap).label),
            list("Planet", s.planet, PLANETS.size(), info(s.planet).label),
            list("Time of day", s.time_of_day, TIMES_OF_DAY.size(), info(s.time_of_day).label),
            choice("3D view", s.original, "New", "Original")};
  case Page::GRAPHICS:
    if (eidolon) {
      return {list("View distance", s.view_distance, VIEW_DISTANCES.size(),
                   info(s.view_distance).label),
              choice("Style", s.c64_style, "Detailed", "C64"),
              list("Jagged rock", s.jagged, JAGGED_LABELS.size(),
                   JAGGED_LABELS[static_cast<size_t>(s.jagged)]),
              toggle("Grid lines", s.grid_lines),
              toggle("Smooth colors", s.smooth_colors),
              choice("Shading", s.smooth_shading, "Flat", "Smooth"),
              toggle("Headlight", s.headlight),
              toggle("Mist", s.ground_fog),
              toggle("Rock texture", s.ground_texture)};
    }
    return {list("View distance", s.view_distance, VIEW_DISTANCES.size(),
                 info(s.view_distance).label),
            choice("Style", s.c64_style, "Detailed", "C64"),
            choice("Objects", s.solid_objects, "Pictures", "3D"),
            list("Jagged lines", s.jagged, JAGGED_LABELS.size(),
                 JAGGED_LABELS[static_cast<size_t>(s.jagged)]),
            toggle("Grid lines", s.grid_lines),
            toggle("Smooth colors", s.smooth_colors),
            toggle("Ground light", s.ground_light),
            toggle("Headlight", s.headlight),
            toggle("Haze", s.haze),
            toggle("Ground fog", s.ground_fog),
            toggle("Ground texture", s.ground_texture),
            toggle("Small rocks", s.small_rocks),
            toggle("Shadows", s.shadows)};
  case Page::SOUND:
    return {toggle("Music", s.music), toggle("Atmosphere", s.atmosphere)};
  case Page::HEADSET: {
    std::vector<Item> items = {
      {std::string("VR headset: ") + HEADSET_MODE_LABELS[static_cast<size_t>(m_headset)],
       [this](int step) {
         HeadsetMode next = m_headset;
         step_value(next, HEADSET_MODE_LABELS.size(), step);
         m_headset_request = next;
       },
       {}}};
    if (has_headset() && !eidolon) {
      if (!koronis) { // aims with the ship
        items.push_back(choice("Around cockpit", s.black_surroundings, "Planet", "Black"));
      } else {
        items.push_back(choice("Around cockpit", s.black_surroundings, "Rift", "Black"));
        items.push_back(choice("Aim", s.head_aim, "Joystick", "Head"));
      }
    }
    return items;
  }
  case Page::SAVE:
  case Page::OVERWRITE:
  case Page::LOAD:
  case Page::SYMBOLS:
  case Page::QUIT:
    break;
  }
  return {};
}

void Menu::show(Page page, int selected)
{
  m_page = page;
  m_selected = selected;
  m_items.clear();
  m_actions = make_items(page);
  for (Item const& item : m_actions) {
    m_items.push_back(item.label);
  }
  switch (page) {
  case Page::SAVE:
  case Page::LOAD:
    m_entries = m_states.list();
    if (page == Page::SAVE) {
      m_items.push_back("New savegame");
    }
    for (auto const& entry : m_entries) {
      m_items.push_back(entry.label);
    }
    if (m_items.empty()) {
      m_message = "There are no savegames";
    }
    break;
  case Page::OVERWRITE:
    m_items = {"Keep", "Overwrite"};
    break;
  case Page::QUIT:
    m_items = {"No", "Yes"};
    break;
  default:
    break;
  }
}

void Menu::input(Input input)
{
  if (!m_open) {
    return;
  }
  m_message.clear();
  int const count = static_cast<int>(m_items.size());
  switch (input) {
  case Input::UP:
  case Input::DOWN:
    if (count > 0) {
      m_selected = (m_selected + (input == Input::DOWN ? 1 : count - 1)) % count;
    }
    break;
  case Input::LEFT:
  case Input::RIGHT:
    change(input == Input::RIGHT ? 1 : -1);
    break;
  case Input::CONFIRM:
    confirm();
    break;
  case Input::BACK:
    back();
    break;
  }
}

void Menu::change(int step)
{
  auto const index = static_cast<size_t>(m_selected);
  if (index < m_actions.size() && m_actions[index].change) {
    m_actions[index].change(step);
    show(m_page, m_selected);
  }
}

void Menu::back()
{
  if (m_page == Page::MAIN) {
    close();
  } else if (m_page == Page::OVERWRITE) {
    show(Page::SAVE);
  } else {
    // Select the item that leads here
    auto const items = make_items(Page::MAIN);
    auto const it = std::find_if(items.begin(), items.end(),
                                 [this](Item const& item) { return item.page == m_page; });
    show(Page::MAIN, static_cast<int>(it - items.begin()));
  }
}

void Menu::confirm()
{
  auto const index = static_cast<size_t>(m_selected);
  try {
    switch (m_page) {
    case Page::MAIN:
      if (auto const page = m_actions.at(index).page) {
        show(*page);
      } else {
        close();
      }
      break;

    case Page::CONTROLS:
    case Page::DISPLAY:
    case Page::GRAPHICS:
    case Page::SOUND:
    case Page::HEADSET:
      change(1);
      break;

    case Page::SAVE:
      if (index == 0) {
        m_states.create(m_machine);
        show(Page::MAIN);
        m_message = "Saved";
      } else {
        m_overwrite = m_entries.at(index - 1);
        show(Page::OVERWRITE);
      }
      break;

    case Page::OVERWRITE:
      if (index == 0) {
        back();
      } else {
        m_states.overwrite(m_overwrite.path, m_machine);
        show(Page::MAIN);
        m_message = "Saved";
      }
      break;

    case Page::LOAD:
      if (index < m_entries.size()) {
        m_states.load(m_entries[index].path, m_machine);
        m_loaded = true;
        close();
      }
      break;

    case Page::SYMBOLS:
      back();
      break;

    case Page::QUIT:
      if (index == 0) {
        back();
      } else {
        m_quit = true;
        close();
      }
      break;
    }
  } catch (std::exception const& err) {
    m_message = err.what();
  }
}
