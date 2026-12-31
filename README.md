# 2Fast2Rally
First person rally co-op.

A co-op rally game: **one player drives, the other navigates.** The navigator
has the pace notes and the stage map; the driver only sees what the navigator
calls. Built in C++ on The Prarie Engine 1.0 (SDL3, OpenGL), with pieces from Prairie
(rigid-body physics, ENet networking, build setup).

**Version 1.4.0** - 25 stages in 5 rally events, 3 cars (AWD / RWD / FWD), gravel / tarmac / snow / mixed, clear / overcast / rain, day / dusk / night, single stages or a full rally, steering-wheel force feedback and gamepad rumble.

---

## Playing

### Solo
Main menu -> **Solo**. Pick *Single stage* or *Rally event* (5 stages back to back, times added up), then a car, weather, time of day and a role:
- **Driver** - an AI co-driver reads the pace notes to you.
- **Navigator** - an AI drives; you practise calling the notes on time.

### Co-op (2 players)
1. One player picks **Host Co-op** and creates a lobby. With **Host online** on
   (the default) the lobby shows a **room code** to give to your partner.
2. The other picks **Join Co-op** and types that code, or picks the room from
   **Online rallies**.
3. The host chooses the stage, car, weather and who drives (**Swap Driver /
   Navigator**). Both press **I'm ready**, then the host presses **START STAGE**.

Online, both players connect out to a relay server, so nobody has to open a port.
A room can have a **password**, and with **Show in Online rallies** off only people
with the code can find it.

Without the relay: switch **Host online** off. The host screen then lists the IP
addresses to join (UDP port **27420** by default). That works on the same network,
over a VPN (Tailscale, ZeroTier, WireGuard), or with the port forwarded on the
host's router. Windows may ask to allow 2Fast2Rally through the firewall the
first time you host - allow it on private networks.

If the connection drops mid-stage the game pauses. Whoever joined can press
**Reconnect** while the host waits; the driver can also **continue with the AI co-driver**.

### Controls (rebind everything in Settings -> Controls)

| Driver | Keyboard | Gamepad |
|---|---|---|
| Throttle / Brake & reverse | W / S (or arrows) | RT / LT |
| Steer | A / D (or arrows) | Left stick |
| Handbrake | Space | X / Square |
| Shift up / down (manual box) | E / Q | RB / LB |
| Reset to road (+5 s) | R | Y / Triangle |
| Camera (chase, near, bonnet, cockpit) | C | B / Circle |
| Look back | B | Right stick click |
| Pause | Esc / P | Start |

| Navigator | Keyboard | Gamepad |
|---|---|---|
| Call the next note | Space / Enter (or click a note) | A / Cross |
| Change view (seat, chase, map, pace book) | Tab | B / Circle |

Steering wheels: Settings -> Controls -> *Steering / Throttle / Brake axis*,
click and move the wheel or pedal. Use *Invert* / *Pedal* if a pedal reads
backwards. Force feedback (DirectInput wheels: self-aligning torque, centring,
road texture, impacts) has a strength slider and an invert toggle; Xbox-style
pads get rumble.

