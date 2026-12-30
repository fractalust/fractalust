// SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "cave.hpp"

#include <algorithm>
#include <cmath>
#include <string>

#include "gl_api.hpp"

unsigned link_program(char const* vertex_source, char const* fragment_source);

namespace {

#ifdef FRACTALUST_GLES
constexpr int DETAIL = 16; // quads per side of a cell
#else
constexpr int DETAIL = 32;
#endif
constexpr int MAX_LIGHTS = 8;
constexpr int SMOOTH = 4; // pixels of a creature's texture for one of the original

/** Height units that look as high as a cell is wide */
constexpr double SQUARE = 128 * RIFT_FOCAL_LENGTH / 96;

/** Pixels, lines per side/depth and up/depth in the pictures of the game */
constexpr double GAME_FOCAL = 96;
constexpr double GAME_CENTER_X = 80;
constexpr double GAME_CENTER_Y = 64;

constexpr char VERSION[] = "#version 330 core\n";

// Smooth noise in space, inserted into the shaders
constexpr char NOISE[] = R"(
float random(ivec3 pos)
{
  uint n = uint(pos.x) * 0x9e3779b1u ^ uint(pos.y) * 0x85ebca77u ^ uint(pos.z) * 0xc2b2ae3du;
  n = (n ^ n >> 15) * 0x2c1b3c6du;
  n = (n ^ n >> 12) * 0x297a2d39u;
  return float((n ^ n >> 15) & 0xffffu) / 65535.0;
}

float noise(vec3 pos)
{
  ivec3 corner = ivec3(floor(pos));
  vec3 part = pos - vec3(corner);
  part *= part * (3.0 - 2.0 * part);
  vec4 values = vec4(0.0);
  for (int z = 0; z < 2; ++z) {
    float low = mix(random(corner + ivec3(0, 0, z)), random(corner + ivec3(1, 0, z)), part.x);
    float high = mix(random(corner + ivec3(0, 1, z)), random(corner + ivec3(1, 1, z)), part.x);
    values[z] = mix(low, high, part.y);
  }
  return mix(values.x, values.y, part.z);
}
)";

constexpr char SURFACE_VERTEX[] = R"(
layout(location = 0) in vec2 cell;
uniform sampler2D terrain;  // height and slope
uniform ivec3 map;          // vertices per cell in the texture, its first cell x and y
uniform mat4 matrix;
uniform vec3 camera;        // cells, height units
uniform int detail;         // quads per side of a cell
uniform bool is_floor;
uniform float bumps;        // height units
uniform bool smooth_shading;
uniform float square;       // height units that look like the width of a cell
out vec3 position;          // cells from the camera, not distorted
out vec2 slope;
out vec3 bend;              // normal for smooth shading, not normalized
out vec2 relief;            // positive on what sticks out of the rock, fine and wide

vec3 texel(ivec2 pos)
{
  return texelFetch(terrain, clamp(pos, ivec2(0), textureSize(terrain, 0) - 1), 0).xyz;
}

vec3 terrain_at(vec2 pos)
{
  ivec2 corner = ivec2(floor(pos));
  vec2 part = pos - vec2(corner);
  return mix(mix(texel(corner), texel(corner + ivec2(1, 0)), part.x),
             mix(texel(corner + ivec2(0, 1)), texel(corner + 1), part.x), part.y);
}

// How much lower the ceiling is than around it, for the shape and not for the steepness
float hanging(vec2 pos, float reach, float height)
{
  float around =
    terrain_at(pos + vec2(reach, 0.0)).x + terrain_at(pos - vec2(reach, 0.0)).x +
    terrain_at(pos + vec2(0.0, reach)).x + terrain_at(pos - vec2(0.0, reach)).x;
  return (0.25 * around - height) / square * float(map.x) / reach /
         sqrt(1.0 + dot(slope, slope));
}

// Height with the bumps, base is the one without them
float surface_at(vec2 place, float base)
{
  float rough = noise(vec3(place * 5.0, 0.0)) + 0.5 * noise(vec3(place * 13.0, 3.0)) - 0.75;
  if (is_floor) {
    return 0.25 * bumps * (rough - 0.6);
  }
  return max(base + bumps * rough * clamp(base / 80.0, 0.0, 1.0), 0.0);
}

float surface_at(vec2 place)
{
  return surface_at(place, terrain_at((place - vec2(map.yz)) * float(map.x)).x);
}

void main()
{
  ivec2 index = ivec2(gl_VertexID % (detail + 1), gl_VertexID / (detail + 1));
  vec2 place = cell + vec2(index) / float(detail);
  vec2 pos = (place - vec2(map.yz)) * float(map.x);
  vec3 point = terrain_at(pos);
  float height = point.x;
  slope = point.yz * 128.0 / square;
  if (is_floor) {
    slope = vec2(0.0);
    relief = vec2(0.0);
  } else {
    relief = vec2(hanging(pos, 1.5, height), hanging(pos, 0.25 * float(map.x), height));
  }
  height = surface_at(place, height);
  bend = vec3(0.0);
  if (smooth_shading) {
    vec2 next = vec2(1.0 / float(detail), 0.0);
    bend = vec3(surface_at(place + next.xy) - surface_at(place - next.xy),
                surface_at(place + next.yx) - surface_at(place - next.yx),
                -2.0 * next.x * square);
    if (is_floor) {
      bend = -bend;
    }
  }
  position = vec3(place - camera.xy, (height - camera.z) / square);
  gl_Position = matrix * vec4(place, height, 1.0);
}
)";

constexpr char SURFACE_FRAGMENT[] = R"(
uniform vec3 camera;
uniform bool is_floor;
uniform vec3 rock;
uniform vec3 line_color;
uniform bool c64_style;
uniform bool smooth_colors;
uniform bool smooth_shading;
uniform bool lines;
uniform bool headlight;
uniform bool mist;
uniform bool textured;
uniform float view_distance;
uniform float time;
uniform float eye_height;   // cells, not distorted
uniform vec2 forward;
uniform int light_count;
uniform vec3 light_places[MAX_LIGHTS]; // from the camera
uniform vec3 light_colors[MAX_LIGHTS];
in vec3 position;
in vec2 slope;
in vec3 bend;
in vec2 relief;
out vec4 color;

