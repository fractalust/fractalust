// SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "renderer.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <stdexcept>
#include <string>
#include <utility>

#include "fractalus.hpp"
#include "gl_api.hpp"

#include "models.hpp"

namespace {

constexpr float FOG_START = 0.3f; // part of the view distance
constexpr float MAX_ENEMY_FOG = 0.4f; // they must stay visible

constexpr int MAX_SHADOWS = 12;       // SHADOW_COUNT in the shader
static_assert(MAX_SHADOWS == std::tuple_size_v<decltype(RiftView::objects)>);
constexpr int SHADOW_SIZE = 256;      // pixels per side of an outline
constexpr int SHADOW_LEVELS = 9;

// What the game shows on the screen in a rift: a row above the view and one below
constexpr int SCREEN_TOP = 36;
constexpr int SCREEN_BOTTOM = 236;
// The photo from orbit in the middle of the screen, a print with a border. It has the
// map of 64 to 127 and -1 to 46 and a bit around it, in the same 4:3.
constexpr std::array<int, 4> MINIMAP_AREA = {78, 54, 228, 160}; // in the picture
constexpr std::array<float, 4> PHOTO_CELLS = {62, -2.5f, 130, 48.5f}; // left, bottom, right, top
// The world of Fractalus and a part of its repetition
constexpr std::array<float, 4> PHOTO_CELLS_FRACTALUS = {-4, -1, 20, 17};
// The map of The Eidolon and a bit around it
constexpr std::array<float, 4> PHOTO_CELLS_EIDOLON = {-4.5f, -1.5f, 19.5f, 16.5f};
constexpr int PHOTO_WIDTH = 2048;
constexpr int PHOTO_HEIGHT = 1536;
constexpr float PHOTO_BORDER = 0.012f; // part of the height
std::array<std::array<int, 4>, 2> cockpit_areas(ViewWindow const& view)
{
  return {{{view.x, SCREEN_TOP, view.width, view.y - SCREEN_TOP},
           {view.x, view.bottom(), view.width, SCREEN_BOTTOM - view.bottom()}}};
}

std::array<float, 4> const& photo_cells(Game game)
{
  switch (game) {
  case Game::FRACTALUS: return PHOTO_CELLS_FRACTALUS;
  case Game::EIDOLON: return PHOTO_CELLS_EIDOLON;
  case Game::KORONIS_RIFT: break;
  }
  return PHOTO_CELLS;
}

// Height of the largest bumps of "Jagged lines" for each step, 128 are a cell
constexpr float GROUND_BUMPS = 1.0f;
constexpr float MOUNTAIN_BUMPS = 6.0f;

/** Cells are drawn with less vertices the further away they are. The distance is
    that of the closest point of a cell. Before it, vertices move to those of the
    next level, so that nothing changes suddenly and there are no holes between
    cells of different levels. For that the movement must not start before
    1.42, the diagonal of a cell, after the end of the previous level. */
struct Level
{
  int detail;  // quads per side of a cell
  float start; // of the movement, cells
  float end;
};
constexpr std::array<Level, 6> LEVELS = {{
  {128, 0.4f, 1.0f},
  {64, 2.45f, 3.2f},
  {32, 4.65f, 6.5f},
  {16, 8.0f, 13.0f},
  {8, 14.5f, 26.0f},
  {4, 1e6f, 2e6f},
}};

// The C64 picture. In the overlay pass only what is not drawn new: crosshair and
// shots, and anything that does not have one of the three colors of the landscape.
constexpr char PICTURE_VERTEX[] = R"(#version 330 core
uniform mat4 matrix;
uniform vec4 corners;       // left, bottom, right, top
out vec2 uv;                // from the top left
void main()
{
  uv = vec2(gl_VertexID & 1, gl_VertexID >> 1);
  gl_Position = matrix * vec4(mix(corners.xw, corners.zy, uv), 0.0, 1.0);
}
)";

// Inside of a black box, with a hole in the front. Rings of four sides: from the
// hole to the border of the front, to the back, and to the center of the back.
constexpr char SURROUNDINGS_VERTEX[] = R"(#version 330 core
uniform mat4 matrix;
uniform vec4 corners;       // of the hole: left, bottom, right, top
uniform int ring;
const float SIZE = 50.0;    // metres
void main()
{
  int corner = gl_VertexID / 2 % 4;
  int level = ring + gl_VertexID % 2;
  bvec2 high = bvec2(corner == 1 || corner == 2, corner >= 2);
  vec2 pos = mix(vec2(-SIZE), vec2(SIZE), high);
  if (level == 0) {
    pos = mix(corners.xy, corners.zw, high);
  } else if (level == 3) {
    pos = vec2(0.0);
  }
  gl_Position = matrix * vec4(pos, level >= 2 ? SIZE : 0.0, 1.0);
}
)";

constexpr char SURROUNDINGS_FRAGMENT[] = R"(#version 330 core
out vec4 color;
void main()
{
  color = vec4(0.0, 0.0, 0.0, 1.0);
}
)";

constexpr char PANEL_FRAGMENT[] = R"(#version 330 core
uniform sampler2D panel;
in vec2 uv;
out vec4 color;             // premultiplied
void main()
{
  color = texture(panel, vec2(uv.x, 1.0 - uv.y));
}
)";

constexpr char PICTURE_FRAGMENT[] = R"(#version 330 core
uniform usampler2D picture;
uniform vec3 palette[16];
uniform vec4 area;          // x, y, width, height in the picture
uniform bool overlay;
uniform bool smooth_edges;
uniform uvec3 landscape;    // colors
uniform bool robot;          // sprites 1 and 2 are the robot
uniform float yaw;          // how far the camera has turned past the picture
uniform vec2 tilt;          // lines, lines per side/depth
uniform bool rotated_overlay;
uniform float view_half_height;
uniform vec2 old_tilt;      // tilt and roll of the C64 picture
uniform vec2 new_pitch;     // cos, sin of current pitch
uniform vec2 new_roll;      // cos, sin of current roll
uniform bool fractalus;
uniform bool beam;          // a gun of Fractalus fires
uniform vec4 figure;        // left, top, right, bottom of a running pilot
uniform int struts;         // of the window: 0 not visible, 1 with the rest, 2 only them
in vec2 uv;
out vec4 color;

// Tags: 0 no sprite, 1 crosshair, 2 and 3 shots or robot, others saucers and hulks
const uint SHOT = 3u;
// Those of Fractalus: 1 to 4 struts, 5 crosshair, others shots, explosions and saucers
const uint LAST_STRUT = 4u;

uint fetch(vec2 pos)
{
  if (pos.x < 0.0 || pos.y < 0.0 || pos.x >= area.z || pos.y >= area.w) {
    return 0u;
  }
  return texelFetch(picture, ivec2(area.xy + pos), 0).r;
}

// Distance to the crosshair in pixels of the picture, only right up to 1
float crosshair_distance(vec2 pos)
{
  float result = 2.0;
  for (int y = -1; y <= 1; ++y) {
    for (int x = -1; x <= 1; ++x) {
      vec2 corner = floor(pos) + vec2(x, y);
      if (fetch(corner + 0.5) >> 4 == (fractalus ? LAST_STRUT + 1u : 1u)) {
        result = min(result, length(max(abs(pos - corner - 0.5) - 0.5, 0.0)));
      }
    }
  }
  return result;
}

// The picture is older than the view, turn it with the camera
vec2 moved(vec2 pos)
{
  if (!rotated_overlay) {
    float ratio = tan(atan((pos.x - 160.0) / 192.0) + yaw);
    return vec2(160.0 + ratio * 192.0, pos.y + tilt.x + tilt.y * ratio);
  }
  // Un-project from the rigidly rotated view back into the C64's sheared picture
  float focal = 192.0 * 0.9365;
  float u = (pos.x - 160.0) / 192.0;
  float v = (view_half_height - pos.y) / focal;
  float xr = new_roll.x * u + new_roll.y * v;
  float yr = -new_roll.y * u + new_roll.x * v;
  float yp = new_pitch.x * yr - new_pitch.y;
  float zp = new_pitch.y * yr + new_pitch.x;
  float cy = cos(yaw);
  float sy = sin(yaw);
  float xo = cy * xr + sy * zp;
  float zo = -sy * xr + cy * zp;
  if (zo <= 0.01) {
    return vec2(-1.0);
  }
  float ratio = xo / zo;
  float yo = yp / zo * focal + old_tilt.x + old_tilt.y * ratio;
  return vec2(160.0 + ratio * 192.0, view_half_height - yo);
}

void overlay_fractalus(vec2 pos)
{
  uint pixel = fetch(pos);
  uint tag = pixel >> 4;
  bool strut = tag >= 1u && tag <= LAST_STRUT;
  if (struts == 2 || (strut && struts == 1)) {
    if (!strut) {
      discard;
    }
    color = vec4(palette[pixel & 15u], 1.0);
    return;
  }
  if (tag == LAST_STRUT + 1u) {
    color = vec4(min(palette[pixel & 15u] * 1.6, vec3(1.0)), 1.0);
    return;
  }
  if (crosshair_distance(pos) < 0.8) {
    color = vec4(0.0, 0.0, 0.0, 1.0);
    return;
  }
  pos = moved(pos);
  pixel = fetch(pos);
  tag = pixel >> 4;
  bool in_figure = all(greaterThanEqual(pos, figure.xy)) && all(lessThan(pos, figure.zw));
  bool visible = tag > LAST_STRUT + 1u ||
                 (tag == 0u && in_figure && pixel != landscape.y) ||
                 (tag == 0u && beam && all(notEqual(uvec3(pixel), landscape)));
  if (!visible) {
    discard;
  }
  color = vec4(palette[pixel & 15u], 1.0);
}

void main()
{
  vec2 pos = clamp(uv * area.zw, vec2(0.0), area.zw - 0.01); // borders can be a bit outside
  if (!overlay && smooth_edges) {
    // Mix neighbors only where a pixel of the screen covers both
    vec2 part = clamp((fract(pos - 0.5) - 0.5) / max(fwidth(pos), 1e-5) + 0.5, 0.0, 1.0);
    vec2 first = clamp(floor(pos - 0.5) + 0.5, vec2(0.5), area.zw - 0.5);
    vec2 second = clamp(floor(pos - 0.5) + 1.5, vec2(0.5), area.zw - 0.5);
    vec3 above = mix(palette[fetch(first) & 15u],
                     palette[fetch(vec2(second.x, first.y)) & 15u], part.x);
    vec3 below = mix(palette[fetch(vec2(first.x, second.y)) & 15u],
                     palette[fetch(second) & 15u], part.x);
    color = vec4(mix(above, below, part.y), 1.0);
    return;
  }
  if (!overlay) {
    color = vec4(palette[fetch(pos) & 15u], 1.0);
    return;
  }

  if (fractalus) {
    overlay_fractalus(pos);
    return;
  }

  uint pixel = fetch(pos);
  uint tag = pixel >> 4;
  bool shot = tag == 2u && !robot;

  // The crosshair has the color of the laser, black without one. Dark ones are hard
  // to see on the landscape, so use full brightness and a black outline.
  if (tag == 1u) {
    vec3 laser = palette[pixel & 15u];
    float brightness = max(laser.r, max(laser.g, laser.b));
    color = vec4(brightness > 0.0 ? laser / brightness : vec3(0.6), 1.0);
    return;
  }
  if (!shot && crosshair_distance(pos) < 0.8) {
    color = vec4(0.0, 0.0, 0.0, 1.0);
    return;
  }

  if (tag == 0u ? all(notEqual(uvec3(pixel), landscape)) : shot) {
    color = vec4(palette[pixel & 15u], 1.0);
    return;
  }

  pixel = fetch(moved(pos));
  if (robot || pixel >> 4 != SHOT) {
    discard;
  }
  color = vec4(palette[pixel & 15u], 1.0);
}
)";

// Noise and fog in low places, inserted into the shaders of everything it can cover. The
// density is added up on the way from the camera.
constexpr char GROUND_FOG[] = R"(
uniform bool ground_fog;
uniform vec3 fog_color;
uniform vec4 fog_drift;     // of large and small banks
uniform vec3 fog_camera;    // cells

float noise_random(ivec2 pos)
{
  uint n = uint(pos.x) * 0x9e3779b1u ^ uint(pos.y) * 0x85ebca77u;
  n = (n ^ n >> 15) * 0x2c1b3c6du;
  n = (n ^ n >> 12) * 0x297a2d39u;
  return float((n ^ n >> 15) & 0xffffu) / 65535.0;
}

// Smooth, 0 to 1. Repeats after mask + 1, or never with -1.
float noise(vec2 pos, int mask)
{
  ivec2 corner = ivec2(floor(pos));
  vec2 part = pos - vec2(corner);
  part *= part * (3.0 - 2.0 * part);
  ivec2 next = (corner + 1) & mask;
  corner &= mask;
  return mix(mix(noise_random(corner), noise_random(ivec2(next.x, corner.y)), part.x),
             mix(noise_random(ivec2(corner.x, next.y)), noise_random(next), part.x), part.y);
}

// So that the drift can start again
float fog_noise(vec2 pos)
{
  return noise(pos, 63);
}

// Part of the fog in the color of something at offset, cells from the camera
float fog_amount(vec3 offset)
{
  if (!ground_fog) {
    return 0.0;
  }
  const int STEPS = 8;
  const float THICKNESS = 0.16;
  float range = length(offset);
  float sum = 0.0;
  for (int i = 0; i < STEPS; ++i) {
    // More steps nearby
    float t = (float(i) + 0.5) / float(STEPS);
    vec3 pos = fog_camera + offset * t * t;
    float bank = 0.65 * fog_noise(pos.xy - fog_drift.xy) +
                 0.35 * fog_noise(pos.xy * 3.0 - fog_drift.zw);
    // Too far away for single banks
    bank = mix(smoothstep(0.36, 0.7, bank), 0.42, smoothstep(3.0, 12.0, range * t * t));
    sum += bank * exp(-max(pos.z, 0.0) / THICKNESS) * 2.0 * t / float(STEPS);
  }
  return 0.85 * (1.0 - exp(-5.0 * range * sum));
}
)";

// Color of the sky, inserted into the shaders of it and of the landscape, which has to
// disappear in it at the end of the view distance
constexpr char SKY[] = R"(
uniform vec3 sky;           // at the horizon
uniform vec3 zenith;
uniform vec3 halo;
uniform vec3 sun;           // direction, or that of the moon
uniform bool flat_sky;
uniform float height_scale; // heights of the landscape can look half as high as they are

vec3 sky_direction(vec3 offset)
{
  return normalize(offset * vec3(1.0, 1.0, height_scale));
}

vec3 sky_at(vec3 offset)
{
  if (flat_sky) {
    return sky;
  }
  vec3 direction = sky_direction(offset);
  float up = max(direction.z, 0.0);
  float facing = max(dot(direction, sun), 0.0);
  return mix(zenith, sky, exp(-5.0 * up)) +
         halo * (0.7 * pow(facing, 6.0) * exp(-3.0 * up) + pow(facing, 80.0));
}
)";

// A cube around the camera
constexpr char SKY_VERTEX[] = R"(#version 330 core
uniform mat4 matrix;
uniform vec3 camera;        // cells
out vec3 offset;
void main()
{
  int bit = 1 << gl_VertexID; // a strip of 14 vertices around all sides
  offset = vec3((0x287a & bit) != 0, (0x02af & bit) != 0, (0x31e3 & bit) != 0) * 200.0 - 100.0;
  gl_Position = matrix * vec4((camera + offset) * vec3(1.0, 1.0, 128.0), 1.0);
  gl_Position.z = 0.0;      // never too far away
}
)";

constexpr char SKY_FRAGMENT[] = R"(#version 330 core
uniform vec3 disc;
uniform bool stars;
in vec3 offset;
out vec4 color;

vec4 star_random(ivec3 pos)
{
  uint n = uint(pos.x) * 0x9e3779b1u ^ uint(pos.y) * 0x85ebca77u ^ uint(pos.z) * 0xc2b2ae3du;
  n = (n ^ n >> 15) * 0x2c1b3c6du;
  n = (n ^ n >> 12) * 0x297a2d39u;
  n ^= n >> 15;
  uint m = (n ^ 0x5bd1e995u) * 0x2c1b3c6du;
  m ^= m >> 14;
  return vec4(n & 0xffffu, n >> 16, m & 0xffffu, m >> 16) / 65535.0;
}

void main()
{
  vec3 direction = sky_direction(offset);
  float pixel = max(length(dFdx(direction)), length(dFdy(direction)));
  vec3 shade = sky_at(offset);

  if (stars) {
    const float SIZE = 70.0;
    ivec3 cell = ivec3(floor(direction * SIZE));
    vec4 star = star_random(cell);
    vec3 place = normalize(vec3(cell) + 0.3 + 0.4 * star.xyz);
    float size = max(0.0009, 0.8 * pixel);
    float bright = star.w > 0.75 ? pow((star.w - 0.75) * 4.0, 3.0) + 0.12 : 0.0;
    bright *= clamp(1.5 - distance(direction, place) / size, 0.0, 1.0);
    shade += vec3(0.9, 0.95, 1.0) * bright * smoothstep(0.02, 0.2, direction.z);
  }

  float outside = distance(direction, sun) - 0.022;
  shade = mix(shade, disc, clamp(0.5 - outside / pixel, 0.0, 1.0));

  // Dark colors would have visible steps
  float dither = star_random(ivec3(gl_FragCoord.xy, 0)).x - 0.5;
  color = vec4(shade + dither / 255.0, 1.0);
}
)";

// The surface of the landscape, inserted into the vertex shaders of it and the rocks
constexpr char SURFACE[] = R"(
uniform sampler2D terrain;  // height and slope
uniform mat4 matrix;
uniform ivec3 map;          // vertices per cell in the texture, its first cell x and y
uniform int detail;         // quads per side of a cell
uniform vec2 morph;         // distances where vertices move to those of the next level
uniform vec2 roughness;     // height of additional bumps on ground and mountains
uniform vec2 origin;        // camera
uniform bool periodic;      // the texture is a world that repeats, its size a power of two
out vec2 slope;
out vec3 position;          // cells, relative to the camera to keep precision
out float depth;

vec3 terrain_texel(ivec2 texel)
{
  ivec2 last = textureSize(terrain, 0) - 1;
  return texelFetch(terrain, periodic ? texel & last : min(texel, last), 0).xyz;
}

vec3 terrain_at(vec2 place)
{
  vec2 pos = (place - vec2(map.yz)) * float(map.x);
  ivec2 texel = ivec2(floor(pos));
  vec2 part = pos - vec2(texel);
  return mix(mix(terrain_texel(texel), terrain_texel(texel + ivec2(1, 0)), part.x),
             mix(terrain_texel(texel + ivec2(0, 1)), terrain_texel(texel + 1), part.x), part.y);
}

// -1 to 1
float random(ivec2 pos)
{
  uint n = uint(pos.x) * 0x9e3779b1u ^ uint(pos.y) * 0x85ebca77u;
  n = (n ^ n >> 15) * 0x2c1b3c6du;
  n = (n ^ n >> 12) * 0x297a2d39u;
  return float((n ^ n >> 15) & 0xffffu) / 32767.5 - 1.0;
}

// Splits edges further than the game does. The corners of each size are vertices of
// a level, so the bumps are as sharp as the mesh allows.
float bumps(vec2 place)
{
  float result = 0.0;
  float amount = 1.0;
  for (int size = 4; size <= 128; size *= 2) {
    vec2 pos = place * float(size);
    ivec2 corner = ivec2(floor(pos));
    vec2 part = pos - vec2(corner);
    corner += size * 64;    // not the same for each size
    result += amount * mix(mix(random(corner), random(corner + ivec2(1, 0)), part.x),
                           mix(random(corner + ivec2(0, 1)), random(corner + 1), part.x), part.y);
    amount *= 0.65;
  }
  return result;
}

// Height and slope at a vertex of a cell, place is where it has moved to
vec3 surface(vec2 cell, ivec2 index, out vec2 place)
{
  place = cell + vec2(index) / float(detail);
  float moved = clamp((distance(place, origin) - morph.x) / (morph.y - morph.x), 0.0, 1.0);
  place -= vec2(index & 1) / float(detail) * moved;

  vec3 point = terrain_at(place);
  if (roughness.y > 0.0) {
    float amount = mix(roughness.x, roughness.y, smoothstep(50.0, 200.0, point.x));
    // The eyes are not far above the ground
    amount *= mix(0.3, 1.0, smoothstep(0.1, 0.8, distance(place, origin)));
    point.x += amount * bumps(place);
  }
  return point;
}
)";

