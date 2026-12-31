# Changelog

## Unreleased - sound everywhere

- **Crashes sound like what you hit**: wood, marker posts, rock, plastic barriers, tents and hoardings, earth.
- **Things breaking**: bodywork, headlights, windscreen, punctures, a wheel coming off, parts falling off, a snapped timing belt, a seized engine, gear grinding, steam when overheating.
- **Driving**: new tyre, squeal, wind and rain sounds, water spray, bridge planks, gear shifts, handbrake, suspension knocks, landings, brake squeal.
- **Stages**: forest, night, mountain and snow ambience, a crowd with cowbells and air horns.
- All are made in code; a recording with the same name in the audio folders replaces them.

## Unreleased - loose gear lever

- Every change into a forward gear has a 1 in 1000 chance of pulling the gear lever off in the driver's hand. With a sequential or H-pattern gearbox you are stuck in that gear for the rest of the stage; the automatic carries on.

## Unreleased - engine sound

- **New synthesised engine** (used for cars without a recorded engine pack): exhaust pulses through a pipe and body resonance, a different character for the four-, five-, six- and eight-cylinder cars, overrun crackle, rev-limiter stutter, gearbox whine and a fuller turbo whistle.

## Unreleased - rally interiors

- **Every car has its own competition cockpit**, after the rally car it stands for: Integrale, Stratos, Fiesta R2, Lancer Evo, quattro S1, Mini Cooper, Rally1, Escort Mk2 and a T1 cross-country truck.
- Full roll cages with door bars (roll bar and stays in the Stratos and Mini), bucket seats with harnesses, dashboard instruments and switches, tripmeters or a roadbook, pedals, extinguisher, spare wheel, window nets and a mirror.
- Each has its own steering wheel, gear lever (H-pattern or sequential) and hydraulic handbrake; the crew's hands reach for them.

## Unreleased - performance, graphics settings and damage

- **Much faster**, above all on integrated graphics: distant trees and rocks are drawn together in large pieces with simpler shapes, and hidden ground, hills and sky are skipped.
- **Graphics settings**: Low / Medium / High / Ultra presets, or set render scale, anti-aliasing (FXAA or MSAA), draw distance, trees, spectators, particles, birds and leaves, window size and FPS limit one by one.
- **Sharper road, bark and stone, soft ground shading and verge grass**: trunks and rocks have their own textures; with *Lighting effects* on the road stays sharp into the distance, things darken the ground they stand on and grass grows along the verges. Needs the matching engine change.
- **Car reflections, sun shadows and road depth**: paint and glass mirror the sky, trees and cars cast shadows, gravel and tarmac have relief and shine when wet. Part of *Lighting effects*.
- **HDR and bloom**: highlights roll off instead of clipping, and bright things such as snow and car lamps glow a little. *Lighting effects* in the Graphics settings; on in the High and Ultra presets (it costs frame rate on integrated graphics). Needs the matching engine change.
- **Car damage you can see**: bodywork crumples where it is hit, paint scrapes, headlights go out one at a time, the windscreen cracks, wheels bend, and debris and engine smoke fly. *Damage* in the Gameplay settings: off, looks only, or looks and handling.
- **New trees, rocks, stumps and logs**, with snow on them on the snow stages, and bushes along the verges (CC0, by Quaternius; `tools/importmodels.js` prepares them). New ground textures. The old ones, the tall grass and the menu music are gone.
- Co-op needs this version on both sides.
- `--bench` measures the frame rate over a stage; `--quality 0-3` picks a preset.

## Unreleased - online play

- **Host online**: your partner joins with a room code, no port forwarding. Both players connect to a relay server, the one Restaurant Simulator uses.
- **Online rallies** on the Join screen: open rooms to pick from. Hosts can stay unlisted.
- Optional join passwords, for online and direct hosting.
- The host can remove a partner from the lobby. The room code can be copied, and Ctrl+V pastes into text fields.
- Joining by address still works, also as `address:port`. Both players need this version.
- Fixed: a host who was navigating got a Reconnect button that broke the lobby when the driver dropped out. Now whoever joined does the reconnecting, driver or navigator.
- Everything the other player sends is checked, since a room can be joined by strangers.

## Unreleased - new models

- All nine cars have new bodies and wheels with painted liveries, glass you can see the crew through, and lamps that light up. Names and handling are the same.
- Spectators are animated people who watch the car and cheer. Marshals stand by the crowds, the start and the finish.
- New start and finish gantries, plus barriers in front of the crowds, flags, tents and billboards. Barriers are solid.
- The models are CC0; `tools/importmodels.js` prepares them (see ASSETS.md).

## Unreleased - textures

