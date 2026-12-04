# Handoff: where the work stands and where it goes next (4 December 2026, build 218)

For the next Claude session. Read `CLAUDE.md` and its reading list first; this file is the short "you are here". Update it
(not a new file) at each hand-over; the complete history stays in `progress-log.md`.

## Where it stands

- **Last commit:** build 218: state `2` (clear rectangles whose depth target nothing reads are not issued; exact, off by default,
  worth ~0.1 ms a frame by gameplay 13's own stamps), GPU bench variants "dead clears off" and "clear rectangles off",
  `tools/bench_report.py`, recipe 24. Before it, build 217: state `7` (handheld memory 1600 MHz), `LSWTCS_SHOTSTATES`, `# mode`
  lines in frames.log, `ab_windows.py --mode/--to`.
- **Console speed (handheld, level, frames/s):** gameplay 6: 7.9; gameplay 11 (211p): bmyz 12.9; gameplay 12 (215p): bmyz 13.8,
  bmyz1 18.0; **gameplay 13 (216p, still view): bmyz 14.2, bmyz1 18.6** (+30.9 %, 90 %: +26.9 to +34.9; shown twice). Default is
  bmyz1. **Docked: never measured.**
- **Who limits the handheld frame (gameplay 13, state 1):** the GPU, 45 ms a level frame (the render thread uses 29 ms of CPU in
  a 50 ms replay and waits the rest); the main thread is ~2 ms behind (42.8 ms CPU, 44.5 ms span). So a GPU cut alone buys at most
  ~10-15 % in handheld; state 14 cut main's span to 40.6 ms and only a faster GPU (docked) can show it.
- **Gabriel launches from a sphaira forwarder with "CPU Cores: 4"** (process mask 0xF). Builds must keep working with mask 0x7
  (hbmenu); `4` falls back to 1 there.
- **Staged for Gabriel:** gameplay 14 with **217p** (not restaged: 218 adds nothing gameplay 14 needs) (see the progress log's last section and `private/console/LEIA-ME.md`): docked
  first (~10 min from launch, the pad left alone after the script), then handheld (6 min). States every 15 s: `...1`, `...14`,
  `...147`, `...1i`; four automatic captures (1i and 1, docked and handheld).

## Open threads (check these first)

- **Waiting on Gabriel:** the gameplay 14 session, and whether the picture turned sharp now and then (state i, on the TV).
- **Where his logs land:** he copies `sdmc:/lotr/logs/<date>` to `private/logs/<date>`, sometimes `glprogs2` beside it; find the
  newest with `ls -t private/logs`. A `crash.log`, if any, comes beside it.
- **While no console logs are in:** prepare gameplay 15 (idea 1 below). Per-pass GPU prices from `[GLPASS]` are unreliable for
  short passes (recipe 24: a stamp holds everything since the previous one); the GPU bench is the firm tool, never run on the
  console for LOTR yet (emulator run 339 checked that it runs).

## Gotchas met in this stretch

- `quick_test.py --states` applies only to `perf`; for `play` pass `--env LSWTCS_ABSTATES=... --env LSWTCS_ABCYCLE=8`.
- `emu_run.py` stops at the script's `done`: `LSWTCS_SHOTSTATES` needs `LSWTCS_SHOTSTATES_ANYTIME=1` in emulator tests.
- `hitch_report.py` takes the `stdout.log` path, not the folder; `hwprof_report.py --state` needs the full state name.
- Start `ab_windows.py --from` at the level, better at the script's end (`[SCRIPT] done in N s`): the still view is load-matched.
- The emulator's process mask is 0x7 and its mode is fixed: states `4` and `7` can only be checked on the console.
- The console's build is the PGO one in `build/switch-pgo3`; rebuild it after any source change before staging.
- A `[GLGPU]` stamp holds everything since the previous stamp: converted clears stay in their draw's stamp (program 8), a
  resolve's stamp holds its EDRAM clears (recipe 22).
- A Bash heredoc broke a `\n` again in this stretch (build 217's frames.log line): use the Edit tool for C strings.

## When gameplay 14's logs arrive

Archive first (`private/runs/console-gameplay14-build217p`, ELF hardlink from `private/console/keep/`, `compact /c /s:<dir>
/exe:lzx /q`). Then, in order:
1. The parts: `# mode` lines in frames.log (docked, then handheld), `[SCRIPT] done in N s`, `[SHOTSTATE]` lines (4 captures).
2. `python tools/ab_windows.py <run> --mode docked --from <script end> --skip-gaps 1.0 --base MPSHBIkwregdqnbmyz1`: `14` and
   `147` against `1` (docked, 147 = 14 there); `1i` against `1`.
3. The same with `--mode handheld`: `147` against `14` (state 7), `14` against `1` again.
4. Per mode and state: `[THREADCPU]`, `[GLPROF]` replay, `[CHAIN]`, `tools/state_metrics.py` (recipe 21): who sets the docked
   frame (main thread? render thread? GPU at 768 MHz?). `[CLOCK]` emc in 147 windows must read 1600.0 in handheld.
5. `tools/sharpness.py` on the four captures (`end_present_*`, `dumpps_*` of the composite 1B9B267C and the far blur 5E91DF66):
   1i against 1 in the same still view.
6. `python tools/placement_report.py`, `python tools/hitch_report.py <stdout.log> --from <s> --skip-captures`.

## Ranked next ideas

Handheld (GPU, 45 ms a level frame; ~10-15 % of headroom before the main thread binds):
1. **Price the handheld GPU's 45 ms per item with the GPU bench first** (gameplay 15: a handheld part with
   `LSWTCS_GPUBENCH=20` in the still view, after the A/B part, since each round holds the game ~1 s): resolves off, resolve copies
   off, copies with a clear after off, dead clears off, clear rectangles off, trivial pixel shaders, textures unbound, pixels off.
   `python tools/bench_report.py <stdout.log>`. Then cut the largest. Suspects from `[GLPASS]` (unpriced): the two 1280x720
   k_8_8_8_8 resolves at 1.63 ms each (passes 52 and 54; the composite 1B9B267C and far blur 5E91DF66 draws before them read
   0.04-0.08 ms, so their cost may sit in the resolve's stamp), the shadow passes' clears (1.45 + 0.42 + 0.43 ms; pass 19 is the
   unconverted 6-vertex clear #2186 right before clear #2187 on the same depth target, so one of them may be redundant), the
   G-buffer resolves' colour clears (`clr c1` on #821-823 and #1420-1422). The frame's list: `python tools/capture_passes.py
   <stdout.log> --capture N`. State 2 (dead depth clears) is built: ~0.1 ms, not worth a window on its own.
2. **State 7 (memory 1600 MHz)** if gameplay 14 shows it: Gabriel decides the default (battery).
3. **PS 4AC0A42C, 4.2-4.6 ms for one additive draw** (128 triangles over the screen): a lower-resolution pass would be a visual
   change (ask Gabriel).
4. Internal resolution in handheld (a scaled 1280x720 target) is the blunt fallback: a quality trade, Gabriel's call.

Docked / CPU (main thread ~43 ms of CPU a frame; docked is likely bound by it):
5. **State 4 in the default** if gameplay 14 shows a docked gain.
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
