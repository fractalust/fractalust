// SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <functional>
#include <memory>
#include <optional>
#include <string>

#include "chips.h"
#include "drive.hpp"
#include "eidolon.hpp"
#include "eidolon_controls.hpp"
#include "fractalus_controls.hpp"
#include "rift.hpp"
#include "rift_controls.hpp"
#include "trace.hpp"

struct Roms
{
  Bytes basic;
  Bytes kernal;
  Bytes chargen;
  bool is_builtin = false;

  /** Load from a directory with VICE style file names */
  static Roms load(std::filesystem::path const& dir);

  /** Minimal built-in replacement for the supported games, no ROM files needed */
  static Roms builtin();
};

/** A C64 running from a disk image. The KERNAL disk routines are
    intercepted and served by Drive, there is no 1541 emulation. */
class Machine
{
public:
  using AudioCallback = std::function<void(float const*, int)>;

  Machine(Roms const& roms, Drive drive, int sample_rate, AudioCallback audio = {});
  Machine(Machine const&) = delete;
  Machine& operator=(Machine const&) = delete;

  Game game() const { return m_game; }

  /** Boot to BASIC, then load and RUN the game */
  void autostart();

  void run(double seconds);

  /** Run until the picture is complete */
  void run_frame();

  /** Emulated seconds since the start */
  double time() const { return static_cast<double>(m_ticks) / C64_FREQUENCY; }

  /** What the visible picture of a rift shows, serial 0 if there was none yet */
  RiftFrame const& rift_frame() const { return m_rift; }

  /** Frame for camera motion: uses the 25 Hz flight state in Rescue on Fractalus! */
  RiftFrame const& flight_frame() const;

  /** Creatures and effects of The Eidolon in the visible picture */
  eidolon::Drawing const& drawing() const { return m_artist.drawing(); }

  /** C64 colors of the landscape in the visible picture */
  uint8_t ground_color() const;

  /** The Eidolon flashes by switching between two colors 50 times a second. This is
   *  the one of the frame before, for a steady mix. */
  uint8_t previous_ground_color() const { return m_previous_rock.value_or(ground_color()); }
  uint8_t ridge_color() const;

  /** The visible picture shows a rift, the planet of Fractalus, or a cave of The Eidolon */
  bool in_rift() const;

  /** Run until the instruction at addr in RAM is about to be executed, false
      if that does not happen within the given time */
  bool run_until(uint16_t addr, double seconds);

  void tap_key(int key);
  void key_down(int key) { c64_key_down(m_sys.get(), key); }
  void key_up(int key) { c64_key_up(m_sys.get(), key); }
  void joystick(uint8_t port1, uint8_t port2) { c64_joystick(m_sys.get(), port1, port2); }

  /** Set the gamepad, returns what it presses on the joystick */
  uint8_t set_pad(PadState const& pad);

  /** Steer with the joystick again */
  void release_pad() { m_controls.release(); }
  /** Lets go of the keys that the gamepad holds down, before the game stops */
  void release_pad_keys();

  /** Current headset input, independent of saved gamepad state */
  void set_head_aim(std::optional<RiftAim> aim) { m_head_aim = aim; }

  /** Allow to drive backwards, not part of saved states */
  void set_reverse(bool allowed) { m_reverse = allowed; }

  /** Answer the crack intro, documentation and trainer pages */
  void skip_intro();

  /** Everything needed to continue later from here, without the ROMs. It is
      only valid for the same version of the emulator. */
  Bytes save_state() const;

  /** Throws std::runtime_error and changes nothing if the data is not usable */
  void load_state(Bytes const& data);

  /** Rift of a state from its first bytes, 0 before the first one */
  static constexpr size_t STATE_HEADER_SIZE = 32;
  static std::optional<int> state_rift(Bytes const& header);

  /** The game a state belongs to, if state_rift() has a value */
  static Game state_game(Bytes const& header);

  GameMemory memory() const { return {m_sys->ram, m_game}; }

  int width() const;
  int height() const;
  /** Current picture as width * height palette indices, with the number of the
      sprite + 1 in the high nibble */
  void render_indexed(std::vector<uint8_t>& pixels) const;

  /** 16 RGBA colors */
  uint32_t const* palette() const;

  /** Current picture as width * height RGBA bytes */
  void render(std::vector<uint32_t>& pixels) const;

  /** Change a byte of the RAM, for tests */
  void poke(uint16_t addr, uint8_t value) { m_sys->ram[addr] = value; }

  c64_t const& sys() const { return *m_sys; }

  /** Start recording into trace, nullptr to stop */
  void set_trace(Trace* trace) { m_trace = trace; }

  /** Log disk access to stderr */
  void set_verbose(bool verbose) { m_verbose = verbose; }

private:
  static void on_tick(void* user_data, uint64_t pins);
  void on_rift_instruction(uint16_t addr);
  void on_eidolon_instruction(uint16_t addr);
  static void on_audio(float const* samples, int count, void* user_data);
  void handle_trap();
  /** To the address in the file if there is no other one */
  bool load_file(std::string const& name, std::optional<uint16_t> address = {});
  std::string file_name() const;

  Drive m_drive;
  Game m_game;
  AudioCallback m_audio;
  std::unique_ptr<c64_t> m_sys;
  Trace* m_trace = nullptr;
  RiftControls m_controls;
  FractalusControls m_fractalus_controls;
  EidolonControls m_eidolon_controls;
  eidolon::Artist m_artist;
  std::optional<uint8_t> m_previous_rock;
  std::vector<int> m_pad_keys; // held down by the gamepad
  std::optional<RiftAim> m_head_aim;
  bool m_reverse = false;
  RiftFrame m_rift;
  RiftFrame m_rift_pending;
  RiftFrame m_fractalus_live;
  unsigned m_live_serial = 0;
  int m_rift_number = 0; // last one loaded, 1 to 20
  uint64_t m_ticks = 0;
  uint16_t m_raster = 0;
  bool m_stop_at_frame = false;
  bool m_frame_done = false;
  double m_debt_us = 0;
  uint16_t m_trap = 0;
  int m_break = -1;
  bool m_break_hit = false;
  bool m_trapped = false;
  bool m_stopped = false;
  bool m_verbose = false;
  bool m_builtin_roms = false;
};
