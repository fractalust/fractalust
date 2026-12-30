// SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "overlay.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <string>

#include "gl_api.hpp"

#include "renderer.hpp"

namespace {

// Glyphs in the texture, one below the other: ASCII, icons, a filled one
constexpr int GLYPH = 8;
constexpr int FIRST_ICON = 128;
constexpr int SOLID = FIRST_ICON + ICON_COUNT;
constexpr int GLYPH_COUNT = SOLID + 1;

constexpr std::array<float, 4> WHITE = {1, 1, 1, 1};
constexpr std::array<float, 4> TEXT = {0.75f, 0.78f, 0.85f, 1};
constexpr std::array<float, 4> HEADING = {0.93f, 0.95f, 0.45f, 1};
constexpr std::array<float, 4> SELECTED = {0.18f, 0.17f, 0.61f, 1};
constexpr std::array<float, 4> FRAME = {0.44f, 0.43f, 0.92f, 1};
constexpr std::array<float, 4> BACKGROUND = {0, 0, 0, 0.92f};
constexpr std::array<float, 4> SHADE = {0, 0, 0, 0.45f};
constexpr std::array<float, 4> LEGEND_SHADE = {0, 0, 0, 0.6f}; // in addition
constexpr std::array<float, 4> BLACK = {0, 0, 0, 1};
constexpr std::array<float, 4> BUTTON = {0.35f, 0.36f, 0.42f, 1};
constexpr std::array<float, 4> TRANSPARENT = {0, 0, 0, 0};

constexpr char VERTEX[] = R"(#version 330 core
layout(location = 0) in vec2 position; // pixels from the top left
layout(location = 1) in vec2 uv;
layout(location = 2) in vec4 tint;
uniform vec2 size;
out vec2 glyph;
out vec4 shade;
void main()
{
  glyph = uv;
  shade = tint;
  gl_Position = vec4(position.x / size.x * 2.0 - 1.0, 1.0 - position.y / size.y * 2.0, 0.0, 1.0);
}
)";

constexpr char FRAGMENT[] = R"(#version 330 core
uniform sampler2D glyphs;
in vec2 glyph;
in vec4 shade;
out vec4 color;
void main()
{
  color = vec4(shade.rgb, shade.a * texture(glyphs, glyph).r);
}
)";

constexpr int PAD_GLYPH = 11; // pixels

/** Rows of 5 pixels, highest bit of them is left */
using Letter = std::array<uint8_t, 7>;
constexpr Letter LETTER_L = {0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x1f};
constexpr Letter LETTER_R = {0x1e, 0x11, 0x11, 0x1e, 0x14, 0x12, 0x11};

struct FaceButton
{
  Letter letter;
  std::array<float, 4> color;
};

FaceButton face_button_info(SDL_GamepadButtonLabel label)
{
  switch (label) {
  case SDL_GAMEPAD_BUTTON_LABEL_A:
    return {{0x0e, 0x11, 0x11, 0x1f, 0x11, 0x11, 0x11}, {0.10f, 0.50f, 0.16f, 1}};
  case SDL_GAMEPAD_BUTTON_LABEL_B:
    return {{0x1e, 0x11, 0x11, 0x1e, 0x11, 0x11, 0x1e}, {0.70f, 0.14f, 0.12f, 1}};
  case SDL_GAMEPAD_BUTTON_LABEL_X:
    return {{0x11, 0x11, 0x0a, 0x04, 0x0a, 0x11, 0x11}, {0.12f, 0.34f, 0.78f, 1}};
  case SDL_GAMEPAD_BUTTON_LABEL_Y:
    return {{0x11, 0x11, 0x0a, 0x04, 0x04, 0x04, 0x04}, {0.66f, 0.48f, 0.05f, 1}};
  case SDL_GAMEPAD_BUTTON_LABEL_CROSS:
    return {{0x00, 0x11, 0x0a, 0x04, 0x0a, 0x11, 0x00}, {0.22f, 0.36f, 0.74f, 1}};
  case SDL_GAMEPAD_BUTTON_LABEL_CIRCLE:
    return {{0x00, 0x0e, 0x11, 0x11, 0x11, 0x0e, 0x00}, {0.70f, 0.16f, 0.18f, 1}};
  case SDL_GAMEPAD_BUTTON_LABEL_SQUARE:
    return {{0x00, 0x1f, 0x11, 0x11, 0x11, 0x1f, 0x00}, {0.66f, 0.28f, 0.54f, 1}};
  case SDL_GAMEPAD_BUTTON_LABEL_TRIANGLE:
    return {{0x00, 0x04, 0x0a, 0x0a, 0x11, 0x1f, 0x00}, {0.08f, 0.50f, 0.42f, 1}};
  default:
    return {{}, BUTTON};
  }
}

