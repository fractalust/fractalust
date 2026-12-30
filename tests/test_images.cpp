// SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

// Tests tape images and archives, with made up files

#include <cstdio>
#include <cstdlib>
#include <stdexcept>
#include <string>

#include "drive.hpp"
#include "t64.hpp"
#include "zip.hpp"

#define CHECK(expr)                                                      \
  do {                                                                   \
    if (!(expr)) {                                                       \
      fprintf(stderr, "%s:%d: failed: %s\n", __FILE__, __LINE__, #expr); \
      return EXIT_FAILURE;                                               \
    }                                                                    \
  } while (false)

namespace {

// expected_text() compressed with codes of its own, and with the fixed ones
constexpr uint8_t DYNAMIC[] = {
  109, 213, 177, 109, 67, 49, 12, 64, 193, 85, 254, 0, 41, 66, 137, 164, 232, 117,
  12, 56, 149, 1, 3, 137, 247, 71, 6, 240, 181, 175, 210, 9, 20, 117, 187, 93,
  247, 215, 251, 253, 124, 252, 93, 175, 159, 235, 254, 120, 252, 126, 93, 183, 65, 59,
  104, 141, 86, 104, 137, 182, 209, 22, 90, 160, 125, 127, 182, 129, 99, 224, 24, 56,
  6, 142, 129, 99, 224, 24, 56, 6, 142, 129, 99, 224, 56, 112, 28, 56, 14, 28,
  7, 142, 3, 199, 129, 227, 192, 113, 224, 56, 112, 28, 56, 26, 142, 134, 163, 225,
  104, 56, 26, 142, 134, 163, 225, 104, 56, 26, 142, 134, 163, 224, 40, 56, 10, 142,
  130, 163, 224, 40, 56, 10, 142, 130, 163, 224, 40, 56, 18, 142, 132, 35, 225, 72,
  56, 18, 142, 132, 35, 225, 72, 56, 18, 142, 132, 99, 195, 177, 225, 216, 112, 108,
  56, 54, 28, 27, 142, 13, 199, 134, 99, 195, 177, 225, 88, 112, 44, 56, 22, 28,
  11, 142, 5, 199, 130, 99, 193, 177, 224, 88, 112, 44, 56, 2, 142, 128, 35, 224,
  8, 56, 2, 142, 128, 35, 224, 8, 56, 2, 142, 128, 67, 223, 7, 54, 29, 150,
  6, 222, 31, 70, 25, 83, 129, 11, 198, 89, 63, 211, 63,
};
constexpr uint8_t FIXED[] = {
  179, 180, 84, 72, 202, 47, 41, 201, 73, 45, 86, 200, 79, 83, 72, 74, 77, 45,
  210, 81, 176, 180, 192, 34, 102, 142, 69, 204, 12, 139, 152, 41, 22, 49, 19, 44,
  98, 198, 88, 196, 140, 176, 136, 25, 98, 17, 51, 192, 20, 179, 192, 226, 15, 11,
  44, 254, 176, 192, 226, 15, 11, 44, 254, 176, 192, 226, 15, 11, 44, 254, 176, 192,
  226, 15, 11, 44, 254, 176, 192, 226, 15, 11, 44, 254, 48, 199, 226, 15, 115, 44,
  254, 48, 199, 226, 15, 115, 44, 254, 48, 199, 226, 15, 115, 44, 254, 48, 199, 226,
  15, 115, 44, 254, 48, 199, 226, 15, 115, 44, 254, 48, 195, 226, 15, 51, 44, 254,
  48, 195, 226, 15, 51, 44, 254, 48, 195, 226, 15, 51, 44, 254, 48, 195, 226, 15,
  51, 44, 254, 48, 195, 226, 15, 51, 44, 254, 48, 197, 226, 15, 83, 44, 254, 48,
  197, 226, 15, 83, 44, 254, 48, 197, 226, 15, 83, 44, 254, 48, 197, 226, 15, 83,
  44, 254, 48, 197, 226, 15, 83, 44, 254, 48, 193, 226, 15, 19, 44, 254, 48, 193,
  226, 15, 19, 44, 254, 48, 193, 226, 15, 19, 44, 254, 48, 193, 226, 15, 19, 44,
  254, 48, 193, 226, 15, 19, 44, 254, 48, 198, 226, 15, 99, 44, 254, 48, 198, 226,
  15, 99, 44, 254, 48, 198, 226, 15, 99, 44, 254, 48, 198, 226, 15, 99, 44, 254,
  48, 198, 226, 15, 99, 44, 254, 48, 194, 226, 15, 35, 44, 254, 48, 194, 226, 15,
  35, 44, 254, 48, 194, 226, 15, 35, 44, 254, 48, 194, 226, 15, 35, 44, 254, 48,
  194, 226, 15, 35, 44, 254, 48, 196, 226, 15, 67, 44, 254, 48, 196, 226, 15, 67,
  44, 254, 48, 196, 226, 15, 67, 44, 254, 48, 196, 226, 15, 67, 44, 254, 48, 196,
  226, 15, 67, 44, 254, 192, 86, 125, 96, 41, 233, 176, 20, 26, 88, 242, 31, 150,
  164, 140, 37, 85, 96, 9, 96, 44, 110, 197, 20, 2, 0,
};

std::string expected_text()
{
  std::string text;
  for (int i = 99; i > 0; --i) {
    text += std::to_string(i) + " bottles of beer, ";
  }
  return text;
}

void append(Bytes& data, uint32_t value, int size)
{
  for (int i = 0; i < size; ++i) {
    data.push_back(static_cast<uint8_t>(value >> 8 * i));
  }
}

void append(Bytes& data, std::string const& text)
{
  data.insert(data.end(), text.begin(), text.end());
}

uint32_t crc32(Bytes const& data)
{
  uint32_t crc = 0xffffffff;
  for (uint8_t const byte : data) {
    crc ^= byte;
    for (int i = 0; i < 8; ++i) {
      crc = crc >> 1 ^ (crc & 1 ? 0xedb88320 : 0);
    }
  }
  return ~crc;
}

/** Tape with the programs ONE and TWO OF TWO, the second without a right end address */
Bytes make_tape()
{
  Bytes tape;
  append(tape, "C64S tape image file");
  tape.resize(32);
  append(tape, 0x0100, 2);
  append(tape, 3, 2); // the last entry is not used
  append(tape, 2, 2);
  tape.resize(64, ' ');
  auto const entry = [&](std::string name, uint32_t start, uint32_t end, uint32_t offset) {
    append(tape, 0x8201, 2);
    append(tape, start, 2);
    append(tape, end, 2);
    append(tape, 0, 2);
    append(tape, offset, 4);
    append(tape, 0, 4);
    name.resize(16, ' ');
    append(tape, name);
  };
  entry("ONE", 0x0801, 0x0804, 160);
  entry("TWO OF TWO", 0xc000, 0xc3c6, 163);
  tape.resize(160);
  append(tape, "abc");
  append(tape, "12345");
  return tape;
}

/** Archive with uncompressed files */
Bytes make_zip(Bytes const& image, std::string const& name)
{
  Bytes zip;
  Bytes directory;
  int count = 0;
  auto const add = [&](std::string const& file, Bytes const& content) {
    auto const offset = static_cast<uint32_t>(zip.size());
    auto const size = static_cast<uint32_t>(content.size());
    auto const length = static_cast<uint32_t>(file.size());
    append(zip, 0x04034b50, 4);
    append(zip, 20, 2);
    append(zip, 0, 2 + 2 + 4); // flags, not compressed, time
    append(zip, crc32(content), 4);
    append(zip, size, 4);
    append(zip, size, 4);
    append(zip, length, 4);
    append(zip, file);
    zip.insert(zip.end(), content.begin(), content.end());

    append(directory, 0x02014b50, 4);
    append(directory, 20 << 16 | 20, 4);
    append(directory, 0, 4);
    append(directory, 0, 4);
    append(directory, crc32(content), 4);
    append(directory, size, 4);
    append(directory, size, 4);
    append(directory, length, 4);
    append(directory, 0, 4);
    append(directory, 0, 2);
    append(directory, 0, 4);
    append(directory, offset, 4);
    append(directory, file);
    ++count;
  };
  add("readme.txt", {'h', 'i'});
  add(name, image);
  auto const start = static_cast<uint32_t>(zip.size());
  zip.insert(zip.end(), directory.begin(), directory.end());
  append(zip, 0x06054b50, 4);
  append(zip, 0, 4);
  append(zip, static_cast<uint32_t>(count << 16 | count), 4);
  append(zip, static_cast<uint32_t>(directory.size()), 4);
  append(zip, start, 4);
  append(zip, 0, 2);
  return zip;
}

template<typename F>
bool throws(F function)
{
  try {
    function();
  } catch (std::runtime_error const&) {
    return true;
  }
  return false;
}

} // namespace

int main()
{
  std::string const text = expected_text();
  Bytes const expected(text.begin(), text.end());
  CHECK(inflate(DYNAMIC, sizeof(DYNAMIC), expected.size()) == expected);
  CHECK(inflate(FIXED, sizeof(FIXED), expected.size()) == expected);
  CHECK(throws([&] { inflate(DYNAMIC, sizeof(DYNAMIC) / 2, expected.size()); }));
  CHECK(throws([&] { inflate(FIXED, sizeof(FIXED), expected.size() - 1); }));

  Bytes const image = make_tape();
  CHECK(T64::is_t64(image) && !T64::is_t64(expected) && !T64::is_t64({}));
  T64 const tape(image);
  CHECK(tape.entries().size() == 2);
  CHECK(tape.entries()[1].name == "TWO OF TWO");
  CHECK((tape.read("ONE") == Bytes{0x01, 0x08, 'a', 'b', 'c'}));
  CHECK((tape.read("TWO*") == Bytes{0x00, 0xc0, '1', '2', '3', '4', '5'}));
  CHECK(!tape.read("THREE"));
  CHECK(throws([&] { T64(Bytes(image.begin(), image.begin() + 130)); }));

  Bytes zip = make_zip(image, "dir/GAME.T64");
  CHECK(is_zip(zip) && !is_zip(image));
  CHECK(unzip_image(zip) == image);
  CHECK(throws([&] { unzip_image(make_zip(image, "game.prg")); }));
  CHECK(throws([&] { unzip_image(Bytes(zip.begin(), zip.end() - 30)); }));
  zip[150] ^= 1; // in the image, does not match the checksum
  CHECK(throws([&] { unzip_image(zip); }));
  return EXIT_SUCCESS;
}
