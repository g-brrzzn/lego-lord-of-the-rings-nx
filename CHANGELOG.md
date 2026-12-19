# Changelog

## 0.2.1 (19 December 2026): the web installer

- **The release carries no part of the game.** 0.2.0's program held the game's shaders, translated from the disc's
  files; 0.2.1's has none. The [web installer](https://g-brrzzn.github.io/lego-lord-of-the-rings-nx-installer/) makes
  them from the player's own disc in the browser (6,725 shaders: 280 in `default.xex`, 6,445 in 329 files of the
  archives), with the base's translator, DXC, SPIRV-Cross and passes, and puts them in `sdmc:/switch/lotr/`.
- **No compile stutters from the first start:** the installer also compiles the shader variants the game uses (53,479,
  from the game's pipelines and the 103 console and emulator logs of variants compiled in play; a "more" level adds
  51,640 predicted ones), with the console's own compiler (uam) built for the browser. In the emulator, a 7-minute walk
  on a card made by the installer compiled 11 variants in play and no draw waited for one (313 and 60 waits, 5 s,
  with the list from 9 logs only).
- Nothing made from the game's shaders is on the page: both zstd dictionaries (the shader package's and the variants')
  are trained in the browser on the player's own shaders (20 MB and 69 MB on the SD card, against 17 MB and 69 MB with
  published ones).
- **A faster first start:** with the game's files in the zip, the installer writes the game folder's index, so the
  first start skips the folder scan. The files are copied as they are: the archives barely compress further (already
  compressed, or audio and video). The whole package takes about 8-10 minutes on a 12-thread PC.
- `switch/lotr/game_root/` (the installer's copy) comes before `sdmc:/lotr/`; a card that has the game in `sdmc:/lotr/`
  (0.1.x, 0.2.0) keeps working, with the installer's "Leave out the game's files".
- A screen says when the installer's shader files are missing, instead of a game with nothing drawn.
- The program no longer names the build machine's folders (`__FILE__` from the repository's root).

## 0.2.0 (18 December 2026): the ultimate base and deko3d

The port moved to the renut_nx_ultimate_base: its ReXGlue code generator and SDK, and the Renut renderer on deko3d
(the Switch's own graphics library) instead of OpenGL on Mesa/Nouveau. Measured on a real Switch, handheld, at the
system's 1020 MHz CPU (no overclock), open world:

- **About 29-30 frames/s, most windows at the game's 30** (console tests 9, 11 and 12, 18 December 2026; 0.1.1 needed
  the 1785 MHz CPU for its 34 frames/s on average). The game's main thread needs 27.3 ms of CPU a frame, 15.9 % less than before the
  machine copies of its hottest functions (90 % interval -20.3 to -11.5 %).
- **The full picture:** the sun's shadows and the water reflection are drawn again, and the 3D is drawn at 720 lines in
  handheld, lowered (down to 450, scaled up with AMD FSR 1) only while the GPU needs more than a frame's time; docked at
  720 lines, the Xbox 360's own. Each is an option in `sdmc:/switch/lotr/lotr.toml`.
- **The game's decompression runs natively** again (0.1.1's decoder, on the new base): identical output on 2,000 of
  2,000 calls checked on the PC, 0 fell back in a 10-minute session.
- **The game files are checked at start** (sizes, and the first and last 64 KB of each DAT); a missing, cut or damaged
  file gets a screen saying which.
- **Two-player split screen** drawn whole below 720 lines: the HUD's scale waits for the second view's picture (test 12).
- **The main menu has no "Xbox LIVE Marketplace" entry** (the console's store, which the Switch does not have).
- From 0.1.1, on the new base: the Switch's system language (13 languages), menus that confirm with A, L + R + Minus
  to change how the face buttons are read (named on screen for a moment), "Xbox 360" in the text reading "Switch",
  saves of their own (the earlier builds' saves moved over at the first start), the right stick not inverted.
- **Settings:** `sdmc:/switch/lotr/lotr.toml`, written at the first start (`sdmc:/lotr/env.txt` is no longer read). The
  game files stay in `sdmc:/lotr/`.
- **Updating from 0.1.x:** extract the zip again; `sdmc:/lotr/env.txt`, `env-testing.txt` and `sdmc:/lotr/mesacache/`
  can be deleted.
- **Licence:** GPL-3.0, as the base (0.1.x: CC BY-NC-SA 4.0).
- **Known issues:** stutters on the first visit to a place while its shaders are prepared; in two-player split screen
  the frame rate can drop a little, depending on the place; a rare crash in the game's own data, seen once in the last test sessions (cause not
  known); docked play tested much less than handheld.


## 0.1.1 (10 December 2026): languages

- **Languages:** the game follows the Switch's system language: English (UK and US), French, French (Canada), German,
  Spanish, Spanish (Latin America), Italian, Dutch, Danish, Polish, Russian or Portuguese (Brazil); American English for
  any other. `LSWTCS_LANGUAGE` in `env.txt` chooses one (README "Language"). Up to 0.1.0 it was always American English.
  Cutscene voices exist in English, French, German and Latin American Spanish.
- Checked in the emulator (each language reaches the game's own choice, and play reaches the first level); not yet seen on a
  console. Everything else is 0.1.0's build.
- **Updating from 0.1.0:** extract the zip to the SD card's root again (it replaces `lotr.nro`, `env.txt` and
  `env-testing.txt`); saves and game files are kept.

## 0.1.0 (December 2026): first public test release

Everything was measured on a real Switch (handheld); the sessions are in [docs/progress-log.md](docs/progress-log.md).

- **Playable**, with sound, saves, cutscenes and two-player local co-op.
- **Speed, handheld, open world: about 34 frames/s on average** (an 11-minute session, 30-second windows of heavy frames):
  - the CPU runs at 1785 MHz in handheld (the docked clock): +30 % against 1224 MHz; above 70 °C it goes back to the normal
    handheld clock on its own;
  - no sun shadows: +12-16 %; no water reflection render: +6 %;
  - the scene is drawn at 5/8 resolution and scaled up: +7.5 % against 3/4.
- **Fewer stutters and a faster start:** the shader caches are packed in one file each (the saved programs read in about
  3 s instead of about 90 s); the game's decompression runs natively (3.2 times faster, its own stutters -60 %); the port's
  small SD card writes are batched; only the most used saved programs are prepared at boot, which leaves ~150 MB more memory.
- **Cutscenes are no longer black** (their colour-grading 3D texture is supported).
- **Menus confirm with A, as on the Switch;** in play the buttons keep the 360's positions. "Xbox 360" in the game's text
  reads "Switch".
- **The right stick's vertical axis is not inverted.**
- **Saves of their own:** the game keeps its saves apart from the LEGO Star Wars port's (test builds shared its
  save data, so each game listed the other's saves); saves from those builds are moved over at the first launch.
- **The Load Game screen shows each save's date and time** in the Switch's time zone (it read 1/1/0 0:00).
- **Known issues:** one-frame texture pops and some visual glitches during play; a rare crash in the game's memory
  bookkeeping (seen once); stutters on first visits to a place. See the README.
