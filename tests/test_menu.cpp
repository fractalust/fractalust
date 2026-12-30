// SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

// Tests states of the machine and the menu, with a small program as ROM

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <stdexcept>

#include "legend.hpp"
#include "menu.hpp"

#define CHECK(expr)                                                      \
  do {                                                                   \
    if (!(expr)) {                                                       \
      fprintf(stderr, "%s:%d: failed: %s\n", __FILE__, __LINE__, #expr); \
      return EXIT_FAILURE;                                               \
    }                                                                    \
  } while (false)

namespace {

/** Counts at $0400 */
Roms make_roms()
{
  Roms roms{Bytes(0x2000), Bytes(0x2000), Bytes(0x1000)};
  uint8_t const program[] = {0xee, 0x00, 0x04, 0xd0, 0xfb, 0xee, 0x01, 0x04, 0x4c, 0x00, 0xe0};
  std::ranges::copy(program, roms.kernal.begin());
  roms.kernal[0x1ffd] = 0xe0; // reset
  std::fill(roms.basic.begin(), roms.basic.end(), uint8_t{0xa5});
  return roms;
}

int counter(Machine const& machine)
{
  return machine.sys().ram[0x400] | machine.sys().ram[0x401] << 8;
}

bool fails(Machine& machine, Bytes const& state)
{
  try {
    machine.load_state(state);
  } catch (std::runtime_error const&) {
    return true;
  }
  return false;
}

} // namespace

int main()
{
  using enum Menu::Input;
  namespace fs = std::filesystem;
  std::string pattern = (fs::temp_directory_path() / "fractalust-test-XXXXXX").string();
  CHECK(mkdtemp(pattern.data()));
  fs::path const dir = pattern;
  struct Cleanup
  {
    fs::path path;
    ~Cleanup() { fs::remove_all(path); }
  } const cleanup{dir};

  Roms const roms = make_roms();
  Machine machine(roms, Drive(D64(Bytes(174848)), dir), 44100);
  machine.run(0.05);
  int const start = counter(machine);
  CHECK(start > 0);

  // The same happens again after loading, also in another machine
  Bytes const state = machine.save_state();
  machine.run(0.05);
  int const later = counter(machine);
  double const time = machine.time();
  CHECK(later > start);
  machine.load_state(state);
  CHECK(counter(machine) == start);
  machine.run(0.05);
  CHECK(counter(machine) == later && machine.time() == time);
  Machine other(roms, Drive(D64(Bytes(174848)), dir), 44100);
  other.load_state(state);
  other.run(0.05);
  CHECK(counter(other) == later);

  // No ROMs in the file
  Bytes const rom_part(64, 0xa5);
  CHECK(std::ranges::search(state, rom_part).empty());
  CHECK(machine.sys().rom_basic[0] == 0xa5);

  // Unusable files change nothing
  Bytes broken = state;
  broken[broken.size() / 2] ^= 1;
  CHECK(fails(machine, broken));
  broken = state;
  broken.pop_back();
  CHECK(fails(machine, broken));
  broken = state;
  broken[0] = 'X';
  CHECK(fails(machine, broken));
  CHECK(fails(machine, {}));
  CHECK(counter(machine) == later);

  // Menu: nothing to load yet, then save a new one
  Settings settings;
  SaveStates const states(dir / "states");
  Menu menu(states, machine, settings);
  auto const press = [&](std::initializer_list<Menu::Input> inputs) {
    for (auto const input : inputs) {
      menu.input(input);
    }
  };
  menu.open();
  press({DOWN, DOWN, CONFIRM, CONFIRM, DOWN});
  CHECK(menu.page() == Menu::Page::LOAD && menu.items().empty());
  press({BACK, UP, CONFIRM});
  CHECK(menu.page() == Menu::Page::SAVE && menu.items().size() == 1);
  press({CONFIRM});
  CHECK(menu.page() == Menu::Page::MAIN && menu.message() == "Saved");
  CHECK(states.list().size() == 1);

  // Overwrite: to keep it is the default
  machine.run(0.05);
  int const newest = counter(machine);
  press({DOWN, CONFIRM, DOWN, CONFIRM});
  CHECK(menu.page() == Menu::Page::OVERWRITE);
  press({CONFIRM});
  CHECK(menu.page() == Menu::Page::SAVE);
  states.load(states.list().front().path, other);
  CHECK(counter(other) == later);
  press({DOWN, CONFIRM, DOWN, CONFIRM});
  CHECK(menu.message() == "Saved" && states.list().size() == 1);
  states.load(states.list().front().path, other);
  CHECK(counter(other) == newest);

  // A second one, other files are not shown
  press({DOWN, CONFIRM, CONFIRM});
  std::ofstream(dir / "states" / "state-009.krs") << "something else";
  std::ofstream(dir / "states" / "notes.txt") << "something else";
  CHECK(states.list().size() == 2);

  // Loading continues the game
  machine.run(0.05);
  CHECK(!menu.take_loaded());
  press({DOWN, DOWN, CONFIRM, CONFIRM});
  CHECK(!menu.is_open() && menu.take_loaded() && !menu.take_loaded());
  CHECK(counter(machine) == newest);

  // Pages with settings
  menu.open();
  CHECK((menu.items() == std::vector<std::string>{"Resume", "Save...", "Load...", "Controls...",
                                                  "Display...", "Graphics...", "Sound...",
                                                  "Symbols...", "Quit..."}));
  press({DOWN, DOWN, DOWN, RIGHT}); // does not open a page
  CHECK(menu.page() == Menu::Page::MAIN);
  press({CONFIRM});
  CHECK(menu.page() == Menu::Page::CONTROLS && menu.items()[0] == "Reverse gear: Off");
  press({CONFIRM});
  CHECK(settings.reverse && menu.items()[0] == "Reverse gear: On");
  press({BACK});
  CHECK(menu.page() == Menu::Page::MAIN && menu.selected() == 3);
  press({DOWN, CONFIRM});
  CHECK(menu.page() == Menu::Page::DISPLAY && menu.items()[0] == "Fullscreen: Off");
  press({CONFIRM});
  CHECK(settings.fullscreen && menu.items()[0] == "Fullscreen: On");
  press({DOWN});
  settings.fullscreen = false; // by a key
  menu.refresh();
  CHECK(menu.items()[0] == "Fullscreen: Off" && menu.selected() == 1);
  CHECK(menu.items()[1] == "Picture: Original 4:3");
  press({RIGHT});
  CHECK(settings.picture_size == PictureSize::FULL && menu.items()[1] == "Picture: Full window");
  press({RIGHT});
  CHECK(settings.picture_size == PictureSize::COCKPIT && menu.items()[1] == "Picture: 3D cockpit");
  press({RIGHT});
  CHECK(settings.picture_size == PictureSize::INTEGER && menu.items()[1] == "Picture: Integer");
  press({LEFT, LEFT, LEFT});
  CHECK(settings.picture_size == PictureSize::ORIGINAL);
  CHECK(menu.items()[2] == "Minimap: Terrain");
  press({DOWN, RIGHT});
  CHECK(settings.minimap == Minimap::OBJECTS &&
        menu.items()[2] == "Minimap: Terrain and objects");
  press({RIGHT});
  CHECK(settings.minimap == Minimap::OFF && menu.items()[2] == "Minimap: Off");
  press({DOWN});
  CHECK(menu.items()[3] == "Planet: Original");
  press({RIGHT});
  CHECK(settings.planet == Planet::MARS && menu.items()[3] == "Planet: Red Mars");
  press({DOWN});
  CHECK(menu.items()[4] == "Time of day: Day");
  press({LEFT});
  CHECK(settings.time_of_day == TimeOfDay::DAWN && menu.items()[4] == "Time of day: Dawn");
  CHECK(parse_minimap("objects") == Minimap::OBJECTS && !parse_minimap("x"));
  CHECK(parse_picture_size("full") == PictureSize::FULL &&
        parse_picture_size("cockpit") == PictureSize::COCKPIT && !parse_picture_size("x"));
  press({BACK});
  CHECK(menu.page() == Menu::Page::MAIN && menu.selected() == 4);

  press({DOWN, CONFIRM, RIGHT});
  CHECK(menu.page() == Menu::Page::GRAPHICS && menu.selected() == 0);
  CHECK(settings.view_distance == ViewDistance::VERY_FAR);
  CHECK(menu.items()[0] == "View distance: Very far");
  press({CONFIRM});
  CHECK(settings.view_distance == ViewDistance::ORIGINAL);
  press({LEFT, LEFT});
  CHECK(settings.view_distance == ViewDistance::FAR && !settings.solid_objects);
  CHECK(parse_view_distance("very-far") == ViewDistance::VERY_FAR && !parse_view_distance("x"));
  press({DOWN, RIGHT});
  CHECK(settings.c64_style && menu.items()[1] == "Style: C64");
  press({DOWN, LEFT});
  CHECK(settings.solid_objects && menu.items()[2] == "Objects: 3D");
  press({CONFIRM});
  CHECK(!settings.solid_objects && menu.selected() == 2);
  press({DOWN, RIGHT});
  CHECK(settings.jagged == 1 && menu.items()[3] == "Jagged lines: More");
  press({LEFT, LEFT});
  CHECK(settings.jagged == 2 && menu.items()[3] == "Jagged lines: Most");
  press({DOWN, LEFT});
  CHECK(!settings.grid_lines && menu.items()[4] == "Grid lines: Off");
  press({DOWN, CONFIRM});
  CHECK(settings.smooth_colors && menu.items()[5] == "Smooth colors: On");
  press({DOWN, RIGHT});
  CHECK(settings.ground_light && menu.items()[6] == "Ground light: On");
  press({DOWN, RIGHT});
  CHECK(settings.headlight && menu.items()[7] == "Headlight: On");
  press({DOWN, RIGHT});
  CHECK(settings.haze && menu.items()[8] == "Haze: On");
  press({DOWN, RIGHT});
  CHECK(settings.ground_fog && menu.items()[9] == "Ground fog: On");
  press({DOWN, RIGHT});
  CHECK(settings.ground_texture && menu.items()[10] == "Ground texture: On");
  press({DOWN, RIGHT});
  CHECK(settings.small_rocks && menu.items()[11] == "Small rocks: On");
  press({DOWN, RIGHT});
  CHECK(settings.shadows && menu.items()[12] == "Shadows: On");
  press({BACK, DOWN, CONFIRM, RIGHT});
  CHECK(menu.page() == Menu::Page::SOUND && settings.music && menu.items()[0] == "Music: On");
  press({DOWN, CONFIRM});
  CHECK(settings.atmosphere && menu.items()[1] == "Atmosphere: On");
  press({BACK, DOWN, CONFIRM});
  CHECK(menu.page() == Menu::Page::SYMBOLS && menu.items().empty());
  press({BACK});
  CHECK(menu.page() == Menu::Page::MAIN && menu.selected() == 7);
  press({BACK});
  CHECK(!menu.is_open());

  // Quit: not to do it is the default
  menu.open();
  press({UP, CONFIRM});
  CHECK(menu.page() == Menu::Page::QUIT && menu.items().size() == 2);
  press({CONFIRM});
  CHECK(menu.page() == Menu::Page::MAIN && menu.selected() == 8 && !menu.quit_requested());
  press({CONFIRM, DOWN, CONFIRM});
  CHECK(!menu.is_open() && menu.quit_requested());

  // The headset page switches VR off, on and auto, and shows headset settings when active
  CHECK(!settings.black_surroundings && !settings.head_aim);
  Menu vr_menu(states, machine, settings, true);
  CHECK(!vr_menu.has_headset() && vr_menu.headset_mode() == HeadsetMode::OFF);
  vr_menu.open();
  for (auto const input : {UP, UP, UP, CONFIRM}) {
    vr_menu.input(input);
  }
  CHECK(vr_menu.page() == Menu::Page::HEADSET);
  CHECK((vr_menu.items() == std::vector<std::string>{"VR headset: Off"}));
  vr_menu.input(RIGHT);
  CHECK(vr_menu.take_headset_request() == HeadsetMode::ON);
  CHECK(!vr_menu.take_headset_request());
  CHECK(vr_menu.headset_mode() == HeadsetMode::OFF);
  vr_menu.set_headset_mode(HeadsetMode::ON, "Headset on");
  CHECK(vr_menu.has_headset() && vr_menu.message() == "Headset on");
  CHECK(vr_menu.items().size() == 3 && vr_menu.items()[0] == "VR headset: On");
  vr_menu.input(LEFT);
  CHECK(vr_menu.take_headset_request() == HeadsetMode::OFF);
  vr_menu.input(CONFIRM);
  CHECK(vr_menu.take_headset_request() == HeadsetMode::AUTO);
  vr_menu.set_headset_mode(HeadsetMode::AUTO, "VR headset auto");
  CHECK(vr_menu.has_headset() && vr_menu.items()[0] == "VR headset: Auto");
  CHECK(vr_menu.message() == "VR headset auto");
  vr_menu.input(DOWN);
  vr_menu.input(CONFIRM);
  CHECK(settings.black_surroundings && vr_menu.items()[1] == "Around cockpit: Black");
  vr_menu.input(LEFT);
  CHECK(!settings.black_surroundings && vr_menu.items()[1] == "Around cockpit: Rift");
  vr_menu.input(DOWN);
  CHECK(vr_menu.items()[2] == "Aim: Joystick");
  vr_menu.input(CONFIRM);
  CHECK(settings.head_aim && vr_menu.items()[2] == "Aim: Head");
  vr_menu.set_headset_mode(HeadsetMode::OFF, "VR headset off");
  CHECK(!vr_menu.has_headset() && vr_menu.items().size() == 1 && vr_menu.selected() == 0);
  vr_menu.input(BACK);
  CHECK(vr_menu.page() == Menu::Page::MAIN && vr_menu.selected() == 7);

  CHECK((wrap_text("one two three", 7) == std::vector<std::string>{"one two", "three"}));
  CHECK((wrap_text("abcdef", 4) == std::vector<std::string>{"abcd", "ef"}));

  // Built-in ROMs complete reset, clear screen and initialize default vectors
  Roms const builtin = Roms::builtin();
  CHECK(builtin.is_builtin);
  Machine builtin_machine(builtin, Drive(D64(Bytes(174848)), dir), 44100);
  CHECK(builtin_machine.run_until(0xfcf9, 0.1));
  CHECK(builtin_machine.sys().ram[0x0314] == 0x31 && builtin_machine.sys().ram[0x0315] == 0xea);
  CHECK(builtin_machine.sys().ram[0x0400] == 0x20);
  CHECK(builtin_machine.sys().ram[0x0091] == 0xff && builtin_machine.sys().ram[0x00cb] == 0x40);
  Bytes const builtin_state = builtin_machine.save_state();
  builtin_machine.load_state(builtin_state);
  CHECK(builtin_machine.sys().ram[0x0314] == 0x31 && builtin_machine.sys().ram[0x0315] == 0xea);
  return EXIT_SUCCESS;
}
