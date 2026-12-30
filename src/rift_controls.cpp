// SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "rift_controls.hpp"

#include <algorithm>
#include <cmath>

#include "rift.hpp"

namespace {

constexpr uint16_t TICK_AIM = 0x22e9;    // before the automatic aiming
constexpr uint16_t TICK_CURSOR = 0x22ec; // before the joystick moves the crosshair
constexpr uint16_t TICK_FIRE = 0x22ef;   // before the fire button
constexpr uint16_t TICK_DONE = 0x22f2;

constexpr uint16_t HULK_ACTIVE = 0xf90a;
constexpr uint16_t HULK_DISTANCE = 0xf933; // 1/256 cells
constexpr uint16_t HULK_DISTANCE_CELLS = 0xf937;
constexpr uint16_t HULK_BEARING = 0xf93b;
constexpr uint16_t HULK_EXPLOSION = 0xf979;
constexpr uint16_t SLOPE = 0xfb77; // signed, negative if it goes up ahead
constexpr uint16_t ROVER = 0xfe9a;  // X and Y, two bytes each
constexpr uint16_t CAMERA = 0xfea3; // same format
constexpr uint16_t CAMERA_HEIGHT = 0xfea8;
constexpr uint16_t BEHIND = 0xfec7; // a point close behind the camera, same format
constexpr uint16_t CAMERA_ABOVE_GROUND = 0xfecf;
constexpr uint16_t VIEW_HEADING = 0xfef3;
constexpr uint16_t BUTTON_COLORS = 0x255a; // addresses in the color RAM
constexpr uint16_t DRIVING = 0xfe8d; // negative: backwards, the game never uses that
constexpr uint16_t FIRE_LATCH = 0xfe8e; // 0xff if fire was not pressed
constexpr uint16_t TURN = 0xfe92;
constexpr uint16_t SPEED = 0xfe94;
constexpr uint16_t JOYSTICK = 0xfeba; // 0 is pressed
constexpr uint16_t TURN_RATE = 0xfebb;
constexpr uint16_t CROSSHAIR_X = 0xfee1;
constexpr uint16_t CROSSHAIR_Y = 0xfee2;
constexpr uint16_t CROSSHAIR_SPEED_X = 0xfee3;
constexpr uint16_t CROSSHAIR_SPEED_Y = 0xfee4;
constexpr uint16_t CURSOR_MODE = 0xfee7;
constexpr uint16_t UPPER_BUTTON = 0xfee8;
constexpr uint16_t LOWER_BUTTON = 0xfee9;
constexpr uint16_t UPPER_BUTTON_LAST = 0xfeea;
constexpr uint16_t LOWER_BUTTON_LAST = 0xfeeb;
constexpr uint16_t ENEMIES = 0xff21; // negative: message instead of the upper buttons
constexpr uint16_t GAME_OVER = 0xff09;
constexpr uint16_t BUSY = 0xff65;    // two bytes
constexpr uint16_t IN_SHIP = 0xffca;
constexpr uint16_t CALLING_SHIP = 0xffcb;

constexpr uint8_t MODE_CROSSHAIR = 0;
constexpr uint8_t MODE_LOWER = 1;
constexpr uint8_t MODE_UPPER = 0x80;

constexpr uint8_t BACKWARDS = 0xff;
constexpr float REVERSE_THRESHOLD = 0.25f; // of the stick, to not reverse when turning
constexpr int ACTION_TICKS = 25; // 0.5 seconds
constexpr int MIN_X = 0x30;
constexpr int MAX_X = 0xd0;
constexpr int MIN_Y = 0x05;
constexpr int MAX_Y = 0x5b;

bool has_upper_buttons(uint8_t const* ram)
{
  return !(ram[ENEMIES] & 0x80);
}

uint8_t direction_bits(float x, float y)
{
  uint8_t bits = 0;
  if (y > 0) { bits |= C64_JOYSTICK_UP; }
  if (y < 0) { bits |= C64_JOYSTICK_DOWN; }
  if (x < 0) { bits |= C64_JOYSTICK_LEFT; }
  if (x > 0) { bits |= C64_JOYSTICK_RIGHT; }
  return bits;
}

/** Digital direction, only if the stick is moved far enough */
float digital(float value)
{
  return std::abs(value) > 0.4f ? value : 0;
}

uint8_t move(uint8_t position, float amount, float& rest, int min, int max)
{
  float const target = static_cast<float>(position) + rest + amount;
  float const whole = std::floor(target);
  rest = target - whole;
  return static_cast<uint8_t>(std::clamp(static_cast<int>(whole), min, max));
}

int word(uint8_t const* ram, int addr)
{
  return ram[addr] | ram[addr + 1] << 8;
}

/** The game has a speed for the slope ahead, and has moved the rover back if it
    is on a mountain. Change both to the direction it drives to. */
void reverse_slope(c64_t& sys)
{
  constexpr int MOUNTAIN = 0x48;
  constexpr int STEEP = 0x1d; // the limit of the game in the other direction

  uint8_t* ram = sys.ram;
  m6502_set_x(&sys.cpu, static_cast<uint8_t>(-m6502_x(&sys.cpu)));
  int const height = static_cast<uint8_t>(ram[CAMERA_HEIGHT] - ram[CAMERA_ABOVE_GROUND]);
  if (height >= MOUNTAIN && static_cast<int8_t>(ram[SLOPE]) >= STEEP) {
    for (int i = 0; i < 4; i += 2) {
      int const ahead = 2 * word(ram, CAMERA + i) - word(ram, BEHIND + i);
      ram[ROVER + i] = static_cast<uint8_t>(ahead);
      ram[ROVER + i + 1] = static_cast<uint8_t>(ahead >> 8);
    }
  }
}

/** The check of the game at $35D3, but for a hulk behind the rover */
void reverse_obstacle(c64_t& sys)
{
  uint8_t const* ram = sys.ram;
  bool const near = ram[HULK_ACTIVE] && !ram[HULK_EXPLOSION] && !ram[HULK_DISTANCE_CELLS] &&
                    ram[HULK_DISTANCE] < 0xa0;
  bool const ahead =
    static_cast<uint8_t>(ram[VIEW_HEADING] - ram[HULK_BEARING] + 0x40) < 0x80;
  uint8_t const flags = m6502_p(&sys.cpu);
  m6502_set_p(&sys.cpu, static_cast<uint8_t>(near && !ahead ? flags | M6502_CF
                                                            : flags & ~M6502_CF));
}

} // namespace

