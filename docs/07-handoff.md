# Handoff: where the work stands and where it goes next (2 December 2026, build 215)

For the next Claude session. Read `CLAUDE.md` and its reading list first; this file is the short "you are here". Update it
(not a new file) at each hand-over; the complete history stays in `progress-log.md`.

## Where it stands

- **Last commit:** build 215 (state `1`, spread). Builds 213-215 are emulator-checked only; the console last ran 211p
  (gameplay 11).
- **Console speed so far (handheld, level):** gameplay 6: 7.9 fps; gameplay 9 (197): bm +72 % against the old default;
  gameplay 11 (211p): `yz` +33 % (90 %: +24 to +42), now the default. Since then, emulator only: 213 removed ~23 ms a frame of a
  diagnostic left on (`[VFBOUNDS]`) and skips ~1,000 draws with no output; 214 gives back ~20 % of core 2 (XMA scan) and
  2.2-3.5 ms of handheld GPU (clear rectangles); 215 adds state `1`.
- **Staged and waiting for Gabriel:** gameplay 12 with **215p**, `private/console/` (`LEIA-ME.md` in Portuguese, `sd/` to copy,
  `stage-pgo215.json`, label r215p, ELF `keep/lotr-build215p-r215p.elf`). Handheld. States every 15 s, no combo:
  `MPSHBIkwregdqnbmyz` (default), `...yz1` (spread), `...yzi` (EDRAM depth restore under the far blur), `MPSHBIkwregdqnbm`
  (old default).
- **Uncommitted:** nothing after the build 215 commit (check `git status`).

## When gameplay 12's logs arrive

Archive first (`private/runs/runN-build215p`, ELF hardlink from `keep/`, `compact /c /s:<dir> /exe:lzx /q`), then, in order:
1. `python tools/ab_windows.py <run> --from <level start s> --skip-gaps 1.0`: `yz1` against `yz` (the question), `yz` against
   `bm` (repeat of gameplay 11), `yzi` against `yz` (the restore's cost). Recipe 1 first: did each state really switch back?
   - `yz1`'s 90 % interval clears 0: make `1` part of the default (`LSWTCS_ABSTATES` default string in the profile and wherever
     TCS-style defaults live), with its letter as the switch.
   - It does not: say "suggestive, not shown" or "worse", and look at `[THREADCPU]` per state (render and main CPU) and
     `[SCHEDWATCH]` / `[PLACEMENT]` (recipes 6, 7, 15).
2. `python tools/placement_report.py <run>`: every free thread back home (state `1` returns main with mask 7 prio 3a: home).
3. `python tools/sharpness.py` on the captures, by state (frames.log `# ab` lines): `i` should be sharp (gameplay 11:
   sharpness /18 after PS 5E91DF66 without it). Look for black outlines, missing objects, flicker in the `i` windows. If sharp
   and clean: `i` becomes the default.
4. `python tools/hitch_report.py <run>` by state.
5. hwprof by state (recipes 5, 17, 19): `tools/hwprof_report.py <dir> --elf <elf> --nm
   C:/devkitPro/msys2/opt/devkitpro/devkitA64/bin/aarch64-none-elf-nm.exe --band 2 --state <full state name>` (the full name,
   not the index), then `tools/hwprof_where.py <hwprof.txt> <elf> <thread> <function> --band 2 --tag N --inline 3`.
6. `[GLGPU]` by program (recipe 9) to rank the GPU again after 213/214's cuts.

Reply to Gabriel in Portuguese with the numbers (fps per state, intervals), what became default, what is unverified.

## Ranked next ideas (largest expected gain first; none started)

1. **The walk under the game's D3D critical section 83010AB4.** The PM4 walk runs synchronously at the kicks
   (`lotr_kick_walk`), on the turn, inside that section; the main thread's waits are 53 % on it. Moving the walk off the
   turn was tried as an async walker (`LSWTCS_LOTR_ASYNCKICK=1`, run 232) and was worse; a narrower step: shorten the walk
   itself (hwprof `ring` site, recipe 17) or release the section before the record copy. CPU-bound in docked mode.
2. **The fourth core.** `LSWTCS_CORE3=1` (`lsw_core3_begin` in `platform_switch.cpp`) needs process mask 0xF: a sphaira
   forwarder with "CPU Cores: 4". Gabriel's step (ask him to make one); then a state that puts mesa_worker or the XAudio
   thread on core 3. Not available from hbmenu (mask 0x7).
3. **G-buffer resolve hand-over (2-4 ms of handheld GPU, risky):** the resolves copy whole targets the next pass could read
   in place. Check every reader first (recipe 10).
4. **Render-thread CPU (~23 ms a replay on core 1 in gameplay 11):** profile it per state once `1` is measured; the GL state
   cache and the record arena copies are the candidates.
5. **Stretched triangles (VS 949E25BE):** the draw reads exactly twice its fetch size; both index and vertex buffers come from
   the memexport copy (`lotr_memexport_cpu`, shader 91708C9DCC609E7F). Next look: the shader's translated GLSL and the copy's
   source bytes (progress log, build 213). A visual bug and probably fill cost.
6. **State `j` (job workers off the turn)** failed in runs 274/282/283; retry only after the placement guard fixes of 212.
7. **RAM:** ~393 MB free in the level (3,093 MB heap). Room for a small cache only; nothing planned (stutters without
   captures were rare).

## How to build and check (exact commands)

- Emulator build: `/c/devkitPro/msys2/usr/bin/bash.exe -lc 'cd /c/path/to/lotr360-nx && sh tools/build_switch.sh lotr_nro'`
  (plain `sh` fails on a CMakeCache path mismatch). ~2-25 min; GameCode rebuilds take 25 min (see memory: never renormalise
  line endings).
- PGO build for the console: in `build/switch-pgo3`, set `-DLSW_NACP_VERSION=0.0.1-rNNNp` with devkitPro's cmake, then
  `LSW_BUILD_DIR=build/switch-pgo3 sh tools/build_switch.sh lotr_nro` through the same bash.
- Emulator check: `python tools/quick_test.py play --nro` (60 s in the level, ~4 min) or `picture`; `--env K=V` for a
  switch. `docs/05-test-toolbox.md`.
- Stage: copy the last `private/console/stage-pgoNNN.json`, edit name and play text, `python tools/stage_console.py
  private/console/stage-pgoNNN.json rNNNp`; hash `sd/` files into `LEIA-ME.md`; keep the old read-me in `keep/`.

## Rules that bite (full list in CLAUDE.md)

- Commit locally; never push, install or contact anything without Gabriel's OK.
- Emulator fps are not console fps; claim a console gain only when the 90 % interval clears 0.
- Each new default keeps an off switch; measured defaults are not "pending decisions".
- Backslashes in edits: Write/Edit tools or a script file, never a Bash heredoc.
- Never shorten `progress-log.md`; new analysis moves go to `06-analysis-recipes.md`.
- At most 2 compile jobs.
