# SIM Race PRO 2 configurator

The program that sets up the v2 wheel and pedals: force and sensitivity, pedal curves, what every
button and knob does, the display, one profile per game, all shown on a live 3D model of the rig.
The interface is in Italian.

It runs without any hardware: with no wheel connected it uses a simulated board that speaks the same
USB protocol, so every page works.

## Parts

| Folder | What it is |
|---|---|
| `src/` | the interface (TypeScript, Preact, three.js), built into one `dist/index.html` |
| `src/device/` | everything that knows about the board: protocol, client, simulated board |
| `src/scene/` | the 3D model, moved by the live data |
| `host/` | `SimRacePro2.exe` for Windows (C++20): serves the interface, owns the USB device, reads the games |
| `tools/` | the converters for the CAD model and the firmware's parameter list |

The board is the truth for hardware settings (motor, sensor limits, torque limit). The PC is the truth
for profiles, which it sends to the board when it connects or when a game starts, and for the looks.
Files are in `%APPDATA%\SimRacePro2`.

## Build

```
npm install
npm run build                 # dist/index.html, works by itself in a browser
host\build.cmd                # Windows, Visual Studio 2022
host/build.sh                 # Linux, mingw-w64
```

Both host scripts write `host/build/SimRacePro2.exe`, a single file with the interface inside.
`npm run dev` talks to a host started with `SimRacePro2.exe --no-browser`, if there is one.

## Tests

`npm test` covers the protocol, the simulated board, profiles, undo and the printable pedal faces.
`node host/test.mjs` runs the built program and checks access, settings and game packets
(`node host/test.mjs wine` on Linux).

## Change the 3D model

`tools/model-v2.json` says which solids of the CAD are the wheel, each button, each pedal arm and so on.
For a new CAD, write a new manifest and convert; no code changes:

```
pip install cadquery-ocp==7.9.3.1.1
python tools/build-model.py tools/model-v2.json <folder with the STEP files>
```

The present model is the v2 made from the original STEP files: 11 buttons, 4 knobs, 14 rev lights, the 5"
screen, a load cell on the brake. It is not final. `tools/model-v1.json` still converts the v1 CAD.

The 5" display is drawn from copies of `firmware-v2/display` (`layout.json` and the first eight pictures) kept in
`src/assets/display`; the values follow `describe()` of `firmware-v2/core/dash.cpp`. When the firmware's pages
change, copy the files again.

The graphics of buttons, dials and name plates are not in the CAD: `src/art.ts` draws them for the preview, the
panels and the sheet to print (the sheet's text uses the Saira typeface if installed, else Arial). In the
manifest's `geometry`, `"dials"` says where each knob turns, how large its dial is and where its name plate goes
(without a `plate` the name is not shown on the model), and `"button_discs"` how wide each button's disc is.

A role followed by a pedal's name, as in `pedal.spring.brake`, is a part only that pedal has.

## Change the settings list

`src/device/params.ts` is generated from the firmware: `node tools/gen-params.mjs <params.def>`.

## Games

The same 13 as SimRacePro 3.2.0, detected the same way, in `host/telemetry.cpp`. No virtual gamepad is
involved: the board is a game controller with native force feedback. Differences from 3.2.0:

- F1 23 and later: the longer packet header is read at the right offsets.
- Forza and BeamNG: 3.2.0 opened the ports but never switched the readers on. Forza also read the
  speed and pedals at the wrong offsets.
- iRacing: variable names were looked up three bytes too early, so none was found.

Laps, tyres, fuel and aids for the display come from F1 22 and later (2026 season pack included) and from
Assetto Corsa and ACC; F1 also gives battery, MGU-K and wing. The gap is against the best lap driven since the
session began. Other games leave a dash there.

Only packets built from the published layouts were tried, not the games themselves. For rFactor 2 the
first car in the list is taken as the player's.

## Safety

- The torque limit stops at 3 N·m until it is unlocked on purpose.
- Enabling the motor, calibrating and running it without the wheel ask first; undo never does them.
- Saving to the board is refused while a game is running, because the board cuts the motor to save.
- The host listens on `127.0.0.1` only and refuses requests from other web pages.
