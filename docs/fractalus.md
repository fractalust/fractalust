# How Rescue on Fractalus! works

Lucasfilm Games made this game and Koronis Rift with the same fractal landscape: the same path of
45 vertices, the same splitting of edges, and a grid of heights instead of stored
mountains. The rest differs. Here is what is different from Koronis Rift, which
[engine.md](engine.md) explains. Names of routines are in `symbols-fractalus.txt`.
`src/fractalus.cpp` reads all of this.

| | Koronis Rift | Rescue on Fractalus! |
|---|---|---|
| Movement | Rover on the ground, turns | Fighter, flies at any height, rolls and dives |
| World | 20 rifts of 32x32 cells from disk | One world of 16x16 cells that repeats |
| Heights | Ground 0 to 63 or mountain 224 to 255 | Any, 0 to 255 |
| View | 4x1 pixels, 80x96 | 2x2 pixels, 160x44 |
| Lines for one up/depth | 96 | 192 |
| Splitting an edge | Up to 1/8 of its length | Up to 1/4, so it is more rugged |
| Colors | Two shades of the ground | One color, black ridge lines |
| Objects | Hulks, saucers, robot | Guns, wrecks, saucers, pilots |
| Frames per second | 4 | 3.3 |
| Storage | Disk, loads during the game | One program from tape |
| Joystick | Port 1, moves the crosshair | Port 2, flies. Many keys. |

## Main loop

It is at `$1BCE`. There are two screens, `$12` tells which one is drawn.

1. `$2A87` takes the camera, `$8900` transforms the vertices.
2. `$2171` finds the edges and draws the objects into the bitmap.
3. `$303E` fills sky and ground, `$26EC` draws the beam of a gun.
4. The screen is done at `$1C1B` or `$1CEB`, and visible after `$37D6`.

The flight model at `$3DB2` belongs to the interrupt, so it does not depend on the
frame rate. `$48` is 2 while flying, `$C7` is 0 over the planet. When landed with
systems off (`$3C` is 1) or paused (`$41` is 1), the main loop stops drawing new
frames until the player resumes.

## World

| Address         | Content                                                  |
|-----------------|----------------------------------------------------------|
| `$0200`-`$02FF` | Heights, `y * 16 + x`                                    |
| `$0400`-`$04FF` | What is in the cell                                      |
| `$998`, `$99A`  | X and Y of the ship, 16 bits, 4096 units are a cell      |
| `$87`, `$89`    | The same for the camera of the current frame             |
| `$8B`           | Height of the camera, 8.8 bits                           |
| `$996`          | Heading, 14 bits                                         |
| `$A0`, `$A2`    | Sine and cosine of it, 2048 is 1                         |
| `$A4`, `$A6`    | Slope of the horizon in a roll, high byte first; its center |
| `$25`, `$28`    | Roll, up to 5, and pitch, up to 12, both 8.8 bits        |
| `$22`, `$2B`    | Thrust and speed                                         |
| `$31`           | Altitude                                                 |
| `$68`           | Level                                                    |

The content of a cell is `$64` for a gun, on a mountain with a height of at least
`$80`, `$C8` for wrecks that the scanner shows, 1 for others and `$FA` and up for
explosions. These things are pictures of 32x12 pixels with one bit each: the gun at
`$8C81`, the wreck at `$8D79`, explosions at the addresses in `$8D71` and `$8D75`.

After 16 cells the world starts again. The port adds a multiple of 16 to the
position, so that the camera never jumps, and wraps the texture of the landscape.

## Drawing

Color memory is the same for all of the view: the screen byte has the sky in its
upper half and the ridge lines in the lower one, `$D021` is the ground. The normal
ones for the altitude are in `$D7` and `$D8`. Hits and explosions change
them for a moment, `$3F` is not 0 then.

Everything that moves on its own are sprites, except for the pilot who runs to the
ship: `$E892` draws that one into the bitmap, 12x18 blocks. `$3D` and `$3E` are its
position and `$50` its size. `$3B` is 3 while running and 4 at the airlock. An alien
that jumps at the window is a large sprite, `$C777`.

## In the port

- The landscape, guns, wrecks and explosions are redrawn with OpenGL. Struts,
  crosshair, saucers, shots and the pilots come from the picture of the C64.
- The flight model updates the ship at 25 Hz inside the interrupt. During active
  flight the port follows that live state instead of waiting for the 3.3 Hz picture
  snapshots, while keeping the snapshot camera to align the C64 sprite overlay.
- Close to the ground the smooth landscape can be above the camera, as the game only
  tests a few points. The port then keeps the camera a bit above it.
- The Valkyrie cockpit is `src/cockpit_valkyrie.cpp`. Its instruments are cut out
  of the picture of the C64, so they always show what the game does.
- On a headset a cell is 200 m instead of 32 m. That is only a choice.

`tests/test_fractalus.cpp` checks the reading of this memory.
