# LOTR on the ultimate base: the rebase plan and inventory

The method is the base's `docs/rebasing-a-port-prompt.md`: the branch starts as the base's whole tree, and only what
LEGO The Lord of the Rings needs is grafted onto it. Timing: `docs/ultimate-rebase-timing.md`.

## Where the work stands (18 December, package 9 staged: the CPU work)

The next session starts here. Each test's numbers are in [ultimate-rebase-timing.md](ultimate-rebase-timing.md).

**State.** Commit 084611bd (local; nothing on this branch is pushed). Console package 9 is `out/switch_package_teste9.zip` (the PGO + LTO NRO with the machine copies and the
per-game lists, cache 9 unchanged, `dist/switch/lotr/lotr_console_test.toml` with `banjo_renut_core_layout = false`;
its readme has the player turn it on for the second half). The ELF and map are in `out/console_test_9/`. The PGO
profile `pgo-lotr/` is emulator run 134 (18 minutes of a story level from the console's `savegame_2`); test 8's is
`pgo-lotr-t8/` (both untracked).

**What test 8 showed.** Dynamic resolution moves (504-576 lines, GPU 24-28 ms). The CPU holds the frame: 25-28 fps at
1020 MHz, 31-37 at 1785 MHz. Main XThread 86.5 % of a core (flat, generated code), the drawing worker XT@8244C688
52.2 %, the render thread 40 %; all share cores 0-2.

**Done since (the timing file's "CPU work" section):** the core layout passed the first Swap in the emulator (it pins
the XThread marked main, whichever thread swaps); the machine copies (456, in place, PC verify: 11 dead-register
differences only); game-code batch 1's per-game data (hot edges, hot functions, indirect promotions and no-cache
sites); the calling-convention censuses (clean); step 6 a's census (CG-13 kept on, its sites read).

**Test 9 read** (the timing file): the copies -15.9 % main-thread CPU a frame, -23.5 % for the drawing worker; the
core layout no difference (off); one stop in part A, the third sign of the old port's corrupted-data family.

**Staged: package 10** (`out/switch_package_teste10.zip`, ELF and map in `out/console_test_10/`, commit 2de18e0f):
`lotr_heap_check` on (the main heap checked at each free), the bad call's memory words, the variant log off the build
path; one long handheld session at 1020 MHz. Emulator run 139: 18 minutes, no stop, no finding.

**Next, in this order:**
1. **Test 10's logs:** `[heap-check]` findings (a damaged block's caller and neighbours), any stop's memory words, the
   hitches against test 9 (the variant log's share gone).
2. **The 0.1.1 gaps** (section a2): the game-file check at start, native LZ2K decompression (stutters), the README's
   install and report steps for `lotr.toml`, Katamari's default names; then the console checks (co-op, the stick,
   the Load Game date).