void main()
{
  vec2 place = position.xy + camera.xy;
  float range = length(position);
  float depth = length(position.xy);

  // Arches where the game draws its lines
  float outline = 0.0;
  if (lines && !is_floor) {
    vec2 line = abs(fract(place + 0.5) - 0.5);
    // Those straight ahead are points for the game, not lines through the ceiling
    vec2 across = abs(position.xy) / max(depth, 1e-4);
    vec2 width = fwidth(place);
    line /= max(width, 1e-5);
    vec2 both = clamp(1.4 - line, 0.0, 1.0) * smoothstep(0.08, 0.3, across);
    outline = max(both.x, both.y);
    outline *= 1.0 - smoothstep(0.1, 0.4, max(width.x, width.y));
  }

  if (c64_style) {
    color = vec4(is_floor ? vec3(0.0) : mix(rock, line_color, outline), 1.0);
    return;
  }

  vec3 base = rock;
  float fade = 1.0 - smoothstep(0.35 * view_distance, view_distance, depth);
  if (smooth_colors) {
    base = is_floor ? rock * 0.12 : mix(rock, line_color, outline);
    color = vec4(base * fade * exp(-depth * 0.16), 1.0);
    return;
  }

  vec3 facet = normalize(cross(dFdx(position), dFdy(position)));
  facet *= -sign(dot(facet, position)); // always seen from the inside
  vec3 normal = is_floor ? vec3(0.0, 0.0, 1.0) : normalize(vec3(slope, -1.0));
  if (smooth_shading) {
    facet = normalize(bend); // without the edges of the triangles
  }
  normal = normalize(mix(facet, normal, 0.55));

  vec3 solid = vec3(place, position.z);
  if (textured) {
    float pixel = max(length(dFdx(solid)), length(dFdy(solid)));
    float amount = 0.55;
    float size = 3.0;
    float grain = 0.0;
    vec3 push = vec3(0.0);
    for (int i = 0; i < 5; ++i) {
      float visible = amount * (1.0 - smoothstep(0.2, 0.6, pixel * size));
      if (visible > 0.0) {
        vec3 at = solid * size;
        float here = noise(at);
        grain += visible * (2.0 * here - 1.0);
        push += visible * vec3(noise(at + vec3(0.35, 0.0, 0.0)) - here,
                               noise(at + vec3(0.0, 0.35, 0.0)) - here,
                               noise(at + vec3(0.0, 0.0, 0.35)) - here);
      }
      amount *= 0.72;
      size *= 2.6;
    }
    // Layers in the walls, wet and darker below
    float layers = noise(vec3(place * 0.7, position.z * 9.0 + 2.0 * noise(vec3(place, 5.0))));
    base *= 1.0 + 0.3 * grain + (is_floor ? 0.0 : 0.22 * (layers - 0.5));
    base *= mix(vec3(1.06, 1.0, 0.93), vec3(0.92, 0.99, 1.07), noise(vec3(place * 0.5, 9.0)));
    normal = normalize(normal - 1.3 * push);
  }
  if (is_floor) {
    base *= 0.45;
  } else {
    float above = position.z + eye_height; // the floor is in the shade of the walls
    base *= mix(0.62, 1.0, smoothstep(0.0, 0.3, above));
    base = mix(base, line_color * 0.5 + base * 0.12, 0.75 * outline);
  }

  // The lamps of the machine, and all that glows
  vec3 to_eye = -position / max(range, 1e-4);
  float facing = max(dot(normal, to_eye), 0.0);
  vec3 light = vec3(0.17, 0.18, 0.21) + vec3(1.0, 0.95, 0.86) * (0.25 + 0.75 * facing) *
               1.45 / (1.0 + 0.25 * range * range);
  if (headlight) {
    float beam = smoothstep(0.5, 1.0, dot(-to_eye.xy, forward));
    light += vec3(1.9, 1.65, 1.2) * beam * (0.2 + 0.8 * facing) / (1.0 + 0.09 * range * range);
  }
  for (int i = 0; i < light_count; ++i) {
    vec3 way = light_places[i] - position;
    float square = dot(way, way);
    float strength = max(0.15 + 0.85 * dot(normal, way) / sqrt(square + 1e-4), 0.0);
    light += light_colors[i] * strength * 0.16 / (0.05 + square) *
             (1.0 - smoothstep(1.2, 2.2, sqrt(square)));
  }
  vec3 shade = base * light;

  if (!is_floor) {
    // Hollows are darker, edges that stick out are worn and catch the light
    float hollow = clamp(-1.3 * relief.y - 0.8 * relief.x, 0.0, 1.0);
    float ridge = smoothstep(0.12, 0.7, relief.x + 0.4 * relief.y);
    shade *= (0.88 - 0.6 * hollow) * (1.0 + 0.9 * ridge);
    // Light from the caves behind it, on the last bit before the rock turns away
    vec3 shape = normalize(vec3(slope, -1.0));
    float turned = abs(dot(shape, to_eye));
    float pixels = turned / max(fwidth(turned), 1e-4);
    float edge = 1.0 - smoothstep(0.08, 0.3, abs(dot(facet, to_eye)));
    float rim = 0.55 * pow(1.0 - turned, 4.0) + 0.7 * exp(-0.35 * pixels) * edge;
    rim *= smoothstep(-0.3, 0.3, relief.y) * smoothstep(0.0, 0.25, position.z + eye_height);
    shade += (0.6 * rock + 0.1) * vec3(0.78, 0.9, 1.06) * rim * 1.3 / (1.0 + 0.1 * range * range);
  }

  if (mist) {
    // Near the floor, on the way from the eyes
    float drift = 0.65 * noise(vec3(place * 1.6 - vec2(0.05, 0.03) * time, 0.03 * time)) +
                  0.35 * noise(vec3(place * 4.3 + vec2(0.06, -0.04) * time, 0.07 * time));
    float above = position.z + eye_height;
    float amount = smoothstep(0.3, 0.75, drift) * exp(-above / 0.09) * (1.0 - exp(-1.5 * depth));
    shade = mix(shade, (0.35 * rock + 0.12) * min(light, vec3(1.0)), 0.7 * amount);
  }

  color = vec4(shade * fade, 1.0);
}
)";

