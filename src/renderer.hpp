// SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <array>
#include <memory>
#include <optional>
#include <vector>

#include "cave.hpp"
#include "cockpit.hpp"
#include "machine.hpp"
#include "minimap.hpp"
#include "picture_size.hpp"
#include "rift.hpp"
#include "scenery.hpp"
#include "shapes.hpp"
#include "view_distance.hpp"
#include "vr_math.hpp"

/** Compile and link shaders, throws std::runtime_error */
unsigned link_program(char const* vertex_source, char const* fragment_source);

/** Draws the picture of the C64 with OpenGL 3.3, optionally with a new
    landscape. Needs a current context for its whole life. */
class Renderer
{
public:
  static constexpr float PIXEL_ASPECT = 0.9365f; // PAL VIC-II

  Renderer();
  ~Renderer();
  Renderer(Renderer const&) = delete;
  Renderer& operator=(Renderer const&) = delete;

  /** Draw into a window of the given size. view replaces the landscape and
      objects of the visible rift, without it the original picture is shown. time in seconds
      moves what does so on its own. */
  void draw(Machine const& machine, std::optional<RiftView> const& view, double time,
            int width, int height);

  /** Draw what one eye sees into the current framebuffer of the given size. The
      landscape is all around, the cockpit in front of it. menu is a texture
      with premultiplied alpha to show over the picture, or 0. */
  void draw_eye(Machine const& machine, std::optional<RiftView> const& view, double time,
                vr::Eye const& eye, int width, int height, unsigned menu = 0);

  /** How draw() fits the picture into the window. FULL needs a view, otherwise the
      borders are black. */
  void set_picture_size(PictureSize size) { m_picture_size = size; }

  /** Without the cockpit there is only the landscape, in the whole window or all around,
      with crosshair and shots. Needs a view, otherwise it is always shown. */
  void set_cockpit(bool cockpit) { m_cockpit = cockpit; }

  /** Show the photo of the rift from orbit over the picture, with the rover on it. Only
      in a rift, also over the original picture. */
  void set_minimap(Minimap minimap) { m_minimap = minimap; }

  /** Colors, light and sky of the rifts. Except by day, the headlight also reaches
      hulks, saucers and the robot. */
  void set_scenery(Planet planet, TimeOfDay time)
  {
    m_planet = planet;
    m_time_of_day = time;
  }

  /** How far to show landscape and hulks. ORIGINAL also has the two shades of the
      original, unless colors are smooth. */
  void set_view_distance(ViewDistance distance) { m_view_distance = distance; }

  /** Draw the landscape and pictures of objects in the colors of the C64 without
      light, and draw() also with its large pixels */
  void set_c64_style(bool c64) { m_c64_style = c64; }

  /** Colors change gradually with the distance only, without light or steps, and
      everything fades into the sky at the end of the view distance */
  void set_smooth_colors(bool smooth) { m_smooth_colors = smooth; }
  void set_smooth_shading(bool smooth) { m_smooth_shading = smooth; } // only The Eidolon

  /** Show the outlines of the cells */
  void set_grid_lines(bool lines) { m_grid_lines = lines; }

  /** Subtle light from the side for the landscape, in any style */
  void set_ground_light(bool light) { m_ground_light = light; }

  /** Darker ground nearby and more of the sky's color, mostly blue, further away */
  void set_haze(bool haze) { m_haze = haze; }

  /** The rover lights the ground in front of it */
  void set_headlight(bool headlight) { m_headlight = headlight; }

  /** Banks of fog in low places, they drift with the wind of rift_wind() */
  void set_ground_fog(bool fog) { m_ground_fog = fog; }

  /** Variation in the color of the ground, by its slope. Not in the C64 style. */
  void set_ground_texture(bool texture) { m_ground_texture = texture; }

  /** Small rocks on the ground near the camera, they make motion visible */
  void set_small_rocks(bool rocks) { m_small_rocks = rocks; }

  /** Saucers and hulks cast shadows on the landscape */
  void set_object_shadows(bool shadows) { m_object_shadows = shadows; }

  /** Add bumps to the landscape, 0 is none as in the original, up to 2 */
  void set_jagged(int jagged) { m_jagged = jagged; }

  /** Draw saucers, hulks and robot as solid models instead of pictures */
  void set_solid_objects(bool solid) { m_solid_objects = solid; }

