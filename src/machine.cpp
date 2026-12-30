// SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "machine.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <stdexcept>
#include <utility>
#include <type_traits>

#include "fractalus.hpp"

namespace {

// Entry points of the KERNAL (901227-03) used by the game's disk code.
// Each is replaced by native code followed by an RTS.
enum Trap : uint16_t
{
  TRAP_TKSA = 0xedc7,
  TRAP_ACPTR = 0xee13,
  TRAP_CLOSE_SERIAL = 0xf642,
  TRAP_TALK = 0xffb4,
  TRAP_OPEN = 0xffc0,
  TRAP_CLOSE = 0xffc3,
  TRAP_LOAD = 0xffd5,
  TRAP_SAVE = 0xffd8,

  // Additional entry points handled when running with Roms::builtin()
  TRAP_BASIC_CLR = 0xa659,
  TRAP_BASIC_RUN = 0xa7ae,
  TRAP_INIT = 0xe3bf,
  TRAP_CLRSCR = 0xe544,
  TRAP_SCNKEY = 0xea87,
  TRAP_SETMSG = 0xff90,
  TRAP_SETLFS = 0xffba,
  TRAP_SETNAM = 0xffbd,
  TRAP_CHKOUT = 0xffc9,
  TRAP_CLRCHN = 0xffcc,
  TRAP_CHROUT = 0xffd2,
  TRAP_GETIN = 0xffe4,
  TRAP_CLALL = 0xffe7,
};

// Built-in KERNAL reset and vector addresses
constexpr uint16_t BUILTIN_IOINIT = 0xe000;
constexpr uint16_t BUILTIN_IRQ_DEFAULT = 0xea31;
constexpr uint16_t BUILTIN_IRQ_EXIT = 0xea7e;
constexpr uint16_t BUILTIN_IRQ_RESTORE = 0xea81;
constexpr uint16_t BUILTIN_VECTOR_TABLE = 0xfd30;
constexpr uint16_t BUILTIN_RESET = 0xfce2;
constexpr uint16_t BUILTIN_READY = 0xfcf9;
constexpr uint16_t BUILTIN_NMI = 0xfe47;
constexpr uint16_t BUILTIN_IRQ = 0xff48;
constexpr uint16_t BUILTIN_RTS = 0xfff0;

// KERNAL zero page
constexpr uint16_t ZP_STATUS = 0x90;
constexpr uint16_t ZP_STKEY = 0x91;
constexpr uint16_t ZP_OPEN_FILES = 0x98;
constexpr uint16_t ZP_DFLTN = 0x99;
constexpr uint16_t ZP_DFLTO = 0x9a;
constexpr uint16_t ZP_MSGFLG = 0x9d;
constexpr uint16_t ZP_TIME = 0xa0;
constexpr uint16_t ZP_LOAD_END = 0xae;
constexpr uint16_t ZP_NAME_LEN = 0xb7;
constexpr uint16_t ZP_LFN = 0xb8;
constexpr uint16_t ZP_SECONDARY = 0xb9;
constexpr uint16_t ZP_DEVICE = 0xba;
constexpr uint16_t ZP_NAME_PTR = 0xbb;
constexpr uint16_t ZP_LSTX = 0xc5;
constexpr uint16_t ZP_NDX = 0xc6;
constexpr uint16_t ZP_SFDX = 0xcb;
constexpr uint16_t ZP_TBLX = 0xd6;
constexpr uint16_t ZP_PNTR = 0xd3;
constexpr uint16_t ZP_KEYBUF = 0x0277;
constexpr uint16_t ZP_COLOR = 0x0286;
constexpr uint16_t ZP_HIBASE = 0x0288;
constexpr uint16_t ZP_XMAX = 0x0289;
constexpr uint16_t ZP_RPTFLG = 0x028a;
constexpr uint16_t ZP_KOUNT = 0x028b;
constexpr uint16_t ZP_DELAY = 0x028c;
constexpr uint16_t ZP_SHFLAG = 0x028d;
constexpr uint16_t ZP_LSTSHF = 0x028e;

constexpr uint8_t STATUS_EOF = 0x40;
constexpr uint8_t STATUS_TIMEOUT = 0x02;

// Longest time between two pictures of a rift
constexpr double RIFT_TIMEOUT = 0.6;
constexpr double OTHER_TIMEOUT = 1.0;

constexpr uint8_t OPCODE_RTS = 0x60;
constexpr uint8_t OPCODE_JMP = 0x4c;
constexpr uint8_t ERROR_FILE_NOT_FOUND = 4;
constexpr uint8_t COMMAND_CHANNEL = 15;

bool is_disk_trap(uint16_t addr)
{
  switch (addr) {
    case TRAP_TKSA:
    case TRAP_ACPTR:
    case TRAP_CLOSE_SERIAL:
    case TRAP_TALK:
    case TRAP_OPEN:
    case TRAP_CLOSE:
    case TRAP_LOAD:
    case TRAP_SAVE:
      return true;
    default:
      return false;
  }
}

bool is_builtin_trap(uint16_t addr)
{
  switch (addr) {
    case TRAP_INIT:
    case TRAP_CLRSCR:
    case TRAP_SCNKEY:
    case TRAP_SETMSG:
    case TRAP_SETLFS:
    case TRAP_SETNAM:
    case TRAP_CHKOUT:
    case TRAP_CLRCHN:
    case TRAP_CHROUT:
    case TRAP_GETIN:
    case TRAP_CLALL:
      return true;
    default:
      return false;
  }
}

void write_bytes(Bytes& rom, uint16_t base, uint16_t addr, std::initializer_list<uint8_t> code)
{
  std::copy(code.begin(), code.end(), rom.begin() + (addr - base));
}

void write_word(Bytes& rom, uint16_t base, uint16_t addr, uint16_t value)
{
  rom[addr - base] = static_cast<uint8_t>(value);
  rom[addr - base + 1] = static_cast<uint8_t>(value >> 8);
}

void clear_screen(c64_t& sys)
{
  uint8_t const color = sys.ram[ZP_COLOR];
  for (uint16_t i = 0; i < 40 * 25; ++i) {
    sys.ram[0x0400 + i] = 0x20;
    sys.color_ram[i] = color;
  }
  sys.ram[ZP_TBLX] = 0;
  sys.ram[ZP_PNTR] = 0;
}

void init_kernal_state(c64_t& sys)
{
  auto& ram = sys.ram;
  std::copy_n(sys.rom_kernal + (BUILTIN_VECTOR_TABLE - 0xe000), 32, ram + 0x0314);
  ram[0x2b] = 0x01;
  ram[0x2c] = 0x08;
  ram[0x37] = 0x00;
  ram[0x38] = 0xa0;
  ram[ZP_STKEY] = 0xff;
  ram[ZP_DFLTN] = 0;
  ram[ZP_DFLTO] = 3;
  ram[ZP_LSTX] = 0x40;
  ram[ZP_NDX] = 0;
  ram[ZP_SFDX] = 0x40;
  ram[0x0281] = 0x00;
  ram[0x0282] = 0x08;
  ram[0x0283] = 0x00;
  ram[0x0284] = 0xa0;
  ram[ZP_COLOR] = 14;
  ram[ZP_HIBASE] = 0x04;
  ram[ZP_XMAX] = 10;
  ram[ZP_RPTFLG] = 0;
  ram[ZP_KOUNT] = 1;
  ram[ZP_DELAY] = 16;
  ram[ZP_SHFLAG] = 0;
  ram[ZP_LSTSHF] = 0;
}

void scan_keyboard(c64_t& sys)
{
  auto& ram = sys.ram;
  // Advance 24-bit big-endian jiffy clock (wraps at 24 hours at 60 Hz)
  uint32_t jiffies = (uint32_t{ram[ZP_TIME]} << 16) | (uint32_t{ram[ZP_TIME + 1]} << 8) |
                     uint32_t{ram[ZP_TIME + 2]};
  jiffies = (jiffies + 1) % 0x4f1a00u;
  ram[ZP_TIME] = static_cast<uint8_t>(jiffies >> 16);
  ram[ZP_TIME + 1] = static_cast<uint8_t>(jiffies >> 8);
  ram[ZP_TIME + 2] = static_cast<uint8_t>(jiffies);

  auto const pressed = [&](int col, int line) {
    return (sys.kbd.scanout_column_masks[line] & (1u << col)) != 0;
  };
  uint8_t const shflag = static_cast<uint8_t>(
    (pressed(7, 1) || pressed(4, 6) ? 1 : 0) | // Shift
    (pressed(5, 7) ? 2 : 0) |                  // C=
    (pressed(2, 7) ? 4 : 0));                  // Ctrl
  ram[ZP_LSTSHF] = ram[ZP_SHFLAG];
  ram[ZP_SHFLAG] = shflag;
  ram[ZP_STKEY] = pressed(7, 7) ? 0x7f : 0xff; // RUN/STOP

  uint8_t matrix = 0x40;
  for (int line = 0; line < 8 && matrix == 0x40; ++line) {
    for (int col = 0; col < 8; ++col) {
      if ((col == 7 && line == 1) || (col == 4 && line == 6) ||
          (col == 5 && line == 7) || (col == 2 && line == 7)) {
        continue; // modifiers
      }
      if (pressed(col, line)) {
        matrix = static_cast<uint8_t>(line * 8 + col);
        break;
      }
    }
  }
  uint8_t const prev = ram[ZP_LSTX];
  ram[ZP_SFDX] = matrix;
  ram[ZP_LSTX] = matrix;
  if (matrix != 0x40 && matrix != prev && ram[ZP_NDX] < ram[ZP_XMAX]) {
    for (auto const& key : sys.kbd.key_buffer) {
      if (key.mask != 0 && key.key > 0 && key.key < 0x100) {
        ram[ZP_KEYBUF + ram[ZP_NDX]++] = static_cast<uint8_t>(key.key);
        break;
      }
    }
  }
}

/** Parse the target address of a BASIC "SYS <decimal>" line at $0801. */
std::optional<uint16_t> parse_basic_sys(uint8_t const* ram)
{
  uint16_t addr = 0x0805; // skip next-line pointer and line number
  while (addr < 0x0840 && ram[addr] != 0) {
    if (ram[addr] == 0x9e) { // BASIC SYS token
      ++addr;
      while (addr < 0x0840 && (ram[addr] == ' ' || ram[addr] == '(')) {
        ++addr;
      }
      uint32_t value = 0;
      bool digits = false;
      while (addr < 0x0840 && ram[addr] >= '0' && ram[addr] <= '9') {
        value = value * 10 + (ram[addr] - '0');
        digits = true;
        ++addr;
      }
      if (digits && value <= 0xffff) {
        return static_cast<uint16_t>(value);
      }
      return std::nullopt;
    }
    ++addr;
  }
  return std::nullopt;
}

// The Eidolon loads with code that runs in the disk drive
constexpr uint16_t EIDOLON_BOOT_LOADER = 0x123d; // Y: number of the file

constexpr uint16_t EIDOLON_LOADER = 0x4c9d; // X, Y: name, $80: address

bool eidolon_loader(uint16_t addr, uint8_t const* ram)
{
  constexpr uint8_t BOOT_LOADER[] = {0x20, 0xe7, 0xff, 0xb9, 0x43, 0x13, 0x8d, 0x39, 0x12};
  constexpr uint8_t LOADER[] = {0x8e, 0x93, 0x4d, 0x8c, 0x94, 0x4d, 0xa5, 0x80};
  return (addr == EIDOLON_BOOT_LOADER &&
          std::equal(std::begin(BOOT_LOADER), std::end(BOOT_LOADER), ram + addr)) ||
         (addr == EIDOLON_LOADER && std::equal(std::begin(LOADER), std::end(LOADER), ram + addr));
}

Bytes load_rom(std::filesystem::path const& path, size_t size)
{
  Bytes data = read_file(path);
  if (data.size() != size) {
    throw std::runtime_error("unexpected ROM size: " + path.string());
  }
  return data;
}

/** At the begin of a saved state, followed by StateData, c64_t and the open file */
struct StateHeader
{
  char magic[8];
  uint32_t version; // of the emulator's memory layout
  uint32_t data_size;
  uint32_t file_size;
  uint32_t checksum; // of all that follows
  uint32_t rift;
  uint32_t game; // was always 0 before there was a second one
};
static_assert(sizeof(StateHeader) == Machine::STATE_HEADER_SIZE);

/** RiftFrame as it is in saved states. It must stay as it is, or old ones are lost. */
struct SavedFrame
{
  uint32_t serial;
  double time;
  double x, y, heading, height, tilt, roll;
  std::array<RiftObject, std::tuple_size_v<decltype(RiftView::objects)>> objects;
  bool robot_sprites;
  uint8_t ground_color;
  uint8_t ridge_color;
  bool beam;
};
static_assert(sizeof(RiftObject) == 48 && sizeof(SavedFrame) == 648);

SavedFrame to_saved(RiftFrame const& frame)
{
  RiftCamera const& camera = frame.view.camera;
  return {frame.serial,        frame.time,         camera.x,          camera.y,
          camera.heading,      camera.height,      camera.tilt,       camera.roll,
          frame.view.objects,  frame.robot_sprites, frame.ground_color, frame.ridge_color,
          frame.beam};
}

RiftFrame from_saved(SavedFrame const& saved, Game game)
{
  RiftFrame frame;
  frame.serial = saved.serial;
  frame.time = saved.time;
  frame.view.camera = {saved.x,    saved.y,    saved.heading,
                       saved.height, saved.tilt, saved.roll, view_window(game).lines};
  frame.view.objects = saved.objects;
  frame.robot_sprites = saved.robot_sprites;
  frame.ground_color = saved.ground_color;
  frame.ridge_color = saved.ridge_color;
  frame.beam = game == Game::FRACTALUS && saved.beam;
  return frame;
}

struct StateData
{
  RiftControls controls;
  SavedFrame rift;
  SavedFrame rift_pending;
  uint64_t ticks;
  uint64_t file_pos;
  uint16_t raster;
};
static_assert(std::is_trivially_copyable_v<StateData>);
static_assert(std::is_trivially_copyable_v<c64_t>);

constexpr char STATE_MAGIC[8] = {'K', 'R', 'S', 'T', 'A', 'T', 'E', '1'};
constexpr size_t STATE_DATA_SIZE = sizeof(StateData) + sizeof(c64_t);

uint32_t checksum(uint8_t const* data, size_t size)
{
  uint32_t hash = 0x811c9dc5; // FNV-1a
  for (size_t i = 0; i < size; ++i) {
    hash = (hash ^ data[i]) * 0x01000193;
  }
  return hash;
}

/** Write like the CPU does, but leave out the I/O chips */
void write_memory(c64_t& sys, uint16_t addr, uint8_t value)
{
  if (!sys.io_mapped || (addr & 0xf000) != 0xd000) {
    mem_wr(&sys.mem_cpu, addr, value);
  } else if (addr >= 0xd800 && addr < 0xdc00) {
    sys.color_ram[addr & 0x3ff] = value;
  }
}

} // namespace

