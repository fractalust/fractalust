// SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <memory>
#include <string>

#include "vr_math.hpp"

/** Shows pictures on a head-mounted display with OpenXR. Needs the current
    OpenGL context for its whole life. */
class VrSession
{
public:
  enum class Step
  {
    IDLE,   // the session is not running: draw the ordinary window
    SKIP,   // waited, but nothing is to be drawn
    WINDOW, // waited; the headset is not worn: draw the ordinary window
    RENDER, // draw both eyes, then call end_frame()
  };

  /** Throws std::runtime_error if there is no headset or runtime */
  VrSession();
  ~VrSession();
  VrSession(VrSession const&) = delete;
  VrSession& operator=(VrSession const&) = delete;

  /** Runtime, headset and size of the pictures */
  std::string const& description() const;

  /** Wait until it is time for the next picture. If the result is RENDER,
      draw both eyes and call end_frame(). With window_when_off, returns WINDOW
      while the headset is not worn so the session stays up without sending
      pictures to it. */
  Step begin_frame(vr::Eyes& eyes, bool window_when_off = false);
  /** Someone is wearing the headset. The proximity sensor says so once it has
      been covered. Without one, this is SteamVR's standby, then a presence
      extension, then whether the runtime is showing the picture. */
  bool worn() const;
  /** The runtime has quit or wants the headset back */
  bool ended() const;
  void begin_eye(int eye); // binds a framebuffer
  void end_eye(int eye);
  void end_frame();

  int width(int eye) const;
  int height(int eye) const;

  /** Copy the middle of the left eye's picture to a window of the given size */
  void mirror(int width, int height);

  /** The current place and direction of the head becomes the seat */
  void recenter();

private:
  struct Impl;
  std::unique_ptr<Impl> m_impl;
};

/** Side process (--openvr-wear). Reports the proximity button to its parent. */
int openvr_wear_report();
