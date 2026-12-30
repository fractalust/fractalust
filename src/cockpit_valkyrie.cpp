// SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

// The Valkyrie fighter of Rescue on Fractalus!: a glass canopy with the two slanted
// struts of the original, its instruments on the dashboard, and the airlock behind the
// seat where the rescued pilots enter.

#include "cockpit.hpp"

#include <algorithm>
#include <array>
#include <cmath>

#include "cockpit_builder.hpp"
#include "fractalus.hpp"

using namespace cockpit_builder;

namespace {

constexpr int SCREEN_Y = 36; // of the C64 screen in the picture

// The gray panels of the original, with dark ones at the sides
constexpr Mat MAT_PANEL = {{0.34f, 0.35f, 0.36f}, 0.62f, 0.25f};
constexpr Mat MAT_SIDE = {{0.17f, 0.175f, 0.185f}, 0.66f, 0.30f};
constexpr Mat MAT_HULL = {{0.25f, 0.26f, 0.27f}, 0.60f, 0.40f};
constexpr Mat MAT_STRUT = {{0.29f, 0.30f, 0.32f}, 0.42f, 0.62f};
constexpr Mat MAT_BLACK = {{0.055f, 0.057f, 0.062f}, 0.88f, 0.08f};
constexpr Mat MAT_BEZEL = {{0.10f, 0.105f, 0.115f}, 0.45f, 0.55f};
constexpr Mat MAT_METAL = {{0.52f, 0.54f, 0.56f}, 0.32f, 0.85f};
constexpr Mat MAT_FABRIC = {{0.15f, 0.17f, 0.13f}, 0.94f, 0.02f, 0.9f};
constexpr Mat MAT_BELT = {{0.42f, 0.36f, 0.22f}, 0.92f, 0.02f, 0.95f};
constexpr Mat MAT_ORANGE = {{0.80f, 0.34f, 0.08f}, 0.55f, 0.10f};
constexpr Mat MAT_YELLOW = {{0.74f, 0.58f, 0.12f}, 0.55f, 0.10f};
constexpr Mat MAT_RED = {{0.76f, 0.14f, 0.12f}, 0.35f, 0.20f, 1.0f, 0.35f};
constexpr Mat MAT_LED_ON = {{0.30f, 0.88f, 0.42f}, 0.25f, 0.10f, 1.0f, 0.90f};
constexpr Mat MAT_LED_YELLOW = {{0.93f, 0.80f, 0.30f}, 0.25f, 0.10f, 1.0f, 0.90f};
constexpr Mat MAT_ALERT = {{0.25f, 0.80f, 0.88f}, 0.25f, 0.10f, 1.0f, 2.0f}; // see cockpit.cpp
constexpr Mat MAT_HEADLIGHT = {{0.95f, 0.90f, 0.72f}, 0.25f, 0.10f, 1.0f, 3.0f};
constexpr Mat MAT_CANOPY = {{0.65f, 0.78f, 0.88f}, 0.08f, 0.10f};

// Corners of the hull, on the right side. Glass and walls use the same ones, so there are
// no holes between them. The struts are where they are in the picture of the game.
constexpr Vec3 STRUT_BOTTOM = {0.618f, -0.245f, -0.950f};
constexpr Vec3 STRUT_TOP = {0.585f, 0.270f, -0.800f};
constexpr Vec3 SILL_FRONT = {0.900f, -0.250f, -0.620f};
constexpr Vec3 SILL_REAR = {0.950f, -0.250f, 0.550f};
constexpr Vec3 SHOULDER_FRONT = {0.800f, 0.220f, -0.450f};
constexpr Vec3 SHOULDER_REAR = {0.820f, 0.220f, 0.550f};
constexpr Vec3 ROOF_FRONT = {0.500f, 0.550f, -0.150f};
constexpr Vec3 ROOF_REAR = {0.500f, 0.550f, 0.550f};
constexpr float FLOOR = -0.740f;

Vec3 mirrored(Vec3 p, float side)
{
  return {p[0] * side, p[1], p[2]};
}

Vec3 mix(Vec3 a, Vec3 b, float t)
{
  return a + (b - a) * t;
}

/** Bar along the edge between two panes, up is where its height is */
void bar(Builder& b, Vec3 from, Vec3 to, Vec3 up, float width, float height, Mat const& m)
{
  Vec3 const along = normalize(to - from);
  Vec3 const across = normalize(cross(along, up));
  Vec3 const normal = cross(across, along);
  // Longer, to close the corners
  Vec3 const a = from - along * (0.4f * width);
  Vec3 const c = to + along * (0.4f * width);
  Vec3 const x = across * (0.5f * width);
  Vec3 const y = normal * (0.5f * height);
  b.beam(a - x - y, a + x - y, a + x + y, a - x + y, c - x - y, c + x - y, c + x + y, c - x + y,
         m);
}

/** Ring around a round instrument */
void ring(Builder& b, Frame const& f, float cx, float cy, float inner, float outer, float z0,
          float z1, Mat const& m)
{
  constexpr int SIDES = 40;
  for (int i = 0; i < SIDES; ++i) {
    float const a0 = 2 * static_cast<float>(PI) * static_cast<float>(i) / SIDES;
    float const a1 = 2 * static_cast<float>(PI) * static_cast<float>(i + 1) / SIDES;
    auto const point = [&](float radius, float angle, float z) {
      return f.point(cx + radius * std::cos(angle), cy + radius * std::sin(angle), z);
    };
    auto const direction = [&](float angle, float sign, float z) {
      return f.dir(sign * std::cos(angle), sign * std::sin(angle), z);
    };
    float const middle = 0.5f * (inner + outer);
    b.round_quad(point(middle, a0, z1), point(outer, a0, z0), point(outer, a1, z0),
                 point(middle, a1, z1), direction(a0, 1, 0.7f), direction(a1, 1, 0.7f), m);
    b.round_quad(point(inner, a0, z0), point(middle, a0, z1), point(middle, a1, z1),
                 point(inner, a1, z0), direction(a0, -1, 0.7f), direction(a1, -1, 0.7f), m);
  }
}

class Instruments
{
public:
  Instruments(Builder& b, std::vector<CockpitScreenVertex>& screens) : m_b(b), m_screens(screens)
  {}

