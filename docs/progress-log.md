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
