# Test toolbox (emulator)

1 December 2026. Short test kinds, used when a question needs them, not as a routine.
**Rule: pick the shortest kind that answers the question.** The long scripted route and console sessions stay for what only
they can answer (console speed, the real picture end to end, long sessions).

## Kinds: `python tools/quick_test.py <kind>`

| Kind | Answers | Wall time (measured) | Reports |
|---|---|---|---|
| `boot` | Does it start, through the intro load? | ~1-1.5 min (200 frames in 13 s of script) | result, crash lines |
| `level` | Does it reach the Prologue level? How long? | about `picture` minus 15 s | time and frame of the level, crash lines |
| `picture` | How does the level's picture look after a change? | ~290 s (level at ~195 s; 60 s of CPU copies) | the composite's output (`dumpps_*_1B9B267C.png`, whole picture), `post_*` scene and blur-map pictures, `[POSTALPHA]`, `[POSTCONST]` |
| `play` | Does play crash? Does the sound keep going? | 265 s with `--secs 30` | result, `[XAWAIT]`, `[GAMEOOM]`, `[XACREDIT]` |
| `perf --states A,B` | Is state B faster than A (relative)? | 347 s with `--secs 60`, 417 s with `--secs 120` (2 states) | per state: swap-to-swap p50, guest CPU ms per replay, ns per guest call (the first window after the level, still the load, left out) |

**One emulator run at a time, across all sessions** (4 December 2026): every run, side sessions and worktrees included, uses
the main checkout's emulated card (`private/emu/ryubing-1.3.3/portable/sdcard`): one `env.txt`, one logs folder, one save. A
second run started beside another hung at boot (`[SAVEFS] native save mount ... failed: 0xE02`, then only `[LOTRWAIT]`), and
`emu_run.py` can collect the other run's log folder. Check `tasklist | grep -i ryujinx` first; after a run, check that its
stdout carries a line only your build or env prints.