constexpr char LANDSCAPE_VERTEX[] = R"(#version 330 core
layout(location = 0) in vec2 cell;
void main()
{
  vec2 place;
  vec3 point = surface(cell, ivec2(gl_VertexID % (detail + 1), gl_VertexID / (detail + 1)), place);
  depth = distance(place, origin); // turning the camera does not change it
  position = vec3(place - origin, point.x / 128.0);
  gl_Position = matrix * vec4(place, point.x, 1.0);
  slope = point.yz;
}
)";

// Small rocks. Each instance is a square of a grid around the camera, that has one or
// not. The mesh is three rings of ROCK_SIDES vertices and one at the top.
constexpr int ROCK_SIDES = 7;
constexpr char ROCK_VERTEX[] = R"(#version 330 core
uniform int squares;        // per side of a cell
uniform ivec2 first_square;
uniform int row;            // squares of the grid
uniform float end;          // where the last ones disappear, cells
uniform vec2 pixel_fade;    // size of a pixel in squares, where they start and end to fade
uniform float pixel_size;   // at a distance of 1, cells
uniform bool blocks;
flat out vec3 look;         // brightness, part of the ridge's color, opacity
out float rock_height;      // 0 is the ground, 1 the top

// Four numbers from 0 to 1
vec4 rock_random(ivec2 pos)
{
  uint n = uint(pos.x) * 0x9e3779b1u ^ uint(pos.y) * 0x85ebca77u;
  n = (n ^ n >> 15) * 0x2c1b3c6du;
  n = (n ^ n >> 12) * 0x297a2d39u;
  n ^= n >> 15;
  uint m = (n ^ 0x5bd1e995u) * 0x2c1b3c6du;
  m ^= m >> 14;
  return vec4(n & 0xffffu, n >> 16, m & 0xffffu, m >> 16) / 65535.0;
}

// Height of the triangles drawn for the landscape
float ground_height(vec2 place)
{
  vec2 cell = floor(place);
  vec2 part = (place - cell) * float(detail);
  ivec2 index = min(ivec2(part), detail - 1);
  part -= vec2(index);
  vec2 moved;
  float right = surface(cell, index + ivec2(1, 0), moved).x;
  float up = surface(cell, index + ivec2(0, 1), moved).x;
  if (part.x + part.y < 1.0) {
    float corner = surface(cell, index, moved).x;
    return corner + (right - corner) * part.x + (up - corner) * part.y;
  }
  float corner = surface(cell, index + 1, moved).x;
  return corner + (up - corner) * (1.0 - part.x) + (right - corner) * (1.0 - part.y);
}

void main()
{
  gl_Position = vec4(0.0, 0.0, 2.0, 1.0); // nothing to see
  look = vec3(0.0);
  rock_height = 0.0;
  slope = vec2(0.0);
  position = vec3(0.0);
  depth = 0.0;

  ivec2 square = first_square + ivec2(gl_InstanceID % row, gl_InstanceID / row);
  vec4 place = rock_random(square);
  vec4 form = rock_random(square + ivec2(7919, 104729));
  vec2 center = (vec2(square) + mix(vec2(0.1), vec2(0.9), place.xy)) / float(squares);
  float range = distance(center, origin);
  if (form.x > 0.45 || range >= end) {
    return;
  }

  // Most are on level ground, none on mountains. Those can be flat at the top, but
  // are higher than any ground, which ends at 63.
  vec3 ground = terrain_at(center);
  float density = 0.45 * (1.0 - smoothstep(0.1, 0.55, length(ground.yz)));
  if (form.x >= density || ground.x > 64.0) {
    return;
  }

  // They fade out before they are too small for the pixels, which would flicker
  float pixel = pixel_size * (matrix * vec4(center, ground.x, 1.0)).w * float(squares);
  float visible = (1.0 - smoothstep(0.3 * end, end, range)) *
                  (1.0 - smoothstep(pixel_fade.x, pixel_fade.y, pixel));
  if (visible <= (blocks ? form.y : 0.0)) { // no colors in between in large pixels
    return;
  }

  // Rings from below the ground to the top, each vertex a bit off
  const int SIDES = 7; // ROCK_SIDES
  int ring = gl_VertexID / SIDES;
  vec4 off = rock_random(square * 32 + ivec2(gl_VertexID, 5)) - 0.5;
  float angle = (float(gl_VertexID % SIDES) + 0.5 * float(ring) + 0.6 * off.x) *
                6.2832 / float(SIDES);
  float radius = ring == 0 ? 1.0 : ring == 1 ? 0.9 : ring == 2 ? 0.52 : 0.0;
  float height = ring == 0 ? -0.5 : ring == 1 ? 0.45 : ring == 2 ? 0.88 : 1.0;
  vec2 offset = vec2(cos(angle), sin(angle)) * radius * (1.0 + 0.4 * off.y);
  offset += ring == 3 ? 0.4 * off.xy : vec2(0.0);
  height += ring == 0 ? 0.0 : 0.25 * off.z;

  float size = mix(0.09, 0.22, place.z * place.z) / float(squares);
  float turn = place.w * 6.2832;
  offset *= size * vec2(1.0, mix(0.6, 1.0, form.y));
  offset = mat2(cos(turn), sin(turn), -sin(turn), cos(turn)) * offset;
  float up = height * size * mix(0.55, 0.85, form.z);

  vec2 point = center + offset;
  float z = ground_height(center) / 128.0 + dot(ground.yz, offset) + up;
  position = vec3(point - origin, z);
  gl_Position = matrix * vec4(point, z * 128.0, 1.0);
  depth = range;
  slope = ground.yz;
  rock_height = height;
  look = vec3(mix(0.88, 1.12, form.w), 0.25 * fract(form.w * 16.0), blocks ? 1.0 : visible);
}
)";

// With ROCK defined for the small rocks, which have the colors of the ground
constexpr char LANDSCAPE_FRAGMENT[] = R"(#version 330 core
uniform vec3 ground;
uniform vec3 ridge;
uniform vec3 distant;       // ground further away
uniform float view_distance;
uniform float fog_start;
uniform vec2 origin;
uniform bool original_distance;
uniform bool c64_style;     // no light
uniform bool smooth_colors; // no light and no steps
uniform bool grid_lines;
uniform bool ground_light;
uniform bool haze;
uniform bool headlight;
uniform vec2 lamp;          // strength, how fast it gets less by distance
uniform vec3 sunlight;      // or that of the moon
uniform float relief;       // difference between the sides of mountains
uniform vec3 lava;          // glows in cracks of the ground, or black
uniform bool ground_texture;
uniform float eye_height;   // cells
uniform vec2 forward;       // where the rover points to
uniform bool blocks;        // the pixels are those of the C64
const int SHADOW_COUNT = 12;
uniform int shadow_count;
uniform sampler2DArray shadows; // outlines of objects as seen from the sun
uniform vec4 shadow_places[SHADOW_COUNT]; // center relative to the camera, half size, cells
uniform float shadow_strengths[SHADOW_COUNT];
uniform vec3 shadow_sun;    // direction to it
in vec2 slope;
in vec3 position;
in float depth;
out vec4 color;

#ifdef ROCK
flat in vec3 look;          // see the vertex shader
in float rock_height;
#else
// Changes of the color, about -1 to 1. Each size disappears before it is too small
// for the pixels.
float texture_amount()
{
  vec2 place = position.xy + origin;
  float pixel = max(length(dFdx(position.xy)), length(dFdy(position.xy)));

  // Patches of dust, from half of a cell to a few centimetres
  float patches = 0.0;
  float amount = 0.75;
  float size = 1.7;
  mat2 turn = mat2(0.8, 0.6, -0.6, 0.8); // hides the grid of the noise
  for (int i = 0; i < 6; ++i) {
    place = turn * place;
    patches += amount * (1.0 - smoothstep(0.2, 0.6, pixel * size)) *
               (2.0 * noise(place * size, -1) - 1.0);
    amount *= 0.85;
    size *= 2.7;
  }

  // Layers of rock by height: tilted, bent, and not all of the same thickness
  place = position.xy + origin;
  float height = position.z + dot(place, vec2(0.035, -0.025)) + 0.3 * noise(place * 0.6, -1) +
                 0.1 * noise(place * 2.3, -1) + 0.025 * noise(place * 9.0, -1);
  height += 0.15 * noise(vec2(height * 4.0, 0.5), -1);
  float pixel_height = fwidth(height);
  float along = dot(place, vec2(0.8, 0.6));
  float layers = 0.0;
  amount = 0.9;
  size = 7.0;
  for (int i = 0; i < 4; ++i) {
    // Each one ends somewhere, and there are parts without any
    float start = float(i) * 17.0;
    float strength = smoothstep(0.25, 0.75, noise(place * (0.9 + 0.5 * float(i)) + start, -1));
    layers += amount * strength * (1.0 - smoothstep(0.2, 0.6, pixel_height * size)) *
              (2.0 * noise(vec2(height * size, along * (1.0 + float(i)) + start), -1) - 1.0);
    amount *= 0.8;
    size *= 2.1;
  }
  float steep = smoothstep(0.25, 0.9, length(slope));
  return mix(patches, layers + 0.4 * patches, steep);
}

// Glow of lava in cracks of level ground, 0 to 1
float lava_amount()
{
  vec2 place = position.xy + origin;
  vec2 bent = place + 0.25 * vec2(noise(place * 3.0, -1), noise(place * 3.0 + 37.0, -1)) +
              0.06 * vec2(noise(place * 13.0, -1), noise(place * 13.0 + 11.0, -1));
  float sum = 0.0;
  float size = 1.6;
  for (int i = 0; i < 2; ++i) {
    // Cracks are where the noise is in the middle
    float middle = abs(2.0 * noise(bent * size + 5.0, -1) - 1.0);
    float pixel = fwidth(middle);
    float width = 0.035;
    float crack = 1.0 - smoothstep(width, width + max(pixel, 0.03), middle);
    crack *= width / max(width, pixel); // thin ones far away do not flicker
    sum += crack + 0.22 * exp(-middle * 9.0);
    size *= 2.9;
  }
  float strength = smoothstep(0.3, 0.65, noise(place * 0.8 + 71.0, -1));
  return min(sum, 1.0) * strength * (1.0 - smoothstep(0.25, 0.7, length(slope)));
}
#endif

// Part of the light that objects take away, 0 to 1
float shadow_amount()
{
  vec3 across = normalize(vec3(shadow_sun.y, -shadow_sun.x, 0.0));
  vec3 up = cross(across, shadow_sun);
  float pixel = sqrt(length(dFdx(position)) * length(dFdy(position)));
  float lit = 1.0;
  for (int i = 0; i < shadow_count; ++i) {
    vec3 offset = position - shadow_places[i].xyz;
    float size = shadow_places[i].w;
    vec2 place = vec2(dot(offset, across), dot(offset, up)) / size;
    float behind = -dot(offset, shadow_sun); // cells from the object
    if (any(greaterThan(abs(place), vec2(1.0))) || behind < -0.5 * size) {
      continue;
    }
    // Softer the further away it is, and nothing on mountains far behind
    float blur = max(0.04 * behind, pixel) / (2.0 * size) * float(textureSize(shadows, 0).x);
    float amount = textureLod(shadows, vec3(0.5 * place + 0.5, float(i)),
                              log2(max(blur, 1.0))).r;
    if (c64_style) {
      amount = step(0.5, amount);
    }
    amount *= smoothstep(-0.5 * size, 0.0, behind) * (1.0 - smoothstep(1.5, 3.0, behind));
    lit *= 1.0 - amount * shadow_strengths[i];
  }
  return 1.0 - lit;
}

void main()
{
  // The game draws squares of cells around the one of the camera, 3 and 4 cells
  // wide to each side, see docs/engine.md
  vec2 cells = abs(position.xy + fract(origin) - 0.5) - 0.5;
  float ring = max(cells.x, cells.y);

  // Two shades by distance like in the game, with a soft transition if it is not
  // to look the same
  vec3 shade;
  if (!smooth_colors && (original_distance || c64_style)) {
    shade = ring > 2.0 ? distant : ground;
  } else {
    shade = mix(ground, distant, smoothstep(min(2.5, 0.25 * view_distance),
                                          min(6.5, 0.875 * view_distance), depth));
  }

#ifndef ROCK
  // Some light from the side to give the mountains a shape
  if (!smooth_colors && !c64_style) {
    vec3 normal = normalize(cross(dFdx(position), dFdy(position)));
    normal *= sign(normal.z);
    shade *= 1.0 + relief * dot(normal.xy, normalize(sun.xy));
  }

  if (ground_texture && !c64_style) {
    shade *= 1.0 + 0.2 * clamp(texture_amount(), -1.0, 1.0);
  }
#endif

  // Subtle light from the same side, by the slope of larger parts. It is for the
  // ground, which is nearly flat. The steep mountains get less, or nothing more if
  // they have the light above.
  if (ground_light) {
    float facing = dot(-slope, normalize(sun.xy));
    float steep = smoothstep(0.3, 1.0, length(slope));
    float amount = mix(0.25, smooth_colors || c64_style ? 0.12 : 0.0, steep);
    shade *= 1.0 + amount * facing / sqrt(facing * facing + 0.03);
  }

  float opacity = 1.0;
  vec3 surface_normal = normalize(vec3(-slope, 1.0));
#ifdef ROCK
  opacity = look.z;
  if (blocks) {
    shade = ridge;
  } else if (c64_style) {
    shade = mix(shade, ridge, 0.6);
  } else {
    // Flat faces, darker where they touch the ground
    surface_normal = normalize(cross(dFdx(position), dFdy(position)));
    float light = 0.72 + 0.42 * max(dot(surface_normal, normalize(vec3(normalize(sun.xy), 0.9))), 0.0);
    light *= mix(0.75, 1.0, smoothstep(0.0, 0.5, rock_height));
    shade = mix(shade, ridge, look.y) * look.x * light;
  }
#else
  // Outlines of the cells
  vec2 line = abs(fract(position.xy + fract(origin) + 0.5) - 0.5);
  if (grid_lines && blocks) {
    // One dot per column like in the game: where the outline crosses it. So steep
    // ones have gaps, and those straight ahead are not visible.
    vec2 height = abs(dFdy(position.xy));
    if (any(lessThan(line, 0.5 * height)) && max(height.x, height.y) < 1.0) {
      shade = ridge;
    }
  } else if (grid_lines) {
    // Never more than half of the area
    vec2 width = fwidth(position.xy);
    line /= max(width, 1e-5);
    float outline = clamp(1.3 - min(line.x, line.y), 0.0, 1.0);
    outline *= 1.0 - smoothstep(0.1, 0.4, max(width.x, width.y));
    shade = mix(shade, ridge, outline);
  }
#endif

  if (haze) {
    // Most of the ground on the screen is closer than a cell, so the nearest part
    // gets darker by the logarithm of the distance
    float near = clamp(log(depth / 0.12) / log(2.5 / 0.12), 0.0, 1.0);
    shade *= mix(vec3(0.62, 0.55, 0.48), vec3(1.0), near);
  }

  vec3 light = sunlight;
  if (shadow_count > 0) {
    float shadow = shadow_amount();
    if (blocks) { // black dots, there are no darker colors
      ivec2 dot_index = ivec2(gl_FragCoord.xy) & 1;
      shadow = shadow > 0.5 && dot_index.x == dot_index.y ? 1.0 : 0.0;
    } else {
      shadow *= 0.6; // the sky is still there
    }
    light *= 1.0 - shadow;
  }
  if (headlight) {
    // A bit above the camera. The light is nearly parallel to the ground, so
    // each slope changes it a lot.
    vec3 to_light = vec3(-position.xy, eye_height + 0.1 - position.z);
    float range = length(to_light);
    float facing = max(dot(surface_normal, to_light / range), 0.0);
    float beam = smoothstep(0.45, 1.0, dot(-to_light.xy, forward) / max(depth, 1e-4));
    light += lamp.x * vec3(2.3, 2.0, 1.5) * facing * beam / (1.0 + lamp.y * range * range);
  }
  shade *= light;

#ifndef ROCK
  if (lava.r > 0.0 && !c64_style) {
    shade += lava * lava_amount();
  }
#endif

  if (haze) {
    // Air scatters blue more than red
    shade = mix(sky, shade, exp(-depth * vec3(0.05, 0.08, 0.13)));
  }

  float fog = fog_amount(position - vec3(0.0, 0.0, eye_height));
  if (blocks) {
    // Only the colors of the C64, in a pattern. Thin fog would be dots everywhere.
    ivec2 dot_index = ivec2(gl_FragCoord.xy) & 3;
    int bayer = ((dot_index.x ^ dot_index.y) & 1) * 8 + (dot_index.y & 1) * 4 +
                ((dot_index.x ^ dot_index.y) >> 1) * 2 + (dot_index.y >> 1);
    fog = smoothstep(0.35, 1.0, fog) > (float(bayer) + 0.5) / 16.0 ? 1.0 : 0.0;
  }
  shade = mix(shade, fog_color, fog);

  // The square moves in steps of a cell, so with smooth colors there is fog instead
  if (original_distance && !smooth_colors) {
    if (ring > 3.0) {
      discard;
    }
    color = vec4(shade, opacity);
    return;
  }
  if (c64_style && !smooth_colors) {
    if (depth > view_distance) {
      discard;
    }
    color = vec4(shade, opacity);
    return;
  }
  vec3 air = sky_at(position - vec3(0.0, 0.0, eye_height));
  color = vec4(mix(shade, air, smoothstep(fog_start, view_distance, depth)), opacity);
}
)";

constexpr char OBJECT_VERTEX[] = R"(#version 330 core
uniform vec4 area;          // left, bottom, right, top
uniform float z;
uniform vec4 window;        // scale and offset
out vec2 uv;
void main()
{
  uv = vec2(gl_VertexID & 1, gl_VertexID >> 1);
  gl_Position = vec4(mix(area.xy, area.zw, uv) * window.xy + window.zw, z, 1.0);
}
)";

// The same with a place in the landscape
constexpr char BILLBOARD_VERTEX[] = R"(#version 330 core
uniform mat4 matrix;
uniform vec3 origin;        // center of the bottom
uniform vec3 size;          // to the right side, height
uniform float nearer;
out vec2 uv;
void main()
{
  uv = vec2(gl_VertexID & 1, gl_VertexID >> 1);
  vec3 offset = vec3(size.xy * (uv.x * 2.0 - 1.0), size.z * uv.y);
  gl_Position = matrix * vec4(origin + offset, 1.0);
  gl_Position.z -= nearer;
}
)";

constexpr char OBJECT_FRAGMENT[] = R"(#version 330 core
uniform sampler2DArray shapes; // coverage with black, object color, white, any
uniform float shape;
uniform vec3 black;
uniform vec3 object;
uniform vec3 white;
uniform vec3 sky;
uniform float fog;
uniform float opacity;
uniform float dissolved;
uniform vec3 light;         // 1 by day
uniform bool c64_style;
uniform bool small_dots;    // things of Fractalus, they have only one color
uniform vec4 fog_place;     // cells from the camera to the bottom, height
uniform float fog_limit;
in vec2 uv;
out vec4 color;             // premultiplied
void main()
{
  vec2 pixel = floor(uv * vec2(24.0, 42.0)); // of the original
  if (fract(sin(dot(pixel, vec2(12.9898, 78.233))) * 43758.5453) < dissolved) {
    discard;
  }
  vec4 part;
  if (c64_style && small_dots && max(fwidth(pixel.x), fwidth(pixel.y)) >= 1.0) {
    // Smaller than the pixels of the screen, those of the original would have gaps
    part = texture(shapes, vec3(uv, shape));
    if (part.a < 0.2) {
      discard;
    }
    part = vec4(0.0, 1.0, 0.0, 1.0);
  } else if (c64_style) { // one color for each pixel of the original
    part = textureLod(shapes, vec3((pixel + 0.5) / vec2(24.0, 42.0), shape), 0.0);
    if (part.a < 0.5) {
      discard;
    }
    float most = max(part.r, max(part.g, part.b));
    part = vec4(part.r == most, part.r < most && part.g == most,
                part.r < most && part.g < most, 1.0);
  } else {
    part = texture(shapes, vec3(uv, shape));
  }
  vec3 shade = (part.r * black + part.g * object + part.b * white) * light;
  float low = min(fog_amount(fog_place.xyz + vec3(0.0, 0.0, uv.y * fog_place.w)), fog_limit);
  shade = mix(shade, fog_color * part.a, low);
  color = vec4(mix(shade, sky * part.a, fog), part.a) * opacity;
}
)";