3. **Stutters:** reads from the card and shader variant compiles during play (test 9's hitch stacks).
4. **The PGO route:** an input script that stays in the open world.
5. **Hand natives** for the main thread (flat profile: small gains each).
6. **Open questions:** the dock never measured; no overclock and no frame generation for now.

**Profiling an LTO build:** the ELF is stripped; `tools/profile_by_thread.py` needs symbols. `tools/profile_by_thread_map.py` reads them from
`app/out/switch-pgo-use/renut.map` (the `.text.*` sections and the global symbols): `DEVKITPRO=C:/devkitPro/msys2/opt/devkitpro
python tools/profile_by_thread_map.py tools app/out/switch-pgo-use/renut.map PROFILE app/out/switch-pgo-use/renut.stripped.elf
--from-report 1 --top 14 --threads 6` (slice the profile to the reports wanted first).

## Inputs (the prompt's placeholders)

| Placeholder | Here |
|---|---|
| `<GAME>` | LEGO The Lord of the Rings (Xbox 360) |
| `<SHORT>` | `lotr` |
| `<PORT_DIR>` | the original project, its `main` branch (read from git objects only; its working tree belongs to another session) |
| `<SHIPPED>` | `main`, release 0.1.1 (`080879f`, build 280) |
| `<WORKTREE>` | this worktree, branch `claude/ultimate-rebase-9e92ae` (not a new `ultimate` branch: this session works in its own branch only) |
| `<TITLE_ID>` | `5752081D` |
| `<XDK>` | D3D9 2.0.21119 (`tools/xex_info.py`: every library at 21119, LIBCMT 2.0.11886, compiler 16.0.11886). Not LTCG-linked D3D (`D3D9`, not `D3D9LTCG`) |
| `<GAME_FILES>` | a folder of hard links (`default.xex`, `GAME.DAT`, `GAME0-4.DAT`) to the original project's emulator SD copy; `app/assets` is a junction to it |
| `<UPDATE_AND_DLC>` | none |
| `<REFERENCE_NRO>` | the 0.1.1 release's `lotr.nro` (build 280) |
| `<PLAYER_FILES>` | `sdmc:/switch/lotr/lotr.nro`; the game files and `env.txt` in `sdmc:/lotr/` |
| `<SD_FOLDER>`, `<CONSOLE_IP>` | not used: no console in this session |
| `<RYU_FROM>` | the original project's `private/emu/ryubing-1.3.3/portable` (Ryubing 1.3.3) |
| `<RYU_NEW>` | a copy of it with the game files hard-linked (made at the emulator step) |
| `<PORT_DOCS>` | `docs/00-09`, `docs/progress-log.md`, `docs/BUILDING.md` of the original project |
| `<PORT_INSTALLER>` | none |
| `<BASE_DIR>` | a depth-1 clone of the base at `f4ee8fe` (2026-12-15, ports up to 794-795) |

## Where this project differs from the method's assumptions

The method is written for ports that already stand on ReXGlue and Renut (renut-nx, banjo-nx, katamari-nx or the base's
ancestors). LOTR does not:

| The method assumes | LOTR has | Consequence |
|---|---|---|
| ReXGlue code generation (`rexglue codegen`, `renut_config.toml`, post-codegen passes) | XenonRecomp (`recomp/lotr_locals.toml`, `recomp/switches.toml`) and the TCS port's own Python passes (`tools/passes/`) | No config carries over as text. The game is generated anew with the base's generator; XenonRecomp's function bounds and 155 switch tables are evidence only, used where the base's analysis goes wrong |
| Renut: a Direct3D-level renderer hooked at the game's D3D library functions | the TCS runtime's GPU emulation: the game's own D3D runs and writes PM4 packets into its ring; the runtime walks the ring and replays it on OpenGL (Mesa / Nouveau) | Every renderer piece of the original project is left behind. The base's ~320 D3D hooks have to be bound at LOTR's addresses at an XDK (2.0.21119) the base has no signature table for (it has 2.0.5632, 6274, 6534, 11164; notes for 20209 and 20871) |
| A Xenia-derived kernel (ReXGlue's xboxkrnl / xam) | the TCS runtime's own kernel stubs (`kernel_stubs.cpp`, 823 KB, plus LOTR's 14 extra imports) | The kernel work is left behind in favour of the base's form; each LOTR kernel fix is checked against it at run time |
| Lineage shared with the base | none: no base row, credit or file mentions LOTR or TCS | Nothing of LOTR is in the base already; nothing of the base came from LOTR |

## Inventory

### a. LOTR's own layer: grafted, re-expressed on the base

| Piece (original) | On the base | State |
|---|---|---|
| Code generation config (`recomp/*.toml`) | `app/renut_config.toml` + `app/config/renut_funcs.toml` + `app/overrides.toml`, written anew | first form written (no per-game diet audits yet) |
| Title ID, executable, game folder | `app/assets` junction; tomls | |
| D3D library at LOTR's addresses | the base's hook files bound at LOTR's addresses (the device layout in `d3d.h` for 2.0.21119) | |
| Game fixes from `lotr_game_hooks.inc` that are real fixes, not prints: the XDK memset's lost tail (a XenonRecomp fall-through bug) | checked against the base's generator first; grafted only if the base's code shows the same fault | |
| The game's language from the Switch's (build 280, `LSWTCS_LANGUAGE`) | the base's own language key if it has one, else grafted | |
| "Xbox 360" text patch in the game's language table (build 268) | game-specific enhancement; grafted after the game runs | |
| Game-specific natives (`native_lz2k.cpp`, the game's LZ2K decompressor; `inflate_offturn.cpp`) | speed work: step 7, after the game runs, each against the base's machine copies | |
| Player's install (`sdmc:/switch/lotr/lotr.nro`, `sdmc:/lotr/env.txt`) | the base's NRO name and toml under the same folder | |

### a2. What release 0.1.1 gives the player, item by item (18 December)

From `main`'s CHANGELOG and README. "Out by decision": not in the defaults without approval (no overclock, no
resolution cut, no shadow or reflection removal, no frame generation for now).

| 0.1.1 | On the base | State |
|---|---|---|
| The Switch's system language, 13 languages; a key to choose | `lotr_language` (`lotr_language.cpp`) | done; Brazilian Portuguese seen on the console (test 8) |
| Menus confirm with A, play keeps the 360's positions; L + R + Minus cycles the mode | `lotr_menu_layout.cpp`; the combination in the Switch input driver (`input_layout_cycle_combo`) | done; the combination not checked on the console |
| "Xbox 360" in the game's text reads "Switch" | `lotr_text_patch.cpp`; the main menu's Marketplace entry hidden (`lotr_main_menu.cpp`) | done (the menu without the entry on the PC, 18 December) |
| Saves of their own, the earlier test builds' saves moved over | `lotr_save_import.cpp` (the earlier Switch build's saves) | done |
| Cutscenes not black (the colour-grading 3D texture) | Renut's 3D textures | seen working in the emulator; a full cutscene not checked on the console |
| The right stick's vertical axis not inverted | the base passes the stick as the pad gives it, as 0.1.1 did (its build 246) | done |
| The Load Game screen's date and time in the Switch's time zone | the base's kernel time | the save's date and time shown on the PC; the console's time zone not checked |
| The game checks `default.xex` and the data files at start, with a message on screen | `lotr_game_files.cpp` (0.1.1's sizes and fingerprints) | done; the screen checked in the emulator |
| Two-player co-op (Plus on a second controller) | `[input_p2]` in the toml | not checked |
| The game's decompression as native code (3.2 times faster; its stutters -60 %) | `lotr_native_inflate.cpp` (0.1.1's DEFLATE decoder, `sub_8244B640`; its `native_lz2k.cpp` is TCS's codec, not LOTR's) | done: PC verify 2,000 of 2,000 the same, a 10-minute run 0 fell back |
| Shader programs saved on the card and prepared again at boot | the base's deko3d cache and its background prebuild | done in the base's form |
| The port's small SD card writes batched | the base batches the pipeline list; the variant log (test profile only) wrote under a lock until 18 December | done |
| CPU 1785 MHz and memory 1600 MHz in handheld | `lotr_cpu_mhz`, `lotr_ram_1600` | options; out by decision |
| No sun shadows, no water reflection, 5/8 resolution | dynamic resolution + FSR instead | out by decision |
| `sdmc:/lotr/env.txt` settings, `env-testing.txt` for logs | `lotr.toml` next to the NRO; `lotr_console_test.toml` | `dist/switch/lotr/README.txt` (install, options, report steps); the player's file has the tested picture settings |
| The 0.1.0 install folder (`sdmc:/lotr/` game files, forwarder with 4 cores) | the same folders | to check with a forwarder |

The built-in defaults' file names stay the base's (`app/katamari_switch*.toml`, shared with its other ports); their text names LOTR.

### b. General work the base already has in some form (left behind)

To be filled as each is checked; the original's fixes 1-15 in `docs/04-learnings-and-problems.md` are mostly here:
static TLS block, thread ids, infinite waits, heap size from `MmQueryStatistics`, XMA MMIO and multi-stream XMA,
occlusion queries, memexport copies, 3D textures, resolve exponent bias, the 7e3 format: kernel, XMA and GPU work that
the base does in its own (Xenia-derived) kernel and in Renut.

### c. General work the base has in no form

| Piece | Decision |
|---|---|
| The OpenGL / Mesa renderer, its Mesa patches, the ring walker, the GL shader cache | left behind: the base renders with Renut on deko3d |
| The TCS runtime's kernel, VFS, save, audio, input | left behind for the base's forms |
| The original's console A/B harness (`LSWTCS_ABCYCLE`, state letters), `tools/stage_console.py` | left behind: the base has its own in-run A/B targets |

### The base's Katamari layer (taken out)

`app/renut_config.toml`'s Katamari lists, `app/config/renut_funcs.toml`, `app/overrides.toml`: replaced. The rest of the
list in the prompt's step 1 follows as the build needs it.

## Renut at LOTR's Direct3D (XDK 2.0.21119, not LTCG)

### Hook placement so far (`out/sig/`, not committed: working files)

| Source | Hooks placed |
| --- | --- |
| The base's signature tables (`tools/xdk_sigmatch.py find`, 2.0.5632 / 6274 / 6534 / 11164) | 125 of 323, exact |
| LOTR's render and sampler state tables (0x82F12EF0, 0x82F133B0) paired by index with Katamari's | 222 accessors; 121 agree with the signatures, 0 disagree |
| Kernel-import callers and the device creation's call graph | 31 (Swap, SetRingBufferParameters, Uninitialize, XenonGpu_Initialize, CreateDevice, InitializePresentationParameters, InitializeApiState, CreateTexture, CreateSurface, SetTexture, SetDepthStencilSurface, ...) |
| Link order + size against Katamari, checked by the fields each function writes | SetVertexDeclaration 0x82D0DAA8, SetVertexShader 0x82D0D890, SetPixelShader 0x82D0D688, CreateVertexDeclaration 0x82D0DBB0, SetIndices 0x82D06C90, UnsetAll 0x82D0AA08, Set{Vertex,Pixel}ShaderConstantB 0x82D0D490 / 0x82D0D4F0, BlockUntilIdle 0x82D10070, InsertCallback 0x82D100E8, BeginRingBig 0x82D0FFF8, KickOff 0x82D0FDC0 (candidates, not yet in the hook files) |

Still without a LOTR address (about 50): the draws (DrawVertices / DrawIndexedVertices candidates 0x82D12DA8 / 0x82D131C0,
both reading the dirty masks and the packets), BeginVertices, DrawVerticesUP, ClearF, Clear, Resolve, Present (no direct
caller here: the game calls Swap), Begin/EndTiling, SetPredication, the resource functions (Destroy, AddRef, Release,
the locks, the surface descriptions, the layouts), CreateVertexBuffer / IndexBuffer, CreateVertexShader,
XGRegisterVertexShader, GetDeviceCaps, SynchronizeToPresentationInterval.

### The device layout

LOTR's device is the layout `docs/xdk-notes.md` gives for XDK 2.0.20871 (asura-nx), checked field by field on LOTR's own
setters: allocation 0x6080 (Direct3D_CreateDevice 0x82D0AD38: 24,704 bytes, 128 aligned); vertex declaration 0x2FD0
(SetVertexDeclaration); index buffer 0x320C (SetIndices); render targets 0x3210 and depth 0x3220 (SetRenderTarget,
SetDepthStencilSurface); stream strides 0x3268 (SetStreamSource); pixel / vertex shader 0x330C / 0x3310; viewport
0x32E0 and scissor 0x32FC (SetScissorRect); predication 0x331C, RunPredicationState 0x3320, 0x3324; tiling surfaces
0x3330; `kDeviceDeclarationOffset` 0x3118 (InitializeApiState). Below 0x2A80 the fields are Katamari's (packets 0x2880,
0x28C4, 0x28DC, 0x2934, 0x2940). From the fence block on, LOTR is Katamari + 0x80: the completed-fence word 0x2B10, the
fence tag 0x2B1C (BlockOnFence 0x82D0E980), the creation thread 0x2B08, tile / run predication 0x2B34 / 0x2B38, the flag
bytes 0x2B3C-0x2B3F. Above 0x3400 the shifts grow (command buffer 0x3660, the presentation surfaces 0x3B7C-0x3B84, the
fence ring 0x55B4 / 0x5CD8 / 0x5F48 in KickOffSegment): each needs its reader.

Renut carries these offsets as named constants (`d3d.h`, `d3d_native.h` namespace `off`) and as literals in about
20 files (backend/queued.cpp's census bounds, render/draw.h's field zones, me/banjo_d3d_census.h, hooks/device.cpp, ...;
`tools/renut_offset_sites.py` lists them). Katamari moved them from N&B with `tools/renut_device_offsets_katamari.py`
(a zone table); LOTR needs the same tool with a zone table from Katamari to 2.0.21119.

### Guest data addresses Renut reads

| What | Katamari | LOTR | Evidence |
| --- | --- | --- | --- |
| Render / sampler state tables | 0x82AD8E48 / 0x82AD9308 | 0x82F12EF0 / 0x82F133B0 | InitializeApiState walks both |
| XDK build qword | 0x82AD93F8 | 0x82F135D0 | `00020000527F4000` (2.0.21119), right after the sampler table as in Katamari |
| VdGlobalDevice import slot | 0x82000750 | 0x820005F8 | the original project's kernel variable table |
| Format table | 0x820FA9D0 | 0x82219098 | bits per pixel 1, 1, 8, 16, 16, 16, 32, 32 ...; the Resolve body forms it |
| Full viewport {0, 0, 0xFFFF, 0xFFFF, 0, 1} | 0x820FAEB4 | 0x82219C8C | the only copy in the image; SetSurfaceInfo and BeginTiling form it |
| XPhysicalAlloc's no-large-pages flag | 0x8315DFE0 | 0x8314E070 | both XPhysicalAlloc forms clear MEM_LARGE_PAGES while it is set |
| HiZ owner | 0x8315E830 | 0x8314E07C | CreateSurface and D3DResource_Destroy |
| D3DCAPS9 | 0x820FC1F8 | not found | GetDeviceCaps not found (no 304-byte copy in the D3D range); its hook is unhooked |

Device literals placed by hand: the census / delta private bounds 11008 / 12224 (XDK 2.0.20871's), the stream
declaration strides +0x2FE8 (SetStreamSource), the global qword's device word +0x2B00 (unverified), the state chunk
touch range 0x2F80 + 0x140 and render/draw.h's field zones 0x2FA0 / 0x3088 (unverified). Left Katamari's:
`d.SetQ(0x2E28, ...)` in hooks/device.cpp (between the declaration, +0x1AC, and the cached states, +0x1B8).

## Changes to the base's own code for LOTR

| Where | Change | Why |
|---|---|---|
| `sdk/src/system/thread_state.cpp` | each guest thread's first frame 16 bytes under the stack base, with a zero back chain | LOTR walks its own back chain at static initialisation (0x8242C268) until a 0 or -1 link; from the stack base the walk read the guard page |
| `app/src/renut_engine/gpu/guest/guest_records.cpp` | `renut_early_physical_mb` 10 by default (port 679) | LOTR's memory setup leaves 8 MiB of guest physical memory before CreateDevice |
| `shader_common.h` | `RENUT_VERTEX_INPUTS_POSITION5_7` 1 (asura-nx) | a LOTR vertex shader reads POSITION5-7 |
| `backend/queued.cpp` | 40 read chunks in the device delta | XDK 2.0.20871's device layout |
| `hooks/device.cpp`, `hooks/resource.cpp` | GetCurrentThreadId 0x82CFE900, XMemFree 0x82572AB0 | Renut's imports of game functions |
| `hooks/shader.cpp` | CreateVertexShader 0x82D0E198, CreatePixelShader 0x82D0DF70, XGRegisterVertexShader 0x82D0E0A0, XGRegisterPixelShader 0x82D0D650, placed by body | the signature tables have no 2.0.21119; 0x82CFEC50 (the signature's CreatePixelShader) is an allocator |
| `app/overrides.toml` | 6 code pointers built in code, 108 vtable and data pointers into untranslated gaps | `tools/built_ptr_scan.py`, `tools/pointer_audit.py` (its module table set to LOTR's image and code range) |
| `katamari_wmv_ffmpeg.cpp`, `cvar_menu.cpp`, `env_map_pool.cpp` | Katamari's game hooks behind `KATAMARI_GAME_HOOKS` (off) | their addresses are Katamari's |
| `sdk/src/audio/xma_context.cpp` | the next-packet scan follows each packet's skip count + 1 (the original project's docs/04, problem 6) | multi-stream XMA2: the next sequential packet is another stream's; LOTR's cutscene clock follows its sound, and the prologue stopped |
| `guest_records.cpp` | `renut_record_heap_mb` 16 by default (was 64) | LOTR sizes its own heap from the memory free at start; with 74 MB taken by Renut first, the Prologue level ended in the game's `MEMDUMP_OUT_OF_MEMORY` |
| `hooks/draw.cpp` | BeginTiling 0x82D14FC8, EndTiling 0x82D15338, by body (the `d3d_native.h` tiling offsets already match) | no visible change in the level's band |
| `app/thirdparty/uam`, `tools/win_shim/getopt.h` | uam builds as an MSVC-target host tool (SRWLOCK mutexes, NOMINMAX, `near`/`far`, `signbit`, the declared enum type, `strtok_r`, a small `getopt_long`) | this PC has LLVM 20 with the Windows SDK, not the MSYS2 clang64 `tools/deko3d_build_tools.sh` expects |
| `app/CMakeLists.txt` | the NRO's title, author and version (LOTR's NACP, 0.1.0); `REX_SWITCH_FALLBACK_EXE` = `/switch/lotr-ultimate/lotr-ultimate.nro` | Katamari's; an emulator starts the NRO without argv and the app looks for its folder there |
| `app/src/renut_engine/gpu/render/draw.cpp` | `lotr_heap_copy_on_cpu` (on): the game's GPU heap copy shader (VS 966050C0D578CCB3) made as a `memmove` on the render thread, the draw dropped | on the host the third and later 512 KB copies of a frame came back zero and black-filled the moved ground textures |
| `app/src/renut_engine/gpu/render/draw.cpp`, `app/katamari_switch_defaults.toml` | `sasrt_renut_depth_restore` on; `lotr_restore_skip_own_resolve` (on): no restore from a depth target's own resolve | the level's distant band (mist ring without depth) gone; the menus' own-depth restore had blacked out their map |
| `tools/lotr_files.py`, `tools/tt_inflate.h`, `tools/tt_inflate_dll.cpp` | every shader container in the game's archives (`GAME*.DAT`), for the shader package: 6,725 shaders, all of the console's captures among them | the open world's ground was black: about 450 draws a frame had no shader |
| `app/src/renut_engine/gpu/render/draw.cpp` | each level readback (port 626) maps only the bytes it reads | the whole 2 MB buffer was dropped from the cache every frame: 19.6 % of the render thread |
| `app/src/lotr_clocks.cpp`, `app/src/game_menu.cpp`, `app/src/game_menu_text.h` | `lotr_cpu_mhz` read once a second and a "CPU clock" row in the game menu; 800x450 and 896x504 in the handheld row | measuring the CPU ceiling in one session; 5/8 with FSR 1 from the menu |
| `app/katamari_switch_defaults.toml` | `banjo_renut_smaa_after_ps = "CD21330EC5FDC5D6"`, LOTR's last full-screen pass before the HUD | the base's default (N&B's shader) left every LOTR frame a "menu": no SMAA and no internal resolution |
| `app/src/renut_engine/gpu/render/draw.cpp` | the level readback buffer `HOST_CACHED` | the copy into guest memory read uncached memory (14 % of the render thread) |
| `app/thirdparty/plume/plume_deko3d_commands.cpp` | `extraFragTexCount` reset with `boundTexCount` at a command list's start | a barrier marked textures destroyed since (crash at 450 lines, run 108) |
| `app/src/lotr_text_patch.cpp` | `lotr_camera_speed` (125): `pan_user_rotate_speed` of the chase camera files scaled in the read filter | the right stick's camera turn 25 % faster |
| `app/src/renut_engine/gpu/render/draw.cpp`, `textures.cpp`, `textures.h` | `lotr_resolve_level_keep_scale` (on): a resolve into level 1-3 of a render-target texture at another scale than its source drawn into that level at the texture's scale | at 5/8 the glow chain's 80x64 level is no longer copied 1:1 into the corner of a 0.625x level |
| `tools/map_symbols.py`, `tools/switch_hot_bulk_map.py`, `tools/profile_by_thread_map.py` | the profile tools read the symbols from the LTO build's link map; LTO's clones of a generated function count as that function; `--gen-pre` points the copy checks at a tree with the late steps taken back | the LTO ELF is stripped, and `switch_hot_bulk.py` stops at the final tree's `REX_CARD_FLUSH_G()` returns |
| `dist/switch/lotr/lotr_console_test.toml` | `banjo_renut_core_layout` written out (false) | test 9 turns it on for its second half |

## Not carried over (yet)

- 41 of the base's D3D hooks have no LOTR address (`BANJO_RENUT_UNHOOKED_HOOK`, `no LOTR address` in the comment): the
  fence and lock families, `GetDeviceCaps`, `SetTexture`, `CreateVertexBuffer` / `CreateIndexBuffer`,
  `SynchronizeToPresentationInterval`, the surface and texture getters. `Present` stays off: LOTR swaps without it.
- Six device literals and two guest data addresses unverified (`d.SetQ(0x2E28, ...)`, `kDeviceCapsVa`, two census
  bounds marked in the layout section).
- The menu text still reads "Xbox LIVE Marketplace" (the "Xbox 360" text filter leaves it).
- The original's game-side fixes and enhancements (section a): none grafted yet.
- A `RENUT=OFF` PC build does not link: shared files call renderer-only code; the PC build is made with Renut on.
- The player's file is `lotr.toml` next to the NRO, and the NRO goes where the original's did (`sdmc:/switch/lotr/lotr.nro`,
  the game files read from `sdmc:/lotr`, the original's icon). The built-in defaults are still Katamari's
  (`app/katamari_switch_defaults.toml`), and so are the file names `katamari_switch*.toml`.
- The Switch NRO builds (deko3d only, no NVK, no Opus: `REX_SWITCH_OPUS=OFF`, LOTR has no Opus media) but does not run
  in Ryubing 1.3.3 as shipped: the base's guest memory maps its pages with `svcMapProcessCodeMemory` on the process
  handle, which that emulator refuses (`InvalidHandle`) for a homebrew started without a loader, and the app exits at
  6 s before its log opens. The base is tested on a patched Ryubing with firmware and keys (`docs/katamari-notes.md`);
  the copy here has neither. Its shared-font request (`menu_shared_fonts`) also needs firmware.

## Console test profile

`dist/switch/lotr/lotr_console_test.toml` is the player's `lotr.toml` with the base's diagnostics on, for one console
session that gives the frame rate and its causes: the 10 s report (frames per second by the wall clock, render thread
time, draws), the memory report every 10 s, the GPU profile by kind of work with its counters, the SDK's stack sampler
(with an empty `logs/rex/stacks_profile.flag`, which the package carries), the stall watchdog, the guest wait census and
the deko3d variant log (the console's own list for the shader cache). Emulator run 100 with the same keys reached the
level and wrote every report but the sampler's and the GPU times (the emulator has neither). The ELF and link map of the
build go with the logs, for `tools/profile_breakdown.py`.
