<p align="center">
  <img src="assets/game-logo.png" width="460" alt="LEGO The Lord of the Rings">
</p>

<h1 align="center">LEGO The Lord of the Rings for Nintendo Switch</h1>

Play the Xbox 360 version of *LEGO The Lord of the Rings* (TT Games, 2012) on your Nintendo Switch, as homebrew. It is
not an emulator. The game's own code was converted to run directly on the Switch's processor, so it runs as a native app.

The Xbox 360 runs this game at 30 frames/s with nothing to spare. This port matches that in handheld, about 34 frames/s on
average, through its own optimisations (see [Performance](#performance)).

Under the hood: the game's PowerPC code is recompiled ahead of time to ARM64 with XenonRecomp, and a runtime written for
the Switch provides the Xbox 360's services (memory, threads, files, saves, input, audio, and graphics through OpenGL on
Mesa/Nouveau). The runtime is the one of our *LEGO Star Wars: The Complete Saga* port
([lswtcs-nx](https://github.com/lswtcs-nx/lswtcs-nx)).

## Status: first test release (0.1.0)

A summary, as measured on a real Switch (December 2026):

- **It plays:** the game boots, loads and is playable, with sound, saves, cutscenes and two-player local co-op.
- **Speed, handheld, open world: about 34 frames/s on average** (an 11-minute session on 9 December 2026, 30-second
  windows of heavy frames, the slowest at 30.5). Loads and first visits to a place are slower (see
  [Known issues](#known-issues)). The game still looks like itself: a few costly effects are trimmed for speed (see
  [Performance](#performance)).
- **Stable in the tests so far:** the nine play sessions on the console after the last crash (8 December 2026), up to 32 minutes
  long, had none; that crash, in the game's own memory bookkeeping, was seen once (see [Known issues](#known-issues)).
- **Visual glitches and texture pops still show during play** and are not solved yet (see [Known issues](#known-issues)).
- **Not played end to end.** Most story levels have not been tried yet; docked play was tested much less than handheld.

Every run and measurement is in [docs/progress-log.md](docs/progress-log.md); the performance plan is
[docs/08-plan-30fps-handheld.md](docs/08-plan-30fps-handheld.md).

## Requirements

- **A Switch that runs homebrew** (custom firmware such as Atmosphère), with
  [sphaira](https://github.com/ITotalJustice/sphaira) to make a HOME-menu forwarder.
- **About 6.2 GB free on the SD card:** the game's data (about 6 GB) plus the app.
- **Your own copy of the Xbox 360 game**, this exact release:
  - *LEGO The Lord of the Rings*, Xbox 360, **World** release, one disc;
  - title ID **5752081D**, media ID **5AC0DB15** (Xbox 360 ISO tools and game databases show both).

  The game checks your `default.xex` and data files when it starts and tells you on screen if one is missing or from
  another version.

## How to install

`sdmc:/` below is the root of your SD card.

1. **Download the app:** `lotr-vX.Y.Z.zip` from the [latest release](../../releases/latest), and extract it to the root of
   your SD card. It puts the app at `sdmc:/switch/lotr/lotr.nro` and makes the `sdmc:/lotr/` folder with the game's
   settings (`env.txt`) and `env-testing.txt`.
2. **Copy the game's files** to `sdmc:/lotr/`: `default.xex`, `GAME.DAT`, `GAME0.DAT`, `GAME1.DAT`, `GAME2.DAT`,
   `GAME3.DAT` and `GAME4.DAT`. They are at the root of your disc. If you have a backup of your disc as an ISO file, see
   [Taking the files from an ISO](#taking-the-files-from-an-iso).
3. **Make a forwarder** in sphaira, so the game gets all four CPU cores: in sphaira's list of homebrew apps, highlight
   the game, press **X**, choose **Install Forwarder**, set **CPU Cores** to **4** and **Address Space** to **39-bit**,
   then choose **Create Forwarder**.
4. **Start the game** from its new icon on the HOME menu.

The game also starts from the Homebrew Menu without a forwarder, but there it gets only three CPU cores and runs
slower. Keep `sdmc:/lotr/env.txt`: it holds the settings every test on the console ran with.

The finished SD card:

```text
sdmc:/
  switch/lotr/lotr.nro
  lotr/
    default.xex  GAME.DAT  GAME0.DAT  GAME1.DAT  GAME2.DAT  GAME3.DAT  GAME4.DAT
    env.txt  env-testing.txt
```

**Updating:** extract the new release's zip again (or replace `sdmc:/switch/lotr/lotr.nro` and `sdmc:/lotr/env.txt`). The
forwarder starts the new version without being made again, and the saves and game files are kept.
[CHANGELOG.md](CHANGELOG.md) lists what each version changes.

**Uninstalling:** deleting the forwarder removes only the shortcut. To remove the game, delete `sdmc:/switch/lotr/` and
`sdmc:/lotr/`. Saves stay in the console's save storage.

### Taking the files from an ISO

[extract-xiso](https://github.com/XboxDev/extract-xiso) unpacks Xbox 360 ISOs. On Windows:

1. Download `extract-xiso-Win64_Release.zip` from
   [extract-xiso's latest release](https://github.com/XboxDev/extract-xiso/releases/latest) and unzip it.
2. Put your ISO in the same folder as `extract-xiso.exe` and rename it to `game.iso`.
3. Click the folder's address bar in File Explorer, type `cmd` and press Enter. In the window that opens, type this and
   press Enter:
   ```
   extract-xiso -s -d game game.iso
   ```
   (`-s` skips the disc's system update folder, which the game does not need.)
4. A `game` folder appears next to the ISO. Copy `default.xex` and the six `GAME*.DAT` files from it to `sdmc:/lotr/`.

On macOS or Linux, use `extract-xiso_macOS.zip` or `extract-xiso_Linux.zip` from the same page, and run
`./extract-xiso -s -d game game.iso` in a terminal opened in that folder.

## Controls

The game shows Xbox 360 button icons. The buttons keep the Xbox 360 positions: the bottom button (B on the Switch) is the
360's A.
- **Plus** pauses (the 360's Start), **Minus** is the 360's Back.
- **L / R** and **ZL / ZR** are the 360's bumpers and triggers.
- **In menus, A confirms and B goes back** (as on the Switch); in play the buttons keep the 360's positions.
  **L + R + Minus** switches how the face buttons are read: this automatic mode, by position (as on the 360) everywhere,
  or by letter (as on the Switch) everywhere.
- **The right stick's vertical axis is not inverted** (the 360 game's default was).
- **Player 2:** press **Plus** on a second controller.

## Language

The game follows the Switch's system language (System Settings > System > Language) when it has text in that language,
and is in American English otherwise. The game has text in English (UK and US), French, French (Canada), German, Spanish,
Spanish (Latin America), Italian, Dutch, Danish, Polish, Russian and Portuguese (Brazil); the cutscene voices exist in
English, French, German and Latin American Spanish.

To choose another language, set `LSWTCS_LANGUAGE` in `sdmc:/lotr/env.txt`, for example `LSWTCS_LANGUAGE=fr`. The codes:
`en` (US), `en-gb`, `fr`, `fr-ca`, `de`, `es`, `es-419`, `it`, `nl`, `da`, `pl`, `ru`, `pt-br`; `auto` follows the
system. A new release's `env.txt` sets it back to `auto`.

## Known issues

- **One-frame texture pops** can show now and then.
- **Large translucent triangles fanning from the centre of the screen** appeared in two early test sessions; a fix for their
  likely cause is in, and none were seen since.
- **Some visual glitches remain** in places (reports with captures help).
- **A rare crash:** one test session (8 December 2026) closed in the game's own memory bookkeeping (a damaged block in its
  heap); not seen again in the sessions since. The cause is not known yet.
- **Short stutters on the first visit to a place**, while its shaders are prepared. They are saved on the SD card, so
  later visits are smoother. The very first launch on a card is the slowest.

## Reporting a problem

The game can write detailed logs that show us what happened:

1. **Turn the logs on:** rename `sdmc:/lotr/env.txt` to `env-play.txt`, then `env-testing.txt` to `env.txt`. You can do it on
   the Switch, in sphaira's file browser, or on a PC. (On Windows, check the name does not end up as `env.txt.txt`.)
2. **Play** until the problem happens.
3. **Close the game** from the HOME menu.
4. **Zip the newest folder** in `sdmc:/lotr/logs/`.
5. **Open a [bug report](../../issues/new?template=bug_report.yml)**, fill in the form (handheld or docked, where in the
   game, what you saw or heard) and attach the zip.
6. **Turn the logs off:** rename `env.txt` back to `env-testing.txt` and `env-play.txt` back to `env.txt`. The logs take
   space on the card.

Never send the game's files, saves or keys.

## Performance

What the port does to run on the Switch. Every change was measured on a real Switch; its session and evidence are in
[docs/progress-log.md](docs/progress-log.md). Much of it comes from the LEGO Star Wars port's runtime.

**Game code (CPU)**
- Guest memory accessed without `volatile`, with compiler barriers only at guest sync instructions and loop headers.
- Profile-guided optimisation (GCC), with counts from a play session on an instrumented build; the hottest game functions
  placed together in the executable.
- The game's memory copy and some hot functions run as native code.

**Threads**
- The game's main thread and its audio thread run beside its other threads on separate cores instead of one at a
  time; with four cores, core 3 takes audio and background work.
- In handheld the CPU runs at 1785 MHz (the docked clock; it drops back above 70 °C) and memory at 1600 MHz: +30 % frames/s
  in the open world against 1224 MHz.

**Rendering (OpenGL on Mesa/Nouveau)**
- The world is drawn once per frame, not once per EDRAM tile; resolves go straight into the stitched target.
- A draw's preparation is reused while no register changed; unchanged guest pages are not hashed again.
- The picture is drawn at 5/8 resolution in each direction and scaled up at the end (+7.5 % frames/s against 3/4).
- The sun's shadow cascades are not drawn (about a third of the open world's draws; +12-16 % frames/s), nor the open
  world's water reflection render (a smaller second view of the scene each frame; +6 %).
- Every shader program the game used is saved on the SD card, packed in one file per cache, and the most used ones are
  prepared again in the background on later boots (the rest when their level loads).
- The game's file decompression runs as native code (3.2 times faster on the console).
- The port's own small SD card writes (logs, lists) are batched, so they no longer hold up the GPU.

**Next:** fewer draws, the draw recording moved off the game's threads, and possibly a move from OpenGL to deko3d, the
Switch's native graphics library.

## Building from source

Only needed to change the code. The build makes Switch code out of your copy of the game. Tested on Windows with
devkitPro (devkitA64, libnx), CMake and Python 3. In outline:

1. **Generate the game code** from your `default.xex` with XenonRecomp, using [`recomp/`](recomp/)'s configuration, and run
   the port's passes on it.
2. **Build Mesa for the Switch** with the LEGO Star Wars port's changes.
3. **Build the NRO**: `sh tools/build_switch.sh lotr_nro` (CMake project in `source/switch`).

The steps in full: [docs/BUILDING.md](docs/BUILDING.md).

## How to collaborate

- **Test and bring logs:** see [Reporting a problem](#reporting-a-problem).
- **Change the code:** the end of [docs/progress-log.md](docs/progress-log.md) has the newest state,
  [docs/07-handoff.md](docs/07-handoff.md) where the work stands, and [docs/04-learnings-and-problems.md](docs/04-learnings-and-problems.md)
  what worked and what did not.
- **Coding assistants** start with [CLAUDE.md](CLAUDE.md).

## Credits and licence

Developed by Gabriel B ([g-brrzzn](https://github.com/g-brrzzn)), on the runtime of the LEGO Star Wars: The Complete Saga
port ([lswtcs-nx](https://github.com/lswtcs-nx/lswtcs-nx), by Tnes and Gabriel B, continuing KingDariusStim's
[LSWTCS-360-to-Switch-Port](https://github.com/KingDariusStim/LSWTCS-360-to-Switch-Port)). Licence: CC BY-NC-SA 4.0
([`LICENSE`](LICENSE)); the components it is built on and their licences are in
[THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

**Disclaimer.** This is a fan project, not affiliated with or endorsed by the LEGO Group, Warner Bros., New Line Cinema,
Middle-earth Enterprises, TT Games, Microsoft or Nintendo. *LEGO The Lord of the Rings*, its logo and its
content belong to their owners. The repository contains none of the game's data. Use your own legally obtained copy. Made
by fans, for fans. Thanks for playing.

<br>

<p align="center"><em>One does not simply walk into Mordor.</em></p>
