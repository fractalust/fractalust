#!/bin/bash
# SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com>
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Fractalust, PortMaster launcher for the R36S / ArkOS.

XDG_DATA_HOME=${XDG_DATA_HOME:-$HOME/.local/share}
if [ -d "/opt/system/Tools/PortMaster/" ]; then
  controlfolder="/opt/system/Tools/PortMaster"
elif [ -d "/opt/tools/PortMaster/" ]; then
  controlfolder="/opt/tools/PortMaster"
elif [ -d "$XDG_DATA_HOME/PortMaster/" ]; then
  controlfolder="$XDG_DATA_HOME/PortMaster"
else
  controlfolder="/roms/ports/PortMaster"
fi
source "$controlfolder/control.txt"
[ -f "${controlfolder}/mod_${CFW_NAME}.txt" ] && source "${controlfolder}/mod_${CFW_NAME}.txt"
get_controls

GAMEDIR="/$directory/ports/fractalust"
cd "$GAMEDIR" || exit 1
> "$GAMEDIR/log.txt" && exec > >(tee "$GAMEDIR/log.txt") 2>&1

# The C64 ROMs and the games are not part of the port. Put the ROMs in
# fractalust/roms/ (or fractalust/) and the .d64 or .t64 of a game in fractalust/.
# KORONISR.D64 is preferred, otherwise it is the first one found.
if [ -d "$GAMEDIR/roms" ]; then
  ROMDIR="$GAMEDIR/roms"
else
  ROMDIR="$GAMEDIR"
fi

DISK="$GAMEDIR/KORONISR.D64"
if [ ! -f "$DISK" ]; then
  for candidate in "$GAMEDIR"/*.d64 "$GAMEDIR"/*.D64 "$GAMEDIR"/*.t64 "$GAMEDIR"/*.T64; do
    if [ -f "$candidate" ]; then
      DISK="$candidate"
      break
    fi
  done
fi

mkdir -p "$GAMEDIR/conf"
export XDG_CONFIG_HOME="$GAMEDIR/conf"
export XDG_DATA_HOME="$GAMEDIR/conf"
export SDL_GAMECONTROLLERCONFIG="$sdl_controllerconfig"
export SDL_VIDEODRIVER="${SDL_VIDEODRIVER:-kmsdrm}"
export SDL_AUDIODRIVER="${SDL_AUDIODRIVER:-alsa}"
# SDL3 KMS/DRM on ArkOS/dArkOS: libEGL.so.1 is not the Mali driver. Point at
# the bifrost stack so the OpenGL context can load EGL/GLES.
if [ -z "${SDL_EGL_LIBRARY:-}" ] && [ -e /usr/lib/aarch64-linux-gnu/libMali.so ]; then
  export SDL_EGL_LIBRARY=/usr/lib/aarch64-linux-gnu/libMali.so
  export SDL_VIDEO_EGL_DRIVER="${SDL_VIDEO_EGL_DRIVER:-$SDL_EGL_LIBRARY}"
  export SDL_VIDEO_GL_DRIVER="${SDL_VIDEO_GL_DRIVER:-$SDL_EGL_LIBRARY}"
fi

# Select+Start quits. SDL3 is the one shipped in libs/ (ArkOS does not have it).
$GPTOKEYB "fractalust" &
pm_platform_helper "$GAMEDIR/fractalust"
export LD_LIBRARY_PATH="$GAMEDIR/libs${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
./fractalust --fullscreen --rom-dir "$ROMDIR" --save-dir "$GAMEDIR/conf" "$DISK"
pm_finish