  /** draw_eye() shows the landscape only in the window of the cockpit */
  void set_black_surroundings(bool black) { m_black_surroundings = black; }

private:
  using Matrix = std::array<float, 16>;

  /** Those of the window of Fractalus are sprites in the picture */
  enum class Struts { NONE, VISIBLE, ONLY };

  /** How long a unit up is on the screen, compared to one to the side */
  float height_scale() const { return static_cast<float>(m_view.lines) / 192; }

  /** Areas are x, y, width, height in the picture */
  using Area = std::array<int, 4>;

  /** Where the picture is in a window */
  struct Placement
  {
    float left, top;        // pixels
    float scale_x, scale_y; // pixels per pixel of the picture
  };
  Placement place_picture(int picture_width, int picture_height, int width, int height) const;

  /** The part of the picture's plane in which draw() shows the landscape. More than
      the window of the cockpit if the borders are to be filled. */
  Area world_area(Placement const& place, int width, int height) const;

  /** Set the size of the framebuffer for the C64 style */
  void resize_blocks(int width, int height);

  // The view is all around in a headset: without the large pixels of the C64, and
  // with objects that are not in front of the camera
  void draw_landscape(Machine const& machine, RiftCamera const& camera, double time,
                      Matrix const& matrix, bool all_around);
  /** Small rocks around the camera, with the uniforms of the landscape already set */
  void draw_rocks(RiftCamera const& camera, Matrix const& matrix, bool blocks);
  /** window is the scale and offset from the cockpit's window to the viewport */
  void draw_objects(Machine const& machine, RiftView const& view, double time,
                    std::array<float, 4> const& window);
  void draw_billboards(Machine const& machine, RiftView const& view, double time,
                       Matrix const& matrix);
  void draw_models(Machine const& machine, RiftView const& view, double time,
                   Matrix const& matrix, bool all_around);
  void set_ground_fog_uniforms(Machine const& machine, RiftCamera const& camera, double time,
                               unsigned program);
  /** Where an object is in the fog, for its picture */
  void set_fog_place(unsigned program, RiftCamera const& camera, RiftObject const& object,
                     RiftModel const& place);
  void set_object_colors(Machine const& machine, unsigned program);
  /** Light on an object, which is the same for all of it */
  void set_object_light(unsigned program, RiftCamera const& camera, RiftObject const& object);
  /** Draw the outlines of saucers and hulks as seen from the sun, before the landscape */
  void update_shadows(Machine const& machine, RiftView const& view, double time);
  void set_shadow_uniforms(unsigned program);
  /** Set m_scenery to that of the current rift */
  void update_scenery(Machine const& machine);
  void set_sky_uniforms(unsigned program);
  /** Everything above the landscape, unless it has only one color */
  void draw_sky(RiftCamera const& camera, Matrix const& matrix);

  struct Haze
  {
    float fog;     // part of the sky in the color
    float opacity; // 0 is not visible at all
  };
  Haze haze(RiftCamera const& camera, RiftObject const& object) const;

  /** How many of the objects to show */
  size_t object_count(RiftView const& view) const;

  void begin_picture(Machine const& machine);
  /** Corners are left, bottom, right, top in the space of the matrix */
  void draw_picture(Area const& area, Matrix const& matrix, std::array<float, 4> const& corners);
  void draw_overlay(Machine const& machine, RiftCamera const& camera, Matrix const& matrix,
                    std::array<float, 4> const& corners, Struts struts);
  void update_mesh(GameMemory memory);
  /** The view to draw. Never from below the surface, where the ship can be after a
      landing: the game draws only the outlines of cells and fills what is below. */
  RiftView above_ground(Machine const& machine, RiftView view);
  /** Make the photo of the rift, if it is a different one */
  void update_photo(Machine const& machine);
  /** Corners are those of the whole photo */
  void draw_minimap(Machine const& machine, RiftView const& view, Matrix const& matrix,
                    std::array<float, 4> const& corners);
  void update_shapes(GameMemory memory);
  void update_models();
  void init_cockpit();
  void draw_cockpit_3d(Machine const& machine, RiftView const& view, double time,
                       vr::Eye const& eye, bool shutters);

