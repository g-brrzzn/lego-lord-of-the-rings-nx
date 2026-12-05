# Handoff: where the work stands and where it goes next (5 December 2026, build 225, gameplay 19 staged)

For the next Claude session. Read `CLAUDE.md` and its reading list first; this file is the short "you are here". Update it
(not a new file) at each hand-over; the complete history stays in `progress-log.md`.

## Where it stands

- **Last commit:** build 225 (progress log's last section): the stretched-triangle side session merged (Gabriel's OK); its fix
  (draws run the VS microcode copied at its IM_LOAD) is the A/B letter `0` or `LSWTCS_VSIMEM=1`, off by default; emulator run
  380: over-read frames 197 in base windows against 3 in `0` windows, 0 crash lines. Build 224 before it: the main-thread timers as a calling-context tree, seven levels below
  the root sub_8277D1D8, ~560 functions, ~0.75 MB, A/B letter `V` (or `LSWTCS_TICKPROF=1`), read with `tools/tick_paths.py`;
  `free_report` reads the clock once every 256 calls (`LSWTCS_FREEREPORT_EVERY=1` = old). Emulator run 379: tree whole, 0 crash
  lines. Build 224a before it: A1's viewport edges round as `sc_map` (the band; `LSWTCS_RESVPTRUNC=1` = old). Build 223: A1
  (states `8` 7/8, `6` 3/4, `9` 5/8, `LSWTCS_RESSCALE`) and C1. Default states `MPSHBIkwregdqnbmyz1i375`.
- **Gameplay 18 (223p, handheld) answered A1 and C1:** GPU draws..present 43.1 ms full, 36.2 at 7/8, 30.6 at 3/4, 26.0 at 5/8;
  frames/s 19.9 -> 20.8 / 21.0 / ~21-22 (+4-6 %, shown for 7/8 and 3/4): the GPU idles 10-20 ms and **the main thread holds the
  frame** (48-52 ms wall, ~42 CPU; 82769148 CPU ~20.6 ms and 82495BA8 ~20.5, ~95 % of it, at every scale). The turn (sched 7 ~25
  + sched 1 ~13 ms, one at a time) is right behind. One `GL_OUT_OF_MEMORY` after a scale change (heap top block 2 MB).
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
- **Gameplay 19 staged (225p, handheld, 15 min, `private/console/LEIA-ME.md`):** states `...1i375`, `...1i375V` (timers),
  `...1i3750` (the triangle fix), `...1i3758` (7/8: the band) every 15 s, `LSWTCS_TICKPROF=0`; captures of 1i375, 1i3750, 1i3758. Gameplay 17 (docked, 221p) was never run:
  docked is still unmeasured.

## Open threads (check these first)

- **Waiting on Gabriel (asked 5 December):** the lowest acceptable scale from the captures (`private/console/gameplay18-capturas/`:
  full from gameplay 16, 7/8, 3/4, 5/8; the band in two of them is fixed in 224a), and whether gameplay 18 was closed at ~8.3 min
  (log ends at 500.5 s, right after the 31st scale change, no crash.log) or froze.
- **C1's tree (build 224):** gameplay 19's `V` windows give the console's tree: `python tools/tick_paths.py <stdout.log>
  --from-line <script's end> --tag <V's tag>` (`--self-top`: where the own time sits). Leads from emulator run 379 (emulator ms):
  82811780 (a linked-list walk under 82495BA8 > 82762898 > 82812DF8 > 828126A8) ~4 ms of own time in one call a frame; 825C2D40
  2.3 (x7, under 825D7130 > 827D0C78); under 82769148: 82812FF8 3.7 (827F5160 x1,522 a frame), 8260F198 2.6, 825F6540 2.4. The
  cut (C2) is a native version of the heaviest walk, or skipping work, once the console confirms which.
- **A2 (adaptive) without reallocation:** a change costs 200-340 ms on the console and fragments the heap (docs/08 A2's design:
  full-size storage, draw into the scaled part, samplers see only that part; needs a sample-width twin of the Mesa edit).
- **TICKPROF's cost:** main 43.4 ms a replay in gameplay 18 against 40.4 in gameplay 16 (~+5 % per guest call, cross-session,
  not shown); build 224's timers are cheaper per call but time ~20,000 calls a frame (emulator). Gameplay 19 prices them
  (`...1i375V` against `...1i375`). Keep them to a letter in sessions that measure frames/s.
- **The stretched triangles (side session `locate-the-stretched-blu`, merged into main for build 225):** the walk read a VS slot
  D3D re-patched after its IM_LOAD; the fix gives draws the IM_LOAD's copy (letter `0`). Gameplay 19 answers on the console: the
  `[VSIMEM]` count in `0` windows (draws the fix changed), the captures, and its cost (`...1i3750` against `...1i375`); if it holds,
  put `0` in the default (with `LSWTCS_VSIMEM` kept as the switch). `tools/vfbounds_states.py`; recipe 32.

- **The driver crash is located** (side session, branch `claude/elated-knuth-be1637`, commit 2e0a917, merged into main for build 221):
  Mesa's old shader code segment re-acquired from the 3D bufctx TEXT entry after a resize; `LSWTCS_TEXTKEEP=1` removed it in 3 of 3
  forced emulator runs. Emulator run 349 (build 220) hit the same signature in the menus.

- **Also waiting on Gabriel:** a docked session some day (never measured). Idea 2b (higher GPU clock) is dropped: no clock above
  460.8 MHz in handheld. Check every log for `[BOSTALE] armed: mode 4` and any crash (TEXTKEEP; gameplays 16 and 18 clean).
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

## Next (after gameplay 19)

1. **Gabriel's answers** (scale floor; closed or froze). With a scale chosen, put its letter in the default (each with its off
   switch) only if a console A/B shows it; gameplay 18 shows 7/8 +4.4 % and 3/4 +5.7 % (both 90 % intervals clear 0).
2. **Gameplay 19's analysis:** `tools/tick_paths.py` on the `V` windows (the console's tree; Open threads), `ab_windows.py` for
   `...1i375V` and `...1i3750` against `...1i375` (the timers' and the triangle fix's cost), `tools/vfbounds_states.py` (the fix's
   counter), `tools/edge_rows.py` on the 7/8 capture (the band), and the usual `span_states.py` / `tick_states.py` (recipe 30).
3. **CPU (C2) from the console's tree:** a native version of the heaviest walk (82811780 leads in the emulator) or skipping work,
   each as a letter; B1 (the turn's walk and record: `put_block` matches, the record's zero fill at `emplace_back`, 76 % of the
   turn threads' memset in gameplay 18) as letters; B3 (PGO retrain); the FNCOUNT and timed wrappers' cost when off.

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

- Emulator build: `/c/devkitPro/msys2/usr/bin/bash.exe -lc 'cd <repo root, as a /c/... path> && sh tools/build_switch.sh lotr_nro'`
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

- Commit, then push `main` (since 5 December; check the diff for game data and personal paths; never force, never side
  branches). Nothing installed or contacted without Gabriel's OK.
- Emulator fps are not console fps; claim a console gain only when the 90 % interval clears 0.
- Each new default keeps an off switch; measured defaults are not "pending decisions".
- Backslashes in edits: Write/Edit tools or a script file, never a Bash heredoc.
- Never shorten `progress-log.md`; new analysis moves go to `06-analysis-recipes.md`.
- At most 2 compile jobs.
- Price a GPU cut from its own passes over all logged replays (recipe 24) before building it.