/** Screen code in the character set with lower case letters */
int screen_code(int c)
{
  if (c >= 'a' && c <= 'z') {
    return c - 'a' + 1;
  }
  bool const same = (c >= ' ' && c <= '?') || (c >= 'A' && c <= 'Z');
  return same ? c : ' ';
}

} // namespace

Overlay::Overlay()
{
  m_program = link_program(VERTEX, FRAGMENT);
  glGenTextures(1, &m_texture);
  glBindTexture(GL_TEXTURE_2D, m_texture);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

  glGenVertexArrays(1, &m_vao);
  glGenBuffers(1, &m_buffer);
  glBindVertexArray(m_vao);
  glBindBuffer(GL_ARRAY_BUFFER, m_buffer);
  auto const attribute = [](unsigned index, int count, size_t offset) {
    glVertexAttribPointer(index, count, GL_FLOAT, GL_FALSE, sizeof(Vertex),
                          reinterpret_cast<void const*>(offset));
    glEnableVertexAttribArray(index);
  };
  attribute(0, 2, offsetof(Vertex, x));
  attribute(1, 2, offsetof(Vertex, u));
  attribute(2, 4, offsetof(Vertex, r));
  glBindVertexArray(0);
}

Overlay::~Overlay()
{
  glDeleteFramebuffers(1, &m_framebuffer);
  glDeleteTextures(1, &m_target);
  glDeleteBuffers(1, &m_buffer);
  glDeleteVertexArrays(1, &m_vao);
  glDeleteTextures(1, &m_texture);
  glDeleteProgram(m_program);
}

void Overlay::update_texture(Machine const& machine)
{
  if (!m_icons) {
    Icons icons;
    if (read_icons(machine.sys().ram, icons)) {
      m_icons = icons;
    }
  }
  glBindTexture(GL_TEXTURE_2D, m_texture);
  if (m_texture_ready && m_texture_has_icons == m_icons.has_value()) {
    return;
  }

  std::vector<uint8_t> pixels(static_cast<size_t>(GLYPH_COUNT) * GLYPH * GLYPH);
  auto const set_glyph = [&](int glyph, uint8_t const* rows) {
    for (int y = 0; y < GLYPH; ++y) {
      for (int x = 0; x < GLYPH; ++x) {
        pixels[static_cast<size_t>((glyph * GLYPH + y) * GLYPH + x)] =
          rows[y] & 0x80 >> x ? 0xff : 0;
      }
    }
  };
  constexpr int LOWER_CASE_SET = 0x800;
  for (int c = 0; c < FIRST_ICON; ++c) {
    set_glyph(c, machine.sys().rom_char + LOWER_CASE_SET + screen_code(c) * GLYPH);
  }
  if (m_icons) {
    for (int i = 0; i < ICON_COUNT; ++i) {
      set_glyph(FIRST_ICON + i, (*m_icons)[static_cast<size_t>(i)].data());
    }
  }
  Icon solid;
  solid.fill(0xff);
  set_glyph(SOLID, solid.data());
  glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
  glTexImage2D(GL_TEXTURE_2D, 0, GL_R8, GLYPH, GLYPH_COUNT * GLYPH, 0, GL_RED, GL_UNSIGNED_BYTE,
               pixels.data());
  m_texture_ready = true;
  m_texture_has_icons = m_icons.has_value();
}

