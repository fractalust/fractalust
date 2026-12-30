// SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <memory>
#include <tuple>
#include <utility>
#include <vector>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>

#define SDL_MAIN_HANDLED
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#endif

#include "ambience.hpp"
#include "game_data.h"
#include "gl_window.hpp"
#include "machine.hpp"
#include "menu.hpp"
#include "overlay.hpp"
#include "pad_labels.hpp"
#include "renderer.hpp"
#include "user_dirs.h"
#include "vr.hpp"
#include "startup_report.h"

namespace {

// The web build keeps saves in IndexedDB (the page mounts it). No-op elsewhere.
void persist_files()
{
#ifdef __EMSCRIPTEN__
  EM_ASM({ FS.syncfs(false, function(err) { if (err) console.warn("fractalust: saving failed", err); }); });
#endif
}

constexpr int SAMPLE_RATE = 48000;
constexpr double FRAME_TIME = 312.0 * 63.0 / C64_FREQUENCY; // PAL, ~50.12 Hz
constexpr double AUDIO_LATENCY = 0.06;
constexpr double WARP_SLICE = 0.2;
constexpr int WINDOW_WIDTH = 1199; // four times the screen of the C64 without its border
constexpr int WINDOW_HEIGHT = 800;
constexpr uint64_t CURSOR_TIMEOUT = 3 * SDL_NS_PER_SECOND;
constexpr SDL_Keycode MINIMAP_KEY = SDLK_Y; // only in a rift

constexpr char USAGE[] =
  "Usage: fractalust [OPTION]... [IMAGE]\n"
  "\n"
  "  IMAGE             Koronis Rift, Rescue on Fractalus! or The Eidolon, as\n"
  "                    .d64, .t64 or a .zip with one of these. Without it, KORONISR.D64\n"
  "                    in this directory, or a window that asks and remembers it\n"
  "  --rom-dir DIR     Directory with the C64 ROMs, as shipped with VICE:\n"
  "                    basic-901226-01.bin, kernal-901227-03.bin and\n"
  "                    chargen-901225-01.bin. Default $FRACTALUST_ROM_DIR\n"
  "  --config-dir DIR  Directory for the settings\n"
  "  --state-dir DIR   Directory for saved games\n"
  "  --show-paths      Print these directories and exit\n"
  "  --skip-intro      Go directly to the game, without crack intro and trainer\n"
  "  --original        Start with the original graphics\n"
  "  --fullscreen      Start in fullscreen, even if it was not the last time\n"
  "  --vr              Use a head-mounted display with OpenXR (the menu can\n"
  "                    switch it on, off or to auto)\n"
  "  --verbose         Log disk access\n"
  "  -h, --help        Show this help\n"
  "  --version         Show the version\n"
  "\n"
  "Keys: Cursor keys and Ctrl are the joystick, Escape is RUN/STOP, other keys\n"
  "are typed. Alt-G: switch between new and original graphics, F4: 3D cockpit,\n"
  "Tab: fast forward, F9: swap joystick port, F12: menu,\n"
  "F11 or Alt-Enter: fullscreen, Ctrl-R: with --vr, look straight ahead,\n"
  "hold Y: photo of the rift from orbit\n"
  "Gamepad: left stick drives, right stick aims, A shoots, D-pad and X use the\n"
  "buttons, hold Y: photo from orbit, RB: headlight, LB: hide or show the\n"
  "cockpit, Start: menu, Back: pause,\n"
  "press right stick: like Ctrl-R\n"
  "\n"
  "Rescue on Fractalus!, keys: , and . thrust, L land, S systems, A airlock,\n"
  "B boosters, Space pause. On the title F3 and F5 select the level, Ctrl launches\n"
  "Gamepad: left stick flies, right stick up and down: thrust, A shoots,\n"
  "D-pad down: land, left: systems, right: airlock, up: boosters\n"
  "\n"
  "The Eidolon, keys: 1 to 4 select red, gold, green or blue fireballs, Ctrl shoots,\n"
  "Space captures, P pause. On the title Ctrl, then F1. Hold Y: map\n"
  "Gamepad: sticks drive and turn, A starts and shoots, X captures,\n"
  "D-pad left: red, up: gold, right: green, down: blue\n";

struct Options
{
  std::string disk;
  std::string rom_dir;
  bool skip_intro = false;
  bool original = false;
  bool fullscreen = false;
  bool vr = false;
  bool verbose = false;
  bool version = false;
  bool show_paths = false;
};

std::optional<Options> parse_args(int argc, char** argv)
{
  Options opts;
  for (int i = 1; i < argc; ++i) {
    std::string_view const arg = argv[i];
    auto const value = [&]() -> std::string {
      if (++i >= argc) {
        throw std::runtime_error("missing value for " + std::string(arg));
      }
      return argv[i];
    };
    if (arg == "-h" || arg == "--help") {
      return std::nullopt;
    } else if (arg == "-v" || arg == "--version") {
      opts.version = true;
      return opts;
    } else if (arg == "--rom-dir") {
      opts.rom_dir = value();
    } else if (arg == "--config-dir" || arg == "--state-dir") {
      std::string const directory = value();
      user_dirs_option(std::string(arg).c_str(), directory.c_str());
    } else if (arg == "--show-paths") {
      opts.show_paths = true;
    } else if (arg == "--skip-intro") {
      opts.skip_intro = true;
    } else if (arg == "--original") {
      opts.original = true;
    } else if (arg == "-f" || arg == "--fullscreen") {
      opts.fullscreen = true;
    } else if (arg == "--vr") {
      opts.vr = true;
    } else if (arg == "--verbose") {
      opts.verbose = true;
    } else if (arg.starts_with('-')) {
      throw std::runtime_error("unknown option " + std::string(arg));
    } else {
      opts.disk = arg;
    }
  }
  return opts;
}

/** Calls the function and says whether it did not throw. */
template<typename F>
bool succeeds(F function)
{
  try {
    function();
    return true;
  } catch (std::exception const& err) {
    fprintf(stderr, "fractalust: %s\n", err.what());
    return false;
  }
}

std::string find(GameData const& wanted, char const* const* places)
{
  char* const found = game_data_find(&wanted, places, true);
  std::string const path = found ? found : "";
  SDL_free(found);
  return path;
}

/** What is not given is looked for, or asked for in a window. */
bool find_data(Options& opts)
{
  if (opts.rom_dir.empty()) {
    GameData wanted{};
    wanted.title = "Fractalust: C64 ROMs";
    wanted.expected = "Choose the directory with the ROMs of the C64: basic-901226-01.bin, "
                      "kernal-901227-03.bin and chargen-901225-01.bin.";
    wanted.hint = "The emulator VICE has them, in share/vice/C64.";
    wanted.variable = "FRACTALUST_ROM_DIR";
    wanted.settings = user_dir(USER_CONFIG);
    wanted.key = "roms";
    wanted.fullscreen = opts.fullscreen;
    wanted.valid = [](char const* path, void*) { return succeeds([&] { Roms::load(path); }); };
    opts.rom_dir = find(wanted, nullptr);
  }
  if (!opts.rom_dir.empty() && opts.disk.empty()) {
    GameData wanted{};
    wanted.title = "Fractalust";
    wanted.expected = "Choose Koronis Rift, Rescue on Fractalus! or The Eidolon for the C64, "
                      "as .d64, .t64 or .zip.";
    wanted.variable = "FRACTALUST_DATA";
    wanted.settings = user_dir(USER_CONFIG);
    wanted.key = "games";
    wanted.filter_name = "C64 disks and tapes";
    wanted.filter = "d64;t64;zip;D64;T64;ZIP";
    wanted.several = true;
    wanted.fullscreen = opts.fullscreen;
    wanted.valid = [](char const* path, void*) { return succeeds([&] { load_medium(path); }); };
    char const* const places[] = {"KORONISR.D64", nullptr};
    opts.disk = find(wanted, places);
  }
  return !opts.rom_dir.empty() && !opts.disk.empty();
}

template<typename T>
T* check(T* ptr)
{
  if (!ptr) {
    throw std::runtime_error(SDL_GetError());
  }
  return ptr;
}

void check(bool ok)
{
  if (!ok) {
    throw std::runtime_error(SDL_GetError());
  }
}

struct Deleter
{
  void operator()(SDL_AudioStream* p) const { SDL_DestroyAudioStream(p); }
  void operator()(SDL_Gamepad* p) const { SDL_CloseGamepad(p); }
};

template<typename T>
using Handle = std::unique_ptr<T, Deleter>;

struct SdlQuit
{
  ~SdlQuit() { SDL_Quit(); }
};

/** C64 key for an SDL key, 0 if there is none */
int translate_key(SDL_Keycode key)
{
  switch (key) {
    case SDLK_ESCAPE: return C64_KEY_STOP;
    case SDLK_RETURN: return C64_KEY_RETURN;
    case SDLK_BACKSPACE: return C64_KEY_DEL;
    case SDLK_HOME: return C64_KEY_HOME;
    case SDLK_F1: return C64_KEY_F1;
    case SDLK_F3: return C64_KEY_F3;
    case SDLK_F5: return C64_KEY_F5;
    case SDLK_F7: return C64_KEY_F7;
    default: break;
  }
  if (key >= SDLK_A && key <= SDLK_Z) {
    return static_cast<int>(key - SDLK_A) + 'A';
  }
  if ((key >= SDLK_0 && key <= SDLK_9) ||
      std::string_view(" +-*/=.,:;@").find(static_cast<char>(key)) != std::string_view::npos) {
    return key < 0x80 ? static_cast<int>(key) : 0;
  }
  return 0;
}

uint8_t joystick_bit(SDL_Keycode key)
{
  switch (key) {
    case SDLK_UP: return C64_JOYSTICK_UP;
    case SDLK_DOWN: return C64_JOYSTICK_DOWN;
    case SDLK_LEFT: return C64_JOYSTICK_LEFT;
    case SDLK_RIGHT: return C64_JOYSTICK_RIGHT;
    case SDLK_LCTRL:
    case SDLK_RCTRL: return C64_JOYSTICK_BTN;
    default: return 0;
  }
}

/** Stick as a vector with length 0 to 1, without the inaccuracy around the center */
std::pair<float, float> stick(SDL_Gamepad* pad, SDL_GamepadAxis x_axis, SDL_GamepadAxis y_axis)
{
  constexpr float DEADZONE = 0.2f;
  float const x = static_cast<float>(SDL_GetGamepadAxis(pad, x_axis)) / 32767.0f;
  float const y = static_cast<float>(SDL_GetGamepadAxis(pad, y_axis)) / -32767.0f;
  float const length = std::hypot(x, y);
  if (length < DEADZONE) {
    return {0.0f, 0.0f};
  }
  float const scale = std::min((length - DEADZONE) / (0.95f - DEADZONE), 1.0f) / length;
  return {x * scale, y * scale};
}

PadState gamepad_state(SDL_Gamepad* pad)
{
  PadState state;
  constexpr int TRIGGER = 8000;
  auto const button = [&](SDL_GamepadButton b) { return SDL_GetGamepadButton(pad, b); };
  std::tie(state.move_x, state.move_y) =
    stick(pad, SDL_GAMEPAD_AXIS_LEFTX, SDL_GAMEPAD_AXIS_LEFTY);
  std::tie(state.aim_x, state.aim_y) =
    stick(pad, SDL_GAMEPAD_AXIS_RIGHTX, SDL_GAMEPAD_AXIS_RIGHTY);
  state.up = button(SDL_GAMEPAD_BUTTON_DPAD_UP);
  state.down = button(SDL_GAMEPAD_BUTTON_DPAD_DOWN);
  state.left = button(SDL_GAMEPAD_BUTTON_DPAD_LEFT);
  state.right = button(SDL_GAMEPAD_BUTTON_DPAD_RIGHT);
  state.fire = button(SDL_GAMEPAD_BUTTON_SOUTH) ||
               SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) > TRIGGER;
  state.action = button(SDL_GAMEPAD_BUTTON_WEST);
  return state;
}

