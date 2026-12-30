// SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "ambience.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

#include "machine.hpp"

namespace {

constexpr float TAU = 2 * 3.14159265358979323846f;

template<typename T>
struct Slice
{
  T const* ptr = nullptr;
  size_t len = 0;

  constexpr Slice() = default;
  template<size_t N>
  constexpr Slice(T const (&arr)[N]) : ptr(arr), len(N) {}
  constexpr T const* begin() const { return ptr; }
  constexpr T const* end() const { return ptr + len; }
  constexpr size_t size() const { return len; }
  constexpr T const& operator[](size_t i) const { return ptr[i]; }
};
// In the background, the sounds of the game have a peak of about 0.45
constexpr float MUSIC_VOLUME = 0.65f;
constexpr float ATMOSPHERE_VOLUME = 0.8f;

constexpr float QUIET = 1e-20f; // keeps filters away from slow denormal numbers

// The score. Notes are MIDI numbers, times are beats of a second.

constexpr int CHORD_BEATS = 8;
constexpr int STEPS_PER_BEAT = 2;

struct Chord
{
  int root; // of the drone
  std::array<int, 4> notes;
};

struct ThemeNote
{
  int beat;
  int note;
  int length;
};

/** D minor over a pedal, pulled down by the E flat above it */
constexpr Chord PEDAL[] = {
  {38, {50, 57, 64, 65}}, // Dm add9
  {38, {51, 58, 62, 67}}, // Eb maj7 / D
  {38, {50, 57, 62, 65}}, // Dm
  {34, {46, 53, 62, 64}}, // Bb #11
  {31, {50, 55, 57, 58}}, // Gm add9
  {38, {51, 55, 58, 62}}, // Eb maj7 / D
  {33, {45, 52, 58, 61}}, // A b9
  {33, {45, 50, 57, 64}}, // A sus4
};

/** Minor chords that do not belong to the same key */
constexpr Chord WANDERING[] = {
  {38, {50, 57, 62, 65}}, // Dm
  {34, {46, 53, 61, 65}}, // Bbm
  {33, {45, 57, 62, 65}}, // Dm / A
  {32, {44, 56, 60, 63}}, // Ab
  {31, {43, 55, 58, 62}}, // Gm
  {34, {46, 55, 58, 61}}, // Bbm6
  {33, {45, 52, 58, 61}}, // A b9
  {33, {45, 52, 57, 61}}, // A
};

constexpr Chord EMPTY[] = {
  {38, {50, 57, 64, 65}},
  {38, {51, 57, 62, 68}},
  {38, {50, 57, 64, 65}},
  {38, {51, 57, 62, 68}},
};

constexpr ThemeNote PEDAL_THEME[] = {
  {0, 69, 3},  {3, 70, 1},  {4, 69, 4},  {8, 70, 3},  {11, 69, 1}, {12, 67, 4},
  {16, 65, 3}, {19, 64, 1}, {20, 62, 4}, {24, 64, 6}, {32, 62, 2}, {34, 67, 2},
  {36, 70, 4}, {40, 74, 4}, {44, 70, 2}, {46, 67, 2}, {48, 70, 3}, {51, 69, 1},
  {52, 73, 4}, {56, 69, 6},
};

constexpr ThemeNote WANDERING_THEME[] = {
  {0, 74, 3},  {3, 76, 1},  {4, 77, 4},  {8, 77, 3},  {11, 75, 1}, {12, 73, 4},
  {16, 74, 3}, {19, 72, 1}, {20, 69, 4}, {24, 72, 3}, {27, 70, 1}, {28, 68, 4},
  {32, 70, 3}, {35, 69, 1}, {36, 67, 4}, {40, 73, 3}, {43, 72, 1}, {44, 67, 4},
  {48, 70, 4}, {52, 69, 2}, {54, 67, 2}, {56, 64, 6},
};

struct Section
{
  Slice<Chord> chords;
  Slice<ThemeNote> theme;
  bool pad;
  bool heartbeat;
  float bells; // probability that a phrase starts at a beat
};

constexpr Section SECTIONS[] = {
  {PEDAL, {}, true, false, 0.12f},
  {PEDAL, PEDAL_THEME, true, false, 0.03f},
  {EMPTY, {}, false, true, 0.2f},
  {WANDERING, {}, true, false, 0.15f},
  {WANDERING, WANDERING_THEME, true, true, 0.03f},
  {EMPTY, {}, false, false, 0.12f},
};

float note_frequency(int note)
{
  return 440 * std::exp2(static_cast<float>(note - 69) / 12);
}

float smooth(float t)
{
  t = std::clamp(t, 0.0f, 1.0f);
  return t * t * (3 - 2 * t);
}

struct Stereo
{
  float left = 0;
  float right = 0;