RiftAim head_aim(vr::Eyes const& eyes)
{
  // The negative third row of each view is forward in seat space. Use the
  // bisector for canted displays. Like the crosshair, it is at infinity.
  auto const& left = eyes[0].view;
  auto const& right = eyes[1].view;
  double const x = -left[2] - right[2];
  double const y = -left[6] - right[6];
  // Keep the cursor at the edge when looking past the sides of the cockpit.
  double const depth = std::max(left[10] + right[10], 1e-6);

  // One step of the crosshair is two pixels across or one line up.
  double const column = 0x80 + (RIFT_FOCAL_PIXELS / 2) * x / depth;
  double const line = 0x30 + RIFT_FOCAL_LENGTH * y / depth;
  return {static_cast<uint8_t>(std::clamp<long>(std::lround(column), MIN_X, MAX_X)),
          static_cast<uint8_t>(std::clamp<long>(std::lround(line), MIN_Y, MAX_Y))};
}

bool PadState::idle() const
{
  return move_x == 0 && move_y == 0 && aim_x == 0 && aim_y == 0 && !up && !down && !left &&
         !right && !fire && !action;
}

bool RiftControls::is_driving(uint8_t const* ram) const
{
  // The ship expects the cursor to stay on the buttons
  return m_in_rift && is_rift_code(ram) && ram[IN_SHIP] == 0 && ram[CALLING_SHIP] == 0 &&
         ram[GAME_OVER] == 0;
}