void Overlay::quad(int x, int y, int width, int height, int glyph, Color const& color)
{
  auto const x0 = static_cast<float>(x);
  auto const y0 = static_cast<float>(y);
  auto const x1 = static_cast<float>(x + width);
  auto const y1 = static_cast<float>(y + height);
  float const v0 = static_cast<float>(glyph) / GLYPH_COUNT;
  float const v1 = static_cast<float>(glyph + 1) / GLYPH_COUNT;
  auto const vertex = [&](float px, float py, float u, float v) {
    m_vertices.push_back({px, py, u, v, color[0], color[1], color[2], color[3]});
  };
  vertex(x0, y0, 0, v0);
  vertex(x1, y0, 1, v0);
  vertex(x0, y1, 0, v1);
  vertex(x1, y0, 1, v0);
  vertex(x1, y1, 1, v1);
  vertex(x0, y1, 0, v1);
}

void Overlay::rectangle(int x, int y, int width, int height, Color const& color)
{
  quad(x, y, width, height, SOLID, color);
}

void Overlay::text(int x, int y, int scale, std::string_view text, Color const& color)
{
  int const size = GLYPH * scale;
  for (char const c : text) {
    auto const code = static_cast<unsigned char>(c);
    if (code != ' ') {
      quad(x, y, size, size, code < FIRST_ICON ? code : '?', color);
    }
    x += size;
  }
}

int Overlay::legend(std::vector<LegendEntry> const& entries, Panel const& panel, int scale,
                    bool measure)
{
  int const size = GLYPH * scale;
  int const icon_size = 2 * size;
  int const line_height = size + scale;
  int y = panel.y;
  for (LegendEntry const& entry : entries) {
    bool const beside = entry.icons.size() == 1;
    int const x = panel.x + (beside ? icon_size + size : 0);
    // Headings are in capital letters
    bool const heading =
      entry.icons.empty() && std::none_of(entry.text.begin(), entry.text.end(), [](char c) {
        return c >= 'a' && c <= 'z';
      });
    if (heading && y != panel.y) {
      y += size;
    }
    if (!measure) {
      for (size_t i = 0; i < entry.icons.size(); ++i) {
        if (m_icons) {
          quad(panel.x + static_cast<int>(i) * (icon_size + scale * 2), y, icon_size, icon_size,
               FIRST_ICON + entry.icons[i], WHITE);
        }
      }
    }
    int const top = y;
    if (entry.icons.size() > 1) {
      y += icon_size + scale * 2;
    }
    for (std::string const& line : wrap_text(entry.text, (panel.x + panel.width - x) / size)) {
      if (!measure) {
        text(x, y, scale, line, heading ? HEADING : TEXT);
      }
      y += line_height;
    }
    if (beside) {
      y = std::max(y, top + icon_size);
    }
    y += size / 2;
  }
  return y - panel.y;
}

bool Overlay::legends(Panel const& left, Panel const& right, int height,
                      Color const& background)
{
  constexpr int MIN_COLUMNS = 17;
  // As large as possible, but not larger than the menu
  double const lines = m_game == Game::KORONIS_RIFT ? 540 : 360; // there is less text
  for (int scale = std::max(1, static_cast<int>(std::lround(height / lines))); scale > 0;
       --scale) {
    if (left.width >= MIN_COLUMNS * GLYPH * scale &&
        legend(systems_legend(m_game), left, scale, true) <= left.height &&
        legend(races_legend(m_game), right, scale, true) <= right.height) {
      for (Panel const& panel : {left, right}) {
        rectangle(panel.x, panel.y, panel.width, panel.height, background);
      }
      legend(systems_legend(m_game), left, scale, false);
      legend(races_legend(m_game), right, scale, false);
      return true;
    }
  }
  return false;
}