constexpr char LINE_VERTEX[] = R"(
layout(location = 0) in vec3 place;
uniform mat4 matrix;
uniform vec3 eye;
void main()
{
  gl_Position = matrix * vec4(place, 1.0);
  // The game has nothing between the lines, only the next one can hide this one
  float nearer = max(1.0 - 0.6 / max(distance(place.xy, eye.xy), 0.1), 0.3);
  vec4 front = matrix * vec4(mix(eye, place, nearer), 1.0);
  if (front.w > 0.0 && gl_Position.w > 0.0) {
    gl_Position.z = front.z / front.w * gl_Position.w;
  }
}
)";

constexpr char LINE_FRAGMENT[] = R"(
uniform vec3 tint;
out vec4 color;
void main()
{
  color = vec4(tint, 1.0);
}
)";

constexpr char BILLBOARD_VERTEX[] = R"(
uniform mat4 matrix;
uniform vec3 center;        // cells, height units
uniform vec3 size;          // to the right, up
uniform vec3 eye;
uniform float nearer;       // factor for the depth test
out vec2 uv;                // -1 to 1, up
void main()
{
  uv = vec2(gl_VertexID & 1, gl_VertexID >> 1) * 2.0 - 1.0;
  vec3 place = center + vec3(size.xy * uv.x, size.z * uv.y);
  gl_Position = matrix * vec4(place, 1.0);
  if (nearer < 1.0) {
    // The same place on the screen, but in front of walls that are a bit closer
    vec4 front = matrix * vec4(mix(eye, place, nearer), 1.0);
    if (front.w > 0.0 && gl_Position.w > 0.0) {
      gl_Position.z = front.z / front.w * gl_Position.w;
    }
  }
}
)";

constexpr char BILLBOARD_FRAGMENT[] = R"(
uniform int kind;           // 0 fireball, 1 jewel, 2 creature, 3 effects
uniform vec3 tint;
uniform bool c64_style;
uniform float time;
uniform float seed;
uniform float fade;
uniform sampler2DArray creatures;
uniform sampler2D effects;
in vec2 uv;
out vec4 color;             // premultiplied

// The game has 16 dots that fly around the core, two of them always opposite
float sparks(vec2 pos, float radius)
{
  float result = 0.0;
  for (int i = 0; i < 8; ++i) {
    float n = float(i);
    float turn = time * (3.1 + 0.55 * n) + n * 2.4 + seed;
    float axis = n * 0.785 + seed;
    vec2 orbit = vec2(cos(turn), 0.42 * sin(turn)) * (0.5 + 0.055 * n);
    orbit = mat2(cos(axis), sin(axis), -sin(axis), cos(axis)) * orbit;
    float space = min(distance(pos, orbit), distance(pos, -orbit));
    result += c64_style ? step(space, radius) : exp(-space * space / (radius * radius));
  }
  return min(result, 1.0);
}

void fireball()
{
  vec2 pos = c64_style ? (floor(uv * 14.0) + 0.5) / 14.0 : uv;
  float range = length(pos);
  if (c64_style) {
    float core = step(range, 0.3);
    float dots = sparks(pos, 0.06);
    color = vec4(max(core, dots));
    color.rgb = dots > 0.0 ? vec3(1.0) : tint * core;
    return;
  }
  float flame = noise(vec3(pos * 5.0, time * 4.0 + seed)) +
                0.5 * noise(vec3(pos * 11.0, time * 7.0 - seed));
  float edge = 0.27 + 0.07 * flame;
  float core = 1.0 - smoothstep(edge - 0.05, edge, range);
  vec3 hot = mix(tint, vec3(1.0), 0.85 * (1.0 - smoothstep(0.0, 0.24, range)));
  float halo = exp(-range * 4.6) * (1.0 - smoothstep(0.7, 1.0, range));
  color = vec4(hot * (0.8 + 0.35 * flame) * core, core);
  color.rgb += tint * halo * 0.95 * (1.0 - core) + vec3(1.0) * 0.9 * sparks(pos, 0.03);
}

void jewel()
{
  vec2 pos = c64_style ? (floor(uv * 9.0) + 0.5) / 9.0 : uv;
  float range = 1.25 * abs(pos.x) + abs(pos.y);
  if (c64_style) {
    if (range > 0.72) {
      discard;
    }
    color = vec4(tint, 1.0);
    return;
  }
  float inside = 1.0 - smoothstep(0.70, 0.72, range);
  // Facets of a cut stone that turns
  float turn = time * 0.9 + seed;
  float across = pos.x / max(0.72 - abs(pos.y), 0.05) * 1.25;
  float angle = asin(clamp(across, -1.0, 1.0)) + turn;
  float facet = floor(angle * 1.27);
  float light = 0.35 + 0.65 * abs(sin(facet * 1.9 + (pos.y > 0.12 ? 0.6 : 2.1)));
  float sparkle = pow(max(sin(turn * 2.0 + facet * 2.1), 0.0), 24.0);
  float glow = exp(-length(pos) * 4.0) * (1.0 - smoothstep(0.7, 1.0, length(pos)));
  color = vec4((tint * light * 1.25 + 0.9 * sparkle) * inside, inside);
  color.rgb += tint * glow * 0.6 * (1.0 - inside);
}

void main()
{
  if (kind == 0) {
    fireball();
  } else if (kind == 1) {
    jewel();
  } else if (kind == 2) {
    color = texture(creatures, vec3(0.5 + 0.5 * uv.x, 0.5 - 0.5 * uv.y, seed));
    if (c64_style && color.a < 0.5) {
      discard;
    }
  } else {
    vec2 pos = vec2(0.5 + 0.5 * uv.x, 0.5 - 0.5 * uv.y);
    if (c64_style) {
      color = vec4(textureLod(effects, (floor(pos * vec2(160.0, 128.0)) + 0.5) /
                                         vec2(160.0, 128.0), 0.0).r);
    } else {
      float glow = 0.6 * textureLod(effects, pos, 1.5).r + 0.9 * textureLod(effects, pos, 3.0).r;
      float dots = smoothstep(0.35, 0.6, textureLod(effects, pos, 0.0).r);
      color = vec4(vec3(dots) + vec3(0.55, 0.7, 1.0) * glow, dots);
    }
  }
  color *= fade;
}
)";

