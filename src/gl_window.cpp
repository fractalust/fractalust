// SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "gl_window.hpp"

#include <stdexcept>
#include <string>

#include "gl_api.hpp"
#include "app_icon.h"

GlWindow::GlWindow(char const* title, int width, int height, SDL_WindowFlags flags,
                   bool antialias)
{
#ifdef FRACTALUST_GLES
  SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
  SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 0);
  SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES);
#else
  SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
  SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 3);
  SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
#endif
  SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 24);
  // Try with antialiasing first, not every driver has it
  for (int const samples : {4, 0}) {
    if (samples && !antialias) {
      continue;
    }
    SDL_GL_SetAttribute(SDL_GL_MULTISAMPLEBUFFERS, samples ? 1 : 0);
    SDL_GL_SetAttribute(SDL_GL_MULTISAMPLESAMPLES, samples);
    m_window = SDL_CreateWindow(title, width, height, flags | SDL_WINDOW_OPENGL);
    m_context = m_window ? SDL_GL_CreateContext(m_window) : nullptr;
    if (m_context) {
      app_icon_set(m_window);
      gl_api::load();
      return;
    }
    if (m_window) {
      SDL_DestroyWindow(m_window);
      m_window = nullptr;
    }
  }
#ifdef FRACTALUST_GLES
  throw std::runtime_error("cannot create an OpenGL ES 3.0 window: " + std::string(SDL_GetError()));
#else
  throw std::runtime_error("cannot create an OpenGL 3.3 window: " + std::string(SDL_GetError()));
#endif
}

GlWindow::~GlWindow()
{
  SDL_GL_DestroyContext(m_context);
  SDL_DestroyWindow(m_window);
}

void GlWindow::make_current() const
{
  SDL_GL_MakeCurrent(m_window, m_context);
}