std::optional<Menu::Input> menu_input(SDL_Keycode key)
{
  switch (key) {
    case SDLK_UP: return Menu::Input::UP;
    case SDLK_DOWN: return Menu::Input::DOWN;
    case SDLK_LEFT: return Menu::Input::LEFT;
    case SDLK_RIGHT: return Menu::Input::RIGHT;
    case SDLK_RETURN:
    case SDLK_KP_ENTER:
    case SDLK_SPACE:
    case SDLK_LCTRL:
    case SDLK_RCTRL: return Menu::Input::CONFIRM;
    case SDLK_ESCAPE:
    case SDLK_BACKSPACE: return Menu::Input::BACK;
    default: return std::nullopt;
  }
}

std::optional<Menu::Input> menu_input(SDL_GamepadButton button)
{
  switch (button) {
    case SDL_GAMEPAD_BUTTON_DPAD_UP: return Menu::Input::UP;
    case SDL_GAMEPAD_BUTTON_DPAD_DOWN: return Menu::Input::DOWN;
    case SDL_GAMEPAD_BUTTON_DPAD_LEFT: return Menu::Input::LEFT;
    case SDL_GAMEPAD_BUTTON_DPAD_RIGHT: return Menu::Input::RIGHT;
    case SDL_GAMEPAD_BUTTON_SOUTH: return Menu::Input::CONFIRM;
    case SDL_GAMEPAD_BUTTON_EAST: return Menu::Input::BACK;
    default: return std::nullopt;
  }
}

