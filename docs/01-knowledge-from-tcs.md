# What we bring from the LEGO Star Wars: The Complete Saga port

Everything in this file was learned on **lswtcs-nx** (`$TCS_ROOT` in `private/paths.env`, public at
https://github.com/lswtcs-nx/lswtcs-nx, v0.5.0 on 21 November 2026). Reusable, game-neutral techniques are also in
**recomp-playbook** (`$PLAYBOOK_ROOT`, https://github.com/g-brrzzn/recomp-playbook).

Read the TCS repo; never write to it from this project. Copy what you need into this repo with a note saying where it
came from.

## Where to read in the TCS repo

| Topic | Read |
|---|---|
| Code map and contracts | `docs/ARCHITECTURE.md` |
| Building (XenonRecomp, generated-code passes, PGO, Mesa) | `docs/BUILDING.md`, "The current build" |
| Porting another game with this code (written for exactly this) | `docs/PORTING_ANOTHER_GAME.md` |
| Every run and decision, in order (5,400 lines) | `docs/progress-log.md` |
| CPU and GPU direction, Deko3D study, levers | `docs/reviews/CPU_ROADMAP.md` |
| Open issues | `docs/known-issues.md` |
| Emulator and console automation | `docs/AUTOMATED_TESTS.md` |
| Releasing | `docs/RELEASING.md` |
| Private working notes (Portuguese) | `private/HANDOFF_SESSION.md` |

## Pipeline (what TCS does, step by step)

1. **Image from the disc's `default.xex`**: decrypt, decompress, bind imports.
   - On the console: `source/LSWTCSRuntime/source/lsw_xex_image.cpp`. It handles only uncompressed and basic
     compression; **LOTR needs LZX** (see 00-feasibility.md).
   - On a PC: `tests/xex_image_check.py`.
2. **Recompile:**
   - XenonRecomp (reference build `XenonRecomp/build-ref`, clang-cl 20.1.8) with a `*_locals.toml`: registers as
     locals, CR/CTR/XER as locals.
   - Then the generated-code passes from `docs/BUILDING.md`:
     - fold;
     - the cumulative game patch;
     - `fill_tcs360_movie_ops.py` (VMX ops XenonRecomp left empty: about 8,600 in TCS);
     - `tune_tcs360_context.py` (quiet float compares, address fold);
     - `make_nonvolatile_output.py` (guest memory without volatile + barriers at loop headers);
     - `widen_guest_ptr_checks.py`.
3. **Build:**
   - devkitA64/libnx, CMake (`source/switch/CMakeLists.txt`).
   - Game code at -O3 in unity units of 5 files, `-fno-strict-aliasing`.
   - PGO from a console session streamed to the SD card (`pgo_stream`, `pgo_merge.py`).
   - Mesa/Nouveau built with the port's edits (`source/switch/tools/build_mesa.sh`).
   - Max 2 compile jobs on this PC (15 GB RAM).
4. **Runtime** (`source/LSWTCSRuntime`, about 349 guest addresses named):
   - Kernel/XAM exports (`kernel_stubs.cpp`).
   - Cooperative guest scheduler: one guest thread at a time, gone-thread guard, `[SCHEDWATCH]` watchdog.
   - Memory map: 512 MB guest block at 0x80000000; virtual heap 0x84000000-0x88000000; physical allocator from
     0x88000000; refuse instead of overwriting.
   - Files and saves; XMA decode off the turn; native audio mixer.
5. **GPU:**
   - The PM4 ring is walked on its own thread.
   - The frame recorder turns it into immutable records.
   - Shaders: Xenia's shader translator to SPIR-V, then SPIRV-Cross to GLSL.
   - GL replay on patched Mesa/Nouveau.
   - Caches on the SD card:
     - program list `glprogs2/`;
     - translations `xlate.bin`, keyed by the translator's sources;
     - nvc0 binaries `mesacache/lsw_nvc0.bin`.
6. **Test:**
   - Ryubing 1.3.3 headless with scripted pad and fixed frame time.
   - `tools/emu_test.py` runs the "same game?" check (frames between state changes) plus work per level.
   - On a crash: Ryujinx log `PrintGuestStackTrace` + `addr2line`.
   - Console sessions with in-session A/B (`LSWTCS_ABCYCLE` + state letters), staged by `tools/stage_run.py`.

## Measured results worth knowing (all on the console, TCS)

| Change | Measured |
|---|---|
| Guest memory without `volatile` + `-fno-strict-aliasing` | main-thread CPU per guest call 157 → 127 ns together with PGO and the address fold |
| PGO (GCC, counts streamed from a console session) | about +11 % (main thread) |
| Guest address by bit fold instead of region-table load | 158 → 152 ns per guest call |
| Fourth CPU core (sphaira forwarder, 4 cores) | background work moved off cores 0-2; fewer stutters |
| Handheld GPU 460.8 MHz (Nintendo's official handheld profile, not an overclock) | heavy handheld frames GPU-bound again; default |
| Saved translations + nvc0 binaries on SD | second session: program build 170-240 → 28 ms; area-entry shader waits 0.9-2.6 s → 0.1 s |
| Resolve hand-over (no copy when the target is cleared right after) | heavy-frame GPU 26.7 → 25.4 ms (-5 %); load-matched average FPS 39.8 → 43.6 (+9.6 %, 90 %: +4.6 to +14.3) |
| PM4 walker off the guest turn, leaner walk | walker CPU -13 % (no FPS change measured) |
| Movie video through FFmpeg instead of the recompiled WMV decoder | 83 → 9-22 ms a frame; trailer near real time |
| Inlining across units (log64), likely the same for LTO | **no gain**: time is inside big guest functions |
| ZCULL on Mesa | exact, **no gain** (every depth-writing draw has an alpha test) |
| NIR front end | broke lighting, -21 %; reverted |

## Rules that came from mistakes (follow them)

- **Measure on the console; the emulator only says "nothing broke".**
  - One console pass carries about ±10 % noise. Claim a gain only when the 90 % interval clears 0 (in-session A/B,
    load-matched).
  - Across sessions, compare CPU by ns per guest call (`[THREADCPU]`), not FPS.
- **Know which mode limits what.** Handheld is GPU-bound; docked is limited by the CPU chain from the game's frame to
  the GPU (walker, render thread replay, Mesa worker). A CPU change needs a docked run; a GPU change a handheld run.
- **Locate a crash before fixing it:**
  - Emulator: the Ryujinx log has `PrintGuestStackTrace` (NRO offsets = ELF addresses) and the registers. X0 = guest
    ctx, X1 = guest base.
  - Run `aarch64-none-elf-addr2line -f -C -i -e game.elf <offsets>`.
  - No fix before the faulting instruction and bad value are known. Keep the ELF of every tested build.
- **Count the outcome, not a proxy** (full movie plays, not "players created").
- **Strong `PPC_FUNC` overrides** are reached only from callers in other generated files (same-file callers use a local
  alias).
- **Memory:**
  - Write the guest memory map down in the code.
  - Zero decommitted pages.
  - A reservation costs real memory in this runtime.
  - The console limits run-time memory mappings (rc 0xCE01 after 4 extra ones); the emulator does not show it.
- **Guard patches with fixed address ranges** go through one header and a script (`widen_guest_ptr_checks.py`), or a
  map change breaks them silently.
- **Tooling:**
  - Bash heredocs swallow backslashes: edits with `\n` go through the Write/Edit tools or a script file.
  - Never `sed -i` a large doc with mixed line endings.

## Things that differ for LOTR (found 27 November 2026)

See 00-feasibility.md. In short:
- newer XDK (21119 against 6132) and compiler (VS2010);
- XAudio2/XAPO and XMCORE instead of XAudio and XMedia;
- LZX-compressed XEX;
- different jump-table instruction order.
