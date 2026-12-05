# Handoff: where the work stands and where it goes next (5 December 2026, build 223)

For the next Claude session. Read `CLAUDE.md` and its reading list first; this file is the short "you are here". Update it
(not a new file) at each hand-over; the complete history stays in `progress-log.md`.

## Where it stands

- **Last commit:** build 223 (progress log's last section): A1, the internal resolution scale (states `8` 7/8, `6` 3/4, `9` 5/8,
  `LSWTCS_RESSCALE`; emulator: the 75 % picture whole, ~30 scale changes in play without a crash or GL error), and C1, the
  main thread's frame timers (`LSWTCS_TICKPROF=1`, root sub_8277D1D8, ~100 % of main's wall time; emulator: 82769148 ~45 % and
  82495BA8 ~40 % of main's CPU). Default states `MPSHBIkwregdqnbmyz1i375` (5 in, first built here).
- **Console speed (handheld, level, still view, frames/s):** gameplay 13 (216p): bmyz 14.2, bmyz1 18.6; **gameplay 14 (217p):
  bmyz1 18.0, bmyz147 18.8** (147 against 14: +5.1 %, 90 %: +0.7 to +9.4). **Docked: never measured** (gameplay 14's docked
  part was not run).
- **Who limits the handheld frame (gameplay 14):** GPU 46-47 ms a frame (44.1 with 7), main thread span 47 ms in 1, 43.7 in 14,
  41.7 in 147 (CPU ~43 ms in all). With 7 the GPU and the main thread are close: a further handheld gain needs both.
- **State 7 (memory 1600 MHz in handheld) is in the default since build 220** (shown twice: +5.1 %, +8.2 %); it costs some
  battery, and Gabriel was told he can ask for it off (`LSWTCS_ABSTATES=MPSHBIkwregdqnbmyz1i3`).
- **Main thread's lock wait (gameplay 15, state 7):** ~8.7 ms a frame on CS 83010AB4, while its holder (sched 7) sits ~7.4 ms a
  frame in VdSwap's one-frame-in-flight hold: in handheld that wait is the GPU bound, not CPU to cut (recipe 27).
- **Gabriel launches from a sphaira forwarder with "CPU Cores: 4"** (process mask 0xF). Builds must keep working with mask 0x7
  (hbmenu); `4` falls back to 1 there.