  /** The caves of The Eidolon with everything in them */
  void draw_cave(Machine const& machine, RiftView const& view, double time, Matrix const& matrix,
                 bool all_around);
  /** The cave fills the window, with the instruments at the bottom */
  void draw_cave_window(Machine const& machine, RiftView const& view, double time, int width,
                        int height);

  /** Show what is in the framebuffer of the C64 style in the current viewport */
  void draw_blocks();

  CaveRenderer& cave();
  std::unique_ptr<CaveRenderer> m_cave; // created when needed
  Game m_game = Game::KORONIS_RIFT; // of the current picture
  ViewWindow m_view = view_window(Game::KORONIS_RIFT);
  unsigned m_picture_program = 0;
  unsigned m_landscape_program = 0;
  unsigned m_object_program = 0;
  unsigned m_model_program = 0;
  unsigned m_billboard_program = 0;
  unsigned m_panel_program = 0;
  unsigned m_surroundings_program = 0;
  unsigned m_cockpit_program = 0;
  unsigned m_cockpit_screen_program = 0;
  unsigned m_cockpit_glass_program = 0;
  struct CockpitBuffer
  {
    unsigned vao = 0;
    unsigned vbo = 0;
    int count = 0;
  };
  CockpitBuffer m_cockpit_solid;
  CockpitBuffer m_cockpit_glass;
  CockpitBuffer m_cockpit_shutters;
  CockpitBuffer m_cockpit_stick;
  CockpitBuffer m_cockpit_throttle;
  CockpitBuffer m_cockpit_screens;
  std::array<float, 3> m_stick_pivot{};
  std::array<float, 3> m_throttle_pivot{};
  bool m_cockpit_ready = false;
  unsigned m_picture = 0;
  unsigned m_shape_texture = 0;
  unsigned m_empty_vao = 0;
  unsigned m_vao = 0;
  unsigned m_terrain = 0;
  unsigned m_rock_program = 0;
  unsigned m_rock_vao = 0;
  unsigned m_rock_indices = 0;
  int m_rock_index_count = 0;
  unsigned m_cells = 0; // of one level of detail
  unsigned m_indices = 0;
  unsigned m_block_framebuffer = 0; // for the large pixels of the C64 style
  unsigned m_block_color = 0;
  unsigned m_block_depth = 0;
  int m_block_width = 0;
  int m_block_height = 0;
  unsigned m_sky_program = 0;
  unsigned m_picture_shadow_program = 0;
  unsigned m_model_shadow_program = 0;
  unsigned m_shadow_framebuffer = 0; // these two are created when needed
  unsigned m_shadow_texture = 0;     // a layer for each of m_shadows
  unsigned m_photo_program = 0;
  unsigned m_marker_program = 0;
  unsigned m_photo_framebuffer = 0; // these two are created when needed
  unsigned m_photo = 0;
  std::array<int, 3> m_photo_colors = {-1, -1, -1}; // and planet, -1 is outdated
  Minimap m_minimap = Minimap::OFF;
  PictureSize m_picture_size = PictureSize::ORIGINAL;
  bool m_cockpit = true;
  Planet m_planet = Planet::ORIGINAL;
  TimeOfDay m_time_of_day = TimeOfDay::DAY;
  Scenery m_scenery;
  ViewDistance m_view_distance = ViewDistance::FAR;
  bool m_c64_style = false;
  bool m_smooth_colors = false;
  bool m_smooth_shading = false;
  bool m_grid_lines = true;
  bool m_ground_light = false;
  bool m_haze = false;
  bool m_headlight = false;
  bool m_ground_fog = false;
  bool m_ground_texture = false;
  bool m_small_rocks = false;
  bool m_object_shadows = false;
  int m_jagged = 0;
  bool m_solid_objects = false;
  bool m_black_surroundings = false;
  Landscape m_landscape;

  struct Shadow
  {
    std::array<float, 4> place; // center relative to the camera, half size of the layer, cells
    float strength;
  };
  std::vector<Shadow> m_shadows;
  std::array<float, 3> m_shadow_sun{}; // direction to it
  std::array<Shape, SHAPE_COUNT> m_shapes{};

  struct Model
  {
    unsigned vao = 0;
    unsigned vertices = 0;
    int count = 0;
    Shape shape{}; // it was made from
  };
  std::array<Model, SHAPE_COUNT> m_models{};
  std::vector<uint8_t> m_pixels;
};
