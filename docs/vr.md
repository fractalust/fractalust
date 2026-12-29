# Head-mounted displays

`src/vr.cpp` has the OpenXR session, `src/vr_math.hpp` the geometry, and
`Renderer::draw_eye()` draws what an eye sees.

## Scene

`rift_scene_matrix()` turns the game's projection into a real scene: one unit of
side/depth is 192 pixels, each 0.9365 lines wide, while one of up/depth is 96
lines in Koronis Rift and 192 in Rescue on Fractalus!. Tilt and roll of the
camera are rotated around the view axes instead of using the C64's line-offset
shear, so vertical features stay perpendicular to the horizon while banking.
A picture with the angles of the cockpit window matches `rift_matrix()`, which
`tests/test_vr.cpp` checks.

- A cell is 32 m, 200 m in Rescue on Fractalus! or 7.5 m in The Eidolon, the eyes are
  then 2 m above the ground in the rover. This is only a choice
  for the depth impression and head movement, the game has no such unit.
- The cockpit is 0.8 m away, other screens are 2 m away and smaller. The Eidolon has
  only a panel, 0.66 m wide and tilted to the eyes.
- Crosshair, shots and debris come from the original picture and are at infinity.
  Both eyes see them on the target, also if the head is not in the center.
- "Around cockpit: Black" draws the inside of a black box over the scene, with a
  hole at the window of the cockpit. The rift is behind it, so leaning to the side
  shows more of it, like with a real window.
- Fog and visibility use the distance, not the depth along the camera. Otherwise
  they would change when the head turns.
- Saucers and hulks are in the game's memory for all directions, also behind.
- "Objects: Pictures" are upright pictures that face the seat.

## Head aiming

With "Aim: Head", the game uses the same OpenXR views for input and drawing.
`head_aim()` takes the direction halfway between the eyes in seat coordinates.
Only rotation matters because the crosshair is at infinity. Each horizontal
step of the crosshair is two pixels and each vertical step is one line.

At `$3F7B` the joystick has moved the cursor and the game is about to set the
sprite position. Writing the new coordinates here puts the crosshair and the
shot at the same place. At `$1BE2` the left stick or cursor keys steer the rover
so that looking at the edge of the window doesn't move it.

## OpenXR

The same switch is in the pause menu once the game is running: Headset...,
VR headset, with Off, On and Auto. On starts the session and Off ends it. Auto
keeps the session up and draws the ordinary window while the headset is not
worn, returning to the headset when it is put back on. The choice is for this
run and is not saved. On SteamVR, Auto follows the proximity sensor read by a
side process (`--openvr-wear`) so the OpenXR session stays the only client in
the game; the sensor is trusted after it has once read as covered. A headset
without one follows standby. Other runtimes use `XR_EXT_user_presence` when
available, and otherwise whether the session is showing the picture. If the
headset exits or goes to sleep, the game continues in the window.

The window's context is GLX, or EGL if the runtime has `XR_MNDX_egl_enable` as
Monado and WiVRn do. `--vr` prefers X11 because SteamVR has only GLX. Colors are
already sRGB and copied to an sRGB swapchain without conversion. The mirror copy
to the window uses a textured quad so it works when the window's default
framebuffer is multisampled.

`xrWaitFrame()` sets the pace instead of vsync. The game still runs at the speed
of the sound card.

## SteamVR on NixOS

SteamVR's `vrclient.so` needs `libuuid.so.1`, `libGL.so.1` and `libEGL.so.1`, and
loads `libvulkan.so.1` by name. A program from the Nix store has none of them in
its search path:

- Without libuuid no runtime is found.
- Without the Vulkan loader `xrCreateInstance()` fails with -2, and Steam's
  `logs/xrclient_fractalust.txt` has "failed to find vulkan library".

`preload_libraries()` loads them before OpenXR is used, then they are found by
name. The package has them in its RUNPATH (`postFixup` in `flake.nix`), the
development shell in `LD_LIBRARY_PATH`. `steam-run` is not needed.

If SteamVR is not running, `vrclient.so` starts its `vrserver` as a child of the
game. That program needs libSDL2, libpipewire and others from Steam's own runtime,
and fails with "libSDL2-2.0.so.0: cannot open shared object file". Start SteamVR
from Steam first, then it has them.

## Testing without a headset

`fractalust-headless` writes pictures of both eyes, see `vr:` in its help. The
session itself works with Monado's simulated headset:

    sleep 1000 | XRT_COMPOSITOR_NULL=1 SIMULATED_ENABLE=1 monado-service &
    XR_RUNTIME_JSON=.../share/openxr/1/openxr_monado.json build/fractalust --vr ...
