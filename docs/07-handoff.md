# Handoff: where the work stands and where it goes next (2 December 2026, build 216)

For the next Claude session. Read `CLAUDE.md` and its reading list first; this file is the short "you are here". Update it
(not a new file) at each hand-over; the complete history stays in `progress-log.md`.

## Where it stands

- **Last commit:** build 216: state `1` (spread) in the default; state `4` (with 1, the free main and render threads on cores
  0-3 when the process has core 3); a `[CLEARQUAD]` line that counts why draws of the clear VS were not converted.
- **Console speed (handheld, level, frames/s):** gameplay 6: 7.9; gameplay 11 (211p): bmyz 12.9; **gameplay 12 (215p): bm 12.5,
  bmyz 13.8, bmyz1 18.0** (`1` +30.8 % against bmyz, 90 %: +25.2 to +36.3). 216's default is bmyz1.
- **Gabriel launches from a sphaira forwarder with "CPU Cores: 4" and the 39-bit address space** (gameplay 12): process mask 0xF,
  so the guest threads start with mask 0xF; memory is unchanged (heap 3,093 MB). Builds must keep working with mask 0x7 too
  (hbmenu), which `4` does (it falls back to 1).
- **Handheld is now close to GPU-bound:** `[GLGPU]` 45 ms a level frame in every state, bmyz1's frame 52 ms: ~22 frames/s is the
  GPU's ceiling as it stands. CPU work now pays mostly in docked mode; handheld needs GPU cuts.
- **Staged for Gabriel:** gameplay 13 with **216p**, `private/console/` (`LEIA-ME.md` in Portuguese, `stage-pgo216.json`, label
  r216p, `lotr.nro` `06eea879...`, ELF `keep/lotr-build216p-r216p.elf`; emulator run 335: no crash). Handheld, forwarder launch. States every 15 s: `...bmyz1` (default), `...bmyz14` (core 3), `...bmyz1i` (the depth
  restore: gameplay 12 had no capture in its windows), `...bmyz` (1's check).

## Open threads (check these first)

- **Waiting on Gabriel:** the gameplay 13 session (no logs yet), and an answer to "did the picture turn sharp now and then in
  gameplay 12?" (the `i` state had no capture in its windows). Ask again if he brings logs without saying.
- **Where his logs land:** he copies `sdmc:/lotr/logs/<date>` to `private/logs/<date>` (gameplay 12: `private/logs/2026-12-02_18-31-45`);
  find the newest with `ls -t private/logs`. A `crash.log`, if any, comes beside it.
- **While no console logs are in:** start on idea 1 (resolves) in the emulator: `python tools/quick_test.py picture` gives a
  level capture with `[GLDRAWCAP] RESOLVE` lines (source, rectangle, destination, format) and the draws after each that read
  the destination; list the 39-45 resolves of a level frame, their sizes, and which ones nothing reads before the next copy.
- **Idea 2's emulator answer so far (run 335):** the only clear-VS draws left unconverted are "not 3 vertices" (~1 a frame, the
  n=6 two-rectangle draw at pitch 960). If the console says the same for its ~12 program-8 draws, convert n = 3k rect lists
  rectangle by rectangle; if they are marked but still drawn, look at the GL side's refusals.

## Gotchas met in this stretch

- `quick_test.py --states` applies only to `perf`; for `play` pass `--env LSWTCS_ABSTATES=... --env LSWTCS_ABCYCLE=8`.
- `hitch_report.py` takes the `stdout.log` path, not the folder; `hwprof_report.py --state` needs the full state name.
- Start `ab_windows.py --from` at the level (heavy frames per 15 s:
  `awk '!/^#/ && $9+0>=1900 {c[int($3/15)]++} END{for(k in c) print k*15, c[k]}' frames.log | sort -n`); gameplay 12's first bmyz
  window was the intro at 23 fps.
- The emulator's process mask is 0x7: state `4` and anything on core 3 can only be checked on the console.
- The console's build is the PGO one in `build/switch-pgo3`; rebuild it after any source change before staging (216p was
  rebuilt once for the `[CLEARQUAD]` line).

## When gameplay 13's logs arrive