constexpr char FLAT_VERTEX[] = R"(
uniform mat4 matrix;
uniform vec4 corners;       // left, bottom, right, top
out vec2 uv;                // from the top left
void main()
{
  uv = vec2(gl_VertexID & 1, gl_VertexID >> 1);
  gl_Position = matrix * vec4(mix(corners.xw, corners.zy, uv), 0.0, 1.0);
}
)";

constexpr char PANEL_FRAGMENT[] = R"(
uniform usampler2D picture;
uniform vec3 palette[16];
uniform vec4 area;          // x, y, width, height in the picture
uniform vec2 shape;         // size in lines of the picture
in vec2 uv;
out vec4 color;             // premultiplied

vec3 color_at(vec2 pos)
{
  pos = clamp(pos, vec2(0.5), area.zw - 0.5);
  return palette[texelFetch(picture, ivec2(area.xy + pos), 0).r & 15u];
}

void main()
{
  // Rounded corners
  vec2 pos = (uv - 0.5) * shape;
  const float RADIUS = 7.0;
  vec2 outside = abs(pos) - 0.5 * shape + RADIUS;
  float border = length(max(outside, 0.0)) + min(max(outside.x, outside.y), 0.0) - RADIUS;
  float pixel = max(fwidth(border), 1e-4);
  float inside = clamp(0.5 - border / pixel, 0.0, 1.0);

  // Mix neighbors only where a pixel of the screen covers both
  vec2 at = uv * area.zw;
  vec2 part = clamp((fract(at - 0.5) - 0.5) / max(fwidth(at), 1e-5) + 0.5, 0.0, 1.0);
  vec2 first = floor(at - 0.5) + 0.5;
  vec3 shade = mix(mix(color_at(first), color_at(first + vec2(1.0, 0.0)), part.x),
                   mix(color_at(first + vec2(0.0, 1.0)), color_at(first + 1.0), part.x), part.y);

  // A frame of brass
  float frame = smoothstep(-2.6 - pixel, -2.6 + pixel, border);
  float shine = 0.55 + 0.45 * sin((uv.x + 0.3 * uv.y) * 9.0) * sin(uv.x * 23.0 + 1.0);
  shade = mix(shade, mix(vec3(0.42, 0.27, 0.10), vec3(0.95, 0.78, 0.42), shine * (1.0 - uv.y * 0.6)),
              frame);
  color = vec4(shade, 1.0) * inside * 0.94;
}
)";

// An old map: ink on paper
constexpr char MAP_FRAGMENT[] = R"(
uniform sampler2D terrain;
uniform ivec3 map;
uniform vec4 view;          // left, bottom, right, top in cells
in vec2 uv;
out vec4 color;

float height_at(vec2 place)
{
  vec2 pos = (place - vec2(map.yz)) * float(map.x);
  ivec2 corner = ivec2(floor(pos));
  vec2 part = pos - vec2(corner);
  ivec2 last = textureSize(terrain, 0) - 1;
  float a = texelFetch(terrain, clamp(corner, ivec2(0), last), 0).x;
  float b = texelFetch(terrain, clamp(corner + ivec2(1, 0), ivec2(0), last), 0).x;
  float c = texelFetch(terrain, clamp(corner + ivec2(0, 1), ivec2(0), last), 0).x;
  float d = texelFetch(terrain, clamp(corner + 1, ivec2(0), last), 0).x;
  return mix(mix(a, b, part.x), mix(c, d, part.x), part.y);
}

void main()
{
  vec2 place = mix(view.xw, view.zy, uv);
  float stain = 0.6 * noise(vec3(place * 0.35, 1.0)) + 0.3 * noise(vec3(place * 1.7, 2.0)) +
                0.1 * noise(vec3(place * 14.0, 3.0));
  vec3 paper = mix(vec3(0.72, 0.58, 0.38), vec3(0.93, 0.84, 0.64), stain);
  vec2 bent = place + 0.05 * vec2(noise(vec3(place * 3.0, 4.0)), noise(vec3(place * 3.0, 7.0)));
  float height = height_at(bent);
  const float WALL = 95.0;   // a bit narrower than at the floor
  float pixel = max(fwidth(height), 1.0);
  float open = smoothstep(WALL - pixel, WALL + pixel, height);
  // Hatching in the rock next to the walls
  float near = smoothstep(4.0, 60.0, height) * (1.0 - open);
  float hatch = smoothstep(0.55, 0.8, abs(fract((place.x + place.y) * 5.0) - 0.5) * 2.0);
  vec3 ink = vec3(0.24, 0.14, 0.07);
  vec3 shade = mix(paper * 0.72, paper * 1.05, open);
  shade = mix(shade, ink, 0.55 * near * hatch);
  float wall = 1.0 - smoothstep(0.0, 1.0, abs(height - WALL) / max(14.0, 1.5 * pixel));
  shade = mix(shade, ink, 0.9 * wall);
  color = vec4(shade, 1.0);
}
)";

unsigned make_program(std::string const& vertex, std::string const& fragment)
{
  std::string const head =
    std::string(VERSION) + "#define MAX_LIGHTS " + std::to_string(MAX_LIGHTS) + "\n" + NOISE;
  return link_program((head + vertex).c_str(), (head + fragment).c_str());
}

std::array<float, 3> to_rgb(uint32_t rgba)
{
  return {static_cast<float>(rgba & 0xff) / 255.0f, static_cast<float>(rgba >> 8 & 0xff) / 255.0f,
          static_cast<float>(rgba >> 16 & 0xff) / 255.0f};
}

/** Twice the size, with smooth instead of stepped diagonals (Scale2x) */
std::vector<uint8_t> scale_twice(std::vector<uint8_t> const& pixels, int width, int height)
{
  std::vector<uint8_t> result(pixels.size() * 4);
  auto const at = [&](int x, int y) {
    return pixels[static_cast<size_t>(std::clamp(y, 0, height - 1) * width +
                                      std::clamp(x, 0, width - 1))];
  };
  for (int y = 0; y < height; ++y) {
    for (int x = 0; x < width; ++x) {
      uint8_t const center = at(x, y);
      uint8_t const above = at(x, y - 1);
      uint8_t const below = at(x, y + 1);
      uint8_t const left = at(x - 1, y);
      uint8_t const right = at(x + 1, y);
      bool const corner = above != below && left != right;
      auto const set = [&](int dx, int dy, uint8_t value) {
        result[static_cast<size_t>((2 * y + dy) * 2 * width + 2 * x + dx)] = value;
      };
      set(0, 0, corner && left == above ? left : center);
      set(1, 0, corner && above == right ? right : center);
      set(0, 1, corner && left == below ? left : center);
      set(1, 1, corner && below == right ? right : center);
    }
  }
  return result;
}

} // namespace