constexpr char MODEL_VERTEX[] = R"(#version 330 core
layout(location = 0) in vec3 position; // columns, rows, columns to the front
layout(location = 1) in vec3 normal;
layout(location = 2) in vec2 section;
layout(location = 3) in vec4 texture_area; // center, half width, row, fold
uniform mat4 matrix;
uniform vec3 origin;
uniform vec2 scale;         // cells per column, height units per row
uniform vec2 right;
uniform vec2 lean;
uniform float nearer;
uniform vec3 camera;
uniform float height_scale; // one unit up can be half as long on the screen as one to the side
out vec3 shape_position;
out vec3 world_normal;
out vec3 to_camera;
out vec2 around;
flat out float fold;
out vec3 area;
void main()
{
  vec2 front = vec2(right.y, -right.x);
  vec2 offset = right * position.x + front * position.z;
  float height = origin.z + (position.y + dot(offset, lean)) * scale.y;
  vec3 world = vec3(origin.xy + offset * scale.x, height);
  gl_Position = matrix * vec4(world, 1.0);
  gl_Position.z -= nearer;
  shape_position = position;
  world_normal = vec3(right * normal.x + front * normal.z, normal.y);
  to_camera = (camera - world) * vec3(1.0, 1.0, height_scale / 128.0);
  around = section;
  area = texture_area.xyz;
  fold = texture_area.w;
}
)";

constexpr char MODEL_FRAGMENT[] = R"(#version 330 core
uniform sampler2DArray shapes; // coverage with black, object color, white, any
uniform float shape;
uniform vec3 black;
uniform vec3 object;
uniform vec3 white;
uniform vec3 sky;
uniform float fog;
uniform float opacity;
uniform float dissolved;
uniform vec3 light;         // 1 by day
uniform float fog_limit;
uniform vec3 sun;           // direction
uniform vec3 camera_scale;
in vec3 shape_position;
in vec3 world_normal;
in vec3 to_camera;
in vec2 around;
in vec3 area;
flat in float fold;
out vec4 color;             // premultiplied
void main()
{
  vec3 block = floor(shape_position * vec3(1.0, 0.5, 1.0));
  if (fract(sin(dot(block, vec3(12.9898, 78.233, 37.719))) * 43758.5453) < dissolved) {
    discard;
  }

  // The front and the back have the picture, the sides repeat its outer part
  float edge = sqrt(1.0 - fold * fold);
  float ratio = abs(around.x) * edge > abs(around.y) * fold
    ? sign(around.x) * abs(around.y) * fold / edge : around.x;
  vec2 uv = vec2(area.x + ratio * area.y, area.z) / vec2(24.0, 42.0);
  vec4 part = texture(shapes, vec3(uv, shape));
  vec3 base = part.a > 0.1
    ? (part.r * black + part.g * object + part.b * white) / part.a : object;

  vec3 normal = normalize(world_normal);
  vec3 eye = normalize(to_camera);
  if (dot(normal, eye) < 0.0) { // the inside, visible through the holes of an explosion
    normal = -normal;
  }
  vec3 to_light = normalize(vec3(normalize(sun.xy), 1.1)); // like the landscape's
  float diffuse = 0.55 + 0.45 * dot(normal, to_light);
  // Some of the sky at the outline, otherwise black parts have no shape
  float rim = pow(1.0 - clamp(dot(normal, eye), 0.0, 1.0), 3.0);
  float shine = pow(max(dot(normal, normalize(to_light + eye)), 0.0), 40.0);
  vec3 shade = base * (0.35 + 0.8 * diffuse) + sky * 0.18 * rim + vec3(0.22 * shine);
  shade *= light;
  vec3 offset = -to_camera * camera_scale; // the same unit in all directions
  shade = mix(shade, fog_color, min(fog_amount(offset), fog_limit));
  color = vec4(mix(shade, sky, fog), 1.0) * opacity;
}
)";

// Outlines for shadows, with the vertex shaders of the pictures and models
constexpr char PICTURE_SHADOW_FRAGMENT[] = R"(#version 330 core
uniform sampler2DArray shapes;
uniform float shape;
uniform float dissolved;
in vec2 uv;
out vec4 color;
void main()
{
  vec2 pixel = floor(uv * vec2(24.0, 42.0)); // the same ones as in the picture
  if (fract(sin(dot(pixel, vec2(12.9898, 78.233))) * 43758.5453) < dissolved) {
    discard;
  }
  color = vec4(texture(shapes, vec3(uv, shape)).a);
}
)";

constexpr char MODEL_SHADOW_FRAGMENT[] = R"(#version 330 core
uniform float dissolved;
in vec3 shape_position;
out vec4 color;
void main()
{
  vec3 block = floor(shape_position * vec3(1.0, 0.5, 1.0)); // the same ones as in the model
  if (fract(sin(dot(block, vec3(12.9898, 78.233, 37.719))) * 43758.5453) < dissolved) {
    discard;
  }
  color = vec4(1.0);
}
)";

// The whole rift as seen from orbit. Made only once, so it can take some time. Heights
// are in cells here.
constexpr char PHOTO_FRAGMENT[] = R"(#version 330 core
uniform sampler2D terrain;
uniform ivec3 map;          // as for the landscape
uniform vec4 view;          // left, bottom, right, top in cells
uniform bool periodic;
uniform vec3 ground;
uniform vec3 ridge;
in vec2 uv;
out vec4 color;

const vec3 SUN = vec3(-0.500856, 0.375642, 0.782587); // normalize(-0.8, 0.6, 1.25), from the side of the landscape's light

float smooth_noise(vec2 pos)
{
  float sum = 0.0;
  float amount = 0.5;
  for (int i = 0; i < 6; ++i) {
    sum += amount * noise(pos, -1);
    pos = mat2(1.6, 1.2, -1.2, 1.6) * pos + 7.3;
    amount *= 0.5;
  }
  return sum;               // about 0 to 1
}

float height_texel(ivec2 texel)
{
  return texelFetch(terrain, texel & (periodic ? textureSize(terrain, 0) - 1 : ivec2(-1)), 0).x;
}

float height_at(vec2 place)
{
  vec2 pos = (place - vec2(map.yz)) * float(map.x);
  if (!periodic) {
    pos = clamp(pos, vec2(0.0), vec2(textureSize(terrain, 0) - 2));
  }
  ivec2 texel = ivec2(floor(pos));
  vec2 part = pos - vec2(texel);
  return mix(mix(height_texel(texel), height_texel(texel + ivec2(1, 0)), part.x),
             mix(height_texel(texel + ivec2(0, 1)), height_texel(texel + 1), part.x),
             part.y) / 128.0;
}

// The landscape with the erosion that is too large to be seen from the rover, but is
// missing from above. It stays within a fraction of a cell.
float relief(vec2 place)
{
  vec2 warp = vec2(smooth_noise(place * 0.9), smooth_noise(place * 0.9 + 41.0)) - 0.5;
  float height = height_at(place + 0.9 * warp);
  float mountain = smoothstep(0.45, 1.7, height);
  float ridges = 1.0 - abs(2.0 * smooth_noise(place * 0.8 + 1.5 * warp) - 1.0) * 2.0;
  float gullies = 1.0 - abs(2.0 * smooth_noise(place * 2.6 + 90.0) - 1.0) * 2.0;
  return height + mountain * (0.55 * ridges + 0.13 * gullies - 0.4) +
         0.12 * (smooth_noise(place * 2.0 + 17.0) - 0.5);
}

float cloud(vec2 place)
{
  vec2 pos = place * vec2(0.055, 0.1) + 0.25 * smooth_noise(place * 0.12);
  return smoothstep(0.56, 0.85, smooth_noise(pos + 5.0)) *
         smoothstep(0.25, 0.75, smooth_noise(place * vec2(0.35, 0.6)));
}

void main()
{
  vec2 place = mix(view.xw, view.zy, uv);
  float pixel = (view.z - view.x) * dFdx(uv.x);
  float height = relief(place);
  vec2 slope = vec2(relief(place + vec2(pixel, 0.0)) - height,
                    relief(place + vec2(0.0, pixel)) - height) / pixel;
  vec3 normal = normalize(vec3(-slope, 1.0));

  // Shadows of the mountains, softer the further away they are
  const int STEPS = 40;
  float sun = 1.0;
  float highest = (3.0 - height) / SUN.z;
  for (int i = 1; i <= STEPS; ++i) {
    float range = highest * float(i) / float(STEPS);
    float above = height + SUN.z * range - relief(place + SUN.xy * range);
    sun = min(sun, 0.5 + 6.0 * above / (0.3 + range));
  }
  sun = clamp(sun, 0.0, 1.0);

  // Less light from the sky between mountains
  float around = 0.0;
  for (int i = 0; i < 8; ++i) {
    float angle = float(i) * 0.7854 + 0.3;
    around += max(height_at(place + 0.9 * vec2(cos(angle), sin(angle))) - height, 0.0);
  }
  float open = 1.0 / (1.0 + 0.1 * around);

  // The colors of the rift, but as faint as those of real deserts
  float steep = smoothstep(0.5, 1.8, length(slope));
  float high = smoothstep(0.4, 1.6, height);
  vec3 rock = max(mix(ground, ridge, 0.35), 0.02); // black would stay black
  vec3 dust = max(mix(ground, ridge, 0.15), 0.02);
  rock = mix(vec3(dot(rock, vec3(0.3, 0.6, 0.1))), rock, 0.5) * vec3(1.08, 0.97, 0.86);
  dust = mix(vec3(dot(dust, vec3(0.3, 0.6, 0.1))), dust, 0.6) * vec3(1.06, 1.0, 0.9);
  // Any brightness of the C64 to that of ground
  rock *= 0.36 / max(dot(rock, vec3(0.3, 0.6, 0.1)), 0.02);
  dust *= 0.47 / max(dot(dust, vec3(0.3, 0.6, 0.1)), 0.02);
  float patches = smooth_noise(place * 0.35 + 0.8 * smooth_noise(place * 0.8));
  dust *= 0.62 + 0.76 * patches;
  // Dust blown into streaks
  dust *= 0.9 + 0.2 * smooth_noise(vec2(dot(place, vec2(0.3, 0.2)), dot(place, vec2(-2.2, 3.3))));
  float layers = noise(vec2(height * 13.0 + 2.0 * smooth_noise(place), 0.5), -1);
  rock *= 0.8 + 0.4 * layers;
  vec3 albedo = mix(dust, rock, clamp(0.75 * high + 0.6 * steep, 0.0, 1.0));
  albedo *= 0.88 + 0.24 * smooth_noise(place * 7.0);

  sun *= 1.0 - 0.4 * cloud(place + SUN.xy * 2.5);
  vec3 light = vec3(1.55, 1.46, 1.32) * sun * max(dot(normal, SUN), 0.0) +
               vec3(0.36, 0.39, 0.45) * open;
  vec3 shade = albedo * light;

  // Thin clouds, and the air between here and the orbit
  shade = mix(shade, vec3(0.96, 0.97, 0.98), 0.75 * cloud(place));
  shade = mix(shade, vec3(0.50, 0.60, 0.72), 0.10);

  // The camera: contrast, darker corners, grain
  shade = mix(shade, smoothstep(0.0, 1.0, shade), 0.35);
  vec2 corner = uv - 0.5;
  shade *= 1.0 - 0.45 * dot(corner, corner);
  shade += 0.035 * (noise_random(ivec2(gl_FragCoord.xy)) - 0.5);
  color = vec4(shade, 1.0);
}
)";

// Something on the photo. Hulks, saucers and the robot are as seen from above, a bit
// larger than they are, with marks like those of somebody who has examined the photo.
constexpr char MARKER_FRAGMENT[] = R"(#version 330 core
// -1 paper, 0 rover, 1 hulk, 2 saucer, 3 robot, 4 fireball, 5 jewel, 6 barrier
uniform int kind;
uniform vec2 forward;       // of the rover
uniform vec3 object;
in vec2 uv;
out vec4 color;             // premultiplied

float pixel;

void paint(vec3 paint_color, float opacity, float outside)
{
  opacity *= clamp(0.5 - outside / pixel, 0.0, 1.0);
  color = mix(color, vec4(paint_color, 1.0), opacity);
}

float box(vec2 pos, vec2 size)
{
  vec2 outside = abs(pos) - size;
  return length(max(outside, 0.0)) + min(max(outside.x, outside.y), 0.0);
}

// Pointed to the top
float arrow(vec2 pos)
{
  pos.x = abs(pos.x);
  float side = dot(pos - vec2(0.0, 0.62), normalize(vec2(1.0, 0.42)));
  float back = dot(pos - vec2(0.0, -0.22), normalize(vec2(-0.45, -1.0)));
  return max(side, back);
}

float brackets(vec2 pos)
{
  pos = abs(pos);
  float frame = abs(max(pos.x, pos.y) - 0.8) - 0.065;
  return max(frame, 0.42 - min(pos.x, pos.y));
}

void main()
{
  vec2 pos = vec2(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0);
  pixel = max(fwidth(pos.x), 1e-4);
  if (kind < 0) {
    color = vec4(0.86, 0.85, 0.81, 1.0);
    return;
  }
  color = vec4(0.0);
  const vec3 DARK = vec3(0.03, 0.03, 0.04);
  const vec2 SHADOW = vec2(0.8, -0.6); // away from the sun
  if (kind == 0) {
    pos = vec2(dot(pos, vec2(forward.y, -forward.x)), dot(pos, forward));
    paint(DARK, 0.85, arrow(pos) - 0.12);
    paint(vec3(1.0), 1.0, arrow(pos));
    return;
  }
  if (kind >= 4) { // drawn with ink on the map of the caves
    const vec3 INK = vec3(0.2, 0.11, 0.05);
    float edge = kind == 4   ? length(pos) - 0.32
                 : kind == 5 ? 0.8 * (abs(pos.x) * 1.2 + abs(pos.y)) - 0.42
                             : box(vec2(abs(abs(pos.x) - 0.3), pos.y), vec2(0.07, 0.6));
    paint(INK, 1.0, edge - 0.12);
    paint(object, 1.0, edge);
    return;
  }
  vec3 metal = mix(vec3(0.62), object, 0.45);
  vec3 mark = vec3(1.0, 0.78, 0.2);
  float frame = brackets(pos);
  if (kind == 1) {
    vec2 hull = mat2(0.9, 0.43, -0.43, 0.9) * pos;
    paint(DARK, 0.6, box(mat2(0.9, 0.43, -0.43, 0.9) * (pos - 0.16 * SHADOW), vec2(0.36, 0.2)));
    paint(metal * 0.6, 1.0, box(hull, vec2(0.36, 0.2)));
    paint(metal * 1.15, 1.0, box(hull - vec2(-0.06, 0.05), vec2(0.24, 0.1)));
  } else if (kind == 2) { // in the air, so the shadow is not next to it
    mark = vec3(1.0, 0.25, 0.18);
    frame = abs(length(pos) - 0.82) - 0.065;
    paint(DARK, 0.5, length(pos - 0.42 * SHADOW) - 0.25);
    paint(metal * 0.8, 1.0, length(pos) - 0.3);
    paint(metal * 1.3, 1.0, length(pos - vec2(-0.05, 0.04)) - 0.15);
  } else {
    mark = vec3(0.35, 0.9, 1.0);
    pos *= 1.5;
    pixel *= 1.5;
    frame = abs(abs(pos.x) + abs(pos.y) - 0.95) - 0.1;
    paint(DARK, 0.6, length(pos - 0.2 * SHADOW) - 0.24);
    paint(metal * 1.1, 1.0, length(pos) - 0.24);
  }
  paint(DARK, 0.6, frame - 0.07);
  paint(mark, 1.0, frame);
}
)";

// 3D cockpit interior structure (seat space metres)
constexpr char COCKPIT_VERTEX[] = R"(#version 330 core
layout(location = 0) in vec3 pos;
layout(location = 1) in vec3 norm;
layout(location = 2) in vec3 albedo;
layout(location = 3) in vec4 material; // rough, metal, ao, emissive
layout(location = 4) in vec4 panel; // position and size in metres
uniform mat4 vp;
uniform mat4 model;
out vec3 seat_pos;
out vec3 seat_normal;
out vec3 base_color;
out vec4 mat;
out vec2 uv;
out vec2 panel_size;
void main()
{
  vec4 world = model * vec4(pos, 1.0);
  gl_Position = vp * world;
  seat_pos = world.xyz;
  seat_normal = normalize(mat3(model) * norm);
  base_color = albedo;
  mat = material;
  uv = panel.xy;
  panel_size = panel.zw;
}
)";

constexpr char COCKPIT_FRAGMENT[] = R"(#version 330 core
uniform vec3 sun_dir;       // toward the sun/moon in seat space
uniform vec3 sunlight;
uniform vec3 sky_color;     // at the horizon, as seen outside
uniform vec3 zenith_color;
uniform vec3 ground_color;  // with the light on it
uniform vec3 lamp_color;    // of the ground in the headlight
uniform vec3 bounce_light;  // light from outside that the cabin scatters
uniform float side_windows; // 0 if shutters cover them
uniform bool canopy;        // glass on all sides, of a fighter
uniform vec3 eye_pos;       // in seat space
uniform float attack;
uniform float headlight;
uniform float time;
in vec3 seat_pos;
in vec3 seat_normal;
in vec3 base_color;
in vec4 mat;
in vec2 uv;
in vec2 panel_size;
out vec4 color;

float hash21(vec2 p)
{
  p = fract(p * vec2(123.34, 456.21));
  p += dot(p, p + 45.32);
  return fract(p.x * p.y);
}

float value_noise(vec2 p)
{
  vec2 i = floor(p);
  vec2 f = fract(p);
  f *= f * (3.0 - 2.0 * f);
  return mix(mix(hash21(i), hash21(i + vec2(1.0, 0.0)), f.x),
             mix(hash21(i + vec2(0.0, 1.0)), hash21(i + vec2(1.0, 1.0)), f.x), f.y);
}

// The windows as planes, see build_canopy_and_hull(): dot(xyz, place) = w. The left one
// is the right one with x mirrored.
const vec4 WINDSHIELD = vec4(0.0, 0.0805, -1.0, 0.8505);
const vec4 SIDE_WINDOW = vec4(1.0, 0.1, -0.146, 0.922);

// Inside of a range, with a soft border
float inside(float x, float low, float high, float soft)
{
  return smoothstep(low - soft, low + soft, x) * (1.0 - smoothstep(high - soft, high + soft, x));
}

// How much of the sun is visible from a place in the cabin through a window
float sun_through(vec4 plane, vec3 place, vec3 direction, bool side)
{
  float before = plane.w - dot(plane.xyz, place);
  if (before <= 0.0) { // the coaming continues in front of the windshield, the rest is in the hull
    return side ? 0.0 : inside(place.y, -0.27, 0.2, 0.01);
  }
  float toward = dot(plane.xyz, direction);
  if (toward < 1e-3) {
    return 0.0;
  }
  float range = before / toward;
  vec3 hit = place + range * direction;
  float soft = 0.003 + 0.012 * range;
  if (side) {
    return inside(hit.z, -0.75, -0.15, soft) * inside(hit.y, -0.16, 0.345 + 0.11 * hit.z, soft);
  }
  return inside(hit.x, -0.745, 0.745, soft) * inside(hit.y, -0.238, 0.245, soft);
}

// The same for the canopy: all that comes from above the sill, except from behind
float sun_through_canopy(vec3 place, vec3 direction)
{
  if (direction.y < 1e-3) {
    return 0.0;
  }
  float range = max((-0.22 - place.y) / direction.y, 0.0);
  float soft = 0.004 + 0.012 * range;
  vec3 hit = place + range * direction;
  vec3 top = place + max((0.5 - place.y) / direction.y, 0.0) * direction;
  float open = inside(hit.x, -0.86, 0.86, soft) * inside(hit.z, -0.86, 0.50, soft) *
               (1.0 - smoothstep(0.46, 0.60, top.z));
  // Only the front is open with the shutters
  return side_windows > 0.5 ? open : open * step(0.8, -direction.z);
}

// What is outside in a direction
vec3 outside(vec3 direction)
{
  vec3 sky = mix(sky_color, zenith_color, clamp(direction.y * 1.5, 0.0, 1.0));
  sky += sunlight * 0.8 * pow(max(dot(direction, sun_dir), 0.0), 6.0);
  vec3 ground = ground_color + lamp_color * smoothstep(0.3, 0.9, -direction.z);
  return mix(ground, sky, smoothstep(-0.10, 0.10, direction.y));
}