- Everything in the world has a texture instead of a flat colour: cars, cockpit, crew, spectators, gantries, bridges, road lines, water, hills and garage parts. Clouds in the sky.
- Cloth, wood, concrete, plastic, metal, cardboard, snow and rocky hills use photos (CC0, listed in ASSETS.md). `tools/gentextures.js` makes the rest.
- Headlights, rally spots and tail lights each throw their own cone, with a different light pattern for each kind. A broken lamp goes dark on its side.
- Fixed: bridge decks showed through the road in strips.

## Unreleased - animations

- **Stages**: the camera flies round the car before the start and after the finish, start lights count down to green, confetti at the line, and the results roll in with the time counting up.
- **HUD**: pace notes slide and pop, the needles sweep at the start, the gear jumps on a shift, penalties shake the clock, hits flash the edges, and speed streaks at high speed.
- **In the car**: arms that steer, shift and pull the handbrake, a co-driver who turns the page for each call, heads thrown about by the car, and wipers in rain and snow.
- **Around the stage**: trees and grass sway and grass bends away from the car, spectators watch, jump, wave and take flash photos, banners swing, stars twinkle, and there are birds, leaves and fireflies.
- **Effects**: sparks on impacts, dust rings on landings, spray on wet tarmac, glowing lamps and brake lights, and a chase camera that leans, dips and shakes (*In-car head movement* turns that and the speed streaks down).
- **Menus and garage**: screens and buttons slide in, switches and sliders move, new cars drop onto the turntable, and the car rocks as you work on it.

## Unreleased - engine 1.0

- Moved from raylib to The Prarie Engine 1.0. Looks, handling, saves and settings carry over.
- Fixed: the gamepad's stick and triggers did nothing by default (they were bound to a wheel).
- Fixed: axes bound to a wheel or pedals were forgotten after a restart.
- Fixed: the numbers on the doors were nearly black.
- Removed the "Controller slot" setting: the gamepad in use is found by itself.
- `--hidden` runs the automated tests with no window and no sound.

## Unreleased — career & garage

**New**
- **New car models**: all nine cars now use the low-poly vehicle models from the `LowPoly_Cars_01` pack instead of the old built-in boxes (tools/importcars.ps1 re-imports them). The wheels spin and steer, the cockpit is built to fit each body, and the hood is the real model's.
- **Career mode** (main menu -> Career): start with a tired used car and $2500, enter rallies, earn prize money from your times, and keep the car running yourself.
- **Garage** (in the spirit of My Summer Car): 44 parts across engine, drivetrain, brakes, suspension, wheels, steering and body. Every part has a hidden condition you have to *inspect*, bolts you loosen and tighten one at a time, and parts that have to come off first (wheel before pads, pads before disc, gearbox before clutch, head before gasket...). Buy parts new or used, refit them, scrap the old ones, beat out dents.
- **Fluids & service**: oil level and condition, coolant, brake fluid, fuel, battery charge, wheel alignment.
- **Wear and failures on the stage**: plugs misfire, filters clog, worn clutches slip, worn gearboxes jump out of gear, pads wear to the metal and chew the discs, struts go soft, tyres wear and puncture, the engine overheats if the radiator is holed or coolant low (blows the head gasket, can seize), timing belts snap, batteries go flat, you can run out of fuel. Hits damage whatever they land on: front hits get the bumper, then radiator and lights; side hits bend the steering and alignment.
- **Loose bolts work themselves out** - forget the wheel nuts and the wheel comes off mid-stage.
- Career HUD: engine temperature, fuel and warning lamps.
- New sounds from the asset packs: real crash, glass, starter-motor, crowd cheers, workshop tools (Sonniss GDC bundle), menu clicks (Kenney). Photo tarmac and garage textures (ambientCG / Poly Haven), garage part models (Kenney Car Kit).
- Test hooks: `--selftest --career` (AI drives a career stage, logs money and wear), `--garageshots`.

## 1.1.0 — early access

**New**
- **Drop-in asset slots** (see `ASSETS.md`): recorded co-driver voice, engine packs
  (RPM loops crossfaded and pitch-shifted, on/off throttle), surface/wind/rain loops,
  impact/glass/shift/stone one-shots, menu sounds, stage cues, ambience + crowd, a music
  playlist and photo textures for tarmac/snow/mud. Anything missing keeps the built-in sound/texture.
- **Tyre marks**: black skid marks on tarmac when sliding, ruts in gravel, snow, mud and grass.
- **In-car head movement**: the camera leans with braking, acceleration and cornering,
  shakes on rough gravel and jolts on impacts (*In-car head movement* slider, Settings -> Graphics).
