// SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "zip.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <stdexcept>

namespace {

[[noreturn]] void damaged()
{
  throw std::runtime_error("damaged .zip archive");
}

constexpr size_t MAX_IMAGE = 16 * 1024 * 1024;

class BitReader
{
public:
  BitReader(uint8_t const* data, size_t size) : m_data(data), m_size(size) {}

  /** The next bits, the first one is the lowest */
  int bits(int count)
  {
    int value = 0;
    for (int i = 0; i < count; ++i, ++m_pos) {
      if (m_pos / 8 >= m_size) {
        damaged();
      }
      value |= (m_data[m_pos / 8] >> (m_pos % 8) & 1) << i;
    }
    return value;
  }

  void align() { m_pos = (m_pos + 7) / 8 * 8; }

private:
  uint8_t const* m_data;
  size_t m_size;
  size_t m_pos = 0;
};

/** Canonical Huffman code */
class Huffman
{
public:
  Huffman(uint8_t const* lengths, int count)
  {
    for (int i = 0; i < count; ++i) {
      ++m_count[lengths[i]];
    }
    m_count[0] = 0;
    std::array<int, 17> offsets{};
    for (size_t i = 1; i < 16; ++i) {
      offsets[i + 1] = offsets[i] + m_count[i];
    }
    for (int i = 0; i < count; ++i) {
      if (lengths[i]) {
        m_symbols[static_cast<size_t>(offsets[lengths[i]]++)] = i;
      }
    }
  }

