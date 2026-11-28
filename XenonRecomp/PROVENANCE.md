# Where this XenonRecomp copy comes from

- Upstream: https://github.com/hedge-dev/XenonRecomp (MIT, `LICENSE.md`), commit
  `ddd128bcca99fe8bfbb99bea583c972351fa6ace`.
- Plus TCS's `provenance/generator-reference.patch` (symbol lookup accepts size-0 symbols), as in the TCS checkout
  `$TCS_ROOT/XenonRecomp` (the TCS checkout; `private/paths.env`) on 27 November 2026.
- Copied without `.git`, `build-ref` or logs. Changes made for LOTR after that are in this repo's Git history
  (`git log -- XenonRecomp`).
- Check: built with `tools/build_xenonrecomp.cmd`, it regenerates `private/gen/output_locals_raw` (made with TCS's
  `build-ref` binary) byte for byte (27 November 2026).

Submodules are not in Git; `tools/setup_xenonrecomp.sh` copies them from the TCS checkout:

| Path | Commit |
|---|---|
| thirdparty/fmt | 873670ba3f9e7bc77ec2c1c94b04f1f8bef77e9f |
| thirdparty/libmspack | 305907723a4e7ab2018e58040059ffb5e77db837 (LGPL-2.1, used only by the PC tool) |
| thirdparty/simde | a532a12ca9bbdc5e6547eb602e6256b71a5377d4 |
| thirdparty/tiny-AES-c | 23856752fbd139da0b8ca6e471a13d5bcc99a08d |
| thirdparty/tomlplusplus | c4369ae1d8955cae20c4ab40b9813ef4b60e48be |
| thirdparty/xxHash | 2bf8313b934633b2a5b7e8fd239645b85e10c852 |