  /** pan is -1 for left to 1 for right */
  void add(float value, float pan)
  {
    left += value * std::sqrt((1 - pan) / 2);
    right += value * std::sqrt((1 + pan) / 2);
  }
  void add(Stereo const& other, float level)
  {
    left += other.left * level;
    right += other.right * level;
  }
};

/** Always the same, so that sounds can be tested */
class Random
{
public:
  /** 0 to 1 */
  float operator()()
  {
    m_state ^= m_state << 13;
    m_state ^= m_state >> 17;
    m_state ^= m_state << 5;
    return static_cast<float>(m_state >> 8) / 16777216.0f;
  }
  float range(float from, float to) { return from + (to - from) * (*this)(); }

private:
  uint32_t m_state = 0x4b524946;
};

/** Phase from 0 to 1 */
struct Oscillator
{
  float phase = 0;

  float step(float increment)
  {
    phase += increment;
    phase -= std::floor(phase);
    return phase;
  }
  float sine(float increment) { return std::sin(TAU * step(increment)); }
  float saw(float increment) { return saw_at(step(increment), increment); }
  float pulse(float increment, float width)
  {
    float const p = step(increment);
    float const q = p + 1 - width;
    return (saw_at(p, increment) - saw_at(q - std::floor(q), increment)) / 2;
  }

private:
  /** With a rounded step, against aliasing */
  static float saw_at(float p, float increment)
  {
    float value = 2 * p - 1;
    if (p < increment) {
      float const t = p / increment - 1;
      value += t * t;
    } else if (p > 1 - increment) {
      float const t = (p - 1) / increment + 1;
      value -= t * t;
    }
    return value;
  }
};

/** State variable filter */
struct Filter
{
  float g = 0, k = 1, a = 1;
  float s1 = 0, s2 = 0;
  float low = 0, band = 0; // band has the level 1 at the frequency

  void set(float frequency, float q, float rate)
  {
    g = std::tan(TAU / 2 * std::min(frequency / rate, 0.45f));
    k = 1 / q;
    a = 1 / (1 + g * (g + k));
  }
  void process(float in)
  {
    float const v1 = a * (s1 + g * (in + QUIET - s2));
    float const v2 = s2 + g * v1;
    s1 = 2 * v1 - s1;
    s2 = 2 * v2 - s2;
    low = v2;
    band = v1 * k;
  }
};

/** Moves to random values from 0 to 1, at a random time */
struct Wander
{
  float target = 0.3f;
  float first = 0.3f;
  float value = 0.3f;
  float wait = 0;

  void update(float dt, float min_time, float max_time, Random& random)
  {
    wait -= dt;
    if (wait <= 0) {
      wait = random.range(min_time, max_time);
      target = random();
    }
    float const amount = 1 - std::exp(-dt * 3 / min_time);
    first += (target - first) * amount;
    value += (first - value) * amount;
  }
};

/** Large and dark room: delays that feed all others */
class Reverb
{
public:
  explicit Reverb(float rate)
  {
    constexpr std::array<float, LINES> TIMES = {0.0411f, 0.0487f, 0.0533f, 0.0617f,
                                                0.0691f, 0.0757f, 0.0839f, 0.0911f};
    constexpr float DECAY = 5; // seconds until it is not audible
    for (size_t i = 0; i < LINES; ++i) {
      m_lines[i].resize(static_cast<size_t>(TIMES[i] * rate));
      m_feedback[i] = std::pow(10.0f, -3 * TIMES[i] / DECAY);
    }
    m_damping = 1 - std::exp(-TAU * 2800 / rate);
  }