  int decode(BitReader& in) const
  {
    int code = 0;
    int first = 0;
    int index = 0;
    for (size_t length = 1; length < 16; ++length) {
      code |= in.bits(1);
      if (code - first < m_count[length]) {
        return m_symbols[static_cast<size_t>(index + code - first)];
      }
      index += m_count[length];
      first = (first + m_count[length]) << 1;
      code <<= 1;
    }
    damaged();
  }

private:
  std::array<int, 16> m_count{};
  std::array<int, 288> m_symbols{};
};

void inflate_block(BitReader& in, Bytes& out, size_t limit, Huffman const& literals,
                   Huffman const& distances)
{
  constexpr int LENGTH_BASE[] = {3,  4,  5,  6,  7,  8,  9,  10, 11,  13,  15,  17,  19,  23, 27,
                                 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
  constexpr int LENGTH_BITS[] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2,
                                 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
  constexpr int DISTANCE_BASE[] = {1,   2,   3,   4,   5,   7,    9,    13,   17,   25,
                                   33,  49,  65,  97,  129, 193,  257,  385,  513,  769,
                                   1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
  for (;;) {
    int const symbol = literals.decode(in);
    if (symbol == 256) {
      return;
    }
    if (symbol < 256) {
      if (out.size() >= limit) {
        damaged();
      }
      out.push_back(static_cast<uint8_t>(symbol));
      continue;
    }
    if (symbol > 285) {
      damaged();
    }
    int const length = LENGTH_BASE[symbol - 257] + in.bits(LENGTH_BITS[symbol - 257]);
    int const code = distances.decode(in);
    if (code > 29) {
      damaged();
    }
    auto const distance =
      static_cast<size_t>(DISTANCE_BASE[code] + in.bits(code < 2 ? 0 : code / 2 - 1));
    if (distance > out.size() || out.size() + static_cast<size_t>(length) > limit) {
      damaged();
    }
    for (int i = 0; i < length; ++i) {
      out.push_back(out[out.size() - distance]);
    }
  }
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

size_t number(Bytes const& data, size_t pos, int bytes)
{
  if (pos + static_cast<size_t>(bytes) > data.size()) {
    damaged();
  }
  size_t value = 0;
  for (int i = 0; i < bytes; ++i) {
    value |= static_cast<size_t>(data[pos + static_cast<size_t>(i)]) << (8 * i);
  }
  return value;
}

} // namespace

Bytes inflate(uint8_t const* data, size_t size, size_t result_size)
{
  BitReader in(data, size);
  Bytes out;
  out.reserve(result_size);
  for (bool last = false; !last;) {
    last = in.bits(1);
    int const type = in.bits(2);
    if (type == 0) {
      in.align();
      int const length = in.bits(16);
      if ((in.bits(16) ^ 0xffff) != length ||
          out.size() + static_cast<size_t>(length) > result_size) {
        damaged();
      }
      for (int i = 0; i < length; ++i) {
        out.push_back(static_cast<uint8_t>(in.bits(8)));
      }
    } else if (type == 1) {
      std::array<uint8_t, 288 + 30> lengths;
      lengths.fill(8);
      std::fill(lengths.begin() + 144, lengths.begin() + 256, uint8_t{9});
      std::fill(lengths.begin() + 256, lengths.begin() + 280, uint8_t{7});
      std::fill(lengths.begin() + 288, lengths.end(), uint8_t{5});
      inflate_block(in, out, result_size, Huffman(lengths.data(), 288),
                    Huffman(lengths.data() + 288, 30));
    } else if (type == 2) {
      constexpr size_t ORDER[] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};
      int const literal_count = in.bits(5) + 257;
      int const distance_count = in.bits(5) + 1;
      int const code_count = in.bits(4) + 4;
      if (literal_count > 286 || distance_count > 30) {
        damaged();
      }
      std::array<uint8_t, 320> lengths{};
      for (int i = 0; i < code_count; ++i) {
        lengths[ORDER[i]] = static_cast<uint8_t>(in.bits(3));
      }
      Huffman const codes(lengths.data(), 19);
      lengths.fill(0);
      for (int i = 0; i < literal_count + distance_count;) {
        int const symbol = codes.decode(in);
        int repeat = 1;
        int value = symbol;
        if (symbol == 16) {
          if (i == 0) {
            damaged();
          }
          value = lengths[static_cast<size_t>(i - 1)];
          repeat = 3 + in.bits(2);
        } else if (symbol > 16) {
          value = 0;
          repeat = symbol == 17 ? 3 + in.bits(3) : 11 + in.bits(7);
        }
        if (i + repeat > literal_count + distance_count) {
          damaged();
        }
        for (; repeat > 0; --repeat) {
          lengths[static_cast<size_t>(i++)] = static_cast<uint8_t>(value);
        }
      }
      inflate_block(in, out, result_size, Huffman(lengths.data(), literal_count),
                    Huffman(lengths.data() + literal_count, distance_count));
    } else {
      damaged();
    }
  }
  return out;
}

bool is_zip(Bytes const& data)
{
  return data.size() >= 4 && data[0] == 'P' && data[1] == 'K' && data[2] == 3 && data[3] == 4;
}

Bytes unzip_image(Bytes const& zip)
{
  constexpr size_t END_SIZE = 22;
  constexpr size_t END_MAGIC = 0x06054b50;
  constexpr size_t ENTRY_MAGIC = 0x02014b50;

  // The directory is at the end, before a comment
  if (zip.size() < END_SIZE) {
    damaged();
  }
  size_t end = zip.size() - END_SIZE;
  while (number(zip, end, 4) != END_MAGIC) {
    if (end == 0) {
      damaged();
    }
    --end;
  }
  size_t const count = number(zip, end + 10, 2);
  size_t entry = number(zip, end + 16, 4);
  for (size_t i = 0; i < count; ++i) {
    if (number(zip, entry, 4) != ENTRY_MAGIC) {
      damaged();
    }
    size_t const method = number(zip, entry + 10, 2);
    size_t const crc = number(zip, entry + 16, 4);
    size_t const packed_size = number(zip, entry + 20, 4);
    size_t const size = number(zip, entry + 24, 4);
    size_t const name_size = number(zip, entry + 28, 2);
    size_t const extra_size = number(zip, entry + 30, 2) + number(zip, entry + 32, 2);
    size_t const header = number(zip, entry + 42, 4);
    if (entry + 46 + name_size > zip.size()) {
      damaged();
    }
    std::string name(reinterpret_cast<char const*>(&zip[entry]) + 46, name_size);
    std::transform(name.begin(), name.end(), name.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    entry += 46 + name_size + extra_size;
    if (!name.ends_with(".d64") && !name.ends_with(".t64")) {
      continue;
    }
    size_t const start = header + 30 + number(zip, header + 26, 2) + number(zip, header + 28, 2);
    if (start > zip.size() || packed_size > zip.size() - start || size > MAX_IMAGE) {
      damaged();
    }
    uint8_t const* const packed = zip.data() + start;
    Bytes const data = method == 0   ? Bytes(packed, packed + packed_size)
                       : method == 8 ? inflate(packed, packed_size, size)
                                     : throw std::runtime_error("unknown compression in .zip archive");
    if (data.size() != size || crc32(data) != crc) {
      damaged();
    }
    return data;
  }
  throw std::runtime_error("no .d64 or .t64 image in the .zip archive");
}