  /** Part of the C64 screen, centered at x and y on the panel. The width follows from the
      shape of the pixels. */
  void add(Frame const& f, float x, float y, float height, std::array<int, 4> area, int kind,
           float border = 0.007f)
  {
    float const half_height = 0.5f * height;
    float const half_width =
      half_height * static_cast<float>(area[2]) * 0.9365f / static_cast<float>(area[3]);
    add_screen(m_screens, f, x - half_width, x + half_width, y - half_height, y + half_height,
               0.004f, VIEW_X + area[0], SCREEN_Y + area[1], area[2], area[3], kind);
    if (border > 0 && kind != 4) {
      m_b.bezel(f, x - half_width - border, x + half_width + border, y - half_height - border,
                y + half_height + border, x - half_width, x + half_width, y - half_height,
                y + half_height, 0.0f, 0.011f, MAT_BEZEL, MAT_BLACK);
    }
    if (kind == 4) {
      ring(m_b, f, x, y, 0.94f * half_height, half_height + 0.020f, 0.000f, 0.016f, MAT_BEZEL);
      for (float const sx : {-1.0f, 1.0f}) {
        for (float const sy : {-1.0f, 1.0f}) {
          float const place = 0.80f * (half_height + 0.014f);
          m_b.cylinder_z(f, x + sx * place, y + sy * place, 0.0f, 0.006f, 0.0045f, 8, MAT_METAL);
        }
      }
    }
  }

  void lamp(Frame const& f, float x, float y, int area_x, int area_y)
  {
    constexpr float WIDTH = 0.026f;
    constexpr float HEIGHT = 0.013f;
    add_screen(m_screens, f, x - WIDTH / 2, x + WIDTH / 2, y - HEIGHT / 2, y + HEIGHT / 2, 0.005f,
               VIEW_X + area_x - 1, SCREEN_Y + area_y - 1, 2, 2, 7);
    m_b.bezel(f, x - WIDTH / 2 - 0.004f, x + WIDTH / 2 + 0.004f, y - HEIGHT / 2 - 0.004f,
              y + HEIGHT / 2 + 0.004f, x - WIDTH / 2, x + WIDTH / 2, y - HEIGHT / 2, y + HEIGHT / 2,
              0.0f, 0.008f, MAT_BEZEL, MAT_BLACK);
  }