uint8_t RiftControls::set_pad(PadState const& pad, uint8_t const* ram)
{
  m_pad = pad;
  if (m_released) {
    m_active = false; // the button colors are cleared at the next tick
  }
  if (!pad.idle()) {
    m_active = true;
    m_released = false;
  }

  if (is_driving(ram)) {
    return pad.fire ? C64_JOYSTICK_BTN : 0;
  }
  uint8_t bits = direction_bits(digital(pad.move_x), digital(pad.move_y)) |
                 direction_bits(digital(pad.aim_x), digital(pad.aim_y));
  if (pad.up) { bits |= C64_JOYSTICK_UP; }
  if (pad.down) { bits |= C64_JOYSTICK_DOWN; }
  if (pad.left) { bits |= C64_JOYSTICK_LEFT; }
  if (pad.right) { bits |= C64_JOYSTICK_RIGHT; }
  if (pad.fire || pad.action) { bits |= C64_JOYSTICK_BTN; }
  return bits;
}

bool RiftControls::wants_reverse(c64_t const& sys, bool head) const
{
  if (m_active) {
    return m_pad.move_y < -REVERSE_THRESHOLD;
  }
  // Moving the crosshair down stops the rover, so first it has to arrive there
  return (sys.joy_joy1_mask & C64_JOYSTICK_DOWN) && (head || sys.ram[CROSSHAIR_Y] <= MIN_Y);
}

void RiftControls::handle(uint16_t addr, c64_t& sys, std::optional<RiftAim> const& head,
                          bool reverse)
{
  uint8_t* ram = sys.ram;
  if (!is_driving(ram)) {
    m_previous = m_pad;
    m_action_ticks = 0;
    m_in_action = false;
    return;
  }
  reverse = reverse && wants_reverse(sys, head.has_value());
  if (addr == SLOPE_DONE || addr == OBSTACLE_DONE) {
    if (reverse) {
      addr == SLOPE_DONE ? reverse_slope(sys) : reverse_obstacle(sys);
    }
    return;
  }
  if (head && addr == DRAW_CROSSHAIR) {
    // After the joystick moves it, before the game sets the sprite registers
    // and uses the same position for firing.
    ram[CROSSHAIR_X] = head->x;
    ram[CROSSHAIR_Y] = head->y;
    ram[CROSSHAIR_SPEED_X] = 0;
    ram[CROSSHAIR_SPEED_Y] = 0;
    return;
  }
  if (!m_active) {
    if (head && addr == STEERING_DONE) {
      // The cursor keys drive instead of looking at an edge to steer.
      uint8_t const keys = sys.joy_joy1_mask;
      float const x = ((keys & C64_JOYSTICK_RIGHT) != 0) - ((keys & C64_JOYSTICK_LEFT) != 0);
      float const y = ((keys & C64_JOYSTICK_UP) != 0) - ((keys & C64_JOYSTICK_DOWN) != 0);
      steer(ram, x, y, reverse);
    } else if (addr == STEERING_DONE && reverse) {
      ram[DRIVING] = BACKWARDS;
    } else if (addr == STEERING_DONE && ram[DRIVING] == BACKWARDS) {
      ram[DRIVING] = 0; // forwards the game continues without a key
    }
    if (m_released && addr == TICK_AIM) {
      navigate(sys);
      m_released = false;
    }
    return;
  }

  switch (addr) {
  case STEERING_DONE:
    steer(ram, m_pad.move_x, m_pad.move_y, reverse);
    break;
  case TICK_AIM:
    navigate(sys);
    if (!head) {
      // Tells the automatic aiming to not interfere
      ram[JOYSTICK] &= static_cast<uint8_t>(~direction_bits(m_pad.aim_x, m_pad.aim_y));
    }
    break;
  case TICK_CURSOR:
    m_crosshair_x = ram[CROSSHAIR_X];
    m_crosshair_y = ram[CROSSHAIR_Y];
    break;
  case TICK_FIRE:
    if (!head) {
      aim(ram);
    }
    // Down and fire would switch to the buttons
    ram[JOYSTICK] |= 0x0f;
    begin_action(ram);
    break;
  case TICK_DONE:
    end_action(ram);
    break;
  default:
    break;
  }
}

void RiftControls::steer(uint8_t* ram, float x, float y, bool reverse) const
{
  // The game has set all this from the position of the crosshair
  float const amount = std::abs(x);
  int turn = static_cast<int>(std::lround(static_cast<float>(ram[TURN_RATE]) * amount));
  if (amount > 0) {
    turn = std::max(turn, 1);
  }
  ram[TURN] = static_cast<uint8_t>(x < 0 ? -turn : turn);

  // Full speed also when steering a bit
  float const speed = std::clamp((reverse ? -y : y) * 1.4f, 0.0f, 1.0f);
  ram[DRIVING] = reverse ? BACKWARDS : speed > 0 ? 1 : 0;
  ram[SPEED] = static_cast<uint8_t>(static_cast<float>(ram[SPEED]) * speed);
}