constexpr std::string_view FULLSCREEN = "fullscreen=1";
constexpr std::string_view PICTURE_SIZE = "picture="; // and a key
constexpr std::string_view MINIMAP = "minimap="; // and a key
constexpr std::string_view PLANET = "planet="; // and a key
constexpr std::string_view TIME_OF_DAY = "time_of_day="; // and a key
constexpr std::string_view VIEW_DISTANCE = "view_distance="; // and a key
constexpr std::string_view ORIGINAL_DISTANCE = "original_distance=1"; // of older versions
constexpr std::string_view SOLID_OBJECTS = "solid_objects=1";
constexpr std::string_view C64_STYLE = "c64_style=1";
constexpr std::string_view SMOOTH_COLORS = "smooth_colors=1";
constexpr std::string_view SMOOTH_SHADING = "smooth_shading=1";
constexpr std::string_view NO_GRID_LINES = "grid_lines=0"; // the default is 1
constexpr std::string_view GROUND_LIGHT = "ground_light=1";
constexpr std::string_view HAZE = "haze=1";
constexpr std::string_view JAGGED = "jagged="; // and 0 to 2
constexpr std::string_view HEADLIGHT = "headlight=1";
constexpr std::string_view GROUND_FOG = "ground_fog=1";
constexpr std::string_view GROUND_TEXTURE = "ground_texture=1";
constexpr std::string_view SMALL_ROCKS = "small_rocks=1";
constexpr std::string_view SHADOWS = "shadows=1";
constexpr std::string_view REVERSE = "reverse=1";
constexpr std::string_view MUSIC = "music=1";
constexpr std::string_view ATMOSPHERE = "atmosphere=1";
constexpr std::string_view BLACK_SURROUNDINGS = "black_surroundings=1";
constexpr std::string_view HEAD_AIM = "head_aim=1";

Settings load_settings(std::filesystem::path const& path)
{
  Settings settings;
  std::ifstream in(path);
  for (std::string line; std::getline(in, line);) {
    if (line == FULLSCREEN) {
      settings.fullscreen = true;
    } else if (line.starts_with(PICTURE_SIZE)) {
      settings.picture_size = parse_picture_size(std::string_view(line).substr(
        PICTURE_SIZE.size())).value_or(settings.picture_size);
    } else if (line.starts_with(MINIMAP)) {
      settings.minimap = parse_minimap(std::string_view(line).substr(
        MINIMAP.size())).value_or(settings.minimap);
    } else if (line.starts_with(PLANET)) {
      settings.planet = parse_planet(std::string_view(line).substr(
        PLANET.size())).value_or(settings.planet);
    } else if (line.starts_with(TIME_OF_DAY)) {
      settings.time_of_day = parse_time_of_day(std::string_view(line).substr(
        TIME_OF_DAY.size())).value_or(settings.time_of_day);
    } else if (line == ORIGINAL_DISTANCE) {
      settings.view_distance = ViewDistance::ORIGINAL;
    } else if (line.starts_with(VIEW_DISTANCE)) {
      settings.view_distance = parse_view_distance(std::string_view(line).substr(
        VIEW_DISTANCE.size())).value_or(settings.view_distance);
    } else if (line == SOLID_OBJECTS) {
      settings.solid_objects = true;
    } else if (line == C64_STYLE) {
      settings.c64_style = true;
    } else if (line == SMOOTH_COLORS) {
      settings.smooth_colors = true;
    } else if (line == SMOOTH_SHADING) {
      settings.smooth_shading = true;
    } else if (line == NO_GRID_LINES) {
      settings.grid_lines = false;
    } else if (line == GROUND_LIGHT) {
      settings.ground_light = true;
    } else if (line == HAZE) {
      settings.haze = true;
    } else if (line == "jagged=1" || line == "jagged=2") {
      settings.jagged = line.back() - '0';
    } else if (line == HEADLIGHT) {
      settings.headlight = true;
    } else if (line == GROUND_FOG) {
      settings.ground_fog = true;
    } else if (line == GROUND_TEXTURE) {
      settings.ground_texture = true;
    } else if (line == SMALL_ROCKS) {
      settings.small_rocks = true;
    } else if (line == SHADOWS) {
      settings.shadows = true;
    } else if (line == REVERSE) {
      settings.reverse = true;
    } else if (line == MUSIC) {
      settings.music = true;
    } else if (line == ATMOSPHERE) {
      settings.atmosphere = true;
    } else if (line == BLACK_SURROUNDINGS) {
      settings.black_surroundings = true;
    } else if (line == HEAD_AIM) {
      settings.head_aim = true;
    }
  }
  return settings;
}

