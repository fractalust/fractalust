// SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "d64.hpp"

bool is_zip(Bytes const& data);

/** Content of the first .d64 or .t64 file in a .zip archive. Throws
    std::runtime_error if there is none or the archive is damaged. */
Bytes unzip_image(Bytes const& zip);

/** Decompress a raw deflate stream (RFC 1951) with a known result size */
Bytes inflate(uint8_t const* data, size_t size, size_t result_size);