void RiftControls::navigate(c64_t& sys)
{
  uint8_t* ram = sys.ram;
  bool const upper_buttons = has_upper_buttons(ram);

  if (m_active) {
    // The rover stands still in the other modes
    ram[CURSOR_MODE] = MODE_CROSSHAIR;

    if (m_pad.up && !m_previous.up) { m_lower_row = false; }
    if (m_pad.down && !m_previous.down) { m_lower_row = true; }
    uint8_t& button = ram[m_lower_row ? LOWER_BUTTON : UPPER_BUTTON];
    int const last = ram[m_lower_row ? LOWER_BUTTON_LAST : UPPER_BUTTON_LAST];
    int const step = (m_pad.right && !m_previous.right) - (m_pad.left && !m_previous.left);
    button = static_cast<uint8_t>(std::clamp(button + step, 0, last));

    if (m_pad.action && !m_previous.action && (m_lower_row || upper_buttons)) {
      m_action_ticks = ACTION_TICKS;
    }
  }
  m_previous = m_pad;

  // The table has the low bytes of 6 lower buttons, then their high bytes, and
  // the same for 4 upper ones
  auto const set_color = [&](int table, int count, int index, int width, bool selected) {
    int const addr = ram[BUTTON_COLORS + table + index] |
                     ram[BUTTON_COLORS + table + count + index] << 8;
    for (int i = 0; i < width; ++i) {
      sys.color_ram[(addr + i) & 0x3ff] = selected ? 8 : 0;
    }
  };
  for (int i = 0; i < 6; ++i) {
    set_color(0, 6, i, 3, m_active && m_lower_row && i == ram[LOWER_BUTTON]);
  }
  for (int i = 0; i < 4; ++i) {
    set_color(12, 4, i, 2, m_active && !m_lower_row && upper_buttons && i == ram[UPPER_BUTTON]);
  }
}

void RiftControls::aim(uint8_t* ram)
{
  // Per tick, 50 per second.
  constexpr float SPEED_X = 4;
  constexpr float SPEED_Y = 2.5f;

  if (m_pad.aim_x != 0 || m_pad.aim_y != 0) {
    ram[CROSSHAIR_X] = move(m_crosshair_x, m_pad.aim_x * std::abs(m_pad.aim_x) * SPEED_X,
                            m_rest_x, MIN_X, MAX_X);
    ram[CROSSHAIR_Y] = move(m_crosshair_y, m_pad.aim_y * std::abs(m_pad.aim_y) * SPEED_Y,
                            m_rest_y, MIN_Y, MAX_Y);
    ram[CROSSHAIR_SPEED_X] = 0;
    ram[CROSSHAIR_SPEED_Y] = 0;
  } else if ((ram[JOYSTICK] & 0x0f) == 0x0f) {
    // The game moves it away from the borders to not steer
    ram[CROSSHAIR_X] = m_crosshair_x;
    ram[CROSSHAIR_Y] = m_crosshair_y;
  }
}

void RiftControls::begin_action(uint8_t* ram)
{
  if (m_action_ticks == 0) {
    return;
  }
  --m_action_ticks;
  if (ram[BUSY] || ram[BUSY + 1] || !(m_lower_row || has_upper_buttons(ram))) {
    return;
  }
  // The game sees a press of fire in the mode of the button, for this one call
  m_action_ticks = 0;
  m_in_action = true;
  m_fire_latch = ram[FIRE_LATCH];
  ram[FIRE_LATCH] = 0xff;
  ram[JOYSTICK] &= static_cast<uint8_t>(~C64_JOYSTICK_BTN);
  ram[CURSOR_MODE] = m_lower_row ? MODE_LOWER : MODE_UPPER;
}

void RiftControls::end_action(uint8_t* ram)
{
  if (m_in_action) {
    m_in_action = false;
    ram[FIRE_LATCH] = m_fire_latch;
    ram[CURSOR_MODE] = MODE_CROSSHAIR;
  }
}
