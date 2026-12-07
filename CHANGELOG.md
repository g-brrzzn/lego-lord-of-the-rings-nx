# Changelog

## 0.1.0 (December 2026): first public test release

Everything was measured on a real Switch (handheld); the sessions are in [docs/progress-log.md](docs/progress-log.md).

- **Plays** the Prologue and the open world, with sound, saves and two-player local co-op. Most story levels are untested.
- **Speed, handheld, open world standing still: about 21 frames/s** (not 30):
  - the CPU runs at 1785 MHz in handheld (the docked clock): +30 % against 1224 MHz;
  - no sun shadows: +16 %;
  - no water reflection render: +6 %;
  - the scene is drawn at 3/4 resolution and scaled up.
  Above 70 °C the CPU goes back to the normal handheld clock on its own.
- **The right stick's vertical axis is not inverted.**
- **Known issues:** below 30 frames/s; memory can run out in long sessions; one test session showed large broken triangles
  after the open world loaded; some cutscenes black; foliage jagged. See the README.
