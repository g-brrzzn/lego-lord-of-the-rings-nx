# Probes built against XenonRecomp's own libraries

Both link the reference XenonRecomp build in the TCS checkout (read only): `XenonUtils.lib`, `LibXenonAnalyse.lib`,
`disasm.lib`, `fmt.lib` under `$TCS_ROOT/XenonRecomp/build-ref` (`private/paths.env`).

- `xex_probe.cpp`: loads a XEX with XenonUtils (decrypt + LZX), prints sections, writes the raw image
  (`private/image.bin`) and the import symbol names (`private/imports.txt`).
  `xex_probe.exe <default.xex> <image.bin> <imports.txt>`
- `analyse_probe.cpp`: replays XenonRecomp's function discovery and stops at the first step that does not advance (the
  analysis loops forever there). It found the inline jump tables and exception-handler words of 27 November 2026.
  The skip list inside must match `invalid_instructions` in `recomp/lotr_locals.toml`.

Build (Git Bash; MSYS_NO_PATHCONV keeps clang-cl's options intact; -MT matches the libraries):

```
X=$TCS_ROOT/XenonRecomp
MSYS_NO_PATHCONV=1 "/c/Program Files/LLVM/bin/clang-cl.exe" -nologo -std:c++20 -O2 -EHsc -MT -DNOMINMAX -w \
  -I$X/XenonUtils -I$X/XenonAnalyse -I$X/thirdparty/simde -I$X/thirdparty/disasm analyse_probe.cpp \
  $X/build-ref/XenonAnalyse/LibXenonAnalyse.lib $X/build-ref/XenonUtils/XenonUtils.lib \
  $X/build-ref/thirdparty/disasm/disasm.lib $X/build-ref/thirdparty/fmt/fmt.lib -Fe:analyse_probe.exe
```