void save_settings(std::filesystem::path const& path, Settings const& settings)
{
  std::error_code ec;
  std::filesystem::create_directories(path.parent_path(), ec);
  // Never leave half a file under the final name
  std::filesystem::path temporary = path;
  temporary += ".tmp";
  std::ofstream out(temporary);
  out << (settings.fullscreen ? FULLSCREEN : "fullscreen=0") << '\n'
      << PICTURE_SIZE << info(settings.picture_size).key << '\n'
      << MINIMAP << info(settings.minimap).key << '\n'
      << PLANET << info(settings.planet).key << '\n'
      << TIME_OF_DAY << info(settings.time_of_day).key << '\n'
      << VIEW_DISTANCE << info(settings.view_distance).key << '\n'
      << (settings.solid_objects ? SOLID_OBJECTS : "solid_objects=0") << '\n'
      << (settings.c64_style ? C64_STYLE : "c64_style=0") << '\n'
      << (settings.smooth_colors ? SMOOTH_COLORS : "smooth_colors=0") << '\n'
      << (settings.smooth_shading ? SMOOTH_SHADING : "smooth_shading=0") << '\n'
      << (settings.grid_lines ? "grid_lines=1" : NO_GRID_LINES) << '\n'
      << (settings.ground_light ? GROUND_LIGHT : "ground_light=0") << '\n'
      << (settings.haze ? HAZE : "haze=0") << '\n'
      << JAGGED << settings.jagged << '\n'
      << (settings.headlight ? HEADLIGHT : "headlight=0") << '\n'
      << (settings.ground_fog ? GROUND_FOG : "ground_fog=0") << '\n'
      << (settings.ground_texture ? GROUND_TEXTURE : "ground_texture=0") << '\n'
      << (settings.small_rocks ? SMALL_ROCKS : "small_rocks=0") << '\n'
      << (settings.shadows ? SHADOWS : "shadows=0") << '\n'
      << (settings.reverse ? REVERSE : "reverse=0") << '\n'
      << (settings.music ? MUSIC : "music=0") << '\n'
      << (settings.atmosphere ? ATMOSPHERE : "atmosphere=0") << '\n'
      << (settings.black_surroundings ? BLACK_SURROUNDINGS : "black_surroundings=0") << '\n'
      << (settings.head_aim ? HEAD_AIM : "head_aim=0") << '\n';
  out.close();
  if (!out.fail()) {
    std::filesystem::rename(temporary, path, ec);
  }
  if (out.fail() || ec) {
    SDL_Log("Cannot write %s", path.string().c_str());
  } else {
    persist_files();
  }
}

constexpr bool OPENXR_AVAILABLE =
#ifdef FRACTALUST_OPENXR
  true;
#else
  false;
#endif

// The first clause, short enough for the menu's footer. The full text goes to stderr.
std::string headset_note(std::string error)
{
  if (error.size() > 60) {
    size_t const cut = error.find_first_of(";(");
    if (cut != std::string::npos && cut > 0) {
      error.resize(error[cut] == '(' && error[cut - 1] == ' ' ? cut - 1 : cut);
    }
  }
  if (!error.empty() && error[0] >= 'a' && error[0] <= 'z') {
    error[0] = static_cast<char>(error[0] - 32);
  }
  return error;
}

class App
{
public:
  explicit App(Options const& opts);
  void run();
  void tick(uint64_t& last);

private:
  App(Options const& opts, Medium medium, std::filesystem::path const& state_dir);
  App(Options const& opts, Medium medium, Game game, std::filesystem::path const& state_dir);
  void handle_event(SDL_Event const& event);
  void press_c64_key(int key, bool down);
  void handle_menu_event(SDL_Event const& event);
  void open_menu();
  /** The last one used, null if there is none */
  SDL_Gamepad* current_gamepad() const;
  void set_fullscreen(bool fullscreen);
  void set_window_vsync();
  std::string start_headset();
  void set_headset(HeadsetMode mode);
  bool vr_controls() const;
  void note_auto_view(bool in_headset);
  /** Hide the mouse cursor if it was not used for a while */
  void update_cursor();
  void after_menu();
  /** Its button is held in a rift, on the keyboard or any gamepad */
  bool shows_minimap() const;
  void update(double elapsed);
  void draw(double elapsed, std::optional<vr::Eyes> const& eyes);
  void draw_vr(std::optional<RiftView> const& view, vr::Eyes const& eyes, int width, int height);
  void queue_audio(float const* samples, int count);
  double queued_audio() const;

  bool m_quit = false;
  bool m_warp = false;
  bool m_port2 = false;
  bool m_cockpit = true; // shown in the new graphics
  PictureSize m_flat_picture = PictureSize::ORIGINAL; // restored by F4
  uint8_t m_keys = 0;
  double m_pending = 0;

  Handle<SDL_AudioStream> m_audio;
  std::filesystem::path m_settings_path;
  Settings m_settings;
  Ambience m_ambience{SAMPLE_RATE};
  std::vector<float> m_mixed; // left and right
  Machine m_machine;
  Menu m_menu;
  std::vector<int> m_c64_keys; // held down
  bool m_pad_blocked = false;  // until everything was released after the menu
  bool m_stick_moved = false;  // in the menu
  GlWindow m_window;
  Renderer m_renderer;
  Overlay m_overlay;
  HeadsetMode m_headset = HeadsetMode::OFF;
  bool m_auto_in_headset = true; // so Auto logs the first time the headset comes off
  std::unique_ptr<VrSession> m_vr; // needs the window
  RiftMotion m_motion;
  double m_clock = 0; // emulated time as shown
  std::vector<Handle<SDL_Gamepad>> m_gamepads;
  SDL_JoystickID m_last_gamepad = 0;
  uint64_t m_mouse_used = SDL_GetTicksNS();
};

