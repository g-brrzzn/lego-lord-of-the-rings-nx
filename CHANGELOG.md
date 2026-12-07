# Changelog

## 0.1.0 (December 2026): first public test release

Everything was measured on a real Switch (handheld); the sessions are in [docs/progress-log.md](docs/progress-log.md).

- **Plays** the Prologue and the open world, with sound, saves and two-player local co-op. Most story levels are untested.
- **Speed, handheld, a 14-minute play session: about 28 frames/s in the open world, about 35 in a story level** (not 30
  in the open world):
  - the CPU runs at 1785 MHz in handheld (the docked clock): +30 % against 1224 MHz;
  - no sun shadows: +16 %;
  - no water reflection render: +6 %;
  - the scene is drawn at 3/4 resolution and scaled up.
  Above 70 °C the CPU goes back to the normal handheld clock on its own.
- **The right stick's vertical axis is not inverted.**
- **Cutscenes no longer go black:** their colour-grading table is a 3D texture, which the port used to refuse.
- **Likely fix for the triangles fanning from the screen centre:** GPU memory copies are no longer dropped with the skipped
  shadow and reflection passes (none seen in the two sessions since).
- **Known issues:** not 30 frames/s in the open world; a long session can close the game (the latest test session closed
  after 14 minutes, while loading textures); some visual glitches; foliage jagged. See the README.