Roms Roms::load(std::filesystem::path const& dir)
{
  return {load_rom(dir / "basic-901226-01.bin", 0x2000),
          load_rom(dir / "kernal-901227-03.bin", 0x2000),
          load_rom(dir / "chargen-901225-01.bin", 0x1000), false};
}

Roms Roms::builtin()
{
  Roms roms{Bytes(0x2000, OPCODE_RTS), Bytes(0x2000, OPCODE_RTS), Bytes(0x1000, 0), true};

  // IOINIT ($ff84 -> $e000): configure CIA-1, CIA-2 (VIC bank 0), VIC-II and SID
  // through the emulated hardware buses.
  write_bytes(roms.kernal, 0xe000, BUILTIN_IOINIT, {
    0xa9, 0xff, 0x8d, 0x02, 0xdc,                   // CIA-1 DDRA=$ff
    0xa9, 0x7f, 0x8d, 0x00, 0xdc,                   // CIA-1 PRA=$7f (last row scanned by SCNKEY, incl. SPACE)
    0xa9, 0x00, 0x8d, 0x03, 0xdc, 0x8d, 0x03, 0xdd, // CIA-1/2 DDRB=$00
    0xa9, 0x3f, 0x8d, 0x02, 0xdd,                   // CIA-2 DDRA=$3f
    0xa9, 0x97, 0x8d, 0x00, 0xdd,                   // CIA-2 PRA=$97 (VIC bank 0)
    0xa9, 0x25, 0x8d, 0x04, 0xdc,                   // CIA-1 TA lo=$25
    0xa9, 0x40, 0x8d, 0x05, 0xdc,                   // CIA-1 TA hi=$40 (~60 Hz PAL)
    0xa9, 0x81, 0x8d, 0x0d, 0xdc,                   // enable CIA-1 Timer A IRQ
    0xa9, 0x11, 0x8d, 0x0e, 0xdc,                   // start CIA-1 Timer A
    0xa9, 0x1b, 0x8d, 0x11, 0xd0,                   // VIC ctrl1
    0xa9, 0xc8, 0x8d, 0x16, 0xd0,                   // VIC ctrl2
    0xa9, 0x15, 0x8d, 0x18, 0xd0,                   // VIC mem ($0400/$1000)
    0xa9, 0x0e, 0x8d, 0x20, 0xd0,                   // border light blue
    0xa9, 0x06, 0x8d, 0x21, 0xd0,                   // background blue
    0xa9, 0x00, 0x8d, 0x18, 0xd4,                   // SID volume 0
    OPCODE_RTS,
  });
  write_bytes(roms.kernal, 0xe000, 0xfda3, {OPCODE_JMP, BUILTIN_IOINIT & 0xff, BUILTIN_IOINIT >> 8});
  write_bytes(roms.kernal, 0xe000, 0xff84, {OPCODE_JMP, BUILTIN_IOINIT & 0xff, BUILTIN_IOINIT >> 8});

  // Default IRQ handler ($ea31): scan keyboard (trapped at $ea87), ack CIA-1, RTI
  write_bytes(roms.kernal, 0xe000, BUILTIN_IRQ_DEFAULT, {
    0x20, TRAP_SCNKEY & 0xff, TRAP_SCNKEY >> 8,
    OPCODE_JMP, BUILTIN_IRQ_EXIT & 0xff, BUILTIN_IRQ_EXIT >> 8,
  });
  write_bytes(roms.kernal, 0xe000, BUILTIN_IRQ_EXIT, {
    0xad, 0x0d, 0xdc, // LDA $dc0d (ack CIA-1 IRQ)
  });
  write_bytes(roms.kernal, 0xe000, BUILTIN_IRQ_RESTORE, {
    0x68, 0xa8, 0x68, 0xaa, 0x68, 0x40, // PLA; TAY; PLA; TAX; PLA; RTI
  });

  // NMI stub ($fe47): RTI
  write_bytes(roms.kernal, 0xe000, BUILTIN_NMI, {0x40});

  // Hardware IRQ/BRK entry ($ff48)
  write_bytes(roms.kernal, 0xe000, BUILTIN_IRQ, {
    0x48, 0x8a, 0x48, 0x98, 0x48,       // PHA; TXA; PHA; TYA; PHA
    0xba, 0xbd, 0x04, 0x01,             // TSX; LDA $0104,X
    0x29, 0x10, 0xf0, 0x03,             // AND #$10; BEQ irq
    0x6c, 0x16, 0x03,                   // JMP ($0316)
    0x6c, 0x14, 0x03,                   // JMP ($0314)
  });

  // Default vector table ($fd30-$fd4f), copied to $0314-$0333
  uint16_t const vectors[16] = {
    BUILTIN_IRQ_DEFAULT, BUILTIN_IRQ_RESTORE, BUILTIN_NMI,
    BUILTIN_RTS, BUILTIN_RTS, BUILTIN_RTS, BUILTIN_RTS, BUILTIN_RTS,
    BUILTIN_RTS, BUILTIN_RTS, BUILTIN_RTS, BUILTIN_RTS, BUILTIN_RTS,
    BUILTIN_RTS, BUILTIN_RTS, BUILTIN_RTS,
  };
  for (uint16_t i = 0; i < 16; ++i) {
    write_word(roms.kernal, 0xe000, static_cast<uint16_t>(BUILTIN_VECTOR_TABLE + i * 2), vectors[i]);
  }

  // Reset routine ($fce2): init CPU port, chips, ZP/vectors and screen, then park
  // at BUILTIN_READY ($fcf9) where autostart() patches the jump target.
  write_bytes(roms.kernal, 0xe000, BUILTIN_RESET, {
    0x78, 0xd8, 0xa2, 0xff, 0x9a,                         // SEI; CLD; LDX #$ff; TXS
    0xa9, 0x37, 0x85, 0x01, 0xa9, 0x2f, 0x85, 0x00,       // PORT=$37, then DDR=$2f
    0x20, 0x84, 0xff,                                     // JSR IOINIT
    0x20, TRAP_INIT & 0xff, TRAP_INIT >> 8,               // JSR INIT
    0x20, TRAP_CLRSCR & 0xff, TRAP_CLRSCR >> 8,           // JSR CLRSCR
    0x58,                                                 // CLI
    OPCODE_JMP, BUILTIN_READY & 0xff, BUILTIN_READY >> 8, // patched by autostart()
  });

  // 6502 CPU vectors
  write_word(roms.kernal, 0xe000, 0xfffa, BUILTIN_NMI);
  write_word(roms.kernal, 0xe000, 0xfffc, BUILTIN_RESET);
  write_word(roms.kernal, 0xe000, 0xfffe, BUILTIN_IRQ);

  // Clean-room 8x8 glyphs for the 6 letters (E, N, P, R, S, T) read by
  // The Eidolon's intro screen from the lowercase/uppercase character bank.
  struct Glyph
  {
    uint16_t addr;
    uint8_t rows[8];
  };
  constexpr Glyph GLYPHS[] = {
    {0xda28, {0x7e, 0x60, 0x60, 0x7c, 0x60, 0x60, 0x7e, 0x00}}, // E
    {0xda70, {0x66, 0x76, 0x7e, 0x6e, 0x66, 0x66, 0x66, 0x00}}, // N
    {0xda80, {0x7c, 0x66, 0x66, 0x7c, 0x60, 0x60, 0x60, 0x00}}, // P
    {0xda90, {0x7c, 0x66, 0x66, 0x7c, 0x6c, 0x66, 0x66, 0x00}}, // R
    {0xda98, {0x3c, 0x66, 0x60, 0x3c, 0x06, 0x66, 0x3c, 0x00}}, // S
    {0xdaa0, {0x7e, 0x18, 0x18, 0x18, 0x18, 0x18, 0x18, 0x00}}, // T
  };
  for (auto const& glyph : GLYPHS) {
    std::copy(std::begin(glyph.rows), std::end(glyph.rows),
              roms.chargen.begin() + (glyph.addr - 0xd000));
  }
  return roms;
}