- Stages fade in from black.
- Cars can share an engine recording via `"sound"` in `cars.json`.
- `--audiodump` (with `--selftest`): records the car-audio mix to `logs/<shots>_audio.wav`.

## 1.0.0 — first release

**New**
- **Realistic drivetrain**: engine, clutch and gearbox are simulated with torque -
  the throttle only revs the engine and drive goes through the clutch. Three
  transmissions: Automatic, Sequential (Q/E) and **H-pattern + clutch**, where you can
  slip the clutch, stall (restart with Ignition, I) and grind gears without the clutch.
- **Wheels, pedals and H-shifters** read directly through DirectInput (up to 4 devices):
  bind steering, throttle, brake, **clutch** axes and gears 1-6/R/N to any wheel or
  shifter button in Settings -> Controls.
- New logo (main menu, window and exe icon).
- **Instrument cluster**: analog tachometer (redline, shift lights, gear window),
  speedometer, turbo boost gauge, pedal bars and warning lamps replace the HUD box.
- **25 stages in 5 rally events**: Season Opener (mixed), Rally Kallio (fast forest gravel),
  Rally Brume (mountain tarmac, incl. snow/ice patches), Rally Frostvik (snow) and
  Rally Ridgeback (mountain gravel, mixed surfaces, mud). Stages run 1.8-4 km.
- **Rally mode**: pick an event and drive its stages back to back on a combined time,
  solo or in co-op. Each event has its own leaderboard. Editor-made stages go into
  a Custom Stages event.
- **9 cars**: new Vespera (FWD hot hatch), Imperia (AWD turbo saloon), Quattra
  (Group B 5-cylinder), Mito (classic mini), Vortex (modern Rally1), Escala (70s RWD)
  and Banshee (V8 rally-raid 4x4), each with its own body style and livery.
- **Rev-matched shifts**: with the H-pattern you can shift without the clutch if you
  match the revs, like in a real car.
- **Cockpit**: three-spoke wheel, gauges on the dash behind it, seats, roll cage,
  hydraulic handbrake and gear lever; *Seat height* / *Seat forward* sliders in
  Settings -> Graphics.
- **Night** time of day: stars, moonlight, and you drive on your headlights and light pod.
- **1:1 steering wheels**: a wheel bound through DirectInput steers raw (no smoothing,
  curve, deadzone or speed assist); set *Wheel rotation* to your wheel's range and the
  in-car wheel and front wheels follow it exactly.
- **Steering-wheel force feedback** (DirectInput): self-aligning torque from the
  front tyres, speed-sensitive centring, gravel/snow road texture, impact kicks.
  Strength slider + invert toggle.
- **Gamepad rumble** (XInput) for slides, surfaces and impacts.
- **Traction control** option (on by default) and ramped keyboard pedals.
- **How to Play** screen (shown on first launch) and **Credits** screen.
- Volume sliders in the pause menu.
- Windows exe icon and version info.

**Changed**
- Terrain generation rebuilt: the land follows the road smoothly and fades into
  rolling hills — no more cliffs or walls next to the road.
- Stage generator never lets the road come back within 70 m of itself
  (no overlapping or crossing roads); hairpin sequences removed. The stage editor
  warns if an edited road gets too close to itself.
- Default camera is the cockpit view (it's a first-person rally game).
- Network protocol version 2 — 1.0 and the beta can't join each other.
- **Hitboxes reworked**: trees, rocks and logs collide at their real (measured) size;
  the car's roof, pillars, nose and sides touch the ground, not just its corners.
- Damage resets when a stage ends or restarts — every stage starts with a fresh car.
- Car models polished: shut lines, handles, skirts, plates, aerials, lamp housings,
  quarter glass and a proper interior you can see through the windows.

**Fixed**
- One shift press could skip gears (1st -> 3rd -> 6th); the automatic box could cascade
  up through the gears at launch.
- Pace-note arrows on the HUD pointed the wrong way.
- The text-to-speech co-driver no longer reads notes when a human is navigating.
- Esc opened and immediately closed the pause menu.
- Cockpit view: the dash and roof lining no longer block the road.
- Solo rally: "Next Stage" could load a stage from the wrong event.
- The in-car steering wheel turned the wrong way.
- Door numbers mirrored on one side of the car.
- Roadside posts/rocks could end up on the road; verge strips drawn across the road.
- Dust and spray glowed at dusk/night.
- AI driver: reverses out of trouble, safer corner speeds.
- Damage is far less sensitive: landings no longer count, small knocks do nothing,
  and a wrecked engine loses 35% power (was 45%).

## 0.1.0-beta
- First playable: co-op driver/navigator, 3 stages, 2 cars, pace notes, lobby,
  leaderboards, stage editor.
