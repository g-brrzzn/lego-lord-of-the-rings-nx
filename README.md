<p align="center">
  <img src="assets/game-logo.png" width="460" alt="LEGO The Lord of the Rings">
</p>

<h1 align="center">LEGO The Lord of the Rings for Nintendo Switch</h1>

Play the Xbox 360 version of *LEGO The Lord of the Rings* (TT Games, 2012) on your Nintendo Switch, as homebrew. It is
not an emulator. The game's own code was converted to run directly on the Switch's processor, so it runs as a native app.

The Xbox 360 runs this game at 30 frames/s. This port matches that in handheld, with the whole picture (shadows and
reflections included) and the Switch's own CPU clock, no overclock (see [Performance](#performance)).

Under the hood: the game's PowerPC code is recompiled ahead of time to ARM64 with the ReXGlue code generator, a runtime
written for the Switch provides the Xbox 360's services (memory, threads, files, saves, input, audio), and the graphics
go through the Renut renderer on deko3d, the Switch's own graphics library. Since 0.2.0 the port is built on
[renut_nx_ultimate_base](https://github.com/ChanseyIsTheBest/renut_nx_ultimate_base), which gathers the fixes and optimisations of many Xbox 360
ports to the Switch; up to 0.1.1 it ran on the runtime of our *LEGO Star Wars: The Complete Saga* port
([lswtcs-nx](https://github.com/lswtcs-nx/lswtcs-nx)) and OpenGL.

## Status: release 0.2.1

A summary, as measured on a real Switch (December 2026, handheld, the system's 1020 MHz CPU):

- **It plays:** the game boots, loads and is playable, with sound, saves, cutscenes and two-player local co-op (split
  screen included).
- **Speed, handheld, open world: about 30 frames/s** (console tests 9, 11 and 12, 18 December 2026: most 10-second
  windows at the game's 30, the slowest about 27 after a load). In two-player split screen the frame rate can drop a little, depending on
  the place (see [Known issues](#known-issues)).
- **The full picture:** the sun's shadows and the water reflection are drawn; the 3D is drawn at 720 lines and lowered
  (down to 450, scaled up with AMD FSR 1) only while the GPU needs more than a frame's time.
- **Not played end to end.** Most story levels have not been tried yet; docked play was tested much less than handheld.

[CHANGELOG.md](CHANGELOG.md) lists what each version changes. The rebase onto the base, with every console test, is in
[docs/ultimate-rebase-plan.md](docs/ultimate-rebase-plan.md) and
[docs/ultimate-rebase-timing.md](docs/ultimate-rebase-timing.md); 0.1.x's runs are in
[docs/progress-log.md](docs/progress-log.md).

## Requirements

- **A Switch that runs homebrew** (custom firmware such as Atmosphère), with
  [sphaira](https://github.com/ITotalJustice/sphaira) to make a HOME-menu forwarder.
- **About 6.6 GB free on the SD card:** the game's data (about 6 GB), the app and the compiled shaders.
- **Your own copy of the Xbox 360 game**, this exact release:
  - *LEGO The Lord of the Rings*, Xbox 360, **World** release, one disc;
  - title ID **5752081D**, media ID **5AC0DB15** (Xbox 360 ISO tools and game databases show both).

  The game checks your `default.xex` and data files when it starts and says on screen if one is missing, cut short or
  damaged.

## How to install

`sdmc:/` below is the root of your SD card. The release has no part of the game in it: the
**[web installer](https://g-brrzzn.github.io/lego-lord-of-the-rings-nx-installer/)** makes the Switch package from your
own disc, in your browser (nothing is uploaded).

1. **Make the package:** open the [web installer](https://g-brrzzn.github.io/lego-lord-of-the-rings-nx-installer/) on a
   PC (Chrome or Edge), and choose your disc image (`.iso`) or a folder with the disc's files (`default.xex`,
   `GAME.DAT`, `GAME0.DAT`-`GAME4.DAT`). Keep **Compile the shaders for the Switch here** ticked: the page then compiles
   the shaders the game uses, so the game plays without compile stutters from its first start (about 10 minutes on a
   12-thread PC, longer on fewer cores). Then **Create the zip**.
2. **Extract the zip** to the root of the SD card. It makes `sdmc:/switch/lotr/`: the program (`lotr.nro`), the shaders
   and their cache, and the game's files in `game_root/`.
3. **Make a forwarder** in sphaira, so the game gets all four CPU cores: in sphaira's list of homebrew apps, highlight
   the game, press **X**, choose **Install Forwarder**, set **CPU Cores** to **4** and **Address Space** to **39-bit**,
   then choose **Create Forwarder**.
4. **Start the game** from its new icon on the HOME menu. The first start writes your options to
   `sdmc:/switch/lotr/lotr.toml`.

The game also starts from the Homebrew Menu without a forwarder, but there it gets only three CPU cores and runs
slower. Without the installer's shader files the game says so on screen, instead of starting with nothing drawn.

The finished SD card:

```text
sdmc:/switch/lotr/
  lotr.nro            the program
  lotr.toml           your options (written at the first start; delete it to get the defaults back)
  deko3d_glsl.bin     the game's shaders, made from your disc by the installer
  deko3d_shaders.bin  the shaders compiled for the Switch (the installer's, plus any the game compiles later)
  pipeline_list.bin   the pipelines the game prepares at start
  game_root/          default.xex  GAME.DAT  GAME0.DAT ... GAME4.DAT
  cache/              the game folder's index (the first start skips the folder scan)
  renut/              saves and settings the game keeps
```

**Updating from 0.1.x or 0.2.0:**

1. Make the package with the [web installer](https://g-brrzzn.github.io/lego-lord-of-the-rings-nx-installer/) as above.
   If your card already has the game's files in `sdmc:/lotr/` (0.1.x and 0.2.0 used that folder), tick **Leave out the
   game's files**: the zip then holds only the program and the shaders (about 0.2 GB), and the game keeps reading
   `sdmc:/lotr/`. The page still needs your disc or its files, to make the shaders from.
2. Extract the zip to the root of the SD card. It replaces `sdmc:/switch/lotr/lotr.nro`; the forwarder you made starts
   the new version without being made again.
3. Start the game. From 0.1.x, the first start copies your saves (kept in the console's save storage, left unchanged) to
   `sdmc:/switch/lotr/renut/` (with more than one user on the console it asks whose) and writes
   `sdmc:/switch/lotr/lotr.toml`. 0.2.0's saves and options stay as they are.
4. Optional:
   - with the game's files in the zip (`switch/lotr/game_root/`), `sdmc:/lotr/` is no longer read: delete it to free
     about 6 GB;
   - from 0.1.x: `sdmc:/lotr/env.txt`, `env-testing.txt`, `sdmc:/lotr/logs/` and `sdmc:/lotr/mesacache/` are no longer
     used.

Settings from 0.1.x's `env.txt` are not carried over: a language set with `LSWTCS_LANGUAGE` is now `lotr_language` in
`lotr.toml` (the default, `"auto"`, follows the console), and 0.1.x's 1785 MHz CPU clock is off (`lotr_cpu_mhz`).

**Uninstalling:** deleting the forwarder removes only the shortcut. To remove the game, delete `sdmc:/switch/lotr/` (and
`sdmc:/lotr/`, if an earlier version used it).

## Options

`sdmc:/switch/lotr/lotr.toml` explains each option. The main ones:

- **`lotr_language`:** `"auto"` follows the Switch's system language (below), or one of `en-us`, `en-gb`, `fr`, `fr-ca`,
  `de`, `es`, `es-419`, `it`, `nl`, `da`, `pl`, `ru`, `pt-br`.
- **Picture:** handheld draws the 3D at 720 lines and lowers it only while the GPU needs more than a frame's time
  (`banjo_renut_dynamic_resolution_handheld = false` keeps 720 always); docked draws it at 720 lines and scales it to the
  TV. `banjo_renut_upscale_filter` picks the scaling (2: AMD FSR 1).
- **`msaa_level`** (the game's edge smoothing), **`frame_cap`** (`"30"`, the Xbox 360's rate), **`lotr_shadows`**,
  **`lotr_camera_speed`**, the button mapping per player (`[input_p1]`, `[input_p2]`).
- **`lotr_cpu_mhz`:** off by default (the system's 1020 MHz); a higher clock runs faster and warmer.

The game menu (hold **A + B + X + Y + L + R**) changes several of these while playing.

## Controls

The game shows Xbox 360 button icons.
- **In menus, A confirms and B goes back** (as on the Switch); **in play the buttons keep the Xbox 360 pad's positions**
  (the bottom button jumps). This automatic mode is the default.
- **L + R + Minus** switches how the face buttons are read: the automatic mode, by position (as on the 360) everywhere,
  or by letter (as on the Switch) everywhere. The screen names the mode for a moment.
- **Plus** pauses (the 360's Start), **Minus** is the 360's Back; **L / R** and **ZL / ZR** are the 360's bumpers and
  triggers.
- **The right stick's vertical axis is not inverted** (the 360 game's default was).
- **Player 2:** press **Plus** on a second controller.

## Language

The game follows the Switch's system language (System Settings > System > Language) when it has text in that language,
and is in American English otherwise. The game has text in English (UK and US), French, French (Canada), German, Spanish,
Spanish (Latin America), Italian, Dutch, Danish, Polish, Russian and Portuguese (Brazil); the cutscene voices exist in
English, French, German and Latin American Spanish. `lotr_language` in `lotr.toml` picks another one.

## Known issues

- **Short stutters on the first visit to a place** when the shaders were not compiled by the installer (its tick off),
  or for the few the installer's list does not have: the game compiles those once and keeps them on the SD card.
- **In two-player split screen the frame rate can drop a little**, depending on the place (each half is a whole scene
  drawn). The first frame of each split can show wrong for a moment.
- **A rare crash in the game's own data** (an object list or its memory bookkeeping found damaged), seen once in the last
  test sessions; the cause is not known yet.
- **Docked play was tested much less** than handheld.

## Reporting a problem

The game can write detailed logs that show what happened:

1. **Turn the logs on:** add these two lines at the top of `sdmc:/switch/lotr/lotr.toml` (on a PC, or in sphaira's file
   browser):
   ```toml
   log_level = "info"
   log_file_writer = true
   ```
2. **Play** until the problem happens, then **close the game** from the HOME menu.
3. **Zip the folder** `sdmc:/switch/lotr/logs/` (its `rex/` folder holds `rex_crash.log` after a crash).
4. **Open a [bug report](../../issues/new?template=bug_report.yml)**, fill in the form (handheld or docked, where in the
   game, what you saw or heard) and attach the zip.
5. **Remove the two lines** again: the logs take space on the card.

Never send the game's files, saves or keys.

## Performance

What the port does to run on the Switch. The console tests behind each number are in
[docs/ultimate-rebase-timing.md](docs/ultimate-rebase-timing.md).

**Game code (CPU)**
- The base's code generator and its post-codegen passes (flush-mode flow, single floats, vector forms, stack forwarding).
- Link-time and profile-guided optimisation (GCC), with counts from a play session in the open world.
- Machine copies of the game's hottest functions, with whole-program register liveness: the main thread's CPU time a
  frame 15.9 % lower (console A/B, 90 % interval -20.3 to -11.5 %).
- The game's file decompression runs as native code (0.1.1's decoder: 2.7 times faster than the game's own on the PC).

**Rendering (Renut on deko3d)**
- deko3d, the Switch's own graphics library, instead of OpenGL on Mesa/Nouveau.
- The base's renderer optimisations: the stream cache, the texture memo, specialised pipelines, resolves copied only where
  they changed, the render queue as a lock-free ring.
- Dynamic resolution in handheld (450-720 lines, AMD FSR 1), SMAA.
- The shaders made and compiled by the web installer from the player's disc (53,479 variants: what the test console and
  the emulator compiled in play, and the variants the game's pipelines predict), so the first visit to a place does
  not stop for a compile.

## Building from source

Only needed to change the code. The build makes Switch code out of your copy of the game: Windows, LLVM clang and the VS
Build Tools for the PC build (it runs the code generator); devkitA64, libnx and deko3d from
[devkitPro](https://devkitpro.org) for the Switch; Python. The steps in full: [docs/building.md](docs/building.md); the
base's documentation starts at [docs/README.md](docs/README.md).

| Folder | Contents |
| --- | --- |
| `app/` | LOTR's game layer (`app/src/lotr_*`), the renderer (`app/src/renut_engine/gpu`), the shader translator, plume, the CMake project |
| `sdk/` | The ReXGlue SDK with the Switch's Horizon layer and the code generator |
| `tools/` | Code generation steps, build and test scripts, shader tools |
| `dist/switch/lotr/` | The player README packed with the release |
| `docs/` | The base's documentation, the rebase's plan and timings, and 0.1.x's (`docs/00-*` to `docs/09-*`, `docs/progress-log.md`) |

## How to collaborate

- **Test and bring logs:** see [Reporting a problem](#reporting-a-problem).
- **Change the code:** [docs/ultimate-rebase-plan.md](docs/ultimate-rebase-plan.md) has where the work stands and what
  comes next.
- **Coding assistants** start with [CLAUDE.md](CLAUDE.md).

## Credits and licence

Developed by Gabriel B ([g-brrzzn](https://github.com/g-brrzzn)), on **[renut_nx_ultimate_base](https://github.com/ChanseyIsTheBest/renut_nx_ultimate_base)** by ChanseyIsTheBest and
the ports it gathers ([renut-nx](https://github.com/ChanseyIsTheBest/renut-nx), banjo-nx, katamari-nx and the others its
notices list), with the [ReXGlue SDK](https://github.com/rexglue/rexglue-sdk) by Tom Clay (built on the work of the
[Xenia](https://xenia.jp) team) and **reNut**'s renderer by [masterspike52](https://github.com/masterspike52/reNut), reused
with its author's permission. Up to 0.1.1 the port ran on the runtime of the LEGO Star Wars: The Complete Saga port
([lswtcs-nx](https://github.com/lswtcs-nx/lswtcs-nx), by Tnes and Gabriel B, continuing KingDariusStim's
[LSWTCS-360-to-Switch-Port](https://github.com/KingDariusStim/LSWTCS-360-to-Switch-Port)).

Licence: GPL-3.0 ([`LICENSE`](LICENSE)), as the base it is built on; the SDK keeps its BSD-3-Clause licence. The
components and their licences are in [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md). Versions up to 0.1.1 were released
under CC BY-NC-SA 4.0.

**Disclaimer.** This is a fan project, not affiliated with or endorsed by the LEGO Group, Warner Bros., New Line Cinema,
Middle-earth Enterprises, TT Games, Microsoft or Nintendo. *LEGO The Lord of the Rings*, its logo and its content belong
to their owners. The repository contains none of the game's data. Use your own legally obtained copy. Running homebrew
requires custom firmware, which goes against Nintendo's terms and can get a console banned. Made by fans, for fans.
Thanks for playing.

<br>

<p align="center"><em>One does not simply walk into Mordor.</em></p>