CaveRenderer::CaveRenderer()
{
  m_surface_program = make_program(SURFACE_VERTEX, SURFACE_FRAGMENT);
  m_line_program = make_program(LINE_VERTEX, LINE_FRAGMENT);
  m_billboard_program = make_program(BILLBOARD_VERTEX, BILLBOARD_FRAGMENT);
  m_panel_program = make_program(FLAT_VERTEX, PANEL_FRAGMENT);
  m_map_program = make_program(FLAT_VERTEX, MAP_FRAGMENT);

  std::vector<uint32_t> indices;
  constexpr uint32_t ROW = DETAIL + 1;
  for (uint32_t y = 0; y + 1 < ROW; ++y) {
    for (uint32_t x = 0; x + 1 < ROW; ++x) {
      uint32_t const i = y * ROW + x;
      indices.insert(indices.end(), {i, i + 1, i + ROW, i + 1, i + ROW + 1, i + ROW});
    }
  }
  m_index_count = static_cast<int>(indices.size());
  glGenVertexArrays(1, &m_empty_vao);
  glGenVertexArrays(1, &m_vao);
  glBindVertexArray(m_vao);
  glGenBuffers(1, &m_cells);
  glBindBuffer(GL_ARRAY_BUFFER, m_cells);
  glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, nullptr);
  glEnableVertexAttribArray(0);
  glVertexAttribDivisor(0, 1);
  glGenBuffers(1, &m_indices);
  glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, m_indices);
  glBufferData(GL_ELEMENT_ARRAY_BUFFER,
               static_cast<GLsizeiptr>(indices.size() * sizeof(indices[0])), indices.data(),
               GL_STATIC_DRAW);
  glGenVertexArrays(1, &m_line_vao);
  glBindVertexArray(m_line_vao);
  glGenBuffers(1, &m_line_vertices);
  glBindBuffer(GL_ARRAY_BUFFER, m_line_vertices);
  glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 0, nullptr);
  glEnableVertexAttribArray(0);
  glBindVertexArray(0);

  using eidolon::Picture;
  glGenTextures(1, &m_creature_texture);
  glBindTexture(GL_TEXTURE_2D_ARRAY, m_creature_texture);
  glTexImage3D(GL_TEXTURE_2D_ARRAY, 0, GL_RGBA8, Picture::WIDTH * SMOOTH, Picture::HEIGHT * SMOOTH,
               static_cast<int>(m_drawing.creatures.size()), 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
  glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
  glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
  glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
  glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

  glGenTextures(1, &m_effect_texture);
  glBindTexture(GL_TEXTURE_2D, m_effect_texture);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
}

CaveRenderer::~CaveRenderer()
{
  glDeleteTextures(1, &m_effect_texture);
  glDeleteTextures(1, &m_creature_texture);
  glDeleteBuffers(1, &m_indices);
  glDeleteBuffers(1, &m_cells);
  glDeleteBuffers(1, &m_line_vertices);
  glDeleteVertexArrays(1, &m_line_vao);
  glDeleteVertexArrays(1, &m_vao);
  glDeleteVertexArrays(1, &m_empty_vao);
  glDeleteProgram(m_map_program);
  glDeleteProgram(m_panel_program);
  glDeleteProgram(m_billboard_program);
  glDeleteProgram(m_line_program);
  glDeleteProgram(m_surface_program);
}

std::vector<CaveRenderer::Billboard> CaveRenderer::find_billboards(Machine const& machine,
                                                                   RiftView const& view) const
{
  constexpr double GUARDED = 1.6; // cells between a jewel and the creature that has it
  RiftCamera const& camera = view.camera;
  auto const range = [&](double x, double y) { return std::hypot(x - camera.x, y - camera.y); };
  std::vector<Billboard> result;
  auto const& creatures = machine.drawing().creatures;
  for (size_t i = 0; i < view.objects.size(); ++i) {
    RiftObject const& object = view.objects[i];
    int const creature = static_cast<int>(i) - eidolon::FIRST_CREATURE;
    if (!object.visible) {
      continue;
    }
    if (creature < 0) {
      result.push_back({Billboard::Kind::FIREBALL, range(object.x, object.y), object.x, object.y,
                        object.lines, object.color, object.shape});
    } else if (creatures[static_cast<size_t>(creature)].visible) {
      result.push_back({Billboard::Kind::CREATURE, range(object.x, object.y), object.x, object.y,
                        0, object.color, creature});
    }
  }
  size_t const moving = result.size();
  for (eidolon::Item const& item : eidolon::read_items(machine.memory().ram)) {
    int const number = item.y * eidolon::WORLD_SIZE + item.x;
    if (item.kind == eidolon::Item::Kind::FIREBALL) {
      result.push_back({Billboard::Kind::FIREBALL, range(item.x, item.y), double(item.x),
                        double(item.y), item.height, item.color, number});
    } else if (item.kind == eidolon::Item::Kind::JEWEL) {
      bool const guarded = std::any_of(
        result.begin(), result.begin() + static_cast<std::ptrdiff_t>(moving), [&](auto const& b) {
          return b.kind == Billboard::Kind::CREATURE &&
                 std::hypot(b.x - item.x, b.y - item.y) < GUARDED;
        });
      if (!guarded) {
        result.push_back({Billboard::Kind::JEWEL, range(item.x, item.y), double(item.x),
                          double(item.y), item.height, item.color, number});
      }
    }
  }
  std::sort(result.begin(), result.end(),
            [](auto const& a, auto const& b) { return a.depth > b.depth; });
  return result;
}