  Stereo process(Stereo const& in)
  {
    std::array<float, LINES> out{};
    float sum = 0;
    for (size_t i = 0; i < LINES; ++i) {
      m_dark[i] += (m_lines[i][m_pos[i]] - m_dark[i]) * m_damping;
      out[i] = m_dark[i] * m_feedback[i];
      sum += out[i];
    }
    Stereo result;
    for (size_t i = 0; i < LINES; ++i) {
      bool const left = i % 2 == 0;
      m_lines[i][m_pos[i]] = out[i] - sum * 2 / LINES + (left ? in.left : in.right) + QUIET;
      m_pos[i] = (m_pos[i] + 1) % m_lines[i].size();
      (left ? result.left : result.right) += (i & 2) ? -out[i] : out[i];
    }
    return result;
  }

private:
  static constexpr size_t LINES = 8;
  std::array<std::vector<float>, LINES> m_lines;
  std::array<size_t, LINES> m_pos{};
  std::array<float, LINES> m_feedback{};
  std::array<float, LINES> m_dark{};
  float m_damping;
};

/** Repeats on alternating sides */
class Echo
{
public:
  explicit Echo(float rate) : m_buffer(static_cast<size_t>(rate * 0.75f)) {}

  Stereo process(Stereo const& in)
  {
    constexpr float FEEDBACK = 0.45f;
    Stereo const out = m_buffer[m_pos];
    m_buffer[m_pos] = {in.left + out.right * FEEDBACK + QUIET,
                       in.right + out.left * FEEDBACK + QUIET};
    m_pos = (m_pos + 1) % m_buffer.size();
    return out;
  }

private:
  std::vector<Stereo> m_buffer;
  size_t m_pos = 0;
};

struct Note
{
  enum class Kind { PAD, LEAD, BELL, HEARTBEAT };

  Kind kind;
  float frequency;
  float length; // seconds, without the release
  float level;
  float pan;
  float age = 0;
  Oscillator a{};
  Oscillator b{};
};

/** Old metal bends somewhere far away */
struct Groan
{
  float age = 0;
  float length = 0; // none if 0
  float frequency = 0;
  float bend = 0;
  float pan = 0;
  std::array<Oscillator, 5> partials{};
  Oscillator flutter{};
};

} // namespace

struct Ambience::Synth
{
  static constexpr int CONTROL = 32; // samples between changes of the filters

  explicit Synth(int sample_rate)
    : rate(static_cast<float>(sample_rate)), dt(1 / rate), echo(rate), reverb(rate)
  {}

  void control();
  void step();
  void play(Note::Kind kind, int note, float length, float level, float pan = 0);
  void add_music(Stereo& dry, Stereo& wet, float volume);
  void add_atmosphere(Stereo& dry, Stereo& wet, float volume);
  void add_groan(Stereo& wet);
  Stereo next();

  float const rate;
  float const dt;
  Random random; // of the music
  Random noise;

  bool music = false;
  bool atmosphere = false;
  bool attack = false;
  float music_level = 0;
  float atmosphere_level = 0;
  float calm = 1;      // 0 during an attack
  float idle = 1000;   // seconds since there was something to play
  unsigned samples = 0;
  float time = 0;      // for slow changes, starts again after a while

  // Music
  bool playing = false;
  size_t section = 0;
  int position = 0; // steps in the section
  float next_step = 0;
  int phrase = 0;   // notes left of the bells
  int phrase_wait = 0;
  std::vector<Note> notes;
  float root = 0;
  std::array<Oscillator, 3> drone{};
  Filter drone_filter, lead_filter;
  std::array<Filter, 2> pad_filters{};
  Echo echo;

  // Atmosphere
  RiftWind wind_target;
  RiftWind wind;
  Wander pitch, turbulence;
  std::array<Filter, 2> air{};   // steady noise, left and right
  std::array<Filter, 2> howl{};  // between mountains
  Filter whistle;                // at the edges of the rover
  Filter rumble;
  std::array<Filter, 2> hull{};  // what gets through the armor
  std::array<Filter, 2> hull_far{}; // for reverberation only
  std::array<Filter, 2> boom{};  // resonance of the inside
  float air_level = 0;
  float howl_level = 0;
  float whistle_level = 0;
  float buffet_level = 0;
  float thunder = 0; // level
  float thunder_target = 0;
  float next_thunder = 40;
  float next_groan = 20;
  Groan groan;

  Reverb reverb;
};

void Ambience::Synth::play(Note::Kind kind, int note, float length, float level, float pan)
{
  Note& added = notes.emplace_back(Note{kind, note_frequency(note), length, level, pan});
  added.a.phase = random();
  added.b.phase = random();
  if (kind == Note::Kind::HEARTBEAT || kind == Note::Kind::BELL) {
    added.a.phase = added.b.phase = 0; // no click
  }
}