Common options: `--env KEY=VALUE` (repeatable), `--nro`, `--timeout`, `--system-language NAME` (build 280: the emulated
Switch's language, Ryubing's names such as `French`, `CanadianFrench`, `BrazilianPortuguese`; headless Ryubing ignores
`Config.json`'s `system_language`). `picture --dumpps H,H` dumps other pixel shaders'
outputs (16-hex keys from `[GLDRAWCAP]`); `perf --secs N --cycle S` sets the still view's length and the state windows.
`--leveldraws N` (build 248, default 3000): the draws a frame that mean "in the level". Use 2000 when a state skips draws (the
shadow letters `"` and `\`: the level draws ~2,500 there); with 3000 the script kept pressing Start into the pause menu (run 437).

What each does:
- Writes its script to `tests/scripts/_quick_<kind>.txt` (generated, not in Git) and runs `tools/emu_run.py` with
  `profiles/lotr-quick.env`: the runtime's defaults, the scripted pad, only the cheap logs.
- To the level: Start, A and Y in turn every 2 s from frame 150 until the frames draw 3000+ for 8 s from load episode 18 on
  (`waitdraws ... LOADS=18`). The level comes in 200-272 s; the route's timing varies with where the presses land.
- Output in `private/emu-runs/<time>-_quick_<kind>-<result>/`; the summary is printed after `emu_run`'s own.

## The pieces, for other tests

- **`resolvecpu on|off`** (script step) and **`LSWTCS_GLRESOLVECPU=N`** (from replay N; 1 = all): resolves through the CPU.
  On Ryubing, GPU-side reads of render targets are stale and cropped (open problem 2), so post-processing is wrong there
  without it. In the level it runs about 1 frame/s, so `picture` turns it on only once in the level and waits `--warm` s
  (default 60) before the capture: with 5 s (5 frames) the composite read copies not yet redone and came out as noise, and
  with 30 s still in 3 of 5 runs (365-369; mean neighbour difference ~10 against <1 for a whole picture). The
  final shot (`shot_*`) is still cropped; the composite's dump is whole.
- **`waitdraws ... LOADS=K`** (script): the draw condition counts only from load episode K on.
- **`abtoggle`** (script step): the L + R + left-stick toggle, for an A/B of one view (with `LSWTCS_ABTOGGLE`).
- **`LSWTCS_SHOTSTATES=STATE,...`** (build 217): one capture per listed A/B state and operation mode, `LSWTCS_SHOTSTATES_S` s
  (default 7) into its window, once the script is over. `emu_run.py` stops at the script's end, so emulator tests add
  `LSWTCS_SHOTSTATES_ANYTIME=1` (captures while the script runs).
- **`LSWTCS_GLDEADCLEAR=2`** (build 218): state 2's dead depth clears skipped on capture frames too, for a picture test of the
  skip (run 337); `[DEADCLEAR]` counts them per window.
- **`LSWTCS_GPUBENCH=N`** (from TCS; build 218 added "dead clears off" and "clear rectangles off"): every N s, one 1300+ record
  frame drawn again once per change, GPU-timed (`[GLGPU] ... BENCH <change>`); `python tools/bench_report.py <stdout.log>`.
  Emulator GPU times mean nothing: there it only checks that the bench runs (run 339). Each round holds the game ~1 s on the
  console. `LSWTCS_GPUBENCH_AFTER=S`: rounds only once the script has been over for S s (never in `emu_run.py` tests).
- **`LSWTCS_GLDUMPPS=hash,...`**: colour 0 after the first 2 draws of those pixel shaders on capture frames. Prefer it to
  `LSWTCS_GLDUMPAT` (draw indices), which shift between runs (runs 239-240).
- `[POSTCONST]`, `[POSTALPHA]`, `post_*_rgb/_a.png`: on capture frames (docs/progress-log.md, build 188).
- **`LSWTCS_DIRTYVERIFY=1`** with state `b` (build 189): every page the write marks call clean is still hashed and compared;
  each `[DIRTYMISS]` names a page some writer changed without marking it. Every kind's summary prints them; add
  `--env LSWTCS_GPUPROFLOG=1` for the `[GPUPAGES]` lines (pages hashed and skipped per frame). Run 243: `play` with both, 0 misses.

## Not available

- **Save states:** Ryubing has none. A snapshot of the guest (memory, threads, GPU) is a project of its own.
- **Fixed frame time** (`LSWTCS_FIXEDDT`): hooks TCS's frame timer address; LOTR's is not found yet, so scripts wait in
  real time.
- Console speed and the final picture end to end: console sessions (CLAUDE.md).

## Adding a kind

In `tools/quick_test.py`: a branch in `script_for` (start from `TO_LEVEL` for the level), its timeout, and its lines in the
summary. Keep it under ~8 minutes, or it is not a quick test.

## Stutters (1 December 2026, build 197)

- **`LSWTCS_HITCHMS=N`** (gl_backend.cpp, default 0 = off): a replay N ms or more, and 1.8 times the running normal interval or
  more, after the previous one prints `[HITCH]`: game frame and swap interval, this replay's time and its largest [GLPROF]
  parts, GPU wait, program hold, file bytes read, and each thread's CPU over the interval (hw_profiler.cpp
  `lsw_thread_cpu_interval`; empty unless hwprof threads are registered). Up to 600 lines; `[HITCHSUM]` every 60 s.
- **`python tools/hitch_report.py <stdout.log> [--state S]`**: the hitches grouped by likely cause (render part, program hold,
  GPU wait, file load, a thread's CPU, waiting), with total time and the worst replays.
- **`LSWTCS_HWPROF_STALLMS=N`** (console): hwprof samples taken while the frame is N ms late go to band 3
  (`tools/hwprof_report.py --band 3`): where each thread is during the stutters.
- **Do not run `LSWTCS_HWPROF` in the emulator:** run 269 (build 197 with HWPROF=2) stopped drawing at replay 525 (menu, 15 s)
  and never reached the level; the same build without it (run 270) played normally. On the console it has run since
  gameplay 2.
- **`LSWTCS_NEWPLAYER=1` / `=2`** (build 262 / 270): the shader caches, program list and bopool in `sdmc:/lotr/newplayer`,
  emptied at start (`=1`, a first session) or kept (`=2`, a second session over what the first saved). The real caches are not
  touched. Through `emu_run.py --env` (quick_test passes `--env` too). Recipe 60 for a cache format change.