Machine::Machine(Roms const& roms, Drive drive, int sample_rate, AudioCallback audio)
  : m_drive(std::move(drive)), m_game(m_drive.game()), m_audio(std::move(audio)),
    m_sys(std::make_unique<c64_t>()), m_builtin_roms(roms.is_builtin)
{
  c64_desc_t desc{};
  desc.debug.callback.func = &Machine::on_tick;
  desc.debug.callback.user_data = this;
  desc.debug.stopped = &m_stopped;
  if (m_audio) {
    desc.audio.callback.func = &Machine::on_audio;
    desc.audio.callback.user_data = this;
  }
  desc.audio.sample_rate = sample_rate;
  desc.roms.chars = {const_cast<uint8_t*>(roms.chargen.data()), roms.chargen.size()};
  desc.roms.basic = {const_cast<uint8_t*>(roms.basic.data()), roms.basic.size()};
  desc.roms.kernal = {const_cast<uint8_t*>(roms.kernal.data()), roms.kernal.size()};
  c64_init(m_sys.get(), &desc);
}

void Machine::on_audio(float const* samples, int count, void* user_data)
{
  static_cast<Machine*>(user_data)->m_audio(samples, count);
}

void Machine::on_tick(void* user_data, uint64_t pins)
{
  auto& self = *static_cast<Machine*>(user_data);
  c64_t& sys = *self.m_sys;
  ++self.m_ticks;
  uint16_t const raster = sys.vic.rs.v_count;
  if (raster != self.m_raster) {
    self.m_raster = raster;
    if (raster == 0 && self.m_stop_at_frame) {
      self.m_frame_done = true;
      self.m_stopped = true;
    }
  }
  if (self.m_trace) {
    self.m_trace->tick(sys, pins);
  }
  if ((pins & (M6502_SYNC | M6502_RDY)) != M6502_SYNC) {
    return;
  }
  uint16_t const addr = M6502_GET_ADDR(pins);
  self.on_rift_instruction(addr);
  if (addr == self.m_break) {
    self.m_break_hit = true;
    self.m_stopped = true;
    return;
  }
  // A pending interrupt replaces this instruction and returns to it later,
  // wait for that second fetch to not do things twice.
  if ((sys.cpu.irq_pip & 0x400) || (sys.cpu.nmi_pip & 0xfc00)) {
    return;
  }
  if (self.m_game == Game::KORONIS_RIFT) {
    self.m_controls.on_instruction(addr, sys, self.m_head_aim, self.m_reverse);
  }
  if (self.m_game == Game::EIDOLON && eidolon_loader(addr, sys.ram)) {
    self.m_trap = addr;
    self.m_trapped = true;
    self.m_stopped = true;
    return;
  }
  if (self.m_builtin_roms && (addr == TRAP_BASIC_CLR || addr == TRAP_BASIC_RUN) &&
      (sys.cpu_port & (C64_CPUPORT_HIRAM | C64_CPUPORT_LORAM)) ==
        (C64_CPUPORT_HIRAM | C64_CPUPORT_LORAM)) {
    self.m_trap = addr;
    self.m_trapped = true;
    self.m_stopped = true;
    return;
  }
  if (addr < 0xe000 || (!is_disk_trap(addr) && !(self.m_builtin_roms && is_builtin_trap(addr)))) {
    return;
  }
  if (!(sys.cpu_port & C64_CPUPORT_HIRAM)) { // RAM under the KERNAL
    return;
  }
  self.m_trap = addr;
  self.m_trapped = true;
  self.m_stopped = true;
}