std::filesystem::path user_path(UserDir kind)
{
  char const* path = user_dir(kind);
  if (!path) {
    throw std::runtime_error("no directory for the player's files");
  }
  return reinterpret_cast<char8_t const*>(path);
}

App::App(Options const& opts)
  : App(opts, load_medium(opts.disk), user_path(USER_STATE))
{}

/** Each game has its own directory */
App::App(Options const& opts, Medium medium, std::filesystem::path const& state_dir)
  : App(opts, medium, Drive(medium, {}).game(), state_dir)
{}

App::App(Options const& opts, Medium medium, Game game, std::filesystem::path const& state_dir)
  : m_settings_path(user_path(USER_CONFIG) / "config"),
    m_settings(load_settings(m_settings_path)),
    m_machine(Roms::load(opts.rom_dir),
              Drive(std::move(medium), state_dir / info(game).directory / "files"), SAMPLE_RATE,
              [this](float const* s, int n) { queue_audio(s, n); }),
    m_menu(SaveStates(state_dir / info(game).directory / "savestates"), m_machine, m_settings,
           OPENXR_AVAILABLE),
    m_window(info(m_machine.game()).title, WINDOW_WIDTH, WINDOW_HEIGHT,
             SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY |
               (opts.fullscreen || m_settings.fullscreen ? SDL_WINDOW_FULLSCREEN : 0))
{
  m_port2 = info(m_machine.game()).port2;
  m_machine.set_verbose(opts.verbose);
  m_settings.fullscreen |= opts.fullscreen;
  m_settings.original = opts.original;
  if (m_settings.picture_size != PictureSize::COCKPIT) {
    m_flat_picture = m_settings.picture_size;
  }

  if (opts.vr) {
    if (std::string const error = start_headset(); !error.empty()) {
      throw std::runtime_error(error);
    }
    m_headset = HeadsetMode::ON;
    m_menu.set_headset_mode(HeadsetMode::ON);
  } else {
    set_window_vsync();
  }
  report_video(m_window.get());

  // No sound before this point, the boot process runs at full speed
  m_machine.autostart();
  if (opts.skip_intro) {
    m_machine.skip_intro();
  }

  SDL_AudioSpec const spec{SDL_AUDIO_F32, 2, SAMPLE_RATE};
  m_audio.reset(
    SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, nullptr, nullptr));
  if (m_audio) {
    SDL_ResumeAudioStreamDevice(m_audio.get());
    report_audio(SDL_GetAudioStreamDevice(m_audio.get()));
  } else {
    SDL_Log("No sound: %s", SDL_GetError());
  }
}

void App::queue_audio(float const* samples, int count)
{
  if (m_audio && !m_warp) {
    m_ambience.follow(m_machine, m_settings.music, m_settings.atmosphere);
    m_ambience.mix(samples, count, m_mixed);
    SDL_PutAudioStreamData(m_audio.get(), m_mixed.data(),
                           static_cast<int>(m_mixed.size() * sizeof(float)));
  }
}

double App::queued_audio() const
{
  return static_cast<double>(SDL_GetAudioStreamQueued(m_audio.get())) / (2 * sizeof(float)) /
         SAMPLE_RATE;
}

void App::open_menu()
{
  // Nobody tells the game later that these were released
  for (int const key : std::exchange(m_c64_keys, {})) {
    m_machine.key_up(key);
  }
  m_machine.release_pad_keys();
  m_keys = 0;
  m_warp = false;
  m_stick_moved = false;
  m_menu.open();
}

SDL_Gamepad* App::current_gamepad() const
{
  for (auto const& pad : m_gamepads) {
    if (SDL_GetGamepadID(pad.get()) == m_last_gamepad) {
      return pad.get();
    }
  }
  return m_gamepads.empty() ? nullptr : m_gamepads.front().get();
}

void App::set_fullscreen(bool fullscreen)
{
  if (!SDL_SetWindowFullscreen(m_window.get(), fullscreen)) {
    SDL_Log("Cannot change fullscreen: %s", SDL_GetError());
    fullscreen = SDL_GetWindowFlags(m_window.get()) & SDL_WINDOW_FULLSCREEN;
  }
  m_settings.fullscreen = fullscreen;
  m_menu.refresh();
}

void App::update_cursor()
{
  bool const visible = SDL_GetTicksNS() - m_mouse_used < CURSOR_TIMEOUT;
  if (visible != SDL_CursorVisible()) {
    visible ? SDL_ShowCursor() : SDL_HideCursor();
  }
}

void App::set_window_vsync()
{
  if (!SDL_GL_SetSwapInterval(-1)) { // adaptive
    SDL_GL_SetSwapInterval(1);
  }
}

std::string App::start_headset()
{
  try {
    m_window.make_current();
    // Read on each joystick event, so this still applies to devices opened at startup.
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
    auto vr = std::make_unique<VrSession>();
    SDL_Log("OpenXR: %s", vr->description().c_str());
    m_vr = std::move(vr);
    SDL_GL_SetSwapInterval(0); // the headset sets the pace
    return {};
  } catch (std::exception const& err) {
    return err.what();
  }
}

bool App::vr_controls() const
{
  return m_vr && (m_headset != HeadsetMode::AUTO || m_vr->worn());
}

void App::note_auto_view(bool in_headset)
{
  if (m_headset != HeadsetMode::AUTO || m_auto_in_headset == in_headset) {
    return;
  }
  m_auto_in_headset = in_headset;
  fprintf(stderr, "fractalust: headset %s, %s\n", in_headset ? "on" : "off",
          in_headset ? "VR" : "window");
}