void CaveRenderer::draw(Machine const& machine, RiftView const& view, double time,
                        Matrix const& matrix, Style const& style, unsigned terrain,
                        Landscape const& landscape)
{
  // Large values lose the precision of the shaders
  time = std::fmod(time, 3600);
  auto const billboards = find_billboards(machine, view);
  draw_surface(machine, view.camera, time, matrix, style, terrain, landscape, billboards);

  update_creatures(machine, style.c64);
  glEnable(GL_DEPTH_TEST);
  glDepthMask(GL_FALSE);
  glEnable(GL_BLEND);
  glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
  glBindVertexArray(m_empty_vao);
  for (Billboard const& billboard : billboards) {
    if (billboard.depth < style.distance) {
      draw_billboard(machine, view.camera, time, matrix, style, billboard);
    }
  }
  glDisable(GL_DEPTH_TEST);
  draw_effects(machine, view.camera, matrix, style);
  glDepthMask(GL_TRUE);
  glDisable(GL_BLEND);
}

void CaveRenderer::draw_surface(Machine const& machine, RiftCamera const& camera, double time,
                                Matrix const& matrix, Style const& style, unsigned terrain,
                                Landscape const& landscape,
                                std::vector<Billboard> const& billboards)
{
  auto const rgb = [&](int color) { return to_rgb(machine.palette()[color]); };
  auto const line_color = rgb(machine.ridge_color());
  auto const rock_color = [&](int color) {
    auto result = rgb(color);
    if (!style.c64 && color == 0) {
      // The last level has black rock, with only the lines to see
      for (size_t i = 0; i < 3; ++i) {
        result[i] = 0.16f + 0.3f * line_color[i];
      }
    }
    return result;
  };
  // A flash is every other frame, which would be a strobe light on a fast display
  auto rock = rock_color(machine.ground_color());
  auto const previous = rock_color(machine.previous_ground_color());
  for (size_t i = 0; i < 3; ++i) {
    rock[i] = 0.5f * (rock[i] + previous[i]);
  }

  // Cells that are not only rock
  std::vector<std::array<float, 2>> cells;
  int const reach = static_cast<int>(std::ceil(style.distance)) + 1;
  int const camera_x = static_cast<int>(std::floor(camera.x));
  int const camera_y = static_cast<int>(std::floor(camera.y));
  auto const open = [&](int x, int y) {
    return eidolon::cell_height(machine.memory().ram, x, y) > 0;
  };
  for (int y = -1; y < eidolon::WORLD_SIZE; ++y) {
    for (int x = -1; x < eidolon::WORLD_SIZE; ++x) {
      if (std::abs(x - camera_x) <= reach && std::abs(y - camera_y) <= reach &&
          (open(x, y) || open(x + 1, y) || open(x, y + 1) || open(x + 1, y + 1))) {
        cells.push_back({static_cast<float>(x), static_cast<float>(y)});
      }
    }
  }

  auto const background = style.c64 ? rock : std::array<float, 3>{};
  glClearColor(background[0], background[1], background[2], 1);
  glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

  unsigned const program = m_surface_program;
  auto const uniform = [&](std::string const& name) {
    return glGetUniformLocation(program, name.c_str());
  };
  glUseProgram(program);
  glActiveTexture(GL_TEXTURE0);
  glBindTexture(GL_TEXTURE_2D, terrain);
  glUniform1i(uniform("terrain"), 0);
  glUniform3i(uniform("map"), Landscape::DETAIL, landscape.min_x(), landscape.min_y());
  glUniformMatrix4fv(uniform("matrix"), 1, GL_FALSE, matrix.data());
  glUniform3f(uniform("camera"), static_cast<float>(camera.x), static_cast<float>(camera.y),
              static_cast<float>(camera.height));
  glUniform1i(uniform("detail"), DETAIL);
  constexpr std::array<float, 3> BUMPS = {5, 14, 28}; // for each step of "Jagged lines"
  bool const plain = style.c64 || style.smooth;
  size_t const jagged = static_cast<size_t>(std::clamp(style.jagged, 0, 2));
  glUniform1f(uniform("bumps"), plain && jagged == 0 ? 0 : BUMPS[jagged]);
  glUniform1f(uniform("square"), static_cast<float>(SQUARE));
  glUniform1f(uniform("eye_height"), static_cast<float>(camera.height / SQUARE));
  glUniform3fv(uniform("rock"), 1, rock.data());
  glUniform3fv(uniform("line_color"), 1, line_color.data());
  glUniform1i(uniform("c64_style"), style.c64 && !style.smooth);
  glUniform1i(uniform("smooth_colors"), style.smooth);
  glUniform1i(uniform("smooth_shading"), style.smooth_shading && !plain);
  glUniform1i(uniform("lines"), style.lines && !style.blocks);
  glUniform1i(uniform("headlight"), style.headlight);
  glUniform1i(uniform("mist"), style.mist);
  glUniform1i(uniform("textured"), style.texture);
  glUniform1f(uniform("view_distance"), style.distance);
  glUniform1f(uniform("time"), static_cast<float>(time));
  glUniform2f(uniform("forward"), static_cast<float>(std::sin(camera.heading)),
              static_cast<float>(std::cos(camera.heading)));

  int lights = 0;
  for (auto i = billboards.rbegin(); i != billboards.rend() && lights < MAX_LIGHTS; ++i) {
    if (i->kind == Billboard::Kind::CREATURE) {
      continue;
    }
    auto light = rgb(i->color);
    float const flicker =
      0.9f + 0.1f * static_cast<float>(std::sin(time * 11 + i->number) * std::sin(time * 7.3));
    for (float& part : light) {
      part *= i->kind == Billboard::Kind::JEWEL ? 0.35f : flicker;
    }
    std::string const index = "[" + std::to_string(lights++) + "]";
    glUniform3f(uniform("light_places" + index), static_cast<float>(i->x - camera.x),
                static_cast<float>(i->y - camera.y),
                static_cast<float>((i->height - camera.height) / SQUARE));
    glUniform3fv(uniform("light_colors" + index), 1, light.data());
  }
  glUniform1i(uniform("light_count"), lights);

  glEnable(GL_DEPTH_TEST);
  glBindVertexArray(m_vao);
  glBindBuffer(GL_ARRAY_BUFFER, m_cells);
  glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(cells.size() * sizeof(cells[0])),
               cells.data(), GL_STREAM_DRAW);
  for (bool const is_floor : {false, true}) {
    glUniform1i(uniform("is_floor"), is_floor);
    glDrawElementsInstanced(GL_TRIANGLES, m_index_count, GL_UNSIGNED_INT, nullptr,
                            static_cast<GLsizei>(cells.size()));
  }
  if (style.lines && style.blocks) {
    draw_lines(matrix, camera, landscape, line_color, style.distance);
  }
  glDisable(GL_DEPTH_TEST);
}