void Overlay::box(Panel const& panel, int scale)
{
  int const frame = scale * 2;
  rectangle(panel.x - frame, panel.y - frame, panel.width + frame * 2, panel.height + frame * 2,
            FRAME);
  rectangle(panel.x, panel.y, panel.width, panel.height, BLACK);
}

void Overlay::disc(int x, int y, int scale, int radius, Color const& color)
{
  constexpr int CENTER = PAD_GLYPH / 2;
  for (int dy = -radius; dy <= radius; ++dy) {
    // A bit larger than the radius to not end in a single pixel
    int const dx = static_cast<int>(std::sqrt(radius * radius + radius - 1 - dy * dy));
    rectangle(x + (CENTER - dx) * scale, y + (CENTER + dy) * scale, (2 * dx + 1) * scale, scale,
              color);
  }
}

void Overlay::letter(int x, int y, int scale, std::array<uint8_t, 7> const& rows,
                     Color const& color)
{
  for (int row = 0; row < 7; ++row) {
    for (int column = 0; column < 5; ++column) {
      if (rows[static_cast<size_t>(row)] & 0x10 >> column) {
        rectangle(x + (3 + column) * scale, y + (2 + row) * scale, scale, scale, color);
      }
    }
  }
}

int Overlay::face_button(int x, int y, int scale, SDL_GamepadButtonLabel label)
{
  FaceButton const info = face_button_info(label);
  disc(x, y, scale, 5, m_pad_labels.colored ? info.color : BUTTON);
  letter(x, y, scale, info.letter, WHITE);
  return PAD_GLYPH * scale;
}

int Overlay::stick(int x, int y, int scale, char side)
{
  disc(x, y, scale, 5, TEXT);
  disc(x, y, scale, 4, BLACK);
  letter(x, y, scale, side == 'L' ? LETTER_L : LETTER_R, WHITE);
  return PAD_GLYPH * scale;
}

int Overlay::dpad(int x, int y, int scale)
{
  rectangle(x + 4 * scale, y, 3 * scale, PAD_GLYPH * scale, TEXT);
  rectangle(x, y + 4 * scale, PAD_GLYPH * scale, 3 * scale, TEXT);
  return PAD_GLYPH * scale;
}

int Overlay::named_button(int x, int y, int scale, std::string_view name)
{
  int const width = static_cast<int>(name.size()) * GLYPH * scale + 3 * scale;
  int const height = PAD_GLYPH * scale;
  rectangle(x + scale, y, width - 2 * scale, height, BUTTON);
  rectangle(x, y + scale, width, height - 2 * scale, BUTTON);
  text(x + 2 * scale, y + 2 * scale, scale, name, WHITE);
  return width;
}