/** The score, called twice per beat */
void Ambience::Synth::step()
{
  constexpr int CHORD_STEPS = CHORD_BEATS * STEPS_PER_BEAT;
  Section const& now = SECTIONS[section];
  Chord const& chord = now.chords[static_cast<size_t>(position / CHORD_STEPS)];
  int const beat = position / STEPS_PER_BEAT;
  bool const on_beat = position % STEPS_PER_BEAT == 0;

  if (position % CHORD_STEPS == 0) {
    root = note_frequency(chord.root);
    if (now.pad) {
      for (size_t i = 0; i < chord.notes.size(); ++i) {
        play(Note::Kind::PAD, chord.notes[i], CHORD_BEATS, 0.03f,
             static_cast<float>(i) * 0.4f - 0.6f);
      }
    }
  }
  if (on_beat) {
    for (ThemeNote const& note : now.theme) {
      if (note.beat == beat) {
        play(Note::Kind::LEAD, note.note, static_cast<float>(note.length), 0.045f, 0.15f);
      }
    }
  }

  // Two beats close together, faster during an attack
  int const heartbeat = position % (attack ? 4 : 8);
  if ((now.heartbeat || attack) && heartbeat < 2) {
    play(Note::Kind::HEARTBEAT, 33, 1, heartbeat == 0 ? 0.2f : 0.13f);
  }

  // Bells, a few notes of the chord and then nothing for a while
  if (phrase == 0 && on_beat && random() < now.bells) {
    phrase = 2 + static_cast<int>(random() * 3);
    phrase_wait = 0;
  }
  if (phrase > 0 && --phrase_wait < 0) {
    --phrase;
    phrase_wait = static_cast<int>(random() * 3);
    int const note = chord.notes[static_cast<size_t>(random() * 4)];
    play(Note::Kind::BELL, note + (note < 60 ? 24 : 12), 6, random.range(0.03f, 0.06f),
         random.range(-0.8f, 0.8f));
  }

  if (++position == static_cast<int>(now.chords.size()) * CHORD_STEPS) {
    position = 0;
    section = (section + 1) % std::size(SECTIONS);
  }
}

/** Everything that changes slowly */
void Ambience::Synth::control()
{
  float const elapsed = CONTROL * dt;
  auto const fade = [&](float& level, bool on, float seconds) {
    level = std::clamp(level + (on ? elapsed : -elapsed) / seconds, 0.0f, 1.0f);
  };
  fade(music_level, music, music ? 3.0f : 1.5f);
  fade(atmosphere_level, atmosphere, atmosphere ? 2.0f : 1.0f);
  fade(calm, !attack, attack ? 1.5f : 5.0f);
  time = std::fmod(time + elapsed, 1000.0f);

  if (music_level == 0) {
    // Start from the beginning the next time
    playing = false;
    notes.clear();
  } else if (!playing) {
    playing = true;
    section = 0;
    position = 0;
    next_step = 0;
    phrase = 0;
  }
  if (playing) {
    next_step -= elapsed;
    if (next_step <= 0) {
      next_step += 1.0f / STEPS_PER_BEAT;
      step();
    }
    notes.erase(std::remove_if(notes.begin(), notes.end(),
                               [](Note const& note) { return note.age > note.length + 4; }),
                notes.end());
    drone_filter.set(190 + 110 * std::sin(TAU * time * 0.05f), 1.5f, rate);
    lead_filter.set(1100 + 300 * std::sin(TAU * time * 0.07f), 0.8f, rate);
    for (size_t i = 0; i < 2; ++i) {
      float const lfo = std::sin(TAU * (time * 0.031f + static_cast<float>(i) * 0.2f));
      pad_filters[i].set(750 + 400 * lfo, 0.9f, rate);
    }
  }

  float const amount = 1 - std::exp(-elapsed / 0.7f);
  wind.ahead += (wind_target.ahead - wind.ahead) * amount;
  wind.right += (wind_target.right - wind.right) * amount;
  wind.enclosed += (wind_target.enclosed - wind.enclosed) * amount;
  wind.sheltered += (wind_target.sheltered - wind.sheltered) * amount;
  wind.gust += (wind_target.gust - wind.gust) * amount;

  // The level hardly changes on its own, or it sounds like waves at a beach
  pitch.update(elapsed, 4, 10, noise);
  turbulence.update(elapsed, 0.15f, 0.4f, noise);
  float const exposed = (1 - 0.75f * wind.sheltered) * (0.86f + 0.28f * wind.gust);
  float const ahead = std::max(wind.ahead, 0.0f);
  float const across = wind.right * wind.right;
  // Most of it at the front, least at the back where the engine is
  air_level = exposed * (0.4f + 0.2f * wind.ahead + 0.1f * across);
  buffet_level = exposed * ahead * ahead * (0.5f + turbulence.value);
  whistle_level = exposed * across * (0.8f + 0.4f * pitch.value);
  howl_level = wind.enclosed * (0.8f + 0.4f * wind.gust);
  for (size_t i = 0; i < 2; ++i) {
    float const offset = i == 0 ? 0.97f : 1.03f;
    air[i].set((210 + 130 * ahead - 60 * wind.enclosed) * offset, 0.5f, rate);
    howl[i].set((i == 0 ? 205.0f : 290.0f) * (0.94f + 0.12f * pitch.value), 14, rate);
    hull[i].set(380, 0.7f, rate);
    hull_far[i].set(380, 0.7f, rate);
    boom[i].set(118 * offset, 3, rate);
  }
  whistle.set(430 + 90 * pitch.value, 20, rate);
  rumble.set(65, 0.8f, rate);

  next_thunder -= elapsed;
  if (next_thunder <= 0) {
    next_thunder = noise.range(60, 150);
    thunder_target = noise.range(0.5f, 1);
  }
  thunder_target *= std::exp(-elapsed / 2.5f);
  thunder += (thunder_target - thunder) * (1 - std::exp(-elapsed / 0.6f));

  next_groan -= elapsed;
  if (next_groan <= 0) {
    next_groan = noise.range(20, 55);
    groan = Groan{};
    groan.length = noise.range(2.5f, 5);
    groan.frequency = noise.range(70, 150);
    groan.bend = noise.range(-0.25f, 0.2f);
    groan.pan = noise.range(-0.9f, 0.9f);
  }
}

