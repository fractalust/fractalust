// SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "drive.hpp"

#include <algorithm>
#include <fstream>
#include <system_error>
#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#endif

#include "zip.hpp"

namespace fs = std::filesystem;

namespace {

// PETSCII names are stored on the host as "NAME.prg" with %XX escapes

constexpr std::string_view HEX = "0123456789ABCDEF";

std::string escape(std::string_view name)
{
  std::string result;
  for (char const c : name) {
    if ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')) {
      result += c;
    } else {
      auto const byte = static_cast<uint8_t>(c);
      result += '%';
      result += HEX[byte >> 4];
      result += HEX[byte & 15];
    }
  }
  return result;
}

std::string unescape(std::string_view text)
{
  std::string result;
  for (size_t i = 0; i < text.size(); ++i) {
    if (text[i] == '%' && i + 2 < text.size()) {
      auto const hi = HEX.find(text[i + 1]);
      auto const lo = HEX.find(text[i + 2]);
      if (hi != HEX.npos && lo != HEX.npos) {
        result += static_cast<char>(hi * 16 + lo);
        i += 2;
        continue;
      }
    }
    result += text[i];
  }
  return result;
}

std::vector<fs::path> find_saves(fs::path const& dir, std::string_view pattern)
{
  std::vector<fs::path> result;
  std::error_code ec;
  for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
    if (it->path().extension() == ".prg" &&
        cbm_match(pattern, unescape(it->path().stem().string()))) {
      result.push_back(it->path());
    }
  }
  std::sort(result.begin(), result.end());
  return result;
}

} // namespace

Medium load_medium(fs::path const& path)
{
  Bytes data = read_file(path);
  if (is_zip(data)) {
    data = unzip_image(data);
  }
  if (T64::is_t64(data)) {
    return T64(data);
  }
  return D64(std::move(data));
}

Drive::Drive(Medium medium, fs::path save_dir)
  : m_medium(std::move(medium)), m_save_dir(std::move(save_dir))
{}

Game Drive::game() const
{
  for (Game const game : {Game::FRACTALUS, Game::EIDOLON}) {
    if (std::visit([&](auto const& medium) { return medium.read(info(game).program); }, m_medium)) {
      return game;
    }
  }
  return Game::KORONIS_RIFT;
}

fs::path Drive::save_path(std::string_view name) const
{
  return m_save_dir / (escape(name) + ".prg");
}

std::optional<Bytes> Drive::load(std::string_view pattern) const
{
  if (!m_save_dir.empty()) {
    auto const saves = find_saves(m_save_dir, pattern);
    if (!saves.empty()) {
      return read_file(saves.front());
    }
  }
  return std::visit([&](auto const& medium) { return medium.read(pattern); }, m_medium);
}

bool Drive::open(std::string_view name)
{
  close();
  auto file = load(name);
  if (!file) {
    return false;
  }
  m_file = std::move(*file);
  return true;
}

void Drive::close()
{
  m_file.clear();
  m_pos = 0;
}

Drive::Read Drive::read()
{
  if (m_pos >= m_file.size()) {
    return {0, true, true};
  }
  uint8_t const value = m_file[m_pos++];
  return {value, m_pos == m_file.size(), false};
}

void Drive::command(std::string_view cmd)
{
  auto const colon = cmd.find(':');
  if (!cmd.starts_with('S') || colon == cmd.npos || m_save_dir.empty()) {
    return;
  }
  for (fs::path const& path : find_saves(m_save_dir, cmd.substr(colon + 1))) {
    std::error_code ec;
    fs::remove(path, ec);
  }
#ifdef __EMSCRIPTEN__
  EM_ASM({ FS.syncfs(false, function(err) { if (err) console.warn("fractalust: saving failed", err); }); });
#endif
}

bool Drive::save(std::string_view name, Bytes const& data)
{
  if (m_save_dir.empty() || name.empty()) {
    return false;
  }
  std::error_code ec;
  fs::create_directories(m_save_dir, ec);
  std::ofstream out(save_path(name), std::ios::binary);
  out.write(reinterpret_cast<char const*>(data.data()), static_cast<std::streamsize>(data.size()));
  out.close();
#ifdef __EMSCRIPTEN__
  if (!out.fail()) {
    EM_ASM({ FS.syncfs(false, function(err) { if (err) console.warn("fractalust: saving failed", err); }); });
  }
#endif
  return !out.fail();
}