// Light from a part of a window on a surface
vec3 window_light(vec3 window, vec3 window_normal, float area, vec3 place, vec3 n)
{
  vec3 to_window = window - place;
  float square = dot(to_window, to_window);
  vec3 direction = to_window / sqrt(square + 1e-5);
  float facing = max(dot(n, direction), 0.0) * max(dot(window_normal, direction), 0.0);
  return facing == 0.0 ? vec3(0.0)
                       : outside(direction) * (facing * area / (3.14159 * (square + 0.04)));
}

void main()
{
  // Dynamic emissive indicator channels
  if (mat.w > 2.5) { // headlight switch lamp
    vec3 lamp = mix(vec3(0.14, 0.11, 0.07), vec3(1.0, 0.94, 0.72), headlight);
    color = vec4(lamp, 1.0);
    return;
  }
  if (mat.w > 1.5) { // tactical alert strip: calm cyan or pulsing red under attack
    float pulse = 0.55 + 0.45 * sin(time * 8.0);
    vec3 calm = vec3(0.16, 0.52, 0.62);
    vec3 alert = vec3(1.0, 0.16, 0.08) * (0.45 + 0.55 * pulse);
    color = vec4(mix(calm, alert, attack), 1.0);
    return;
  }

  vec3 n = normalize(seat_normal);
  if (!gl_FrontFacing) {
    n = -n;
  }
  vec3 v = normalize(eye_pos - seat_pos);

  // Subtle brushed metal / industrial paint micro-texture so surfaces look machined
  float grain = value_noise(uv * vec2(28.0, 95.0)) * 0.6 +
                value_noise(uv * vec2(9.0, 9.0) + seat_pos.xy * 7.0) * 0.4;
  vec3 albedo = base_color * (0.90 + 0.18 * grain);
  float rough = clamp(mat.x + (grain - 0.5) * 0.08, 0.12, 0.96);
  float metal = mat.y;
  float ao = mat.z;

  // Worn edges, and seams with rivets on large panels
  if (panel_size.x > 0.0 && mat.w == 0.0) {
    vec2 to_edge = min(uv, panel_size - uv);
    float edge = min(to_edge.x, to_edge.y);
    float pixel = max(max(fwidth(uv.x), fwidth(uv.y)), 1e-5);
    float smallest = min(panel_size.x, panel_size.y);
    float width = min(0.0022, 0.12 * smallest);
    float wear = (1.0 - smoothstep(width - 0.5 * pixel, width + pixel, edge)) *
                 min(1.0, 2.0 * width / pixel) * (0.35 + 0.65 * grain) * (1.0 - rough * 0.6);
    albedo += wear * (albedo * 0.9 + 0.05);
    if (smallest > 0.25) {
      ao *= mix(0.72, 1.0, smoothstep(0.0, 0.07, edge));
      if (mat.x < 0.84) {
        vec2 tile = panel_size / max(round(panel_size / 0.32), vec2(1.0));
        vec2 to_seam = abs(fract(uv / tile + 0.5) - 0.5) * tile;
        float seam = min(to_seam.x, to_seam.y);
        float line = 1.0 - smoothstep(0.0012, 0.0012 + 1.5 * pixel, seam);
        float lip = (1.0 - smoothstep(0.0032, 0.0032 + 1.5 * pixel, seam)) - line;
        float rivet = distance(to_seam, vec2(0.018));
        float head = 1.0 - smoothstep(0.0040, 0.0040 + 1.5 * pixel, rivet);
        float around = (1.0 - smoothstep(0.0040, 0.0085, rivet)) * (1.0 - head);
        float visible = min(1.0, 0.004 / pixel);
        ao *= 1.0 - visible * (0.65 * line + 0.35 * around);
        albedo *= 1.0 + visible * (0.25 * lip + 0.45 * head);
      }
    }
  }

  // Light of sky and ground through the windows, and what the cabin scatters of it
  vec3 daylight = vec3(0.0);
  for (int i = 0; i < 4; ++i) {
    vec3 window = vec3(i % 2 == 0 ? -0.37 : 0.37, i < 2 ? -0.12 : 0.13, -0.85);
    daylight += window_light(window, vec3(0.0, 0.0, -1.0), 0.18, seat_pos, n);
  }
  for (int i = 0; i < 4; ++i) {
    float side = i % 2 == 0 ? -1.0 : 1.0;
    vec3 window = vec3(side * 0.87, 0.06, i < 2 ? -0.60 : -0.30);
    daylight += side_windows * window_light(window, vec3(side, 0.0, 0.0), 0.15, seat_pos, n);
  }
  if (canopy) {
    daylight += side_windows * window_light(vec3(0.0, 0.52, -0.25), vec3(0.0, 1.0, 0.0), 0.45, seat_pos, n);
  }
  float window_reach = smoothstep(0.80, -0.70, seat_pos.z) * 0.75 + 0.25;
  vec3 ambient = albedo * (daylight * 3.6 + bounce_light * window_reach * (1.35 + 0.35 * n.y) +
                           vec3(0.032, 0.038, 0.048));

  // Sun or moon shines through the windows, the patches of light move as the rover turns
  float entry = sun_through(WINDSHIELD, seat_pos, sun_dir, false);
  vec3 mirror = vec3(sun_dir.x < 0.0 ? -1.0 : 1.0, 1.0, 1.0);
  entry = max(entry, side_windows * sun_through(SIDE_WINDOW, seat_pos * mirror, sun_dir * mirror, true));
  if (canopy) {
    entry = sun_through_canopy(seat_pos, sun_dir);
  }
  float ndl = max(dot(n, sun_dir), 0.0);
  vec3 h_sun = normalize(sun_dir + v);
  float spec_pow = mix(96.0, 10.0, rough);
  float sun_spec = ndl > 0.0 ? pow(max(dot(n, h_sun), 0.0), spec_pow) * mix(0.10, 0.45, metal) : 0.0;
  vec3 direct = (albedo * (1.0 - 0.35 * metal) * ndl * 2.6 + mix(vec3(1.0), albedo, metal) * sun_spec) *
                sunlight * entry;

  // Soft interior glow from the 6 overhead CRT monitors & lower backlit console
  vec3 to_crt = vec3(clamp(seat_pos.x, -0.55, 0.55), 0.31, -0.78) - seat_pos;
  float d_crt = length(to_crt) + 0.18;
  float crt_diff = max(dot(n, to_crt / length(to_crt + 1e-4)), 0.0);
  vec3 crt_glow = vec3(0.28, 0.48, 0.62) * (0.22 + 0.42 * crt_diff) / (d_crt * d_crt + 0.12);
  if (canopy) { // no monitors above
    crt_glow = vec3(0.0);
  }

  vec3 to_dash = vec3(clamp(seat_pos.x, -0.55, 0.55), -0.32, -0.78) - seat_pos;
  float d_dash = length(to_dash) + 0.18;
  float dash_diff = max(dot(n, to_dash / length(to_dash + 1e-4)), 0.0);
  vec3 dash_color = mix(vec3(0.24, 0.42, 0.54), vec3(0.68, 0.20, 0.14), attack * 0.55);
  vec3 dash_glow = dash_color * (0.18 + 0.38 * dash_diff) / (d_dash * d_dash + 0.14);

  // Soft overhead cabin utility dome light (gently illuminates seat & rear RT-Robot hatch)
  vec3 to_dome = vec3(0.0, 0.50, 0.02) - seat_pos;
  float d_dome = length(to_dome) + 0.25;
  float dome_diff = max(dot(n, to_dome / length(to_dome + 1e-4)), 0.0);
  vec3 dome_glow = vec3(0.22, 0.32, 0.40) * (0.20 + 0.55 * dome_diff) / (d_dome * d_dome + 0.25);

  // Subtle rim highlight from windshield skylight for crisp silhouette edges
  float fresnel = pow(1.0 - max(dot(n, v), 0.0), 3.0);
  vec3 rim = bounce_light * fresnel * window_reach * mix(0.10, 0.30, metal);

  vec3 shade = (ambient + direct + albedo * (crt_glow + dash_glow + dome_glow) * 0.45 + rim) * ao;
  // Bright parts keep their color
  vec3 high = max(shade - 0.6, 0.0);
  shade = min(shade, 0.6) + 0.4 * high / (high + 0.4);
  if (mat.w > 0.0) {
    shade = mix(shade, base_color * 1.15, clamp(mat.w, 0.0, 1.0));
  }
  color = vec4(shade, 1.0);
}
)";

// Live C64 displays embedded inside the 3D cockpit (6 CRTs, message LCD, 6 module bays, 4 lamps)
constexpr char COCKPIT_SCREEN_VERTEX[] = R"(#version 330 core
layout(location = 0) in vec3 pos;
layout(location = 1) in vec2 tex_uv;
layout(location = 2) in vec4 rect;
layout(location = 3) in float screen_kind;
uniform mat4 vp;
out vec2 uv;
out vec4 area;
flat out float kind;
void main()
{
  gl_Position = vp * vec4(pos, 1.0);
  uv = tex_uv;
  area = rect;
  kind = screen_kind;
}
)";

constexpr char COCKPIT_SCREEN_FRAGMENT[] = R"(#version 330 core
uniform usampler2D picture;
uniform vec3 palette[16];
uniform vec3 sky_color;
uniform vec3 sunlight;
in vec2 uv;
in vec4 area;
flat in float kind;
out vec4 color;

uint fetch(vec2 pos)
{
  vec2 clamped = clamp(pos, vec2(0.0), area.zw - 0.01);
  return texelFetch(picture, ivec2(area.xy + clamped), 0).r & 15u;
}

vec3 color_at(vec2 pos)
{
  uint index = fetch(pos);
  if (kind > 3.5 && kind < 5.5 && (index == 11u || index == 12u)) { // the panel
    return vec3(0.03, 0.032, 0.036);
  }
  return palette[index];
}

void main()
{
  vec2 pos = clamp(uv * area.zw, vec2(0.0), area.zw - 0.01);
  // Crisp edge-antialiased C64 pixels even at oblique 3D angles
  vec2 part = clamp((fract(pos - 0.5) - 0.5) / max(fwidth(pos), 1e-5) + 0.5, 0.0, 1.0);
  vec2 first = clamp(floor(pos - 0.5) + 0.5, vec2(0.5), area.zw - 0.5);
  vec2 second = clamp(floor(pos - 0.5) + 1.5, vec2(0.5), area.zw - 0.5);
  vec3 above = mix(color_at(first), color_at(vec2(second.x, first.y)), part.x);
  vec3 below = mix(color_at(vec2(first.x, second.y)), color_at(second), part.x);
  vec3 shade = mix(above, below, part.y);

  vec2 edge = abs(uv * 2.0 - 1.0);
  if (kind < 0.5) {
    // Overhead CRT monitors: subtle phosphor scanlines, curved edge vignette, faint glass sheen
    float scan = 0.94 + 0.06 * cos(pos.y * 6.2831853);
    float vig = 1.0 - 0.14 * dot(edge * edge, edge * edge);
    vec3 glass_glint = sky_color * sunlight * (0.025 + 0.025 * (1.0 - uv.y));
    shade = shade * scan * vig + glass_glint;
  } else if (kind < 1.5) {
    // Message / option backlit LCD strip: razor-sharp high-contrast text
    float vig = 1.0 - 0.06 * edge.y * edge.y;
    shade = shade * vig + vec3(0.015, 0.02, 0.025);
  } else if (kind < 2.5) {
    // Modular equipment bay icons: crisp backlit cartridges
    float vig = 1.0 - 0.12 * max(edge.x * edge.x, edge.y * edge.y);
    shade = shade * vig + vec3(0.01, 0.015, 0.02);
  } else if (kind > 6.5) {
    // Lamps that are brown when they are off
    float lit = smoothstep(0.55, 0.8, max(shade.r, max(shade.g, shade.b)));
    float center = 1.0 - 0.35 * dot(edge, edge);
    shade = mix(vec3(0.06, 0.045, 0.03) * (0.6 + 0.6 * center), shade * (0.75 + 0.45 * center), lit);
  } else if (kind > 5.5) {
    shade *= 0.92;
  } else if (kind > 3.5) {
    // Instruments, their surroundings on the panel of the picture are dark here
    float outside_scope = kind < 4.5 ? smoothstep(0.92, 0.96, length(uv * 2.0 - 1.0)) : 0.0;
    if (kind < 4.5 && length(uv * 2.0 - 1.0) > 1.02) {
      discard;
    }
    vec3 glass_glint = sky_color * sunlight * (0.02 + 0.03 * (1.0 - uv.y));
    shade = mix(shade * (0.95 + 0.05 * cos(pos.y * 6.2831853)), vec3(0.03), outside_scope) + glass_glint;
  } else {
    // Option & module selection indicator lamps: dark smoked lens when off, bright amber glow on
    float lit = max(shade.r, max(shade.g, shade.b));
    float center = 1.0 - 0.35 * dot(edge, edge);
    vec3 off_lens = vec3(0.045, 0.035, 0.030) * (0.7 + 0.3 * center);
    vec3 on_lens = shade * (1.35 + 0.45 * center) + vec3(0.22, 0.08, 0.0) * center;
    shade = mix(off_lens, on_lens, smoothstep(0.05, 0.25, lit));
  }
  color = vec4(shade, 1.0);
}
)";

// Very subtle armored canopy glass tint & specular sheen (keeps external view crystal clear)
constexpr char COCKPIT_GLASS_FRAGMENT[] = R"(#version 330 core
uniform vec3 sun_dir;
uniform vec3 sunlight;
uniform vec3 sky_color;
uniform vec3 flash_color;
uniform vec3 eye_pos;
in vec3 seat_pos;
in vec3 seat_normal;
in vec2 uv;
out vec4 color;
void main()
{
  vec3 n = normalize(seat_normal);
  if (!gl_FrontFacing) {
    n = -n;
  }
  vec3 v = normalize(eye_pos - seat_pos);
  float fresnel = pow(1.0 - max(dot(n, v), 0.0), 3.0);
  vec3 h = normalize(sun_dir + v);
  float glint = pow(max(dot(n, h), 0.0), 64.0) * 0.22;
  vec3 sheen = sky_color * sunlight * (0.04 + 0.12 * fresnel) + sunlight * glint + flash_color * 0.08;
  float alpha = clamp(0.028 + 0.065 * fresnel + glint * 0.5, 0.0, 0.18);
  color = vec4(sheen, alpha);
}
)";

unsigned compile(GLenum type, char const* source)
{
  std::string const converted = gl_api::glsl_source(source);
  char const* ptr = converted.c_str();
  unsigned const shader = glCreateShader(type);
  glShaderSource(shader, 1, &ptr, nullptr);
  glCompileShader(shader);
  int ok = 0;
  glGetShaderiv(shader, GL_COMPILE_STATUS, &ok);
  if (!ok) {
    std::array<char, 2048> log{};
    glGetShaderInfoLog(shader, log.size(), nullptr, log.data());
    glDeleteShader(shader);
    throw std::runtime_error("shader: " + std::string(log.data()));
  }
  return shader;
}

/** The same as in GLSL */
float smoothstep(float from, float to, float x)
{
  float const t = std::clamp((x - from) / (to - from), 0.0f, 1.0f);
  return t * t * (3 - 2 * t);
}

/** A shader with something added after its first line, the version */
std::string insert_source(std::string source, std::string_view addition)
{
  return source.insert(source.find('\n') + 1, addition);
}

std::string with_ground_fog(std::string source)
{
  return insert_source(std::move(source), GROUND_FOG);
}

std::array<float, 3> to_rgb(uint32_t rgba)
{
  return {static_cast<float>(rgba & 0xff) / 255.0f, static_cast<float>(rgba >> 8 & 0xff) / 255.0f,
          static_cast<float>(rgba >> 16 & 0xff) / 255.0f};
}

/** Wrecks have the color of the outlines */
int object_color(Machine const& machine, RiftObject const& object)
{
  return object.kind == RiftObject::Kind::WRECK ? machine.ridge_color() : object.color;
}

} // namespace

unsigned link_program(char const* vertex_source, char const* fragment_source)
{
  unsigned const vertex = compile(GL_VERTEX_SHADER, vertex_source);
  unsigned const fragment = compile(GL_FRAGMENT_SHADER, fragment_source);
  unsigned const program = glCreateProgram();
  glAttachShader(program, vertex);
  glAttachShader(program, fragment);
  glLinkProgram(program);
  glDeleteShader(vertex);
  glDeleteShader(fragment);
  int ok = 0;
  glGetProgramiv(program, GL_LINK_STATUS, &ok);
  if (!ok) {
    std::array<char, 2048> log{};
    glGetProgramInfoLog(program, log.size(), nullptr, log.data());
    glDeleteProgram(program);
    throw std::runtime_error("shader: " + std::string(log.data()));
  }
  return program;
}

Renderer::Renderer()
{
  gl_api::check_version();
  m_picture_program = link_program(PICTURE_VERTEX, PICTURE_FRAGMENT);
  std::string const landscape_fragment = insert_source(with_ground_fog(LANDSCAPE_FRAGMENT), SKY);
  m_landscape_program = link_program(insert_source(LANDSCAPE_VERTEX, SURFACE).c_str(),
                                     landscape_fragment.c_str());
  m_rock_program = link_program(insert_source(ROCK_VERTEX, SURFACE).c_str(),
                                insert_source(landscape_fragment, "#define ROCK\n").c_str());
  m_object_program = link_program(OBJECT_VERTEX, with_ground_fog(OBJECT_FRAGMENT).c_str());
  m_model_program = link_program(MODEL_VERTEX, with_ground_fog(MODEL_FRAGMENT).c_str());
  m_billboard_program = link_program(BILLBOARD_VERTEX, with_ground_fog(OBJECT_FRAGMENT).c_str());
  m_picture_shadow_program = link_program(BILLBOARD_VERTEX, PICTURE_SHADOW_FRAGMENT);
  m_model_shadow_program = link_program(MODEL_VERTEX, MODEL_SHADOW_FRAGMENT);
  m_panel_program = link_program(PICTURE_VERTEX, PANEL_FRAGMENT);
  m_surroundings_program = link_program(SURROUNDINGS_VERTEX, SURROUNDINGS_FRAGMENT);
  m_photo_program = link_program(PICTURE_VERTEX, with_ground_fog(PHOTO_FRAGMENT).c_str());
  m_sky_program = link_program(SKY_VERTEX, insert_source(SKY_FRAGMENT, SKY).c_str());
  m_marker_program = link_program(PICTURE_VERTEX, MARKER_FRAGMENT);
  m_cockpit_program = link_program(COCKPIT_VERTEX, COCKPIT_FRAGMENT);
  m_cockpit_screen_program = link_program(COCKPIT_SCREEN_VERTEX, COCKPIT_SCREEN_FRAGMENT);
  m_cockpit_glass_program = link_program(COCKPIT_VERTEX, COCKPIT_GLASS_FRAGMENT);

  glGenTextures(1, &m_shape_texture);
  glBindTexture(GL_TEXTURE_2D_ARRAY, m_shape_texture);
  glTexImage3D(GL_TEXTURE_2D_ARRAY, 0, GL_RGBA8, SHAPE_WIDTH * SHAPE_SCALE_X,
               SHAPE_HEIGHT * SHAPE_SCALE_Y, SHAPE_COUNT, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
  glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
  glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
  glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
  glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
  m_shapes.fill(Shape{});
  m_shapes[0][0] = 0xff; // not a color, fills the texture at the first use

  glGenTextures(1, &m_picture);
  glBindTexture(GL_TEXTURE_2D, m_picture);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
  glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
  glGenVertexArrays(1, &m_empty_vao);

  glGenTextures(1, &m_block_color);
  glBindTexture(GL_TEXTURE_2D, m_block_color);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
  glGenRenderbuffers(1, &m_block_depth);
  resize_blocks(m_view.width / m_view.block_width, m_view.height / m_view.block_height);
  int previous = 0;
  glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &previous);
  glGenFramebuffers(1, &m_block_framebuffer);
  glBindFramebuffer(GL_FRAMEBUFFER, m_block_framebuffer);
  glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, m_block_color, 0);
  glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, m_block_depth);
  bool const complete = glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
  glBindFramebuffer(GL_FRAMEBUFFER, static_cast<unsigned>(previous));
  if (!complete) {
    throw std::runtime_error("cannot create the framebuffer for the C64 style");
  }

  glGenTextures(1, &m_terrain);
  glBindTexture(GL_TEXTURE_2D, m_terrain);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);

  // One cell for each level, one after the other
  std::vector<uint32_t> indices;
  for (Level const& level : LEVELS) {
    auto const row = static_cast<uint32_t>(level.detail + 1);
    for (uint32_t y = 0; y + 1 < row; ++y) {
      for (uint32_t x = 0; x + 1 < row; ++x) {
        uint32_t const i = y * row + x;
        indices.insert(indices.end(), {i, i + 1, i + row, i + 1, i + row + 1, i + row});
      }
    }
  }
  glGenVertexArrays(1, &m_vao);
  glBindVertexArray(m_vao);
  glGenBuffers(1, &m_cells);
  glEnableVertexAttribArray(0);
  glVertexAttribDivisor(0, 1);
  glGenBuffers(1, &m_indices);
  glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, m_indices);
  glBufferData(GL_ELEMENT_ARRAY_BUFFER,
               static_cast<GLsizeiptr>(indices.size() * sizeof(indices[0])), indices.data(),
               GL_STATIC_DRAW);

  // The rings of a rock and its top, counterclockwise from outside
  std::vector<uint8_t> rock;
  for (int ring = 0; ring < 3; ++ring) {
    for (int side = 0; side < ROCK_SIDES; ++side) {
      auto const vertex = [&](int up, int i) {
        return static_cast<uint8_t>(std::min((ring + up) * ROCK_SIDES + (side + i) % ROCK_SIDES,
                                             3 * ROCK_SIDES));
      };
      rock.insert(rock.end(), {vertex(0, 0), vertex(0, 1), vertex(1, 0)});
      if (ring < 2) {
        rock.insert(rock.end(), {vertex(0, 1), vertex(1, 1), vertex(1, 0)});
      }
    }
  }
  m_rock_index_count = static_cast<int>(rock.size());
  glGenVertexArrays(1, &m_rock_vao);
  glBindVertexArray(m_rock_vao);
  glGenBuffers(1, &m_rock_indices);
  glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, m_rock_indices);
  glBufferData(GL_ELEMENT_ARRAY_BUFFER, static_cast<GLsizeiptr>(rock.size()), rock.data(),
               GL_STATIC_DRAW);
  glBindVertexArray(0);
}