void Ambience::Synth::add_music(Stereo& dry, Stereo& wet, float volume)
{
  Stereo pad;
  float lead = 0;
  Stereo bells;
  float heart = 0;
  for (Note& note : notes) {
    float const f = note.frequency * dt;
    note.age += dt;
    switch (note.kind) {
    case Note::Kind::PAD: {
      float const envelope =
        smooth(note.age / 3) * (1 - smooth((note.age - note.length) / 4));
      pad.add((note.a.saw(f * 0.997f) + note.b.saw(f * 1.004f)) * envelope * note.level, note.pan);
      break;
    }
    case Note::Kind::LEAD: {
      // The pulse wave of the SID with changing width and late vibrato
      float const envelope =
        smooth(note.age / 0.35f) * (1 - smooth((note.age - note.length + 0.1f) / 0.8f));
      float const vibrato =
        1 + 0.006f * smooth(note.age - 0.6f) * std::sin(TAU * 4.6f * note.age);
      float const width = 0.3f + 0.15f * std::sin(TAU * 0.4f * note.age);
      lead += note.a.pulse(f * vibrato, width) * envelope * note.level;
      break;
    }
    case Note::Kind::BELL: {
      // Ring modulation, brighter at the start
      float const base = note.a.sine(f);
      float const ring = base * note.b.sine(f * 2.76f);
      float const attack_envelope = std::min(note.age / 0.004f, 1.0f);
      bells.add((base * 0.6f * std::exp(-note.age * 1.3f) + ring * std::exp(-note.age * 3)) *
                  attack_envelope * note.level,
                note.pan);
      break;
    }
    case Note::Kind::HEARTBEAT:
      heart += note.a.sine(f * (1 + 1.5f * std::exp(-note.age * 25))) *
               std::min(note.age / 0.005f, 1.0f) * std::exp(-note.age * 6) * note.level;
      break;
    }
  }

  float const f = root * dt;
  drone_filter.process(drone[0].saw(f * 0.998f) + drone[1].saw(f * 1.003f));
  float const low = drone_filter.low * 0.04f + drone[2].sine(f) * 0.035f;
  pad_filters[0].process(pad.left);
  pad_filters[1].process(pad.right);
  lead_filter.process(lead);

  Stereo tones; // not during an attack
  tones.add({pad_filters[0].low, pad_filters[1].low}, 1);
  tones.add(lead_filter.low, 0.15f);
  tones.add(bells, 1);
  Stereo echoed = bells;
  echoed.add(lead_filter.low * 0.5f, 0);
  Stereo const repeats = echo.process(echoed);
  tones.add(repeats, 0.6f);

  dry.add(tones, calm * volume);
  wet.add(tones, calm * volume * 0.3f);
  dry.add({low + heart, low + heart}, volume);
  wet.add({heart, heart}, volume * 0.15f);
}

