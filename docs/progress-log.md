# Progress log

Every run and decision, in order. Append; never shorten (the full history is part of the project).

## 27 November 2026: project start, disc analysis, first recompilation

- **Disc:** the game partition read with `tools/xdvdfs.py` (no download): 41 files, 5.94 GiB. `Default.xex`,
  `NxeArt` and `__DISC__` extracted to `private/disc/`.
- **XEX:** retail-encrypted and LZX-compressed. XenonRecomp's loader handles it: `tools/probes/xex_probe.cpp` printed
  9 sections and wrote `private/image.bin` (0x11E0000 bytes at 0x82000000).
  - Decryption was first checked separately: the first compressed block's SHA-1 matched with the retail key.
- **Libraries:** XDK 2.0.21119 and VS2010 compiler (TCS: XDK 6132). XAudio2/XAPO and XMCORE replace XAudio and XMedia.
- **Jump tables:** XenonAnalyse found 0 (instruction order `lis, rlwinm, addi, lwzx`). `tools/find_switches.py` wrote
  134 to `recomp/switches.toml`; on TCS it reproduces 127 of XenonAnalyse's tables exactly.
- **Save/restore helpers:** found by TCS's byte signatures, each once:
  - `savegprlr_14` 0x82C857F0, `restgprlr_14` 0x82C85840;
  - `savefpr_14` 0x82C85DD0, `restfpr_14` 0x82C85E1C;
  - `savevmx_14` 0x82C871B0, `restvmx_14` 0x82C87448;
  - `savevmx_64` 0x82C87244, `restvmx_64` 0x82C874DC.
- **XenonRecomp hung in its analysis** (two runs stopped after 5-6 min, memory growing).
  - `tools/probes/analyse_probe.cpp` replays the function discovery. It stopped in `Function::Analyze` at 0x82BC4778,
    an inline jump table, reached because the sweep had decoded the two exception-handler words before 0x82BC36A8 as
    code.
  - Fixed with `invalid_instructions` for 0x00000000 (4 bytes), 0x82C86118 and 0x82D77FE0 (8 bytes).
  - The probe then finished: 41,031 `.pdata` functions + 4,607 `bl` targets + 7,494 from the sweep.
- **Recompilation:** 53,487 functions, 179 MB, 213 files. 3,327 unimplemented instructions (`bdzf` 1,385, `stfsu` 453,
  `eqv` 389, `lfsu` 325, ...). 16 jump tables with cases outside their function.
- **Imports:** 174 of 188 are in the TCS runtime.
- **Runtime address hooks:** 7 of TCS's 254 named functions match by exact masked signature.
- **Renderer:** Mesa/GL first, deko3d after gameplay; see 02-renderer-decision.md.

## 27 November 2026 (second session): M0.1 and M0.2

- **M0.1, XenonRecomp in this repo** (`XenonRecomp/`, provenance in `XenonRecomp/PROVENANCE.md`): upstream `ddd128b` +
  TCS's `generator-reference.patch`, copied from the TCS checkout without `.git`/`build-ref`. The six submodules stay
  out of Git (`tools/setup_xenonrecomp.sh` copies them). Built by `tools/build_xenonrecomp.cmd` (clang-cl 20.1.8,
  VS2022 BuildTools, Ninja, 2 jobs). Check: `tools/regen.py` with it reproduces `private/gen/output_locals_raw`
  byte for byte (213 files).
  - The previous count of 3,327 was unique lines; the log has **3,414** unrecognized instructions (30 mnemonics) and
    378 "outside" lines.
- **M0.2, the 30 missing instructions**, added to `XenonRecomp/XenonRecomp/recompiler.cpp` (block marked "LOTR
  additions", plus `vsel128` with `vsel`, `lvehx` with `lvewx`, and `bdzf`/`bdnzt` with `bdnzf`):
  - `eqv addc addme subfze(.) mulhd mulhdu lhbrx lhzu lhau lhzux lwzux sthu sthux lfsu lfsux lfdu stfsu stfsux stfdu
    vaddsws vsubuws vsel128 vcfpuxws128 vpkswss128 vpkswus128 vpkuhus128 lvehx bdzf bdnzt`.
  - `bdnzf` no longer assumes the eq bit (upstream shortcut); it reads the bit from BI. Same output for eq.
  - Carry (CA) is computed from the low 32 bits, like upstream's `adde`/`subfe` and Xenia. Real hardware in 64-bit mode
    carries from bit 63; the uses seen in LOTR (`xoris; addc; subfe r,r,r` compare idioms) are 32-bit code.
  - Result: **0 unrecognized instructions** (was 3,414). Output in `private/gen/m02`.
- **Test:** `tests/insn_semantics.py` hand-encodes 76 small functions (56 instances of the new instructions, plus CTR
  branches on lt/gt/eq bits), computes expected registers/memory from the ISA in Python, writes a PPC ELF + the
  `.dis`/`.s` files XenonRecomp's upstream test mode reads, checks every word disassembles to the intended mnemonic,
  then builds the generated C++ with clang-cl (`tools/insn_test_build.cmd`) and runs it: **0 mismatches**. A planted
  wrong expectation is reported, so the checks do run.

## 27 November 2026 (second session): M0.3, jump tables and function bounds

- **`tools/find_switches.py`** (rewritten): 155 tables, was 134.
  - Bug in the old bound search: `(bo & 0x14) == 0x0C` can never be true. `bgt` was still caught by the `ble` test,
    but the 11 switches bounded by **`bgtlr`** (the default returns) were skipped. Now handled.
  - **10 offset tables** (`lbzx`/`lhzx` + `add` to a code base) in the CRT's printf/scanf state machines are resolved
    to absolute labels and written in the same format.
  - Not switches, left as indirect calls: 4 `bctr` through function-pointer tables with no bound (tail calls).
  - The 134 previous tables are unchanged byte for byte. No table is skipped.
- **Function bounds** (`tools/fix_switch_bounds.py`, writes a marked block in `recomp/lotr_locals.toml`):
  - **28 switch owners**: leaf functions without `.pdata`; XenonRecomp's analysis stopped at the `bctr`, and the sweep
    made the inline table and each case block separate "functions". The tool walks the control flow through the tables
    and writes the real size.
  - **25 tail targets**: hand-written CRT routines (0x82C8xxxx, 0x82D0xxxx) branch into the middle of other functions
    (shared tails). These were `// ERROR <addr>` calls, which do nothing at run time: 556 such lines before this step
    (most from the switches), 43 after the switch fix, **0** now.
  - These tails read r30/r31/cr6 set before the branch, which registers-as-locals would lose. New generator option
    **`ctx_functions`** (`recompiler_config.*`, `Recompile(const Function&)`): those functions keep every register in
    ctx and call the save/restore helpers; the helpers are always generated that way (they are dead code in locals
    functions, whose helper calls are not emitted). 43 functions: the 25 targets and the 18 that branch to them.
- **Result** (`private/gen/m03`): **0 unrecognized, 0 "outside", 0 `// ERROR`**; 53,127 functions (360 fake
  ones gone). A second run of the tool on that output changes nothing, and regeneration is byte-stable.
- TCS for comparison: 1,669 `// ERROR` lines in its raw output; the hot ones were patched by hand (`LSW_SWITCH_FIX`).
- Tooling: `tools/probes/dis_probe.cpp` disassembles image ranges with this repo's XenonRecomp build.

## 27 November 2026 (second session): M0.4, generated-code passes

- `tools/passes/` (copies of TCS tools carry a header naming their TCS file; LOTR changes are marked "LOTR"):
  - `prepare_context.py` (new): TCS's runtime-facing edits to `ppc_context.h`, taken from its cumulative patch: GIL
    counter in the prologue, `PPC_HOST` address fold, scalar macros through it, function table above 4 GB, guarded
    indirect calls, the guest-memory observer include. TCS's game-specific declarations (HLSL compiler hooks) left out.
  - `fold_recomp_output.py` (+`--check`): 22,053 raw `base + ` accesses in 165 files through `PPC_HOST`.
  - `check_empty_ops.py` (new, detection from TCS's `fill_tcs360_movie_ops.py`): **0 empty operations** (TCS had
    about 8,600), so LOTR needs no fill pass.
  - `pass_livein_regs.py` (+`--check`): 12,303 functions read a register local before writing it, 12,163 of them r12:
    C++/SEH unwind funclets (`addi r31,r12,-112`, r12 = the parent's frame). 189 direct call sites pass registers.
    Funclets reached only through the exception unwinder still get no r12 (same as TCS).
  - `tune_context.py`: quiet float compares, `--fold-fast`, `--vec-rev` (18,363 sites).
  - `widen_guest_ptr_checks.py`: 0 sites (LOTR has no hand guard patches yet).
  - `make_nonvolatile_output.py`: copy without `volatile`; barriers at 19,958 loop headers and 75 fences.
- `run_passes.py` runs them in TCS's order (raw `private/gen/m03` -> `private/gen/output` -> `private/gen/output_nv`,
  1 min 44 s) and writes a SHA-256 manifest. **`--check`**: every tool's own check, then a rebuild into a temporary
  folder compared byte for byte: 211 + 211 files, 0 differences.

## 27 November 2026 (second session): M0.5 started; M1 LZX, imports, matcher

- **TCS sources imported** (`tools/import_tcs_sources.py`): `source/switch`, `source/LSWTCSRuntime`, `profiles/*.env`,
  160 files, each with a first line naming its TCS path. Left out: TCS's icon (cover art), unit grouping and section
  order (TCS's own hot functions), `native_reverb.cpp` (needs an include generated from TCS's game code).
- **CMake** (`source/switch/CMakeLists.txt`): generated code from `private/gen/output_nv`; xenia-canary, SPIRV-Cross and
  TCS's patched Mesa build used read-only from the TCS checkout (`LSW_DEPS_ROOT`, from `private/paths.env`); SIMDe from
  XenonRecomp's copy; target `lotr`, data in `sdmc:/lotr`, NACP "LEGO The Lord of the Rings" 0.0.1-m0.
  `tools/build_switch.sh` (devkitA64 GCC 16.1.0, Unix Makefiles, 2 jobs). One game unit with ctx functions and
  live-in code compiles in 55 s.
- **Generator fix:** `ctx_functions` code would not compile: with registers as locals, `PPCContext` has no r12/r14-r31
  etc. XenonRecomp now writes `PPC_CONFIG_CTX_ALL_REGISTERS` when such functions exist, and XenonUtils'
  `ppc_context.h` keeps every member then (the runtime's own `PPC_CONFIG_*_AS_LOCAL` tests are unchanged).
- **LZX on the console** (`lsw_lzx.cpp`, written for this port from the format description, no third-party code; wired
  into `lsw_xex_image.cpp` as compression 2). `tools/lzx_check.cmd` (`tests/lzx_oracle.cpp`): **0 bytes differ** from
  libmspack over the 18.7 MB image, for the decoder alone and for the runtime's whole `build_image` path; 51 ms
  decode, 129 ms with AES on the PC. libmspack is linked only into that PC test. LOTR's LZX window is 32 KB.
  (`private/image.bin` differs from both in 2,794 bytes: XenonUtils rewrites the import table and thunks after
  loading.)
- **The 14 missing imports** (`lotr_kernel_imports.inc`, included at the end of `kernel_stubs.cpp`), Xenia's
  semantics, each logging its first calls (`[LOTRIMP]`): `KeInitializeDpc`, `KeInsertQueueDpc` (recorded, not
  dispatched, as Xenia), `KeSetCurrentProcessType`, `MmMapIoSpace`, `MmQueryStatistics` (Xenia's figures; UNVERIFIED
  whether the engine sizes heaps from them), `RtlInitUnicodeString`, `RtlUnicodeStringToAnsiString`,
  `RtlFreeAnsiString`, `_snprintf` (a real formatter: register and stack arguments; TCS's `sprintf`/`_vsnprintf`
  still return 0), `VdSetDisplayModeOverride`, `XAudioGetSpeakerConfig`, `XamLoaderGet/SetLaunchData`,
  `XamUserGetSigninInfo`. Not compiled or run yet.
- **Function matcher** (`tools/match_functions.py`): function starts from `.pdata` + `bl` targets (TCS 23,110, LOTR
  45,789), then exact masked bodies (124), unique strings (81), unique import sequences (36), and propagation along
  callees/callers (+267): 508 TCS functions matched. Of the runtime's 188 named TCS function starts, **19 are found**
  (TCS's exact-signature tool: 7 of 254 addresses). By region: xboxkrnl/xapi glue 5 of 6, D3D 6 of 25, engine I/O +
  CRT 6 of 39, TT engine 2 of 62, XAudio/XMedia/HLSL/network 0 (LOTR uses XAudio2/XMCORE; those hooks do not carry
  over as such). Results in `private/match_functions.csv`.
- **Boot path made LOTR's** (all behind `LSW_GAME_LOTR`, set for the `lotr` target):
  - `main()`: TCS's Xenia-dump repairs, TCS function redirects, the host-pointer scan (it would zero real LOTR
    `.data`: LOTR's `.data` is at 0x82D80000, not TCS's 0x82E70000) and TCS globals are off. 54 TCS overrides
    exist in the runtime; none collides with a LOTR function start.
  - The main thread's attach call: TCS `sub_8229F180` -> LOTR `sub_82CFD8C0` (matcher, then checked by hand: the
    same critical-section-guarded walk of attach callbacks). The matcher's `_xstart` pair (0x8229E618 -> 0x82CFC060)
    is LOTR's real entry point from the XEX header.
  - Kernel variables (`tools/kernel_variables.py`, by import ordinal from TCS's table, read from both games' clean
    images made by `tools/probes/xex_clean_image.cpp`): LOTR has 12 variable imports (ordinals without a thunk), at
    the start of `.rdata`: 10 of TCS's 13 plus xboxkrnl 0x156 and 0x1BF (XboxHardwareInfo, VdGlobalXamDevice by
    the export table; names UNVERIFIED). Image size and entry point in the loader entry are LOTR's.
  - Platform: `sdmc:/lotr`, LOTR's XEX size and SHA-256, the six `GAME*.DAT` with the disc's sizes, no `Movies/` or
    `audio/` folders (inside the DATs).
- **Build state:** all 42 game units and all libraries compile; the runtime needed TCS's declarations from its
  hand-edited `ppc_context.h`, now in `lsw_runtime_decls.h`, force-included into the runtime only.
- **M0 done: the NRO links** (28 November 2026). `tools/build_switch.sh` -> `build/switch/lotr.nro`, 56.8 MB (ELF
  230 MB with -g1). No stubs were needed: the TCS overrides and hooks that name TCS functions missing in LOTR are
  unreferenced, and `--gc-sections` drops them. Not run yet (no emulator or console run in this session).
- **M1 still open** before the first emulator boot: ~35 TCS-address lines in `kernel_stubs.cpp` (mostly diagnostics
  that read TCS globals; a few write, e.g. the frame-timer floor), the GPU interrupt path's TCS D3D offsets
  (device +10900, tile slots +11316, callback 0x822D2BA0), `menu_switch.cpp`, and the hooks the matcher has not found
  (169 of 188 named functions; XAudio/XMedia/HLSL/network do not carry over). Then Ryubing (`tools/emu_run.py` from
  TCS, adapted).

## 28 November 2026 (later): first emulator boots; M1's target reached (first guest frame)

- **TCS addresses gated** (`LSW_GAME_LOTR`) in `kernel_stubs.cpp`: the frame-time floor and `[FTSTAT]` block (writes
  0x8203679C, reads 0x830AA97C), `lsw_hsio_nowait_set` (0x82FE0E00), and the GPU interrupt path's reads and writes
  through TCS's D3D device offset +10900. TILEDRAIN only runs when the fired callback is TCS's 0x822D2BA0, so it is off.
  `menu_switch.cpp` refuses by its own table check. Strong `sub_*` overrides in the runtime objects (from `nm`): 99, of
  which 1 is a LOTR function start (0x82358568, an FNLOG pass-through, logging off by default).
- **Tools:** `tools/emu_run.py` (copied from TCS, adapted: `sdmc:/lotr`, LOTR's files, `--script` optional, defaults
  to `private/emu/ryubing-1.3.3`); `profiles/lotr-boot.env` (diagnostics only, none of TCS's game fixes).
  `tools/build_switch.sh`: builds from inside the build folder. Its re-exec from Git Bash still fails (CMake sees the
  build folder as `C:/...` and refuses the cache, even with `MSYS_NO_PATHCONV=1` or a cleared environment; cause not
  found). It works when started from MSYS2's bash: `/c/devkitPro/msys2/usr/bin/bash.exe -lc 'cd /c/.../lotr360-nx && sh tools/build_switch.sh'`.
- Emulator runs (Ryubing 1.3.3, handheld, OpenGL; logs and ELFs in `private/runs/runN-buildN`):

| Run | Build | Result | Cause | Fix |
|---|---|---|---|---|
| 1 | 1 | exit 1 at 1.3 s | runtime refuses `LSWTCS_HEAPBYPASS` on with the fast address fold | profile sets it to 0 |
| 2 | 1 | stall after `_xstart` | main thread loops in the game allocator (`sub_824315B8`) | see run 3 |
| 3 | 1 | same, 4 GDB samples | every indirect call skipped (`ppc_indirect_skip_log`, target 0x82430AF0 is mapped): `main.cpp` filled the dispatch table with TCS's `PPC_CODE_BASE` 0x82130000, the generated code reads it with LOTR's 0x822C0000 | LOTR image/code base and size in `main.cpp` and `kernel_stubs.cpp` |
| 4 | 2 | crash at 5 s | "[PHYS] OUT OF MEMORY: 0x19000000 bytes": the game sizes its heap from `GlobalMemoryStatus` (`sub_82CFD450` <- `MmQueryStatistics`) and the stub reported a fixed 416 MB while 256 MB was already used | `MmQueryStatistics` reports the largest block the physical allocator can still give (`lsw_phys_available`) |
| 5 | 2 | same crash | `LSWTCS_TRACE` gives an empty `trace.log` (the process dies before the dump) | `[PHYS]` lines on stdout for blocks of 16 MB or more |
| 6 | 3 | **first guest frame at 12.06 s**, crash at 19 s | see below | open |

- Run 6: the game allocates 256 MB (0x10000000 at 0x88011000) and then a 112 MB heap (0x6FE0000) from the new figure.
  Whether 112 MB is enough for the game is UNVERIFIED (it asked for 400 MB). The first guest frame reaches the
  renderer (one vertex shader translated). At 19 s a game thread (entry `sub_82D03FB8` -> `sub_8244C688` ->
  `sub_8247DF18` -> `sub_82478C90` -> `sub_8244B640`) faults in a byte-copy loop: `strb` to a guest pointer loaded from
  memory whose value is 0x00B07xxx (not valid Xbox memory; window base + 0x00B07000 is unmapped). The bad pointer's
  origin is not found yet. ELF kept in `private/runs/run6-build3/`.
- **M1 status:** done as defined (boot to the first guest frame in the emulator). Not run on the console.

## 28 November 2026 (evening): runs 7-10, memory map and pointer range

| Run | Build | Result | Cause | Fix |
|---|---|---|---|---|
| 7 | 4 | first frame 9.7 s, crash 13.6 s (main thread, memcpy near guest 0x00100000) | runtime pointer checks stopped at TCS's 0x94000000; LOTR's heap is at 0x98xxxxxx | `LSW_GUEST_PTR_TOP` 0xA0000000 for LOTR (`lsw_guest_ptr.h`, LOTR imports, GPU and network checks) |
| 8 | 5 | crash 16.4 s | `[GAMEOOM]` hook: the game's heap (112 MB) refused 3.99 MB and 1 MB requests | diagnostic hooks `lotr_game_hooks.inc` (`[GAMEOOM]` on `sub_82432C90`, `[XGTILE]` on `sub_82CFB8B0`) |
| 9 | 6 | first frame 10.0 s, crash 14.5 s in two decompression workers (inflate destination 0x00B07000, as run 6) | heap now 144 MB, no `[GAMEOOM]`; virtual heap under 4 MB | physical blocks from 0x86000000 for LOTR (`LSWTCS_PHYSLO`, 0x84000000-0x88000000; TCS 0x88000000); `[VHEAP]` high-water lines |
| 10 | 6 | first frame 12.8 s, crash 16.8 s in the inflate (`sub_8244AAE0`), reading input | with `LSWTCS_GIL=1` the 0x00B07000 crash did not recur (one run) | GIL on in `profiles/lotr-boot.env` |

- The decompression jobs (`sub_82478C90`: type 2 copy, 3 DEFLATE via `sub_8244B850`/`sub_8244B640`, 4 another codec)
  run on 7 worker threads (entry `sub_8244C688`). The inflate state sits at 0x98B07DD0 in every run, so the crash is
  deterministic; the leading suspect is wrong compressed input (UNVERIFIED). The game reads files only through
  indirect calls to the import thunks (`NtCreateFile` 0x82D76FB0, `NtReadFile` 0x82D771E0, `NtReadFileScatter`
  0x82D771D0; no direct call in the generated code), and `[LOADEP]` counts 0.0 MB read.
- Side sessions (read-only reports in the shared notes folder): `switch-catalogue.md` done (368 switches, 8 compiled
  out for LOTR; 181 imports, 64 stubs); TCS fix map and function matching still running.


## 28 November 2026 (night): runs 11-21, the inflate crash found and fixed (memset fall-through)

| Run | Build | Result | Cause | Fix |
|---|---|---|---|---|
| 11 | 7 | crash 16.8 s, as run 10 | file layer logging on stdout (`[LOTRIO]`): `GAME*.DAT` open and read correctly, sequential reads with the right sizes | none (diagnostic) |
| 12 | 8 | crash | job 0 (`sub_82478C90` type 3): source 0x98A2D900, sizes 0x8000 / 0xBA3 = exactly the file bytes at 0x20C | none |
| 13-15 | 9-11 | crash (fault address differs with the build, e.g. 0x57A2F000) | inflate state words stay inside the source buffer (polled from a host thread): the crash address is a decode artefact, not a bad input pointer | none |
| 16-17 | 12-13 | crash | source bytes in guest memory equal the file; .rdata/.data tables (0x82046750/850, 0x82E32BD8/C58) equal the image | none |
| 18-19 | 14-15 | crash | decoded output differs from the first byte: got `46 46 6C 20 88`, expected `44 44 53 20 7C` ("DDS |"). The stream is standard DEFLATE except the block-type bits (game: type 0 = dynamic, found with zlib after patching the first byte) | none |
| 20 | 16 | crash | `sub_8244A818` (Huffman table builder) output is correct for its input lengths, and a Python decode with the game's lengths reproduces the wrong output, so the lengths are wrong: the code-length table from `sub_8244AF38` has 0 at 37, 38 where the stream's "repeat previous" code (16, 3 times, value 8) must write 8 | see run 21 |
| 21 | 17 | **no crash in 150 s** (run 10 died at 16.8 s) | the fill is the guest memset `sub_82C865A0`; its tail (1-3 bytes) continues in `sub_82C86630` / `sub_82C86638`, generated as separate functions with no fall-through after the conditional return `bdzlr-`, so a count with remainder 2-3 wrote one byte | native `sub_82C865A0` in `lotr_game_hooks.inc` (`lsw_guest::fill`) |

- **Evidence chain (all from the logs and offline checks, not from the console):** file bytes right -> inflate tables right
  -> the table builder right for its input -> input lengths wrong at exactly the two entries a 3-byte memset leaves
  unwritten. Run 21 gets past the crash point; no crash for 150 s. Decoded data not compared byte for byte yet
  (UNVERIFIED that every block now decodes right).
- **Generic cause, other cases:** a scan of all 36,000+ generated functions finds only two that end in a conditional return
  (`sub_82C865A0`, `sub_82C86630`), so memset is the only fall-through of this kind. Others ending oddly are jump-table
  data read as code (`sub_8245F2A8/F6B0/FAC8`, `lwz` last) and two with `.long 0x0` last (`sub_82C990D4`, `sub_82C9D6A0`).
  A proper fix is a pass that appends the fall-through call (not done; the native memset covers the one case).
- **Next stop (not a crash):** the main thread (sid 0, `lr 824E5FCC`) blocks on critical section 0x83010AB4 held by sid 7
  (`lr 824EB12C`) for the rest of the run; one guest thread waits on event 0x84005E38 (entry `sub_82D1CB50`) for 60 s+;
  0 draws, `[LOADEP]` reads only 0.9 MB. Cause not investigated.
- Diagnostics kept: `[LOTRIO]` file-layer lines on stdout (first 80 opens, 120 reads, 40 scatter reads; `NtReadFileScatter`
  is still the TCS stub that fills nothing, and the game has not called it in these runs).
- Note: heredocs with `\n` inside C strings broke once more (edit silently not applied; found by `git diff --stat` being empty).

## 28 November 2026 (night, later): runs 22-26, the "deadlock" after the memset fix

| Run | Build | Result | Finding |
|---|---|---|---|
| 22 | 17 | 70 s, GDB sample at 35 s | sid 7 = thread 64: `sub_824EB080` (render loop: wait semaphore, enter CS 0x83010AB4, `sub_824EAD68`, leave) is inside `VdSwap` (frame-limiter sleep) while holding the CS; main thread (48) is in `RtlEnterCriticalSection` from `sub_824E5FB0`. Other guest threads: job workers (`sub_8247DF18`, `sub_8247D1B8`, `sub_8244BF90`, ...) sleep-polling or waiting for work; two `sub_82D1CB50` threads (the D3D swap worker) wait on event 0x84005E38 |
| 23 | 17 | 90 s, `LSWTCS_FPS_CAP=0` (`profiles/lotr-nocap.env`) | 10,500 presents but still 52 `[CSBLOCK]`, no draws, no file reads after the first 0.9 MB: the limiter is not the cause |
| 24 | 18 | 60 s | `VdSetGraphicsInterruptCallback` callback 0x82D0E6B8, data 0x84002F80 (the D3D device); the vblank callback runs every `VdSwap`; event 0x84005E38 stays 0 |
| 25 | 18 | 75 s, GDB samples at 25/35/45/55/65 s | the main thread is NOT stuck: five different stacks (`sub_824DBDC8`, `sub_825215E8`, `sub_82762898`, `sub_828CB940`, `sub_824DB600`, all under the frame loop `sub_82495BA8`). The CS wait is contention with the render thread (a blocked waiter gets the lock when the holder leaves), not a deadlock |
| 26 | 19 | 40 s | `VdSwap`'s TCS-offset block is harmless for LOTR: device+10900 is 0 (its write is skipped), LOTR's CPU-waiting mask pointer is at device+11028 (the callback `sub_82D0E6B8` reads it) and already holds 0 |

- **Not a deadlock**; the earlier reading (main blocked for the rest of the run) came from the capped `[CSBLOCK]` lines. What is
  still wrong: 0 draws, 2 load episodes (1.3 MB of card reads, then nothing for 60 s), the game's frame loop runs but
  makes no loading progress. Cause NOT evidenced after 5 diagnostic runs; stopped as agreed.
- Open leads (UNVERIFIED): the D3D swap worker `sub_82D1CB50` waits for event 0x84005E38 with no set ever
  (its timeout pointer is null whenever device+384 differs from the worker's +4 field, so the wait is infinite by design
  there; who sets the event on the 360 is not found); the job workers sleep-poll `sub_82CFC408` and may wait for loader
  state that never arrives; `NtReadFileScatter` is still the TCS stub (the game has not called it).
- **Pending for the next regeneration** (from the lead session): `sub_829F1418` ends with `bne cr6,0x829f1460` at 0x829F145C,
  a branch to the next instruction; its not-taken path (r11 == -1) returns without `mr r3,r11` (in `sub_829F1460`), so r3
  is garbage when its lookup misses. Needs a function-bounds change in `recomp/lotr_locals.toml`, regen and a ~25 min GameCode
  rebuild. Not known to be on the stall's path (nothing in the stacks above calls it).
- Diagnostics added: `[LOTRVD]` in `VdSetGraphicsInterruptCallback` / `VdSwap` (LOTR only, capped).

## 28 November 2026 (night, last): runs 27-29, the GPU-interrupt hypothesis

| Run | Build | Result | Finding |
|---|---|---|---|
| 27 | 20 | 45 s | `[LOTRIRQ]`: `pm4_fire_interrupt` is never called, and `KeSetEvent` is never called on a per-CPU work-queue event (device+11576+cpu*108+60) |
| 28-29 | 21-22 | 40 s, 50 s | `[LOTRVD] ring`: ring base 0x9EFF3000, size 0x10000, rptr = CP_RB_WPTR (MMIO 0x7FC80714) = 31 dwords at every sampled `VdSwap` (up to ~#1000); the game's kick never moved the write pointer after init |

- **What the D3D code does (read from the generated code, not run):** device+11576 holds 6 per-CPU work queues (108 bytes each; event at +60,
  ring of 4 items at +92..). `sub_82D1BD08` queues an item on the current CPU and `KeSetEvent`s its event; the `sub_82D1CB50`
  threads are the per-CPU consumers (event 0x84005E38 = device+11960 = CPU 3's queue event). The graphics callback
  `sub_82D0E6B8` source 1 calls the user callback in the structure at device+11028 (+16 callback, +20 argument) and clears the CPU's bit
  in its mask; source 0 (vblank) runs `sub_82D13700` (vblank counter, scheduled-swap queue, event at device+24460).
- **Hypothesis not supported:** the interrupt path is not what is missing. The GPU ring is idle (no packets after the first 31 dwords), so no PM4_INTERRUPT
  exists to fire; the idle consumer threads are the normal state for an engine that submits no GPU work. The ring is walked from TCS-address hooks
  (`sub_822AE048` kick, fence/ring/phase waits) and `VdSwap`; none of the TCS hooks exists for LOTR, but the ring has nothing in it to walk
  either way (UNVERIFIED that LOTR's kick does not need a hook: it stores CP_RB_WPTR through MMIO, which `walk_fence_note` reads directly).
- **So "0 draws" is upstream:** the game submits nothing because it is not rendering a scene, which fits "loading stops" (no file calls after the first
  1.3 MB). What the game's main loop waits for is still open. Stopped after 3 diagnostic runs as agreed.

## 28 November 2026 (night, end): runs 30-33, what stops loading after Read#101

| Run | Build | Result | Finding |
|---|---|---|---|
| 30 | 23 | 60 s, GDB at 22/32/45 s | all 101 reads are synchronous: Event, ApcRoutine and ApcContext are 0 in every `NtReadFile`, IoStatusBlock is stack memory the stub fills (status + bytes). The reader is sched id 4, caller `sub_82CFDBF0` (the read wrapper). Asynchronous completion (event/APC/overlapped) is therefore NOT involved. |
| 31 | 23 | 62 s, GDB every 4 s from 20 s | main thread (sid 0) stacks: the per-frame tick `sub_825070B8` (called from `sub_82507158` <- `sub_824662C8`) runs its subsystems in order (`sub_824E5FB0` (CS 0x83010AB4), `825698C0`, `82572208`, `824DE198`, `8250D190`, `824DBDC8`, `8255F250`, `824E8D70`, `824A2F68`, `82523B80`, `824E6010`, `824EB288`, `824A3030`); in `sub_824EB288` it releases the render thread's semaphore and sleep-polls (`sub_82CFC408`) for it. The workers (`sub_8247DF18`, `sub_8247D1B8` = job-queue waits on a semaphore) and the file thread (`sub_82482AE8`) are idle. The game loop runs normally; it just has nothing queued. |
| 32 | 24 | 40 s | D3D's kick `sub_82D0EE50` is called ~160 times per second by the render thread (sid 7) and stores CP_RB_WPTR only for its first 4 calls (0 -> 22 -> 25 -> 28 -> 31 dwords); the other kicks find an empty segment. `sub_82D0E5D8` (the other MMIO writer) is never called. |
| 33 | 25 | 35 s | all 20 DEFLATE jobs (`sub_8244B850`) return 1 with the destination filled to its end; there are no failures. Output byte-compared only for run 20's first block (UNVERIFIED for the others). |

- **Not found:** what the game's state machine waits for. Evidence says: the index/first files load and decompress without error, the loader, workers and
  GPU consumers are idle because nothing is submitted, and the frame loop keeps ticking. So the wait is a condition inside the game's own state logic
  (candidates, UNVERIFIED: a result of a Xam/Xbox service call that the stubs answer with a value the game does not accept, e.g.
  `XMsgInProcessCall` app 0xFA msg 0x7001B at lr 0x82CF8B08, `XamInputSetState`, `XexCheckExecutablePrivilege(0xA)`, `XamGetSystemVersion`; user/profile
  or storage state; a timer or a counter read from a kernel variable). No import-call trace exists; the next step is a generic per-import call counter
  (a `--wrap` or a table generated from `private/imports.txt`) to list which real and stubbed imports the main thread calls after Read#101.
- Stopped after more than 3 diagnostic runs without a cause (4: runs 30-33), as agreed.

## 28 November 2026 (night, end): runs 34-37, per-import call counter

- **`[IMPCOUNT]`** (`kernel_stubs.cpp`, LOTR only; `LSWTCS_IMPCOUNT=0` turns it off): the import prologue (`PPC_FUNC_PROLOGUE` /
  `_TURNFREE` in that file, which every `PPC_FUNC(__imp__X)` there starts with) counts calls per name and per scheduler id; a thread prints the
  names whose count changed every 5 s with the last lr and r3-r5. Imports defined in other files (`main.cpp`, `lsw_net.inc`, ...) that use the generated
  prologue are not counted.
- **Run 34 (build 26, 50 s), what repeats in 5 s at t=40 s on the main thread (sid 0, ~300 frames):** `XamInputGetState` 1200 (4 pads x 300,
  lr 0x824491C8), `XamInputGetCapabilities` 300 (lr 0x82CFC65C), `XamInputSetState` 300 (lr 0x82CFC6B0), `XNotifyGetNext` 300 (lr 0x82553B64, listener
  0xF001006D, nothing queued), `MmQueryStatistics` 300 (lr 0x82CFD474), `MmSetAddressProtect` 300 (lr 0x824DA0C8, r3=0x95B11000 r4=0x500000 r5=4),
  `RtlTryEnterCriticalSection` 11,400, `RtlEnter/LeaveCriticalSection`, `NtReleaseSemaphore`/`KeDelayExecutionThread` (render-thread sync).
  Render thread (sid 7): `VdSwap`, `VdGetSystemCommandBuffer`, `VdRetrainEDRAM`, `VdCallGraphicsNotificationRoutines`, `KfAcquireSpinLock`, `KeSetEvent` per frame.
  Audio threads (sid 10, 11): `XAudioGetVoiceCategoryVolume`, `XAudioSubmitRenderDriverFrame`, `KeWaitForMultipleObjects` ~190 per second. No file, content, profile, sign-in
  or storage import is called after the reads; the main thread polls only input, notifications, memory statistics and its own locks.
- **Run 35 (build 27):** `MmQueryStatistics` title-available figure the game sees every frame: 416 MB, 160 MB, then 32 MB for the rest of the run (the
  runtime reports the largest block the physical allocator still has).
- **Run 36 (build 28, `profiles/lotr-mmfixed.env`, `LSWTCS_LOTR_MMFIXED=1`: constant 416 MB after the first 3 calls):** no change (101 reads, 0 draws). The memory figure is not the cause.
- **Run 37 (`profiles/lotr-autostart.env`, `LSWTCS_AUTOSTART=1`, Start/A pulses through `XamInputGetState`):** no change. Input is not the cause (UNVERIFIED that
  these pulses reach the game's menu code: the game polls 4 pads and only pad 0 answers with data).
- **Open:** the polled answers (input, notify, memory) are not what holds the game. Not polled but possible: the game waits on a value it reads from guest memory
  (a timer through `KeQueryPerformanceCounter`/`mftb`, or a kernel variable) or on a worker/job count; `MmSetAddressProtect` on the 5 MB range every frame
  (its r5=4 is PAGE_READWRITE; the stub's answer is unchecked) is odd. The next step is to read the main thread's state function
  (`sub_82495BA8` and its callees `sub_824942E0`, `sub_82762CD0`, `sub_8245DA60`) for the global it tests. Stopped after 3 diagnostic runs without a cause, as agreed.

## 28 November 2026 (night, end 2): runs 38-40, time base and disc probes

- **Run 38 (build 29):** `[IMPCOUNT]` also prints the host counters every 5 s: `cntvct_el0` advances normally (19.2 MHz, `cntfrq_el0` 19,200,000; the emulator's
  clock is fine). **Finding (not a stall cause):** the generated `mftb` is `__rdtsc()` = `cntvct_el0` (`ppc_context.h`), so the guest time base runs at 19.2 MHz while
  `KeQueryPerformanceFrequency` answers 50 MHz: game time runs at 0.384x of real time. `lsw_guest_timebase()` (kernel_stubs.cpp, scaled to 50 MHz) exists but nothing in the LOTR
  build calls it (TCS reaches it through its hand-edited `ppc_context.h`). A fix is a change to `tools/passes/prepare_context.py` (`__rdtsc` -> `lsw_guest_timebase`), i.e. a regeneration and a full
  GameCode rebuild (~25 min): PENDING for the next regeneration, with the `sub_829F1418` bounds fix.
- **Run 39 (build 30):** file probes now on stdout (`[LOTRIO] ... FAILED / QueryFullAttributes`): the game opens `d:\__DISC__` (fails: the disc has no such file),
  `update:\PATCH.DAT` and `d:\PATCH.DAT` (fail: no title update, normal), then `GAME.DAT`, `GAME0-4.DAT` (open), `GAME5.DAT` (fails: end of the numbered set). Opens go through
  `sub_82CFCDD0` (CreateFile wrapper; a failed NtCreateFile returns INVALID_HANDLE_VALUE).
- **Run 40 (build 31, `profiles/lotr-discmark.env`, `LSWTCS_LOTR_DISCMARK=1`: `__DISC__` answered with GAME.DAT):** no change (101 reads, 0 draws). The disc probe is not the cause.
- Runs 34-40 together: input, notifications, memory figure, disc probe, files, jobs, GPU ring and interrupts are each ruled out as the waited-for condition. What is left (UNVERIFIED):
  a value in guest memory tested by the main state machine, found only by reading its code; or a mis-translated instruction in that code (as the memset case was).
  Next step: trace which functions the main thread executes per frame after Read#101 (a function-entry trace for the 36,000 functions is too heavy; sample the
  PC with GDB many times and histogram the guest frames, or enable `-finstrument-functions` on one GameCode unit).

## 28 November 2026 (night, later): runs 41-51, the wait status bug (loading continues)

- **Cause found (run 50-51):** `NtWaitForSingleObjectEx` returned 0 ("signaled") for every wait, also when it timed out, and with a zero timeout it did not even consume the semaphore
  (TCS code: `ctx.r3 = 0` unconditionally, `if (ms != 0 && WaitForSingleObject(h,0) != OBJECT_0) ...`). The engine's job/IO pump (`sub_8247D1B8` via `sub_82CFC2E0` ->
  `sub_82D02058` WaitForSingleObjectEx) polls queues with a zero timeout and takes 0 as "a node was dequeued" (258 = timeout on the Xbox). The LoadData job
  (`sub_827735C0`, pushed with `sub_824658A8` at the end of the init `sub_82777680`) therefore never made progress after the first files.
- **Fix** (`kernel_stubs.cpp`, `LSW_GAME_LOTR`, `LSWTCS_LOTR_WAITSTATUS=0` restores the TCS behaviour): poll once without blocking, wait only if not signaled and the
  timeout is not zero, return 0 when signaled and 0x102 on timeout.
- **Run 51 (build 41):** 400+ file reads (the log cap) instead of 101; load episode #2: 34 MB read in 13.6 s; no crash in 60 s. Still 0 draws, CP_RB_WPTR 31, game state word 0x83114BE4 still 0.
- **How it was found** (runs 41-49, all diagnostics): the main frame update `sub_824662C8` runs its pre-game path while the global at 0x82F51688 is 0 and the per-frame callback
  at 0x82F4A124 is null; the game flow job `sub_827735C0` ("LoadData") started on sched id 8 and parsed its first data object (`sub_82448E08` -> `sub_824A1A50` ->
  `sub_824A1098`), then waited in the IO pump `sub_8247DC70`. `[LOTRFLOW]`, `[LOTRSCRIPT]`, `[LOTRJOBQ]`, `[LOTRSEM2]`, `[LOTRPUMP]`, `[LOTRSTATE]` diagnostics were added
  (LOTR hooks; capped). Also found: `mftb` runs at 19.2 MHz (see run 38, still pending), `d:\__DISC__` probe fails (harmless, run 40).

## 28 November 2026 (night, end 3): runs 52-71, D3D submission path (loading works, still 0 draws)

- **Run 52-60 (builds 42-50): `VdIsHSIOTrainingSucceeded` returned 0.** The XDK D3D init treats 0 as "no link training" and takes the dev+11069 bit-1 "no ring submit" path,
  so `sub_82D0F880` dropped segments. Fix (`kernel_stubs.cpp`, `LSW_GAME_LOTR`): return 1 (`LSWTCS_LOTR_HSIO=0` restores). Segment submissions then reach the ring.
- **Runs 61-68 (builds 51-52): GPU waits.** `sub_82D0E980` (BlockOnFence), `sub_82D0E378` (phase wait), `sub_82D0E410` (ring window wait) are the LOTR equivalents of the TCS
  hook targets 822AE698/822AD6A0/822AD778 (TCS uses device offsets 10896/10908, LOTR has 11024/11036, mirror+4 phase, mirror+60 ring read pointer). New overrides in
  `lotr_game_hooks.inc` complete the waits (`LSWTCS_LOTR_GPUWALK=0` disables; `[LOTRFENCE]` log). New tool `tools/gen_fn_counts.py` + `lotr_fn_counts.inc`
  (`[FNCOUNT]` per-function call counters for the D3D region; rerun after adding hooks; `LSWTCS_FNCOUNT=0` off). Profiles added: lotr-nocap, lotr-mmfixed, lotr-autostart, lotr-discmark.
- **Runs 69-71 (build 53):** game state word 0x83114BE4 = 12, splash/cutscene resources load (`CutsceneResourcePacket::DoLoad`, `ProcessResources`), ~1000 swaps in 17 s, no crash.
  Still `[LOTRVD] ring: rptr 37 | CP_RB_WPTR 37`, `nvc0 draws 0`, ~12 `[LOTRSUBMIT]` calls overall. The render thread is not in a wait (`82D145D0 < 824E1D58 < 82546D38 < 824EAB48`);
  FNCOUNT shows 20-60k calls/10 s in D3D functions, so commands are recorded but not submitted.
- **Hypotheses (UNVERIFIED):** (a) recording goes through the per-CPU work queues (dev+11576+cpu*108, consumers `sub_82D1CB50` waiting on event 0x84005E38 that nothing sets);
  (b) the TCS kick/async-walk hook (TCS 822AE048) has no LOTR equivalent (`sub_82D0EE50`); (c) TCS D3D offsets inside the runtime (VdSwap interrupt block +10900 vs LOTR +11028, TILEDRAIN) are not ported.

## 28 November 2026 (night, end 4): runs 72-76, the D3D submission chain runs (draws reach the renderer)

- **Finding (runs 72-74, `[LOTRSUBMIT] path`, `[LOTRCHAIN]`):** the 12000+ calls of `sub_82D0F880` per run were never "only 12": the earlier count was the log cap. But only 6 reached the ring kick
  `sub_82D0EE50`. After the first submit with `r7=1`, `dev+11152` is non-zero (it is a running count, nothing resets it) and every later segment is not kicked: `sub_82D0F880`
  writes a 4-dword stub `{link, 0x8100xxxx|size, address, link}` into the command buffer and links it to the chain head (`r8[0]`) with `sub_82D0EB58`. The head's first segment holds
  `{callback 82D1BD08, argument = chain head}` and an INTERRUPT packet: the real GPU raises the interrupt, the ISR `sub_82D0E6B8` runs `sub_82D1BD08`, which kicks the
  next segments. So the ring is only fed from the interrupt.
- **Cause (runs 75-76):** two TCS-layout assumptions in the shared runtime, both reading `dev+10900` (XDK 6132) instead of LOTR's `dev+11028` (the pointer to the CP scratch block: +0 CPUs
  to acknowledge, +16 callback, +20 argument, as `sub_82D0E6B8` reads it): (1) INTERRUPT packets inside an IB were fired only for two TCS callbacks (`LSWTCS_IBINT=2`);
  (2) the SCRATCH_REG4/5 write-back (`pm4_reg_side_effect`, which delivers callback and argument to the ISR) stored through `dev+10900`.
- **Fix** (`kernel_stubs.cpp`, `LSW_GAME_LOTR` only): IB INTERRUPTs fire (`LSWTCS_LOTR_IBINT=0` restores "never"), `LSW_D3D_SCRATCH_OFF` = 11028 for the scratch block (TCS stays 10900).
- **Run 76 (build 58):** `[LOTRIRQ]` interrupts fire, `CP_RB_WPTR` 7275 -> 9675 (was 37), 17 kicks, **`nvc0 draws 316` per replay** (was 0). Then a guest-thread crash at 33.9 s:
  null access in `spv::Builder::createStore` <- `ShaderTranslator::TranslateControlFlowInstruction` (shader_translator.cc:773) <- `get_glsl` (gl_bridge.cc:215) <- `gpu_record_draw_impl`.
  The first draws reach the Xenia shader translator; one LOTR shader breaks it. NOT yet analysed.
- **Run 77 (build 59):** `gl_bridge.cc` `get_glsl` drops a draw whose shader exports to memory (`Shader::memexport_eM_written()`), because the translator's `ProcessAllocInstruction` stores to variables created only
  when memexport is supported (`Features(false)` here): that was the run-76 crash. `[GLBRIDGE] VS exports to memory (memexport), draw dropped` (one VS so far). `LSWTCS_MEMEXPORT_TRANSLATE=1` translates anyway.
  90 s without a crash: 2819 draws and 1.5 M vertices per replay, ~19 frames/s in the emulator (swap to swap 53 ms), game state word 12 (unchanged), 3 load episodes.
- **Run 78 (build 59, `profiles/lotr-shots.env`, `LSWTCS_SHOTAT`):** **first LOTR picture** (`private/runs/run78-build59/*/shot_800.png`): the LEGO / New Line legal screen with the red LEGO logo and text,
  textures decode correctly. It is **cropped**: the picture ends at x ~ 320 of 1280 (text cut at the right edge), logo at the left. Replays 1100/1400 (2793 draws) are black. Both UNANALYSED
  (candidates: viewport/scissor or EDRAM-resolve size taken from TCS assumptions, 1/4 width = 320; a fade/clear drawn last; the memexport VS dropped).

## 28 November 2026 (night, end 5): runs 79-80, the cropped picture (analysis in progress)

- **Run 79 (build 60):** new `[LOTRIRQ] new deferred callback` log (scratch block +16/+20 at each INTERRUPT). Callbacks seen: `82D1BD08` (the submit chain, arg = chain head), `82523D18` and `82523DE8`
  (game profiling counters, not tiling), `82D13830` (frame-rate statistics / VdSwap side). No TCS-style tiling callback (`822D2BA0`) has a LOTR counterpart among them.
- **Replay 800 draw list (run 78):** scene draws (#72, #121) run in a tile-sized target (`pitch=640 msaa=2`, scissor 0..640; 4x MSAA halves the width: 320 px), then a 1280x720 draw (#122) samples a 1024x1024 texture
  (format 18, base 0EB72000) and a 1280x720 resolve (#290). The legal picture is cut at x ~ 320, i.e. exactly one 640-sample tile at 4x MSAA, and the logo is ~0.56 of its normal width. HYPOTHESIS (UNVERIFIED): only the first predicated tile is
  executed/resolved, or the offscreen target holding the picture was resolved from tile 0 only.
- **Run 80 (build 60, `profiles/lotr-nopred.env`, `LSWTCS_PREDICATE=0`):** the game stops advancing (212 frames, no function counter changes after ~60 s). Predication must stay on; it does not explain the crop by itself.
- Next: read how LOTR's D3D drives tiles (BIN_MASK/BIN_SELECT packets 0x50/0x51/0x60-0x63 in the stream, the EDRAM resolve handling in the TCS walker) and compare the PM4 trace of one frame
  (`LSWTCS_PM4TRACE`) with a TCS frame; also the black replays 1100/1400 (2793 draws).

## 28 November 2026 (night, end 6): runs 81-87, the legal-screen picture (evidence, cause open)

- **Tiling is not the cause.** `[LOTRIB]` (new, `kernel_stubs.cpp`, first 150 IBs the ring walker runs): frame 0 runs the clear IB `1F0031A0` three times with bin select `80000003 / 0C / 30` and window offsets (predicated tiling works there);
  the legal-screen frames (swaps 10-14) run one 1156-dword IB once with select FFFFFFFF. `LSWTCS_GLUNTILEDBG` shows one segment (290 draws + 1 resolve) in replays 301/601/901. So the crop does not come from missing tiles; the earlier hypothesis is withdrawn.
- **The picture's texture** (draw #122, 1280x720 strip quad, `f6=88000002,0EB72052,007FE3FF,06A80D10,00000C03,00000A10`): tiled, pitch 32 (=1024), DXT1, endian 1 (8in16), 1024x1024, base 0EB72000. Its 512 KB hold 4100-5600 non-zero words per 32 KB, evenly over the whole range:
  the data looks complete (black DXT1 blocks are zero words). Yet the picture shows the logo/text squeezed ~3.2x horizontally and cut at x~320.
- **Not tied to the picture:** `LSWTCS_PREDICATE=0` stops the game (run 80). `[XGTILE]` (sub_82CFB8B0) leaves most 1024x1024 DXT1 destinations unchanged (before == after), i.e. it is not the producer of those pixels as called.
- Open: sampler/UV or vertex data of the quad (c0 / vertex fetch) versus the decode of an endian-1 DXT1 texture; compare with the original layout. Replay 1100/1400 black frames untouched.
- **Runs 88-95 (builds 66-72), after the parent session's advice to check the screen-space setup first:**
  - `[LOTRQUAD]` (4-vertex strip draws): surface pitch 0x500 (1280), no MSAA, `PA_CL_VTE_CNTL` 0x43F, viewport x(640,640) y(-360,360) (0..1280 x 0..720), window scissor 0..(1280,720), screen scissor 0..8192, window offset 0.
    The unit quad (vertices +-0.5, UV 0..1) times VS constants c6/c7 (1.4, 0.79) and the projection c0..c3 (1.429, 2.54) spans exactly -1..1: the draw #122 geometry is correct and full screen.
  - **The decoded texture is complete and correct** (`tools/probes/dxt1_untile.py` on a raw dump, `tex_1024_dxt1.bin`, endian 8in16): five logos (LEGO, Middle-earth, New Line Cinema, WB Games, TT games), the legal text and the Monotype logo. Its logo sits at the same pixels as in the screenshot (x 188-265, y 324-462):
    the screenshot is the texture at 1:1, cut at x=320. On a 1280x720 screen the full-screen draw would stretch it (x 1.25, y 0.70), so the screenshot is not the output of draw #122.
  - **`LSWTCS_GLPROBE=1` (`profiles/lotr-probe.env`): only draws #0 and #72 change the visible image, and exactly the left quarter (cells 0-7 of 32 in every row).** #72 is the RECT-list draw into the 640-sample, 2x2-MSAA target with scissor 0..640
    (`ps=y`, VS `CBB1D49CEFD86EF9`, PS `C2AE88DE8E13F895`); #122 changes nothing. So the legal picture is drawn by predicated-tiling passes of 4x MSAA (640 samples = 320 px per tile, four tiles across), and only the first tile's pass exists in the frame:
    the walker runs the scene IB once (`[LOTRIB]`, select FFFFFFFF). Where the other three tile passes should come from (tile list/replay by an ISR callback or a repeated IB) is the open question; the tiling callback of TCS (`822D2BA0`) has no known LOTR counterpart among the four callbacks seen.
- **Runs 96-99 (builds 73-76), the IB structure of a legal-screen frame (swap 405):** the walker's one big IB (1156 or 3550 dwords, it varies with timing) is not a tile loop: `BIN_MASK/SELECT` are only set to FFFFFFFF/3, `PA_SC_WINDOW_OFFSET` (0x2080) is written many times but always to 0,
  the per-tile registers 0x2318/0x2319 are set once. Its 39 nested-IB packets point at three small IBs (74 dwords with ops 2B/3B, 13 dwords, 48 dwords with 24 DRAW_INDX). The `INTERRUPT` packets (mask 04) in it carry the game's profiling-marker callbacks
  `82523D18/82523DE8` (argument = id<<16 | 1), not a tile step. **The surface register `RB_SURFACE_INFO` (0x2000) alternates between `14000500` (pitch 1280, no MSAA) and `0A020280` (pitch 640, MSAA 2 = 2x2)**, and draw #72 (the textured RECT list, ps=y) runs
  in the 640/MSAA-2 state, while the resolve #290 reads as pitch 1280 without MSAA. In EDRAM both layouts are 1280 samples wide (640 px x 2 samples), so the game may draw through the MSAA surface and resolve the same EDRAM memory as a plain 1280-wide image.
  UNVERIFIED hypothesis: our render-target emulation (`rt_color/rt_depth`, `DrawTarget`, `msaa_scale`, scissor/viewport scaled by `msx`) treats a 640-px MSAA surface and a 1280-px non-MSAA surface as different targets or scales the draw wrongly (the picture is the texture at 1:1, left quarter only).
  Next: check `msaa_scale` and `rt_color` key use for `surf_info`, and what the resolve takes as its source when the surface layout changed since the draw (TCS never had this case: it resolves from the surface it drew).
- **Run 100 (build 76, `profiles/lotr-nountile.env`, `LSWTCS_GLUNTILE=0` = no walk-time tile skipping, no merging):** the picture is identical (left 320 px, 1:1). Untile/tile-skip logic is not involved.
- **Correction to the MSAA hypothesis (read of `gl_rt.inc` and of the capture, before changing anything):** `msaa_scale` already puts 4x surfaces in full sample space (sx = sy = 2, RT width = pitch x 2 = 1280, keyed by EDRAM base), written for exactly this 640-pitch case (TCS Eden 2026-10-08).
  Draw #72 has no texture (`ps=y`, constant colour) and #121 `ps=n`: both are clears of the 4x surface. **The only textured draw is #122, into the 1280-wide, 1x RT at base 0**, and it samples `texture(sampler2DArray, uv + derived, lod)` with the UV from the interpolator (the PS has nothing unusual).
  The VS maths gives clip x = +-1.0003, y = +-1.003, w = 1: full screen, UV 0..1. So draw #122 should show the whole texture stretched; the screenshot shows texel (x,y) at pixel (x,y) for x < 320 (1:1), black elsewhere. `LSWTCS_GLPROBE` did not report #122 (the probe is not reliable for this RT).
  The 1:1/left-quarter result is not explained by the VS, the PS source, the surface scale or tile merging; candidates left: the host texture contents/sampling (GL texture built from this fetch constant: BC1, endian 1, pitch 32), early fragment tests/stencil from #121 and the 264 point draws (16x16 scissor), the shot readback itself.
- **Run 101 (build 76, `profiles/lotr-gldbg1.env`, `LSWTCS_GLDBG=1`: depth, stencil, cull, blend, colour mask and scissor off in every draw):** identical picture. So depth/stencil gating, blending and scissor are ruled out. Three runs (99-101) without a change.
  What remains is the content the draw samples (host texture built from the BC1/endian-1 fetch constant, the 8in16 handling in the shared decode path) or the readback/resolve of the render target. Proposed next evidence: save the host texture bound at #122 (glGetTexImage of the decoded level, as PNG) and the RT 1280x2048 after the draw.

## 28 November 2026 (night, end 7): runs 102-110, the crop is made by the resolve copy (draw #122 is correct)

- **Run 102-103:** `[GLPRESENT]` (new): the present shows the resolve target at the frontbuffer address (`swap_fb 94C9B000`, resolved targets `14903000` and `14C9B000`, both 1280x720). The texture at `0EB72000` is not involved in the address. `[GLRTDUMP]`: **colour RT 0 right after draw #122 holds the correct, full-screen picture** (107,349 non-black px, `rt_after_122.png`: five logos, legal text, Monotype, stretched to 1280x720).
- **Run 105:** at the end of the frame RT 0 has the full picture (107,349 px, rightmost column 1279); the present texture has 22,101 px, rightmost column 319 (`end_rt0_*.png` vs `end_present_*.png`).
- **Runs 106-110 (`[GLRESOLVE]`, in `do_resolve`):** resolve #291 is a plain 1:1 copy (mode 0, rect 0,0..1280,720, dest 0,0, no composite, no hand-over, no stitch regions, src and dst fmt 28). After the copy, **src and dst differ** (798,077 of 921,600 pixels equal), and dst is the cropped 1:1 picture.
  `LSWTCS_BLITFB=1` (new A/B, plain `glBlitFramebuffer` instead of the blit shader): the same cropped result (22,192 px). A copy of the same source into a freshly created 1280x720 texture: the same crop (22,101 px, col 319).
  **But `glReadPixels` of the source FBO right before shows the full picture.** So the picture is complete when the CPU reads the RT, and any GPU-side copy (shader sampling or framebuffer blit) of the same RT sees a cropped 1:1 picture of the DXT1 texture's decoded content (T at pixel (x,y), x < 320).
  UNVERIFIED reading: the GPU-side reads of the RT go through a path that is not coherent with how the draw wrote it (RT memory/compression/cache state: `lsw_nvc0_rt_compress` pool, texture cache not invalidated, or the RT memory shared with an earlier texture of the frame), only for this frame shape. TCS' same code works on the same emulator.
  Not yet done: the same frame with `LSWTCS_GLEARLYZ=0`, `LSWTCS_GLHANDOVER=0`, RT compression pool off, and a `glTextureBarrier`/`glMemoryBarrier` between draw #122 and the copy.
- **Runs 111-113 (builds 85-87), three more attempts on the GPU-side copy, no change:** `LSWTCS_GLEARLYZ=0 LSWTCS_GLHANDOVER=0` (`profiles/lotr-noearlyz.env`): same crop. `host_tex_free` now forgets the cached single/draw framebuffers of the freed texture name
  (`forget_fbo_on`, `LSWTCS_FORGETFBO=0` restores): same crop (a latent stale-framebuffer risk fixed, not this cause). `glMemoryBarrier(GL_ALL_BARRIER_BITS)` before the copy: same crop.
  Texture ids in the failing copy: source RT id 7, resolve target id 8, fresh test texture id 12. Open: why GPU-side reads (sampling, framebuffer blit) of RT id 7 return the cropped 1:1 DXT1 picture while `glReadPixels` of the same FBO returns the full stretched picture. Ideas not yet tried: compare ids of the DXT1 host texture of #122 with 7/8; read RT 7 through a sampling copy *before* #122 and after each draw to find the draw after which the two views diverge; run the 264 point draws (16x16 scissor, no colour) one by one.
- **Runs 114-118 (builds 87-91), (c) and the divergence probe:**
  - **(c) `LSWTCS_BOPOOL=0` (`profiles/lotr-nobopool.env`):** same crop. RT compression pools are off by default (`g_rt_pool` 0, A/B states Z/J only) and RT 7 (10 MB) is above the pool's 4 MB limit, so neither mechanism is involved.
  - **`[GLDIVERGE]`** (new, capture frames; after draws #121-#290): colour RT 0 (GL id 7) read through its FBO: 0 px after #121 (before the picture draw), 107,349 px after #122 and later. The same RT copied by our blit shader into a texture: **22,101 px (cropped 1:1 picture) after every draw, also after #121**, i.e. the shader-sampled view of RT 7 does not change with the draw at all.
  - The copy does write the destination (cleared green first: 0 green left, 899,499 black, 22,101 picture px); no GL error; blit program, viewport, scissor, colour mask and texture binding (unit 0 = RT 7) as expected.
  - Reading: sampling (and framebuffer blits) of RT 7 return a constant, older picture; only the render path and `glReadPixels` see the real content. TCS runs the same code on the same emulator, so this is a LOTR-specific allocation/aliasing pattern. Leading UNVERIFIED hypothesis: the emulator's (Ryubing) texture cache serves a stale texture for the GPU address range that RT 7 later shares with a freed texture (BO/VA reuse), an emulator artefact the console may not show. The only way to tell is a console run of the same frame (the new `[GLRESOLVE]`/`[GLDIVERGE]` lines report both views).
  - `--emu-args="--graphics-backend OpenGL"` makes the NRO fail to start in `emu_run.py` (not pursued).
- **Staging for a console run (local only, nothing copied to a device):** `tools/stage_console.py` (copy of recomp-playbook's generic tool, header names the source), `private/console/stage.json`, `profiles/lotr-console-crop.env`; `private/console/keep/TEST_REQUEST_m0.md` + `sdcard-manifest-m0.json` + `lotr-build91-m0.elf`, SD mirror in `private/console/sd` (NRO of build 91, `lotr/env.txt`). The NACP version is fixed at `0.0.1-m0`, so the label is `m0`; the request carries the NRO/ELF hashes. Game data is not staged.
- **Run 119 (build 92, `profiles/lotr-rtrecreate.env`, `LSWTCS_RTRECREATE=1`, off by default: every colour RT gets new storage and a new GL name each replay):** before #122 the sampled view is now 0 px (correct, fresh storage); after #122 it is 22,192 px, cols <= 319, while the FBO read is 107,349 px, col 1279.
  So the stale-cache/aliasing hypothesis is wrong (or at least not the whole story): the sampled view does follow the draw, but shows a different, cropped image of the same draw's output. The two views of one texture disagree after the draw: FBO read = full stretched picture, sampling = the DXT1 picture at 1:1 up to x=319.
  Remaining ideas: the draw may write the texture through two paths (e.g. the quad's pixel shader output vs an earlier/later write at 1:1), or block-linear layout differences between the render and sampler descriptors of the 1280x2048 array texture (handover `lsw_gl_texture_sample_height` patch); test: sample the RT after #122 through glGetTexImage and through a `texelFetch` compute-free path with a view of exactly 1280x720.
- **Run 120 (build 93):** `glGetTexImage` of RT 0 (texture path, no shader) after #122: rows 0-719 hold 22,192 px, cols <= 319 (the cropped picture), rows 720-2047 none; the FBO `glReadPixels` of the same texture: 107,349 px, col 1279. So the texture-side readers (shader sampling, framebuffer blit, glGetTexImage) all agree with each other (cropped) and only the FBO read path shows the full draw output. Next evidence is the console run (staged locally, not sent).

## 28 November 2026 (night, end 8): console 1 and the regeneration batch (runs 121-)

- **Console 1 (build 93, handheld, started from sphaira; logs `private/logs/2026-11-28_20-04-36/`):** the first hardware run. The NRO started, reached `_xstart`, `MmQueryStatistics` and both `[PHYS]` blocks, and crashed after 4 s (`crash.log`): the faulting instruction is `mrs x2, cntvct_el0`
  from `__rdtsc()` inlined in `__imp__sub_82CFC278` (the game's first `mftb`); stack `sub_8242DB98 <- sub_82465DB0 <- sub_82D5C630 <- sub_82D020E8 <- _xstart`. **Cause:** Horizon lets EL0 read the physical counter (`cntpct_el0`, libnx `armGetSystemTick`)
  but not the virtual one (`cntvct_el0`); XenonRecomp's `ppc_context.h` emits `mftb` as `__rdtsc()` = `mrs cntvct_el0`. The emulator allows both, so no emulator run could show it (19 reads of `cntvct_el0` in the build-93 ELF, in `sub_82CFC278`, `sub_82D23BE0` and others).
  The crash reports under `private/logs/*` (Forwarder / retroarch / ssx_tricky) are other homebrew; they were a detour.
- **Fix (build 94):** (1) new pass `tools/passes/timebase_mftb.py` (step 2b of `run_passes.py`): every `__rdtsc()` in `ppc_recomp.N.cpp` becomes `lsw_guest_timebase()` (50 MHz from `QueryPerformanceCounter`, kernel_stubs.cpp) with the declaration on line 2, as TCS's generated code has it;
  4 units (188, 190, 192, 193; 16 sites) changed; `ppc_context.h` untouched. This also gives the game its 50 MHz time base (run 38: game time ran at 0.384x). (2) `[IMPCOUNT]` reads `cntpct_el0` (it was a second `cntvct_el0` reader). (3) `lsw_switch_compat.h`'s `__builtin_ia32_rdtsc` (`mrs cntvct_el0`, only for the off-by-default
  `LSWTCS_MFTB_RAW`, same as TCS) is left as is; it is not in the build-94 ELF. (4) `tools/stage_console.py` (LOTR addition) disassembles the ELF and refuses staging when `cntvct_el0` is read anywhere outside `__builtin_ia32_rdtsc`; it prints the count (build 93: 19 hits; build 94: 0).
- **The other two regeneration items, in the same batch:** `sub_829F1418` bounds (`recomp/lotr_locals.toml`: `{ address = 0x829F1418, size = 0x50 }`, its last `bne` targets the next instruction, the fall-through `mr r3,r11; blr` was a separate function `sub_829F1460`, now part of it: 52,727 -> 52,726 functions, only that one gone; files 151-210 renumbered, so those units and the mapping rebuilt);
  `NtWaitForMultipleObjectsEx` status (`kernel_stubs.cpp`, `LSW_GAME_LOTR`, `LSWTCS_LOTR_WAITSTATUS=0` restores): 0x102 on timeout, `STATUS_WAIT_0 + index` for a wait-any, else 0; the zero-timeout case now also polls and consumes like the single-object wait (the TCS branch is unchanged under `#else`).
- **Regeneration:** `tools/regen.py --out private/gen/m04` (3.6 s, 0 unrecognized, 0 outside), `tools/passes/run_passes.py --raw private/gen/m04` (1m48), `--check` byte-exact; full build in the background (about 14 min this time: 207 units rewritten by the passes).
- **Run 121 (build 94, emulator, `profiles/lotr-shots.env`, 120 s):** boots to the legal screen and beyond (load episodes #3 and #4 reached, ~1,100 draws per replay, shots 400/600/800 saved); the legal picture is still cropped on the emulator (`[GLRESOLVE] src vs dest` 884,130 of 921,600 pixels equal).
  **New crash at 69 s** (`Invalid memory access at 0x0000000E0AE90000`, guest thread 67): PC `0x152acd0` = `__imp__sub_82C858A0` (the memcpy) called from `__imp__sub_824406E0` <- `sub_8245E390` <- `sub_82454B38` <- `sub_82468018` <- ... (a game load path; r3/r4 not yet decoded). With the time base now 50 MHz the game gets further than before, so this may be a new frontier rather than a regression. NOT yet analysed.
- **Restaged for the console (local, nothing sent):** `private/console/` with the build-94 NRO (56,903,877 bytes, sha256 `96a72a2c...6ba1`), ELF kept `lotr-build94-m0.elf` (`c9bb2c34...`), manifest, `LEIA-ME.md` updated (new hash/size and a note that build 93 died on the counter read).

## 28 November 2026 (night, end 9): console 2 (build 94 on hardware) and the 69 s emulator crash

- **Console 2 (`private/logs/2026-11-28_20-41-29/`, two sessions 20:41:03 and 20:41:29, both the same):** the game ran about 4 s on the Switch (handheld, sphaira): boot, D3D init, the GPU chain (`[LOTRIB]`, `[LOTRIRQ]`), threads 1-10, audio, then the first reads of `GAME.DAT`, then `[GAMEOOM] heap 0x82F31740 requested 3389603920 bytes`
  (the game's own out-of-memory handler: it tries to write `update:\MEMDUMP_OUT_OF_MEMORY.TXT`) and a crash at `+0x1C6E210` (`__imp__sub_82485138`, `lbz r8,3(r11)` with r11 = [r31+48] = 0x00100000, the result of a 1 MB allocation `sub_824334A0` whose OOM handler had run; frames up to `sub_82777680`). The crash handler works and the log is complete.
- **Cause found in the reads:** `[LOTRIO] Read#2` (4 bytes at the position that is the first dword of the file, 0x662F2A67 = 1,714,858,599, near the end of the 1,714,858,271-byte GAME.DAT? that position is inside the file) returns `CF133DD6` on the console and `FBFFFFFF` on the emulator (and in the file on the PC: `FB FF FF FF 10 20 00 00`);
  Read#3 `0594A03C` vs `10200000`. The bytes `CF133DD6` and `0594A03C` do not exist anywhere in the PC's GAME.DAT, so the console read returned data that is not in the file. The count the game takes from it becomes a 3.39 GB allocation, the game's OOM handler runs, the following parser crashes.
  Reads at small offsets are right (Read#1: the 8 header bytes match). So reading at an offset of ~1.7 GB through `SetFilePointerEx` + `ReadFile` (lseek/read on Horizon's fsdev) gives wrong data, or the SD card's copy is damaged there. UNVERIFIED which.
- **Diagnostics added (build 98, emulator run 125 matches the PC):** `[LOTRIO] Read#N pos0=` (position before each read) and `[LOTRIO] FILECHECK` at the first open of GAME.DAT: FNV-1a of the first 1 MB, the 8 bytes at 264, the file size, FNV-1a of the last 1 MB and the 8 bytes at 0x662F2A67, all read straight from the host file.
  PC reference: first 1 MB `460B5F37AE164296`, bytes at 264 `FB FF FF FF 00 00 00 00`, size 1714858271, last 1 MB `23CA12DCABE28CCB`, 8 bytes at 0x662F2A67 `FB FF FF FF 10 20 00 00`. On the console a difference tells a bad SD copy (compare also by hash on the PC side) or an fsdev/offset problem. NOT staged for the console yet.
- **The 69 s emulator crash (run 121, memcpy of guest 0x3F690000)** did not reproduce in run 122 (120 s, build 95, `[LOTRMEMCPY]` print hook: no hit) nor later runs; it looks timing-dependent. Parked.
- **Correction (from the lead session):** the offset in the first dword of GAME.DAT, 0x662F2A67, is 1,714,367,079 (491,192 bytes before the end of the 1,714,858,271-byte file), not 1,714,858,599 as written above; the bytes there on the PC are `FB FF FF FF 10 20 00 00`.
- **Build 98 staged for the console (local only):** NRO 56,903,877 bytes, sha256 `ae4d47eb00dc8e2f6a4a5372bd1a3d6b9c89e232581b0e5919ab596e26c109b4`, ELF kept `lotr-build98-m0.elf` (`1590721f...`), guard: 0 `cntvct_el0` reads; `LEIA-ME.md` updated (check the card first, replace only `lotr.nro`, FILECHECK lines).

## 28 November 2026 (late night): console 3, GAME.DAT on the card damaged at its end; fingerprint check at boot

- **Console 3** (build 98, handheld, `private/logs/2026-11-28_20-57-29/`): same crash at ~4 s as console 2. `[LOTRIO] FILECHECK`
  reads the card file directly (runtime Win32 layer = plain libnx `open`/`lseek`/`read`): first 1 MB FNV equal to the
  emulator's (460B5F37AE164296, truncated-basis FNV of that diagnostic), size equal (1,714,858,271), last 1 MB different
  (console 92F69629F9491D94, emulator 23CA12DCABE28CCB), 8 bytes at 0x662F2A67 = CF 13 3D D6 05 94 A0 3C on the console vs
  FB FF FF FF 10 20 00 00 in the PC file. Those console bytes occur in none of the six DATs (full scan).
- **Cause (evidenced, not yet confirmed by a recopy):** the card's copy of GAME.DAT is damaged near its end. Our read path
  is the same one TCS uses on the console for its game.DAT past 2 GB. Next on the console: delete and recopy GAME.DAT (and compare
  the other DATs: PowerShell hash compare given in chat).
- **Fingerprint check at boot** (`platform_switch.cpp`, `lsw_switch_check_game_files`): FNV-1a 64 of the first and last
  64 KB of each GAME*.DAT against the World release's values; a mismatch shows the "Damaged game files" screen naming the
  file to recopy, instead of a crash later. 768 KB read. `LSWTCS_DATCHECK=0` skips it. Run 126 (build 99) used the
  diagnostic's truncated FNV basis by mistake and showed the screen for all six files (the screen path works); run 127
  (build 100) with the correct basis: all six "ok", first guest frame at 6.7 s.
- Console package restaged with build 100 (`private/console/`, NRO sha256 b6a4885c..., ELF kept as
  `keep/lotr-build100-m0.elf`; build 98's ELF restored to `keep/lotr-build98-m0.elf`), LEIA-ME updated. The 69 s emulator
  crash stays parked; the legal-screen crop still waits for a console run.


## 28 November 2026 (late night, 2): runs 128-134, from the legal screen onward (emulator only)

- **Run 128 (build 100, `lotr-shots.env`, 300 s):** the emulator itself exited at 45 s: `NvIoctlNotImplementedException` on nvhost-gpu ioctl 0x80804816 = `nvioctlChannel_GetErrorInfo` (found by disassembling libnx).
  Caller: our slow-kickoff diagnostic `__wrap_nvGpuChannelKickoff` (`bo_check.cpp`), which asks the channel for its error info when a kickoff takes 100 ms or more. Ryubing does not implement it. Not a game problem.
  **Fix (build 101):** the two error queries run only with `LSWTCS_KICKERR=1` (hardware diagnostic, off by default); the timing line still prints.
- **Run 129 (build 101, 300 s) and run 130 (110 s + GDB at 100/110/120 s):** no crash. The game gets through load episodes #1-#4 (swaps up to 1104, ~73 s) and then idles: game state word 0x83114BE4 = 12 (0 -> 7 -> 10 -> 12 by replay 480, then constant),
  316 draws per replay, no file I/O, game frame counter and dt advance (14250 replays in 279 s), picture identical (md5) at replays 400 and 3000: the cropped legal screen. Jobs pushed on the game's queue: LoadData (827735C0), StaticLoadSplashSequence x2, Ident, Ident_tt, Loading_Screen_default, titles,
  CutsceneResourcePacket::DoLoad x4, StreamingLevel::Unload x2 (no further pushes later). GDB: the main thread runs the frame loop; ~12 guest threads wait in sub_82D02058 (event wait wrappers); the thread running the Unload job (`sub_8277ADB8`) sits in `sub_82B41588` -> `KeDelayExecutionThread` in all three samples.
  `sub_82B41588(q)` takes the head item [q+136] and polls (sleep 10 ms) until [item+100] == 2 and frame - [item+108] >= 2. Build 102 `[LOTRQWAIT]` (print only): the queue head is 0 while it sleeps, i.e. the item is the local one it already dequeued; its fields are not visible from the hook. **What state 12 waits for is still open.**
- **Run 131 (build 102):** emulator died at 55 s: `Invalid memory access at 0x0DCB900000` = guest 0x00100000 (guest window base 0xDCB800000), thread 68, PC `sub_82CFB198` (vector copy) <- `sub_82CFB3C8` <- `sub_82CFB8B0` (XGTile hook) <- `sub_82544FB0` (texture loader) <- `sub_824DD750`.
  The fault is 1 MB past 0xDCB800000; the XGTile call made just before had 0x570 x 0x5C8 DXT1 (= 1 MB) with valid pointers, but the log filter (`r3 >= 0x400`) hid calls with smaller r3, so the failing call's arguments are not known. Same address class as run 121 (69 s) and run 7 (writes near guest 0x00100000, then a heap allocation that returned 0).
  Registers hold the strings "update:\MEMDUMP_OUT_OF_MEMORY.TXT" (left over from the game's OOM handler in an earlier call; no `[GAMEOOM]` line printed in this run).
- **Runs 132-134 (builds 103, 105; 150 s, 110 s, 110 s):** no crash (so 2 crashes in 8 emulator runs of builds 94-105: 121 and 131). Build 103 prints every XGTILE call. Build 105 (diagnostic only; **no skip by default**, `LSWTCS_LOTR_XGGUARD=1` makes it skip):
  `[XGTILEBAD]` when r8/r9/r10 is below 0x10000000 (arguments, lr, five return addresses from the guest stack) and `[LOTRALLOCBAD]` when the allocator `sub_824334A0` returns a value below 0x10000000. Neither line appeared in runs 133-134. **Origin of the low pointer: unknown.**
- Where the game stops: legal screen (cropped), state 12, idle. Main menu NOT reached. Not worth a console test yet for the menu; the crop question still needs one.

## 29 November 2026 (early): run 135-136, render-target height test (crop; inconclusive)

- Test switch `LSWTCS_RTH=<rows>` (`gl_rt.inc`, default 2048 = as before; read on first use, because env.txt is applied after static initialisation: run 135 with the first form still created 1280x2048 targets) sets the height of every render target. Idea: the texture-side and framebuffer-side views of the 1280x2048 colour target disagree
  (end 7); a different block-linear height might change that.
- **Run 136 (build 107, `profiles/lotr-rth1024.env`, 1024 rows):** targets are 1280x1024 now, but draw #122 writes 0 px (`[GLDIVERGE]`: read directly 0 px, sampled 0 px), shots at replays 400/600/800 are black, and the emulator died at 72 s with `Invalid memory access at 0xE01370000` (the guest-0x00100000 class of runs 121/131, owned by the state-12 session).
  So the backend depends on the 2048-row height elsewhere (viewport/scissor row mapping); the test says nothing about the crop. Not pursued; the console run (build 100 or newer, after the SD copy is fixed) still decides whether the crop is emulator-only.

## 29 November 2026: console 4 (build 100, handheld, first console run that reaches the game)

- Log copied to `private/runs/console-4-build100` (card folder `2026-11-29_02-04-18`): six `GAME*.DAT` fingerprints "ok", FILECHECK ok (the recopied GAME.DAT fixed console 2/3), 930 replays in ~273 s, no crash.
- **The legal-screen crop is emulator-only:** `shot_300.png` shows the complete screen (five logos, all text lines). `[GLDIVERGE]` draw #121/#122: RT0 read directly 42,762 px (col 1279) = sample-copied 42,762 px (col 1279); `[GLRESOLVE]` src vs dest 921,600 of 921,600 equal in 25 captures (6 captures read 0 equal, not analysed). The crop work (runs 93-137, including the Vulkan backend check, run 137) is closed; the crop A/B console profile was dropped.
- After the legal screen the game shows the intro scene (`shot_400.png`: "Skip (Y)", very dark), then repeats 2,790-2,910-draw frames (replays 347-930) with a nearly black picture; the main menu is not reached (state 12 idle, see runs 129-134).
- Frame time (handheld, GPU 460.8 MHz, `[CLOCK]` gpu_load 96.6-99.7 %): `[CHAIN]` heavy frames swap-to-swap p50 383-388 ms (stable), replay 33.5 ms, game 72.5 ms; GPU 383 ms per heavy frame (`[GLGPU]`): plain draws 365 ms (1,896), four passes (4, 10, 5, 11) 354 ms. TCS heavy handheld frames are 29-34 ms. Analysis in the shared notes (`console4-perf.md`); next round proposed in `profiles/lotr-console-perf.env` (not staged).

## 29 November 2026 (night): runs 135-140, the state-12 stall is game logic (the same on the console)

- **Run 135 (build 106, `LSWTCS_AUTOSTART=2` = Start, A, Y in turn, `profiles/lotr-autoy.env`):** no change, the legal screen stays (emulator). A third crash of the guest-0x00100000 kind (72 s) **with `[GAMEOOM]` lines first**: `heap 0x82F31740 requested 2608 bytes from "NuAlignedBuffer"` (20 times) and `[LOTRALLOCBAD]` = `sub_824334A0` returning 0 for 432..2928-byte requests (lr 8245BC08).
  So the low-pointer crashes (runs 121, 131, 135; 3 of 9 emulator runs) follow an exhausted game heap (144 MB, sized from `MmQueryStatistics`): a null allocation result is used as a pointer. Why the heap fills up at ~70 s in some runs only: unknown.
- **Runs 136-138 (builds 106-107):** this GDB has no Python (`info locals` per thread is not possible). `[LOTRQWAIT2]` (a copy of the generated `sub_82B41588` with a print in its sleep branch) shows the item it waits on: `[item+100]=0`, `[item+108]` = the current frame, i.e. the item is stamped every frame and its state word never reaches 2; it waits for `[100]==2` and two frames since the stamp.
  The sleep branch is not reached in every run (run 137: never; run 138: from ~90 s), so the earlier GDB samples at 100-120 s caught a real, long wait, but it is not constant.
- **Runs 139-140 (builds 108-109):** the per-frame function `sub_8277D1D8` pushes the job `ProcessResources` (lr 8277D528) only when `[q+120] == 0` (job list of queue 9898CED4 empty, `sub_8243ECF8`) and `[[82F30E30]+8] > 0` (`sub_82781BF8`). **Console 4 pushes `ProcessResources` right after the 4 `CutsceneResourcePacket::DoLoad` jobs; the emulator pushes two `StreamingLevel::Unload` jobs (lr 8277C8B8, from `sub_8277CA90`, which unloads a level whose state byte [level+300] is not 3) instead, and the queue never empties:**
  `[q+104]=2` pending, `[q+120]` = head node 98984058 = job 8277ADB8 (Unload) forever. `sub_8277CA90` is called twice per frame from `sub_8277D7E0` (command loop over [mgr+148]) with the level 97864714 and returns 7 (in progress) each time.
  Later (lead session, from console 4's log): the console is stuck in the same state (state 12, screenflag 1, 2,793 draws), so this is game logic, not an emulator artefact; what stores 2 into [item+100] is being read statically by the triage session.
- Diagnostics added (print only): `[LOTRPROC]` (queue state per frame, head job nodes every 600 frames), `[LOTRUNLOAD]` (callers of `sub_8277CA90`), `[LOTRQWAIT2]`, `[XGTILEBAD]` / `[LOTRALLOCBAD]` (build 105; the XGTile skip is off by default, `LSWTCS_LOTR_XGGUARD=1`).

### 29 November 2026 (night): aligned tile merge (switch, default off), runs 138-140 (emulator, build 108)
- Console 4 capture analysis (see shared notes `console4-perf.md`): the intro scene is 2-tile predicated tiling (rows 0-511 / 512-719), 907 world draws in each tile, but 173 vs 51 EDRAM clear quads, so the segments differ in length and `plan_untile` never merged them (`untiled: 0 tile groups`). Expected gain of merging ~40 ms of 383 (two-point fit, unverified).
- Code: `plan_untile` `aligned_tile()` (`LSWTCS_GLUNTILEALIGN=1` or A/B state `u`; default off): later tiles are matched by their world draws (equal keys one by one), clear quads by world-draws-before and base key; unmatched tile-0 clear quads stay; every clear quad of the later tile must match, else the group is refused. Off: behaviour unchanged.
- Runs 138, 139 (`profiles/lotr-untilealign.env`: ALIGN=1, UNTILECHECK=60, UNTILEDBG): the emulator died at 57-72 s (`Invalid memory access` 0xE0B000000 / 0xDD4969000, guest thread 49) with 1,100-1,266-draw frames; no aligned group formed (`[GLUNTILE] rejected ... content 44/57/120`: the emulator's frames at that point have mixed viewport bottoms in tile 0). Run 140 (same build, `lotr-shots.env`, align off): no crash in 140 s, reached 2,791-draw frames (replay 2400). Not shown whether ALIGN=1 causes the deaths (the code runs on the render thread only; 2 runs of 2), nothing shown about image equality: the 2,793-draw scene was not reached with ALIGN=1. Needs the console (states `Mu`, `MuV` in the A/B) or one more emulator run with ALIGN=1.
- A shared `private/emu.lock` protocol exists with lotr-advance (build + emulator steps); the lock was removed after each of my steps.

## 29 November 2026: runs 141-142, the static TLS block (PCR+0): the Unload/ProcessResources stall is gone

- **Run 141 (build 110):** `[LOTRADDREF]` (hook on `sub_82B42478`, the AddRef) shows every item taking the "post a job" path (`[item+104]` gets the 0x80 flag, `[item+100]` stays 0), all on sid 8, and `[LOTRJOBRUN]` shows exactly one executor loop (`sub_8246CCF0`, sid 8) in the whole run: the thread that runs the jobs posts jobs for itself and then polls for their result (`sub_82B41588`).
  Cause (from the triage session's static read, confirmed by these prints): the game reads its current-thread descriptor as `[[r13]+4]`, through the XEX's static TLS block (PCR+0, 23 sites, e.g. the owner-thread test `sub_8245D688`). The runtime left PCR+0 = 0 for every thread, so all threads shared guest word 0x00000004 (a mapped stray page).
- **Fix (build 111):** `lotr_pcr_static_tls` (`kernel_stubs.cpp`, `LSW_GAME_LOTR`, off with `LSWTCS_LOTR_PCRTLS=0`): the main thread's and every ExCreateThread thread's PCR gets a static TLS block at PCR+0x300 filled from the XEX's TLS raw data; PCR+0 points to it. The TLS info (slot count, raw data address 0x83150400, data size 8, raw data size 8) is read from the XEX header (key 0x20104, `lsw_xex_image.cpp`, `g_lsw_xex_tls_info`). `[PCRTLS]` and `[LOTROWNER]` print it.
- **Run 142 (build 111, `lotr-idle.env`, 120 s):** no crash, no `[GAMEOOM]`. Items now load synchronously (`[item+100]` = 2 at AddRef), no `StreamingLevel::Unload` and no `CutsceneResourcePacket::DoLoad` jobs are pushed, the job queue is empty (`[q+104]`=0, `[q+120]`=0). Draws per replay now reach ~2790 from replay 600 (the console 4 frame; before: 316). `state[83114BE4]` still reads 12 and `[[82F30E30]+8]` = 0 (no resource to process), picture at replay 400 still the (cropped) legal screen. Whether the intro cutscene / title follows: next run.
- **Run 143 (build 111, `profiles/lotr-autoy.env` = Start/A/Y in turn, shots at 800/1500/3000/5000, 240 s):** no crash, no `[GAMEOOM]`. Replay 400-800: the cropped legal screen; from replay ~1000 ~2790 draws per replay (2793, 2791, 2740 alternating, the console 4 frame) and the shots at 1500 and 3000 differ from each other but are black (max channel value 3 of 255, 0 pixels above 8): the dark intro frame of console 4, now on the emulator.
  `state[83114BE4]` stays 12. Unknown: whether the dark frames are a real night scene or a rendering fault (lost light/tonemap pass, texture-side RT reads as in runs 105-120), and whether Y skips the cutscene (the pad press is not logged to stdout).

## 29 November 2026: console 5 (build 111, handheld, logs `private/runs/console-5-build111/`, original in `private/logs/2026-11-29_11-25-25/`)

- **The game got past the dark frame on hardware.** Replay 400: the same dark scene; replay 800 (`shot_800.png`): the intro cutscene with **"Skip (Y)"** at the bottom right (black background, fade-in); from replay ~1000 the draw count changes (839, 843, 845, 741, 1044 per replay; before: 2790), i.e. the game moved on to other content. Six load episodes (`[LOADEP]` #1-#6, swaps up to 1622). `[PCRTLS]` blocks per thread as in the emulator.
  So the static TLS fix (PCR+0) is what let the game continue on the console too; console 4 (build 100) was stuck at 2,793 draws.
- **Crash at 131 s (replay 1860):** `[GAMEOOM] heap 0x82F31740 requested 1804..3044 bytes from "NuAlignedBuffer"` (14 times; `[LOTRALLOCBAD]` = `sub_824334A0` returned 0, lr 8245BB70/8245BC08, sid 8), the game tried `update:\MEMDUMP_OUT_OF_MEMORY.TXT` (create failed, expected), then `crash.log`: PC `__imp__sub_825736E0` (+0x20103F0) <- `sub_82573808` <- `sub_82575D80` <- `sub_824D3478` <- `sub_82442D88`
  <- `sub_824A1098` <- `sub_824A1AA8`, fault address 0x6C540F8AF (a 64-bit value: base + a bad guest pointer, i.e. the null/garbage buffer from the failed allocation used as a pointer). Same pattern as the emulator crashes of runs 121/131/135: **the game's 144 MB main heap runs out and a null result is used.** This is now the blocker on both emulator and console.
- Correction to the emulator notes above: `shot_*.png` with md5 `4b9f2b10...` is the **black** frame, not the cropped legal screen; the cropped legal screen (emulator) is in the shots of runs 129 and 135 only (replay 400-800 of builds before the TLS fix).
- On the emulator (run 143) the Skip text is NOT drawn (shot_800 is black, the draw count stays 2790), while on the console it is: the emulator's rendering of this scene is still wrong (the texture-side reads of render targets, runs 105-120, are the suspect).
- Next: what fills the game heap (a leak of the freed-later items now that loads are synchronous? the 144 MB budget derived from `MmQueryStatistics`?). The OOM report (`sub_82432C90`) formats "Largest Fragment" and "Free Bytes": print them.

## 29 November 2026: runs 144-145, the game heap is too small (emulator, build 112)

- `[LOTRHEAP]` (new, print only; calls the game's own heap queries `sub_8242CE98` largest fragment / `sub_8242CF40` free bytes on heap 0x82F31740 every 120 frames): **free 24.7 MB at frame 0, 22.7 MB at 120, 14.9 MB at 360, 5.5 MB at 600, 4.4 MB from replay ~840 on and flat for the rest of the 240 s (run 144; no `[GAMEOOM]`, no crash).**
  So the heap is almost full after the intro load, and the console (run 5, more content reached) ran out at 131 s. The game asked for a 400 MB heap in run 4 (`0x19000000`); the physical pool gives it 144 MB (`[PHYS] block 0x10000000` = the game's 256 MB GPU block at 0x86011000, then `0x8FE0000` = 144 MB at 0x96011000, the pool ending at 0xA0000000 = `LSW_GUEST_PTR_TOP`, the 512 MB window).
- **Run 145 (`LSWTCS_PHYSLO=0x84800000` via `--env`):** no effect (same `[PHYS]` blocks, same 24.7 MB at frame 0): the switch is not read in this path (UNVERIFIED why; it was evaluated before env.txt or the profile line is ignored). The extra gain would only be 24 MB anyway.
- **Open decision (touches the guest memory layout, LOTR only):** the game needs about 3x the heap. The 512 MB window (0x80000000-0xA0000000) cannot hold it; an address range above it or the existing on-demand range `LSW_VEXT_LO-LSW_VEXT_HI` (0x60000000-0x70000000, 256 MB, mapped at the first use) would need the game's second physical block (the main heap) to be served from there, with the runtime pointer checks (`lsw_gptr80/82`) already accepting it. The console only allows a few run-time mappings (log136), the 64 MB pool is mapped at once.

## 29 November 2026: runs 146-148, a bigger game heap (builds 113-114, emulator) and console 6 staged

- **Lead's decision (from the session that started this one):** the 400 MB heap request was an artefact of our first MmQueryStatistics; a real 360 gives about 190-200 MB; stay inside the 512 MB guest window (already backed), no new host RAM, not the VEXT range for the heap (GPU-visible data in the main heap, `va & 0x1FFFFFFF`).
- **`LSWTCS_PHYSLO` was ignored** (run 145): `g_phys_bump` was a static initializer, evaluated before env.txt was loaded. Now set lazily at the first physical allocation / availability query (`phys_bump_init`, kernel_stubs.cpp).
- **Run 146 (PHYSLO=0x84800000):** `[PHYS]` heap block 0xA7E0000 = 168 MB (was 0x8FE0000 = 144 MB), `[LOTRHEAP]` free 49.3 MB at frame 0, minimum 28.9 MB (was 24.7 / 4.4).
- **Run 147 (PHYSLO=0x84000000, LSWTCS_VEXTRA=1):** heap block 0xAFE0000 = **176 MB**, free 57.5 MB at frame 0, **minimum 32.4 MB**, no `[GAMEOOM]`, no crash in 99 s; the emulator now reaches the 1044-draw scene that console 5 showed after the cutscene (state word still 12). `[VHEAP] reservation of 1024 KB after the image at 83600000` (virtual reservations now come from the 10 MB after the stack).
- **Defaults (build 114, LOTR only):** physical blocks start at 0x84000000 (was 0x86000000), `LSWTCS_VEXTRA` on (`=0` off), `LSWTCS_PHYSLO` overrides. **Run 148 (build 114, no env switches, `lotr-autoy.env`, 180 s):** `[PHYS]` blocks 0x84011000 / 0xAFE0000 as in run 147, minimum free 32.4 MB over 6210 replays, no `[GAMEOOM]`, no crash, ~1044 draws per replay from replay ~1000.
- **Console 6 staged (local only):** `private/console/` with build 114 (NRO sha256 `1e1ae4ba...5430`, 56,920,261 bytes, ELF kept `keep/lotr-build114-m0.elf`), env.txt unchanged from test 5, `LEIA-ME.md` rewritten for test 6.
- Not done: the emulator still does not draw the "Skip Y" scene (parked, the console does); the heap still needs ~190-200 MB per the lead's estimate, so the console's minimum free (`[LOTRHEAP]`) decides whether 176 MB is enough.

## 29 November 2026: console 6 (build 114, handheld, logs `private/runs/console-6-build114/`, original `private/logs/2026-11-29_12-08-14/`)

- **No crash in 421 s (6840 replays), no `[GAMEOOM]`, no `crash.log`.** `[LOTRHEAP]`: 57.5 MB free at frame 0, minimum **32.4 MB** from replay ~2280 on, flat: the 176 MB heap is enough for what the game has loaded (identical figures to the emulator runs 147-148).
- **The game logic reaches the level:** replay 800 the cutscene with "Skip (Y)" (as console 5), replay 1500 a "Load Successful" message (`shot_1500.png`, blue text on black), job names `1_1Prologue_IntroA` / `1_1Prologue_IntroB` (level jobs), `ProcessResources`, six load episodes (`[LOADEP]` #6: 67 MB read at swaps 1602-1801). 16 jobs pushed, queue empty at the end (`[q+104]`=0, `[q+120]`=0).
- **From replay ~1800 (144 s) to the end the picture is black with 1044 draws per replay** (`shot_3000/5000` = the black frame, md5 `4b9f2b10...`). The game itself keeps running: frame counter 6483, dt ~48 ms (~20 fps), game time advancing, `state[83114BE4]` = 12, no stall. So the remaining problem is the picture (dark scene or lost lighting/tonemap pass, the dropped memexport VS, texture-side reads of render targets), not the game logic.
- The emulator reaches the same state (1044 draws, black) in run 148 (~100 s), so the black frame can be analysed pass by pass on the emulator.

## 29 November 2026: run 149 (build 115) the black 1044-draw frame, pass by pass; console 7 staged

- New diagnostic `LSWTCS_GLDUMPAT=auto|n,n,...` (gl_backend.cpp, `profiles/lotr-dump.env`): after those draws of a capture frame it reads colour 0 of the draw framebuffer and prints `[GLDUMPAT] draw #N: ... pixels not black, max channel, mean`, saving `dump_N.png`.
- **Run 149 (emulator, replay 1500/2500 captures, ~1000-draw frame):** the draw framebuffer is black through draw #445 (shadow/depth/G-buffer-like passes, bloom chain 640 -> 20 px), first non-black at #480 (4676 px, max 3), and from #576 on the framebuffer holds content (659,863 px not black, max 255; #756: 343,559; #1000: 660,036). The dumps look like intermediate buffers (bands, flat colours: `dump_1000.png`, `dump_808.png`), not a picture yet.
  **But the resolve copies still see the 320-px crop** (`[GLRESOLVE] ... after copy: dest 3998 non-black px (rightmost col 319); source RT 1280x2048 fmt 28 had 4816`): on the emulator the final resolve of this scene is cropped exactly like the legal screen (runs 105-120), so the emulator cannot judge the final picture.
  **On the console (run console 6) the same resolve reports `source RT ... had 0` and `dest 0 non-black`**: the colour RT really is black there (a rendering/state difference, not the crop). So the next evidence has to come from the console: where does its pipeline turn black?
- **Console 7 staged (local only):** build 115 (NRO sha256 `ad1ae5bd...2bc42`, 56,920,261 bytes, ELF `keep/lotr-build115-m0.elf`), `lotr/env.txt` now with `LSWTCS_GLDUMPAT=auto` and shots at 800/1500/3000/5000 (`profiles/lotr-console.env`), `LEIA-ME.md` for test 7 (logs to `private/runs/console-7/`).

## 29 November 2026: console 7 (build 115) crashed at 11 s (logs `private/runs/console-7-build115/`)

- Crash at replay 510 (frames.log 11.2 s), the legal-screen phase, before any capture frame (SHOTAT starts at 800, so `LSWTCS_GLDUMPAT` was not active): `crash.log` pc `nvAddressSpaceUnmap` (libnx address_space.c:93) with `far=0x58`, `x0=0x58` = `&device->addr_space` with a NULL `device`, called from `nouveau_bo_del` <- `nouveau_bo_ref` <- `pushbuf_flush` <- `nouveau_pushbuf_kick` <- `nvc0_flush` (Mesa) <- `fence_sync`; the outermost frame in `bo_check.cpp:488` (`__wrap_nouveau_bo_ref`).
  Reading (UNVERIFIED): a `nouveau_bo` whose memory was already released/zeroed (device pointer 0) is released again by the pushbuf flush: a buffer-object lifetime problem on the host side (the emulator does not run this driver, so no emulator run can show it). Consoles 4, 5 and 6 (builds 100, 111, 114) ran 273-421 s without it; so far one crash in four console runs, i.e. rare or timing-dependent.
- Suspects in our code: the texture storage pool's last-reference path in `__wrap_nouveau_bo_ref` (on by default, `LSWTCS_BOPOOL=0` off; `[BOPOOL] pool on` in this log) and the new per-pass dump (not active at that time, ruled out). Not changed yet: one crash is not enough to name a cause.

## 29 November 2026: console 7b (build 115, no crash) and run 150

- **Console 7b (`private/runs/console-7b-build115/`, 562 s, 6870 replays, no crash, no `[GAMEOOM]`, heap minimum free 32.4 MB):** `[GLDUMPAT]` on four capture frames (replays 800/1500/3000/5000), draw framebuffer colour 0, non-black pixels / max channel. Replay 800 (cutscene): black to #480, then 1k px (max 254, sparks), #756 71k, #1000 200k. Replay 1500 ("Load Successful"): black to #480, 136k px from #576, #1000 325k. **Replay 3000 (1044-draw frame): zero through #1000.** Replay 5000: #480 4k px max 230 (`dump_480.png`: red embers on black), #631 109k px max 255 (`dump_631.png`: noise in a 160-px-wide strip, a suspicious intermediate buffer), #635 47k, then zero from #660 to #1000.
  The scene pass draws (embers); the post/composite passes from #632 (full-screen 1280x720 draws #632/#634/#635/#660/#757/#758/#808 after the 640 -> 20 px bloom chain #601-631) end black or write black. Real dark scene vs lost composite is open.
- `[GLBRIDGE] 11708C9DCC609E7F: VS exports to memory (memexport), draw dropped` appears once, at swap 609 (VS `9E10D1C39A24E18B`, 84 dwords), i.e. when the scene starts; the draw index is not logged.
- **Run 150 (emulator, build 115, `LSWTCS_MEMEXPORT_TRANSLATE=1`):** the emulator exited at 30 s, `Invalid memory access at 0x0` in a guest thread (the translator's memexport store path, as run 76); no capture frame. Translating memexport is not usable as is; supporting it needs real memexport support in the shader translator.
- Written: `docs/04-learnings-and-problems.md` (learnings, mistakes, open problems), sent to the lead session for review.

## 29 November 2026: runs 151-153, the occlusion-query hypothesis (emulator, builds 116-118)

- The emulator reaches the same constant black-phase frame as the console (run 148, replays 3000/5000 captures: 1001-1005 draws, 18 with 3 colour targets, 864-866 colour-off 16x16 point draws; console 7b: 109 plain, 18 MRT, ~776 points).
- Lead's hypothesis: the ~800 point draws are occlusion-query proxies and the parser ignores `EVENT_WRITE_ZPD` (0x5B), so the game reads stale ZPass counts and culls the level. Build 116 handles 0x5B (`[ZPD]` log, `LSWTCS_ZPDFAKE`, Xenia-style fake counts at RB_SAMPLE_COUNT_ADDR 0x2325, default on for LOTR, `=0` off).
- **Run 151 (150 s): zero `[ZPD]` lines; run 152 (`LSWTCS_OPHIST=1`, build 117, histogram now on stdout): 5.2 M type-3 packets in 90 s and no 0x5B among them** (NOP, REG_RMW, DRAW_INDX, DRAW_INDX_2 1.9 M, IM_LOAD, LOAD_ALU_CONSTANT, SET_BIN_MASK_LO, INDIRECT_BUFFER, EVENT_WRITE 214 k, INTERRUPT, EVENT_WRITE_SHD, 0x3C/0x45/0x55/0x5A/0x60-0x63, XE_SWAP).
- **Run 153 (build 118): EVENT_WRITE initiators (`[EVENTHIST]`, per 100,000): 0x06 = 25,380, 0x0F = 4,813, 0x19 = 69,807.** With Xenia's event numbering (from memory, UNVERIFIED): 0x06 CACHE_FLUSH, 0x0F TILE_FLUSH, 0x19 PIPELINESTAT_START; **no ZPASS_DONE (0x15), no VIZQUERY_START/END (0x07/0x08)**. So no occlusion/sample-count request reaches the parser in the emulator stream: the hypothesis is not supported here; the point draws are something else (same VS `CF3046249BD855C7`, `ps=n`, scissor 16x16, `sys=3818`).
  `LSWTCS_ZPDFAKE` is therefore inert (kept, harmless); not a fix.

## 29 November 2026: runs 154-157, the black phase on the game side (emulator, builds 119-121)

- `LSWTCS_ZPDFAKE` is now off by default (opt-in diagnostic; no ZPD/ZPASS_DONE/VIZQUERY packets in the stream: hypothesis rejected, see runs 151-153).
- **Camera (run 154, `[GLCAMCAP]`, VS float constants c0-c7 of the MRT draws):** replays 1500/3000/5000 (all black-phase frames): 18 MRT draws per frame, all with the same c0-c7, 0 non-finite values: c0=(1.303,1.950,0.855,0.855) c1=(0,5.448,-0.363,-0.363) c2=(-3.020,0.842,0.369,0.369) c3=(1166.7,136.6,60.59,60.73) c4=(0.396,0.333,0.855,0) c5=(0,0.932,-0.363,0) c6=(-0.918,0.144,0.369,0) c7=(354.7,23.4,60.73,1). A valid, static view/projection: a NaN/zero camera does not explain the black frame. The cutscene frame was not captured in the same run (the emulator's timing differs from run to run), so no cutscene comparison yet.
- **Function call counts (runs 155/156, `lotr_fn_counts.inc` now generated for 0x82480000-0x82640000, 8,923 functions, `[FNCOUNT] window N` lines per 10 s, every changed function; `tools/gen_fn_counts.py [lo hi]`):**
  - Without Y (run 156, `lotr-idle.env`, AUTOSTART=1) the emulator stays in the cutscene frame (2791 draws) for the whole 230 s; the black phase (1044 draws) starts only after the cutscene is skipped (AUTOSTART=2: Y), i.e. black = the level (Prologue) after the skip (console 7b: the 2793 -> 367 -> 1046 transition).
  - Called in the cutscene phase but not in the black phase (calls per 10 s): 82521460 111,598 (black 4,138), 824A6318 62,413 (0), 824A7A48 / 824A3B70 / 824A3B00 ~48,700 (black 2,069), 824A3A88 43,782 (0), 82525C50 42,664, 824A2E20 / 824A2A00 37,261, 8249BB38 32,417 (0), 824F4208 24,592 (0), 8249BBA8 19,562, 82634960 6,148 (0).
  - Called in the black phase but not in the cutscene: 8261E320 162,274, 825479E0 137,411, 826179C0 121,706, 826220C0 81,981, 826218E0 81,952, 82547A90 56,288, 82626A48 53,813, 82626580 / 8262EF58 / 8258A3C0 ~40,568, 824AA388 40,147, 82617888 31,874 (about 800 per frame, ~16 k/s: per-object work; the functions looked at are small accessors).
  So the level code runs and handles ~800 objects per frame, but only 18 MRT draws are issued (cutscene frame: 1,158).
- **Pad (run 157, `[XINPUT]`):** polled once per frame by the main thread (sid 0); the auto-presses reach it (Start 0x0010 at poll #301, A 0x1000 at #421, Y 0x8000 at #541, then every 120 polls, 8 polls held); in the black phase the presses continue without effect on the picture.

## Run 158 (build 122, emulator, 29 November 2026): cutscene/audio check, voice-category volume
- Console 7b `[LOTRSTATE]` (63 `frame` + 55 `floats` lines): only `state[83114BE4]` (0 -> 10 at ~120 -> 12 at ~360) and `screenflag[83115EC2]` (0 -> 1 at ~360) change. `flag[82F51688]=0`, `[r31+5188]=97BE7844`, `[r31+5220]=0`, `[r31+4984]=0`, `obj[0]=8200EC58` never change, also not at the skip. Game clock runs: frame counter 2..6483, 64-bit time monotonic. Raw dt ~0.5 s/frame (clamped 0.1) at replays 1082-1682, 0.05-0.09 s from 1800 to 6480; spikes 0.6 s (2403), 8.7 s (3003) = loads.
- Audio (runs 156/158): `[AUDIO]` peak 0.0000 in every window, no empties (28k buffers in run 158); XMA decoder up (320 contexts); only `XMACreateContext` among XMA imports (no play-position import counted). `__imp__XAudioGetVoiceCategoryVolume` stub only set r3 = 0; the game (sub_82C9F2E0) reads a float at r1+84 afterwards. Build 122: writes 1.0f to *r4 (Xenia does), LOTR only, `LSWTCS_LOTR_CATVOL=0` off.
- Run 158 (AUTOSTART=1, SHOTAT 700,1000,1500,2500, 200 s): peak still 0.0000 (unchanged, so the missing volume was not the (only) cause or nothing is playing yet). Shots 700/1000/1500/2500 are black (700 = md5 4b9f2b10, the black frame; the others only a faint strip at x<320, the known resolve crop). So in this run the emulator was already in the black phase at replay 700; no cutscene picture to compare over time. GLCAMCAP: 80 MRT draws, one identical constant set (c4-c7 unchanged).
- Not verified: whether the cutscene advances in the emulator (needs a run that stays in the cutscene); why audio is silent (no voice started? XMA contexts never kicked?).

## Run 159 (build 123, emulator, AUTOSTART=1, 240 s, `profiles/lotr-audio.env`): audio census and camera probe
- XMA (`[XMA] stat` now on stdout): kicks=0 locks=0 clears=0 other=0 works=0, allocated=3, enabled=0 in every 5 s window (240 s). The game created 3 contexts and never kicked one: no compressed voice was ever started.
- Audio thread (sid 10, entry 82CD4B40): alive, in KeWaitForMultipleObjects (object array 9FABF670, lr 82CD4B0C), 36,592 waits in 190 s (~190/s), each 3-13 ms; the mix path 82CD44B8..82CD8920 / 82CE9xxx is called ~189 times/s (FNCOUNT). `[AUDIO]` peak 0.0000. So the mixer runs on empty input.
- Other threads (`[LOTRWAIT]`, 10 s): the job workers (entry 8244C688, sids 4-9, 13, 16) wait on semaphores F0010017/19/27/29/0A/81/01 with unchanged wait counts for 190 s (no jobs); sids 3/14/15/17 poll KeDelayExecutionThread; sid 1/2 (82D1CB50, GPU) KeWait. No NtReadFile after ~40 s (IMPCOUNT): no file streaming during the cutscene.
- Camera (`[CAMPROBE]`, first MRT draw of one replay every 150, replays 612-4362, 26 probes over ~225 s): c0-c7 identical in all 26 (c4=(-0.952783,-0.0221637,0.302841,0), c7=(285.341,-3.58207,-25.1251,1)). Draws alternate 2740/2791 (2850 at 612). `[LOTRSTATE]` frame counter 2 -> 4322, 64-bit time advancing, dt 0.03-0.057 s. So the game clock runs while the cutscene camera never moves: the cutscene timeline is stalled.
- Reading: audio is silent because the game never starts a sound (XMA kicks 0), and the cutscene camera does not move; both look like the same stall (the cutscene timeline waits for something). Not yet known what it waits for.
- Added (diagnostics): `[LOTRWAIT]` table (LSWTCS_LOTRWAIT=0 off), `[XMA] stat` on stdout, `LSWTCS_CAMPROBE=1`, fn counters for 0x82C90000-0x82D80000 (the earlier game-range file is replaced; archived runs keep the numbers).

## Runs 160-162 (builds 124-126, emulator, AUTOSTART=1, `lotr-audio.env`): XMA never reached the decoder (two causes), then audio and camera move
- Cause 1 (run 160): the XMA register stores are `stwbrx` into 0x7FEA1800+ (kick 0x650, lock 0x690, clear 0x6A0). XenonRecomp made them plain guest-memory stores (PPC_MM_STORE_U32), so the decoder saw nothing (run 159: kicks=0). TCS's generated code calls `lswtcs_xma_mmio_store` at these sites. New pass `tools/passes/xma_mmio.py` (also in `run_passes.py`, step 7b; applied to private/gen/output and output_nv by hand, 3 sites in ppc_recomp.186.cpp: sub_82CABA30 clear, sub_82CAC258 lock, sub_82CAC3C8 kick). `LSWTCS_LOTR_XMAMMIO=0` turns the handler off. Run 160: the stores arrived (other=113,691) but kicks/locks/clears stayed 0, camera still frozen, peak 0.0000.
- Cause 2 (run 161 print of the "other" stores): addresses 7FEA3488 / 7FEA3348 (reg 0xD22 / 0xCD2), value 1. sub_82CAB9D0 reads the ContextArrayAddress register (0x7FEA1800) once and caches it; the decoder did not exist yet, so the game cached 0 and used (ctx_phys >> 6) as the hardware index (0x1FB41000/64 = 0x7ED040; >>5 & 0x7FF = 0x682 -> reg 0xCD2 matches). Fix (build 126): hook sub_82CAB9D0 (lotr_game_hooks.inc) to call `lswtcs_xma_boot()` first, as TCS does; same switch.
- Run 162 (build 126, 240 s): `[XMA] stat` kicks=108,795 locks=108,792 clears=3 works=108,795 other=0 (~450 kicks/s). `[AUDIO]` peak 0.7018 and 0.7312 in the first two windows (first non-zero audio output in this port), then 0.0000 again to the end (35,625 buffers; A/V holds 13 = 7,227 ms, idle waits 206). CAMPROBE (26 probes, replay 552-4,452): the camera now moves (552: 2,850 draws, c0=(-1.69386,-0.0700494,..); 702: 1,287 draws, c0=(-1.69386,-0.049939,..); 852: c0=(-0.373372,2.7637,..); from 1002 on one constant set c0=(1.32368,-0.0716161,0.607225,..) with 1,552 draws every replay). Before (runs 159/160) it was one set for 225 s with 2,740/2,791 draws. LOTRSTATE state 0 -> 7 -> 10 -> 12 as before. No crash.
- Reading: the cutscene now runs part of its timeline and then holds one frame (1,552 draws, constant camera) while the audio goes silent again. Not yet known what it waits for next; not verified what the 1,552-draw frame shows (no shot taken).

## Run 163 (build 127, emulator, AUTOSTART=1, 240 s, `lotr-audio.env` + SHOTAT 1500,3000 + GLDUMPAT): XMA stream census, read census, the 1,552-draw frame
- New diagnostics: `[XMACTX]` every 5 s per allocated context (valid bits, offsets, edge counts of the valid bits sampled every loop), `[LOTRREAD]` every 10 s (NtReadFile calls and bytes per handle, event/APC use). No crash.
- XMA: 3 contexts (0, 1, 2), stereo, rate code 2, all three on the SAME input buffer in0=9945F800 (128 packets = 256 KB, in1 never used), output buffers 24 blocks each. Context 2 (end of run): in0v=0 in1v=0 outv=0, inoff=32, cur=1, rise/fall of in0 = 5/5, of out 619/619, err 0/0: it consumed the input buffer and the game never refilled it (5 refills in total). Contexts 0 and 1: in0v=1 (input still there), outv=0, outw=outr=0, out rise/fall 320/320 and 571/571, so they wait for the game to release the output buffer (the game stopped reading their output). `en=0` always (Disable at lock, as in TCS). Kicks go on (~450/s) with works=kicks: the game keeps kicking, the decoder has nothing to decode.
- Reads (`[LOTRREAD]`, 10 s windows): window 1 83 calls 0.96 MB; w2 1,234 calls 10.4 MB (F0010078 1,202, F0010094 32); w3 2,137 calls 22.2 MB (F0010078 1,555, F0010094 582); w4 486 calls 3.8 MB (F0010094); w5-w8 1-2 reads of 262,144 B on F0010078 (the 256 KB stream refill size); from w9 (~90 s) 0 calls to the end. evt=0 apc=0 (all reads synchronous). Audio peak 0.7312 / 0.5287 in the first two 10 s windows, 0.0000 from the third.
- So the stream is not refilled: reads of the stream handle stop and the game stops releasing/consuming XMA output. Not yet known why the game stops (it is not a missing completion: no async reads).
- The 1,552-draw frame (replay 3000): `shot_1500`/`shot_3000` are the black frame (md5 4b9f2b10). `[GLDUMPAT]` for that frame: draws #756-#808 leave 268,462-271,490 lit pixels (max 254) in a 1280x720 target, draw #1000 (end) 0 lit. `dump_808.png`: an orange band (top 208 rows, flat colour), black elsewhere, and the "Skip (Y)" prompt at the bottom right. So this frame is the start of a cutscene fade or a letterboxed image with the scene missing (the orange band is flat: probably a sky or a fill), and the final target is empty. Not verified what the final composite does.

## Run 164 (build 128, emulator, AUTOSTART=1, 240 s): XMA packet structure of the shared buffer (hypothesis "decoder desync" not supported)
- New `[XMAPKT]` (buffer headers, skip histogram, skip chain per context) and per-context kicks/works in `[XMACTX]`. No crash.
- Buffer 9945F800 (128 packets, all XMA2 metadata 1 but one): the skip counts are 1 for 99 packets, 2 for 19, 0/3/7 for 1 each, 11 for 2, 15 for 2, 19 for 3. Skip chains from each context's start offset: ctx 0 `15 17 19 21 23 25 27 30 32 35 ...`, ctx 2 `14 16 18 20 22 24 26 28 31 34 ...` (an interleaved pair, one packet in two each), ctx 1 `9 29 33 53 65 81 97 117` (a sparse stream, skip 19/3). The three chains are disjoint and each follows its own skip counts; the next buffer (9941F800) looks the same (ctx 0 from 37, ctx 1 from 33, ctx 2 from 38). That is a 3-stream XMA2 layout and the decoder walks it as Xenia does (`packet_to_skip = skip_count + 1`, 0xFF = full-packet skip, in the vendored xma_context_new.cc). No exact difference found against that code; no decode error (`err=0/0` everywhere).
- End state (all three kicked equally: 33,899 kicks and works each): ctx 2 in0v=0 (input used up at packet 128, cur=1, inoff=32), outv=0, outw=outr=5, out rise/fall 616/616, in0 rise/fall 5/5. ctx 0 and ctx 1 stop in the MIDDLE of the buffer (packets 64 and 65), in0v=1, outv=0 with outw=outr=0 = output buffer full and not consumed (outblk=24), out rise/fall 321/321 and 555/555.
- Reading: the decoders are not out of step by a fault; they stopped because the game stopped (a) taking the output of ctx 0/1 and (b) refilling ctx 2's input. The game still kicks all three at ~140/s each. Not a skip/interleave bug as far as these numbers show; the game-side voice service stops.
- FNCOUNT (windows of 10 s, 82C90000-82D80000): the audio thread loop (82CD4BD0, 82CD8920, 82CE9768) runs a steady ~187/s from window 7 on; functions called only in the last windows include 82CD8498/82CD8658/82CD8878 (7,500 per window) and 82D46xxx, none called in windows 3-5 (not identified).

## Run 165 (build 129, emulator, AUTOSTART=1, 240 s): per-context decoder totals, equal output; the voice service (not the decoder) stops
- `[XMACTX]` now has the flags (sdc, pad, loop) and, measured around every Work(), the output blocks written (`ob`) and input bits consumed (`ib`). All three contexts have the same flags (stereo=1, rate code 2, sdc=4, pad=0, loop=0, outblk=24, pk0=128). Final totals at 30,530 kicks each: ob = 13,968 / 13,968 / 13,949 blocks (ctx 0 / 1 / 2), blocks per input packet 24.4 / 25.2 / 25.0. At 787 kicks: ob = 2,888 each. So the decoder produces the same output for the three contexts and the same shape; the 321 / 574 / 623 "out rise" counts of runs 163-164 were an artefact (the valid bit is sampled every ~4 ms and fast toggles are missed). Hypothesis "ctx2 decoded with the wrong shape" is not supported.
- Input position at the end: ctx 0 at packet 64 of its 5th buffer (4 buffers + 49 packets from its start at 15 = ~561 packets), ctx 1 at packet 65 (~568 from its start at 9), ctx 2 finished the 5th buffer (~626 from 14). For the same output ctx 2 moved ~11 % further through the buffer; each context's own chain is consistent (run 164), so this is the layout of the file, not a parse fault (not verified against the file itself).
- Stall mechanism (reading, unverified): ctx 2 reaches the end of the shared buffer first (in0v=0, output empty); ctx 0/1 are stopped with a full, unread output buffer. The game does not read ctx 0/1 output (waits for ctx 2?) and does not refill the shared buffer (waits for ctx 0/1 to finish it?). in1 (second input buffer) is never used (in1=0, pk1=0), so there is no double buffering.
- FNCOUNT, windows 3-5 vs the last windows (10 s each): functions called ~297 per window (30 per second) early and 0 late: 82CA8450, 82CA8FF8, 82CAF9B0, 82CB0900, 82CB5DE8, 82CB8C30, 82CC33D8, 82CD6B28, 82CEA848, 82CEA9F0, 82CEAA50, 82CEB040, 82CEB0E8, 82CEB480, 82CEBA20, 82CEBA98; also 82CA8620 and 82CABC80 (~1,026 per window, 0 late). None has a direct caller in the generated code (called through pointers). Only late: 82CD8498 / 82CD8658 / 82CD8878 (1,875 per window = 187 per second), the audio thread's loop without a voice update. So the game's 30 Hz voice update stops; the kicks (82CAC3C8, 1,891 per window) go on.

## Run 166 (build 130, emulator, AUTOSTART=1, 240 s): the voice update stops when the cutscene ends; the cutscene plays to its end
- New `[LOTRTRACE]` hooks (first call and last 6 calls of 82CD6B28, 82CC33D8, 82CA8450, 82CABC80; report when a function has been silent 4 s; `LSWTCS_LOTRTRACE=0` off) and `t=` seconds in `[LOTRWAIT]`.
- All four are called only by sid 10 (the audio thread, entry 82CD4B40). First call t=23 s; last call t=69.75 s (82CD6B28/82CC33D8/82CA8450 3,801 calls; 82CABC80 13,140 calls, r4 = stream index 0/1/2, r3 = voice object 9F9D4080 whose word 9 is the shared input buffer 9945F800). Last NtReadFile (a 262,144 B refill) at t=67 s. Afterwards the same thread keeps looping (KeWaitForMultipleObjects on 9FABF670, lr 82CD4B0C, ~9 ms per wait, 5,338 waits) on the idle path: it is not blocked, it just has no voice to update.
- The last calls of 82CABC80 change the voice's flag word (86100080 -> A6100080, bit 0x20000000 set) and word 13 goes 0x14 -> 0: consistent with the stream reaching its end (meaning of the bit not verified).
- Audio: `[AUDIO]` peak 0.7312 and 0.5740 in the two windows that end around t=65 s and t=75 s, then 0.0000: the sound played ~47 s (about 1.3 MB of XMA at ~25 KB/s, the refill rate seen) and finished.
- Camera (`[CAMPROBE]`, aligned with `[LOTRWAIT]` t): the camera and draw counts change through replay 1430 (t~65-70 s: 2,850 / 1,628 / 1,321 / 1,277 / 1,480 / 3,800 / 1,902 draws, c0 changing every probe), then from replay 1580 (t~75 s) one constant set (c0=(1.32368,-0.0716161,..), 1,552 / 1,501 draws) to the end of the run (replay 5180, t=240 s).
- So the "frozen cutscene" of runs 159-162 was the XMA bug (the timeline waited for the sound); since build 126 the cutscene runs its whole length (~75 s, audio included) and ends on its last frame (the 1,552-draw frame: orange band, "Skip (Y)", `dump_808.png` of run 163). The remaining stall is AFTER the cutscene: the game does not go on to its next state (state word stays 12). Not yet known what it waits for (a load? a button? the audio thread idle path?).

## Runs 167-177 (30 November 2026, emulator, builds 131-140, `lotr-audio.env` + AUTOSTART=2): from the end of the cutscene into the level
- **Run 167 (build 131, Y presses):** Y at poll 541 skips the intro cutscene; "Load Successful" (`end_rt0_1500.png`), then the level's opening cutscene (camera moving, replays 1621-2071, audio ~45 s), then the same hold on its last frame (1,605 draws) as run 166. XMA end state: ctx 16 (stereo) and ctx 17 (mono) share buffer 993DF800; ctx 17 consumed the whole buffer, ctx 16 stopped at packet 64 with a full output buffer from kick ~6,089 to the end. So the hold is a sound deadlock, in both cutscenes.
- **Runs 168-169 (builds 132-133, `[XMASWAP]`, full `[XMAPKT]` header dump):** ctx 17 gave up its buffer at `off 1048608(pkt 64)`, the start of the other stream's packet. Headers of 993DF800: stream B (ctx 17) chain 33 35 38 41 44 46 49 52 55 58 60 63 -> 65; packet 63 = `0/32799/1` (no frame start). Xenia's `GetNextPacketReadOffset` scans sequentially (63 -> 64).
- **Run 170 (build 134, skip-count scan, `source/LSWTCSRuntime/xma/xma_context_new.cc`):** ctx 16/17 swap buffers together to the end of the file (last buffer 38 packets); the second cutscene ends, new sounds start (contexts 3-7), the level loads (~28 MB read at t~100-110 s), state 799-draw frames, then no frames after t=117 s.
- **Runs 171-173:** `--gdb-at` made Ryubing exit at once (exit 3762504530, not pursued). Hook on `sub_825BDBA0` (a loader state machine): polled by sid 8 (a job) over 3 loaders in state 4, waiting for a dependency status 0/3/4. `[LASTFN]` (new): main thread (sid 0) last entered `824E5FB0` (RtlEnterCriticalSection 0x82010AB4), sid 7 in `8254DA88`, a loop on `sub_82D089E8` while it returns 1.
- **Run 174 (build 137, `[LOTRQUERY]`):** `sub_82D089E8` = query GetData, type 9, size 4, flags 0; the fence had passed (completed 6DEF >= query 3C3F) but the result record still held D3D's end marker. `[ZPD]` packets: 16 at t~90-94 s (ADDR 1FB47000.., SAMPLE_COUNT_CTL 2, fake=0).
- **Run 175 (build 138, ZPDFAKE default on, Xenia layout):** queries answered (`[ZPD] end ... fake count written`); a new stop at t~113 s: query fence 6975, completed 6973, current 6977.
- **Run 176 (build 139):** ring rptr 15815, CP_RB_WPTR 15818: 3 kicked dwords never walked (no hooked wait happens while sid 7 polls).
- **Run 177 (build 140, walk in the GetData hook when not ready):** walks happen (`walk #1: rptr=6484 CP_RB_WPTR=6487`, ...); the run goes the full 227 s, 4,261 replays; the level draws 3,300-4,328 per replay with the camera moving (CAMPROBE 3045-4136), audio peaks non-zero. Emulator pictures are still cropped/black (problem 2), so what the level looks like needs the console.

## Runs 178-180 (30 November 2026, emulator, builds 141-142): scripted gameplay input
- Input scripts now resolve bare names under `sdmc:/lotr/tests/` (was TCS's `sdmc:/lswtcs/tests/`); `LSWTCS_CAMPROBE=N` probes every N replays.
- **Run 178 (`tests/scripts/lotr_gameplay1.txt`, fixed frame numbers, AUTOSTART=0):** the script ran to "done" but the game sat on an 834-draw screen from frame ~2000 (Y, A, X and the stick did nothing; Start was never pressed there). Run 179: emulator timing moved frame 1700 from 92 s to 108 s, so fixed frames are fragile.
- New script step `waitdraws N MS TIMEOUT_S [BUTTONS ...]` (`lsw_input_script.cpp`, draws of the replayed frame from `gl_backend.cpp`): waits until frames draw N or more for MS, pressing the buttons in turn every 2 s.
- **Run 180 (build 142):** `waitdraws 3000 8000 600 START A Y` reached the level at frame 4678 (202.8 s; draws on the way 315 legal, ~2,700 intro, ~840 "Load Successful"/menu, ~800-1,900, then 3,800-5,200). In play the emulator ran ~7 frames/s. `[CAMPROBE]` every 30 frames: the camera position (c7) changes in the stick, jump and attack phases (e.g. x 7.74 -> 6.46 while the stick is right) and is identical at frames 5246 and 5276 (idle at the end). Suggests player control reaches the game; not verified on a picture.
- Console test staged (build 142, `profiles/lotr-console-gameplay.env`: the script, every diagnostic, `[PADREC]` after the script, CAMPROBE=30, CAMLOG).

## Console "gameplay 1" (30 November 2026, build 142, handheld, `lotr-console-gameplay.env` + `lotr_gameplay1.txt`): the level is reached on the console
- The script reached the level at frame 2099 (t=177 s) and ran to "done" (t=341 s); then free play with `[PADREC]` until t~1015 s. No crash. Audio non-zero through the cutscenes and the level (`[AUDIO]` peaks 0.25-0.83).
- **Picture (`shot_2312.png`):** gameplay HUD drawn correctly (440 studs, character portrait, "Press X to attack.", player 2 "Connect controller"); the 3D scene is garbled (saturated white/yellow/magenta/cyan blobs, a black silhouette). `shot_2185.png`: letterboxed scene, same garbling. Raw resolve dumps (`res_2312`) are tiled guest memory, not conclusive; depth resolves read as floats span -FLT_MAX..inf (interpretation not verified).
- **Performance:** level frames ~0.4-0.5 s each (frames 2108->2212 in 96 s; `frames.log` gpuwait 250-590 ms): GPU-bound. `[GLGPU]` replay 2700: GPU 396 ms, 5.2 M vertices, 2,342 plain draws; program 259 127 ms (512 draws), program 583 (no PS) 113 ms (609 draws). `[GLPASS]` replay 2640: passes 4-5 and 12-13 identical (12+477 world draws, the 3-target G-buffer pass 1,152,573 vertices, 118 + 59 ms): predicated tiling drawn twice; shadow passes 23/25/28 (960-wide, 2.2 M vertices, 122 ms).
- The tile merge never formed: tile 0 had 48+24 EDRAM clear quads, tile 1 24+0, so the segments differ in length (`plan_untile`, `LSWTCS_GLUNTILEALIGN` was off).
- Logs archived in `private/runs/console-gameplay1-build142/` with the ELF.

## Runs 181-187 (30 November 2026, emulator, builds 142-148): aligned tile merge for the level
- Run 181 (ALIGN=1): no group merged; the emulator exited at 246 s (Invalid memory access 0xE0AFFF000, PC at the entry of `sub_82CE9CE8`, sound code, from `sub_8254FF68`); same kind as run 138 (also ALIGN=1). Not repeated in runs 183-187 (no cause found; the console never crashed).
- Runs 182-185 (`[GLUNTILE] refuse` diagnostics): (a) tile 1 carries a 1-vertex helper draw without textures that tile 0 lacks (VS 51073F9DE49229D2), shifting the pairs; (b) a later tile's EDRAM clear has no equal clear in tile 0 (other surface, 3 vertices, PS C2AE88DE8E13F895); (c) world draws equal in shaders, constants, fetch constants, indices and textures but with different vertex ranges: tile 1's copy has none (range_count 0) or another snapshot.
- Fix (build 145-147, `plan_untile` `aligned_tile`): helpers (<= 4 vertices, no textures) are passed over on either side (`LSWTCS_GLUNTILEHELPERS=0` off); a loose base key without vertex ranges matches (c) (`LSWTCS_GLUNTILELOOSE=0` off; the buffer address is in the fetch constants); a later tile's own clear is drawn moved by the tile offset before tile 0's next world draw (`LSWTCS_GLUNTILEXCLEAR=0` off).
- Run 186 (ALIGN=1): level frames merge (`untiled: 1 tile groups, 602-628 tile repeats skipped`); sampled `[GLDRAW]` lines 21 merged / 29 not (run 184: 8 / 40); emulator level 4.3 -> 4.9 frames/s, replay 17.1 -> 15.1 ms (one run each: suggestive only).
- Build 148: `LSWTCS_GLUNTILEALIGN` default on (=0 off). Run 187: 14 merged / 28 not (the rest menus and cutscenes), no crash in 250 s. Console test "gameplay 2" staged (build 148, same script, captures only early so the per-draw dumps belong to the last play capture).

## Console "gameplay 2" (30 November 2026, build 148, handheld, `lotr-console-gameplay.env` + `lotr_gameplay1.txt`)
- The script reached the level at 151.8 s (frame 2523; gameplay 1: 177 s) and ran to "done"; free play with `[PADREC]` (128 lines) to frame ~4470 (372 s). No crash; audio non-zero (`[AUDIO]` 45,000 buffers, peak 0.20 at the end).
- **Picture:** HUD right, 3D scene still garbled (same kind as gameplay 1).
- **Performance:** level replays GPU 242-283 ms per frame (`[GLGPU]` replays 2760-2820; gameplay 1: 396 ms), 5.3-6.0 M vertices, 2,639-3,008 plain draws. One console pass each: suggestive, not shown.
- The aligned tile merge rarely formed on the console for the level (4 sampled `[GLDRAW]` lines with a merged group, the rest `untiled: 0 tile groups`): its two tiles had 835 / 811 world draws (draws predicated out of one tile), so the segments never became candidates.
- Logs archived in `private/runs/console-gameplay2-build148/` with the ELF (hardlink of `private/console/keep/lotr-build148-m0.elf`).

## Runs 188-200 (30 November 2026, emulator, builds 149-161, `lotr-audio.env` + AUTOSTART=2): gaps in the tile merge, the garbled scene located (GPU copy via memexport)
- **Run 188 (build 149, gap alignment, `LSWTCS_GLUNTILEGAPS=0` off):** segments whose world-draw counts differ by up to 10 % become candidates; pairs are matched with a 96-draw lookahead; tile-0-only draws stay, later-tile-only draws are drawn moved by the tile offset before tile 0's next draw. Sampled `[GLDRAW]` lines 22 merged / 43 (run 187: 14 / 42); `[GLUNTILE] gaps:` 601 groups, 342,856 pairs, 13,529 only in tile 0, 136 only in a later tile. Not yet seen on the console.
- **Runs 189-195 (builds 150-156), `[VFBOUNDS]` census (one frame in 300, `LSWTCS_VFBOUNDS=0` off):** each indexed draw's largest index (+ VGT_INDX_OFFSET) times the binding stride against the fetch size. In the level 91-99 % of indexed draws read past their fetch size (run 193 frame 3750: 2,270 of 2,293; worst 2.87 MB past). Raw indices near 65535 and index-buffer bytes like DXT blocks (`FFFF FFFF`, `AAAA AAAA`, `9249 4924 2492`); no file read (`NtReadFile` ring) covers those buffers. Ruled out as the main cause: the vertex-fetch clamp, lazy-walk timing, file reads, VEXTRA overlap. A walk after each ring kick (`sub_82D0E5D8`, `sub_82D0EE50`, `LSWTCS_LOTR_KICKWALK=0` off) did not change the census; kept on (unmeasured on the console).
- Runs 190 and 192-195 did not keep their ELF (diagnostic runs, no crash): a breach of the keep-every-ELF rule.
- **Run 195:** the only memexport shader (`[GLBRIDGE] ... VS exports to memory, draw dropped`, ucode hash 91708C9DCC609E7F, printed key 11708C9D... includes the modification bits) is a GPU memory copy: per vertex 8 x `vfetch` FMT_16_16_16_16 integer (64 bytes, stride 16 dwords, read `.yxwz`), two `alloc export` of 4 elements each to `eA = (v - c1.x) * c255.w * c255.xyxx + c0` and `+ c255.z`. Same pattern as Xenia's note on 41560817 "texture memory copying" (`xenos.h`, `xe_gpu_memexport_stream_t`). The GL replay drops it, so the copy never happened.
- **Build 157-161, `[MEMEXPCPU]` (`LSWTCS_LOTR_MEMEXPORTCPU=0` off):** the copy runs on the CPU when the walk records the draw (command-stream order): per 32-bit word the fetch's endian swap, the `.yxwz` halves swap, the export's endian swap (8in32 fetch + 8in16 export = exact byte copy); exports past the stream's element count or with a bad index exponent are dropped as on the GPU; the destination pages are marked for rehash. The bridge now reports `vs_memexport` / `vs_memexport_fetch` / `vs_ucode_hash` even when prepare fails.
  - Run 196 (build 157): never ran (compared with the printed key, not the ucode hash).
  - Runs 197-198 (builds 158-159): ran but read register 0x4800 (fetch slot 0); level over-reads fell to 3-43 %, and the copy-destination ring showed every remaining bad index and vertex buffer had been written by a copy: wrong source.
  - Run 199 (build 160, register and packet dump of the first 40 copies): the shader's `vf0` is fetch slot 95 (registers 0x48BE/0x48BF, written just before each copy draw), e.g. 0D46C000 (512 KB) -> 0D4EC000: the game's GPU heap moves (defragmentation) by GPU copy.
  - **Run 200 (build 161, the binding's own fetch slot):** `[VFBOUNDS]` level frames 3750 / 4050 / 4350: 0 of 588, 21 of 1,035 (worst 1,952 bytes past), 0 of 1,647 indexed draws read past their fetch size (run 193: 99 %). 50,000 copies, 953 MB in 248 s, 0 elements dropped, 0 skipped; no crash; 5,191 frames in 248 s (run 197: 5,011). The emulator cannot judge the picture (open problem 2); the console decides.
- `gl_bridge.cc`: `prepare_full` now clears the prepare memo before it clears the output struct; a failed prepare (the memexport VS, every level frame) used to leave the memo vouching for the cleared struct. Effect not measured.
- Runs 188-200 archived under `private/runs/run188` ... `run200`, NTFS LZX.
- Console test "gameplay 3" staged (build 161, `private/console/keep/lotr-build161-m0.elf`, NRO `41a71ccd`, env `5111f7bb`, handheld, same profile and script): picture of the level with the copies on, `[VFBOUNDS]`, `[GLGPU]`, tile merge with gaps.

## Console "gameplay 3" (30 November 2026, build 161, handheld, same profile and script): the GPU copies on the console
- Level reached at 185.8 s (frame 2506; gameplay 2: 151.8 s, one pass each). Script to "done", free play, no crash, 5,761 frames in 545 s.
- **`[VFBOUNDS]` in the level:** 0 of 1,574 / 2 of 1,532 / 0 of 1,519 / 0 of 1,700 indexed draws read past a fetch size (gameplay 2: ~99 %). `[MEMEXPCPU]` 26,000+ copies.
- **Picture (`shot_2516.png`, `shot_2836.png`):** the stretched triangles are gone; the geometry has its shape (an army on a battlefield, the hills, the sky band); the HUD's icons and portraits, noise in gameplay 2, are now right (the copies also move textures). Colours are still wrong: saturated white / yellow / red / green blobs, blurred.
- **Performance (`tools/analyze_run.py`, copied from TCS):** level 6.2 frames/s steady over 300-480 s (dt p50 161 ms, p95 172 ms), replay 23.8 ms, gpuwait 0; `[GLGPU]` level frames 55-60 ms GPU, 3.6 M vertices (gameplay 2: 242-283 ms, 5-6 M). The level is now CPU-bound (guest side), handheld at CPU 1020 MHz / GPU 460.8 MHz.
- `hwprof` (`tools/hwprof_report.py`, copied from TCS), heavy band: the ring-walk thread (sched 1) spends 57 % of its active samples in `XXH3_hashLong` (shared-memory page hashes), as in gameplay 2 (56 %), so not caused by the copies.
- Tile merge: `untiled: 1 tile groups, 555-685 tile repeats skipped` on level frames; `[GLUNTILE] gaps:` 401 groups, 256,235 pairs.
- Logs: `private/runs/console-gameplay3-build161/`.

## Colour of the level, and the TCS settings LOTR never had (30 November 2026, build 162)
- The level's bloom / downsample chain is `k_16_16_16_16` render targets (host `RGBA16_SNORM`, `[RESDUMP]` fmt 13, 640x360 ... 160x96). On the Xenos those formats hold -32...32; Xenia's host-RT path divides the output by 32 (exponent bias -5, `vulkan_command_processor.cc` "Remap from -32...32 to -1...1"). Our bridge did not: every value past 1 was clamped, then multiplied by 32 when sampled, which fits the saturated blobs. Build 162 applies the same bias to `k_16_16` and `k_16_16_16_16` (`gl_bridge.cc`, `LSWTCS_GLRGBA16RANGE=0` off). Not yet seen on the console (the emulator cannot judge pictures).
- The EDRAM-clear path of a resolve (`gl_rt.inc`) reads the clear colour of 64-bit formats as 8-bit channels; games almost always clear to 0. Left as is.
- TCS's player profile applies its measured-better settings through the A/B machinery: `LSWTCS_ABCYCLE=6` with one state `MAPXSHNLUBIkhwregdqn` (e.g. H, per-frame page hash: TCS walk 19.2 -> 12.4 ms). LOTR's profiles have `LSWTCS_ABCYCLE=0`, so none of them is on (`ab_cycle_tick` returns at once). `h` is a TCS-only address and is already a no-op under `LSW_GAME_LOTR`.
- **Runs 201-203 (emulator, build 162, `lotr-audio.env` + AUTOSTART=2):** 201 baseline: level from ~150-210 s, level windows dt p50 86-89 ms (~14 frames/s steady), audio 20,628 buffers. 202 with the full TCS state (`LSWTCS_ABCYCLE=10`, `LSWTCS_ABSTATES=MAPXSHNLUBIkhwregdqn`): audio broke (3,752 buffers, 78 blocks turned down by the limiter), the cutscene (sound-clocked) ran late and the level came only at ~240 s; suspects the audio letters A / X / U / N (LOTR's XMA path is not TCS's). 203 without them (`MPSHLBIkwregdqn`): audio normal (18,754 buffers), level at ~210 s, level window dt p50 68 ms (18.4 frames/s steady) vs 86-89 ms: about 20 % faster in the emulator, one run each, suggestive only. No crash in any.
- Console test "gameplay 4" staged (build 162, handheld): the colour fix, and an in-session A/B `LSWTCS_ABCYCLE=15`, `LSWTCS_ABSTATES=M,MPSHBIkwregdqn` (L left out: in TCS it needs `LSWTCS_SPINREAL=1` from boot).
- Gameplay 4 package: NRO `ef7edc37`, env `aac28007`, ELF `private/console/keep/lotr-build162-m0.elf`.

## Console "gameplay 4" (30 November 2026, build 162, handheld, A/B M vs MPSHBIkwregdqn every 15 s)
- Level reached; script to "done"; free play; no crash; 7,829 frames in 610 s.
- **Picture:** the saturated blobs are gone, but the scene is nearly black (`shot_2836.png`, `shot_2910.png`: HUD right, scene black with faint shapes), in both A/B states: the k_16_16_16_16 range fix (build 162) changed the chain, not the A/B.
- **A/B (`frames.log` "# ab" visits, level frames with 1,900+ draws after t = 290 s, 9 adjacent visit pairs):** M 5.33-5.48 frames/s, MPSHBIkwregdqn 7.57-7.81; ratio x1.418, 90 % interval 1.408-1.428: **shown**. Frame 185 -> 131 ms. Audio share 74 % (M) vs 81 % (B), level band. `analyze_run.py`: M 5.5 frames/s over 149 s, B 7.5 over 153 s.
- Logs: `private/runs/console-gameplay4-build162/`.

## Builds 163-165 and runs 204-208 (30 November 2026, emulator): the measured state by default; the resolve copy's exponent bias
- **Build 163:** under `LSW_GAME_LOTR`, without `LSWTCS_ABCYCLE` the A/B machinery applies one state, `MPSHBIkwregdqn`, every 6 s (as TCS's player profile does with its own state); `LSWTCS_ABCYCLE=0` turns it off; `LSWTCS_ABSTATES` overrides. `lotr-audio.env` and `lotr-console.env` no longer set `ABCYCLE=0`. Run 206: state applied, audio normal (31,881 buffers), no crash, level ~18.7 frames/s in the emulator (run 201: ~14; suggestive).
- Runs 204-205 (build 162, `LSWTCS_GLRGBA16RANGE` 1 / 0, captures at 3900 / 4300): the emulator shows no level picture either way (black, the 320-column crop): it cannot judge this.
- **`[POSTDBG]` (build 163-164, `LSWTCS_POSTDBG=0` off):** on capture frames each colour resolve prints the source target's format and exponent bias (RB_COLOR_INFO 20-25), the copy's destination format and exponent bias (RB_COPY_DEST_INFO 16-21), and 5 pixels of the source before and the destination after (float `glReadPixels`; single reads came back one call late under Mesa's glthread, so it finishes and reads twice).
- Run 207 numbers: the HDR scene is a 7e3 target (format 12 / 3) with its own bias +2, copied into `k_16_16_16_16` with bias **+11** (number format 2) and read by the post shaders as integers times 2^-13 (fetch word 3: bit 0 integer, exponent -13): 2 + 11 - 13 = 0. The bloom targets (format 5, bias 0) are copied with bias **-5** and read with exponent +5. Our resolve ignored the copy's bias: the scene reached the composite 2,048 times too dark (gameplay 4's black), and before build 162 the bloom chain was 32 times too bright (gameplay 3's blobs). Xenia applies it (`resolve.xesli` `dest_exp_bias_factor`).
- **Build 165 (`gl_rt.inc` `do_resolve`, `LSWTCS_GLCOPYBIAS=0` off):** colour resolves multiply by 2^bias (and by 32 first when the source is an RGBA16 / RG16 SNORM host target, which holds the Xenos value / 32), through a variant of the blit program with a multiplier (only when it is not 1; no hand-over then). `[GLCOPYBIAS]` prints each scaled pair once. Run 208: `resolve to 11373000: copy bias 11, source host format 10, multiplier 2048`; the 640x360 downsample now reads 0.144 where the scene is 0.56 (= 0.56 x 2^(11-13)); the capture at 4300 shows the cutscene's Middle-earth map in its colours in the 320 columns the emulator draws (black before). No crash, audio normal.
- Console test "gameplay 5" staged (build 165, handheld, same script, no A/B: the default state).
- Gameplay 5 package: NRO `36549923`, env `6f66f686`, ELF `private/console/keep/lotr-build165-m0.elf`.

## Console "gameplay 5" (30 November 2026, build 165, handheld): the level is visible; crash at 233 s
- **Picture (`shot_2878.png`, tester: "parts of the game are visible, sometimes blurred"):** the Last Alliance battle is readable: elves in front, orcs, studs, lit ground, correct colours and brightness. Left: a grey band between sky and ground (y ~210), and blur at times (the composite mixes the sharp scene and the blurred chain by depth: depth of field, not yet checked).
- **Crash at 233 s** (`crash.log`): fault writing guest 0x3F7FFFFC at the entry of `sub_82CE9CE8` (a pool `free`), called from `sub_82CD8FA8` (frees three members of a sound object), from `sub_8254FF68`; `r1` = 0x3F800000. Same place as emulator runs 138 and 181.
- **Cause found upstream:** right before it the sound heap 0x97BEA684 ran out (`[GAMEOOM]` 32 KB / 1.25 KB requests; the game tried to write `NUSOUND_XAUDIO_MEMORY.DUMP`); allocations returned 0. That OOM is in **every** run, console and emulator (gameplay 3-5, runs 201-216); the crash is one of its outcomes.
- Logs: `private/runs/console-gameplay5-build165/`.

## Runs 209-216 (30 November 2026, emulator, builds 166-172): why the sound heap fills
- `[XMAALLOC]` (build 166): `XMACreateContext` 136 times, `XMAReleaseContext` **0** times, all from one site (lr 82CABA84, the XDK XMA playback library's `sub_82CABA30`). Allocated contexts 18 (menus) -> 62 -> 136 (level); even the intro cutscene's voices are never released.
- `[GAMEOOM]` now prints the heap's state as the game's report computes it (`sub_8242CE98` largest fragment, `sub_8242CF40` free): sound heap free 3,564 then 0 bytes, with 136 contexts held; `[LOTRHEAP]` follows it after the first OOM.
- `[FNCOUNT]` over the XMA playback library (`tools/gen_fn_counts.py` now takes several ranges: 82480000-82640000 and 82CA8000-82CAE000): its release path `sub_82CAC4D0` is never called; the playback destroy `sub_82CA9C90` runs only late.
- `[LOTRXMAPB]` hooks (guest `ctx.lr`, which the generated code sets before every call, also indirect ones; the native frame chain is not usable, the generated code keeps no frame pointer): playback create from 82C9EDB0, inside `sub_82C9EC60` (XAudio's source-voice creation); every destroy is from 82C9EE24 in the same function, on the same object with no playback (+512 = 0): the cleanup of a creation that failed for lack of memory. **In normal play the game never destroys an XMA voice.**
- Reading: the voices never look finished to XAudio, so NuSound keeps creating new ones until the heap is full. The XMA contexts themselves mostly look finished (`[XMACTX]`: disabled, both input buffers invalid; 55 with output read = write, 28 with output valid and read = write + 1). Next: what XAudio's voice code reads to decide a voice has ended (XMA context fields), against Xenia's XMA semantics.

## Runs 217-223 (30 November 2026, emulator, builds 173-179, `lotr-audio.env` + AUTOSTART=2): XMA-end hypotheses ruled out; what fills the sound heap
- Every run that reached the level (217, 218, 219, 221, 223) still had `[GAMEOOM]` on the sound heap, with XMA contexts created 136-137, released **0**. Runs 220 and 222 hit their 200 s timeout before the level (no OOM yet, 18 contexts).
- **Build 173 / run 217, the starved-input branch (`LSWTCS_LOTR_XMASTARVE`):** Xenia's NFS stall-detector branch (write offset = read offset, valid cleared when the decoder starves) skipped, on the guess that the library read "valid = 0" as a full ring forever. No change: 136 created, 0 released.
- **Run 218, `[XMATRACE]` (`LSWTCS_XMATRACE=<id>`, context 100):** after its last packet the context sits at input invalid, output valid 0, write = read = 4, kicked every frame and never read again.
- **Builds 175-179, `[XMAEND]` (in the same switch):** once the game stops reading a context with no input for 2 `Work()` calls, the ring is declared empty (write = read, valid = 1). It fired (100+ contexts per run) and changed nothing: still 0 released. Both XMA changes were guesses with no measured effect; default **off** from build 180 (`LSWTCS_LOTR_XMASTARVE=1` on).
- **Runs 220-223, `[LOTRVOICE]` (XAudio source-voice creation `sub_82C9EC60`, guest caller 8254F558 in NuSound's `sub_8254F3B0`; callback interface vtable 8207726C: OnStreamEnd `sub_82559300`, OnBufferEnd `sub_8255A810`) and `[VOICETRACE]` (run 221, `sub_8254F988` = SamplesPlayed of one sound object, rising steadily).**
- **Run 223 (build 179), `[XMEMCENSUS]` (`LSWTCS_XMEMCENSUS=0` off):** live blocks of `XMemAlloc` (`sub_82572680`) / `XMemFree` (`sub_82572AB0`) by allocator id and guest caller, every 15 s.
  - The sound heap is not a slow leak. It sits at ~960 KB live (500 blocks) for ~80 s, then jumps to 2,093 KB live (1,023 blocks) in ~30 s while the level starts, and runs out (first `[GAMEOOM]` there).
  - Growth: id 151 from 82C9C8D4 (XAudio's pooled small-object allocator `sub_82C9D058`, chunk arrays from `sub_82C9C8B0`) 125 -> 316 blocks (665 -> 1,375 KB); id 151 from 82CA9700 (XMA playback output buffers, `sub_82CAA060` makes a new 264-byte holder plus a page-rounded buffer when no free one is big enough) 4 -> 17 blocks (128 -> 544 KB).
  - In the same ~30 s NuSound created voices #11 to #128 (`[LOTRVOICE]`), each with its XMA playback (82C9EDB0).
- **Correction of runs 209-216's reading, from run 223's `[FNCOUNT]`:**
  - NuSound **does** destroy its sound objects: 164 voice creations (`sub_8254F3B0`), 135 destructor calls (`sub_8255D448`, which calls the voice's `DestroyVoice`, vtable +72), 116 OnStreamEnd, 162 OnBufferEnd.
  - XAudio never released any of them: 0 XMA contexts released, and the XMA playback teardown (`sub_82CA9C90`, internal vtable +80) ran only from the failed-creation cleanup.
- **Static read of `DestroyVoice` (XMA2 voice vtable 821F81A0 +72 = `sub_82CAB7D0` -> `sub_82CC5DF8`):** it returns without destroying anything when `sub_82C9D810` answers 1, or when the voice's +156 word is set.
  - `sub_82C9D810` looks for `GetCurrentThreadId()` (`sub_82CFE900`: `[[r13+256]+0x14C]`, the KTHREAD's thread id) in the engine's list of its own processing threads (engine+172, count +176). This is XAudio2's "not from a callback" rule.
  - The runtime zero-fills every PCR (main thread, `ExCreateThread`, the XAudio render-driver client thread) and never writes a thread id. So every guest thread has id 0, the list holds 0, and every `DestroyVoice` looks like a call from XAudio's own thread: the voice, its XMA context and its buffers are never freed.
  - The same id is read by D3D's device-owner test (device+11016, set in `sub_82D1EB00`, compared in `sub_82D0A540` / `sub_82D125C8` / `sub_82D18878`) and by the C runtime's per-thread data (`sub_82C8B990`).
- Runs 217-223 archived under `private/runs/run217` ... `run223` with their ELF (builds 173-179).

## Build 180, run 224 (30 November 2026, emulator, `lotr-audio.env` + AUTOSTART=2): a thread id per guest thread; the sound heap no longer fills
- **Build 180 (`kernel_stubs.cpp` `lotr_assign_thread_id`, `LSWTCS_LOTR_THREADIDS=0` off):** each new PCR gets a non-zero thread id at KTHREAD+0x14C (`[[r13+256]+0x14C]`): 1, 2, 3, ... in creation order, as Xenia numbers its XThreads. This covers the main thread, `ExCreateThread` threads (the id is also written to its thread-id output, r5) and the XAudio render-driver client thread. `[THREADID]` prints the first 24.
- `[XATHREAD]` (hook on `sub_82C9D810`): first call `lr=82CC5E48 tid=1 engine=9FA77FD0 list(1): 11 -> 0`. The main thread (1) calls `DestroyVoice`, XAudio's list holds only its own thread (11), and the voice is destroyed. All 12 printed calls look the same.
- **Run 224 (build 180; run 223 = build 179 for comparison, one run each):**
  - `[GAMEOOM]` 0 (run 223: 20, the first at the level's start).
  - XMA contexts 208 created, **192 released** (run 223: 137 / 0); the playback teardown (`sub_82CA9C90`) now runs from `DestroyVoice` (lr 82CC5F18).
  - NuSound: 217 voice creations, 203 sound-object destructors, 192 OnStreamEnd.
  - `[XMEMCENSUS]`: the sound heap's live total peaks at 1,039 KB / 629 blocks (run 223: 2,093 KB, full). Pool chunks from 82C9C8D4 peak at 178 (316); XMA output buffers from 82CA9700 at 3 (17).
  - The level was reached (3,400-3,500 draws per frame for the last ~60 s) and ran to the 280 s timeout. No crash. Level 1900+ band 14.2 frames/s (run 223: 14.4).
  - Audio: 24,378 buffers, peak 0.76 (run 223: 31,880, peak 0.12); A/V holds 10 (8,232 ms; run 223: 8, 2,417 ms).
  - The level came ~60 s later than in run 223: the 1300+ draw band lasted 39 s (27 s), and a shader hold of 8 s fell in the 30-60 s window. One run each: not attributable yet.
- Not yet checked: a run longer than ~60 s in the level (gameplay 5 crashed at 233 s, about 50 s into the level), and the console. The D3D device-owner test now sees different ids on different threads; no hang or missing frames so far.
- **Run 225 (control: build 180 with `LSWTCS_LOTR_THREADIDS=0`):**
  - `[XATHREAD]` `tid=0 ... list(1): 0 -> 1`: every `DestroyVoice` returns early.
  - XMA contexts 64 created, **0 released**.
  - The sound heap was already at 1,398 KB live and growing (212 pool chunks from 82C9C8D4, 9 output buffers) when the 280 s timeout came.
  - This run reached the level later still: 2,415-2,515 draws in the last 60 s, so no `[GAMEOOM]` yet. The time to reach the level varies by ±60 s between emulator runs (runs 223 / 224 / 225), so run 224's late level was not the fix.
- Runs 224-225 archived under `private/runs/run224`, `run225` with the ELF (build 180), NTFS LZX.
- **Console test "gameplay 6" staged** (build 180, handheld, same profile and script, no A/B; the tester plays at least 6 minutes in the level). Question: no `[GAMEOOM]` and no crash over a long level session; also frame time against gameplay 4. Package: NRO `01a6116b`, env `6aef63b1`, ELF `private/console/keep/lotr-build180-m0.elf`.

## Console "gameplay 6" (30 November 2026, build 180, handheld, no A/B): the sound heap holds; the sound stops at 272 s; a capture crashes
- 687 s session, level from ~150 s, free play to the crash; 6 manual full captures (L2+R2+R3) at replays 2881, 2897, 3428, 5096, 5905, 5937.
- **Sound heap: fixed on the console.** `[GAMEOOM]` 0 (gameplay 5: OOM then a crash at 233 s). XMA contexts 3,211 created / 3,200 released. `[XMEMCENSUS]` stable at ~1,489 KB live through the level.
- **The sound stopped for good at 272 s** (frames.log: 41,254 buffers played, then none for 415 s; the device's empty time grew from 23 s to 384 s). `[LOTRWAIT]`: XAudio's thread (sched 10) still ran.
  - Cause, from a static read: XAudio's render-driver callback (`sub_82CD8658`, registered by `sub_82CD8AA0`) signals XAudio's thread, waits on {stop, frame ready} with **no timeout** (`KeWaitForMultipleObjects`, r9 = NULL, lr 82CD86D4), and submits a frame only when the answer is 1.
  - Our `KeWaitForMultipleObjects` bounds every wait at 16 ms and answers STATUS_TIMEOUT. The callback then returns without a frame, and the worker's credit for it is gone (`audio_worker_body`: 8 credits, one back per played frame).
  - Each time XAudio's thread is late by more than 16 ms (slow level, A/V holds, captures that hold the game 6-13 s), one credit is lost; after 8, the worker never calls back. The last `[AUDIOQ]` window before the stop shows a 2.0 s A/V hold.
  - Emulator run 224 (build 180) also lost its sound, at 229 s.
- **Crash at 687 s** (`[NX] C++ throw of St9bad_alloc`, then abort). `addr2line` on the kept ELF: `operator new` <- `std::vector<unsigned char>` <- `replay` (`gl_backend.cpp:4760`) <- `render_thread_main`.
  - It is the run-114 `[GLDIVERGE]` diagnostic, which builds 10.5 MB vectors on every capture frame. It ran on the 7th capture (5937), right after the 6th.
  - The host heap was at 2.83 of 3.09 GB in use (261 MB free, 104 MB at the top). Each capture took ~140 MB more for a moment (`[HEAP]` replay 3450: 108 MB free).
  - In play the host heap holds at 2.83-2.86 GB from replay 3150 on: a plateau, not a leak.
- **Performance in the level** (1900+ draws, 272 s): 7.9 frames/s, dt p50 123-148 ms. Gameplay 4's state B: 7.6-7.8, a different session; no A/B, so the thread-id change is not measured.
  - `[THREADCPU]` per replay: main 48 ms, worker sched 7 36 ms, ring walk (sched 1) 28 ms, worker sched 8 21 ms, XAudio (sched 10) 13 ms: about 150 ms of guest turn per frame.
  - `[PARALLEL]`: the turn is held 98-100 % of the time, and 3+ other guest threads wait for it 59-66 % of the time. **The level is bound by the guest turn (one guest thread at a time), not by the GPU.**
  - `hwprof` (heavy band): the walk's turn is 40.5 % `XXH3_hashLong` and 14.8 % `gpu_shm_track` (shared-memory page hashes), as in gameplay 3.
- **Pictures:**
  - `shot_2881`, cutscene: a flat grey band over the horizon (rows ~90-220).
  - `shot_3428`, play: the same band at rows ~140-180, the scene dark, the far field blurred.
  - `shot_5096`, cutscene close-up: the background strongly blurred and grey.
  - `end_present_5905.png` is broken (written during the crash).
  - The `res_*` dumps are raw guest memory, not decoded (noise); `[GLDUMPAT]` dumps early G-buffer draws only.
- **The level's composite chain** (capture 2881, `[GLDRAWCAP]` + `capglsl/`):
  - #3599, pixel shader `1B9B267C`, full screen, 3 textures. It blends the sharp HDR scene with a blurred copy, by a factor computed from the scene's **alpha** (`sat(2 (A c0.x + c0.y) - c2.z)`), then tone maps; resolved to 1256B000.
  - #3602-3603: `5E91DF66`, `4236C21C`, full screen.
  - #3653-3712: `D61A30A1`, geometry drawn opaque (ONE/ZERO) over the result.
  - #3791: `651C7D6C`, full screen. Then the HUD.
- `[POSTDBG]` on the console: the 5 sampled pixels of the HDR scene (format 3 = k_2_10_10_10_FLOAT, host RGBA16F, bias +2) are in range (RGB 0.87-2.1, alpha 0.9995-1). The small RGBA8 chain 320x184 ... 32x16 carries only alpha (RGB 0, alpha 0.24-0.39).
- Logs: `private/runs/console-gameplay6-build180/` (ELF hardlink; `hwprof_heavy.txt` = `tools/hwprof_report.py --band 2`).

## Builds 181-183, runs 226-228 (30 November 2026, emulator, `lotr-audio.env` + AUTOSTART=2): the sound callback's wait; the capture crash; the 7e3 target's range
- **Build 181:**
  - `KeWaitForMultipleObjects`: at XAudio's driver-callback site (lr 82CD86D4) a NULL timeout now waits until an object is signalled, off the turn (`kw_block`), as the 360 kernel does. `LSWTCS_LOTR_XAWAITINF=0` off. `[XAWAIT]` counts these waits and the longest.
  - The audio worker gives a callback's credit back when it submitted no frame, with a 2 ms wait off the turn (`LSWTCS_XACREDIT=0` off); `[XACREDIT]` counts those.
  - The run-114 `[GLDIVERGE]` block is off by default (`LSWTCS_GLDIVERGE=1` on): it caused gameplay 6's crash.
  - `LSWTCS_GLDUMPPS=auto|hash,...`: on capture frames, colour 0 after the first 2 draws of each listed pixel shader (auto = the composite chain above), saved as `dumpps_r<replay>_<draw>_<ps>.png`.
- **Run 226 (build 181):** sound to the end of the run: 48,026 buffers, the last at the last frame (286 s). Run 224 (build 180, same script) stopped at 229 s.
  - `[XAWAIT]`: 16+ waits past 16 ms, the longest 153 ms; each of these was a lost credit before. `[XACREDIT]` 0.
  - `[GAMEOOM]` 0; XMA 973 / 960. Level band ~16.5 frames/s in the emulator.
- **Build 182, `[POSTALPHA]`:** on capture frames, for a float colour source of a resolve (formats 3, 6, 7): alpha histogram and the mean per 9 horizontal bands, every 8th row.
- **Run 227 (build 182, captures at 4300 / 4800):** the HDR scene's host target holds values a 7e3 target cannot.
  - Capture 1: alpha < 0 in 84,915 of 115,200 samples, > 4 in 12,735, NaNs (the band means are NaN).
  - Capture 2: alpha = 1 in 73,395, 1 < alpha <= 2 in 41,805.
  - Centre pixel RGB 1066 / 709 / 322 and alpha 2052; the 360 stores at most 31.875 and 1.
  - The emulator draws only 320 columns (open problem 2), so the rest of the target may be junk there. The console decides.
- **Build 183, A/B state `a`:** with `e` (specialised epilogues), a draw whose colour target 0 is 7e3 gets its output clamped as the 360 stores it: RGB to 0...31.875, alpha to 0...1 rounded to 2 bits. Our RGBA16F host target keeps negative, larger and in-between values. Off by default; `[CLAMP7E3]` counts the draws.
- **Run 228 (build 183, `LSWTCS_ABCYCLE=15`, states default / default + `a`):** no crash; `[CLAMP7E3]` 4,590-18,537 draws per state window; sound to the end. Capture 1's `[POSTALPHA]` came out identical to run 227's (no `a` there), so the row reads were suspect.
- **Build 184:** `[POSTALPHA]` reads each row twice after a `glFinish`, as `postdbg_read` does (Mesa's glthread can return the previous read). Note: a `[POSTALPHA]` line comes just before its `[POSTDBG]` line.
- **Run 229 (build 184, same A/B, `LSWTCS_GLDUMPPS=auto`):** no crash, sound to the end, `[XAWAIT]` 8 waits (longest 17 ms), `[XACREDIT]` 0, `[GAMEOOM]` 0.
  - Both captures fell in state `a`: alpha = 1 in 113,920 and 115,200 of 115,200 samples (a few hundred out of range in the first, likely draws whose clamped program was still building).
  - `dumpps_*` written for `4236C21C` and `651C7D6C` (the emulator's frame had no `1B9B267C`).
  - The emulator cannot judge the picture; the console A/B decides.
- Runs 226-229 archived under `private/runs/run226` ... `run229` with their ELF (builds 181-184), NTFS LZX.
- **Console test "gameplay 7" staged** (build 184, handheld, same script; no cycle). `LSWTCS_ABTOGGLE=MPSHBIkwregdqna`: the tester captures a view with the grey band, toggles state `a` (hold L + R, click the left stick), waits ~10 s, captures again, and toggles back. At least 8 minutes of free play (the sound must last). `LSWTCS_GLDUMPPS=auto`; `GLDUMPAT` off. Package: NRO `24991004`, env `652857b7`, ELF `private/console/keep/lotr-build184-m0.elf`.

## Runs 230-233 (30 November 2026, emulator, builds 184-186): performance candidates before gameplay 7
Performance first, before the console test. The emulator's relative performance is accepted as a screen, as an in-run A/B (states alternating every 15 s in one run); the console confirms.
- **What LOTR already has of TCS's measured gains:** the fast address fold (`LSW_ADDR_FOLD_FAST` in `output_nv`), guest memory without volatile with `-fno-strict-aliasing`, game code at `-O3`, saved shader caches, resolve hand-over, the measured A/B state. **Missing: PGO** (TCS: main thread about 11 % faster). The PGO build and streaming code are here (`LSW_PGO`, `lsw_pgo.cpp`); `tools/pgo_merge.py` copied from TCS; `tools/build_switch.sh` takes `LSW_BUILD_DIR` (PGO in `build/switch-pgo`). A first instrumented build was stopped at 2 %: PGO goes last, after the code it trains on stops changing.
- **Run 230 (build 184, A/B `W`, the walk off the turn for large IBs):** frames stopped at 15 s, right after `W` came on (replay 477). `[WALKOFF]`: a walk never ended, its walker off the turn, and the tile backlog showed a garbage value (`W` leans on TCS's tile worker). The run was cut. `W` rejected for LOTR.
- **TCS state `E`** (aged pages hashed one frame in 4) not tried: it caused shimmer in TCS for a gain within noise.
- **Run 231 (build 184, A/B `X`, XMA decode and LZ2K off the turn):**
  - XAudio's thread (sched 10) CPU per replay: 7.5 ms without, 4.5-4.9 ms with (-35 to -40 %).
  - 1300+ draws: 25.9 against 23.6 frames/s (small sample). Sound to the end.
  - Candidate for the console.
- **Console gameplay 6's profile, again:** the render worker (sched 7) also spends ~35 % of its turn recording and hashing (XXH3 7.9 %, `gpu_shm_track` 7.2 %, `gpu_record_draw_impl` 6.3 %): LOTR's kick walk (`lotr_kick_walk`) runs on the kicking thread. With the D3D thread, ~37 ms of a ~150 ms frame. `[ASYNCWALK]` "handed to the walker 0": TCS's `I` + `k` hook TCS's kick, so they never ran here.
- **Build 185:** with `I` + `k`, LOTR's kick hands the ring to TCS's async walker (`LSWTCS_LOTR_ASYNCKICK`). The device "put" offset is LOTR's (dev+11036, `kDevPutOff`) in the walker's bookkeeping.
- **Run 232 (build 185, A/B without / with `I` + `k`):** the hand-off works (9,383 hand-offs, 9.25 s of IB work on the walker, 8.8 s of it off the turn), but **slower**.
  - The game waits for the walk anyway: phase waits 9.3 s, ring waits 5.8 s.
  - The main thread went from 18 to 26-29 ms per replay; the D3D thread from 15.3 to 3.8; the render worker from 19.2 to 12.9.
  - Frames/s: 1900+ draws 11.8 against 12.5, 1300+ 16.8 against 20.4. As TCS's `W`.
  - Off by default (`LSWTCS_LOTR_ASYNCKICK=1` on).
- **Build 186, our own overhead off by default:**
  - The generated call counters on 9,057 game functions (82480000-82640000 and the XMA library): each call paid an atomic add and three stores (an LL/SC loop on the A57) in the turn. Now behind a late-read switch (`LSWTCS_FNCOUNT=1` or A/B state `l`).
  - The old dump thread read the environment in a static initializer (before `env.txt`), so `LSWTCS_FNCOUNT=0` never worked on the console.
  - `[IMPCOUNT]` (1.1 % of gameplay 6's main-thread turn) is off by default (`LSWTCS_IMPCOUNT=1`).
  - `[XMEMCENSUS]` is off by default (`LSWTCS_XMEMCENSUS=1`).
- **Run 233 (build 186, 480 s, in-run A/B every 15 s: default / default + `X` / default + `l`):**

  | State | fps 1900+ | fps 1300+ | XAudio (ms per replay) |
  |---|---|---|---|
  | `l` (counters on) | 13.0 (82 s) | 21.6 | 7.4 |
  | default (counters off) | 12.1 (59 s) | 20.3 | 7.5 |
  | `X` | 13.8 (68 s) | 21.3 | 4.4-4.5 |

  - `X` is best in the heaviest band and cuts XAudio's turn by ~40 % in every window. Suggestive (emulator, one run).
  - The counters show no difference on the PC, where an atomic add is cheap; the A57 decides.
  - Sound to the end (56,011 buffers), no crash.
- **Run 234 (build 186, `LSWTCS_GPUPROFLOG=1`, `[GPUPAGES]`), 62 level windows:** per frame:
  - 3,483 page hashes (4 KB each), 1,286 of them re-hashes in the same frame;
  - 209 epochs (a new one at every walk; LOTR walks at every kick); 15,491 skipped by `H`;
  - changed mid-frame < 1 page; sampled misses 0.
  - `H`'s 1-in-16 check sample alone was ~1,000 hashes per frame.
- **Build 187:** `H`'s check sample is 1 in 128 (`LSWTCS_SHMSAMPLE=16` sets it back); the rule is unchanged.
- **Run 235 (build 187, same):** re-hashes 1,286 -> 418 per frame (-67 %), page hashes 3,483 -> 3,185 (the first hash of each page per frame is the rest, ~2,800); sampled misses 0. About 3.5 MB less hashing per frame. The rest would need write tracking on guest stores (not tried).
- Runs 230-235 archived under `private/runs/run230` ... `run235` with their ELF (builds 184-187).
- **Console test "gameplay 7" re-staged with build 187** (handheld):
  - The sound over 8+ minutes.
  - The grey band, with the state-`a` toggle and the composite dumps.
  - In-session A/B every 15 s: `MPSHBIkwregdqn` / `+X` / `+l`.
  - Package: NRO `4d9d9f67`, env `28a4901b`, ELF `private/console/keep/lotr-build187-m0.elf`.
- **PGO:** the instrumented build of 187 (`build/switch-pgo`, `-DLSW_PGO=generate`, NACP `0.0.1-pgo`) is building. Its training package (`private/console/sd-pgo`, `stage-pgo.json`, `profiles/lotr-console-pgo.env`: the scripted route then 8+ minutes of play, no captures or A/B) goes to the console after gameplay 7.
- **Changed plan (one session instead of two):** gameplay 7's speed-independent checks (the sound over a long session, the grey band with the state-`a` toggle and the composite dumps) go into the PGO training session, on the instrumented build. The performance A/B (`X`, `l`) moves to the session after it, on the PGO-optimized build, because the instrumented build is ~50 % slower and adds its own counters to every function. `profiles/lotr-console-pgo.env` carries both. `stage-pgo.json` stages into `private/console/sd`, replacing build 187's normal package, whose ELF stays kept as `lotr-build187-m0.elf`.
- **PGO instrumented build** (`build/switch-pgo`, `-DLSW_PGO=generate`, NACP `0.0.1-pgo`): full build ~65 min with 2 jobs; NRO 88.9 MB (normal: 59.6), ELF 290 MB.
- **Run 236 (instrumented, emulator):** boots and reaches the level, no crash, level ~14.5 frames/s (normal build ~16.5-17 in the emulator). Host heap at the end 2,828 MB in use, 319 MB free (as the normal build).
  - **No counts written:** `[PGO] cannot open sdmc:/lswtcs/pgo/...stream.tmp`. `lsw_pgo.cpp` (from TCS) makes only the last folder level, and a card without TCS's `sdmc:/lswtcs` has none. The training session would have been lost.
  - Fixed: LOTR's own folder, `sdmc:/lotr/pgo/lotr_<run>.stream`, each level made in turn.
- **Run 237 (fixed instrumented build, emulator, 224 s):** snapshot 1 after 1 minute (5.3 MB, 45.8 s in the emulator), snapshot 2 (6.7 MB, 271 ms); the stream reached the card (68 objects).
  - `tools/pgo_merge.py` on that stream, into a throw-away profile folder as short as `private/pp`: `merge-stream` exit 0, 68 `.gcda` files, summaries set.
  - A scratch folder with a longer path failed the 259-character check: keep the profile folder short. The emulator stream and the test folder were then deleted, so the console's counts go into an empty `private/pp`.
- **Combined console session staged** (`private/console/sd`): the instrumented build 187 with `profiles/lotr-console-pgo.env`. Package: NRO `53c66200`, env `9c895872`, ELF `private/console/keep/lotr-build187-pgo.elf`.

## Console "gameplay 7 + PGO training" (30 November 2026, build 187 instrumented, handheld)
- Session 783 s: the script reached the level (frame ~2400) and ran to 255 s, when the tester took over; free play to the end. No crash.
- **Sound fixed on the console:** 139,062 buffers played, rising to the end (gameplay 6 stopped for good at 272 s). `[XAWAIT]`: 32 waits past 16 ms, longest 68 ms. `[XACREDIT]` 0, `[GAMEOOM]` 0.
- **PGO training:** 7 snapshots (`sdmc:/lotr/pgo/lotr_0000188780EC4263.stream`, the last 7.1 MB, 68 objects, ~1.1-1.5 s each). `tools/pgo_merge.py` into `private/pp`: 68 `.gcda`. The instrumented level ran ~4.5 frames/s (chain swap-to-swap median 219 ms, 49 frames of 1300+ draws), as expected for counters on every edge.
- **Grey band, A/B not taken:** all four full captures (2402 and 2489 by the script, 2405 and 4274 by the tester) are in the profile's state. The toggle was pressed once, at replay 4291, after the last capture; the session ended at ~4363 with no capture in state `a`.
- **`[POSTALPHA]` on the console (the first with the fixed reads),** HDR scene (format 3) resolved to 11373000, 115,200 samples per capture:
  - capture 2402: alpha < 0 801, NaN in band 0, > 1 16,096 (<= 2 2,021, <= 4 13,884, > 4 191); mean by band (top to bottom) NaN 1.69 2.18 0.10 0 0 0 0 0;
  - 2405: NaN 1.69 2.18 0.09 0 ...; 2489: NaN 2.44 1.05 0 ... 0.14 0.04; 4274: NaN 2.44 1.06 0 ...
  - So ~14 % of the scene's alpha is outside the 360's 0...1, in rows ~80-240: the sky and the band (rows ~130-220 in the shots). The 360's 7e3 target would store at most 1 there.
- **The band is in the composite's output already:** `dumpps_r2401_3583_1B9B267C.png` shows it; `5E91DF66`, `4236C21C` and `D61A30A1` leave the picture as it is (identical dumps).
- **The composite's inputs** (capture 2402, `[GLDRAWCAP]`): `1B9B267C` samples t0 = 0EDD5000 (640x360, the blurred copy), t1 = 0E691000 (320x180 bloom, RGBA8), t2 = 11373000 (the sharp scene). Colour = scene + (blur - scene) x sat(2 (blur.a c0.x + c0.y) - c2.z) + bloom^2, then a filmic tone map. The **blur factor reads the 640x360 copy's alpha**, not the scene's.
- **That alpha comes from depth:** `63ADE09F` (#3533) reads the scene (RGB) and the resolved depth 121D3000 (k_24_8, `.x`) and writes alpha = sat(depth k + b), k and b from a VS interpolator. `0690F45B` blurs it (640 -> 320 -> 320), `CCD62F8B` (#3539) combines a 10x5 texture, 0EA15000 and the blurred copy into 0EDD5000. The scene's alpha reaches only the composite's output alpha (read next by `5E91DF66`).
  - So state `a` (the 7e3 clamp) may not change the blur at all; the depth chain decides it.
  - `[POSTDBG]` of the copies: 0EA15000's alpha (the depth-derived amount) is 1.0 at all 5 sampled points, the screen centre included; 0EDD5000's is ~0.30 at 4 of 5. Whether that is the 360's value cannot be told without the constants.
  - The level's depth is D24S8 (`[GLPASS]` depth format 0 in every pass, gameplay 6 and 7); our depth resolves are R32F of the same 0...1 value, so the encoding matches.
- Logs: `private/runs/console-gameplay7pgo-build187/` (ELF hardlink, the PGO stream).

## Build 188 (PGO p1) and the gameplay 8 staging
- **PGO-use build** (`build/switch-pgo`, `-DLSW_PGO=use`, NACP `0.0.1-p1`), from the merged counts. Runtime files edited after the training lose their counts only in the functions whose control flow changed (`-Wno-error=coverage-mismatch`): the new diagnostics went into cold functions (`postdbg_resolve`, the script parser) so that `replay()` keeps its profile.
- **Script step `abtoggle`** (`lsw_input_script.cpp`, `win32_switch.cpp`): the same request as the L + R + left stick combo. `tests/scripts/lotr_gameplay2.txt` = gameplay 1's route plus two grey-band A/Bs at still views (capture, `abtoggle` to state `a`, 10 s, capture, `abtoggle` back), so the console A/B no longer depends on the tester's timing.
- **`[POSTCONST]`** (capture frames): for each resolve, the pixel and vertex shader float constants of the draw just before it: for the composite, c0 and c2 of the blur factor; for `63ADE09F`, the VS constants behind k and b.
- **`[POSTALPHA]` for format 5** (k_16_16_16_16, host RGBA16 SNORM = value / 32, scaled back): the alpha of the 640x360 copies.
- **`post_<dest>_r<replay>_rgb.png` / `_a.png`:** pictures (at most 640x360) of each float resolve source of at least 640x360: the HDR scene and the two half-size copies, RGB as v / (1 + v) and alpha as grey 0...1, orange 1...2, red > 2, blue < 0, magenta NaN. They show whether the band is already in the scene or comes from the blur amount.
- PGO-use build done (exit 0, NRO 63.9 MB). The build passes `-w`, so a missing mismatch warning proves nothing; the profile is in use: `gl_backend.o` has 60 `.text.hot` sections in `build/switch-pgo`, 0 in `build/switch`.
- **Polish in the emulator before the next console session.** The emulator judges crashes and relative speed (in-run A/B), not the picture (open problem 2).
- **`LSWTCS_GLRESOLVECPU=1` (emulator only, off by default; `gl_rt.inc do_resolve`):** on Ryubing a GPU-side read of a render target sees a stale, cropped picture while `glReadPixels` of its framebuffer is right (runs 99-120). This copies each 1x resolve through the CPU: `glReadPixels` of the source (colour as float RGBA, depth as float), the copy's multiplier, `glTexSubImage3D` into the destination; no hand-over; MSAA copies keep the blit. `[RESOLVECPU]` counts them. If the emulator then shows the level's final picture, the grey band can be worked on there.
- **Run 238 (normal build 188, `lotr_gameplay2.txt`, `LSWTCS_GLRESOLVECPU=1`, 612 s):** script done, no crash; `abtoggle` at the 4 planned points ([ABTOGGLE] presses 1-4), 5 captures.
  - The composite's output (`dumpps_*_1B9B267C`) is now the whole level picture in the emulator, grey band included, as on the console; the final shot is still the 320-column crop (some GPU-side read is left in the present path).
  - The emulator matches the console here: the scene's alpha by band 1.69 / 2.16 (console 1.69 / 2.18).
  - State `a` leaves the band as it is.
  - `[POSTCONST]` of `1B9B267C`: c0 = (1, 0, 0.2, 0), c2.z = 1, so the blur factor is f = sat(2 A.a - 1). The 640x360 copy's alpha by band: 0.93 0.68 1.00 0.38 0.30 ... 0.30: the band's rows are fully blurred, the ground sharp.
  - `post_11373000_rgb.png`: **the band is already in the HDR scene**, before any blur; its alpha (1-4, red/orange) comes from one draw.
- **Reference (YouTube, PC version, the same view):** mountains, the distant army and the towers between sky and ground. The band is a fault, not the game's look.
- **Runs 239-240 (`tests/scripts/lotr_band.txt`: the level, one capture, done; ~8 min):** dumps by draw index missed (this frame had 3,912 records, not 3,891); by pixel shader (`GLDUMPPS`) they hit:
  - after the fog (`42D7A408`) the scene is right: mountains, army, towers, banners;
  - the distant-mist ring (`4AC0A42C`, 2048x256 DXT5, depth LEQUAL with writes) then paints the flat band over all of it, the elves' helmets included.
- **Cause:** the G-buffer is drawn in two predicated tiles; its depth is resolved to memory (0x121D3000 rows 0-512, 0x12453000 the rest) and put back into EDRAM by drawing it as 32-bit colour at the depth buffer's own base 1328 (#1721 full screen; #3154 rows 0-112, which the shadow map at base 720 / pitch 960 overwrites: 112 tiles). On the 360 colour and depth share EDRAM; our render target cache keys them apart (`rt_get`), so the host depth never got it back.
- **Build: `depth_restore_maybe` (`gl_backend.cpp`, `LSWTCS_GLDEPTHRESTORE`):** such a draw also writes the resolved depth (R32F) into the host depth buffer within its scissor (`gl_FragDepth`, depth ALWAYS). `noinline noexcept`, called from an existing block of the draw loop (a call that cannot throw adds no block, so the loop's PGO profile still matches).
  - Run 241: restores happen (full screen and 112 rows) but the band stayed on the left: with stitching (state `S`, `[GLSTITCH] region 0x121D3000`) the frame's resolves go into the composite and the part's own texture held an older frame's depth, the mist ring's included. Fixed: the stitched composite first.
  - **Run 242: the band is gone** (the mist ring changes the scene's mean 45.141 -> 45.142; mountains, army, towers and banners show). But the depth of field now blurs the whole picture: the 640x360 copy's alpha is 1.0 everywhere (run 238: 0.30 on the ground), and the depth-derived amount (0EA15000) is ~0.19 instead of 1.0. The wrong depth had hidden a second fault in that chain. Lead: `CCD62F8B` also reads a 10x5 RGBA8 texture at 0E56F000 straight from guest memory, and no resolve of the frame writes it (a focus value the game may compute on the GPU).
  - So `LSWTCS_GLDEPTHRESTORE` is **off by default** for now (`=1` on); a band is easier to play than a blurred screen.
- **`LSWTCS_GLRESOLVECPU=N`:** CPU copies from replay N on (1 = all). They made the boot ~2x slower (run 238: frame 400 at 228 s); a picture test can start them a little before the level. Builds; not yet run.
- **Test toolbox (short tests for when a question needs them; `docs/05-test-toolbox.md`):** `tools/quick_test.py`
  `boot | level | picture | play | perf`, `profiles/lotr-quick.env`, generated scripts `tests/scripts/_quick_<kind>.txt`
  (ignored by Git). New script pieces: `resolvecpu on|off` (CPU resolves from that moment) and `waitdraws ... LOADS=K`.
  Measured once each (normal build 188, emulator):
  - `boot` ~1-1.5 min, 200 frames, no crash;
  - `picture`: 1st try noise (5 s of CPU copies = 5 frames); 2nd stopped in the intro cutscene at 3 loads (3000+ draws too);
    3rd (wait for 15 loads, no presses) right picture but 470 s; 4th (presses from frame 150, `LOADS=18`, 30 s warm) right
    picture in 259 s (level at 202 s);
  - `perf --states MPSHBIkwregdqn,MPSHBIkwregdqnX --secs 60`: 347 s; `X` -13.6 % swap-to-swap p50 (92.0 -> 79.4 ms, 6 windows
    each; relative, emulator);
  - `play --secs 30`: 265 s, no crash, 20,629 buffers, `[XAWAIT]` 16 (longest 23 ms).
  - Not possible: save states (Ryubing has none); fixed frame time (`LSWTCS_FIXEDDT` hooks TCS's timer address only).
- Runs 238-241 archived under `private/runs/run238` ... `run241`, NTFS LZX; run 242 stays in `private/emu-runs/2026-12-01_01-32-11-lotr_band-done` (the folder was held open), LZX. No crash in any, so no ELF kept for them.
- Normal build 188 (`build/switch`): the same sources. From Git Bash, `tools/build_switch.sh` must run under devkitPro's MSYS2 bash (`/c/devkitPro/msys2/usr/bin/bash.exe -lc 'cd ... && sh tools/build_switch.sh'`), as its header says; the plain call fails on the cache path.

## Console "PGO training 2" (1 December 2026, build 187 instrumented, handheld) and PGO p2

- The second training session on the instrumented build 187 (`2026-12-01_09-26-31`): 302 s, 4,020 replays, no crash; 3
  periodic snapshots to `sdmc:/lotr/pgo/lotr_00001941BA61FB87.stream` (5.1, 6.6, 7.0 MB; 0.86-1.53 s each). Chain swap-to-swap
  p50 by window 70-235 ms (instrumented: counters on every edge, as in gameplay 7).
- **PGO p2:** `tools/pgo_merge.py private/logs/pgo` on both streams (gameplay 7's and this one) into a fresh `private/pp`:
  `merge-stream` exit 0 twice, 68 `.gcda`, summaries set (runs 2). p1's profile is kept in `private/pp-p1`
  (`private/pp-streams-p1`). Build 188 (p1) is unchanged; p2 is not built yet.
- Logs: `private/runs/console-gameplay7pgo2-build187/` (ELF hardlink, the stream), NTFS LZX.

## Dirty-page tracking (1 December 2026, build 189): the walk hashes only pages written since their last hash

- **Why (the largest gain per step, guest threads in parallel next).** Gameplay 6's heavy band, by turn-holding
  samples (`hwprof`): guest code 53.6 %, our native PM4 walk 31.1 %, other runtime 8.8 %, blocked 5.1 %; page hashing (XXH3
  over 4 KB pages in `gpu_shm_track`) ~13-14 % of the turn. Moving the walk to its own thread did not help (run 232: the main
  thread waits for it anyway, 18 -> 26-29 ms per replay), so the walk's own cost goes first.
- **Generated code (`tools/passes/dirty_pages.py`, step 9 of `run_passes.py`, on `output_nv`):** every guest store clears its
  page's byte in `lsw_page_clean` (1 byte per 4 KB page of the 4 GB window; 1 = unchanged since the walk hashed it). Stack stores
  are left unmarked: 112,929 `r1 + N` stores and 40,693 `stwu` (the GPU never reads guest stacks). Marked besides the scalar
  macros: 8,392 vector stores, 41 `dcbz`, 541 `stwcx.`/`stdcx.`. A mark is `lsr` + `strb wzr` (no branch: the PGO CFG
  checksums still match). Static cost on two units at `-O3`: +2.5 % and +0.1 % instructions (an asm store instead: +2.6 % and
  -0.5 %; C stores kept, `LSW_DIRTY_MARK=2` selects asm, `0` no marks).
- **Native writers:** `lsw_guest::WriteScope` (Mesa build) clears the bytes of the pages it wrote, after the write; `NtReadFile`,
  the native memcpy/memset, lz2k and XMA all write through it. CP writes clear the byte in `gpu_shm_invalidate`. The runtime's own
  `PPC_STORE_*` uses the marked macros (it includes `output_nv/ppc_context.h`).
- **Walk (`kernel_stubs.cpp gpu_shm_track`), A/B state `b`:** a valid page with its byte set is taken as unchanged without a hash,
  except one check in 64 (`LSWTCS_DIRTYSAMPLE`). A written page is always hashed (H's and E's skips do not apply in `b`); the walk
  sets the byte, fences, then hashes. A check that finds new bytes prints `[DIRTYMISS]` and turns `b` off for the session.
  `LSWTCS_DIRTYVERIFY=1` (diagnostic): every clean page is still hashed and each miss printed, `b` staying on.
- Not in the default state until measured.
- Normal build 189 (`build/switch`): exit 0, NRO 60.4 MB; ELF kept as `private/console/keep/lotr-build189.elf`.
- **Run 243 (`quick_test play --secs 45`, state `MPSHBIkwregdqnb` from boot, `LSWTCS_DIRTYVERIFY=1`, 222 s):** level at 167 s,
  no crash, **0 `[DIRTYMISS]`** from boot through the level's load and 55 s of play (every clean page hashed and compared).
  Evidence that no writer the walk depends on is unmarked in this route; not a proof for other places.
- **Run 244 (`quick_test perf --states MPSHBIkwregdqn,MPSHBIkwregdqnb --secs 120`, 417 s):** level at 297 s, no crash, 0
  misses in the 1-in-64 checks. By 10 s window after the level (the first window, still the load, left out):
  - guest CPU per replay (all guest threads): without `b` 86.4 / 90.1 / 89.1 / 88.2 / 87.8 ms (mean 88.3), with `b` 84.7 /
    83.0 / 82.6 / 81.2 / 80.2 (and 88.0 in the window right after the switch): **about -6 ms, -6.8 %**, no overlap;
    ns per guest call 349 -> 328 (-6 %);
  - pages hashed per frame ~4,300 -> ~530 (-88 %), skipped ~28,500 -> ~32,000; the walk's own clock 39-42 -> 34-37 ms per frame;
  - swap-to-swap p50 80.5 -> 77.8 ms (-3.5 %, 12 windows each; the emulator's pacing, not the console's).
  - Emulator only, relative. The marks' own cost is in both states (static estimate up to +2.5 % of guest instructions);
    across builds it shows as ns per guest call on the console.
- `tools/quick_test.py`: `perf` leaves out the first window after the level (it still spans the load: 178 ms in run 244); every
  kind prints `[DIRTYMISS]` lines and, with `LSWTCS_GPUPROFLOG=1`, the last `[GPUPAGES]` lines.
- Runs 243-244 archived under `private/runs/run243-build189`, `run244-build189` (NTFS LZX); no crash, the ELF is in `keep/`.

## Build 189 PGO p2 and the gameplay 8 / 8b staging (1 December 2026)

- **PGO p2 build** (`build/switch-pgo`, profile `private/pp` from both training streams, NACP `0.0.1-p2`): exit 0, NRO 66.1 MB;
  the profile is in use (`.text.hot` sections in the game units). The write marks add no branch, so the generated code keeps its
  counts; `gpu_shm_track` changed its control flow and loses its own.
- **Run 245 (`quick_test level`, PGO p2, state `MPSHBIkwregdqnb`):** level at 198 s, no crash, no `[DIRTYMISS]`. Archived in
  `private/runs/run245-build189p2` (LZX).
- The normal build got its own NACP version `0.0.1-r189` (relink only; the ELF is byte-identical to the one runs 243-244 tested).
- **Staged** (`private/console/stage-p2.json` label `p2`, `stage-ref.json` label `r189`; one card): `lotr.nro` = PGO p2,
  `lotr-ref.nro` = no PGO, the same `env.txt` and `lotr_gameplay2.txt`. `profiles/lotr-console-gameplay.env`: A/B
  `MPSHBIkwregdqn,MPSHBIkwregdqnb,MPSHBIkwregdqnX` every 15 s (`l` dropped), toggle `a` by the script. Kept ELFs
  `keep/lotr-build189-p2.elf`, `keep/lotr-build189-r189.elf`; `LEIA-ME.md` in Portuguese (gameplay 7's moved to
  `keep/LEIA-ME-gameplay7.md`). Questions: PGO p2 vs none (ns per guest call by state, same route), `b` and `X` in-session.

## Route 1, stage 1 (1 December 2026, build 190): the XAudio thread runs beside the turn (state `m`)

- **Next: the threads in parallel (no console tests for now).**
- **Run 246 (build 189, `quick_test play`, `LSWTCS_IMPCOUNT=1`, `LSWTCS_SPINREAL=1` + `L` from boot, 216 s):** no crash, no
  `[SPINLOCK]` stall, sound to the end (37,506 buffers): real spinlocks work in LOTR (first time). Kernel calls per second in
  the level by scheduler id (the census for route 1):
  - main (0): 58,815, of which critical sections 56,000; then `MmSetAddressProtect` 796, `KeGetCurrentProcessType` 488, TLS,
    `Ob*`, priorities, `XamInputGetState`, `XMACreateContext` 17;
  - render worker (7): 3,510 (`KeGetCurrentProcessType` 1,168, critical sections 1,474, spinlocks 362, `VdSwap` 10 ...);
  - walk thread (1): 517 (spinlocks 218, `KeWaitForSingleObject` 50 ...);
  - **XAudio (10, entry 82CD4B40): 12,512: critical sections 11,926, `KeSetEvent`, `KeWaitForMultipleObjects` and
    `XAudioGetVoiceCategoryVolume` 182 each, `MmGetPhysicalAddress` 35, 3 others;**
  - CPU per replay (emulator, IMPCOUNT on): main 30.7, worker 29.3, walk 21.8, XAudio 16.2 ms (7.5 without the counting, run 233).
- **Why XAudio first:** few kinds of kernel calls, all either host-locked already (critical sections are host mutexes) or a single
  store (`KeSetEvent`); it shares state with the game only through critical sections.
- **Build 190:**
  - `tools/passes/parallel_guest.py` (step 10): the quantum counter is per thread (`ctx.gil_ctr`, a new `PPCContext` field;
    the global one would bounce between cores at every guest call); the guest's 75 fences (47 `lwsync`, 15 `eieio`, 13 `sync`)
    are `dmb ish` (`LSW_GUEST_FENCE`) instead of compiler barriers only. No branch added (PGO counts still match).
  - `lswtcs_gil_quantum` adds 1024 to the global total (`[THREADCPU]` guest calls, hwprof). Urgent rejoins push the holder's own
    counter (`g_sched_ctxp`, the thread body's context, registered and cleared under the scheduler mutex).
  - Critical sections: a lock-free open-addressing table before the mutex-guarded map (70,000 lookups a second went through one
    global mutex). `LSWTCS_CSFAST=0`: the map only.
  - Kernel objects: taking a signal in `KeWaitForMultipleObjects` (wait-any) and releasing a semaphore are compare-and-swaps on the
    big-endian SignalState.
  - **State `m`:** a guest thread whose entry is in `LSWTCS_FREEENTRY` (LOTR default `82CD4B40`) leaves the turn at the start of
    its `KeWaitForMultipleObjects` while `m` is on, moves to core 2 (`lsw_offcore_begin`, priority 0x2B) and runs its guest code
    there. Stubs marked FREE run without the turn; any other stub takes the turn for its own duration (`LswFreeBorrow` in
    `PPC_FUNC_PROLOGUE`) and gives it back; so does a spinlock taken while `L` is off. `[FREETHREAD]` every 5 s: switches, seconds
    free, stubs that took the turn by name.
- **Run 247 (build 190, `play`, `MPSHBIkwregdqnbm` from boot, 211 s):** level at 156 s, no crash, no stall; XAudio free for
  210 s with 185 borrows (0.9 a second: `NtWaitForSingleObjectEx` 93, `NtReleaseSemaphore` 62, `KeGetCurrentProcessType` 30).
  Sound in the level in real time (1,875 buffers per ~10 s), fewer output underruns (8 against 33 in run 246's 55 s of play).
- **Run 248 (build 190, `perf --states MPSHBIkwregdqnb,MPSHBIkwregdqnbm --secs 120`, 334 s):** no crash. By 10 s window after
  the level (first left out):
  - **replays per window: 125 / 127 / 128 / 126 / 127 / 129 without `m`, 151 / 146 / 142 / 148 / 149 with: +16 %**, no overlap;
  - guest CPU per replay 82.9-85.5 against 77.8-82.4 ms; swap-to-swap p50 75.9 against 70.8 ms (-6.7 %, 12 and 15 windows).
  - Emulator only (x86 orders memory more strictly than the A57: an ordering fault this misses would show only on the console).
- Runs 246-248 archived under `private/runs/run246-build189`, `run247-build190`, `run248-build190` (LZX); ELF
  `private/console/keep/lotr-build190.elf`.

## Route 1, stage 2 (1 December 2026, build 191): the main thread runs beside the turn (state `y`)

- **Build 191:** state `y` frees the main thread (scheduler id 0) the same way. It switches at any FREE stub (the FREE prologue
  now calls `free_switch` for candidates; the main thread decides only once it has its scheduler id: build 191's first try
  cached "no" from a stub called before `lswtcs_gil_enter`, run 249). Its core: core 2 at 0x3B, below everything there (audio
  output 0x2B, Mesa's worker 0x2C, compile worker 0x2D), so it only takes their idle time; the render thread (core 1) is left
  alone (`LSWTCS_FREEMAIN_MASK`, `LSWTCS_FREEMAIN_PRIO`; runs 250-251 used cores 1-2).
  - Stubs made FREE (all no-ops, thread-local, or under their own mutex): `MmSetAddressProtect`, `KeGetCurrentProcessType`,
    `KeTlsGetValue/SetValue`, `Ob*`, `KeSet/QueryBasePriorityThread`, `XamInputGetState/GetCapabilities/SetState`,
    `KeDelayExecutionThread`, `NtReleaseSemaphore` (host semaphore), `XNotifyGetNext`, `MmQueryStatistics`, `MmMapIoSpace`,
    `XMACreate/ReleaseContext`, `RtlInitializeCriticalSection`.
  - Safety nets: a free thread's `sched_yield_turn` / `sched_yield_to` only yield the core; the urgent and off-turn helpers just
    run the work; its quantum keeps the kernel clock and the KPRCB ticks moving (its spin-waits see time pass);
    `pm4_walk_site` takes the turn (the walk's globals belong to it).
- **Run 249 (`play`, `bmy`):** the main thread was never a candidate (the bug above): an `m` run. No crash.
- **Run 250 (`play`, `bmy`, fixed):** both free from boot, level at 188 s, no crash or stall; 234 borrows a second, most from
  five stubs at ~30 a second each, all made FREE since.
- **Run 251 (`perf --states MPSHBIkwregdqnbm,MPSHBIkwregdqnbmy --secs 160`, 356 s):** no crash. By 10 s window after the level
  (first left out):
  - **replays per window: 134 (109-142, 7 windows) with `bm`, 198 (186-220, 8 windows) with `bmy`: +48 %**;
  - swap-to-swap p50 66.4 against 53.1 ms (-20 %); guest CPU per replay 85-117 against 69-85 ms;
  - the free main thread took the turn for the GPU walk (`pm4_walk_site`) ~30 times a second; other borrows rare.
- **Risks the emulator cannot show:** x86 keeps stores in order, the A57 does not. A page whose write-mark store becomes visible
  before its data store, while the walker hashes it, could stay stale; `b`'s 1-in-64 check would report it (`[DIRTYMISS]`) and turn
  `b` off. Any ordering fault in our own runtime between a free thread and the turn would show as rare corruption, not a clean
  crash. The console decides; A/B so each state can be judged apart.
- **Run 252 (final build 191, main free on core 2, `play`, `bmy`, 344 s):** level at 291 s (the route's time varies 156-297 s),
  no crash, no `[DIRTYMISS]`, sound to the end (41,260 buffers, no A/V holds). Replays per 10 s window in the level while playing:
  105-123 (run 250, cores 1-2: 97-128; run 247, `m` only: 71-81).
- Runs 249-252 archived under `private/runs/run249-build191` ... `run252-build191` (LZX); ELF
  `private/console/keep/lotr-build191.elf` (the final build 191: main free on core 2).
- `profiles/lotr-console-gameplay.env` (gameplay 8): A/B `MPSHBIkwregdqn,MPSHBIkwregdqnb,MPSHBIkwregdqnbm,MPSHBIkwregdqnbmy`, 15 s each.
- **PGO p2 rebuilt with build 191** (`build/switch-pgo`; only the runtime recompiled). **Run 253 (`quick_test level`, PGO 191,
  `bmy`):** level at 265 s, no crash; both threads candidates. Archived `private/runs/run253-build191p2` (LZX).
- **Gameplay 8 / 8b restaged with build 191** (supersedes the build 189 staging above, never run): `lotr.nro` = PGO p2
  (`keep/lotr-build191-p2.elf`), `lotr-ref.nro` = no PGO, NACP `0.0.1-r191` (`keep/lotr-build191-r191.elf`, byte-identical to the
  ELF runs 250-252 tested); A/B default / `b` / `bm` / `bmy`, 15 s each; `LEIA-ME.md` in Portuguese with the risk of ordering
  faults the emulator cannot show. No console test possible then; it waits on the card.

## The walk once the turn is mostly walks (1 December 2026, builds 192-193): state `b`'s all-clean fast path

- **Next: stage 3 (the GPU threads).** First the numbers: in run 251 (`bmy`) the PM4 walk held the turn 7.7 s of
  every 10 s (ring walks 23,000 a window, guest code between walks 2.3 s). Freeing the GPU worker threads could gain at most that
  2.3 s; the walk itself was the larger lever.
- **Build 192:** `[GPUWALK]` (with `LSWTCS_GPUPROFLOG=1`): the walk's per-frame breakdown on stdout (walk without recording,
  recording, prepare, vertex hash+copy, guest ISR inside walks).
- **Run 254 (`perf`, `bmy`, 60 s):** the still view was a light scene this time (411 draws, 60 swaps a second); walk 2.3 ms a frame.
- **Run 255 (`play`, `bmy`, `LSWTCS_PREPPROF=1`):** heavy frames (16 windows of 1,500+ draws, 3,444 on average): **walk 42.0 ms a
  frame: recording 35.9 (vertex hash+copy 23.0, prepare 5.0), 12.2 us a draw, 6.7 of them in `gpu_shm_track`** while 226 KB a
  frame were uploaded. `[RECPROF]`: constants 0.83 us, indices + record 0.41 us a draw. Draws share large vertex ranges, every
  walk is a new epoch, and the page loop visited the same clean pages again and again (and paid an atomic add per page).
- **Build 193:** with `b`, a range whose clean bytes are all 1 (`memchr` for a 0) returns at once; a clean byte is set only right
  after a hash and `gpu_shm_reset` now clears them, so all clean means valid and unchanged. One call in 64 still goes through the
  page loop (where the sampled check is). The skip counter is no longer atomic. `LSWTCS_SHMFAST=0`: off.
- **Run 256 (build 193, same as 255):** **walk 17.2 ms a frame (-59 %), `gpu_shm_track` 0.62 us a draw (-91 %)**, 20 heavy windows
  (3,312 draws); no `[DIRTYMISS]`, sound clean (0 blocks turned down). Replays per 10 s window while playing 64-146 (run 255:
  58-131). Per replay now: main (free) 23 ms, render worker (sched 7) 17, walk thread (sched 1) 9, XAudio (free) 8; host render 12,
  Mesa 10. The main thread and the turn are about even, so freeing sched 7 would gain ~10 % at most: stage 3 waits; guest-code
  speed (PGO, then codegen) is next.
- Runs 254-256 archived under `private/runs/run254-build192`, `run255-build192`, `run256-build193` (LZX); ELF
  `private/console/keep/lotr-build193.elf`.
- **PGO p2 rebuilt with build 193** (`build/switch-pgo`; the fast path adds no branch to the generated code, so the profile counts
  still match). **Run 257 (`quick_test level`, PGO 193, `bmy`):** level at 266 s, no crash, no `[DIRTYMISS]`. Archived
  `private/runs/run257-build193p2` (LZX, ELF hardlink).
- **Gameplay 8 / 8b restaged with build 193** (supersedes the build 191 staging, never run): `lotr.nro` = PGO p2 (NACP
  `0.0.1-p2`, `keep/lotr-build193-p2.elf`, NRO `d75bfa6a`), `lotr-ref.nro` = no PGO (NACP `0.0.1-r193`,
  `keep/lotr-build193-r193.elf`, NRO `fc7cc485`); same A/B (default / `b` / `bm` / `bmy`, 15 s each). `LEIA-ME.md` now says `b`
  includes the fast path. Waits on a console session (handheld).

## Guest-code speed: stack accesses without the address fold (1 December 2026, build 194)

- **Next: guest-code speed.** Where it goes: the console profile of gameplay 6 (heavy band) is flat on the main
  thread (top function 3.6 %), so only a change to every function counts. The PGO ELF of build 193 has 12.4 M guest-code
  instructions; 643,000 are the address fold's `and #0x9fffffff`, each with a `cmp` and `csel` (plus an `add` for the offset and a
  register-offset access): the fold is about a sixth of the guest code. Stack sites (`ctx.r1.u32 + N`) are ~29 % of the memory
  sites (245,822 of ~835,000).
- **Why the stack needs no fold:** the fold is the identity below 0xA0000000. The main stack is at 0x835FFFF0; thread stacks
  come from `g_phys_alloc` (0x88000000-0xA8000000). Their folded alias (0xA0000000+ -> 0x80000000+) is the same host memory and
  the same physical address, and the validators (`kout_ok`) accept it. The game writes r1 only by stwu/addi, from the frame
  pointer, from the back chain, and in two context-restore functions (`sub_82C98F4C`, `sub_82D49FE0`: longjmp-like, `ld r1`).
- **`tools/passes/stack_fast.py` (step 11 on nv):** `uint32_t lsw_sp = ctx.r1.u32;` in every function, refreshed after each
  write to ctx.r1 (89,568) and each call (203,782; a callee restores r1 by the ABI, the reload keeps the context restores exact);
  92,200 stack loads, 112,929 stores and 40,693 stwu use `base + sp + N` in 64-bit arithmetic, so GCC keeps base + sp in a
  register. `LSW_STACK_FAST` (CMake cache, GameCode): 1 default; 0 the fold (on one TU: the same instruction count as before);
  2 checked (`[STACKBAD]` from `lsw_stack_bad`, then the fold). `run_passes.py --check`: byte-exact.
- **Runtime (kernel_stubs.cpp):** `lsw_stack_va` folds the stack pointers of ExCreateThread and the XAudio client threads; the
  async walker gets a 64 KB stack (its r1 was 0, so an interrupt run from its context had its frame at 0xFFFFFE00).
- **Static:** one TU (ppc_recomp.30) 38,476 -> 36,101 instructions (-6.2 %); whole guest code (no PGO) 11.03 -> 10.22 M
  (-7.4 %), fold `and`s 622 k -> 415 k; NRO 59.99 -> 56.66 MB. A stack store is now e.g. `stur w0, [x5, #-224]`.
- **PGO:** a test TU with `--coverage` shows the fold's `?:` as CFG blocks (13 blocks against 5 without it): with the pass on,
  the p2 profile misses nearly every function. `build/switch-pgo` is configured with `LSW_STACK_FAST=0` (the p2 CFG) until a
  training session on a stack-fast build.
- **Run 258 (build 194 checked, `LSW_STACK_FAST=2`, `play --secs 60`):** level at 219 s, no crash, **0 `[STACKBAD]`**; 128
  XAudio callback waits over 16 ms and 77 blocks turned down by the limiter (the checked build is slower; run 256 had 0).
- **Runs 259-260 (`perf`, default state, 120 s, emulator):** build 193 without PGO (`lotr-ref.nro`) 413.1 ns per guest call
  (sd 11.3, 12 windows), build 194 405.7 (sd 7.6, 11 windows): **-1.8 %, 90 % interval about -0.1 to -3.4 %: suggestive, not
  shown.** The emulator's own JIT dilutes an instruction-count change; the console decides.
- **Staged as gameplay 8c** (optional, after 8 and 8b): `switch/lotr-sf/lotr-sf.nro`, NACP `0.0.1-s194`
  (`keep/lotr-build194-s194.elf`, identical to `keep/lotr-build194.elf`), NRO `3db116c9`; compared with 8b (build 193 without
  PGO) by ns per guest call. `env.txt` restaged (`0c418f9c`): only its header comment changed (build 191 -> 193). If 8c is
  faster, stack-fast becomes the PGO base and PGO is trained again on it.
- Runs archived under `private/runs/run258-build194sf2`, `run259-build193`, `run260-build194` (LZX, ELF hardlinks).

## Guest-code speed 2: field accesses fold the pointer once (1 December 2026, build 195)

- **Next: continue.** Where the guest code's time is on the console (gameplay 6's hwprof sample PCs on build 180's ELF,
  scheds 0, 7 and 10 holding the turn, 194,989 samples, a scratchpad script): 34 % runtime, 66 % guest code; of the guest code's
  samples, 26 % on loads from guest memory (`[base, w, uxtw]`), 19 % in a function's first 20 or last 12 instructions (entry and
  exit), 4.2 % on the fold's `and` plus its `cmp`/`csel`. Guest memory latency is the largest item, and the fold sits on every
  address before its load. (`ctx` is already `__restrict`, so guest stores do not force ctx reloads.)
- Build 194's guest code by mnemonic (static): 10.2 M instructions, `mov` 1.29 M, `str` 1.22 M, `ldr` 1.05 M, `add` 0.83 M,
  `rev` 0.58 M, `and` 0.55 M, `csel` 0.42 M, `bl` 0.28 M, `msr fpcr` 53 k.
- **`tools/passes/base_fold.py` (step 12 on nv):** `PPC_LOAD_Un(R + N)` / `PPC_STORE_Un(R + N, ` (R = `ctx.rK.u32` or a register
  local, N a constant) -> `PPC_LOAD_RN_Un(R, N)` / `PPC_STORE_RN_Un(R, N, `: 382,137 loads and 185,423 stores. The address is
  base + fold(R) + N in 64-bit arithmetic, the fold written without a branch (`lsw_fold_bl`: asr, and, bic), so GCC computes
  base + fold(R) once per pointer value. Stores mark their page as before. fold(R) + N differs from fold(R + N) only when R and
  R + N lie on two sides of 0xA0000000 or 0xC0000000 (crossing 0x80000000 is harmless: the fold is the identity on both
  sides). `LSW_BASE_FOLD` (CMake cache): 1 default; 0 the fold of the sum (the old CFG; on one TU the same instruction count);
  2 checked (`[FOLDBAD]` from `lsw_fold_bad`, then the exact address). `run_passes.py --check`: byte-exact (steps 1-12).
- **Runtime:** `g_phys_alloc` keeps blocks out of 0x9FFF0000-0xA0010000 (it only skipped blocks straddling 0xA0000000), so a
  pointer into a block and a field offset under 32 KB cannot straddle that boundary; physical blocks end below 0xA8000000.
- **Static:** one TU 36,101 -> 34,960 instructions (-3.2 %); whole guest code 10.22 -> 9.83 M (-3.8 %; -10.9 % against build
  193), `csel` 420 k -> 45 k, fold `and` 415 k -> 30 k (190 k folds without a branch instead); NRO 55.19 MB.
- **PGO:** `build/switch-pgo` is configured with `LSW_BASE_FOLD=0` and `LSW_STACK_FAST=0` (the p2 profile's CFG).
- **Run 261 (build 195 checked, `LSW_BASE_FOLD=2`, `play --secs 60`):** level at 301 s, no crash, **0 `[FOLDBAD]`, 0
  `[STACKBAD]`**; sound to the end (39,383 buffers, 60 blocks turned down; the checked build is slower).
- **Runs 262-263 (`perf`, default state, 120 s, back to back):** build 195 400.5 ns per guest call (sd 11.3, 11 windows), build
  194 408.9 (sd 7.9, 11 windows; run 260: 405.7): **-2.1 %, suggestive**; against build 193 (run 259, 413.1): -3.0 %.
- **Gameplay 8c restaged with build 195** (`switch/lotr-sf/lotr-sf.nro`, NACP `0.0.1-r195`, `keep/lotr-build195-r195.elf` =
  `keep/lotr-build195.elf`, NRO `6994192f`, 55,187,653 bytes); `LEIA-ME.md` updated. Compared with 8b by ns per guest call.
- Runs archived under `private/runs/run261-build195bf2`, `run262-build195`, `run263-build194` (LZX, ELF hardlinks).

## Guest-code speed 3: leaf functions without a frame record (1 December 2026, build 196)

- **Next: function entry and exit, 19 % of the guest code's console samples).** In build 195 even a function that
  calls nothing saves x29/x30 and sets x29 (`stp x29, x30, [sp, #-N]!; mov x29, sp`), only because the prologue's quantum check
  may call `lswtcs_gil_quantum` (once in 1024 entries).
- **`tools/passes/quantum_tramp.py` (step 13, ppc_context.h only):** the call becomes `LSW_QUANTUM_CALL()`, an asm statement
  `adrp/add x17 = lsw_quantum_tramp; adr x16, 1f; br x17; 1:` (no linker veneer, which could use x16/x17) clobbering x16, x17,
  the flags and memory. `lsw_quantum_tramp` (kernel_stubs.cpp, its own section) saves x0-x18, x29, x30 and q0-q31 (the caller may
  keep 128-bit values in v8-v15), leaves a frame record, calls `lswtcs_gil_quantum`, restores them and returns by `br x16`.
  `LSW_QUANTUM_TRAMP` (CMake cache, GameCode): 1 default, 0 the plain call. `parallel_guest.py --check` accepts the new
  prologue. `run_passes.py --check`: byte-exact (steps 1-13).
- First build failed: `stp` of X registers takes offsets up to 504 (the X registers were placed above the 512 bytes of Q
  registers); the layout now puts X registers at 0-175, Q at 176-687. The emulator run started by the same command used the
  old build 195 NRO (kept as run 264, a valid 195 play run).
- **CFG:** on ppc_recomp.30 the 256 functions keep their cfg_checksum (only lineno_checksum changes): PGO-compatible. A probe
  compiling one PGO unit (game_5, 1,280 functions, nv with `LSW_STACK_FAST=0 LSW_BASE_FOLD=0`) against p2 with warnings on:
  0 "control flow ... does not match", 0 missing profiles, 1,280 "source locations ... have changed" (GCC keeps the counts
  then). The build's own object was restored afterwards.
- **Static:** one TU: 83 of 256 functions lose the frame record, -1.2 % instructions. Whole guest code: frame records 61,159 ->
  50,300 functions; total 9.83 -> 9.91 M (+0.8 %: the cold path is 4 instructions instead of a `bl`, the hot path shorter).
- **Run 265 (build 196, `play --secs 60`):** level at 162 s, no crash; sound to the end (39,385 buffers, 84 blocks turned
  down). **Runs 266-267 (`perf`, back to back):** build 196 407.6 ns per guest call (sd 11.2), build 195 410.8 (sd 10.0; run 262:
  400.5): -0.8 %, inside the emulator's noise (the same build moves ~2.5 % between sessions).
- **Sound check (run 268, build 193 without PGO, `play --secs 60`):** XAudio callback waits over 16 ms 64-127 (longest 321 ms),
  77 blocks turned down, 30,009 buffers played. Builds 194-196 with the same 60 s: 128+ waits (longest 94-161 ms), 60-84 blocks
  turned down, ~39,400 buffers. The limiter works the same; builds 191-192 also had ~100 blocks (run 256's 0 was the exception).
  No sound regression; 196 played more buffers in the same route (suggestive of a faster emulator run).
- **Gameplay 8c restaged with build 196** (NACP `0.0.1-r196`, `keep/lotr-build196-r196.elf` = `keep/lotr-build196.elf`, NRO
  `50311b0f`, 55,294,149 bytes); `LEIA-ME.md` updated.
- Runs archived under `private/runs/run264-build195`, `run265-build196`, `run266-build196`, `run267-build195`,
  `run268-build193` (LZX, ELF hardlinks).

## Gameplay 9 staged: the new code, PGO's share, and stutter logs (1 December 2026, build 197)

- **Next: test on the console now, with the logs needed, including logs to find where the stutters come from.**
- **Stutter logs (build 197, runtime only; the game code is build 196's):**
  - `[HITCH]` (gl_backend.cpp `hitch_note`, `LSWTCS_HITCHMS`): for a replay 100 ms and 1.8x the running normal interval or more
    after the previous one: game frame and swap interval, replay time and its top `g_rp` parts ([GLPROF] names), GPU wait,
    program hold, draws, file bytes read (`g_file_bytes_read`), and per-thread CPU over the interval
    (`lsw_thread_cpu_interval`, hw_profiler.cpp: `svcGetInfo` thread ticks of every registered thread at each replay). 600
    lines at most; `[HITCHSUM]` every 60 s (hitches by size, time beyond the normal frame, A/B state).
  - hwprof band 3 threshold settable (`LSWTCS_HWPROF_STALLMS`; default 1 s as before): at 200 ms, band 3 holds the samples of
    frames late by 200 ms or more (`hwprof_report.py`'s band label updated).
  - `tools/hitch_report.py`: hitches grouped by likely cause.
- **Run 269 (build 197, `play`, HITCHMS=100, HWPROF=2, STALLMS=200, emulator):** stopped drawing at replay 525 (menu, 15 s),
  timeout at 660 s, no crash. hwprof had never run in the emulator (the quick profile has it off). **Run 270 (the same without
  HWPROF):** level at 162 s, no crash, 202 hitches; by cause: file load 74 (19.0 s beyond the normal frame, the loads),
  waiting 66 (5.3 s), compile_0 CPU 29 (3.5 s), main thread CPU 9 (3.1 s), program builds in the replay 6 (2.3 s).
- **Staged (handheld, `LEIA-ME.md` rewritten for gameplay 9; gameplay 8's kept as `keep/LEIA-ME-gameplay8.md`):**
  - 9 = `switch/lotr/lotr.nro`, build 197 (NACP `0.0.1-r197`, `keep/lotr-build197-r197.elf`, NRO `60032f7f`, 55,298,245 bytes):
    stack_fast + base_fold + quantum_tramp, no PGO, stutter logs;
  - 9c = `switch/lotr-ref/lotr-ref.nro`, build 193 without PGO (unchanged, `fc7cc485`): the reference;
  - 9b = `switch/lotr-pgo/lotr-pgo.nro`, build 193 PGO p2 (moved from `switch/lotr/`, `d75bfa6a`): PGO's share against 9c.
  - `env.txt` (`7fbae868`, 5,498 bytes): `LSWTCS_HITCHMS=100`, `LSWTCS_HWPROF_STALLMS=200`, the same A/B (default, b, bm, bmy,
    15 s each). The 193 builds ignore the new settings.
- Runs archived under `private/runs/run269-build197hw`, `run270-build197` (LZX, ELF hardlinks).
- **One session, not three builds.** Restaged as gameplay 9 = build 197 alone (`switch/lotr/lotr.nro`, `60032f7f`);
  `env.txt` restaged (`01eca01e`, 5,472 bytes; only the header comment changed). The A/B of b/m/y stays in-session; the code
  changes (compile-time, no runtime switch) are compared with earlier console sessions by ns per guest call (indicative only).
  PGO's share is left for later: the p2 profile was trained on the old code, so the new code needs a training session first.
  The `lotr-ref` and `lotr-pgo` NROs stay staged under `sd/switch/` but are not part of this session.

## Console gameplay 9 (build 197, handheld, 1 December 2026): m +72 %, b +14.5 %, y -10 % against bm; stutters by cause

- **Session:** 717 s, level at 185 s, script done at 331 s, ~6.5 min of free play; 48 A/B windows of 15 s (default, b, bm, bmy).
  No crash, 0 `[DIRTYMISS]`, no `[SCHEDWATCH]`. Archived as `private/runs/console-gameplay9-build197` (ELF hardlink
  `lotr-build197-r197.elf`).
- **A/B (`tools/ab_windows.py`, new: per-window frames/s of the frames with 1900+ draws from t 240 s, Welch 90 % interval):**
  default 6.70 frames/s (8 windows, dt p50 147 ms); **b 7.67, +14.5 % (+1.0 to +27.9 %)**; **bm 11.54, +72.1 % (+66.7 to
  +77.5 %)**; bmy 10.34, +54.2 % (+47.8 to +60.7 %); **bmy against bm -10.4 % (-14.0 to -6.7 %)**. All shown.
- **Why y loses (`[THREADCPU]`, ms per replay, bm):** turn on core 0: main 43 + render worker (sched 7) 28 + walk thread (sched 1)
  12 = ~83, the frame ~86 ms (bound by the turn). Free XAudio 29 on core 2 with Mesa 16 and the audio output. y moves the main
  thread (43) to core 2 at 0x3B, below XAudio (0x2B) and Mesa (0x2C): core 2 then carries ~88 ms a replay. m also cut the host
  `xma` thread from ~25 to ~3 ms a replay (b: 24.7, bm: 3.0).
- **The code changes (stack_fast, base_fold, quantum_tramp) against earlier sessions:** `tools/ns_per_call.py` (new) gives
  486 ns per guest call in the default state (sd 141, 9 windows) against gameplay 6's 549 (sd 256, 72 windows); the per-window
  spread (the walk's CPU sits in guest threads) is far larger than the change. **Not decided by this session.**
- **Stutters (`[HITCH]`, `tools/hitch_report.py`):** 459 hitches; the longest (resolve 3.6-8.7 s, file load ~10 s) sit on the
  capture replays (800, 1300, 3795, 3857, 3905, 4340, 4405: test-made). `--skip-captures --from 185` (new options): 259 hitches,
  27.3 s beyond the normal frame: waiting 122 (10.7 s; 102 of them in the default state), file load 23 (3.5 s), `bg_files` CPU 17,
  render fence/upload/plan/units/decode/program ~80 more, nearly all at level entry (replays 3799-4025, t 240-330 s).
  **Free play (t > 331 s), by state:** default 24 hitches (2.3 s beyond the frame), b 2, **bm 1**, bmy 2. With bm the free play
  has almost no stutters; what is left is level entry and streaming.
- **hwprof band 3 (samples while a frame is 200+ ms late, `LSWTCS_HWPROF_STALLMS=200`):** render thread in capture work
  (`_mesa_unpack_rgba_row` 44 %, `maybe_resdump` 12 %); the job worker sched 5 held the turn 2,323 samples, 94 % in
  `sub_8244AAE0` (a bit-stream decoder: the streaming decompression), sched 8 5,729 samples in `sub_8245D688` and critical
  sections. The loaders decompress level data on the turn, and every other guest thread waits.
- **Decisions:** b and m in the default state from build 198 (`MPSHBIkwregdqnbm`; `LSWTCS_ABSTATES=MPSHBIkwregdqn` turns them
  off); y stays off. New A/B states (build 198): **j** = the job workers (entry 8244C688, sched 3-9 and 13-17) beside the turn on
  core 1 at 0x3B (`LSWTCS_FREEJOBENTRY`, `LSWTCS_FREEJOB_MASK`, `LSWTCS_FREEJOB_PRIO`); **z** = with y, the main thread on core 1
  instead of core 2 (re-placed if z changes while it is free). Estimate from the ms above: bmj turn = main 43 + walk 12, core 1 =
  render 24 + workers ~33: ~57 ms against bm's ~83 (+45 % at most); bmyz: core 1 = 24 + 43 = 67 (+24 % at most).
- **Build 198 (runtime only):** default state `MPSHBIkwregdqnbm` (`quick_test.py` DEFAULT_STATE too); states j and z.
- **Run 271 (198, `perf`, states bm, bmj, bmyz, bmjyz):** level only at 537 s (normally ~200 s), timeout. **Run 272 (198, `play`,
  the same four states every 10 s):** never left the menu in 611 s, no crash. `[FREETHREAD]`: 714,557 turn borrows, 304,979 for
  `pm4_walk_site` and 282,624 for `NtWaitForSingleObjectEx` (the job pump polls with a zero timeout); each borrow waits for the
  turn. **Run 273 (198, `play`, bm and bmyz only):** level at 233 s, no crash: z itself works.
- **Build 199:** `NtWaitForSingleObjectEx` FREE (the host wait locks itself; GilYield and aw_isr_service do nothing off the
  turn); a j worker that borrows the turn for `pm4_walk_site` goes back to the turn for good (sched 7 and 8 did). **Run 274
  (199, `play`, bm and bmj):** borrows down to 9,066, but frames stopped at t 190 s: `[SCHEDWATCH]` no turn change for 2 s,
  repeatedly, turn held by sched 11 (entry 0, runnable, not waiting) with 5-9 threads ready; audio starved (35,390 idle waits).
  A guest thread spins on the turn for something a free worker should do, or the reverse; not located. **j is left out of the
  console tests until that is understood** (the code stays; nothing turns it on).
- Runs archived under `private/runs/run271-build198` ... `run274-build199` (LZX, ELF hardlinks).
- **Run 275 (training build pgo3 = build 199's code instrumented, `build/switch-pgo3`, `LSW_PGO_DIR=private/pq`, `quick_test
  level`):** level at 199 s, no crash, `[PGO]` snapshot written (68 objects, 4.1 MB). **Run 276 (build 199, `play`, bm and bmyz
  every 10 s):** level at 290 s, no crash, no `[SCHEDWATCH]`: the stall of run 274 came with j, not with the FREE
  `NtWaitForSingleObjectEx`.
- **Gameplay 10 staged (one session, handheld): PGO training of the new code** (`switch/lotr/lotr.nro` = pgo3, NACP `0.0.1-pgo3`,
  `keep/lotr-build199-pgo3.elf`, NRO `a85bf0f4`, 75,139,269 bytes), `profiles/lotr-console-pgo.env` (`env.txt` `33ee8359`):
  gameplay 9's route (lotr_gameplay2.txt), A/B bm against bmyz every 15 s (indicative: instrumented), `[HITCH]` on, hwprof off.
  Then: `tools/pgo_merge.py <streams> --profile-dir private/pq` and a use build of the new code. `LEIA-ME.md` rewritten
  (gameplay 9's kept as `keep/LEIA-ME-gameplay9.md`).

## Toward the frame rate: where the turn goes in bm, and the PM4 walk off the turn (1 December 2026, build 199)

- **Goal: close to 60 frames/s; fix the stutters and the performance.** Today 11.5 frames/s in the level (bm,
  handheld). Honest distance: the turn on core 0 carries ~83 ms a replay (main 43, render worker 28, walk thread 12).
- **Gameplay 9's hwprof in bm (heavy band, turn-holding samples):** main 53 %, render worker (sched 7) 33 %, sched 1 14 %. The
  main thread is flat guest code (top function 3.1 %; runtime pieces: sched_next_locked 0.7 %, cs_get 0.7 %,
  steady_clock::now 0.6 %). **sched 7 and sched 1 spend their turn mostly in the PM4 walk** (pm4_extract_ib, gpu_record_draw_impl,
  pm4_regs_copy, pack_floats, memset/memmove/memcmp, gpu_shm_track, prepare_full, get_shader). `[WALKWHY]` in bm: walks at
  ring-space waits 20,601 per 15 s window, **3.88 s of the 15 s**; fence/phase/swap walks empty; kicks 0 (LOTR's D3D does not go
  through the kick hook), so state I's walker never gets work ("handed to the walker 0").
- sched 8's hot `sub_8245D688` (gameplay 9 band 3) is a lock-owner check (`*r3 == current thread`), called at many sites of
  `sub_827830E8`/`sub_82784918`: frequent, not a spin.
- **State W (existing: ring-level IBs walked off the turn) with `LSWTCS_WALKOFF_MIN=256` (default 4096) and
  `LSWTCS_WALKOFF_CORE=1`:** run 277 (`perf`, bm vs bmW): swap p50 43.0 -> 37.5 ms (-12.7 %); `[WALKOFF]` 5,300 IBs off the turn
  per 5 s, 3.0 s of 5 s off, rejoin 0.01 ms average, guest code inside (ISRs and WAIT_REG_MEM, WalkNeedsTurn) ~1,080 a second,
  half-walk claims 8-13 per 5 s. Run 278 (bm, bmW, bmWK): bmW -11.4 %, bmWK (core 2) -4.1 %; 1900+ draws: 24.1 -> 26.5
  frames/s with W. Run 279 (`play`, bm, bmW, bmyz, bmWyz every 10 s): level at 191 s, no crash, no `[SCHEDWATCH]`, 10 hitches
  after the level.
- **Gameplay 10 staged instead of the training (the training later):** build 199 (`switch/lotr/lotr.nro`, NACP
  `0.0.1-r199`, NRO `53a99559`), `env.txt` `84f304b8` (6,063 bytes): A/B bm, bmW, bmyz, bmWyz (15 s each), WALKOFF_MIN 256 and
  WALKOFF_CORE 1, `[HITCH]` and hwprof band 3 at 200 ms. The training package stays in `stage-train.json`.
- Runs archived under `private/runs/run277-build199` ... `run279-build199` (LZX, ELF hardlinks).

## State j again: build 200's holder chain, and three different failures (1 December 2026, builds 199-200)

- **Run 280 (build 199, `play`, `LSWTCS_GPUPROFLOG=1 LSWTCS_PREPPROF=1`):** done in 241 s; the walk's own pieces (memset of the
  1,784-byte draw record, put_block's memcmp/memmove) are each 5 % or less of the walk: not worth a change before W is measured.
- **Run 281 (build 199, `--gdb-at`):** the Ryubing gdb stub crashed the emulator (exit 3221225477). gdb is unusable here.
- **Build 200 (diagnostic only):** on a `[SCHEDWATCH]` stall the watchdog prints the turn holder's guest `lr r1 r3 r4` and the
  back chain from r1 (`[SCHEDWATCH] holder N: ... | chain ...`); the XAudio client thread (sched 11 in run 274) now registers its
  context while its guest callback runs. Nothing else changes.
- **Run 282 (build 200, `play`, bm and bmj every 10 s):** crash at 129 s in the render thread, before the level:
  `__wrap_nouveau_bo_ref` (`bo_check.cpp:488`) <- `pushbuf_flush` <- `nouveau_pushbuf_kick` <- `nvc0_flush` <- `fence_sync` <-
  `arena_fence` (`gl_backend.cpp:3172`) <- `render_thread_main`. Same signature as console 7 (build 115, texture storage pool
  last-reference path suspected, `LSWTCS_BOPOOL=0` turns it off; never resolved). Whether j makes it likelier is not shown.
- **Run 283 (build 200, same):** timeout at 600 s **at the title menu**: the game drew the menu the whole time (30,000 replays,
  `[MENUPROBE] menu 1`), loads stayed at 1, the script's Start/A/Y never got past it, no `[SCHEDWATCH]` (the turn kept moving).
  Runs 276 and 279 (same script, no j) reached the level at 191-290 s. Most likely a lost wake-up in the game's loading
  path with the job workers off the turn; an input miss is not excluded (no j-free control run of build 200).
- **Reading (hypothesis, not shown):** run 274 (turn held by sched 11 for seconds), run 282 (render crash) and run 283 (loads
  never finish) are three failures with j and none without it. The job workers' kernel objects (events, critical sections,
  semaphores) are handled by the runtime as if the turn serialised them; with the workers off the turn, a set/wait pair can
  race. **j stays out of every test**; fixing the level-entry stutters this way needs the runtime's wait objects audited for
  free threads first (a larger job). The decompression itself (`sub_8244AAE0`, sched 5) is the other route: run it off the turn
  as one native call with no kernel calls inside.
- Runs archived under `private/runs/run280-build199` ... `run283-build200` (LZX, ELF hardlinks).

## The loaders' decoder off the turn (state x), and the texture storage pool off by default (1 December 2026, builds 201-202)

- **No console for now: further improvements.**
- **Build 201:** `inflate_offturn.cpp` (new, modelled on `audio_offturn.cpp`): a strong `sub_8244AAE0` (the loaders' bit-stream
  decoder: a leaf in the recompiled code, no guest or kernel calls, no quantum checks) that logs `[INFLATE]` (calls, ms per call
  on the turn, 1/5/20 ms+ counts) and, with **A/B state x**, runs each call through `lswtcs_gil_offturn` (off the turn, core 2,
  urgent rejoin). Default off.
- **What the decoder costs (emulator, runs 284-289):** ~10,600 calls a session, **0.58-0.66 ms per call on the turn**, max 6-18 ms,
  ~200 calls a second at the level load (~12 % of the turn while loading); off the turn 0.65-0.72 ms of work, **1.9-3.5 ms with
  the handoffs**. So the level-entry stutter is the loaders' many short holds adding up, not one long call; x frees ~12 % of the
  turn during a load and makes the loader's decode ~3 times slower. Whether that is a net gain needs the console (one load per
  session: A/B windows do not fit it). Not in the console tests yet.
- **Render-thread crash (the console 7 signature):** run 284 (x) crashed at 135 s, like run 282 (j):
  `_rpmalloc_deallocate` <- `nouveau_bo_del` (`free(map_addr)`) <- `nouveau_bo_ref` <- `pushbuf_flush` <- `nvc0_flush` <-
  `fence_sync` <- `arena_fence` <- `render_thread_main`; the fault is `span->heap` NULL: the storage is a big block whose
  `LSWBIGAL` header was already cleared, i.e. **freed twice**. Each crash came soon after the pool's first kept buffer.
  - Run 285 (`bocheck_once`: the BO ledger, which turns the pool off): level at 169 s, done, no violation.
  - Runs 286-287 (`LSWTCS_BOPOOL=0`): level at 158 and 159 s, done.
  - Runs 288-289 (pool on, control): 288 done (level 175 s); **289 crashed at 92 s, same stack**.
  - With guest threads off the turn during a load: **3 crashes in 4 runs with the pool, 0 in 3 without**. Without j/x the pool
    ran clean in runs 276-280 (in a level it reused ~30 % of texture storage: 270-388 of 1,048-1,196 new).
- **Build 202: the texture storage pool is off by default** (`LSWTCS_BOPOOL=1` turns it on): a crash outweighs the render
  thread's ~0.6 s a session TCS measured for it. The race itself (which second owner frees the storage) is not located.
- Runs archived under `private/runs/run284-build201` ... `run289-build201` (LZX, ELF hardlinks).
- **Run 290 (build 202, `play`, gameplay 10's states bm, bmW, bmyz, bmWyz every 10 s, WALKOFF_MIN 256 on core 1):** level at
  166 s, done, pool unused. One `[SCHEDWATCH]` (2 s, turn 0 = main, 1 ready, nobody waiting) with the new holder line:
  `lr 82406680 | chain 82B5162C 8277A644 82CFC1F0`. Archived as `private/runs/run290-build202`.
- **Gameplay 10 restaged with build 202** (`switch/lotr/lotr.nro`, NACP `0.0.1-r202`, NRO `cfa7ed51`, 55,302,341 bytes; `env.txt`
  unchanged `84f304b8`; `keep/lotr-build202-r202.elf`): the same A/B, with the pool off, so the session does not meet that crash.

## State x: the cost of a handoff, and where the loader goes back to the turn (1 December 2026, builds 203-205)

- **Next: whatever does not need a console session.**
- **Build 203:** `lswtcs_gil_offturn_timed` (kernel_stubs.cpp): the handoff timed in two parts, the core move optional
  (`LSWTCS_INFLATEMOVE`, default 0 = the thread keeps its mask, cores 0-2). Runs 291 (move 0) and 292 (move 1), x on all the
  time: leaving 0.010 against 0.401 ms (the svc calls), back 0.541 against 0.632 ms (the urgent rejoin's wait), work 0.857
  against 0.690 ms; with the handoffs 1.41 against 1.72 ms a call. **Default: no core move.**
- **Build 204:** x frees `sub_8244B640` (the inflate call: its subtree sub_8244A818, sub_8244AF38, sub_8244AAE0, sub_8244B4A0,
  sub_82C865A0, sub_82C858A0 has no indirect and no kernel calls) instead of each decoder call. Run 293: 10,557 inflate calls
  for 10,596 decoder calls: **one decode per inflate call**, so the larger unit saves no handoffs (0.69 ms a call on the turn,
  max 30 ms; off the turn 0.99 ms of work, back 0.66 ms).
- **Build 205:** `lswtcs_gil_offturn_lazy` and `LSWTCS_INFLATELAZY=1` (default within x): leave the turn before the inflate call
  and do not come back after it; the next kernel stub takes the turn back (`offturn_rejoin`, every stub). Run 294 (bm/bmx):
  level at 160 s, done, no crash, no `[SCHEDWATCH]`; 5,892 calls left the turn, 5,891 returns, **all at
  `RtlEnterCriticalSection`**: the loader takes a critical section right after each inflate call, so it is back on the turn
  almost at once. One handoff per inflate call is the floor here.
- **Reading:** x frees ~0.7 ms of turn per inflate call (~12 % of the turn during the level load) and costs the loader ~0.6 ms
  more per call in the emulator. The level load is one event per session, which the 15 s A/B windows do not measure; no
  in-level streaming was seen on the test route (0 calls a second after the load). **x stays off by default**, kept for a
  session that measures the level entry itself.
- Runs archived under `private/runs/run291-build203` ... `run294-build205` (LZX, ELF hardlinks).

## PGO trained in the emulator: build 206p (1 December 2026)

- **Training (run 295):** the instrumented pgo3 build (build 199's code: the game code is unchanged since, the runtime changed in
  `kernel_stubs.cpp`, `bo_check.cpp`, `gl_backend.cpp` and the new `inflate_offturn.cpp`) in the emulator with
  `tests/scripts/lotr_train_emu.txt` (new: lotr_gameplay2.txt's route without captures or A/B toggles, then 4 rounds of walking
  in four directions, camera, jumps, attacks, walking while attacking, then 130 s idle for a periodic snapshot; A/B bm and bmW
  every 15 s, WALKOFF_MIN 256 on core 1). 526 s, 4 snapshots, the last after the moves (5.1 MB, 68 objects). The script lacked
  `done` (fixed afterwards), so the run reads "failed" at its end; nothing else went wrong. The old level-only stream of run 275
  is kept in `private/pgo-emu/old`.
- **Profile:** `tools/pgo_merge.py private/pgo-emu/t1 --profile-dir private/pq`: 68 `.gcda`, summaries set.
- **Build 206p:** `build/switch-pgo3` reconfigured `LSW_PGO=use`, NACP `0.0.1-r206p`: build 205's code with the profile (70
  objects compiled with `-fprofile-use`; ELF 253 MB against 245 MB). The instrumented NRO is kept as
  `keep/lotr-build199-pgo3.nro`; `build/switch-pgo3` must be reconfigured `LSW_PGO=generate` to make it again.
- **Emulator, same still view (`perf`, default state):** run 296 (205) swap p50 52.8 ms, main 22.2 ms a replay, 270.9 ns per
  guest call; run 297 (206p) 52.8 ms, 21.9 ms, 268.1 ns (-1 %). The emulator retranslates the ARM code, so PGO's gains (block
  layout, branch order, inlining) mostly do not survive there: **not a measurement**. TCS measured the main thread ~11 % faster on
  the console.
- **Run 298 (206p, `play`, gameplay 10's states bm, bmW, bmyz, bmWyz):** level at 158 s, done, no crash, no `[SCHEDWATCH]`.
- Runs archived under `private/runs/run295-build199pgo3` ... `run298-build206p`.
- **Gameplay 10 restaged with build 206p** (`private/console/stage-pgo206.json`, label `r206p`; `switch/lotr/lotr.nro` NRO
  `70515173`, 57,948,357 bytes; `env.txt` unchanged `84f304b8`; `keep/lotr-build206p-r206p.elf`): the same in-session A/B (bm,
  bmW, bmyz, bmWyz), now on the PGO build. PGO's own share is not separable in that session; gameplay 9 (same route, bm) is the
  rough cross-session reference.

## Builds 207-208: log drained once, state s (file reads off the turn), no zero fill under full copies (1-2 December 2026)

Without the console; emulator only ("nothing broke"). From gameplay 9's console hwprof (bm, heavy band).
- **Log drain (build 207, `win32_switch.cpp`):** after the test script ended, every log line was drained to the SD card on the
  pad-polling guest thread, holding the turn (seen on main in gameplay 9's samples). Now one `lsw_log_async_drain()` when the
  script finishes, then the async writer as before. No switch (a test-script path only).
- **State s (build 207, `kernel_stubs.cpp`, A/B letter `s`, default off):** the read-ahead refills (seek + card read, 64 KB) run
  off the turn through `gil_release_run`, as load mode o does, in every load and in play. gameplay 9 had the loaders holding the
  turn in fsFileRead <- NtReadFile for ~3.5 % of the turn's samples. TCS turned mode o off after a crash it suspected came from a
  file closed during a read, so `FileRAH::busy` counts reads in progress and NtClose waits (off the turn, `g_rah_cv`) until 0.
  Opens and attribute queries stay on the turn. `[READSOFF]` reports refills off the turn and closes that waited.
  - Run 299 (207, s on the whole time, `play`): level at 166 s, done, no crash; 4,032 refills off the turn, **0 closes waited**.
  - Run 300 (208, `play`, A/B bm/bms every 10 s): level at 163 s, done, no crash, no `[SCHEDWATCH]`; s on in its windows (172 to
    918 refills counted), 0 closes waited.
  - Reading: s works in the emulator; its gain (loaders not blocking the other guest threads during card reads) is a console
    question. **s stays off by default** until a console session measures it (a load-heavy stretch: the level entry).
- **No zero fill under full copies (build 208, `kernel_stubs.cpp`):** `alloc_uninit` instead of `alloc` for the four arena blocks
  that are written in full right after (fan index buffer, plain index copy, auto-indexed fan, the `put` copy). gameplay 9 had
  memset at ~7 % of sched 1's walk. No switch: the bytes are overwritten whole either way.
  - Run 301 (208, `perf`, default state): swap p50 52.1 ms, 65.4 ms guest a replay, 265.6 ns per guest call, against run 296
    (205, same build kind) 52.8 ms and 270.9 ns (-2 %). Emulator: **not a measurement**.
- Runs archived under `private/runs/run299-build207` ... `run301-build208` (LZX, ELF hardlinks; `keep/lotr-build208.elf`).
- The staged gameplay 10 is unchanged (206p): 207-208 are not on the SD card. They need a PGO rebuild (`build/switch-pgo3`, use)
  before a console session, or a new training if the walk's profile moved.

## Gameplay 10 restaged with build 208p, state s added (2 December 2026)

- **Build 208p:** `build/switch-pgo3` (`LSW_PGO=use`, the run 295 profile in `private/pq`), NACP `0.0.1-r208p`: build 208's code
  with the emulator profile. No coverage-mismatch warnings. ELF `keep/lotr-build208p-r208p.elf`.
- **Run 302 (208p, `play` 75 s, A/B bm, bmW, bmyz, bmWyz, bms every 10 s, WALKOFF_MIN 256 on core 1):** level at 165 s, done, no
  crash. One `[SCHEDWATCH]` during the level load (`[LOADEP]` #23, swaps 5222-5250, 35 MB in 6.1 s), state bm (s off): the turn
  stayed 2 s with guest thread 1, entry `sub_82D1CB50` (the D3D per-CPU work-queue thread), lr `82D0E418`; the game went on and
  the run finished. Runs 291-301 had none; run 290 (build 202) had one with another holder. Not located; the console session
  logs `[SCHEDWATCH]` too.
- **Staged** (`private/console/stage-pgo208.json`, label `r208p`): `switch/lotr/lotr.nro` 208p, SHA-256 `1b813590...`,
  57,960,645 bytes; `lotr/env.txt` `081f1250...`, 6,467 bytes (`profiles/lotr-console-gameplay.env`: the fifth state bms);
  `lotr_gameplay2.txt` unchanged. Handheld. LEIA-ME updated. Manifest `keep/sdcard-manifest-r208p.json`.
- Run archived under `private/runs/run302-build208p`.

## Console gameplay 10 (build 208p, handheld, 2 December 2026): the main thread stayed on core 1 after z; the level's A/B is not usable; two visual leads

- **Session:** 466 s, level at ~160 s (replay ~3700), script done at 293 s; 31 A/B windows of 15 s (a, bm, bmW, bmyz, bmWyz,
  bms); 14 captures (2 SHOTAT, 5 by the script, 7 manual). No crash, 0 `[DIRTYMISS]`, one `[SCHEDWATCH]` (replay 4391,
  state bm: sched 0 held the turn 2 s at lr 824491C8; the game went on). Archived as
  `private/runs/console-gameplay10-build208p` (session folder, `glprogs2`, ELF hardlink `lotr-build208p-r208p.elf`, LZX).
  The `pgo` streams brought back are build 187's two training streams, already archived (same MD5).
- **The main thread stayed on core 1 after z** (`[THREADS]`: each thread's placement at the end of each 60 s hwprof window).
  Before the level (replay 3101, bms): `guest_00000000:c0/m7/p3b`. During bmWyz (3662): `c1/m2/p3b`, as z places it. In every
  later bm window (3881, 4373, 4922, 5182): still `c1/m2/p2b`, core 1 only, beside the render thread; a job worker also shows
  `p2b` at 4922 and 5182. In gameplay 9 (y alone, on core 2) the main thread was back on `c0/m7` after each bmy window.
  `[FREETHREAD]` says y and z were switched off each time (switches on 14, off 12, the rest being XAudio under m).
- **Likely cause (code reading, not proven at run time):** `lsw_offcore_begin_mask` (platform_switch.cpp) saves one placement
  per thread. With bmWyz, the free main thread borrows the turn for a stub that walks the ring; W moves the walk off the turn
  (`walk_off_enter`: `lsw_offcore_begin_on(1, 0x3D)`), which overwrites the saved placement with z's. The walk's
  `lsw_offcore_end` then restores z's placement and clears the slot, so y/z's own `lsw_offcore_end` restores nothing. lz2k's
  move (state X) is off in this profile. `p2b` may be priority inheritance (the 0x2B audio thread waiting on a lock the thread
  holds); not checked.
- **What it cost the render thread** (`[GLPROF]`, level intervals of 60 replays away from captures): bm/bms replay 67-76 ms,
  `other` 21-25 ms; bmWyz 48-52 ms (`other` 2.4-4.2); bmyz 71-79 ms (`other` 3.5-3.6). Gameplay 9's level: bm 40.4 ms
  (`other` 1.8). Before the level, `other` was ~1 ms in all states. Render hwprof samples in bm: `replay()` 13.5 %, memmove
  9.7 %, the frozen-scene detector's hash (gl_backend.cpp:4457) 7.1 % (bmW 0.5 %). In the emulator `other` stays 0.6-2.1 ms
  (runs 271-302): console-only, as a placement problem would be.
- **What it did to the main thread:** 9 of the 10 `[CSLONG]` came after replay 3662 (CS 83010AB4 taken blocking after 100,000
  yields, 1.4-11.4 s; held by sched 7 at lr 824EB12C across VdSwap). `sched_next_locked` is 7.4 % of the main thread's bm samples
  (gameplay 9: not in the top). The spin ran on core 1, beside the render thread that VdSwap waits for.
- **So this session's A/B in the level is not usable:** every window after ~replay 3700 ran with the main thread on core 1.
  Clean windows give 11.5-12.9 frames/s whatever the state (gameplay 9 bm: 11.54). ns per guest call: bm 436.5 (sd 30, n 4)
  against gameplay 9's 400.1. **PGO, W, yz and s are not decided by this session.**
- **Capture cost (test-made):** `[CAPSAVE]` wrote 182-467 MB per capture in 10-70 s on `bg_files` (core 1, priority 0x3A, above
  the render thread's 0x3B); the 5-7 frames/s windows follow captures. `hitch_report --skip-captures --from 159`: 246 hitches,
  39.1 s beyond the frame: bg_files CPU 32 (8.3 s), render plan 54 (6.5 s), file load 10 (6.3 s), fence 22, upload 24, waiting 23.
- **Visual 1, stretched triangles (shots 5097, 5171, 5296, 5346):** `[VFBOUNDS]` (one frame in 300) found 3 draws past their
  fetch size, all in frame 4050 and all VS 949E25BE2A16A598. Each has 726 indices, max index 305 + base (VGT_INDX_OFFSET) 6426,
  stride 32 bytes: it needs 215,424 bytes, but the fetch constant gives 188,496 (5,890.5 vertices) at 1EF60000. No memexport
  copy wrote it. With `LSWTCS_VFETCHCLAMP` on (TCS's Yoda fix), the 841 vertices past the end read as 0, so triangles are
  pulled to the origin, as in the shots. This VS draws with PS D61A30A1 after the post chain (1280x720, depth tested), 4-9
  draws per capture, clean shots included. Open: whether our base or size is wrong, or the game reads past the size on purpose
  (upstream Xenia has no clamp).
- **Visual 2, softness (shot 5182):** Laplacian variance (ground left / player / ground right):

  | Image | Variance |
  |---|---|
  | Composite (PS 1B9B267C, draw #3149, resolved to 1256B000) | ~630 / 648 / 547 |
  | After draw #3152 (PS 5E91DF66) | ~160 / 186 / 193 |
  | Screen | same as after #3152 |

  - **The pass:** #3152 is a full-screen quad at z 0.9598 (VS c3.z), depth tested (LEQUAL) with stencil (`zctl 047047B3`). It
    looks like a depth-of-field far blur: a point-sampled centre, four bilinear taps (fetch constants f0 point, f1 linear on
    the same texture), weighted by edge luma and the centre's alpha.
  - **What goes wrong:** here it blurs the player as well.
  - **Suspects:** our depth or stencil under that quad, or the alpha weight. Not located.
- **Next (build 209):**
  - Placement:
    - nestable off-core moves (a small per-thread stack);
    - the placement guard (`LSWTCS_PLACEGUARD`) on by default, with a switch;
    - a `[PLACEMENT]` line when y or z ends and the main thread is not home.
    - The emulator can check this with hwprof's `[THREADS]` on.
  - `bg_files` below the render thread.
  - Vertex over-reads:
    - check every frame for VS 949E25BE;
    - dump the memory past the size;
    - an emulator run with `LSWTCS_VFETCHCLAMP=0`.
  - #3152:
    - read back depth and stencil under the quad at a few points;
    - a diagnostic switch that skips it;
    - a 360 reference picture of the same place.
  - Then one console session repeating gameplay 10's A/B.

## Builds 209-210: nestable off-core moves, the placement check; the far blur's depth test sees only the clear; state i (2 December 2026, runs 303-312)

- **Placement (the gameplay 10 leak), build 209:**
  - `lsw_offcore_begin_mask` / `lsw_offcore_end` (platform_switch.cpp) keep a per-thread stack of 6 saved placements instead of
    one slot. An end with nothing saved is ignored and logged (`[OFFCORE] end with nothing saved`).
  - `free_switch` (kernel_stubs.cpp, states y/z) records the thread's mask and priority when a free stretch starts and compares
    them when it ends: `[PLACEMENT] guest thread N back from its free state: ... home | NOT HOME`, plus a line if off-core
    moves are still open. Needs no hwprof, so the emulator can check it.
  - The hwprof placement guard (`LSWTCS_PLACEGUARD`) is on by default; it runs only with hwprof.
  - `bg_files` (capture and log writes) at priority 0x3C, below the render thread's 0x3B (`LSWTCS_BGFILES_PRIO`; was 0x3A).
  - Diagnostics: `[VFBOUNDS]` every frame with `LSWTCS_VFBOUNDS_EVERY=1` (with the vertices on both sides of the fetch size and
    `VGT_INDX_OFFSET`/MIN/MAX for the first 40 frames with over-reads); `LSWTCS_GLSKIPPS=hash,...` skips every draw of those
    pixel shaders.
- **Run 303 (209, `perf` with `LSWTCS_HWPROF=2`):** never left frame 0. hwprof stops the emulator (as run 269); this is why the
  `[PLACEMENT]` check exists.
- **Run 304 (209p, `perf`, A/B bmWyz/bm every 10 s, 120 s):** level at 158 s, done, no crash. `[PLACEMENT]` home 6 of 6, 0
  not home: the nested W walk no longer strands the main thread. Swap p50 bmWyz 57.7 ms, bm 52.6 ms; 240.8 against 255.3 ns
  per guest call (emulator, not a measurement).
  - Over-reads in 597 of 6000 frames. VS 39277F0A5718A2B9 (stride 10 words, MAX 16777215): the vertices past the size hold
    world positions (605,-1,-512 / 651,-15,-486 / 977,-12,-622), so the game reads past the fetch size on purpose and the
    clamp (zeros) is wrong for it. VS 949E25BE2A16A598: buffer 0C1DC000, written by memexport copy #581, needs 2x the size
    (102 against 51 vertices); past the size are zeros. Separate lead (a short memexport copy?).
- **NACP:** `tools/build_switch.sh` applies `-D` options only when a build folder is configured the first time, so the build
  of runs 304-307 still said `0.0.1-r208p` (its code is build 209's). `aarch64-none-elf-cmake -DLSW_NACP_VERSION=... .` in the
  folder changes it; build 210p was made that way.
- **The far blur (PS 5E91DF66), emulator `picture` runs** (sharpness = Laplacian variance, `tools/sharpness.py`, whole picture):

  | Run | Settings | Composite (1B9B267C) | After 5E91DF66 |
  |---|---|---|---|
  | baseline (1 December) | default | 690.6 | 25.4 |
  | 305 | `VFETCHCLAMP=0`, skip 5E91DF66 | 283.0, **noise** | same |
  | 306 | `VFETCHCLAMP=0` | 911.9 | 34.0 |
  | 307 | skip 5E91DF66 | 212.7, **noise** | same |

  - The clamp off (306) changes nothing visible in this shot and does not crash (over-reads 200 of 5303 frames).
  - Skipping the pass (305, 307) turns the composite itself into noise: the composite reads what this pass wrote in an earlier
    frame. Skipping is not a way to turn the blur off.
  - A crop near the player (306): the player, the soldiers and the ground beside them are sharp in the composite and badly
    blurred after the pass.
- **Run 308 (210, `picture`): crash at ~20 s**, before the level and before any capture: `__wrap_nouveau_bo_ref`
  (bo_check.cpp:494) <- `pushbuf_flush` <- `nouveau_pushbuf_kick` <- `nvc0_flush` <- `fence_sync` <- `arena_fence`
  (gl_backend.cpp:3174) <- `render_thread_main`, x0 = 0x58 (NULL device). The open double-free race of runs 282-289 and console 7,
  here with the texture storage pool off and the default states (no j or x). The same build ran clean in runs 309-312.
- **Build 210: depth dumps** (capture frames only): after a per-shader dump (`LSWTCS_GLDUMPPS`), the draw's depth and stencil
  (`[GLDUMPZ] draw ...`, `dumpz_r*_<draw>_<ps>.png`, depth 0...1 as grey, stencil in red); and at a depth resolve, the depth it
  copies (`[GLDUMPZ] resolve ...`, `dumpz_resolve_*.png`).
- **Run 309-310: what the far blur is tested against.** Under the quad (base 1328, pitch 1280) the depth holds two values only:
  0.99998 (the clear) on 756,332 pixels, ~0.79-0.81 on the sky band; stencil FF everywhere. No scene geometry. The pass is
  LEQUAL at z 0.9598, so it passes everywhere but the sky: the whole picture is blurred.
  - The frame (`[GLDRAWCAP]` by depth base): the G-buffer is drawn at depth base **1536** in two predicated tiles; each tile's
    depth is resolved (0x121D3000 rows 0-512, 0x12453000 the rest). Draw #1521 then writes it back as 32-bit **colour** at base
    **1328** (col=1328, zctl 0x534, PS E8F7FFCC), the depth base of everything after. On the 360 that is the depth (shared EDRAM);
    here colour and depth at one base are separate host textures (gl_rt.inc `rt_get`), so the depth at 1328 never gets it. This
    is the same mechanism as the grey band (runs 238-242, `depth_restore_maybe`, `LSWTCS_GLDEPTHRESTORE`, off by default).
  - The game's depth of field fits a normal (not reversed) depth: the combine's VS has a focus distance 22.457 (c0.z); amount =
    sat(2.4499 d - 1.4499) and CoC = 22.457 amount - 20 put the in-focus plane at d = 0.9554 (z ~22 with near ~1); the far blur's
    quad at 0.9598 (z ~25) blurs what lies beyond. The composite's alpha (0EDD5000) then makes f = sat(2 a - 1): 0.23 far, 1 near.
- **Run 311 (`LSWTCS_GLDEPTHRESTORE=1`): the emulator cannot judge this.** The restore ran every frame (4096+). But
  `dumpz_resolve` of the scene's own depth (base 1536, read with `glReadPixels`) shows the ground in repeating dark-to-light
  bands: a depth read back with mixed-up bytes, not a perspective depth. The restored depth under the blur reads 0.75, 0.671875,
  0.125, 0.4609375 (few mantissa bits). `picture` runs resolve through `glReadPixels` (`LSWTCS_GLRESOLVECPU`), so every depth
  copy in them is wrong. **Run 242's "the depth of field blurs the whole picture with the restore" came from such a run**; it
  does not show what the console would do. The composite's picture in run 311 is noise (as in 305/307).
  - The 10x5 texture 0E56F000 (run 242's lead) only feeds the combine's colour (`CCD62F8B`, register 3 xyz), not its alpha.
- **State i (build 210):** the depth restore on in that state's windows (`g_depth_restore_ab`; `LSWTCS_GLDEPTHRESTORE=1` still
  turns it on for the whole session). The console profile's toggle (hold L + R, click the left stick) now goes to
  `MPSHBIkwregdqnbmi` (it was `...a`, without b and m): one press holds it, the next goes back.
- **Run 312 (210p, `perf`, bm / bmi every 10 s, 60 s):** level at 190 s, done, no crash. Restores only in the i windows (full
  screen, and rows 0-112 after the shadow map). Swap p50 bm 43.6 ms (14 windows), bmi 44.1 ms (8): +1.3 %, inside the spread
  (emulator, not a measurement).
- **Gameplay 11 staged with build 210p:** the same five-state A/B as gameplay 10, `lotr_gameplay3.txt` (no captures in the
  script); the toggle goes to state i; a light capture also dumps the composite and the far blur with their depth
  (`LSWTCS_GLDUMPPS`). The tester captures the same view with and without i at the end of the session.

## Build 211: the emulator's depth read-back undone, the restore's second tile, the menu detector on one replay in four (2 December 2026, runs 313-318)

- **The emulator's depth read-back, exactly:** Ryubing returns `glReadPixels` of a D24S8 target as if the packed word (Z in bits
  8-31, stencil in 0-7) held Z in its low 24 bits: `GL_DEPTH_COMPONENT` gives ((Z & 0xFFFF) << 8 | S) / 0xFFFFFF and
  `GL_STENCIL_INDEX` gives Z >> 16. Checks: the clear (Z 0xFFFFFF, S 0) reads 0xFFFF00 = 0.99998, as every dump showed; run 311's
  restored 0.75 / stencil 137 puts back to 0x89BFFF = 0.538, the value the restore had copied there.
  - `read_depth_stencil` (gl_rt.inc) puts Z and S back together from both reads; used by the CPU resolves of depth
    (`LSWTCS_GLRESOLVECPU`) and both `[GLDUMPZ]` dumps. A probe at GL init was meant to detect it, but on Ryubing it read 0 / 0
    (run 313-314: "neither"), so `LSWTCS_DEPTHREADFIX=1` forces it (now in `profiles/lotr-quick.env`, emulator only). On the
    console the probe decides; nothing changes there unless it sees the same pattern.
  - With it (runs 315-318), the level's depth reads as a normal depth: 0.95-1.0 on the ground and characters, 0.998 on the far
    mountains, which fits the depth-of-field constants (focus at 0.955).
- **Runs 315-316 (`picture`, read-back fixed, restore on / off):** restore off: the far blur takes the composite's sharpness
  150 -> 39 everywhere (grid 118-200 -> 35-43). Restore on: 175 -> 145, the drop only in the top third (171 -> 96; middle 194 ->
  185, bottom 118 -> 118). A far blur that only touches the far part, as the game's constants say it should.
- **The restore's second tile (found in run 315's depth dump):** with stitching (state S) the restore draws from the stitched
  composite of 0x121D3000, which holds only the first tile (rows 0-512); the second tile's resolve (0x12453000 = the region + 512
  rows) is not stitched into it, so rows 512-720 of the restored depth stayed 0 (nothing there gets the far blur, the mist ring
  or anything else depth tested). Build 211 draws every depth resolve that starts inside the region over it at its row
  (`LSWTCS_GLRESTOREPARTS=0`: as before). Run 317 (skipping the composite's first part in the parts loop) did not work, because
  the frame's last resolve into 0x121D3000 is the full screen, so the first part's row count reads 720. Run 318: 1,187,840 px
  per restore (the full screen plus 208 rows), rows 512-720 filled.
  - In the emulator those rows hold a wrong depth (0.997, far, where the near ground should be): both depth dumps of tile 1 and
    tile 2 in one frame are identical, so the emulator's read of the render target is stale there (open problem 2). The console's
    resolves are GPU blits.
- **Still emulator-only:** the composite's output was noise in runs 313-318 (and 305, 307, 311), restore on or off, while the
  half-size copies it reads (0EA15000, 0EDD5000) and the HDR scene are right. Runs 306 and 309 gave a clean composite. Not
  understood; the emulator's picture of the level is not a reliable judge of this chain.
- **Menu detector (frozen scene) on one replay in `LSWTCS_FROZENEVERY` (default 4):** the hash of every scene draw's first
  512 bytes of vertex constants (7.1 % of the render thread's samples in gameplay 10's bm windows) runs on one replay in four and
  compares with the last replay it ran on; the run thresholds are divided by four (20 frozen replays, 10 without a scene, 3 live).
  Runs 315-318: the `[MENUPROBE]` changes come at the same replays as before (play at ~500, frozen scene at ~1580 and ~3420,
  no scene at 4548, play at 5324). `=1`: every replay, as before. Console cost not measured; it changes all A/B states alike.
- **Gameplay 11 restaged with build 211p** (same profile and script; state i now has the second tile).
- **Runs 319-320 (211p, `play` 75 s, the console's five states plus bmi):** run 319 kept the default state (`play` ignores
  `--states`; pass `LSWTCS_ABSTATES` and `LSWTCS_ABCYCLE` with `--env`), one `[SCHEDWATCH]` of 2 s at the level load as in run 302.
  Run 320 (`LSWTCS_ABSTATES` with the six states, 8 s each): every state ran 5-6 times, level at 190 s, script done, no crash,
  `[PLACEMENT]` 6 home of 6, restores in the i windows, no `[SCHEDWATCH]`, sound 48,756 buffers. The staged 211p is cleared to
  play.

## Console gameplay 11 (build 211p, handheld, 2 December 2026): yz +33 %; the far blur's depth is the clear on the console too; i not tried; the placement guard undid live moves

- **Session:** 489 s; the script stopped at 72.8 s (a capture press during it: "the player took over"), level from ~150 s to
  478 s (~5.5 min of free play); 32 A/B windows of 15 s (bm, bmW, bmyz, bmWyz, bms); 6 manual captures (replays 2207, 4548,
  4578, 4594, 4630, 5056), all "full" (ZL + ZR + right stick). No crash, 0 `[DIRTYMISS]`, no `[SCHEDWATCH]`; 7 `[CSLONG]`, all at
  the level load or at captures (CS 83010AB4, holder sched 7 across VdSwap, as gameplay 10). Archived as
  `private/runs/console-gameplay11-build211p` (session folder, `glprogs2`, ELF hardlink `lotr-build211p-r211p.elf`, LZX).
- **Placement:** `[PLACEMENT] guest thread 0 back from its free state`: 6 home of 6, 0 not home; `[THREADS]` shows no stranded
  thread; `[GLPROF] other` ~1.0 ms in every state (gameplay 10: 21-25 ms). Gameplay 10's leak is gone.
- **But the hwprof placement guard undid live moves (30 lines, then silent):** main thread at `c1/m2/p3b` in yz windows, the
  job workers (8244C688) and sched 1 (82D1CB50) at `c1/m2/p3b` in W/Wyz windows: exactly z's and W's own placements
  (`LSWTCS_WALKOFF_CORE=1`). Cause: `offcore_mark` (platform_switch.cpp) recorded `CUR_THREAD_HANDLE`, the pseudo-handle
  0xFFFF8000 every thread shares, so `lsw_offcore_active(real handle)` was never true and the guard took every move it sampled
  (once a second) for a leak. Each such put-back moved the rest of one walk or free stretch to core 0; the stretch's own end then
  restored home as usual (home 6 of 6). It biases W and yz down, a little. Fixed in build 212 (`threadGetCurHandle()`).
- **A/B (`tools/ab_windows.py --from 157 --skip-gaps 1.0`, new option: drops the 5 windows holding a capture's 4-9 s freeze):**

  | State | Windows | frames/s | dt p50 | Against bm (90 %) |
  |---|---|---|---|---|
  | bm | 3 | 9.70 | 102 ms | |
  | bmW | 3 | 10.60 | 90 ms | +9.2 % (-2.8 to +21.2) |
  | bms | 4 | 9.24 | 109 ms | -4.8 % (-15.8 to +6.2) |
  | **bmyz** | 3 | **12.92** | 76 ms | **+33.1 % (+24.0 to +42.2), shown** |
  | bmWyz | 3 | 11.33 | 85 ms | +16.8 % (+5.7 to +27.9), shown |

  bmWyz (11.33) is below bmyz (12.92): W does not add to yz. Few windows per state (the route was free play, not the
  script's); frames/s is not comparable to gameplay 9's (another part of the level). ns per guest call: bm 503 (sd 41, n 5),
  bmyz 468, bmWyz 463, bmW 569, bms 497. **Decision: y and z in the default from build 212** (`LSWTCS_ABSTATES=MPSHBIkwregdqnbm`
  turns them off). W and s stay off.
- **Where the frame goes (bm, level):** frame 90-106 ms; the render thread's replay 34-37 ms in every state (`[GLPROF]`,
  `other` 1.0); GPU per frame p50 47.8 ms (p10 46.0, p90 68.2; `[GLGPU]`, 109 level frames: plain draws 25-32 ms, resolves
  9-11 ms over ~45, 2.8-4.0 M vertices). `[THREADCPU]` bmyz: main 36 ms, sched 1 30, job worker sched 7 29, XAudio 22, render 23.
  So the frame is set by the guest threads, not by the render thread or the GPU (even in handheld, at this frame rate).
- **Stutters (`hitch_report --skip-captures --from 157`):** 35 hitches, 13.8 s beyond the frame; 11.6 s of it is file load at
  replays 5081-5083 (2.3-3.9 s each), right after capture 5056 wrote 200+ MB (the card was busy); otherwise waiting 6, decode 7,
  bg_files 7. Free play without captures has almost none.
- **Softness, on the console:** after the far blur (PS 5E91DF66) the Laplacian variance of the whole picture falls from 307-548
  to 14-31 (x1/18) in all five level captures. `[GLDUMPZ]` under it (r4547): the depth at base 1328 is 1.0 on 757,927 pixels
  and 0.99-1 on 152,803 (a few particles), stencil 0 almost everywhere; the scene's own depth (base 1536, resolved to
  0x121D3000) reads 0.95-0.99, rising towards the horizon: a right depth. So the console sees what the emulator saw: the scene
  depth never reaches 1328, and the LEQUAL quad at 0.9598 blurs everything. The console's depth read-back is right (the 4x4
  probe's "neither, 0 / 0" is the probe's own fault, on both platforms; open).
- **State i was never on:** no `[ABTOGGLE]` line. `[PAD]` (the first 60 presses with the held buttons) has no L (0x40), R (0x80)
  or left-stick (0x10) bit in the whole session; the captures were 0x300 + 0x20 (ZL + ZR + right stick). The toggle combo was
  not pressed. Next session: i in the automatic cycle, no combo needed.
- **`[VFBOUNDS]` (every frame):** 773 lines, VS 901E537A (30), F67EE481 (24), 39277F0A (14), 118E3B04, 241D855E, 5713EEE7,
  5CA65E76; gameplay 10's VS 949E25BE did not appear on this route.
- **Log:** one stretch of binary bytes in stdout.log (line 197, among the first `[FREETHREAD]` lines). Not looked into.

## Build 212: y and z in the default; the off-core mark with the real thread handle; gameplay 12 staged (2 December 2026)

- **Default state `MPSHBIkwregdqnbmyz`** (gl_backend.cpp, `tools/quick_test.py` `DEFAULT_STATE`).
- **`offcore_mark` with `threadGetCurHandle()`** (platform_switch.cpp), so the hwprof placement guard leaves a thread alone
  while its move is under way.
- **`tools/ab_windows.py --skip-gaps S`:** drops windows holding a frame gap over S seconds (capture freezes).
- **Gameplay 12 profile:** states bmyz (the new default), bmyzi (plus the depth restore), bm (yz's check), 15 s each; the
  picture should turn sharp in the i windows. The toggle goes to bmyzi (spare).
- **Run 321 (212p, `play` 60 s, states bmyz, bmyzi, bm every 8 s):** level at 177 s, script done, no crash; each state ran
  10-11 times; `[PLACEMENT]` 6 home of 6; `[DEPTHRESTORE]` in the i windows (4096+ restores); sound 39,386 buffers.
- **Staged as gameplay 12** (`stage-pgo212.json`, label r212p): `lotr.nro` `a1983960...` (57,985,221 bytes), `env.txt`
  `de36a22d...` (8,487 bytes), script unchanged; ELF kept as `keep/lotr-build212p-r212p.elf`; `LEIA-ME.md` rewritten (gameplay
  11's kept as `keep/LEIA-ME-gameplay11.md`).

## Build 213: gameplay 11's frame had ~23 ms of a diagnostic in it; draws that write nothing are skipped (2 December 2026, runs 322-323)

- **No console for now: what the emulator can check.**
- **The `[VFBOUNDS]` scan every frame was the turn's biggest cost in gameplay 11** (hwprof, state bmyz, heavy band):
  sched 1 held the turn 77 % of its samples, 57 % of them in `gpu_record_draw_impl`, and `tools/hwprof_where.py` put 90 % of
  those on kernel_stubs.cpp:7440-7441, the index scan of the `[VFBOUNDS]` check (`LSWTCS_VFBOUNDS_EVERY=1`, set in the profile
  for the stretched triangles). Same for sched 7 (87 % of its 26.5 %). From `[THREADCPU]`: ~16 ms per frame of sched 1 and
  ~7 ms of sched 7, in a 76-106 ms frame, in every state. So gameplay 11's A/B stands (the cost was the same in all states), but
  its frame rates are low by that much: bm 9.7 frames/s against gameplay 9's 11.5 and gameplay 10's clean 11.5-12.9. **Estimate,
  unverified:** without it the yz frame would be ~53-60 ms. The profile has it off again (one frame in 300).
- **Where the rest goes (same profile):** the render thread waits 59 % of its samples (`svcWaitProcessWideKeyAtomic`); the main
  thread under yz holds the turn in only 1 % of its samples; sched 1's turn otherwise: `pm4_extract_ib` 9 %, memcmp/memset/
  memmove ~9 %, `gpu_shm_track` 4 %, `pack_floats` 3 %.
- **Draws that write nothing (build 213, `LSWTCS_GLSKIPNOOUT=0` off):** colour mask 0, no depth write, no stencil: not issued
  (capture frames keep them, so `[GLDRAWCAP]` lists them; `[NOOUT]` counts them per A/B window). In gameplay 11's level frames
  that is 964-1,314 of ~2,800 draws (VS CF3046249BD855C7: 512 points in a 16x16 scissor, no PS, `cmask=0`, `zctl=0`), the
  `[GLGPU]` "points" class: 3.5-4.3 ms of GPU a frame, 21.7 ms in some frames, plus their program/unit/state binds on the
  render thread. Memory-exporting shaders are dropped by the bridge already, and the stream has no occlusion queries.
- **Resolves (capture 4548):** 39 a frame: the G-buffer's two tiles x 4 targets, 5 full-screen copies, ~30 small ones of the
  post chain (down to 32x11); none is dead by the existing check. ~10 ms of GPU; no cut found yet.
- **Run 322 (213, `play` 60 s, default state bmyz):** level at 189 s, done, no crash; `[NOOUT]` ~180,000-194,000 draws a
  window not issued; `[GLDRAW]` points 0 (was ~1,000); sound 45,009 buffers.
- **Run 323 (213, `picture`):** level at 164 s, done, no crash, the post chain's dumps written (the capture frame draws the
  skipped kind anyway).
- **Stretched triangles, VS 949E25BE (re-read of run 304's `[VFBOUNDS]`, no new run):** the draw needs exactly twice its fetch
  size (3,264 against 1,632 bytes: max index 101, stride 8 words); `VGT_MAX_VTX_INDX` is 16777215 (no hardware clamp of the index);
  the **index buffer too** was written by a memexport copy (#576, from 0C160000), not only the vertex buffer (#581). Each 32-byte
  vertex holds two 16-byte records of the same shape (big float, 0x100, 0, 0xFF7FFFFF), so 1,632 bytes are 102 records of 16:
  the over-read is exactly what a 16-byte record per index would fit. Either the VS reads 16-byte steps that the stride check
  misreads, or `lotr_memexport_cpu` (a hand-made copy of shader 91708C9DCC609E7F: 64 source bytes -> two exports of four 8-byte
  elements, halves swapped) writes index or vertex data in a layout the game does not expect. Not decided; the shader's
  translated GLSL and the copy's source bytes are the next look. The clamp (`LSWTCS_VFETCHCLAMP`, in TCS's translator, on by
  default) only decides what the over-read returns (0 here).
- **Run 324 (213p, `play` 60 s, states bmyz, bmyzi, bm every 8 s):** level at 196 s, done, no crash; each state ran 11-12 times;
  `[PLACEMENT]` 6 home; one `[SCHEDWATCH]` of 2 s during the level load (job worker sched 15), as in runs 302 and 319; restores in
  the i windows; sound 45,009 buffers.
- **Gameplay 12 restaged with build 213p** (`stage-pgo213.json`, label r213p): `lotr.nro` `f6fb0dd6...` (57,985,221 bytes),
  `env.txt` `085e73ab...` (8,737 bytes, `[VFBOUNDS]` every frame off), script unchanged; ELF `keep/lotr-build213p-r213p.elf`.

## Build 214: the XMA worker's own scan (20 % of a core on the console); the game's clear rectangles as GL clears (2 December 2026, runs 325-331)

- **Next: large gains, emulator-checked; console tests later with a more advanced build.**
- **Gameplay 11's GPU by program (level frames, handheld, `[GLGPU]`):** PS 6A920C7F (the G-buffer material: 2 texture reads, ~250
  ALU, 3 outputs) 6.2 ms over 304 draws; PS 4AC0A42C 3.9 ms for one draw (one fetch, additive, 128 triangles over the screen:
  overdraw, not the translation); the no-output points 3.8 ms (skipped since 213); depth-only program 972 3.6 ms over 769 draws
  (shadow maps); program 8 3.4 ms over 12 draws (the clear rectangles below); PS E89B71FB 3.1 ms over 3 draws. No shader with a
  translation waste found.
- **The xma thread's CPU was its own loop (gameplay 11, hwprof, bmyz):** 20.2 % of a core, 79 % of its samples waiting, 21 % in
  `worker_main` itself, none in the decoder. `tools/hwprof_where.py --inline 3` (new option: the inline chain of the hottest
  addresses): 94.6 % on the atomic loads of `XmaContext::is_enabled()` (lsw_xma.cc:181) and `is_allocated()` (`census_sample`), i.e.
  two scans of all 320 contexts per pass with ~5 allocated. Every kick (~2,100 a second) woke the worker, although with the default
  synchronous kick the decode had already run on the kicking thread (`[XMA] stat` works = kicks). The XAudio guest thread's own
  23.6 % is real work (decode_frame, ff_wma_*, the guest mixer sub_82CB*).
- **Build 214, XMA (`LSWTCS_XMASCAN=0`: the old scans and wakes):** a bitmask of contexts kicked since the worker's last pass
  (set after `Enable()`), one of allocated contexts for the census; the kick wakes the worker only for a context still enabled after
  it (async kicks). Emulator `[THREADCPU]`: xma 0.23-0.37 ms per replay before, 0.23 with the masks (run 325), below the listed
  threads (< 0.30) without the wakes (run 326). Sound unchanged (45,010 and 45,008 buffers; works = kicks). Console: not measured;
  ~20 % of core 2 expected back, beside the XAudio thread (state m).
- **The clear rectangles (`[GLGPU]` "rects", 2.2-3.5 ms of a 47.7 ms level frame, p50 of 136 frames):** VS 5586AD25909212EC, no
  pixel shader, rectangle list of 3 vertices in pixels (-0.5..639.5 x -0.5..359.5 at pitch 640, 4x MSAA = 1280x720 samples),
  depth ALWAYS with write, stencil ALWAYS/REPLACE ref 0 mask FF (`zctl` 8777 / 8701). Each rasterises a whole D24S8 target
  (~0.28 ms in handheld).
- **Build 214, clear rectangles (`LSWTCS_GLCLEARQUAD=0` off):** the walk reads the 3 vertices from guest memory at record time
  (fetch constant 0, stride from the VS) into the record (`clear_quad`, `clear_quad_rect`, new fields at the end of
  `LswGpuDrawRec`); the replay, after `apply_state`, clears with `glClearBuffer` under a scissor of the covered pixels (NDC =
  position x `ndc_scale` + `ndc_offset`, `GL_UPPER_LEFT` rows, pixel centres) when the draw's result is a clear: no PS, no culling,
  no polygon offset, depth test always passing, stencil ALWAYS with REPLACE on pass on both faces. Otherwise drawn as before
  (`[CLEARQUAD]` counts both per A/B window, and logs the first 6 conversions).
  - Run 327 (`picture`): the first version left out `ndc_scale` and cleared rows 0-4097 instead of 0-720; fixed.
  - Run 328 (`picture`): pixels 0,0..1280,720, depth 0.996 and 1.0, stencil 0; every eligible rectangle converted (0 refused).
    The composite (1B9B267C) is a clean scene, sharpness 622; build 213's run 323 and run 329 below were noise.
  - Run 329 (same build, `picture`, `LSWTCS_GLCLEARQUAD=0`): the composite is noise again (sharpness 201). So the emulator's noisy
    composite came from the drawn clear rectangles (one pair; it was intermittent before).
  - Run 330 (`play` 60 s, default): level at 169 s, done, no crash; ~1,800-1,900 clears converted a window; sound 41,257 buffers;
    one `[XAWAIT]` of 2,339 ms at ~33 s in the menus (with a 1.46 s submit gap in the same window); not seen again in run 331.
  - GPU gain: not measurable in the emulator. Estimate, unverified: most of the 2.2-3.5 ms a level frame in handheld.
- **Run 331 (214p, `play` 60 s, states bmyz, bmyzi, bm every 8 s):** level at 158 s, done, no crash; 9-10 windows a state;
  `[PLACEMENT]` 6 home; `[XAWAIT]` worst 127 ms; sound 39,381 buffers.
- **Gameplay 12 restaged with build 214p** (`stage-pgo214.json`, label r214p): `lotr.nro` `b426b4af...` (57,989,317 bytes),
  `env.txt` `085e73ab...` (unchanged), script unchanged; ELFs `keep/lotr-build214p-r214p.elf`, `keep/lotr-build214-emu.elf`.
- **Archives:** runs 325-327 without an ELF (their builds were rebuilt in place; 325 = masks only, 326 = masks and no wakes,
  327 = the clear without `ndc_scale`), 328-331 with ELF hardlinks; all LZX.

## Build 215: state 1, the free main thread and the render thread spread over cores 0-2 (2 December 2026, runs 332-333)

- **Goal: spread the CPU well over the three cores, the fourth if possible; use the Switch's advantages (RAM) where they help.**
- **Who runs where in gameplay 11 (bmyz, `[THREADCPU]` and hwprof, ms of CPU per replay):** core 0: the guest threads holding the
  turn (sched 1 ~30, sched 7 ~28; part of it was the `[VFBOUNDS]` scan removed in 213); core 1: the free main thread 36 and the
  render thread 23, both pinned there (mask 2), so they queue behind each other; core 2: mesa_worker 16, the XAudio guest thread
  (82CD4B40, state m) 22, xma 19 (~0 since 214). Core 1 is the full one; cores 0 and 2 have room between their bursts.
- **The walk's lock chain:** in LOTR the PM4 walk runs synchronously at the kicks (`lotr_kick_walk`), on the turn, inside the
  game's D3D critical section 83010AB4; the main thread waits on that section 53 % of its waits. The async walker was worse
  (run 232); not retried.
- **RAM:** the console heap is 3,093 MB with 2,699 MB in use at replay 6,750 (gameplay 11), ~393 MB free. No large cache planned
  (stutters without captures were rare in gameplay 11); a small one stays possible.
- **The fourth core:** `LSWTCS_CORE3=1` exists (`lsw_core3_begin`), but an hbmenu launch gives the process mask 0x7; it needs a
  sphaira forwarder set to "CPU Cores: 4" (mask 0xF), a console-side setting. Not in gameplay 12.
- **Build 215, state `1` (A/B letter; off in the default):** the free main thread (state y) takes mask 7 with ideal core 1 instead of
  mask 2 (`lsw_free_spread_set`, `free_ideal_core` in `free_switch`); the render thread takes mask 7 instead of 2
  (`svcSetThreadCoreMask` at the state change); the guest threads on the turn go to priority 0x3A, one above their start 0x3B
  (`lsw_guest_place_set(0x3A, 0)`), so a ready turn holder is not queued behind the main or render thread on a shared core. Horizon
  migrates a ready thread whose mask allows an idle core, so the scheduler, not the port, picks the core. The XAudio thread keeps
  its own placement (the audio exclusion in `guest_place_apply` now also matches 82CD4B40).
- **Run 332 (215, `play` 60 s, states bmyz and bmyz1 every 8 s):** level at 157 s, done, no crash; bmyz 27.82 fps (n 4 windows),
  bmyz1 34.31 (n 5): **+23.3 % (90 %: +8.0 to +38.7), emulator only** (the emulator's host cores are not the Switch's).
- **Run 333 (215p, `play` 60 s, the gameplay 12 states bmyz, bmyz1, bmyzi, bm every 8 s):** level at 165 s, done, no crash; level windows: bm
  17.68 fps, bmyz 23.80 (+34.6 % against bm, not shown), bmyz1 32.98 (+86.5 %, 90 %: +11.4 to +161.7), bmyzi 23.96. `[PLACEMENT]`
  6 returns, all home (main returns with mask 7 prio 3a in state 1). One `[SCHEDWATCH]` of 2 s in the menus, in state bm (from
  replay 691); run 324 (213p) had one too, run 331 none: not state 1. Sound 41,258 buffers; `[XAWAIT]` worst 516 ms.
- **Gameplay 12 restaged with build 215p** (`stage-pgo215.json`, label r215p): `lotr.nro` `ae2cd6e2...` (57,989,317 bytes),
  `env.txt` `c26dc322...` (9,004 bytes: the fourth state), script unchanged; ELFs `keep/lotr-build215p-r215p.elf`,
  `keep/lotr-build215-emu.elf`. The 214p read-me is kept as `keep/LEIA-ME-gameplay12-214p.md`.
- **Archives:** `private/runs/run332-build215`, `run333-build215p`, ELF hardlinks, LZX.

## Console gameplay 12 (build 215p, handheld, forwarder launch, 2 December 2026): spread (1) +30.8 %; the fourth core's mask is there; the GPU is next in handheld

- **Session:** 771 s, launched from a sphaira forwarder with "CPU Cores: 4" and the 39-bit address space (console setup): `[NX] process
  core mask 0xF`; memory unchanged (TotalMemory 3,189 MB, heap 3,093 MB). The script gave up at 44 s (a button press: "the player
  took over"); level from ~330 s; 52 A/B switches of 15 s. No crash, no `[SCHEDWATCH]`. Only the two automatic captures (replays
  800 and 1300, menus, states yz1 and yz). Archived as `private/runs/console-gameplay12-build215p` (ELF hardlink, LZX).
- **With mask 0xF the guest threads start with mask 0xF** (hwprof headers: `c0/mf/p3b`): the turn holders could already use core 3
  in every state. LSWTCS_CORE3 was not set, so no host thread was moved there.
- **A/B (`tools/ab_windows.py --from 330 --skip-gaps 1.0 --base MPSHBIkwregdqnbmyz`, 7-8 windows a state):**

  | State | Windows | frames/s | dt p50 | Against bmyz (90 %) |
  |---|---|---|---|---|
  | bm | 8 | 12.53 | 79 ms | -8.9 % (-14.5 to -3.2) |
  | **bmyz** | 7 | 13.75 | 71 ms | |
  | **bmyz1** | 8 | **17.98** | 52 ms | **+30.8 % (+25.2 to +36.3), shown** |
  | bmyzi | 7 | 13.41 | 71 ms | -2.5 % (-10.9 to +5.9) |

  From t 0 the first bmyz window (23.3 fps, the intro, before the level) inflates bmyz's spread; `--from 330` is the level only.
  yz against bm is +9.7 % here (gameplay 11: +33.1 %): bm gained most from 213's removal of the `[VFBOUNDS]` scan and from the
  turn holders' new mask 0xF (bm 9.70 -> 12.53 across sessions; not separable). **1 is in the default from build 216.**
- **Placement:** 8 `[PLACEMENT]` put-backs of guest_00000000 from prio 3a to 3b (the guard's home is the start prio, state 1 sets
  0x3A): it biases 1 down a little, if at all. Free returns all home.
- **GPU (`[GLGPU]`, level frames from replay 4900, `tools/state_metrics.py`, new):** p50 45-46 ms in every state (yz1 44.9);
  `gpu_load` 73 % in yz and yz1, 60 % in bm and yzi (5 s samples). At yz1's 52 ms frame the handheld GPU is close to the limit:
  ~22 frames/s is its ceiling as it stands. Split of a yz1 frame (replay 16050, 44.2 ms): plain draws 29.6 ms (2,069), **resolves
  9.3 ms (39)**, **rects 4.0 ms (14, not converted to clears)**, present 0.9. By program (82 frames): PS 6A920C7F 4.9 ms (262
  draws), PS 4AC0A42C 3.8 (1 draw), **program 8 (no PS, rect list) 3.5 ms over 11-12 draws**, program 1057 (no PS, depth-only)
  3.0 (677), PS E89B71FB 3.0 (3). `[CLEARQUAD]` converted ~2,300 a window (~8 a frame) and refused none, so program 8's rects are
  rects the record step never marked (another VS, viewport or vertex layout): the next look.
- **Hitches (level, without captures):** 68 in ~7 min, 10.9 s beyond the frame, most file loads around replays 11,420-11,590 (one
  area). Heap at the end: 2,824 of 3,093 MB in use, 268 MB free: no room for a large file cache.
- **i:** its windows cost -2.5 % (not shown); no capture fell in them, so the picture is unverified. Observation on the console
  decides; gameplay 13 keeps it.

## Build 216: spread (1) in the default; state 4 (core 3 for the free main and render threads); why clear-VS draws stay drawn (2 December 2026, runs 334-335)

- **Build 216:** the default state is `MPSHBIkwregdqnbmyz1` (`LSWTCS_ABSTATES=MPSHBIkwregdqnbmyz` turns 1 off).
  `lsw_free_spread_set` takes a mask: state `4` (with 1) gives the free main thread and the render thread mask 0xF when the
  process has core 3 (`svcGetInfo(InfoType_CoreMask)`), else the same as 1. A new `[CLEARQUAD] state ...: the clear VS not marked`
  line counts the draws of VS 5586AD25909212EC (no PS) left as geometry, by reason (rect list, auto-index, 3 vertices, viewport,
  fetch, z).
- **Run 334 (216 without the new line, `play`):** level at 216 s, done, no crash; only the default state ran (`quick_test.py
  --states` applies to `perf` only: use `--env LSWTCS_ABSTATES=... --env LSWTCS_ABCYCLE=8` for `play`); bmyz1 34.2 fps, 9
  windows. Its build was replaced in place (no ELF).
- **Run 335 (216, `play`, the gameplay 13 states every 8 s):** level at 194 s, done, no crash; process mask 0x7 in the emulator,
  so 4 = 1 there; 1-3 level windows a state (too few to compare). Unmarked clear-VS draws: all "not 3 vertices" (215-303 a window,
  ~1 a frame: the n=6 draw at pitch 960 seen in gameplay 11's captures); none for any other reason. Whether the console's ~12
  program-8 draws a frame are these is for gameplay 13's line to say.
- **Gameplay 13 staged with build 216p** (`stage-pgo216.json`, label r216p): `lotr.nro` `06eea879...` (57,993,413 bytes),
  `env.txt` `5880be0e...` (9,365 bytes: states bmyz1, bmyz14, bmyz1i, bmyz; `ABTOGGLE` bmyz1i), script unchanged; ELFs
  `keep/lotr-build216p-r216p.elf`, `keep/lotr-build216-emu.elf`. Handheld, forwarder launch. The gameplay 12 read-me is kept as
  `keep/LEIA-ME-gameplay12.md`.

## Console gameplay 13 (build 216p, handheld, forwarder launch, 4 December 2026): 1 confirmed (+30.9 %); 4 and i free in handheld; the converted clears cost what the rectangles did

- **Session:** 404 s, `[NX] process core mask 0xF`, heap 3,093 MB (2,739 MB in use at replay 7,950). The script ran to its end
  (done at 245.8 s, replay 5,244; level from ~180 s); then nobody touched the pad until the last seconds (`[PAD] press #1` near the
  end: left stick right, then B), so from ~250 s the character stood still in one view: the windows are load-matched (sd 0.13-0.31
  frames/s). 27 A/B switches of 15 s. No crash, no `[SCHEDWATCH]`, no `[PLACEMENT]` put-backs. Only the two automatic captures
  (replays 800 and 1300, menus, states 14 and 1): **no capture in the level, none in an `i` window**. No notes yet.
  Archived as `private/runs/console-gameplay13-build216p` (session folder, `glprogs2`, ELF hardlink, LZX).
- **A/B (`tools/ab_windows.py --from 250 --skip-gaps 1.0`, the still part):**

  | State | Windows | frames/s | dt p50 | Against bmyz1 (90 %) |
  |---|---|---|---|---|
  | bmyz | 3 | 14.18 | 69 ms | -23.6 % (-26.7 to -20.6) |
  | **bmyz1** | 2 | **18.57** | 52 ms | |
  | bmyz14 | 3 | 18.48 | 53 ms | -0.5 % (-3.2 to +2.3) |
  | bmyz1i | 3 | 18.75 | 52 ms | +1.0 % (-1.9 to +3.8) |

  1 against bmyz: **+30.9 % (+26.9 to +34.9)**, the same as gameplay 12's +30.8 % (two sessions, two scenes). From 180 s, with the
  scripted walk, the order is the same (bmyz -20.9 %), with wider intervals; the first bmyz14 window (182-197 s, 11.7 frames/s) was
  the level's entry.
- **Who limits the handheld frame (state 1, still part):** `[THREADCPU]` ms of CPU per replay: main (guest_00000000/0) 42.8, render
  29.3, worker 8244C688/7 25.4, XAudio 16.8, mesa_worker 14.7, 82D1CB50/1 12.7. `[GLPROF]` replay 50 ms of which the render thread
  uses 29 ms of CPU: it waits ~20 ms a frame on the GPU (`draw` 19.5 ms of it). `[GLGPU]` p50 45.5-46.9 ms in every state,
  `gpu_load` 88-93 % in 1 and 1i. `[CHAIN]` game (posted..next swap) 44.5 ms in 1, **40.6 ms in 14** (-9 %; main's own CPU unchanged
  at 42.5: it waits less with core 3), replay 50-52 ms in both, so the frame stays at the GPU's pace. **Handheld is GPU-bound, with
  the main thread ~2 ms behind:** a GPU cut alone buys at most ~10-15 % before main binds; 14's -9 % can only show where the GPU is
  faster (docked, never measured for LOTR).
- **GPU split (`[GLGPU]`, 91 level frames from replay 5,316, ms a frame):** plain ~30 (1,780 draws), rects ~4.1 (14), resolves ~9.5
  (39), texsrc 0.35, present 0.9. Programs (top 10 a frame, means): PS 6A920C7F 5.6 (273 draws), PS 4AC0A42C 4.2 (1 draw), program
  1325 (no PS, depth-only) 4.0 (778), program 8 (the clear VS) 3.4 (12), PS E89B71FB 3.3 (3), PS D61A30A1 1.2 (4).
- **`[CLEARQUAD]` (build 216's new line):** a 15 s window (~277 frames) converts ~3,100 clear rectangles (~11 a frame), refuses 0,
  and leaves ~200-280 unmarked (~1 a frame), all "not 3 vertices" (the n=6 draw), as in emulator run 335. So **program 8's 12 draws
  a frame are the converted clears themselves:** the `[GLGPU]` stamp sits around `clear_quad_issue` too. A full 1280x720 D24S8 clear
  costs ~0.28 ms on this GPU whether drawn or cleared (rects 2.2-3.5 ms in gameplay 11 before build 214, 4.0-4.2 since): **build
  214's conversion bought nothing measurable on the console**; its estimate ("most of 2.2-3.5 ms") was wrong. Memory-bound work, as
  TCS found (its log 39-40: compression is not available on this Mesa path).
- **`[GLPASS]` (replay 5,190, a level frame, per pass):** the G-buffer pass (MRT 3, 493 draws) 13.7 ms; the eight resolves after it
  2.16 ms; the shadow passes (pitch 960 depth, 211 + 533 + 300 draws) 4.6 ms with their three clears 1.45 + 0.42 + 0.43 ms; the
  additive PS 4AC0A42C 4.57 ms (one draw, 384 vertices); a 69-draw pass 5.9 ms; two 1280x720 k_8_8_8_8 resolves at **1.63 and
  1.64 ms** each (passes 52 and 54) against ~0.27-0.5 ms for the other 1280x720 copies. A `[GLGPU]` resolve stamp holds the copy
  and the resolve's own EDRAM clears (`do_resolve`: `rs_clear_depth`, `rs_clear_color`), so those two are a copy plus clears.
- **Hitches in the still part:** 4 in ~150 s, 0.2 s beyond the frame (`hitch_report.py --from 257`).
- **i:** speed-neutral in handheld (+1.0 %); the picture is still unverified (no capture in its windows, two sessions running).
- **Decisions:** 1 stays the default (shown twice). 14 stays out of the default (nothing in handheld); a docked session decides it.
  1i stays out until a picture shows it right. Next: a session with a docked part and a handheld part, the script then the pad left
  alone, automatic captures in the states that need pictures (build 217).

## Build 217: state 7 (handheld memory 1600 MHz), automatic captures per state, the operation mode in frames.log (4 December 2026, run 336)

- **State `7`** (hw_monitor.cpp `lsw_gpu_mem_set`, before `lsw_gpu_boost_set`): with the default `v`, the official handheld
  configuration **0x92220007** (CPU 1020, GPU 460.8, memory 1600 MHz) instead of 0x92220008 (memory 1331.2). Handheld only (the
  Normal mode's configuration); docked keeps its own (memory already 1600). Why: gameplay 13's handheld frame follows the GPU, and
  TCS estimated about half of its handheld GPU time scales with the memory clock (its progress log, before log 39; an estimate
  from two clock points). The boost check, which reverts the configuration for good when the memory clock moves, accepts 1600 once
  state 7 has been asked for. The exit path clears state 7 first. Costs battery: the default is undecided even if it measures well.
- **`LSWTCS_SHOTSTATES=STATE,...`** (gl_backend.cpp): one capture per listed state and operation mode, `LSWTCS_SHOTSTATES_S` s
  (default 7) into a window of that state, once the input script is over (`lsw_script_over`, win32_switch.cpp: done, failed or taken
  over) and the frame has 1900+ records. `[SHOTSTATE]` names each. `LSWTCS_SHOTSTATES_ANYTIME=1` for emulator tests (`emu_run.py`
  stops at the script's end).
- **frames.log `# mode handheld|docked replay N t T`** at the start and at each change (`appletGetOperationMode`, kept current by
  `appletMainLoop`); **`tools/ab_windows.py --mode handheld|docked`** keeps only windows wholly in that mode (drops those that
  straddle a change) and `--to` ends the frames at a time.
- **A dead depth clear found on the way (gameplay 11's level capture 4, 211p, read-only analysis):** the four clear rectangles
  at the frame's start (EDRAM bases 512 and 1024, pitch 640 4x, once per tile: draws #73, #74, #100, #101) write colour and
  depth-stencil (`cmask=FFFF zctl=8777`); no other draw of the frame tests, writes or resolves depth at bases 512 or 1024 (the
  other 48 draws there write nothing). On the 360 colour and depth share EDRAM; here the depth half is a separate host texture
  nobody reads: ~4 x 0.28 ms a frame of handheld GPU, unverified. Not changed yet (the next GPU step, with the resolve list).
- **Run 336 (217, `play` 45 s, states 1, 14, 147, 1i every 8 s, `SHOTSTATES` 1i and 1, `ANYTIME`, delay 3 s):** done, level at
  191 s, no crash; sound 39,386 buffers, `[XAWAIT]` 16 waits past 16 ms (longest 637 ms, around the two captures). `[SHOTSTATE]`:
  state 1i at replay 1,388 (6.4 s into its window: the first 1900+ frame) and state 1 at replay 6,110 (3.0 s), both "handheld"
  (Ryubing reports handheld); no third capture (one per state and mode). frames.log: `# mode handheld replay 1`. `ab_windows.py
  --mode handheld`: 30 windows, 1-2 per state in the level (too few; and the emulator's mask 0x7 makes 14 = 1). State 7 cannot run
  in the emulator (no clock monitor in the quick profile, no apm). Archived as `private/runs/run336-build217` (ELF hardlink to
  `keep/lotr-build217-emu.elf`, LZX).
- **`tools/capture_passes.py`** (new): one capture frame's passes, clear rectangles and resolves in order, and the depth bases the
  clears write against those the draws use (it flags the dead depth clears above in all five of gameplay 11's level captures).
- **Gameplay 14 staged with build 217p** (`stage-pgo217.json`, label r217p): `lotr.nro` `4a05c265...` (57,997,509 bytes),
  `env.txt` `a5c4cc72...` (10,549 bytes: states bmyz1, bmyz14, bmyz147, bmyz1i; `SHOTSTATES` bmyz1i, bmyz1), script unchanged;
  ELFs `keep/lotr-build217p-r217p.elf`, `keep/lotr-build217-emu.elf`. **Docked first** (~10 min from launch, the pad left alone
  after the script), **then handheld** (6 min). The gameplay 13 read-me is kept as `keep/LEIA-ME-gameplay13.md`.

## Build 218: state 2 (dead depth clears not issued), GPU bench variants and delay, tools/bench_report.py (4 December 2026, runs 337-339)

- **State `2`** (gl_backend.cpp `plan_dead_clears`, after `plan_dead_work`): a clear rectangle (`r.clear_quad`, no pixel shader,
  so it writes only depth and stencil) is not issued (dead 3) when its host depth target (`rt_key`) is used by no record of the
  frame (a non-clear draw with stencil, depth test or depth write on, or a depth resolve) and by none of any earlier frame (a
  session-wide set). Capture frames keep them, so `[GLDRAWCAP]` and `capture_passes.py` still list them. `LSWTCS_GLDEADCLEAR=0`
  never, `=1` always, `=2` always and on capture frames too (picture test). `[DEADCLEAR] state ...` counts them per window.
  Host-side reads of depth textures checked: draws through the framebuffer, depth resolves, the depth restore (writes only); the
  rest (`[GLDUMPZ]`, the depth probe) are diagnostics. Risk not seen: a pass that appears later and reads such a target before its
  own clear, in its first frame only.
- **Priced after building it (recipe 24):** gameplay 13's `[GLPASS]` passes of these clears (one clear each, depth base 512 or
  1024), averaged over its 48 logged replays (182 passes), cost **0.025 ms** each: ~0.1 ms a frame, not build 217's "~4 x 0.28 ms".
  The other clear passes cost more (base 1536: 0.30 ms mean over 92). So state 2 is kept (exact, off by default) but is not worth
  a console window on its own.
- **GPU bench variants** (`LSWTCS_GPUBENCH=N`, from TCS, never run for LOTR before): "dead clears off" (state 2's skip for that
  replay) and "clear rectangles off" (every depth-stencil clear rectangle left out; that replay's picture is wrong, the shown
  frame is the last, plain one). The bench draws one 1300+ record frame again per change, GPU-timed, every N s; with the other
  variants (resolves off, resolve copies off, copies with a clear after off, trivial pixel shaders, textures unbound, pixels off
  ...) it prices the handheld GPU's 45 ms per item without scene noise. **`tools/bench_report.py`**: per change, the median over
  rounds of (change - plain), plain = mean of "plain" and "plain again" (their gap = noise).
- **Run 337 (218, `picture`, `LSWTCS_GLDEADCLEAR=2`):** done, level at 184 s, no crash. `[DEADCLEAR]` 408 not issued against 714
  cleared in a level window (~4 a frame, as gameplay 11's capture); the capture's `capture_passes.py` lists no clear at bases 512
  or 1024 any more, and every clear left (bases 720 and 1328) has draws using it. The composite (1B9B267C) is a clean scene like run
  328's (build 214), sharpness 567 against 622 at another moment of the same view (camera and soldiers moved); nothing missing.
- **Run 338 (218, `play` 45 s, states 1 and 12 every 8 s):** done, level at 194 s, no crash; sound 41,258 buffers, `[XAWAIT]` 16
  waits past 16 ms (longest 389 ms). `[DEADCLEAR]` 0 in all 15 windows of state 1, 432-1,828 in the 12 windows of state 12 that
  drew (2 windows had 0, 1 had 3: menus). The ELF of runs 337-338 was overwritten by the next build (only the bench variants
  differ); `keep/lotr-build218-emu.elf` is run 339's.
- **Run 339 (218, `play` 45 s, `LSWTCS_GPUBENCH=10`):** done, level at 199 s, no crash; sound 41,263 buffers, `[XAWAIT]` 16
  (longest 343 ms). 20 bench rounds (replays 484-9,221, 1,435-3,865 records), each with all 18 variants; `bench_report.py` reads
  them. The emulator's GPU times are ~0 (no meaning there): the console prices. First bench run for LOTR.
- **`LSWTCS_GPUBENCH_AFTER=S`** (after run 339, compiled, not run: the emulator test stops at the script's end): bench rounds only
  once the input script has been over for S s (counted from the first 1300+ record frame after it), so a session can run its A/B
  windows first and the bench after them in the same still view.
- Archived: `private/runs/run337-build218`, `run338-build218`, `run339-build218` (ELF hardlink `keep/lotr-build218-run339-emu.elf`;
  337-338's own ELF was overwritten, only the bench variants differ), LZX. The final 218 (with the bench delay):
  `keep/lotr-build218-emu.elf`. Gameplay 14 stays staged with 217p; build 218 waits for gameplay 15 (a handheld bench part).

## Console gameplay 14 (build 217p, 4 December 2026): handheld only; state 7 +5.1 %; state i's picture; a known driver crash

- **Two sessions, both handheld** (frames.log `# mode handheld` only; charger in): the docked part was not run, so state 4 in
  the dock is still unmeasured. Archived as `private/runs/console-gameplay14-build217p` (ELF hardlink, LZX).
- **Session 1 (`2026-12-04_11-22-31`): crash at 131 s, replay 3,742**, while the level loaded (the script still at its
  `waitdraws`; `[TEXSLOW]` uploads and new shaders), 12 replays after the switch to state `14`. `crash.log`: pc
  `nvAddressSpaceUnmap` (libnx address_space.c:93), `far = x0 = 0x58` (NULL device), <- `nouveau_bo_del` <- `nouveau_bo_ref`
  <- `__wrap_nouveau_bo_ref` (bo_check.cpp:494) <- `pushbuf_flush` <- `nouveau_pushbuf_kick` <- `nvc0_flush` <- `fence_sync` <-
  `arena_fence` (gl_backend.cpp:3260) <- `render_thread_main` (addr2line on `keep/lotr-build217p-r217p.elf`). The same double
  free as console 7, emulator runs 282-289 and 308 (open problem 3; TCS's `reviews/BO_OWNERSHIP_REVIEW.md`: a buffer freed and
  then kicked again reads as a NULL device). Not located; nothing changed for it here.
- **Session 2 (`2026-12-04_11-27-57`): 497 s, no crash.** Script done at 240 s, then the still view (one window with a 1 s+
  gap dropped). `ab_windows.py --mode handheld --from 245 --skip-gaps 1.0`, 4 windows a state:

  | State | frames/s | sd | against 1 (90 %) | against 14 (90 %) |
  |---|---|---|---|---|
  | bmyz1 | 18.04 | 0.16 | | +0.6 % (-0.4 to +1.6) |
  | bmyz14 | 17.93 | 0.08 | -0.6 % (-1.6 to +0.4) | |
  | bmyz147 | 18.84 | 0.73 | +4.4 % (+0.0 to +8.8) | **+5.1 % (+0.7 to +9.4), shown** |
  | bmyz1i | 18.13 | 0.25 | +0.5 % (-1.1 to +2.2) | |

- **State 7 (handheld memory 1600 MHz) works and helps the GPU:** `[CLOCK]` reads emc 1600.0 with configuration 0x92220007 in
  24 samples and 1331.2 with 0x92220008 in 77; no revert. `[GLGPU]` p50 from replay 5,733: 147 44.1 ms, 14 47.1, 1 46.3, 1i
  46.6 (-6 % GPU time with 7). `[CHAIN]` medians: swap-to-swap 50.4 ms in 147 against 54.1-54.4; game (main's span) 41.7 in
  147, 43.7 in 14, 47.4 in 1, 46.9 in 1i; replay 49.2 against 52-53. `[THREADCPU]` main 42-43.5 ms in every state, render
  29.5-31.5. So with 7 the GPU (44 ms) and the main thread (41.7 ms span) are close: the next handheld gain needs both.
- **State 4 (core 3): handheld -0.6 % (neutral) again; main's span -8 % again (47.4 -> 43.7 ms).** Docked still decides it.
- **State i's picture (the two `[SHOTSTATE]` captures, 1i at replay 5,690 and 1 at 6,079, same field ~20 s apart):** with i
  the grey band is gone (mountains, the towers and the far army show, as in the original) and the middle of the picture is
  sharp; without it the whole scene is blurred. `sharpness.py` end_present 214.7 against 127.0 (lower six cells 268, 285, 138,
  63, 107, 60 against 14, 12, 20, 9, 15, 25); the far blur's output (5E91DF66) 146.1 against 12.2; the composite before it
  724.3 in 1i (sharp everywhere). **But the bottom rows (512-720) are still blurred in 1i:** `[GLDUMPZ]` under the far blur:
  (640,360) 0.97512 and (640,470) 0.95877 equal the G-buffer's depth, while (640,600) 0.99742 and (200,600) 0.99690 differ
  from the G-buffer's 0.94951 and 0.95168, with the very same values at replay 1,299 (a frame long before). `[DEPTHRESTORE]`
  1,187,840 px a restore = 1280 x 720 from the composite + 1280 x 208 from the second tile's part: the part loop (build 211)
  draws the second tile's own texture over the composite, and on the console that texture is stale (with stitching its
  resolves go straight into the composite: `direct`/`stale`, gl_rt.inc). Build 219's state 3 skips it.
- **Hitches (still part):** 6, 0.5 s beyond the frame in ~250 s. Placement: nothing away from its start.
- **Decisions:** 1i in the default (picture better, speed neutral twice; build 219), the part skip as state 3; 7 shown (+5.1 %) but costs
  battery: undecided; 4 stays out (handheld neutral, docked unmeasured).

## Build 219: state i in the default; state 3 (the depth restore without the stale part) (4 December 2026, runs 340-341)

- **Default A/B state `MPSHBIkwregdqnbmyz1i`** (was `...1`): gameplay 14's captures show i's picture better everywhere than
  without it, and i is speed-neutral twice. `LSWTCS_ABSTATES=MPSHBIkwregdqnbmyz1` turns it off.
- **State `3`** (`depth_restore_maybe`, stitched-composite path; `LSWTCS_GLRESTORESKIP=1` always): a part whose last resolve went
  straight into the composite (`Resolved::direct`) is not drawn over it (its own texture is stale there). First built as the
  default, then made a state after **run 340** (219 first form, `picture`, default 1i, done, level at 189 s, no crash):
  `[DEPTHRESTORE]` 921,600 px in 10 restores (the part skipped) and 1,187,840 in 2; `[GLDUMPZ]` under the far blur (#2972):
  (640,360) 0.97086, (640,470) 0.95082, but **(640,600) and (200,600) 0.00000**, 266,240 px (= 1280 x 208) below 0.9: in the
  emulator the composite's rows 512-720 are empty, although the second tile's depth resolve (`12453000 1280x208 depth`) goes
  through the CPU path into the composite. Not understood; the emulator's GPU-side reads are unreliable (open problem 2). Depth 0
  there would hide later depth-tested draws in those rows, so the console decides with captures of 1i and 1i3 (gameplay 15).
- **Run 341 (219, `play` 45 s, states 1i and 1i3 every 8 s):** done, level at 173 s, no crash. `[DEPTHRESTORE]` full-screen
  restores: 1,187,840 px in all 4 of 1i's, 921,600 px in 6 of 1i3's (the part skipped) and 1,187,840 in 2 (before stitching
  began). Sound 37,508 buffers; `[XAWAIT]` 8 waits past 16 ms, **longest 4,592 ms**, during the route's loads before the level
  (swap ~6,780; runs 336-339: 343-637 ms): an emulator load stall, not seen on the console; watch it.
- Archived: `private/runs/run340-build219` and `run341-build219` (ELF hardlink `keep/lotr-build219-emu.elf`, run 341's; run 340
  ran the first form, where the skip was the default), LZX.
- **Gameplay 15 staged with build 219p** (`stage-pgo219.json`, label r219p, PGO `use` as 217p): `lotr.nro` `921b79cd...`
  (58,005,701 bytes), `env.txt` `4afb7f6d...` (11,609 bytes: states bmyz1i, bmyz1i7, bmyz1i4, bmyz1i3 every 15 s; `SHOTSTATES`
  bmyz1i, bmyz1i3; `LSWTCS_GPUBENCH=20`, `LSWTCS_GPUBENCH_AFTER=300`), script unchanged; ELFs `keep/lotr-build219p-r219p.elf`,
  `keep/lotr-build219-emu.elf`. Handheld, 12 min from launch, the pad left alone after the script; a docked session optional
  (state 4). The gameplay 14 read-me is kept as `keep/LEIA-ME-gameplay14.md`.

## Console gameplay 15 (219p, handheld, still view) analysed (4 December 2026; build 220 not started)

- One session, 962 s, no crash (`private/runs/console-gameplay15-build219p`, ELF hardlink). Script done at 251 s; windows 252-550 s
  (before the GPU bench), `--skip-gaps 1.0`, base `...1i`.
- **1i7 +8.2 % (90 %: +6.5 to +10.0, shown; second time after gameplay 14's +5.1 %)**; 1i4 -0.3 % (-1.9 to +1.2); 1i3 +0.3 % (-1.4
  to +2.0). Frames/s 18.66 / 20.20 / 18.60 / 18.72. State 7 also lowers CPU: main 39.0 against 41.1 ms, render 28.6 against 30.5.
- **State 3's picture is right on the console:** capture 6090 (1i3), draw 5E91DF66: depth (640,600) 0.94664, (200,600) 0.95259 = the
  G-buffer resolve's values; 1i (6294): 0.99742 / 0.99690, the stale part (recipe 25). `sharpness.py` on the 5E91DF66 output, bottom
  row cells 630 / 1341 / 1018 (1i3) against 110 / 147 / 133 (1i). Nothing missing in the bottom rows. The 1i3 final picture also
  has streaky dust over the middle rows, drawn by effects after the post chain (#2896-3015) in rows state 3 does not change (depth
  identical above row 512): most likely a game effect at that moment (unverified).
- **GPU bench (21 rounds, plain 43.56 ms a frame):** trivial pixel shaders -19.6, pixels off -21.6, pixels+verts off -30.9
  (vertices ~9.4 ms), resolves off -7.6, resolve copies off -7.5, textures unbound -5.6, clear rectangles off -1.6, dead clears off
  -0.5, epilogues not specialised +2.2, fetch constants not specialised +1.15 (medians against plain).
- **Who limits the handheld frame (state 7):** swap-to-swap 47.9 ms = the render thread's replay (46.9) + present; main's span 43.0;
  GPU 42.3 (`[GLGPU]` p50), gpu_load ~81 %. Before its first draw the replay spends **upload 4.2 ms** (arena memcpy, 7.5 MB at ~2 GB/s
  into the unsynchronised map; `[GLUPLOAD]`) and **plan 6.8 ms** (hwprof: plan_untile ~5 ms, of it XXH3 in draw_base_key ~2.6 ms and
  record cache misses at lines 3442/3314/3387). The GPU probably idles then (unverified: `LSWTCS_GLGPUSPAN` was off).
- **Next, build 220 (not started):** 7 and 3 in the default; state 5: the arena memcpy on a helper thread (core 2, priority 0x2C)
  while the render thread plans, the prelude's `glCopyBufferSubData` deferred until after the join and unmap (a copy from a mapped
  buffer is invalid), the held-frame path joining first; prefetch in plan_untile. Checked: nothing writes `f.arena` during the plan
  (lines 5136/5194/5240 copy out of it). Gameplay 16: `LSWTCS_GLGPUSPAN=1`, no bench, a docked session if possible.

## Build 220: 7 and 3 in the default; state 5 (the arena copy beside the plan); gameplay 16 staged (4 December 2026, runs 349-350)

- **Default:** `MPSHBIkwregdqnbmyz1i37` (7: gameplays 14-15, +5.1 % and +8.2 %; 3: gameplay 15's capture). `LSWTCS_ABSTATES=
  MPSHBIkwregdqnbmyz1i` turns both off.
- **State 5 (`gl_backend.cpp`, `arena_copy_start` / `arena_copy_finish`):** arena_upload maps the slot as before, a helper thread
  (core 2, 0x2C, started once) does the memcpy, the render thread plans meanwhile; `arena_copy_finish` waits for the copy and unmaps
  right after the plan (and before the held-frame path's uploads). The prelude's shared-memory copies wait until then (a
  `glCopyBufferSubData` from a mapped buffer is an error). Also in 5: prefetch of the records three ahead and of the next record's
  constant-block heads in plan_untile's key loop. `[ARENACOPY]` every 300 replays: the render thread's wait for the helper.
- **Run 349 (emulator, `quick_test.py play`, states 1i37 / 1i375 every 8 s):** the emulator exited at 30 s in the menus: guest
  stack `__wrap_nouveau_bo_ref` <- `pushbuf_flush` <- `nouveau_pushbuf_kick` <- `nvc0_flush` <- `fence_sync` <- `arena_fence`, x0 =
  0x58: open problem 3's signature (the old shader code segment, located by the side session on branch
  `claude/elated-knuth-be1637`, not merged here). State 5 was on in that window.
- **Run 350 (state 1i375 the whole run):** to the level at 174 s, script done at 227 s, no crash, no GL error; `[ARENACOPY]` 0.00-0.04
  ms a replay (the copy ends before the plan does); emulator upload 0.03 ms, plan 3.0 ms. One crash in two runs does not tell
  whether 5 makes the known race likelier (unverified); the console session will show.
- **PGO build 220p** (`build/switch-pgo3`, NACP 0.0.1-r220p; ELF in `private/console/keep/lotr-build220p-r220p.elf`).
- **Gameplay 16 staged** (`private/console/LEIA-ME.md`, `stage-pgo220.json`): handheld, 12 min, pad left alone; states 1i37,
  1i375, 1i3754 every 15 s; one capture of 1i375; `LSWTCS_GLGPUSPAN=1` ([GLSPAN]: the GPU's idle gap between frames); no GPU bench;
  an optional docked session. lotr.nro c5ac0e6b... (58,013,893 B), env.txt 7692fd94... (12,062 B).

## Main thread's lock wait in gameplay 15 (analysis only, no build; 4 December 2026)

- **Data:** gameplay 15's hwprof (219p, handheld, still view), state `1i7`, heavy band, tag 2 (`hwprof_where.py`). Host threads and
  a guest thread's samples off the turn come at the wall rate (~23,400 per thread in this band); a turn holder's samples come ~4x
  denser (sched 1: 26,428 on the turn against ~6,600 wall samples left; sched 7: 47,212 against ~11,840), so turn shares are not
  converted to ms directly.
- **The wait:** main (sched 0) is in `svcArbitrateLock` 21.6 % of its samples; 80.8 % of that is `RtlEnterCriticalSection` <-
  `sub_824E5FB0` (CS 83010AB4, the game's D3D section): **17.5 % of wall time, ~8.7 ms of a 49.5 ms frame**. The rest: the audio
  worker's `GilYield`/`WaitForSingleObject` 7 %, `KeWaitForMultipleObjects` 3 %, `sub_82C9D9C0`'s section 2 %.
- **The holder:** sched 7 (`guest_8244C688`, the render loop `sub_824EB080` that keeps CS 83010AB4 across `sub_824EAD68` and VdSwap:
  runs 22 and 31, gameplay 10's `[CSLONG]`). Off the turn it waits in `VdSwap` <- `gpu_d3d12_present` <- `lswtcs_gil_blocking` (the
  one-frame-in-flight hold until the previous frame is presented): 3,496 samples, **14.9 % of wall time, ~7.4 ms a frame**, with the
  section held. So in handheld most of main's lock wait is the GPU/replay bound reaching it through the game's lock, not CPU work:
  cutting the walk will not raise handheld frames/s; docked is where it can.
- **The walk's CPU (for docked):** sched 1 (`guest_82D1CB50`) spends ~85 % of its turn samples in the walk/record (pm4_extract_ib
  ~20 %, gpu_record_draw_impl ~12, gpu_shm_track 7.8, pack_floats 7.4, memcmp 7.2, memset 7.0, memmove 6.1, fill_fetch_derived 3.8,
  prepare_full 3.5, get_shader 2.8); sched 7 ~1/3 of its turn samples (the rest guest D3D code: sub_82D0D2E0, 82521B58, 82564A58).
  On the turn: sched 7 ~25 ms and sched 1 ~14 ms of a 49.5 ms frame (converted at ~4x, unverified): the turn is ~80 % busy.
- **Call-site lines in sched 1 (`--frame 1`), share of its turn samples:** `put_block`'s reuse compare (`lsw_gpu_frame.h:159`) 5.3 %,
  its copy of a changed block (line 164) 5.7 %, its zero pad (line 166) 1.8 %; the record's zero fill by the value-initialised
  `f.draws.emplace_back()` (`stl_construct.h:110`, kernel_stubs.cpp:7303, 1,760 B a draw) 4.7 %; get_shader's microcode compare
  (`gl_bridge.cc:151`) 1.8 %. Candidates for a docked CPU cut, unpriced.
- **Handheld idea from it:** `LSWTCS_GLPIPE` (two frames in flight on the glthread worker; TCS hardware 2026-10-09: median 39.7 ->
  35.8 ms, p90 unchanged, one frame of input latency the user noticed) was never tried in LOTR. It would let the render thread
  plan frame N+1 while the GPU draws frame N. A latency trade: undecided, after gameplay 16's `[GLSPAN]` says how long the GPU idles.
- Recipe 27.

## Open problem 3 located: Mesa's code-segment resize leaves a 3D bufctx entry on the old segment (4 December 2026, runs 342-348)

- **Diagnostics (`bo_check.cpp`, `LSWTCS_BOSTALE`, off by default):** every BO's creation and deletion (thread, frame-record call
  chain) and every bufctx entry Mesa makes (`nouveau_bufctx_refn`: bin, the BO's generation, chain) are kept. Before libdrm
  takes a bufctx's entries (`nouveau_pushbuf_validate`, `_kick`, `_space`), an entry whose BO was deleted since prints
  `[BOSTALE]`; a deletion while an entry still lists the BO prints `[BOLISTED]`; the second deletion prints `[BOSTALE] second
  delete`; each Mesa code-segment resize prints `[BOTEXT]` (with the window below). `=2` also kicks the pushbuf right after a
  resize drops the old segment. Six new `--wrap`s (bufctx refn/del, pushbuf validate/kick/space/refn); off, each is one flag
  test. Lines also go to `bostale.log` (synchronous): **in the emulator a guest fault loses the async stdout's last lines**
  (run 342: the decisive lines were only in `bostale.log`).
- **The chain (Mesa 20.1 nvc0 and libdrm_nouveau 1.0.1 source, then shown in runs 342, 344, 345 and 347):**
  1. `nvc0_draw_vbo` adds `screen->text` (the shader code segment) to `bufctx_3d` bin 250 (`NVC0_BIND_3D_TEXT`) **before**
     `nvc0_state_validate_3d`; `nouveau_bufctx_refn` takes no reference.
  2. A program upload in that validation finds the segment full: `nvc0_program_upload` evicts every program and
     `nvc0_screen_resize_text_area` makes one twice the size, `PUSH_REFN`s the old one (the pushbuf's reference) and drops the
     screen's. The pushbuf now holds the old segment's last reference; the TEXT entry still names it.
  3. A submit before the end of that validation (a `PUSH_SPACE` in the uploads that follow fills the 512 KB buffer, or a kick)
     runs `pushbuf_flush`, which drops that reference: the old segment is deleted. rpmalloc writes its free-list link (often
     NULL) over offset 0, `device`.
  4. `nvc0_state_validate`'s `nouveau_pushbuf_validate` then takes the TEXT entry: `pushbuf_kref` raises the freed block's
     refcnt 0 -> 1 (no check).
  5. The next submit, on whichever thread (the console's: the render thread's `arena_fence` -> `nvc0_flush`), drops it 1 -> 0:
     `nouveau_bo_del` a second time, `nvAddressSpaceUnmap(&NULL->addr_space)` = the fault at 0x58. With a non-NULL link the
     fault moves to `free(map_addr)` (runs 284/289's `_rpmalloc_deallocate` on a big block: segments are 0.5-4 MB).
  - **Freer:** `pushbuf_flush` (libdrm), dropping the reference the resize's `PUSH_REFN` gave it. **Stale holder:** the 3D
    bufctx's TEXT entry made in `nvc0_draw_vbo` for that same draw. The ownership bug is Mesa's: the resize refreshes the
    pushbuf's reference but not the bin, and the bin owns nothing. Steps 1-4 happen on one thread inside one draw: not a race
    between threads, and not the texture pool.
  - **The console crash (inference, not shown on the console):** gameplay 14 session 1 died during a level load (new shaders:
    the time of a resize); its `crash.log` has the emulator crash's register pattern (x0 0x58, the BO in x21, x19 0) and
    x1 = 0x404260000, the BO's GPU address, 128 KB-aligned as code segments are (`align 0x20000`); the second delete was in the
    render thread's `arena_fence` submit, i.e. "the next submit".
- **Run 342 (bostale1, `play`, `LSWTCS_BOSTALE=2`, default states, pool off): crash at 24 s, the console's signature.**
  `bostale.log`: segment `0x229740b30` (512 KB, made at screen creation) -> replay 487, GL thread, a `glDrawElements`:
  `[BOTEXT]` resize to 1 MB in `nvc0_fragprog_validate` (refcnt 2 before: screen + pushbuf); forced kick; `[BOLISTED]` deleted
  while bufctx `0x229800080` bin 250 lists it (entry made in `nvc0_draw_vbo`); `[BOSTALE] validate` of that bufctx: entry ->
  the segment, refcnt 0, device 0x0; 237 ms later, thread 160024 (the one that made the screen) in another draw's
  vertex-program upload
  (`nve4_p2mf_push_linear` -> `nouveau_pushbuf_space` -> `pushbuf_flush`): `[BOSTALE] second delete`. Ryubing: x0 = 0x58,
  x21 = `0x229740b30`, pc `nvAddressSpaceUnmap` <- `nouveau_bo_del` <- `__wrap_nouveau_bo_ref` <- `pushbuf_flush`.
- **Run 343 (bostale1, `play` 45 s, `LSWTCS_BOSTALE=1`, `LSWTCS_BOPOOL=1`, states `...1i` and `...1ij` every 8 s, the old
  repro's setup): done, level at 172 s, no crash.** Three resizes (replays 424, 628, 2677: 1, 2, 4 MB); each old segment was
  deleted after its draw had reset the TEXT bin (twice by the render thread's `arena_fence` flush, once by an upload in a later
  draw): no `[BOLISTED]`, no stale entry. So the natural window was not hit.
- **Run 344 (bostale2, `play`, `LSWTCS_BOSTALE=2` + `LSWTCS_TEXTKEEP=1`): done, level at 190 s, no crash.** Three forced windows
  (replays 479, 482, 1139; 1, 2, 4 MB), each old segment listed by the TEXT entry and submitted away inside the window
  (`[BOTEXT] window closed: 1 submit`), refcnt 3 before the drop (screen + pushbuf + keep): no `[BOSTALE]`; each kept segment
  released 120 replays later and deleted once, cleanly.
- **Run 345 (bostale2, `play`, `LSWTCS_BOSTALE=2`): crash at 24 s, as run 342.** Replay 494, the same five lines (entry made in
  `nvc0_draw_vbo`, `[BOLISTED]` bin 250, `[BOSTALE] validate` refcnt 0 device 0x0, window closed with 1 submit); the second
  delete 2.9 ms after the stale validate, in a later draw's `nve4_set_tex_handles` -> `nouveau_pushbuf_space` ->
  `pushbuf_flush`. Ryubing: x0 = 0x58, x21 = the old segment. **Forced window: 2 of 2 crash without the keep, 0 of 3 windows
  (one run) with it.**
- **Run 346 (bostale2, `play`, `LSWTCS_BOSTALE=1`, default states, pool off: the console's setup): done, level at 191 s.** Three
  resizes (replays 493, 727, 1154: 1, 2, 4 MB), each old segment listed by the TEXT entry; the natural window (resize to the
  validate that takes the entry) wrote **14,356, 14,712 and 9,548 bytes** with **65, 110 and 18 KB** left in the 512 KB command
  buffer: no submit inside, so no crash. The third came within 9 KB of it.
- **Why it is rare (estimate, not shown):** 3-4 resizes a session (512 KB -> 1, 2, 4, then 8 MB; after that only eviction), each
  with a ~10-15 KB window that crashes only if the buffer fills (or a kick comes) inside it: a few percent a resize if where the
  buffer stands is spread evenly, so roughly 5-15 % of sessions, against 2 of ~15 console sessions seen. A freed block reused
  before the next submit hides it (the new owner then loses its buffer early instead: a later, different fault). Why the pool
  and states j/x made it likelier in runs 282-289 is not known (timing of the load's uploads is a guess).
- **Fix proposals (none in the default):**
  1. **Mesa (TCS's `switch/mesa/*_edits.py`, the proper fix):** in `nvc0_program_upload`, right after a successful
     `nvc0_screen_resize_text_area` + `nvc0_program_library_upload`: `nouveau_bufctx_reset(nvc0->bufctx_3d,
     NVC0_BIND_3D_TEXT); BCTX_REFN_bo(nvc0->bufctx_3d, 3D_TEXT, NV_VRAM_DOMAIN(&screen->base) | NOUVEAU_BO_RD, screen->text);`
     and the same for `bufctx_cp`/`CP_TEXT` when `screen->compute` (whether the compute bin is ever filled here: not checked).
     Upstream Mesa's current code: not checked (gitlab refused the fetch).
  2. **This repo, no Mesa change: `LSWTCS_TEXTKEEP=1`** (built, off by default): one extra reference on each replaced segment,
     dropped 120 replays later; costs the old segment's 0.5-4 MB for those replays, once per resize. Emulator: no crash in 3
     forced windows (run 344). The console has not run it. Turning it on by default is still undecided (it is a crash fix, not a
     measured speed change); TCS has the same Mesa and the same crash (its `known-issues.md`).
- **bostale3 (the committed source):** the wraps' off path is now a flag load and a tail call (the work moved to cold functions;
  bostale2's `__wrap_nouveau_bufctx_refn`, called for every bufctx entry, set up a 4.3 KB frame even when off).
  - **Run 347 (`play`, `LSWTCS_BOSTALE=2`): crash at 27 s, the other signature.** Replay 507, the same chain, but this time the
    freed block's free-list link was not NULL (`[BOSTALE] validate`: refcnt 0, device `0x2297415e0`), and the second delete
    (an upload later in the same draw: `nve4_p2mf_push_linear` -> `nouveau_pushbuf_space` -> `pushbuf_flush`) got past
    `nvAddressSpaceUnmap` and faulted in `_rpmalloc_deallocate` <- `nouveau_bo_del` (`free(map_addr)`): **runs 284/289's
    signature. Both crash forms in this project's history are this one double free.** Forced windows: 3 of 3 crash without
    the keep.
  - **Run 348 (`boot`, no switch): done, no `[BOSTALE]`/`[BOTEXT]` line, no `bostale.log`:** the off path stays silent.
- **Not done:** no console run with either switch; the natural crash itself was not caught with the diagnostics on (0 of 6
  natural windows in runs 343 and 346 had a submit inside).
- Archived: `private/runs/run342-build219bostale` ... `run348-build219bostale` (LZX; ELF hardlinks
  `private/console/keep/lotr-build219-bostale1.elf` for 342-343, `-bostale2.elf` for 344-346, `-bostale3.elf` for 347-348).
  These builds are build 219's objects with only `bo_check.cpp` recompiled and the six wraps added (linked by hand from
  `build/switch`).

## Build 221: open problem 3's branch merged; gameplay 16 restaged with 221p and LSWTCS_TEXTKEEP=1 (4 December 2026, run 351)

- **Merged: the side session's branch** (`claude/elated-knuth-be1637`, commit 2e0a917): merged into main (merge 33b36d8;
  conflicts only in docs: its recipe stays 26, the lock-wait recipe became 27). Code: `bo_check.cpp` (LSWTCS_BOSTALE diagnostics,
  LSWTCS_TEXTKEEP candidate fix; both off by default) and six more libdrm wraps in CMakeLists.txt.
- **Gameplay 16's profile turns `LSWTCS_TEXTKEEP=1` on** (the code default stays off until the console agrees: no crash over
  several sessions). Everything else in gameplay 16 is unchanged.
- **Run 351 (build 221, `quick_test.py play --secs 45`, TEXTKEEP=1, states 1i37/1i375 every 8 s):** `[BOSTALE] armed: mode 4`, to
  the level at 166 s, script done at 218.9 s, 0 crash lines, 0 GL errors; `[ARENACOPY]` 0.01-0.07 ms a replay.
- **PGO build 221p** (NACP 0.0.1-r221p; ELFs `keep/lotr-build221p-r221p.elf`, `keep/lotr-build221-emu.elf`); staged with
  `stage-pgo221.json`: lotr.nro a52a4b95... (58,026,181 B), env.txt eca2cc14... (12,395 B). The 220p read-me is kept as
  `keep/LEIA-ME-gameplay16-220p.md`.

## Console gameplay 16 (221p, handheld, still view) analysed; 5 in the default (source, build 222 not built); gameplay 17 = docked with the same files (4 December 2026)

- **Session:** one, handheld, 656 s, no crash, `[BOSTALE] armed: mode 4` (TEXTKEEP on): one clean session for open problem 3's
  fix (2 crashes in ~15 sessions before; one session shows nothing alone). The script stopped at 214.7 s (line 31 of 32: "a button
  was pressed"); the still view follows. Archived as `private/runs/console-gameplay16-build221p`.
- **A/B (`ab_windows.py --mode handheld --skip-gaps 1.0 --base ...1i37`):** from the script's end (216 s): 1i37 19.72 (n 8),
  **1i375 +0.9 % (90 %: -2.9 to +4.6)**, 1i3754 +1.5 % (-0.6 to +3.6), not shown. The early windows were not load-matched: the
  capture's freeze and the gaps after it dropped two of 1i37's first windows and none of 5's, while 5's first windows ran 17.7 and
  18.9 frames/s. **From 300 s (every state's windows clean): 1i375 +2.7 % (+1.1 to +4.3), 1i3754 +2.2 % (+0.4 to +4.1), shown.**
- **Mechanism (`[GLSPAN]`, `[GLPROF]`, medians per 60 frames from the script's end, the first two stamps after a switch skipped):**
  GPU swap-to-swap 48.5 ms (1i37) / 46.6 (1i375) / 46.4 (1i3754); draws..present 43.7 / 44.0 / 44.0; **idle gap 3.2 / 0.5 / 0.0
  ms** (p90 13.6 / 11.4 / 11.2); render thread's upload 3.85 / 0.19 / 0.14 ms, plan 6.5-6.8 in all; `[ARENACOPY]` wait 0.08-0.12 ms;
  `[GLGPU]` p50 42.7 ms in all three; gpu_load 74.8 / 86.7 / 77.0 %. So 5 removes most of the GPU's wait between frames, and the
  handheld GPU is now busy ~44 ms of a ~46.5 ms frame: further handheld gains need less GPU work (or a higher GPU clock).
- **`[THREADCPU]` (ms a replay, 1i375 / 1i37):** render 25.9 / 29.4 (the copy moved to the helper), main 38.1 / 38.5, sched 7 25.6
  / 25.3, sched 1 13.1 / 13.4, XAudio guest thread 11.9 / 12.3, mesa_worker 15.3 / 15.0. Sched 7 and sched 1 match the estimate
  from gameplay 15's hwprof (~25 and ~14 ms with the ~4x turn-sample density): the turn is ~39 ms busy of a ~49 ms frame.
- **Picture:** 1i375's capture (replay 5776) right: whole scene, HUD, bottom rows sharp. Capture 9535 (taken as 1i37 handed over
  to 1i3754) shows the old stretched triangles (large dark wedges from the upper middle; open visual problem, VS 949E25BE, progress
  log "Visual 1"); `[VFBOUNDS]` still finds draws past their fetch size in 7 of 43 sampled frames. "Blur triangles" seen in
  many frames and shadows changing size during the session (comment, no frames kept); not caused by this build as far as the
  captures show (the triangles predate 5 and TEXTKEEP); the shadow size is not looked at yet.
- **Build 222 (source only):** 5 in the default (`MPSHBIkwregdqnbmyz1i375`, measurement in the comment; `LSWTCS_ABSTATES=
  MPSHBIkwregdqnbmyz1i37` turns it off). Not built: gameplay 17 lists its states explicitly, so 221p tests the same thing.
- **Gameplay 17 (staged as a read-me only):** the same card files (221p, env.txt eca2cc14...), docked this time (never measured):
  1i375 against 1i37 and 1i3754 there; an optional handheld session for 5's second measure and the crash fix.
- Recipe 28.

## Build 223: A1 (static internal resolution scale) and C1 (main-thread frame timers); gameplay 18 staged (4-5 December 2026, runs 352-357)

Next: handheld only, no docked run that day (docs/08's first steps, handheld only; no GPU clock above 460.8 MHz).
Build 223 is also the first built with `5` in the default (build 222 was source only).

- **A1, the internal resolution scale (gl_rt.inc, gl_backend.cpp):** every scene texture (EDRAM render targets, resolve targets,
  stitched composites, sized views, spare storages) is created at `g_res_sn`/16 of each side (`HostTex::sn`; `sw()`/`sh()` the
  storage). Everything else stays in guest pixels: the plan, tile rows (512/208/720), resolve rectangles, the stitch regions, the
  depth restore's rows. Guest edges become storage edges only at the GL calls (`sc_map`: round to nearest, exact on 8-aligned
  edges for k/8 scales): viewport, scissor, clears, resolve blits (`blit()`; a copy between textures at different scales is a
  nearest scaled blit), the hand-over's sample-height views, the depth restore, the CPU resolve path, polygon offset units. The
  present scales the storage up to 1280x720 (GL_LINEAR). Shaders are unchanged: the translated pixel shaders sample with
  normalized coordinates, and `gl_FragCoord` appears only in the alpha-to-mask dither (all saved programs of gameplays 11, 13, 14).
  - States `8` (14/16: 1120x630), `6` (12/16: 960x540), `9` (10/16: 800x450); `LSWTCS_RESSCALE=0.5..1.0` (rounded to sixteenths)
    when no state sets it. A change between frames copies every scene texture into storage at the new scale (`scene_rescale`,
    nearest; `[RESSCALE]` line with counts and ms) so content the game drew once survives.
  - Captures and dumps read the storage and scale it up on the CPU (`read_rgba8_shown`), saved at the guest size.
  - Not scaled: textures the game uploads, the front buffer's HUD path is the same scene target (so the HUD is scaled too).
  - Run 352 (`picture`, `LSWTCS_RESSCALE=0.75`): **invalid**, a side session's emulator run started beside it: `[SAVEFS] native
    save mount ... failed: 0xE02`, the game waited at boot (docs/05: one emulator run at a time).
  - Run 353 (same, alone): level at 197 s, done, 0 crash lines, 0 GL errors; `[RESSCALE] replay 0: scene targets at 12/16`,
    every target `1280x2048 (storage 960x1536)`. The composite's dump was the emulator's 320-column crop: the first
    `read_rgba8_shown` scaled up with a GPU blit before reading, and Ryubing's blits of a render target read a stale, cropped
    picture (open problem 2). Fixed: read the storage, scale on the CPU.
  - Run 354 (same, the CPU scale-up; build 223b): level at 171 s, done, 0 crash lines. **The shot (`shot_6842.png`) is the whole
    level picture at 75 %, HUD in place**: the first emulator shot without the 320-column crop, since the read no longer goes
    through a GPU-side blit. The composite's own dump came back all zero and the later dumps each looked like the one before:
    Mesa glthread's late read (run 206); the scaled read now reads twice after a finish, as the CPU resolve path does.
  - Run 355 (build 223c, `play --secs 60`, states 1i375 / 1i3756 / 1i3759 every 8 s, `LSWTCS_TICKPROF=1`): level at 169 s, done
    at 239.6 s, 0 crash lines, 0 GL errors; sound 41,255 buffers, `[XAWAIT]` 8 waits past 16 ms (longest 398 ms). 29 scale changes
    (full, 12/16, 10/16 in turn), no "blit skipped"; each copied up to 21 render targets, 34 resolve targets, 7 composites and 15
    views, **38-161 ms of CPU (median 63) in the emulator**, up to 288 MB of scene textures at full size (162 at 12/16, 112 at 10/16).
    So a change is a hitch (console time not measured); fine for 15 s A/B windows, too slow for an adaptive controller that
    changes often (A2 keeps the targets of each level instead, or changes rarely).
  - The old and new storages of a change both stay held until the GPU is past the copies (nouveau frees deleted textures after
    their fence), up to 288 + 162 MB, while gameplay 16's console heap had 225-336 MB free in the level (`[HEAP]`, top block
    93-232 MB): the rescale now waits for the GPU (glFinish) after every 64 MB of new storage, so a change holds at most ~64 MB
    beyond the larger of the two footprints. The full-size footprint itself is the default's (gameplay 16 ran with it).
  - Run 356 (build 223d, `play --secs 45`, states 1i375 / 1i3758 / 1i3759 every 8 s, TICKPROF): level at 169 s, done at 222.1 s,
    0 crash lines, 0 GL errors; scale changes now 47-365 ms of CPU in the emulator (the glFinish waits); 1120x630 drawn for state
    8. One `[XAWAIT]` of 4,203 ms in the menus at boot (only 28 MB of targets then; long boot waits seen before, e.g. 2,339 ms in run
    330), the rest under 150 ms.
- **C1, the main thread's time by subsystem:** hwprof cannot give it: its chains keep 8 frames and reach the tick (sub_825070B8) in
  only 2.7 % of the main thread's samples in gameplay 15 (`tools/hwprof_inclusive.py`). So a root function and its callees three
  levels down (`tools/tick_prof_fns.txt`, listed with `tools/tick_tree.py` from the generated code) carry timers in their
  `lotr_fn_counts.inc` wrappers (`tools/gen_fn_counts.py --timed`; a listed function hooked elsewhere keeps its id and is timed
  in its hook, as the final root is). The root went up twice (below); the final one is sub_8277D1D8. `LSWTCS_TICKPROF=1`
  (`lotr_tick_prof.inc`): per edge caller > callee as calls nest at run time, wall ms a tick and calls a tick (thread CPU ms at the
  first level); `[TICKPROF]` every 10 s and at each A/B state change, with the state's tag and the share of the window's wall
  time spent inside the root. Off, a timed wrapper costs one load and branch more than before.
  - Run 355 (root the tick sub_825070B8): works, but in the level the tick took 6-16 ms a frame of wall time, ~2/3 of it in
    824E5FB0 (the D3D lock wait, recipe 27) and 824EB288 > 82CFC408 (sleep-polls for the render thread); ~30 % of the main thread's
    wall time. One edge printed a CPU time of 7e10 ms: 82CFC408's sleep-poll read a lower thread CPU time on the way out (now
    counted as 0).
  - Run 356 (root the update sub_824662C8, 202 timed): the same picture: the update is the tick plus ~0.3 ms. Console hwprof of
    gameplay 16 (inclusive share of guest functions in main's chains): 8277D1D8 (the update's caller, through a pointer once a
    frame, already hooked for `[LOTRSTATE]`) 7.3 %, and most of main's samples sit in 8276xxxx-8281xxxx functions it reaches
    (82769148 7.9 %, 82762898 5.6 %, 82779C78 5.3 %, ...), not under the update.
  - Build 223e: root sub_8277D1D8 (timed in its hook; 240 listed, 230 wrapped, three levels down).
  - Run 357 (build 223e = the console build's code, `play --secs 45`, states 1i375 / 1i3756 / 1i3759, TICKPROF): level at 194 s,
    done at 247.9 s, 0 crash lines, 0 GL errors; one `[XAWAIT]` of 3,063 ms during the level's load (load episode 30, 12 s of
    file reads), the rest under 140 ms. **The root covers 98-102 % of each window's wall time.** In the level (emulator, the
    scripted moves, windows 27-32): ~29-38 ms a frame, CPU ~23-27 ms; 82769148 12.8-15.9 ms (CPU 11.2-14.3), 82496408 > 82495BA8
    10.5-12.3 ms (CPU 10.1-11.8), the update 824662C8 5.3-11.2 ms (CPU 1.3-1.9; the rest is the tick's lock wait 824E5FB0 2-6 ms
    and 824EB288's sleep-poll ~1.4 ms), 82555DD0 ~1 ms. Below 82769148 and 82495BA8 almost nothing is timed: their work is
    reached through function pointers, which `tools/tick_tree.py` (direct calls only) does not see. Emulator ms are not console
    ms; the console's split comes from gameplay 18.
  - Side finding: the counting wrappers of `lotr_fn_counts.inc` (9,185 game functions now, 82480000-82640000 and
    82CA8000-82CAE000) are always compiled in, and each call pays the wrapper and its live check even with counting off: a
    candidate CPU cut (a build without them, compared by ns per guest call across sessions; not A/B-able in one session).
- **Emulator collisions:** every run uses the main checkout's emulated card (env.txt, logs, save), side sessions included; docs/05
  now says so, with the check to make first.
- **PGO build 223p** (`build/switch-pgo3`, NACP 0.0.1-r223p, the old profile; ELFs `keep/lotr-build223p-r223p.elf`, emulator
  `keep/lotr-build223-emu.elf`, and 223a-223d for runs 353-356); staged with `stage-pgo223.json`: lotr.nro 2ec3dd28...
  (58,218,693 B), env.txt 63fa98db... (13,568 B). Gameplay 18 (`private/console/LEIA-ME.md`; gameplay 17's read-me kept as
  `keep/LEIA-ME-gameplay17.md`): handheld, 4-core forwarder, 12 min; states 1i375 / 1i3758 / 1i3756 / 1i3759 every 15 s, one
  capture of each, `[GLSPAN]` on, `LSWTCS_TICKPROF=1`, TEXTKEEP on. Gameplay 17 (docked, 221p) was not run; docked stays unmeasured.
- Recipe 29; docs/04 (three mistakes), docs/05 (one emulator at a time), docs/08 (A1, A2's memory, C1).

## Console gameplay 18 analysed (build 223p, handheld): A1's GPU gain is real, the frame then waits on the main thread; the black band at 7/8 and 5/8 (build 224a) (5 December 2026, runs 365-370)

Logs: gameplay 18. Archive `private/runs/console-gameplay18-build223p` (ELF hardlink, LZX).

- **The session:** handheld only (one `# mode` line), 4-core forwarder. The script ended at 194.3 s on "a button was pressed on
  the pad" (the level already loaded), so the still view ran from there. The log stops at 500.5 s (~8.3 min of the asked 12),
  right after the 31st scale change (full to 3/4 at replay 11201, a 297 ms hitch) with `[LOTR*]` lines still coming and no
  `crash.log` brought: whether the game was closed there or froze is unknown (asked). States 1i375 / 1i3758 / 1i3756 / 1i3759
  every 15 s; tags 1 / 2 / 3 / 4.
- **Scale changes:** 31, in the level 160-276 ms of CPU each (median 224; emulator 38-365), hitches of 202-~340 ms (median 309);
  scene textures 295 MB at full size, 169 at 3/4, 119 at 5/8 (the same footprints as the emulator's runs).
- **Frames/s per scale (`ab_windows.py`, frames with 1900+ draws):**

  | From | full (1i375) | 7/8 (1i3758) | 3/4 (1i3756) | 5/8 (1i3759) |
  |---|---|---|---|---|
  | script's end (195 s), n windows | 19.88 (5) | 20.76 (4): +4.4 %, 90 % +0.8 to +7.9 | 21.02 (4): +5.7 %, +1.7 to +9.7 | 20.64 (3): +3.8 %, -10.9 to +18.5 |
  | 300 s (recipe 28) | 19.69 (4) | 20.53 (3): +4.3 %, +0.9 to +7.6 | 20.79 (4): +5.6 %, +1.5 to +9.7 | 21.86 (2): +11.0 %, +7.5 to +14.5 |

  7/8 and 3/4 shown from both starts (+4-6 %); 5/8 not shown from the script's end (one slow window right after the script).
- **GPU per scale (`[GLSPAN]` p50, medians from the script's end):** draws..present 43.1 ms (full), 36.2 (7/8), 30.6 (3/4), 26.0
  (5/8), on the plan's estimates (38 / 31 / 27, docs/08). The idle gap grows 2.3 -> 9.8 / 14.5 / 20.2 ms while swap-to-swap stays
  47.0-49.3 ms: **once the scene is smaller the GPU waits and the frame is held by the CPU.**
- **CPU per scale (`[THREADCPU]` medians, ms a replay):** main 43.4 / 41.7 / 41.2 / 40.8, the turn's sched 7 26.0 / 25.2 / 24.6 /
  24.4, sched 1 13.3 / 13.2 / 12.6 / 12.3, render 26.9 / 26.5 / 25.6 / 26.8, mesa_worker 15.3 / 14.8 / 14.5 / 14.3 (full / 7/8 / 3/4
  / 5/8). Gameplay 16's main was 40.4 at full (1i375) with ~275 k guest calls a replay, gameplay 18's 43.4 with ~280 k: ~+5 % ns
  per guest call, maybe the timers' cost (cross-session, inside the ±10 % noise: not shown).
- **Main thread's frame (`[TICKPROF]`, windows of 4.5+ s from the script's end, medians):** the root covers 100 % of the wall
  time. Full: 51.8 ms a frame (CPU 43.2); 7/8 49.2 (41.7); 3/4 48.2 (41.0); 5/8 52.4 (40.9). First level, full scale: **82769148
  22.2 ms (CPU 20.6), 82496408 > 82495BA8 21.0 (CPU 20.5)**, the update 824662C8 8.2 (CPU 2.0; the rest is the tick's D3D lock
  wait 824E5FB0 ~1.9-2.6 and 824EB288's sleep-poll ~1.4), 82555DD0 ~1.7, 82462CC8 ~1.0; the same split at every scale. So main's
  CPU is ~48 % 82769148 and ~47 % 82495BA8, and its wall a frame (48-52 ms) is the frame's limit now.
- **What 82769148 and 82495BA8 call (console hwprof, the whole session, frames below them in main's 8-frame chains):** 82769148
  -> 82812FF8 (25 % of its samples; > 82812F58 > 82812ED0 > 828123A0), 825F6540 (20 %), 8260F198 (10 %), 826255C8 (7.5 %),
  82BE8018 (6.5 %), 82B5B4C8, 8274E100, ...; 82495BA8 -> 82762BD8 (83 %; > 82762898 > 8273B658 > 8249A8E8, 824A4AA0). The chains
  are 8 frames deep, so these two show only 14.8 % and 5.7 % of main's samples (the timers say ~95 %): the next timer roots, not
  shares.
- **Memory:** `[HEAP]` free 278-421 MB in the level, but at replays 5700-5850 (3/4, right after a change from full) the top
  block was 2 MB (free 244-280 MB, all inside the heap), and **one `GL_OUT_OF_MEMORY` (0x505)** was read after the change at
  replay 5658, then 0x506 (invalid framebuffer operation) in the 3/4 and 5/8 captures' `[GLSHOT]` lines: a scene texture's
  storage failed to allocate in a fragmented heap (which one is not logged). The pictures still looked whole. Scale changes
  fragment the heap; an adaptive scale (A2) must not reallocate (docs/08).
- **The captures (sent for review with a full-scale one from gameplay 16; the full-scale captures of this session, 5624/5625,
  fell on a frame with the old stretched triangles):** 7/8, 3/4 and 5/8 whole, HUD in place, softer as the scale drops. **At 7/8
  and 5/8 a black band at the bottom: guest rows ~711-719 at 7/8, ~708-719 at 5/8 (about 7 storage rows each), none at 3/4 or
  full**, already in the composite 1B9B267C's output.
  - Cause: A1 scaled the guest viewport's origin and size as floats and truncated them, while the scissor and every texture's
    storage use `sc_map` (nearest). The quarter-size passes (320x180 viewport, resolves of 320x184) drew 157 rows at 7/8 (157.5)
    and 112 at 5/8 (112.5) into storage of 158 and 113 (sized views of `sc_map(180)` rows): the undrawn last row kept the clear
    colour, and the depth-of-field input (0E99D000 > 0EDD5000) and the bloom (0E691000) carried it into the composite. At 3/4,
    180 x 3/4 = 135 exactly; the 90/45/22-row bloom levels do lose a row there too, unseen in additive bloom.
  - **Build 224a:** the viewport's edges rounded as `sc_map` rounds them (`gl_backend.cpp` apply_state); `LSWTCS_RESVPTRUNC=1`
    is the old truncation (diagnostic).
  - Emulator, `picture` at `LSWTCS_RESSCALE=0.875` (build 224a, `keep/lotr-build224a-emu.elf`; the composite's dump read by
    `tools/edge_rows.py`):
    - Run 365 (`LSWTCS_RESVPTRUNC=1`, the old truncation): level at 192 s, done, 0 crash lines; the composite whole, its last ~15
      rows darken to 0 (mean 23 -> 0): the band, in the emulator's CPU-resolve path too.
    - Run 366 (the fix, the quick profile without TEXTKEEP): exited at 131 s in the menus with open problem 3's signature
      (`nvAddressSpaceUnmap` <- `nouveau_bo_del` <- `pushbuf_flush` <- `arena_fence`, addr2line): not this change.
      `profiles/lotr-quick.env` now sets `LSWTCS_TEXTKEEP=1`, as the console's profile does since gameplay 16.
    - Runs 367 (the fix, TEXTKEEP on), 368 (the fix, TEXTKEEP off) and 369 (the old truncation again): the composite's dump was
      noise (vertical stripes; mean neighbour difference 10 against 0.6-0.9 for whole pictures) in all three, the old mode
      included: the CPU copies were not redone yet after 30 s (~36 frames) of `resolvecpu` (docs/05), not the change.
    - Run 370 (the fix, `--warm 60`): level at 192 s, done, 0 crash lines; **the composite whole, its last 30 rows flat (41-44, no
      dark row)**. The picture is also brighter overall than run 365's (mean 36 against 22): the longer warm-up (the exposure
      adapting) or the chain's black rows feeding the average; not separated. The console has to confirm (next session).
- **Also:** `tools/span_states.py`, `tools/tick_states.py`, `tools/edge_rows.py` (recipe 30); `quick_test.py picture` waits 60 s
  of CPU copies by default (was 30; docs/05); docs/04 (two mistakes), docs/08 (A1 measured, A2 without reallocation, C1's
  console split and next timers, the order). Side session `locate-the-stretched-blu` used runs 360-364; this session 365-370.
- **Asked:** the lowest acceptable scale (captures in `private/console/gameplay18-capturas/`), and whether gameplay 18
  was closed at ~8.3 min or froze.

## Build 224: the main-thread timers as a calling-context tree, eight levels deep (5 December 2026, run 379; the side session used runs 371-378)

- **Why:** gameplay 18 put ~95 % of the main thread's ~42 ms of CPU a frame in 82769148 and 82495BA8, whose work is reached
  through function pointers; hwprof's 8-frame chains reach 82769148 in only 14.8 % of main's samples and 82495BA8 in 5.7 %.
- **The timers (`lotr_tick_prof.inc`, C1 of docs/08):**
  - a calling-context tree instead of build 223's dense caller x callee table: a timed call adds its wall time to the node for
    its exact path of timed callers (parent node, function id) in an 8192-node hash table; seven timed levels below the root
    (was three); build 223's edge model merged a function's time across all its callers;
  - memory ~0.75 MB with the report's copies, against ~4.5 MB of .bss in build 223 (the table and its two copies, taken from the
    heap the game and GL share; gameplay 18 had one `GL_OUT_OF_MEMORY`);
  - cheaper per call: gameplay 18's hwprof put `tickprof::leave` at 1.37 % of the main thread's samples and the thread-local
    reads behind the timers (`__aarch64_read_tp`) at 0.68 %. The thread is now recognised by its guest context (the wrappers'
    `ctx`), the stack is a plain global, time is `cntpct_el0` read inline;
  - the list (`tools/tick_prof_fns.txt`): the 240 functions of build 223 plus 320 guest functions holding >= 0.2 % of the main
    thread's console samples in gameplay 18 (inclusive, counted once a sample, as far as the chains reach), which include the
    22 indirect targets of the two; 550 wrappers (10 hooked elsewhere);
  - `[TICKPROF]` lines: the header adds timed calls a tick and nodes; first-level nodes keep their format plus `self` (wall time
    outside timed callees); deeper nodes print one line each with their path (`d<depth> A>B>C ms (xcalls) self ms`), 0.2 ms a
    tick or more. `tools/tick_paths.py` folds the windows into a median tree per state and lists the paths with the most self time;
  - **A/B letter `V`** turns them on for some states only (LSWTCS_TICKPROF=1 still turns them on everywhere). Switching off
    mid-tick is safe: `leave` runs for every call `enter` opened.
- **free_report:** the clock is read once every 256 calls a thread makes, not at every FREE stub a candidate thread enters
  (`free_switch`, `free_report` and the clock reads under them were ~1.3 % of main's console samples in gameplay 18).
  `LSWTCS_FREEREPORT_EVERY=1` = before. Too small to show in a console A/B.
- **Read on the way (gameplay 18's hwprof):** `free_report` looked like 6.9 % of main inclusive, but most of those chains put a
  guest function *under* `steady_clock::now`: stale return addresses left in stack slots by earlier calls, picked up by the
  stack scan. Self time is the trustworthy number there (recipe 31). Main's lock wait (`svcArbitrateLock` self) per state:
  17.1 % full, 18.7 % 7/8, 16.7 % 3/4, 9.1 % 5/8: the D3D lock wait did not shrink at 7/8 and 3/4 although the GPU did, so it
  follows something besides the GPU there (the turn or the render thread: not separated).
- **Emulator, run 379 (build 224 emulator, `play --secs 120`, states `...1i375` and `...1i375V` every 10 s):** level at 202 s,
  script done at 354 s, 0 crash lines, sound on. 26 `[TICKPROF]` windows, only in `V` windows but for a few ticks in the window
  after each switch-off (`--min-ticks 30` in `tick_paths.py` and `tick_states.py` leaves them out). In the level: 21,600 timed
  calls a tick, up to 1,861 of 8,192 nodes, 0 calls lost; root 29.4 ms a tick, CPU 25.4 (emulator). The tree (emulator ms, not the
  console's):
  - 82769148 14.0 ms (CPU 12.9): 82812FF8 3.7 (> 82812F58 > 82812ED0 > 828123A0 3.0: 827F5160 x1,522 a tick 1.6, 823E4E28 x985
    0.6), 8260F198 2.6 (> 827DA3C8 x7 > ... > 825BB188), 825F6540 2.4 (> 827E09D8 > 827D6318 > 828C9288), 826255C8 0.8, 82BE8018
    0.7, 827AF7C0 0.7, 82B5B4C8 0.6; its own code 0.8;
  - 82496408 > 82495BA8 11.0 ms (CPU 10.8): 82762BD8 > 82762898 9.8: **82812DF8 > 828126A8 > 82811780 4.0 ms self in one call a
    tick** (a walk of a linked list, `next` at +4: a test 827EF130, a plane distance, a test 827FE168, then 828110C0 for the
    ones that pass; 827FE168 and 828110C0 are timed and stay under 0.2 ms a tick there, so the time is the walk itself and the
    untimed 827EF130: a long list, not yet counted), 825D7130 > 827D0C78 x7 > 825C2D40 2.3 self, 8273B658 2.2
    (x308 824C9B30 and 8249A8E8);
  - the update 824662C8 3.6 ms wall, 1.3 CPU (the sleep-poll 82CFC408 1.4, the D3D lock 824E5FB0 0.6).
- **Gameplay 19 staged (224p, handheld):** `...1i375`, `...1i375V`, `...1i3758` and `...1i3759` (captures at 7/8 and 5/8 for the
  band fix), every 15 s, `LSWTCS_TICKPROF=0`. NRO sha256 f436f45c...d1f2 (58,517,701 bytes), ELF kept as
  `private/console/keep/lotr-build224p-r224p.elf`; the emulator build's as `keep/lotr-build224-emu.elf`. Read-me in Portuguese:
  `private/console/LEIA-ME.md` (gameplay 18's in `keep/LEIA-ME-gameplay18.md`).

## Stretched triangles: the draw ran a VS slot D3D re-patched after its IM_LOAD; the 360 runs the IM_LOAD's copy (side session, 4-5 December 2026, runs 360-364, 371-378)

Side session on branch `claude/kind-elbakyan-871bfa`; run numbers 360+ to stay clear of the main session's. Test NROs relinked
in `build/vsstale/` from build/switch's objects with only kernel_stubs.o from the branch (runs 360-361 also gl_bridge.o). From
run 363 on, build/switch held the main session's build-223 work in progress (gl_backend.o / gl_rt: `[GLRT] new ... (storage
...)` lines); the census below is all kernel_stubs code. Emulator `quick_test.py play --secs 60` with `LSWTCS_VFBOUNDS_EVERY=1`.

- **Not the CPU memexport copy.** `lotr_memexport_cpu` against run 195's disassembly of shader 91708C9D: export 1's eM0-eM3 are
  the fetches at word offsets 0, 2, 4, 6 (r8, r7, r6, r5), export 2's are 8, 10, 12, 14; `.yxwz` is the halves swap; 8in32 fetch
  and 8in16 export (c0.z 0x4B021A01: endian 1, format 26, unsigned integer) make a byte copy; element = mantissa of
  (i - c1.x) x c255.w + 2^23, plus c255.z for export 2. Byte for byte the same.
- **Not the translation's stride.** 949E25BE's GLSL (gameplay 16 `capglsl`) fetches `index x 8` words from slot 95: position
  (words 0-1, 16_16_16_16_FLOAT), normal (2), bone indices (6), weights (7). Words 6-7 need a vertex of 32 bytes or more, so no
  16-byte form of this shader exists: the 16-byte buffers belong to another shader's stream.
- **The buffers fit another stride exactly** (`tools/vfbounds_strides.py`, new; recipe 32, numbered 30 on the branch). Gameplay 16: every over-reading
  draw's fetch size is (max index + 1) x 16 bytes (949E25BE: 320, 672, 1,024, 1,632, 1,936; C71A71AC 5,232 = 327 x 16;
  65A304F4, stride 7 words, 6,144 = 384 x 16). Index buffer and vertex buffer agree; only the VS does not.
- **Not the shader memos** (`[VSSTALE]`, new, `LSWTCS_VSSTALE=1`: each draw's VS bytes hashed at record time against the
  translation used). Run 360: 0 of 8,760,816 draws differed.
- **One VS slot, several patches.** Run 360 (`[VFBOUNDS]` now prints the VS address): over-reads in 87 of 5,628 frames. The
  address 840433A0 came as 4 microcodes (2AE05593 6 words, 118E3B04 7, 39277F0A 10, F67EE481 11), and the over-reading draws'
  buffers fit another patch's stride exactly: F67EE481 (11 words) 112 draws from 22,920 = 955 x 24 bytes and 4 from 40-byte
  buffers; 39277F0A (10) from 24-, 28- and 32-byte buffers; 118E3B04 (7) from 12,552 = 523 x 24; 7D9AD1A1 (8, at 840E81E0)
  from 2,280 = 95 x 24. Run 362 shows gameplay 16's 949E25BE in the emulator too (slot 84052960, 1,632 = 102 x 16).
  LOTR's D3D patches vfetch strides into 416-byte VS slots in place (`sub_82D20D20`, patcher `sub_82D20218`) once
  `(put - slot fence) >= (put - GET)`, GET = `*[dev+11024]`, put = `[dev+11036]` (ppc_recomp.193.cpp); when the slot is busy it
  patches an inline copy instead (`sub_82D20B18`, into the command buffer).
- **The BlockOnFence hook lied about GET, but that is not the wedges.** `sub_82D0E980` returns at once for fence 0 (`cmplwi
  cr6,r4,0; beq` to its epilogue). Our hook (lotr_game_hooks.inc, since run 66) turned fence 0 into put and stored GET = put, and
  for the open fence (fence = put) stored GET = put before the function's own kick (`sub_82D0FDC0`), so the function returned
  without kicking. `[SLOTPATCH]` (new, `LSWTCS_SLOTPATCH=1`, a hook of `sub_82D20D20`) counts in-place patches and EARLY ones
  (slot fence newer than the last GET the walk itself wrote; D3D ends each segment with a write of its fence to GET):
  | Run | Setting | Hook's GET = put stores | In-place patches | EARLY | Frames with over-reads |
  |---|---|---|---|---|---|
  | 360 | old model | (not counted) | - | - | 87 of 5,628 |
  | 361 | `LSWTCS_LOTR_FENCE0=1` (fence 0 only; renamed) | 3 (open fence) | - | - | 200 of 6,134 |
  | 362 | old model | 5,089 (5,052 fence 0) | 27,991 | 72 (67 with fence = put) | 439 of 6,000 |
  | 363 | `LSWTCS_LOTR_HONESTGET=1` | 0 (3 open fences kicked by the hook) | 30,521 | 0 | 200 of 5,129 |
  Run 362's early patches: slot fence = put = GET, GET written by the hook, the walk's own last GET one segment behind; D3D
  patched the same slot again and again inside the segment it was still recording. `LSWTCS_LOTR_HONESTGET=1` (off by default):
  fence 0 leaves GET alone; an open fence is kicked first, as the function does, and the walk's own fence writes move GET.
  No hang or crash in 363. The lie is real (a candidate fix with its switch) but **not** what makes the wedges: with no early
  patch at all the over-reads stay. Run-to-run spread of the over-read count is large (87 to 439 frames, same setting).
- **Not a late walk of the IM_LOAD** (`[SLOTRACE]`, with `LSWTCS_SLOTPATCH=1`): at each segment submit (`sub_82D0F880`) every
  VS IM_LOAD in the segment (and one level of called IBs) is noted with a hash of its microcode; the walk hashes it again when it
  reaches that IM_LOAD. Runs 364 and 371-374: 2 to 10 of 280,000-440,000 checked loads changed between submit and walk (0-2 in
  chained segments), submit to walk 1.7-3.8 ms on average; ~60 % of VS IM_LOADs sit in IBs no submit saw (not checked). The
  over-reading draws' loads all read "microcode as at the submit".
- **Not the free guest threads, the float constants or a second walker.** Run 371 (A/B state without m/y/z, guest threads on
  the turn): 200 of 3,858 frames. `[FCRACE]` (LOAD_ALU_CONSTANT blocks hashed at submit and at the walk, runs 372-374): 0 of
  400,000 changed. No `[WALKOFF]` line in run 374 (0 second ring walkers).
- **The over-reading draw has no VS IM_LOAD of its own.** `[VFBOUNDS]` now prints the draw's last VS IM_LOAD and the IM_LOADs
  walked in this IB pass before the draw (0 in every case). Runs 373-374: that IM_LOAD lies in the previous segment (168 of 177,
  102 of 132 details) or later in the draw's own IB, i.e. a second pass of the same IB (9 and 30). Run 375 dumps the packets
  (with the first 40 over-read details): segment A = VS IM_LOAD of slot 84052960 (285 dwords), SQ_PROGRAM_CNTL, draws (DRAW_INDX,
  predicated), then at its end INVALIDATE_STATE 0x7FFF, a NOP marker and two fence writes (op 0x58); segment B starts with
  constants, fetch constants and draws and no IM_LOAD: D3D keeps the shader bound across the segment boundary.
- **Cause: our walk reads the VS slot at the draw; the 360 runs the IM_LOAD's copy.** Xenos IM_LOAD copies the microcode into
  the GPU's instruction memory when the command processor reaches it, so D3D's slot fence means "the IM_LOAD has run": once
  segment A's fence passes, the slot's memory is free and D3D re-patches it for a later draw's stride, while segment B's draws
  still run A's copy on the 360. Our walk of B, after that patch, translated the slot's new bytes. `[VSIMEM]` (new; counts with
  `LSWTCS_SLOTPATCH=1`): run 375, 29,037 of 11,000,000 checked draw preparations ran a slot whose bytes changed after its
  IM_LOAD, and **all 116 over-read details** were such draws; only 245 distinct VS microcodes over 1.5 M IM_LOADs.
- **Candidate fix, `LSWTCS_VSIMEM=1` (off by default):** each VS IM_LOAD (and IM_LOAD_IMMEDIATE) takes a copy of the microcode,
  content-addressed (one buffer per distinct microcode, never freed, at most 8,192, so the bridge's pointer-keyed memos stay
  right), and the draws get that copy instead of the slot's bytes. Cost: one FNV hash and a compare per VS IM_LOAD (1.56 M in
  run 376's 258 s), no per-draw hashing with `LSWTCS_SLOTPATCH` off; not measured on the console.
  | Run | Build (`build/vsstale`, 11) | Setting | Frames with over-reads | Notes |
  |---|---|---|---|---|
  | 375 | VSIMEM census | `LSWTCS_SLOTPATCH=1`, fix off | 200 of 6,032 | 29,037 draws with a re-patched slot |
  | 376 | same ELF | `LSWTCS_VSIMEM=1` | **0 of 6,000** | 36,808 draws given the IM_LOAD's copy; no crash, no GL error line |
  | 377 | same ELF, `picture` | `LSWTCS_VSIMEM=1` | - | level reached, no crash; composite (1B9B267C) and scene copies whole |
  | 378 | same ELF, `picture` | fix off | - | scene copies whole; composite noise (the known emulator artifact, runs 305-329, 367-369) |
  Runs 375-376 with `LSWTCS_VFBOUNDS_EVERY=1` and `LSWTCS_LOTR_HONESTGET=1`; all four with the main checkout's
  `profiles/lotr-quick.env` (`LSWTCS_TEXTKEEP=1` since the main session's runs 365-370). Earlier runs (360-374, all
  settings): 87 to 439 frames.
  The picture with the fix is not worse (377: the level's scene and composite whole, as the fix-off scene in 378). The wedges
  themselves were seen in neither picture (they come in a few % of frames); whether they are gone needs a console session or a
  capture.
- Logs and ELFs: `private/runs/run360-vsstale1`, `run361-fence0`, `run362-slotpatch`, `run363-honestget`, `run364-slotrace`,
  `run371-nofree`, `run372-fcrace`, `run373-imlorigin`, `run374-tilepass`, `run375-vsimem`, `run376-vsimem-on`,
  `run377-picture-vsimem`, `run378-picture-off` (NTFS LZX; one ELF, hardlinked, for 375-378). Runs 371-374 were numbered
  365-368 in this session's notes before the main session used 365-370.
- **Emulator sharing:** one emulated SD card and save for every session. Run 364's first try hung at boot (`[SAVEFS] native save
  mount ... failed: 0xE02`) while the main session's `picture` test ran in a second emulator; runs 362-363 overlapped the main
  session's tests (half speed; the logs were checked to be this build's). Main session's rule: no run while
  `private/emu/BUSY` exists or Ryujinx runs.

## Build 225: the stretched-triangle fix merged as the A/B letter 0; gameplay 19 restaged (5 December 2026, run 380)

Decision: the side session's branch into main, and gameplay 19 redone with it.
- **Merge:** branch `claude/kind-elbakyan-871bfa` (the side session's two commits; its section above, runs 360-364 and 371-378)
  into main; conflicts only where both appended to `progress-log.md` and `06-analysis-recipes.md` (its recipe renumbered 32). All
  of its code is off by default (`LSWTCS_VSIMEM`, `LSWTCS_SLOTPATCH`, `LSWTCS_VSSTALE`, `LSWTCS_LOTR_HONESTGET`).
- **Letter 0 (`kernel_stubs.cpp`, `gl_backend.cpp`):** `LSWTCS_VSIMEM=1` or the A/B letter `0` gives the draws the VS microcode
  copied at its IM_LOAD. Switching between IM_LOADs is safe: `vsimem_load` clears the copy first, and a draw with no copy reads
  the guest bytes as before. With the fix on, `[VSIMEM]` now counts (every 1,000,000 draws checked) the draws whose slot bytes
  differ from their IM_LOAD's copy without `LSWTCS_SLOTPATCH=1` (one microcode compare a draw): on the console, how often the fix
  acts. `tools/vfbounds_states.py`: `[VFBOUNDS]` over-read frames and `[VSIMEM]` per A/B state.
- **Emulator, run 380 (build 225 emulator, `play --secs 120`, states `...1i375` and `...1i3750` every 10 s,
  `LSWTCS_VFBOUNDS_EVERY=1`):** level at 162 s, script done at 322 s, 0 crash lines, no GL error; 16 windows of
  `...1i375`, 17 of `...1i3750`. Frames with over-reads (`tools/vfbounds_states.py`; the per-frame lines stop after 200 such frames,
  so these counts lean to the run's first part): **197 in `...1i375` windows (1,460 over-reading draws), 3 in `...1i3750` (11)**,
  2 of those 3 within a few frames of a switch into `0` (the draws before the next IM_LOAD read the guest bytes); run total 225 of
  6,000 frames checked. `[VSIMEM]`: 22,699 of 6,000,000 draws checked in `0` ran a slot whose bytes changed after its IM_LOAD,
  given the copy instead. Console cost: gameplay 19.
- **Gameplay 19 restaged (225p, handheld, 15 min):** `...1i375`, `...1i375V` (the timers), `...1i3750` (the fix; against `...1i375`
  its cost on the turn), `...1i3758` (the band at 7/8); captures of `...1i375`, `...1i3750` and `...1i3758`. 5/8 left out: the
  band had one cause at both scales, and four states keep more windows each.
  NRO sha256 47041961...61ae (58,513,605 bytes), ELF kept as `private/console/keep/lotr-build225p-r225p.elf`; the emulator
  build's as `keep/lotr-build225-emu.elf`. On the console the every-frame over-read census stays off (gameplay 12: ~90 % of the
  draw record); its default check every 300 frames and `[VSIMEM]` in `0` windows are the measures.

## Console gameplay 19 (225p, handheld) analysed (5 December 2026)

Log `private/runs/console-gameplay19-build225p/2026-12-05_16-56-27` (65,388 lines, hwprof, manual captures), ELF hardlinked
beside it. States `...1i375`, `...1i375V` (timers), `...1i3750` (the triangle fix), `...1i3758` (7/8), every 15 s.
- **Session:** no crash, no GL error, no `GL_OUT_OF_MEMORY`. **The scripted walk stopped at 78.7 s:** the capture
  combo was pressed (`[CAPCOMBO]` at replay 2237), which ends the script. Then free play (~170-260 s, into 1_1PrologueB) and left the still
  view running to ~677 s. Frames/s from 270 to 640 s (`ab_windows.py --skip-gaps 1.0`; load-matched still view).
- **Frames/s (base `...1i375` 19.00, 6 windows, sd 0.06):**
  - `V` (timers) **-2.2 %** (90 %: -3.0 to -1.3): shown. Main thread 46.71 ms of CPU a replay against 42.37.
  - `0` (triangle fix) **-0.9 %** (-1.5 to -0.3): shown. sched 1 15.05 ms a replay against 14.23 (+0.8: the copy's hash at each
    VS IM_LOAD, ~110,000 a million draws, and build 225's microcode compare a draw for the counter); main and sched 7 unchanged.
    The GPU got faster (draws..present 43.5 ms against 45.1, idle gap 7.1 against 2.5): fewer screen-sized triangles to fill.
    The frame waits on the CPU, so the turn's +0.8 ms shows and the GPU's -1.6 does not.
  - `8` (7/8) +1.0 % (-2.0 to +4.0): not shown here (gameplay 18: +4.4 %, shown). draws..present 39.1 ms, idle gap 10.2.
- **The triangle fix on the console:** `[VSIMEM]` 23,077 of 9,000,000 draws checked in `0` windows ran a slot whose bytes changed
  after its IM_LOAD (0.26 %, ~11 a frame) and were given the IM_LOAD's copy; 986,820 VS IM_LOADs copied, 172 contents, 0 refused.
  `[VFBOUNDS]` census (one frame in 300): 2 of 41 checked frames had over-reads, both in base windows. The stretched triangles
  show in two manual captures (replay 4643 in `...1i375`, 12425 in `...1i3758`), both without the fix; no manual
  capture fell in a `0` window, so the picture evidence is weak, but the counter and the census agree with emulator run 380.
- **The band at 7/8 (224a's fix):** capture 12425, bottom 12 rows: mean 18-21, dark share <= 0.12 (the scene's own shade), no black
  band. Fixed on the console (one capture).
- **Main thread's tree (14 `V` windows, still view, median per tick, wall ms; `tools/tick_paths.py`):** frame 53.5 (CPU 46.7);
  20,536 timed calls a tick, 2,195 of 8,192 nodes, 0 calls lost.
  - 82496408 > 82495BA8 22.80 (CPU 22.24) > 82762BD8 > 82762898 20.83: 82812DF8 > 828126A8 > **82811780 8.38, one call a tick**;
    825D7130 > 827D0C78 (x7) > **825C2D40 4.48**; 8273B658 4.79 (824C9B30 > 82452628 1.60 and 8249A8E8 > 824A4AA0 1.58, x246
    each); 82D45DD0 0.96. 82762D60 > 82762898 1.23.
  - 82769148 23.44 (CPU 21.84): 82812FF8 6.08 (828123A0 x2 4.25: 827F5160 > 827F4978 x1,453 1.97, 823E4E28 > 823E4CD0 x915 0.77;
    82812290 1.69), 8260F198 5.34 (827DA3C8 x7 3.26 > ... > 825BB188 > 825B7958 1.01; 827D5868 x7 1.94), 825F6540 3.80 (827E09D8 >
    827D6318 > 828C9288 1.81), 826255C8 1.59 (> 82C6C490 x138 0.93), 827AF7C0 1.08, 82BE8018 0.86, 82B5B4C8 0.81; own code 0.99.
  - The update 824662C8 7.36 wall, CPU 2.27: the D3D lock 824E5FB0 2.92, the sleep-poll 82CFC408 1.39.
  - **The tree stops at depth 7** (`kDepth` 8: the root and seven levels). A node at depth 7 times no children, so its "self" is
    its inclusive time. 82811780, 825C2D40, 827F4978, 82452628, 824A4AA0, 825B7958 and 82C6C490 all sit at depth 7. Build 224's
    reading of emulator run 379 ("827FE168 and 828110C0 are timed and stay under 0.2 ms, so the time is the walk itself") was
    wrong: under 82811780 they could not be timed. Recipe 33.
  - **hwprof below the two** (main's console samples whose 8-frame chains reach them: 2,234 of 62,700 reach 82811780, 1,787 reach
    825C2D40, ~23 % of the timer's share): 82811780's own code ~30 samples (1 %); 828110C0 75 % (> 8280FDE8 > 8280EAA0 > 8280DE40,
    827EEE78, 827EEFF0, 827F5560, 827ED198, 824FCA28) and 827EF230 23 % (> 827EF2C8). So **the walk itself is cheap; its time is
    in processing the entries that pass** (828110C0), the reverse of build 224's emulator reading. 825C2D40: 825B8438 96 % (>
    8249F5E0 43 %, 82523758 > 82522978, 825B7868, 825B44B8, 825B9568, 8249D188).
- **Next:** build 226 times the tree thirteen levels deep with the functions below those two, and puts the fix in the default (it
  fixes the picture; its cost comes down by dropping the per-draw compare and the hash at repeated IM_LOADs).

## Build 226: the triangle fix in the default, cheaper; the timer tree thirteen levels deep (5 December 2026, run 381)

- **The fix in the default (`kernel_stubs.cpp`):** draws run the VS microcode copied at its IM_LOAD unless `LSWTCS_VSIMEM=0` (the
  letter `0` still turns it on: a no-op now). Gameplay 19 showed it fixes the picture at -0.9 % frames/s (shown), all of it from
  sched 1's +0.8 ms. Two cuts to that cost: the per-draw microcode compare (build 225's `[VSIMEM]` counter) runs only with
  `LSWTCS_VSIMEM_COUNT=1` (or `LSWTCS_SLOTPATCH=1`); an IM_LOAD of the address and size of the last copy given at that address
  (512 direct-mapped entries) is matched by one `memcmp` against that copy, skipping the serial FNV hash and the map lookup.
  `[VSIMEM]` adds "N matched the address's last copy". Console price of the cheaper form: not measured.
- **Timers (`lotr_tick_prof.inc`, C1):** `kDepth` 8 -> 14 (thirteen timed levels below the root). At depth 7 a node times no
  children, so gameplay 19's 82811780 (8.4 ms) and 825C2D40 (4.5) showed inclusive time as "self" (recipe 33). The list adds 42
  functions (602 listed, 592 wrappers): those below 82811780 and 825C2D40 (and below 8280EAA0, 8249F5E0, 82522978, 827EEE78) with
  >= 0.04 % of main's console samples in gameplay 19 and not listed before, and 827EF130 (82811780's per-entry test: its calls a
  tick are the list's length). `tools/hwprof_under.py` (promoted from a scratch script) lists them.
- **Read on the way:** 828110C0 (75 % of what reaches 82811780 on the console) is a thin wrapper: a flag at [[r3+160]+8]+97
  chooses between two short paths, both calling 8280FDE8 once (one with 824CAAC0 / 824C9098 / 8278C028 around it, one with
  8250BC98 after); 8280FDE8 (47 instructions) calls 8280EAA0, which calls 8280DE40, 827EEFF0, 827EEE78 and 824F3338.
- **Emulator, run 381 (build 226 emulator, `play --secs 120`, default state, `LSWTCS_TICKPROF=1`, `LSWTCS_VSIMEM_COUNT=1`,
  `LSWTCS_VFBOUNDS_EVERY=1`; `private/runs/run381-build226`):** level at 177 s, script done at 333 s, 0 crash lines, no GL error.
  - The fix in the default: over-read frames 3 of 6,000 checked (run 380's `0` windows: 3); `[VSIMEM]` 49,217 of 13,000,000 draws
    given the copy; 1,093,946 of 1,786,657 VS IM_LOADs (61 %) matched the address's last copy by one memcmp.
  - **The deep timers cost too much:** 69,854 timed calls a tick in the level (build 224: ~21,900), and the 8,192-node table
    filled (7,796 nodes, 120,261 calls not counted by the end). Emulator frame 72 ms with them (main CPU 32.7 ms; 35 ms of it
    waiting in the D3D lock 824E5FB0). Gameplay 19 priced ~0.21 us of main-thread CPU per timed call on the console (+4.3 ms for
    20,536 calls): 70,000 would add ~15 ms. Not staged for the console as built.
  - **The tree (16 windows, emulator ms, inflated by the timers):** 82811780 6.0: the walk calls 827FE168 and **828110C0 twice a
    tick** (the list is short), and 828110C0 > 8280FDE8 loops: **8280EAA0 x1,528 a tick** (827EEE78 x1,528), 8280DE40 > 82809C78
    x588 > **822D0AE8 x569, 1.65 "self"**. 825C2D40 (x7) 2.6: 825B8438 > 825B9568 > 825B8438 > 8249F5E0 > 82523758 > **82522978
    1.29 "self" (x7.8)**, and 825B8438 > 8249F5E0 > 82523758 x70 > 82522978. 8273B658 3.0 (824C9B30, 8249A8E8 x269 each).
    82769148 17.6: 828123A0 > 827F5160 x1,481 > 827F4978 > 827F7920 x70 > ... > 826B0528; 823E4E28 x949 > 823E4CD0 > 8239F588
    x3,795.
  - **Both leads end at the same code, again at the last level:** 822D0AE8 (46 instructions) calls 8249F5E0 > 82523758 >
    82522978 (888 instructions, 17 callees); 822D0AE8 and 82522978 sit at depth 13 = `kDepth` - 1, so their "self" is again
    inclusive (recipe 33). So 8280FDE8's loop (8280EAA0 x1,528; a guess: the level's geometry) and 825B8438 (x7; a guess: the
    characters) both spend their time in 8249F5E0 > 82523758 > 82522978, which looks like per-object draw submission (not read yet).
  - Next for the timers: a flat per-function table (own time and calls at any depth, outermost activations for inclusive time),
    a shallower tree, and the high-rate leaves (8239F588 x3,795, 827EEE78 x1,528, ...) taken off the list.

## Build 227: the timers' flat table, a lighter tree, untimed leaves; the main thread's 1 ms sleeps as state + (5 December 2026, runs 382-383)

Aims: no more visual glitches and more performance
- **Timers (`lotr_tick_prof.inc`):**
  - a flat table per function id beside the tree: own time (wall outside timed callees), inclusive time (outermost activations
    only) and calls, at any depth to 47 (`kFlatDepth` 48); `[TICKFLAT]` lines after each window's tree (functions with >= 0.05 ms
    of own time or >= 300 calls a tick); `tools/tick_flat.py` folds them to a median per state and lists skip candidates;
  - the tree back to nine levels (`kDepth` 10): fewer nodes (5,442 in run 382, 0 lost);
  - `LSWTCS_TICKPROF_SKIP=addr,...` leaves functions untimed (their time counts as their caller's own time);
  - env.txt lines may now be 4,095 characters (`platform_switch.cpp`; was 511: the skip list is ~670).
- **State `+` (`kernel_stubs.cpp`, `LSWTCS_FINESLEEP=1`):** the free main thread's 1 ms guest sleeps (KeDelayExecutionThread)
  last `LSWTCS_FINESLEEP_US` (default 100) us. Gameplay 19's tree: once a frame the update (824662C8 > 825070B8 > 824EB288)
  calls Sleep(1) (82CFC498 > 82CFC408) while the counter at 0x83010AA8 is ahead of the one at 0x83010AAC (beside the D3D
  lock CS 83010AB4, so likely frames handed to D3D against frames it has taken), 1.39 ms a frame on the console: a flow-control wait, so a shorter sleep only re-checks sooner. Other threads keep
  1 ms. `[FINESLEEP]` every 20,000 such sleeps. All letters and digits were taken, so the letter is `+`.
- **Emulator, run 382 (build 227, `play --secs 120`, `LSWTCS_TICKPROF=1`, nothing skipped; `private/runs/run382-build227`):** level
  at 183 s, done at 335 s, 0 crash lines. 98,593 timed calls a tick at any depth (the tree's part 39,281). **Own time is flat:** the
  largest are 82522978 1.35 ms a tick (x838: it builds render-list entries per object part; 82521530 appends to a 2,048-entry
  bucket list, 825214F8 / 82521460 / 82521478 make sort keys), the update's sleep 82CFC408 1.21 (x1), 82809C78 0.93 (x615),
  8249F5E0 0.86 (x611; inclusive 4.58), 82769148's own code 0.78, 82512620 0.74 (x21.5), 828123A0 0.68, 828C9288 0.60, then a long
  tail under 0.6 ms (emulator ms, inflated by the timers). 72 functions had >= 300 calls a tick and < 0.35 us inclusive a call
  (67,951 calls a tick): the console profile's skip list, leaving ~30,600.
- **Emulator, run 383 (build 227 with `+`, states `...1i375V` and `...1i375+V` every 10 s, the skip list cut at 511 characters
  by the old env reader: 54 of 72 skipped; `private/runs/run383-build227b`):** level at 190 s, done at 342 s, 0 crash lines;
  ~37,400 timed calls a tick. **With `+` the update's sleep 82CFC408 fell from 1.36 to 0.40 ms a frame, the update's wall from
  3.30 to 2.30 ms, the root's frame from 30.5 to 29.4 ms**; frames/s +2.2 % (90 %: -3.0 to +7.5; emulator, not shown).
- **Gameplay 20 staged (227p, handheld):** `...1i375` (the default, now with the triangle fix), `...1i375+`, `...1i375V` (timers
  with the skip list), every 15 s; captures of `...1i375` and `...1i375+`.
  NRO f7d8abfe... (58,579,141 B), env.txt 2fcdb616... (16,320 B); ELF kept as `keep/lotr-build227p-r227p.elf`. The read-me asks
  for no capture combo before the script ends (it ends the script), the still view to ~11 min, then optionally another level than
  the prologue (is the prologue's army the worst case?), and a capture of any visual bug after the script.
- **Visual check on gameplay 19's captures:** besides the stretched triangles (fixed, default), some objects on the ground draw
  black with lit studs (e.g. replay 4283, bottom middle): likely black LEGO pieces, not a bug as far as one capture shows
  (no reference picture of the original to compare). The reported "shadows change size" (gameplay 16) has no capture yet.

## Console gameplay 20 (227p, handheld) analysed (5 December 2026)

Logs brought; confirmed: some objects turn black when they should not. Folder `private/runs/console-gameplay20-build227p/2026-12-05_18-30-47` (ELF hardlinked).
- **The script ended at 138.5 s:** the capture combo was pressed during the intro's Ring cutscene (replay 4079), which ends the
  script (the second session in a row; gameplay 19: 78.7 s). The level came at ~204 s with the player standing; the log ends at
  405.7 s (6.8 of the 15 minutes; closed or froze is unknown; no crash.log, 0 crash and 0 GL error lines).
- **A/B from 205 s** (`ab_windows.py <run> --from 205 --skip-gaps 1.0`, 4-5 windows a state): base `...1i375` 19.18 frames/s;
  **`+` -1.0 % (90 %: -4.4 to +2.5), not shown**; **`V` -5.2 % (-7.8 to -2.6), shown** (the timers' cost with the skip list is
  larger than gameplay 19's -2.2 % with the 7-level tree). `[GLSPAN]` swap to swap 50.0 / 49.3 / 52.8 ms (base / `+` / `V`),
  draws..present 44.2 ms; `[THREADCPU]` main 42.87 / 42.73 / 50.29 ms a replay. No `[FINESLEEP]` line: it prints every 20,000
  sleeps (~17 min at one a frame), so the session was too short to show it; `+` stays a letter.
- **The console's flat table (`tick_flat.py --from-line 32586`, tag 3 = `V`, 8 windows, 31,894 timed calls a tick):** own time
  per function, ms a tick: 82522978 2.92 (x991, inclusive 5.47), 82809C78 2.21 (x754, inclusive 6.41), 8249F5E0 1.65 (x752,
  inclusive 6.71), 824FCA28 1.37 (x984), 82452068 1.31 (x183), the update's Sleep(1) 82CFC408 1.23 (x1), 82512620 1.22 (x19),
  the D3D lock 824E5FB0 1.21 (x1), 828C9288 1.15, 828123A0 0.98, 82769148's own code 0.97 (inclusive 22.72), 82812290 0.96,
  8273B658 0.95, 8280EAA0 0.94 (x1,494, inclusive 9.37), 824F95E0 0.93 (x833), 824A4AA0 0.81. As in the emulator, no single
  function holds more than ~6 % of the main thread's ~50 ms: the render-list path (8280EAA0 > ... > 82809C78 > 8249F5E0 >
  82523758 > 82522978, ~750-990 object parts a frame) is the largest group, ~9.4 ms inclusive. Six more skip candidates
  (827F5160, 827F4978, 82523758, 823E4E28, 824CAAC0, 824FBC48: 6,510 calls a tick).
- **Captures:** 4079 (manual, the Ring cutscene) shows the Ring black with only its glowing inscription, and large black angular
  shapes behind it; 4085 (`...1i375`, automatic) a fade, nearly black; 4439 (`...1i375+`, automatic) the army cutscene. No
  stretched triangles. The black surfaces are the bug of the next section: 65 of capture 4079's draws (298 in 4085, 76 in 4439)
  sampled the DXT1 texture at 0D08E000 as a resolved target.

## Build 228: block-compressed fetches never take resolved data (the black objects, the black Ring) (5 December 2026, runs 384-387)

Confirmed: some objects turn black when they should not.
- **Where the black came from (gameplay 19 capture 4283, [GLDRAWCAP] unit lists):** 68 of the level's G-buffer draws (pixel
  shaders 38AFB130 x52, unit 2; 4881FE1E x16, units 1 and 3) bound the 2048x2048 DXT1 texture at 0D08E000 as `RESOLVED`, a host
  texture standing for resolved render-target data; 705 such binds across gameplay 19's captures (and 2 of a 256x256 DXT1 at
  0D5F5000), 65 / 298 / 76 in gameplay 20's three. No resolve targets 0D08E000. `texture_source` (gl_rt.inc) also takes the
  resolves that start inside the fetch's bytes at a row boundary as parts of it (predicated tiling), and sized the fetch with
  `tfmt_bpp`, 4 bytes a pixel for any format it does not list: a 2 MB DXT1 texture spanned 16 MB, and the 1280x720 resolve at
  0D604000 fell on its row 699 (0x576000 / 8,192 bytes a row; row 60 of the 0D5F5000 one). The texture became a composed target,
  cleared black except where that resolve landed, and `[GLSTITCH]` even made 0D08E000 a stitch region. Those surfaces drew black
  with only their highlights (studs, the Ring's inscription).
- **Fix (gl_rt.inc `texture_source`):** a resolve writes only uncompressed formats, so a block-compressed fetch (DXT1, DXT2_3,
  DXT4_5, DXN, their `_AS_16_16_16_16` forms, DXT3A, DXT5A, CTX1) returns "no resolved source" and reads guest memory, as the 360
  does. `LSWTCS_TEXSRC_BC=1`: the old rule. `[TEXSRCBC]` (capture frames, first 16) names fetches the old rule would have replaced.
  Not changed: `tfmt_bpp` gives 2 bytes for k_16_16_16_16 (26), which holds 8; it can only miss parts, not invent them, and no
  capture shows such a texture with parts.
- **Emulator, run 384 (build 228, `picture`; `private/runs/run384-build228`):** the scene copy (`post_11373000_rgb`) shows the two
  objects that run 377 drew black (a rock on the left, a long fallen object on the right) textured and lit; `[TEXSRCBC]` names
  0D08E000 and the resolve at 0D604000; 0 crash lines. **The composite's output came out as noise** (also in run 385, the same
  build), while run 386 (`LSWTCS_TEXSRC_BC=1`, the old rule) drew a clean composite with the black objects. Both runs bind the
  composite's three sources identically (0EDD5000, 0E691000, 11373000, all resolved); `post_11373000` (a framebuffer read) is
  clean in all three. **Run 387 (build 228, `picture --warm 90`; `run384-build228/run387-warm90`): the composite is clean** and
  shows the rock, the fallen object, a golden object and the towers' orange parts textured and lit where run 377 had black
  shapes (`private/console/antes-depois-build228.png`, not in Git). So the noise of runs 384-385 is most likely the emulator's
  known sampling of resolved targets with too few warm-up frames (open problem 2; 3 of 5 noisy at 30 s in runs 365-369), not
  the fix (one clean run with it; the console's captures decide).
- **Build 227's note** on gameplay 19's captures ("likely black LEGO pieces, not a bug") was wrong: the captures' unit lists
  showed it (recipe 35; docs/04 mistake line).
- **The script keeps going through a capture (lsw_input_script.cpp):** the combo buttons alone (L, R, ZL, ZR, the stick clicks)
  no longer count as the player taking over; any other button still does. The pad stays the script's while it runs, so those
  presses never reach the game. `LSWTCS_SCRIPT_COMBOTAKE=1`: any button ends it (old). A capture ended gameplay 19's and 20's
  scripts at 79 and 138 s.
- **Gameplay 21 staged (228p, handheld, 15 min):** `...1i375` (the default, with the fix) and `...1i375+` every 15 s (two states
  for more windows each), captures of both. NRO 0e8c6dd8... (58,587,333 B), env.txt 3d5259f0... (16,879 B); ELF kept as
  `keep/lotr-build228p-r228p.elf`; gameplay 20's read-me in `keep/LEIA-ME-gameplay20.md`.

## Build 229: two cuts for gameplay 21, the FPCR toggles ('!') and 7e3 targets at 4 bytes ('^') (5 December 2026)

Next: free choice, aiming at 30 frames/s; gameplay 21 waits for more to test.
- **Budget from gameplay 20 (227p, handheld):** CPU per replay render 26.6 ms, main 41.5-42.7, sched 7 26.5-26.9, sched 1 15.1,
  mesa_worker 15.2, sched 10 12.9-14.1, arena_copy 4.4: ~143 ms of CPU a frame, where 30 frames/s on 4 cores allows at most 133.
  The main thread waits 21.3 % of its samples in svcArbitrateLock (the D3D lock held through VdSwap's one-frame hold, recipe 27):
  in handheld the GPU (draws..present 43.7 ms p50) is the bound, then the total CPU.
- **'!' (LSWTCS_FPCRFIXED=1; tools/passes/flush_mask.py, step 14 of run_passes.py):** the generated code holds 65,076 conditional
  FZ disables, 620 conditional and 625 unconditional enables and 530 unconditional disables; each change is an `msr fpcr`
  (serializing). Gameplay 20: 3.74 % of the main thread's samples at or just after one (scratch fpcr.py over the hwprof PCs). The
  toggles now read `lsw_flush_mask` (kernel_stubs.cpp): FZ|FZ16 by default (as generated), 0 with '!': FZ stays off, no toggle
  writes FPCR. Cost of '!': VMX float ops keep denormals where the 360 flushes them. The unconditional disable became conditional
  (csr mirrors FPCR, so with the default mask it writes exactly when the old form did). Needs the full GameCode rebuild.
- **'^' (LSWTCS_RT7E3R11=1; gl_rt.inc rt_color_format):** 7e3 colour targets (formats 3 and 12) as R11F_G11F_B10F, 4 bytes a
  pixel instead of RGBA16F's 8 (docs/08 G1). No negatives (as 7e3), 6/6/5 mantissa bits (7e3: 7), no alpha (reads 1; the 360
  keeps 2 bits). Resolves are blits, so they convert. The format is in the target key: a switch starts new targets (one frame lost).
- **Emulator, runs 388-391 (build 229; `private/runs/run388-build229`):**
  - 388, `picture --warm 90` with both: the composite's output is noise (`build229-r11-vs-228.png`); the scene copy
    `post_11373000` is clean. 389, `!` alone: clean, mean colour 36/36/27 as run 387's. 390, `^` alone: noise again. Runs 387
    and 389 (no `^`, warm 90) clean, 388 and 390 (`^`) noisy: `^` most likely breaks the composite. Cause not found: resolves
    are blits, the CPU copy of picture runs reads `GL_RGBA`/`GL_FLOAT` (format-free), and no code branches on the RGBA16F tag
    for this target. Lead: something reads the HDR target's bytes as RGBA16F (a view, an alias at base 0, the depth restore
    drawing at base 0). `[GLRT]`: the only 7e3 target is the HDR scene at base 0 (1280 wide); the G-buffer is RGBA8, so `^`
    could only have helped the passes on that target (the mist pass, 4.6 ms). Out of gameplay 21.
  - 391, `perf --states 1i375,1i375! --secs 120`: swap p50 28.0 / 28.3 ms, ns per guest call 182.1 / 184.7: no difference in
    the emulator, whose ARM JIT does not price `msr fpcr` as the A57 does. 0 crash lines in all four.
- **Gameplay 21 restaged (229p, handheld, 15 min):** a 2x2 of `!` and the 3/4 scale: `1i375`, `1i375!`, `1i3756`, `1i375!6`.
  At 3/4 the GPU had room in gameplay 18 (30.6 ms) and the main thread held the frame, so that is where `!` should show most.
  `+` is out (gameplay 20: not shown). Captures of `1i375` and `1i375!6`. NRO f88c2548... (58,722,501 B), env.txt 01a6618b...
  (17,563 B), script unchanged; ELF kept as `keep/lotr-build229p-r229p.elf`; 228p's read-me in
  `keep/LEIA-ME-gameplay21-228p.md` (228p is not run). The PGO build reported 0 profile mismatches.

## Console gameplay 21 (229p, handheld) analysed (5 December 2026)

Logs: gameplay 21. Folder `private/logs/2026-12-05_22-08-29` (archived as
`private/runs/console-gameplay21-build229p`, ELF hardlink). No crash, no crash.log; the script ran to its end (238 s); **the session
ended at 516 s** (8.6 min, not 15), so 3-5 windows a state, and the last minute ran ~8 % slower in every state (scene drift).
- **Frames/s (`tools/ab_windows.py --skip-gaps 1.0 --from 240`):** 1i375 19.73, 1i375! 19.73, 1i3756 21.31, 1i375!6 21.06 (two
  capture windows dropped). Pairwise, every interval crosses 0. As a 2x2 with a time trend over the 17 windows (scratch fit): `!`
  +0.7 % (90 %: -2.9 to +4.5; quadratic trend +2.3 %, -0.1 to +4.7), **3/4 +6.8 % (+3.0 to +10.7; quadratic +7.6 %, +5.3 to +10.1):
  shown**. `!` on frames/s: not shown.
- **CPU (`[THREADCPU]` after the script, `tools/threadcpu_fit.py --factors '!,6'`, new):** the main thread 44.4 / 42.9 / 42.3 / 39.6
  ms a replay (1i375, !, 6, !6). **`!` -4.6 % (90 %: -6.1 to -3.0), -4.0 % (-4.4 to -3.6) with guest calls as covariate: shown**,
  ~1.8 ms a replay, near the 3.74 % of samples gameplay 20 had at an `msr fpcr`. All guest threads' ns per guest call -1.6 % (-2.5
  to -0.6, shown). `!` goes into the default (build 230).
- **Where the frame goes (`tools/span_states.py --from-line` the script's end, frames.log):** draws..present 43.2 (full) and 30.0 ms
  (3/4), swap-to-swap 44-46 ms in every state, idle gap 12-14 ms at 3/4. The render thread's replay (frames.log `replay_ms`) is
  **38-41 ms of wall in every state, 3/4 included**: recipe 27's chain (main -> D3D lock -> sched 7 in VdSwap's one-frame hold ->
  the replay) puts the replay on the frame's path once the GPU has room.
- **Why the replay is long (hwprof, render thread, band 2; `tools/hwprof_where.py ... render svcWaitProcessWideKeyAtomic --chains`):**
  35 % of its samples wait on a condition variable; **65 % of those waits are `_mesa_glthread_finish` under
  `_mesa_marshal_GetIntegerv`**: a glGet makes Mesa's glthread finish its whole queue, so the render thread stops until the Mesa
  worker has drained it (~23 % of the render thread's samples). 29 % are the idle wait for the next frame, 2 % `_mesa_marshal_FenceSync`.
  The 8-frame stacks end at GetIntegerv; the source has one glGet on the frame's path: `clear_quad_issue` (build 214) read
  GL_VIEWPORT, GL_SCISSOR_BOX and GL_DEPTH_RANGE back at every clear quad (~12 a level frame). Its caller symbol is replay's
  `issue` lambda (gl_backend.cpp:5551 in 229p).
- **Main thread (hwprof):** 15 % waiting for the D3D lock (rmutexLock); leaves flat: 82512620 3.1 %, 82522978 2.4 %, **82C858A0
  1.6 %: LOTR's memcpy** (also 10 % of sched 9 and 4 % of sched 8). LOTR had no native CRT: native_crt.cpp's hooks are TCS's
  addresses, none a function in LOTR (the linker drops them).
- **Pictures:** the default's level capture (6684) shows the fallen object and rocks textured and lit, and the intro capture shows
  the Ring golden: **the black-object fix holds on the console**. The `!6` capture (6192) is softer from the scale; nothing odd.

## Build 230: `!` in the default, clear quads without glGet, LOTR's memcpy native (5 December 2026, runs 392-398)

- **`!` in the default:** `lsw_flush_mask` starts at 0; `LSWTCS_FPCRFIXED=0` restores the toggles as generated (except in states
  with `!`).
- **Clear quads read apply_state's shadow (gl_backend.cpp):** apply_state records the viewport, depth range (clamped as
  glDepthRangef clamps) and scissor it sets (`g_applied_vp/sc/dr`); clear_quad_issue uses them instead of glGetIntegerv /
  glGetFloatv. Every other setter of these states bumps `g_gl_epoch`, so the next draw runs apply_state again: the shadow holds the
  GL state whenever a draw is issued, as the state cache already assumes. `LSWTCS_CLEARQUAD_GLGET=1` or the A/B letter `~`: the old
  read-back. `LSWTCS_CLEARQUAD_CHECK=1`: both, `[CQCHECK]` prints differences.
- **LOTR's memcpy native (native_crt.cpp, `#ifdef LSW_GAME_LOTR`):** sub_82C858A0 (1,550 call sites) copies forward, stores r3 at
  r1-8 and returns r3; the native version does the same with `lsw_guest::move` (marks the written pages for the PM4 walk) when the
  ranges do not overlap or dst <= src, else runs the guest code. `LSWTCS_NATIVECRT=0` or letter `%`: the guest code;
  `LSWTCS_CRTCHECK=1` runs both and prints `[CRTCHECK]` (printf: dbg_ram's buffer is off by default, so the first check run, 394,
  showed nothing). Run 122's print-only `[LOTRMEMCPY]` hook moved there from lotr_game_hooks.inc (it clashed at link).
- **Emulator (build 230; `private/runs/run392-build230`; runs 392-393 on the build without the memcpy):**
  - 392, `play --secs 60` with `LSWTCS_CLEARQUAD_CHECK=1`: **65,536 clear quads checked, 0 differ**; 0 crash lines.
  - 393, `perf --states 1i375,1i375~ --secs 120`: swap p50 28.4 / 28.0 ms, ns per guest call 184.5 / 184.9: no difference in the
    emulator (its Mesa and GPU timing are not the console's).
  - 395, `play --secs 60` with `LSWTCS_CRTCHECK=1`: **33,554,432 copies compared, 0 differ, 0 ran the guest code**.
  - 396 (defaults), 397 (`LSWTCS_NATIVECRT=0`), 398 (`LSWTCS_CLEARQUAD_GLGET=1`), all `picture --warm 90`: **the composite is
    noise in all three**, while the scene copy `post_11373000` is clean (objects textured). With each change off the noise stays,
    and both changes are exact by their checks, so this is the emulator's composite noise (open problem 2), now 5 noisy of 7 runs at
    `--warm 90` (387 and 389 clean). **So build 229's verdict on `^` (runs 388 and 390) does not hold:** the noise came without it.
    `^` goes back into the console test; open problem 7 corrected.
- **Gameplay 22 staged (230p, handheld, 15 min):** `1i375`, `1i375~`, `1i3756`, `1i375~6`, `1i375^` every 15 s; captures of
  `1i375`, `1i375^`, `1i3756`. NRO 310f9dd3... (58,726,597 B), env.txt 3a084c56... (18,425 B), script unchanged; ELF
  `keep/lotr-build230p-r230p.elf`; gameplay 21's read-me in `keep/LEIA-ME-gameplay21-229p.md`.

## Console gameplay 22 (230p, handheld) analysed (5 December 2026)

Logs: gameplay 22. Folder `private/logs/2026-12-05_23-17-42` (archived as
`private/runs/console-gameplay22-build230p`, ELF hardlink, LZX). No crash; the script ended at 241.6 s, the session ran to 987 s
(the full 15 min: 10 windows a state after the script).
- **Frames/s (`tools/ab_windows.py --skip-gaps 1.0 --from 245`):** 1i375 19.66, 1i375~ 19.62, 1i375^ 19.77, 1i3756 20.41,
  1i375~6 20.44. **`~` -0.2 % (not shown), `^` +0.6 % (not shown), 3/4 +3.8 to +4.0 % (shown).** Gameplay 21's default was 19.73.
- **The clear-quad fix did what it was for, and the frame did not move:** frames.log `replay_ms` p50 27.1 ms (default) against 41.7
  (`~`), 25.8 (3/4) against 39.6 (`~6`): **-14 ms of the render thread's wall a replay**. `[THREADCPU]` fits over the 50 windows
  after the script (`tools/threadcpu_fit.py --factors '~,6,^'`): the render thread's CPU with `~` +9.8 % (90 %: +4.5 to +15.4), the
  Mesa worker's -11.2 % (-12.0 to -10.4: it does more of the work once the render thread stops draining it), the main thread +1.7 %
  (+0.9 to +2.7); `^` nowhere shown (main +0.4 %, -0.8 to +1.6).
- **3/4 makes every guest thread faster:** all guest threads' ns per guest call -4.1 % at 3/4 (90 %: -4.8 to -3.3, shown), the main
  thread's CPU -4.8 % (-5.6 to -3.9), sched 10 -8.8 %. The scaled scene draws the same CPU work; the likely cause is less GPU
  traffic on the shared memory (unverified: no bandwidth counter). So GPU bandwidth cuts help the CPU chain too.
- **Who holds the frame (new `tools/chain_states.py`, recipe 37):** `[CHAIN]` medians per state: swap-to-swap 49.5 ms (47.8 at
  3/4), the game's span (posted..next swap) 49.2 (47.6), and **the render thread idle when the frame was posted in 100 % of the
  frames, in every state**. The replay (39 ms there, to swap..done) and the GPU (30.6 ms at 3/4, idle 15-17 ms) finish inside the
  game's span: **the main thread sets the frame**, at full scale too.
- **The main thread's 49 ms (hwprof, default state):** CPU 42.7 ms a replay (76.9 % of wall), 13.7 % of its samples in
  `svcArbitrateLock <- rmutexLock` (~6.6 ms a frame), 2/3 of them through the D3D lock (824E5FB0 <- 8249B910), 2.4 % in the guest's
  1 ms sleeps. **The lock's holder no longer waits:** sched 7 holds the turn in 82 % of its samples and waits in only 1.4 %
  (gameplay 15: its holder sat in VdSwap's one-frame hold). It runs the game's D3D code and, inside D3D's ring and fence waits
  (`pm4_walk_site` <- sub_82D0E378), the PM4 walk and draw record: gpu_record_draw_impl 4.8 %, memset 4.1 % (77 % of it the
  record's zero fill, stl_construct.h:110), pm4_extract_ib 4.7 %, memcmp 2.7 %, gpu_shm_track 2.7 %, memmove 2.6 %, pm4_regs_copy
  2.6 %, pack_floats 2.2 % (~30 % of its turn samples). Sched 1: the same work, memset 6.7 % (70 % the zero fill).
- **The memcpy:** sub_82C858A0 now samples as the native routine (1.1 % of the main thread), no `__imp__` guest copy left.
- **Across sessions (default state, all guest threads' ns per guest call, `[THREADCPU]` after the script):** 225p 346.3, 227p 353.6,
  229p 349.8 (without `!`), 230p 345.4. No sign that build 229's FZ pass cost the PGO profile (it changes the toggles' branches).
- **Pictures:** the `^` capture (7235) looks like the default's (6442): no colour or brightness shift. The default capture shows a
  white disc where the second player's portrait is (the `^` one shows the portrait); one frame of the HUD's portrait animation is
  the likely reading (unverified).
- **Defaults:** the clear-quad fix stays (exact, replay -14 ms); `^` stays off (frames/s not shown); no new default.

## Build 231: two exact cuts on the turn threads, [CSWAIT] (6 December 2026, runs 399-402)

The 2-hour PGO retrain waits a day; shorter work first. Gameplay 22: the main thread holds the frame, ~6.6 ms of it
waiting for the D3D lock held by sched 7 while it runs D3D code and the PM4 walk and draw record. Shorter record work on the turn
threads (sched 7 and sched 1) should shorten that hold.
- **The record's zero fill (`&` = old, `LSWTCS_RECZERO=1`):** `f.draws.emplace_back()` value-initialised the 1,760 B record (gameplay
  22: memset at stl_construct.h:110 ~3 % of sched 7's samples, ~4.6 % of sched 1's). `LswGpuDrawRec` gets a defaulted constructor
  (still trivial: `r{}` zeroes as before) and a tag constructor (`LswNoInit`); the record site zeroes all but the four texture tables
  and the two sampler tables (1,408 B), which every reader (gl_backend's key hash and diagnostics, gl_bridge's binding check,
  gpu_xedraw, the capture writer's binding list) reads only below `ps/vs_tex_count` and `ps/vs_smp_count`; those counts lie in the
  zeroed head (static_asserts). The capture file's bytes past the counts are no longer zero (not read).
- **The constant path (`=` = old for both):**
  - `pack_floats` (gl_bridge.cc) copies runs of consecutive used registers with one memcpy (a full map: 4 copies of 1 KB instead
    of 256 of 16 B; gameplay 22: 7.8 % of sched 1's samples). `LSWTCS_PACKRUNS=0` = old, `LSWTCS_PACKCHECK=1` computes both and
    prints `[PACKCHECK]`.
  - `put_block` (lsw_gpu_frame.h) skips the compare when the block's token is new for the VS floats, fetch constants and derived
    fetch data, which then almost never equal the previous block (run 400, per 20,000 draws: VS floats 551 equal of 13,117 compares,
    fetch 0 of 9,935, derived 18 of 7,703); the system and PS blocks (mostly equal) are still compared. `LSWTCS_PBSKIP=0` = old
    (read at A/B switches).
  - New counters in `LSWTCS_PREPPROF=1`'s `[RECPROF]`: per kind token matches, equal and differing compares, KB compared, skips,
    and the current draw's tokens.
- **`[CSWAIT]` (per A/B window beside `[THREADCPU]`):** every contended guest critical-section wait (free, cooperative and blocking
  paths), summed by section, the holder's scheduler id and outermost-Enter lr, and the waiter's, in ms a replay. Emulator: the D3D lock
  CS 83010AB4 is held by sched 7 entering at lr 824EB12C (in **sub_824EB080**, which enters the section, calls 8245B348 and
  **824EAD68**, then leaves) while the main thread waits at 824E5FCC (sub_824E5FB0). The emulator's wait is ~0.1 ms a replay; the
  console's (6.6 ms by hwprof) is gameplay 23's question.
- **Emulator:**
  - 399 (`perf`, `1i375` vs `1i375&`): **the state strings lacked the base letters** (quick_test's `--states` takes them whole), so
    the memo and other defaults were off: tokens never matched, swap 123 ms. Only "nothing broke" (0 crash lines).
  - 400 (`play --secs 60`, `LSWTCS_PREPPROF=1 LSWTCS_PACKCHECK=1`): **13,000,000 packs compared, 0 differ**; the outcome counts above;
    0 crash lines.
  - 401 (`perf`, full states: default vs `&=`): swap 28.2 / 28.0 ms; `tools/threadcpu_fit.py --factors '&'` (the `&=` windows):
    sched 1 +9.3 % (90 %: -3.3 to +23.7), sched 7 +15.8 % (-3.0 to +38.2), main +7.0 % with the old path: the expected direction,
    not shown (16 windows, emulator).
  - 402 (`picture`): the scene copy `post_11373000` textured and lit; 0 crash lines.
  - Archived in `private/runs/run399-build231`; the ELF kept is the final build's (runs 401-402); runs 399-400 ran two earlier
    builds of the same day without the compare skip (399 also without the pack runs).
- **PGO build 231p** (`build/switch-pgo3`, profile from build 199): the record function's control flow changed, so it loses its
  profile in this build (both A/B states share the binary; cross-build CPU comparisons carry that).
- **Gameplay 23 staged (231p, handheld, 15 min):** `1i375`, `1i375&`, `1i375=`, `1i375&=` every 15 s (a 2x2); capture of the default.
  NRO 6e18e4eb... (58,734,789 B), env.txt d8f946be... (19,045 B), script unchanged; ELF `keep/lotr-build231p-r231p.elf`; gameplay
  22's read-me in `keep/LEIA-ME-gameplay22-230p.md`.

## Console gameplay 23 (231p, handheld) analysed (6 December 2026)

Logs: gameplay 23. Folder `private/logs/2026-12-06_00-29-37` (archived as
`private/runs/console-gameplay23-build231p`, ELF hardlink, LZX). No crash; the script ended at 228.8 s; **the session ended at
~465 s** (frame 9,870), so 15 windows after the script, 3-5 a state.
- **Turn threads' CPU (`tools/threadcpu_fit.py --factors '&,='`, 15 windows):** with the old record fill `&` sched 1 +4.6 % (90 %:
  +3.3 to +5.9) and sched 7 +3.8 % (+3.2 to +4.4); with the old constant path `=` sched 1 +5.5 % (+4.2 to +6.8) and sched 7 +2.5 %
  (+1.9 to +3.1): **both cuts shown**, ~10 % of sched 1 and ~6 % of sched 7 together. Main thread unchanged (+0.2 %, -0.7 to +1.0),
  render and Mesa worker not shown.
- **The main thread's D3D-lock wait (`[CSWAIT]`, new `tools/cswait_states.py --build231`):** default 1.83 ms a replay, `&` +0.50
  (+0.32 to +0.68), `=` +0.58 (+0.40 to +0.76), both shown (a fit without a time trend; one capture window of 25.9 ms dropped).
  Holder always sched 7 at lr 824EB12C (sub_824EB080), waiter the main thread at 824E5FCC. **Build 231's `[CSWAIT]` divided by the
  running replay total instead of the window's replays** (printed values ~20x too small); the tool rescales them from the
  `[THREADCPU]` line before each, and build 232 fixes the line.
- **Frames/s (`tools/ab_windows.py --skip-gaps 1.0 --from 232`):** 1i375 20.19, 1i375& 20.15, 1i375= 20.21, 1i375&= 19.70. As a 2x2
  with a time trend (scratch fit, 15 windows): `&` -1.6 % (-3.5 to +0.3), `=` -1.4 % (-3.3 to +0.7), each not shown; **both old
  against the default -2.9 % (-5.6 to -0.3): the two cuts together +3.0 % frames/s, shown**. `[CHAIN]` swap-to-swap 47.2 ms
  (default) against 48.8 (`&=`); render idle at every post in every state.
- **The main thread's span is mostly its own CPU:** 42.8 ms of CPU a replay in a 47.2 ms frame leaves ~4.4 ms off the CPU: the D3D
  lock ~1.8, the guest's 1 ms sleeps ~1.3, the rest small. **hwprof overstated the waits:** 19 % of the main thread's samples in
  `svcArbitrateLock` would be ~9 ms a frame (gameplay 22's "6.6 ms" came the same way); a free thread's blocked samples are
  over-represented against its running ones, so recipe 27's "share x frame time" does not hold for it. Read a thread's waits as
  span minus `[THREADCPU]` CPU, or from `[CSWAIT]`.
- **Across sessions (default, all guest threads' ns per guest call):** 230p 345.4, 231p 344.1; default 20.19 frames/s against
  gameplay 22's 19.66 (different scene minutes; cross-session, not a measurement).
- **Picture:** the default's capture (6241) is textured and lit, the HUD right.
- **Defaults:** both cuts stay (exact; turn CPU and the lock wait shown, frames/s +3.0 % together).

## Build 232: [CSWAIT] per window; gameplay 24 staged for states 4 and + (6 December 2026, run 403)

- **`[CSWAIT]`:** `lsw_cswait_report` turns the running replay total into the window's count, as `[THREADCPU]` does (build 231
  divided by the total). Emulator run 403 (`play --secs 60`, states default and `+` every 15 s, run beside the 232p build, so its
  times are noisy): `tools/cswait_states.py` without `--build231` gives 2.6-24 ms a replay a window, on the right scale; 0 crash
  lines. Archived in `private/runs/run403-build232`.
- **Gameplay 24 staged (232p, handheld, 15 min, the 4-core forwarder):** a 2x2 of two existing letters aimed at the main thread's
  ~4.4 ms a frame off the CPU: `4` (the free main and render threads may also run on core 3; today mask 7, sharing cores 0-2 with the
  turn and core 2's pinned host threads) and `+` (the free main thread's 1 ms guest sleeps at 100 us; gameplay 20: -1.0 %, not
  shown, while main shared the limit with the GPU). States `1i375`, `1i3754`, `1i375+`, `1i3754+`; capture of `1i3754`. NRO
  28618a9d... (58,734,789 B), env.txt b59acdb1... (19,713 B), script unchanged; ELF `keep/lotr-build232p-r232p.elf`; gameplay 23's
  read-me in `keep/LEIA-ME-gameplay23-231p.md`. Whatever wins goes into the default before the PGO retrain, so the training runs it.

## PGO retrained on build 232's code: build 233p; gameplay 24 restaged with it (6 December 2026, runs 404-405)

Next: the NRO (the PGO retrain planned for 6 December).
- **Instrumented build:** `build/switch-pgo3` reconfigured `LSW_PGO=generate`, NACP `0.0.1-pgo4` (build 232's code; 71 objects
  compiled, ~40 min). Kept as `keep/lotr-build232-pgo4.nro` and `.elf`. The old profile (build 199's, run 295) is kept in
  `private/pq-199`.
- **Training (run 404):** the emulator with `tests/scripts/lotr_train_emu.txt` (run 295's script: the route to the level, 4 rounds of
  walking, jumps, attacks, camera, walking while attacking, then 130 s idle), `profiles/lotr-console-pgo.env` plus the console's
  settings that change code paths (`LSWTCS_WALKOFF_MIN=256`, `LSWTCS_WALKOFF_CORE=1`, `LSWTCS_TEXTKEEP=1`) and **one A/B state
  only, the default `MPSHBIkwregdqnbmyz1i375`** (run 295 alternated bm and bmW, so its profile also counted a state the console
  does not run). Level at ~179 s, script done at 523.6 s, 0 crash lines; 4 snapshots, the last after the moves (69 objects,
  5.2 MB). Stream in `private/pgo-emu/t2`.
- **Profile:** `private/pq` emptied, then `tools/pgo_merge.py private/pgo-emu/t2 --profile-dir private/pq`: 69 `.gcda`, summaries
  set (largest arc count clamped to 32 bits).
- **Build 233p:** `LSW_PGO=use`, NACP `0.0.1-r233p`: all 69 profiled objects recompiled with the new profile (the use build took
  ~7 min against ~40 for the instrumented one). NRO 58,423,493 B (232p: 58,734,789), ELF 257 MB.
- **Emulator (run 405, `perf`, default state, 120 s still view):** level at 199 s, 0 crash lines, swap p50 27.6 ms, main 43.2 ms of
  guest time a replay, 175.6 ns per guest call. Run 393 (build 229p-era code, same mode) had 28.4 ms and 184.5 ns. Different code
  and the emulator retranslates the ARM code: **not a measurement**, only "nothing broke".
- **Gameplay 24 restaged with 233p** (same env.txt b59acdb1..., same states `1i375`, `1i3754`, `1i375+`, `1i3754+`, capture of
  `1i3754`): NRO 37231403... (58,423,493 B), ELF `keep/lotr-build233p-r233p.elf`, `private/console/stage-pgo233.json`. The 2x2 is
  in-session; the PGO is read across sessions against gameplay 23's default (main thread 42.8 ms of CPU a replay, all guest threads
  344.1 ns per guest call): indicative only. The profile's comment still says 232p (left as is so env.txt keeps its hash).
- Runs archived under `private/runs/run404-build232pgo4` (with the stream) and `private/runs/run405-build233p` (LZX, ELF hardlinks).
- **From the TCS session (log140, console):** the partial record zero fill (our `&` inverse) cut TCS's walker CPU 9.3 % (shown);
  the constant path did not show there (pack_floats is 1.3 % of their walker against 7.8 % here). Their menu stutter came from GPU
  submits stalling 100-600 ms while ~1,774 shader program files (~80 MB, one file each) were read from the card; LOTR keeps the same
  layout (`sdmc:/lotr/glprogs2`: 1,941 files, 95 MB in the emulator). Their one-file version goes to a console A/B in log141.

## Console gameplay 24 (233p, handheld) analysed (6 December 2026)

Logs: gameplay 24. Folder `private/logs/2026-12-06_13-33-19` (archived as
`private/runs/console-gameplay24-build233p`, ELF hardlink, LZX). The build is 233p (hwprof's code range 0x3143000 = the 233p ELF's
text segment; 232p's is 0x3192000). Launched from the 4-core forwarder (process core mask 0xF). No crash; the script ended at
247.7 s; **the session ended at ~688 s** (frame 15,330), so 28 windows after the script (6-8 a state; 2 dropped for gaps over 1 s).
- **Frames/s (`tools/ab_windows.py --skip-gaps 1.0 --from 248`):** 1i375 21.16, 1i375+ 21.25, 1i3754 20.92, 1i3754+ 20.88. As a 2x2
  with a time trend (scratch fit, 28 windows; the same with a linear, square or cubic trend): **`4` -1.7 % (90 %: -2.7 to -0.7), a
  loss shown; `+` -0.2 % (-1.2 to +0.8), not shown.** Frames/s rose over the session (~20.4 at 250-470 s, ~21.7 after 520 s).
- **Main thread's CPU (`tools/threadcpu_fit.py --factors '4,+'`, 29 windows, guest calls as covariate):** `4` +1.6 % (+1.3 to +1.8),
  `+` +0.4 % (+0.2 to +0.7): both cost the main thread CPU. All guest threads' ns per call +0.6 % each.
- **`[CHAIN]` (`tools/chain_states.py`, medians after the script):** default s2s 45.1 ms, game 43.4, the render thread's replay 39.3
  plus present 2.65; `4` s2s 46.0, `4+` 46.4. The render thread is now near the frame (waitprev 0.6-1.5 ms in the states without `4`).
- **D3D-lock wait (`[CSWAIT]`, fixed per window; `tools/cswait_states.py`):** default 2.35 ms a replay (median of 7), `+` 3.18, `4`
  1.66, `4+` 1.60. Core 3 shortens the main thread's lock wait ~0.7 ms but costs it ~0.7 ms more CPU, and frames/s fall.
- **The PGO retrain, across sessions (not a measurement):** in the windows matched by time after the script (gameplay 23 ended at
  465 s; 3 default windows each), the main thread's CPU a replay 42.6 / 42.0 / 43.2 ms against gameplay 23's 42.8 / 42.5 / 43.0: **no
  change at the frame**; all guest threads' CPU a replay ~96 ms in both. Guest calls per replay were 293-299 k against 276-282 k, so
  ns per guest call reads 325.7 against 345.3 (-5.7 %); the scene did more calls for the same CPU, which may be the scene and not the
  code. Frames/s 20.43 against 20.19 over 248-465 s (+1.2 %). Later windows (after 520 s): main 38.7-40.1 ms, 21.7 frames/s.
- **Picture:** the capture of `1i3754` (6203) is textured and lit, the HUD right; a white disc sits left of "Press X to attack" where
  the hint's button icon would be (gameplay 22 had a white disc at the second player's portrait): one frame of an animated HUD icon
  is the likely reading (unverified).
- **Defaults:** `4` and `+` stay off (`4` a loss shown, `+` nothing). 233p stays the console build: its profile matches the code,
  and nothing measured worse; its gain is not shown. The 4-core forwarder is not needed for the default.

## Where the 45 ms frame goes, and build 234: CPU clock, XAudio on core 3, the pipeline per state (6 December 2026, runs 406-407)

Target: at least 30 frames/s.
- **Three chains at the frame (gameplay 24, 233p, default, full scale):** GPU 41.5-45.6 ms a frame (`[GLGPU]`; `[GLSPAN]` draws..present
  43-45 with no idle gap; `[CLOCK]` gpu_load 76-97 %), the main thread 38.7-40.1 ms of CPU a replay (span 43.4), the render thread's
  replay 38 ms of wall plus present 2.7 (`[GLPROF]`; 19 ms of its own CPU). The turn: sched 7 22.5 + sched 1 10.6 ms. CPU in all
  ~129 ms a frame. 30 frames/s needs each chain at <= ~31 ms.
- **The main thread (new `tools/hwprof_classes.py`, recipe 41):** 67 % of its samples in guest code, 21.6 % blocked (over-sampled),
  4 % runtime. Guest code by leaf instruction: loads 61 % (immediate-offset 41 %, register-offset guest loads 20 %), stores 24 %;
  ctx-based (x0/x19) loads and stores ~23 %; the first 20 instructions of a function 17 %. The top function holds 2.4 %. A guest
  function has two names at one address (`__imp__sub_X` and the weak `sub_X(PPCContext&, unsigned char*)`); the tool keeps the
  first, so only real overrides read as runtime. Codegen alone would need -25 % of that flat profile.
- **The render thread:** `[GLPROF]` per replay: fence 9.3 (arena_fence's glFenceSync waits until Mesa's glthread worker has run the
  whole frame), bind 5.9, plan 5.3, units 2.4, program 2.2, loop 2.1, draw 1.8, state 1.7; 5,198 UBO binds a replay. hwprof: 45 % of
  its condition waits in `_mesa_marshal_FenceSync`'s finish, 18 % in a full glthread queue. The worker (16 ms of CPU a frame) is
  pinned to core 2 at 0x2C beside the free XAudio thread (sched 10, 14.6 ms a frame at 0x2B: XMA decode and the game's mixer),
  arena_copy (4.1) and the audio output: ~36 ms of 45 busy, and XAudio preempts the worker.
- **The CPU clock is readable and settable from the NRO:** `[CLOCK]` on the console opens clkrst sessions (rc 0, firmware 23.0.1);
  every handheld configuration that keeps the GPU at 460.8 MHz runs the CPU at 1020 MHz. SoC 33-41 C over gameplay 24.
- **Build 234 (three A/B letters, all off by default):**
  - `<` / `>`: the CPU at 1224 / 1785 MHz through `clkrstSetClockRate` (pcv before 8.0), `LSWTCS_CPUMHZ` picks 1224/1428/1581/1785
    for `>`; leaving the letter puts 1020 back; the monitor thread re-applies a clock the system changed and drops to 1020 for the
    launch above `LSWTCS_CPUCLK_MAXC` (default 70 C) (`hw_monitor.cpp`, `[CPUCLK]`). An overclock in handheld: undecided.
  - `@`: the free XAudio thread on core 3 at its 0x2B when the process has core 3 (a 4-core forwarder launch), so the worker keeps
    core 2 (`kernel_stubs.cpp` `g_free_xa_mask`).
  - `$`: `LSWTCS_GLPIPE` per state: the render loop switches between replays, and turning it off first waits until the worker has
    run every queued upload, fence and swap. One frame more of input latency while on.
- **Emulator (no clock service answers there, and the process mask is 0x7, so `<`, `>` and `@` do nothing):** run 406 (build 234,
  `perf`, `1i375`, `@`, `<`, `>`): 0 crash lines, swap p50 28.0-29.2 ms in every state. Run 407 (`1i375` and `$` every 10 s): six
  switches each way, no stall, 0 crash lines; `[GLPROF]` fence 2.3 -> 0.6 ms but replay 11.6 -> 17.0 ms (all replays incl. menus;
  the emulator's threads are not the console's).
- **Gameplay 25 staged (234p, handheld, 4-core forwarder):** `1i375`, `1i375@`, `1i375$`, `1i375@$`; capture of `1i375@$`. NRO
  70c8768f... (58,435,781 B), env.txt 7ad675ed... (20,403 B); ELF `keep/lotr-build234p-r234p.elf`; `private/console/stage-pgo234.json`.
  `<` and `>` are not in the list.
- Runs archived under `private/runs/run406-build234` and `run407-build234`.
- **Gameplay 25 restaged with the clocks (same NRO):** 6 December: other clocks may be tested, but the problems beyond
  the overclock must still be attacked. Six states: `1i375`, `1i375@`, `1i375$`, `1i375@$`, `1i375<@` (1224 MHz), `1i375>@` (1785 MHz);
  `<@`/`>@` against `@` give the clock alone (a measurement; no clock goes into the default). env.txt 783ca0e4... (20,606 B);
  read-me kept as `keep/LEIA-ME-gameplay25-234p.md`.

## Build 235: the G-buffer's tile copies handed over as one (state *), GPU cuts priced per pass; gameplay 25 restaged (6 December 2026, runs 408-412)

Other clocks may be tested, but the problems beyond the overclock must still be attacked.
- **GPU time per pass (new `tools/glpass_sum.py`, gameplay 24, 33 logged level replays):** 42.2 ms of stamps a replay = draws 32.2 +
  resolves 10.0. The G-buffer pass alone 12.5 ms (474 draws, 1.1 M vertices, 3 RGBA8 targets + depth); its resolves (8: three colour
  targets and depth, two tiles each) 2.2 ms; then a 1-draw pass 2.6-3.9 ms (PS 4AC0A42C, program 1127: one texture sample and ~40
  ALU a pixel, 384 vertices of overlapping blended triangles: fill, only resolution helps). By program: PS 6A920C7F 5.6-5.8 ms over
  ~226 draws, PS 0 (depth only) 3.5 ms over ~670, the clear rectangles 3.0 ms over 12 (already GL clears since build 214, memory-bound).
- **Checked and closed:** the G-buffer is already drawn once: plan_untile merges it (`[GLDRAW] untiled: 1 tile groups, 494-619 tile
  repeats skipped`; `capture_passes.py` shows the recorded list, both tiles). Compressed targets: closed by TCS (run 40: no gain,
  colour blurred). Clear rectangles: build 214 (docs/04).
- **Why the G-buffer copies were not handed over:** tile 0 copies rows 0-512 to 0x1256B000 and tile 1 rows 512-720 to 0x127EB000 (512
  rows further on), two parts of one stitch region; `resolve_hand_over` takes only a whole-target copy (`[HANDOVER] no: ... rect
  0,0..1280,512` / `0,512..1280,720`, composite 1).
- **Build 235, letter `*` (`LSWTCS_GLREGIONHAND=1` for every state; off by default; `gl_rt.inc` region_finish):** within an untiled
  group's held resolves, a stitched colour copy that maps target rows 1:1 to the same composite rows waits; the group's last resolve,
  before its held clears, gives the composite the target's storage (a view of its 720 rows, as resolve_hand_over) when the held copies
  of that target cover the composite exactly and each is followed by its colour clear; the target takes the composite's previous
  storage (ping-pong) or a spare. Everything else copies as before: any other copy that shares a held copy's target or composite, any
  draw, a resolve outside the group and the replay's end copy what is held first. A handed-over composite gives its storage back
  when texture_source drops it or the scale changes.
- **Emulator (perf, `1i375` against `1i375*`; GPU times mean nothing there, and resolves through the CPU, the only way to judge a
  post-processed picture in the emulator, skip every hand-over):**
  - run 408: `[REGIONHAND]` never fired (no diagnostics yet); run 409 (`*` only, diagnostics): nothing printed after the level, as
    the monitor tailed the log too late; run 410: every group's held copies were copied early by the group's **depth resolve**
    ("other copy 121D3000"), which came between the colour copies. Fixed: only a copy that shares a target or composite flushes.
  - run 411: hand-overs every frame, but the composite's height read after host_tex_free had zeroed it (`1280x0`), so
    texture_source rebuilt the composite each frame. Fixed (height read first).
  - run 412: `[REGIONHAND] 1..9000: a composite (1280x720 fmt 28) takes storage ... from 2 held copies`, three storages ping-ponging,
    0 refused, 0 copies the old way, 0 crash lines; swap p50 26.8 / 26.8 ms. Not a measurement. The ELF of run 412 is kept
    (`keep/lotr-build235-emu.elf`); runs 408-411 were builds overwritten by the next fix.
- **Expected on the console:** the six colour copies of 1280x512 and 1280x208 (~1.5 of the 2.2 ms of that pass; depth copies stay):
  -1 to -1.5 ms of GPU, unverified. The picture should be identical; only the console shows it.
- **Gameplay 25 restaged (235p, PGO profile of 233p):** seven states: `1i375`, `1i375@`, `1i375$`, `1i375@$`, `1i375<@`, `1i375>@`,
  `1i375*`; captures of `1i375@$`, `1i375` and `1i375*`. NRO 5d5dc906... (58,460,357 B), env.txt fb577eba... (21,001 B); ELF
  `keep/lotr-build235p-r235p.elf`; `private/console/stage-pgo235.json`; read-me `keep/LEIA-ME-gameplay25-235p.md`.
- Runs archived under `private/runs/run408-build235` ... `run412-build235`.

## Console gameplay 25 analysed (235p, handheld, 4-core forwarder); build 236: 3/4, @ and * in the default; detail keys found (6 December 2026)

- One session, 581 s (not the full 15 min), no crash (`private/runs/console-gameplay25-build235p`, ELF hardlink). Script done at
  241.7 s; 3-4 windows a state after it (`tools/ab_windows.py --from 245 --skip-gaps 1.0`, base `1i375`). Charger connected
  (battery 100 %), SoC at most 41.1 C (also at 1785 MHz); memory 1600 MHz.
- **Frames/s:** `>@` 22.74 (+11.3 %, 90 %: +6.6 to +16.1, shown), `<@` 21.67 (+6.1 %, +0.4 to +11.8, shown), `$` +3.8 %, `@` +2.8 %,
  `*` +1.2 % (none shown); default 20.43.
- **Why the clock gave only +11 %:** at 1785 MHz the main thread's CPU fell 39.6 -> 27.4 ms a replay (-31 % for
  +75 % clock: memory latency does not scale; its guest code is 61 % loads) and the game's span to 30.5 ms (`tools/chain_states.py`:
  the wait for the previous frame 13.2 ms, present 21.6 ms), so the GPU (42 ms, `gpu_load` 96.5 %) held the frame. The clock did
  its part; the GPU was the next wall. At 1224 MHz: game span 40.0, present 15.6.
- **`*` (new `tools/glgpu_parts.py`, window medians):** GPU -1.39 ms (90 %: +-0.54), resolves 9.15 -> 7.92 (-1.22 +-0.23), plain
  draws -0.30 (+-0.54): shown. Captures 6163 (`*`) and 6300 (default): same lighting and colours, nothing wrong seen (the armies
  moved between them). `[REGIONHAND]` 3000+ hand-overs, 0 copies the old way, 0 refused. Open: in `*` the render thread's
  `[GLPROF]` resolve stage 0.5 -> 9.1 ms while its fence wait fell 9.0 -> 2.1 (replay 41.1 against 40.5): a wait for Mesa's worker
  moved from the frame's end into the resolves; hwprof does not place it (region_finish in 2.9 % of the render thread's samples).
  Suspect (unverified): the worker waits for the GPU to finish reading the storage the target gets back (last frame's composite)
  before the clear; a third storage per target would test it.
- **`@`:** the render thread's replay 40.5 -> 33.0 ms (medians; interval means 43.6 against 33.5, -10.1 +-5.3: shown), its fence
  wait 9.0 -> 4.3, mesa_worker 16.9 -> 15.7 ms of CPU; main thread unchanged (39.9 against 39.6). **`$`:** replay 36.4, fence 3.0.
- **Audio:** 527 buffer empties, 7.55 s of silence, 7.3 s of it in the first 24 windows (menus, loads, the script skipping
  cutscenes); ~0.2 s after the script. XAudio's callback waited past 16 ms 16 times (longest 42 ms; gameplay 24: 106 ms).
- **Build 236 (default `MPSHBIkwregdqnbmyz1i375@*6`):** `*` (shown GPU gain, captures normal) and `@` (shown render-thread gain; acts
  only in a 4-core forwarder launch) by the measured-default rule; `6` (the scene at 12/16 of each side; gameplay 18: GPU ~42 -> 30.6
  ms; gameplay 22: +3.8 to +4.0 % frames/s alone, as the main thread held the frame) (3/4 resolution approved).
  `LSWTCS_ABSTATES=MPSHBIkwregdqnbmyz1i375` = the old default. Expected: with the GPU at ~31 ms, the clock's gain shows: `>` at 3/4
  might reach ~30 frames/s (estimate; gameplay 26 measures it).
- **Detail and draw distance (research; the game becomes open world after the Prologue):**
  - Web: no documentation of TT's engine settings; TT's own Switch LEGO ports cut resolution (~576p handheld for Skywalker Saga,
    a site's estimate), draw distance and shadows; UnleashedRecomp optimised shadow maps and skips unneeded texture copies.
  - The XEX holds the engine's keys: `farclip_360`, `farclip_hack`, `global_farclip`, `special_draw_distance`,
    `default_special_draw_distance`, `KrawlieLODDist{High,Med,Low,VLow,ExLow}`, `LOD Cross Fade Distance Factor`, `Use Override LOD
    Distances`, `%s LOD Distance %d`, `Resolution LOD`, `Quality Scalar (PS3)`, `Quality Scalar (Wii)`, `God Rays High Quality`,
    `Grass Cull Texture`, `ForceMaxDetail`, `GadgetClipDistance`, `NuCpuSkinLod` (a class: characters skinned on the CPU, by LOD).
  - The game data (GAME*.DAT) holds them as plain text: the crowd orcs ("Krawlies", hundreds in the Prologue battle) `AnimSet
    "Krawly_MoriaOrc_Run" ... KrawlieLODDistHigh 4 / Med 16 / Low 32 / VLow 64 / ExLow 250`; `default_special_draw_distance 18` and
    `special_draw_distance 15` (per level); `global_nearclip 0.1 / global_farclip 1000` (cutscene list). Next: docs/08 section D.
- Analysis files: `private/_hw25star.txt` (render thread in `*`).
- **Emulator run 413 (build 236, perf, `1i375@*6` against `1i375@*`, 60 s a state):** 0 crash lines, in the level at 197 s;
  `[RESSCALE]` switches 12/16 <-> 16/16 cleanly (each switch 150-170 ms of CPU copying 18 targets, 23 resolve targets, 4
  composites); `[REGIONHAND]` hands over at 3/4 too (`a composite (1280x720 fmt 28) takes storage 13 from 2 held copies`). Swap p50
  28.0 / 26.8 ms (emulator: not a measurement). ELF `keep/lotr-build236-emu.elf`; archived `private/runs/run413-build236`.
- **Gameplay 26 staged (236p, PGO profile of 233p, handheld, 4-core forwarder):** six states: `1i375@*6` (default), `1i375@*6>` /
  `1i375@*6<` (CPU 1785 / 1224 MHz on it), `1i375@*` (full scale), `1i375@*>`, `1i375@*6>$`; captures of `1i375@*6` and `1i375@*`.
  NRO 8b0c771f... (58,460,357 B), env.txt 00c150ec... (21,753 B); ELF `keep/lotr-build236p-r236p.elf`; `private/console/stage-pgo236.json`;
  read-me `keep/LEIA-ME-gameplay26-236p.md`. Questions: which chain holds the frame at 3/4; the clock's gain once the GPU has room;
  `$` with all three chains near 30 ms; the sharpness cost of 3/4 (two captures).
- `private/runs/console-gameplay25-build235p` LZX-compressed (344 MB stored in 146 MB).

## Build 237: the CPU at 1224 MHz in the default; crowd LOD and draw distances as A/B letters (D2); gameplay 26 restaged (6 December 2026, run 414)

Decision: the handheld default may go up to 1224; docked clocks in handheld without the player knowing would
not be right and the next build can start testing draw distances. Gameplay 26 as staged with 236p was
not run; it is restaged with 237p.
- **Default `MPSHBIkwregdqnbmyz1i375@*6<`:** `<` (CPU 1224 MHz through clkrst, re-applied if the system changes it, 1020 back above
  70 C; gameplay 25: +6.1 % frames/s at full scale, shown) as chosen. 1785 (`>`) stays a measurement letter only. It applies
  docked too (docked's CPU is also 1020 by default; docked is CPU-bound, so it should help more there; unmeasured).
  `LSWTCS_ABSTATES=MPSHBIkwregdqnbmyz1i375@*6` turns it off.
- **Where the detail settings live (generated code, `tools/ppcdis.py`; string addresses from `private/image.bin`):**
  - Crowd LOD distances: the GAME*.DAT keys `KrawlieLODDistHigh/Med/Low/VLow/ExLow` (strings 0x8216141C..0x821613CC) are compared
    in sub_827EBD68 (a text-key handler, r4 the parser, `[r4+2320]` the key read); the float goes to `obj + 184 + 4*level` (`stfsx
    f31` at index 46+level), obj = sub_822FB250(`[r4+2564]`) (a component lookup through a virtual call). Read at level load only.
  - The level's draw distances: a key table (pairs of string pointer and handler; `farclip` / `farclip_360` at 0x82F02E70 /
    0x82F02E80 -> sub_82912AA0, `special_draw_distance` at 0x82F03048 -> sub_829847C0, `global_farclip` at 0x82EFE4C0 ->
    0x8293B410, not followed yet). sub_82912AA0 stores the parsed int clamped to 10..40000 as a u16 at `[0x83123774] + 8`;
    sub_829847C0 stores 0..255 as a u8 at `[0x83123774] + 92`. Neighbours in the same table (unexplored): `nearclip`,
    `use_reflection_casts`, `cam_angle`, `blowup_los_*`, `backr/g/b_bottom`.
  - Also found but not followed: `Resolution LOD` (sub_827EF6F8), `Use Override LOD Distances` (sub_825BA468, a debug-menu entry
    by its neighbours), `LOD Cross Fade Distance Factor` (sub_82721030), `GadgetClipDistance` (sub_82753718),
    `default_special_draw_distance` (sub_82A579D0).
- **Build 237, letters (new `lotr_detail.inc`, included in kernel_stubs.cpp; all letters and digits were taken):** `-` the crowd LOD
  distances x0.5, `/` farclip x0.5, `:` special_draw_distance x0.5. Overrides of sub_827EBD68 and sub_822FB250 (a thread-local
  flag records the component the handler looks up) list every stored crowd LOD float with its original; once a frame, from the hook
  of sub_8277D1D8 on the game thread, `lotr_detail_tick` rescales the listed floats and the level struct's two fields when the
  state changes. Every write first checks that the value is still the one last written (else the entry is dropped, or for the
  level struct re-read as the new original), so freed memory is never written. `[DETAIL]` lines report the parsed values and every
  change. `LSWTCS_DETAIL=crowd%,far%,special%` forces scales for every state.
- **What they should do (unverified):** crowd LOD x0.5 moves each crowd orc's switch to a lighter model to half the distance (fewer
  vertices; if the lighter LODs skip CPU skinning, `NuCpuSkinLod`, less main-thread CPU too); farclip x0.5 culls geometry beyond
  half the far distance (GPU, and CPU if culling is done on the CPU against it; the picture may lose distant scenery); the special
  draw distance's meaning is unknown (15-18 per level). Whether the game reads them live after load is unknown: the console's
  `[DETAIL]` lines and the per-state metrics will show.
- **Emulator run 414 (build 237, perf, `1i375@*6<` against `1i375@*6<-/:`, 60 s a state; the clock does nothing there):** 0 crash
  lines. `[DETAIL]`: the pointer at 0x83123774 changes with what is loaded (seen 9656D5E0 in the menus with farclip 218, then
  96509980 / 96703B40 / 9616C2C0 with farclip 1000 or 40000, special_draw_distance 0 in most, 171 once); each state change wrote the
  halved value and the next restored it (`farclip 40000 -> 20000`, `1000 -> 500`, `218 -> 109`). Crowd LOD: one set (9673DB60)
  parsed High 3.5 and Med 9 only (the other levels keep values set elsewhere); 2 floats rescaled at each change, 0 dropped. Swap
  p50 26.9 / 27.9 ms (emulator: not a measurement). Whether the game reads these live, and what a farclip of 40000 (the clamp's
  top) means for the Prologue, only the console's metrics and captures will show; 40000 -> 20000 may change nothing.
  ELF `keep/lotr-build237-emu.elf`; archived `private/runs/run414-build237`.
- **Gameplay 26 restaged (237p, PGO profile of 233p, handheld, 4-core forwarder):** six states `1i375@*6<` (default), `1i375@*6`
  (1020 MHz), `1i375@*6<-`, `1i375@*6</`, `1i375@*6<:`, `1i375@*6<-/:`; captures of `1i375@*6<` and `1i375@*6<-/:`. NRO 405a6d85...
  (58,464,453 B), env.txt 7a36be32... (21,775 B); ELF `keep/lotr-build237p-r237p.elf`; `private/console/stage-pgo237.json`;
  read-me `keep/LEIA-ME-gameplay26-237p.md`. The 236p staging (keep/LEIA-ME-gameplay26-236p.md) was replaced before it ran.

## Console gameplay 26 analysed (237p, handheld, 4-core forwarder, ~680 s, 0 crash lines; 6 December 2026)

Logs archived in `private/runs/console-gameplay26-build237p` (folder 2026-12-06_21-26-19 + ELF hardlink). Windows from 330 s (after
the script), `tools/ab_windows.py --from 330`; 3-5 windows a state.
- **`<` (CPU 1224 MHz, the default since 237):** default `1i375@*6<` 24.98 frames/s against `1i375@*6` (1020 MHz) 21.92: the 1020
  state -12.2 % (90 %: -15.1 to -9.3, shown), i.e. 1224 = +14 %. Main thread's CPU 37.2 -> 32.7 ms a replay (median `[THREADCPU]`
  guest_00000000/0; -12 % for +20 % clock), game span (`tools/chain_states.py`) 42.4 -> 38.7 ms. `[CLOCK]` cpu=1224.0 held all
  session, SoC at most ~41 C (charger connected).
- **Who holds the frame now:** the main thread. Game span 38.7 ms; render replay 28.3, GPU 30.1 ms p50 (`[GLGPU]`, 3/4 scale;
  `tools/glgpu_parts.py` 31.1), present 0.6. The main thread's own CPU is 32.7 ms of its 38.7 ms span: ~6 ms a frame of waits
  (turn, locks; not split yet). 30 frames/s needs the span at 33.3 ms: -5.4 ms.
- **Draw-distance letters: no effect in the Prologue, as its values leave nothing to cut:** `[DETAIL]`: the level struct there has
  farclip 40000 (the clamp's top, i.e. no far clip) and special_draw_distance 0 (x0.5 = 0); farclip 40000 -> 20000 changed nothing
  measurable; the crowd LOD list held only 2 floats (one set: High 3.5, Med 9), rescaled at each change. Frames/s against the
  default: `-` +0.2 %, `/` -1.1 %, `:` +1.0 %, all three +1.5 % (none shown); main CPU 32.8-33.0 ms (unchanged); GPU -0.3 to -1.8
  ms (none shown). They stay off; their place is the open world (D4), where the level files may set real distances.
- **Not looked at yet:** the two captures (`end_present_*.png` of `@*6<` and `@*6<-/:`; little can differ given the values above),
  audio empties, hwprof.txt of the main thread at 1224.

## A build to play (237p, profile `lotr-console-play.env`; 6 December 2026)

Next: a build to play now with the best performance so far, logs still on, and local
co-op too.
- **No new code:** the 237p NRO (405a6d85...) already has the best measured default (`1i375@*6<`: 3/4 scale, CPU 1224 MHz, `@`,
  `*`; gameplay 26: 24.98 frames/s handheld) and local co-op: `LSWTCS_PLAYERS=2` is the runtime's default (from TCS log70,
  win32_switch.cpp pads_init: handheld, controller 1, controller 2 in that order; player 2 joins with Start; L + R + Plus opens the
  controller screen; `XamInputGetState` answers user 1 from the second pad). **Co-op is untested in LOTR** (the game's dynamic split
  screen draws the scene twice: expect fewer frames/s and possibly split-screen rendering bugs).
- **New `profiles/lotr-console-play.env`:** made from `lotr-console-gameplay.env` without the A/B cycle's other states (one state,
  re-applied every 15 s), the input script, the automatic captures, the per-draw dumps and the A/B toggle combo (L + R + left
  stick, which would switch to an old state); the logs (FRAMELOG, GLDIAG, HWPROF=2, GLGPUPROF, HITCHMS) stay as in the measured
  sessions (~33 MB per 11 min in gameplay 26). env.txt 3b96ed34... (22,359 B); `private/console/stage-play237.json` (staged
  under version r237p, which rewrote keep/sdcard-manifest-r237p.json and TEST_REQUEST_r237p.md; gameplay 26's read-me stays in
  keep/LEIA-ME-gameplay26-237p.md); read-me `keep/LEIA-ME-play-237p.md`.
- **What to read from its logs:** frames/s by part of the game (`frames.log`; open world against the Prologue), handheld against
  docked (`[CLOCK]` op=), co-op (`[PADS] the game reads player 2's controller`, split-screen frames), audio empties, hitches
  (`[HITCH]`), crashes. Its open-world part prices D4 without a scripted session.

## Play sessions 1-2 analysed (237p + play profile, docked, local co-op; 7 December 2026)

Report: long sessions docked and in co-op; visual glitches, some cutscenes fully black, many stutters and
crashes. Archived: `private/runs/console-play-build237p` (2026-12-06_23-01-16: 1396 s; 2026-12-06_23-24-51: 267 s) and
`private/runs/console-gameplay26-crash-build237p` (2026-12-06_21-23-11, a first gameplay 26 attempt), each with the 237p ELF.
- **Co-op works:** `[PADS] player 1: controller 1 (two Joy-Cons); player 2: controller 2 (Pro Controller)`, `the game reads player
  2's controller`. Docked (`[CLOCK]` op=docked, cpu 1224).
- **Frames/s docked, co-op (frames.log per 2 min, session 1):** 19-30 in play (24.7, 24.3, 19.3, 26.2, 23.1, 29.5, 24.9, 36.0 in a
  light area, 26.4, 24.5), then 9.1 in the last 2 min as memory ran out. Same ballpark as handheld at 3/4: docked is CPU-bound.
- **Both play crashes = the host heap ran out** (`[HEAP] C++ allocation failed: heap 3090 MB, in use 3034 MB`; then std::bad_alloc
  in `pm4_process_ring_flat_impl` (kernel_stubs.cpp:9980, the ring walk on guest thread sub_82D1CB50) -> terminate -> abort at
  +0x30BCA8C; addr2line on the 237p ELF). The capture's `[RESDUMP]` also met bad_alloc but caught it ("skipped: out of memory").
  **What fills the heap:** `[HEAPGL]` "heap kept per link 495 KB (1753)" = ~870 MB for 1753 linked GL programs, + 47 KB per stage
  compile; textures 150-190 MB, render targets 182 MB. In use: 1727 MB at boot, 2351 at replay 2850, 2650 at 11850, 2995 at 36900
  (session 1; programs 1029 -> 1753 as the open world brought new shaders). Session 2 compiled every saved program at boot
  (GLPROGLIST: 1747 known -> 1759 compiled by replay 2850, free still above the 512 MB LSWTCS_GLKEEPMB floor) and died at 267 s.
  **Mitigation now (profile only):** `LSWTCS_GLKEEPMB=1200` in `lotr-console-play.env` (saved programs not yet asked for are built
  only while 1200 MB stay free); env.txt bfb151e7... (22,881 B). **The real fix, not built:** evict linked programs unused for a
  while when the heap falls below a floor (glDeleteProgram; rebuilt from the saved GLSL on request; every cache that holds a GLuint
  of a program must drop it), and/or find why a link keeps 495 KB (Mesa keeping NIR/IR per program; glDetachShader/glDeleteShader
  after link; nouveau variants).
- **Stutters (`[HITCH]`, frames 100 ms+ late; session 1, 501 of them):** by largest part: program hold (waiting for shader
  compiles) 85 hitches, 161 s in all (single waits up to ~0.9 s: "program 486.4 ... compile_0 422" at 621 s); gpuwait 98 (33 s);
  plan 122 (32 s); resolve 143 (28 s); fence 24 (6 s). Session 2: fence 51 (9 s), program hold 37 (27 s). New shaders in the open
  world are the main stutter, and the program cache that would prevent it is what fills memory: eviction + saved programs must be
  balanced (or a binary cache: nouveau reports no binary formats; TCS's log141 single-file shader store is related, handoff 4b).
- **Black cutscenes: not located.** No movie (FMV) log lines; LOTR's cutscenes may be in-engine. Suspects (unverified): the 3/4
  scale (`6`) or the region hand-over (`*`) on a cutscene's render path (cutscenes may use other targets/letterbox), or a missing
  resolve. Needs time stamps or captures of a black cutscene, then an A/B with `6` and `*` off in that cutscene.
- **Crash in the first gameplay 26 attempt (2026-12-06_21-23-11, handheld, script, 169 s):** guest code fault, desc 0x101 pc
  +0x29A0CBC = `__imp__sub_82769D30` (ppc_recomp.95.cpp:6854) called from sub_82774120; far 0x678E8A9180 = guest 0x4B2A9180
  (x2 = 0x4B2A9174). Not triaged; the next attempt (gameplay 26) ran 680 s clean.
- **Visual bugs (other than black cutscenes):** no details yet; the session-1 captures (shot_30006, shot_36846 and res_*) not looked at.

## Build 238: idle GL programs evicted under memory pressure (the long-session crash); play build restaged (7 December 2026, runs 415-416)

Decision: fix the host-heap crash of play sessions 1-2.
- **Checked first:** the shaders are already detached and deleted after a link (gl_backend.cpp program_build), so the ~495 KB a
  link keeps is Mesa's linked program (no simple knob). A program's GLuint is held only by `g_programs` (shader-pointer set ->
  SettledProg), `g_prog_ckeys`, `g_prog_entries` (content key -> state) and the state cache's bound program (`g_sc.prog`);
  `program()` runs per draw (variants early/epilogue/prepass go through it too), so nothing else keeps a program name.
- **`evict_programs()` (render thread, beside evict_textures):** every 60 replays, while `lsw_heap_free_mb()` < `LSWTCS_GLEVICTMB`
  (default 400; 0 = off), deletes the programs not looked up for `LSWTCS_GLEVICTIDLE` replays (default 1800, ~1 min), oldest
  first, at most 256 per check: erased from the three maps (entries only when not queued), `glDeleteProgram`, `g_sc.prog = ~0u`.
  `SettledProg.used` = g_replays at each lookup. The next draw that needs one hashes its GLSL again and queues it as new (a
  compile wait instead of a crash). `[GLEVICT]` lines report each check. GLKEEPMB (512 default, 1200 in the play profile) stays
  above the floor so the boot preload and eviction do not fight.
- **Emulator, eviction forced (`LSWTCS_GLEVICTMB=99999 LSWTCS_GLEVICTIDLE=240`):** run 415 (play, 90 s of moves): 632 programs
  deleted and rebuilt as needed (991 compiled for 354 known), script done, 0 crash lines; run 416 (picture): 688 deleted, the
  composite (`dumpps_*_1B9B267C`) shows the scene (orcs, characters) without wrong colours, but blurred; no clean emulator reference
  at hand to say whether the blur is the emulator's. Not a console check: the console session decides.
- **Play build restaged (238p + `lotr-console-play.env`, unchanged env.txt bfb151e7...):** NRO 57c24bd6... (58,472,645 B); ELF
  `keep/lotr-build238p-play-r238p.elf`; `private/console/stage-play238.json`; read-me `keep/LEIA-ME-play-238p.md`. To read from
  its logs: `[GLEVICT]` (when, how many, heap after), `[HEAP]` over time, `[GLWAIT]`/`[HITCH]` program holds after evictions,
  whether a long open-world session survives.

## Play session 1 explored further (docked, co-op, 237p; 7 December 2026)

Next: step 2, the exploration.
- **Who holds the frame docked:** the main thread (`tools/chain_states.py`, 477 windows of 1300+ draws): game span p50 33.3 ms,
  render replay 22.0, present 0.7. Docked's GPU (768 MHz) leaves the render side at ~22 ms; the frame is the game thread's, as in
  handheld at 1224 MHz (38.7 there, with the Prologue's heavier scene).
- **Frame time follows the draw count** (frames.log, after 120 s, frames under 500 ms): 1000-2000 draws 20.0 ms p50 (50 frames/s;
  10,879 frames), 2000-3000 32.0 (31), 3000-4000 39.0 (26; 7,302 frames), 4000-5000 45.0 (22), 5000-7000 57.0 (17.5; 2,261 frames),
  7000+ 78 ms. About +10 ms per 1000 draws, so the game thread's cost is per object drawn. Split screen (two views) should sit in
  the upper bins, but the log has no split marker: not separated (unverified). Lighter open-world areas already exceed 30 frames/s.
- **Capture 30006 (1075 s, 1221 draws):** the "New Characters Available to Buy" screen: two portraits, a few coloured circles, the
  rest empty circles and padlocks. Empty circles may be characters not yet met (normal) or missing portraits: unverified.
  `[GLSHOT]` err 0x502.
- **Capture 36846 (1367 s, 6880 draws, letterboxed = a cutscene):** the whole picture is garbage: huge stretched triangles in flat
  pink, yellow, grey and black, nothing of the scene recognisable. 29 s before the abort; the heap was then at ~2995 MB of 3090 in use
  (94-125 MB free); the capture's RESDUMP met bad_alloc (caught), `[GLSHOT]` err 0x501. No GL_OUT_OF_MEMORY or driver failure
  lines, `[VFBOUNDS]` 0 over-reads in the frames before. **Suspect (unverified):** allocations failing near the heap's end (Mesa
  buffers, the arena) corrupting a cutscene's geometry; or a cutscene-only vertex path (the stretched-triangle fix VSIMEM is on).
  If build 238's eviction keeps the heap away from the end and cutscenes look right, it was memory. The **black cutscenes**
  seen on the console may be the same failure or another: not located (no time stamps).

## Build 239: split screen and player 2 marked in the logs; eviction covers unused preloaded programs (7 December 2026, runs 417-418)

Request: the logs mark when co-op splits the screen, or at least when player 2 joins and does the clock
rise to about 1.9 GHz when docked? (no: the Switch's CPU is 1020 MHz docked and handheld; 1785 is the system's boost for
loading; ours runs 1224 in both, `[CLOCK]` cpu=1224.0 op=docked; the GPU is 768 MHz docked, 460.8 handheld).
- **Split-screen signal found in existing logs:** frames.log's "merged tile groups" column: play session 1 frames with 2 groups had
  5405 draws p50 against 2170 with 1 (the scene drawn twice) and 54 against 30 ms (18.5 against 33 frames/s); 3,391 frames, 185 s
  in 46 spans (12 over 5 s). Consistent with split screen; unverified (no other marker).
- **[SPLIT] (gl_backend.cpp, after plan_untile):** each change of 1 <-> 2 views held 30 replays prints `[SPLIT] replay N: the scene
  is drawn twice (split screen) now (...); X s with 1 view before`; frames.log gets `# views N replay R t T`.
- **[PADS] player N pressed Start (#k: joins, leaves or pauses)** for players 2-4 (kernel_stubs.cpp XamInputGetState), beside the
  existing "the game reads player 2's controller".
- **Eviction gap fixed:** programs built from the saved list that no draw looked up live only in g_prog_entries, so build 238
  never evicted them; evict_programs now takes them first. Emulator run 418 (forced eviction): 1762 deleted, script done, 0 crash
  lines. Run 417 (239 before this fix, plain play): 0 crash lines, no `[SPLIT]` (one player, no false change).
- **Stutters by kind (play session 1, `[HITCH]` x frames.log groups):** compile waits 77 hitches / 153 s with one view and 8 / 7.5 s
  split; other kinds 409 / 109 s one view, 7 / 0.9 s split. Split screen adds little stutter; first-time shader compiles dominate.
  So the play profile's preload floor goes back to 512 MB (eviction now frees unused preloaded programs): more saved programs at
  boot, fewer waits on revisits (expected, unmeasured).
- **Play build restaged:** 239p NRO d56833cb... (58,476,741 B), env.txt 56c04d39... (23,196 B); ELF `keep/lotr-build239p-play-r239p.elf`;
  `private/console/stage-play239.json`; read-me `keep/LEIA-ME-play-239p.md`.

## Build 240: fewer objects, three ways (fixed farclip, stronger crowd LOD, crowd size searched); per-object cost split; open-world detail test staged (7 December 2026, runs 419-420)

Next: the three object ideas, to be tested.
- **Per-object cost, ours or the game's (`tools/hwprof_classes.py`, play session 1, main thread, 126,026 samples):** guest code 58.9 %
  + guest wrappers 5.4 %, blocked 29.3 %, runtime/native 6.4 % (top: lotr_memexport_cpu 0.9 %, memcpy sub_82C858A0 0.9 %, free 0.7 %,
  cs_get 0.6 %). The ~10 ms per 1000 draws is mostly the game's own translated code; XenonRecomp's locals options are all on
  already (lotr_locals.toml). Fewer objects is the lever; cheaper objects on our side is worth little.
- **Fixed farclip caps (lotr_detail.inc):** `.` caps the level struct's farclip at 800 units, `?` at 400 (`far < 0` in
  lsw_detail_ab_set = a cap). **Crowd LOD:** `_` = distances x0.25 (`-` stays x0.5).
- **Crowd size:** `Max No. Krawlies` (0x82160318) is a level-editor property registered by sub_827F0890 (field offset 92 of the
  Krawlie Spawner object; sub_827E7D68 registers it at 152 on another class, likely the Krawlie Group). Reaching the live spawner
  objects needs their instance list: not done. `draw_krawlies` (cutscene key, handler sub_828D2650) sets bit 0x80 at
  `[[0x83122B64] + 324]`: a cutscene flag, not a density.
- **Emulator:** run 419 (perf `1i375@*6<` / `@*6<?_`): the script lost the level (a window under 3000 draws, then it toggled the
  pause screen, 412 draws), first seen in the default state: script flakiness, not the build; run 420 (the capped state first):
  level at 194 s, script done, 0 crash lines; `[DETAIL] farclip 40000 -> 400` per switch; **draws in the Prologue's still view
  unchanged** (3720 capped against 3640): the cap may act only in the open world, or the farclip may not cull on the CPU at all.
- **Open-world detail test staged (240p + `profiles/lotr-console-detail.env`):** the play profile with five states every 20 s:
  `1i375@*6<`, `.`, `?`, `_`, `?_`; free play in the open world, handheld. NRO 772fd5a2... (58,476,741 B), env.txt 154d7787...
  (23,703 B); ELF `keep/lotr-build240p-detail-r240p.elf`; `private/console/stage-detail240.json`; read-me
  `keep/LEIA-ME-detail-240p.md`. Read: draws and frames/s per state in draws-matched windows (free play is not load-matched),
  `[DETAIL]` values per area, captures.

## Console open-world detail test analysed (240p): the distance letters cut no draws; program eviction frees no heap; the black sky is the farclip cap (7 December 2026)

Run handheld (4-core forwarder, 1224 MHz), 615 s of free play in the open world (Hobbiton), no crash. nothing different
noticed in the picture; also reported: the sky has a bug that leaves a black circle in it (thought not to be from this
test) and that foliage and capes look jagged. Logs: `private/runs/console-detail-build240p` (ELF hardlinked, LZX).
- **Draws and frames/s per state (default, `.` cap 800, `?` cap 400, `_` crowd LOD x0.25, `?_`):** draws p50 3472-3707 and 20.1-22.5
  frames/s in every state; in draws-matched bins (3000-4500 draws) all states take ~35 ms. **No effect, not even in the open world.**
  `[DETAIL]` confirms the writes: the Hobbiton level struct (95E6B0AC) has farclip 40000 and it went to 800 / 400 on each switch.
- **The black sky is the farclip cap (likely; one capture):** shot_5758 (the "black circle" capture) was taken in state `.` (cap
  800): a large black region with a soft edge where the sky should be. shot_6047 / 6091 (state `?_`) show dark patches in the sky
  through the trees. So the farclip moves the projection's far plane (the sky dome beyond it is clipped to the clear colour) and
  does not cull on the CPU, which explains why draws did not change. The letters stay off (not in any default or play profile).
  If the black sky shows in the play profile, it is a separate bug. The capture has a resource dump (`res_5758`).
- **A white disc beside the "Press B to grow a plant" prompt** (shot_6047/6091): a HUD icon drawn as a flat white shape; cause
  unknown, unverified whether it happens without the letters.
- **Program eviction (238/239) does not return memory, at least not where the heap can use it.** 2395 programs deleted over
  71 checks, yet heap free fell 796 MB (replay 750) -> 377 (5400) -> 260 (6150) -> 186 (14250), then held at 186 MB to the end
  (15900). Right after a check that deleted 256 programs the free figure was unchanged (378 -> 378 MB at replay 4621). Later the
  heap's inner free space grew from 7 to 107 MB while the untouched top shrank from 396 to 78 MB: some memory comes back later, in
  holes. `[HEAPGL]` "big blocks from newlib" rose 1630 MB (boot) -> 2342 (replay 6150) -> 2367 (12150). The "~495 KB per link"
  figure (sessions 1-2) was an artifact: total heap growth divided by links; this session it read 171-260 KB. Eviction also costs
  recompiles: 2553 programs compiled against 1846 distinct (~700 rebuilt, each a possible compile wait).
- **So what fills the heap is still unknown.** Candidates: Mesa/nouveau buffer objects (big blocks), textures (~186 MB) and render
  targets (~180 MB) seen in [HEAPGL], and small allocations that glDeleteProgram does not free at once (Mesa may defer the free
  until the program is unbound, or keep the shader variants in its own caches). Next: an emulator loop that compiles and deletes
  the same programs and reads the heap, and per-kind counters of the big blocks over a session (which kind grows).
- **Aliasing on foliage and capes:** alpha-tested edges at 3/4 scale with no anti-aliasing (expected; the 360 likely used MSAA on
  some passes, unverified). Ideas, unpriced: alpha-to-coverage on the alpha-tested draws, or a cheap post AA; both cost GPU
  (handheld is GPU-bound).
- **Play build restaged:** 240p NRO 772fd5a2... (the detail test's), the play env.txt back (56c04d39..., 23,196 B, the same as 239p);
  `private/console/stage-play240.json`; read-me `keep/LEIA-ME-play-240p.md` (memory note corrected). Eviction left on (default
  400 MB floor): it frees nothing measurable but the heap plateaued at 186 MB here; whether it helps or only adds recompiles needs an
  A/B (`LSWTCS_GLEVICTMB=0`).

## Build 241: smoother foliage (alpha-tested textures a mip coarser) and grass far clip as A/B letters; web search; the game's own quality knobs listed (7 December 2026)

Report: foliage and capes look jagged; less detail and smoother foliage may help. Next: look online for anything
on objects; another Switch port may give hints for this game. The white disc
beside the prompt is right, not a bug.
- **Web search (little that applies):** LEGO LOTR was never released on Switch. The Xenia patch repo (xenia-canary/game-patches)
  has no file for 5752081D; its two LEGO files (TCS: swear filter; Clone Wars: 60 frames/s byte) hold nothing about detail.
  Coverage of TT's Switch ports (Skywalker Saga, City Undercover, Worlds, 2K Drive) names the usual cuts: lower resolution
  (Skywalker Saga 576p handheld), short draw distance, lower textures and LOD, fewer shadows. No TT engine notes or LOTR config
  files found; TCRF's LOTR page was unreachable from here.
- **The game's own knobs (strings of `private/image.bin`, new `tools/str_xref.py`: string address, pointers to it, lis/addi in the
  generated code):**
  - **Crowd zone (NuMechKrawlieZone, registered by sub_827F0890):** `Quality Scalar (Wii)` at +84, `Quality Scalar (PS3)` at +88,
    `Max No. Krawlies` at +92: the PS3 and Wii builds scale crowd size by a per-zone factor; the 360 code likely never reads them.
    A crowd-size lever for battle levels (Helm's Deep, Pelennor), not Hobbiton. Instances not reached yet.
  - **Grass (NuGrassPatch, serializer sub_8250A238, r3 the patch):** m_instanceCount at +172, m_farClipDistance at +292 (float),
    m_gridElementCount / Size, wind fields; the editor's GrassPatch has `Far clip distance` at +340 (sub_826FAE00).
  - **Unfollowed:** `Soft Shadows` (sub_824FCEE8, sub_826F8558) with m_SoftShadowsSampleCount, m_SoftShadowsEnabled, the five
    shadow map ranges in game and in cutscenes (GPU, handheld); `God Rays High Quality` (sub_82721030); `Resolution LOD`
    (sub_827EF6F8); `disable_split_screen_motion_blur`; `Use x2 Res` / `Use x4 Res` (crowd zone).
- **Build 241, letters:**
  - `[` / `]`: draws with the alpha test on (function not "always") and depth testing (leaves, grass, cut-out cloth; not the
    HUD) read every texture +1 / +2 mips coarser: `fill_fetch_derived` (gl_bridge.cc) adds the bias to the fetch's LOD bias uniform
    (lsw_fetch_derived .z, which every folded texture() call passes as its bias). A coarser mip averages the alpha, so cut-out edges
    are rounder and shimmer less; colours blur; fewer texels read (GPU, expected small). `LSWTCS_FOLIAGEBIAS=quarters` forces it.
  - `{` / `}`: every NuGrassPatch's far clip x0.5 / x0.25 (override of sub_8250A238 records each patch; `lotr_detail_tick` rescales
    with the last-written check; `[DETAIL] grass` lines). `LSWTCS_GRASSFAR=percent` forces it.
  - lotr_fn_counts.inc regenerated (`tools/gen_fn_counts.py 82480000 82640000 82CA8000 82CAE000 --timed tools/tick_prof_fns.txt`):
    it wrapped sub_8250A238 too (a second definition would not link); indices shift by one.
- **Emulator (runs 421-422, build 241):** run 421 (perf, `1i375@*6<]` / `@*6<}`): script done, level at 191 s, 0 crash lines, states
  switch; `[DETAIL] grass far clip` lines report 0 patches (the Prologue has no grass), so whether sub_8250A238 is the load path is
  for the open world to show. Run 422 (picture, `LSWTCS_FOLIAGEBIAS=8`): the composite capture is striped garbage, and so is the
  last picture run before it (5 December, no bias): the emulator's captures are unusable now (pre-existing), the console judges
  the look.
- **Foliage test staged (241p + `profiles/lotr-console-foliage.env`):** the play profile with `1i375@*6<`, `[`, `]`, `{`, `}` every
  20 s and `LSWTCS_ABTOGGLE` = `]`, `[` (hold L + R, click the left stick) for a side-by-side look. NRO fccd300c...
  (58,480,837 B), env.txt 1cd556a8... (23,910 B); ELF `keep/lotr-build241p-foliage-r241p.elf`; `private/console/stage-foliage241.json`;
  read-me `keep/LEIA-ME-foliage-241p.md`.

## Other Xbox 360 -> Switch recomps researched for ideas; Wii graphics and a PC-version recomp ruled out; one combined test planned for tomorrow (7 December 2026)

Question: whether the Wii version's settings could be switched on in the code, whether recompiling the PC version would be
better, and to research other Xbox 360 recomps on the Switch for performance ideas; could all of this go in one test?
document it for the next day.
- **Wii graphics: no as a whole.** Platform code is compiled per platform; the 360 executable carries the `Quality Scalar (Wii/PS3)`
  names only because the level data is shared (the reflection system must parse the field). The Wii's lighter models and textures
  live on the Wii disc in Wii formats. What can be done: read per-object values the 360 data carries (the crowd zone's Wii scalar at
  +84) and apply them ourselves.
- **A PC-version recomp: no.** XenonRecomp is PowerPC only; there is no mature x86 -> AArch64 static recompiler; the runtime (kernel,
  audio, Xenos translation) would be thrown away for a D3D9 -> GL layer; the PC build targets stronger CPUs. Only gain: no EDRAM
  emulation.
- **Other Switch projects (read through GitHub, 7 December):**
  - `nx-mod/xbox360-nx`: Need for Speed: Most Wanted (playable, ~30-35 frames/s handheld at stock clocks) and Halo 3 (not playable),
    on the ReXGlue SDK (`rexglue/rexglue-sdk`, a XenonRecomp-like recompiler with a runtime) with a native renderer (PM4 ring read on
    its own thread, Vulkan on NVK, then deko3d). Its `docs/performance-history.md` is the best map seen of what paid off.
  - `nx-mod/xenonrecomp-nx`: XenonRecomp for AArch64/GCC (jump tables switched on the low word, more instructions, DLL imports).
  - Others credited there: sa2-nx (Sonic Adventure 2, deko3d renderer guide), naruto-rise-of-a-ninja-nx, Thorhax-deko3d-reference,
    reNut (a Direct3D-level renderer; TCS already knew it), RaymanOriginsRecomp (desktop/Android).
- **NFS:MW's steps and what they mean here:**
  - Already done or tried by us/TCS: one pass instead of tiling, resolves without copies, ZCULL (no gain here: every depth-writing
    draw has an alpha test), inlining/LTO and function ordering (no gain in TCS), PGO (in use), 960x540 scene (our 3/4 scale), GPU
    at 460.8 MHz, shader constants by differences.
  - **New for us, ranked:**
    1. **Native replacements of the hottest main-thread guest functions, with a guard** (their step 7: material and effect setup,
       per-draw matrices, visibility, the D3D state dump, the draw issue; +4 % average, frames of 60 ms or more -70 %). The guard
       runs both versions for the first 50,000-200,000 calls and then 1 in 4,096, uses the original's result while checking, and
       turns the native one off at the first difference; the native code must keep the FMA shapes (GCC fuses the same way) and only
       compare registers read later. Here the main thread holds the handheld frame at 1224 MHz (gameplay 26: span 38.7 ms, CPU
       32.7); candidates from the tick trees (builds 223-227): 82811780 (linked-list walk, ~4 ms own time) under 82495BA8, and
       82769148.
    2. **Shadow cuts** (their step 3): no vegetation in the shadow maps, a cheaper 3x3 PCF (nine samples on one texel collapse to
       one), a shadow pass that does not load the previous contents. Matches the game's own knobs found in build 241 (soft shadow
       sample count, shadow map ranges).
    3. **Texture cache limit, a heap suspect:** without a limit their texture cache grew ~20 MB every 40 s because the game streams
       textures into new addresses; they cap it at 512 MB and release textures unused for 120 frames. Ours: check GL texture count
       and bytes over a session against the heap fall (`[HEAPGL]`, evict_textures).
    4. **The game's busy-waits in its D3D layer replaced by real waits** (their step 5): look for spin loops in the D3D region
       (0x82D00000-0x82D30000) in the main thread's hwprof samples; a spin counts as CPU, so it could hide inside our 32.7 ms.
    5. **The sky dome drawn later in the frame** (~3 ms of their scene): price LOTR's sky pass with `tools/glpass_sum.py`.
    6. **deko3d, revisited:** their deko3d build did not lower the average GPU time but removed the pipeline-creation stalls, raised
       the floor, and shrank the NRO 37 %; shaders come from a library built on the PC from the disc (no compiles on the console).
       For us that would remove the largest stutter (shader compiles, 153 s in 23 min) and Mesa's memory (the heap problem). Still
       the large job of `docs/02-renderer-decision.md`; their `docs/HowToDeko3d.md`, sa2-nx's guide and Thorhax's reference lower
       the risk.
    7. The D3D state of each draw as one marker instead of ~14 PM4 packets (less guest D3D work and parsing; needs the D3D layer
       hooked).
- **Tomorrow's combined test (one build, handheld, open world; requested):** see the handoff's first item.

## Build 242: shadows and god rays through the game's own light settings (letters ( ) | #); the post-process volume knobs found; combined test staged (7 December 2026 morning, run 423)

Next: the planned LOTR leads, documented as they go. No new console logs (the 241p
foliage test is still on the card, not run yet).
- **New tool `tools/serializer_fields.py <fn>`:** lists the fields a TT serializer visits (name string, object offset, stream
  method: 124 byte, 196 float, 180/148 int, 212 vector).
- **Lights (sub_82460A48, r3 = the light, runs at level load):** m_Enabled u8 +12, m_GodRays u32 +44 (read only for data version
  >= 34), m_LensFlare u8 +48, m_EffectIntensity +256, m_LensFlareIntensity +260, m_CoronaIntensity +264, m_GodRayIntensity +268,
  m_GodRayFalloff +272, colours, spot cone, falloff.
- **Shadow settings (sub_82461DE8, r3 = the object):** m_ShadowMapRangeInGame[0..4] floats +752..+768 (cutscene +772..+788),
  m_ShadowFallOffStartInGame +832, RangeInGame +848, m_ShadowBiasInGame +816, m_DynamicCascadesCount +896 (start/end +884/+888),
  m_SoftShadowsEnabled u8 +904, m_SoftShadowsFixedSpread +908, SpreadRatio +916, m_SoftShadowsSampleCount u32 +920, Overlap +924,
  m_ShadowNoiseEnabled +928, m_CastShadowsFromSpecials +940, FromTerrain +941, m_NumRayTracedShadowRays +296.
- **Post-process volumes (editor class registered by sub_82721030; instances not reached yet):** `Do Depth Pre Pass` u8 +224,
  `Do Motion Blur In Split Screen` +225, `Do DoF In Split Screen` +226, `Increased 360 Bloom Range` +227, `Do Motion Blur` +284,
  `God Rays High Quality` +1876, `DOF Slow HD Mode` / `DOF Blur Method` +1888, `DOF Technique` +1912, SSAO radii +1592..+1608,
  `Samples Per Frame` +1648, fog near/far +356/+360. The volume's `Type` (+2660) picks one of 29 effects named by sub_824FCEE8
  (0 God Rays, 1 Bloom, 2 Colour, 3 DOF, 4 Exposure, 5 Tone Mapping, 6 Lighting, 7 Shadows, 8 Soft Shadows, 9 Reflections,
  10 SSAO, 11 Acc Motion Blur, 12 Speed Blur, 13 Motion Blur, 14 Ring, 15 Lens Filter, 16 Water Dist, 17 Vignette, 18 Fog,
  19 Soft Particles, 20 Engine Params, 21 Edge AA, 22 GPAA, 23 Rain, 24 After Deferred Geometry, 25 GammaCorrection, 26 Live
  Reflections, 27 Toon, 28 Exponential Height Fog); the 360's list is the mask 0x8787EB38. Next: find the instances (the class's
  loader through the property descriptors made by sub_82639920) to switch SSAO, depth pre-pass, motion blur and DOF quality.
- **Build 242, letters (lotr_detail.inc; hooks of both serializers record the fields, the once-a-frame tick applies them with the
  last-written check; `[LIGHTS]` lines log every light's god-ray flag and every shadow setting):** `(` soft shadows off, `)` soft
  shadow samples halved, `|` in-game shadow ranges x0.5, `#` god rays off on every light. `LSWTCS_LIGHTAB=mask` (1 2 4 8) forces
  them. Whether the renderer reads these fields live after load is unknown: the console's per-state GPU shows it.
- **Emulator (run 423, `1i375@*6<` / `@*6<()|#`):** script done, level at 208 s, 0 crash lines, swap +1.0 % (noise). Both
  serializers run on the same objects: every light carries the shadow fields (sub_82461DE8 serializes the shadow part of a light,
  sub_82460A48 the light part). The Prologue's ~98 lights: soft shadows 0, god rays 0, samples 13, ranges `5 0 0 0 0`, cascades 3;
  so there `(` and `#` change nothing and `)` `|` write 98 values a switch. The console build logs the first 20 lights, then up to
  200 more with god rays, a lens flare or soft shadows on.
- **Combined test staged (242p + `profiles/lotr-console-combined.env`; replaces the unrun 241p foliage test):** eight states every
  20 s: default, `[`, `]`, `}`, `(`, `)`, `|`, `#`; `LSWTCS_ABTOGGLE` = `]`, `(`, `#`. Handheld, open world by day, 30 min. NRO
  ffc1a999... (58,484,933 B), env.txt 44cc537f... (24,128 B); ELF `keep/lotr-build242p-combined-r242p.elf`;
  `private/console/stage-combined242.json`; read-me `keep/LEIA-ME-combined-242p.md`.
- **E5 (the sky pass) not priced yet:** the open-world session's `[GLPASS]` replays (240p, 36 logged replays from 4234) sum to
  307 ms a replay, with 238 ms in pass 4 (17 draws, the 640-pitch 2x target): a stamp holding a stall (recipe 24), not a cost. A
  clean price needs a dedicated run with a capture in the open world (which pass is the sky, `[GLGPU]` program lines) and GLPASS
  replays away from loads.
- **Post-process volume instances (SSAO, depth pre-pass, motion blur, DOF) not reached:** they are editor-property objects
  (descriptors made by sub_82639920, `li r6` = field offset), loaded by a generic property loader; the class's loader or
  constructor has to be found first (next session).
- **E3 checked on the open-world session's logs (240p, `[GLDRAW]` resource lines against `[HEAP]`): textures are not the heap
  leak.** GL textures peak at 185 MB and are evicted (1772 by the end; count 974 -> 318), render targets 180 MB, arena buffers 83 MB:
  ~450 MB, bounded. Heap in use: 53 MB at start, 1762 MB at replay 150 (the base footprint before any texture), 2903 MB at the end
  (free 186 MB, flat from replay 13200). The nvc0 disk cache keeps 15.5 MB. So of the +1140 MB after replay 150, ~450 is GL
  resources and ~700 MB is unexplained; the likeliest holder is Mesa's per-program state (programs compiled 2553 with eviction;
  `[HEAPGL]` per link 170-260 KB, ~550 MB if none is returned). Next: the emulator loop compiling and deleting the same programs
  while reading `lsw_heap_free_mb` (does glDeleteProgram return anything, and does glthread defer it?).
- **Post-process volumes (SSAO, depth pre-pass, motion blur, DOF):** the class is `PostEffect` ("Level Editor.Lighting"), made by
  sub_826491a0 inside sub_82721030 (called from the class registration list sub_82777680). No direct reader of +1876 (God Rays HQ)
  in the generated code; sub_82AB74F8 copies +1888.. (DOF) of an object at `[r29]` to +912: maybe the renderer's blended
  settings. Instances still not reached.
- **Emulator runs 415-416 re-read (build 238, eviction forced at every check):** heap in use grows with programs *compiled*, not
  with programs alive: run 416 went 1776 -> 2681 MB in use while compiled programs went 30 -> 1025 and live ones stayed ~150-500,
  so ~0.9 MB stays behind per compiled program after glDeleteProgram; "heap now" after each eviction equals the figure before it.
  Our side deletes its shader objects (evict_stages_locked, program_build) and the freed memory would show as "inside" free space,
  which stays small: the memory is held, not fragmented. Holder unknown (Mesa's per-program state, glthread, or a cache of ours).
- **Build 243 (diagnostic only): `LSWTCS_GLLEAKTEST=N`** builds the first program after replay 1500 N more times (links only,
  stages shared), deletes them, then N times with fresh shader objects (compile + link), deletes them, and prints the heap after
  each step (`[LEAKTEST]`): separates link from compile and shows whether deleting returns anything. Run 424 (emulator) runs it.
- **Run 424 (`LSWTCS_GLLEAKTEST=100`):** stalled the game (the test runs inside a program the frame waits for; 200 builds took
  longer than the run): timeout, level not reached, 0 crash lines. **Run 425 (`=20`):** `[LEAKTEST] 20 programs at replay 1990: links
  only +9.8 MB, after deleting them +0.0 MB (kept 502 KB each); compile + link +79.1 MB, after deleting them +0.0 MB (kept 4052 KB
  each)`. Deleting returns nothing to newlib. Caveat: rpmalloc (every small allocation, `rpmalloc_switch.c`) keeps freed memory in
  its per-thread and global caches and never hands it back, so newlib's "in use" cannot fall either way. Build 243b adds a third
  round (fresh compiles after the deletes): if rpmalloc reuses the freed memory it grows less than the second round (run 426).
- **Run 426 (build 243b, `LSWTCS_GLLEAKTEST=20`, emulator, 0 crash lines; `private/runs/run426-build243b`):** `links only +0.7 MB,
  after deleting them +0.0 MB (kept 35 KB each); compile + link +65.6 MB, after deleting them +0.0 MB (kept 3359 KB each); again
  after the deletes +10.1 MB`. The third round (20 fresh compiles after the deletes) grew 6.5 times less than the second: **rpmalloc
  reuses the memory of deleted programs.** So the "nothing returned" of runs 415-416 and 425 is mostly rpmalloc's accounting (its
  caches keep freed spans; newlib's "in use" never falls), and eviction does keep the heap down by reuse. Still ~0.5 MB per fresh
  program is not reused (10.1 MB / 20), which fits the ~0.9 MB per compiled program of runs 415-416 in size; holder unknown
  (Mesa's in-memory shader cache keyed by source, or rpmalloc's per-thread caches holding spans freed on another thread).
  Consequence: the heap risk is the slow per-compile residue plus the peak of live programs and resources, not a full leak of each
  program; the next measurement is the residue over a long session (compiled count against heap, eviction on and off).

## Build 244 (reverted): writing the post-process volume flags crashed the game; the instances found are not what the offsets describe (7 December 2026)

The 242p combined test ran on the console meanwhile.
- **Where the volumes are built:** the class "PostEffect" (name string right after its vtable data at 0x8213ADA0) has the
  constructor sub_8271DE10 (sets the vtable 0x8213ADA0), called only by the factory sub_82720F90, whose address sub_82721030 builds
  (the class registration); the destructor sub_8271DF00 sets the vtable again and may free. Methods sub_82714D40 and sub_82716500
  read the `Type` at +2660 (sub_82714D40 tests type 26, Live Reflections). The property descriptors of `Do Depth Pre Pass` (+224) and
  `God Rays High Quality` (+1876) share one descriptor class (r26 in sub_82721030), so both are bool bytes.
- **Build 244 (emulator only):** hooks on the constructor and destructor kept a list of instances (vtable checked before each read
  or write); the tick logged each instance 30 frames after construction and wrote letters '`' (+224 off), ';' (+284 off), '\''
  (+1876 off).
- **Run 427 (letters cycling every 15 s): crashed before the level** (146 s, guest stack in sub_82622FD0 under sub_82632060 /
  sub_8261F890 / sub_826149C0; the emulator exited). **Run 428 (same build, `LSWTCS_PFXAB=0`, nothing written): level at 174 s,
  0 crash lines.** So the writes caused the crash. Every logged instance read `Type` 0 and bytes such as 150, 105, 61, 252 and
  floats like 1e-45: the offsets of sub_82721030's descriptors do not describe these objects 30 frames after construction (the
  fields are filled later, belong to a sub-object, or the objects die without our destructor hook: freed memory keeps the vtable
  word). Build 244 is reverted; ELF `keep/lotr-build244-emu.elf`, runs `private/runs/run427-build244`, `run428-build244`.
- **What would be safe next:** no writes into objects whose lifetime we do not own. Find the code that *reads* these flags when the
  post chain runs (e.g. the depth pre-pass's caller in the renderer) and decide there, inside the game's own call, or read the
  property loader to learn when the fields are filled. Not started.
- **Crowd zone (for the Wii scale):** `Krawlie Zone` / `Crawlie Zone` are registered by sub_827F0890 with no factory address (unlike
  PostEffect), so the zone is likely a member struct (`m_NuMechKrawlieZone`) inside another object, not a class with its own
  constructor; `MechKrawlieManager` has a vtable-like table just before its name at 0x82013380. Instances not reached.

## Console combined test 242p analysed: the open world already has soft shadows and god rays off; no letter measurable; the chain, not the GPU, holds the frame (7 December 2026)

Logs of that session (no visual verdict given, no `[ABTOGGLE]` presses). Session 656 s, handheld, CPU 1224 /
GPU 460.8 / memory 1600 MHz the whole time, SoC 29 -> 38 C; 33 A/B windows of 20 s (3-5 per state); the camera stood still from
replay ~3800 to ~10000 (`[CAMPROBE]` matrices equal), which gives load-matched windows. No crash; heap at the end 2801 of 3090 MB in
use, free 288 MB (2293 programs compiled, 637 in use, textures 133 MB). Logs: `private/runs/console-combined-build242p` (ELF
hardlinked, LZX).
- **The letters had nothing to cut in the open world:** all 20 shadow settings logged read `soft 0, samples 13, ranges 5 0 0 0 0,
  cascades 3` and all 20 lights `god rays 0, lens flare 0` (and no light with god rays, lens flare or soft shadows on appeared, which
  would have been logged beyond the 20). So `(` and `#` wrote nothing, `)` halved the sample count of disabled soft shadows, `|`
  halved cascade 0's range 5 -> 2.5. `[LIGHTS] letters mask 0 (was 4): 5 written, 182 dropped (changed under us)`: the game rewrites
  these fields (streaming), so a letter's values do not last anyway. Grass patches log `far clip 5`; `}` changed no draw count.
- **Draws and passes are the same in every state** (still view: 3305-3312 plain draws, 2.09-2.11 M vertices, 17 clear rectangles,
  11 quads, 45 resolves). frames/s 17.9-18.0 in most windows whatever the state.
- **GPU time is noise here:** inside one state at the still view the frame's GPU jumps 28.7 -> 36 ms with the same draws (default
  window at replay 5827); program CA401B6251137308's time ranges 2.0-9.5 ms a frame across windows. `tools/glgpu_parts.py` made
  every letter look 7-17 ms "worse" than the default, whose 3 windows happened to be the low ones (29.2, 29.0, 29.7 ms). New tool
  `tools/glgpu_windows.py` (recipe 46) prints windows in time order with GPU ms per 1000 draws; with 2-5 windows a state nothing is
  shown.
- **Who holds the frame:** swap-to-swap ~55 ms at ~3,310 draws; per replay CPU (`[THREADCPU]` medians) render thread ~35 ms, main
  (guest 0) ~31, ring walk (sched 7) ~32, Mesa worker ~25; GPU 29-50 ms. The open world is held by the chain from the game's frame to
  the GPU (render thread + Mesa), as in docked, not by the GPU; GPU cuts cannot raise frames/s here. State `[` showed lower CPU on
  every thread (render 23.1, main 27.0, sched 7 24.8, Mesa 18.0) but over 4 windows that include the turn and the scene change; not
  shown.
- **Conclusion for docs/08:** E2 (shadow and god-ray cuts through the game's settings) is closed for the open world: those effects are
  already off. The ceiling is CPU-side: render-thread replay work, Mesa's worker and the guest main thread (E1 guarded native
  replacements; the render thread's bind 7.0 ms and program 4.5 ms a replay in `[GLPROF]`).
- **Verdict on `[` / `]` (7 December 2026): no difference seen in the foliage.** Neither goes in the play default; the jagged
  foliage is not helped by a mip bias (its cause is the alpha test's edge, not texture detail; alpha-to-coverage or a wider alpha
  edge would be the next idea, untested).

## The CPU-side plan after 242p: what is left for 30 frames/s (7 December 2026, in progress)

Next: what is left, documented.
Where we are (console, handheld): Prologue level ~26 frames/s (38.7 ms; 30 needs -15 %), open world ~18 (55 ms; needs -40 %). In
the open world each frame costs (CPU a replay, 242p): render thread ~35 ms, main ~31, ring walk (sched 7) ~32, Mesa worker ~25; the
GPU 29-50 ms. Ranked work (estimates, nothing measured yet):
1. **Fewer GL calls a draw (our render thread and Mesa's worker both pay per call).** The constants are already one arena uploaded
   once a frame; what repeats is the binding: each draw rebinds up to 7 ranges of the arena (gl_backend.cpp draw loop, step 4:
   blocks 0 sys, 5 clip planes, 1 VS floats, 2 PS floats, 3 bools, 4 fetch, 6 fetch-derived), skipping only identical ones
   (`g_sc.bind_ubo`). 242p `[GLPROF]`: ubo changes 9,811, textures 754, programs 519 a replay over ~3,300 draws; RP_BIND (program +
   ranges + texture units) 7.0 ms of the render thread's 49 ms replay. Ideas: fewer blocks (sys + clip + bool + fetch + derived are
   fixed-size: one range instead of five if the record lays them out together), then measure RP_BIND and Mesa's CPU.
2. **The threads wait on each other:** swap-to-swap 55 ms while no thread spends more than ~35 ms CPU; find which wait is on the
   frame's path (`[CHAIN]`, recipe 37) and overlap it.
3. **E1 guarded native replacements** of the hottest main-thread functions (NFS:MW +4 % average, long frames -70 %).
4. **E6 deko3d** in place of Mesa (removes Mesa's worker and shader compiles; weeks of work; NFS:MW 30-35 frames/s handheld).
- **The frame's path in the open world is our render thread's replay** (242p `[CHAIN]`: game 54.7 ms = swap-to-swap, replay 47.5 ms
  wall in every state; waitprev 0). `[GLPROF]` parts of the 47.5 ms: **plan 12.5**, bind 6.5-7.0, resolve 4.7, units 4.4, program
  4.3, loop 2.7, state 2.1, sampler 2.1, draw 1.9, rt 1.5. hwprof (render thread, 60,299 samples): plan_untile 15.5 % (self 35 % of
  it; XXH3_hashLong 29 %, lsw_gl_tile_system_key 19 %, XXH3 64 8 %, XXH3 129-240 6 %), plan_dead_work ~4.6 % (draw_color_targets
  21 % of it, hash-set lookups). plan_untile builds a key per draw (draw_base_key + draw_tile_key) by hashing its VS and PS float
  blocks (up to 8 KB each), bools, fetch constants, index data and vertex ranges: ~3,300 draws a frame.
- **Build 245: plan_untile's key memo** (gl_backend.cpp before draw_base_key): one XXH3 per distinct arena range (offset, size >= 128)
  and per system block a frame, kept in a 16k-entry table cleared by generation when the frame's serial changes; a draw's key mixes
  the 64-bit hash instead of the bytes (keys are compared only within one frame). `LSWTCS_GLKEYMEMO=0` or state letter `` ` `` turns
  it off. `[KEYMEMO]` every 600 replays: lookups, hits, MB not hashed again. Emulator run 429 (A/B memo on / off) is running.
- **Run 429 (build 245, emulator, `perf` D and D`` ` `` every 15 s; `private/runs/run429-build245`):** level at 184 s, 0 crash lines,
  swap p50 27.3 / 27.5 ms (same). `[KEYMEMO]`: 59-66 % of the lookups hit, ~0.8 MB a replay not hashed again (e.g. 489.6 MB over 600
  replays). The emulator's RP_PLAN is 2.4-3.4 ms in both states (its host hashes fast; Prologue, not the open world), so the console
  decides; expected 1-3 ms of the render thread, small. Default on (`` ` `` or `LSWTCS_GLKEYMEMO=0` off).
- **Console test 245p staged next (open world, handheld):** default, `` ` `` (memo off), `$` (glthread pipeline: two frames in flight;
  gameplay 25 in the Prologue +3.8 %, not shown, when the GPU held the frame; in the open world the render thread holds it, so it may
  pay more), `` $` ``. Profile `profiles/lotr-console-render.env`.

## Console test 245p analysed: the open world's frame is the guest turn, not the render thread; the key memo and the glthread pipeline gave nothing (7 December 2026)

Logs: the new proposed test. Session 570 s, handheld, 4-core forwarder, CPU 1224 / GPU 460.8 / memory 1600
MHz, no crash, no hitch in the still parts; 29 A/B windows of 20 s (the four states in shuffled order). The camera stood still in
three places (frames.log turn 0): 140-260 s at 8,483 recorded draws, 280-400 s at 8,907, 440-520 s at 11,160 (heavier spots than
242p's 3,300). Logs: `private/runs/console-render-build245p` (ELF hardlinked, LZX).
- **frames/s per still block (one number per 20 s window):**

  | Block (draws) | default | `` ` `` (memo off) | `$` (pipeline) | `` $` `` |
  |---|---|---|---|---|
  | 8,483 | 13.51, 13.62 | 13.63 | 13.61, 13.55 | 13.61 |
  | 8,907 | 13.07 | 13.08, 13.12 | 13.06 | 13.13, 13.10 |
  | 11,160 | 10.49, 10.48 | 10.51 | (camera moving) | 10.53 |

  Windows of one block agree within +-0.4 %: no state moves frames/s. The frame costs ~8.6 ms per 1000 recorded draws (73.5 ms at
  8,483, 95.4 at 11,160).
- **The memo cut nothing.** RP_PLAN with / without it, same block: 18.41, 18.41, 18.52, 18.51 against 18.27, 18.22 ms (8,483 draws);
  19.09 against 19.12 (means, 8,907); 24.35, 24.40 against 24.12, 24.02, 24.10 (11,160). `[KEYMEMO]` 52 % of lookups hit, ~3 MB a
  replay not hashed again, yet hashing stayed ~10.5 % of the render thread's hwprof samples (memo on: XXH3 7.9 % + key_memo 2.7 %;
  off: XXH3 10.4 %): the memo's own lookups took what the saved hashes gave. **Off by default from build 246** (`LSWTCS_GLKEYMEMO=1`
  or letter `` ` `` turns it on; the letter's meaning flipped).
- **The pipeline `$` cut nothing:** frames/s equal; the render thread's CPU -1 ms, Mesa's worker +7-8 ms CPU a replay (32.9 -> 40.8),
  `fence` 0.9 -> 0 ms. Stays off (it also adds a frame of input latency).
- **Why: the render thread is not on the frame's path; 242p's reading was wrong.** `[CHAIN]` at 8,483 draws: swap-to-swap 73 ms, game
  (posted..next swap) 73, replay 66, and the render thread idle at 60 of 60 posts in every state: it finishes ~7 ms before the game
  posts the next frame (recipe 37). 242p showed the same (replay 47.5 of 55 ms, idle 60/60) and was read as "the frame's path is the
  render thread's replay"; build 245's memo and the `$` test were built on that reading.
- **The frame is the guest turn (the guest threads that run one at a time).** `[PARALLEL]`, heavy ticks: the turn held 95-98 % of the
  time, 3+ threads waiting for it 29-36 %, sched 7 waiting 37-43 %. CPU a replay at 8,483 draws (`[THREADCPU]`, default): sched 7 (the
  game's render job, entry 8244C688) 39.4 ms and sched 1 (D3D's thread 82D1CB50) 26.3 ms: ~66 of the 73 ms is turn work. The main
  thread (free, 30.3 ms of CPU) waits 39.7 ms a replay on the game's D3D lock CS 83010AB4, held by sched 7 at 824EB12C (`[CSWAIT]`):
  it waits for the render job, which waits for the turn. At 11,160 draws: sched 7 49.0 + sched 1 37.4 = 86.4 of 95 ms; main 36.7 of
  CPU and ~55 waiting.
- **What the turn does (hwprof, heavy band, default state):** sched 1 is almost all our walk and record at the ring-space waits
  (pm4_extract_ib 21.5 %, gpu_record_draw_impl 11.8 %, gpu_shm_track 8.7 %, memmove 8.6 %, fill_fetch_derived 5.6 %, prepare_full
  5.1 %, pack_floats 4.4 %, get_shader 3.2 % of its turn samples). sched 7 (`tools/hwprof_classes.py --sched 7`): guest code 53 % of
  its samples, our runtime 28.6 % (pm4_extract_ib 4.5, gpu_record_draw_impl 3.8, memmove 2.7, gpu_shm_track 1.9, prepare_full 1.9),
  blocked 18 %. So ~39 ms of the ~66 ms turn is our walk and record (~4.6 us a recorded draw) and ~27 ms the game's own submission.
- **The other chains:** the render thread 51.6 ms of CPU in a 66 ms replay (plan 18.4, bind 8.3, units 6.8, program 6.5, resolve 4.7,
  loop 4.1, sampler 3.5); the GPU draws..present 45.7 ms with a 30.3 ms idle gap (`[GLSPAN]`); Mesa's worker 33 ms. Cores
  (`[THREADS]`): core 0 the turn ~89 %, core 1 render 70 % + main 41 %, core 2 Mesa 48 % + arena copy 7 %, core 3 XAudio 12 %
  (~88 % idle).
- **Heap:** 360 MB free at the end (2,210 programs compiled, 578 in use, textures 83 MB). One GPU submit took 7.7 s at the scene
  load (replay ~3,720).
- **For 30 frames/s:** at these spots three chains sit together (turn ~66-70 ms, render replay ~66, main 30 + its wait); 30 frames/s
  needs each under ~30 ms, about -55 % on the turn and on the render thread at once. Cuts of a few ms do not show; the turn needs its
  walk and record off it (core 3 is idle), and the render thread a cheaper plan.
- **Build 246 (source only, not built):** the key memo off by default (`gl_backend.cpp`; `LSWTCS_GLKEYMEMO=1` or `` ` `` on).
- **Run 430 (build 245, emulator, `perf` default against `W` every 15 s, `LSWTCS_WALKOFF_MIN=256`, `LSWTCS_WALKOFF_CORE=1`;
  `private/runs/run430-build245`):** `W` still works on today's code (off since build 212): level at 204 s, done at 294 s, 0 crash
  lines; `[WALKOFF]` 4,400-6,600 IBs off the turn per 5 s, 2.2-3.3 s of each 5 s off it, rejoin 0.01 ms on average. Swap p50 28.9
  against 29.1 ms (the Prologue in the emulator, where the turn is not the wall): no speed verdict here.
- **Console test 245p-turn staged (same NRO 19585e75...; env.txt 22da085e..., 24,756 B; `profiles/lotr-console-turn.env`, read-me
  `private/console/keep/LEIA-ME-turn-245p.md`):** open world, handheld, 4-core forwarder, ~5 min still then ~5 min free; states
  default, `W` (walk off the turn on core 3, `LSWTCS_WALKOFF_CORE=3`), `>` (CPU 1785 MHz, to price the CPU chains), `W>`; the key
  memo off in all states. Read: frames/s per still block (`tools/still_windows.py`), `[PARALLEL]` turn held per state, `[WALKOFF]`,
  `[CSWAIT]`, `[CHAIN]` idle at post (with the turn relieved the render thread, ~7 ms behind, may become the wall),
  `tools/window_chains.py`.

## Console test 245p-turn analysed: `W` (walk off the turn on core 3) is a loss, -33 %; the CPU at 1785 MHz +27.5 %; three CPU chains tie in the open world (7 December 2026)

Logs brought. Session 572 s, handheld, 4-core forwarder (mask 0xF), CPU 1224 MHz (1785 in `>`
windows) / GPU 460.8 / memory 1600, key memo off (`LSWTCS_GLKEYMEMO=0`), no crash; 29 windows of 20 s. Still view 160-520 s at
~5,930 recorded draws (~3,400 GL draws), camera turn 0. Logs: `private/runs/console-turn-build245p` (ELF hardlinked, LZX).
- **frames/s per window in the still view (`tools/still_windows.py`):** default 17.21, 17.02, 17.05, 17.20 (mean 17.12); `>` 21.48,
  21.96, 21.93, 21.99, 21.78 (21.83, **+27.5 %**, shown); `W` 11.37, 11.61, 11.60, 11.14 (11.43, **-33 %**, shown); `W>` 15.63,
  12.23, 15.93, 15.95, 13.80 (14.71: -33 % against `>`). Windows of one state agree within ~1 % (W> within 13 %).
- **Chains per state (`tools/chain_states.py`, `cswait_states.py`, `tools/window_chains.py`), medians:**

  | State | swap-to-swap | replay (render idle at post) | main's D3D-lock wait | CPU a replay: render / main / sched 1 / sched 7 / Mesa |
  |---|---|---|---|---|
  | default | 57.5 ms | 50.5 (60/60) | 19.4 | 35.6 / 34.3 / 17.6 / 33.1 / 28.6 |
  | `>` | 45.0 | 40.9 (60/60) | 12.9 | 30.1 / 29.0 / 13.5 / 25.9 / 21.4 |
  | `W` | 85.0 | 45.6 (60/60) | 51.9 | 32.4 / 32.2 / 18.6 / 31.0 / 27.4 |
  | `W>` | 61.0 | 35.7 (60/60) | 45.1 | 26.1 / 25.5 / 13.8 / 24.2 / 20.6 |

- **Why `W` loses:** the walk is on the serial path: the game's submitting thread (sched 7, holding the D3D lock) waits for ring
  space, so the walk has to finish before it goes on, wherever it runs. Off the turn it overlaps nothing: the turn is held only
  ~50 % in windows with `W` (95-98 % without), sched 7 spends 43 % of its samples off the turn, 58.5 % of those blocked, and 6.2 % in
  `svcSetThreadCoreMask` (moving to core 3 and back, ~600 IBs a second); `[WALKOFF]` 1,600-4,000 IBs and 2.3-3.9 s of each 5 s off
  the turn. Main's lock wait rises 19.4 -> 51.9 ms. Third loss for this idea (run 232's async walker, gameplay 11's `W` on core 1).
  `W` stays off.
- **`>` shortens every CPU chain** (swap 57.5 -> 45.0 ms; CPU a replay x0.75-0.85 for a clock x1.46, the rest memory-bound): the
  open world here is CPU-bound on all three chains at once. Not the default: handheld stays at most 1224 MHz unless the player
  knows (docked clocks in handheld without the player knowing would not be right, 6 December).
- **Three chains tie at 1224 MHz (default, ~5,930 draws):** the turn sched 7 33.1 + sched 1 17.6 = 50.7 ms; the render thread's
  replay 50.5 ms of wall for 35.6 of CPU; the main thread 34.3 of CPU + 19.4 waiting for the D3D lock. A cut to one chain alone cannot
  show; that is why `W` (turn) and the memo / `$` (render) in 245p moved nothing or lost.
- **The render thread's ~15 ms of waits inside the replay are Mesa's** (hwprof, render, default state, blocked samples by chain):
  31 % idle between replays (outside the replay), ~33 % `util_queue_add_job` in `_mesa_glthread_flush_batch` (the glthread queue full:
  the render thread produces faster than Mesa's worker consumes; under BindBufferRange and DrawElements), ~24 % `_mesa_glthread_finish`
  (a call that needs a sync; its GL caller is cut off the 8-frame stack in 91 % of samples; FenceSync in 8 %). So the render chain is
  the render thread and Mesa's worker together; with no glthread finishes the replay would approach its CPU (~36 ms).
- **What is left for 30 frames/s in the open world (33 ms):** all three chains -35 to -40 % at 1224 MHz. At 1785 MHz the same chains
  sit at ~41-45 ms (21.8 frames/s). Options, none small: (1) the render chain: find and remove the glthread finishes (a per-call census
  first), or replace Mesa (E6 deko3d, no worker and no finishes); (2) the turn: a cheaper walk and record per draw (sched 1's samples:
  pm4_extract_ib 21.5 %, of it the NEON register copy and guest loads; the IBs are re-read for predicated tiling), or run guest threads
  beside the turn (B2); (3) the main thread: its own 34 ms (flat guest code; E1).

## Runs 431-434: census of glthread finishes per GL call; a framebuffer made every replay (letter `;`); build 246 (camera Y not inverted); test 246p-sync staged (7 December 2026)

- **Run 431 (build 245, emulator, `perf` still view, default state, 60 s; `LSWTCS_GLSYNCLOG=1`, the console's GPU timers
  `LSWTCS_GLGPUPROF=150` and `LSWTCS_GLGPUSPAN=1` as in the play profile, `LSWTCS_GLKEYMEMO=0`):** 0 crash lines, in the level at
  164 s. `[GLSYNC] per replay` (the calls glthread cannot queue: `_mesa_glthread_finish_before` hook; counts hold for the console,
  times do not; top 8 a line, so rare calls are undercounted), `tools/glsync_states.py`, level lines:

  | Call | a replay | ms waited a replay (emulator) |
  |---|---|---|
  | GenFramebuffers | 0.86 | 2.21 |
  | FenceSync (arena fence + GPU-queue cap fence) | 2.00 | 0.87 |
  | CompressedTexSubImage3D (texture uploads) | ~1 | 0.08 |
  | ClientWaitSync | 2.00 | 0.04 |
  | MapBufferRange + UnmapBuffer (arena upload) | 1.0 + 1.0 | 0.02 |
  | GetQueryObjectui64v / GetQueryObjectiv (GPU timers, diagnostics) | 38 / 3 | ~0 |

  Shader queries (GetShaderiv / GetProgramiv) only for new programs (`[GLSYNCLONG]`: 8 waits of 0.2-4 s at area loads). **The
  replay's first finish pays for the whole queue** (the rest find it nearly empty).
- **Build 246 (emulator build, NACP unchanged):** the key memo off by default (`LSWTCS_GLKEYMEMO=1` or `` ` `` on); **the right
  stick's Y no longer inverted** (7 December: the camera came inverted by default, which was unwanted;
  `win32_switch.cpp` `map_full`, LOTR only; `LSWTCS_INVERTY=1` inverts it again; TCS keeps its inversion, `=0` there); DIAG
  `LSWTCS_GLFBOLOG=1`: `[GLFBO]` lines (first 400 after replay 3000) for textures made / freed and framebuffers made, with size,
  format and caller offset from `fbo_log_now`.
- **Run 432 (build 246, emulator, default state, `LSWTCS_GLFBOLOG=1`):** 0 crash lines. After the level's own targets (replay 3830),
  every replay made one single framebuffer, alternately for textures 171 and 172 (1280x720 RGBA8), from `blit` (gl_rt.inc:456), and
  no texture was freed. 171 and 172 are hand-over views (`[HANDOVER] view 171 of storage 7`, `view 172 of storage 170`, 540
  storage rows): the G-buffer composite's region hand-over (`*`, build 235) finds the composite already handed over and calls
  `forget_fbos_of` on its view, which is not deleted (views live in `g_storage_views` until their storage goes); the next blit into
  the view makes its framebuffer again.
- **Letter `;` (build 246; `LSWTCS_GLKEEPVIEWFBO=1`):** a hand-over whose destination is already handed over keeps the view's
  framebuffers (`gl_rt.inc` `keep_view_fbo`, both `resolve_hand_over` and the region path). Off by default (not measured on the
  console).
- **Run 433 (build 246, emulator, default against `;` every 10 s, 120 s, sync census and GPU timers on):** 0 crash lines; swap
  26.3 against 26.5 ms (emulator, noise). Per state: GenFramebuffers 0.81 -> 0.00 a replay; **the wait moved to the next finish,
  FenceSync 0.82 -> 2.34 ms**; total waited 3.48 -> 2.57 ms a replay (the default's 0.65 ms of shader queries are loads).
- **Run 434 (build 246, emulator, `;` against `;$`, same settings):** 0 crash lines (the load to the level took 439 s, 194-198 s in
  runs 432-433; emulator). With `;$` no finish is left a replay: FenceSync, ClientWaitSync, Map/Unmap 0 (on the worker), the GPU
  timers' queries ~0 ms; what remains are texture uploads (CompressedTexSubImage3D ~1 a replay, 0.11 ms) and new programs. Waited
  2.62 -> ~0.15 ms a replay without the program compiles. Swap +2.7 % for `;$` (emulator, GPU-bound there; not a verdict).
- **Why `$` alone gave nothing in 245p:** besides the turn holding the frame, the GenFramebuffers still drained the queue every
  replay. A render-chain cut needs `;$` together; it shows in frames/s only when the turn and the main thread fall too (245p-turn:
  three chains tie), so the console test reads the render thread's replay wall and `[GLSYNC]` per state, not frames/s alone.
- **Build 246p (PGO, `build/switch-pgo3`, NACP 0.0.1-r246p; NRO 7abc73c0, ELF `keep/lotr-build246p-sync-r246p.elf` 4d20e228)**
  and **test 246p-sync staged** (`profiles/lotr-console-sync.env`, `private/console/stage-sync246.json`, read-me
  `keep/LEIA-ME-sync-246p.md`; env.txt 6d820057): open world, handheld, ~5 min still then ~5 min free play, states default, `;`,
  `;$` every 20 s, `LSWTCS_GLSYNCLOG=1`. Read the render thread's replay wall and `[GLSYNC]` per state (frames/s expected equal),
  and a verdict on the right stick's Y.
- **Run 435 (build 246p, the staged PGO NRO, emulator `level`, state `;$` throughout):** in the level at 281 s, 0 crash lines;
  the pipeline on from replay 0. Logs `private/runs/run435-build246p`. Runs 431-434 archived as `private/runs/run431-build245`,
  `run432-build246a` (the `[GLFBO]` build, before `;`), `run433-build246`, `run434-build246` (ELFs kept, LZX).

## Console test 246p-sync analysed: `;` moves the render thread's wait, `;$` removes it (-3 to -4 ms of replay), frames/s unchanged as predicted; the turn's split (7 December 2026)

Logs: 246p-sync. The next test should cover more; a higher
overclock is approved, but only if it reaches 30 frames/s. Session 452 s, handheld, 4-core forwarder (mask 0xF), CPU 1224 / GPU 460.8 /
memory 1600, 0 crash lines; 23 windows of 20 s. Logs: `private/runs/console-sync-build246p` (ELF hardlinked, LZX).
- **Frames/s, two still blocks (`tools/still_windows.py`):** ~6,070 recorded draws (120-200 s): default 17.27, `;` 17.20, `;$`
  17.31 / 17.22. ~9,800 recorded draws (260-420 s): default 11.59 / 11.73 / 11.68 (11.67), `;` 11.68 / 11.74 (11.71), `;$` 11.67 /
  11.69 / 11.74 (11.70). No difference, as predicted (the turn holds the frame; 245p-turn).
- **The render thread (`tools/window_chains.py`, medians of 60-replay lines):** ~3,530 GL draws: replay default 48.2-48.4 ms, `;`
  48.7, `;$` 44.2 / 44.6. ~5,810 GL draws: default 70.9 / 70.9 / 71.4, `;` 70.6 / 70.9 / 70.6, `;$` 69.6 / 67.4 / 67.2 (-3.0 ms,
  -4 %). The `[GLPROF]` stages show the move: "resolv" 4.4-4.9 ms (default) -> 0.5-0.8 (`;`, `;$`), "fence" 0.8 (default) -> 3.7-4.2
  (`;`) -> 0.65-0.78 (`;$`). Mesa's worker +9 ms of CPU with `;$` (36.4 -> 45.3 a replay), as 245p.
- **`[GLSYNC]` on the console (`tools/glsync_states.py`):** waited a replay: default 5.30 ms (GenFramebuffers 0.87 a replay 3.58 ms,
  FenceSync 2 x 1.34), `;` 5.51 (FenceSync 4.01; program queries 1.2 at loads), `;$` 0.36 (texture uploads 0.24). Same ranking as the
  emulator (runs 431-434).
- **The turn at ~9,800 recorded draws (default):** CPU a replay sched 7 45.4 + sched 1 29.7 = 75 ms of an 85.7 ms frame; render 55.9,
  main 39.0, Mesa 36.4. hwprof, sched 1 + 7 (`tools/hwprof_lines.py`, new): blocked 23.6 %, guest code 29.7 %, our runtime ~46 % of
  samples, i.e. ~29 ms of game code and ~46 ms of our walk, record and draw preparation a replay. Largest runtime parts (ms a
  replay, estimated from shares): pm4_extract_ib ~9 (the register block copy ~3), gpu_record_draw_impl ~5.4, memmove ~4 (pack_floats'
  run copies, record copies), gpu_shm_track ~3.8, prepare_full 2.6, fill_fetch_derived 2.3, get_shader 1.8, pack_floats 1.7, memcmp
  1.5, memset 1.2, get_glsl 1.0. Tile repeats are already copies (TILESKIP). No single function is large; a 30 frames/s turn here
  (33 ms) would need -56 %.
- **Where 30 frames/s stands (handheld):** the Prologue (gameplay 26, 237p): 24.98 frames/s, the main thread's span 38.7 ms holds
  it, GPU 30.1 ms at 3/4; `>` there was estimated to reach ~30 but never measured. The open world: 17.3 / 11.7 frames/s (light /
  heavy spot) at 1224, 21.8 at 1785 (light spot); every CPU chain needs -35 to -56 %. A higher clock is now acceptable if it
  reaches 30: next test measures CPU 1785 and GPU 768 MHz (the docked clocks) in a level and in the open world.
- **Defaults unchanged:** `;` and `;$` stay letters (no frames/s gain; `$` costs a frame of input latency and +9 ms of Mesa CPU).

## Build 247: the GPU at 768 MHz in handheld as letter `'`; test 247p-clocks staged (7 December 2026, run 436)

- **Letter `'` (build 247, `hw_monitor.cpp` `lsw_gpu_clock_set`):** the GPU at 768 MHz in handheld (the docked clock;
  `LSWTCS_GPUMHZ` picks 537 / 614 / 691 / 768), set through clkrst after the apm configuration, as the CPU's `>`. Handheld only; the
  monitor re-applies it if the system changes it; the CPU's thermal guard (`LSWTCS_CPUCLK_MAXC`, 70 C) drops both for the rest of the
  launch; leaving the letter puts back the clock read before the first change. Off by default (an overclock: acceptable only
  if 30 frames/s is reached).
- **Run 436 (build 247, emulator, `perf` default against `>'` every 10 s, 60 s, `LSWTCS_GPUPROFLOG=1`):** 0 crash lines, in the level
  at 192 s. The emulator's monitor is off (no `[CLOCK]`), so the clock calls are not exercised there; the console's `[CLOCK]` lines
  will show them. Swap numbers not comparable (a PGO build ran beside it). Archived `private/runs/run436-build247` (ELF, LZX).
- **Build 247p (PGO, NACP 0.0.1-r247p; NRO 50e89689, ELF `keep/lotr-build247p-clocks-r247p.elf` 010c5e04) and test 247p-clocks
  staged** (`profiles/lotr-console-clocks.env`, `private/console/stage-clocks247.json`, read-me `keep/LEIA-ME-clocks-247p.md`;
  env.txt f06a3776): handheld, the open world still ~4 min at the 245p spot, then a story level still ~4 min and ~4 min of free
  play; states default, `>`, `'`, `>'` every 20 s; `[GPUWALK]` on. The question: does any state reach 30 frames/s, and where.

## Build 248: the shadow cascades skipped at record as letters `"` and `\`; the frame's draws by pass kind; test 248p-shadows staged (7 December 2026, runs 437-438)

Question: only one session for the overclock? Is there anything else worth cutting or testing that could raise
performance beyond the overclock?. The staged 247p-clocks (not run) is replaced by 248p-shadows, which keeps its clock
states and adds the shadow letters.
- **Why draws, not per-draw cost:** in the open world every CPU chain grows ~10 ms per 1000 draws, and the turn's runtime part is
  spread thin (`tools/hwprof_lines.py` on 246p-sync's default state, sched 1 + 7: the largest line is pm4_extract_ib's register block
  copy, 3.1 % of samples and already a NEON copy; gpu_shm_track already has the clean-page fast path). Per-draw micro-cuts would give
  a few percent each; fewer draws cut the turn, the render replay and the main thread's lock waits at once (recipe 49).
- **The frame's draws by pass kind (`tools/glpass_kinds.py`, new):** 246p-sync's open world (48 logged replays at ~3,460 GL draws):
  shadow cascades 36.3 % (316 + 502 + 438 a frame), depth pre-pass 17.3 %, G-buffer 24.6 %, an early 1280-pitch pass 16.5 %
  (573 draws, resolved to 512x512 then 256 / 128 / 64: a scene render with a mip chain, probably the water reflection; the image has
  `Live Reflections`, `ReflectionZone` strings; not followed yet), other 5.3 %. The emulator's Prologue level (run 431): shadows
  54.3 % (1,034 of ~1,800), no early pass. So the cascades are the largest kind in both places.
- **The game's own shadow settings (not usable yet):** NuLightDescNextGen's serializer sub_82461DE8 (field names from the image,
  r29 the object): m_ShadowMapRangeInGame[0..4] floats +752..+768, Cutscene +772..+788, m_OccluderPixelThreshold[0..3] floats
  +732..+744, m_EnableDynamicCascadeSizes u8 +883, m_DynamicCascadesStartDistance / EndDistance / EndFactor floats +884 / +888 /
  +892, m_DynamicCascadesCount u32 +896, m_CastShadowsFromSpecials / FromTerrain / m_OnlyCastShadowsIfPlayerIsInVolume u8 +940 /
  +941 / +942, m_SoftShadowsEnabled +904. sub_82461B60 copies the whole desc (called by the copy constructors sub_824F3638 and
  sub_82467AD8). 242p logged only defaults on every instance (ranges 5 0 0 0 0, 3 cascades), and most recorded instances changed
  after load; which instance the renderer reads each frame is not found (searching the generated code for loads at +896 / +888
  finds many unrelated classes). Next: find it at run time (e.g. log the copies' destinations and the cascade count where the
  shadow passes are built).
- **Letters `"` and `\` (kernel_stubs.cpp `lotr_shadow_skip`, LOTR only):** a draw on a surface of pitch 960 without MSAA and
  without colour writes (edram mode 5, or mode 4 with no pixel shader or RT0's colour mask 0) is a cascade draw; consecutive ones
  form a group, counted per frame. `"` skips every cascade draw before the prepare (not prepared, recorded nor replayed; the walk
  still parses it and the game still issues it); `\` keeps the frame's first group (taken to be the nearest: the smallest, 159-174
  draws in the Prologue level against 480-555 and 440-513) and skips the later ones, so distant shadows go. Clears and resolves
  still run: a skipped cascade's slot holds the cleared depth (unshadowed). `[SHADOWSKIP]` every 300 frames: groups, draws per
  group, skipped, mode. `LSWTCS_SHADOWSKIP=1` / `2` forces it. A skipped draw returns "recorded" (as the offscreen drop does), so
  `GP_DRAWS` still counts it, while the frame's recorded draws and the GL draws fall.
- **Run 437 (build 248, emulator, `perf` with default / `"` / `\` every 15 s, `LSWTCS_GLDIAG=1`): failed to reach the level.**
  The script's "in the level" test (3000+ draws for 8 s) never held: in `"` and `\` the level draws ~2,500, so it kept pressing
  Start into the pause menu (~410 draws), also in the default windows; a PGO build ran beside it (3.2 GB free). `[SHADOWSKIP]` still
  showed the letters acting: mode 1 skipped 1,101-1,219 draws a frame, mode 2 kept the first group and skipped ~1,008.
  `tools/quick_test.py --leveldraws N` (new, default 3000) lowers the test.
- **Run 438 (same, `--leveldraws 2000`):** in the level at 192 s, 0 crash lines; `[GLDRAW]` with no errors (0 no program, 0 no RT)
  in every state: 824-1,009 GL draws a replay in the skip states against ~1,800 in the default (run 431). `[SHADOWSKIP]`: groups
  159-168 / 485-542 / 440-513; mode 1 skipped 1,088-1,208, mode 2 991-1,041. Emulator times are not evidence (swap p50 default 39.8,
  `"` 37.0, `\` 41.6 ms, 6-19 windows). The picture is not checked here (the emulator's captures are unusable since 5 December): the
  console shows it. Both archived (`private/runs/run437-build248`, `run438-build248`; ELF hardlinked, LZX).
- **What it can give (estimate, unverified):** on our side only. At the open world's light spot ~36 % of the GL draws go; the
  turn keeps the game's code (~29 ms) and the walk's parse, so the turn falls perhaps 6-8 ms of ~51 (245p-turn) and the render replay
  15-20 ms; +5-15 % frames/s if the turn then still holds. A cut through the game's settings would also save the game's code and
  our walk for those draws (+20-30 % estimated). With `>` (+27.5 % at the light spot in 245p-turn), the light spot could come near
  27-28 frames/s; the heavy spot (11.7 frames/s) stays far from 30.
- **Build 248p (PGO, NACP 0.0.1-r248p; NRO c1ca8e1c, 58,517,701 B; ELF `keep/lotr-build248p-shadows-r248p.elf` b7a37505) and test
  248p-shadows staged** (`profiles/lotr-console-shadows.env`, made from the clocks profile; `private/console/stage-shadows248.json`;
  read-me `keep/LEIA-ME-shadows-248p.md`; request `keep/TEST_REQUEST_r248p.md`; env.txt bcee425d, 26,005 B): handheld, the open
  world still ~5 min at the 245p spot, a story level still ~5 min, then ~4 min free play; states every 20 s: default, `>`, `>'`,
  `"`, `\`, `>'\`; the A/B toggle holds `\` then `"` (free play only, for a side-by-side look); `[GPUWALK]` on. Questions: frames/s per
  state per place (does any reach 30?), the cascades' price per chain, whether the first group is the nearest (the player character's
  shadow stays in `\`), and whether distant shadows going is acceptable.

## Console test 248p-shadows analysed: no shadow cascades +12 % frames/s in the open world (shown), the near cascade alone +8 %; CPU 1785 +28 %; no shadows chosen (7 December 2026)

Logs brought. The game looks better without shadows: remove them entirely,
not only the far ones Session 623 s, handheld, 4-core forwarder, charger on (SoC 33-40 C, no thermal drop; `[CLOCK]` shows
1785 / 768 MHz held in their states), 0 crash lines; 32 windows of 20 s (the cycle's order is shuffled per round); no `[ABTOGGLE]`
presses. Logs: `private/runs/console-shadows-build248p` (ELF hardlinked, LZX). No story level was recognised: the session shows the
open world's still view (two camera spots, 140-480 s) and, after a walk, a heavier spot (540-620 s, ~8,300 recorded draws; whether
that was a level is not known from the log).
- **Frames/s (`tools/still_windows.py`), still block at camera (329.7, -15.3, -32.4), 240-480 s, two windows a state, windows of one
  state within 0.6 % of each other:** default 16.63 / 16.61 (16.62; 6,200 recorded draws), `"` 18.68 / 18.58 (18.63, **+12.1 %**;
  4,823 recorded), `\` (build 248: the first cascade kept) 17.92 / 17.93 (+7.9 %), `>` 21.26 / 21.19 (+27.7 %), `>'` 19.79 / 21.22
  (+23 %, one low window), `>'\` 22.88 / 22.88 (+37.7 %). First spot (323.9, -8.1, -53.2), one window each: default 17.22, `\`
  18.45 (+7.1 %), `>'` 21.93 (+27.4 %), `>'\` 22.81 (+32.5 %). Heavier spot (~8,300 draws): default 12.67, `>` 16.86 (+33 %), `>'`
  16.87, `\` 13.83 (+9.2 %); `"` only while the camera turned. No state reaches 30; the best is `>'\` at 22.9.
- **The GPU at 768 MHz gave nothing here** (`>'` = `>`): the open world is CPU-bound in every chain.
- **Chains (`tools/window_chains.py`, same block, medians a replay):** default replay 48.8 ms (render CPU 35.8, main 32.5, sched 1
  18.2, sched 7 33.5, Mesa 26.1, GPU 33.0-33.4 ms); `"` replay 39.1 (-9.7 ms, -20 %), render 29.9, main 32.0, sched 1 18.1 (the walk
  still parses the cascade packets), sched 7 28.3 (-5.2), Mesa 19.3 (-6.8), GPU 26.9 (-6.3). The turn (sched 1 + 7) 51.7 -> 46.4 ms
  of a 60.2 -> 53.7 ms frame: it still holds the frame, so the render side's larger cut shows only as far as the turn falls.
- **`[SHADOWSKIP]`:** 3 cascade groups a frame everywhere; the first is the smallest (324-341 draws against 510-561 and 440-488 at the
  still spot; 275 / 447-474 / 538-553 at the heavier one), so build 248's guess (first = nearest) holds for the draw counts.
- **Decision:** the game without shadows is preferred, and `"` measured +12.1 % (shown: the windows agree within 0.6 %): `"` is in
  the default state from build 249 (gl_backend.cpp's built-in default and `profiles/lotr-console-play.env`), off with
  `LSWTCS_ABSTATES=MPSHBIkwregdqnbmyz1i375@*6<` or `LSWTCS_SHADOWSKIP=0`. The near-cascade variant is not
  used (`\` keeps its meaning, reachable only in a state without `"`).

## Build 249: no shadows by default (`"`); the game-side cascade cut tried and dropped; letter `|` skips the open world's early 512x512 render; test 249p-reflect staged (7 December 2026, runs 439-440)

- **Default:** `"` (every shadow cascade skipped at record, build 248) is in gl_backend.cpp's built-in default state
  (`MPSHBIkwregdqnbmyz1i375@*6<"`) and in `profiles/lotr-console-play.env`, as chosen, and 248p's +12.1 %. The shadows come
  back with `LSWTCS_ABSTATES=MPSHBIkwregdqnbmyz1i375@*6<` or `LSWTCS_SHADOWSKIP=0`. `\` keeps build 248's meaning (all but the
  first cascade), only reachable in a state without `"`.
- **The game-side cut failed (run 439, emulator, states D, D", D"\ with the then-new `\`):** the count NuLightDescNextGen +896
  (m_DynamicCascadesCount) was set to 0 in every desc the serializer sub_82461DE8 loaded and sub_82461B60 copied (44-49 descs, all
  word0 8204A8E0, count 3, thresholds 30), re-applied once a frame; `[SHADOWSKIP]` still counted 3 cascade groups (157-179 / 485-611 /
  499-519 draws) in `"\`. Every logged desc has m_EnableDynamicCascadeSizes (u8 +883) = 0, so the dynamic count is not what the
  renderer reads; 242p had already shown that the ranges +752 (5 0 0 0 0) change nothing either. A constructor hook (sub_824619C8)
  and a zero-at-copy were written and then reverted with the rest before they ran: with the dynamic flag off, they would not have
  reached the count either. Writers of a similar block (+884..+908) are in sub_82538810, a render-side struct with another layout
  (stores from r7 +0..+12); its caller (ppc_recomp.40.cpp:30494) was not followed. Left for later: the cut on our side already gives
  the record/replay/GPU part; the game's own part (its cascade culling and packet writes, the walk's parse) stays.
- **Letter `|` (reused; builds 242-248: light ranges x0.5, which cut nothing; that patch is now `LSWTCS_LIGHTAB=4` only):** the open
  world's first large pass, the scene render resolved right after to 512x512 and a mip chain (246p-sync replay 4200: pass 2, pitch
  1280, no MSAA, colour 0 only at EDRAM base 0, depth base 1328, 538 draws of ~3,460; probably the water reflection), skipped at record
  like `"`. Picked: colour and depth on (mode 4), colour 0 written, pitch 1280, no MSAA, colour base 0, depth base 1328, not a
  rectangle or quad list, before the frame's first draw at depth base 1536 (pre-pass and G-buffer), in a frame whose previous frame
  had such draws (menus, loads and frames without the pre-pass untouched; the HUD's late passes share 0 / 1328 but follow the
  G-buffer). The clear and the resolves still run, so the 512x512 texture holds the clear colour. `[EARLYSKIP]` lines (draws picked a
  frame, letter off too); `LSWTCS_EARLYSKIP=1/0` forces it. With the cascades gone it is ~24 % of the open world's remaining GL draws.
- **`[GLPASS]` prints each pass's largest viewport** (`| vp WxH`, clear quads left out), to confirm on the console that the early
  pass is a 512x512 render and to find the next pass kinds.
- **Run 440 (emulator, Prologue level, `LSWTCS_EARLYSKIP=1`, level at 167 s, 0 crash lines):** `|` also picked draws outside the
  open world (1-2 a frame in the intro and menus, 13 in one frame near the level). Fixed: a frame skips only when the previous frame
  had 100+ such draws (the open world's reflection has ~538). Run 441 (same, level at 175 s, 0 crash lines): 10 `[EARLYSKIP]` lines,
  every one `skipped 0`. Run 439's archive: `private/runs/run439-build249a` (its ELF was overwritten, see NOTE.txt).
- **The CPU at 1785 MHz is the default from build 249** (7 December 2026: the high overclock is accepted now; the fastest build plus the high overclock
  becomes the default; 248p `>` +27.7 %, shown). The default state is
  `MPSHBIkwregdqnbmyz1i375@*6>"` in gl_backend.cpp and `profiles/lotr-console-play.env`; above 70 C the configuration's clock comes
  back (`LSWTCS_CPUCLK_MAXC`); `LSWTCS_ABSTATES=MPSHBIkwregdqnbmyz1i375@*6<"` = 1224 MHz. The GPU stays at 460.8 MHz: `'` (768) gave
  nothing in the open world (248p); the final test measures it in a level.
- **Final test 249p-reflect** (`profiles/lotr-console-reflect.env`, `private/console/stage-reflect249.json`, read-me
  `keep/LEIA-ME-reflect-249p.md`): handheld, open world still ~3 min, a story level still ~5 min, free play ~3 min; states every
  20 s: default (`">`), `|`, `'`, `<` (1224 MHz, the overclock's gain without shadows), shadows back (`>` without `"`); the
  toggle holds `|` then the default. After it the repository is published with an honest README.

## Console test 249p-reflect: visual faults in a story level in every state; overclock +28 % there; run 442 (7 December 2026)

Logs brought; visual glitches all the time, the game was hard to see. Session 314 s, handheld: menus and
loading 0-140 s, then ~170 s in one place after a 172 MB load (`[LOADEP]` #12-13, 57 + 115 MB: a level load; the HUD shows Frodo,
"Connect controller" for player 2 and "Follow the trail of Guide Studs", so probably a Shire story level; the name is not in the
log). No open-world still part. 5 captures (ZL + ZR + right stick). Logs: `private/runs/console-final-build249p` (ELF hardlinked, LZX).
- **The faults:** large translucent triangles fanning out from the screen's centre (640, 360), white and green washes, one half of
  the picture a flat brown (captures 6249, 6333, 6401, 6485, 9147). Capture 9147 is in state `>` (shadows on, no `|`), 6249 in
  `>"|`, 6333-6485 in `>"` and `>`: **every state shows them, so neither `"`, `|` nor the clock is the cause.**
- **`[VFBOUNDS]` (one frame in 300):** 0 over-reads before the load, then 7-24 draws a checked frame read vertices past their fetch
  size, in every state (VS 12FE6FE0CB711A06 1314 indices up to 1,904 bytes past, D012C5C3DE9519A0, A2565A32FFAE95A8, and garbage
  max indices 64459 / 65280, worst 2 MB). Earlier console sessions: 0 in 237p play (120 checks), 240p, 242p, 245p-248p. The replay
  reads vertices from the shared-memory mirror by page; a page past the size that was never tracked holds zeros, and a vertex
  (0, 0, 0, 0) lands at the screen's centre, which fits the fans. Not shown: the values past the size do not read as clean floats
  either (packed formats?), so extending the tracked range is a candidate fix, not a known one.
- **Emulator run 442 (`quick_test picture`, build 249 with the icon, Prologue level):** the composite is clean (no fans), so the
  Prologue does not show it; the level above cannot be reached by the quick tests.
- **Frames/s in that level (`tools/still_windows.py`, camera still, 20 s windows):** `>"` 21.14 (5,013 draws), `<"` 16.54 (same
  draws: the overclock **+28 %**), `>"'` 21.17 (GPU 768: nothing), `>"|` 22.44 (4,393 draws: `|` picked ~620 draws in this level
  too, +6 %), `>` (shadows on) 18.1-19.5 at ~6,240 draws (no shadows +9-17 %). One or two windows a state: suggestive.
- **Next:** which level and whether the open world was clean (asked); reach that level in the emulator (a save from the console on the
  emulated card), then `LSWTCS_VFBOUNDS_EVERY=1` and a capture to tie the fans to the over-reading draws; candidate fix: track each
  vertex range past its size (pages up to the indices' reach).

## Console 249p, second session: no visual faults; the open world with the new default 20.1 frames/s; correction to the first session (7 December 2026)

Logs: the open-world level, the usual test level; without those visual glitches
this time **Correction to "Console test 249p-reflect":** the first session's place was the open world (its 112-172 MB loads are
the open world's, as in this session), not a story level. Its faults (fans from the screen centre, `[VFBOUNDS]` over-reads after
the load) did not come back here: intermittent, cause unknown; earlier sessions never showed them. Open problem.

Session 385 s, handheld, same 249p build and test env.txt, 0 crash lines, 0 vertex over-reads in any checked frame, SoC ~42 C (no
thermal fallback). Logs: `private/runs/console-final2-build249p` (ELF hardlinked, LZX). Frames/s (`tools/still_windows.py`, camera
still 140-340 s, 2-3 windows a state):
- default (`>"`: no shadows, CPU 1785) 20.16 / 20.09 / 19.29 (5,620 draws);
- `<"` (CPU 1224) 15.44 / 15.41: **the overclock +30 %**;
- `>"'` (GPU 768) 20.19 / 20.29 / 20.09: nothing (the open world is CPU-bound);
- `>"|` (no reflection render) 21.20 / 21.30 (4,943 draws): **+5.7 %**;
- `>` (shadows on) 17.25 / 17.37 (7,943 draws): **no shadows +16 %**.
No state reaches 30; the best (`>"|`) is 21.3 at this spot. Draws and frames/s at the same spot as 248p differ (5,620 against 4,823
recorded in `"`): camera not the same.

## Release 0.1.0 prepared; history rewritten; cutscene logs ([CUTLOG]); emulator runs 443-444 (7 December 2026)

Next: fix point 1 and rewrite the history; the release uses the fastest build, the CPU overclock at
1785 MHz included, then a personal build with captures and extra logs for cutscenes, and a look at the video
cutscenes (black last time).

- **History:** personal local paths replaced in every commit (git filter-branch, index filter `private/rewrite_index_filter.py`;
  backup `private/backup-before-rewrite.bundle`), tip tree unchanged, force-pushed with lease on request. Two local worktree
  branches (never pushed) keep the old history.
- **Release 0.1.0:** the built-in default `MPSHBIkwregdqnbmyz1i375@*6>"|` (CPU 1785, no shadows, no water reflection, 3/4),
  `profiles/lotr-release.env` shipped as `sdmc:/lotr/env.txt` (the runtime's code defaults differ from every tested env: GIL, heap
  bypass, TEXTKEEP), `lotr-release-testing.env` as `env-testing.txt`; CHANGELOG.md, bug report template, docs/BUILDING.md.
- **Cutscene logs** (`lotr_cutscene_hooks.inc`, `LSWTCS_CUTLOG=1`, off by default): the guest functions found by their strings
  (`tools/str_xref.py`): `sub_82569E90` builds `movies\%s\%dfps\%s.fmv`, `sub_8256CAF8` `NuFmvStream - %s`, `sub_8256A6A0`
  `NuFmvStream - NO FILE`; the script functions `cutscene_start` (`sub_82B24590`), `cutscene_end` (`sub_82AEEBD0`), `PlayCutscene`
  (`sub_82B3EA50`); `sub_82B781A0` builds the "dynamically loading cutscene" message. The TCS movie hooks (MOVIETRACE/MOVIEFF)
  use TCS addresses and never fire in LOTR. `tools/gen_fn_counts.py` skips functions hooked by `LOTR_CUTHOOK`.
- **Run 443** (emulator `level`, CUTLOG on): the FMV hooks never fired from boot to the Prologue (no movie there); script_start /
  script_end ran 490 times each at one load (frame 328, one caller: evaluated, not only at a cutscene); `sub_82B781A0` once a frame.
  "Level not reached" was the test's 3000-draw threshold: with `"` and `|` the Prologue draws ~2,300 (use `--leveldraws 2000`).
  Its ELF was not kept (rebuilt before archiving).
- **Run 444** (`level --leveldraws 2000`, CUTLOG on, the noisy hooks now print first calls, new callers, zero/non-zero result
  changes and a count every 900 frames): level at 174 s, 0 crash lines, 26 [CUTLOG] lines. Logs `private/runs/run443-build250cut`,
  `run444-build250cut`.
- **Video cutscenes black (sessions 1-2): still not located.** No FMV plays in the reachable part of the game in the emulator; the
  console logs will show which movie is opened, whether its file is found, and the frame, to tie to a capture.
- **Staged:** one PGO NRO for both (sha256 e4142d36..., NACP 0.1.0; the zip rebuilt, cca1a72f...); the test console's card gets
  `profiles/lotr-console-cutscenes.env` as env.txt (release settings + play diagnostics + CUTLOG). ELF
  `private/console/keep/lotr-release-0.1.0.elf` (the first zip's ELF: `lotr-release-0.1.0-first.elf`). Handheld or docked.
- Repository renamed to `g-brrzzn/lego-lord-of-the-rings-nx` (the "-nx" suffix was missing).

## Release test on the console: fans and black areas after the open world loads, black cutscenes; the record-time skips suspected; build 250 (7 December 2026, runs 445-447)

Report (many visual glitches outside cutscenes, and parts of cutscenes stay fully black; not fit for
release like this). Two sessions with the 0.1.0 NRO and `lotr-console-cutscenes.env` (`>"|`, CUTLOG on), handheld, 93 s and
~205 s; logs `private/runs/console-release-build250cut` (ELF hardlinked, LZX). **Release 0.1.0 not published.**
- **Captures:** large triangles fanning from the screen centre and big black areas in the open world (session 1 replay 3550,
  session 2 replays 2708 and 3198), as in 249p's first session; a cutscene (replay 5260) all black but its subtitle; replay 5059
  all black.
- **Vertex over-reads (`[VFBOUNDS]`, one frame in 300):** session 2: 0 until the open world's load (~2,500), then 2 / 9 / 12 / 216
  draws reading past their fetch size at frames 2550-3450, every bad buffer "written by memexport copy" (the game's GPU-heap
  moves: 34,000 copies of mostly 4 KB in the session, in chains page by page, e.g. 0737C000 -> 0737D000 -> 0737E000).
- **Hypothesis (unverified):** the record-time skips `"` (build 248) and `|` (249) return before the walk's memexport copy
  (`lotr_memexport_cpu`), so a copy issued inside a skipped pass is dropped (a point list with no colour write passes the shadow
  skip's "depth only on the 960-pitch surface" test), a buffer is not moved, and later draws read stale bytes. Consistent with: the
  fans first seen with the skips (249p), persisting across A/B states once there, absent in some sessions. Not shown.
- **Video:** the one FMV seen is the load screen (`FMVLoadScreen\Fellowship.fmv`, [CUTLOG] fmvpath at frame 3822, opened by sched
  12); `sub_8256A6A0` (the "NO FILE" name) ran right after, returning 21 (it formats the stream's name: not a missing-file signal).
- **Build 250:** a draw the skips pick that is a point list is prepared; a memexport copy among them runs (`[SKIPSPARE]`,
  `LSWTCS_SKIPSPARE=0` off); other point lists stay skipped.
- **Emulator runs 445-447** (`tests/scripts/_cutscene_check.txt`: Start and A only to the Prologue's opening cutscene, two
  captures): ~37 one-point lists a frame fall in the shadow skip's window; run 447: 118,001 spared, **0 of them memexport copies**
  (the Prologue issues its copies outside those passes), so the emulator neither shows nor rules out the hypothesis. 0 over-reads
  in the Prologue with or without the fix (runs 445/446). The emulator's pictures cannot judge black frames (stale render-target
  reads without `resolvecpu`). ELFs of 445-447 not kept (rebuilt).
- **Console test staged (handheld):** setting A (`lotr-console-cutscenes.env`: the release default with build 250) and setting B
  (`profiles/lotr-console-noskip.env`: no `"`, no `|`), one boot each, the open world and a cutscene in each.
- **Run 448** (`level --leveldraws 2000`, the final build 250): level at 165 s, 0 crash lines, 192,001 point lists prepared
  in the skips' windows, 0 memexport copies. Staged: PGO NRO 5dca753b... (ELF `private/console/keep/lotr-build250p.elf`),
  env.txt = setting A, `env-B-semcortes.txt` = setting B.

## Console A/B (build 250p): fans gone in A, the black cutscenes in both; cause found: 3D textures were refused (the cutscenes' colour LUT); build 251 (7 December 2026, runs 449-452)

Report: in both, parts of the cutscenes go black, a problem present since the recomp began (the guess: video
decoding, as TCS's attract movie). Sessions (handheld): A = `>"|` with build 250's memexport fix, 311 s; B = `>` (no skips), 141 s.
Logs `private/runs/console-ab-build250p` (ELF hardlinked, LZX).
- **Fans / over-reads:** A: `[SKIPSPARE]` 532,001 point lists prepared in the skips' windows, **52,056 of them memexport copies**
  (each one dropped before build 250); `[VFBOUNDS]` 0 over-reads in all 30 checked frames (the release test session had 2-216 from
  the open world's load on); no fans reported this time. One session: suggestive, consistent with the hypothesis.
- **Black cutscenes: not video.** The game's FMV player opened only the load screen's movie in both sessions. The black frames
  (A 6585, the Ringwraith cutscene; earlier 5059 and 5260; B 4385/4388/4428) draw their scene (G-buffer ~180 draws) and the post
  chain, but where a good frame (console 2708/3198; the Prologue's opening cutscene in emulator run 449) runs the composite
  PS 1B9B267C, every black frame runs PS 23948A51 (VS BF831D8E), which samples a **3D texture** at u4 (fetch dim 2: 64x32x16
  k_8_8_8_8), bound as `DUMMY` (zeros). The decoder (`lsw_gpu_texture_layout.inc`, from TCS) refused `k3D` fetches outright, so
  the colour LUT read black and the whole picture went black: "since always", with or without the skips.
- **Build 251:** volumes decode (base level; Xenia's `Tiled3D` addressing, or z_rows block rows a slice when linear) and upload as
  `GL_TEXTURE_3D`; `[GLTEX3D]` logs the first 30 (`LSWTCS_TEX3D=0`: refused as before).
- **Run 450** (`level`): level at 172 s, 0 crash lines; the LUT is created already in the Prologue, 64x32x16, GL error 0, slice 0's
  texels averaging B 0 / G 125 / R 125 / A 255 (a colour ramp, as a LUT's first slice should; before: zeros). It is re-created as
  its content changes (30 by 172 s). The Prologue's level does not run PS 23948A51 (no picture change expected there).
- **Runs 451/452** (`picture`, TEX3D on / off): the composite came out as the emulator's known warm-up noise in both (same pattern):
  the change is neutral there. Run 449: the Prologue's opening cutscene (PS 1B9B267C) correct with `resolvecpu`.
- Staged (handheld): PGO NRO a3f58275... (ELF `private/console/keep/lotr-build251p.elf`), env.txt = `lotr-console-cutscenes.env`
  (the release default + diagnostics + CUTLOG). Run 449's ELF (build 250 emulator) not kept.
- Not verified: the black cutscenes on the console with build 251.

## Console play session of build 251p: cutscenes fixed, 0 over-reads, a crash in Mesa's texture upload at 826 s; build 252 (crash context) (7 December 2026, run 453)

Play session: 825 s, handheld, through several different areas: the cutscene problem at least
is fixed; still "alguns bugs visuais" (no captures); "crashou no final". Settings: `lotr-console-cutscenes.env` (release
default `>"|` + diagnostics + CUTLOG); CPU 1785, GPU 460.8, memory 1600 MHz; GPU load ~97 % in `[CLOCK]`.
Logs `private/runs/console-play-build251p` (ELF hardlinked, LZX).
- **Black cutscenes: fixed on the console** (console report; build 251's 3D texture decode). All 30 logged volumes were the 64x32x16
  k_8_8_8_8 LUT, GL error 0.
- **Fans / over-reads:** `[VFBOUNDS]` 0 over-reads in all 75 checked frames; `[SKIPSPARE]` 24,790 memexport copies spared. Second
  session without fans after build 250's fix (one A/B, one play session): consistent, still not a controlled test.
- **Speed (game frames a second from distinct frame serials, 30 s windows):**
  - 213-544 s, ~2,100-2,500 draws a frame (most likely a story level; no level names in the log): **34.8 frames/s** over the
    stretch, windows 32-38, slowest 1 s (p10) 16-33.
  - 698-826 s, ~3,200-3,600 draws (the open world's draw count, run 437's ~3,460): **27.9 frames/s**, windows 26-30, p10 15-25.
  - The game is not capped at 30 here; loads and first visits (shader builds) give the 4-25 frames/s windows.
  - Not shown which areas these are; the play reports match (open world below 30, closed levels near it).
- **Crash at 826 s (render thread):** symbolised with `lotr-build251p.elf`: memcpy <- `_mesa_store_compressed_texsubimage` <-
  `st_CompressedTexSubImage` <- `_mesa_CompressedTexSubImage3D` <- `create_texture` (gl_backend.cpp, the compressed upload) <-
  `texture_prepass`'s upload lambda <- `replay` <- `render_thread_main`. The write faults at the first bytes of the destination
  (far = x0 = 0x10FF4458A2; x2 = 0x200002 left, i.e. a 2 MB level: a 2048x2048 DXT1 base level fits). The destination is Mesa's
  CPU mapping of a texture staging buffer, far from the heap pointers in the other registers (source 0x193D285D5E, x23
  0x18B8C6C7C0; the heap's range is not logged): that mapping was gone or never made. The last hitch before it (replay 23053) was a texture burst: decode 95.8 ms, upload 54 ms.
  The heap had ~147 MB free (floor 400; below 200 MB from ~6,000 replays on, no steady growth after). Not found: which texture,
  and whether the mapping failed under memory pressure or was released under the upload. `[TEXSLOW]` stops at 300 lines (replay
  2803) and no 3D texture was compressed among the logged ones, so build 251's volume path is not implicated by the evidence.
- **Build 252 (crash context only, no behaviour change):** the crash handler prints the faulting address's mapping
  (`svcQueryMemory`: region, type, attributes, permissions) and the texture upload in progress if any (size, layers, mips, dxgi,
  dim, level, layer, bytes, replay, uploads so far; `create_texture` keeps it in `lsw_gl_upload_now`).
- **Run 453** (`level --leveldraws 2000`, PGO build 252p): level at 151 s, 0 crash lines. Staged (handheld, play as usual, long
  sessions through new areas): NRO 627d73ba... (NACP 0.0.1-r252p; ELF `private/console/keep/lotr-build252p.elf`), env.txt unchanged
  (`lotr-console-cutscenes.env`, 97438b5d...); read-me `private/console/LEIA-ME.md` (251p's in `keep/LEIA-ME-251p.md`).
- `tools/fps_stretches.py` and recipe 51 (frames/s from frame serials; areas by draw count). README and CHANGELOG speed and known
  issues updated from this session. Release 0.1.0 still held; its zip needs rebuilding with the final NRO.

## Console session of build 252p: Hobbiton, no crash; the speed is the place, not the build (7 December 2026)

Play session: around the hobbits' village for 477 s, handheld, no story level and no cutscene (frames/s felt better overall). Same settings as the 251p play session (`>"|`, CPU 1785, GPU 460.8, memory 1600). Closed normally, no crash.
Logs `private/runs/console-hobbiton-build252p` (ELF hardlinked, LZX).
- **Frames/s (30 s windows):** 45 at ~1,900 draws from 240 to 390 s, but `[PADREC]` shows no input then (standing still); while
  moving 21-31 at 2,300-4,500 draws (60-210 s) and 35-41 at 1,600-1,900 (420-477 s).
- **By draw band against the 251p session (`tools/fps_by_draws.py`, loads left out):** 3,000-3,499 draws 28.2 vs 29.5; 3,500-3,999
  26.2 vs 26.2; 4,000-4,499 21.2 vs 22.0; 5,000+ 19.3 vs 19.1. Equal within noise: build 252 has the same code path as 251 (only
  crash context added), so the higher frames/s come from a lighter place (and standing still), not a faster build.
- **Health:** `[VFBOUNDS]` 0 over-reads in 58 checked frames (third session without fans); `[SKIPSPARE]` 21,830 memexport copies
  spared; heap free 364 MB at the end (348-429 from replay 3,000 on).
- **"1088 not compiled (low memory)" in `[HEAP]`:** saved programs from earlier sessions that the game had not asked for,
  skipped from the warm-up below `LSWTCS_GLKEEPMB`; a later request compiles them. Not a missing draw (the 251p session showed 0, likely
  because its memory fell below the floor only after the warm-up had finished; not checked).
- Not reached: the texture-upload crash (no new areas loaded), cutscenes.

## Who holds the heap: big-block call sites ([BIGSITES]); XMA contexts made on demand (-110 to -205 MB); build 253 (8 December 2026, runs 454-456)

The console sessions run with ~150-360 MB of 3,089 MB heap free; the play session of 251p crashed at 826 s in a texture upload
with ~147 MB free. `[HEAPGL]` said 2,006 MB were already in big blocks (>= 64 KB) at replay 150 and 2,331 MB at the end, without
saying whose.
- **`[BIGSITES]` (`LSWTCS_BIGSITES=1`, or =N for the top N; off by default):** every big block (rpmalloc_switch.c, `lsw_big_alloc`)
  records its call site: the first 7 return addresses of the x29 frame chain above the allocator, read only inside the thread's
  own stack mapping (svcQueryMemory once per thread). Sites keep live bytes/blocks, peak and totals; printed at replay 150 and
  every 1,500 as offsets from `_start` (symbolise with addr2line). The header grew from 32 to 48 bytes (the site index).
- **Run 454** (emulator, `play --secs 90`, build 253 without the XMA change; ELF `keep/lotr-build253-emu.elf`): level at 189 s,
  0 crash lines; 2,239 MB live in big blocks at replay 10,500 (211 sites). Top holders:
  | MB | blocks | site |
  |---|---|---|
  | 598 | 3 | `lsw_switch_guest_window` (the 360's memory) |
  | 553 | 4 | Mesa buffer objects from `st_bufferobj_data` (the 512 MB `g_shm` SSBO mirror of guest memory, and others) |
  | 352 | 191 | Mesa textures and render targets (`nvc0_miptree_create`) |
  | 128+16+16+8x | 16+ | thread stacks (8 MB each, `kMinStack`: guest recursion needs them) |
  | 127+40+15 | 286+320+34 | **XMA: 320 ffmpeg decoder contexts made at boot** (`XmaContextNew::Setup`) |
  | 64 | 1 | Mesa screen (code segment etc.) |
  | 25 | 22 | texture staging (`nvc0_miptree_transfer_map`) |
  | 20-21 | 1-2 | the record path's draw vectors (`gpu_record_draw`) |
- **XMA contexts on demand (build 253, `LSWTCS_XMALAZY=0` = all at boot as before):** the game allocates the lowest free context
  and keeps about 25 at a time (`[XMAALLOC]` creates minus releases), so contexts are made in `lswtcs_xma_alloc` when first
  handed out (published with a release store; the worker already skips empty slots). `[XMA] N contexts made so far`.
- **Run 455** (emulator, same `play`, build 253 with it; ELF `keep/lotr-build253b-emu.elf`): level at 210 s, 0 crash lines, sound
  played (50,634 buffers, 24 contexts allocated at the end); **32 contexts made**; big blocks 2,082-2,091 MB (-150 MB). Heap in use
  at matched replays: 1,500: 2,312 vs 2,470 MB (-158); 6,000: 2,561 vs 2,766 (-205); 10,500: 2,682 vs 2,794 (-112). One run each,
  program counts not identical: suggestive for the size, the cut itself (~0.6 MB x 288 contexts) is structural.
- **Not cut:** thread stacks (guest calls are host calls; which threads could take less is not known), the `g_shm` mirror (the
  game's physical allocations reach ~495 MB of the 512), Mesa textures (real content).
- **Run 456** (`level`, PGO build 253p, NACP 0.0.1-r253p): level at 172 s, 0 crash lines. Staged (handheld, long play, listen for
  missing sounds): NRO b69ee4fd... (ELF `private/console/keep/lotr-build253p.elf`), env.txt unchanged; read-me
  `private/console/LEIA-ME.md` (252p's in `keep/LEIA-ME-252p.md`).
- **Disk cleanup (8 December 2026, approved):** emulated-SD log folders deleted only where every file had an identical copy
  (SHA-1) in `private/runs` or `private/emu-runs` (470 folders, 12.9 GB); the NROs inside `private/runs` deleted (99, the ELFs
  stay); 102 byte-identical ELFs replaced by hardlinks (SHA-256); `build/switch-pgo`, `build/vsstale` and two stale side-session
  worktrees removed (their branches kept; their work is in main); `private/runs`, `keep` and `emu-runs` LZX-compressed.

## Stutters by cause; the shader caches move to LOTR's own folder (sdmc:/lotr/mesacache); build 254 (8 December 2026, runs 457-459)

- **What the console's hitches were (`[HITCH]` lines, each by its largest replay part, time over the normal frame):** 251p's
  play session 255 hitches, 161 s (loads included): waiting for programs 53 % (85 s in 88), fence 14 %, plan 9 %, GPU wait 7 %,
  resolve 5 %, texture upload 4 %. 252p's Hobbiton session 79 hitches, 15.9 s: programs 35 %, fence 23 %, plan 15 %, GPU wait 12 %.
- **Why programs: the caches were not growing.** 251p compiled 3,090 programs (355 s of worker time, ~115 ms each), 0 from a cache
  of Mesa's GL binaries (off by design). The nvc0 translation file `lsw_nvc0.bin` (mesa_nvc0disk_edits.py, from TCS) lived in
  TCS's `sdmc:/lswtcs/mesacache` and was shared with that port: 3,705 translations (14.4 MB) loaded at boot, 1,934 of them used
  by LOTR, and they filled the 16 MB in-memory table (`[NVC0DEDUP] ... 16383 KB kept`), so new translations were neither kept nor
  saved (`[NVC0DISK] 0 saved this session` in both console sessions): ~1,150 made again each session. In the emulator nothing made
  `sdmc:/lswtcs`, so neither Mesa's GLSL cache nor the nvc0 file ever wrote (`cannot write ...`).
- **Build 254:** `egl_init` makes `sdmc:/lotr/mesacache` and points `MESA_GLSL_CACHE_DIR` there (env.txt still wins: the old folder
  is `sdmc:/lswtcs/mesacache`). The first console session after it is a cold one (both caches start empty).
- **Runs 457/458** (emulator, `play --secs 60`, build 254, cold then warm; ELF `keep/lotr-build254-emu.elf`): 0 crash lines, sound
  normal. Cold: 1,011 translations saved, 1,010 programs compiled in 234.4 s of worker time (232 ms each). Warm: 1,011 loaded and
  all used, 399 more saved, 1,798 programs (the boot queue got further) in 183.7 s (**102 ms each, -56 %**); Mesa's own
  `mesa_shader_cache` folder now exists beside the file. Build 253b's run 455 (old folder): 208.8 s for 1,023 (204 ms each), 0 saved.
- **Still open:** the 16 MB table will fill again once LOTR alone passes ~16 MB of translations (6.4 MB after two emulator runs);
  the per-level warm-up is dead in LOTR (`[GLPROG] programs by level: 0 levels`: `lsw_level_name` gives no name); hitches by
  fence and plan are not broken down yet.
- **Run 459** (`level`, PGO build 254p, NACP 0.0.1-r254p, NRO c83a4aea...; ELF `keep/lotr-build254p.elf`): level at 180 s, 0 crash
  lines. Not staged: build 255 follows at once.

## Level names in LOTR; the level's saved programs first, even with little memory left; builds 255-256 (8 December 2026, runs 460-463)

- **Build 255: LOTR's level paths.** `lsw_level_name` was empty in LOTR (only TCS's sprintf was watched), so the per-level program
  lists (`LSWTCS_GLPROGLEVEL`, `glprogs2/levels.bin`) stayed empty: "programs by level: 0 levels" in every session. LOTR's sprintf
  is `sub_82C86640` (563 call sites; r3 buffer, r4 format); the level paths come from the formats `Levels\%s\%s` (821B3384,
  `sub_82992C28`) and `levels\%s` (821BCF80, `sub_829F63A0`). An override in `native_crt.cpp` calls the original and then
  `note_level` for those two formats (`LSWTCS_LOTRLEVELNAME=0`: off). `lotr_fn_counts.inc` regenerated with the documented
  arguments (9,386 functions; 82C86640 now skipped).
- **Run 460** (emulator, `play`, build 255, ELF `keep/lotr-build255-emu.elf`): `[LEVEL] 1_FOTR\1_1Prologue\1_1Prologue_IntroA`,
  `_IntroB`, `PrologueA`, `PrologueB` in order; frames.log has the level lines; 0 crash lines; levels.bin written (0 known at start).
- **Run 461** (same, warm): "programs by level: 4 levels, 743 entries"; at each level start 92 / 226 / 265 saved programs known, 0
  still queued (the boot queue had built them all: 1,986 programs, 10.7 s of worker time with the caches of build 254). The list
  matters when the boot queue has not reached them (console: longer compiles, less memory).
- **Run 462** (`level`, PGO build 255p, NRO 62bd2449..., 58,562,386 bytes; ELF `keep/lotr-build255p.elf`): same four names, 0 crash
  lines. Not staged (256 follows).
- **Build 256: the level's programs below the memory floor.** Below `LSWTCS_GLKEEPMB` (512) free, the workers drop saved programs
  nobody asked for; console sessions sit there for most of the play, so a new level's saved programs were dropped too. Now the
  entries a level start puts first (`ProgEntry::level`) are still built down to `LSWTCS_GLKEEPLEVELMB` (default 256) free, and the
  level's programs already dropped are read again from the card in the background (`lsw_bg_submit_other`) and queued behind the
  requested ones (`LSWTCS_GLLEVELREREAD=0`: not read again). Logs: "N to read again from the card", "level programs read again
  from the card: A asked, R read, Q queued", "N MB free: K of this level's saved programs built below LSWTCS_GLKEEPMB so far".
- **Run 463** (emulator, `play --secs 60`, build 256 with the floor forced high, `LSWTCS_GLKEEPMB=4000 LSWTCS_GLKEEPLEVELMB=0`;
  ELF `keep/lotr-build256-emu.elf`): "1555 MB free: saved programs not asked for are no longer compiled"; the four level starts
  re-read 41 / 117 / 72 / 13 dropped programs (all read, all queued) and 193+ were built below the floor (the log line comes every
  64); 641 programs compiled in all; 247 s, 10,859 frames, 0 crash lines, sound normal (45,006 buffers). Shows the path works;
  whether it cuts console hitches is not measured.

## A bounded wait for programs; what the fence and plan hitches hold; build 257 (8 December 2026, run 464)

- **Step 4 of the stutter plan, `LSWTCS_GLWAITMS=N` (default 0 = off, the wait as before):** a replay whose programs are not built
  waits at most N ms for the workers (it builds none itself: one build is 100-250 ms on the console), then holds the frame (the
  last complete picture stays; frames stay all-or-nothing) and the game and its audio go on (no `host_audio_hold`). Worker 0 stays
  raised and the frame flag on until a later replay finds its programs settled. `[GLWAIT] replay N: gave up after N ms ...` every 30.
- **Step 5, `[HITCH]` lines gain** the plan's three parts (dead work, dead clears, untile; ms over the interval) and what the
  interval made: nvc0 translations (dedup misses, and those found in `lsw_nvc0.bin`), buffer objects (BO pool misses), textures,
  programs. `tools/hitch_causes.py` prints their mean per cause.
- **Run 464** (emulator, `play --secs 60`, build 257; ELF `keep/lotr-build257-emu.elf`; saved programs forced out:
  `LSWTCS_GLKEEPMB=4000 LSWTCS_GLKEEPLEVELMB=4000 LSWTCS_GLLEVELREREAD=0`, `LSWTCS_GLWAITMS=8`, `LSWTCS_HITCHMS=60`): 249 s, 11,069
  frames, 0 crash lines; 31+ give-ups, frames held, no broken picture seen in the summary (not looked at frame by frame). Hold time
  per 30 s window 81/24/13/14/41/38/12/0 ms against run 463's 492/160/0/... (different forcing: suggestive only); frames over
  100 ms 83 vs 87 (same).
- **The breakdown in the emulator** (206 hitches, 24.8 s): resolve 24 %, decode 22 %, program 17 %, fence 8 %, GPU wait 8 %, plan
  6 %. Plan hitches are the untile planner (9.1 of their plan ms); fence hitches made almost nothing (0.3 textures, 0 nvc0
  translations, 0 buffers); nvc0 translations came from the disk file (0 new: the dedup-miss counter stayed 0 all run, so it may
  not count what is translated; unverified). The emulator's hitches are not the console's: the console session decides.

## Saved programs built during loading screens and menus; ideas checked and dropped; debug strings; build 258 (8 December 2026, runs 465-466)

- **Run 465** (`level`, PGO build 257p, NACP 0.0.1-r257p; ELF `keep/lotr-build257p.elf`): the four Prologue levels named in order,
  589 s, 27,809 frames, 0 crash lines; "timeout" only because the `level` kind waits for 3,000+ draws for 8 s and this run's
  PrologueB stayed near 2,300.
- **Build 258, `LSWTCS_GLLOADHELP` (default 1):** while `g_frame_light` is set (a loading screen or a menu, the [MENUPROBE] rules),
  compile worker 1 (the frame-wait helper on core 0 at 0x3B, or on core 3 when the meter sends it home) also builds saved programs
  nobody has asked for, from the back of the queue (the front is what the next scene asks for; worker 0 takes it). `[GLPROG]
  worker 1 built N saved programs during loading screens and menus so far` every 32.
- **Run 466** (emulator, `play --secs 60`, build 258, ELF `keep/lotr-build258-emu.elf`): 225+ programs built that way, 0 crash
  lines, 249 s, the same levels. Program hold per 30 s window 7/0/0/... ms; not compared load-matched, so suggestive only.
- **PGO build 258p** (NACP 0.0.1-r258p, NRO 812b9f8c..., 58,574,674 bytes; ELF `keep/lotr-build258p.elf`): staged (below).
- **Stutter ideas checked against the record and dropped:**
  - a dummy draw to make nvc0 translate before first use: nvc0 translates at program creation (`nvc0_program_translate` at
    create time, mesa_dedup_edits.py), on the compile workers, not at first draw; run 464's fence hitches made no translations;
  - the two-frames-in-flight pipeline: measured on the console as state `$` (245p): frames/s equal, Mesa's worker +7-8 ms CPU, one
    frame of input latency (progress log, "The pipeline `$` cut nothing");
  - the GPU bench: done in gameplay 15 (trivial pixel shaders -19.6, resolves off -7.6 ms of 43.6); its follow-ups are in
    `docs/08-plan-30fps-handheld.md`;
  - one packed file of saved programs (TCS log141): TCS's five-launch A/B (their run 131) found the menu stalls do not follow
    the reads (a handheld submit effect, cause unknown); not ported.
  - Still open: the nvc0 table's 16 MB cap (mesa_dedup_edits.py / mesa_nvc0disk_edits.py) needs a Mesa rebuild; the Mesa
    libraries are built in the TCS checkout, which this project does not write to, so it needs a Mesa build of our own first.
- **Debug strings in the executable (image.bin, a question asked):** no debug menu, `LoadLevel`, `DebugMenu` or god mode.
  - `LevelSelect*` are the game's own level-select pages (unlocked levels only).
  - The engine's command-line switches: `main` is `sub_8277A600(argc, argv)`, `sub_8244E450` stores them at 0x82F5025C/60,
    `sub_8243F158` matches `CATCHCODECULL`, `SOAKTEST`, `DVPORT N`, `DVACTIVE`, `NOTMSERVER`, `TMSERVER_NOFILESERVER`, `TMSERVER`,
    `SPLASHTOP`, `DISABLEANIMLOAD`, `BGPROCDEBUGDRAW` (strings 0x82046F14-0x82046F90). `SOAKTEST` only sets the byte
    0x82F517BC (base 0x82F50210 + 5548) and no load of that offset was found in the generated code: likely dead in this build
    (an indirect read is not ruled out).
  - The level scripts' command table at 0x82F0D204 (name, function): `GoToNewLevel` 82B81308, `CompleteLevel` 82A74B40,
    `SetCheckPoint` 82A74B50, `PlayCutscene` 82A746F8, `GoThroughDoor` 82B3E890 (its arguments `level=N`, `freeplay_level=N`,
    `cutscene=name`, `builder`). Calling them from the runtime would need a script context: not tried.
  - Level-file flags `test_level` and `autotest_ignore` (0x821CFDB0/0x821CFE10), and a stats overlay's format strings (DrawCalls,
    GPU/CPU ms, texture and render-target memory) near 0x82046E00; how to turn the overlay on is not known.
  - The practical route to test later levels in the emulator: a save with the levels unlocked, then the game's level select.

## Hitches re-read: fence, plan and GPU wait were the game's own time; the engine's switches tried; build 259 (8 December 2026, run 467)

- **`tools/hitch_causes.py` corrected:** a hitch whose replay took under 30 % of the time lost was not caused by the replay; it
  was filed under its largest (small) replay part. Run 466: "resolve 2.5" lines with 193 ms lost, the job workers busy and
  2-4 MB read from files. Those now go under "outside the replay (game)".
- **Re-read (time lost in hitches):**

  | Session | programs | outside the replay (game) | the rest |
  |---|---|---|---|
  | console 251p play (161 s lost) | 52 % | 39 % | 9 % (upload 3, texup 1, resolve 1, ...) |
  | console 252p Hobbiton (15.9 s) | 35 % | 50 % | 15 % (bind 9, ...) |
  | emulator run 466 (26.2 s) | 3 % | 72 % | 25 % (decode 7, ...) |

  The earlier "fence 14-23 %, plan 9-15 %, GPU wait 7-12 %" were this game time. The renderer's own stutter on the console is
  the program builds (builds 254-258); the rest is the game.
- **What the game hitches hold** (console, both sessions): 60 % of their time in intervals with over 500 KB read from files
  (median ~1 MB); the busiest thread in them is the decompression job workers (entry 8244C688, DEFLATE via sub_8244B640; off the
  turn since build 204, state x) in 251p 24.5 s, then XAudio (82CD4B40) 22.6 s, the GPU thread 82D1CB50 8.3 s. So streaming
  loads. Next candidate: a native (host zlib) replacement of the guest's inflate call, if its state can be mapped; not started.
- **Build 259, `LSWTCS_GAMEARGS="..."`:** a strong `sub_8277A600` (main) prints the game's own argv (`[GAMEARGS] main: argc 0,
  argv 00000000`: the game gets none) and, when set, passes the listed switches (argv and strings built on the guest stack).
- **Run 467** (emulator, `play --secs 45`, build 259, `LSWTCS_GAMEARGS=SOAKTEST BGPROCDEBUGDRAW`; ELF
  `keep/lotr-build259-emu.elf`): both added, the same four levels at the same frames (2,508 / 3,826 / 6,211 / 8,194 vs run 466's
  2,5xx-8,2xx), 234 s, 0 crash lines. No change seen: consistent with `SOAKTEST` being unread; `BGPROCDEBUGDRAW`'s effect, if any,
  was not looked for in a picture. Not worth more time; the switch stays for later tries.

## The loaders' decompression done natively (2.6x faster in the emulator, identical output); build 260 (8 December 2026, runs 468-471)

- **Why:** console 251p's `[INFLATE]` line: 22,090 calls of `sub_8244B640`, 0.97 ms each, all on the guest turn (state `x`, which
  takes them off it, is not in the release state), ~21.5 s of the session; Hobbiton 252p 9,643 calls, 0.89 ms. The game's own
  hitches (39-50 % of the time lost on the console, build 259's re-read) fall in streaming loads where the decompression workers
  (8244C688) are the busiest thread.
- **What the call is:** a one-shot raw DEFLATE decoder. Struct at r3: input current [0], end [4]; bit count [8], bit buffer [12];
  output current [16], start [20] (back-references stop there), end [24]; tables from 28. Callers: `sub_8244B868(out, out_len,
  in, in_len)` (struct on its stack, returns output current - start) and `sub_82478C90`'s DEFLATE job through `sub_8244B850`
  (ignores the result). Neither reads the input position afterwards.
- **Not zlib's format:** block types 0 and 2 are swapped (0 = dynamic codes via sub_8244AF38, 1 = fixed, 2 = stored via
  sub_8244B4A0). **Run 468** (verify mode with zlib; that ELF was overwritten by the next build, not kept): zlib returned -3 on
  all 9,800 calls.
- **Build 260, `tt_inflate.h`:** stb_image v2.19's public-domain zlib decoder (copied from devkitPro's examples, header names it)
  with the TT type mapping, a fixed output buffer and back-references to the output start; `inflate_offturn.cpp` calls it from the
  strong `sub_8244B640`. `LSWTCS_NATIVEINFLATE`: 1 (default) native, and if it stops early the guest's code runs (and writes the
  output again); 2 verify (the guest's code runs and is used; native into a host buffer, compared); 0 the guest's code only.
  `[INFLATE] native: N calls, ... ms per call, MB out, K fell back` / `[INFLATE] verify: ... the same, ... differ`.
- **Run 469** (verify, stb as is; ELF `keep/lotr-build260b-emu.elf`): 9,780 calls, **all the same**, input position too; native
  0.374 ms against the guest's 0.678 ms.
- **Build 260 final:** a 64-bit bit buffer refilled 8 bytes at a time (whole bytes given back before a stored block's header) and
  non-overlapping matches by memcpy / memset. **Run 470** (verify; ELF `keep/lotr-build260-emu.elf`): 9,780 calls, all the same
  (input position also equal in these streams); native **0.262 ms against 0.692 (2.6x)**.
- **Run 471** (native, `LSWTCS_HITCHMS=60`): 10,562 calls all native (314.7 MB out), 0 fell back, 0 crash lines, level at 180 s
  (frame 8,496), sound normal. Hitch time 21.4 s (game part 15.7 s) against run 466's 26.2 s (18.8): one run each, suggestive only.
  The emulator runs both codes under its JIT; the console's ratio is not known (native ARM code against recompiled PowerPC).
- **Run 472** (`level`, PGO build 260p, NACP 0.0.1-r260p, NRO 45d4cf33..., 58,603,346 bytes; ELF `keep/lotr-build260p.elf`): the four
  Prologue levels, 589 s, 0 crash lines, 10,525 decompressions native (0.254 ms each), 0 fell back; "timeout" only from the
  `level` kind's 3,000-draw criterion, as run 465. **Staged** (replaces 258p; env.txt unchanged; read-me in Portuguese, 258p's
  in `keep/LEIA-ME-258p.md`).

## Console session of build 260p: the native inflate 3.2x faster, the game's hitches -60 %; a cold shader session (8 December 2026)

Play session, handheld, about 8 min (frames.log 9,745 frames): the Prologue's intro, the open world (Hobbiton, BuckleBerry, Bree), Black
Rider story. Archived `private/runs/console-cold-build260p` (ELF hardlinked). 0 crash lines, no crash.log.
- **Native inflate on the console:** 17,322 calls, all native (506.7 MB out), 0 fell back, **0.300 ms a call** against 0.973 ms
  (251p) and 0.886 (252p) for the guest's code: **3.2x**, ~11.6 s of turn time saved over these calls.
- **Hitches by cause (`tools/hitch_causes.py`, 205.5 s lost):** programs 174.9 s (85 %), the game's own 24.8 s (12 %), the rest
  ~6 s. Against 251p (161 s: programs 83.2, game 62.5) the **game part fell 60 %** over a session of similar length (different
  places and story: suggestive, but the size is large and matches the inflate's cut).
- **Why programs rose: the first session after build 254 starts cold, as expected, and costs more than thought.** Both caches
  in `sdmc:/lotr/mesacache` were empty (`[NVC0DISK] 0 translations loaded`); the boot queue held 2,328 saved programs; each
  program took **~630 ms of worker time** (1,235 built in 778.8 s) against 115 ms in 251p, which reused 1,934 translations from
  TCS's file. The two workers spent the session on the queue; single builds the frame waited for took 357-739 ms (`[GLWAIT]`).
  Saved this time: `[NVC0DISK] 1213 saved this session`, `[NVC0DEDUP] ... 5877 KB kept` (well below the 16 MB cap).
- **Level names on the console:** 0 levels known at start (first session with build 255+); each open-world part is named
  (`MiddleEarth\MiddleEarth_A\Hobbiton`, `...\Bree`, `...\BuckleBerry`, their `Essential` / `Patch` / `Incidental` layers).
- **Frames/s by draw band (`tools/fps_by_draws.py`):** within the noise of 251p/252p (2,000-2,499: 34.5 vs 35.4/36.6; 5,000-5,499:
  18.4 vs 19.1/19.3); 4,000-4,499 26.2 vs 22.0/21.2 on 43 s against ~20 s, not shown. These builds aim at hitches, not steady frames.
- **Next:** a second session on the same card (warm caches) decides the program part; the level lists are now saved too.

## Build 261: the old shader caches brought over to sdmc:/lotr/mesacache (runs 473-474, 8 December 2026)

Why 260p's console session stuttered more: build 254 moved both caches from `sdmc:/lswtcs/mesacache` (shared with TCS) to
`sdmc:/lotr/mesacache`, which started empty. Per program, worker time was **~630 ms in 260p against 33 ms in 252p** (1,828 in
59.7 s, 3,705 translations loaded, 1,111 used) and 115 ms in 251p. The new folder kept nvc0 out of the 16 MB cap, as meant, but
lost every GLSL cache entry and every translation.
- **Build 261 (`gl_backend.cpp`, `migrate_old_caches`, `LSWTCS_CACHEMIGRATE`, default on):** when the old folder exists and
  `MESA_GLSL_CACHE_DIR` is the new one:
  - nvc0: the old file's records the new one lacks are added before Mesa reads it, last first (LOTR's were appended after TCS's),
    up to 10 MB of file (the table's 16 MB holds ~1.14 bytes per file byte, so ~4.5 MB stays for new translations). Same header
    required; every record checked (size, FNV-1a over the payload), since Mesa drops a bad record and all after it.
  - GLSL: `mesa_shader_cache/xx/<38 hex>` files the new folder lacks are copied by a thread at priority 0x3B, each through a
    `.mig` name and a rename. A marker per part (`lsw_migrated_nvc0`, `lsw_migrated_glsl`) ends it; an interrupted copy resumes.
  - The old folder is left as it was.
- **Run 473** (`level`; the emulator's cache moved to `sdmc:/lswtcs/mesacache` to stand for the old folder, backup in
  `private/emu-cache-keep`): `[CACHEMIGRATE] nvc0: 1516 of 1516 old translations added ... in 368 ms`; `GLSL: 1964 files copied
  (14774 KB), 23 already there, 0 not copied, in 25.0 s`; all 1,516 loaded translations used. 1,990 programs in 89.6 s of worker
  time (45 ms each; the GLSL copy was still running for the first part).
- **Run 474** (`play`, markers present, no migration): 1,990 programs in **12.3 s** of worker time (6 ms each). 0 crash lines.
- Both runs stopped after `1_1Prologue_IntroB` at 412 draws (the script's 3,000-draw wait); build 260's 11:07 run before this change
  stopped at the same place, so it is the emulated save or the script, not this build. Archived `private/runs/run473-474-build261`.
- **Staged 261p** (NACP 0.0.1-r261p, NRO 9a083097..., 58,615,634 bytes; ELF `keep/build261p.elf`; 260p's read-me in
  `keep/LEIA-ME-260p.md`). On the console it is not measured yet.
- **What it does not fix:** a new player has no old folder. A first session pays ~630 ms per program on the console (~1,200-2,000
  programs in the first hours). Plan in `07-handoff.md`, "New players".

## Build 262: a new player's first session: GLSL optimised once, a bounded wait while cold, a new-player test mode (runs 475-479, 8 December 2026)

A new player has no old cache, and the first session's stutters push players away. The plan's five steps, in order:
1. **Where the cold time goes (run 475, build 261, `MESA_GLSL_CACHE_DISABLE=true`, `LSWTCS_GLTIMING=1`):** 1,293 programs in
   235.0 s of worker time, **182 ms a program** (warm, run 474: 6 ms). Compile (`glCompileShader`) 37 %, link 63 % (medians 51 and
   77 ms). The generated GLSL is large: median 36 KB a program (VS+PS), ~1,000 lines a stage (Xenia's translator via SPIRV-Cross).
2. **GLSL optimised once (`mesa_shim.cpp`, `-Wl,--wrap=nvc0_screen_create`, `LSWTCS_GLSLONCE`, default on):** nvc0 answers
   `PIPE_CAP_GLSL_OPTIMIZE_CONSERVATIVELY` with 0, so Mesa 20.1 runs `do_common_optimization` until nothing changes three times
   per stage (compile, link, glsl_to_tgsi). The screen's `get_param` is wrapped to answer 1 (what NIR drivers use; nv50_ir
   optimises behind it); the slot (pipe_screen's 6th pointer) is checked against `PIPE_CAP_GLSL_FEATURE_LEVEL` = 430 first.
   **Run 476** (same cold test): 1,647 programs, **130 ms a program (-28 %)**; compile median 51 -> 24 ms, link 77 -> 63. Failed
   compiles 4, as before. Run 477 (picture, new player): the level reached, the capture clean (a letterboxed cutscene with depth of
   field); the comparison capture with it off (run 478) caught a black transition frame, so no pixel comparison. GPU cost of the
   code on the console: not measured.
3. **Bounded wait while cold (`prog_wait_budget_ms`, `LSWTCS_GLWAITCOLDMS` default 50, `LSWTCS_GLCOLDMS` default 150):** with
   `LSWTCS_GLWAITMS` unset, when the last builds average over 150 ms of worker time (a moving 1/8 average), a frame waits at most
   50 ms for its programs and is then held (the last picture stays; the game and its sound go on) instead of the whole game stopping
   for 0.3-24 s. `[GLCOLD]` lines. Run 477: average 237 ms, 121 frames held, 0 crash lines. Warm sessions do not reach 150 ms.
4. **More cores while cold:** worker 1 already joins while a frame waits; with a held frame the wait flag stays on until its
   programs are built, so both workers stay on them. Nothing added.
5. **A first-boot preparation from the disc: not feasible as planned (run 479, `LSWTCS_UCODEDUMP=1`, `tools/ucode_where.py`):**
   38 of 453 guest shaders are in the executable; the rest are compiled at run time by the game's own HLSL compiler (TT's
   material shaders; ATI's "AtiSSM" compiler strings and `vs_3_0`/`ps_3_0` profile tables in the image). No disc file holds them.
   Follow-up idea: save the game's own HLSL compiles to the card (a key of the HLSL text and options -> microcode), which also cuts
   guest time in every later session; a new player's first session still pays.
- **Test mode `LSWTCS_NEWPLAYER=1`:** Mesa caches, program list, `bopool.bin` in `sdmc:/lotr/newplayer`, emptied at boot; the
  translation cache (`xlate.bin`) neither read nor written; no migration. The real caches are not touched.
- Runs 476-478 reached `1_1PrologueB` (the emulated save was emptied; backup `private/emu-save-keep/2026-12-08-prologueB`);
  `level`/`play` stop at the 3,000-draw criterion there, `picture --leveldraws 2000` reaches the capture.
- **Staged 262p** (NACP 0.0.1-r262p, NRO f7191fc7..., 58,623,826 bytes; ELF `keep/build262p.elf`; 261p's read-me in
  `keep/LEIA-ME-261p.md`). Archived `private/runs/run475-build261-coldtiming`, `run476-build262a-coldonce`, `run477-478-build262`,
  `run479-build262-ucode`.

## Console 262p: black screen and a hung system; build 263 drops the GLSL cache copy (run 480, 8 December 2026)

Handheld: both boots ended in a black screen; HOME did not answer, the console needed the power button held for 20 s.
Logs archived in `private/runs/console-hang-build262p` (ELF hardlinked). Not a crash (no crash.log).
- **Boot 1 (13:23):** the log stops early, the stdout buffer was lost when the power was cut. The nvc0 merge did finish
  (boot 2 loaded 2,237 translations, 9,066 KB, with no `[CACHEMIGRATE]` line, so its marker was there). The GLSL copy thread had
  started and wrote no marker.
- **Boot 2 (13:28):** first guest frame at 18.3 s, then nothing useful after ~22.6 s; the GLSL copy thread started again.
  `[CLOCK]` lines stop at 66.6 s (the hardware monitor's system calls stopped answering). hwprof: the render thread spent 5,155 of
  6,781 samples in one `svcSendSyncRequest` (symbolised near the apm performance call). The main guest thread was on the turn lock
  (as in 260p) and polling the pad; the loader threads were idle. Game reads stopped (`[LOTRREAD]` 0 from t=40 s).
- **Reading:** a hang of system services, not of the game. The only new heavy system work in those boots was the GLSL cache copy
  (thousands of small files created on the SD card from a low-priority thread). Most likely cause; not proven.
- **Build 263:** the GLSL copy removed (`migrate_old_caches` keeps the nvc0 merge, already done on the test console's card). **Run 480**
  (`picture --leveldraws 2000`, nvc0 marker removed to run the merge again): `nvc0: nothing to add (1516 old, 1516 new)`, level at
  160 s, 0 crash lines; 1,990 programs in 31.9 s of worker time.
- **Staged 263p** (NACP 0.0.1-r263p, NRO fe50081a..., 58,615,634 bytes; ELF `keep/build263p.elf`). If the black screen comes back,
  the read-me says to turn off the other 262 changes (`LSWTCS_GLSLONCE=0`, `LSWTCS_GLWAITCOLDMS=0`).
- **Lesson (04-learnings):** heavy SD card work (many small files) from a background thread can hang the console's system services;
  the emulator does not show it. Do bulk file work only where the user expects a wait, and measure it on the console first.

## Console 263p: 10.5 minutes, no crash; build 264 frees GPU buffers without waiting for the GPU (run 481, 8 December 2026)

The 263p session (handheld, normal caches, not the new-player mode): boots and plays; the ask is as few stutters as
possible for a new player. Archived `private/runs/console-play-build263p` (ELF hardlinked).
- **Caches:** `[GLSLONCE] on`; nvc0 2,237 translations loaded, 1,971 used, 288 saved; 2,762 programs in 140.9 s of worker time
  (51 ms each); `[GLCOLD]` once (average 406 ms at the start), 1 frame held. The black screen of 262p did not come back.
- **Stutters (`hplay.py` split, draws > 1,000 = play):** 4.2 hitches of 250 ms or more a minute in play, against 10.8 in 260p
  (cold) and 6.9 in 251p; 252p in Hobbiton (warm) 1.5. Time lost in play 69.3 s: game 27.3, upload 18.7 (3 hitches), bind 10.5
  (16), program 4.5, resolve 3.4, state 2.1. Frames/s per draw band like 260p and 251p (2000-2499 draws: 36.4 / 34.5 / 35.4), so
  no steady GPU cost from GLSL-once shows.
- **The big ones are level loads waiting for the GPU:** replay 204 (t 29, before the first level) MapBufferRange waited 9,151 ms
  for Mesa's GL thread; replay 2742 (Hobbiton\Incidental) 5,212 ms; t 4.3 3,690 ms. hwprof: the render thread (running GL work
  there) had ~13.8, 5.3 and 2.0 s (windows 0-2) inside `nouveau_bo_ref` -> `nvFenceWait(-1)`: libdrm_nouveau on the Switch waits
  in a buffer's last release until the GPU is done with it (disassembled: `fence.id >= 0` -> wait, then unmap, close, free), and
  Mesa's `nouveau_buffer_destroy` releases a buffer as soon as its fence is flushed. Each free in a load drained the GPU while the
  CPU waited. Windows 3-9 (play): ~0. 251p window 0: 5.7 s. Measured GPU time of those first frames: 256-409 ms (17 clear
  rectangles alone 125-175 ms), so the waits were the serialisation, not one long GPU frame.
- **Not explained:** 50 submits of 100 ms or more (`[GPUSUBMIT]`), 12 of 1 s or more, 40.6 s in all (251p 25.8 s, 260p 17.4 s);
  in play they are the bind hitches (Mesa's GL thread in `nvGpuChannelKickoff`). 6 of the 12 long ones came with one guest worker
  (`guest_8244C688/8`) using 0.5-2.4 s of CPU in the same hitch; the guest threads have mask 0xF on the forwarder launch, so they
  may run on core 3 beside the system services. Suggestive, not shown.
- **Build 264 (`bo_check.cpp`, `LSWTCS_BODEFER`, default on, `=0` off):** in the `nouveau_bo_ref` wrapper, a last reference
  whose fence has not passed (`nvFenceWait(fence, 0)`, libdrm's own NOBLOCK check) is kept on a list instead of released; each
  later submit (and each new deferral, at most one busy check per 0.5 ms) releases the oldest ones whose fences passed, through
  libdrm's own release. Bounded: past 160 MB held or under 256 MB of free heap, a free waits as before. Not used with the BO
  checker or `LSWTCS_BOSTALE`. `[BODEFER]` every 30 s: frees held, released, waited, now held, peak MB. Holding the reference is
  also safe against a stale bufctx entry (the count goes up instead of reaching a freed block).
- New tool `tools/hwprof_infunc.py` (samples per window and thread through a named function; recipe 55).
- **Runs 481-483 (emulator, "nothing broke"; Ryubing's fences have always passed when Mesa frees, so mode 1 defers nothing there):**
  - Run 481 (`picture`, `LSWTCS_NEWPLAYER=1`): level at 158 s, 0 crash lines, clean capture; no `[BODEFER] held` line.
  - Run 482 (`play`, `LSWTCS_BODEFER=2`, the test mode that defers every submitted buffer): still nothing held. Cause: the
    condition left the deferral off whenever `stale_hooks()` was non-zero, and `LSWTCS_TEXTKEEP=1` (bit 2) is on in every
    console and test profile, so **the first 264p staged would have changed nothing on the console**. Now only the
    diagnostics (bits 0-1) turn it off: TEXTKEEP acts only when the code-segment resize drops the screen's reference, while
    the pushbuf still holds one (count 2 or more), so that release is never deferred. Stopped at the `play` kind's known
    3,000-draw wait in `1_1PrologueB`, 0 crash lines.
  - Run 483 (`picture`, `LSWTCS_BODEFER=2`, fixed): level at 182 s, 0 crash lines; 957 frees held, 956 released after the
    GPU, 0 waited, peak 50.2 MB held (in a level load). Its capture is the CPU-resolve noise the toolbox describes (copies not
    yet redone); build 263's run 480 and a 5 December run show the same noise, so not this change.
- **Staged 264p** (NACP 0.0.1-r264p, NRO 154dc863..., 58,619,730 bytes; ELF `keep/build264p.elf`; 263p's read-me in
  `keep/LEIA-ME-263p.md`). Console request: two new-player sessions on the same route (`LSWTCS_NEWPLAYER=1`, then also
  `LSWTCS_BODEFER=0`). Archived `private/runs/run481-build264a-newplayer`, `run482-build264b-bodefer2`, `run483-build264-bodefer2`.

## Build 265: guest threads off core 3 as a timed A/B; the game's own shader compiler and a smaller GLSL assessed (run 484, 8 December 2026)

The remaining stutter work, in order: (1) the in-play 1-2 s submits, (2) caching the game's own shader
compiles, (3) a smaller generated GLSL.
- **(1) `LSWTCS_CORE3AB=seconds` (gl_backend.cpp `core3ab_tick`, hw_profiler.cpp `lsw_guest_nocore3_set`):** every A/B letter is
  taken, so a separate cycle: phases of N seconds, guest threads on cores 0-3 (as the forwarder launch starts them) then 0-2
  (mask & 7; the placement guard keeps it), and so on; each phase's end prints `[CORE3AB] phase cores X ended: s, frames,
  submits of 100 ms+ N (ms)` (new counter in bo_check.cpp). `LSWTCS_GUESTNOCORE3=1` keeps 0-2 for the session. Does nothing when
  the process has no core 3 (hbloader launches, the emulator: run 484 logged mask 0x7). Run 484 (`picture`, `LSWTCS_CORE3AB=20`):
  level at 187 s, 0 crash lines. Lead: 263p's 6 of 12 submits of 1 s or more came with guest worker 8 busy; in hwprof the long
  submits also sat beside SD card writes (the background file writer and log writer); neither is shown.
- **(2) Not done; needs a research step.** The worker that coincided (`guest_8244C688` sched 8) is busy in loads and in
  windows 6-9 (~94 s of CPU over the session); its hot functions (827830E8, 82A69AA0, 82B82508, ...) could not be tied to the
  shader compiler from the profile (hwprof's stacks are 12 frames; the string `unrecognized compiler target '%s'` at 82226380 is
  only reached through a table at 82F1E48C, no lis/addi xref; `xgraphics\ucode\ssm\statecompiler` is XGraphics' state
  compiler). Next: an emulator hook on the D3D shader-create calls logging the guest caller chain and the time since the
  previous create, to find the compile entry and its cost before building a cache.
- **(3) Assessed, not built.** The generated GLSL (median 14.7 KB a file, the largest 55 KB / 802 lines) repeats per vertex
  fetch the endian swap chosen at run time from the fetch constant's low bits and a bounds check, and marks most arithmetic
  `precise`. Folding the endian mode needs it in the program key (more programs, worse for a cold start) or a check that the
  game uses one mode; expected gain ~20 % of a cold build (estimate), with picture checks. Waits for (1)'s and 264's console
  numbers.
- **Staged 265p** (NACP 0.0.1-r265p, NRO bdf9de28..., 58,627,922 bytes; ELF `keep/build265p.elf`; 264p's read-me in
  `keep/LEIA-ME-264p.md`; 264p was never tested). Console request: the two new-player sessions of 264p with `LSWTCS_CORE3AB=60`
  added to both. Archived `private/runs/run484-build265-core3ab`.


## Build 266: the game's own shader creates located and timed; no compile cache needed (runs 485-486, 8 December 2026)

Item (2) of build 265 (cache the game's own shader compiles), done as emulator hooks (`lotr_game_hooks.inc`, namespaces
`shadercreate` and `shadercompile`; off by default, `LSWTCS_SHADERCREATE=1` prints them).
- **Run 485** (`picture`, `LSWTCS_NEWPLAYER=1`, hooks on the guest D3D creates `sub_82D26678` (pixel and vertex shader create) and
  `sub_82D2B638` (vertex shader setup)): level at 158 s, 0 crash lines. 9,400 creates (4,700 pairs) in 226 s; every
  container is in the heap (none in the image), magic 0x102A1101 (vertex) / 0x102A1100 (pixel), all on sid 0 (the main thread).
  Every pair came through one caller, `sub_824D4EB8` (r3 a manager, r4 points to a 32-bit key, r5-r10 options), which calls
  `sub_82544348` and then `sub_824D4458` (the two creates). About 3,000 pairs came before the first level (boot, menus), then a
  few hundred per level load.
- **Run 486** (same route, `sub_824D4EB8` and `sub_82544348` timed with wall clock; their generated counting wrappers dropped by
  regenerating `lotr_fn_counts.inc`): level at 181 s, 0 crash lines. 2,300 pairs logged, 2,300 distinct (key, options), **737 ms
  in all** (0.32 ms a pair; the largest 79 ms, the first 45 ms), of which `sub_82544348` 45 ms. (Run 485 counted calls to the
  creates, which include re-creates per level; run 486 counts pairs through the caller.)
- **Conclusion:** the game does not compile shaders at run time in any costly way: it builds ready microcode containers from its
  data (0.3 ms a pair on the emulator; on the console perhaps 1-1.5 ms, ~2-4 s over a first session spread over loads, an
  estimate). Build 262's reading ("the rest come from the game's own HLSL compiler") is withdrawn: the 415 shaders not in the
  executable come from the game's data through `sub_824D4EB8`. A cache of the game's compiles would save nearly nothing; the
  new-player cost is ours (microcode analysis, GLSL generation, Mesa), which the caches and builds 262-264 address. Not
  verified: what the 79 ms pair spent its time on.
- Archived `private/runs/run485-build266a-shadercreate`, `run486-build266b-shadercompile` (ELFs `keep/build266a-emu.elf`,
  `keep/build266b-emu.elf`). Nothing staged: 265p stays the console build (the hooks are off by default and change nothing).

## The GPU bench added to 265p's console request as a third session (run 487, 8 December 2026)

The GPU measurement goes with the new-player sessions. The bench (`LSWTCS_GPUBENCH=N`, build 218) was last run
on the console in gameplay 15 (221p era: full scale, shadows on; plain 43.56 ms). Since then the defaults changed (no shadows `"`,
3/4 scale `6`, `*`, `|`), so its prices are stale. No code change: 265p already has it.
- **Run 487** (build 266, `picture`, `LSWTCS_GPUBENCH=15`, default profile): level at 181 s, 0 crash lines; 13 rounds on frames
  of 1,304-3,486 records (the 1,300-record floor still fires with shadows off), all 18 variants; `tools/bench_report.py` reads
  them (emulator GPU times ~0, as always).
- **Console request, session 3** (`private/console/LEIA-ME.md`): handheld, normal caches, `LSWTCS_GPUBENCH=20`, ~3 min in a level
  and ~5 min in the open world; each round holds the game ~1 s. Read with `python tools/bench_report.py <stdout.log>` per place
  (`--from-replay`), against gameplay 15's table; `[GLGPU]`/`[GLPASS]` from `LSWTCS_GLGPUPROF=150` (already in env.txt) price
  the passes (E5's sky with `tools/glpass_sum.py`).
- Archived `private/runs/run487-build266-gpubench` (ELF `keep/build266-emu.elf`).

## Console 265p, two play sessions analysed: GPU submits stuck in nvservices are the largest stutter; a guest heap crash (8 December 2026)

Report: still many stutters, mostly in cutscenes; and a question on input lag. Neither session had the
request's extra lines (both logs: `[NX] 26 env settings`, the plain `env.txt`): no `LSWTCS_NEWPLAYER`, `LSWTCS_CORE3AB` or
`LSWTCS_GPUBENCH`. Both are warm-cache handheld play with build 264's deferral on (it held only 4 frees in session 2). CPU 1785
MHz (`>` in the release state). Archived `private/runs/console-play-build265p-s1-crash`, `console-play-build265p-s2` (ELF
`keep/build265p.elf`).
- **Session 1 (235 s, crash):** boot, Prologue intro, the open world (Hobbiton, Bree), then the menu at the start of Black Rider
  (`1_2BlackRider_IntroB`, `[MENUPROBE]` "frozen scene, a menu"). **Crash on the main thread in the game's own free:**
  `sub_82431948` (free, heap 0x82F31740 = the main game heap) -> `sub_8242CA80` (unlink a free neighbour), `stw r10,4(r11)` with
  r11 = the neighbour's next link = 0x38D5A7F1 (misaligned garbage; host address unmapped). The free came from
  `sub_822C00E0` (delete) <- `sub_82C6CA58` <- `sub_82C75AA8` <- `sub_82C7FAD8` <- `sub_82C67B88` <- `sub_8260C528/C758` <-
  `sub_8244E608` <- the game's update (`82769148`, `8277D1D8`, `_xstart`). A free-list node of the main heap was overwritten
  before this free: a use-after-free or overflow in the game, or a write of ours into guest memory the game had freed (resolves,
  memexport copies, file or XMA writes). First time seen; not reproduced. Next time: a free-list check hook (walk the heap's bins
  on each free in a test build) to catch the writer earlier.
- **Session 2 (737 s, no crash):** boot, the open world, Black Rider (B, C, D, Midtro1B; new to this card). `tools/hitch_context.py`
  (new): 238 hitches of 100 ms+; loads 61.3 s, "menu or frozen scene" 32.2 s (cutscenes land here: the probe sees few new draws),
  play 9.6 s.
- **The largest cause: GPU submits stuck in the system's GPU service.** `[GPUSUBMIT]`: 50 kickoffs of 100 ms+, **39.6 s** in
  session 2 (8.0, 4.1, 3.8, 2.2, 1.8, 1.6, 1.6, 1.5 s ...); session 1: 14.8, 8.9, 2.6, 2.2, 2.0, 1.9, 1.9 s. hwprof
  (`tools/hwprof_leaf_under.py`, new): 98-100 % of the samples under `nvGpuChannelKickoff` (render thread and Mesa's worker) sit in
  the svc of `nvIoctl2`, i.e. the process waits for nvservices' reply; the GPU idles meanwhile (log81's "GPU load 0 %"). The render
  thread's `fence` and `FenceSync waited N ms for Mesa's GL thread` are the same stall seen from the frame. When: mostly loads and
  boot; the biggest three (8.0, 14.8, 8.9 s) while compile worker 1 built saved programs on loading screens (`LSWTCS_GLLOADHELP`),
  and in the 14.8 s one guest worker 8 (mask 0xF, may run on core 3) used 14.3 s of CPU (its samples: the game's own work,
  `sub_827830E8` and the turn's `free_switch`/`cs_get`; no spin seen). The XAudio guest thread (82CD4B40, core 3 only, 0x2B) used
  ~5-10 % of the stalls. Not shown: what nvservices waits on (CPU on core 3, or its own work for our map/unmap calls).
- **Second: program holds in a level new to the card** (`hold` 2.5, 1.7, 0.86, 0.76, 0.6, 0.45 s in Black Rider, in play and
  cutscenes). The bounded wait (build 262) only acts when the builds average 150 ms+ (a cold card); a warm card meeting new
  shaders waits for them in full.
- **Input lag (a question asked), from `[CHAIN]` in play:** swap-to-swap 26-46 ms; from the game's frame start to the picture
  ~ one game frame (input is read then) + "swap..done" ~40 ms + the panel's scan: ~80-100 ms, an estimate (no input-to-photon
  measure). Every stage scales with the frame time, so most of it is the low frame rate; no extra queued frame in the default
  (`$` is not in the release state).
- **Console request (same 265p NRO; ready-made env files so no line is missed):** `sd/lotr/env-sessao1.txt` = `env.txt` +
  `LSWTCS_CORE3AB=60` + `LSWTCS_GLWAITMS=50` (bounded program wait on a warm card too: a missing program holds the last picture
  instead of stopping the game); `env-sessao2.txt` = the same + `LSWTCS_GLLOADHELP=0` (does the loading-screen prebuild bring the
  long submits?); `env-sessao3.txt` = `env.txt` + `LSWTCS_GPUBENCH=20`. Read-me in `private/console/LEIA-ME.md` (the first 265p
  read-me kept as `keep/LEIA-ME-265p-a.md`).
- **Run 488** (build 266, `picture`, session 2's lines with `LSWTCS_CORE3AB=20`): level at 182 s, 0 crash lines; `[NX] env` shows
  the three lines, `[GLWAIT]` gave up and held at least once, no loading-screen prebuild; `[CORE3AB]` silent (no core 3 in the
  emulator, as in run 484). Archived `private/runs/run488-build266-sessao2env`.

## Build 267: one console session instead of three (LSWTCS_MIXAB, LSWTCS_GPUBENCH_AT); runs 489-490; staged 267p (8 December 2026)

Question: could one session switch between A/B/C instead? Code in `gl_backend.cpp`:
- **`LSWTCS_MIXAB=seconds` (`mixab_tick`, after `core3ab_tick`):** four phases in turn: A cores 0-3 + compile worker 1 on (the
  default), B cores 0-2 (`lsw_guest_nocore3_set`), C worker 1 idle, D both. Each phase's end prints `[MIXAB] phase X ended: from-to
  s, replays r0-r1, frames, submits of 100 ms+ N (ms)`. Without core 3 only the worker half changes.
- **Worker 1 idle (`g_loadhelp_rt`):** in C and D compile worker 1 neither helps a waiting frame nor prebuilds on loading screens.
  The first form (run 489) turned off only the prebuild; with `LSWTCS_GLWAITMS` the frame-wait flag stays on, so worker 1 built
  as the helper and the prebuild never ran in any phase (0 `worker 1 built` lines against run 487's 41): the phases would have
  differed in nothing. The 265p sessions' largest stalls came with compile worker 1 busy, whichever role.
- **`LSWTCS_GPUBENCH_AT=S`:** bench rounds only from S s after the first heavy frame; the first round prints `[GPUBENCH] starting`
  and stops the MIXAB cycle in A (`ended by the GPU bench`).
- **`tools/mixab_report.py`** (new): per phase minutes, frames/s, loads (1 MB+), hitches, seconds lost and stuck-submit seconds
  per minute, and the two halves compared (cores 0-3 vs 0-2, worker 1 on vs off); the phase the bench cut short is left out.
- **Run 489** (first form, `LSWTCS_MIXAB=20 LSWTCS_GLWAITMS=50 LSWTCS_GPUBENCH=15 LSWTCS_GPUBENCH_AT=120`): level at 181 s, 0 crash
  lines; 7 phase lines, the bench started at 120 s and ended the cycle; found the prebuild problem above. Its ELF was overwritten
  by the relink (archive `private/runs/run489-build267a-mixab` has a note instead).
- **Run 490** (build 267, same lines + `LSWTCS_HITCHMS=100`, bench at 140 s): level at 151 s, 0 crash lines; 8 phases, bench
  started on time. Emulator hitches per phase mean nothing (no stuck submits there, no core 3). Archived
  `private/runs/run490-build267-mixab` (ELF `keep/build267-emu.elf`).
- **The NACP version of builds 262p-265p was "0.1.0", not 0.0.1-r26Np as written above:** `build/switch-pgo3`'s cache kept
  `LSW_RELEASE_VERSION=0.1.0` from the release, which overrides `LSW_NACP_VERSION` (`lotr.nacp` dated 7 December). Cleared
  (`-DLSW_RELEASE_VERSION=`); a release build must pass it again.
- **Staged 267p** (NACP 0.0.1-r267p checked in the NRO, NRO e5c7edb8..., 58,632,018 bytes; ELF `keep/build267p.elf`) with one env
  file, `sd/lotr/env-teste.txt` (e6a7695e...) = `env.txt` + `LSWTCS_MIXAB=60 LSWTCS_GLWAITMS=50 LSWTCS_GPUBENCH=20
  LSWTCS_GPUBENCH_AT=1320`. Request: one handheld session of ~28 min with many loads; from ~22 min the bench (a level, then the
  open world). The three env files of the earlier request are kept in `keep/env-265p-sessoes/`, its read-me as
  `keep/LEIA-ME-265p-b.md`.


## Console 267p analysed; build 268: the Switch's confirm button, "Xbox 360" in all 39 text lines, a watchdog on stuck submits (8 December 2026)

Logs, plus three requests: the menus' confirm button as on the Switch (as in TCS), "Xbox 360" in the text
replaced by the Switch (as in TCS), and a plan for performance and stutters.

**Console 267p (one handheld session, 1,539 s = 25.7 min, no crash).** Archived `private/runs/console-play-build267p` (ELF
`keep/build267p.elf`).
- **The test lines were missing again:** `[NX] 26 env settings from sdmc:/lotr/env.txt`, no `[MIXAB]` or `[GPUBENCH]` line. The
  read-me asked to copy `env-teste.txt`; the game reads only `env.txt`. Third session in a row with the request's lines lost
  (265p twice). From 268p on the staged `env.txt` is itself the test env (the plain one kept as `env-normal.txt`).
- Route: boot, Prologue, the open world (Hobbiton, Bree), Black Rider B and D, Bree Midtro, WeatherTop's area (new to the card),
  Trollshores, WeatherTop A and B. Warm caches except the new areas.
- `tools/hitch_context.py`: 337 hitches of 100 ms+; loads 105.7 s (159), menu or frozen scene 93.2 s (84), play 48.9 s (94).
- **Stuck submits stay the largest cause:** the worst outside loads are `fence` waits of 7.6, 6.5, 5.6, 4.9, 4.6, 3.4, 2.8 s
  (in menus or cutscenes and at boot), with compile worker 1 and the XAudio guest thread (82CD4B40) the busiest threads, both
  light. `[GPUSUBMIT]` stopped at its 50-line cap (first lines 1.5, 2.8, 4.9 s); the cap is 300 from build 268.
- **Second: program holds in the new area:** 10.05 s (`program`, WeatherTop Incidental, a menu), 5.1 s in play, 2.2 s in the
  Bree Midtro cutscene. `LSWTCS_GLWAITMS=50` (in the lost lines) is meant for exactly this.
- Frame rate in heavy scenes as in 265p (27-35 frames/s); nothing to compare A/B against without the phases.

**Build 268:**
- **Confirm button (`win32_switch.cpp`): `LSWTCS_PADLAYOUT` defaults to `auto`** (TCS's player profile setting): face buttons by
  label (Switch A confirms, B goes back) while frames are light or a frozen-scene menu, by position in play. `=position` gives
  the old default. Run 491: `[PADLAYOUT]` switches between label and position with the menus.
- **"Xbox 360" in the text (`kernel_stubs.cpp`, `lsw_text_patch`):** a guest memory scan (`LSWTCS_TEXTSCAN=N`, new, diag:
  every N frames `lsw_text_scan` in `hw_profiler.cpp` searches all mapped guest memory for "box 360" in ASCII and UTF-16 both
  orders) found no game text in memory after loading (only "Xbox 360 audio device"): the text is kept in an internal form. A scan
  of the disc files found the source: the language table, a UTF-8 CSV in GAME.DAT (+0x19d12b) and GAME0.DAT, where 38 of the
  39 "Xbox 360" lines join the words with U+00AC (bytes C2 AC, the LEGO fonts' non-breaking space: "Xbox¬360¬Konsole",
  "console¬Xbox¬360"); only the Italian loading line has a plain space, so the old needle patched one line a session. Added
  needles "box¬360"/"BOX¬360" (UTF-8 only) and replacements "Xbox¬360¬Konsole"/"Xbox¬360¬console" -> "Nintendo¬Switch",
  "XBOX¬360" -> "SWITCH", "Xbox¬360" -> "Switch" (replacements may only be shorter: "console¬Xbox¬360" becomes
  "console¬Switch"). Run 492: `[TEXTPATCH]` #1-#39, every line of the table (storage, loading, saving warnings in 12 languages).
  Other "Xbox" text (Xbox LIVE, the Xbox Guide button: 342 + 59 + 36 hits in GAME.DAT) is left as it is, as in TCS.
- **`[KICKWATCH]` (`bo_check.cpp`, default on, `LSWTCS_KICKWATCH=0` off):** a watchdog thread (core 2, 100 ms poll) sees a
  `nvGpuChannelKickoff` running 400 ms and again at 2 s, and prints each known channel's last fence: done or pending, and how long
  a zero-timeout `nvFenceWait` query took. Tells whether the GPU is still busy with earlier work while the submit hangs (pending)
  or idle (all done: the wait is inside nvservices).
- `[GPUSUBMIT]` cap 50 -> 300 lines.
- **Run 491** (build 268a, `picture`): level at 182 s, 0 crash lines, `[KICKWATCH] on`, `[PADLAYOUT]` switching; `[TEXTSCAN]`
  result above. Archived `private/runs/run491-build268a-textscan`.
- **Run 492** (build 268b, `level`): the game reached the Prologue (frame 1045) and played, 0 crash lines, `[TEXTPATCH]` 39
  lines; the script timed out at 600 s because `level` waited for 3,000+ draws and the Prologue draws ~2,300-2,450 with the
  default shadow skip, so it kept pressing Start and Y in play. `tools/quick_test.py --leveldraws` default 3000 -> 2000.
  Archived `private/runs/run492-build268b-textnbsp-leveltimeout`.
- **Run 493** (build 268b, `level`, same ELF as 492): **crash at 92 s** before the level, on a guest thread: invalid access at guest
  0x001B1000 in `sub_8242D760` (the game's case-insensitive string compare) from `sub_8249A1D8`, a name lookup in a resource's
  hash table (FNV-1a 0x811C9DC5, 64 buckets of 16-bit chains, 160-byte entries, the name pointer at +116): an entry's name
  pointer was garbage, so the table or its owner was freed or overwritten while in use. Chain up to `sub_8244E608` and the game's
  update, as 265p session 1's heap free-list crash: the second sign of corrupted game data, the first in the emulator. Not in
  runs 491, 492 or 494 (1 of 4 runs of build 268). Not shown whether build 268 changes the odds (its only guest-memory change is
  the text patch inside the language table's read buffer, which also ran before, for one line). Archived
  `private/runs/run493-build268b-crash-stricmp`.
- **Run 494** (build 268b, `level`, `--leveldraws` now 2000): level at 179 s, 0 crash lines, `[TEXTPATCH]` 39. Archived
  `private/runs/run494-build268b-level`.
- **Staged 268p** (NACP 0.0.1-r268p checked in the NRO; NRO 52ff0098..., 58,640,210 bytes; ELF `keep/build268p.elf`) with the
  test env as `sd/lotr/env.txt` itself (cbb78b41...: the plain settings + `LSWTCS_MIXAB=60 LSWTCS_GLWAITMS=50 LSWTCS_GPUBENCH=20
  LSWTCS_GPUBENCH_AT=1320`), the plain one beside it as `env-normal.txt` (97438b5d...). Request: the 267p session again
  (handheld, ~28 min, many loads, a new area, the bench from ~22 min), plus a look at the menus' A and the loading text. Read-me
  in `private/console/LEIA-ME.md` (267p's kept as `keep/LEIA-ME-267p.md`, its env in `keep/env-267p/`).


## Console 268p analysed: the stuck submits follow our SD card writes; build 269: menu-only button swap, LSWTCS_SDSTRESS (8-9 December 2026)

Report: the buttons swapped in play too (the swap belongs in menus only; if that cannot be done cleanly, undo it), and the logs.
The test lines were in this time (`[NX] 30 env settings`, MIXAB, KICKWATCH, bench). Handheld, 1,930 s, no crash; route: boot,
Prologue, the open world at night (WeatherTop, Bree, Trollshores), WeatherTop A, B, C (C new to the card). Archived
`private/runs/console-play-build268p` (ELF `keep/build268p.elf`).
- **The button swap in play:** `[PADLAYOUT]` follows `g_frame_light`, which TCS's menu probe sets on four rules. Its "button prompts"
  rule (2+ button icons for 10 replays: TCS's shop menus) fires in LOTR's story levels, whose HUD shows 2-4 icons: in WeatherTop A/B
  the layout flipped to label every 1-2 s (replays 4924-5261, 29101-29399) and for ~1 min at 53845-55822. The other rules ("no
  scene": the pause menu, as the emulator's script showed pressing Start in play; "frozen scene": the title and intro cutscenes;
  "light": loads) fired only at boot, loads and menus.
- **A 283 s "frame" at t=1860 is the console asleep or on the HOME menu** (`[CLOCK]` gpu 76.8 MHz, the temperature down, the guest
  audio thread's last call at t=1584): left out of everything below.
- **`[KICKWATCH]` (62 reports, each at 400-500 ms):** every channel's last fence was **done** (the GPU had finished all earlier
  work), and the zero-timeout fence query itself took 0.05-21.6 s. hwprof (`tools/hwprof_nvcalls.py`, new): in the boot minutes only
  the render thread and Mesa's worker were in nvservices calls (kickoffs, fence waits), no map or allocation call beside them. So a
  kickoff hangs inside nvservices with the GPU idle, and any other call to the service queues behind it.
- **MIXAB (22 phases of 60 s):** boot's first phase A alone had 55.8 s of submits of 100 ms+; without it A 1.44, B 5.6, C 4.35, D
  4.4 s a minute, the stuck seconds sitting in a few phases (boot, 665-725 s: 17.7 s). Neither core 3 nor compile worker 1 explains
  them. (The XAudio guest thread kept core 3 in B and D: its mask is core 3 only.)
- **What they follow: SD card writes.** Per hwprof minute, samples in `fsFile*`/`fsFs*` (any thread) against stuck seconds:
  writes ~1,500-2,000 a minute (the log writer alone) -> 0-1 s; 2,400-4,200 -> 3-7 s; 7,000-11,500 -> 11-28 s (boot 51 s with
  heavy reads too). The heavy minutes are boot and new areas, when compile_0 writes Mesa's shader cache (one small file per
  program, 50 % of its time in `fsFileWrite`), `bg_files` writes hwprof windows (39 MB this session) and the game reads. Loads bring
  writes and kickoffs together, so not causal yet. Mechanism guessed, not shown: the file service and nvservices share the system
  core, or the card's write stalls hold something nvservices needs.
- **GPU bench (14 rounds from 1,326 s):** plain 28.92 ms a frame (gameplay 15, 221p era: 43.56): pixel shading ~12-14 ms (trivial
  pixel shaders -12.3, pixels off -14.4), vertices ~2.4, resolves -5.0, textures unbound -4.7; ~10 ms remain with everything off
  (per-draw and state cost). Under the 33.3 ms of 30 frames/s, median; frames/s per phase 35.7-38.9.
- **Hitches** (`tools/hitch_context.py`, the sleep left out): menus/frozen ~110 s, loads 112.5 s, play 60.9 s. The worst "play"
  one (14 s at t=1453, `program` 10.3 s) was a load (no game frame posted, 768 KB read). `LSWTCS_GLWAITMS=50` gave up and held
  the picture 751 times.

**Build 269:**
- **Pad layout auto reads `g_pad_menu`** (`win32_switch.cpp`, set in `gl_backend.cpp`'s menu probe): the probe's `menu` without the
  button prompts rule. `g_frame_light` (worker 1's loading-screen prebuild) keeps all four rules, as measured.
- **`LSWTCS_SDSTRESS=seconds` (DIAG, `log_async.cpp`, ticked beside `mixab_tick`):** a thread of its own (core 2, 0x3C) writes in
  phases in turn: 0 nothing, 1 small files as Mesa's cache does (create .tmp, 32 KB, rename, delete past 200; 10 a second), 2
  appends to one 8 MB file (1 MB a second). `[SDSTRESS] phase ... ended` with files, MB, write seconds, the longest write and the
  submits of 100 ms+. If phase 1 (or 2) brings stuck submits in a quiet, warm area, the cause is shown and the fix is to write
  the caches differently (fewer files, later, slower); if neither does, writes are only a companion of loads.
- **Run 495** (build 269, `play --secs 90`, `LSWTCS_SDSTRESS=20`): level at 180 s, 0 crash lines; 6 phases, 173-192 files a
  small-file phase (5.4-6.0 MB), 20 MB an append phase, 0 submits of 100 ms+ (the emulator has none); `[PADLAYOUT]` by position
  through the 100 s of scripted play, label only in the menus and intro cutscenes before it. Archived
  `private/runs/run495-build269-sdstress-play` (ELF `keep/build269-emu.elf`).
- **Staged 269p** (NACP 0.0.1-r269p checked in the NRO; NRO 70baac53..., 58,648,402 bytes; ELF `keep/build269p.elf`) with the test
  env as `sd/lotr/env.txt` (cf6a746b...: the plain settings + `LSWTCS_SDSTRESS=60 LSWTCS_GLWAITMS=50`), `env-normal.txt` beside it.
  Request: handheld, ~15 min in a warm, quiet area (no new level, few loads), so the test's writes are the only heavy ones. 268p's
  env and read-me kept in `keep/env-268p/` and `keep/LEIA-ME-268p.md`.
- **Before 269p's session (9 December), the record says the stuck submits are a handheld thing.** LOTR's only docked sessions
  (`private/runs/console-play-build237p`, 46 and 9 min, `[CLOCK]` op=docked throughout) had **0** `[GPUSUBMIT]` lines, the first
  with 248 load episodes and 711 nvc0 translations saved (new programs: Mesa's cache and `glprogs2` written), so heavy card writes
  docked brought none; every handheld session of that era had some (237p handheld: 4). TCS (`$TCS_ROOT` progress log, runs
  131-133, log141-143): slow submits in 42 of 43 handheld sessions and 0 of 3 docked; the boot's card reads varied nothing while
  the stall varied twentyfold between launches; a probe found the GPU service answering a syncpoint read in under 1 ms while
  `nvGpuGetTimestamp` (needs the GPU) waited out each stall, no clock change, none of the port's GPU memory work overlapping;
  closed there as a known handheld issue (0.1-0.6 s at the title). LOTR's differ: up to 22 s, all through the session, a
  zero-timeout `nvFenceWait` blocked too, and per minute they follow our writes. So: handheld is the condition, writes may be
  the trigger. 269p's request gained a docked half (~10 min, same place, without closing the game), so `[SDSTRESS]` phases split
  by `[CLOCK]` op= answer both. Card contents in the emulator for scale: `mesacache` 2,016 files (28 MB, median 7 KB),
  `glprogs2` 2,010 files (98 MB, ~49 KB each), `lsw_nvc0.bin` 7 MB (appends, 256 KB buffer); per new program Mesa writes one
  entry on the compiling thread and `program_list_save` one `.glsl3` on the background thread, each as a temp file and a rename
  (the program binary cache is off by default). Fix options if writes are shown: hold new cache entries in RAM and write them in
  a trickle or at a quiet moment; pack them into one append-only file as `lsw_nvc0.bin` does (TCS's pack, log141, was for reads).
- **Crash hunt for run 493 (side session, 9 December):** 14 emulator runs of build 269 (6 plain `level`, 8 with
  `LSWTCS_LOTR_NAMECHECK=1`), 0 crash lines and 0 `[NAMECHK] BAD`; with 268b's that is ~17 clean runs against one crash. Not
  reproduced; stopped at the run limit. Kept: the name check (`lotr_game_hooks.inc`, hand hook on `sub_8249A1D8`, off by default:
  walks the lookup's hash chain and prints the owner, the entry and its neighbours on the first bad name pointer), and
  `lotr_fn_counts.inc` regenerated without that function (recipe 56). Archived `private/runs/run496-build269-namecheck-level8`.
  Turn it on in a console test env if the crash shows again.

## Console 269p: a short handheld session with LSWTCS_SDSTRESS (9 December 2026)

Logs: a short gameplay. ~7 min, all handheld (no docked half), boot, Prologue intro, the open world at night, a shop.
`[NX] 28 env settings` (SDSTRESS=60 and GLWAITMS=50 in). No crash. Archived `private/runs/console-play-build269p`.
- **Boot and loads still dominate:** 51.5 s at boot (phase 0, before any test write), 14.2/11.3/12.8/7.2 s through the boot's
  cache reads, 8.7 s and nine of 1.3-1.9 s at the open world's load (phase 0 by then), 4.7 + 9.4 s with a shop load.
- **Play in the open world, one round of each phase (from ~240 s):** stuck submits phase 0 ~1.5 s (240-260 s) and ~1.7 s
  (380-415 s); phase 1, small files, ~5 s (260-320 s: 2.8, 0.9, 0.3, 1.0); phase 2, appends, 2.8 s (320-380 s, without the shop
  load). In the expected direction, one round each: **not shown**.
- **The card itself is slow under our writes:** phase 1 spent 24-37 s of its 60 s writing 231-322 files of 32 KB (longest one
  4.0 s); phase 2 15-16 s for 44 MB (one 256 KB write 5.7 s). The game's loads read at 11-16 MB/s.
- The docked half was not done. Still open: a longer handheld stretch in play (several rounds) and the docked comparison.

## Build 270: the shader caches packed into one append-only file each (LSWTCS_SDPACK, 9 December 2026)

After 269p: optimising SD writes can do no harm; go ahead.
- **Why:** each new program cost two small files on the card, each a create, a write and a rename: Mesa's GLSL cache entry
  (`disk_cache_put` -> `cache_put`, synchronous on the compiling thread on the Switch, ~7 KB) and our `glprogs2/KEY.glsl3`
  (~49 KB, `program_list_save` on `bg_files`). 269p (one round each, not shown): small files 10 a second came with ~5 s stuck a
  minute in play, appends ~2.8 s, none ~1.5 s; one 32 KB file took 4 s.
- **What (`source/switch/source/sd_pack.cpp`):** `mesacache/lsw_glsl.pack` and `glprogs2/progs.pack`, records "LSWK" + key
  length + stored/raw sizes + CRC-32, then key and bytes (zlib level 1; GLSL sources ~4:1). New entries wait in RAM (served from
  there) and `bg_files` appends them when 256 KB wait, every 15 s, and when the game loses focus (HOME). Torn tail cut at the
  next open; a bad CRC reads as a miss. Mesa through a link wrap (`-Wl,--wrap=disk_cache_put,--wrap=disk_cache_get`, only when
  the cache-enabled Mesa is linked; the libraries live in the TCS checkout, not rebuilt); ours in `program_list_save`, the boot
  reader (order first, then the pack's keys, then the old folder, skipping by key) and `prog_level_reread`
  (`program_saved_read`). Old files stay readable; nothing is converted. Pack cap 256 MB each, then files as before.
- **Switches:** `LSWTCS_SDPACK=1` on (**off by default until the console measures it**); `LSWTCS_SDPACK_AB=seconds` in-session
  A/B (phase A packs, phase B files; reads from both always), `[SDPACK]` per phase: entries, appends, file writes and their
  time, pack reads, GPU submits of 100 ms+. Without A/B a line per minute that had cache traffic.
- `LSWTCS_NEWPLAYER=2` keeps the new-player folder (a warm second run over what the first one saved); `=1` empties it as before.
- **Emulator runs 497-506** (`private/runs/run497...run506`; ELFs kept for 270c and 270p only, see learnings):
  - 497 (270a, real caches, pack on, A/B 30): menus and level fine, then at ~150 s (swap 7037, just after new shaders came in
    with a button press in the level) the game stopped presenting for the rest of the 600 s; audio went on, the main guest thread
    "running" ([LOTRWAIT]). No thread dump. Every logged phase had 0 pack and 0 file writes. Not seen again in the 9 runs after
    (5 with heavy pack writes); run 492 (268b, same kind of level timeout) did not stall. **Open, cause unknown.**
  - 498 (270a, same env): no hang; the level reached, the 2,000-draw bar not met (timeout at 260 s by my limit).
  - 499 (270b, new player cold, pack on): level reached; 791 entries packed (33 MB raw, ~7.7 MB stored) in ~46 appends, longest
    136 ms. 500: a warm run meant over it read the real caches (`env_on` takes only "1"; fixed for `=2`).
  - 501 (270c, warm over 499's packs): 404 programs from the pack at boot, 810 pack reads, no bad CRC, no cut. 221 new programs
    (the cold run had reached the level after fewer programs: its compile stalls let the script skip more of the intro).
  - 502-503 (270c, pack off, cold then warm): 574 programs, then 622 compiled with 48 new, 11.4 s worker time: the reference.
  - 504-505 (270c, pack on, warm over 503's files): 5 new programs packed (10 entries), no old-style file written; then 0 new,
    all 627 programs from cache (5 from the pack), worker time 3.0 s. Old files and pack mixed read correctly.
  - 506 (270p PGO NRO, new player, A/B 60): phase A packed 665 entries in 27 appends (0.41 s in all, longest 286 ms); phase B
    wrote 184 files in 5.0 s (longest 189 ms). The PC's disk under the emulator: says nothing about the card.
- **Staged: 270p** (NRO b12aa30c, 58,681,170 bytes, 0.0.1-r270p; `env.txt` 921da896 = plain settings + `LSWTCS_SDPACK=1`,
  `LSWTCS_SDPACK_AB=60`, `LSWTCS_NEWPLAYER=1`, `LSWTCS_GLWAITMS=50`). A new player so both phases write a lot; ~15 min handheld,
  then ~10 min docked if possible. Kept: `keep/env-269p/`, `keep/LEIA-ME-269p.md`, `keep/build270c-emu.elf`, `keep/build270p.elf`.

## Console 270p: the packs measured (handheld A/B, a new player, 9 December 2026)

Logs: a rather short gameplay. 13.7 min, all handheld (`[CLOCK]` op=handheld 165 of 165;
no docked half), `[NX] 30 env settings` (SDPACK=1, SDPACK_AB=60, NEWPLAYER=1, GLWAITMS=50 in), boot, Prologue intro, the open
world at night (Weathertop, Bree, Trollshores). No crash, no freeze (frames.log runs to 818.7 s, drawing normally); run 497's
emulator hang did not show. Log `private/logs/2026-12-09_13-08-23`, archived `private/runs/console-play-build270p`.
- **`tools/sdpack_report.py` (new):** per `[SDPACK]` phase, what was written each way, the stuck submits (in a load or in play by
  the replay last seen), loads and hitches, binned by log position (the phase lines carry seconds, no replay); `--skip N` leaves
  the boot out; Welch 90 % intervals over phases (indicative with 5-6 phases).
- **Phases 3-13 (boot's two left out; 6 A, 5 B), matched:** new entries 84 a phase packed against 95 files a phase, loads 0.33
  against 0.40 a phase. **Stuck submits 0.59 against 4.29 s a phase: B - A +3.70 s (90 % +2.44 .. +4.95). Outside loads 0.02
  against 3.57 s (90 % +2.01 .. +5.09).** Seconds lost in hitches of 100 ms+ 3.0 against 13.4 (90 % +1.2 .. +19.7). Every B
  phase after the boot had stuck submits (2-13, 3.0-6.1 s); A had them in one phase only (8, 3.4 s; 7 of them in a load that
  started in the B phase before). `[KICKWATCH]` reports: B 18, A 3.
- **The card under each way:** B wrote 476 files in 133.6 s of write time (one phase 285 files in 89.5 s, longest 3.1 s: the
  writes overlap on two threads); A packed 502 entries in 3.4 s of appends (longest 723 ms). Boot (phase A, 0-60 s): 731
  entries packed (27.7 MB raw, 6.7 MB stored) in 34 appends, 5.6 s, **0 stuck submits** in the boot's first two minutes (269p:
  51.5 s with the real caches).
- **Frames/s by draw band against 269p** (`tools/fps_by_draws.py`, loads out): 500-999 draws 56.6 / 56.9, 2000-2499 34.2 / 35.2,
  2500-2999 30.2 / 31.8, 3000-3499 28.2 / 28.0, 3500-3999 28.0 / 28.0; new: 4000-4499 25.2 (91 s). The same within noise, as
  expected (the packs change no GPU or CPU work in play), in a new player's session that compiled ~1,200 programs.
- **Decision: `LSWTCS_SDPACK` on by default from build 271** (measured; `=0` writes files again).
- **The boot with old caches, from the record** (`[GLPROG] N saved programs queued ... in M ms`, `[BOOT] guest frame 300`):
  2,014 files 33 s (251p), 2,326 37 s (252p), 2,351 50 s (267p), 2,709 57 s (268p), 3,184 109 s and frame 300 at 122 s (269p);
  per file 16 -> 34 ms, faster than the count. `glprogs2` is one flat folder (each 22-character name ~3 FAT entries), so each
  open walks a longer folder; the reader thread is not in hwprof, so its split was not seen. In 269p's first two hwprof windows
  compile_1 spent ~12 and ~16 s in `fsFileRead` (Mesa's cache entries read on a get, `mesacache/xx/` subfolders), with no
  samples in `fsFsOpenFile`. 270p's new player: frame 300 at 14.4 s.

## Build 271: the packs on by default; the old cache files moved into them (LSWTCS_SDPACK_MIGRATE); runs 507-510 (9 December 2026)

- **`LSWTCS_SDPACK` default 1** (console 270p above). `=0` writes files again and still reads the packs that exist (opened
  without create, `(read only: LSWTCS_SDPACK=0)` in the open line); before, `=0` ignored them, so entries packed under `=1`
  would have been compiled again.
- **`LSWTCS_SDPACK_MIGRATE=1` (off by default until the console measures it):** an entry read from an old file goes into the
  pack too: `glprogs2/KEY.glsl3` in the boot reader (`queue_file`, under the file's own key) and `prog_level_reread`
  (`program_saved_read`); Mesa's entries in `__wrap_disk_cache_get` after a real hit. `program_list_save` skips its `stat` of
  the flat folder when migrating (a program saved as a file before is packed). The old files stay (deleting ~6,000 files would be
  thousands of card writes). `[SDPACK]` minute lines gain `migrated N (MB raw)`; "packed" counts migrated entries too.
- **Reads:** a pack read in order (the boot reader goes through it in the order it was written) is served from a 512 KB
  read-ahead, limited to bytes surely written (`durable_`, set after each completed flush; appends never touch earlier bytes).
  `[SDPACK]` lines: `card reads N, M from the read-ahead`. Headers read at open through 256 KB reads (was two reads a record),
  and both packs opened on the boot reader's thread first (`lsw_pack_open_all`), not on a compile or the render thread. A read
  error at open no longer cuts the pack: kept, read only for the session (cut only on a bad or torn record, as before).
- **The boot reader's time split** in its line: `| N from files | reading files X ms, the pack Y ms, folding and keys Z ms`.
  The order loop no longer `stat`s each key before opening it (one walk of the folder less per key); a file that fails to read
  is no longer deleted, only one that reads but does not parse.
- **Emulator runs 507-510** (the emulator's real caches: 2,007 programs in `glprogs2`, ~2,010 Mesa entries, empty packs from
  runs 500/504; `private/runs/run507...run510`; ELFs `keep/build271a-emu.elf`, `build271b-emu.elf`, `build271p.elf`):
  - 507 (271a, MIGRATE=1): 2,007 programs from files, the reader 31.8 s (files 28.6 s, folding 0.2 s); first minute 4,020
    migrated (139.6 MB raw, 33.7 MB stored) in 148 appends, 1.55 s of writing, longest 79 ms; 96 stages compiled as in runs 498
    and 500 over the same caches. Packs after: `progs.pack` 18.1 MB, `lsw_glsl.pack` 17.4 MB.
  - 508 (271a, second boot): 2,007 from the pack, **the reader 1.29 s** (pack 0.65 s); 4,017 pack reads, 609 from the card and
    3,408 (85 %) from the read-ahead; 0 migrated, 0 bad CRC, 96 stages compiled. Header scans 397 and 474 ms (two reads a
    record): hence the 256 KB scan.
  - 509 (271b, `LSWTCS_SDPACK=0`): packs opened read only, headers in 99 / 89 ms (66 / 68 reads), 2,007 from the pack, packs and
    folder unchanged.
  - 510 (271p PGO NRO, the staged env): headers 96 / 86 ms, reader 1.08 s, 3,336 of 4,017 reads from the read-ahead, no crash.
  - The emulator's real caches are now migrated: to test over old files again, delete the two packs first.
- **Staged: 271p** (NRO fe1a47e9, 58,681,170 bytes, 0.0.1-r271p; `env.txt` d208f4b0 = plain settings + `LSWTCS_SDPACK_MIGRATE=1`,
  `LSWTCS_GLWAITMS=50`; the real caches). Handheld: launch, ~5 min, HOME and close (the first boot migrates), launch again,
  ~10 min (the second reads the packs); docked after, optional. Both log folders. Expected on the second boot: the reader's
  109 s (269p) down to seconds, frame 300 earlier, the boot's stuck submits (269p 51.5 s) fewer if small-file reads drive them
  too. Kept: `keep/env-270p/`, `keep/LEIA-ME-270p.md`.

## Build 272: boot A/B over launches, a census of the card traffic, Mesa's nvc0 file buffered; runs 511-516; staged 272p (9 December 2026)

The next console test carries more: anything else worth testing,
planned freely. Planned in the handoff; one item dropped: `LSWTCS_GLPIPE` had been proposed as "never tried"
from a stale handoff line, but 245p measured it as state `$` (no gain); corrected in the handoff.
- **TCS's record first** (`$TCS_ROOT` progress log log141, run131): TCS has a *read* pack (`glprogs2/pack.bin`, rewritten whole,
  stages deduplicated), off by default: its write on `bg_files` (core 3) never finished on the console, and five launches with
  the same reads had boot stalls varying twentyfold. So one boot is one noisy sample, and reads alone did not cause their stall.
- **`LSWTCS_SDPACK_BOOTAB=1` (`sd_pack.cpp`):** a counter in `sdmc:/lotr/bootab.bin`; launch 1 and odd launches read the old
  files first (the reader's order, then the folder, then the pack for what no file holds; Mesa's real get before the pack), even
  launches the packs first. Migration only in launch 1. `[BOOTAB] launch N: ...`. `tools/boot_ab.py <folders>`: a row per launch
  (reader time, files / pack ms, frame 300, stuck submits and hitch time in the first 120 s, `[SDIO]` minute-0 reads) and files
  against packs with a 90 % interval, launch 1 left out.
- **`LSWTCS_SDIO=1` (`sd_io.cpp`, new):** link wraps on libnx's `fsFileRead`, `fsFileWrite`, `fsFileFlush`, `fsFsCreateFile`,
  `fsFsRenameFile`, `fsFsDeleteFile`, `fsFsOpenFile`: per thread (hw_profiler's names; `lsw_prof_name_current`, new) and minute,
  calls, MB and ms, longest write, creates/renames/deletes, opens, flushes; `[SDIO] minute N ... | stuck submits`. Enabled
  after env.txt is applied (`lsw_sdio_env_ready` from `platform_switch.cpp`): 272a cached "off" on env.txt's own read. The
  boot reader thread named `prog_reader` (`lsw_sdio_name_thread`; not registered with hwprof: it ends).
- **Found with it in the emulator:** `bg_files` creates, deletes and renames 9-12 small files a minute in a warm session: `order.bin`
  (rewritten every 32 programs used, up to 2,048) and `levels.bin` (every 32 programs used in a level, and at each level change),
  each as a temp file, a delete and a rename. The console census says how many in play; batching them is the next candidate.
  And the render thread read 8.1 MB in ~4,300 calls at boot: Mesa's `lsw_nvc0.bin` (our Mesa edit,
  `mesa_nvc0disk_edits.py`) through stdio with newlib's 1 KB buffer.
- **`LSWTCS_NVC0BUF=1` (off by default until measured):** `-Wl,--wrap=fopen`; a read-only open of a path ending in `lsw_nvc0.bin`
  gets a 256 KB stdio buffer (no Mesa rebuild). Run 515: 63 reads instead of 4,284, the load 50.7 against 290.8 ms (emulator).
  On in every launch of the test, so it does not mix into the A/B; `[NVC0DISK]`'s own time against 269p's 3,043 ms.
- **Emulator runs 511-516** (`private/runs/run511...run516`): launches 1-6 of the A/B over the emulator's migrated caches.
  Readers: 24.3 s (launch 1, files), 1.2 (packs), 4.5 (files; the PC's file cache warm), 0.9 (packs, 272p NRO), ...; frame 300
  19.5 / 18.0 / 17.7 / 14.0 s; launch 6 (the staged NRO): reader 1.13 s, nvc0 load 72 ms; no stuck submits in the emulator;
  0 crash lines. Run 514's ELF (272p's first build, before the fopen wrap) was overwritten by the final 272p: the same mistake as
  build 270's; PGO rebuilds need a new name per build too. The emulator's `bootab.bin` deleted after the runs.
- **Staged: 272p** (NRO 07fc9075, 58,689,362 bytes, 0.0.1-r272p; `env.txt` 0fee8d1e = plain settings + `LSWTCS_SDPACK_MIGRATE=1`,
  `LSWTCS_SDPACK_BOOTAB=1`, `LSWTCS_SDIO=1`, `LSWTCS_NVC0BUF=1`, `LSWTCS_GLWAITMS=50`). Handheld: launch 1 ~3 min, launches 2-5
  ~1.5 min each (load the save, walk a minute), launch 6 ~10-15 min of play; docked ~10 min after, optional. Six log folders.
  Replaces 271p (never run). Kept: `keep/env-271p/`, `keep/LEIA-ME-271p.md`.

## Console 272p analysed: two launches; the packs boot in 2.8 s against 89 s; our own small writes fill the card (9 December 2026)

Logs: two gameplays. Handheld, two launches instead of the six asked
(`private/runs/console-play-build272p/`): launch 1 (old files first, migrating) ~7.5 min, launch 2 (packs first) ~4 min.
- **Boot (`tools/boot_ab.py`):** the boot reader took 92.8 s (89.2 s reading 3,188 files) in launch 1 and 3.9 s (2.8 s from
  the pack) in launch 2; frame 300 at 93.0 against 17.8 s. One launch each, launch 1 also writing the migration (29 MB), so no
  interval; but 269p read the same files in 109 s, and the gap is thirtyfold. Taken as shown in practice, not by an interval.
- **Mesa's GLSL entries were never migrated (bug in 272):** with files first, `__wrap_disk_cache_get` returned on a file hit
  before `migrate`, and `migrate` refused every launch after 1. `lsw_glsl.pack` stayed empty; in launch 2 the compile threads
  still opened ~1,600 Mesa files a minute each (7 s of opens a minute). The emulator never showed it: its pack was full
  from build 271. Fixed in 273.
- **`LSWTCS_NVC0BUF` measured:** `lsw_nvc0.bin` (14,021 KB) loaded in 946 and 948 ms; twelve earlier console sessions (245p-269p)
  took 0.19-0.25 ms per KB (2.7-3.0 s for this size), this one 0.067 ms/KB. Across sessions, but every earlier session lies far
  outside; about 2 s off each boot. Default on in 273.
- **The census (`tools/sdio_report.py`, new):** our own small writes dominate the card's write time. The log writer: 750-1,300
  writes a minute of ~1 KB, 16-35 s of write time a minute, single writes up to 7.0 s. `bg_files`: 1,400-2,000 writes a minute
  of ~2.5 KB and 20-40 creates+renames+deletes (deletes ~140 ms each) for `order.bin` / `levels.bin`, 15-22 s a minute.
  Mesa's nvc0 appends from the compile threads: up to 6.7 s for one write. The game's own reads (`guest_8244C688`) 20-170 MB a
  minute.
- **Stuck submits:** launch 1 79 (139 s; longest 16.8 s, in a load), launch 2 19 (36 s; 23 s in loads, 13 s in play). Launch
  2's one play freeze: 10,020 ms at t 92 s right after the 113 MB load, in the minute whose longest log write took 7.2 s.
  Per minute (11 minutes, both launches), the minutes with little writing (launch 1 minute 5: 17 s of writes, longest 0.1 s;
  launch 2 minute 3: 21 s, longest 0.8 s) had no stuck submits in play. Suggestive, not shown: loads fall in the same minutes.

## Build 273: our small writes batched with an in-session A/B; the Mesa migration fixed; migration and the nvc0 buffer on by default; run 517; staged 273p

- **`LSWTCS_WRITEBATCH=1` / `LSWTCS_WRITEAB=1` (`sd_io.cpp`, `log_async.cpp`, `gl_backend.cpp`):** batched, the log writer
  writes a ring only when it is a quarter full, 10 s after the last write, or at once when the game is left (HOME, read once a
  frame by the `[SDIO]` tick); `order.bin` and `levels.bin` are saved by `lists_tick` (once per replay) at most once a minute,
  at a level change (as before) and on HOME, each through a 128-256 KB stdio buffer (one write). WRITEAB alternates by
  `[SDIO]` minute: A (even, from 0) batched, B as before; the minute line says `| phase A batched` / `| phase B as before`.
  `tools/sdio_report.py` compares the phases (writes, write time, stuck submits in play and in loads, hitch time; Welch 90 %).
  The crash path still drains the rings.
- **Migration fixed:** a file hit with files first is packed too, and migration runs in every launch for entries the pack lacks.
- **Defaults:** `LSWTCS_SDPACK_MIGRATE` and `LSWTCS_NVC0BUF` on (=0 turns each off).
- **Run 517** (build 273a, WRITEAB, the emulator's `lsw_glsl.pack` moved away first, BOOTAB launch 1 = files first): the pack
  was rebuilt from Mesa's files to its earlier size (17,360,028 bytes; 2,013 entries migrated in minute 0, appends 0.56 s);
  minute 0 (A): the log writer 11 writes, `bg_files` 1 create/rename/delete; minute 1 (B): 887 writes, 10 of each. 0 crash
  lines. (`private/runs/run517-build273a-writeab-glslmigrate`.)
- **Run 518** (the staged 273p NRO and env): nvc0 load 64.6 ms with no switch set (default on), reader 1.2 s from the packs,
  minute 0 A 11 log writes, minute 1 B 923; 0 crash lines.
- **Staged: 273p** (NRO f5c7fc31, 58,693,458 bytes, 0.0.1-r273p; `env.txt` a9e31446 = plain settings + `LSWTCS_WRITEAB=1`, `LSWTCS_SDIO=1`, `LSWTCS_GLWAITMS=50`). Handheld, one
  launch, ~20-25 min of play (10+ minutes a phase); the first launch packs Mesa's entries once. Kept: `keep/env-272p/`,
  `keep/LEIA-ME-272p.md`.

## Console 273p analysed: the write A/B; Mesa's entries packed; the one-frame texture pops (9 December 2026)

Logs brought; some texture pops seen, perhaps LOD, one frame long, maybe not
captured. One handheld launch, ~7 min, four full captures
(`private/runs/console-play-build273p/`).
- **`LSWTCS_WRITEAB` (`tools/sdio_report.py`), minutes 1-6 (3 A, 3 B):** card writes 140 against 3,097 a minute, write time
  3.6 against 70.6 s (log writer 0.5 against 35.7 s, `bg_files` 2.6 against 31.5 s). Hitch time lost 1.4 against 13.7 s a
  minute (B - A +12.3, 90 % +4.5 .. +20.2); stuck submits 0.2 against 7.2 s (+7.0, +0.1 .. +13.9). But the four captures fell in
  minute 5 (B) and their 169 MB of files reached the card into minute 6 (A). Without those two minutes (2 + 2): hitches +10.1
  (-2.0 .. +22.3), stuck submits +7.1 (-4.9 .. +19.1): not shown. The three A minutes all had less hitch time than the three
  B minutes (0.4, 2.5, 1.3 against 4.3, 18.9, 17.9). The card time is shown; the stall link is suggestive, not shown.
  Batching made default in 274 (it costs nothing: the crash path and HOME still write the rings); 274p repeats the A/B.
  `sdio_report.py` now leaves out a minute with a capture and the minute after (`--keepcap` keeps them).
- **Mesa's GLSL entries packed (273's fix):** 3,192 entries, 93.8 MB raw, 26.7 MB stored, in minute 0 (appends 27 s); the
  compile threads' file opens fell from ~1,600 a minute each to 0 after minute 0. Frame 300 at 14.0 s (272p's packs launch
  17.8 s). nvc0 load 965 ms (default on).
- **Texture pops:** the four captures (`shot_*`, at replays 10608-11139) show normal pictures: a capture runs after the combo,
  so a one-frame event is gone. The log has no skipped draws, no draw without a program, 3 `[GLWAIT]` give-ups (those hold the
  previous frame, not a pop), and textures are made before their draws (`[TEXCOST]`: none left late). Cause unknown; could be
  the game's own LOD/mip streaming. `LSWTCS_GLHISTORY=N` (from TCS, never used in LOTR) keeps the last N presented frames at
  640x360 and the full capture saves them as `hist_<replay>/`: run 519 saved 30 frames, holding the game 122 ms (the emulator's
  pictures are broken as always). Memory at the session's end: 279 MB free, 1,331 programs not compiled (low memory), so 30
  frames (~27 MB), not more.

## Build 274: write batching on by default; runs 519-520; staged 274p

- `LSWTCS_WRITEBATCH` default on (=0 turns it off; `LSWTCS_WRITEAB=1` still alternates). Another heredoc slip on the way (a
  Python edit with `\n` asserted and wrote nothing; redone through the Edit tool and a script file).
- **Run 519** (274a, `quick_test picture --warm 20`, `LSWTCS_GLHISTORY=30`): `hist_6895/` with 30 frames; `[WRITEBATCH] on`
  with no switch set. **Run 520** (the staged 274p NRO and env).
- **Staged: 274p** (NRO 461c8646, 58,693,458 bytes, 0.0.1-r274p; `env.txt` 2168b8c2 = plain settings + `LSWTCS_WRITEAB=1`,
  `LSWTCS_SDIO=1`, `LSWTCS_GLHISTORY=30`, `LSWTCS_GLWAITMS=50`). Handheld, one launch, ~20-25 min with loads; ZL + ZR right
  after a pop, a minute apart; describe the pop. Kept: `keep/env-273p/`, `keep/LEIA-ME-273p.md`.
- **Restaged 274p without the A/B** (9 December: no more tests of the same thing; it looks proven):
  `env.txt` c0ff009b = plain settings + `LSWTCS_SDIO=1`, `LSWTCS_GLHISTORY=30`, `LSWTCS_GLWAITMS=50`; play freely, ZL + ZR
  after a pop. Write batching stays the default on the card-time evidence; the stall link is recorded as suggestive.

## Memory review from the logs we have (memory first, 9 December 2026); no build

- **273p's heap over the session:** in use 1,935 MB at replay 150, 2,552 MB when the boot queue finished (3,192 programs built,
  ~350 of them in use: about +475 MB for programs, +100 MB render targets, +42 MB textures), 2,880 MB at most later (textures up
  to 191 MB, render targets 166 MB); free 205-280 MB from replay ~6,000.
- **Program eviction works by reuse, not by the free figure:** 3,777 programs deleted (most built from the saved list and never
  drawn, "idle since replay 0"), and "heap now" equals the figure before every time. Known since runs 415-426: rpmalloc keeps the
  freed memory for reuse and never hands it back to newlib, so `lsw_heap_free_mb` cannot rise; a third compile round grew 6.5x
  less. The 1,331 "not compiled (low memory)" are the saved-list prebuild stopping at `LSWTCS_GLKEEPMB` (512), by design.
- **Who holds the rest** (build 253's `[BIGSITES]`): the 360's memory 598 MB, Mesa's mirror of it 553 MB, textures and render
  targets ~350 MB, thread stacks ~200 MB: structural, no leak.
- **Does it matter now?** Program waits were 4 % of 273p's hitch time (1.9 of 48.9 s; 71 % is outside our replay, in the
  game's loads; `tools/hitch_causes.py`). Since build 253 the free heap levels off instead of falling: 265p 231 MB minimum,
  267p 258 (25 min), 268p 334 (32 min), 270p 501, 273p 205. The crashes at ~100-150 MB free (237p, 251p) were before the XMA
  contexts went on demand. So: no urgent memory problem; the risk left is a long session meeting a heavy area.
- **Cheap headroom if needed:** prebuild only the current level's saved programs plus the first part of the order list,
  instead of all ~3,190 (most are deleted unused later): ~300-400 MB less at the peak and ~50 s less boot worker time, at the
  price of more first-visit program waits. A switch for a later console A/B, not built.

## Build 275: the boot prebuild capped (`LSWTCS_GLPREBUILD`); runs 521-523; staged 275p; the 30 frames/s candidates re-ranked (9 December 2026)

Next: precompile something to relieve memory if that is the smartest step, and name the next
candidates toward 30 frames/s.
- **Why:** 273p built all 3,190 saved programs at boot (54 s of worker time, ~475 MB); the eviction later deleted 2,603 of them
  "idle since replay 0", never drawn (82 %). Each level's list (`levels.bin`, 350-450 programs per open-world area) is already
  moved ahead or read again from the pack at the level's start (`prog_queue_level_first`, `prog_level_reread`).
- **`LSWTCS_GLPREBUILD=N` (`gl_backend.cpp` read_list; 0 = all, the default):** the boot reader queues only the first N of the last
  session's first-use order, then skips the rest of the pack and the folder; `[GLPROG] boot prebuild capped at N`.
- **Runs 521-522** (emulator, `play --secs 90`, build 275a, cap 400 against 0): cap 400 queued 400 in 377 ms (all 2,007 in 1,199 ms),
  each Prologue level read its missing ones again from the pack (138, 183, 186), 932 programs compiled against 2,007, heap free
  833 against 618 MB at the end, 0 hitches in both. The emulator does not price compiles: the console's first-visit cost is the
  question. **Run 523**: the staged 275p NRO and env.
- **Staged: 275p** (NRO 9a16c74d, 0.0.1-r275p; `env.txt` 7b1859e9 = 274p's + `LSWTCS_GLPREBUILD=600`). Replaces 274p (never run).
  Read: heap free over the session against 273p, program waits in `tools/hitch_causes.py` (273p: 1.9 s of 48.9), level-start
  rereads, and any `hist_<replay>/` for the pops. Kept: `keep/env-274p/`, `keep/LEIA-ME-274p.md`.
- **Where the frame stands (273p, mixed areas, 161 windows of 60 frames):** swap-to-swap p50 31.4 ms, p90 38.9; 24 % of windows
  over 33.3 ms (mostly the open world). CPU per frame: main 23.8 ms, the turn (sched 7 15.7 + sched 1 8.3) 24, render 16.2, Mesa
  10.1; GPU draws..present 21.3 p50 (28 in the open world). CPU clock 1785 MHz in this session.

## E1 (native main-thread functions) checked against 273p's profile: not worth it as hand rewrites (9 December 2026)

Question: can E1 be done mostly in the emulator? Started. Census first (`tools/hwprof_report.py --band 2`,
273p, minutes of play; `--nm` must be the devkitA64 nm under msys2/opt):
- **The main thread is still flat:** the largest guest function is 1.2 % of its samples (sub_82512620), the top 40 sum ~25 %;
  13.7 % is blocked on the D3D lock (rmutexLock) and 3.8 % in the game's 1 ms sleeps (KeDelayExecutionThread). The top ones are
  big game functions (260-2,460 generated lines, up to 43 calls and 113 branches): a guarded hand rewrite of one would take
  ~1 % of the thread at best; gameplay 20's flat table gave the same picture (82522978 2.9 ms own a frame, the rest ~1.2 ms).
- **By instruction (`tools/hwprof_classes.py --sched 0 --band 2`):** guest code 70 % of the thread; of it, loads 67 % and
  stores 20 %; the leaf `ldr` alone 55 %; loads at `[x0 + imm<1024]` 13 %. The cost is memory traffic spread over all guest
  code, which points at code generation (how values travel through memory), not at single functions.
- **Answer:** correctness of a native function can be checked in the emulator (the guard), the gain only on the
  console; but with this profile hand rewrites pay too little. Options: (a) one native version of the render-list
  path (82522978 and its callers, ~3 ms own, ~9 ms inclusive a frame), or (b) a code-generation study of the loads (what
  `[x0]` is in the hot functions, whether values could stay in registers), which helps every guest thread.

## The main thread's guest code by memory kind; build 276: hot guest functions together (`hot_order.ld` generated at last); run 524 (9 December 2026)

Next: the loads, in the smartest way, emulator first; the console test waits for a build with more in it.
- **273p, main thread, guest code by the leaf instruction's base register** (ctx and base registers from each function's
  prologue moves; scratchpad script, now recipe 63): guest memory loads ~46 % (base+reg 24 %, derived pointers 22 %), the
  PPCContext 27 % (argument registers r3-r12 loads 7.5 % and stores 3.5 %, **the quantum counter `gil_ctr` (+328) 5.0 %**,
  f/v registers 5.3 %, r1 2.2 %, fpscr 0.9 % (the flush toggles' test), lr stores 0.6 %), host stack 9 %, ALU/FP 13 %. Sched 7
  the same shape (args 13.4 %, `gil_ctr` 4.6 %). Context offsets from the cross compiler (`offsetof`, PPC_CONFIG_CTX_ALL_REGISTERS
  keeps every field: r3 0, r1 16, r4-r10 32-80, lr 256, fpscr 324, gil_ctr 328, f0 336, v0 592).
- **The counter's samples are function entries:** 1,109 of its 1,340 samples sit at instruction 0 (the first instruction of
  nearly every prologue), and **9.6 % of all guest-code samples are on a function's first instruction**: the cost of reaching
  the code (instruction cache / TLB, indirect-branch targets), not the counter. 4,819 guest functions sampled; 90 % of the
  samples in 1,207 functions (2.5 MB), 78 % in the first 4 MB of `.text` (PGO's `.text.hot`), the rest over 36 MB.
- **The order file was never made for LOTR:** CMake passed `--section-ordering-file=hot_order.ld` since M0.5 (from TCS) but
  the file was the empty placeholder. TCS's order (run 37, docked) showed no visible frame effect (under 2 %, noisy).
- **Build 276 (`tools/hot_order.py`, CMake `LSW_HOT_ORDER`, default ON):** 1,942 guest functions holding 95 % of 8 console
  sessions' guest samples (263p-273p, each session normalised to the same total), hottest first after `.crt0`, 4.31 MB; each
  pattern also names `.text.hot.X` and `.text.unlikely.X` (PGO's section names, which TCS's `.text.X` alone would miss). Layout
  only, relink only. Checked: `_start` at 0, the hottest at 0x130, 1,940 of 1,942 under 5 MB.
- **Run 524** (emulator, `level`, 276a): the level in 154 s, frame 7,309, 0 crash lines. The gain needs the console: by ns per
  guest call and the main thread's CPU against 273p (tested later, with other changes).
- **What is left in the 27 % of context traffic:** arguments go through memory by design (calls read r3-r10 from the
  context), so cutting it means a different calling convention, not a pass. Small, separate cuts: the counter in a fixed host
  register (`-ffixed-x28` in GameCode: no load and store a call, one register fewer for big functions), the flush toggles as
  compile-time no-ops while `LSWTCS_FPCRFIXED` is the default (~1 %), the `lr` stores (`PPC_CONFIG_SKIP_LR`, if nothing reads it).

## Build 276b: the flush toggles compiled out (`LSW_FPCR_CONST`); the counter-in-a-register and lr ideas dropped; runs 525-526 (9 December 2026)

Decision: the three small context cuts go ahead.
- **Dropped, the quantum counter in a fixed register (`-ffixed-x28`):** the runtime forces a turn holder to its quantum by
  writing another thread's counter (`g_sched_ctxp[holder]->gil_ctr |= 0x3FF`, kernel_stubs.cpp), which a register cannot
  take; and host code calling into guest code would see x28 changed. Also dropped: counting only in non-leaf or looping
  functions, since a spin loop whose body calls a leaf would then never reach a quantum.
- **Dropped, `PPC_CONFIG_SKIP_LR`:** the runtime reads `ctx.lr` in spinlocks, critical sections and waits, and the generated
  code reads it (202 reads in one unit; mflr); 0.6 % is not worth that.
- **Built: `tools/passes/flush_mask.py` stage 2** (its own mark; `ppc_context.h` only): `LSW_FPCR_CONST` (CMake option, GameCode
  only, default ON) puts `if constexpr (LSW_FPCR_CONST != 0) return;` at the top of the four toggles. Same behaviour as the
  default since build 230 (mask 0: FZ never set); the runtime keeps the mask form and prints a notice if `LSWTCS_FPCRFIXED=0` is
  asked in such a build. **The NRO 55.75 -> 53.50 MB** (2.3 MB less code); `msr fpcr` in the ELF 50,964 -> 5.
- **Runs 525-526** (emulator, 276b = 276a + this): `level` reached in 168 s, 0 crash lines; `play --secs 90` 8,609 frames over
  291 s, 0 crash lines. The gain needs the console (the main thread's csr loads were 0.9 % of its guest code in 273p, plus the
  code fetch the smaller code saves).

## The turn checked again (nothing large left); PGO retrained for build 276 (the flush change broke 30 % of the profile); 276p staged; runs 527-530 (9 December 2026)

Next: performance work that needs no console session.
- **The turn (273p, band 2):** sched 1's busy time: `pm4_extract_ib` ~22 % (the NEON register copy, memory-bound), memmove /
  memcmp ~14 % (the record's constant blocks, `pack_floats`, `get_shader`'s ucode compare), `gpu_shm_track` 7 %. All tuned over
  builds 189-262; each remaining item ~0.2-0.5 ms a frame. Sched 7: ~13 % of its turn samples in the game's D3D layer
  (0x82D0xxxx-0x82D2xxxx), **not busy-waits** (E4): vector loads and stores into its command buffers. E4 has nothing to cut there.
- **The PGO profile no longer matched build 276b:** the game code compiles with `-w`, so profile warnings never show. One unit
  (game_7) recompiled without `-w`: **381 of 1,280 functions "number of counters ... does not match", exactly the 381 with flush
  toggles**; the others matched. A use build with the old profile (NRO 58.22 MB, kept as `keep/build276p-oldprofile`) would
  have lost the profile on most FP code.
- **Retrained:** `build/switch-pgo3` `LSW_PGO=generate`, NACP 0.0.1-pgo5 (the reconfigure must run in devkitPro's msys bash; the
  plain `cmake` in the Git Bash shell left the cache unchanged, so an earlier "r276p" NACP set there had not taken).
  - **`tests/scripts/lotr_train_emu.txt` fixed:** it waited for 3,000+ draws to call the level; without shadows (default since
    249) the Prologue draws ~2,300-2,500, so **run 527** stopped at that line after 615 s (boot and menus only). 1,800 (**run 528**)
    met an intro screen at 78 s. Now `quick_test level`'s condition: 1,500+ draws for 8 s from 18 loads on.
  - **Run 529:** the console's single state `MPSHBIkwregdqnbmyz1i375@*6>"|`, 2 players, WALKOFF 256 / core 1, TEXTKEEP; level at
    158 s, script done at 505 s, 5 snapshots. `private/pq` (old kept as `private/pq-232`) <- `tools/pgo_merge.py private/pgo-emu/t3`:
    71 `.gcda` (69 before).
  - **276p** (`LSW_PGO=use`, NACP 0.0.1-r276p): NRO 56,866,642 B (275p 58,693,458). game_7 again without `-w`: **0 mismatches**.
- **Run 530** (emulator, 276p, `play --secs 90`, the console's env with the cap 600): 11,369 frames over 248 s, 0 crash lines,
  `[FPCRFIXED]` and the prebuild cap lines present.
- **Staged: 276p** (NRO 5495a090, `env.txt` unchanged 7b1859e9). Replaces 275p (never run; 276p contains it). Read: heap free and
  program waits against 273p (the cap), ns per guest call and main/sched 7/sched 1 CPU a frame against 273p (order, toggles,
  profile; across sessions, so indicative), `hist_<replay>/` for the pops. Kept: `keep/env-275p.txt`, `keep/LEIA-ME-275p.md`.

## Build 277: one console test for every performance candidate (letter c, 5/8 in session, the GPU bench at a mark); runs 531-534; staged 277p (9 December 2026)

Next: one build with every performance candidate, to settle it;
do what is best in that build (visual-change candidates accepted).
- **What is left to measure and what is not:** 3/4 scale (`6`) is already the default (gameplay 25); the picture letters (grass,
  foliage, detail, farclip) changed nothing measurable in 242p and stay out; GPU 768 MHz is excluded by the goal; adaptive
  resolution (A2) needs a Mesa width edit, not built; the sky pass (E5) is not identified, so it waits for the bench's prices.
- **Letter `c` (build 277; was ZCULL, now `LSWTCS_ZCULL=1`, out since run 62):** draws whose pixel shader key's top 32 bits are in
  `LSWTCS_GLSKIPPS` (default `4AC0A42C`, the additive effect: 4.2-4.6 ms of GPU at full scale in gameplay 15) are not issued, capture
  frames included; `[SKIPPS] state ...: N draws` per window. Its frame price, for deciding whether a low-resolution version pays.
  Every printable ASCII symbol was taken (and `,` separates states), hence the reuse.
- **`LSWTCS_GPUBENCH_ONMARK=N`:** the GPU bench's rounds start at the tester's first mark (ZL + ZR + left stick click) and stop
  after N, so the A/B windows before it carry no 1 s holds and the bench runs where the tester stands still (the open world).
  `LSWTCS_GPUBENCH_FAKEMARK=S` (emulator: a script cannot press the combo) counts a mark S s after the first heavy frame.
- **Run 531** (emulator, 277a, `level`, states default / +c / 5/8 every 15 s, bench 3 rounds at a fake mark at 60 s): the bench
  started at the mark, ran 3 rounds (198-544 trivial-PS draws) and stopped; `[SKIPPS]` 638 draws in a `c` window; 0 crash lines.
  **Runs 532-533** (`picture`, default and `c`): the emulator's composite output is garbled in both (its known limit), so the
  effect's look waits for the console captures.
- **Run 534** (emulator, 277p, `play --secs 60` with the console's states): 9,809 frames over 214 s, 0 crash lines, 5 windows of each
  state, `[SKIPPS]` 468-811 draws a `c` window, no bench without a mark.
- **Staged 277p** (NRO d8cbbf3f, 56,870,738 B, 0.0.1-r277p; `env.txt` 42480b9d: 275p's plus the three states and the bench at the
  mark, 6 rounds 20 s apart). Replaces 276p (never run). Read: per state, load-matched frames/s and swap-to-swap p50/p90, GPU
  draws..present, CPU per chain (`[THREADCPU]`); `tools/bench_report.py` for the open world's prices; captures per state for
  Across sessions against 273p: ns per guest call and main/sched 7/sched 1 CPU (order, toggles, profile), heap and
  program waits (the cap). Kept: `keep/LEIA-ME-276p.md`.

## Console gameplay 277p (9 December 2026, handheld, 662 s; `private/runs/console-play-build277p`)

States default / `c` / `9` every 15 s, 44 windows (3 dropped for a gap over 1 s: captures, the bench); one mark at ~272 s in the
open world (Trollshaws), then the GPU bench's 6 rounds; 2 captures (9245 default, 20599 `c`).
- **5/8 scale (`9`) against 3/4 (`6`): +7.5 % frames/s (90 % interval +1.4 to +13.5 %), shown** (33.97 against 31.61, n=14 each,
  `ab_windows.py --skip-gaps 1.0`, windows with 20+ frames of 1900+ draws). `[GLSPAN]` medians: GPU draws..present 21.0 against
  26.9 ms, idle gap 6.6 against 0.6 ms, but swap-to-swap p50 27.8 against 27.7: the median frame is unchanged, the gain is in the
  slow frames. At 5/8 the GPU waits 6.6 ms a frame: the CPU chain holds the median. CPU per thread unchanged (main 23.7 / 24.5).
  A visual trade (3/4 chosen in gameplay 25), so it stays a letter until decided.
- **`c` (PS 4AC0A42C not drawn): -0.8 % (-12.6 to +10.9 %), not shown;** GPU draws..present 26.8 against 26.9 ms. 944-15,908 draws a
  window skipped, no frame saving at 3/4 in this play: the 4.2-4.6 ms of gameplay 15 (full scale, another scene) does not carry over.
  Dropped as a candidate; the letter stays for tests.
- **GPU bench in the open world (`bench_report.py`, 6 rounds, plain 25.8 ms; plain again +2.45 ms median, range -0.1 to +7.3):**
  pixels off -13.8 ms, trivial pixel shaders -11.0, **resolve copies off -5.2 (range -6.7 to -3.0: every round)**, resolves off
  -3.9, textures unbound -2.1; specialisation, quads, stamps, clears within the noise. The frame is pixel-bound (resolution and
  pixel shader cost) and the resolve copies the hand-over cannot replace are the one non-pixel item clear of the noise.
- **Across sessions, against 273p (`THREADCPU` default state, the same first 300 s):** main 24.8 / 24.9 ms a replay, sched 7
  15.7 / 15.8, sched 1 7.4 / 7.8, all guest 55.9 / 55.6 ms, ns per guest call 234 / 230: **the hot order, the flush toggles
  compiled out and the retrained PGO show no CPU change** (within the noise; recipe 40).
- **The prebuild cap (600 programs at boot):** heap free at the end 436 MB against 279 MB in 273p; 0 programs refused for low
  memory against 1,331; hitches after 60 s with a program build of 30+ ms 6 (394 ms) against 12 (2,969 ms) in a session 1.5 times
  longer; all hitches 81 in 662 s (27.2 s, captures and bench included) against 79 in 431 s (47.8 s). The cap stays (default).
- **Next:** (1) the decision on 5/8; (2) the resolve copies (~5 ms GPU): which ones the hand-over refuses (`[HANDOVER] no:`
  lines, 7 kinds) and whether they can be handed over or done at scale; (3) at 5/8 the CPU chain holds the frame again.

## Build 278: 5/8 scale and the prebuild cap in the default; run 535 (9 December 2026)

Decision: every change that raised frames/s goes in the default.
- **The built-in default state is `MPSHBIkwregdqnbmyz1i375@*9>"|`** (5/8 scale, console 277p +7.5 % frames/s, shown);
  `LSWTCS_ABSTATES=MPSHBIkwregdqnbmyz1i375@*6>"|` = the 3/4 default of builds 236-277. `private/console/sd/lotr/env-normal.txt` updated
  the same way (it sets ABSTATES itself).
- **`LSWTCS_GLPREBUILD` defaults to 600** (277p: heap free 436 against 279 MB, 0 programs refused for low memory, fewer compile
  hitches); `=0` builds them all.
- Letter `c` stays out (nothing measured). Nothing else of 275-277 measured better; the CPU changes (hot order, flush toggles out,
  PGO retrain) stay in as they cost nothing.
- **Run 535** (emulator, 278a, `level`, no env states): `[GLPROG] boot prebuild capped at 600`, state `...@*9>"|`, the level in
  179 s, frame 8,464, 0 crash lines.

## Release 0.1.0 rebuilt on build 278 (9 December 2026, run 536)

Next: the first release and the GitHub README. Release 0.1.0 had never been published (its build-250
test showed fans and black cutscenes, since fixed), so the version stays 0.1.0.
- **NRO:** build 278 with PGO (`build/switch-pgo3`, `LSW_RELEASE_VERSION=0.1.0`, cleared again after: NACP 0.0.1-r278p), sha256
  3f291c7b...; ELF `private/console/keep/lotr-release-0.1.0-build278.elf`. `profiles/lotr-release.env` and
  `lotr-release-testing.env` set the 5/8 state (`@*9>"|`).
- **Zip:** `private/release/v0.1.0/lotr-v0.1.0.zip` (sha256 f5c29613..., 24,575,520 B: `switch/lotr/lotr.nro`, `lotr/env.txt`,
  `lotr/env-testing.txt`); the build-250 zip kept in `private/release/old-build250/`. Not published (approval needed).
- **Run 536** (emulator, the release NRO, `play --secs 60`): 10,379 frames over 224 s, 0 crash lines, prebuild cap 600, state
  `...@*9>"|`.
- **README and CHANGELOG** rewritten for this 0.1.0: about 34 frames/s handheld open world (277p, 5/8), the nine console sessions
  after 265p's guest-heap crash without one, menus confirming with A, packs, native inflate, batched writes.

## Build 279: LOTR's own save container (it shared TCS's); the save move; release 0.1.0 rebuilt; runs 537-539 (9 December 2026)

Report: a save made in LOTR showed up as a new save in TCS, as if both wrote to the same place; the saves must be laid out as
in TCS, with the Switch's dates right, fixed first.
- **Cause:** `lsw_save_platform.h` was copied from TCS with its save ID (`0x054C535443530000`, "LSTCS") and the comment "always use
  TCS's explicit ID": both games mounted one account save container. The packages do not collide (LOTR `00000001/savegame_<n>`,
  "Game: 1"; TCS `savegame_<n>_<hex>`, "Progress: ..."), but each game's enumerator listed the other's, and they shared 16 MB.
- **Fix:** LOTR's own ID `0x054C4F5452000000` (0x05 "LOTR"), mount `lotrsave`. `save_migrate_from_tcs()` (`save_switch.cpp`) at boot:
  if LOTR's container is empty, the LOTR packages in TCS's container (only names `savegame_<digits>`, with `.xcd` and `.lswtime`
  dates and the type folder's date) are copied and committed; then every LOTR package that LOTR's container holds is removed from
  TCS's container and that committed. A failed copy removes nothing; the cleanup repeats on later boots; TCS's container is never
  created; `LSWTCS_SAVEMIGRATE=0` off; `[SAVEMOVE]` lines.
- **Dates:** the `.lswtime` mechanism (TCS log65: the console's UTC time beside each saved file, read back as its file time) was
  already in LOTR and moves with the packages. LOTR never asked for the time zone (`ExGetXConfigSetting` 3/1-7) in any console
  session, and in runs 537-539 never called `RtlTimeToTimeFields` on the way to the level: no evidence yet that LOTR shows a save
  date at all. `[TIMEFIELDS]` (new, first 16 calls with lr) will show it on the console. The emulator's menu captures are cropped
  (run 538), so the save screen was not seen.
- **Run 537** (emulator, 279a, `level`, a TCS package planted beside LOTR's `savegame_1` in the old container): LOTR's container
  created, 5 files copied (60,984 B), commit 0x0, `savegame_1` removed from TCS's container, commit 0x0; TCS's `savegame_100_247e8`
  left in place; the level at 180 s, 0 crash lines. Backup of the emulator's saves before: `private/emu/ryubing-1.3.3/save-backup-before-279`.
- **Run 539** (emulator, the release NRO, `play --secs 45`): 9,209 frames over 198 s, 0 crash lines, `[SAVEMOVE]` 0 packages left.
- **Release 0.1.0 rebuilt:** PGO NRO ae9d0a19 (ELF `keep/lotr-release-0.1.0-build279.elf`), zip `private/release/v0.1.0/lotr-v0.1.0.zip`
  cf7affd2 (24,593,449 B); staged for the test console's card with `env-testing.txt` to be used as env.txt.

## Build 279b: the Load Game screen's save dates (it read 1/1/0 0:00); release 0.1.0 rebuilt; runs 540-548 (10 December 2026)

Console test of the 279 release: the save move worked (`[SAVEMOVE]` 2 packages, 9 files, both commits 0x0; TCS's
phantom slot gone); ready to publish except the save date, which read 0/0/0 (capture: both slots "1/1/0 0:00").
Logs `private/logs/2026-12-09_23-50-26` (not archived separately: kept as is).
- **Where the date comes from** (static, `tools/str_xref.py "%d/%d/%d %d:%.2d"` -> `sub_82756C18`): each slot's 24-byte record
  (`sub_82444578`) is filled by `sub_82449D08` (FileTimeToLocalFileTime `sub_82CFD300`, FileTimeToSystemTime `sub_82CFD278`) from
  the last write time that `sub_8246F4C8` gets with the guest CRT's FindFirstFile (`sub_82CFDC78`) on `save:\GAME<slot>`. That
  FindFirstFile opens `save:\` with NtOpenFile (options 0x4021, a folder) and lists it with NtQueryDirectoryFile, reached through
  the import table. Our NtOpenFile could not open a folder and NtQueryDirectoryFile was a stub answering "no more files", so the
  record kept its initial 1/1/0 0:00. (TCS reads its dates through NtQueryInformationFile, which worked.)
- **Fix (`kernel_stubs.cpp`):** NtOpenFile opens a folder under a mounted save root (`LSWTCSRuntime` `CreateFileA` with backup
  semantics; `LSWTCS_SAVEDIRQUERY=0` the old refusal); NtCreateFile's folder branch records it too; NtQueryDirectoryFile lists such
  a folder through `FindFirstFileA` (dates from the `.lswtime` files), one X_FILE_DIRECTORY_INFORMATION a call, mask and RestartScan
  honoured, NO_SUCH_FILE when nothing matches; NtClose forgets it. Other handles answer as before. `[DIRQUERY]` (first 16 opens and
  entries), `[SYSTIME]` (first 8 KeQuerySystemTime), `[FILETIMES]` (first 24 file-time answers), `[TIMEFIELDS]` (first 16
  conversions), and the first 12 `[SAVE] XamContentCreateEnumerator` / `XamContentCreateEx` lines now on stdout.
- **Emulator path to the Load Game screen** (runs 540-546 missed it: the title's Start/A path starts the Prologue): the level
  first (`waitdraws 1500 8000 600 START A Y LOADS=18`), then `press START` (pause), `press A` (Load Game). The emulator's pictures of
  menus are black or scrambled, so the logs are the check.
- **Run 547** (emulator, 279b, that path): the save list enumerated, `save:\` opened, `GAME1, 60652 bytes, written 2026-12-08 15:15
  UTC` listed, the time zone read (`ExGetXConfigSetting` 3/1-7, Switch rule), `[TIMEFIELDS] 2026-12-08 15:15:47` converted for the
  slot: the date reaches the screen's record. The console shows it in the Switch's zone (the zone path is TCS's, verified there).
- **Run 548** (emulator, the release NRO, `play --secs 45`): 10,739 frames over 228 s, 0 crash lines.
- **Release 0.1.0 rebuilt:** NRO f6445b1c (ELF `keep/lotr-release-0.1.0-build279b.elf`), zip f0780f14 (24,601,453 B); staged on
  `private/console/sd`.

## Release 0.1.0 published (10 December 2026)

Published once the dates were right. GitHub release `v0.1.0` on `g-brrzzn/lego-lord-of-the-rings-nx`
(the repository is private, so the release is too), tag on main, asset `lotr-v0.1.0.zip` (24,601,453 B, sha256 f0780f14...; NRO
f6445b1c, build 279b with PGO), notes from CHANGELOG.md's 0.1.0 entry. The save dates were checked in the emulator (run 547), not
yet on the console.

## Build 280: the game's language from the Switch's system language (`LSWTCS_LANGUAGE`); runs 549-565 (10 December 2026)

Every build so far ran in American English: `ExGetXConfigSetting` answered language 1 (English) and country 103 (United
States), and `XGetLanguage` 1.
- **What the disc has** (`GAME*.DAT` on the emulated card, names and the text table read directly):
  - the text table (UTF-8 CSV in GAME.DAT, header row near +0x99600) has 13 languages: `ENGLISH` (UK), `AMERICAN`, `FRENCH`,
    `GERMAN`, `SPANISH`, `ITALIAN`, `DANISH`, `RUSSIAN`, `POLISH`, `FRENCH_CANADIAN`, `LA_SPANISH`, `BRAZILIAN`, `DUTCH`
    (`LANGUAGE_NAME` row: "English (UK)", "English (US)", "Français", ..., "Português (BR)", "Nederlands (NL)");
  - cutscene dialogue: 608 `.xma` names in GAME.DAT, of which `*_dx_eng` 98, `*_dx_fre` 92, `*_dx_ger` 92, `*_dx_mex` 92;
  - title screens per language in GAME4.DAT (`titles_french_nxg.gsc`, `titles_german_...`, `titles_spanish_...`,
    `titles_italian_...`).
- **How the game picks it** (static, `tools/ppcdis.py`): `sub_82449790` (8 callers) asks the country through its own XGetLocale
  copy `sub_82CFC7E0` (XConfig 3/0x0E, a byte; the country-to-locale table at 0x82219BA0 decoded with the image: US 103 -> 36,
  GB 35 -> 35, France 34 -> 12, Canada 16 -> 5, Mexico 71 -> 22, Brazil 13 -> 4, Netherlands 74 -> 23, Denmark 25 -> 10, Poland
  82 -> 26, Russia 88 -> 37), then the language through its XGetLanguage copy `sub_82CFC9E0` (XConfig 3/9; 1..12, else from the
  AV region, else English), and stores its own number at 0x82F5156C: English 2 (UK) or 3 (American, for a locale in the Americas:
  Brazil, Canada, Chile, Colombia, Mexico, US); German 4; French 5, 21 with Canada; Spanish 6, 22 in the Americas; Italian 7;
  Portuguese 9, 18 with Brazil; Polish 16; Russian 17; and by country alone Netherlands 8, Denmark 10 (also Norway 11, Sweden 12,
  Finland 13, Greece 14, Czech Republic 15, China 19, with no text).
- **Change (`kernel_stubs.cpp`, `platform_switch.cpp`):** `LSWTCS_LANGUAGE` (default `auto`) picks language and country:
  `auto` reads the Switch's system language (`setGetSystemLanguage`, `lsw_switch_system_language`) and maps its tag; codes
  `en`/`en-us`, `en-gb`, `fr`, `fr-ca`, `de`, `es`, `es-419`/`es-mx`, `it`, `nl` (English + Netherlands), `da` (English +
  Denmark), `pl`, `ru`, `pt-br`/`pt` (the game has no European Portuguese text); a region the table lacks falls back to its
  language (`fr-be` -> `fr`), anything else to `en-us` (the old setting). `XGetLanguage` answers the same language.
  `[LANGUAGE]` logs the pick and the game's number as it changes (a host thread polls 0x82F5156C every 100 ms for 2 minutes).
  `env.txt` and `env-testing.txt` of the release carry `LSWTCS_LANGUAGE=auto` with the codes; README "Language".
- **Emulator tool:** headless Ryubing ignores `Config.json`'s `system_language` (runs 550-555 all read `en-us`); it takes
  `--system-language NAME` on its command line. `emu_run.py` / `quick_test.py --system-language NAME` pass it.
- **Runs (emulator):**
  - 549 (first form, `LSWTCS_LANGUAGE=fr`, `level`): language 4 / country 34 answered; in the Prologue at 180 s (frame 8447),
    0 crash lines (the cutscenes before it would use `_dx_fre`). Its number log read a wrong address (0x8275156C; `lis -32011` is
    0x82F5).
  - 550-555 (`boot`, Config.json languages, then `nl` and `fr`): the system language read `en-us` every time (above); `fr` gave
    the game's number 5 in the third query.
  - 556-564 (`boot`, change-tracking log; `--system-language`): French -> 5, CanadianFrench -> 21, BrazilianPortuguese -> 18,
    LatinAmericanSpanish -> 22, Japanese -> 3 (fallback), AmericanEnglish -> 3 (as before), `nl` -> 8, `da` -> 10, French
    system with `LSWTCS_LANGUAGE=en` -> 3. Each 2 (the default) at 0.0 s, the pick at 0.1 s; 0 crash lines.
  - 565 (final NRO 15425554, system French, `level`): 5 (French), in the Prologue at 148 s (frame 7119), 0 crash lines; the 39
    `[TEXTPATCH]` lines as before (e.g. Danish "din Switch-konsol").
- **Not verified:** the text and the dub on screen and in the speakers (the emulator's menu pictures are black, and no log names
  the `.xma` the game streams); which voice track the languages without their own dub get (Italian, Danish, Russian, Polish,
  Dutch, Brazilian, Spain's Spanish); a save made in one language loaded in another. ELF `keep/lotr-build280p.elf` (the final
  NRO); the four earlier forms differed only in the log lines and their ELFs were not kept.

## Release 0.1.1: languages (build 280); run 566 (10 December 2026)

0.1.0 answers English + United States to the game whatever the console, so a language change needs a new NRO.
- **NRO:** build 280 with PGO (`build/switch-pgo3`, `LSW_RELEASE_VERSION=0.1.1`, cleared again after: NACP 0.0.1-r280p), sha256
  cb84d2a1...; NRO and ELF `private/console/keep/lotr-release-0.1.1-build280.{nro,elf}`.
- **Zip:** `private/release/v0.1.1/lotr-v0.1.1.zip` (24,603,312 B, sha256 4ba66235...: `switch/lotr/lotr.nro`, `lotr/env.txt`,
  `lotr/env-testing.txt`); `env.txt` is 0.1.0's plus `LSWTCS_LANGUAGE=auto` and the codes.
- **Run 566** (emulator, the release NRO, system language French, `play --secs 45`): `[LANGUAGE]` fr -> the game's number 5
  (French) on both of its passes (0.1 s and 2.9 s); in the Prologue at 148 s; 9,570 frames over 197 s, 0 crash lines;
  35,632 audio buffers, `[XAWAIT]` 4 waits over 16 ms.
- **CHANGELOG** 0.1.1 entry (languages; checked in the emulator, not yet on a console; updating = extract the zip again);
  README status "test release 0.1.1". Published as GitHub release `v0.1.1` (the repository is public).

## 0.2.0: the port on renut_nx_ultimate_base (18 December 2026)

From 0.2.0 the port is built on renut_nx_ultimate_base (ReXGlue code generator and SDK, the Renut renderer on deko3d)
instead of the TCS runtime and OpenGL. The rebase's sessions, console tests 1-12 and their numbers are in
`docs/ultimate-rebase-plan.md` and `docs/ultimate-rebase-timing.md`; this log keeps 0.1.x's runs.

- **Console, handheld, 1020 MHz (no overclock):** about 30 frames/s in the open world with shadows and reflections
  drawn and dynamic resolution 450-720 (FSR 1); two-player split screen a little lower, by place (test 12: 22.9-25.2 in its 65 s).
- **0.1.1's player items on the base:** native inflate, the game-file check, the main menu without Marketplace,
  L + R + Minus (with an on-screen notice from test 12), the system language, the right stick not inverted.
- **Split screen below 720 lines:** the HUD's scale waited for the frame's last final composite
  (`lotr_ui_upscale_last_composite`); tests 11 (broken) and 12 (whole).
- Release 0.2.0: the package 12 sources with version 0.2.0 in the NRO's metadata.

## Release 0.2.1: the web installer (19 December 2026)

0.2.0's NRO held the game's translated shaders (built without `BANJO_RENUT_RELEASE_SHADERS`); 0.2.1's has none.
- **NRO:** `tools/build_switch_release.bat` with `BANJO_RENUT_RELEASE_SHADERS=ON` set in `app/out/switch-pgo-use`'s cache
  (`CMAKE_EXTRA` only applies to a new build folder); 85,051,218 B against 0.2.0's 113,571,666; 200 of 200 samples of the
  GLSL package found in 0.2.0's NRO, 0 in 0.2.1's; 0 build-machine paths (`-fmacro-prefix-map`). NRO, ELF and map in
  `out/release_0.2.1/` (ignored). Without `deko3d_glsl.bin` beside it: the "Shaders not installed" screen.
- **Installer** (`g-brrzzn/lego-lord-of-the-rings-nx-installer`, a fork of renut_nx_ultimate_installer): the shaders from
  `default.xex` (280) and 329 records of the DAT files (6,445; `tools/lotr_shader_records.py`, the DFLT inflate in
  `lib/tt_inflate.js`); the translator and uam rebuilt from this tree (uam: 60 of 60 identical to the PC's); both zstd
  dictionaries trained on the page (no dictionary made of the game's shaders is published; 20 MB of GLSL and 69 MB of
  variants on the card against 17 and 69 with published ones); 53,479 variants from the pipelines, the predictor
  (score >= 0.2) and 103 logs that name variants compiled in play. The page's zip and the Node test's are byte-identical
  (Edge 159 headless, 554 s; Node 496 s, 11 threads).
- **Emulator, installer cards** (`out/emu_runs/inst_15x`, 7-minute walk): inst_153 with the list from 9 logs: 313
  compiles in play, 60 with a draw waiting (4,960 ms); inst_154 (update path, `sdmc:/lotr`) and inst_155 (game files in
  `switch/lotr/game_root/`, the installer's folder index read in 6.1 ms) with 103 logs: 11 compiles, 0 waits; inst_156/157:
  the missing-shaders screen (lines wrapped at 80 columns in 156, fixed in 157). The first inst_152 stopped 15 s in: a
  test `lotr.toml` with a key twice made the toml parser throw, and Ryubing stops in the unwinder (docs/04).

## Console test 13: the installer's card, 0.2.1 (19 December 2026)

Logs: `private/runs/console_test_13_021/` (`renut_002.log`; `renut_001.log` there is test 12's, copied again). Handheld,
`lotr_console_test.toml`, the game in `sdmc:/lotr/` (the leave-out path), the page's 53,479 variants; 91 s, closed
from HOME, no crash.
- The installed GLSL package (6,725 shaders, 18 MB in memory) and the DKSH cache (53,479) read; most 10-second windows
  at 30.00 frames/s (1 % low 25-28); the loads' windows 1 % low 1.6-5 frames/s.
- 44 variants compiled in play (28 while the prebuild waited, 8 with a draw waiting, 1,808 ms in all), nearly all in
  one level load (14:36:08-24): a place none of tests 1-12 or the emulator walks recorded. 17 had a PC-build base, none
  of them in the list (2 in the "more" level); 27 named the page's GLSL, which the variant tool could not read.
- `tools/deko3d_variant_cache.py --runtime-glsl-package <the page's deko3d_glsl.bin>`: bases matched against the page's
  GLSL too (44 of 44 now). Installer release remade with 106 logs: 53,523 variants (the 44 in).
