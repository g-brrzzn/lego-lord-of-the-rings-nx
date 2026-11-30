# Third-party notices

This port reuses the Switch runtime of [lswtcs-nx](https://github.com/lswtcs-nx/lswtcs-nx) (LEGO Star Wars: The Complete
Saga), which continues [LSWTCS-360-to-Switch-Port](https://github.com/KingDariusStim/LSWTCS-360-to-Switch-Port)
(KingDariusStim) under CC BY-NC-SA 4.0. That licence is ShareAlike, so this repository's own code is under the same
licence ([`LICENSE`](LICENSE)). Files copied from lswtcs-nx carry a header naming the file they came from.
The components below keep their own licences; their notices are in [`notices/`](notices/) or next to their files.

| Component | Used for | Licence | Notice | In this repository |
| --- | --- | --- | --- | --- |
| [lswtcs-nx](https://github.com/lswtcs-nx/lswtcs-nx) / [LSWTCS-360-to-Switch-Port](https://github.com/KingDariusStim/LSWTCS-360-to-Switch-Port) | The Switch runtime (`source/LSWTCSRuntime`, `source/switch`) and the generated-code passes | CC BY-NC-SA 4.0 | [`LICENSE`](LICENSE) | yes, copied with changes |
| [XenonRecomp](https://github.com/hedge-dev/XenonRecomp) (hedge-dev) | Recompiles the game's PowerPC code to C++ | MIT | [`XenonRecomp/LICENSE.md`](XenonRecomp/LICENSE.md), [`notices/XenonRecomp/`](notices/XenonRecomp/) | yes, with changes (`XenonRecomp/PROVENANCE.md`) |
| XenonRecomp's third-party code: fmt, libmspack, SIMDe, tiny-AES-c, toml++, xxHash, TinySHA1, disasm | Used by the recompiler on the PC (libmspack is not in the Switch build: the runtime has its own LZX decoder) | their own (MIT, LGPL 2.1 for libmspack, BSD, public domain) | the licence file in each folder under `XenonRecomp/thirdparty/` | yes |
| [Xenia Canary](https://github.com/xenia-canary/xenia-canary) | Xenos GPU command and shader translation, XMA decoding, kernel pieces | BSD 3-Clause | [`notices/xenia-canary/`](notices/xenia-canary/) | shims, plus `source/LSWTCSRuntime/xma/xma_context_new.cc` (copied, one change marked LOTR); the rest built from the lswtcs-nx checkout |
| FFmpeg, the subset Xenia carries | XMA audio and movie decoding | LGPL 2.1 or later | [`notices/FFmpeg/`](notices/FFmpeg/) | no; built from the lswtcs-nx checkout |
| [SPIRV-Cross](https://github.com/KhronosGroup/SPIRV-Cross) | Translated shaders to GLSL | Apache 2.0 | [`notices/SPIRV-Cross/`](notices/SPIRV-Cross/) | no; built from the lswtcs-nx checkout |
| [SIMDe](https://github.com/simd-everywhere/simde) | Xbox 360 vector instructions on ARM64 | MIT | [`notices/SIMDe/`](notices/SIMDe/) | yes (under XenonRecomp) |
| [xxHash](https://github.com/Cyan4973/xxHash) | Hashing | BSD 2-Clause | [`notices/xxHash/`](notices/xxHash/) | yes (under XenonRecomp) |
| [rpmalloc](https://github.com/mjansson/rpmalloc) | The process's memory allocator | Public domain / MIT | [`source/switch/third_party/rpmalloc/LICENSE`](source/switch/third_party/rpmalloc/LICENSE) | yes |
| [Mesa](https://mesa3d.org/) 20.1 with devkitPro's switch-mesa patch | OpenGL on the Switch (Nouveau); lswtcs-nx's edits in `source/switch/mesa/` | MIT | in the Mesa source | edit scripts only |
| [libnx](https://github.com/switchbrew/libnx) and the devkitPro toolchain | Switch system interfaces and the compiler | ISC (libnx); the toolchain's own | installed with devkitPro | no |

**Game content.** LEGO The Lord of the Rings belongs to its rights holders. You need your own copy of the Xbox 360
game to build and run this port. Files made from it (generated code, data, logs, saves) stay on your machine and SD card
(`private/`, ignored by Git).