void Ambience::Synth::add_groan(Stereo& wet)
{
  if (groan.age >= groan.length) {
    return;
  }
  constexpr std::array<float, 5> RATIOS = {1, 1.483f, 2.09f, 2.756f, 4.17f};
  groan.age += dt;
  float const t = groan.age / groan.length;
  float const f = groan.frequency * (1 + groan.bend * smooth(t)) * dt;
  // It sticks and slips
  float const flutter = 0.6f + 0.4f * groan.flutter.sine((5 + 9 * t) * dt);
  float value = 0;
  for (size_t i = 0; i < RATIOS.size(); ++i) {
    value += groan.partials[i].sine(f * RATIOS[i]) / static_cast<float>(i + 1);
  }
  wet.add(value * flutter * smooth(t * 3) * smooth((1 - t) * 2) * 0.02f, groan.pan);
}

void Ambience::Synth::add_atmosphere(Stereo& dry, Stereo& wet, float volume)
{
  rumble.process(noise() * 2 - 1);
  whistle.process(noise() * 2 - 1);
  float const low = rumble.low * (0.15f + 0.8f * buffet_level + 1.5f * thunder);
  Stereo outside{low, low};
  outside.add(whistle.band * whistle_level * 0.9f, wind.right * 0.8f);
  std::array<float, 2> sides{};
  for (size_t i = 0; i < 2; ++i) {
    float const white = noise() * 2 - 1;
    air[i].process(white);
    howl[i].process(white);
    // More of it on the side of the wind
    float const balance = 1 + (i == 0 ? -0.35f : 0.35f) * wind.right;
    sides[i] = air[i].band * air_level * balance;
  }
  outside.add({sides[0], sides[1]}, 1);
  outside.add(howl[0].band * howl_level, -0.4f);
  outside.add(howl[1].band * howl_level * 0.7f, 0.4f);
  Stereo far;
  add_groan(far);

  // All of this is heard from inside the rover
  hull[0].process(outside.left);
  hull[1].process(outside.right);
  hull_far[0].process(far.left);
  hull_far[1].process(far.right);
  boom[0].process(outside.left);
  boom[1].process(outside.right);
  Stereo const inside{hull[0].low + boom[0].band * 0.5f, hull[1].low + boom[1].band * 0.5f};
  dry.add(inside, volume);
  wet.add(inside, volume * (0.05f + 0.25f * wind.enclosed));
  wet.add({hull_far[0].low, hull_far[1].low}, volume * 0.8f);
}

Stereo Ambience::Synth::next()
{
  if (samples++ % CONTROL == 0) {
    control();
  }
  // Until the reverberation is over
  constexpr float TAIL = 8;
  bool const active = music_level > 0 || atmosphere_level > 0;
  idle = active ? 0 : idle + dt;
  if (idle > TAIL) {
    return {};
  }
  Stereo dry;
  Stereo wet;
  if (music_level > 0) {
    add_music(dry, wet, music_level * MUSIC_VOLUME);
  }
  if (atmosphere_level > 0) {
    add_atmosphere(dry, wet, atmosphere_level * ATMOSPHERE_VOLUME);
  }
  dry.add(reverb.process(wet), 1);
  return dry;
}

Ambience::Ambience(int sample_rate) : m_synth(std::make_unique<Synth>(sample_rate)) {}

Ambience::~Ambience() = default;

void Ambience::set(bool music, bool atmosphere, bool attack)
{
  m_synth->music = music;
  m_synth->atmosphere = atmosphere;
  m_synth->attack = attack;
}

void Ambience::set_wind(RiftWind const& wind)
{
  m_synth->wind_target = wind;
}

void Ambience::follow(Machine const& machine, bool music, bool atmosphere)
{
  bool const in_rift = machine.in_rift();
  GameMemory const ram = machine.memory();
  set(in_rift && music, in_rift && atmosphere, in_rift && is_rift_attack(ram));
  if (in_rift && atmosphere) {
    set_wind(rift_wind(ram, machine.rift_frame().view.camera, machine.time()));
  }
}

void Ambience::mix(float const* game, int count, std::vector<float>& stereo)
{
  stereo.resize(static_cast<size_t>(count) * 2);
  for (size_t i = 0; i < static_cast<size_t>(count); ++i) {
    Stereo const added = m_synth->next();
    stereo[i * 2] = game[i] + added.left;
    stereo[i * 2 + 1] = game[i] + added.right;
  }
}
