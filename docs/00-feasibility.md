# Feasibility (27 November 2026)

Everything here was measured statically from the user's own disc, on the PC; nothing has run yet. The disc image is
`LEGO The Lord of the Rings (World) (En,Fr,De,Es,It,Nl,Pt,Da,Pl,Ru).iso` (8.74 GB, Redump, XGD3).

## The disc

| Item | Value |
|---|---|
| Game partition | XDVDFS at 0x2080000, 41 files, 5.94 GiB |
| Executable | `Default.xex`: 6.6 MB; LZX-compressed and retail-encrypted |
| Image | 0x11E0000 (18.7 MB) at 0x82000000; entry 0x82CFC060 |
| Title ID / media ID | 0x5752081D / 0x5AC0DB15, disc 1 of 1 |
| Game data | `GAME.DAT` 1.64 GB, `GAME1.DAT` 1.33 GB, `GAME2.DAT` 1.34 GB, `GAME3.DAT` 1.34 GB, `GAME4.DAT` 183 MB, `GAME0.DAT` 151 MB: TT's archive format, as TCS's `game.DAT` |
| Movies | `movies\<name>\<fps>fps\<name>.fmv` through TT's own `NuFmvStream` / `FMVManager`, inside the DAT files; codec not yet identified |
| Sections | `.rdata` 2.4 MB, `.pdata` 0.3 MB (41,031 entries), `.text` 11.2 MB, `.data` 3.8 MB, `.tls`, `.XBMOVIE`, `.idata`, `.XBLD`, `.reloc` |

For comparison, TCS's `.text` is 13.8 MB.

## Toolchain differences from TCS

| | TCS (2007) | LOTR (2012) | Consequence |
|---|---|---|---|
| XDK libraries | 2.0.6132 | 2.0.21119 | SDK functions do not match TCS's by signature |
| Compiler | Xbox 360 compiler of 2007 | VS2010 (C1/C2 16.0.11886) | different scheduling; inline jump tables; exception handler words before functions |
| Audio | XAudio (`XAUD`), X3DAudio | **XAudio2, XAPOBASE, XAPOFX** | TCS's 15 XAudio hooks and native mixer do not carry over; the kernel driver interface does |
| Media | XMedia (`XMEDIA`) | **XMCORE** | movie path to redo (TCS used FFmpeg for WMV/VC-1) |
| XEX compression | basic | **LZX** | the runtime's on-console image builder needs LZX |

## Recompilation

- **XenonAnalyse finds 0 jump tables.** Its pattern expects `lis, addi, rlwinm, lwzx`; this compiler emits
  `lis, rlwinm, addi, lwzx`.
  - `tools/find_switches.py` finds them in any order and wrote 134.
  - On TCS it reproduces 127 of XenonAnalyse's tables byte for byte.
  - Still open: 13 skipped, about 10 byte/halfword offset tables.
- **XenonRecomp's analysis looped forever** (memory growing, no output). `tools/probes/analyse_probe.cpp` located the
  cause: its linear sweep decoded data as code.
  - 20,046 zero alignment words.
  - Exception-handler words in the 8 bytes before 5,654 functions: 0x82C86118 ×5,611, 0x82D77FE0 ×43.
  - From there the sweep drifted into a function and reached an **inline jump table** (this compiler places tables
    right after the `bctr`).
  - Fixed with `invalid_instructions` in `recomp/lotr_locals.toml`.
- **Result:**
  - 53,487 functions, 179 MB of C++ in 213 files, in a few seconds.
  - 3,327 instructions the reference XenonRecomp build does not implement: `bdzf` 1,385, `stfsu` 453, `eqv` 389,
    `lfsu` 325, `sthu` 203, `lfsux` 125, `lhzu` 114, `vsel128` 91, then 22 more mnemonics under 50 each.
  - 16 jump tables with cases outside their function (about 150 error lines).
  These are emitted as comments, so the code is incomplete until handled.

## Runtime coverage

- **Imports:** 188 kernel/XAM imports; **174 (93 %) are already implemented** in the TCS runtime. The 14 missing are
  listed in 03-plan.md.
- **Guest addresses the TCS runtime names:** only 7 of 254 match LOTR by exact masked signature (TCS
  `tools/find_functions.py`). By region: D3D 1 of 25, XAudio 1 of 15, engine I/O + CRT 2 of 40, TT engine 1 of 109, and
  so on. A fuzzier matcher is needed (strings, call graph, import references), plus finding by behaviour, as TCS did in
  runs 1-117.

## Verdict

**Feasible.** The hard parts of TCS carry over:
- the recompilation pipeline;
- 93 % of the kernel surface;
- the PM4/Xenos GPU path, shader translator, caches and GL replay (the Xenos GPU is the same);
- scheduler, memory, saves, input, the Switch side;
- the test tooling.

The new work is:
- finishing the recompile: 3,327 instructions, 23 tables;
- LZX on the console;
- audio on XAudio2;
- movies (.fmv);
- re-finding the engine hooks without signature matches.

**Effort, UNVERIFIED:** TCS took about a month from its first console boot to a playable release, with its runtime
written along the way. LOTR starts with that runtime, but loses most of its address hooks. Rough guess: 2-4 weeks to a
bounded gameplay milestone.

**Performance, UNVERIFIED:**
- LOTR is a 2012 game with larger levels; its CPU and GPU load on the 360 is unknown here.
- TCS runs heavy scenes at about 34 FPS handheld and 35 docked, about 1.9 GB of memory at its base.
- Expect LOTR to be heavier. How much is unknown until it runs: the first console session sets the baseline. From then
  on, every update reports FPS and ms per frame against the previous build.