void Machine::on_rift_instruction(uint16_t addr)
{
  if (m_game == Game::EIDOLON) {
    on_eidolon_instruction(addr);
    return;
  }
  bool const is_fractalus = m_game == Game::FRACTALUS;
  bool const done = is_fractalus
                      ? addr == fractalus::FRAME_DONE_1 || addr == fractalus::FRAME_DONE_2
                      : addr == RIFT_FRAME_DONE;
  if (done && is_rift_code(memory())) {
    m_rift_pending = is_fractalus ? fractalus::read_frame(*m_sys, m_rift) : read_rift_frame(*m_sys);
    m_rift_pending.serial = m_rift.serial + 1;
  } else if (addr == (is_fractalus ? fractalus::FRAME_SHOWN : RIFT_FRAME_SHOWN)) {
    if (m_rift_pending.serial > m_rift.serial && is_rift_code(memory())) {
      m_rift = m_rift_pending;
      m_rift.time = time();
    }
  } else if (is_fractalus && addr == fractalus::FLY_DONE && m_rift.serial != 0 &&
             is_rift_code(memory()) && fractalus::is_live_flight(m_sys->ram)) {
    m_fractalus_live = m_rift;
    m_fractalus_live.view.camera = fractalus::read_live_camera(m_sys->ram, m_rift.view.camera);
    m_fractalus_live.serial = 0x80000000u | ++m_live_serial;
    m_fractalus_live.time = time();
  }
}

