# Rebase on renut_nx_ultimate_base: timing

A test of the claim that a full rebase of an existing port onto
[renut_nx_ultimate_base](https://github.com/ChanseyIsTheBest/renut_nx_ultimate_base) with its own method
(`docs/rebasing-a-port-prompt.md`) takes one day or less. The port here is LEGO The Lord of the Rings (Xbox 360),
built on XenonRecomp and a runtime taken from the LEGO Star Wars TCS port (Mesa/GL renderer), not on ReXGlue / renut-nx.

Clock: the PC's local time (UTC-03:00). "Active" is working time (reading, writing, deciding, editing); "machine" is
waiting on the PC (clone, builds, code generation, searches, emulator runs). Each line: time, step, what it took, what
blocked.

Licence: the base is GPL-3.0 (its SDK part BSD-3-Clause). Any build that links the base's code is GPL-3.0 as a whole,
so this branch is an experiment: it is not merged anywhere, and whether the port can take GPL-3.0 is a decision outside
this branch.

## Log

| Time | Step | Active | Machine | Notes |
|---|---|---|---|---|
| 2026-12-16 11:14:41 | Start | | | |
| 11:15 | Clone the base (depth 1, f4ee8fe, ports up to 794-795) | 0:01 | 0:00:18 | 642 MB working tree, 90 MB pack, 24,874 files |
| 11:20 | Read the method (rebasing prompt, README, docs/README, building.md, xdk-notes) | 0:05 | | The prompt is 666 lines; it names ten more documents (~6,000 lines). Read in part, by need, from here on |
| 11:20 | First commit: the base's whole tree (ba68164c) | 0:01 | 0:00:30 | `git archive` + `git add -A` lost the 9 FFmpeg configure-made files behind an ignore rule (the prompt warns: port 190); added with `-f`, 24,874 = 24,874 |
| 11:21 | Host toolchain check | 0:04 | | The base's scripts name its author's PC (`D:/Banjo kazooie port`, VS 18 Build Tools, MSYS2 clang 22). Here: VS 2022 Build Tools (MSVC 14.44), LLVM clang 20.1.8, CMake 4.4, Ninja, devkitA64 GCC 16.1 + libnx + deko3d (inside devkitPro's MSYS2). Python `xxhash` missing (an install: needs approval). A local `out/pc_env_local.bat` stands in for `tools/pc_env.bat` (not tracked) |
| 11:25 | Host code generator build (`rexglue`, 793 steps, 2 jobs) started | | running | Configures with clang 20 / VS 2022 |
| 11:21-11:26 | Inventory of the original project while the host builds; game folder of hard links, `app/assets` junction; first LOTR codegen config | 0:05 | | |
| 11:26 | Host code generator built (`sdk/out/win-amd64/rexglue.exe`) | | 0:05 | Another session was compiling at the same time (2 `cc1plus`), 4 GB RAM free |
| 11:27 | First code generation of LOTR with the base's generator | 0:01 | 0:00:03 | 2 errors, one cause: 0x82793808, a function reached only by tail jumps (`config/renut_funcs.toml`) |
| 11:28 | Code generation again | | 0:00:17 | 357 files, 186 MB, no other error. XenonRecomp needed 55 bound fixes, 155 switch tables and an invalid-word list for the same executable; the base's generator needed one line |
| 11:28 | Katamari's per-game lists emptied (`hand.txt`, `localized*.txt`, `prefetch_ahead.txt`, `silent_stores.txt`, `indirect_*.txt`, `hot_edges.txt`, `hot_functions.txt`: 5,358 entries at Katamari's addresses) | 0:02 | | |
| 11:28 | `tools/post_codegen.py` in full started | | running | ~119 steps |
| 11:28-11:37 | D3D hooks at LOTR's addresses (XDK 2.0.21119, no table in the base) | 0:09 | | The base's signature tables (2.0.5632, 6274, 6534) place 125 of 323 hooks exactly (getters mostly). LOTR's render and sampler state tables (0x82F12EF0, 0x82F133B0, found from the matched getters' pointers) place all 222 state accessors by index: 121 agree with the signatures, 0 disagree. Of the other 97: kernel-import callers (VdSwap, VdInitializeRingBuffer, VdShutdownEngines, VdInitializeEngines) and the device init's call graph place 16 more; a link-order + size aligner proposes the rest (one of its proposals, XenonGpu_Initialize, was wrong: checked by the import) |
| 11:37-11:48 | D3D hooks continued (call graph: Direct3D_CreateDevice allocates 24,704 bytes, InitializeApiState walks the render-state table, CreateTexture/Surface, SetTexture, SetDepthStencilSurface, SetShaderGPRAllocation); hooks of the base's game layer checked against LOTR's 52,395 functions: 20 of 369 hooked addresses are real functions here (17 in the D3D hook tree, off while `KATAMARI_RENUT_HOOKS` is off; 2 Katamari game hooks in `cvar_menu.cpp` and `env_map_pool.cpp`, put behind `KATAMARI_GAME_HOOKS`, off; 1 in `widescreen.cpp`, a Renut hook) | 0:11 | | |
| 11:47 | `tools/post_codegen.py` finished | | 0:19:30 | 71 steps run, exit 0, 373 files. The machine was shared with another port session's compiles |
| 11:48 | PC build (`BANJO_RENUT_RENDERER=OFF`: the SDK's emulated Xenos GPU on D3D12/Vulkan, no D3D hook) started, 2 jobs | | running | The PC build needs no hook at LOTR's addresses: the first boot test of code generation and kernel |
| 11:52 | PC build stopped at step 856 of 1,185: no host `glslangValidator` (the native renderer's EDRAM shaders are compiled at build time) | | 0:04 | `tools/build_glslang.bat` names the author's `pc_env.bat`; this PC's form built it in 19 s |
| 11:55 | PC build again. Its first step re-ran code generation and `post_codegen.py` (the CMake rule in `app/CMakeLists.txt` re-runs both when an input of `codegen.d` is newer than the stamp: the manual run at 11:28 wrote no stamp) | | running | The 19.5 minutes of the manual post-codegen run were spent twice: run the first codegen through the build, not by hand |
| 11:48-11:56 | Hooks: draws, clears, resolve, shader and declaration setters, resource AddRef / Release / Destroy placed by callers and fields (`tools/renut_hook_remap_lotr.py` written and run: 278 hooks moved, 45 unhooked). The device layout is XDK 2.0.20871's (asura-nx) with Katamari's literals in about 100 distinct offsets over 20 files still to move | 0:08 | | The approvals for `xxhash` and a SPIRV-Cross clone were asked (Switch shader chain) |
| 11:56-12:00 | Device layout: `tools/renut_device_offsets_lotr.py` (zones read off LOTR's setters; 152 lines moved), LOTR's state tables and HiZ owner; Ryujinx folder copied without the SD card (94 MB, `lotr-ultimate/ryu`) | 0:04 | | Six guest data addresses (format table, full viewport, caps, XDK qword, no-large-pages flag, VdGlobalDevice record) and ten literals still Katamari's |
| 12:01 | PC build stopped in `post_codegen.py` (`dead_ctx_defs.py`: "still has the macros of this step after restore()"). The build's codegen rule has no `--ignore-stamp`: the generator wrote nothing and the passes ran over a tree they had already been over (the base's docs warn of this) | | 0:05 | Fresh tree: `rexglue codegen --ignore-stamp`, then `post_codegen.py` once by hand, then the build |
| 12:01-12:20 | Guest data addresses placed (format table, full viewport, XDK qword, VdGlobalDevice slot, large-page flag); argument registers of 56 moved hooks compared with their handlers: 48 fit, 5 wrong placements unhooked (KickOffSegment, UnlockResource, GetTextureDimensions, CreatePixelShader, CleanupGprAllocationSetup), 3 take one argument more that the handler ignores | 0:19 | 0:20 (fresh codegen + one `post_codegen.py`) | |
| 12:21 | PC build (`RENUT=OFF`) third start, no codegen step this time | | running | Session stopped here (usage limit) |

| 12:45 | PC build (`RENUT=OFF`) compiled, link failed | | 0:25 | Undefined symbols: display_sync / frame_stats (compiled only with the Renut renderer, called from shared code), and the Katamari game layer's hooks (`katamari_wmv_ffmpeg.cpp` and others) calling `__imp__sub_` functions LOTR does not have. Next: gate those files off for LOTR, or build with `RENUT=ON` |
| 12:45-14:50 | Pause (session limit): not counted | | | |
| 14:50 | The PC link's 11 missing symbols: Katamari's video hooks (`katamari_wmv_ffmpeg.cpp`, behind `KATAMARI_GAME_HOOKS` now) and renderer-only code (`display_sync`, `frame_stats`, `SmaaPerMode`) called from shared files, so a `RENUT=OFF` build does not link. The PC build is made with `RENUT=ON` instead | 0:03 | | |
| 14:53 | `RENUT=ON` configure: needs Python `xxhash` (installed, approved), then the DXC binaries XenosRecomp links (`dxc-bin`: the base's submodule, its `bin/x64` and `lib/x64` are ignored by git and absent from the base's repository) | 0:06 | | renderbag/dxc-bin cloned (approved), its Windows files copied (Microsoft-signed); SPIRV-Cross cloned for the Switch tools (approved) |
| 14:58 | PC build with Renut started | | running | |
| 15:00 | Renut PC build: the shader dump rule calls `app/tools/dump_shaders.py`, which the base does not have; `tools/renut_shader_dump.py` (docs/building.md section 3) dumps LOTR's containers from the image instead: 109 vertex and 321 pixel shaders, 280 distinct. LOTR's shaders are all in the executable (Katamari's are partly in its data files) | 0:02 | 0:01 | |
| 15:03 | Two more layout facts: the delta's read chunks are 40 (XDK 2.0.20871's, docs/xdk-notes.md), and Renut imports Katamari's GetCurrentThreadId and XMemFree: LOTR's are 0x82CFE900 (the same three instructions) and 0x82572AB0 (every `lis r4,0xB180` call of LOTR's D3D) | 0:04 | 0:02 | |
| 15:04 | **`renut.exe` built and run** (PC, Renut on D3D12, 90 s): the game's code starts, the VFS mounts, and it stops at 0.05 s: "Call to invalid or unregistered function at guest address 0x824D4410", a constructor `__ehvec_ctor` calls through CTR | 0:01 | 0:00:02 | |
| 15:06 | `tools/built_ptr_scan.py` (the method's step 3): 6 code addresses built in code where no function starts, 0x824D4410 among them; all registered in `app/overrides.toml`; codegen, post-codegen and the build again | 0:04 | running | XenonRecomp's LOTR config had these as part of its 55 bound fixes; the base's scan finds them in one run |
| 15:06-15:42 | Codegen, post-codegen (18 min) and the PC build (19 min) | | 0:36 | |
| 15:43 | Second PC run: past the constructor; stops at static initialisation, where LOTR walks its own stack back chain (sub_8242C268) and reads the guard page above the stack: the SDK started each thread at the stack base with no zero back chain. `sdk/src/system/thread_state.cpp`: the first frame 16 bytes under the base, zeroed | 0:03 | 0:00:10 | an SDK change |
| 15:44 | Third run: past the stack walk; `Direct3D_CreateDevice` finds 8 MiB of guest physical memory left (LOTR's memory setup takes the rest) and the record heap cannot be reserved. The base's `renut_early_physical_mb` (port 679, made for this case) at 10: fourth run creates the device and starts the render thread; LOTR's default now 10 | 0:03 | | |
| 15:46 | Fourth run stops at 0x82CAB830, a vtable slot in untranslated code. `tools/pointer_audit.py` (pointed at LOTR's image and code range): 65 vtable targets in gaps, all registered in `app/overrides.toml`; codegen, post-codegen, build again | 0:05 | running | |
| 15:46-16:29 | Post-codegen (18 min) and the PC build (24 min) | | 0:43 | |
| 16:29 | Fifth run: Renut draws (the first draws dropped: their vertex shader was not a Renut record), then a vtable slot the first audit did not class as one (0x82C4AAF8, "other"). `pointer_audit.py -v` again after each code generation: 43 more (15 vtable-like, 28 other, all after a branch; 4 zero words left out), a second pass adds none | 0:06 | 0:02 | |
| 16:35 | The shader hooks by body: 0x82CFEC50 (placed by signature as CreatePixelShader) is an allocator's free list. LOTR's: CreateVertexShader 0x82D0E198, CreatePixelShader 0x82D0DF70, XGRegisterVertexShader 0x82D0E0A0 (header 6, 872 bytes, bind slots of 416), XGRegisterPixelShader 0x82D0D650 (header 7, BaseFlush, physical part at +0x18). LOTR calls Swap through a wrapper (0x82572128) and never Present, as Blur in the base | 0:20 | | |
| 16:30-17:09 | Post-codegen (18 min), the PC build (20 min) | | 0:39 | |
| 17:09 | **Sixth run: 150 s without a stop; at 140 s the in-engine intro renders through Renut** (the Mordor scene with three characters). 889 shaders the dump lacks captured (LOTR's level shaders are in its data files; the build adds the captures). Frame pacing log: 160 game frames a second on this PC (not capped yet: a proxy, not a performance claim) | 0:05 | 0:02:30 | |
| 17:12 | The build adds the 889 captures (0:41) | | 0:01 | |
| 17:13-17:24 | Scripted runs (`--input_script`, START and A): the title screen, the menus, a new game and the save screen render; the prologue's in-engine cutscene starts. 3,600 draws a second still fell through for lack of a host shader; 250 more captures added (0:43) | 0:04 | 0:11 | |
| 17:24-17:31 | The remaining draws without a host shader: one vertex shader reads POSITION5-7, which have no `vk::location` row, and DXC refuses it. The base's switch for this (asura-nx's `RENUT_VERTEX_INPUTS_POSITION5_7`) on for LOTR; every draw is drawn after it (0 dropped in 10 s) | 0:04 | 0:06 | |
| 17:31-17:56 | Four more runs (Y to skip cutscenes as the original project does; sound on; the frame rate capped at 30 with `--frame_cap=30`): in all four the prologue's picture stops at the same shot (the kings, about a minute in) while the game goes on drawing it every frame. Not a timing effect (it stops the same at 165 and at 30 frames a second) and not the sound (muted or not). Not found in this round | 0:06 | 0:28 | stop point |
| 17:58 | Resumed. The original project's notes (docs/04, problem 6): LOTR's cutscene clock follows its sound, and Xenia's XMA scan for a packet with a frame start went to the next sequential packet, which in multi-stream XMA2 is another stream's; the sound and the cutscene stopped. The base's SDK has the same scan: `sdk/src/audio/xma_context.cpp` follows the skip count + 1, as the original's fix | 0:05 | | |
| 18:00 | Run: the prologue goes on past the kings, then the game stops with its own out-of-memory dump (`MEMDUMP_OUT_OF_MEMORY.TXT`) at about 200 s | 0:01 | 0:04 | |
| 18:04 | LOTR sizes its heap from the free memory at start; Renut had taken 74 MB before it (the 64 MB record heap and the 10 MB early blocks). `renut_record_heap_mb` 16: **the Prologue level loads and plays** (the HUD with two characters, studs, the battlefield). The picture fills only a band in the middle of the screen | 0:02 | 0:07 | gameplay |
| 18:05-18:12 | BeginTiling 0x82D14FC8 and EndTiling 0x82D15338 placed by their bodies (the tiling offsets in `d3d_native.h` already match); build and run: the level's band does not change | 0:04 | 0:03 | |
| 18:12-18:17 | Reference picture: the current LOTR build's emulator frame of the same level (its run 532) is noise, so the band is not a loss against it. The Switch toolchain is inside devkitPro's MSYS2 (`C:/devkitPro/msys2/opt/devkitpro`: devkitA64, libnx with deko3d) | 0:05 | | |
| 18:19-18:24 | The deko3d host tools with LLVM 20 (MSVC target) instead of MSYS2 clang64: SPIRV-Cross builds as it is; uam needs seven small changes (Windows mutexes, `NOMINMAX`, `near`/`far`, `signbit`, an enum in a signature, `strtok_r`, a `getopt_long`) | 0:05 | 0:02 | uam is written for MinGW |
| 18:24-18:26 | `tools/switch_shaders.ps1`: 1,496 shaders to deko3d, 0 failed; a 2.6 MB package and the Switch shader cache | | 0:02 | |
| 18:26-18:58 | Switch build, 2 jobs (deko3d only, no NVK, the base's default). Its first configure stopped on libopus: LOTR has no Opus media, so `REX_SWITCH_OPUS=OFF`, the option the error names. 1,237 steps, a 78 MB NRO | 0:03 | 0:31 | |
| 18:59-19:22 | Ryubing 1.3.3 (a copy of the original project's, the game files hard-linked onto its SD): the first run stops at 14 s on the system font (no firmware: `menu_shared_fonts = false`); the NRO still looked for Katamari's folder (`REX_SWITCH_FALLBACK_EXE`, rebuilt in 1 min); then it calls `Exit` at 6 s, before its log opens. The guest memory's `svcMapProcessCodeMemory` on the process handle returns `InvalidHandle` there: the base is tested on a patched Ryubing with firmware and keys (`docs/katamari-notes.md`), and this PC has neither | 0:20 | 0:10 | **emulator stop** |

## Where it stands

Wall clock 6:03 over two sittings (11:14-12:45 and 14:50-19:22; the 2:05 pause for the session limit not counted). Of
it, about 2:55 active work and about 3:30 waiting on the machine; the two overlap a little (docs written during the
Switch build). Code generation and `post_codegen.py` take 18-20 minutes a time (five times), a PC build 20-25 minutes
after each, the Switch build 31 minutes. Most of the waiting comes from one loop: a missing function found at run time
costs a code generation, a post-codegen and a build (about 40 minutes) before the next run;
`tools/pointer_audit.py` iterated to a fixpoint before the first run would have saved two of those loops.

**Reached on the PC** (Renut on D3D12, not the Switch): boot, the menus, a new game, the save screen, the prologue's
in-engine cutscene and **the Prologue level, playable with its HUD** (studs, two characters, the battlefield). Three
fixes made the difference after the first picture: the vertex inputs POSITION5-7, the XMA scan following each packet's
skip count (LOTR's cutscene clock follows its sound) and a 16 MB record heap (LOTR sizes its heap from the memory free
at start). The level's picture fills only a band in the middle of the screen (the original project's notes point at
LOTR's depth restore); the current LOTR build's emulator frame of the same level is noise, so the rebased picture is
already the clearer one, but it is not the console picture.

**Built for the Switch:** the deko3d host tools, the shader package (1,496 shaders, none failed) and the NRO.

**Stopped in the emulator:** Ryubing 1.3.3 as shipped does not run the base's NRO. Its guest memory maps pages with
`svcMapProcessCodeMemory` on the process handle, which that emulator refuses for a homebrew started without a loader,
and the app exits at 6 s before its log opens. The base's own runs use a patched Ryubing with firmware and keys. A
console run would not hit this (hbloader passes the handle), but this branch has none by its rules.

**The one-day claim** does not hold for this port as measured: about six working hours reach gameplay on the PC, and
the Switch picture is not reached at all on this PC. The base's method assumes a game whose Direct3D is one of its
known XDK builds and whose hooks can be placed by signature; LOTR's XDK (2.0.21119) is in none of its tables, so the
hooks were placed by hand (one signature placement, CreatePixelShader, was an allocator), and the base assumes its own
emulator build.

Installs made with approval: Python `xxhash` (pip, C:\Python314); SPIRV-Cross source (`lotr-ultimate/spirv-cross`, 28 MB);
renderbag/dxc-bin (`lotr-ultimate/dxc-bin`, 294 MB clone; its Windows files copied under
`app/thirdparty/reblue-XenosRecomp/thirdparty/dxc-bin`, ignored by git).

Decision at the stop: the experiment ends here. Its goal is the recompilation on the base, and that is done: code
generation, a PC build that plays the Prologue level, and a Switch NRO with its shader package. The emulator run waits
for an emulator that accepts the base's memory mapping; no new download or emulator build is made for it in this branch.

Still open: an emulator that runs the base's NROs (the base's patched Ryubing, or a patch to Ryubing's
`MapProcessCodeMemory` for the current-process handle), or a console run; the licence (GPL-3.0 for any build linking
the base); whether to go on with the band and the 41 unplaced D3D functions.

## After the first console package (16-17 December)

The first package ran on the console with a black picture, saves not found, the Xbox button layout, "Xbox 360" in the
game's text, slow loads, and a load screen that never ended. Fixes made:

- **Old saves:** `app/src/lotr_save_import.cpp` copies the original port's save packages (its account save data,
  application ids 0x054C4F5452000000 and 0x054C535443530000) into the base's content tree once, at the first start
  with an empty save folder (`lotr_import_old_saves`, on). Nothing in the old save data is changed.
- **Text:** `app/src/lotr_text_patch.cpp`, the original port's replacement table ("Xbox 360" and its forms to
  "Switch", "Nintendo Switch", "System Memory") on reads of `GAME*.DAT`, through the base's read filter
  (`lotr_text_patch`, on). Seen in the emulator: the autosave notice reads "Nintendo Switch".
- **Buttons:** `input_xbox_layout = false` in the built-in defaults and the player's toml (buttons by letter).
- **The stop in the emulator** was the emulator's: Ryubing's OpenGL back end deadlocks. Its renderer thread waits in
  `ProgramQueue.WaitForProgram` for a shader program, while the background OpenGL worker that would finish it waits in
  `WaitSync` for a sync only the renderer thread makes. The game's render thread is caught there through memory
  tracking (`Buffer.ExternalFlush`) while it reads the memexport results. With `--graphics-backend Vulkan` the NRO runs
  with the default keys to the title screen, the menus, the save load and **the Prologue level, playable** (12,000
  frames, no stop).

How it was found, and the time it cost: about five hours of one-switch-at-a-time emulator runs went to a wrong lead.
The stall watchdog's log adds to the same file run after run, and the first dump in it (from an older run, "315
frames") was read as each new run's, so every switch looked useless and every run looked the same. The run log is
flushed only at warnings, so info lines near a stop never reached the file. Then, by the guide's tools and two more:
- the emulator's GDB stub (`--enable-gdb-stub`, devkitPro's `aarch64-none-elf-gdb` with the ELF at the module base):
  every thread waits in a system call except the render thread, whose registers do not change in 15 s;
- `dotnet-trace` (sample profiler) on the emulator: the deadlock above.
`tools/find_self_loops.py` found 10 branch-to-self loops in recompiled functions; each is in the original code too
(for example `b 0x82572938` in sub_82572908), so none is a compiler-made spin. Under Ryubing the stall watchdog itself
spins at 100 % at priority 0x1E and writes no dump, so its dumps cannot be had in that emulator.

- **Slow loads:** the DKSH cache made on the PC (`tools/deko3d_variant_cache.py`) from the emulator runs' pipeline
  lists, their run-time variant lines and the generic variants: 5,176 variants, none failed, 23.8 MB. The variants
  compiled while the game waited went from about 60 a run to 0 on the same route (title to the Prologue level).

**The gameplay picture** (dark ground with no texture, black characters and debris) was looked at with RenderDoc 1.46
on Ryubing's Vulkan back end (`tools/run_ryujinx_rdc.ps1`'s method, `tools/rdc_passes.py`, `tools/rdc_draws.py`). The
G-buffer pass writes three targets: one 1280x720 and two **1280x512**, one tile of the game's two-tile frame (rows
0-511 / 512-719), so the base was not treating the frame as tiled. The cause: BeginTiling (0x82D14FC8) and EndTiling
(0x82D15338) were hooked after `tools/post_codegen.py` had run, and `tools/direct_calls.py` had already made LOTR's
wrappers (sub_825723A8, sub_825723C8) call the generated bodies directly (`__imp__sub_82D14FC8`), so the hooks never ran.
The guide says so (a hook added needs `tools/post_codegen.py` again); it was skipped. The same fault explains the PC's
band ending at row 512.

Tried on the way and left off: the base's EDRAM depth restore (`sasrt_renut_depth_restore`, off since port 202): the
menus lose their background and the gameplay stays dark; the shared GPU keys at the PC's values (`msaa_level` 1,
`readback_memexport`, `gpu_allow_invalid_fetch_constants`, post-process precision, host mips, shadow resolution): the
scene loses more.

After `tools/post_codegen.py` again (the wrappers call `sub_82D14FC8` / `sub_82D15338`, the hooks run): the G-buffer's
three targets are 1280x720, and the characters, the army and their textures show (emulator run 73).

Still open, the terrain: its draws have normals and depth but a black colour target. Its large textures read zero on
the host. With `banjo_renut_store_cards = false` the 1024x512 and 2048x1024 ones get their data and the sky, towers and
far army come back (run 74), so some guest writes to texture memory mark no store card (not the native `memcpy` /
`memset`: off, the picture loses more, run 76). The 2048x2048 ones stay zero with the cards off too. Next: find the
writer that marks no card (the store-card verify key, `banjo_renut_store_cards_verify`), then why the 2048x2048 textures
stay empty.

The console's black picture is not reproduced in the emulator, so it needs a console log.

## The black ground found (17 December)

The level's ground textures (2048x2048 BC3, 3072x1024) were uploaded all zero. Their guest data moves: the game
defragments its GPU heap with a memexport copy shader (the original project's runs 195-200 found the same shader:
64 bytes a vertex through vertex fetch constant 95, out through one export stream). Logged at each export's write-back
(emulator runs 82-87):

- the copies run top down in 512 KB blocks, each block's source untouched by the copies before it;
- in each frame the first two blocks came back with data, the third and later ones all zero, and the write-back put
  those zeros over the moved textures (`renut_export_changed_words` writes every word that differs from the seed);
- with the copies done on the CPU, 32,768 copies ran in a 7-minute run (928 MB), where the GPU path had recorded 92-161
  export draws: most copies never reached the GPU.

Not the cause: the slot memo (memos off: the zero-level recheck ran 9,800 times and found no data), the fence
(`banjo_fence_waits_exports` on: the same zeros), `readback_memexport` (no change), mip clamps (min 0, max 11).
The zero-level recheck (port 104) found no data because the data never came: the moved textures were zeros in guest
memory.

Fix, as the original project's build 157-161: `lotr_heap_copy_on_cpu` (on). A draw of VS 966050C0D578CCB3 with one
export stream of format 16_16_16_16 8-in-16 and fetch 95 8-in-32 of the same size is a `memmove` on the render thread,
after the pending exports reach guest memory; store cards marked, cached copies proven again; the draw is dropped.
Run 93 (no keys set): the ground textured, the army, towers and banners in colour, the menus' map as before.

Left as it is: the grey band between sky and ground far away. It is the distant-mist ring drawn without the scene's
depth (the original project's runs 238-242: the G-buffer's depth written back as colour at the depth's EDRAM base).
`sasrt_renut_depth_restore` on removes the band (run 90: mountains, army and towers show) but the title and menu
screens lose their map (the restore takes the menu's depth-as-colour pass, PS 2C43E19204A8A779, as the depth; with
`renut_restore_stencil` too, the same, run 91). The original project kept its restore off by default for the same
trade; so does this one.

This step: 15 emulator runs (79-93), 9 Switch builds.

## The distant band (17 December)

`sasrt_renut_depth_restore` is on in LOTR's defaults. It removed the band but blacked out the title and menu map. The
draw log and a RenderDoc capture of the title screen (emulator runs 92 and 95): the menu resolves its depth target
(`BECA6D70`, EDRAM base 1328) and draws that resolve back as colour at the same base, as the level does with the
G-buffer's depth (`BECC8170`, base 1536). In the menu the restore took that colour as the depth, and the map quad
(LEQUAL, no depth write) failed the test everywhere.

Tried, and they did not bring the map back: `renut_restore_stencil` (run 91), the depth words' view and lazy keys off
(run 96), an exact divide in the restore shader (run 97), `banjo_renut_clear_repeat` off (run 98).

Fix: `lotr_restore_skip_own_resolve` (on). A restore whose depth target is the source of the last depth resolve is left
out: the colour holds the target's own depth, so on the console the restore writes back the same bits. The level's
restore (from the other base) is made as before. Run 99 (no keys set): the title and load screens show their map, and
the level shows the mountains, the towers, the orc army and the banners between sky and ground, as the reference
picture of the same view.

This step: 6 emulator runs (94-99), 2 RenderDoc captures, 3 Switch builds.

## First console test with logs (17 December)

Logs: console test 1 (build f252280f, handheld, the level's start; the old saves were not read). Gameplay at 19-21
frames/s: the GPU 37-40 ms a frame (the 1280x720 scene pass 21.3 ms, the 960x960 shadow cascades 5.9 ms with 1,218 draws,
resolves 4.2 + 2.3 ms) and the game's main thread 88 % busy at 1020 MHz (the renderer's thread 51 %). Both limit the
frame.

Changes from it:
- **Old saves:** the import ran only with no save here, and a new game had made `savegame_4`. It now runs once per card
  (marker `old_saves_imported`), takes only `savegame_<digits>` packages and leaves out the old `.lswtime` files; a
  package of the same name made here first goes to `old_saves_import_backup/`. Emulator run 101: the old container's
  `savegame_1` imported, the level loaded from it.
- **Buttons:** `lotr_menu_layout` (on): by letter in the menus, by position in play, as the earlier build's 269. A
  guest frame of fewer than 120 draws is a menu frame (title and load screens 33-51 draws, play 1,000-2,500); the
  driver changes the table only with no face button held (`RexInputSetLayoutHint`). Run 102: menus by letter, the intro
  and the level by position.
- **Options, off by default:** `lotr_shadows = false` (the cascades not drawn), `lotr_cpu_mhz` (1785 through clkrst,
  1020 again above 70 C) and `lotr_ram_1600` (the 1600 MHz memory configuration first). Neither the overclock nor
  a picture change is in the defaults.
- **Test 2's settings:** 800x450 in handheld with FSR 1 (`banjo_renut_upscale_filter = 2`), shadows on, system clocks.
  Run 103: the level and its cutscenes drawn at 800x450. LSFG left off: the preparer found no known shader set in the
  Lossless.dll at hand (`shader_set_unknown`).

This step: 3 emulator runs (101-103), 3 Switch builds.

## Second console test: the black open world, every shader from the archives (17 December)

Logs: console test 2 (build f607d558 + the test 2 changes, handheld 800x450 with FSR 1, the old saves). The old port's
`savegame_1` and `savegame_2` were imported, and the open world loaded from them. Its ground, relief and much else were
black: 97,000-207,000 draws every 10 s were not drawn, all for "no host shader". The console wrote the 539 missing
shaders (139 vertex, 400 pixel) to `shader_capture/`.

**Every shader without playing every level** (the method of `tools/katamari_files.py`, docs/katamari-notes.md rc9):
`tools/lotr_files.py` reads the game's archives (`GAME*.DAT`) and finds every shader container in them.
- **Archive:** TT Games' DAT, info version -5, little endian. The info block's offset and size are in the first 8 bytes.
  Each file has 16 bytes: offset >> 8, stored size, size, and a packing byte (0 stored, 3 `DFLT` chunks). A name tree
  follows (a node with next <= 0 is file -next). The archives hold 30,792 files.
- **`DFLT` chunks:** the old port's DEFLATE variant (block types 0 and 2 swapped). Decoding needs `tools/tt_inflate.h`
  from the old port, built as `out/tt_inflate.dll`. A file's chunks share one window: a chunk's copies reach into the
  chunks before it. A chunk whose stored size equals its size is kept as it is.
- **Containers:** the `.360_shaders` files (3,692, one per level or character, 340 MB) and the models (`.gsc` scenes,
  `.ghg` characters) store each container with a 4-byte word between header and microcode: the microcode's size.
  `D3DDevice_Create*Shader` receives the two parts joined without it. Without that word taken out, no hash matched.
- **Result:** all 539 console captures are among the containers found.

**Where the open world's frame goes** (test 2, 21-25 frames/s; shaders still missing, so these are low):
- **The game's main thread:** 80-88 % busy, 8 % of it waiting in the kernel. 92 % of its samples are the game's own
  code, spread flat: the busiest function has 2.9 %. It limits the frame. The levers are the compiler (PGO and LTO,
  docs/building.md; banjo-nx gained 11 % from a profile) or the clock (`lotr_cpu_mhz`).
- **Renut's render thread:** 20-23 ms a frame. 19.6 % of it was `CompleteLevelReadbacksLocked`. The readback buffer of
  port 626 (16 x 128 KB) was mapped whole every frame, so deko3d dropped 2 MB of cache lines a frame for a few 40x22
  levels. Each readback now maps only the bytes it reads.
- **GPU:** 24-30 ms a frame. Resolves take 3.7-4.1 ms for colour and 3.1-3.4 ms for depth (7.6 and 5.5 M pixels a
  frame), a quarter of the frame. The scene pass takes 11-16 ms.
- **Docked:** test 3 draws at 1280x720 and scales to 1080p with FSR 1. The docked GPU is about 1.7 times faster, so 1080p
  drawn natively (2.25 times the pixels) would run slower than handheld.

**Built from them:** the containers went into `out/renut_shader_dump` (1,496 -> 6,725). The PC build regenerated the
shader cache (8 minutes), `tools/switch_shaders.ps1` translated all 6,725 shaders (9 minutes, none failed), and the
Switch NRO grew from 78.8 to 103.3 MB. The DKSH cache came from the emulator runs' pipeline lists and run-time variants,
with every shader's generic variant, merged with test 2's cache. It holds 11,780 variants (71 MB, none failed).
- **Run 104:** the first save in the list, `savegame_1`, holds the Prologue level. The console session had loaded
  `savegame_2`.
- **Run 105** (`savegame_2` alone on the emulator's card): the open world at night, with grass, rock and relief on the
  ground. 0 draws were dropped and 0 shaders were missing.
- **Run 106** (with the new DKSH cache): 68 variants were compiled on the device, against 367 on the same route in run 105.
  The cache then took run 106's variants too.

**Also in test 3:**
- The level readback change above.
- Docked mode draws at 720 with FSR 1.
- The game menu's handheld row has 800x450 and 896x504.
- The game menu has a "CPU clock" row (`lotr_cpu_mhz`). `lotr_clocks.cpp` reads the key once a second, so the row takes
  effect while playing; 0 puts 1020 MHz back. The CPU ceiling at 1785 MHz can then be measured in one session.

This step: 3 emulator runs (104-106), 1 PC build, 2 Switch builds.

## Third console test: no missing shader; the internal resolution was never on (17 December)

Test 3 (build 30, handheld, 1020 MHz, about 4 minutes of the open world from `savegame_2`):
- **Shaders:** 0 missing and 0 draws dropped in the whole session. The black ground is gone.
- **Frame rate:** 15-24 fps in the open world (19.4 on average over 14 reports), 22-30 in the first level.
- **Hitches:** frames of 0.2-1.5 s, each a render frame that waited for a run-time shader variant. The device compiled
  233 variants (312 ms each on average, 118 distinct). They are now in the DKSH cache.
- **Render thread:** 25-36 ms a frame for about 1,900 draws (15-18 us a draw). 26.5 % of it is `FastDrawLocked`, spread
  over its 55 KB (no single hot spot); 14.3 % is one load in `CompleteLevelReadbacksLocked`. The readback buffer was
  created without `HOST_CACHED`, so the copy into guest memory read uncached memory a word at a time (test 2's
  "19.6 %" was the same load). It is CPU-cached now, as the memexport readback is.
- **GPU:** 37 ms a frame: the scene 20-21 ms, colour resolves 5.4 ms, depth resolves 3.2 ms (7.6 and 5.5 M pixels).
  The render targets were at "x1 scale" although `banjo_renut_render_height_handheld` was 450.
- **Why x1:** the base scales only gameplay frames, which it knows by the final composite's pixel shader
  (`banjo_renut_smaa_after_ps`). Its default is N&B's shader, so in LOTR no frame was gameplay: the internal resolution
  and SMAA ran on no frame ("SMAA ... 0 frames"). This is step 3 of `docs/porting-a-360-game-prompt.md` ("the base's
  defaults to settle for this game"), skipped until now.
- **The composite:** `banjo_renut_diag_draw_log_s = 290` in emulator run 107 logged two open-world frames. The post
  chain: the scene and its depth resolved in two bands (0-512 and 512-720), the shadow map (960x960, four slices), the
  640x360 and 320x180 copies, the bloom chain down to 20x11, then the tone map `F2AE10919CB72250` into the 1280x720
  target, two full-screen passes (`E738946E910164E8`, `CD21330EC5FDC5D6`), about 100 effect draws (`5D91E027E0921F84`)
  and the HUD. `CD21330EC5FDC5D6` is now `banjo_renut_smaa_after_ps` in the defaults.
- **Camera:** `lotr_camera_speed` (125 by default) scales the chase camera's right stick turn speed through the read
  filter of `lotr_text_patch.cpp`, the number kept in its width. The executable loads its chase cameras by the names in
  `stuff\chasecam\_chasecam_list.txt` ("stuff\chasecam\%s.txt"); the list names one, `on_foot_close_freecam.txt`
  (GAME.DAT), with `pan_user_rotate_speed 1.00000` -> `1.25000`. GAME0.DAT's `stalk_camera_foot.txt` and
  `stalk_camera_vehicle.txt` have `yaw_look_speed` and the like, but no string of the executable names them.
- **Run 108** (build 31, 450 lines with FSR 1): a crash 24 s in. A resolve's clear bound its framebuffer; the barrier's
  `markBoundSampled` marked the ids of `Deko3DBindFragmentTextures` (the SMAA and upscale passes') that the last command
  list had left, against the image set bound next, whose entries there were textures destroyed since. A command list
  reset `boundTexCount` at its start but not `extraFragTexCount`. It resets both now (`plume_deko3d_commands.cpp`). LOTR
  had never run those passes before the composite was listed.
- **Run 109** (720): SMAA on 313 frames in 10 s, no crash.
- **Run 110** (build 32, 450 with FSR 1): no crash; 311 composites a 10 s scaled up for the HUD, the 3D drawn after the
  composite on a scaled-up depth target. **Open:** at 450 the picture's top band (the scene's first tile, rows 0-512 of
  the 360's two) is darker and purple: its green falls to about half (mean RGB 9, 8, 20 against 10, 15, 20 at 720; the
  bottom band is the same in both). `banjo_deko3d_color_handover = false` changes nothing (run 111). The handheld test
  profile stays at 720 until that is found; docked draws the 3D at 720 and only the HUD at 1080 (FSR 1 between), where
  the 3D is not scaled.
- **Run 112** (build 33, 720, the new DKSH cache): `pan_user_rotate_speed 1.00000 -> 1.25000` in the chase camera files
  the game read, 6 variants compiled on the device over the whole route, 0 missing shaders, SMAA on every gameplay frame,
  31-32 fps in the emulator (a PC proxy).
- **DKSH cache 6:** the pipeline lists and run-time variants of runs 107-111 and test 3's console log (121 run-time
  variants added), merged with cache 5: 13,083 variants (75 MB, none failed).

**Test 4:** build 33, cache 6; handheld at 720, docked 3D at 720 with FSR 1 to 1080 (test 3 drew docked frames at 1080:
without the composite every frame was drawn at the display's scale), `lotr_camera_speed = 125`. The route repeats the
CPU clock measure (1785 MHz for 3 minutes) that test 3 left out.

This step: 6 emulator runs (107-112), 3 Switch builds, 1 DKSH cache.

### The guide's checklist before test 4

- **The four keys decided from the port's own log** (`docs/porting-a-360-game-prompt.md` step 5), from test 3:
  `sasrt_gpu_skip_inert_draws` skipped 22-376 draws a 10 s window, so it stays on; `ultimate_renut_replay_inherit_same`,
  `banjo_renut_tags_check` and `banjo_renut_stream_redeem` printed no line (LOTR replays no recorded command buffers and
  had no redeemed stream), so their defaults stay.
- **Unhooked D3D functions:** `unhooked_d3d_check` finds none that needs a hook of its own.
- **`renut_early_depth_shaders`:** the open world's scene shaders (E9D2F0D2FA49E061, C4CAC031D4511D5B,
  B1A1A3F8C5CA1E99, 383678C8D6D47A7E and the rest of the frame's top 14) discard only by the render state's alpha test
  and the base's own guards; none has a `kill` of its own behind a constant, the case the key is for.
- **Stereo:** `audio_channel_census` in runs 113 (`audio_speaker_config` 0x00010001) and 114 (1): the game fills all six
  channels in both (C and LFE in a third to two thirds of the frames, the rears in all), so it does not mix for two
  speakers when told. Its XAudio thread is not near the top of the CPU table; no patch.
- **The variant predictor** (`docs/shader-variant-predictor.md`): from runs 105-112's pipeline lists (14,639 records,
  271 of the game's 5,199 pixel shaders drawn) `tools/deko3d_variant_predict.py` predicts 121,504 pipelines; at score
  0.2 with `--code-copy 4:6 --res-copies` that is 51,815 stage variants (19,229 predicted pipelines), against 84,769 at
  ssasr-nx's 95 % cut (0.0908). The 0.2 set is cache 7.
- **Cache 7:** 39,248 variants compiled in 15 minutes (2 jobs), 52,331 in all (282 MB). `tools/deko3d_dksh_dict.py`
  trained a 128 KB dictionary on it (4.02x on 2,000 samples); the version 2 cache is 71 MB. Run 115 (build 33, 720):
  6 variants compiled on the device over the whole route, none blocking, 0 missing shaders. Test 4 ships it.

## Fourth console test: 22.5 fps in the open world, GPU-bound (17 December)

Logs: test 4 (build 33, cache 7, handheld, 1020 MHz CPU throughout, no dock).

- **Open world:** 20-25 fps (average 22.5; test 3: 19.4), 1 % lows 12-21. GPU 36-39 ms a frame, render thread 21-24
  ms: the GPU limits the frame. 103 run-time variants compiled on the device (276 ms average), 7 of them blocking (1.3 s
  in all); 0 missing shaders.
- **The worst 10 s window** (GPU 41.8 ms, 12.3 fps): the 720p scene 24.8 ms (1,679 draws, 9.5 M pixels shaded: about ten
  layers of the 0.92 M-pixel frame), colour resolves 5.5 ms (7.6 M pixels), depth resolves 3.4 ms (6.0 M), the 640x360
  depth pass 2.9 ms, the four 960x960 shadow cascades 1.6 ms.
- **The resolves of one frame** (capture at 290 s): the G-buffer's three colour targets and its depth at d1329, each in
  two strips (rows 0-512 and 512-720, the EDRAM's size); the four shadow cascades into a 960x3840 atlas; the scene
  colour twice (d1616, d1684); the composite twice (d1710, d1712); the glow chain's 512-64 levels. The colour
  hand-over (`banjo_deko3d_color_handover`) leaves 3 resolves a frame in their targets and draws all of them later
  after all (a strip is "part of the target"); the depth hand-over takes none. The base's keys for these cases were
  measured elsewhere (`docs/off-by-default.md`): `sasrt_gpu_tiled_cache` slower, `sasrt_gpu_lazy_depth_resolve` no
  difference, `ssasr_handover_pingpong`'s proof knows another game's full-screen pass only.
- **Threads:** main XThread 86 %, XT@8244C688 68 %, render 50 %, XT@82CD4B40 19 %, XMA 13 %. The guest's long waits
  are its workers' idle waits (`kernel_wait_census`), not lock contention, so the lock keys of section 4 of
  `docs/off-by-default.md` are left off.

### 5/8 in the emulator: the FSR path, not the frame

At `banjo_renut_render_height_handheld = 450` with FSR 1 (`banjo_renut_upscale_filter = 2`) the emulator showed the
picture's top half purple (green over blue per row 0.40 0.53 0.18 ... against 720's 0.81 0.88 0.58 ...). The
capture's scaled composite is right; the 1x image after the upscale is not. A/B runs, all at 450:

| Run | Change | Purple |
|---|---|---|
| 116 | `banjo_deko3d_draw_resolves = false` | yes |
| 119 | `banjo_gpu_depth_words_view = false` | yes |
| 120 | `banjo_renut_depth_words_lazy = false` | yes |
| 121 | five resolve keys off together | yes |
| 124 | `lotr_resolve_level_keep_scale` (the glow chain's level 3 drawn at its texture's scale; kept: exact) | yes |
| 126 | `ssasr_ui_depth_partial = true` | yes |
| 127 | the draws after the composite left out (`banjo_renut_diag_skip_shaders`) | yes |
| 128 | `banjo_renut_upscale_filter = 0` (bilinear) | **no** (0.80 0.88 0.58 0.57 ...) |

So the purple comes from FSR 1's passes in Ryujinx (their `textureGather` with packed halves), not from the frame. The
console has run the base's FSR 1 in other ports (pgr4-nx: 3.92 ms at 612p to 720p). The console package keeps 720 by
default; the in-game menu sets 800x450 and the upscale (Nearest, Bilinear, FSR Full, FSR Lite) during play, so one
console run compares them, and Bilinear is the fallback if the console shows the same colours.

### PGO + LTO

The guide's order (`docs/hand-and-machine-optimising-guide.md`): PGO + LTO first (SASRT: render thread 30.9 -> 24.6 ms,
game thread 29.8 -> 24.6 ms, +9.2 % fps). Builds 1-34 had neither. `out/build_switch_pgo.bat` (not tracked) builds
`app/out/switch-pgo-generate` and `app/out/switch-pgo-use` with 2 jobs and LOTR's own profile folder `pgo-lotr/`
(the base's `pgo-inplace/` is another game's).

- **Step 1:** the instrumented build (`-DBANJO_PGO=generate -DBANJO_SWITCH_LTO=ON`, 2 LTRANS jobs): 50 minutes.
- **Training:** run 130 in Ryujinx, 1,020 s at 720: the boot and menus' presses, then 10 minutes of a scripted walk,
  camera turns, attacks and jumps in the level (`input_script` sticks and buttons). One stream, 9 MB;
  `tools/pgo_merge.py` (with this PC's devkitPro path) filled 616 files.
- **Step 3:** the PGO + LTO build: 50 minutes. `tools/pgo_profile_check.py`: render/draw.cpp 1,158 functions,
  render/textures.cpp 333 and backend/queued.cpp 169, none missing from the profile or changed since.
- **Run 131** (the PGO + LTO NRO, 720, the same route as run 115 with build 33): render thread 18.1-18.4 ms a frame
  against 20.8-21.0, 32.6-32.8 fps against 30.6-31.2, 1 % lows 25-27 fps against 21-23 (an emulator proxy).
- The game is trained in one level only; a console session in the open world would train the paths the emulator's
  route does not reach (the guide: N&B's title-and-intro profile left its city's paths cold).

**Test 5:** the PGO + LTO NRO, cache 7 (unchanged), handheld at 720 by default. The route compares 800x450 with FSR
Full, Bilinear and FSR Lite from the in-game menu, then the 1785 MHz CPU step and the dock.

This step: 6 emulator runs (126-131), 2 Switch builds (PGO generate, PGO + LTO).

## Fifth console test: PGO + LTO, 26.5 fps in the open world (17 December)

Logs: test 5 (the PGO + LTO NRO, cache 7, handheld at 720, 1020 MHz). One session of four minutes: the open world
(`savegame_2`) from 23:10 to 23:12:40, the character mostly standing; the route's 800x450, 1785 MHz and dock steps were
not run.

- **Open world at 720:** 26.0-26.9 fps (test 4: 22.5 on average), 1 % lows 17.7-25.2. GPU 34.0-34.1 ms a frame (the
  scene 17.6 ms, colour resolves 4.6, depth resolves 3.1, the 640x360 depth pass 2.5, the shadow cascades 1.4, SMAA's
  edges 1.1), render thread 14.6-15.5 ms (test 4: 21-24).
- **CPU by thread** (`tools/profile_by_thread.py`, 18 gameplay reports, 25.7 fps): main XThread 73.3 % (test 4: 86 %),
  XT@8244C688 45.9 % (68 %), render 32.4 % (50 %). Per frame the main thread takes about 28.5 ms against 38, the render
  thread 12.6 against 22: PGO + LTO's gain is larger on the console than the emulator's proxy (-12 %). The frame (37.3
  ms) is now the GPU's 34 ms and little more.
- **Run-time variants:** 66, 2 of them blocking a draw (23:12:13, the 1.3 s stall #4): both `925 2u;927 1u` (a target
  with a colour exponent bias), the family of test 4's 7.
- **Cache 8:** cache 7 with the run-time variants of the five console logs (`--runtime-log`, 113 new): 52,444
  variants, 71 MB compressed.
- **Dynamic resolution** in the test profile: `banjo_renut_dynamic_handheld_low = 450`, `banjo_renut_dynamic_gpu_ms =
  30.0` (the base's 34.5 ms is above test 5's whole frame's GPU time, so it would never lower the height at 720); off
  until the in-game menu turns it on.

**Test 6:** the same NRO, cache 8. The route repeats test 5's 800x450 comparison, then the dynamic resolution, the 1785
MHz step and the dock.

## Sixth console test: 720 only, walking (17 December)

Logs: test 6 (the PGO + LTO NRO, cache 8, handheld at 720, 1020 MHz CPU, GPU 460.8 MHz). The open world from 23:25:30
to 23:27:21, walking; the log ends there with no HOME line: the game was closed, not a crash. No other step of the
route ran: no 800x450, dynamic resolution, CPU clock or dock line.

- **Open world at 720, walking:** 22.4-25.5 fps (test 5 standing: 26.0-26.9), 1 % lows 14.5-18.4. GPU 34.4-39.4 ms a
  frame, render thread 13.7-19.0 ms: the GPU limits the frame.
- **Run-time variants:** 54, none blocking a draw (test 5: 2; test 4: 7). Two stalls, both loads (3.1 s at the
  start, 1.4 s at the save's load).

## Seventh console test: 450 + FSR, and the dynamic resolution held at 720 (17 December)

Logs: test 7 (the PGO + LTO NRO, cache 8, handheld, 1020 MHz CPU). The open world from 23:29 to 23:36.

- **720:** about 27 fps, GPU 35.4 ms a frame.
- **800x450 + FSR Full (from 23:32:12):** GPU 22-24 ms, 25.6-30.3 fps (about 28). The render thread takes 14-15 ms;
  the game thread's waits on the renderer are 0 ms (fences 0, the swap limit 0). At 450 the game thread holds the
  frame (about 35 ms, its waits on its worker XT@8244C688 included), not the GPU.
- **Dynamic resolution, 450-720 (from 23:34:18):** the height stayed at 720 for about a minute with the GPU at 34.7 ms:
  the CPU-aware budget (`sasrt_dynamic_cpu_aware`, `renut_dynamic_cpu_side` -1: the larger of the render thread and
  the game thread less its fence waits) came out at 35.6 ms, the game thread's time, above the 30 ms target. It went
  684 -> 612 once (GPU 30-31 ms) and back to 720 at 23:35:56, with the budget at 43.5 ms.

So the frame needs both: a GPU under 30 ms (450-612 lines) and a game thread under 33 ms. The CPU clock step (1785 MHz)
was not run.

**Test 8's changes:**

- **Dynamic resolution's CPU side = the render thread alone** (`renut_dynamic_cpu_side = 1`, as in Theft4: there the
  game thread also waits on its workers): the budget stays 30 ms, so a GPU above it lowers the height. Down 1 s after a
  change (`banjo_renut_dynamic_down_s` 5 -> 1), straight to the height the budget allows
  (`banjo_renut_dynamic_down_to_room`), the average at 0.15. On in the test profile's handheld mode; the in-game menu
  turns it off.
- **Language as build 280 picked it** (`lotr_language`, app/src/lotr_language.cpp): auto follows the Switch's system
  language and sets both the language and the country the game combines (Brazilian Portuguese needs Brazil, Latin
  American Spanish Mexico, Canadian French Canada, Dutch and Danish their country with English); up to test 7 the
  country stayed the United States, so the game showed European Portuguese's number 9 instead of Brazilian's 18. The
  in-game menu's Language row lists the game's 13 text languages and writes this key (a restart applies it). The menu
  follows the game's language.
- **FPS counter row** in the in-game menu (`banjo_show_fps`, read each frame now, F1 too).
- The menu's Portuguese text in Brazilian wording; the CPU clock row's text in every menu language.

## Eighth console test: the CPU holds the frame (18 December)

Logs: test 8 (a1d9e71b, cache 9, handheld, dynamic resolution 450-720 for 30 ms of GPU, the render thread as its CPU
side). The open world from 00:18 to 00:23.

- **Dynamic resolution moves now:** 720 -> 684 -> 576 -> 504 lines in the first seconds of gameplay (GPU 30.1, then
  38.6 ms), and it stayed at 504-576 with the GPU at 24-28 ms a frame.
- **CPU 1020 MHz, 504 lines:** 25-28 fps (13 reports: 26.7 on average). **CPU 1785 MHz (the menu's clock row, two
  stretches):** 31-37 fps, the render thread 9.7-12.3 ms against 15-16, the GPU unchanged. The CPU holds the frame.
- **Threads at 1020 MHz** (`tools/profile_by_thread.py`, symbols from the link map: the LTO build's ELF is stripped):
  main XThread 86.5 % of a core, generated code only and flat (its hottest function 2.1 %); the game's drawing worker
  XT@8244C688 52.2 % (the renderer's capture: `MarkedDelta` 6.5 %, `QueueDraw`, `SetTexture`, `SetStreamSource`, and
  generated code); the render thread 40.0 % (`FastDrawLocked` 25.8 %); XT@82CD4B40 (audio) 16.0 %; the ring cleaner
  14.2 % (memcpy 81 %); the stage 10.6 %; XMA 9.5 %. Main, the drawing worker, audio and XMA share cores 0-2 (mask
  0x7) with the render thread (core 1), the ring cleaner and the compiler (core 2).
- The memory stayed at 1331.2 MHz (`lotr_ram_1600` false).

**CPU work, by the base's guide (docs/hand-and-machine-optimising-guide.md, section 4):** PGO + LTO is done; LOTR's
per-game lists (machine copies, `localized*.txt`, `hot_functions.txt`) are still the emptied ones from the start of the
rebase, so step 3 (machine copies of the hot set, in place) has not run. `banjo_renut_core_layout` (the drawing thread
alone on core 0, the other game threads on cores 1-2) is off by default for an emulator hang fixed since; untried here.

## CPU work: the per-game data, the censuses, the machine copies (18 December)

Test 8 showed Brazilian Portuguese on the console. The console's save folder (three slots; `savegame_2` the furthest,
in the open world) is in the original project's `private/saves/console_2026-12-18/`; `savegame_2` alone is on the
emulator's card and in `out/pc_user` (the Prologue's `savegame_1` moved to `out/pc_user_backup_2026-12-18`).

- **Core layout (emulator run 133, Vulkan, test 8's NRO, `banjo_renut_core_layout = true`):** the first Swap set it
  ("the guest main thread on core 0, the other guest threads on cores 1-2 (10 threads set)") and the run went on to the
  level, drawing, for 8 minutes. One run: the base's hang was 4 in 12 before port 103. The layout pins the XThread
  marked main (`ApplyGuestCoreLayoutAtWait`), whichever thread calls Swap.
- **The machine copies' list** (`app/src/cpu/hot/localized_bulk.txt`, 456): test 8's console profiles (1020 and
  1785 MHz) and `pgo-lotr/`'s counts, `--min-instructions 40 --small-keep-samples 50`. Two things stood in the way:
  - the LTO ELF is stripped: `tools/switch_hot_bulk_map.py` reads the symbols from the link map, and names LTO's clones
    of a generated function (`__imp__sub_X.constprop.0`, ...) as the function: they were "host" before, and the main
    thread showed 59 % generated code instead of 97 %;
  - `tools/switch_hot_bulk.py` reads the final tree, whose returns game-code idea 16 wraps in `REX_CARD_FLUSH_G()`,
    and `localize_native.py`'s leaf-local reader stops there ("a leaf-local form this tool does not know"). The list
    is made against a copy of `app/generated` with post_codegen.py's `--restore` chain run on it (`--gen-pre`).
- **Game-code batch 1's per-game data** (empty since Katamari's entries were taken out): `app/config/hot_edges.txt`
  (idea 71: 2,522 edges to 138 leaves) and `app/config/hot_functions.txt` (idea 67: 5,677 functions) from
  `pgo-lotr/`; `app/indirect_promotions.txt` (ideas 74 / 112: 455 sites, 66 with two or three targets) and
  `app/indirect_no_cache.txt` (idea 72: 46 polymorphic sites) from two PC censuses (`census_world1`, the open world,
  420 s; `census_level3`, the Prologue, 360 s).
- **The PC logs nothing by default now:** the built-in defaults set every level off (Katamari's "crash logging only"),
  so `tools/run_pc.ps1` runs need `--log_level=info` (two census runs were lost to it).
- **The rebasing prompt's step 4 (the calling convention):** `tools/cc_entry_census.py` "none"; `tools/cc_exit_census.py`
  0 reads of an exit-dead register after 21,031 indirect call sites.
- **Step 6 a's census (CG-13 and the rest), PC, open world:** 42 of 42 windows met denormals (at most 8,231 of about
  841,000 FPU-mode regions a second, 1,256 any-mode cold paths); about 1.7 million flush-mode switches a second. The
  Prologue: 36 of 36 (at most 20,091 of about 680,000). The sites, read on the PC build of the same tree
  (`census_world2`, the copies off with `--banjo_cpu_native_bulk=false` so the generated code counts; 2,800-3,300
  regions and about 1,250 any-mode cold paths a second):
  - 69 % end at the switch into vector code (`vmaddfp`, `vaddfp128`, `vmulfp128`, `vcmp*fp128` in sub_82498D20,
    sub_824AB420, sub_824ABA88, ...): scalar values going into VMX arithmetic, which the Xenon flushes as well
    (Blur's case);
  - 31 % are one any-mode cold path: sub_824D1E00 reads a parameter's word as an integer (`lwz r11,-11(r31)`, compared
    with a table of counts) and as a float (`lfs f31,-11(r31)`), and hands f31 to sub_824AC8C0 / sub_824AC970, which
    store it (`stfs`) and move it bitwise (`vspltw`, `vsel`) into one lane of eight vectors at +576..+688 of the
    object (a parameter block: a type byte 1-18 picks the field). On the Xenon lfs + stfs keep the bits; with one
    mode a denormal (a small integer's bits) becomes 0 in that lane. Harmless if the lane is read as a float by VMX
    code or the GPU (both flush it), not if something reads it as an integer: not traced. No visible difference in
    tests 1-8 (all with one mode). CG-13 stays on; if a parameter-driven effect is ever wrong, these two setters are
    the first place to look.

  Census of the rest (`census_world1` / `census_level3`, the build of 17 December): `kernel_handle_lookup_striped` census fine (2.8 handle
  lookups a second). #41 float compares with a NaN about 200,000 and #42 vector max/min with a differing lane 1.7
  million of 215 million (cumulative, the Prologue): those forms stay off. r1 mirror: 0 differences in 9 billion calls.
- **PC verify of the copies** (`verify_world2`: hooked build, guard 4000 / 1, the open world): 451 of 456 copies
  reached, 454 million calls compared, 11 differences, each in a volatile register left over at the return (r4, r6 or
  r0; `sub_824A89E8`'s r4 is the last memcpy's scratch, which the native memcpy leaves elsewhere). None of their 336
  direct call sites reads the register before writing it: dead registers, as the guide's section 2.5 describes. The
  copies stay.
- Codegen + post-codegen once, by the PC build's own rule (a fresh tree: 351 files written); the PGO-generate Switch
  build after it (about an hour, 2 jobs).

## Test 9: the CPU work on the console (18 December)

Logs: test 9 (package 9: the PGO + LTO NRO with the 456 machine copies in place and the per-game data; handheld,
1020 MHz CPU, GPU 460.8 MHz, dynamic resolution on). Three sessions: 13:49-13:52 and 13:52-13:55 with the core
layout off (part A), 13:56-14:00 with `banjo_renut_core_layout = true` (part B). The profile of the first session was
rotated away (two kept).

**CPU a game frame** (each thread's CPU over the window's game frames; 10 s windows at 1020 MHz with the main thread
above 60 %, so loads left out; across sessions, the same save and area, so suggestive of the scene's mix as well):

| Thread | Test 8 (n 14) | 9 A (n 8) | 9 B (n 11) | 8 -> 9 A, 90 % interval | 9 A -> 9 B |
|---|---|---|---|---|---|
| Main XThread | 32.5 ms | 27.3 | 27.7 | -15.9 % [-20.3, -11.5] | +1.6 % [-4.0, +7.2] |
| Drawing worker XT@8244C688 | 20.3 | 15.5 | 16.6 | -23.5 % [-31.3, -15.6] | +6.8 % [-7.1, +20.7] |
| renut render | 15.1 | 15.3 | 15.8 | +1.5 % [-6.2, +9.3] | +3.6 % [-6.1, +13.3] |

Frames: 26.7 a second in test 8, 29.3 in part A, 29.8 in part B, most windows now at the game's 30; the main thread
busy 76-80 % of its core instead of 86.5 %. The core layout shows no difference (not shown either way): it stays off.

**A stop in part A** (13:52:38, about three minutes after the start, in steady play at 30 frames a second):
`[bad call] target 00000000 lr 827691F8` in sub_82769148, the game's object-update loop (about half of the main
thread). The loop walks a list under a critical section; the node at AE27EA38 held 0x165 as its object pointer, so the
object's table entry +60 read 0 and the call went to 0. The copy of sub_82769148 (in place, read from the NRO's
disassembly) reloads the list's end and the next node after each call, as the original does. Who wrote 0x165 is not
known: a corrupted or freed node, from a copy elsewhere, a timing change exposing a race of the game's, or neither.
First time at this site: not in the old port's log nor in tests 1-8. The emulator (23 minutes with copies) and the PC
verify (9 minutes) did not stop, but neither runs the copies under ARM's memory ordering.

The old port's log has the same family (corrupted game data under the update, 82769148 / 8277D1D8): build 265p session
1 on the console (the main heap's free list overwritten, a free from the update's chain) and emulator run 493 (a
garbage name pointer in a resource table, 1 of 4 runs of build 268), both without machine copies; never solved. Its
next step then: a free-list check (walk the heap's bins on each free in a test build) to catch the writer earlier.
Test 9's stop is the third sign: not shown to come from the copies.

## After test 9: the corruption hunt and the hitches (18 December)

- **Emulator run hunt_136** (package 9's NRO, the core layout off, the walk script from savegame_2, 18 minutes): no
  stop. Two more runs of the batch did not start (the emulator from the first was still closing).
- **The game's heap, read from the executable** (NuMemoryManager; BlockFree is sub_82431948): block header = the
  allocation tag (bits 27-30, 0 when free) and the size in words; the footer repeats the size; free blocks in doubly
  linked bins (+4 next, +8 previous). The game checks the footer at each free and reports damage ("Memory corruption
  detected in %s (end tag mismatch)", "Expected allocated block ... Might be free already, or is corrupt") through
  the heap's handler after setting bit 0x80 of [0x82F361B8].
- **`lotr_heap_check`** (app/src/lotr_heap_check.cpp, off by default): wraps BlockFree; before it, the block's header
  and footer and each free neighbour's footer and links; after it, the game's own message. Logs the first 40 findings
  with the caller, the thread and the words around. The free (82431948) is off the copy list for it: a copy has its own
  hook in the hooked build and replaces the function in place (455 copies now).
- **A bad call logs the guest words around each register** that points into readable memory (function_dispatcher.cpp,
  with `s4ep2_bad_call_registers`).
- **Hitches of test 9** (the profiles' "during the hitches" stacks, both sessions): the render thread spent about 5.9 s
  of the sampled hitch time in pipeline `Build`, mostly waiting on the variant log's mutex, while the pipeline prebuild
  worker held it writing and flushing a line to the SD card (`banjo_deko3d_variant_log`, on in the console test profile
  only). The lines now go to a queue that a thread of their own writes every second. The rest: reads from the card
  (`_read_r`, about 1.3 s) and shader variant compiles (`loadVariant`, `InstallShaderCache`).
- **The check on the PC** (heapcheck_world1-5, savegame_2 put back before each run; each run's autosave moves the
  save): (1) read guest words as `base + address` and found 40 "damaged" blocks in the 0xE0000000 view: false, that
  view sits 0x1000 further in host memory on the PC (the reads now go through `TranslateVirtual`); (2) with page
  queries (`QueryProtect`, the memory's global lock) and (3) with lock-free reads of the heap at [0x820E1600] (blocks in
  the 0xE0000000 view, among pages the GPU writes; on the PC a read brings the GPU's copy back first, 1,474 readback
  lines) the load never finished; (4) the main heap only (0x82F31740), lock-free, with a second read 200 us later:
  loads and plays, 896,136 frees checked, 3 neighbours relinked by another thread and one allocated in between (the
  re-read now also checks it is still free). No real damage seen in 20 minutes of the open world on the PC.

## 0.1.1's player items on the base, and the release settings (18 December)

- **Native inflate** (`lotr_native_inflate`, 0.1.1's decoder for `sub_8244B640`): PC verify 2,000 of 2,000 calls the
  same (native 0.059 ms a call against the game's 0.157); a PC run of 10 minutes in the open world, 8,000 native,
  0 fell back. 0.1.1's `native_lz2k.cpp` is TCS's codec (its addresses are not functions in LOTR's tree).
- **A hook needs the direct-call pass again:** the generated code called `__imp__sub_8244B640` and
  `__imp__sub_82755DC8` directly, past the new hooks, until `tools/direct_calls.py --redo` (post_codegen's step) ran.
- **The main menu** (`lotr_hide_marketplace`): New Game, Load Game, Options on the PC (the entry's byte +360 set to 0
  after the menu's own setup, as it hides MainMenu_NetworkGame).
- **The game-file check** (`lotr_game_file_check`): with an empty game folder the emulator shows the screen naming the
  seven files (doubled and squashed in Ryujinx's capture, as libnx's console there). It runs in OnPostConfig (the toml
  read, before SetupPresentation).
- **The release settings in the emulator** (run 145: the player's file `app/katamari_switch.toml` with the logs on and
  the walk script, 16 minutes): no stop, 97 windows, 31-34 frames/s, 10,000 native inflate calls, 0 fell back.
  Runs 142 and 144 ended at 23-26 s in `RexSpecLoadSelfTest`: `renut_prefetch_selftest` (on by default) reads where
  nothing is mapped on purpose, which Ryujinx does not hand to the exception handler; emulator runs need it off
  (docs/memory-predictor.md). Run 143 (the walk toml, which has it off): no stop.
- **Staged: package 11** (`out/switch_package_teste11.zip`, ELF and map in `out/console_test_11/`): the release
  settings with the logs on.

## Test 11 and the split screen (18 December)

- **Test 11** (package 11, handheld, `private/runs/console_test_11`): 3 minutes of log (renut_004.log), no stop;
  29.6-30.0 frames/s alone in the open world, 26.1-28.0 in co-op. L + R + Minus: four mode changes in the log, nothing
  on screen (in play the automatic mode already reads by position). Player 2 (Pro Controller) joined at 19:46:09;
  the split screen's second view was broken, with 8 lines of "Draw binds color targets of different render scales
  (1280x720 at 1x)" from the join on (none in tests 9-10).
- **Cause:** the split screen draws the final composite once a view; the HUD's scale to the display's resolution ran
  after the first, so the second view's draws went into the UI target. Emulator runs 146-147 at 720 lines: the split
  screen whole (no scale, no UI target). Run 148 (the release settings, `banjo_renut_dynamic_test_s = 15`, two
  scripted players walked apart, `input_script_p2`): the right half small and cut over a blue fill.
- **Fix** (`lotr_ui_upscale_last_composite`, on): the scale waits for the frame's last composite by the last frame's
  count. Run 149, the same script: both halves whole; the warning only on the frame where the count changes (one
  frame). The purple tint in some open-world frames is in run 147 too (the game's own lighting).
- **L + R + Minus** names the new mode on screen for 2.5 s (`app/src/lotr_notice.h`); not checked in the emulator (the
  scripts press the game's buttons, not the Switch's).
- **Staged: package 12** (`out/switch_package_teste12.zip`, ELF and map in `out/console_test_12/`).

## Test 12 (18 December)

- Package 12, handheld, 7 minutes (`private/runs/console_test_12`), closed from HOME, no stop.
- Alone in the open world: 29.3-30.0 frames/s (two windows at 32.6: the limiter after a load).
- Co-op split screen (player 2 from 21:18:51, the split held about 65 s): 22.9-25.2 frames/s; GPU 25.6-28.3 ms a
  frame, under the 30 ms the dynamic resolution keeps; render thread 18.6-23.7 ms with 50-70 k draws a second (twice
  the one-view count).
- The composite count changed 4 times ("final composites a frame: 2 (was 1)" and back), with 4 render-scale warnings
  at each split's first frame. The split screen was not reported broken.
- L + R + Minus: three changes, back to automatic. The automatic mode (by letter in menus, by position in play) is the
  default and the way the game is meant to be played.