- **Gameplay 16 analysed:** 5 +2.7 % from 300 s (shown; +0.9 % from the script's end, not load-matched), GPU idle gap 3.2 -> 0.5
  ms; handheld GPU now busy ~44 of ~46.5 ms. 5 is in the default (first built in 223). One clean session with TEXTKEEP. Captures still show the old stretched
  triangles; Gabriel also saw shadows change size (not looked at).
- **Staged for Gabriel: gameplay 18** (`private/console/LEIA-ME.md`, build **223p**, handheld, 4-core forwarder, 12 min, pad left
  alone): states `...1i375` (full), `...1i3758`, `...1i3756`, `...1i3759` every 15 s, one capture of each, [GLSPAN], [TICKPROF],
  TEXTKEEP on. Gameplay 17 (docked, 221p) was not run (he could not dock on 5 December): docked is still unmeasured.

## Open threads (check these first)

- **Gameplay 18 (A1 + C1) is staged:** analyse it with the steps below ("When gameplay 18's logs arrive"). Risks to look for: a
  `GL_OUT_OF_MEMORY` or a hang at a scale change (the change holds up to ~64 MB beyond the larger footprint; the console heap had
  225-336 MB free in gameplay 16's level), a wrong picture in a scaled state (the captures), the hitch at each change.
- **C1's next list:** the CPU under 82769148 and 82495BA8 is reached through function pointers that `tools/tick_tree.py` does not
  follow; find their indirect targets (a call census inside them, or console hwprof chains) and time those next.
- **Side session `locate-the-stretched-blu`** (branch `claude/kind-elbakyan-871bfa`) stopped at its 5-hour usage limit on 5
  December; its emulator runs collided with this session's (docs/05). Not merged; ask Gabriel before merging anything.

- **The driver crash is located** (side session, branch `claude/elated-knuth-be1637`, commit 2e0a917, merged into main for build 221):
  Mesa's old shader code segment re-acquired from the 3D bufctx TEXT entry after a resize; `LSWTCS_TEXTKEEP=1` removed it in 3 of 3
  forced emulator runs. Emulator run 349 (build 220) hit the same signature in the menus.

- **Waiting on Gabriel:** gameplay 18 (handheld, 223p); a docked session some day (never measured). Idea 2b (higher GPU clock) is
  dropped: no clock above 460.8 MHz in handheld. Check every log for `[BOSTALE] armed: mode 4` and any crash (TEXTKEEP).
- **The driver crash (open problem 3)** came back in gameplay 14 session 1 (131 s, level load): `nouveau_bo_del` with a NULL
  device <- `pushbuf_flush` <- `arena_fence`. 2 of ~15 console sessions. **Located 4 December (runs 342-348, progress log
  "Open problem 3 located"):** Mesa's old shader code segment, freed by a submit inside a draw's validation after a code-segment
  resize and taken back from the 3D bufctx's TEXT entry. Candidate fix `LSWTCS_TEXTKEEP=1` (merged into main for build 221, on in gameplay 16's profile; off by default in code; emulator: 0 of 3 forced
  windows crash); the proper fix is a Mesa edit (TCS side). Diagnostics: `LSWTCS_BOSTALE=1` (`=2` forces the window).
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

## When gameplay 18's logs arrive (build 223p, handheld)

Archive first (`private/runs/console-gameplay18-build223p`, ELF hardlink from `private/console/keep/lotr-build223p-r223p.elf`,
`compact /c /s:<dir> /exe:lzx /q`). Then, in order:
1. The parts: `# mode` lines (handheld only expected), `[SCRIPT] done in N s`, the `[SHOTSTATE]` captures (four: 1i375, 1i3758,
   1i3756, 1i3759), `[RESSCALE]` lines (one per state change; CPU ms, MB in targets), any GL error or `GL_OUT_OF_MEMORY`.
2. `python tools/ab_windows.py <run> --mode handheld --skip-gaps 1.0 --base MPSHBIkwregdqnbmyz1i375` from the script's end and
   from 300 s (recipe 28): frames/s per scale. Each window starts with a scale change (a hitch of tens of ms): every state has one.
3. `[GLSPAN]` per state (draws..present, idle gap): the GPU ms a frame per scale, against the plan's estimates (docs/08 A1: 7/8
   ~38, 3/4 ~31, 5/8 ~27 ms, unverified). `[THREADCPU]` per state: main and the turn should not change with the scale.