int Overlay::gamepad(Menu const& menu, int x, int y, int width, int scale, bool measure)
{
  int const size = GLYPH * scale;
  int const row = (PAD_GLYPH + 2) * scale;
  bool const fractalus = m_game == Game::FRACTALUS;
  bool const eidolon = m_game == Game::EIDOLON;
  int const rows =
    (fractalus ? 11 : eidolon ? 12 : 9) + (menu.settings().minimap != Minimap::OFF ? 1 : 0) + (menu.has_headset() ? 1 : 0);
  int const height = size * 3 + size / 2 + rows * row;
  if (measure) {
    return height;
  }

  box({x, y, width, height}, scale);
  y += size;
  int const left = x + size;
  text(left, y, scale, "GAMEPAD", HEADING);
  y += size + size / 2;
  // The text is behind the widest buttons, of 7 letters
  auto const line = [&](std::string_view description) {
    text(x + size * 9 + size / 2, y + 2 * scale, scale, description, TEXT);
    y += row;
  };
  int const gap = 2 * scale;

  stick(left, y, scale, 'L');
  line(fractalus ? "Fly" : "Drive and turn");
  stick(left, y, scale, 'R');
  line(fractalus ? "Up/down: thrust" : eidolon ? "Turn" : "Aim");
  int next = left + face_button(left, y, scale, m_pad_labels.south) + gap;
  named_button(next, y, scale, m_pad_labels.trigger);
  line(fractalus ? "Launch, shoot" : eidolon ? "Start, shoot" : "Shoot");
  if (fractalus) {
    for (char const* text : {"Up: boosters", "Down: land", "Left: systems", "Right: airlock"}) {
      dpad(left, y, scale);
      line(text);
    }
  } else if (eidolon) {
    for (char const* text : {"Left: red", "Up: gold", "Right: green", "Down: blue"}) {
      dpad(left, y, scale);
      line(text);
    }
    face_button(left, y, scale, m_pad_labels.west);
    line("Capture");
  } else {
    dpad(left, y, scale);
    line("Cockpit: select");
    face_button(left, y, scale, m_pad_labels.west);
    line("Cockpit: press");
  }
  if (menu.settings().minimap != Minimap::OFF) {
    face_button(left, y, scale, m_pad_labels.north);
    line(eidolon ? "Hold: map" : "Hold: orbit photo");
  }
  named_button(left, y, scale, m_pad_labels.right_shoulder);
  line("Headlight");
  named_button(left, y, scale, m_pad_labels.left_shoulder);
  line(eidolon ? "Hide/show panel" : "Hide/show cockpit");
  named_button(left, y, scale, m_pad_labels.back);
  line("New/old graphics");
  named_button(left, y, scale, m_pad_labels.start);
  line("Menu");
  if (menu.has_headset()) {
    stick(left, y, scale, 'R');
    line("Press: recenter");
  }
  return height;
}

void Overlay::menu(Menu const& menu, int width, int height)
{
  constexpr int MAX_ROWS = 18;
  constexpr int COLUMNS = 29;
  constexpr int LAST_COLUMN = COLUMNS - 2;

  // The box has to fit between the two parts of the legend
  int const scale =
    std::clamp(std::min(height / 320, width / (COLUMNS * GLYPH + 8)), 1, 8);
  int const size = GLYPH * scale;
  int const row = size * 3 / 2;
  int const count = static_cast<int>(menu.items().size());
  int const rows = std::min(count, MAX_ROWS);
  int const first = std::clamp(menu.selected() - MAX_ROWS / 2, 0, count - rows);
  auto const message =
    menu.message().empty() ? std::vector<std::string>{} : wrap_text(menu.message(), LAST_COLUMN);

  int const box_width = COLUMNS * size;
  int const box_height = size * 4 + (rows + static_cast<int>(message.size())) * row;
  int const x = (width - box_width) / 2;
  int y = (height - box_height) / 2;
  if (menu.page() == Menu::Page::MAIN) {
    // Below the menu, if there is enough space
    int const gap = size;
    int const total = box_height + gap + gamepad(menu, x, 0, box_width, scale, true);
    if (total + scale * 4 <= height) {
      y = (height - total) / 2;
      gamepad(menu, x, y + box_height + gap, box_width, scale, false);
    }
  }
  box({x, y, box_width, box_height}, scale);
  y += size;
  text(x + size, y, scale, menu.title(), HEADING);
  y += size * 2;

  for (int i = first; i < first + rows; ++i) {
    bool const selected = i == menu.selected();
    if (selected) {
      rectangle(x + size / 2, y - size / 4, box_width - size, row, SELECTED);
    }
    text(x + size, y, scale, menu.items()[static_cast<size_t>(i)], selected ? WHITE : TEXT);
    y += row;
  }
  // There is more above or below
  if (first > 0) {
    text(x + LAST_COLUMN * size, y - rows * row - size, scale, "-", HEADING);
  }
  if (first + rows < count) {
    text(x + LAST_COLUMN * size, y - size / 4, scale, "+", HEADING);
  }
  for (std::string const& line : message) {
    text(x + size, y, scale, line, HEADING);
    y += row;
  }
}

