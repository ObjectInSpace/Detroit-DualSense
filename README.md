# Detroit DualSense fix (work in progress)

Native DualSense support for Detroit: Become Human on PC, without Steam Input.

Separate from the Detroit: Become Able accessibility mod.

## The problem

The game reads PlayStation pads with Sony's libScePad, but its bundled copy
(1.0.4.1, from 2016) knows only the DualShock 4. A DualSense falls to the
game's generic DirectInput pad, which assumes an Xbox layout and reads the right
stick and triggers from the wrong axes.

## What this mod does

It replaces the game's `libScePad.dll` with a small stand-in. At startup the
stand-in looks for the newest libScePad (1.9 or later) installed by Sony's
PlayStation PC runtime, which comes with Sony-published PC games. If it finds
one, it patches the game in memory so the DualSense and DualSense Edge count as
PlayStation pads, and passes the game's pad calls to Sony's library. If not, it
passes them to the game's original library and changes nothing.

No Sony files are included. No game file is modified on disk except
`libScePad.dll`, which is replaced; the original is kept as
`libScePad_orig.dll`.

## Requirements

- A Sony-published PC game installed, so that
  `%ProgramData%\Sony Interactive Entertainment Inc\PSPC_SDK` holds libScePad
  1.9 or later. Recent Sony games install this runtime, the PlayStation PC
  SDK Runtime, when Steam first launches them (Until Dawn's setup does), and
  the runtime later updates itself.
- Steam Input off for Detroit (Properties, Controller), or Steam will take the
  pad first.

## Install

1. In the game folder, rename `libScepad.dll` to `libScePad_orig.dll`.
2. Copy this mod's `libScePad.dll` into the game folder.

`DualSenseFix.log` in the game folder says what it found and did.

If the log says "no libScePad 1.9 or later found", the runtime is too old.
Playing a recent Sony PC game should bring it up to date: on the machine this
was tested on, the runtime updated itself to version 7.02 (libScePad 1.9) the day a
Sony game was first played. What exactly triggers an update is not known.
Running its `PsPcSdkUpdateChecker.exe` by hand did nothing visible, and a
Sony game running for two minutes did not start the runtime at all.

## Uninstall

Delete `libScePad.dll` and rename `libScePad_orig.dll` back, or verify the
game files in Steam.

## Status

- Demo: working (controls, live-tested 2026-12-15).
- Not tested: touchpad and motion actions. The game uses its original PS4
  touchpad and motion controls when it sees a PlayStation pad, and the demo
  has such actions. If they do not respond through Sony's library they could
  block progress.
- Not tested: the full game.

## Build

`.\build.ps1` writes `build\libScePad.dll`. It needs MinGW-w64 GCC
(for example WinLibs): on PATH, named by `DSFIX_GCC`, or passed as `-GccPath`.

## Licence

GPL version 3 or later, with an additional permission that allows the mod to
be combined with Detroit: Become Human and with Sony's libScePad, neither of
which is free software. See `LICENSE` for the notice and the permission, and
`COPYING` for the GPL text.

The mod includes no Sony or Quantic Dream code. It recognises the game's pad
check by a fingerprint (a hash), not by a copy of it. It loads Sony's library
from the player's own PlayStation PC runtime; do not ship that library with it.
