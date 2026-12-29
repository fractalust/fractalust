# How The Eidolon works

The third game with the fractal landscape of Lucasfilm Games. The landscape is the
ceiling here: a labyrinth of caves with a flat floor. Here is what is different from
Koronis Rift, which [engine.md](engine.md) explains. Names of routines are in
`symbols-eidolon.txt`. `src/eidolon.cpp` reads all of this, `src/cave.cpp` draws it.

| | Koronis Rift | The Eidolon |
|---|---|---|
| World | 20 rifts of 32x32 cells | 8 levels of 16x16 cells |
| Heights | Of the ground, below the horizon | Of the ceiling, down to the floor |
| Splitting an edge | Up to 1/8 of its length | The middle rises by half the length, or not |
| View | 4x1 pixels, 80x96 | 2x1 pixels, 160x128 |
| Colors | Two shades of the ground | One color of rock, black lines and floor |
| Objects | Hulks, saucers, robot | Fireballs, jewels, creatures, dragons |
| Controls | Port 1, crosshair | Port 1, drives and turns. Keys 1 to 4, Space, P |

## Disk

`THE EIDOLON` loads over the BASIC vector at `$0302` and so starts itself. A fast
loader (`$123D`, Y is the number of the file) and the loader of the game (`$4C9D`,
X and Y are the name, `$80/$81` the address) talk to the drive directly. Both are
served natively from the image. `L1` to `L8` and `D1` to `D8` are the levels, `DA`,
`DB` and `DC` the dragons, other names with two letters the creatures.

## Main loop

It is at `$4A03`, with a variant at `$4AC3`.

1. `$5E7B` draws the objects, `$61BC` the beam, `$5C39` the explosion.
2. `$9F60` sets the color of the view.
3. The picture is done at `$4AB9` or `$4B4C`, and visible after the interrupt at `$63CA`.

The interrupt also sets the color of the rock at `$6320`. For a flash, it switches
between grey and the color in `$885A` every frame, and for the glow in front of a barrier
to the one in `$87B0`. That is a strobe light with 25 flashes a second, so the new
graphics show the average of both.

## Caves

The map is at `$CD8D`, `y * 16 + x`:

| Value | Meaning |
|---|---|
| `$00` | Rock |
| `$80` | Open |
| `$40` | Barrier or gate |
| `$F0` + n | Fireball of color n |
| `$E0` + n | Jewel of color n, the home of its guardian |

The colors n are 0 red, 1 gold, 2 green and 3 blue. `$CECC` has noise for each cell.
Its value depends on the sound chip, so it is not the same in each game.

- An open cell has the flags `($80 | noise >> 1) & $BF`, and its ceiling is
  `(flags << 1) | $A0` above the floor. 128 is the length of a cell, the eyes are at 64.
- Rock has the height 0 and the flags `noise >> 1 & $0F`.
- In the middle of an edge the flags of both ends are added. If bit 7 is then set, it is
  half the length of the edge higher than the average. That makes arches: between rock
  and an open cell the ceiling rises steeply, between two rocks it stays on the floor.

## Objects

There are 12 slots: 0 to 7 are fireballs and shots, 8 to 10 creatures, and 11 is the
dragon. Slot n is in use if `$8728 + n` is positive.

- Fireballs have a position in the caves.
- Creatures have only one on the screen (`$8698`, `$86A4`), and always the same size. The
  new graphics put them in front of the rock.
- `$D78E` draws a part of a creature. `src/eidolon.cpp` sees each call and collects the
  parts in a picture of its own, without the rock behind it.

## State

| Address | Meaning |
|---|---|
| `$8827`, `$8829` | Position, 256 for a cell |
| `$882F` | Heading, 0 is +y, clockwise |
| `$8834` | Level, 1 to 8 |
| `$8839` | Negative while playing |
| `$883A` | Negative while paused |
| `$883C` | Negative until the dragon is defeated |
| `$885B` | Color of the rock |
| `$CEC5` | Negative, except in level 8 with its black rock |

For tests: changing `$882F` from outside leaves the walls of the old direction, so turn
with the joystick.
