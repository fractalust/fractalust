// SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string_view>
#include <vector>

#include "ambience.hpp"

#define CHECK(expr)                                                      \
  do {                                                                   \
    if (!(expr)) {                                                       \
      fprintf(stderr, "%s:%d: failed: %s\n", __FILE__, __LINE__, #expr); \
      return EXIT_FAILURE;                                               \
    }                                                                    \
  } while (false)

namespace {

constexpr int RATE = 48000;

std::vector<float> play(Ambience& ambience, int seconds, int block = 128, float game = 0)
{
  std::vector<float> const input(static_cast<size_t>(block), game);
  std::vector<float> all;
  std::vector<float> part;
  for (int left = seconds * RATE; left > 0; left -= block) {
    ambience.mix(input.data(), std::min(left, block), part);
    all.insert(all.end(), part.begin(), part.end());
  }
  return all;
}

/** Largest value, NaN counts as infinity */
float peak(std::vector<float> const& samples)
{
  float result = 0;
  for (float const s : samples) {
    result = std::isfinite(s) ? std::max(result, std::abs(s)) : INFINITY;
  }
  return result;
}

} // namespace

/** Usage: test_ambience game|wind|music|atmosphere|both */
int main(int argc, char** argv)
{
  std::string_view const part = argc > 1 ? argv[1] : "";
  if (part == "game") {
    // Only the game if both are off
    Ambience off(RATE);
    auto const game = play(off, 1, 128, 0.25f);
    CHECK(game.size() == 2 * RATE);
    CHECK(std::ranges::all_of(game, [](float s) { return s == 0.25f; }));

    // The size of the blocks does not matter
    Ambience a(RATE);
    Ambience b(RATE);
    a.set(true, true, false);
    b.set(true, true, false);
    CHECK(play(a, 5, 128) == play(b, 5, 441));
    return EXIT_SUCCESS;
  }

  if (part == "wind") {
    auto const energy = [](std::vector<float> const& samples, size_t from, size_t step) {
      double sum = 0;
      for (size_t i = from; i < samples.size(); i += step) {
        sum += double(samples[i]) * double(samples[i]);
      }
      return sum;
    };
    auto const listen = [](RiftWind const& wind) {
      Ambience ambience(RATE);
      ambience.set(false, true, false);
      ambience.set_wind(wind);
      play(ambience, 5);
      return play(ambience, 12);
    };
    auto const ahead = listen({1, 0, 0, 0});
    auto const right = listen({0, 1, 0, 0});
    auto const behind = listen({-1, 0, 0, 0});
    auto const sheltered = listen({1, 0, 0, 1});
    CHECK(energy(ahead, 0, 1) > 2 * energy(behind, 0, 1));
    CHECK(energy(ahead, 0, 1) > 2 * energy(sheltered, 0, 1));
    CHECK(energy(right, 1, 2) > 1.5 * energy(right, 0, 2));

    // Steady, not like waves
    size_t const window = 2 * RATE * 2;
    double least = INFINITY;
    double most = 0;
    for (size_t i = 0; i + window <= right.size(); i += window) {
      double const e = energy({right.begin() + static_cast<std::ptrdiff_t>(i),
                               right.begin() + static_cast<std::ptrdiff_t>(i + window)}, 0, 1);
      least = std::min(least, e);
      most = std::max(most, e);
    }
    CHECK(most < 2 * least);
    return EXIT_SUCCESS;
  }

  bool const music = part == "music" || part == "both";
  bool const atmosphere = part == "atmosphere" || part == "both";
  CHECK(music || atmosphere);
  Ambience ambience(RATE);
  // Longer than the whole score, never silent or too loud
  for (int i = 0; i < 34; ++i) {
    ambience.set(music, atmosphere, i == 5);
    float const loudest = peak(play(ambience, 10));
    CHECK(loudest > 0.01f && loudest < 0.6f);
  }
  // Silent again after it was turned off
  ambience.set(false, false, false);
  play(ambience, 12);
  CHECK(peak(play(ambience, 1)) == 0);
  return EXIT_SUCCESS;
}
