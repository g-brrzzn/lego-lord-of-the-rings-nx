# Building from source

Only needed to change the code; players use the release. The build turns your own copy of the game's `default.xex` into
Switch code. Tested on Windows 11 with devkitPro (devkitA64, libnx, its MSYS2 shell), CMake and Python 3. The repository holds
no game data and no generated code.

## 1. Inputs and paths

- Your disc's `default.xex` (World release, title ID 5752081D) at `private/default.xex`. `tools/xdvdfs.py` lists and extracts
  files from your own ISO.
- A checkout of the LEGO Star Wars port, [lswtcs-nx](https://github.com/lswtcs-nx/lswtcs-nx): the runtime's third-party sources
  (Xenia's shader translator, SPIRV-Cross, SIMDe, Mesa with its Switch changes) come from it, read-only.
- `private/paths.env` (not in Git), one line each:
  ```
  TCS_ROOT=<the lswtcs-nx checkout>
  PLAYBOOK_ROOT=<optional: a recomp-playbook checkout>
  DISC_ISO=<optional: your ISO, for tools/xdvdfs.py>
  ```

## 2. XenonRecomp and the game code

1. Build this repository's XenonRecomp copy (`XenonRecomp/`): `tools/build_xenonrecomp.cmd` (clang-cl) or
   `tools/setup_xenonrecomp.sh`.
2. Generate the C++: `python tools/regen.py --out private/gen/m03` (configuration: `recomp/lotr_locals.toml` and
   `recomp/switches.toml`).
3. Run the port's passes on it: `python tools/passes/run_passes.py` (writes `private/gen/output` and `private/gen/output_nv`,
   which the build reads; `--check` verifies them byte for byte).

## 3. Mesa

Build Mesa for the Switch with lswtcs-nx's changes, as its `docs/BUILDING.md` describes (`source/switch/tools/build_mesa.sh`
there).

## 4. The NRO

From devkitPro's MSYS2 shell:

```
sh tools/build_switch.sh lotr_nro
```

The output is `build/switch/lotr.nro`. The first build compiles the generated code (about 25 minutes with 2 jobs; keep it at
2 on 16 GB of RAM). A release passes its version: `-DLSW_RELEASE_VERSION=X.Y.Z` when the build folder is configured.

**Profile-guided build (the released NRO):** an instrumented build (`-DLSW_PGO=generate`, settings `profiles/lotr-console-pgo.env`)
writes counts to `sdmc:/lotr/pgo/` while you play; `tools/pgo_merge.py` turns them into `.gcda` files in `LSW_PGO_DIR`, and a
build with `-DLSW_PGO=use` uses them. Generate and use share one build folder (`LSW_BUILD_DIR=build/switch-pgo3`): the `.gcda`
names hold the object paths. The counts are not in Git.

## 5. Settings

The release ships `profiles/lotr-release.env` as `sdmc:/lotr/env.txt` and `profiles/lotr-release-testing.env` as
`sdmc:/lotr/env-testing.txt`. Every console session ran with such a file: some of the runtime's own defaults differ from them.

## Testing

`python tools/quick_test.py <kind>` runs the build in the Ryubing emulator with a scripted pad ([05-test-toolbox.md](05-test-toolbox.md)).
The emulator only shows that nothing broke; speed is measured on the console.