Renderer::~Renderer()
{
  auto const delete_cockpit = [](CockpitBuffer& b) {
    glDeleteBuffers(1, &b.vbo);
    glDeleteVertexArrays(1, &b.vao);
  };
  delete_cockpit(m_cockpit_screens);
  delete_cockpit(m_cockpit_throttle);
  delete_cockpit(m_cockpit_stick);
  delete_cockpit(m_cockpit_shutters);
  delete_cockpit(m_cockpit_glass);
  delete_cockpit(m_cockpit_solid);
  glDeleteProgram(m_cockpit_glass_program);
  glDeleteProgram(m_cockpit_screen_program);
  glDeleteProgram(m_cockpit_program);
  glDeleteFramebuffers(1, &m_shadow_framebuffer);
  glDeleteTextures(1, &m_shadow_texture);
  glDeleteProgram(m_model_shadow_program);
  glDeleteProgram(m_picture_shadow_program);
  glDeleteFramebuffers(1, &m_photo_framebuffer);
  glDeleteTextures(1, &m_photo);
  glDeleteProgram(m_marker_program);
  glDeleteProgram(m_photo_program);
  glDeleteProgram(m_sky_program);
  glDeleteBuffers(1, &m_rock_indices);
  glDeleteVertexArrays(1, &m_rock_vao);
  glDeleteProgram(m_rock_program);
  for (Model const& model : m_models) {
    glDeleteBuffers(1, &model.vertices);
    glDeleteVertexArrays(1, &model.vao);
  }
  glDeleteFramebuffers(1, &m_block_framebuffer);
  glDeleteRenderbuffers(1, &m_block_depth);
  glDeleteTextures(1, &m_block_color);
  glDeleteProgram(m_surroundings_program);
  glDeleteProgram(m_panel_program);
  glDeleteProgram(m_billboard_program);
  glDeleteProgram(m_model_program);
  glDeleteBuffers(1, &m_indices);
  glDeleteBuffers(1, &m_cells);
  glDeleteTextures(1, &m_terrain);
  glDeleteVertexArrays(1, &m_vao);
  glDeleteVertexArrays(1, &m_empty_vao);
  glDeleteTextures(1, &m_picture);
  glDeleteTextures(1, &m_shape_texture);
  glDeleteProgram(m_object_program);
  glDeleteProgram(m_landscape_program);
  glDeleteProgram(m_picture_program);
}

void Renderer::resize_blocks(int width, int height)
{
  if (width == m_block_width && height == m_block_height) {
    return;
  }
  glBindTexture(GL_TEXTURE_2D, m_block_color);
  glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
  glBindRenderbuffer(GL_RENDERBUFFER, m_block_depth);
  glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, width, height);
  m_block_width = width;
  m_block_height = height;
}

size_t Renderer::object_count(RiftView const& view) const
{
  // The original does not show the hulks further away. If things have to fade in,
  // it is too late to begin when the game shows them.
  bool const only_game = m_view_distance == ViewDistance::ORIGINAL && !m_smooth_colors;
  return only_game ? RiftView::GAME_OBJECTS : view.objects.size();
}

Renderer::Haze Renderer::haze(RiftCamera const& camera, RiftObject const& object) const
{
  bool const original = m_view_distance == ViewDistance::ORIGINAL;
  float const end = info(m_view_distance).cells;
  auto const distance = static_cast<float>(std::hypot(object.x - camera.x, object.y - camera.y));
  bool const has_fog = m_smooth_colors || !(original || m_c64_style);
  // The same as in the shader of the landscape
  float const fog = has_fog ? smoothstep(FOG_START * end, end, distance) : 0;
  if (!object.is_fixed()) {
    // Saucers shoot from any distance, do not hide them
    return {std::min(fog, MAX_ENEMY_FOG), 1};
  }
  if (!has_fog) {
    return {0, original || distance < end ? 1.0f : 0.0f};
  }
  // Fog alone would leave a shape in the color of the sky on the landscape
  return {fog, 1 - smoothstep(0.6f * end, end, distance)};
}

void Renderer::update_mesh(GameMemory memory)
{
  if (m_landscape.update(memory)) {
    auto const& heights = m_landscape.heights();
    auto const& slopes = m_landscape.slopes();
    std::vector<std::array<float, 3>> texels(heights.size());
    for (size_t i = 0; i < texels.size(); ++i) {
      texels[i] = {heights[i], slopes[i][0], slopes[i][1]};
    }
    glBindTexture(GL_TEXTURE_2D, m_terrain);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB32F, m_landscape.width(), m_landscape.height(), 0,
                 GL_RGB, GL_FLOAT, texels.data());
    m_photo_colors.fill(-1);
  }
}

RiftView Renderer::above_ground(Machine const& machine, RiftView view)
{
  constexpr double MIN_HEIGHT = 5;
  // Bumps are smaller near the eyes, see SURFACE
  double const bumps = m_jagged * double(GROUND_BUMPS);
  if (machine.game() == Game::FRACTALUS) {
    update_mesh(machine.memory());
    RiftCamera& camera = view.camera;
    camera.height =
      std::max(camera.height, m_landscape.height_at(camera.x, camera.y) + MIN_HEIGHT + bumps);
  }
  return view;
}

void Renderer::update_photo(Machine const& machine)
{
  update_mesh(machine.memory());
  std::array<int, 3> const colors = {machine.ground_color(), machine.ridge_color(),
                                     static_cast<int>(m_planet)};
  if (colors == m_photo_colors) {
    return;
  }

  int previous = 0;
  glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &previous);
  if (m_photo == 0) {
    glGenTextures(1, &m_photo);
    glBindTexture(GL_TEXTURE_2D, m_photo);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, PHOTO_WIDTH, PHOTO_HEIGHT, 0, GL_RGBA,
                 GL_UNSIGNED_BYTE, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glGenFramebuffers(1, &m_photo_framebuffer);
    glBindFramebuffer(GL_FRAMEBUFFER, m_photo_framebuffer);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, m_photo, 0);
  }
  std::array<int, 4> viewport{};
  glGetIntegerv(GL_VIEWPORT, viewport.data());
  glBindFramebuffer(GL_FRAMEBUFFER, m_photo_framebuffer);
  glViewport(0, 0, PHOTO_WIDTH, PHOTO_HEIGHT);

  constexpr Matrix IDENTITY = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
  unsigned const program =
    machine.game() == Game::EIDOLON ? cave().map_program() : m_photo_program;
  auto const uniform = [&](char const* name) { return glGetUniformLocation(program, name); };
  glUseProgram(program);
  glBindTexture(GL_TEXTURE_2D, m_terrain);
  glUniform1i(uniform("terrain"), 0);
  glUniform3i(uniform("map"), Landscape::DETAIL, m_landscape.min_x(), m_landscape.min_y());
  glUniform1i(uniform("periodic"), m_landscape.periodic());
  glUniform4fv(uniform("view"), 1, photo_cells(machine.game()).data());
  glUniform3fv(uniform("ground"), 1, m_scenery.ground.data());
  glUniform3fv(uniform("ridge"), 1, m_scenery.ridge.data());
  glUniformMatrix4fv(uniform("matrix"), 1, GL_FALSE, IDENTITY.data());
  glUniform4f(uniform("corners"), -1, -1, 1, 1);
  glBindVertexArray(m_empty_vao);
  glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);

  glBindTexture(GL_TEXTURE_2D, m_photo);
  glGenerateMipmap(GL_TEXTURE_2D);
  glBindFramebuffer(GL_FRAMEBUFFER, static_cast<unsigned>(previous));
  glViewport(viewport[0], viewport[1], viewport[2], viewport[3]);
  m_photo_colors = colors;
}

void Renderer::draw_minimap(Machine const& machine, RiftView const& view, Matrix const& matrix,
                            std::array<float, 4> const& corners)
{
  update_photo(machine);
  auto const [left, bottom, right, top] = corners;
  auto const [west, south, east, north] = photo_cells(machine.game());
  float const cell_x = (right - left) / (east - west);
  float const cell_y = (top - bottom) / (north - south);
  auto const use_program = [&](unsigned program) {
    glUseProgram(program);
    glUniformMatrix4fv(glGetUniformLocation(program, "matrix"), 1, GL_FALSE, matrix.data());
  };
  auto const draw = [&](unsigned program, float x0, float y0, float x1, float y1) {
    glUniform4f(glGetUniformLocation(program, "corners"), x0, y0, x1, y1);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
  };
  glEnable(GL_BLEND);
  glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
  glBindVertexArray(m_empty_vao);

  // The border is a marker that is only paper
  float const border_x = PHOTO_BORDER * (north - south) * cell_x;
  float const border_y = PHOTO_BORDER * (north - south) * cell_y;
  use_program(m_marker_program);
  glUniform1i(glGetUniformLocation(m_marker_program, "kind"), -1);
  draw(m_marker_program, left - border_x, bottom - border_y, right + border_x, top + border_y);
  use_program(m_panel_program);
  glActiveTexture(GL_TEXTURE0);
  glBindTexture(GL_TEXTURE_2D, m_photo);
  glUniform1i(glGetUniformLocation(m_panel_program, "panel"), 0);
  draw(m_panel_program, left, bottom, right, top);

  use_program(m_marker_program);
  float const marker_size = 1.5f * (east - west) / (PHOTO_CELLS[2] - PHOTO_CELLS[0]);
  auto const draw_single_marker = [&](int kind, double x, double y) {
    float const size = marker_size;
    auto const place_x = static_cast<float>(x);
    auto const place_y = static_cast<float>(y);
    if (place_x < west || place_x > east || place_y < south || place_y > north) {
      return;
    }
    glUniform1i(glGetUniformLocation(m_marker_program, "kind"), kind);
    float const center_x = left + (place_x - west) * cell_x;
    float const center_y = bottom + (place_y - south) * cell_y;
    draw(m_marker_program, center_x - size * cell_x, center_y - size * cell_y,
         center_x + size * cell_x, center_y + size * cell_y);
  };
  auto const draw_marker = [&](int kind, double x, double y) {
    if (!m_landscape.periodic()) {
      draw_single_marker(kind, x, y);
      return;
    }
    constexpr int SIZE = fractalus::WORLD_SIZE;
    x -= SIZE * std::floor(x / SIZE);
    y -= SIZE * std::floor(y / SIZE);
    for (int j = -1; j <= 1; ++j) {
      for (int i = -1; i <= 1; ++i) {
        draw_single_marker(kind, x + i * SIZE, y + j * SIZE);
      }
    }
  };
  if (m_minimap == Minimap::OBJECTS && m_game == Game::EIDOLON) {
    auto const draw_colored = [&](int kind, int color, double x, double y) {
      glUniform3fv(glGetUniformLocation(m_marker_program, "object"), 1,
                   to_rgb(machine.palette()[color]).data());
      draw_marker(kind, x, y);
    };
    for (eidolon::Item const& item : eidolon::read_items(machine.memory().ram)) {
      using Kind = eidolon::Item::Kind;
      draw_colored(item.kind == Kind::FIREBALL ? 4 : item.kind == Kind::JEWEL ? 5 : 6, item.color,
                   item.x, item.y);
    }
    for (RiftObject const& object : view.objects) {
      if (object.visible && object.kind != RiftObject::Kind::FIREBALL) {
        draw_colored(2, object.color, object.x, object.y);
      }
    }
  } else if (m_minimap == Minimap::OBJECTS) {
    for (RiftObject const& object : view.objects) {
      if (object.visible) {
        glUniform3fv(glGetUniformLocation(m_marker_program, "object"), 1,
                     to_rgb(machine.palette()[object_color(machine, object)]).data());
        using Kind = RiftObject::Kind;
        int const kind = object.kind == Kind::HULK || object.kind == Kind::WRECK    ? 1
                         : object.kind == Kind::SAUCER || object.kind == Kind::GUN ? 2
                                                                                   : 3;
        if (object.kind != Kind::BLAST) {
          draw_marker(kind, object.x, object.y);
        }
      }
    }
  }
  glUniform2f(glGetUniformLocation(m_marker_program, "forward"),
              static_cast<float>(std::sin(view.camera.heading)),
              static_cast<float>(std::cos(view.camera.heading)));
  draw_marker(0, view.camera.x, view.camera.y);
  glDisable(GL_BLEND);
}

void Renderer::update_shapes(GameMemory memory)
{
  std::array<Shape, SHAPE_COUNT> shapes;
  for (int i = 0; i < SHAPE_COUNT; ++i) {
    shapes[static_cast<size_t>(i)] =
      memory.is_fractalus() ? fractalus::read_shape(memory.ram, i) : read_shape(memory.ram, i);
  }
  glBindTexture(GL_TEXTURE_2D_ARRAY, m_shape_texture);
  if (shapes == m_shapes) {
    return;
  }
  for (int i = 0; i < SHAPE_COUNT; ++i) {
    auto const image = smooth_shape(shapes[static_cast<size_t>(i)]);
    glTexSubImage3D(GL_TEXTURE_2D_ARRAY, 0, 0, 0, i, SHAPE_WIDTH * SHAPE_SCALE_X,
                    SHAPE_HEIGHT * SHAPE_SCALE_Y, 1, GL_RGBA, GL_UNSIGNED_BYTE, image.data());
  }
  glGenerateMipmap(GL_TEXTURE_2D_ARRAY);
  m_shapes = shapes;
}

void Renderer::update_models()
{
  for (size_t i = 0; i < m_models.size(); ++i) {
    Model& model = m_models[i];
    if (model.vao != 0 && model.shape == m_shapes[i]) {
      continue;
    }
    if (model.vao == 0) {
      glGenVertexArrays(1, &model.vao);
      glGenBuffers(1, &model.vertices);
      glBindVertexArray(model.vao);
      glBindBuffer(GL_ARRAY_BUFFER, model.vertices);
      auto const attribute = [](GLuint index, int size, size_t offset) {
        glVertexAttribPointer(index, size, GL_FLOAT, GL_FALSE, sizeof(ModelVertex),
                              reinterpret_cast<void const*>(offset));
        glEnableVertexAttribArray(index);
      };
      attribute(0, 3, offsetof(ModelVertex, x));
      attribute(1, 3, offsetof(ModelVertex, nx));
      attribute(2, 2, offsetof(ModelVertex, around_x));
      attribute(3, 4, offsetof(ModelVertex, center));
    }
    auto const vertices = build_model(m_shapes[i]);
    glBindBuffer(GL_ARRAY_BUFFER, model.vertices);
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(vertices.size() * sizeof(ModelVertex)),
                 vertices.data(), GL_STATIC_DRAW);
    model.count = static_cast<int>(vertices.size());
    model.shape = m_shapes[i];
  }
}

void Renderer::set_ground_fog_uniforms(Machine const& machine, RiftCamera const& camera,
                                       double time, unsigned program)
{
  auto const uniform = [&](char const* name) { return glGetUniformLocation(program, name); };
  glUniform1i(uniform("ground_fog"), m_ground_fog);
  if (!m_ground_fog) {
    return;
  }
  GameMemory const ram = machine.memory();
  // Light gray, or with some of the sky if colors do not have to be those of the C64
  auto color = m_scenery.fog;
  if (m_planet == Planet::ORIGINAL) {
    color = to_rgb(machine.palette()[15]);
    auto const sky = to_rgb(machine.palette()[rift_sky_color(ram)]);
    for (size_t i = 0; i < color.size(); ++i) {
      if (!m_c64_style) {
        color[i] = 0.55f * color[i] + 0.45f * sky[i];
      }
      color[i] *= m_scenery.light[i];
    }
  }
  glUniform3fv(uniform("fog_color"), 1, color.data());
  glUniform3f(uniform("fog_camera"), static_cast<float>(camera.x), static_cast<float>(camera.y),
              static_cast<float>(camera.height / 128));

  // Small banks are a bit faster, so the shape changes on the way. The noise
  // repeats after 64.
  double const from = rift_wind_from(ram);
  double const travel = rift_wind_travel(time);
  auto const drift = [&](double direction, double scale) {
    return static_cast<float>(std::fmod(-direction * travel * scale, 64.0));
  };
  glUniform4f(uniform("fog_drift"), drift(std::sin(from), 1), drift(std::cos(from), 1),
              drift(std::sin(from), 3 * 1.25), drift(std::cos(from), 3 * 1.25));
}

void Renderer::set_fog_place(unsigned program, RiftCamera const& camera,
                             RiftObject const& object, RiftModel const& place)
{
  glUniform4f(glGetUniformLocation(program, "fog_place"), place.x - static_cast<float>(camera.x),
              place.y - static_cast<float>(camera.y),
              (place.height - static_cast<float>(camera.height)) / 128,
              SHAPE_HEIGHT * place.row / 128);
  glUniform1f(glGetUniformLocation(program, "fog_limit"),
              object.is_fixed() ? 1 : MAX_ENEMY_FOG);
}

void Renderer::set_object_colors(Machine const& machine, unsigned program)
{
  auto const set_color = [&](char const* name, int color) {
    glUniform3fv(glGetUniformLocation(program, name), 1,
                 to_rgb(machine.palette()[color]).data());
  };
  glUniform1i(glGetUniformLocation(program, "shapes"), 0);
  glUniform1i(glGetUniformLocation(program, "c64_style"), m_c64_style);
  glUniform1i(glGetUniformLocation(program, "small_dots"), machine.game() == Game::FRACTALUS);
  set_color("black", 0);
  set_color("white", 1);
  glUniform3fv(glGetUniformLocation(program, "sky"), 1, m_scenery.horizon.data());
}

void Renderer::update_scenery(Machine const& machine)
{
  GameMemory const ram = machine.memory();
  auto const sky = to_rgb(machine.palette()[rift_sky_color(ram)]);
  m_scenery = make_scenery(m_planet, m_time_of_day, to_rgb(machine.palette()[machine.ground_color()]),
                           to_rgb(machine.palette()[machine.ridge_color()]), sky);
  if (is_rift_sky_flash(ram)) {
    m_scenery.horizon = sky;
    m_scenery.flat_sky = true;
  }
  if (m_c64_style) {
    m_scenery.flat_sky = true;
  }
}

void Renderer::set_sky_uniforms(unsigned program)
{
  auto const set = [&](char const* name, std::array<float, 3> const& value) {
    glUniform3fv(glGetUniformLocation(program, name), 1, value.data());
  };
  set("sky", m_scenery.horizon);
  set("zenith", m_scenery.zenith);
  set("halo", m_scenery.halo);
  set("sun", m_scenery.sun);
  glUniform1i(glGetUniformLocation(program, "flat_sky"), m_scenery.flat_sky);
  glUniform1f(glGetUniformLocation(program, "height_scale"), height_scale());
}