void App::set_headset(HeadsetMode mode)
{
  if (m_headset == mode) {
    return;
  }
  bool const want = mode != HeadsetMode::OFF;
  if (want && !m_vr) {
    if (std::string const error = start_headset(); !error.empty()) {
      fprintf(stderr, "fractalust: headset: %s\n", error.c_str());
      m_menu.set_headset_mode(m_headset, headset_note(error));
      return;
    }
  } else if (!want && m_vr) {
    m_window.make_current();
    m_vr.reset();
    m_machine.set_head_aim(std::nullopt);
    set_window_vsync();
  }
  m_headset = mode;
  if (mode == HeadsetMode::AUTO) {
    m_auto_in_headset = true;
  }
  std::string message;
  if (!want) {
    message = "VR headset off";
  } else if (mode == HeadsetMode::AUTO) {
    message = "VR headset auto";
  } else {
    message = m_vr->description();
  }
  m_menu.set_headset_mode(mode, std::move(message));
}

void App::after_menu()
{
  if (auto const mode = m_menu.take_headset_request()) {
    set_headset(*mode);
  }
  if (m_menu.take_loaded()) {
    m_motion.reset();
    m_clock = m_machine.time();
    if (m_audio) {
      SDL_ClearAudioStream(m_audio.get());
    }
  }
  m_quit |= m_menu.quit_requested();
  if (!m_menu.is_open()) {
    m_pad_blocked = true;
    save_settings(m_settings_path, m_settings);
  }
}

void App::handle_menu_event(SDL_Event const& event)
{
  constexpr int STICK_ON = 20000;
  constexpr int STICK_OFF = 10000;

  std::optional<Menu::Input> input;
  if (event.type == SDL_EVENT_KEY_DOWN) {
    if (event.key.key == SDLK_F12 && !event.key.repeat) {
      m_menu.close();
    }
    input = menu_input(event.key.key);
    if (event.key.repeat && (input == Menu::Input::CONFIRM || input == Menu::Input::BACK)) {
      input.reset();
    }
  } else if (event.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN) {
    if (event.gbutton.button == SDL_GAMEPAD_BUTTON_START) {
      m_menu.close();
    }
    input = menu_input(static_cast<SDL_GamepadButton>(event.gbutton.button));
  } else if (event.type == SDL_EVENT_GAMEPAD_AXIS_MOTION &&
             event.gaxis.axis == SDL_GAMEPAD_AXIS_LEFTY) {
    int const value = event.gaxis.value;
    if (!m_stick_moved && std::abs(value) > STICK_ON) {
      m_stick_moved = true;
      input = value > 0 ? Menu::Input::DOWN : Menu::Input::UP;
    } else if (std::abs(value) < STICK_OFF) {
      m_stick_moved = false;
    }
  }
  if (input) {
    bool const fullscreen = m_settings.fullscreen;
    m_menu.input(*input);
    if (m_settings.fullscreen != fullscreen) {
      set_fullscreen(m_settings.fullscreen);
    }
  }
  after_menu();
}

void App::press_c64_key(int key, bool down)
{
  m_c64_keys.erase(std::remove(m_c64_keys.begin(), m_c64_keys.end(), key), m_c64_keys.end());
  if (down) {
    m_c64_keys.push_back(key);
    m_machine.key_down(key);
  } else {
    m_machine.key_up(key);
  }
}