void CaveRenderer::draw_lines(Matrix const& matrix, RiftCamera const& camera,
                              Landscape const& landscape, std::array<float, 3> const& color,
                              float distance)
{
  constexpr double STRAIGHT = 0.1; // side/depth of lines that are only points for the game
  constexpr double MAX_DISTANCE = 4.5; // of the game
  constexpr int STEPS = Landscape::DETAIL;
  std::vector<std::array<float, 3>> vertices;
  auto const add = [&](int x, int y, int dx, int dy) {
    double const middle_x = x + 0.5 * dx - camera.x;
    double const middle_y = y + 0.5 * dy - camera.y;
    double const range = std::hypot(middle_x, middle_y);
    if (range > std::min<double>(distance, MAX_DISTANCE) || std::abs(dx ? middle_y : middle_x) < STRAIGHT * range ||
        (landscape.height_at(x, y) <= 0 && landscape.height_at(x + dx, y + dy) <= 0)) {
      return;
    }
    auto const vertex = [&](int i) {
      double const part = static_cast<double>(i) / STEPS;
      double const place_x = x + dx * part;
      double const place_y = y + dy * part;
      vertices.push_back({static_cast<float>(place_x), static_cast<float>(place_y),
                          static_cast<float>(landscape.height_at(place_x, place_y))});
    };
    for (int i = 0; i < STEPS; ++i) {
      vertex(i);
      vertex(i + 1);
    }
  };
  for (int y = -1; y <= eidolon::WORLD_SIZE; ++y) {
    for (int x = -1; x <= eidolon::WORLD_SIZE; ++x) {
      add(x, y, 1, 0);
      add(x, y, 0, 1);
    }
  }
  glUseProgram(m_line_program);
  glUniformMatrix4fv(glGetUniformLocation(m_line_program, "matrix"), 1, GL_FALSE, matrix.data());
  glUniform3fv(glGetUniformLocation(m_line_program, "tint"), 1, color.data());
  glUniform3f(glGetUniformLocation(m_line_program, "eye"), static_cast<float>(camera.x),
              static_cast<float>(camera.y), static_cast<float>(camera.height));
  glEnable(GL_DEPTH_TEST);
  glBindVertexArray(m_line_vao);
  glBindBuffer(GL_ARRAY_BUFFER, m_line_vertices);
  glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(vertices.size() * sizeof(vertices[0])),
               vertices.data(), GL_STREAM_DRAW);
  glDrawArrays(GL_LINES, 0, static_cast<GLsizei>(vertices.size()));
  glDisable(GL_DEPTH_TEST);
}

void CaveRenderer::draw_billboard(Machine const& machine, RiftCamera const& camera, double time,
                                  Matrix const& matrix, Style const& style,
                                  Billboard const& billboard)
{
  using Kind = Billboard::Kind;
  using eidolon::Picture;
  double const s = std::sin(camera.heading);
  double const c = std::cos(camera.heading);
  double const dx = billboard.x - camera.x;
  double const dy = billboard.y - camera.y;

  // Center, half of the size to the right and up
  double height = billboard.height;
  double right_x = 0;
  double right_y = 0;
  double up = 0;
  double nearer = 1;
  if (billboard.kind == Kind::CREATURE) {
    // The same place on the screen as in the game, they do not get larger
    constexpr double MIN_DEPTH = 0.15;
    double const depth = dx * s + dy * c;
    if (depth < MIN_DEPTH) {
      return;
    }
    double const half_width = Picture::WIDTH / 2.0 / GAME_FOCAL * depth;
    double const line = 128 / GAME_FOCAL * depth; // height units
    double const middle = GAME_CENTER_Y + Picture::ABOVE - Picture::HEIGHT / 2.0;
    right_x = half_width * c;
    right_y = -half_width * s;
    up = Picture::HEIGHT / 2.0 * line;
    height = camera.height + middle * line;
    nearer = 0.25;
  } else {
    constexpr double FIREBALL_SIZE = 0.21; // cells
    constexpr double JEWEL_SIZE = 0.1;
    constexpr double MIN_RANGE = 0.02;
    double const size = billboard.kind == Kind::JEWEL ? JEWEL_SIZE : FIREBALL_SIZE;
    double const range = std::max(std::hypot(dx, dy), MIN_RANGE);
    right_x = size * dy / range;
    right_y = -size * dx / range;
    up = size * SQUARE;
    if (billboard.kind == Kind::JEWEL) {
      height += 5 * std::sin(time * 1.7 + billboard.number);
    }
    nearer = 0.93;
  }

  unsigned const program = m_billboard_program;
  auto const uniform = [&](char const* name) { return glGetUniformLocation(program, name); };
  glUseProgram(program);
  glActiveTexture(GL_TEXTURE0);
  glBindTexture(GL_TEXTURE_2D_ARRAY, m_creature_texture);
  glUniform1i(uniform("creatures"), 0);
  glUniform1i(uniform("effects"), 1);
  glUniformMatrix4fv(uniform("matrix"), 1, GL_FALSE, matrix.data());
  glUniform3f(uniform("center"), static_cast<float>(billboard.x), static_cast<float>(billboard.y),
              static_cast<float>(height));
  glUniform3f(uniform("size"), static_cast<float>(right_x), static_cast<float>(right_y),
              static_cast<float>(up));
  glUniform3f(uniform("eye"), static_cast<float>(camera.x), static_cast<float>(camera.y),
              static_cast<float>(camera.height));
  glUniform1f(uniform("nearer"), static_cast<float>(nearer));
  glUniform1i(uniform("kind"), static_cast<int>(billboard.kind));
  glUniform1i(uniform("c64_style"), style.c64);
  glUniform1f(uniform("time"), static_cast<float>(time));
  glUniform1f(uniform("seed"), static_cast<float>(billboard.number));
  glUniform3fv(uniform("tint"), 1, to_rgb(machine.palette()[billboard.color]).data());
  auto const part = static_cast<float>(billboard.depth) / style.distance;
  glUniform1f(uniform("fade"), style.c64 ? 1 : 1 - std::clamp((part - 0.5f) / 0.5f, 0.0f, 1.0f));
  glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
}