void Renderer::draw_sky(RiftCamera const& camera, Matrix const& matrix)
{
  if (m_scenery.flat_sky) {
    return;
  }
  unsigned const program = m_sky_program;
  glUseProgram(program);
  glUniformMatrix4fv(glGetUniformLocation(program, "matrix"), 1, GL_FALSE, matrix.data());
  glUniform3f(glGetUniformLocation(program, "camera"), static_cast<float>(camera.x),
              static_cast<float>(camera.y), static_cast<float>(camera.height / 128));
  set_sky_uniforms(program);
  glUniform3fv(glGetUniformLocation(program, "disc"), 1, m_scenery.disc.data());
  glUniform1i(glGetUniformLocation(program, "stars"), m_scenery.stars);
  glBindVertexArray(m_empty_vao);
  glDrawArrays(GL_TRIANGLE_STRIP, 0, 14);
}

void Renderer::set_object_light(unsigned program, RiftCamera const& camera,
                                RiftObject const& object)
{
  auto light = object.kind == RiftObject::Kind::SAUCER ? m_scenery.enemy_light
                                                       : m_scenery.object_light;
  if (m_headlight && m_scenery.lamp_on_objects) {
    // The same beam as in the shader of the landscape, but things stand upright in it
    double const x = object.x - camera.x;
    double const y = object.y - camera.y;
    double const range = std::hypot(x, y);
    double const ahead = (x * std::sin(camera.heading) + y * std::cos(camera.heading)) /
                         std::max(range, 1e-4);
    float const beam =
      smoothstep(0.45f, 1, static_cast<float>(ahead)) /
      (1 + m_scenery.lamp_falloff * static_cast<float>(range * range));
    constexpr std::array<float, 3> LAMP = {1.15f, 1.0f, 0.75f};
    for (size_t i = 0; i < light.size(); ++i) {
      light[i] = std::min(light[i] + LAMP[i] * beam, 1.0f);
    }
  }
  glUniform3fv(glGetUniformLocation(program, "light"), 1, light.data());
}

void Renderer::update_shadows(Machine const& machine, RiftView const& view, double time)
{
  m_shadows.clear();
  if (!m_object_shadows) {
    return;
  }
  RiftCamera const& camera = view.camera;
  update_shapes(machine.memory());
  if (m_solid_objects) {
    update_models();
  }

  // Not as long as they would be with a very low sun, they would be far away from
  // the saucers
  constexpr float LOWEST_SUN = 0.35f;
  float const flat = std::hypot(m_scenery.sun[0], m_scenery.sun[1]);
  float const east = m_scenery.sun[0] / flat;
  float const north = m_scenery.sun[1] / flat;
  float const steep = std::max(m_scenery.sun[2] / flat, LOWEST_SUN);
  float const length = std::hypot(1.0f, steep);
  float const across = 1 / length; // horizontal part of the direction
  float const up = steep / length;
  m_shadow_sun = {east * across, north * across, up};

  int previous = 0;
  glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &previous);
  std::array<int, 4> viewport{};
  glGetIntegerv(GL_VIEWPORT, viewport.data());
  bool const scissor = glIsEnabled(GL_SCISSOR_TEST);
  if (m_shadow_texture == 0) {
    glGenTextures(1, &m_shadow_texture);
    glBindTexture(GL_TEXTURE_2D_ARRAY, m_shadow_texture);
    for (int level = 0; level < SHADOW_LEVELS; ++level) {
      glTexImage3D(GL_TEXTURE_2D_ARRAY, level, GL_R8, SHADOW_SIZE >> level, SHADOW_SIZE >> level,
                   MAX_SHADOWS, 0, GL_RED, GL_UNSIGNED_BYTE, nullptr);
    }
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MAX_LEVEL, SHADOW_LEVELS - 1);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glGenFramebuffers(1, &m_shadow_framebuffer);
  }
  glBindFramebuffer(GL_FRAMEBUFFER, m_shadow_framebuffer);
  glDisable(GL_SCISSOR_TEST);
  glViewport(0, 0, SHADOW_SIZE, SHADOW_SIZE);
  glClearColor(0, 0, 0, 0);

  unsigned const program = m_solid_objects ? m_model_shadow_program : m_picture_shadow_program;
  auto const uniform = [&](char const* name) { return glGetUniformLocation(program, name); };
  glUseProgram(program);
  glActiveTexture(GL_TEXTURE0);
  glBindTexture(GL_TEXTURE_2D_ARRAY, m_shape_texture);
  glUniform1i(uniform("shapes"), 0);
  glUniform1f(uniform("nearer"), 0);

  size_t const count = object_count(view);
  for (size_t i = 0; i < count; ++i) {
    RiftObject const& object = view.objects[i];
    float const opacity = haze(camera, object).opacity;
    // Also those behind the camera, their shadows can be in front of it
    RiftModel place;
    if (!object.visible || object.kind == RiftObject::Kind::ROBOT || opacity <= 0 ||
        !rift_model(camera, object, time, place, true)) {
      continue;
    }
    // A sphere around the whole model, which is up to 24 columns wide and deep
    float const size = 21 * place.column;
    float const height = place.height + SHAPE_HEIGHT / 2.0f * place.row;
    auto const layer = static_cast<int>(m_shadows.size());
    m_shadows.push_back({{place.x - static_cast<float>(camera.x),
                          place.y - static_cast<float>(camera.y), height / 128, size},
                         opacity});

    // Seen from the sun: x is horizontal, y at a right angle to both
    std::array<std::array<float, 3>, 2> const axes = {
      {{north, -east, 0}, {-east * up, -north * up, across}}};
    Matrix matrix{};
    for (size_t row = 0; row < axes.size(); ++row) {
      auto const [x, y, z] = axes[row];
      matrix[row] = x / size;
      matrix[4 + row] = y / size;
      matrix[8 + row] = z / size / 128;
      matrix[12 + row] = -(x * place.x + y * place.y + z * height / 128) / size;
    }
    matrix[15] = 1;

    glFramebufferTextureLayer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, m_shadow_texture, 0, layer);
    glClear(GL_COLOR_BUFFER_BIT);
    glUniformMatrix4fv(uniform("matrix"), 1, GL_FALSE, matrix.data());
    glUniform3f(uniform("origin"), place.x, place.y, place.height);
    glUniform1f(uniform("shape"), static_cast<float>(object.shape));
    glUniform1f(uniform("dissolved"), static_cast<float>(object.dissolved));
    if (m_solid_objects) {
      glUniform2f(uniform("scale"), place.column, place.row);
      glUniform2f(uniform("right"), place.right_x, place.right_y);
      glUniform2f(uniform("lean"), place.lean_x, place.lean_y);
      Model const& model = m_models[static_cast<size_t>(object.shape)];
      glBindVertexArray(model.vao);
      glDrawArrays(GL_TRIANGLES, 0, model.count);
    } else {
      // The picture turned to the sun
      float const half_width = SHAPE_WIDTH / 2.0f * place.column;
      glUniform3f(uniform("size"), north * half_width, -east * half_width,
                  SHAPE_HEIGHT * place.row);
      glBindVertexArray(m_empty_vao);
      glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    }
  }
  if (!m_shadows.empty()) {
    glBindTexture(GL_TEXTURE_2D_ARRAY, m_shadow_texture);
    glGenerateMipmap(GL_TEXTURE_2D_ARRAY);
  }

  glBindFramebuffer(GL_FRAMEBUFFER, static_cast<unsigned>(previous));
  glViewport(viewport[0], viewport[1], viewport[2], viewport[3]);
  if (scissor) {
    glEnable(GL_SCISSOR_TEST);
  }
}

void Renderer::set_shadow_uniforms(unsigned program)
{
  // Always its own unit, samplers of different types cannot share one
  glUniform1i(glGetUniformLocation(program, "shadows"), 1);
  glUniform1i(glGetUniformLocation(program, "shadow_count"), static_cast<int>(m_shadows.size()));
  if (m_shadows.empty()) {
    return;
  }
  glActiveTexture(GL_TEXTURE1);
  glBindTexture(GL_TEXTURE_2D_ARRAY, m_shadow_texture);
  glActiveTexture(GL_TEXTURE0);
  std::array<std::array<float, 4>, MAX_SHADOWS> places{};
  std::array<float, MAX_SHADOWS> strengths{};
  for (size_t i = 0; i < m_shadows.size(); ++i) {
    places[i] = m_shadows[i].place;
    strengths[i] = m_shadows[i].strength;
  }
  glUniform4fv(glGetUniformLocation(program, "shadow_places"), MAX_SHADOWS, places[0].data());
  glUniform1fv(glGetUniformLocation(program, "shadow_strengths"), MAX_SHADOWS, strengths.data());
  glUniform3fv(glGetUniformLocation(program, "shadow_sun"), 1, m_shadow_sun.data());
}

void Renderer::draw_models(Machine const& machine, RiftView const& view, double time,
                           Matrix const& matrix, bool all_around)
{
  unsigned const program = m_model_program;
  auto const uniform = [&](char const* name) { return glGetUniformLocation(program, name); };
  auto const set_color = [&](char const* name, int color) {
    glUniform3fv(uniform(name), 1, to_rgb(machine.palette()[color]).data());
  };
  RiftCamera const& camera = view.camera;

  update_shapes(machine.memory());
  update_models();
  glUseProgram(program);
  glUniformMatrix4fv(uniform("matrix"), 1, GL_FALSE, matrix.data());
  glUniform3f(uniform("camera"), static_cast<float>(camera.x), static_cast<float>(camera.y),
              static_cast<float>(camera.height));
  set_object_colors(machine, program);
  glUniform3fv(uniform("sun"), 1, m_scenery.sun.data());
  glUniform1f(uniform("height_scale"), height_scale());
  glUniform3f(uniform("camera_scale"), 1, 1, 1 / height_scale());
  set_ground_fog_uniforms(machine, view.camera, time, program);

  glEnable(GL_DEPTH_TEST);
  glEnable(GL_BLEND);
  glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
  size_t const count = object_count(view);
  for (size_t i = 0; i < count; ++i) {
    RiftObject const& object = view.objects[i];
    RiftModel place;
    Haze const air = haze(camera, object);
    if (!object.visible || air.opacity <= 0 ||
        !rift_model(camera, object, time, place, all_around)) {
      continue;
    }
    glUniform3f(uniform("origin"), place.x, place.y, place.height);
    glUniform2f(uniform("scale"), place.column, place.row);
    glUniform2f(uniform("right"), place.right_x, place.right_y);
    glUniform2f(uniform("lean"), place.lean_x, place.lean_y);
    glUniform1f(uniform("nearer"), place.nearer);
    set_fog_place(program, camera, object, place);
    set_object_light(program, camera, object);
    glUniform1f(uniform("shape"), static_cast<float>(object.shape));
    glUniform1f(uniform("fog"), air.fog);
    glUniform1f(uniform("opacity"), air.opacity);
    glUniform1f(uniform("dissolved"), static_cast<float>(object.dissolved));
    set_color("object", object_color(machine, object));
    Model const& model = m_models[static_cast<size_t>(object.shape)];
    glBindVertexArray(model.vao);
    glDrawArrays(GL_TRIANGLES, 0, model.count);
  }
  glDisable(GL_BLEND);
  glDisable(GL_DEPTH_TEST);
}

void Renderer::draw_objects(Machine const& machine, RiftView const& view, double time,
                            std::array<float, 4> const& window)
{
  std::vector<std::pair<RiftSprite, RiftObject const*>> sprites;
  size_t const count = object_count(view);
  for (size_t i = 0; i < count; ++i) {
    RiftObject const& object = view.objects[i];
    RiftSprite sprite;
    if (object.visible && haze(view.camera, object).opacity > 0 &&
        rift_sprite(view.camera, object, sprite, m_view.height, m_c64_style)) {
      sprites.emplace_back(sprite, &object);
    }
  }
  std::sort(sprites.begin(), sprites.end(),
            [](auto const& a, auto const& b) { return a.first.depth > b.first.depth; });

  unsigned const program = m_object_program;
  auto const set_color = [&](char const* name, int color) {
    glUniform3fv(glGetUniformLocation(program, name), 1,
                 to_rgb(machine.palette()[color]).data());
  };
  glUseProgram(program);
  glUniform4fv(glGetUniformLocation(program, "window"), 1, window.data());
  update_shapes(machine.memory());
  set_object_colors(machine, program);
  set_ground_fog_uniforms(machine, view.camera, time, program);

  glEnable(GL_DEPTH_TEST);
  glDepthMask(GL_FALSE);
  glEnable(GL_BLEND);
  glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
  glBindVertexArray(m_empty_vao);
  for (auto const& [sprite, object] : sprites) {
    glUniform4f(glGetUniformLocation(program, "area"), sprite.left, sprite.bottom, sprite.right,
                sprite.top);
    glUniform1f(glGetUniformLocation(program, "z"), sprite.z);
    if (RiftModel place; rift_model(view.camera, *object, time, place)) {
      set_fog_place(program, view.camera, *object, place);
    }
    set_object_light(program, view.camera, *object);
    glUniform1f(glGetUniformLocation(program, "shape"), static_cast<float>(object->shape));
    Haze const air = haze(view.camera, *object);
    glUniform1f(glGetUniformLocation(program, "fog"), air.fog);
    glUniform1f(glGetUniformLocation(program, "opacity"), air.opacity);
    glUniform1f(glGetUniformLocation(program, "dissolved"),
                static_cast<float>(object->dissolved));
    set_color("object", object_color(machine, *object));
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
  }
  glDisable(GL_BLEND);
  glDepthMask(GL_TRUE);
  glDisable(GL_DEPTH_TEST);
}

void Renderer::draw_billboards(Machine const& machine, RiftView const& view, double time,
                               Matrix const& matrix)
{
  RiftCamera const& camera = view.camera;
  std::vector<std::pair<RiftModel, RiftObject const*>> places;
  size_t const count = object_count(view);
  for (size_t i = 0; i < count; ++i) {
    RiftObject const& object = view.objects[i];
    RiftModel place;
    if (object.visible && haze(camera, object).opacity > 0 &&
        rift_model(camera, object, time, place, true)) {
      places.emplace_back(place, &object);
    }
  }
  std::sort(places.begin(), places.end(),
            [](auto const& a, auto const& b) { return a.first.depth > b.first.depth; });

  unsigned const program = m_billboard_program;
  auto const uniform = [&](char const* name) { return glGetUniformLocation(program, name); };
  update_shapes(machine.memory());
  glUseProgram(program);
  glUniformMatrix4fv(uniform("matrix"), 1, GL_FALSE, matrix.data());
  set_object_colors(machine, program);
  set_ground_fog_uniforms(machine, view.camera, time, program);

  glEnable(GL_DEPTH_TEST);
  glDepthMask(GL_FALSE);
  glEnable(GL_BLEND);
  glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
  glBindVertexArray(m_empty_vao);
  for (auto const& [place, object] : places) {
    // Always seen from the front. The distance is that to the seat, both eyes
    // have to see the same picture.
    float const half_width = SHAPE_WIDTH / 2.0f * place.column / place.depth;
    glUniform3f(uniform("origin"), place.x, place.y, place.height);
    glUniform3f(uniform("size"), (place.y - static_cast<float>(camera.y)) * half_width,
                (static_cast<float>(camera.x) - place.x) * half_width, SHAPE_HEIGHT * place.row);
    glUniform1f(uniform("nearer"), place.nearer);
    set_fog_place(program, camera, *object, place);
    set_object_light(program, camera, *object);
    glUniform1f(uniform("shape"), static_cast<float>(object->shape));
    Haze const air = haze(camera, *object);
    glUniform1f(uniform("fog"), air.fog);
    glUniform1f(uniform("opacity"), air.opacity);
    glUniform1f(uniform("dissolved"), static_cast<float>(object->dissolved));
    glUniform3fv(uniform("object"), 1, to_rgb(machine.palette()[object_color(machine, *object)]).data());
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
  }
  glDisable(GL_BLEND);
  glDepthMask(GL_TRUE);
  glDisable(GL_DEPTH_TEST);
}

void Renderer::draw_landscape(Machine const& machine, RiftCamera const& camera,
                              double time, Matrix const& matrix, bool all_around)
{
  update_mesh(machine.memory());

  auto const& sky = m_scenery.horizon;

  glClearColor(sky[0], sky[1], sky[2], 1);
  glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
  draw_sky(camera, matrix);
  glEnable(GL_DEPTH_TEST);

  float const view_distance = info(m_view_distance).cells;
  bool const blocks = m_c64_style && !all_around;
  // For the landscape and the rocks on it
  auto const use_program = [&](unsigned program) {
    glUseProgram(program);
    glUniformMatrix4fv(glGetUniformLocation(program, "matrix"), 1, GL_FALSE, matrix.data());
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, m_terrain);
    glUniform1i(glGetUniformLocation(program, "terrain"), 0);
    glUniform3i(glGetUniformLocation(program, "map"), Landscape::DETAIL, m_landscape.min_x(),
                m_landscape.min_y());
    glUniform1i(glGetUniformLocation(program, "periodic"), m_landscape.periodic());
    glUniform2f(glGetUniformLocation(program, "roughness"), static_cast<float>(m_jagged) * GROUND_BUMPS,
                static_cast<float>(m_jagged) * MOUNTAIN_BUMPS);
    glUniform2f(glGetUniformLocation(program, "origin"), static_cast<float>(camera.x),
                static_cast<float>(camera.y));
    set_sky_uniforms(program);
    glUniform3fv(glGetUniformLocation(program, "ground"), 1, m_scenery.ground.data());
    glUniform3fv(glGetUniformLocation(program, "ridge"), 1, m_scenery.ridge.data());
    // Fractalus has one color for all of the ground, the other one is only for outlines
    bool const one_color = m_game == Game::FRACTALUS && m_planet == Planet::ORIGINAL;
    glUniform3fv(glGetUniformLocation(program, "distant"), 1,
                 (one_color ? m_scenery.ground : m_scenery.ridge).data());
    glUniform1f(glGetUniformLocation(program, "view_distance"), view_distance);
    glUniform1f(glGetUniformLocation(program, "fog_start"), FOG_START * view_distance);
    glUniform1i(glGetUniformLocation(program, "original_distance"),
                m_view_distance == ViewDistance::ORIGINAL);
    glUniform1i(glGetUniformLocation(program, "c64_style"), m_c64_style);
    glUniform1i(glGetUniformLocation(program, "smooth_colors"), m_smooth_colors);
    glUniform1i(glGetUniformLocation(program, "grid_lines"), m_grid_lines);
    glUniform1i(glGetUniformLocation(program, "ground_light"), m_ground_light);
    glUniform1i(glGetUniformLocation(program, "haze"), m_haze);
    glUniform1i(glGetUniformLocation(program, "headlight"), m_headlight);
    glUniform3fv(glGetUniformLocation(program, "sunlight"), 1, m_scenery.light.data());
    glUniform1f(glGetUniformLocation(program, "relief"), m_scenery.relief);
    glUniform2f(glGetUniformLocation(program, "lamp"), m_scenery.lamp, m_scenery.lamp_falloff);
    glUniform3fv(glGetUniformLocation(program, "lava"), 1, m_scenery.lava.data());
    glUniform1i(glGetUniformLocation(program, "ground_texture"), m_ground_texture);
    glUniform1f(glGetUniformLocation(program, "eye_height"),
                static_cast<float>(camera.height / 128));
    glUniform2f(glGetUniformLocation(program, "forward"),
                static_cast<float>(std::sin(camera.heading)),
                static_cast<float>(std::cos(camera.heading)));
    set_ground_fog_uniforms(machine, camera, time, program);
    glUniform1i(glGetUniformLocation(program, "blocks"), blocks);
    set_shadow_uniforms(program);
  };
  unsigned const program = m_landscape_program;
  use_program(program);

  // Sort the visible cells by level. Without bumps there is nothing to see in the
  // finest ones.
  std::array<std::vector<std::array<float, 2>>, LEVELS.size()> cells;
  double const forward_x = std::sin(camera.heading);
  double const forward_y = std::cos(camera.heading);
  int first_x = Landscape::MIN_X;
  int first_y = Landscape::MIN_Y;
  int last_x = first_x + Landscape::CHUNKS_X * Landscape::CHUNK;
  int last_y = first_y + Landscape::CHUNKS_Y * Landscape::CHUNK;
  if (m_landscape.periodic()) { // no end in any direction
    int const reach = static_cast<int>(std::ceil(view_distance * 1.5f)) + 1;
    first_x = static_cast<int>(std::floor(camera.x)) - reach;
    first_y = static_cast<int>(std::floor(camera.y)) - reach;
    last_x = first_x + 2 * reach + 1;
    last_y = first_y + 2 * reach + 1;
  }
  for (int y = first_y; y < last_y; ++y) {
    for (int x = first_x; x < last_x; ++x) {
      double const x0 = x;
      double const y0 = y;
      double const distance = std::hypot(camera.x - std::clamp(camera.x, x0, x0 + 1),
                                         camera.y - std::clamp(camera.y, y0, y0 + 1));
      if (distance > view_distance * 1.5) { // corners of the original's square
        continue;
      }
      double const in_front =
        (x0 + 0.5 - camera.x) * forward_x + (y0 + 0.5 - camera.y) * forward_y;
      if (!all_around && in_front < -0.75) { // more than half of the diagonal
        continue;
      }
      size_t level = 0;
      while (distance >= LEVELS[level].end ||
             (m_jagged == 0 && LEVELS[level].detail > Landscape::DETAIL)) {
        ++level;
      }
      cells[level].push_back({static_cast<float>(x0), static_cast<float>(y0)});
    }
  }

  glBindVertexArray(m_vao);
  glBindBuffer(GL_ARRAY_BUFFER, m_cells);
  glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, nullptr);
  size_t first_index = 0;
  for (size_t i = 0; i < LEVELS.size(); ++i) {
    Level const& level = LEVELS[i];
    int const indices = level.detail * level.detail * 6;
    if (!cells[i].empty()) {
      glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(cells[i].size() * sizeof(cells[i][0])),
                   cells[i].data(), GL_STREAM_DRAW);
      glUniform1i(glGetUniformLocation(program, "detail"), level.detail);
      // Done a bit earlier, as the distances are not exact
      glUniform2f(glGetUniformLocation(program, "morph"), level.start, level.end - 0.02f);
      glDrawElementsInstanced(GL_TRIANGLES, indices, GL_UNSIGNED_INT,
                              reinterpret_cast<void const*>(first_index * sizeof(uint32_t)),
                              static_cast<GLsizei>(cells[i].size()));
    }
    first_index += static_cast<size_t>(indices);
  }
  if (m_small_rocks) {
    use_program(m_rock_program);
    draw_rocks(camera, matrix, blocks);
  }
  glDisable(GL_DEPTH_TEST);
}