void App::handle_event(SDL_Event const& event)
{
  if (event.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN) {
    m_last_gamepad = event.gbutton.which;
  }
  bool const toggles_fullscreen =
    event.type == SDL_EVENT_KEY_DOWN &&
    (event.key.key == SDLK_F11 ||
     ((event.key.key == SDLK_RETURN || event.key.key == SDLK_KP_ENTER) &&
      (event.key.mod & SDL_KMOD_ALT)));
  if (toggles_fullscreen) {
    if (!event.key.repeat) {
      set_fullscreen(!m_settings.fullscreen);
      save_settings(m_settings_path, m_settings);
    }
    return;
  }
  bool const recenters =
    (event.type == SDL_EVENT_KEY_DOWN && event.key.key == SDLK_R &&
     (event.key.mod & SDL_KMOD_CTRL) && !event.key.repeat) ||
    (event.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN &&
     event.gbutton.button == SDL_GAMEPAD_BUTTON_RIGHT_STICK);
  if (vr_controls() && recenters) {
    m_vr->recenter();
    return;
  }
  if (m_menu.is_open() &&
      (event.type == SDL_EVENT_KEY_DOWN || event.type == SDL_EVENT_KEY_UP ||
       event.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN || event.type == SDL_EVENT_GAMEPAD_BUTTON_UP ||
       event.type == SDL_EVENT_GAMEPAD_AXIS_MOTION)) {
    handle_menu_event(event);
    return;
  }

  switch (event.type) {
    case SDL_EVENT_QUIT:
      m_quit = true;
      break;

    case SDL_EVENT_WINDOW_ENTER_FULLSCREEN:
    case SDL_EVENT_WINDOW_LEAVE_FULLSCREEN:
      // The window manager can do that too
      m_settings.fullscreen = event.type == SDL_EVENT_WINDOW_ENTER_FULLSCREEN;
      m_menu.refresh();
      break;

    case SDL_EVENT_KEY_DOWN:
    case SDL_EVENT_KEY_UP: {
      if (event.key.repeat) {
        break;
      }
      bool const down = event.key.down;
      SDL_Keycode const key = event.key.key;
      if (key == SDLK_TAB) {
        m_warp = down;
      } else if (key == SDLK_G && (event.key.mod & SDL_KMOD_ALT)) {
        m_settings.original ^= down;
        m_menu.refresh();
      } else if (key == SDLK_F4) {
        if (down) {
          if (m_settings.picture_size == PictureSize::COCKPIT) {
            m_settings.picture_size = m_flat_picture;
          } else {
            m_flat_picture = m_settings.picture_size;
            m_settings.picture_size = PictureSize::COCKPIT;
          }
          m_menu.refresh();
          save_settings(m_settings_path, m_settings);
        }
      } else if (key == SDLK_F9) {
        m_port2 ^= down;
      } else if (key == SDLK_F12) {
        if (down) {
          open_menu();
        }
      } else if (down && key == MINIMAP_KEY && m_settings.minimap != Minimap::OFF &&
                 m_machine.in_rift()) {
        // Not for the game, see shows_minimap()
      } else if (uint8_t const bit = joystick_bit(key)) {
        m_keys = static_cast<uint8_t>(down ? m_keys | bit : m_keys & ~bit);
        if (bit != C64_JOYSTICK_BTN) {
          m_machine.release_pad();
        }
      } else if (int const c64_key = translate_key(key)) {
        press_c64_key(c64_key, down);
      }
      break;
    }

    case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
    case SDL_EVENT_GAMEPAD_BUTTON_UP:
      if (event.gbutton.button == SDL_GAMEPAD_BUTTON_BACK) {
        press_c64_key(m_machine.game() == Game::EIDOLON ? 'P' : C64_KEY_SPACE, event.gbutton.down); // pause
      } else if (event.gbutton.button == SDL_GAMEPAD_BUTTON_START) {
        if (event.gbutton.down) {
          open_menu();
        }
      } else if (event.gbutton.down && !m_settings.original && m_machine.in_rift()) {
        // Only where the effect is visible
        if (event.gbutton.button == SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER) {
          m_settings.headlight = !m_settings.headlight;
          save_settings(m_settings_path, m_settings);
        } else if (event.gbutton.button == SDL_GAMEPAD_BUTTON_LEFT_SHOULDER) {
          m_cockpit = !m_cockpit;
        }
      }
      break;

    case SDL_EVENT_MOUSE_MOTION:
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
    case SDL_EVENT_MOUSE_WHEEL:
      m_mouse_used = SDL_GetTicksNS();
      break;

    case SDL_EVENT_GAMEPAD_ADDED:
      if (SDL_Gamepad* const pad = SDL_OpenGamepad(event.gdevice.which)) {
        m_gamepads.emplace_back(pad);
        report_gamepad(pad);
      }
      break;

    case SDL_EVENT_GAMEPAD_REMOVED:
      m_gamepads.erase(
        std::remove_if(m_gamepads.begin(), m_gamepads.end(),
                       [&](auto const& pad) {
                         return SDL_GetGamepadID(pad.get()) == event.gdevice.which;
                       }),
        m_gamepads.end());
      break;

    default:
      break;
  }
}

bool App::shows_minimap() const
{
  if (m_settings.minimap == Minimap::OFF || m_menu.is_open() || !m_machine.in_rift()) {
    return false;
  }
  int count = 0;
  bool const* const keys = SDL_GetKeyboardState(&count);
  int const key = SDL_GetScancodeFromKey(MINIMAP_KEY, nullptr);
  return (key != SDL_SCANCODE_UNKNOWN && key < count && keys[key]) ||
         std::any_of(m_gamepads.begin(), m_gamepads.end(), [](auto const& pad) {
           return SDL_GetGamepadButton(pad.get(), SDL_GAMEPAD_BUTTON_NORTH);
         });
}

void App::update(double elapsed)
{
  if (m_menu.is_open()) {
    m_pending = 0;
    // The game is silent, but music and atmosphere continue
    static constexpr std::array<float, 480> SILENCE{};
    for (int i = 0; m_audio && i < 10 && queued_audio() < AUDIO_LATENCY; ++i) {
      queue_audio(SILENCE.data(), static_cast<int>(SILENCE.size()));
    }
    return;
  }

  // Any gamepad can be used, but not two at once
  PadState pad;
  for (auto const& gamepad : m_gamepads) {
    pad = gamepad_state(gamepad.get());
    if (!pad.idle()) {
      break;
    }
  }
  if (m_pad_blocked) {
    m_pad_blocked = !pad.idle();
    pad = PadState{};
  }
  m_machine.set_reverse(m_settings.reverse);
  uint8_t const joy = m_keys | m_machine.set_pad(pad);
  m_machine.joystick(m_port2 ? 0 : joy, m_port2 ? joy : 0);

  if (m_warp) {
    m_machine.run(WARP_SLICE);
    m_machine.run_frame();
    m_pending = 0;
  } else if (m_audio) {
    // The sound card sets the pace. The limit keeps the window alive should
    // the computer be too slow or the device stop consuming.
    for (int i = 0; i < 5 && queued_audio() < AUDIO_LATENCY; ++i) {
      m_machine.run_frame();
    }
  } else {
    m_pending = std::min(m_pending + elapsed, 0.1);
    for (; m_pending >= FRAME_TIME; m_pending -= FRAME_TIME) {
      m_machine.run_frame();
    }
  }
}

void App::draw_vr(std::optional<RiftView> const& view, vr::Eyes const& eyes, int width, int height)
{
  unsigned const menu = m_menu.is_open() ? m_overlay.draw_texture(m_menu, m_machine) : 0;
  for (int i = 0; i < 2; ++i) {
    m_vr->begin_eye(i);
    m_renderer.draw_eye(m_machine, view, m_clock, eyes[static_cast<size_t>(i)],
                        m_vr->width(i), m_vr->height(i), menu);
    m_vr->end_eye(i);
  }
  m_vr->end_frame();
  m_vr->mirror(width, height);
}

