// SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

// Full 3D cockpit interiors: of the Scavenger Mk IV Modular Planetary Surface Rover, and
// of the Valkyrie fighter for Rescue on Fractalus!
// All coordinates are in seat space (metres: +X right, +Y up, -Z forward).

#pragma once

#include <array>
#include <cstdint>
#include <vector>

#include "rift.hpp"
#include "vr_math.hpp"

struct CockpitVertex
{
  float x, y, z;
  float nx, ny, nz;
  float r, g, b;
  float rough, metal, ao, emissive;
  float u, v;          // metres on the panel
  float width, height; // of the panel, 0 without edges
};

/** A live display quad sampled directly from the C64 framebuffer texture */
struct CockpitScreenVertex
{
  float x, y, z;
  float u, v;                          // 0..1 within the C64 pixel rect (v=0 top, v=1 bottom)
  float area_x, area_y, area_w, area_h; // C64 picture coordinates
  float kind;                          // 0=CRT monitor, 1=message LCD, 2=module icon, 3=indicator LED,
                                       // 4=round, 5=dark panel, 6=as it is, 7=lamp, only yellow is on
};

struct CockpitMesh
{
  std::vector<CockpitVertex> solid;    // opaque rover interior structure
  std::vector<CockpitVertex> glass;    // subtle armored canopy glass panes
  std::vector<CockpitVertex> shutters; // side-window blast shutters (VR "Around cockpit: Black")
  std::vector<CockpitVertex> stick;    // animated rover control joystick (local around pivot)
  std::vector<CockpitVertex> throttle; // animated left-console drive throttle (local around pivot)
  std::vector<CockpitScreenVertex> screens;

  std::array<float, 3> stick_pivot{};
  std::array<float, 3> throttle_pivot{};
};

/** Dynamic rover control & alert state read from the emulated C64 */
struct CockpitState
{
  float stick_x = 0;  // -1 left to +1 right
  float stick_y = 0;  // -1 down to +1 up
  float throttle = 0; // -1 reverse, 0 stopped, +1 full forward
  bool attack = false;
  bool headlight = false;
  bool firing = false;
};

CockpitMesh build_cockpit(); // of the rover
CockpitMesh build_valkyrie_cockpit();
CockpitMesh build_cockpit(Game game);

/** For the RAM of Rescue on Fractalus! */
CockpitState read_valkyrie_state(uint8_t const* ram, bool headlight);

CockpitState read_cockpit_state(GameMemory memory, bool headlight);

/** Seat-space perspective for a desktop window in 3D cockpit mode. Aligns the
    front windshield opening with the game's projection while keeping all six
    overhead monitors and all six modular bays visible at any aspect ratio. */
vr::Eye cockpit_desktop_eye(int width, int height);