**Transmission** (Settings -> Gameplay, or the Solo screen): *Automatic*, *Sequential*
(Q / E) or *H-pattern + clutch*. In H-pattern, hold the clutch (Left Shift or a clutch
pedal) to select a gear (1-6, 0 = reverse, N = neutral, or a shifter's gates). Release
the clutch with some revs to pull away - drop it too fast and you stall; press **I**
(Ignition) with the clutch in or in neutral to restart.

Other keys: **F11** fullscreen, **F3** debug overlay, **F5** reload car tuning.

### Pace notes
Corners are graded **1** (slowest) to **6** (fastest), or **hairpin** / **square**.
Modifiers: *long, tightens, opens, don't cut, caution, over crest*. The link
after a note is the distance to the next one (*into* = straight into it,
*and* = very close, *50 / 70 / 100...* = metres).

The navigator's list shows the distance to each note and a timing hint
(**wait / CALL NOW / LATE!**). After the stage you get a call-timing score:
on time, early, late or missed.

### Rules
- **Reset** (R, rolling over, or going far off course): +5 s.
- **Cutting a corner** (rejoining much further along than you drove): +2 s.
- Split times and deltas against your best go to the navigator, who tells the driver.
- Times are saved per stage in `saves/leaderboard.json` (top 10).

---

## Building

Windows (MinGW, the same toolchain as Prairie):
```bat
build.bat            :: or "build.bat console" to keep a log console
```
Needs `C:\w64devkit` (GCC), CMake (`C:\cmake` or on PATH) and The Prarie Engine 1.0
in the folder next to this one (or `-DPRARIE_ENGINE_DIR=...`). The output is
`build\2Fast2Rally.exe`, with `SDL3.dll` and `res\` copied next to it.

Release zip: `package.bat` produces `dist\2Fast2Rally-v<version>-win64.zip` (version set in `package.bat`, matching `CMakeLists.txt`).

Linux/macOS: `cmake -S . -B build && cmake --build build` (needs libcurl; not tried since the move to engine 1.0).

## Career
Main menu -> **Career**. You get a used car and some money; the garage is where you keep it alive.
- **Parts tab**: pick a category and a part. *Inspect* shows its condition (you don't know it until you look, and it goes stale after every stage). *Loosen all* / *Tighten all* work the bolts one at a time; *Remove* once they're all loose (parts on top have to come off first). *Buy new* / *Buy used* puts a part on the bench, *Fit* puts it on - then **tighten the bolts** or it'll shake loose on the stage.
- **Fluids tab**: oil change, top-ups, fuel, battery charge, wheel alignment.
- **Rally tab**: enter an event, then run it stage by stage, coming back to the garage in between. The checklist shows missing parts and loose bolts.
- **Cars tab**: buy more (used) cars and switch between them.
Save file: `saves/career.json`.

## Modding & tuning
- **Cars**: `res/data/cars.json` holds the engine torque curve, gearing,
  suspension, tyre grip, brakes, steering and livery. Edit it while driving and
  press **F5** to reload.
- **Stages**: `res/data/stages/*.json` (control points, surface segments,
  bridges, jumps, pace-note overrides). Edit them in-game with
  **Stage Editor** (drag points, Shift+click to add, 1-6 surface, B bridge,
  J jump, Ctrl+S to save, Test Drive).
- **Logo / icon**: `res/logo.png` is shown on the main menu; `tools/genicon.ps1 -FromPng my.png`
  rebuilds `res/icon.png` + `res/icon.ico` (exe icon; rebuild after). `tools/maketransparent.ps1`
  clears a white background.
- **Sounds, voice & textures**: `ASSETS.md` lists every drop-in slot (recorded co-driver,
  engine packs, surface sounds, ambience, menu sounds, textures) with file names and specs.
  `tools/genvoice.ps1` regenerates the text-to-speech fallback voice in `res/audio/notes/`.

## Testing hooks
```
2Fast2Rally.exe --selftest --stage 0 --car 0 [--weather 0-2] [--time 0-1] [--navigator] --shots NAME
2Fast2Rally.exe --nettest-host --stage 2 --shots host     (then, separately)
2Fast2Rally.exe --nettest-join --shots join
2Fast2Rally.exe --nettest-host --online --shots host     (through a relay; the room code is in logs/host.log)
2Fast2Rally.exe --nettest-join --join CODE --shots join
2Fast2Rally.exe --menushot --shots menu
2Fast2Rally.exe --selftest --rally --car 2 --shots rally   (AI drives the full rally)
2Fast2Rally.exe --screens                                (screenshots every menu screen)
```
`--password P`, `--unlisted`, `--relay-address HOST[:PORT]` and `--list-url URL` change how it goes online
(the last two also work in the normal game, and as `relayAddress` / `listUrl` in `settings.json`).
For a local relay: `RestaurantSimulator --relay --port 9961`.
Add `--film` to a `--selftest` for a run of screenshots through the start, jumps, crowds and finish.
Add `--bench` to a `--selftest` to log the average and slowest frame rates (no screenshots, V-Sync or limit),
and `--quality 0-3` (Low to Ultra) to pick the graphics preset. `--damage 0-100` starts with a dented car.
Add `--hidden` for no window and no sound. The AI drives a full stage, writes `logs/NAME.log` (progress, speed, FPS) and
screenshots, then exits. Crashes write `logs/crash-*.txt` with a stack trace.

## Code layout
```
src/core/   physicsEngine (from Prairie), audioSynth, input, settings, ui, noise, app (engine
            shortcuts), flat (unlit per-frame shapes), audio, maths, shapes. The window,
            renderer, sound, networking, force feedback, log and crash reports are the engine's
src/game/   vehicle (raycast suspension + tyre model), stage (spline road, terrain,
            props), stageGen, paceNotes, voice, sfx, world (renderer), carRender,
            particles, tyreMarks, scenery (trees, rocks and bushes), damage (dents), session (co-op protocol), serverList (online
            list), gameOnline (hosting and joining), leaderboard, game* (screens), editor
res/        models & textures, stages, cars, voice clips, fonts
```

## Known limitations
- Until recordings are added (see `ASSETS.md`), the co-driver voice is text-to-speech and the car sounds are synthesised.
- Online play needs the relay server and the website's server list to be up; direct IP works without them.
- The cockpit and crew are procedural low-poly.
- Force feedback needs a DirectInput FFB wheel (Logitech, Thrustmaster, Fanatec...); the game takes exclusive FFB control while running.

See [CHANGELOG.md](CHANGELOG.md) for what changed in each version.