RiftFrame const& Machine::flight_frame() const
{
  if (m_game == Game::FRACTALUS && m_fractalus_live.serial != 0 &&
      fractalus::is_live_flight(m_sys->ram)) {
    return m_fractalus_live;
  }
  return m_rift;
}

void Machine::on_eidolon_instruction(uint16_t addr)
{
  uint8_t const* const ram = m_sys->ram;
  if (addr == eidolon::FRAME_DONE_1 || addr == eidolon::FRAME_DONE_2) {
    if (eidolon::is_code(ram) && eidolon::is_play(ram)) {
      m_artist.finish(ram);
      m_rift_pending = eidolon::read_frame(*m_sys);
      m_rift_pending.serial = m_rift.serial + 1;
    }
  } else if (addr == eidolon::FRAME_SHOWN) {
    if (m_rift_pending.serial > m_rift.serial && eidolon::is_code(ram)) {
      m_artist.show();
      m_rift = m_rift_pending;
      m_rift.time = time();
    }
  } else if (addr == eidolon::SET_ROCK_COLOR) {
    m_previous_rock = eidolon::rock_color(ram);
  } else {
    m_artist.on_instruction(addr, *m_sys);
  }
}

std::string Machine::file_name() const
{
  auto const& ram = m_sys->ram;
  uint16_t const ptr = static_cast<uint16_t>(ram[ZP_NAME_PTR] | ram[ZP_NAME_PTR + 1] << 8);
  std::string name;
  for (int i = 0; i < ram[ZP_NAME_LEN]; ++i) {
    name += static_cast<char>(ram[static_cast<uint16_t>(ptr + i)]);
  }
  return name;
}

bool Machine::load_file(std::string const& name, std::optional<uint16_t> address)
{
  auto const data = m_drive.load(name);
  bool const ok = data && data->size() >= 2;
  if (ok) {
    auto addr = address.value_or(static_cast<uint16_t>((*data)[0] | (*data)[1] << 8));
    for (size_t i = 2; i < data->size(); ++i, ++addr) {
      write_memory(*m_sys, addr, (*data)[i]);
    }
  }
  if (m_verbose) {
    fprintf(stderr, "disk: load \"%s\": %s\n", name.c_str(), ok ? "ok" : "not found");
  }
  return ok;
}

