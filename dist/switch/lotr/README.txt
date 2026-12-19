LEGO The Lord of the Rings (Xbox 360) on the Nintendo Switch
=============================================================

A static recompilation of the Xbox 360 game for the Switch (it is not an emulator), on the renut_nx_ultimate_base: the
game's PowerPC code turned into native ARM64 code, and the Renut renderer on deko3d, the Switch's own graphics library.
Your own copy of the game is needed; nothing of the game is in this package except the recompiled code.

Requirements
------------
- A Switch that runs homebrew (custom firmware such as Atmosphere), with sphaira to make a HOME-menu forwarder.
- About 6.6 GB free on the SD card: the game's data (about 6 GB), the app and the compiled shaders.
- Your own copy of the Xbox 360 game, this release: LEGO The Lord of the Rings, Xbox 360, World release, one disc;
  title ID 5752081D, media ID 5AC0DB15. The game checks default.xex and the data files when it starts and says on
  screen if one is missing, cut short or damaged.

How to install
--------------
sdmc:/ is the root of your SD card. This package was made by the web installer
(g-brrzzn.github.io/lego-lord-of-the-rings-nx-installer) from your own disc: the game's shaders in it come from there.
1. Extract the zip to the root of the SD card: it makes sdmc:/switch/lotr/ (the program lotr.nro, the shaders and
   their cache, and, unless you left them out, the game's files in game_root/).
2. Make a forwarder in sphaira, so the game gets all four CPU cores: in sphaira's list of homebrew apps, highlight
   the game, press X, choose Install Forwarder, set CPU Cores to 4 and Address Space to 39-bit, then Create Forwarder.
   A forwarder made for an earlier version starts this one as it is.
3. Start the game from its new icon on the HOME menu. The first start writes sdmc:/switch/lotr/lotr.toml (your
   options).

The finished SD card:
  sdmc:/switch/lotr/lotr.nro            the program
  sdmc:/switch/lotr/lotr.toml           your options (written at the first start; delete it to get the defaults back)
  sdmc:/switch/lotr/deko3d_glsl.bin     the game's shaders, made from your disc by the installer
  sdmc:/switch/lotr/deko3d_shaders.bin  the shaders compiled for the Switch
  sdmc:/switch/lotr/game_root/          default.xex, GAME.DAT, GAME0.DAT ... GAME4.DAT
  sdmc:/switch/lotr/renut/              saves and settings the game keeps

Updating from 0.1.x or 0.2.0: with "Leave out the game's files" ticked in the installer, the game keeps reading
sdmc:/lotr/, the folder those versions used. With the files in the zip (game_root/), sdmc:/lotr/ is no longer read and
can be deleted. From 0.1.x, the first start copies the saves (the console's save storage, left unchanged) to
sdmc:/switch/lotr/renut/; env.txt's settings are not read any more (a language set with LSWTCS_LANGUAGE is
lotr_language in lotr.toml now, and the 1785 MHz CPU clock is off); sdmc:/lotr/env.txt, env-testing.txt, logs/ and
mesacache/ can be deleted. Uninstalling: delete sdmc:/switch/lotr/ (and sdmc:/lotr/, if used), and the forwarder.

Options (sdmc:/switch/lotr/lotr.toml)
-------------------------------------
Each option is explained in the file. The main ones:
- lotr_language: "auto" follows the Switch's system language (American English where the game has no text for it),
  or en-us, en-gb, fr, fr-ca, de, es, es-419, it, nl, da, pl, ru, pt-br. The game's text has those 13 languages; the
  cutscene voices exist in English, French, German and Latin American Spanish.
- Picture: handheld draws the 3D at 720 lines and lowers it (down to 450, scaled up with AMD FSR 1) only while the GPU
  needs more than a frame's time, so the game keeps its 30 frames/s; docked draws it at 720 lines (the Xbox 360's own)
  and scales it to the TV. banjo_renut_dynamic_resolution_handheld = false keeps 720 always.
- msaa_level (the game's 4x edge smoothing), frame_cap ("30", the Xbox 360's rate), lotr_shadows,
  lotr_camera_speed, button mapping per player ([input_p1], [input_p2]).
- lotr_cpu_mhz (off by default: the system's 1020 MHz; higher clocks run faster and warmer).
The game menu (hold A+B+X+Y+L+R) changes several of these while playing.

Controls
--------
The game shows Xbox 360 button icons. In menus A confirms and B goes back (as on the Switch); in play the buttons keep
the Xbox 360 pad's positions (the bottom button jumps). L + R + Minus cycles how the face buttons are read: this
automatic mode (the default), by position everywhere, or by letter everywhere; the screen names the mode for a
moment. Plus pauses (the 360's Start), Minus is the 360's Back. The right stick's vertical axis is not inverted. Player 2: press Plus on a second controller.

Known issues
------------
- Short stutters on the first visit to a place, while its shaders are prepared; they are kept on the card, so later
  visits are smoother. The very first start on a card is the slowest.
- A rare crash in the game's own data (an object list or its memory bookkeeping found damaged), seen once in the last
  test sessions; its cause is not known yet.
- In two-player split screen the frame rate can drop a little, depending on the place (each half is a whole scene
  drawn).
- Docked play was tested much less than handheld.

Reporting a problem
-------------------
1. Turn the logs on: add these two lines at the top of sdmc:/switch/lotr/lotr.toml:
     log_level = "info"
     log_file_writer = true
2. Play until the problem happens, then close the game from the HOME menu.
3. Zip the folder sdmc:/switch/lotr/logs/ (its rex/ folder holds rex_crash.log after a crash) and attach it to an
   issue on the project's GitHub page, with what you saw, where in the game, and handheld or docked.
4. Remove the two lines again: the logs take space on the card.
Never send the game's files, saves or keys.

Credits
-------
The renut_nx_ultimate_base and the ports it gathers (Renut's renderer by masterspike52, who permits its reuse in these
ports; banjo-nx and the other Xbox 360 ports listed in its README). The LEGO Star Wars: The Complete Saga Switch port
(lswtcs-nx), whose runtime the earlier LOTR builds used. GPL-3.0 where the sources are.
