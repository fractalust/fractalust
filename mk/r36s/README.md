<!-- SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com> -->
<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Fractalust for the R36S (ArkOS) and other PortMaster handhelds

Runs the C64 games Koronis Rift, Rescue on Fractalus! and The Eidolon. The
original code runs on an emulated C64; the 3D view is drawn with OpenGL ES 3.0. Native aarch64, linked against an
ArkOS-era (Ubuntu 19.10) userland. SDL3 comes in `libs/` because ArkOS does
not ship it.

The games are not included. No C64 ROMs are needed; built-in replacements are
used by default. Copy the `.d64` or `.t64` image of one game into `fractalust/`.
With several, `KORONISR.D64` is preferred, otherwise the first one is used. A
`.zip` has to be unpacked.

## Install

Copy `Fractalust.sh` and the `fractalust/` folder to `/roms/ports/`, or put
the zip into `ports/PortMaster/autoinstall/` and start PortMaster once.

## Controls

For Koronis Rift. The other games have different ones, shown in the pause menu:

| Button | Action |
|---|---|
| Left stick | drive and turn |
| Right stick | aim |
| A / RT | shoot |
| D-pad | cockpit: select |
| X | cockpit: press |
| Y | hold: orbit photo |
| RB | headlight |
| LB | hide/show cockpit |
| Select | pause |
| Start | menu |
| Select+Start | quit |

Saves and settings stay in `fractalust/conf/`.