void Machine::handle_trap()
{
  auto& cpu = m_sys->cpu;
  auto& ram = m_sys->ram;
  bool ok = true;

  switch (m_trap) {
    case TRAP_OPEN: {
      std::string const name = file_name();
      ram[ZP_STATUS] = 0;
      if ((ram[ZP_SECONDARY] & 0x0f) == COMMAND_CHANNEL) {
        m_drive.command(name);
      } else {
        ok = m_drive.open(name);
        // The rifts are RA. to RT.
        if (ok && name.size() >= 3 && name[0] == 'R' && name[1] >= 'A' && name[1] <= 'T' &&
            name[2] == '.') {
          m_rift_number = name[1] - 'A' + 1;
        }
      }
      if (m_verbose) {
        fprintf(stderr, "disk: open \"%s\",%d,%d: %s\n", name.c_str(), ram[ZP_DEVICE],
                ram[ZP_SECONDARY] & 0x0f, ok ? "ok" : "not found");
      }
      break;
    }

    case TRAP_ACPTR: {
      auto const result = m_drive.read();
      cpu.A = result.value;
      ram[ZP_STATUS] |= static_cast<uint8_t>((result.eof ? STATUS_EOF : 0) |
                                             (result.error ? STATUS_TIMEOUT : 0));
      break;
    }

    case TRAP_CLOSE:
      m_drive.close();
      break;

    case TRAP_LOAD: {
      // A: 0 to load, else verify, X/Y: address if the secondary address is 0
      std::string const name = file_name();
      auto const data = m_drive.load(name);
      ok = data && data->size() >= 2;
      if (ok) {
        auto addr = static_cast<uint16_t>(ram[ZP_SECONDARY] ? (*data)[0] | (*data)[1] << 8
                                                            : cpu.X | cpu.Y << 8);
        for (size_t i = 2; i < data->size(); ++i, ++addr) {
          if (cpu.A == 0) {
            write_memory(*m_sys, addr, (*data)[i]);
          }
        }
        cpu.X = ram[ZP_LOAD_END] = static_cast<uint8_t>(addr);
        cpu.Y = ram[ZP_LOAD_END + 1] = static_cast<uint8_t>(addr >> 8);
      }
      ram[ZP_STATUS] = ok ? STATUS_EOF : STATUS_TIMEOUT;
      if (m_verbose) {
        fprintf(stderr, "disk: load \"%s\",%d,%d: %s\n", name.c_str(), ram[ZP_DEVICE],
                ram[ZP_SECONDARY], ok ? "ok" : "not found");
      }
      break;
    }

    case TRAP_SAVE: {
      // A: zero page address of the start pointer, X/Y: end address
      uint16_t const start = static_cast<uint16_t>(ram[cpu.A] | ram[(cpu.A + 1) & 0xff] << 8);
      uint16_t const end = static_cast<uint16_t>(cpu.X | cpu.Y << 8);
      Bytes data{static_cast<uint8_t>(start), static_cast<uint8_t>(start >> 8)};
      for (uint16_t addr = start; addr < end; ++addr) {
        data.push_back(mem_rd(&m_sys->mem_cpu, addr));
      }
      std::string const name = file_name();
      ok = m_drive.save(name, data);
      ram[ZP_STATUS] = 0;
      if (m_verbose) {
        fprintf(stderr, "disk: save \"%s\" %04x-%04x: %s\n", name.c_str(), start, end,
                ok ? "ok" : "failed");
      }
      break;
    }

    case EIDOLON_BOOT_LOADER: {
      constexpr char const* FILES[] = {"ACTPRE", "LOGO", "ACTIVISION"};
      ok = cpu.Y < std::size(FILES) && load_file(FILES[cpu.Y]);
      break;
    }

    case EIDOLON_LOADER:
      ok = load_file({static_cast<char>(cpu.X), static_cast<char>(cpu.Y)},
                     static_cast<uint16_t>(ram[0x80] | ram[0x81] << 8));
      break;

    case TRAP_INIT:
      init_kernal_state(*m_sys);
      break;

    case TRAP_CLRSCR:
      clear_screen(*m_sys);
      break;

    case TRAP_SCNKEY:
      scan_keyboard(*m_sys);
      break;

    case TRAP_SETMSG:
      ram[ZP_MSGFLG] = cpu.A;
      break;

    case TRAP_SETLFS:
      ram[ZP_LFN] = cpu.A;
      ram[ZP_DEVICE] = cpu.X;
      ram[ZP_SECONDARY] = cpu.Y;
      break;

    case TRAP_SETNAM:
      ram[ZP_NAME_LEN] = cpu.A;
      ram[ZP_NAME_PTR] = cpu.X;
      ram[ZP_NAME_PTR + 1] = cpu.Y;
      break;

    case TRAP_CHROUT:
      if (cpu.A == 0x93) { // CLR/HOME
        clear_screen(*m_sys);
      }
      break;

    case TRAP_GETIN:
      if (ram[ZP_NDX] > 0) {
        cpu.A = ram[ZP_KEYBUF];
        for (int i = 1; i < ram[ZP_NDX]; ++i) {
          ram[ZP_KEYBUF + i - 1] = ram[ZP_KEYBUF + i];
        }
        --ram[ZP_NDX];
      } else {
        cpu.A = 0;
      }
      break;

    case TRAP_CLRCHN:
      ram[ZP_DFLTN] = 0;
      ram[ZP_DFLTO] = 3;
      break;

    case TRAP_CLALL:
      m_drive.close();
      ram[ZP_OPEN_FILES] = 0;
      ram[ZP_DFLTN] = 0;
      ram[ZP_DFLTO] = 3;
      break;

    case TRAP_BASIC_RUN:
      if (auto const entry = parse_basic_sys(ram)) {
        ram[0x39] = ram[0x0803];
        ram[0x3a] = ram[0x0804];
        m_sys->rom_basic[TRAP_BASIC_RUN - 0xa000] = OPCODE_JMP;
        m_sys->rom_basic[TRAP_BASIC_RUN - 0xa000 + 1] = static_cast<uint8_t>(*entry);
        m_sys->rom_basic[TRAP_BASIC_RUN - 0xa000 + 2] = static_cast<uint8_t>(*entry >> 8);
        M6502_SET_DATA(m_sys->pins, OPCODE_JMP);
        return;
      }
      break;

    case TRAP_BASIC_CLR:
    case TRAP_CHKOUT:
    default: // bus handshakes, nothing to do
      break;
  }

  if (ok) {
    cpu.P &= static_cast<uint8_t>(~M6502_CF);
  } else {
    cpu.P |= M6502_CF;
    cpu.A = ERROR_FILE_NOT_FOUND;
  }

  // The CPU is about to decode the byte on the data bus
  M6502_SET_DATA(m_sys->pins, OPCODE_RTS);
}