void Overlay::flush(int width, int height)
{
  glViewport(0, 0, width, height);
  glUseProgram(m_program);
  glUniform1i(glGetUniformLocation(m_program, "glyphs"), 0);
  glUniform2f(glGetUniformLocation(m_program, "size"), static_cast<float>(width),
              static_cast<float>(height));
  glEnable(GL_BLEND);
  glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
  glBindVertexArray(m_vao);
  glBindBuffer(GL_ARRAY_BUFFER, m_buffer);
  glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(m_vertices.size() * sizeof(Vertex)),
               m_vertices.data(), GL_STREAM_DRAW);
  glDrawArrays(GL_TRIANGLES, 0, static_cast<GLsizei>(m_vertices.size()));
  glBindVertexArray(0);
  glDisable(GL_BLEND);
  m_vertices.clear();
}

void Overlay::draw(Menu const& menu, Machine const& machine, int width, int height)
{
  m_game = machine.game();
  constexpr int BORDER = 32; // of the picture, always black in the cockpit

  glActiveTexture(GL_TEXTURE0);
  update_texture(machine);

  int const margin = std::max(4, height / 90);
  if (menu.page() == Menu::Page::SYMBOLS) {
    rectangle(0, 0, width, height, BACKGROUND);
    int const column = std::min(width / 2 - margin * 2, height * 3 / 4);
    legends({width / 2 - column - margin, margin, column, height - margin * 2},
            {width / 2 + margin, margin, column, height - margin * 2}, height, TRANSPARENT);
  } else if (menu.page() == Menu::Page::DISPLAY || menu.page() == Menu::Page::GRAPHICS) {
    // Leave the picture visible, it shows what the settings do
    this->menu(menu, width, height);
  } else {
    rectangle(0, 0, width, height, SHADE);
    // Beside the menu in a wide window, may cover the sides of the picture
    double const scale = std::min(width / (machine.width() * double(Renderer::PIXEL_ASPECT)),
                                  height / double(machine.height()));
    double const inner = (machine.width() - 2 * BORDER) * scale * double(Renderer::PIXEL_ASPECT);
    int const side = static_cast<int>((width - inner) / 2);
    int const column = side - margin * 2;
    legends({margin, margin, column, height - margin * 2},
            {width - side + margin, margin, column, height - margin * 2}, height, LEGEND_SHADE);
    this->menu(menu, width, height);
  }
  flush(width, height);
}

unsigned Overlay::draw_texture(Menu const& menu, Machine const& machine)
{
  constexpr int SCALE = 4;
  int const height = machine.height() * SCALE;
  int const width = static_cast<int>(
    std::lround(static_cast<float>(machine.width() * SCALE) * Renderer::PIXEL_ASPECT));
  if (m_framebuffer == 0) {
    glGenTextures(1, &m_target);
    glBindTexture(GL_TEXTURE_2D, m_target);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glGenFramebuffers(1, &m_framebuffer);
    glBindFramebuffer(GL_FRAMEBUFFER, m_framebuffer);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, m_target, 0);
  }
  glBindFramebuffer(GL_FRAMEBUFFER, m_framebuffer);
  glDisable(GL_SCISSOR_TEST);
  glClearColor(0, 0, 0, 0);
  glClear(GL_COLOR_BUFFER_BIT);
  draw(menu, machine, width, height);
  glBindFramebuffer(GL_FRAMEBUFFER, 0);
  glBindTexture(GL_TEXTURE_2D, m_target);
  glGenerateMipmap(GL_TEXTURE_2D);
  return m_target;
}
