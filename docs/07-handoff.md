# Handoff: where the work stands and where it goes next (4 December 2026, build 219)

For the next Claude session. Read `CLAUDE.md` and its reading list first; this file is the short "you are here". Update it
(not a new file) at each hand-over; the complete history stays in `progress-log.md`.

## Where it stands

- **Last commit:** build 219: state `i` (the EDRAM depth restore) in the default (`MPSHBIkwregdqnbmyz1i`); state `3` (the restore
  skips the stitched second tile's stale part; console to decide). Before it, build 218: state `2` (dead depth clears, ~0.1 ms),
  GPU bench variants and `LSWTCS_GPUBENCH_AFTER`, `tools/bench_report.py`.
- **Console speed (handheld, level, still view, frames/s):** gameplay 13 (216p): bmyz 14.2, bmyz1 18.6; **gameplay 14 (217p):
  bmyz1 18.0, bmyz147 18.8** (147 against 14: +5.1 %, 90 %: +0.7 to +9.4). **Docked: never measured** (gameplay 14's docked
  part was not run).
- **Who limits the handheld frame (gameplay 14):** GPU 46-47 ms a frame (44.1 with 7), main thread span 47 ms in 1, 43.7 in 14,
  41.7 in 147 (CPU ~43 ms in all). With 7 the GPU and the main thread are close: a further handheld gain needs both.
- **State 7 (memory 1600 MHz in handheld) is shown once (+5.1 %) but costs battery: asked Gabriel whether it goes in the
  default.** If yes: add `7` to the default string in `ab_cycle_tick` (gl_backend.cpp) with the measurement in the comment.
- **Gabriel launches from a sphaira forwarder with "CPU Cores: 4"** (process mask 0xF). Builds must keep working with mask 0x7
  (hbmenu); `4` falls back to 1 there.
- **Staged for Gabriel:** gameplay 16 with **220p** (`private/console/LEIA-ME.md`): handheld, 12 min, pad left alone; states
  `...1i37`, `...1i375`, `...1i3754` every 15 s; one capture of 1i375; [GLSPAN] on; no bench; optional docked session.

## Open threads (check these first)

- **Build 220 is built and gameplay 16 is staged (progress log, last two sections):** 7 and 3 in the default; state 5 (the arena
  copy on a helper thread while the frame is planned) against the default; [GLSPAN] on. When its logs arrive: `ab_windows.py
  --base MPSHBIkwregdqnbmyz1i37` from the script's end (no bench now, the whole still view counts), `[GLSPAN]` idle gap per state,
  `[GLPROF]` upload/plan per state, `[ARENACOPY]`, the 1i375 capture's picture; a docked session, if any, for 4.
- **The driver crash is located** (side session, branch `claude/elated-knuth-be1637`, commit 2e0a917, not merged: Gabriel decides):
  Mesa's old shader code segment re-acquired from the 3D bufctx TEXT entry after a resize; `LSWTCS_TEXTKEEP=1` removed it in 3 of 3
  forced emulator runs. Emulator run 349 (build 220) hit the same signature in the menus.

- **Waiting on Gabriel:** gameplay 16; whether to merge the crash fix branch (below).
- **The driver crash (open problem 3)** came back in gameplay 14 session 1 (131 s, level load): `nouveau_bo_del` with a NULL
  device <- `pushbuf_flush` <- `arena_fence`. 2 of ~15 console sessions. Not located (TCS's `reviews/BO_OWNERSHIP_REVIEW.md`).
- **Where his logs land:** he copies `sdmc:/lotr/logs/<date>` to `private/logs/<date>`, sometimes `glprogs2` beside it; find the
  newest with `ls -t private/logs`. A `crash.log`, if any, comes beside it. Move them into `private/runs/...` before analysing
  (a shell whose cwd is inside the folder blocks the move).
- **State 3's question:** on the console, rows 512-720 of the restored depth read 0.997 with the stale part (gameplay 14); in the
  emulator, skipping the part leaves them 0 (run 340). Gameplay 15's `[GLDUMPZ] draw ... 5E91DF66` lines in 1i3's capture
  answer it: (640,600) near the G-buffer's value = state 3 right, put it in the default; 0 = the composite lacks the second
  tile there too (look at `stitch_row` / the region's composition in gl_rt.inc).

## Gotchas met in this stretch

- `quick_test.py --states` applies only to `perf`; for `play` pass `--env LSWTCS_ABSTATES=... --env LSWTCS_ABCYCLE=8`.
- `emu_run.py` stops at the script's `done`: `LSWTCS_SHOTSTATES` needs `LSWTCS_SHOTSTATES_ANYTIME=1` in emulator tests, and
  `LSWTCS_GPUBENCH_AFTER` never opens there.
- `hitch_report.py` takes the `stdout.log` path, not the folder; `hwprof_report.py --state` needs the full state name;
  `state_metrics.py` takes the run folder and `--from-replay`.
- Start `ab_windows.py --from` at the script's end (`[SCRIPT] done in N s`): the still view is load-matched.
- The emulator's process mask is 0x7 and its mode is fixed: states `4` and `7` can only be checked on the console.
- The console's build is the PGO one in `build/switch-pgo3`; rebuild it after any source change before staging.
- A `[GLGPU]` stamp holds everything since the previous stamp (recipes 22, 24): price a GPU cut from its own passes over many
  replays, or with the GPU bench.
- addr2line is `/c/devkitPro/msys2/opt/devkitpro/devkitA64/bin/aarch64-none-elf-addr2line.exe`.
- Edits with backslashes in C strings: the Edit tool, never a Bash heredoc.

## When gameplay 15's logs arrive

Archive first (`private/runs/console-gameplay15-build219p`, ELF hardlink from `private/console/keep/`, `compact /c /s:<dir>
/exe:lzx /q`). Then, in order:
1. The parts: `# mode` lines, `[SCRIPT] done in N s`, `[SHOTSTATE]` lines (1i and 1i3), the first `[GLGPU] ... BENCH` replay.
2. `python tools/ab_windows.py <run> --mode handheld --from <script end> --to <first bench round's t> --skip-gaps 1.0 --base
   MPSHBIkwregdqnbmyz1i`: `1i7` (7 a second time), `1i4`, `1i3` (should be neutral). Docked, if he ran a docked session: `1i4`.
3. `[GLDUMPZ] draw ... 5E91DF66` of both captures, points (640,600) and (200,600) against the G-buffer's (`[GLDUMPZ] resolve of
   depth 1536`); `tools/sharpness.py` on `end_present_*` and the far blur dumps; look at both pictures' bottom rows.
4. `python tools/bench_report.py <stdout.log>` (and `--state` per state): each change's GPU ms against the plain frame. Rank the
   handheld GPU's work: resolves, copies, clears, pixel shaders, textures, vertices.
5. `tools/state_metrics.py <run> --from-replay N`, `[CHAIN]`, `[THREADCPU]` (recipe 21), placement, hitches.

## Ranked next ideas

Handheld (GPU 44-47 ms a level frame; the main thread's span ~42-47 ms right behind it):
1. **Price the handheld GPU's work per item with the GPU bench first** (staged in gameplay 15, 300 s after the script, every 20
   s): resolves off, resolve copies off, copies with a clear after off, dead clears off, clear rectangles off, trivial pixel shaders, textures unbound, pixels off.
   `python tools/bench_report.py <stdout.log>`. Then cut the largest. Suspects from `[GLPASS]` (unpriced): the two 1280x720
   k_8_8_8_8 resolves at 1.63 ms each (passes 52 and 54; the composite 1B9B267C and far blur 5E91DF66 draws before them read
   0.04-0.08 ms, so their cost may sit in the resolve's stamp), the shadow passes' clears (1.45 + 0.42 + 0.43 ms; pass 19 is the
   unconverted 6-vertex clear #2186 right before clear #2187 on the same depth target, so one of them may be redundant), the
   G-buffer resolves' colour clears (`clr c1` on #821-823 and #1420-1422). The frame's list: `python tools/capture_passes.py
   <stdout.log> --capture N`. State 2 (dead depth clears) is built: ~0.1 ms, not worth a window on its own.
2. **State 7 (memory 1600 MHz):** +5.1 % in gameplay 14 (shown once); in the default only if Gabriel says yes (battery).
3. **PS 4AC0A42C, 4.2-4.6 ms for one additive draw** (128 triangles over the screen): a lower-resolution pass would be a visual
   change (ask Gabriel).
4. Internal resolution in handheld (a scaled 1280x720 target) is the blunt fallback: a quality trade, Gabriel's call.

Docked / CPU (main thread ~43 ms of CPU a frame; docked is likely bound by it):
5. **State 4 in the default** if a docked session shows a gain (gameplay 14's docked part was not run; handheld neutral twice).
6. **The walk under the game's D3D critical section 83010AB4** (main waits on it 53 %): shorten the walk (hwprof `ring`,
   recipe 17). The async walker was worse (run 232).
7. **Core 3 for host threads:** `LSWTCS_CORE3=1` moves the XMA worker, file writer and log writer there; untested with the
   forwarder.
8. Main thread's own CPU (42.8 ms): hwprof per function in state 1 (recipe 17), the stretched triangles (VS 949E25BE, 2x
   over-read from the memexport copy), state `j` (job workers free; failed in runs 274/282/283).

## How to build and check

- Emulator build: `/c/devkitPro/msys2/usr/bin/bash.exe -lc 'cd /c/path/to/lotr360-nx && sh tools/build_switch.sh lotr_nro'`
  (plain `sh` fails on a CMakeCache path mismatch). Never renormalise line endings (25-minute GameCode rebuild).
- PGO console build: in `build/switch-pgo3`, set `-DLSW_NACP_VERSION=0.0.1-rNNNp` with devkitPro's cmake, then
  `LSW_BUILD_DIR=build/switch-pgo3 sh tools/build_switch.sh lotr_nro` through the same bash.
- Emulator check: `python tools/quick_test.py play --secs 45 --env LSWTCS_ABSTATES=A,B --env LSWTCS_ABCYCLE=8` (~5-7 min).
  `docs/05-test-toolbox.md`.
- Stage: copy the last `private/console/stage-pgoNNN.json`, edit name and play text, `python tools/stage_console.py
  private/console/stage-pgoNNN.json rNNNp`; hash the `sd/` files into `LEIA-ME.md`; keep the old read-me in `keep/`.

## Rules that bite (full list in CLAUDE.md)

- Commit locally; never push, install or contact anything without Gabriel's OK.
- Emulator fps are not console fps; claim a console gain only when the 90 % interval clears 0.
- Each new default keeps an off switch; measured defaults are not "pending decisions".
- Backslashes in edits: Write/Edit tools or a script file, never a Bash heredoc.
- Never shorten `progress-log.md`; new analysis moves go to `06-analysis-recipes.md`.
- At most 2 compile jobs.
- Price a GPU cut from its own passes over all logged replays (recipe 24) before building it.
