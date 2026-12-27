// SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com>

#include "menu.hpp"

#include <exception>
#include <utility>

namespace {

enum MainItem { RESUME, SAVE, LOAD, DISTANCE, OBJECTS, STYLE, COLORS, GRID, LIGHT,
                HAZE, HEADLIGHT, JAGGED, FOG, MUSIC, ATMOSPHERE,
                SYMBOLS, SURROUNDINGS, AIM };

} // namespace

Menu::Menu(SaveStates states, Machine& machine, Settings& settings, bool vr)
  : m_states(std::move(states)), m_machine(machine), m_settings(settings), m_vr(vr)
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

std::string Menu::title() const
{
  switch (m_page) {
  case Page::MAIN: return "PAUSE";
  case Page::SAVE: return "SAVE";
  case Page::OVERWRITE: return m_overwrite.label;
  case Page::LOAD: return "LOAD";
  case Page::SYMBOLS: return "SYMBOLS";
  }
  return {};
}

void Menu::show(Page page, int selected)
{
  m_page = page;
  m_selected = selected;
  m_items.clear();
  switch (page) {
  case Page::MAIN:
    m_items = {"Resume", "Save...", "Load...",
               std::string("View distance: ") +
                 std::string(info(m_settings.view_distance).label),
               std::string("Objects: ") + (m_settings.solid_objects ? "3D" : "Pictures"),
               std::string("Style: ") + (m_settings.c64_style ? "C64" : "Detailed"),
               std::string("Smooth colors: ") + (m_settings.smooth_colors ? "On" : "Off"),
               std::string("Grid lines: ") + (m_settings.grid_lines ? "On" : "Off"),
               std::string("Ground light: ") + (m_settings.ground_light ? "On" : "Off"),
               std::string("Haze: ") + (m_settings.haze ? "On" : "Off"),
               std::string("Headlight: ") + (m_settings.headlight ? "On" : "Off"),
               std::string("Jagged lines: ") +
                 JAGGED_LABELS[static_cast<size_t>(m_settings.jagged)],
               std::string("Ground fog: ") + (m_settings.ground_fog ? "On" : "Off"),
               std::string("Music: ") + (m_settings.music ? "On" : "Off"),
               std::string("Atmosphere: ") + (m_settings.atmosphere ? "On" : "Off"),
               "Symbols..."};
    if (m_vr) {
      m_items.push_back(std::string("Around cockpit: ") +
                        (m_settings.black_surroundings ? "Black" : "Rift"));
      m_items.push_back(std::string("Aim: ") + (m_settings.head_aim ? "Head" : "Joystick"));
    }
    break;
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
  case Page::SYMBOLS:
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
    if (m_page == Page::MAIN) {
      change(input == Input::RIGHT ? 1 : -1);
    }
    break;
  case Input::CONFIRM:
    confirm();
    break;
  case Input::BACK:
    back();
    break;
  }
}

/** Change the selected item of the main page, if it is a setting. The step is 1 or
    -1 and only matters for those with more than two values. */
void Menu::change(int step)
{
  bool* setting = nullptr;
  switch (m_selected) {
  case DISTANCE: {
    int const count = static_cast<int>(VIEW_DISTANCES.size());
    int const value = static_cast<int>(m_settings.view_distance);
    m_settings.view_distance = static_cast<ViewDistance>((value + step + count) % count);
    show(Page::MAIN, m_selected);
    return;
  }
  case JAGGED: {
    int const count = static_cast<int>(JAGGED_LABELS.size());
    m_settings.jagged = (m_settings.jagged + step + count) % count;
    show(Page::MAIN, m_selected);
    return;
  }
  case OBJECTS: setting = &m_settings.solid_objects; break;
  case STYLE: setting = &m_settings.c64_style; break;
  case COLORS: setting = &m_settings.smooth_colors; break;
  case GRID: setting = &m_settings.grid_lines; break;
  case LIGHT: setting = &m_settings.ground_light; break;
  case HAZE: setting = &m_settings.haze; break;
  case HEADLIGHT: setting = &m_settings.headlight; break;
  case FOG: setting = &m_settings.ground_fog; break;
  case MUSIC: setting = &m_settings.music; break;
  case ATMOSPHERE: setting = &m_settings.atmosphere; break;
  case SURROUNDINGS: setting = &m_settings.black_surroundings; break;
  case AIM: setting = &m_settings.head_aim; break;
  default: return;
  }
  *setting = !*setting;
  show(Page::MAIN, m_selected);
}

void Menu::back()
{
  switch (m_page) {
  case Page::MAIN: close(); break;
  case Page::SAVE: show(Page::MAIN, SAVE); break;
  case Page::OVERWRITE: show(Page::SAVE); break;
  case Page::LOAD: show(Page::MAIN, LOAD); break;
  case Page::SYMBOLS: show(Page::MAIN, SYMBOLS); break;
  }
}

void Menu::confirm()
{
  auto const index = static_cast<size_t>(m_selected);
  try {
    switch (m_page) {
    case Page::MAIN:
      switch (m_selected) {
      case RESUME: close(); break;
      case SAVE: show(Page::SAVE); break;
      case LOAD: show(Page::LOAD); break;
      case DISTANCE:
      case OBJECTS:
      case STYLE:
      case COLORS:
      case GRID:
      case LIGHT:
      case HAZE:
      case HEADLIGHT:
      case JAGGED:
      case FOG:
      case MUSIC:
      case ATMOSPHERE:
      case SURROUNDINGS:
      case AIM: change(1); break;
      case SYMBOLS: show(Page::SYMBOLS); break;
      default: break;
      }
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
    }
  } catch (std::exception const& err) {
    m_message = err.what();
  }
}