  /** The counters for range, enemies and pilots. In the picture they are on a panel that
      is turned, this part of it makes them straight. */
  void counters(Frame const& f, float x, float y, float size)
  {
    constexpr std::array<int, 4> AREA = {252, 122, 68, 78};
    // Center of the first digit of E, to the next digit, to the next row
    constexpr std::array<float, 2> FIRST = {280, 159.5f};
    constexpr std::array<float, 2> COLUMN = {16, 8.6f};
    constexpr std::array<float, 2> ROW = {-8, 16.2f};
    size_t const start = m_screens.size();
    add_screen(m_screens, f, x - size / 2, x + size / 2, y - size / 2, y + size / 2, 0.004f,
               VIEW_X + AREA[0], SCREEN_Y + AREA[1], AREA[2], AREA[3], 6);
    for (size_t i = start; i < m_screens.size(); ++i) {
      CockpitScreenVertex& v = m_screens[i];
      float const column = -0.6f + 3.0f * v.u;
      float const row = -1.5f + 3.0f * v.v;
      v.u = (FIRST[0] + column * COLUMN[0] + row * ROW[0] - static_cast<float>(AREA[0])) /
            static_cast<float>(AREA[2]);
      v.v = (FIRST[1] + column * COLUMN[1] + row * ROW[1] - static_cast<float>(AREA[1])) /
            static_cast<float>(AREA[3]);
    }
    float const half = size / 2;
    m_b.bezel(f, x - half - 0.009f, x + half + 0.009f, y - half - 0.009f, y + half + 0.009f,
              x - half, x + half, y - half, y + half, 0.0f, 0.011f, MAT_BEZEL, MAT_BLACK);
  }

private:
  Builder& m_b;
  std::vector<CockpitScreenVertex>& m_screens;
};

void screws(Builder& b, Frame const& f, float x, float y)
{
  for (float const sx : {-1.0f, 1.0f}) {
    for (float const sy : {-1.0f, 1.0f}) {
      b.cylinder_z(f, sx * x, sy * y, 0.0f, 0.004f, 0.005f, 8, MAT_METAL);
      b.box(f, sx * x - 0.004f, sx * x + 0.004f, sy * y - 0.004f, sy * y + 0.004f, 0.0f, 0.004f,
            MAT_METAL, 2u);
    }
  }
}

void build_dashboard(Builder& b, Instruments& instruments)
{
  // Everything stays below the view of the game, which ends at y/z = 0.245
  b.quad({-0.70f, -0.207f, -0.780f}, {0.70f, -0.207f, -0.780f}, {0.70f, -0.246f, -0.952f},
         {-0.70f, -0.246f, -0.952f}, MAT_BLACK);
  // Rounded edge above the instruments
  Frame const lip = make_frame({0.0f, -0.222f, -0.775f}, 0.0f, 0.0f);
  b.box(lip, -0.46f, 0.46f, -0.004f, 0.014f, -0.030f, 0.004f, MAT_BLACK);

  Frame const panel = make_frame({0.0f, -0.360f, -0.780f}, 0.0f, 20.0f);
  b.box(panel, -0.425f, 0.425f, -0.140f, 0.140f, -0.060f, 0.000f, MAT_PANEL, 2u);
  screws(b, panel, 0.408f, 0.126f);

  // Clearance of the wings
  instruments.add(panel, 0.0f, 0.103f, 0.0195f, {31, 114, 258, 6}, 5);
  // Targeting scope with the lights of the lock-on
  instruments.add(panel, 0.0f, 0.014f, 0.122f, {136, 135, 50, 33}, 5, 0.010f);
  instruments.add(panel, 0.0f, -0.088f, 0.0240f, {136, 177, 48, 6}, 5);
  // Altitude and energy
  instruments.add(panel, -0.158f, -0.012f, 0.178f, {108, 128, 12, 56}, 5);
  instruments.add(panel, 0.158f, -0.012f, 0.178f, {204, 128, 12, 56}, 5);
  instruments.add(panel, -0.203f, -0.088f, 0.017f, {98, 177, 6, 5}, 5, 0.003f);
  instruments.add(panel, 0.203f, -0.088f, 0.017f, {218, 177, 6, 5}, 5, 0.003f);
  // Horizon and long range scanner
  instruments.add(panel, -0.310f, 0.004f, 0.144f, {56, 122, 32, 28}, 4);
  instruments.add(panel, 0.310f, 0.004f, 0.144f, {232, 122, 32, 28}, 4);
  instruments.add(panel, -0.310f, -0.112f, 0.017f, {66, 153, 14, 5}, 5, 0.003f);
  instruments.add(panel, 0.310f, -0.112f, 0.017f, {242, 153, 14, 5}, 5, 0.003f);

  for (float const side : {-1.0f, 1.0f}) {
    Frame const wing = make_frame({side * 0.545f, -0.345f, -0.745f}, -22.0f * side, 20.0f);
    b.box(wing, -0.128f, 0.128f, -0.150f, 0.125f, -0.090f, 0.000f, MAT_SIDE, 2u);
    screws(b, wing, 0.118f, 0.114f);
    if (side < 0) {
      // Thrust, and altitude that is too low
      for (int i = 0; i < 8; ++i) {
        float const y = 0.096f - 0.0265f * static_cast<float>(i);
        instruments.lamp(wing, -0.045f, y, 11 + 4 * i, 138 + 8 * i);
        instruments.lamp(wing, 0.045f, y, 27 + 4 * i, 130 + 8 * i);
        b.box(wing, -0.010f, 0.010f, y - 0.001f, y + 0.001f, 0.0f, 0.002f, MAT_METAL, 2u);
      }
    } else {
      // Shields, mother ship and airlock
      for (int i = 0; i < 3; ++i) {
        instruments.lamp(wing, -0.062f + 0.062f * static_cast<float>(i), 0.106f, 291 + 12 * i,
                         122 + 4 * i);
      }
      instruments.counters(wing, 0.0f, -0.006f, 0.172f);
    }
  }

  // Below the panels, with room for the legs
  b.box(make_frame({0, 0, 0}, 0, 0), -0.700f, 0.700f, -0.560f, -0.470f, -0.900f, -0.770f,
        MAT_SIDE);
  for (float const side : {-1.0f, 1.0f}) {
    Frame const knee = make_frame({side * 0.40f, -0.600f, -0.800f}, 0.0f, 12.0f);
    b.box(knee, -0.180f, 0.180f, -0.140f, 0.120f, -0.120f, 0.020f, MAT_HULL, 2u);
    Frame const pedal = make_frame({side * 0.130f, -0.660f, -0.740f}, 0.0f, 35.0f);
    b.box(pedal, -0.045f, 0.045f, -0.070f, 0.070f, -0.010f, 0.010f, MAT_METAL);
    for (int i = 0; i < 4; ++i) {
      float const y = -0.050f + 0.032f * static_cast<float>(i);
      b.box(pedal, -0.040f, 0.040f, y - 0.005f, y + 0.005f, 0.008f, 0.016f, MAT_BLACK);
    }
  }
}

void build_bow(Builder& b, Instruments& instruments)
{
  // The front frame of the canopy carries messages and compass, above the view
  Frame const bow = make_frame({0.0f, 0.312f, -0.795f}, 0.0f, -21.0f);
  b.box(bow, -0.600f, 0.600f, -0.075f, 0.060f, -0.050f, 0.000f, MAT_STRUT);
  b.box(bow, -0.590f, 0.590f, 0.050f, 0.064f, -0.040f, 0.026f, MAT_BLACK);
  b.rivet_row(bow, -0.565f, -0.145f, 9, -0.045f, 0.0f, 0.0035f, MAT_METAL);
  b.rivet_row(bow, 0.145f, 0.565f, 9, -0.045f, 0.0f, 0.0035f, MAT_METAL);
  instruments.add(bow, 0.0f, 0.021f, 0.0345f, {0, 3, 320, 10}, 1, 0.006f);
  instruments.add(bow, 0.0f, -0.040f, 0.036f, {144, 16, 32, 8}, 1, 0.006f);
  // Red while an enemy has locked on
  for (float const side : {-1.0f, 1.0f}) {
    float const x = side * 0.115f;
    b.box(bow, x - 0.016f, x + 0.016f, -0.055f, -0.025f, 0.0f, 0.008f, MAT_BEZEL, 2u);
    b.box(bow, x - 0.011f, x + 0.011f, -0.050f, -0.030f, 0.007f, 0.012f, MAT_ALERT, 2u);
  }
}

void build_hull(Builder& b, Builder& glass, Builder& shutters)
{
  auto const down = [](Vec3 p) { return Vec3{p[0], FLOOR, p[2]}; };
  Vec3 const up = {0, 1, 0};

  for (float const side : {-1.0f, 1.0f}) {
    auto const at = [&](Vec3 p) { return mirrored(p, side); };
    auto const quad = [&](Builder& builder, Vec3 p0, Vec3 p1, Vec3 p2, Vec3 p3, Mat const& m) {
      if (side > 0) {
        builder.quad(at(p0), at(p1), at(p2), at(p3), m);
      } else {
        builder.quad(at(p1), at(p0), at(p3), at(p2), m);
      }
    };

    // Panes: beside the windshield, at the side, above it
    quad(glass, STRUT_BOTTOM, SILL_FRONT, SHOULDER_FRONT, STRUT_TOP, MAT_CANOPY);
    for (Builder* const builder : {&glass, &shutters}) {
      Mat const& m = builder == &glass ? MAT_CANOPY : MAT_HULL;
      quad(*builder, SILL_FRONT, SILL_REAR, SHOULDER_REAR, SHOULDER_FRONT, m);
      quad(*builder, SHOULDER_FRONT, SHOULDER_REAR, ROOF_REAR, ROOF_FRONT, m);
      quad(*builder, STRUT_TOP, SHOULDER_FRONT, ROOF_FRONT, STRUT_TOP, m);
    }

    // Walls below
    quad(b, down(STRUT_BOTTOM), down(SILL_FRONT), SILL_FRONT, STRUT_BOTTOM, MAT_HULL);
    quad(b, down(SILL_FRONT), down(SILL_REAR), SILL_REAR, SILL_FRONT, MAT_HULL);

    // Frame of the canopy
    Vec3 const out = {side, 0, 0};
    auto const edge = [&](Vec3 from, Vec3 to, Vec3 normal, float width, float height) {
      bar(b, at(from), at(to), normal, width, height, MAT_STRUT);
    };
    edge(STRUT_BOTTOM, STRUT_TOP, {0, 0, 1}, 0.026f, 0.050f);
    edge(STRUT_BOTTOM, SILL_FRONT, up, 0.060f, 0.040f);
    edge(SILL_FRONT, SILL_REAR, up, 0.070f, 0.050f);
    edge(SILL_FRONT, SHOULDER_FRONT, out, 0.036f, 0.044f);
    edge(STRUT_TOP, SHOULDER_FRONT, up, 0.036f, 0.036f);
    edge(SHOULDER_FRONT, SHOULDER_REAR, out, 0.032f, 0.036f);
    edge(STRUT_TOP, ROOF_FRONT, up, 0.034f, 0.036f);
    edge(SHOULDER_FRONT, ROOF_FRONT, up, 0.030f, 0.034f);
    edge(ROOF_FRONT, ROOF_REAR, up, 0.036f, 0.036f);

    // Second hoop, beside the seat, with a handle
    auto const middle = [&](Vec3 from, Vec3 to) {
      return mix(from, to, (0.18f - from[2]) / (to[2] - from[2]));
    };
    Vec3 const sill = middle(SILL_FRONT, SILL_REAR);
    Vec3 const shoulder = middle(SHOULDER_FRONT, SHOULDER_REAR);
    Vec3 const roof = middle(ROOF_FRONT, ROOF_REAR);
    edge(sill, shoulder, out, 0.050f, 0.044f);
    edge(shoulder, roof, up, 0.050f, 0.044f);
    if (side > 0) {
      bar(b, roof, mirrored(roof, -1), up, 0.050f, 0.040f, MAT_STRUT);
    }
    Vec3 const handle = at(mix(SILL_FRONT, SHOULDER_FRONT, 0.55f)) + Vec3{-0.055f * side, 0, 0.03f};
    Frame const grip = make_frame(handle, 0.0f, 0.0f);
    b.cylinder_y(grip, 0, 0, -0.080f, 0.080f, 0.011f, 0.011f, 14, MAT_YELLOW);
    for (float const y : {-0.080f, 0.080f}) {
      bar(b, grip.point(0, y, 0), grip.point(side * 0.050f, y, -0.025f), up, 0.020f, 0.020f,
          MAT_BEZEL);
    }
  }

  auto const across = [&](Builder& builder, Vec3 bottom, Vec3 top, Mat const& m) {
    builder.quad(mirrored(bottom, -1), bottom, top, mirrored(top, -1), m);
  };
  across(glass, STRUT_BOTTOM, STRUT_TOP, MAT_CANOPY); // windshield
  for (Builder* const builder : {&glass, &shutters}) {
    Mat const& m = builder == &glass ? MAT_CANOPY : MAT_HULL;
    across(*builder, STRUT_TOP, ROOF_FRONT, m);
    across(*builder, ROOF_FRONT, ROOF_REAR, m);
  }
  across(b, down(STRUT_BOTTOM), STRUT_BOTTOM, MAT_SIDE);
  bar(b, mirrored(ROOF_FRONT, -1), ROOF_FRONT, up, 0.040f, 0.036f, MAT_STRUT);

  // Floor
  across(b, down(SILL_FRONT), down(STRUT_BOTTOM), MAT_BLACK);
  across(b, down(SILL_REAR), down(SILL_FRONT), MAT_BLACK);
  Frame const deck = make_frame({0.0f, FLOOR, 0.0f}, 0.0f, 0.0f);
  for (int i = 0; i < 9; ++i) {
    float const z = -0.62f + 0.14f * static_cast<float>(i);
    b.box(deck, -0.500f, 0.500f, 0.0f, 0.008f, z - 0.020f, z + 0.020f, MAT_SIDE, 8u);
  }

  // Rear wall with the airlock
  across(b, down(SILL_REAR), SILL_REAR, MAT_HULL);
  across(b, SILL_REAR, SHOULDER_REAR, MAT_HULL);
  across(b, SHOULDER_REAR, ROOF_REAR, MAT_HULL);
  Frame const rear = make_frame({0.0f, 0.0f, 0.550f}, 180.0f, 0.0f);
  b.bezel(rear, -0.330f, 0.330f, -0.700f, 0.330f, -0.270f, 0.270f, -0.640f, 0.270f, 0.0f, 0.040f,
          MAT_STRUT, MAT_BLACK);
  b.box(rear, -0.268f, 0.268f, -0.638f, 0.268f, 0.000f, 0.014f, MAT_SIDE, 2u);
  b.box(rear, -0.006f, 0.006f, -0.638f, 0.268f, 0.013f, 0.018f, MAT_BLACK, 2u);
  for (float const y : {-0.665f, 0.290f}) {
    for (int i = 0; i < 9; ++i) { // stripes
      float const x = -0.288f + 0.072f * static_cast<float>(i);
      b.box(rear, x - 0.018f, x + 0.018f, y - 0.010f, y + 0.012f, 0.039f, 0.042f, MAT_YELLOW, 2u);
    }
  }
  ring(b, rear, 0.0f, -0.120f, 0.070f, 0.100f, 0.014f, 0.045f, MAT_METAL);
  for (float const angle : {0.0f, 60.0f, 120.0f}) {
    float const a = angle * static_cast<float>(PI) / 180;
    Vec3 const spoke = {0.080f * std::cos(a), 0.080f * std::sin(a), 0};
    bar(b, rear.point(-spoke[0], -0.120f - spoke[1], 0.030f),
        rear.point(spoke[0], -0.120f + spoke[1], 0.030f), {0, 0, 1}, 0.014f, 0.012f, MAT_METAL);
  }
  b.box(rear, -0.090f, 0.090f, 0.360f, 0.400f, 0.0f, 0.020f, MAT_BEZEL, 2u);
  b.box(rear, -0.075f, 0.075f, 0.370f, 0.390f, 0.019f, 0.026f, MAT_LED_YELLOW, 2u);
  for (float const side : {-1.0f, 1.0f}) {
    for (float const x : {0.45f, 0.50f, 0.55f}) {
      b.cylinder_y(rear, side * x, 0.020f, -0.700f, 0.200f, 0.014f, 0.014f, 12, MAT_METAL);
    }
    for (float const y : {-0.45f, -0.05f}) {
      b.box(rear, side * 0.50f - 0.080f, side * 0.50f + 0.080f, y - 0.018f, y + 0.018f, 0.0f,
            0.042f, MAT_BEZEL);
    }
  }
}

void build_consoles(Builder& b)
{
  for (float const side : {-1.0f, 1.0f}) {
    // x is to the front on the left side and to the back on the right one
    Frame const top = make_frame({side * 0.720f, -0.420f, -0.080f}, -90.0f * side, 82.0f);
    b.box(top, -0.520f, 0.520f, -0.170f, 0.170f, -0.330f, 0.000f, MAT_SIDE, 2u);
    float const front = side < 0 ? 1.0f : -1.0f;
    auto const plate = [&](float from, float to, Mat const& m) {
      float const x0 = std::min(front * from, front * to);
      float const x1 = std::max(front * from, front * to);
      b.box(top, x0, x1, -0.120f, 0.110f, 0.0f, 0.008f, m, 2u);
      b.rivet_row(top, x0 + 0.012f, x1 - 0.012f, 2, 0.098f, 0.008f, 0.003f, MAT_METAL);
      b.rivet_row(top, x0 + 0.012f, x1 - 0.012f, 2, -0.108f, 0.008f, 0.003f, MAT_METAL);
    };
    plate(0.25f, 0.50f, MAT_PANEL);
    plate(-0.02f, 0.23f, MAT_PANEL);
    plate(-0.40f, -0.04f, MAT_HULL);
    if (side < 0) {
      // Track of the thrust lever, headlight
      b.box(top, 0.270f, 0.480f, -0.020f, 0.020f, 0.007f, 0.012f, MAT_BLACK, 2u);
      for (int i = 0; i < 7; ++i) {
        float const x = 0.280f + 0.031f * static_cast<float>(i);
        b.box(top, x, x + 0.003f, 0.030f, 0.055f, 0.007f, 0.010f, MAT_METAL, 2u);
      }
      b.box(top, 0.140f, 0.200f, 0.040f, 0.080f, 0.007f, 0.020f, MAT_BEZEL, 2u);
      b.box(top, 0.150f, 0.190f, 0.048f, 0.072f, 0.019f, 0.026f, MAT_HEADLIGHT, 2u);
    } else {
      // Boosters below a cover
      b.box(top, -0.440f, -0.320f, -0.060f, 0.060f, 0.007f, 0.022f, MAT_YELLOW, 2u);
      b.box(top, -0.420f, -0.340f, -0.040f, 0.040f, 0.021f, 0.040f, MAT_RED, 2u);
    }
    // Rows of switches
    for (int row = 0; row < 3; ++row) {
      for (int i = 0; i < 5; ++i) {
        float const x = front * (0.005f + 0.022f * static_cast<float>(i));
        float const y = -0.080f + 0.050f * static_cast<float>(row);
        b.box(top, x - 0.007f, x + 0.007f, y - 0.007f, y + 0.007f, 0.007f, 0.011f, MAT_BEZEL, 2u);
        b.box(top, x - 0.003f, x + 0.003f, y - 0.002f, y + 0.007f, 0.010f, 0.030f, MAT_METAL, 2u);
        b.box(top, x - 0.003f, x + 0.003f, y + 0.012f, y + 0.017f, 0.007f, 0.011f,
              (i * 2 + row) % 4 == 0 ? MAT_LED_ON : MAT_BLACK, 2u);
      }
    }
  }

  // Seat
  Frame const seat = make_frame({0.0f, 0.0f, 0.300f}, 0.0f, 0.0f);
  b.box(seat, -0.250f, 0.250f, -0.740f, -0.600f, -0.280f, 0.180f, MAT_HULL);
  b.box(seat, -0.230f, 0.230f, -0.600f, -0.500f, -0.300f, 0.120f, MAT_FABRIC);
  Frame const back = make_frame({0.0f, -0.180f, 0.360f}, 0.0f, 10.0f);
  b.box(back, -0.230f, 0.230f, -0.360f, 0.200f, 0.000f, 0.060f, MAT_FABRIC);
  b.box(back, -0.125f, 0.125f, 0.205f, 0.330f, -0.005f, 0.060f, MAT_FABRIC);
  for (float const x : {-0.110f, 0.110f}) {
    b.box(back, x - 0.022f, x + 0.022f, -0.340f, 0.200f, 0.060f, 0.065f, MAT_BELT, 2u);
  }
  for (float const side : {-1.0f, 1.0f}) {
    b.box(back, side * 0.240f - 0.030f, side * 0.240f + 0.030f, -0.340f, 0.180f, 0.010f, 0.110f,
          MAT_HULL);
  }
  // Eject
  b.cylinder_y(seat, 0.0f, -0.310f, -0.560f, -0.500f, 0.012f, 0.012f, 12, MAT_ORANGE);
  b.box(seat, -0.035f, 0.035f, -0.505f, -0.485f, -0.320f, -0.300f, MAT_ORANGE);

  // Column of the stick
  Frame const column = make_frame({0.0f, 0.0f, -0.600f}, 0.0f, 0.0f);
  b.cylinder_y(column, 0.0f, 0.0f, FLOOR, -0.585f, 0.070f, 0.050f, 20, MAT_SIDE);
  b.cylinder_y(column, 0.0f, 0.0f, -0.585f, -0.545f, 0.050f, 0.022f, 20, MAT_BLACK);
}

void build_stick(Builder& b)
{
  Frame const f{};
  b.cylinder_y(f, 0.0f, 0.0f, -0.010f, 0.050f, 0.012f, 0.012f, 16, MAT_METAL);
  b.cylinder_y(f, 0.0f, 0.0f, 0.040f, 0.118f, 0.020f, 0.017f, 16, MAT_BLACK);
  b.frustum(f, -0.018f, 0.018f, 0.105f, 0.140f, -0.026f, -0.022f, 0.022f, 0.112f, 0.146f, 0.020f,
            MAT_BLACK);
  b.box(f, -0.006f, 0.006f, 0.094f, 0.116f, -0.032f, -0.018f, MAT_RED);
  b.box(f, -0.007f, 0.007f, 0.142f, 0.152f, -0.006f, 0.008f, MAT_RED);
}

void build_lever(Builder& b)
{
  Frame const f{};
  b.box(f, -0.007f, 0.007f, -0.010f, 0.075f, -0.010f, 0.010f, MAT_METAL);
  b.box(f, -0.030f, 0.030f, 0.066f, 0.104f, -0.024f, 0.024f, MAT_BLACK);
  b.box(f, -0.026f, 0.026f, 0.102f, 0.108f, -0.006f, 0.006f, MAT_ORANGE);
}

} // namespace

