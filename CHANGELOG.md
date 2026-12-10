# Changelog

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