void CaveRenderer::draw_effects(Machine const&, RiftCamera const& camera, Matrix const& matrix,
                                Style const& style)
{
  if (m_drawing.points.empty()) {
    return;
  }
  // A picture as large as the view of the game, that far in front of the machine
  constexpr double DEPTH = 1;
  double const s = std::sin(camera.heading);
  double const c = std::cos(camera.heading);
  double const half_width = GAME_CENTER_X / GAME_FOCAL * DEPTH;
  unsigned const program = m_billboard_program;
  auto const uniform = [&](char const* name) { return glGetUniformLocation(program, name); };
  glUseProgram(program);
  glActiveTexture(GL_TEXTURE1);
  glBindTexture(GL_TEXTURE_2D, m_effect_texture);
  glActiveTexture(GL_TEXTURE0);
  glBindTexture(GL_TEXTURE_2D_ARRAY, m_creature_texture);
  glUniform1i(uniform("creatures"), 0);
  glUniform1i(uniform("effects"), 1);
  glUniformMatrix4fv(uniform("matrix"), 1, GL_FALSE, matrix.data());
  glUniform3f(uniform("center"), static_cast<float>(camera.x + DEPTH * s),
              static_cast<float>(camera.y + DEPTH * c), static_cast<float>(camera.height));
  glUniform3f(uniform("size"), static_cast<float>(half_width * c),
              static_cast<float>(-half_width * s),
              static_cast<float>(GAME_CENTER_Y / GAME_FOCAL * 128 * DEPTH));
  glUniform1f(uniform("nearer"), 1);
  glUniform1i(uniform("kind"), 3);
  glUniform1i(uniform("c64_style"), style.c64);
  glUniform1f(uniform("fade"), 1);
  glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
}

void CaveRenderer::update_creatures(Machine const& machine, bool c64)
{
  using eidolon::Picture;
  eidolon::Drawing const& drawing = machine.drawing();
  bool const all =
    !m_textures_ready || c64 != m_drawing_c64 || drawing.creature_color != m_drawing.creature_color;
  auto const color = to_rgb(machine.palette()[drawing.creature_color]);
  std::array<std::array<uint8_t, 4>, 4> colors = {
    {{0, 0, 0, 0}, {0, 0, 0, 255}, {255, 255, 255, 255}, {0, 0, 0, 255}}};
  std::transform(color.begin(), color.end(), colors[3].begin(),
                 [](float value) { return static_cast<uint8_t>(std::lround(value * 255)); });

  for (size_t i = 0; i < drawing.creatures.size(); ++i) {
    Picture const& picture = drawing.creatures[i];
    if (!picture.visible || (!all && picture == m_drawing.creatures[i])) {
      continue;
    }
    std::vector<uint8_t> pixels(picture.pixels.begin(), picture.pixels.end());
    int width = Picture::WIDTH;
    int height = Picture::HEIGHT;
    for (int size = 1; size < SMOOTH; size *= 2) {
      if (c64) { // only larger
        std::vector<uint8_t> larger(pixels.size() * 4);
        for (size_t j = 0; j < larger.size(); ++j) {
          size_t const row = 2 * static_cast<size_t>(width);
          larger[j] = pixels[j / row / 2 * static_cast<size_t>(width) + j % row / 2];
        }
        pixels = std::move(larger);
      } else {
        pixels = scale_twice(pixels, width, height);
      }
      width *= 2;
      height *= 2;
    }
    std::vector<std::array<uint8_t, 4>> texels(pixels.size());
    std::transform(pixels.begin(), pixels.end(), texels.begin(),
                   [&](uint8_t pixel) { return colors[pixel & 3]; });
    glBindTexture(GL_TEXTURE_2D_ARRAY, m_creature_texture);
    glTexSubImage3D(GL_TEXTURE_2D_ARRAY, 0, 0, 0, static_cast<int>(i), width, height, 1, GL_RGBA,
                    GL_UNSIGNED_BYTE, texels.data());
  }

  if (!drawing.points.empty()) {
    std::vector<uint8_t> points(size_t{160} * 128);
    for (auto const& point : drawing.points) {
      points[size_t{point.y} * 160 + point.x] = 255;
    }
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glBindTexture(GL_TEXTURE_2D, m_effect_texture);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_R8, 160, 128, 0, GL_RED, GL_UNSIGNED_BYTE, points.data());
    glGenerateMipmap(GL_TEXTURE_2D);
  }
  m_drawing = drawing;
  m_drawing_c64 = c64;
  m_textures_ready = true;
}

void CaveRenderer::draw_panel(Machine const& machine, unsigned picture, Matrix const& matrix,
                              std::array<float, 4> const& corners)
{
  constexpr std::array<float, 4> AREA = {32, 169, 320, 63}; // in the picture
  unsigned const program = m_panel_program;
  auto const uniform = [&](char const* name) { return glGetUniformLocation(program, name); };
  glUseProgram(program);
  glActiveTexture(GL_TEXTURE0);
  glBindTexture(GL_TEXTURE_2D, picture);
  glUniform1i(uniform("picture"), 0);
  std::array<std::array<float, 3>, 16> palette{};
  std::transform(machine.palette(), machine.palette() + 16, palette.begin(), to_rgb);
  glUniform3fv(uniform("palette"), 16, palette[0].data());
  glUniform4fv(uniform("area"), 1, AREA.data());
  glUniform2f(uniform("shape"), AREA[3] * PANEL_SHAPE, AREA[3]);
  glUniformMatrix4fv(uniform("matrix"), 1, GL_FALSE, matrix.data());
  glUniform4fv(uniform("corners"), 1, corners.data());
  glEnable(GL_BLEND);
  glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
  glBindVertexArray(m_empty_vao);
  glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
  glDisable(GL_BLEND);
}
