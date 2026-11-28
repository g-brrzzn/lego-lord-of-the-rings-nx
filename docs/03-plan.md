# Plan

Milestones as in TCS (`docs/PORTING_ANOTHER_GAME.md`).
- Each step names its check.
- Estimates are rough and **UNVERIFIED**: TCS took about one month from its first boot on the console to a playable
  release, with the runtime being written as it went. LOTR starts with that runtime.

## M0: recompiled code that builds (target: first week)

1. Switch tables:
   - `tools/find_switches.py` writes 134 absolute tables.
   - Still to handle: 13 tables it skipped (no bound found, or labels outside `.text`) and about 10 byte/halfword
     offset tables.
   - Check: XenonRecomp reports no unresolved `bctr` in a function with a table.
2. Recompile with `recomp/lotr_locals.toml` (registers as locals, as TCS). Done once on 27 November: 53,487
   functions.
   - **3,327 instructions are not implemented** by the reference XenonRecomp build (`bdzf`, `stfsu`, `eqv`, `lfsu`,
     `sthu`, `lfsux`, `lhzu`, `vsel128`, `addc`, `addme`, and 20 more). They come out as comments.
   - Recommended: a copy of XenonRecomp in this repo (MIT; start from TCS's `XenonRecomp/` with
     `provenance/generator-reference.patch`), adding these instructions in `recompiler.cpp`.
   - TCS instead filled empty VMX ops after generation (`fill_tcs360_movie_ops.py`); for 30 scalar mnemonics, the
     generator is the right place.
   - Never build in the TCS checkout's `XenonRecomp/build-ref`.
   - Also handle the 16 jump tables whose cases land outside their function: fix the function bounds with `functions`
     entries in the config.
3. Generated-code passes, ported from TCS (`docs/BUILDING.md` there):
   - fold;
   - empty-VMX fill: count them first, as `fill_tcs360_movie_ops.py` does;
   - context tuning;
   - non-volatile guest memory;
   - pointer-check widening.
   Check each pass with a byte-exact `--check`, as TCS's tools do.
4. CMake project:
   - Copy TCS's `source/switch` and `source/LSWTCSRuntime` into this repo as the starting point, with a note in each
     copied file's header.
   - Build with 2 jobs.
   - Check: the NRO links.

## M1 (H0): boot to the first guest frame, in the emulator

1. **XEX image on the console:** add LZX to `lsw_xex_image.cpp`.
   - Option A: libmspack's lzxd (LGPL-2.1). Fine as a separate, relinkable object with its source published; check
     what that means for the release zip.
   - Option B: a permissive LZX decoder.
   - Option C: a decompressed image made once on the console at first boot, then cached.
   - TCS's principle stays: no PC tool for players.
2. **Imports:**
   - 174 of 188 are in the TCS runtime.
   - Add the 14 missing: `KeInitializeDpc`, `KeInsertQueueDpc`, `KeSetCurrentProcessType`, `MmMapIoSpace`,
     `MmQueryStatistics`, `RtlFreeAnsiString`, `RtlInitUnicodeString`, `RtlUnicodeStringToAnsiString`,
     `VdSetDisplayModeOverride`, `XAudioGetSpeakerConfig`, `XamLoaderGetLaunchData`, `XamLoaderSetLaunchData`,
     `XamUserGetSigninInfo`, `_snprintf`.
3. **Kernel variables** from the XEX header (TCS `lsw_kernel_variables.h`); check the `.XBMOVIE` word (TCS zeroes one at
   0x83284B04; LOTR's `.XBMOVIE` section is at 0x83150600).
4. **Runtime addresses:**
   - Only 7 of TCS's 254 named functions match LOTR by exact masked signature (`tools/find_functions.py` in TCS). The
     reason is a newer compiler (VS2010 C1/C2 16.0 against 2007's) and XDK (21119 against 6132).
   - Build a fuzzier matcher, guided by strings, call graph and import references: XDK functions call the same
     imports in the same order.
   - Then walk TCS's `port_inventory.py --detail` region by region: each address needs LOTR's address or a reason it is
     not needed.
5. **Emulator:**
   - Ryubing headless (TCS `tools/emu_run.py`, adapted).
   - Check: `[BOOT]` reaches `_xstart` and the first `VdSwap`.

## M2 (H1): title screen and menus

- **Files:** the six `GAME*.DAT` archives (TT's format, as TCS's `game.DAT`/`game1.DAT`).
- **Audio:** **XAudio2 + XAPO + XMCORE replace XAudio + XMedia.** TCS's audio overrides (15 XAudio addresses) and
  native mixer do not carry over. XAudio2 sits on the same kernel driver interface
  (`XAudioRegisterRenderDriverClient`, `XAudioSubmitRenderDriverFrame`: both are already in the TCS runtime), so the
  first step is to let the game's own XAudio2 mix and only replace the driver end. XMA decode stays as TCS's (off the
  turn).
- **Movies:** XMCORE. Find the movie format first (inside the DAT files: Bink or WMV); TCS's FFmpeg route works for
  WMV/VC-1.
- **Saves:** `XamContent*`, as TCS.
- Check: menus navigable with the scripted pad in the emulator; the title movie plays.

## M3 (H2): bounded gameplay, then the console

- First console session: boot, menus, first level. Collect `[BOOT]`, `hwprof`, `[THREADCPU]`, `[GLGPU]`.
- **Memory:** TCS uses about 1.9 GB at its base. LOTR's levels are larger (open world): measure first.
- Port TCS's measured defaults:
  - 460.8 MHz handheld GPU;
  - four cores;
  - shader and translation caches;
  - resolve hand-over;
  - tile merging;
  - PGO (needs a play session).

## M4: performance

In order, after measurement:
1. **The handheld GPU budget:** scissor bench at 80 % per axis, then render scale (02-renderer-decision.md).
2. **Docked:** if the render thread and Mesa worker are on the critical path, the deko3d decision
   (02-renderer-decision.md).
3. TCS's CPU route: PGO, CG-13 (single FPCR mode, 2-3 % of the main thread, docked only).

## Updates to the user

Brief, in Portuguese, with numbers: what fraction of a milestone is done, and once the game runs, FPS and ms per frame
against the previous build (console only; emulator numbers only say "nothing broke").
