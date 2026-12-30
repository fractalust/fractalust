// SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

// Run the game without window or sound, driven by a script on the command line

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <memory>
#include <stdexcept>

#include <SDL3/SDL.h>
#include "gl_api.hpp"

#include "ambience.hpp"
#include "gl_window.hpp"
#include "machine.hpp"
#include "menu.hpp"
#include "overlay.hpp"
#include "pad_labels.hpp"
#include "renderer.hpp"

namespace {

constexpr char USAGE[] =
  "Usage: fractalust-headless ROM_DIR IMAGE SAVE_DIR [COMMAND]...\n"
  "\n"
  "ROM_DIR is a directory with C64 ROMs, or '-' to use the built-in replacements\n"
  "IMAGE is Koronis Rift, Rescue on Fractalus! or The Eidolon, as .d64, .t64 or .zip\n"
  "\n"
  "Commands, times are emulated seconds:\n"
  "  skip-intro      Answer the crack intro and trainer pages\n"
  "  run:SECONDS     Run\n"
  "  until:HEX       Run until the code at this address is reached\n"
  "  key:HEX         Press and release a key\n"
  "  joy:HEX         Hold the joystick, 1=up 2=down 4=left 8=right 10=fire\n"
  "  pad:LX,LY,RX,RY[,BUTTONS]  Hold a gamepad, sticks from -1 to 1. Buttons are\n"
  "                  the letters u d l r (D-pad) a (fire) x (action)\n"
  "  shot:FILE.ppm   Write a screenshot\n"
  "  gl:FILE.ppm     Write a screenshot of the new graphics, uses OpenGL\n"
  "  vr:YAW,PITCH,DISTANCE:FILE.ppm  The same for both eyes of a headset, side by\n"
  "                  side. Degrees to the right and up, millimeters between the eyes\n"
  "  size:WIDTHxHEIGHT  Size of these screenshots, before the first one\n"
  "  picture:integer, picture:original, picture:full or picture:cockpit  How gl:\n"
  "                  fits the picture into that size, full continues the rift\n"
  "                  beside it, cockpit shows the 3D interior of the rover\n"
  "  cockpit:on or cockpit:off  Show the cockpit in these screenshots\n"
  "  minimap:terrain, minimap:objects or minimap:off  Photo of the rift from orbit\n"
  "                  over these screenshots\n"
  "  planet:PLANET   Colors of the rifts: original, mars, desert, ice, lava or toxic\n"
  "  time:TIME       Time of day: day, dusk, night or dawn\n"
  "  distance:DISTANCE  View distance of these screenshots: original, near, medium,\n"
  "                  far or very-far\n"
  "  objects:3d or objects:pictures  Saucers, hulks and robot of these screenshots\n"
  "  style:c64 or style:detailed  Style of these screenshots\n"
  "  colors-smooth:on or colors-smooth:off  Smooth colors of the landscape\n"
  "  shading:smooth or shading:flat  Light on the caves of The Eidolon\n"
  "  grid:on or grid:off  Grid lines of the landscape\n"
  "  light:on or light:off  Subtle light on the landscape\n"
  "  haze:on or haze:off, headlight:on or headlight:off, fog:on or fog:off,\n"
  "                  texture:on or texture:off, rocks:on or rocks:off,\n"
  "                  shadows:on or shadows:off  The same for these settings\n"
  "  jagged:0, jagged:1 or jagged:2  Additional bumps of the landscape\n"
  "  reverse:on or reverse:off  The rover can drive backwards\n"
  "  music:on or music:off, atmosphere:on or atmosphere:off  Sounds of wav:\n"
  "  wav:SECONDS:FILE.wav  Run and record the sound\n"
  "  around:black or around:rift  What vr: shows around the cockpit\n"
  "  menu:KEYS[:FILE.ppm]  Open the menu, use it with the keys u d l r (move)\n"
  "                  a (confirm) b (back) and write a screenshot. With vr: before\n"
  "                  FILE it is one of vr:0,0,64\n"
  "  padtype:TYPE    Gamepad that the menu explains, a name of SDL like ps5\n"
  "  ram:FILE        Write the 64 KiB RAM\n"
  "  poke:ADDR:HEX   Change the RAM\n"
  "  pixels:FILE     Write a byte for each pixel: color, and sprite + 1 in the high nibble\n"
  "  save:FILE, load:FILE  Write or continue a state of the whole machine\n"
  "  trace:SECONDS:FILE  Run and record the executed code, see trace.hpp\n"
  "  colors:N        Fail unless the screen has at least N colors\n";

void write_ppm(Machine const& machine, std::string const& path)
{
  std::vector<uint32_t> pixels;
  machine.render(pixels);
  std::ofstream out(path, std::ios::binary);
  out << "P6 " << machine.width() << ' ' << machine.height() << " 255\n";
  for (uint32_t const pixel : pixels) {
    char const rgb[3] = {static_cast<char>(pixel), static_cast<char>(pixel >> 8),
                         static_cast<char>(pixel >> 16)};
    out.write(rgb, 3);
  }
  if (!out.flush()) {
    throw std::runtime_error("cannot write " + path);
  }
}

/** Offscreen window for the new graphics, created when it is needed */
struct GlOutput
{
  static inline int width = 1101;
  static inline int height = 816;
  GlWindow window{"fractalust-headless", width, height, SDL_WINDOW_HIDDEN};
  Renderer renderer;
  Overlay overlay;
};

Settings g_settings;
SDL_GamepadType g_pad_type = SDL_GAMEPAD_TYPE_UNKNOWN;
bool g_cockpit = true;
Minimap g_minimap = Minimap::OFF; // as if its button was held

constexpr int SAMPLE_RATE = 44100;

/** Left and right, while recording */
std::vector<float>* g_recording = nullptr;

void record(Machine& machine, double seconds, std::string const& path)
{
  std::vector<float> samples;
  g_recording = &samples;
  machine.run(seconds);
  g_recording = nullptr;

  std::ofstream out(path, std::ios::binary);
  auto const number = [&](uint32_t value, int bytes) {
    for (int i = 0; i < bytes; ++i) {
      out.put(static_cast<char>(value >> (8 * i)));
    }
  };
  auto const size = static_cast<uint32_t>(samples.size() * 2);
  out << "RIFF";
  number(36 + size, 4);
  out << "WAVEfmt ";
  number(16, 4);
  number(1, 2); // PCM
  number(2, 2);
  number(SAMPLE_RATE, 4);
  number(SAMPLE_RATE * 4, 4);
  number(4, 2);
  number(16, 2);
  out << "data";
  number(size, 4);
  for (float const sample : samples) {
    number(static_cast<uint32_t>(std::lround(std::clamp(sample, -1.0f, 1.0f) * 32767)), 2);
  }
  if (!out.flush()) {
    throw std::runtime_error("cannot write " + path);
  }
}

GlOutput& gl_output()
{
  if (!SDL_Init(SDL_INIT_VIDEO)) {
    throw std::runtime_error(SDL_GetError());
  }
  static GlOutput output;
  output.renderer.set_picture_size(g_settings.picture_size);
  output.renderer.set_cockpit(g_cockpit);
  output.renderer.set_minimap(g_minimap);
  output.renderer.set_scenery(g_settings.planet, g_settings.time_of_day);
  output.renderer.set_view_distance(g_settings.view_distance);
  output.renderer.set_c64_style(g_settings.c64_style);
  output.renderer.set_smooth_colors(g_settings.smooth_colors);
  output.renderer.set_smooth_shading(g_settings.smooth_shading);
  output.renderer.set_grid_lines(g_settings.grid_lines);
  output.renderer.set_ground_light(g_settings.ground_light);
  output.renderer.set_haze(g_settings.haze);
  output.renderer.set_jagged(g_settings.jagged);
  output.renderer.set_headlight(g_settings.headlight);
  output.renderer.set_ground_fog(g_settings.ground_fog);
  output.renderer.set_ground_texture(g_settings.ground_texture);
  output.renderer.set_small_rocks(g_settings.small_rocks);
  output.renderer.set_object_shadows(g_settings.shadows);
  output.renderer.set_solid_objects(g_settings.solid_objects);
  output.renderer.set_black_surroundings(g_settings.black_surroundings);
  return output;
}

/** Pictures of the size of the output, side by side */
class GlImage
{
public:
  /** Add the current framebuffer */
  void add();
  void write(std::string const& path) const;

private:
  std::vector<std::vector<char>> m_pictures;
};

void GlImage::add()
{
  auto& pixels = m_pictures.emplace_back(static_cast<size_t>(GlOutput::width) * 3 *
                                         static_cast<size_t>(GlOutput::height));
  glPixelStorei(GL_PACK_ALIGNMENT, 1);
  glReadPixels(0, 0, GlOutput::width, GlOutput::height, GL_RGB, GL_UNSIGNED_BYTE, pixels.data());
}

void GlImage::write(std::string const& path) const
{
  size_t const row = static_cast<size_t>(GlOutput::width) * 3;
  std::ofstream out(path, std::ios::binary);
  out << "P6 " << static_cast<size_t>(GlOutput::width) * m_pictures.size() << ' '
      << GlOutput::height << " 255\n";
  for (size_t y = static_cast<size_t>(GlOutput::height); y-- > 0;) {
    for (auto const& pixels : m_pictures) {
      out.write(pixels.data() + y * row, static_cast<std::streamsize>(row));
    }
  }
  if (!out.flush()) {
    throw std::runtime_error("cannot write " + path);
  }
}

void write_gl_ppm(Machine const& machine, std::string const& path, Menu const* menu = nullptr)
{
  GlOutput& output = gl_output();
  std::optional<RiftView> view;
  if (machine.in_rift()) {
    view = machine.rift_frame().view;
  }
  int const width = GlOutput::width;
  int const height = GlOutput::height;
  output.renderer.draw(machine, view, machine.time(), width, height);
  if (menu) {
    output.overlay.set_pad_labels(pad_labels(g_pad_type));
    output.overlay.draw(*menu, machine, width, height);
  }
  GlImage image;
  image.add();
  image.write(path);
}

/** head is YAW,PITCH,DISTANCE as in the usage */
void write_vr_ppm(Machine const& machine, std::string const& head, std::string const& path,
                  Menu const* menu = nullptr)
{
  constexpr double DEGREE = 3.14159265358979 / 180;
  double yaw = 0;
  double pitch = 0;
  double distance = 0;
  if (sscanf(head.c_str(), "%lf,%lf,%lf", &yaw, &pitch, &distance) != 3) {
    throw std::runtime_error("bad direction of the head: " + head);
  }
  GlOutput& output = gl_output();
  std::optional<RiftView> view;
  if (machine.in_rift()) {
    view = machine.rift_frame().view;
  }
  output.overlay.set_pad_labels(pad_labels(g_pad_type));
  unsigned const texture = menu ? output.overlay.draw_texture(*menu, machine) : 0;
  int const width = GlOutput::width;
  int const height = GlOutput::height;
  // 90 degrees wide
  auto const eyes = vr::make_eyes(yaw * DEGREE, pitch * DEGREE, distance / 1000, 1,
                                  static_cast<double>(height) / width);
  GlImage image;
  for (auto const& eye : eyes) {
    output.renderer.draw_eye(machine, view, machine.time(), eye, width, height, texture);
    image.add();
  }
  image.write(path);
}

size_t count_colors(Machine const& machine)
{
  std::vector<uint32_t> pixels;
  machine.render(pixels);
  std::sort(pixels.begin(), pixels.end());
  return static_cast<size_t>(std::unique(pixels.begin(), pixels.end()) - pixels.begin());
}

void use_menu(Machine& machine, std::string const& save_dir, std::string const& arg)
{
  auto const colon = arg.find(':');
  Menu menu(SaveStates(std::filesystem::path(save_dir) / "states"), machine, g_settings);
  menu.open();
  for (char const key : arg.substr(0, colon)) {
    switch (key) {
    case 'u': menu.input(Menu::Input::UP); break;
    case 'd': menu.input(Menu::Input::DOWN); break;
    case 'l': menu.input(Menu::Input::LEFT); break;
    case 'r': menu.input(Menu::Input::RIGHT); break;
    case 'a': menu.input(Menu::Input::CONFIRM); break;
    case 'b': menu.input(Menu::Input::BACK); break;
    default: throw std::runtime_error("bad menu key");
    }
  }
  if (colon != arg.npos) {
    Menu const* const shown = menu.is_open() ? &menu : nullptr;
    std::string const path = arg.substr(colon + 1);
    if (path.starts_with("vr:")) {
      write_vr_ppm(machine, "0,0,64", path.substr(3), shown);
    } else {
      write_gl_ppm(machine, path, shown);
    }
  }
  machine.set_reverse(g_settings.reverse);
}

void press(Machine& machine, uint8_t joystick)
{
  bool const port2 = info(machine.game()).port2;
  machine.joystick(port2 ? 0 : joystick, port2 ? joystick : 0);
}

void execute(Machine& machine, std::string const& save_dir, std::string const& command)
{
  auto const colon = command.find(':');
  std::string const verb = command.substr(0, colon);
  std::string const arg = colon == command.npos ? "" : command.substr(colon + 1);

  if (verb == "skip-intro") {
    machine.skip_intro();
  } else if (verb == "run") {
    machine.run(std::stod(arg));
  } else if (verb == "until") {
    if (!machine.run_until(static_cast<uint16_t>(std::stoi(arg, nullptr, 16)), 60)) {
      throw std::runtime_error("address " + arg + " was not reached");
    }
  } else if (verb == "key") {
    machine.tap_key(std::stoi(arg, nullptr, 16));
  } else if (verb == "joy") {
    press(machine, static_cast<uint8_t>(std::stoi(arg, nullptr, 16)));
  } else if (verb == "pad") {
    PadState pad;
    std::array<char, 16> buttons{};
    if (sscanf(arg.c_str(), "%f,%f,%f,%f,%15s", &pad.move_x, &pad.move_y, &pad.aim_x, &pad.aim_y,
               buttons.data()) < 4) {
      throw std::runtime_error("bad gamepad state: " + arg);
    }
    std::string const pressed = buttons.data();
    auto const has = [&](char c) { return pressed.find(c) != std::string::npos; };
    pad.up = has('u');
    pad.down = has('d');
    pad.left = has('l');
    pad.right = has('r');
    pad.fire = has('a');
    pad.action = has('x');
    press(machine, machine.set_pad(pad));
  } else if (verb == "shot") {
    write_ppm(machine, arg);
  } else if (verb == "trace") {
    size_t used = 0;
    double const seconds = std::stod(arg, &used);
    if (used + 1 >= arg.size()) {
      throw std::runtime_error("trace needs a file name");
    }
    Trace trace;
    machine.set_trace(&trace);
    machine.run(seconds);
    machine.set_trace(nullptr);
    trace.write(arg.substr(used + 1));
  } else if (verb == "gl") {
    machine.run_frame();
    write_gl_ppm(machine, arg);
  } else if (verb == "vr") {
    auto const path = arg.find(':');
    if (path == arg.npos) {
      throw std::runtime_error("vr needs a file name");
    }
    machine.run_frame();
    write_vr_ppm(machine, arg.substr(0, path), arg.substr(path + 1));
  } else if (verb == "size") {
    if (sscanf(arg.c_str(), "%dx%d", &GlOutput::width, &GlOutput::height) != 2) {
      throw std::runtime_error("bad size: " + arg);
    }
  } else if (verb == "picture") {
    auto const size = parse_picture_size(arg);
    if (!size) {
      throw std::runtime_error("bad picture size: " + arg);
    }
    g_settings.picture_size = *size;
  } else if (verb == "minimap") {
    auto const minimap = parse_minimap(arg);
    if (!minimap) {
      throw std::runtime_error("bad minimap: " + arg);
    }
    g_minimap = *minimap;
  } else if (verb == "planet") {
    auto const planet = parse_planet(arg);
    if (!planet) {
      throw std::runtime_error("bad planet: " + arg);
    }
    g_settings.planet = *planet;
  } else if (verb == "time") {
    auto const time = parse_time_of_day(arg);
    if (!time) {
      throw std::runtime_error("bad time of day: " + arg);
    }
    g_settings.time_of_day = *time;
  } else if (verb == "distance") {
    auto const distance = parse_view_distance(arg);
    if (!distance) {
      throw std::runtime_error("bad distance: " + arg);
    }
    g_settings.view_distance = *distance;
  } else if (verb == "objects") {
    if (arg != "3d" && arg != "pictures") {
      throw std::runtime_error("bad objects: " + arg);
    }
    g_settings.solid_objects = arg == "3d";
  } else if (verb == "style") {
    if (arg != "c64" && arg != "detailed") {
      throw std::runtime_error("bad style: " + arg);
    }
    g_settings.c64_style = arg == "c64";
  } else if (verb == "colors-smooth" || verb == "grid" || verb == "light" ||
             verb == "haze" || verb == "headlight" || verb == "fog" || verb == "rocks" ||
             verb == "shadows" || verb == "texture" || verb == "reverse" || verb == "cockpit" ||
             verb == "music" || verb == "atmosphere") {
    if (arg != "on" && arg != "off") {
      throw std::runtime_error("bad value for " + verb + ": " + arg);
    }
    bool& setting = verb == "grid"        ? g_settings.grid_lines
                    : verb == "light"     ? g_settings.ground_light
                    : verb == "haze"      ? g_settings.haze
                    : verb == "headlight" ? g_settings.headlight
                    : verb == "fog"       ? g_settings.ground_fog
                    : verb == "texture"   ? g_settings.ground_texture
                    : verb == "rocks"     ? g_settings.small_rocks
                    : verb == "shadows"   ? g_settings.shadows
                    : verb == "reverse"   ? g_settings.reverse
                    : verb == "cockpit"   ? g_cockpit
                    : verb == "music"     ? g_settings.music
                    : verb == "atmosphere" ? g_settings.atmosphere
                                          : g_settings.smooth_colors;
    setting = arg == "on";
    machine.set_reverse(g_settings.reverse);
  } else if (verb == "shading") {
    if (arg != "smooth" && arg != "flat") {
      throw std::runtime_error("bad value for shading: " + arg);
    }
    g_settings.smooth_shading = arg == "smooth";
  } else if (verb == "jagged") {
    if (arg != "0" && arg != "1" && arg != "2") {
      throw std::runtime_error("bad value for jagged: " + arg);
    }
    g_settings.jagged = std::stoi(arg);
  } else if (verb == "wav") {
    size_t used = 0;
    double const seconds = std::stod(arg, &used);
    if (used + 1 >= arg.size()) {
      throw std::runtime_error("wav needs a file name");
    }
    record(machine, seconds, arg.substr(used + 1));
  } else if (verb == "around") {
    if (arg != "black" && arg != "rift") {
      throw std::runtime_error("bad surroundings: " + arg);
    }
    g_settings.black_surroundings = arg == "black";
  } else if (verb == "menu") {
    use_menu(machine, save_dir, arg);
  } else if (verb == "padtype") {
    g_pad_type = SDL_GetGamepadTypeFromString(arg.c_str());
    if (g_pad_type == SDL_GAMEPAD_TYPE_UNKNOWN) {
      throw std::runtime_error("unknown gamepad: " + arg);
    }
  } else if (verb == "ram") {
    std::ofstream(arg, std::ios::binary)
      .write(reinterpret_cast<char const*>(machine.sys().ram), sizeof(machine.sys().ram));
  } else if (verb == "poke") {
    size_t used = 0;
    int addr = std::stoi(arg, &used, 16);
    for (size_t i = used + 1; i + 1 < arg.size(); i += 2) {
      machine.poke(static_cast<uint16_t>(addr++),
                   static_cast<uint8_t>(std::stoi(arg.substr(i, 2), nullptr, 16)));
    }
  } else if (verb == "pixels") {
    std::vector<uint8_t> pixels;
    machine.render_indexed(pixels);
    std::ofstream(arg, std::ios::binary)
      .write(reinterpret_cast<char const*>(pixels.data()),
             static_cast<std::streamsize>(pixels.size()));
  } else if (verb == "save") {
    Bytes const state = machine.save_state();
    std::ofstream out(arg, std::ios::binary);
    out.write(reinterpret_cast<char const*>(state.data()),
              static_cast<std::streamsize>(state.size()));
    if (!out.flush()) {
      throw std::runtime_error("cannot write " + arg);
    }
  } else if (verb == "load") {
    machine.load_state(read_file(arg));
  } else if (verb == "colors") {
    size_t const colors = count_colors(machine);
    if (colors < std::stoul(arg)) {
      throw std::runtime_error("only " + std::to_string(colors) + " colors on screen");
    }
  } else {
    throw std::runtime_error("unknown command " + command);
  }
}

} // namespace

int main(int argc, char** argv)
try {
  if (argc < 4) {
    fputs(USAGE, stderr);
    return EXIT_FAILURE;
  }
  Ambience ambience(SAMPLE_RATE);
  std::vector<float> mixed;
  Machine* playing = nullptr;
  Roms const roms = std::string_view(argv[1]) == "-" ? Roms::builtin() : Roms::load(argv[1]);
  Machine machine(roms, Drive(load_medium(argv[2]), argv[3]), SAMPLE_RATE,
                  [&](float const* samples, int count) {
                    if (g_recording && playing) {
                      ambience.follow(*playing, g_settings.music, g_settings.atmosphere);
                      ambience.mix(samples, count, mixed);
                      g_recording->insert(g_recording->end(), mixed.begin(), mixed.end());
                    }
                  });
  playing = &machine;
  machine.set_verbose(true);
  machine.autostart();
  for (int i = 4; i < argc; ++i) {
    execute(machine, argv[3], argv[i]);
  }
  return EXIT_SUCCESS;
} catch (std::exception const& err) {
  fprintf(stderr, "fractalust-headless: %s\n", err.what());
  return EXIT_FAILURE;
}
