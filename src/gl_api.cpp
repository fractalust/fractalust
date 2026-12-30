// SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#define FRACTALUST_GL_API_IMPL
#include "gl_api.hpp"

#include <stdexcept>
#include <string_view>

#if !(defined(FRACTALUST_GLES) && defined(EMSCRIPTEN))
#include <SDL3/SDL.h>
#endif

namespace gl_api {

#if !(defined(FRACTALUST_GLES) && defined(EMSCRIPTEN))

#define X(type, name) type name = nullptr;
FRACTALUST_GL_EXT_FUNCTIONS(X)
#undef X
#define X(name) decltype(&::gl##name) name = nullptr;
FRACTALUST_GL_CORE_FUNCTIONS(X)
#undef X

void load()
{
#define X(type, name)                                                                     \
  if (!(name = reinterpret_cast<type>(SDL_GL_GetProcAddress("gl" #name)))) {             \
    throw std::runtime_error("missing OpenGL function: gl" #name);                        \
  }
  FRACTALUST_GL_EXT_FUNCTIONS(X)
#undef X
#define X(name)                                                                           \
  if (!(name = reinterpret_cast<decltype(name)>(SDL_GL_GetProcAddress("gl" #name)))) {   \
    throw std::runtime_error("missing OpenGL function: gl" #name);                        \
  }
  FRACTALUST_GL_CORE_FUNCTIONS(X)
#undef X
}

#endif

#ifdef FRACTALUST_GLES

void check_version()
{
  GLint major = 0;
  GLint minor = 0;
#ifdef EMSCRIPTEN
  glGetIntegerv(GL_MAJOR_VERSION, &major);
  glGetIntegerv(GL_MINOR_VERSION, &minor);
#else
  GetIntegerv(GL_MAJOR_VERSION, &major);
  GetIntegerv(GL_MINOR_VERSION, &minor);
#endif
  if (major < 3) {
    throw std::runtime_error("OpenGL ES 3.0 is needed, got " + std::to_string(major) + "." +
                             std::to_string(minor));
  }
}

std::string glsl_source(char const* source)
{
  constexpr std::string_view HEADER =
    "#version 300 es\n"
    "precision highp float;\n"
    "precision highp int;\n"
    "precision highp sampler2D;\n"
    "precision highp sampler2DArray;\n"
    "precision highp usampler2D;\n";
  std::string_view text(source);
  auto const newline = text.find('\n');
  if (newline != std::string_view::npos && text.substr(0, newline).starts_with("#version")) {
    text.remove_prefix(newline + 1);
  }
  std::string result(HEADER);
  result.append(text);
  return result;
}

#else

void check_version()
{
  GLint major = 0;
  GLint minor = 0;
  GetIntegerv(GL_MAJOR_VERSION, &major);
  GetIntegerv(GL_MINOR_VERSION, &minor);
  if (major * 10 + minor < 33) {
    throw std::runtime_error("OpenGL 3.3 is needed, got " + std::to_string(major) + "." +
                             std::to_string(minor));
  }
}

std::string glsl_source(char const* source)
{
  return source;
}

#endif

} // namespace gl_api
