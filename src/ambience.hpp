// SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

// Music and atmospheric sounds while exploring a rift. Not from the game, which
// is silent there, and synthesized without any samples.

#pragma once

#include <memory>
#include <vector>

#include "rift.hpp"

class Machine;

class Ambience
{
public:
  explicit Ambience(int sample_rate);
  ~Ambience();

  /** Play what fits to the game, nothing outside of rifts */
  void follow(Machine const& machine, bool music, bool atmosphere);

  /** What to play from now on, changes are faded. During an attack only a drone
      and a heartbeat are left of the music. */
  void set(bool music, bool atmosphere, bool attack);

  /** Where the rover stands, also faded */
  void set_wind(RiftWind const& wind);

  /** Add it to the sound of the game. The result has pairs of left and right. */
  void mix(float const* game, int count, std::vector<float>& stereo);

private:
  struct Synth;
  std::unique_ptr<Synth> m_synth;
};
