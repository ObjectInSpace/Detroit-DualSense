# Detroit DualSense fix

Native DualSense support for Detroit: Become Human on PC, without Steam Input.

Separate from the Detroit: Become Able accessibility mod.

## The problem

The game reads PlayStation pads with Sony's libScePad, but its bundled copy
(1.0.4.1, from 2016) knows only the DualShock 4. A DualSense falls to the
game's generic DirectInput pad, which assumes an Xbox layout and reads the right
stick and triggers from the wrong axes.

## What this mod does

It replaces the game's `libScePad.dll` with a small stand-in. At startup the
stand-in looks for the newest libScePad installed by Sony's
PlayStation PC runtime, which comes with Sony-published PC games. If it finds
one, it passes the game's pad calls to Sony's library, and hides the DualSense
and DualSense Edge from the game's DirectInput so the game reads them only
through Sony's library, as it does a DualShock 4. If not, it passes them to the
game's original library and changes nothing.

The hiding works through the game's request to Windows for DirectInput, not by
changing the game's code, so it does not depend on the exact game build. The
idea comes from iamwill221's
[dualsense-support-detroit-become-human](https://github.com/iamwill221/dualsense-support-detroit-become-human),
which reads the DualSense with its own driver code instead of Sony's library.

No Sony files are included. No game file is modified on disk except
`libScePad.dll`, which is replaced; the original is kept as
`libScePad_orig.dll`.

## Requirements

- A Sony-published PC game installed, so that
  `%ProgramData%\Sony Interactive Entertainment Inc\PSPC_SDK` holds Sony's
  libScePad. Recent Sony games install this runtime, the PlayStation PC
  SDK Runtime, when Steam first launches them (Until Dawn's setup does), and
  the runtime updates itself whenever such a game starts it.
- Steam Input off for Detroit (Properties, Controller), or Steam will take the
  pad first.

## Install

1. Close the game.
2. In the game folder, rename `libScepad.dll` to `libScePad_orig.dll`.
3. Copy this mod's `libScePad.dll` into the game folder.

A game update or "Verify integrity of game files" in Steam can put the
original `libScepad.dll` back; if the DualSense misbehaves again, repeat the
steps.

`DualSenseFix.log` in the game folder says what it found and did.

The mod uses the newest libScePad the runtime has installed. To bring the
runtime up to date, start a recent Sony PC game and leave it running for a few minutes. In one
test Until Dawn started the runtime about 50 seconds after launch, before any
sign-in; in another it had not after 75 seconds. When a game starts the
runtime, the runtime runs
`PsPcSdkUpdateChecker.exe`, which installs any newer version silently, in a
new version folder. Running the update checker by hand does not: run alone,
it did not install an update that was available.

The mod always uses the newest libScePad it finds, so a runtime update also
changes the library the game uses. Played with libScePad 1.9.0.0 (runtime
7.02.00.01) and 1.10.0.0 (runtime 7.50.00.10).

## Uninstall

Delete `libScePad.dll` and rename `libScePad_orig.dll` back, or verify the
game files in Steam.

## Status

- Demo: working (controls, live-tested 2026-12-16, DualSense
  over USB).
- Not tested: Bluetooth.
- Not tested: touchpad and motion actions. The game uses its original PS4
  touchpad and motion controls when it sees a PlayStation pad, and the demo
  has such actions. If they do not respond through Sony's library they could
  block progress.
- Not tested: the full game. The mod provides every libScePad function name in
  the demo's library and in Sony's current one (31 in all), so a game build
  using any of them can start. If the game still will not start with the mod,
  uninstall it and please report it.

## Build

`.\build.ps1` writes `build\libScePad.dll`. It needs MinGW-w64 GCC
(for example WinLibs): on PATH, named by `DSFIX_GCC`, or passed as `-GccPath`.

## Licence

GPL version 3 or later, with an additional permission that allows the mod to
be combined with Detroit: Become Human and with Sony's libScePad, neither of
which is free software. See `LICENSE` for the notice and the permission, and
`COPYING` for the GPL text.

The mod includes no Sony or Quantic Dream code. It loads Sony's library
from the player's own PlayStation PC runtime; do not ship that library with it.