void Machine::run(double seconds)
{
  // c64_exec() only takes whole microseconds, carry over the rest.
  m_debt_us += seconds * 1'000'000;
  while (m_debt_us >= 2) {
    auto const slice = static_cast<uint32_t>(std::min(m_debt_us, 20'000.0));
    uint64_t const before = m_ticks;
    c64_exec(m_sys.get(), slice);
    bool const early = m_stopped;
    if (m_stopped) {
      m_stopped = false;
      if (m_trapped) {
        m_trapped = false;
        handle_trap();
      }
      if (m_break_hit || m_frame_done) {
        m_debt_us -= slice;
        return;
      }
    }
    m_debt_us -= early ? std::max(1.0, static_cast<double>(m_ticks - before) * 1'000'000.0 /
                                         C64_FREQUENCY)
                       : slice;
  }
}

void Machine::run_frame()
{
  m_stop_at_frame = true;
  run(0.04); // two frames, always ends early
  m_stop_at_frame = false;
  m_frame_done = false;
  m_debt_us = 0;
}

// The other games change them at any time, also in the middle of a flash
uint8_t Machine::ground_color() const
{
  switch (m_game) {
  case Game::FRACTALUS: return fractalus::ground_color(m_sys->ram);
  case Game::EIDOLON: return eidolon::rock_color(m_sys->ram);
  case Game::KORONIS_RIFT: break;
  }
  return m_rift.ground_color;
}

uint8_t Machine::ridge_color() const
{
  return m_game == Game::FRACTALUS ? fractalus::ridge_color(m_sys->ram) : m_rift.ridge_color;
}

bool Machine::in_rift() const
{
  bool const is_fractalus = m_game == Game::FRACTALUS;
  if ((is_fractalus && !fractalus::is_flight(m_sys->ram)) ||
      (m_game == Game::EIDOLON && !eidolon::is_play(m_sys->ram))) {
    return false;
  }
  double const timeout = m_game == Game::KORONIS_RIFT ? RIFT_TIMEOUT : OTHER_TIMEOUT;
  return m_rift.serial != 0 && is_rift_code(memory()) &&
         (time() - m_rift.time < timeout || is_rift_paused(memory()));
}

bool Machine::run_until(uint16_t addr, double seconds)
{
  m_break = addr;
  m_break_hit = false;
  run(seconds);
  bool const hit = m_break_hit;
  m_break = -1;
  m_break_hit = false;
  m_debt_us = 0;
  return hit;
}

void Machine::autostart()
{
  auto prg = m_drive.load(info(m_game).program);
  if (!prg) {
    throw std::runtime_error("program not found: " + std::string(info(m_game).program));
  }
  if (m_builtin_roms) {
    // Match the C64 power-on RAM test (RAMTAS) by clearing zero page and system RAM.
    std::fill(m_sys->ram + 0x0002, m_sys->ram + 0x0100, uint8_t{0});
    std::fill(m_sys->ram + 0x0200, m_sys->ram + 0x0400, uint8_t{0});
    if (!run_until(BUILTIN_READY, 0.1)) {
      throw std::runtime_error("built-in reset did not finish");
    }
    c64_quickload(m_sys.get(), {prg->data(), prg->size()});
    m_sys->ram[ZP_DEVICE] = 8;
    uint16_t entry = 0;
    if (m_game == Game::EIDOLON) {
      // The file replaces the vector that BASIC uses when LOAD is done
      entry = static_cast<uint16_t>(m_sys->ram[0x0302] | m_sys->ram[0x0303] << 8);
    } else if (auto const sys_addr = parse_basic_sys(m_sys->ram)) {
      // C64 crunchers often store their target address in the BASIC line number (CURLIN, $39/$3a).
      m_sys->ram[0x39] = m_sys->ram[0x0803];
      m_sys->ram[0x3a] = m_sys->ram[0x0804];
      entry = *sys_addr;
    } else {
      throw std::runtime_error("cannot find SYS entry address in " +
                               std::string(info(m_game).program));
    }
    m_sys->rom_kernal[BUILTIN_READY - 0xe000 + 1] = static_cast<uint8_t>(entry);
    m_sys->rom_kernal[BUILTIN_READY - 0xe000 + 2] = static_cast<uint8_t>(entry >> 8);
    return;
  }
  run(3.0);
  c64_quickload(m_sys.get(), {prg->data(), prg->size()});
  m_sys->ram[ZP_DEVICE] = 8;
  if (m_game == Game::EIDOLON) {
    // The file replaces the vector that BASIC uses when LOAD is done
    c64_basic_syscall(m_sys.get(), static_cast<uint16_t>(m_sys->ram[0x0302] | m_sys->ram[0x0303] << 8));
  } else {
    c64_basic_run(m_sys.get());
  }
}

uint8_t Machine::set_pad(PadState const& pad)
{
  if (m_game == Game::KORONIS_RIFT) {
    return m_controls.set_pad(pad, m_sys->ram);
  }
  auto const input = m_game == Game::EIDOLON
                       ? m_eidolon_controls.update(pad, m_sys->ram)
                       : m_fractalus_controls.update(pad, in_rift());
  for (int const key : m_pad_keys) {
    if (std::find(input.keys.begin(), input.keys.end(), key) == input.keys.end()) {
      key_up(key);
    }
  }
  for (int const key : input.keys) {
    if (std::find(m_pad_keys.begin(), m_pad_keys.end(), key) == m_pad_keys.end()) {
      key_down(key);
    }
  }
  m_pad_keys = input.keys;
  return input.joystick;
}

void Machine::release_pad_keys()
{
  for (int const key : std::exchange(m_pad_keys, {})) {
    key_up(key);
  }
}

void Machine::tap_key(int key)
{
  key_down(key);
  run(0.4);
  key_up(key);
}

void Machine::skip_intro()
{
  if (m_game == Game::FRACTALUS) { // there is only the loading picture
    run(18);
    return;
  }
  if (m_game == Game::EIDOLON) { // loading picture and logo
    run(20);
    return;
  }
  run(14);
  tap_key(C64_KEY_SPACE); // crack intro
  run(7);
  tap_key(C64_KEY_STOP); // documentation
  run(5);
  for (int i = 0; i < 5; ++i) { // trainer questions
    tap_key('N');
    run(1);
  }
}

Bytes Machine::save_state() const
{
  auto sys = std::make_unique<c64_t>();
  uint32_t const version = c64_save_snapshot(m_sys.get(), sys.get());
  std::fill(std::begin(sys->rom_char), std::end(sys->rom_char), uint8_t{0});
  std::fill(std::begin(sys->rom_basic), std::end(sys->rom_basic), uint8_t{0});
  std::fill(std::begin(sys->rom_kernal), std::end(sys->rom_kernal), uint8_t{0});

  StateData const state{m_controls, to_saved(m_rift), to_saved(m_rift_pending), m_ticks,
                        m_drive.open_pos(), m_raster};
  Bytes const& file = m_drive.open_file();

  Bytes data(sizeof(StateHeader) + STATE_DATA_SIZE + file.size());
  uint8_t* const body = data.data() + sizeof(StateHeader);
  std::memcpy(body, &state, sizeof(state));
  std::memcpy(body + sizeof(state), sys.get(), sizeof(c64_t));
  std::copy(file.begin(), file.end(), body + STATE_DATA_SIZE);

  StateHeader header{};
  std::copy(std::begin(STATE_MAGIC), std::end(STATE_MAGIC), header.magic);
  header.version = version;
  header.data_size = STATE_DATA_SIZE;
  header.file_size = static_cast<uint32_t>(file.size());
  header.checksum = checksum(body, data.size() - sizeof(StateHeader));
  int const place = m_game == Game::FRACTALUS ? fractalus::level(m_sys->ram)
                    : m_game == Game::EIDOLON && eidolon::is_code(m_sys->ram)
                      ? eidolon::level(m_sys->ram)
                      : m_rift_number;
  header.rift = static_cast<uint32_t>(place);
  header.game = static_cast<uint32_t>(m_game);
  std::memcpy(data.data(), &header, sizeof(header));
  return data;
}

std::optional<int> Machine::state_rift(Bytes const& data)
{
  StateHeader header;
  if (data.size() < sizeof(header)) {
    return std::nullopt;
  }
  std::memcpy(&header, data.data(), sizeof(header));
  if (!std::equal(std::begin(header.magic), std::end(header.magic), std::begin(STATE_MAGIC)) ||
      header.version != C64_SNAPSHOT_VERSION ||
      header.data_size != STATE_DATA_SIZE || header.game >= GAME_COUNT ||
      header.rift > (header.game == 0 ? 20u : 255u)) {
    return std::nullopt;
  }
  return static_cast<int>(header.rift);
}

Game Machine::state_game(Bytes const& data)
{
  StateHeader header{};
  std::memcpy(&header, data.data(), std::min(data.size(), sizeof(header)));
  return static_cast<Game>(header.game);
}

void Machine::load_state(Bytes const& data)
{
  auto const rift = state_rift(data);
  if (!rift) {
    throw std::runtime_error("This savegame is from another version");
  }
  if (state_game(data) != m_game) {
    throw std::runtime_error("This savegame is from another game");
  }
  StateHeader header;
  std::memcpy(&header, data.data(), sizeof(header));
  uint8_t const* const body = data.data() + sizeof(header);
  size_t const size = data.size() - sizeof(header);
  if (size != STATE_DATA_SIZE + header.file_size || checksum(body, size) != header.checksum) {
    throw std::runtime_error("This savegame is damaged");
  }

  StateData state;
  std::memcpy(static_cast<void*>(&state), body, sizeof(state));
  auto sys = std::make_unique<c64_t>();
  std::memcpy(sys.get(), body + sizeof(state), sizeof(c64_t));
  std::copy(std::begin(m_sys->rom_char), std::end(m_sys->rom_char), sys->rom_char);
  std::copy(std::begin(m_sys->rom_basic), std::end(m_sys->rom_basic), sys->rom_basic);
  std::copy(std::begin(m_sys->rom_kernal), std::end(m_sys->rom_kernal), sys->rom_kernal);
  // What was pressed back then is not now
  sys->kbd = m_sys->kbd;
  sys->joy_joy1_mask = sys->joy_joy2_mask = 0;
  if (!c64_load_snapshot(m_sys.get(), header.version, sys.get())) {
    throw std::runtime_error("This savegame is from another version");
  }

  m_controls = state.controls;
  m_rift = from_saved(state.rift, m_game);
  m_rift_pending = from_saved(state.rift_pending, m_game);
  m_fractalus_live = {};
  m_rift_number = *rift;
  m_artist.reset();
  m_previous_rock.reset();
  m_ticks = state.ticks;
  m_raster = state.raster;
  m_debt_us = 0;
  m_drive.restore(Bytes(body + STATE_DATA_SIZE, body + size), state.file_pos);
}

int Machine::width() const
{
  return c64_display_info(m_sys.get()).screen.width;
}

int Machine::height() const
{
  return c64_display_info(m_sys.get()).screen.height;
}

uint32_t const* Machine::palette() const
{
  return static_cast<uint32_t const*>(c64_display_info(m_sys.get()).palette.ptr);
}

void Machine::render_indexed(std::vector<uint8_t>& pixels) const
{
  auto const info = c64_display_info(m_sys.get());
  pixels.resize(static_cast<size_t>(info.screen.width * info.screen.height));
  for (int y = 0; y < info.screen.height; ++y) {
    uint8_t const* line =
      m_sys->fb + (info.screen.y + y) * info.frame.dim.width + info.screen.x;
    std::copy_n(line, info.screen.width, pixels.data() + y * info.screen.width);
  }
}

void Machine::render(std::vector<uint32_t>& pixels) const
{
  auto const info = c64_display_info(m_sys.get());
  auto const* palette = static_cast<uint32_t const*>(info.palette.ptr);
  pixels.resize(static_cast<size_t>(info.screen.width * info.screen.height));
  auto* out = pixels.data();
  for (int y = 0; y < info.screen.height; ++y) {
    uint8_t const* line =
      m_sys->fb + (info.screen.y + y) * info.frame.dim.width + info.screen.x;
    for (int x = 0; x < info.screen.width; ++x) {
      *out++ = palette[line[x] & 15];
    }
  }
}
