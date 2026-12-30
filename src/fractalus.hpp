// SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

// The data of Rescue on Fractalus! while flying, see docs/fractalus.md

#pragma once

#include <array>
#include <cstdint>

#include "rift.hpp"
#include "shapes.hpp"

namespace fractalus {

/** The game draws into two buffers, each has its own copy of the main loop */
constexpr uint16_t FRAME_DONE_1 = 0x1c1b;
constexpr uint16_t FRAME_DONE_2 = 0x1ceb;
constexpr uint16_t FRAME_SHOWN = 0x37d6; // interrupt has switched the buffers
constexpr uint16_t FLY_DONE = 0x3305;    // interrupt has updated the ship (25 Hz)

constexpr int WORLD_SIZE = 16; // cells, then it repeats
constexpr uint16_t HEIGHTS = 0x0200; // 16x16 bytes
constexpr int HEIGHTS_SIZE = WORLD_SIZE * WORLD_SIZE;

enum class PilotState : uint8_t { NONE = 0, RUNNING = 3, AT_AIRLOCK = 4 };

/** The main loop of the flight is in memory */
bool is_code(uint8_t const* ram);

/** Flying or landed over the planet, not in one of the scenes with the mother ship */
bool is_flight(uint8_t const* ram);

/** The game waits and does not draw the landscape: landed with systems off,
    paused, or a pilot outside of the ship */
bool is_waiting(uint8_t const* ram);

/** Left, top, right, bottom of the running pilot in pixels of the view, or all 0. Like
    the landscape, the figure is part of the bitmap. */
std::array<float, 4> pilot_area(uint8_t const* ram);

/** An enemy has locked on, or a saucer is near */
bool is_attack(uint8_t const* ram);

/** Actively flying over the planet (not landed, paused, waiting, or at the mother ship) */
bool is_live_flight(uint8_t const* ram);

/** Coordinates are close to those of the previous picture, not between 0 and 16 */
RiftFrame read_frame(c64_t const& sys, RiftFrame const& previous);

/** Live ship camera updated at 25 Hz by the flight interrupt, wrapped close to reference */
RiftCamera read_live_camera(uint8_t const* ram, RiftCamera const& reference);

uint8_t sky_color(uint8_t const* ram);
uint8_t ground_color(uint8_t const* ram);
uint8_t ridge_color(uint8_t const* ram);
bool is_flash(uint8_t const* ram); // a hit has changed all colors for a moment

/** Height units, 128 are a cell. Mountains are 128 and more. */
int cell_height(uint8_t const* ram, int x, int y);

int level(uint8_t const* ram);

enum ShapeNumber { SHAPE_GUN, SHAPE_WRECK, SHAPE_WRECK_MIRRORED, SHAPE_BLAST };

/** One of ShapeNumber, or up to three more stages of the explosion. Transparent for
    other numbers. */
Shape read_shape(uint8_t const* ram, int number);

/** Size of a pixel of these shapes: cells, height units */
constexpr double SHAPE_COLUMN = 1.0 / 576;
constexpr double SHAPE_ROW = 128 * SHAPE_COLUMN / (4 * 0.9365);

} // namespace fractalus