CockpitMesh build_valkyrie_cockpit()
{
  CockpitMesh mesh;
  Builder solid(mesh.solid);
  Builder glass(mesh.glass);
  Builder shutters(mesh.shutters);
  Builder stick(mesh.stick);
  Builder throttle(mesh.throttle);
  Instruments instruments(solid, mesh.screens);
  build_hull(solid, glass, shutters);
  build_dashboard(solid, instruments);
  build_bow(solid, instruments);
  build_consoles(solid);
  build_stick(stick);
  build_lever(throttle);
  mesh.stick_pivot = {0.0f, -0.545f, -0.600f};
  mesh.throttle_pivot = {-0.720f, -0.405f, -0.455f};
  return mesh;
}

CockpitState read_valkyrie_state(uint8_t const* ram, bool headlight)
{
  constexpr uint16_t JOYSTICK = 0xd5; // 0 is pressed
  constexpr uint16_t ROLL = 0x26;     // -5 to 5
  constexpr uint16_t PITCH = 0x29;    // -12 to 12
  constexpr uint16_t THRUST = 0x22;
  CockpitState state;
  state.stick_x = std::clamp(static_cast<float>(static_cast<int8_t>(ram[ROLL])) / 5, -1.0f, 1.0f);
  state.stick_y =
    std::clamp(static_cast<float>(static_cast<int8_t>(ram[PITCH])) / 12, -1.0f, 1.0f);
  state.throttle = static_cast<float>(ram[THRUST]) / 255.0f;
  state.attack = fractalus::is_attack(ram);
  state.headlight = headlight;
  state.firing = (ram[JOYSTICK] & 0x10) == 0;
  return state;
}
