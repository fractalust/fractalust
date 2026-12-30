// SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

// Draws the caves of The Eidolon. It has the same landscape as the other games, but as
// ceiling: there is nothing above it, and rock where it reaches the floor.

#pragma once

#include <array>
#include <cstdint>
#include <vector>

#include "eidolon.hpp"
#include "machine.hpp"
#include "rift.hpp"

class CaveRenderer
{
public:
  using Matrix = std::array<float, 16>;

  struct Style
  {
    bool c64 = false;       // colors of the C64 without light
    bool blocks = false;    // and with its pixels
    bool smooth = false;    // colors change only with the distance
    bool smooth_shading = false; // light without the edges of the triangles
    bool lines = true;      // arches between the cells
    bool headlight = false;
    bool mist = false;      // on the floor
    bool texture = false;
    int jagged = 0;
    float distance = 20;    // cells
  };

  CaveRenderer();
  ~CaveRenderer();
  CaveRenderer(CaveRenderer const&) = delete;
  CaveRenderer& operator=(CaveRenderer const&) = delete;

  /** Fills the viewport and its depth buffer. terrain is the texture with the landscape. */
  void draw(Machine const& machine, RiftView const& view, double time, Matrix const& matrix,
            Style const& style, unsigned terrain, Landscape const& landscape);

  /** The instruments. picture is the one of the C64, corners are left, bottom, right, top. */
  void draw_panel(Machine const& machine, unsigned picture, Matrix const& matrix,
                  std::array<float, 4> const& corners);

  /** Draws a map of the terrain, it has the uniforms of the photo from orbit */
  unsigned map_program() const { return m_map_program; }

  /** Width of the panel compared to its height */
  static constexpr float PANEL_SHAPE = 320 * 0.9365f / 63;

private:
  struct Billboard
  {
    enum class Kind { FIREBALL, JEWEL, CREATURE };

    Kind kind;
    double depth;                  // to sort them
    double x, y, height;           // center, cells and height units
    uint8_t color;
    int number;                    // of the creature, or for a different movement
  };

  std::vector<Billboard> find_billboards(Machine const& machine, RiftView const& view) const;
  void draw_surface(Machine const& machine, RiftCamera const& camera, double time,
                    Matrix const& matrix, Style const& style, unsigned terrain,
                    Landscape const& landscape, std::vector<Billboard> const& billboards);
  /** The lines of the game, one pixel wide */
  void draw_lines(Matrix const& matrix, RiftCamera const& camera, Landscape const& landscape,
                  std::array<float, 3> const& color, float distance);
  void draw_billboard(Machine const& machine, RiftCamera const& camera, double time,
                      Matrix const& matrix, Style const& style, Billboard const& billboard);
  void draw_effects(Machine const& machine, RiftCamera const& camera, Matrix const& matrix,
                    Style const& style);
  void update_creatures(Machine const& machine, bool c64);

  unsigned m_surface_program = 0;
  unsigned m_line_program = 0;
  unsigned m_billboard_program = 0;
  unsigned m_panel_program = 0;
  unsigned m_map_program = 0;
  unsigned m_vao = 0;
  unsigned m_empty_vao = 0;
  unsigned m_line_vao = 0;
  unsigned m_line_vertices = 0;
  unsigned m_cells = 0;
  unsigned m_indices = 0;
  int m_index_count = 0;
  unsigned m_creature_texture = 0; // a layer for each of them
  unsigned m_effect_texture = 0;

  eidolon::Drawing m_drawing; // in the textures
  bool m_drawing_c64 = false;
  bool m_textures_ready = false;
};