void Renderer::draw_rocks(RiftCamera const& camera, Matrix const& matrix, bool blocks)
{
  unsigned const program = m_rock_program;

  // The level of detail that the landscape has nearby
  Level const& level = *std::find_if(
    LEVELS.begin(), LEVELS.end(),
    [&](Level const& l) { return m_jagged != 0 || l.detail <= Landscape::DETAIL; });
  glUniform1i(glGetUniformLocation(program, "detail"), level.detail);
  glUniform2f(glGetUniformLocation(program, "morph"), level.start, level.end - 0.02f);

  std::array<int, 4> viewport{};
  glGetIntegerv(GL_VIEWPORT, viewport.data());
  // Length of a row for x or y of the matrix, heights are in other units
  auto const focal_length = [&](size_t row) {
    return std::hypot(matrix[row], matrix[4 + row], matrix[8 + row] * 128);
  };
  float const area = focal_length(0) * static_cast<float>(viewport[2]) * focal_length(1) *
                     static_cast<float>(viewport[3]);
  glUniform1f(glGetUniformLocation(program, "pixel_size"), 2 / std::sqrt(area));
  glUniform2f(glGetUniformLocation(program, "pixel_fade"), blocks ? 0.1f : 0.015f,
              blocks ? 0.4f : 0.05f);

  glEnable(GL_CULL_FACE);
  glEnable(GL_BLEND);
  // The picture itself stays opaque
  glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ZERO, GL_ONE);
  glBindVertexArray(m_rock_vao);
  auto const draw = [&](int squares, float end) {
    int const reach = static_cast<int>(std::ceil(static_cast<float>(squares) * end));
    int const row = 2 * reach + 1;
    glUniform1i(glGetUniformLocation(program, "squares"), squares);
    glUniform1f(glGetUniformLocation(program, "end"), end);
    glUniform1i(glGetUniformLocation(program, "row"), row);
    glUniform2i(glGetUniformLocation(program, "first_square"),
                static_cast<int>(std::floor(camera.x * squares)) - reach,
                static_cast<int>(std::floor(camera.y * squares)) - reach);
    glDrawElementsInstanced(GL_TRIANGLES, m_rock_index_count, GL_UNSIGNED_BYTE, nullptr,
                            row * row);
  };
  if (blocks) { // smaller ones would be lost between the pixels
    draw(24, 1.0f);
  } else {
    draw(40, 1.0f);
    draw(110, 0.5f);
  }
  glDisable(GL_BLEND);
  glDisable(GL_CULL_FACE);
}

void Renderer::begin_picture(Machine const& machine)
{
  m_game = machine.game();
  m_view = view_window(m_game);
  update_scenery(machine);
  machine.render_indexed(m_pixels);
  glActiveTexture(GL_TEXTURE0);
  glBindTexture(GL_TEXTURE_2D, m_picture);
  glTexImage2D(GL_TEXTURE_2D, 0, GL_R8UI, machine.width(), machine.height(), 0, GL_RED_INTEGER,
               GL_UNSIGNED_BYTE, m_pixels.data());

  glUseProgram(m_picture_program);
  std::array<std::array<float, 3>, 16> palette{};
  std::transform(machine.palette(), machine.palette() + 16, palette.begin(), to_rgb);
  glUniform3fv(glGetUniformLocation(m_picture_program, "palette"), 16, palette[0].data());
  glUniform1i(glGetUniformLocation(m_picture_program, "picture"), 0);
}

void Renderer::draw_picture(Area const& area, Matrix const& matrix,
                            std::array<float, 4> const& corners)
{
  unsigned const program = m_picture_program;
  glBindTexture(GL_TEXTURE_2D, m_picture);
  glUseProgram(program);
  glUniform1i(glGetUniformLocation(program, "overlay"), 0);
  glUniform4f(glGetUniformLocation(program, "area"), static_cast<float>(area[0]),
              static_cast<float>(area[1]), static_cast<float>(area[2]),
              static_cast<float>(area[3]));
  glUniformMatrix4fv(glGetUniformLocation(program, "matrix"), 1, GL_FALSE, matrix.data());
  glUniform4fv(glGetUniformLocation(program, "corners"), 1, corners.data());
  glBindVertexArray(m_empty_vao);
  glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
}

void Renderer::draw_overlay(Machine const& machine, RiftCamera const& camera, Matrix const& matrix,
                            std::array<float, 4> const& corners, Struts struts)
{
  if (struts == Struts::ONLY && m_game != Game::FRACTALUS) {
    return;
  }
  unsigned const program = m_picture_program;
  RiftFrame const& frame = machine.rift_frame();
  RiftCamera const& picture_camera = frame.view.camera;
  glBindTexture(GL_TEXTURE_2D, m_picture);
  glUseProgram(program);
  glUniform4f(glGetUniformLocation(program, "area"), static_cast<float>(m_view.x),
              static_cast<float>(m_view.y), static_cast<float>(m_view.width),
              static_cast<float>(m_view.height));
  glUniform1i(glGetUniformLocation(program, "struts"), static_cast<int>(struts));
  glUniform1i(glGetUniformLocation(program, "fractalus"), m_game == Game::FRACTALUS);
  glUniform1i(glGetUniformLocation(program, "beam"), frame.beam);
  auto const figure = m_game == Game::FRACTALUS ? fractalus::pilot_area(machine.sys().ram)
                                                : std::array<float, 4>{};
  glUniform4fv(glGetUniformLocation(program, "figure"), 1, figure.data());
  glUniformMatrix4fv(glGetUniformLocation(program, "matrix"), 1, GL_FALSE, matrix.data());
  glUniform4fv(glGetUniformLocation(program, "corners"), 1, corners.data());
  glUniform1i(glGetUniformLocation(program, "robot"), frame.robot_sprites);
  glUniform1i(glGetUniformLocation(program, "overlay"), 1);
  glUniform3ui(glGetUniformLocation(program, "landscape"), rift_sky_color(machine.memory()),
               machine.ground_color(), machine.ridge_color());
  glUniform1f(glGetUniformLocation(program, "yaw"),
              static_cast<float>(std::remainder(camera.heading - picture_camera.heading,
                                                2 * 3.14159265358979)));
  glUniform2f(glGetUniformLocation(program, "tilt"),
              static_cast<float>(camera.tilt - picture_camera.tilt),
              static_cast<float>(camera.roll - picture_camera.roll));
  glUniform1i(glGetUniformLocation(program, "rotated_overlay"),
              !(m_c64_style && m_picture_size != PictureSize::COCKPIT) ||
                struts == Struts::NONE);
  glUniform1f(glGetUniformLocation(program, "view_half_height"), m_view.height / 2.0f);
  glUniform2f(glGetUniformLocation(program, "old_tilt"), static_cast<float>(picture_camera.tilt),
              static_cast<float>(picture_camera.roll));
  double const pitch = std::atan(camera.tilt / RIFT_FOCAL_LENGTH);
  double const roll = std::atan(camera.roll / RIFT_FOCAL_LENGTH);
  glUniform2f(glGetUniformLocation(program, "new_pitch"), static_cast<float>(std::cos(pitch)),
              static_cast<float>(std::sin(pitch)));
  glUniform2f(glGetUniformLocation(program, "new_roll"), static_cast<float>(std::cos(roll)),
              static_cast<float>(std::sin(roll)));
  glBindVertexArray(m_empty_vao);
  glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
}

CaveRenderer& Renderer::cave()
{
  if (!m_cave) {
    m_cave = std::make_unique<CaveRenderer>();
  }
  return *m_cave;
}

void Renderer::draw_cave(Machine const& machine, RiftView const& view, double time,
                         Matrix const& matrix, bool all_around)
{
  update_mesh(machine.memory());
  CaveRenderer::Style style;
  style.c64 = m_c64_style;
  style.blocks = m_c64_style && !all_around;
  style.smooth = m_smooth_colors;
  style.smooth_shading = m_smooth_shading;
  style.lines = m_grid_lines;
  style.headlight = m_headlight;
  style.mist = m_ground_fog;
  style.texture = m_ground_texture;
  style.jagged = m_jagged;
  style.distance = info(m_view_distance).cells;
  cave().draw(machine, view, time, matrix, style, m_terrain, m_landscape);
}

void Renderer::draw_blocks()
{
  constexpr Matrix IDENTITY = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
  // Not glBlitFramebuffer(), that cannot scale into a multisampled window
  glUseProgram(m_panel_program);
  glActiveTexture(GL_TEXTURE0);
  glBindTexture(GL_TEXTURE_2D, m_block_color);
  glUniform1i(glGetUniformLocation(m_panel_program, "panel"), 0);
  glUniformMatrix4fv(glGetUniformLocation(m_panel_program, "matrix"), 1, GL_FALSE,
                     IDENTITY.data());
  glUniform4f(glGetUniformLocation(m_panel_program, "corners"), -1, -1, 1, 1);
  glBindVertexArray(m_empty_vao);
  glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
}

void Renderer::draw_cave_window(Machine const& machine, RiftView const& view, double time,
                                int width, int height)
{
  constexpr Matrix IDENTITY = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
  constexpr float LINES = 160;       // of the picture in the window
  constexpr float MIN_COLUMNS = 240; // for narrow windows
  constexpr float PANEL_HEIGHT = 0.2f; // of the window
  constexpr float PANEL_WIDTH = 0.92f; // at most
  constexpr float PANEL_BORDER = 0.025f;

  auto const w = static_cast<float>(width);
  auto const h = static_cast<float>(height);
  float const lines = std::max(LINES, MIN_COLUMNS * PIXEL_ASPECT * h / w);
  float const columns = lines / PIXEL_ASPECT * w / h;
  // Without the panel the horizon is in the middle
  float const horizon = m_cockpit ? 0.12f : 0;
  Matrix matrix{};
  rift_matrix(view.camera, matrix.data(), m_view.height);
  for (size_t i = 0; i < matrix.size(); i += 4) {
    matrix[i] *= static_cast<float>(m_view.width) / columns;
    matrix[i + 1] =
      matrix[i + 1] * static_cast<float>(m_view.height) / lines + horizon * matrix[i + 3];
  }

  int target = 0;
  glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &target);
  if (m_c64_style) {
    resize_blocks(static_cast<int>(std::lround(columns / static_cast<float>(m_view.block_width))),
                  static_cast<int>(std::lround(lines / static_cast<float>(m_view.block_height))));
    glBindFramebuffer(GL_FRAMEBUFFER, m_block_framebuffer);
    glViewport(0, 0, m_block_width, m_block_height);
  }
  draw_cave(machine, view, time, matrix, false);
  if (m_c64_style) {
    glBindFramebuffer(GL_FRAMEBUFFER, static_cast<unsigned>(target));
    glViewport(0, 0, width, height);
    draw_blocks();
  }
  if (m_cockpit) {
    float const panel_height =
      std::min(PANEL_HEIGHT * h, PANEL_WIDTH * w / CaveRenderer::PANEL_SHAPE);
    float const x = panel_height * CaveRenderer::PANEL_SHAPE / w;
    float const bottom = -1 + 2 * PANEL_BORDER;
    cave().draw_panel(machine, m_picture, IDENTITY, {-x, bottom, x, bottom + 2 * panel_height / h});
  }
}

Renderer::Placement Renderer::place_picture(int picture_width, int picture_height, int width,
                                            int height) const
{
  auto const w = static_cast<float>(picture_width);
  auto const h = static_cast<float>(picture_height);
  /** Largest number of lines per line of the picture for an area of that size */
  auto const fit = [&](float columns, float lines) {
    return std::min(static_cast<float>(width) / (columns * PIXEL_ASPECT),
                    static_cast<float>(height) / lines);
  };
  if (m_picture_size == PictureSize::INTEGER && width >= picture_width &&
      height >= picture_height) {
    // The width that is closest to the right shape, as far as there is space
    float const scale_y = std::floor(fit(w, h));
    float const scale_x = std::min(std::round(scale_y * PIXEL_ASPECT),
                       std::floor(static_cast<float>(width) / w));
    return {std::floor((static_cast<float>(width) - w * scale_x) / 2),
            std::floor((static_cast<float>(height) - h * scale_y) / 2), scale_x, scale_y};
  }
  // Without the border of the C64, which is outside of the window or what is left
  // beside the screen
  constexpr int LINES = SCREEN_BOTTOM - SCREEN_TOP;
  float const scale_y = fit(VIEW_WIDTH, LINES);
  float const scale_x = scale_y * PIXEL_ASPECT;
  return {static_cast<float>(width) / 2 - (VIEW_X + VIEW_WIDTH / 2.0f) * scale_x,
          static_cast<float>(height) / 2 - (SCREEN_TOP + LINES / 2.0f) * scale_y, scale_x,
          scale_y};
}

Renderer::Area Renderer::world_area(Placement const& place, int width, int height) const
{
  static constexpr int MAX_BORDER = 2048; // for windows with a very unusual shape
  if (m_picture_size != PictureSize::FULL && m_cockpit) {
    return {m_view.x, m_view.y, m_view.width, m_view.height};
  }
  // Whole blocks, so that those of the C64 style are where they always are
  auto const blocks = [](float pixels, int size) {
    int const count = static_cast<int>(std::ceil(pixels / static_cast<float>(size)));
    return std::clamp(count * size, 0, MAX_BORDER);
  };
  float const columns = static_cast<float>(width) / place.scale_x;
  float const lines = static_cast<float>(height) / place.scale_y;
  float const first_column = -place.left / place.scale_x;
  float const first_line = -place.top / place.scale_y;
  auto const number = [](int value) { return static_cast<float>(value); };
  int const left = blocks(number(m_view.x) - first_column, m_view.block_width);
  int const right =
    blocks(first_column + columns - number(m_view.x + m_view.width), m_view.block_width);
  int const above = blocks(number(m_view.y) - first_line, m_view.block_height);
  int const below = blocks(first_line + lines - number(m_view.bottom()), m_view.block_height);
  return {m_view.x - left, m_view.y - above, left + m_view.width + right,
          above + m_view.height + below};
}

void Renderer::init_cockpit()
{
  if (m_cockpit_ready) {
    return;
  }
  CockpitMesh const mesh = build_cockpit(m_game);
  m_stick_pivot = mesh.stick_pivot;
  m_throttle_pivot = mesh.throttle_pivot;

  auto const upload_solid = [](CockpitBuffer& buf, std::vector<CockpitVertex> const& vertices) {
    buf.count = static_cast<int>(vertices.size());
    if (vertices.empty()) {
      return;
    }
    glGenVertexArrays(1, &buf.vao);
    glGenBuffers(1, &buf.vbo);
    glBindVertexArray(buf.vao);
    glBindBuffer(GL_ARRAY_BUFFER, buf.vbo);
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(vertices.size() * sizeof(CockpitVertex)),
                 vertices.data(), GL_STATIC_DRAW);
    auto const attr = [](GLuint idx, int size, size_t offset) {
      glVertexAttribPointer(idx, size, GL_FLOAT, GL_FALSE, sizeof(CockpitVertex),
                            reinterpret_cast<void const*>(offset));
      glEnableVertexAttribArray(idx);
    };
    attr(0, 3, offsetof(CockpitVertex, x));
    attr(1, 3, offsetof(CockpitVertex, nx));
    attr(2, 3, offsetof(CockpitVertex, r));
    attr(3, 4, offsetof(CockpitVertex, rough));
    attr(4, 4, offsetof(CockpitVertex, u));
  };

  upload_solid(m_cockpit_solid, mesh.solid);
  upload_solid(m_cockpit_glass, mesh.glass);
  upload_solid(m_cockpit_shutters, mesh.shutters);
  upload_solid(m_cockpit_stick, mesh.stick);
  upload_solid(m_cockpit_throttle, mesh.throttle);

  m_cockpit_screens.count = static_cast<int>(mesh.screens.size());
  if (!mesh.screens.empty()) {
    glGenVertexArrays(1, &m_cockpit_screens.vao);
    glGenBuffers(1, &m_cockpit_screens.vbo);
    glBindVertexArray(m_cockpit_screens.vao);
    glBindBuffer(GL_ARRAY_BUFFER, m_cockpit_screens.vbo);
    glBufferData(GL_ARRAY_BUFFER,
                 static_cast<GLsizeiptr>(mesh.screens.size() * sizeof(CockpitScreenVertex)),
                 mesh.screens.data(), GL_STATIC_DRAW);
    auto const attr = [](GLuint idx, int size, size_t offset) {
      glVertexAttribPointer(idx, size, GL_FLOAT, GL_FALSE, sizeof(CockpitScreenVertex),
                            reinterpret_cast<void const*>(offset));
      glEnableVertexAttribArray(idx);
    };
    attr(0, 3, offsetof(CockpitScreenVertex, x));
    attr(1, 2, offsetof(CockpitScreenVertex, u));
    attr(2, 4, offsetof(CockpitScreenVertex, area_x));
    attr(3, 1, offsetof(CockpitScreenVertex, kind));
  }
  glBindVertexArray(0);
  m_cockpit_ready = true;
}

