<!-- SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com> -->

# Koronis Rift for the R36S (ArkOS) and other PortMaster handhelds

Port of the 1985 C64 game. The original code runs on an emulated C64; the
3D view is drawn with OpenGL ES 3.0. Native aarch64, linked against an
ArkOS-era (Ubuntu 19.10) userland. SDL3 comes in `libs/` because ArkOS does
not ship it.

The game disk and C64 ROMs are not included. Copy:

- `KORONISR.D64` into `koronisrift/`
- `basic-901226-01.bin`, `kernal-901227-03.bin` and `chargen-901225-01.bin`
  into `koronisrift/roms/` (or `koronisrift/`)

## Install

Copy `KoronisRift.sh` and the `koronisrift/` folder to `/roms/ports/`, or put
the zip into `ports/PortMaster/autoinstall/` and start PortMaster once.

## Controls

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
| Back | new/old graphics |
| Start | menu |
| Select+Start | quit |

Saves and settings stay in `koronisrift/conf/`.
