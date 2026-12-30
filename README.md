# Fractalust

Runs the games of Lucasfilm Games with fractal landscapes, in their versions for the
Commodore 64, with new graphics on Linux, Windows, in the web browser and on R36S handhelds:

| Game | | How it works |
|------|---|---|
| [Koronis Rift](#koronis-rift) | Loot the wrecks of an ancient war with a rover | [docs/engine.md](docs/engine.md) |
| [Rescue on Fractalus!](#rescue-on-fractalus) | Fly over mountains and pick up lost pilots | [docs/fractalus.md](docs/fractalus.md) |
| [The Eidolon](#the-eidolon) | Explore caves full of creatures and dragons | [docs/eidolon.md](docs/eidolon.md) |

All of them have smooth motion in the resolution of the window, savegames at any time,
gamepad controls and support for headsets. It is written in C++20 with SDL3 and OpenGL 3.3.

The original programs run on an emulated 6510, VIC-II, SID and CIA from
[floooh/chips](https://github.com/floooh/chips). Disk and tape access is native: the
loading and saving of the games is intercepted and served straight from the image, so
there is no 1541 emulation and no loading time.

## Running

Builds for Windows, the R36S and the browser are on <https://fractalust.github.io/>.

You need an image of the game, which is not included: a `.d64`, a `.t64` or a `.zip` with
one of them. The game is detected from it. The supported Koronis Rift is the Remember
release (`KORONISR.D64`, main program `KORONIS RIFT+`).

    nix run .#with-vice-roms -- --skip-intro ../KORONISR.D64
    nix run .#with-vice-roms -- --skip-intro ../Rescue-on-Fractalus_C64_EN.zip
    nix run .#with-vice-roms -- --skip-intro ../The-Eidolon_C64_EN.zip

The C64 ROMs are not included either, that package takes them from VICE. The
default package takes them from `--rom-dir` or `$FRACTALUST_ROM_DIR`, or asks for
their directory in a window and remembers it. The same goes for the game, which can
also be in `$FRACTALUST_DATA`. See `--help` for
all options.

These keys are the same in all games, the others are explained with each game:

| Key              | Function                             |
|------------------|--------------------------------------|
| Cursor keys      | Joystick                             |
| Ctrl             | Fire                                 |
| Space            | Pause, but not in The Eidolon        |
| Escape           | RUN/STOP, in Koronis Rift quits the game when paused |
| Y                | Photo from orbit or map while held   |
| Alt-G            | New or original graphics             |
| F4               | 3D cockpit, or the panel of The Eidolon |
| Tab              | Fast forward while held              |
| F9               | Swap joystick port                   |
| F12              | Menu                                 |
| F11, Alt-Enter   | Fullscreen                           |
| Ctrl-R           | With `--vr`: look straight ahead     |

Saved games are stored in `~/.local/state/fractalust/`, with a directory for each game
(`koronis-rift`, `fractalus`, `eidolon`) that has the game's own saves in `files/` and those
of the menu in `savestates/`. Settings are in `~/.config/fractalust/config`. `--show-paths`
prints the directories. The disk image is never written to.

## Koronis Rift

The goal is to destroy the saucer base of the Guardians in rift 20, the last
one. On the way there the rover needs better equipment, which is found in the
hulks, the abandoned war machines of the Ancients:

1. Land in a rift. The direction display points to the nearest hulk.
2. Drive there and fight off the saucers. While they attack, the robot can not be
   sent out and the ship can not be called.
3. Loot the hulk: the robot brings back a module, if there is one.
4. Put the module in one of the six slots of the rover, or call the Scoutcraft.
   There it can be analyzed, stored, or dismantled for a better score.
5. Leave the ship to the same rift, the next one or the one after that. The
   manual mentions no way back to earlier rifts.

Things to know:

- The rover drives forward, turns and stops. It has no reverse, unless it is turned on
  in the menu, see [Reverse gear](#reverse-gear).
- Hulks have fixed places, up to 8 in a rift. Saucers come in waves, at most two
  at once, until their base is destroyed.
- Lasers and shields have one of six colors. A shield is best against its own
  color, a laser against a very different one.
- Strong modules need a better generator and power reserve.
- Most radars only find hulks of the race that made them.
- The shield has a separate strength for each color. If one is used up, the next
  hit of that color destroys the rover.
- "End Trip" ends the game at any time and counts the score, but only destroying
  the base wins the whole planet.

Not every rift has to be looted, so it is a choice between more equipment and an
earlier attack on the base. **Spoiler:** the base is a hulk too. According to
[Wikipedia](https://en.wikipedia.org/wiki/Koronis_Rift) it is destroyed by
sending the robot into it with a bomb module switched on.

The numbers of hulks and saucers are from [docs/engine.md](docs/engine.md), the
rest is from the manual, except where noted, and not checked against the code of
the game.

With a gamepad the rover does not follow the crosshair, both can be used at the
same time:

| Gamepad                  | In a rift                                       |
|--------------------------|-------------------------------------------------|
| Left stick               | Drive and turn, faster the further it is moved  |
| Right stick              | Move the crosshair                              |
| A or right trigger       | Shoot                                           |
| D-pad                    | Select a button, up and down change the row     |
| X                        | Press the selected button                       |
| Y                        | Photo from orbit while held                     |
| Right shoulder (RB)      | Headlight on or off                             |
| Left shoulder (LB)       | Hide or show the cockpit                        |
| Start                    | Menu, A selects and B goes back                 |
| Back                     | Pause                                           |
| Press right stick        | With `--vr`: look straight ahead                |

A, X and Y are the lower, left and upper one of the four buttons, whatever is printed on
them. Everywhere else sticks and D-pad are the joystick, A and X are fire. The
buttons of the upper row are not available while saucers attack.

Without the cockpit the rift fills the whole window, with any setting of "Picture", or is
all around with `--vr`. Crosshair and shots stay. This and the headlight are only for the
new graphics.

With the keyboard the rover turns if the crosshair is at the left or right
border, starts to drive if it is at the top and stops if it is at the bottom. To
use the buttons below the view while driving, move the crosshair to the
bottom and press fire while still holding down.

## Rescue on Fractalus!

You fly a Valkyrie fighter over the mountains of Fractalus, to find pilots who were
shot down, and bring them back to the mother ship:

1. On the title screen choose the level and launch with fire. The flight starts after
   half a minute, Tab makes that shorter.
2. Turn until the dot is at the top of the scanner (LR). Fly slow and low until the
   range (R) is 0 or 1, and land with L.
3. Turn the systems off with S. The pilot does not come near the running ship.
4. Open the airlock with A when there is a knock. Not for a green helmet: that is a
   Jaggi, turn the systems on.
5. Systems on, thrust, and on to the next one. With enough pilots start the boosters
   with B.

Mountain tops have guns from level 2 on, saucers come from level 4 on, and from level 16
on there is also night.

| Key    | Function         | Gamepad                  | Function                  |
|--------|------------------|--------------------------|---------------------------|
| Cursor | Fly (port 2)     | Left stick               | Fly, also only a bit      |
| Ctrl   | Launch, shoot    | A or right trigger       | Launch, shoot             |
| . and ,| More, less thrust| Right stick up and down  | More, less thrust         |
| L      | Land             | D-pad down               | Land                      |
| S      | Systems on, off  | D-pad left               | Systems on, off           |
| A      | Airlock          | D-pad right              | Airlock                   |
| B      | Boosters         | D-pad up                 | Boosters                  |
| F3, F5 | Level on the title | D-pad up, down on the title | Level                |
| F7     | Demo             |                          |                           |

Everything else works like in Koronis Rift: the settings of the graphics, planets and
time of day, the photo from orbit, the menu with its own savegames, `--vr`, and the 3D
cockpit, which is that of the Valkyrie here. Reverse gear and aiming with the head are
only in Koronis Rift. [docs/fractalus.md](docs/fractalus.md) explains how the game works and
what is different.

## The Eidolon

You drive a strange machine through caves, which are the same kind of fractal landscape,
but as the ceiling. Each of the eight levels ends with a dragon:

1. On the title screen press fire, then F1 (only A with a gamepad).
2. Capture gold fireballs for energy. Red ones are deadly, evade or shoot them.
3. The guardians have jewels. Shoot a guardian until it is defeated, then capture its jewel.
4. In front of the barrier the rock glows in the color of the jewel that opens it.
5. Defeat the dragon behind it, before the time runs out, and drive on.

| Key    | Function          | Gamepad                | Function                |
|--------|-------------------|------------------------|-------------------------|
| Cursor | Drive and turn    | Left stick, right stick| Drive and turn, turn    |
| Ctrl   | Shoot             | A or right trigger     | Start, shoot            |
| 1 to 4 | Red, gold, green, blue fireballs | D-pad left, up, right, down | The same in this order |
| Space  | Capture what is straight ahead | X         | Capture                 |
| P      | Pause             | Back                   | Pause                   |
| Y      | Hold: map         | Y                      | Hold: map               |

There is no cockpit. The instruments are on a panel that floats at the bottom of the
view, F4 or LB hides it. With `--vr` it is in front of you, below the line of sight, and
the caves are all around. Fireballs light the rock, and flashes of the whole view are
steady instead of flickering. "Shading: Smooth" in the graphics menu hides the edges of the
triangles, but keeps the light on the rock, unlike "Smooth colors". [docs/eidolon.md](docs/eidolon.md) explains how the game works.

## Graphics

This and the following sections describe Koronis Rift. Most of it is the same in
Rescue on Fractalus!. The Eidolon has fewer settings, as there is no sky and no ground
outside. The menu only shows what the game has.

The rifts are drawn with OpenGL: the game's map, camera and colors, but in the
resolution of the window, with a longer view distance and smooth motion. Hulks,
saucers and the robot use the game's pictures of them with smooth outlines, at
full detail at any distance. The cockpit, crosshair, shots and debris are the
original picture, except that the crosshair is brighter and has an outline to be
easier to see. With "Objects: 3D" in the menu hulks, saucers and the robot are
solid models, made from the same pictures. Alt-G switches to the original graphics and back at any time,
`--original` starts with them. The game itself is the same either way.

As the view is longer than in the original, mountains and hulks can be seen that
the original does not show yet. "View distance" in the menu changes that, from
"Original" over "Near", "Medium" and "Far", the default, to "Very far". With
"Original" the landscape ends where it does in the game, has its two shades
instead of fog, and only the hulk next to the rover is visible.

Eleven more settings in the menu change the look:

- "Style: C64" draws the rift like the original, but still with smooth motion: the
  same large pixels, flat colors without light, and dotted ridge lines. Together
  with "View distance: Original" it is closest to the C64. On a headset the
  landscape has the flat colors, but not the large pixels.
- "Smooth colors: On" removes the light and with it the structure of the
  mountains. Colors only change gradually with the distance, also in the C64 style.
  At the end of any view distance landscape and hulks fade into the sky instead of
  appearing suddenly, also with "Original". Saucers always stay visible.
- "Grid lines: Off" removes the outlines of the cells.
- "Ground light: On" adds a subtle light from the side, that shows slopes of the
  ground and the larger shape of the mountains. It works with all other settings.
- "Haze: On" makes the nearest ground darker and gives everything further away more
  of the sky's color, blue first. This makes near and far easier to tell apart.
- "Headlight: On" lets the rover light the ground in front of it, which shows its
  slopes. Hulks and saucers are not lit by
  [day](#planets-and-time-of-day).
- "Ground fog: On" adds banks of fog in low places. They drift with the wind of
  "Atmosphere", see below, and faster in its gusts. In the C64 style they are a
  pattern of dots.
- "Ground texture: On" gives the ground soft patches of slightly different color,
  and slopes and mountains layers of rock. The C64 style stays as it is.
- "Small rocks: On" scatters little rocks on the ground, visible only up close,
  fewer on slopes and none on mountains. They
  make it easier to see how fast the rover moves. They are only for show. In the
  C64 style they are dots in the color of the grid lines.
- "Shadows: On" lets saucers and hulks cast a shadow on the ground, away from the sun or
  moon of the [time of day](#planets-and-time-of-day). The shadow shows where a saucer
  is above the ground. In the C64 style it is a pattern of black dots.
- "Jagged lines: More" or "Most" adds bumps to the landscape, large ones to the
  mountains and small ones to the ground. They are only for show, the rover drives
  as before.

## Planets and time of day

Two settings in the menu under "Display" change the colors and the light of all rifts.
They can be combined in any way, are only for show, and work with all other settings:

- "Planet": "Original" has the colors that the game gives each rift. "Red Mars",
  "Desert", "Ice", "Lava" and "Toxic" have their own ones for ground and sky. On the lava
  planet cracks in the ground glow, except with "Style: C64".
- "Time of day": "Day", "Dusk", "Night" or "Dawn". The sun is low at dusk and on the
  other side at dawn. At night there are stars and only a bit of moonlight.

Turn on "Headlight" under "Graphics" to see where you drive at night. It is stronger
then, reaches further, and except by day also lights hulks, saucers and the robot. Saucers
stay visible without it.

With "Style: C64" the sky has only one color. The photo from orbit shows the planet, but
always by day. The cockpit and the original graphics stay as they are.

## Photo from orbit

Hold Y, on the keyboard or the upper one of the four buttons on the gamepad, to look
at a satellite photo of the whole rift. North, the direction +y of the map, is at the top.
The game goes on meanwhile. An arrow shows where the rover is and where it points to.
"Minimap" in the menu under "Display" chooses what else is on it:

- "Terrain", the default: only the landscape.
- "Terrain and objects": also the hulks in yellow brackets, saucers in red circles and the
  robot in a blue diamond. This makes it a lot easier to find the hulks, for which the
  game has radars.
- "Off": there is no photo.

It also works with the original graphics. The gullies in the mountains, the dust and the
clouds are only for show, but the mountains are where the game has them.

## Reverse gear

"Reverse gear: On" in the menu under "Controls" lets the rover drive backwards, as fast
as forwards. It is off at first and not from the original.

- Gamepad: pull the left stick back.
- Keyboard: hold Down. The crosshair moves to the bottom, which stops the rover, and
  then it drives backwards until the key is released. With "Aim: Head" on a
  headset it does so immediately.

Mountains and hulks behind the rover stop it like those ahead.

## Window

F11, Alt-Enter or "Fullscreen" in the menu switch to fullscreen and back. The game
starts the way it was last time. The mouse cursor disappears after three seconds
without using the mouse. "Picture" chooses how the picture of the C64, which
is about 4:3, fits into the window:

- "Integer": each pixel of the C64 is the same number of whole pixels, with black
  borders. The picture gets a bit wider or narrower than it should be, and is
  only as large as whole pixels allow.
- "Original 4:3", the default: as large as possible. The border of the C64 is cut
  off, so in a wide window the picture touches the top and the bottom, with black
  only left and right.
- "Full window": the same size, but the rift continues left and right. The game does
  not change, crosshair and shots stay in the window of the cockpit. Everything
  outside of the rifts, and the original graphics, are still black there.
- "3D cockpit": full-window view from inside a 3D Scavenger Mk IV Surface Rover
  cockpit with armored windshield pillars, side windows, side consoles, animated
  control stick and throttle. The six overhead monitors, option lights, message
  display and six modular equipment bays remain live and interactive. Also works
  in VR, where the cabin encloses the pilot all around. F4 toggles this mode.
  Light from outside reaches the cabin through its windows: sun or moon cast patches
  that move as the rover turns, and planet, time of day, headlight and explosions
  change its color and brightness.

## Sound

The game has no music while exploring a rift, only sound effects. Two settings in
the menu add something, both are off at first and not from the original:

- "Music: On" plays slow and dark music, about five minutes until it repeats, with
  bells that are different each time. While saucers attack only a drone and a
  heartbeat are left of it.
- "Atmosphere: On" adds the wind as heard from inside the rover, and sometimes
  distant thunder or the groaning metal of an old machine. Each rift has its own
  direction of the wind: it is strongest from ahead, whistles from the side and is
  quiet from behind. Mountains on that side keep it away, and it howls where they
  are all around.

They are only heard in a rift, and also while the menu is open there.

## Virtual reality

`--vr` shows the game on a headset with OpenXR. Start SteamVR, Monado or WiVRn
first. SteamVR has to be started from Steam, on NixOS it does not work if the game
starts it:

    nix run .#with-vice-roms -- --vr --skip-intro ../KORONISR.D64

The landscape is all around, the cockpit is a flat picture in front of you with
the 3D view cut out. Straight ahead everything is where the game's own picture has
it, so aiming is the same. Everything outside of the rifts, and the original
graphics, are a flat screen. Ctrl-R or pressing the right stick makes the current
place and direction of the head the new center.

The same switch is in the pause menu (F12 or Start) under "Headset...":
"VR headset" cycles between Off, On and Auto. Auto keeps the OpenXR session
running and shows the ordinary window while the headset is not worn, returning
to the headset when it is put back on. The choice is for this run only.

When a headset is active, "Headset..." has two more settings in Koronis Rift
(only "Around cockpit" in Rescue on Fractalus!):

- Change "Aim" from "Joystick" to "Head" to aim where you look. The crosshair
  follows the direction of the headset up to the edges of the cockpit window.
  The left stick still drives and the fire buttons work as usual. On the keyboard,
  hold Up to drive, use Left and Right to turn and press Ctrl to fire. To use
  the cockpit buttons, look down to the bottom of the window and press Down
  and Ctrl together.
- Change "Around cockpit" from "Rift" to "Black" to see the rift only through
  the window of the cockpit.

Headset controllers are not supported. The window needs the focus and shows
the picture of the left eye. See
[docs/vr.md](docs/vr.md) for details and problems with SteamVR on NixOS.

## Menu

Start on the gamepad or F12 stops the game and opens a menu. Below it is a short
explanation of the gamepad, with the buttons named as on the one used last. It is
left out if the window is too small.

- Save... makes a new savegame or overwrites one, Load... continues from there.
  These are states of the whole machine, they work at any time, also in the
  middle of a fight. They can become unusable with a new version of this
  program, the game's own saves in the Scoutcraft do not.
- Controls... has Reverse gear, Display... has Fullscreen, Picture, Minimap, Planet and Time of day, Graphics... the settings for the look of the
  rifts, Sound... has Music and Atmosphere, all explained above. With `--vr` there is
  also Headset... They are remembered.
- Symbols... explains the symbols on the modules and the displays of the rover.
  In a wide window that is also left and right of the menu, except for the pages
  Display and Graphics.
- Quit... leaves the program, after a question. Savegames are not made on their own.

## Building

    nix develop
    fractalust-build && ctest --test-dir "$FRACTALUST_BUILD_DIR"

`fractalust-build` builds, `fractalust-run` builds and starts it and `fractalust-run-gdb` does so in
the debugger; the files go to `/tmp/fractalust-build` or `$FRACTALUST_BUILD_DIR`.

OpenXR is used if CMake finds its loader, `-DFRACTALUST_OPENXR=OFF` turns it off.

The other systems are built with Nix:

    nix build .#fractalust-win64-zip            # Windows
    nix build .#fractalust-r36s-portmaster-zip  # R36S, for PortMaster
    nix run .#fractalust-wasm                   # serve the web page locally
    nix run .#site-serve                        # the whole website, from this tree
    nix flake check                             # build all of the above and run the tests

GitHub Actions builds each of them on every push to `master`, and replaces its files on the
release `continuous` if that was successful. The website has its sources in `website/`, the
repository `fractalust.github.io` only deploys it. The version is in `VERSION`, Nix adds
the number of commits and the revision to a `-dev` version.

## Development

`fractalust-headless` runs the game from a script, faster than real time and
always with the same result. It takes the images of all three games.
This reaches the surface of the first rift of Koronis Rift:

    build/fractalust-headless ROM_DIR ../KORONISR.D64 SAVE_DIR skip-intro \
      run:25 joy:10 run:.3 joy:0 run:40 joy:10 run:.4 joy:0 run:80 \
      joy:10 run:.3 joy:0 run:50 shot:rift.ppm ram:rift.bin

`music:on atmosphere:on wav:60:rift.wav` records a minute of sound with the
additional music and wind.

What is known about the games is in [docs/engine.md](docs/engine.md),
[docs/fractalus.md](docs/fractalus.md) and [docs/eidolon.md](docs/eidolon.md). The tools
work on what `fractalust-headless` writes, the game's code is not part of this
repository:

    # record 10 seconds and save the RAM at a fixed point of the main loop
    ... joy:1 trace:10:rift.trace until:08ad ram:rift.bin

    # disassemble what was executed, with names from docs/symbols.txt
    tools/disasm.py rift.bin -t rift.trace -s docs/symbols.txt > rift.asm

    # compare the game's terrain with our model of it, or print the map
    tools/terrain.py rift.bin
    tools/terrain.py --map rift.bin

`gl:FILE.ppm` instead of `shot:` gives a screenshot of the new graphics, with
solid models after `objects:3d`. `style:c64`, `colors-smooth:on`, `grid:off`,
`light:on`, `haze:on`, `headlight:on` and `shadows:on` are the other settings.
`shading:smooth` is for the caves of The Eidolon. `planet:mars time:dusk` chooses planet and time of day.
`reverse:on` allows to drive backwards.
`cockpit:off` hides the cockpit.
`minimap:objects` shows the photo from orbit.
`size:1920x1080 picture:full` is the full window in that size, `picture:cockpit`
shows the 3D cockpit. `vr:0,0,64:FILE.ppm` shows both eyes of a headset.
`menu:KEYS` uses the menu: `menu:daa` makes a new savegame in `SAVE_DIR`, and
`menu:ddaa` loads the newest one, which is faster than playing to that point.
`padtype:ps5 menu::FILE.ppm` shows the menu with the buttons of that gamepad.

The files on the disk of Koronis Rift:

- The data files `RA.` to `RT.` are the 20 rifts. `SP.`, `SC.` and `ST.` are
  loaded with the title screen and again for the Scoutcraft.
- Files are compressed. The loader at `$02A7` reads them bytewise with the
  KERNAL's `ACPTR` (`$EE13`) and unpacks them on the fly.
- `SI.`, the colors of the Scoutcraft, and the saved games `SG.` are not
  compressed, `$0179` loads them with the KERNAL's `LOAD` (`$FFD5`).
- During the game the KERNAL is banked out, it is only used for disk access.

## License

GPL-3.0-or-later, see [LICENSES](LICENSES). The original game is not part of this
repository and stays under its own license.
`third_party/chips` is by Andre Weissflog, under the zlib license.