void Renderer::draw_cockpit_3d(Machine const& machine, RiftView const& view, double time,
                               vr::Eye const& eye, bool shutters)
{
  init_cockpit();

  constexpr double COCKPIT_NEAR = 0.04;
  constexpr double COCKPIT_FAR = 10.0;
  constexpr Matrix IDENTITY = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};

  auto const to_float = [](vr::Matrix const& matrix) {
    Matrix result{};
    std::transform(matrix.begin(), matrix.end(), result.begin(),
                   [](double v) { return static_cast<float>(v); });
    return result;
  };
  Matrix const vp = to_float(vr::multiply(vr::projection(eye, COCKPIT_NEAR, COCKPIT_FAR), eye.view));
  vr::Matrix const inv_eye = vr::inverse(eye.view);
  std::array<float, 3> const eye_pos = {static_cast<float>(inv_eye[12]),
                                        static_cast<float>(inv_eye[13]),
                                        static_cast<float>(inv_eye[14])};

  // Transform world sun/moon direction into seat space (+X right, +Y up, -Z forward)
  double const ch = std::cos(view.camera.heading);
  double const sh = std::sin(view.camera.heading);
  float const sun_e = m_scenery.sun[0];
  float const sun_n = m_scenery.sun[1];
  float const sun_u = m_scenery.sun[2];
  std::array<float, 3> const sun_dir = {
    static_cast<float>(sun_e * ch - sun_n * sh),
    sun_u,
    static_cast<float>(-(sun_e * sh + sun_n * ch)),
  };

  GameMemory const ram = machine.memory();
  CockpitState const state = read_cockpit_state(ram, m_headlight);
  std::array<float, 3> flash_color = {0, 0, 0};
  if (is_rift_sky_flash(ram)) {
    flash_color = to_rgb(machine.palette()[rift_sky_color(ram)]);
  }

  // Light from outside. A flash is already the color of the horizon.
  auto const zenith = m_scenery.flat_sky ? m_scenery.horizon : m_scenery.zenith;
  float const front = std::max(-sun_dir[2], 0.0f);
  float const sides = shutters ? 0.0f : std::abs(sun_dir[0]);
  float const open = shutters ? 0.6f : 1.0f; // part of the windows
  std::array<float, 3> ground{};
  std::array<float, 3> lamp{};
  std::array<float, 3> bounce{};
  for (size_t i = 0; i < 3; ++i) {
    constexpr std::array<float, 3> LAMP = {1.0f, 0.87f, 0.65f};
    ground[i] = m_scenery.ground[i] * m_scenery.light[i] + 0.3f * m_scenery.lava[i];
    lamp[i] = state.headlight ? 2.2f * m_scenery.lamp * LAMP[i] * m_scenery.ground[i] : 0.0f;
    float const sky = 0.5f * (m_scenery.horizon[i] + zenith[i]);
    bounce[i] = open * (0.55f * sky + 0.25f * ground[i]) + 0.25f * lamp[i] +
                m_scenery.light[i] * (0.45f * front + 0.30f * sides) + 0.5f * flash_color[i];
  }

  glClear(GL_DEPTH_BUFFER_BIT);
  glEnable(GL_DEPTH_TEST);
  glDepthMask(GL_TRUE);

  // 1. Opaque 3D cockpit hull, consoles, and animated controls
  unsigned const prog = m_cockpit_program;
  glUseProgram(prog);
  auto const u = [&](char const* name) { return glGetUniformLocation(prog, name); };
  glUniformMatrix4fv(u("vp"), 1, GL_FALSE, vp.data());
  glUniformMatrix4fv(u("model"), 1, GL_FALSE, IDENTITY.data());
  glUniform3fv(u("sun_dir"), 1, sun_dir.data());
  glUniform3fv(u("sunlight"), 1, m_scenery.light.data());
  glUniform3fv(u("sky_color"), 1, m_scenery.horizon.data());
  glUniform3fv(u("zenith_color"), 1, zenith.data());
  glUniform3fv(u("ground_color"), 1, ground.data());
  glUniform3fv(u("lamp_color"), 1, lamp.data());
  glUniform3fv(u("bounce_light"), 1, bounce.data());
  glUniform1f(u("side_windows"), shutters ? 0.0f : 1.0f);
  glUniform1i(u("canopy"), m_game == Game::FRACTALUS);
  glUniform3fv(u("eye_pos"), 1, eye_pos.data());
  glUniform1f(u("attack"), state.attack ? 1.0f : 0.0f);
  glUniform1f(u("headlight"), state.headlight ? 1.0f : 0.0f);
  glUniform1f(u("time"), static_cast<float>(time));

  auto const draw_buf = [](CockpitBuffer const& buf) {
    if (buf.count > 0) {
      glBindVertexArray(buf.vao);
      glDrawArrays(GL_TRIANGLES, 0, buf.count);
    }
  };
  draw_buf(m_cockpit_solid);
  if (shutters) {
    draw_buf(m_cockpit_shutters);
  }

  // Animated rover control joystick (tilts with crosshair/steering + subtle drive vibration)
  double const vibe =
    std::abs(state.throttle) > 0.05f ? 0.0007 * std::sin(time * 52.0) : 0.0;
  double const stick_pitch = -static_cast<double>(state.stick_y) * 0.24;
  double const stick_roll = -static_cast<double>(state.stick_x) * 0.26;
  vr::Matrix const stick_rot =
    vr::multiply(vr::pose(0, 0, std::sin(stick_roll / 2), std::cos(stick_roll / 2), {0, 0, 0}),
                 vr::pose(std::sin(stick_pitch / 2), 0, 0, std::cos(stick_pitch / 2), {0, 0, 0}));
  vr::Matrix const stick_mat = vr::multiply(
    vr::pose(0, 0, 0, 1,
             {m_stick_pivot[0] + vibe, m_stick_pivot[1], m_stick_pivot[2]}),
    stick_rot);
  glUniformMatrix4fv(u("model"), 1, GL_FALSE, to_float(stick_mat).data());
  draw_buf(m_cockpit_stick);

  // Animated left-console drive throttle lever (slides forward/reverse)
  double const th_pitch = -static_cast<double>(state.throttle) * 0.22;
  double const th_slide = -static_cast<double>(state.throttle) * 0.055;
  vr::Matrix const th_mat = vr::multiply(
    vr::pose(0, 0, 0, 1, {m_throttle_pivot[0], m_throttle_pivot[1], m_throttle_pivot[2] + th_slide}),
    vr::pose(std::sin(th_pitch / 2), 0, 0, std::cos(th_pitch / 2), {0, 0, 0}));
  glUniformMatrix4fv(u("model"), 1, GL_FALSE, to_float(th_mat).data());
  draw_buf(m_cockpit_throttle);

  // 2. Live C64 displays (6 overhead CRTs, 4 option lamps, message LCD, 6 module bays)
  unsigned const sprog = m_cockpit_screen_program;
  glUseProgram(sprog);
  glActiveTexture(GL_TEXTURE0);
  glBindTexture(GL_TEXTURE_2D, m_picture);
  std::array<std::array<float, 3>, 16> palette{};
  std::transform(machine.palette(), machine.palette() + 16, palette.begin(), to_rgb);
  glUniformMatrix4fv(glGetUniformLocation(sprog, "vp"), 1, GL_FALSE, vp.data());
  glUniform1i(glGetUniformLocation(sprog, "picture"), 0);
  glUniform3fv(glGetUniformLocation(sprog, "palette"), 16, palette[0].data());
  glUniform3fv(glGetUniformLocation(sprog, "sky_color"), 1, m_scenery.horizon.data());
  glUniform3fv(glGetUniformLocation(sprog, "sunlight"), 1, m_scenery.light.data());
  draw_buf(m_cockpit_screens);

  // 3. Subtle armored canopy glass sheen (blended over the exterior view)
  unsigned const gprog = m_cockpit_glass_program;
  glUseProgram(gprog);
  auto const gu = [&](char const* name) { return glGetUniformLocation(gprog, name); };
  glUniformMatrix4fv(gu("vp"), 1, GL_FALSE, vp.data());
  glUniformMatrix4fv(gu("model"), 1, GL_FALSE, IDENTITY.data());
  glUniform3fv(gu("sun_dir"), 1, sun_dir.data());
  glUniform3fv(gu("sunlight"), 1, m_scenery.light.data());
  glUniform3fv(gu("sky_color"), 1, m_scenery.horizon.data());
  glUniform3fv(gu("flash_color"), 1, flash_color.data());
  glUniform3fv(gu("eye_pos"), 1, eye_pos.data());
  glEnable(GL_BLEND);
  glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
  glDepthMask(GL_FALSE);
  draw_buf(m_cockpit_glass);
  glDepthMask(GL_TRUE);
  glDisable(GL_BLEND);
  glDisable(GL_DEPTH_TEST);
}

void Renderer::draw(Machine const& machine, std::optional<RiftView> const& game_view, double time,
                    int width, int height)
{
  auto const view = game_view ? std::optional{above_ground(machine, *game_view)} : std::nullopt;
  constexpr Matrix IDENTITY = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
  constexpr std::array<float, 4> WHOLE_VIEWPORT = {-1, -1, 1, 1};

  int const picture_width = machine.width();
  int const picture_height = machine.height();

  Placement const place = place_picture(picture_width, picture_height, width, height);

  /** Set the viewport to an area of the picture on whole pixels */
  auto const set_area = [&](Area const& area) {
    auto const [x, y, w, h] = area;
    auto const column = [&](int i) {
      return static_cast<int>(std::lround(place.left + static_cast<float>(i) * place.scale_x));
    };
    auto const line = [&](int i) {
      return static_cast<int>(std::lround(place.top + static_cast<float>(i) * place.scale_y));
    };
    int const x0 = column(x);
    int const x1 = column(x + w);
    int const y0 = line(y);
    int const y1 = line(y + h);
    glViewport(x0, height - y1, x1 - x0, y1 - y0);
    glScissor(x0, height - y1, x1 - x0, y1 - y0);
  };

  glDisable(GL_SCISSOR_TEST);
  glViewport(0, 0, width, height);
  glClearColor(0, 0, 0, 1);
  glClear(GL_COLOR_BUFFER_BIT);

  begin_picture(machine);
  bool const eidolon = m_game == Game::EIDOLON;
  if (view && eidolon &&
      (m_picture_size == PictureSize::COCKPIT || m_picture_size == PictureSize::FULL ||
       !m_cockpit)) {
    draw_cave_window(machine, *view, time, width, height);
  } else if (view && m_picture_size == PictureSize::COCKPIT) {
    // Full 3D perspective from the pilot's seat of the Scavenger Mk IV Surface Rover
    auto const to_float = [](vr::Matrix const& matrix) {
      Matrix result{};
      std::transform(matrix.begin(), matrix.end(), result.begin(),
                     [](double v) { return static_cast<float>(v); });
      return result;
    };
    vr::Eye const eye = cockpit_desktop_eye(width, height);
    vr::Matrix scene{};
    rift_scene_matrix(view->camera, scene.data());
    Matrix const matrix =
      to_float(vr::multiply(vr::projection(eye, RIFT_NEAR, RIFT_FAR),
                            vr::multiply(eye.view, scene)));
    update_shadows(machine, *view, time);
    glViewport(0, 0, width, height);
    draw_landscape(machine, view->camera, time, matrix, true);
    if (m_solid_objects) {
      draw_models(machine, *view, time, matrix, true);
    } else {
      draw_billboards(machine, *view, time, matrix);
    }

    // Crosshair and laser shots at infinity, aligned with the front windshield
    Matrix const overlay_matrix = to_float(vr::multiply(
      vr::projection(eye, 0.05, 100.0), vr::pose(0, 0, 0, 1, {0, 0, -1.0})));
    double const line = 1.0 / RIFT_FOCAL_LENGTH;
    double const col = line * double(PIXEL_ASPECT);
    std::array<float, 4> const view_corners = {
      static_cast<float>(-(m_view.width / 2.0) * col),
      static_cast<float>(-(m_view.height / 2.0) * line),
      static_cast<float>((m_view.width / 2.0) * col),
      static_cast<float>((m_view.height / 2.0) * line),
    };
    draw_overlay(machine, view->camera, overlay_matrix, view_corners, Struts::NONE);

    if (m_cockpit) {
      draw_cockpit_3d(machine, *view, time, eye, false);
    }
  } else {
    glUniform1i(glGetUniformLocation(m_picture_program, "smooth_edges"), 0);
    Area const whole = {0, 0, picture_width, picture_height};
    set_area(whole);
    draw_picture(whole, IDENTITY, WHOLE_VIEWPORT);

    if (view) {
      // The projection is that of the cockpit's window, move it to where that is in
      // the whole area
      Area const world = world_area(place, width, height);
      auto const world_width = static_cast<float>(world[2]);
      auto const world_height = static_cast<float>(world[3]);
      std::array<float, 4> const window = {
        static_cast<float>(m_view.width) / world_width,
        static_cast<float>(m_view.height) / world_height,
        static_cast<float>(2 * m_view.x + m_view.width - 2 * world[0]) / world_width - 1,
        1 - static_cast<float>(2 * m_view.y + m_view.height - 2 * world[1]) / world_height};
      Matrix matrix{};
      rift_matrix(view->camera, matrix.data(), m_view.height, m_c64_style);
      for (size_t i = 0; i < matrix.size(); i += 4) {
        matrix[i] = window[0] * matrix[i] + window[2] * matrix[i + 3];
        matrix[i + 1] = window[1] * matrix[i + 1] + window[3] * matrix[i + 3];
      }
      if (!eidolon) {
        update_shadows(machine, *view, time);
      }
      int target = 0;
      glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &target);
      if (m_c64_style) {
        resize_blocks(world[2] / m_view.block_width, world[3] / m_view.block_height);
        glBindFramebuffer(GL_FRAMEBUFFER, m_block_framebuffer);
        glViewport(0, 0, m_block_width, m_block_height);
      } else {
        set_area(world);
        glEnable(GL_SCISSOR_TEST);
      }
      if (eidolon) {
        draw_cave(machine, *view, time, matrix, false);
      } else {
        draw_landscape(machine, view->camera, time, matrix, false);
      }
      if (eidolon) { // has drawn them already
      } else if (m_solid_objects) {
        draw_models(machine, *view, time, matrix, false);
      } else if (m_game == Game::FRACTALUS && !m_c64_style) {
        draw_billboards(machine, *view, time, matrix);
      } else {
        draw_objects(machine, *view, time, window);
      }
      if (m_c64_style) {
        glBindFramebuffer(GL_FRAMEBUFFER, static_cast<unsigned>(target));
        set_area(world);
        draw_blocks();
        glEnable(GL_SCISSOR_TEST);
      }
      if (m_picture_size == PictureSize::FULL && m_cockpit) { // the landscape has covered it
        for (Area const& area : cockpit_areas(m_view)) {
          set_area(area);
          draw_picture(area, IDENTITY, WHOLE_VIEWPORT);
        }
      }
      if (!eidolon) {
        set_area({m_view.x, m_view.y, m_view.width, m_view.height});
        draw_overlay(machine, view->camera, IDENTITY, WHOLE_VIEWPORT,
                     m_cockpit ? Struts::VISIBLE : Struts::NONE);
      }
      glDisable(GL_SCISSOR_TEST);
    }
  }
  if (m_minimap != Minimap::OFF && machine.in_rift()) {
    // In the space of the whole window, the border is outside of the area
    auto const [x, y, w, h] = MINIMAP_AREA;
    auto const column = [&](int i) {
      return 2 * (place.left + static_cast<float>(i) * place.scale_x) / static_cast<float>(width) - 1;
    };
    auto const line = [&](int i) {
      return 1 - 2 * (place.top + static_cast<float>(i) * place.scale_y) / static_cast<float>(height);
    };
    glViewport(0, 0, width, height);
    draw_minimap(machine, view ? *view : machine.rift_frame().view, IDENTITY,
                 {column(x), line(y + h), column(x + w), line(y)});
  }
  glBindVertexArray(0);
}

void Renderer::draw_eye(Machine const& machine, std::optional<RiftView> const& game_view,
                        double time, vr::Eye const& eye, int width, int height, unsigned menu)
{
  auto const view = game_view ? std::optional{above_ground(machine, *game_view)} : std::nullopt;
  // Metres. The eyes are then 2 m above the ground in the rover, and mountains of
  // Fractalus are 300 m high. The caves are 6 m high.
  double const CELL_SIZE = machine.game() == Game::FRACTALUS ? 200
                           : machine.game() == Game::EIDOLON ? 7.5
                                                             : 32;
  constexpr double COCKPIT_DISTANCE = 0.8;
  constexpr double SCREEN_DISTANCE = 2;   // of the pictures outside of a rift
  constexpr double SCREEN_SCALE = 0.7;
  constexpr double NEAR = 0.05;
  constexpr double FAR = 100;

  auto const to_float = [](vr::Matrix const& matrix) {
    Matrix result{};
    std::transform(matrix.begin(), matrix.end(), result.begin(),
                   [](double v) { return static_cast<float>(v); });
    return result;
  };
  /** Rectangle at a distance, the middle of the 3D view is straight ahead. From
      the seat an area has the size it has for the game's projection. */
  auto const corners = [&](Area const& area, double scale) {
    double const x = m_view.x + m_view.width / 2.0;
    double const y = m_view.y + m_view.height / 2.0;
    double const line = scale / RIFT_FOCAL_LENGTH;
    double const column = line * double(PIXEL_ASPECT);
    return std::array<float, 4>{
      static_cast<float>((area[0] - x) * column),
      static_cast<float>((y - area[1] - area[3]) * line),
      static_cast<float>((area[0] + area[2] - x) * column),
      static_cast<float>((y - area[1]) * line),
    };
  };
  vr::Matrix const projection = vr::projection(eye, NEAR, FAR);
  auto const at_distance = [&](vr::Matrix const& eye_view, double distance) {
    return to_float(
      vr::multiply(projection, vr::multiply(eye_view, vr::pose(0, 0, 0, 1, {0, 0, -distance}))));
  };

  glDisable(GL_SCISSOR_TEST);
  glViewport(0, 0, width, height);
  Area const whole = {0, 0, machine.width(), machine.height()};
  bool const cockpit = machine.in_rift();
  double const distance = cockpit ? COCKPIT_DISTANCE : SCREEN_DISTANCE;
  double const scale = distance * (cockpit ? 1 : SCREEN_SCALE);
  Matrix const picture_matrix = at_distance(eye.view, distance);

  begin_picture(machine);
  glUniform1i(glGetUniformLocation(m_picture_program, "smooth_edges"), 1);
  if (view) {
    vr::Matrix scene{};
    rift_scene_matrix(view->camera, scene.data());
    Matrix const matrix = to_float(
      vr::multiply(vr::projection(eye, RIFT_NEAR, RIFT_FAR),
                   vr::multiply(vr::scale_distance(eye.view, 1 / CELL_SIZE), scene)));
    if (m_game == Game::EIDOLON) {
      draw_cave(machine, *view, time, matrix, true);
      if (m_cockpit) {
        // Below the view and turned up to the eyes
        constexpr float WIDTH = 0.66f; // metres
        constexpr float HEIGHT = WIDTH / CaveRenderer::PANEL_SHAPE;
        double const tilt = -32 * 3.14159265358979 / 180;
        vr::Matrix const place =
          vr::pose(std::sin(tilt / 2), 0, 0, std::cos(tilt / 2), {0, -0.42, -0.78});
        m_cave->draw_panel(machine, m_picture,
                           to_float(vr::multiply(projection, vr::multiply(eye.view, place))),
                           {-WIDTH / 2, -HEIGHT / 2, WIDTH / 2, HEIGHT / 2});
      }
    } else {
      update_shadows(machine, *view, time);
      draw_landscape(machine, view->camera, time, matrix, true);
      if (m_solid_objects) {
        draw_models(machine, *view, time, matrix, true);
      } else {
        draw_billboards(machine, *view, time, matrix);
      }

      // Crosshair and shots are at infinity, so that both eyes and any place of the
      // head see them on the target
      draw_overlay(machine, view->camera, at_distance(vr::scale_distance(eye.view, 0), 1),
                   corners({m_view.x, m_view.y, m_view.width, m_view.height}, 1), Struts::NONE);
      if (m_picture_size == PictureSize::COCKPIT) {
        if (m_cockpit) {
          draw_cockpit_3d(machine, *view, time, eye, m_black_surroundings);
        }
      } else {
        if (m_black_surroundings) {
          unsigned const program = m_surroundings_program;
          glUseProgram(program);
          glUniformMatrix4fv(glGetUniformLocation(program, "matrix"), 1, GL_FALSE,
                             picture_matrix.data());
          glUniform4fv(glGetUniformLocation(program, "corners"), 1,
                       corners({m_view.x, m_view.y, m_view.width, m_view.height}, scale).data());
          for (int ring = 0; ring < 3; ++ring) {
            glUniform1i(glGetUniformLocation(program, "ring"), ring);
            glDrawArrays(GL_TRIANGLE_STRIP, 0, 10);
          }
        }
        if (m_cockpit) {
          for (Area const& area : cockpit_areas(m_view)) {
            draw_picture(area, picture_matrix, corners(area, scale));
          }
          draw_overlay(machine, view->camera, picture_matrix,
                       corners({m_view.x, m_view.y, m_view.width, m_view.height}, scale),
                       Struts::ONLY);
        }
      }
    }
  } else {
    glClearColor(0, 0, 0, 1);
    glClear(GL_COLOR_BUFFER_BIT);
    draw_picture(whole, picture_matrix, corners(whole, scale));
  }

  if (m_minimap != Minimap::OFF && cockpit) {
    draw_minimap(machine, view ? *view : machine.rift_frame().view, picture_matrix,
                 corners(MINIMAP_AREA, scale));
  }
  if (menu) {
    unsigned const program = m_panel_program;
    glUseProgram(program);
    glBindTexture(GL_TEXTURE_2D, menu);
    glUniform1i(glGetUniformLocation(program, "panel"), 0);
    glUniformMatrix4fv(glGetUniformLocation(program, "matrix"), 1, GL_FALSE,
                       picture_matrix.data());
    glUniform4fv(glGetUniformLocation(program, "corners"), 1, corners(whole, scale).data());
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    glBindVertexArray(m_empty_vao);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    glDisable(GL_BLEND);
  }
  glBindVertexArray(0);
}
