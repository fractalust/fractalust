// SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "t64.hpp"

#include <algorithm>
#include <stdexcept>

namespace {

constexpr size_t HEADER_SIZE = 64;
constexpr size_t ENTRY_SIZE = 32;

size_t word(uint8_t const* data)
{
  return static_cast<size_t>(data[0] | data[1] << 8);
}

} // namespace

bool T64::is_t64(Bytes const& data)
{
  constexpr std::string_view MAGIC = "C64";
  return data.size() >= HEADER_SIZE && std::equal(MAGIC.begin(), MAGIC.end(), data.begin());
}

T64::T64(Bytes const& data)
{
  if (!is_t64(data)) {
    throw std::runtime_error("not a .t64 image");
  }
  size_t const count = word(&data[34]);
  for (size_t i = 0; i < count && HEADER_SIZE + (i + 1) * ENTRY_SIZE <= data.size(); ++i) {
    uint8_t const* const entry = &data[HEADER_SIZE + i * ENTRY_SIZE];
    if (entry[0] != 1) { // free, or a snapshot
      continue;
    }
    size_t const start = word(entry + 2);
    size_t const end = word(entry + 4);
    size_t const offset = word(entry + 8) | word(entry + 10) << 16;
    // Many images have a wrong end address, there is never more than the file has
    size_t const size = end > start ? end - start : 0x10000 - start;
    if (offset >= data.size()) {
      throw std::runtime_error("bad file offset in .t64 image");
    }
    std::string name(entry + 16, entry + 32);
    name.erase(name.find_last_not_of(" \xa0") + 1);
    Bytes file{entry[2], entry[3]};
    file.insert(file.end(), data.begin() + static_cast<std::ptrdiff_t>(offset),
                data.begin() + static_cast<std::ptrdiff_t>(std::min(offset + size, data.size())));
    m_entries.push_back({std::move(name), std::move(file)});
  }
}

std::optional<Bytes> T64::read(std::string_view pattern) const
{
  for (Entry const& entry : m_entries) {
    if (cbm_match(pattern, entry.name)) {
      return entry.data;
    }
  }
  return std::nullopt;
}