void App::draw(double elapsed, std::optional<vr::Eyes> const& eyes)
{
  // The machine advances in steps of a frame, follow it smoothly
  m_clock += m_menu.is_open() ? 0 : elapsed;
  double const error = m_machine.time() - m_clock;
  m_clock += std::abs(error) > 0.1 ? error : error * 0.1;

  std::optional<RiftView> view;
  if (m_machine.in_rift()) {
    RiftView const smooth = m_motion.update(m_machine.flight_frame(), m_clock);
    if (!m_settings.original) {
      view = smooth;
    }
  } else {
    m_motion.reset();
  }

  int width = 0;
  int height = 0;
  SDL_GetWindowSizeInPixels(m_window.get(), &width, &height);
  m_renderer.set_picture_size(m_settings.picture_size);
  m_renderer.set_cockpit(m_cockpit);
  m_renderer.set_minimap(shows_minimap() ? m_settings.minimap : Minimap::OFF);
  m_renderer.set_scenery(m_settings.planet, m_settings.time_of_day);
  m_renderer.set_view_distance(m_settings.view_distance);
  m_renderer.set_c64_style(m_settings.c64_style);
  m_renderer.set_smooth_colors(m_settings.smooth_colors);
  m_renderer.set_smooth_shading(m_settings.smooth_shading);
  m_renderer.set_grid_lines(m_settings.grid_lines);
  m_renderer.set_ground_light(m_settings.ground_light);
  m_renderer.set_haze(m_settings.haze);
  m_renderer.set_jagged(m_settings.jagged);
  m_renderer.set_headlight(m_settings.headlight);
  m_renderer.set_ground_fog(m_settings.ground_fog);
  m_renderer.set_ground_texture(m_settings.ground_texture);
  m_renderer.set_small_rocks(m_settings.small_rocks);
  m_renderer.set_object_shadows(m_settings.shadows);
  m_renderer.set_solid_objects(m_settings.solid_objects);
  m_renderer.set_black_surroundings(m_settings.black_surroundings);
  if (m_menu.is_open()) {
    m_overlay.set_pad_labels(pad_labels(current_gamepad()));
  }
  if (eyes) {
    draw_vr(view, *eyes, width, height);
  } else {
    m_renderer.draw(m_machine, view, m_clock, width, height);
    if (m_menu.is_open()) {
      m_overlay.draw(m_menu, m_machine, width, height);
    }
  }
  SDL_GL_SwapWindow(m_window.get());
}

void App::tick(uint64_t& last)
{
  uint64_t const start = SDL_GetTicksNS();
  double const elapsed = static_cast<double>(start - last) / 1e9;
  last = start;
  SDL_Event event;
  while (SDL_PollEvent(&event)) {
    handle_event(event);
  }
  update_cursor();
  // Use the same predicted head orientation for input and for both eyes.
  std::optional<vr::Eyes> eyes;
  if (m_vr && m_vr->ended()) { // the game goes on in the window
    fprintf(stderr, "fractalust: headset: the runtime has ended\n");
    set_headset(HeadsetMode::OFF);
  }
  if (m_vr) {
    vr::Eyes vr_eyes{};
    switch (m_vr->begin_frame(vr_eyes, m_headset == HeadsetMode::AUTO)) {
    case VrSession::Step::IDLE:
    case VrSession::Step::SKIP:
      break;
    case VrSession::Step::WINDOW:
      note_auto_view(false);
      break;
    case VrSession::Step::RENDER:
      note_auto_view(true);
      eyes = vr_eyes;
      break;
    }
    m_machine.set_head_aim(eyes && m_settings.head_aim ? std::optional{head_aim(*eyes)}
                                                     : std::nullopt);
  }
  update(elapsed);
  draw(elapsed, eyes);
#ifndef __EMSCRIPTEN__
  // Without vsync, or while hidden, do not spin
  uint64_t const used = SDL_GetTicksNS() - start;
  constexpr uint64_t MIN_FRAME = 4'000'000;
  if (!m_warp && used < MIN_FRAME) {
    SDL_DelayNS(MIN_FRAME - used);
  }
#endif
}

void App::run()
{
#ifdef __EMSCRIPTEN__
  struct LoopState
  {
    App* app;
    uint64_t last;
  };
  LoopState state{this, SDL_GetTicksNS()};
  // A blocking loop never returns to the browser, so input and WebGL stall.
  emscripten_set_main_loop_arg(
    [](void* p) {
      auto* s = static_cast<LoopState*>(p);
      s->app->tick(s->last);
      if (s->app->m_quit) {
        emscripten_cancel_main_loop();
      }
    },
    &state, 0, 1);
#else
  uint64_t last = SDL_GetTicksNS();
  while (!m_quit) {
    tick(last);
  }
#endif
}

} // namespace

int main(int argc, char** argv)
try {
  // Side process for SteamVR's proximity sensor: a second VR_Init in the game
  // process makes SteamVR drop the headset session.
  if (argc > 1 && std::string_view(argv[1]) == "--openvr-wear") {
    return openvr_wear_report();
  }
  user_dirs_init("fractalust");
  auto opts = parse_args(argc, argv);
  if (!opts) {
    fputs(USAGE, stdout);
    return EXIT_SUCCESS;
  }
  if (opts->version) {
    puts("fractalust " FRACTALUST_VERSION);
    return EXIT_SUCCESS;
  }
  if (opts->show_paths) {
    user_dirs_show(stdout);
    return EXIT_SUCCESS;
  }
  report_program("fractalust", FRACTALUST_VERSION);
  user_dirs_show(stderr);
  SDL_SetAppMetadata("Fractalust", FRACTALUST_VERSION, "fractalust");
  if (!find_data(*opts)) {
    return EXIT_FAILURE;
  }
  check(SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMEPAD));
  SdlQuit const quit;
  if (!SDL_InitSubSystem(SDL_INIT_AUDIO)) {
    SDL_Log("No sound: %s", SDL_GetError());
  }
  App(*opts).run();
  return EXIT_SUCCESS;
} catch (std::exception const& err) {
  fprintf(stderr, "fractalust: %s\n", err.what());
  return EXIT_FAILURE;
}