Archive first (`private/runs/console-gameplay13-build216p`, ELF hardlink from `private/console/keep/`, `compact /c /s:<dir>
/exe:lzx /q`). Then, in order:
1. Find the level start: heavy frames per 15 s (progress log, gameplay 12) or the script's "in the level" line; the script
   gives up when Gabriel touches the pad, which is fine.
2. `python tools/ab_windows.py <run> --from <level start s> --skip-gaps 1.0 --base MPSHBIkwregdqnbmyz1`: `14` against `1`,
   `1i` against `1`, `yz` against `1`.
3. `python tools/state_metrics.py <run> --from-replay <level replay>`: GPU ms and `gpu_load` per state.
4. `[CLEARQUAD]` lines: how many clear-VS draws were not marked, and why (rect list, auto-index, 3 vertices, viewport, fetch,
   z). That decides the fix for program 8's ~3.5 ms (below).
5. `python tools/placement_report.py`, `python tools/hitch_report.py <stdout.log> --from <s> --skip-captures`.
6. `tools/sharpness.py` on captures in `i` windows (frames.log `# ab` lines say which state a capture fell in).

## Ranked next ideas

Handheld (GPU, 45 ms a level frame; split of a bmyz1 frame: plain draws 29.6 ms, resolves 9.3 ms over 39, rects 4.0 ms over 14):
1. **Resolves, ~9-11 ms over 39-45 a frame.** The largest single block. Per resolve: what reads its copy, its size and format
   (`[GLDRAWCAP] RESOLVE` lines of a level capture: 1280x720 colour and depth copies, 640x360 copies). Candidates: skip copies
   nobody reads before the next overwrite, sample the render target in place instead of copying (recipe 10 first).
2. **The ~12 clear-VS rects a frame still drawn (program 8, 3.5 ms).** Same VS 5586AD25909212EC, no PS, 3 vertices, viewport
   8192; colour mask F or FFFF on some. The 216 `[CLEARQUAD]` line says which condition they miss.
3. **PS 4AC0A42C, 3.8 ms for one additive draw** (128 triangles over the screen): overdraw; a lower-resolution pass or fewer
   layers would be a visual change (ask Gabriel).
4. Internal resolution in handheld (a scaled 1280x720 target) is the blunt fallback: a quality trade, Gabriel's call.

Docked / CPU:
5. **The walk under the game's D3D critical section 83010AB4** (main waits on it 53 %): shorten the walk (hwprof `ring`,
   recipe 17). The async walker was worse (run 232).
6. **Core 3 for host threads:** `LSWTCS_CORE3=1` moves the XMA worker, file writer and log writer there (platform_switch.cpp,
   with a meter); untested with the forwarder. Would free core 2 for Mesa and XAudio.
7. Render-thread CPU, state `j` (job workers free; failed in runs 274/282/283), the stretched triangles (VS 949E25BE, 2x
   over-read from the memexport copy).

## How to build and check

- Emulator build: `/c/devkitPro/msys2/usr/bin/bash.exe -lc 'cd /c/path/to/lotr360-nx && sh tools/build_switch.sh lotr_nro'`
  (plain `sh` fails on a CMakeCache path mismatch). Never renormalise line endings (25-minute GameCode rebuild).
- PGO console build: in `build/switch-pgo3`, set `-DLSW_NACP_VERSION=0.0.1-rNNNp` with devkitPro's cmake, then
  `LSW_BUILD_DIR=build/switch-pgo3 sh tools/build_switch.sh lotr_nro` through the same bash.
- Emulator check: `python tools/quick_test.py play --states A,B --cycle 8` (~5-7 min). `docs/05-test-toolbox.md`.
- Stage: copy the last `private/console/stage-pgoNNN.json`, edit name and play text, `python tools/stage_console.py
  private/console/stage-pgoNNN.json rNNNp`; hash the `sd/` files into `LEIA-ME.md`; keep the old read-me in `keep/`.

## Rules that bite (full list in CLAUDE.md)

- Commit locally; never push, install or contact anything without Gabriel's OK.
- Emulator fps are not console fps; claim a console gain only when the 90 % interval clears 0.
- Each new default keeps an off switch; measured defaults are not "pending decisions".
- Backslashes in edits: Write/Edit tools or a script file, never a Bash heredoc.
- Never shorten `progress-log.md`; new analysis moves go to `06-analysis-recipes.md`.
- At most 2 compile jobs.