4. The four captures side by side for Gabriel (send them): he picks the lowest acceptable scale; that is A2's floor.
5. `[TICKPROF]` windows (C1): root sub_8277D1D8 (the main thread's whole frame; "% of the window in the root" should read ~100),
   its wall and CPU ms a frame, then the tree: rank the first-level parts by CPU ms. Emulator run 357: 82769148 (~45 % of main's
   CPU) and 82496408 > 82495BA8 (~40 %), the update 824662C8 small (its wall is mostly the tick's D3D lock wait 824E5FB0, recipe 27,
   and 824EB288's sleep-poll for the render thread). Compare the root's CPU with `[THREADCPU]` main (~38 ms a frame in gameplay 16).
   The work under 82769148 and 82495BA8 is reached through function pointers, untimed now: the next timer list comes from their
   indirect targets (a call census inside them, or hwprof `--chains` from the console) before any cut.
6. Then decide: the scale for the default (Gabriel's call on the picture), A2's levels, and which main-thread part B/C cuts first.

## Ranked next ideas

**Gabriel's goal (4 December): 30 frames/s stable in handheld, GPU at most 460.8 MHz (no higher clock: idea 2b is dropped).**
The plan with the budget per chain and the order is `docs/08-plan-30fps-handheld.md`; it supersedes the order below.

Handheld (GPU 44-47 ms a level frame; the main thread's span ~42-47 ms right behind it):
1. **Price the handheld GPU's work per item with the GPU bench first** (staged in gameplay 15, 300 s after the script, every 20
   s): resolves off, resolve copies off, copies with a clear after off, dead clears off, clear rectangles off, trivial pixel shaders, textures unbound, pixels off.
   `python tools/bench_report.py <stdout.log>`. Then cut the largest. Suspects from `[GLPASS]` (unpriced): the two 1280x720
   k_8_8_8_8 resolves at 1.63 ms each (passes 52 and 54; the composite 1B9B267C and far blur 5E91DF66 draws before them read
   0.04-0.08 ms, so their cost may sit in the resolve's stamp), the shadow passes' clears (1.45 + 0.42 + 0.43 ms; pass 19 is the
   unconverted 6-vertex clear #2186 right before clear #2187 on the same depth target, so one of them may be redundant), the
   G-buffer resolves' colour clears (`clr c1` on #821-823 and #1420-1422). The frame's list: `python tools/capture_passes.py
   <stdout.log> --capture N`. State 2 (dead depth clears) is built: ~0.1 ms, not worth a window on its own.
2. **Two frames in flight (`LSWTCS_GLPIPE=1`), never tried in LOTR:** the render thread would plan frame N+1 while the GPU draws
   frame N (TCS hardware: median 39.7 -> 35.8 ms, p90 unchanged, one frame of input latency noticed). A latency trade: ask Gabriel
   once gameplay 16's `[GLSPAN]` shows how long the GPU idles; check it in the emulator with state 5 off first (both touch the upload).
2b. **GPU clock in handheld (ask Gabriel first):** the handheld GPU is the ceiling (~44 ms of work, idle ~0.5 ms with 5).
   Configuration 0x9222000B (CPU 1020, GPU 768, memory 1600 MHz) instead of 0x92220007 (GPU 460.8) as a new A/B state, the
   clock read back by `[CLOCK]`: more battery and heat, his device, his call. Whether apm accepts it in handheld is unverified.
3. **PS 4AC0A42C, 4.2-4.6 ms for one additive draw** (128 triangles over the screen): a lower-resolution pass would be a visual
   change (ask Gabriel).
4. Internal resolution in handheld: built as A1 (build 223), measured in gameplay 18; the floor is Gabriel's call on the captures.

Docked / CPU (main thread ~43 ms of CPU a frame; docked is likely bound by it):
5. **State 4 in the default** if a docked session shows a gain (gameplay 14's docked part was not run; handheld neutral twice).
6. **The walk's CPU on the turn** (docked): sched 1 ~85 % walk/record, sched 7 ~1/3; the turn ~80 % busy in handheld (estimate).
   Lines from gameplay 15 (share of sched 1's turn samples): `put_block`'s compare 5.3 % and copy 5.7 % (lsw_gpu_frame.h:159/164;
   more blocks matched by `cb_token` would skip both), the record's zero fill at `emplace_back` 4.7 % (kernel_stubs.cpp:7303;
   zero only the fields not always written), pad 1.8 %, get_shader's compare 1.8 %, pm4_extract_ib ~20 %. In handheld main's wait
   on CS 83010AB4 is mostly VdSwap's hold (recipe 27), so this is for docked. The async walker was worse (run 232).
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
  `docs/05-test-toolbox.md`. One emulator run at a time across sessions (check `tasklist | grep -i ryujinx` first).
- Timers: regenerate the wrappers with `python tools/gen_fn_counts.py 82480000 82640000 82CA8000 82CAE000 --timed
  tools/tick_prof_fns.txt` after changing the list (`tools/tick_tree.py --fn <root> --levels 3`; the root keeps id 0).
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
