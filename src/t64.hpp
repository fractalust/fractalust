// SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "d64.hpp"

/** Read-only access to the programs in a .t64 tape image */
class T64
{
public:
  struct Entry
  {
    std::string name; // PETSCII, without padding
    Bytes data;       // including load address
  };

  explicit T64(Bytes const& data);

  static bool is_t64(Bytes const& data);

  std::vector<Entry> const& entries() const { return m_entries; }

  std::optional<Bytes> read(std::string_view pattern) const;

private:
  std::vector<Entry> m_entries;
};
