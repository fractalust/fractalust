// SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <array>
#include <optional>
#include <string_view>
#include <vector>

#include "legend.hpp"
#include "menu.hpp"
#include "pad_labels.hpp"

/** Draws the menu and the legend with OpenGL, in the font of the C64. Needs a
    current context for its whole life. */
class Overlay
{
public:
  Overlay();
  ~Overlay();
  Overlay(Overlay const&) = delete;
  Overlay& operator=(Overlay const&) = delete;

  /** The gamepad to explain on the main page of the menu */
  void set_pad_labels(PadLabels const& labels) { m_pad_labels = labels; }

  /** Draw over a finished picture in a window of the given size */
  void draw(Menu const& menu, Machine const& machine, int width, int height);

  /** Draw into a texture with the shape of the C64's picture and premultiplied
      alpha. Changes the framebuffer to that of the window. */
  unsigned draw_texture(Menu const& menu, Machine const& machine);

private:
  struct Vertex
  {
    float x, y;
    float u, v;
    float r, g, b, a;
  };
  using Color = std::array<float, 4>;

  struct Panel
  {
    int x, y, width, height;
  };

  void update_texture(Machine const& machine);
  void quad(int x, int y, int width, int height, int glyph, Color const& color);
  void rectangle(int x, int y, int width, int height, Color const& color);
  void text(int x, int y, int scale, std::string_view text, Color const& color);

  /** Returns the height, only measures if color is not needed */
  int legend(std::vector<LegendEntry> const& entries, Panel const& panel, int scale,
             bool measure);
  /** Both parts of the legend on a background, false if there is not enough space */
  bool legends(Panel const& left, Panel const& right, int height, Color const& background);
  /** A box with a frame around it */
  void box(Panel const& panel, int scale);

  // Buttons of the gamepad, PAD_GLYPH * scale high. Return the width.
  int face_button(int x, int y, int scale, SDL_GamepadButtonLabel label);
  int stick(int x, int y, int scale, char side);
  int dpad(int x, int y, int scale);
  int named_button(int x, int y, int scale, std::string_view name);
  void disc(int x, int y, int scale, int radius, Color const& color);
  void letter(int x, int y, int scale, std::array<uint8_t, 7> const& rows, Color const& color);

  /** Explains the gamepad, only measures the height if asked to */
  int gamepad(Menu const& menu, int x, int y, int width, int scale, bool measure);
  void menu(Menu const& menu, int width, int height);
  void flush(int width, int height);

  unsigned m_program = 0;
  unsigned m_texture = 0;
  unsigned m_vao = 0;
  unsigned m_buffer = 0;
  unsigned m_target = 0; // for draw_texture()
  unsigned m_framebuffer = 0;
  PadLabels m_pad_labels;
  Game m_game = Game::KORONIS_RIFT;
  std::optional<Icons> m_icons;
  bool m_texture_has_icons = false;
  bool m_texture_ready = false;
  std::vector<Vertex> m_vertices;
};
