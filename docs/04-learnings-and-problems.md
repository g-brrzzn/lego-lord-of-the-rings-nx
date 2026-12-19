# Learnings, mistakes and open problems (30 November 2026, runs 128-224, consoles 4-7, gameplay 1-5)

Short, evidence-qualified. Details and numbers are in `progress-log.md`.

## Where the game is
Emulator and console (handheld, build 114/115): boot, legal screen, intro cutscene ("Skip (Y)"), "Load Successful", level jobs `1_1Prologue_IntroA/B`, 6 load episodes, no crash for 421-562 s, game heap minimum free 32 MB (176 MB heap). The picture is black from ~144 s on with ~1044 draws per replay while the game keeps running (frame counter, dt ~48 ms, state word 12).
Emulator, build 140 (30 November 2026, run 177): intro cutscene with audio (or skipped with Y), "Load Successful", the level's opening cutscene with audio, then the level itself: 3,300-4,300 draws per replay, the camera moving, no hang for 227 s. Console gameplay 1 (build 142): the level is reached and played by the script; HUD correct (studs, tutorial prompt), 3D scene garbled, ~2 frames/s (GPU 396 ms per frame, 5.2 M vertices).

## What fixed things (each with its evidence)
1. **Static TLS block (PCR+0).** The game reads its current-thread descriptor as `[[r13]+4]`; the runtime left PCR+0 = 0, so every thread shared guest word 0x00000004. The one job-executor thread posted jobs for itself and polled for their result forever (Unload job, queue never empty, `ProcessResources` never pushed). Found by (a) comparing the console's job list with the emulator's (`ProcessResources` vs two `StreamingLevel::Unload`), (b) print hooks on AddRef / load / executor, (c) the triage session's static read. Fix: per-thread TLS block from the XEX TLS header (key 0x20104), `LSWTCS_LOTR_PCRTLS=0` off.
2. **Game heap size.** The game sizes its heaps from `MmQueryStatistics` (its first call said 425 MB; a real 360 gives ~190-200 MB). We gave 144 MB: free 24.7 MB at start, 4.4 MB after the intro, then `[GAMEOOM]`, the allocator returns 0, and the null buffer is used as a pointer (the "guest 0x00100000" crashes of runs 121/131/135 and console 5). Fix: physical blocks start at 0x84000000, `LSWTCS_VEXTRA` on, `LSWTCS_PHYSLO` read lazily: 176 MB, minimum free 32 MB.
3. **Emulator-only exits:** the slow-kickoff diagnostic called `nvioctlChannel_GetErrorInfo`, which Ryubing does not implement (it exits); now `LSWTCS_KICKERR=1` only.
4. **Console-only:** `mrs cntvct_el0` is forbidden at EL0 (console 1, `tools/passes/timebase_mftb.py`); a damaged `GAME.DAT` copy (console 3, fingerprint check at boot).

5. **XMA registers never reached the decoder (runs 159-162; two causes).** Symptom: total silence (`[AUDIO]` peak 0.0000), `[XMA] kicks=0 enabled=0 allocated=3`, and the cutscene camera frozen for 225 s while the game clock ran (`[CAMPROBE]`, `[LOTRSTATE]`).
   - (a) The game kicks/locks/clears XMA contexts with `stwbrx` stores to 0x7FEA1800+ (kick 0x650, lock 0x690, clear 0x6A0). XenonRecomp emits plain guest-memory stores (`PPC_MM_STORE_U32`); TCS's generated code calls `lswtcs_xma_mmio_store` at these sites. Pass `tools/passes/xma_mmio.py` (3 sites in `ppc_recomp.186.cpp`).
   - (b) `sub_82CAB9D0` reads the ContextArrayAddress register once and caches it; the decoder did not exist yet, so the cache was 0 and the game used `ctx_phys >> 6` as the hardware index (stores to 0x7FEA3348 = reg 0xCD2, which no handler matched; found by printing the unhandled stores). Hook: call `lswtcs_xma_boot()` before that read. Switch for both: `LSWTCS_LOTR_XMAMMIO=0`.
   - Result (run 162): kicks 108,795 in 240 s, first non-zero audio (peak 0.70), the cutscene camera moves (replays 552-852), then holds one frame (1,552 draws) and the audio goes silent again: next stall not yet explained.
   - Correction (run 166): the "voice update stops / cutscene frozen" of runs 159-165 was first the XMA bug; since build 126 the cutscene plays to its end (~75 s with audio: sound 47 s, voice update stops at t=69.75 s when the stream ends; camera moves until replay ~1430 then holds the last frame, 1,552 draws with the orange band and "Skip (Y)"). The remaining stall is after the cutscene (see open problems).
   - Mistake: `[XMACTX]` "out rise/fall" counts looked like unequal progress (321/574/623) but the valid bit is sampled every ~4 ms and fast toggles are missed; the decoder's own totals (blocks written around each Work()) were equal (13,968 / 13,968 / 13,949). Measure inside the operation, do not infer from sampled flags.
   - Method that found it: compare the TCS generated code at the same function (grep `xma_mmio_store` in the TCS output), then print what the handler receives instead of guessing the layout.

6. **Multi-stream XMA: the decoder left its stream at a packet with no frame start (runs 167-170).** Two (or three) contexts share one input buffer, each following its own packets by the header's skip count. After a frame split across packets 60 and 63, packet 63 has no frame start (offset 0x7FFF); Xenia's `GetNextPacketReadOffset` then went to the next *sequential* packet (64, the other stream's), the context gave up the buffer (`[XMASWAP] ctx 17 ... off 1048608(pkt 64)`), the other context stopped with a full output buffer, and the game (which refills only when both are done and mixes them together) deadlocked: music stopped, the cutscene clock (driven by the sound) stopped on its last frame, the game never left the cutscene. Fix: follow skip count + 1 in that scan (`source/LSWTCSRuntime/xma/xma_context_new.cc`, a copy of the TCS/Xenia file, `LSWTCS_LOTR_XMASKIPSCAN=0` off). Run 170: both contexts walk to the end of the file together, the second cutscene ends and the level loads.
7. **Occlusion queries never answered (runs 172-175).** In the level, the ring thread (sid 7) loops in `sub_8254DA88` on the query `GetData` (`sub_82D089E8`, type 9) until the GPU overwrites D3D's end marker 0xFFFFFEED in the 32-byte sample-count record. `EVENT_WRITE_ZPD` (0x5B) packets do come once the level runs (t~90 s); runs 151-153 never got that far, so "no ZPD packets" was true only for the menus. Fix: `LSWTCS_ZPDFAKE` default on, written as Xenia does (clear the record; on an end, Total_A = ZPass_A = 1000, little-endian). Probably also the cause of open problem 1 (the ~800 colour-off 16x16 point draws are the query proxies; unanswered queries leave objects culled): not verified on the console.
8. **Unwalked ring work behind a polled fence (run 176).** The ring is walked only from hooked D3D waits (fence, ring space, phase, swap); `GetData` reads the fence memory itself, so 3 kicked dwords (rptr 15815, CP_RB_WPTR 15818) holding the query's fence were never walked and sid 7 spun forever (main thread then waited on its critical section). Fix: in the `GetData` hook, when the answer is "not ready" and the ring has unwalked dwords, walk it and ask again (`LSWTCS_LOTR_QUERYWALK=0` off). Run 177: no hang.
9. **The level's GPU copies were dropped (runs 189-200).** The only memexport VS (ucode 91708C9DCC609E7F) is a GPU memory copy the game uses to move resources in its GPU heap (64 bytes per point, source = the shader's vertex fetch, destination = the memexport stream constant c0). The GL replay has no memexport and dropped the draw, so moved index and vertex buffers kept stale bytes: 91-99 % of the level's indexed draws read past their vertex buffers (`[VFBOUNDS]`), the likely cause of the garbled scene. Fix: run the copy on the CPU when the walk records the draw (`[MEMEXPCPU]`, `LSWTCS_LOTR_MEMEXPORTCPU=0` off). Run 200: over-reads 0-2 %. The picture is not yet seen on the console.
   - Mistakes on the way: compared the GL key (ucode hash xor modification) with the ucode hash (run 196); took the disassembly's `vf0` for register 0x4800 (runs 197-198; it was fetch slot 95, 0x48BE). Found by a ring of copy destinations (every bad buffer had been written by a copy) and a dump of the packets before the copy draw.
9b. **3D textures were refused, so cutscenes went black (build 251, 7 December 2026).** Some cutscenes' composite (PS 23948A51)
   grades the picture through a 64x32x16 volume LUT; the texture decoder copied from TCS returned 0 for every `k3D` fetch, the
   backend bound a zero dummy and the frame came out black except the subtitles. Found by comparing the pixel shaders of
   `[GLDRAWCAP]` captures, black against good frames: one composite PS differed, and its unit log said `dim2/2 ... DUMMY`. Fix:
   volumes decode (Xenia `Tiled3D`) into `GL_TEXTURE_3D` (`LSWTCS_TEX3D=0` off). Console check pending.
   - Mistakes on the way: the black cutscenes were taken for video (FMV), as in TCS; the `[CUTLOG]` hooks showed the FMV player
     opens only the load screen's movie. Look at what the black frame draws before guessing what it is.
10. **Resolve copies ignored their exponent bias (gameplay 3-4, runs 207-208).** RB_COPY_DEST_INFO bits 16-21 scale every colour resolve by 2^bias (Xenia `resolve.xesli`). LOTR copies its 7e3 HDR scene (target bias +2) with +11 into k_16_16_16_16 and reads it as integers times 2^-13; the bloom chain (k_16_16_16_16 targets) is copied with -5 and read times 2^5. Without the bias: blobs (32 times too bright) and then, with the -32...32 range fixed alone, black (2,048 times too dark). Found by printing formats, biases and pixel values per resolve (`[POSTDBG]`), after two console rounds of guessing from pictures. Fix `LSWTCS_GLCOPYBIAS=0` off, `LSWTCS_GLRGBA16RANGE=0` off.
11. **LOTR never had TCS's measured settings.** TCS applies them through its player profile (`LSWTCS_ABCYCLE=6`, one state); LOTR's profiles set `ABCYCLE=0`. Gameplay 4 in-session A/B: `MPSHBIkwregdqn` x1.42 frames per second in the level (90 % interval 1.41-1.43). Now LOTR's default without ABCYCLE. The audio letters A X U N broke LOTR's audio in the emulator (run 202); L needs `LSWTCS_SPINREAL=1` from boot.
12. **Every guest thread had thread id 0 (runs 209-224, gameplay 5's crash).** The sound heap filled in every run because XAudio never freed a voice. `DestroyVoice` (`sub_82CC5DF8`) does nothing when the caller's id (`GetCurrentThreadId` = `[[r13+256]+0x14C]`) is in XAudio's list of its own threads; with every id 0, every caller matched. The runtime zero-filled each PCR and never wrote an id. Fix: one id per thread at KTHREAD+0x14C and in `ExCreateThread`'s output (`LSWTCS_LOTR_THREADIDS=0` off). Run 224: XMA contexts 208 created / 192 released (before: 137 / 0), no `[GAMEOOM]`, sound heap peak 1,039 KB (before: full at 2,093 KB). **Console gameplay 6: confirmed** (`[GAMEOOM]` 0, 3,211 / 3,200, ~1.5 MB live over 687 s).
   - Found by a census of the game's own allocator (`[XMEMCENSUS]`, live blocks by caller), then the allocator chain (`sub_82C9D058` pools), then `[FNCOUNT]` (NuSound did destroy its sound objects, so the leak was below it), then a static read of `DestroyVoice`'s early exits.
   - Mistakes on the way: runs 209-216 concluded "the game never destroys a voice" from the XMA playback destroy hook alone (that hook sat below the early exit); runs 217-223 tried two XMA-end changes on that wrong reading. Count the layer above before blaming the layer below.
   - The same zero id also fed D3D's device-owner test and the C runtime's per-thread data. TCS's runtime creates PCRs the same way (not checked in TCS).
13. **A bounded wait lost the sound's credits (gameplay 6, runs 224-226).** XAudio's render-driver callback waits with no timeout for its next frame and submits only when that wait succeeds. Our `KeWaitForMultipleObjects` answers STATUS_TIMEOUT after 16 ms; each late frame cost the audio worker one of its 8 credits, and after 8 the sound stopped for good (gameplay 6 at 272 s, run 224 at 229 s). The leak got faster once item 12 made XAudio do its full work. Fix: wait without a limit at that call site (`LSWTCS_LOTR_XAWAITINF=0` off), and give a credit back when a callback submits nothing (`LSWTCS_XACREDIT=0` off). Run 226: sound to the end, 16+ waits past 16 ms (the longest 153 ms). Not yet on the console.
   - Found by: frames.log's played column stopping while the device's empty time kept growing, then `[LOTRWAIT]` (XAudio's thread alive), then the callback's listing (`tools/ppcdis.py`: where it returns without submitting).
   - The general rule: a guest wait with a NULL timeout is infinite on the 360; our cooperative policy bounds it, which is safe only when the caller loops.
14. **Black objects: a DXT1 texture taken for resolved data (gameplays 19-20, build 228).** `texture_source` (gl_rt.inc) counts the
   resolves starting inside a fetch's bytes at a row boundary as its parts, and sized a DXT1 fetch at 4 bytes a pixel: the 2 MB
   texture at 0D08E000 spanned 16 MB and the 1280x720 resolve at 0D604000 fell on its row 699, so it became a black composed
   target (rocks and fallen objects in the level, the Ring in the intro). A resolve writes only uncompressed formats: block-compressed
   fetches no longer take resolved data (`LSWTCS_TEXSRC_BC=1` = old). Found from the captures' `[GLDRAWCAP]` unit lists:
   `fmt18 ... RESOLVED` (recipe 35).
15. **A glGet on the frame's path drained Mesa's glthread queue (gameplay 21, build 230).** `clear_quad_issue` read the viewport,
   scissor and depth range back with glGetIntegerv / glGetFloatv at every clear quad (~12 a level frame). Under glthread a glGet
   cannot be queued: the render thread waits until the Mesa worker has executed everything before it. 65 % of the render thread's
   waits (~23 % of its samples) were `_mesa_glthread_finish` under `_mesa_marshal_GetIntegerv`, and the replay took 38-41 ms of
   wall at every scale. Fix: apply_state's shadow of those states (`LSWTCS_CLEARQUAD_GLGET=1` or letter `~` = old); 65,536 clear
   quads checked equal in the emulator. Console gain: gameplay 22. Found by the hwprof chains of the render thread's waits (recipe 36).
- **"Xbox 360" in the game's text (build 268):** LOTR's language table (UTF-8 CSV in GAME.DAT/GAME0.DAT) joins "Xbox" and "360"
  with U+00AC (C2 AC, the LEGO fonts' non-breaking space) in 38 of 39 lines; the TCS needle (plain space) caught one. With the
  ¬ forms: 39 of 39 patched (run 492). The game keeps loaded text in an internal form, so a memory scan finds nothing: scan the
  disc files for the bytes instead.

## Performance techniques measured on the console (handheld unless said; details in progress-log.md under each gameplay)

| Technique | Where | Console result |
|---|---|---|
| Guest threads beside the turn (states b, m) | kernel_stubs.cpp | +72.1 % frames/s (gameplay 9) |
| Free threads spread over cores (state 1) | platform_switch.cpp | +30.8 % (gameplay 12) |
| Handheld memory at 1600 MHz (state 7, apm 0x92220007) | platform_switch.cpp | +5.1 % (gameplay 14) |
| FZ off, generated flush toggles never write FPCR (`!`) | tools/passes/flush_mask.py | main-thread CPU -4.0 to -4.6 % (gameplay 21) |
| Scene at 3/4 a side (state 6) | gl_rt.inc | +3.8 to +7.6 % frames/s; all guest threads' ns per call -4.1 % (gameplay 22) |
| Clear quads read apply_state's shadow, no glGet (glGet made Mesa's glthread drain its queue) | gl_backend.cpp | render thread's replay -14 ms; frames/s unchanged, main-bound (gameplay 22) |
| Draw record zeroed over head and tail only (`&` old) + constant path: run packing, compares skipped where tokens never match (`=` old) | kernel_stubs.cpp, gl_bridge.cc, lsw_gpu_frame.h | sched 1 ~-10 %, sched 7 ~-6 % CPU, main's D3D-lock wait 2.9 -> 1.8 ms, frames/s +3.0 % together (gameplay 23) |
| Free main and render threads on core 3 too (state 4) | platform_switch.cpp | **loss** while main-bound: frames/s -1.7 % (shown), main CPU +1.6 %, lock wait -0.7 ms (gameplay 24); off |
| Free main thread's 1 ms guest sleeps at 100 us (`+`) | kernel_stubs.cpp | nothing: -1.0 % (gameplay 20), -0.2 % (gameplay 24), not shown; off |
| PGO trained in the emulator | build/switch-pgo3 | not separable on the console (TCS: main ~11 %); the retrain on current code (233p) left the main thread's CPU a replay unchanged across sessions (gameplay 24) |
| CPU clock 1224 / 1785 MHz (`<` / `>`, clkrst) | hw_monitor.cpp | built (234), not run: an overclock in handheld, undecided |
| Free XAudio thread on core 3 (`@`) and the glthread pipeline per state (`$`) | kernel_stubs.cpp, gl_backend.cpp | built (234), gameplay 25 |
| G-buffer tile copies handed over as one per target (`*`, region_finish) | gl_rt.inc, gl_backend.cpp | GPU -1.39 ms (shown, gameplay 25); default since 236 |
| CPU 1224 MHz in the default (`<`) | hw_monitor.cpp, gl_backend.cpp | default since 237 (chosen); gameplay 26: +14 % frames/s against 1020 at 3/4 (shown) |
| Crowd LOD, farclip, special draw distance x0.5 (`-` `/` `:`) | lotr_detail.inc | gameplay 26: no effect in the Prologue; open-world test (240p, caps 800/400, crowd x0.25): no effect on draws; the farclip is the far plane (the cap blacks out the sky); off |
| Alpha-tested textures +1/+2 mips (`[` `]`, smoother foliage) | gl_bridge.cc fill_fetch_derived | built (241), foliage test |
| Grass patch far clip x0.5/x0.25 (`{` `}`) | lotr_detail.inc (sub_8250A238) | built (241), foliage test |
| Free XAudio thread on core 3 (`@`) | kernel_stubs.cpp | render replay 40.5 -> 33.0 ms (shown, gameplay 25); default since 236 |
| CPU at 1785 / 1224 MHz (`>` / `<`) | hw_monitor.cpp | +11.3 % / +6.1 % frames/s at full scale (shown, gameplay 25); GPU-bound after; not default (overclock) |
| CPU at 1785 MHz in the open world (`>`) | hw_monitor.cpp | +27.5 % frames/s (17.1 -> 21.8 at ~5,930 draws, shown; console 245p-turn): every CPU chain shorter (swap 57.5 -> 45.0 ms); not default (handheld up to 1224) |
| plan_untile key memo (build 245, `` ` ``) | gl_backend.cpp | nothing: RP_PLAN 18.4 against 18.3 ms (console 245p); off by default from build 246 |
| glthread pipeline (`$`) in the open world | gl_backend.cpp | nothing (245p); Mesa's worker +7-8 ms CPU; off |
| Hand-over views keep their framebuffers (`;`, build 246) | gl_rt.inc | emulator: glGenFramebuffers 1 -> 0 a replay, the queue wait moves to FenceSync; with `$` no glthread finish left a replay (runs 433-434); console 246p-sync: `;` moves the wait to FenceSync (replay unchanged), `;$` -3 to -4 ms of replay and waits 5.3 -> 0.4 ms a replay, frames/s unchanged (the turn holds the frame); both off |
| Ring-level IBs walked off the turn on core 3 (`W`, `LSWTCS_WALKOFF_CORE=3`) | kernel_stubs.cpp | **loss**: -33 % frames/s (17.1 -> 11.4, shown; 245p-turn): the game waits for the walk anyway, the turn idles ~half the time, core moves cost (svcSetThreadCoreMask 6 % of sched 7); off (also lost in gameplay 11 and run 232) |

## Techniques that worked
- Diff the console log against the emulator log at the same point (job pushes, draw counts) before reading code: it points at the divergence.
- Per-function print hooks (`lotr_game_hooks.inc`), counters, and `addr2line -f -C -i -e <kept ELF>` on the crash offsets of the console's `crash.log`.
- This GDB has no Python: to see a generated function's locals, copy its generated text into the hooks file with one print added (run 137).
- Ask the game's own heap queries (`sub_8242CE98/CF40`) instead of guessing sizes (`[LOTRHEAP]`).
- Per-pass render-target measurements (`LSWTCS_GLDUMPAT`) on a capture frame; the console writes the same files.
- Census before cause: `[VFBOUNDS]` (indices x stride vs fetch size, one frame in 300) turned "garbled scene" into a number (99 % of draws over) and then into a test for each fix (0-2 %).
- For an emulated GPU side effect, keep a ring of what it wrote (address range, frame) and ask the census whether a bad buffer came from it.
- When a picture is wrong in a chain of passes, print the numbers each pass hands on (formats, biases, a few pixel values) instead of reading pictures: two console rounds went to guessing from pictures, one emulator run with `[POSTDBG]` settled it.
- For callers through function pointers in generated code, print the hook's `ctx.lr`: the generated code sets it before every call (indirect ones too); the native frame chain is useless (no frame pointer).
- Before porting a TCS mechanism, check how TCS turns it on (profiles), not only the code: LOTR ran without TCS's measured settings for its whole life.
- Stage console tests with `tools/stage_console.py` (hashes, kept ELF, test request) and a Portuguese `LEIA-ME.md`.

- **Per-thread "last function entered" with a stack walk** (`tools/gen_fn_counts.py`, `[LASTFN]`): every counted function stores its address, LR and r1 per scheduler id; the 10 s dump walks the guest back chain (saved LR at [prev sp - 8]). Found both run-170 deadlocks without a debugger (Ryubing's GDB stub crashed the run).
- `tools/ppcdis.py ADDR...` prints a generated function's PowerPC listing; `--callers ADDR` lists direct callers.

## Mistakes (so they are not repeated)
- A diagnostic left on for months (run 114's `[GLDIVERGE]`, 10.5 MB per capture frame) crashed console gameplay 6 on a nearly full host heap. Turn a diagnostic off once its question is answered, and keep capture-frame allocations small.
- `LSWTCS_VFBOUNDS_EVERY=1` in gameplay 11's console profile (a check of every indexed draw's indices, on the guest turn) cost ~23 ms
  of a 76-106 ms frame in every state; it showed only when hwprof put 90 % of `gpu_record_draw_impl` on its two lines. Before a
  console performance session, cost each diagnostic the profile turns on (hwprof_where on the last session, or an emulator
  `perf` A/B with and without it); the relative A/B survives, the absolute frame rate does not.
- The walk kept a vertex shader's address and read its bytes at each draw; the 360's IM_LOAD copies the microcode into the GPU
  when the command processor reaches it, and LOTR's D3D re-patches a VS slot (vfetch strides) as soon as the fence after that
  IM_LOAD passes, while later draws still run the copy. Draws that inherited the shader across a segment boundary ran another
  stream's stride (stretched triangles; runs 375-376: `LSWTCS_VSIMEM=1`, the IM_LOAD's copy, took the over-reads from 200 of
  6,032 frames to 0 of 6,000). Emulate a packet that copies as a copy taken when the walk reaches it.
- "No ZPD packets in the stream" (runs 151-153) was measured before the game ever reached the level; a census only rules out what the run reached.
- Build 214 turned the clear rectangles into `glClearBuffer` and expected "most of 2.2-3.5 ms" back. Gameplay 13 showed the clears
  inside the same `[GLGPU]` stamp still cost ~0.3 ms each (rects 4.0-4.2 ms): on this GPU a full-target clear is memory-bound,
  drawn or cleared. Before estimating a GPU gain, ask what the hardware does with the cheaper-looking call (TCS had already found no
  compression on this Mesa path); see recipe 22.

- Took `shot_*.png` with md5 `4b9f2b10...` for the legal screen; it is the black frame. Compare images by looking at them, not only by hash.
- Read the polled item of `sub_82B41588` from the queue head: the loop has already dequeued it (head was 0). Locals of generated code are not visible from a hook on the caller.
- Static initializers read environment variables before `env.txt` is loaded (`g_phys_bump = lsw_phys_lo()`): `LSWTCS_PHYSLO` was ignored until made lazy.
- Writing C strings with `\n` through a Bash heredoc or a Python script run from Bash silently broke four times (a real newline inside the string literal). Use the Edit tool, or `%c` with 10.
- Monitors that wait for `BUILD_DONE` can match a stale log; check the NRO time against the source time.
- Another session used the same `runN-buildM` folder name (run137): look at the folder list before creating one.
- Read only the last `[GLDUMPAT]` round (the PNGs are overwritten each round) and compared draw #N across frames. Draw indices differ per frame, and a dump of a narrow target (`rt_w=160`) shows a noise strip that is not real. First compare whole-frame draw mixes (counts by nrt/cmask/pitch) across rounds.
- Boot-time data check: the first FNV-1a basis constant was missing a digit. Copy constants from the reference implementation and test them on a known file before staging.
- `stage_console.py --set name=...` wrote a stray line into `env.txt`. Check the staged `env.txt` and the kept-ELF name before handing a test over.
- Took the first low-pointer crash for a timing problem; the `[GAMEOOM]` lines before it showed an exhausted heap (look at what is logged before a crash, not only at the crash).
- Built C1's timers under the function a GDB stack called "the per-frame tick" (sub_825070B8, run 31) without checking how much of
  the thread it covers: in the level it held ~30 % of the main thread's wall time, most of it waiting (runs 355-356). Before timing a
  subtree, get its share of the thread (the inclusive hwprof share, or the timers' "% of the window in the root"), then go up a level.
- Two Claude sessions ran Ryubing at once (4 December): they share one emulated card, env.txt, logs folder and save; the second
  run hung at boot and one run's collection can pick up the other's logs (docs/05). One emulator run at a time.
- A1's first scaled capture read went through a GPU blit and dumped Ryubing's stale 320-column crop (run 353); its CPU version
  read late under Mesa glthread (run 354). On this emulator, read render targets only with glReadPixels, twice after a glFinish.
- A1 mapped every guest edge through `sc_map` (nearest) except the viewport, scaled as floats and truncated: 320x180 passes drew
  157 of 158 storage rows at 7/8, and a black band reached the bottom of the picture at 7/8 and 5/8 (gameplay 18). The emulator
  check was at 3/4 only, where 180 maps exactly. One rounding function for every edge, and a picture check at each scale's edges.
- Docs/08 estimated ~25 frames/s once the GPU was ~31 ms; gameplay 18 gave ~21, because the main thread's frame is 48-52 ms of wall
  (its ~42 ms of CPU plus ~7 ms of waits). Budget a chain by its wall time a frame, not its CPU alone.
- Gameplay 18's hwprof put `free_report` at 6.9 % of the main thread inclusive; its chains showed guest code *under*
  `steady_clock::now`, stale return addresses picked up by the stack scan, and its self time was 0.15 %. Quote host helpers by
  self time; an inclusive share only when its callees make sense (recipe 31).
- Build 224's notes read emulator run 379 as "82811780's list walk is the cost; its timed callees stay small". 82811780 was at the
  timer tree's last level (depth 7 of `kDepth` 8), where nothing below is timed and "self" is inclusive; on the console's hwprof
  the walk's own code was ~1 % and the callee 828110C0 75 % (gameplay 19). Check a node's depth before calling its time its own
  (recipe 33).

- Build 227's notes called the black objects in gameplay 19's captures "likely black LEGO pieces, not a bug" from one picture.
  They were a texture bound wrong; the capture's own unit lists showed it (`RESOLVED` on a DXT1 fetch). Before calling odd pixels
  content, read the draw's texture units in `[GLDRAWCAP]` (recipe 35).
- Build 229 dropped state `^` after two noisy emulator composites against two clean ones (runs 388-390); build 230's runs 396-398
  were noisy without it. The emulator's composite is noisy in most `picture` runs even at `--warm 90` (5 of 7): judge a picture
  change in the emulator from the scene copy (`post_*`, a framebuffer read) or by an exact check, never from the composite alone.
- Gameplay 22's notes put the main thread's D3D-lock wait at ~6.6 ms a frame from hwprof's sample share (13.7 %); gameplay 23's
  `[CSWAIT]` measured 1.8-2.9 ms, and the span minus CPU left only ~4.4 ms for all waits. A blocked free thread is over-sampled:
  size waits by timers or span minus CPU (recipe 39).
- Build 231's `[CSWAIT]` divided by the running replay total (the argument `[THREADCPU]` turns into a window count itself), so its
  ms read ~20x small on the console; caught by comparing with the span minus CPU. Fixed for build 232.
- Run 399 passed `quick_test.py perf --states 1i375,1i375&`: the tool takes whole state strings, so both states ran without the
  base letters (the prepare memo off: no constant token ever matched; swap 123 ms). Pass the full `MPSHBIkwregdqnbmyz1i375...`.
- Build 231's `pbstat.py` went through a Bash heredoc and its `\n` in a C string became a line break (compile error), as CLAUDE.md
  warns; the fix went through Edit.
- Build 244 wrote bool flags into "PostEffect" instances at the offsets of the class's property descriptors, after a constructor
  hook and a vtable check: the game crashed before the level (run 427); without the writes it did not (run 428). The logged values
  were garbage, so the offsets did not describe those objects at that time, and a vtable word survives a free. Read a field's
  values first (log-only build) and write only where they make sense, or decide inside the code that reads the field.
- 242p's notes read `[CHAIN]`'s replay (47.5 of 55 ms) as the open world's frame path, and build 245 (plan_untile's key memo) and the
  `$` test were built on it. The same line said the render thread was idle at 60 of 60 posts, which (recipe 37) means the game side
  sets the frame; `[PARALLEL]` showed the guest turn held 95-98 %. Console 245p: neither letter moved frames/s. Before naming the
  limiting chain, read idle-at-post, the turn's held share and the main thread's lock wait together (recipe 47).
- Build 264's first form turned itself off whenever `stale_hooks()` was non-zero, and `LSWTCS_TEXTKEEP=1` (on in every console
  and test profile) makes it non-zero: the first 264p staged would have changed nothing on the console. Run 481 hid it, because
  the emulator gives the change nothing to do anyway. A change whose default path the emulator never takes gets a test mode
  that forces it (`LSWTCS_BODEFER=2`), and its log line must show it acting there before staging.
- 265p's request asked for lines added to `env.txt`; neither session had them (both logs list the plain 26 settings), so the
  core-3 test, the new-player sessions and the GPU bench were all lost. Stage whole env files per session
  (`sd/lotr/env-sessaoN.txt`, copied over `env.txt`) and check `[NX] env` lines first when the logs come back.
- 267p's request again lost its lines: the read-me asked to copy `env-teste.txt`, and the game reads only `env.txt`.
  Three sessions in a row answered no A/B question. Stage the test env as `sd/lotr/env.txt` itself (the plain one beside it as
  `env-normal.txt`) and say in the read-me that the file replaces the console's `env.txt`.
- `quick_test.py level` waited for 3,000 draws, a bar the Prologue no longer reaches with the default shadow skip: run 492 looked
  like a hang for 600 s while the game played. A test's "in the level" bar must follow the defaults (now 2,000).
- Build 268's pad layout "auto" reused TCS's menu probe whole; its "button prompts" rule (TCS's shop menus) fires in LOTR's play HUD,
  so the face buttons flipped every 1-2 s in story levels. Run 491 checked the switching only in the title menus and the Prologue,
  which shows no prompts. A probe carried over from TCS needs a check in the place it could misfire (a story level's HUD) first.
- Build 270: the emulator ELF was copied to one name (`build270a-emu.elf`) after each rebuild, so the ELFs of runs 497-500
  (two earlier builds) were overwritten, run 497's unexplained hang among them. Copy each build's ELF to its own name
  (a, b, c) before running it.
- Build 270: a Python edit run from a Bash heredoc lost its `\n` again (the fifth time); the script failed its own assert
  and wrote nothing. Edits with backslashes go through Write/Edit, as CLAUDE.md says.
- A test switch read with `env_on` takes only "1": a new value (`LSWTCS_NEWPLAYER=2`) needs its own parse, or the run
  silently uses the default (run 500 read the real caches).
- Build 272: the sixth heredoc slip (`[BOOTAB]`'s printf got a real newline; caught by reading the line back before the build).
  A Python script that inserts C code goes into a file through Write, then runs; never inline in Bash.
- A setting read through a cached static in a function that the file-system wrap calls is cached on the first file call,
  which is the read of env.txt itself (build 272a's `LSWTCS_SDIO` stayed off): settings for always-called hooks are set
  after `load_env_file` (`lsw_sdio_env_ready`).
- A ranked idea in the handoff said "never tried in LOTR" for `LSWTCS_GLPIPE` after 245p had measured it (state `$`, no gain);
  it was proposed again. Before proposing an idea, grep the progress log for its switch and its letter.
- Build 272's BOOTAB path for Mesa's cache returned on a file hit before the migration, and the migration was limited to launch 1,
  so Mesa's entries never reached their pack on the console. The emulator could not show it: its pack was already full. When a
  test changes which branch runs, test that branch from an empty starting state (move the pack away first, as run 517 did).
- Our own debug log is not free on the console: ~1 MB a minute in ~1 KB writes kept the card busy 16-35 s a minute (272p).
- Captures write hundreds of MB and fall in whichever A/B phase is on; 273p's win shrank to "not shown" once those minutes
  were left out. Tools comparing card or stall phases must drop capture minutes (`sdio_report.py` does now); the request says to
  space captures in such sessions.
- A capture taken after a one-frame glitch cannot show it: use the frame history (`LSWTCS_GLHISTORY`).
- Ryubing 1.3.3 stops on any C++ exception the program throws (19 December 2026, 0.2.1 NRO): devkitA64's GCC 16.1 unwinder
  checks for the guarded control stack with `chkfeat x16`, which the emulator answers as "on", then reads `gcspr_el0`, which
  it does not know ("Unknown MRS 0xD53B2521" in `_Unwind_RaiseException_Phase2`). On the console's A57 `chkfeat` is a hint
  that changes nothing, so the read is skipped. Here a test `lotr.toml` with a key twice made the toml parser throw; the run
  ended 15 s in with no game log. An emulator stop in `_Unwind_*` means "something threw": look for the throw (a broken toml
  first), not for a console bug.
- The Claude app's browser pane cannot start a module worker from inside a module worker (19 December 2026: "error
  undefined", the script never requested), so the web installer fails there at its GLSL step; Edge 159 (headless) runs
  the same page. Test the installer in Edge or Chrome, not in that pane.
- The installer's first variant list read 9 of the 103 logs that name variants compiled in play: an emulator walk on its
  card compiled 313 in play, 60 of them with a draw waiting (5 s). With all the logs (53,479 variants) the same walk
  compiled 11, none waited. Feed the list every console and emulator log (`grep -rl "run-time variant"`).

## Open problems
0a. **Page hashing replaced by write marks (build 189, state `b`, emulator only so far):** guest stores clear a per-page byte
   (`tools/passes/dirty_pages.py`, stack stores excepted), native writers clear it in `lsw_guest::WriteScope`, so the walk hashes
   only written pages. Emulator runs 243-244: 0 misses with every clean page verified; guest CPU per replay -6.8 % (88.3 -> 82.3
   ms), pages hashed per frame -88 %. Console A/B next; then `b` replaces `H` in the default state if it measures better.
   Lesson: the walk's cost was mostly re-reading memory that had not changed; ask "who wrote it?" before "did it change?".
   Build 193: with the marks, a vertex range whose pages are all clean returns at once (`memchr`); heavy frames' walk 42 -> 17 ms
   (run 256). Second lesson: after removing the hashes, the loop that skipped them was the cost; measure again after each cut.
0e. **Guest threads in parallel, stage 1 (build 190, state `m`, emulator only so far):** the XAudio thread runs beside the turn on
   core 2. Run 248: +16 % replays per 10 s window, no crash. Before moving a thread, take its kernel-call census
   (`LSWTCS_IMPCOUNT=1`, per scheduler id): XAudio needed 4 stub kinds made safe; anything rarer borrows the turn (0.9 a second).
   Stage 2 (build 191, state `y`): the main thread too, on core 2 at 0x3B. Run 251: +48 % replays per window over `bm`, no crash.
   Making ~20 simple stubs FREE (no-ops, thread-local, own mutex) cut its turn borrows from 234 to ~30 a second (GPU walks).
   Next: the render worker (sched 7) and walk thread (sched 1) touch the GPU path (one walker at a time under a lock first).
   x86 hides ARM ordering faults: the console decides.
0f. **Stack accesses without the address fold (build 194, `tools/passes/stack_fast.py`, `LSW_STACK_FAST`, emulator only so far):**
   the fold (`(int32_t)x < 0 ? x & 0x9FFFFFFF : x`) was ~1/6 of the guest code's instructions; it is the identity below
   0xA0000000, so with every guest stack there (the runtime hands out folded stack pointers) an `r1 + N` access is one load or
   store off a register holding base + sp. Guest code 11.03 -> 10.22 M instructions (-7.4 %), NRO -3.3 MB. Checked build
   (`LSW_STACK_FAST=2`, run 258): 0 accesses out of range. Emulator ns per guest call -1.8 % (suggestive). **The fold's select is
   a branch in GCC's profile CFG:** with the pass on, a PGO profile trained before it misses nearly every function, so PGO builds
   keep `LSW_STACK_FAST=0` (build/switch-pgo) until a training session on a stack-fast build.
   Build 195 adds `tools/passes/base_fold.py` (`LSW_BASE_FOLD`): `reg + N` sites fold the register, then add N, so the fields
   of one pointer share a fold; exact unless pointer and field straddle 0xA0000000/0xC0000000 (phys blocks now keep 64 KB
   from 0xA0000000). Guest code 10.22 -> 9.83 M (-10.9 % against build 193); checked build (run 261): 0 `[FOLDBAD]`. Emulator
   ns per guest call -2.1 % against 194 (runs 262-263), -3.0 % against 193 (suggestive). Console sample PCs (gameplay 6):
   guest-memory loads are 26 % of the guest code's samples, function entry and exit 19 %.
   Build 196 adds `tools/passes/quantum_tramp.py` (`LSW_QUANTUM_TRAMP`): the prologue's quantum call goes through an asm
   trampoline that saves every register, so GCC sees no call: frame records 61,159 -> 50,300 functions. Its CFG is unchanged
   (same cfg_checksum), so it may go into PGO builds. **PGO and line shifts:** the passes insert lines, so every function's
   lineno_checksum changes; GCC then only warns ("source locations ... have changed") and keeps the counts. A probe of one
   PGO unit with `LSW_STACK_FAST=0 LSW_BASE_FOLD=0` against p2: 1,280 functions, 0 CFG mismatches, 0 missing profiles.
0g. **Guest threads in parallel, console (gameplay 9, build 197, handheld, level):** bm +72.1 % frames/s against the old default
   (90 %: +66.7 to +77.5), b +14.5 %; bmy -10.4 % against bm (the free main thread overloads core 2 beside free XAudio and Mesa).
   b and m are the default from build 198. With bm the free play had 1 stutter in ~100 s (default state: 24); the stutters left are
   level entry and streaming, where the loaders' decompression (sub_8244AAE0, sub_8245D688) holds the turn. State j (job workers
   free) stalled the emulator (run 274: sched 11 kept the turn for seconds); open. State z (free main on core 1) works in the
   emulator; console next.
0. **Level performance (console, handheld):** gameplay 6: 7.9 frames/s (dt p50 123-148 ms). It is bound by the guest turn: ~150 ms of guest CPU per frame, run one thread at a time (main 48, worker 36, ring walk 28, worker 21, XAudio 13 ms); `[PARALLEL]` turn held 98-100 %, 3+ threads waiting 59-66 %. The walk's turn is 55 % shared-memory page hashing (`XXH3` 40.5 %, `gpu_shm_track` 14.8 %). Gameplay 4: 131 ms per frame (7.6 frames/s) with the default state, CPU-bound (GPU ~57 ms); the walk's page hashing is the largest single item (57 % of the walk thread). Earlier: GPU 396 ms per frame (gameplay 1), 242-283 ms (gameplay 2, build 148, aligned merge on but rarely formed; build 149 adds gaps, not yet on the console). Stretched triangles from the dropped copies probably cost fill too (build 161, not measured); shadow passes 2.2 M vertices (122 ms); ~100 ns per vertex in the G-buffer pass.
0c. **Sound:** the heap is fixed (item 12, confirmed on the console). The sound stopping for good is fixed in the emulator (item 13, build 181); the console confirms it next. The 0x3F800000 crash did not come back in gameplay 6's 687 s.
0d. **Host heap near full:** 2.83-2.86 of 3.09 GB in use in the level (gameplay 6), ~230 MB free; a capture takes ~140 MB for a moment. Not a leak (a plateau from replay 3150), but little headroom: what fills 2.4 GB of newlib big blocks is not yet broken down. Runs 424-426 (build 243b leak test): memory of deleted GL programs is reused by rpmalloc (a fresh compile after the deletes nets ~0.5 MB instead of ~3.3 MB), so newlib's "in use" not falling after evictions is rpmalloc's accounting, not a full leak; ~0.5 MB per fresh program stays (holder unknown).
0b. **Level picture (console):** visible since build 165 (gameplay 5); a grey band between sky and ground and blur at times remain. Lead (gameplay 6, run 227): the composite blends the sharp scene with a blurred copy by the HDR scene's alpha. That target is 7e3 on the 360 (RGB 0...31.875, 2-bit alpha 0...1), but RGBA16F here, unclamped; the emulator saw alpha < 0, > 4 and NaN. State `a` (build 183) clamps it as the 360 does: console A/B next (gameplay 7, with `[POSTALPHA]` and the composite dumps). Gameplay 7 (console): the scene's alpha is out of 0...1 in ~14 % of the screen, rows ~80-240 (sky and band), but the toggle came after the last capture, so no A/B. The band is already in `1B9B267C`'s output, and its **blur factor reads the 640x360 copy's alpha, which `63ADE09F` derives from depth** (sat(depth k + b)), not the scene's alpha: the clamp may not touch it. Gameplay 8: the script toggles `a` itself; `[POSTCONST]` and the `post_*` pictures of the scene and the copies decide between the scene and the depth chain. **Found (emulator runs 238-242):** the band is the distant-mist ring drawn over the scene, because the game restores its depth into EDRAM by drawing it as colour at the depth's own base, which our separate host textures miss. `LSWTCS_GLDEPTHRESTORE=1` fixes the band (run 242) but then the depth of field blurs everything (second fault, lead: the 10x5 texture 0E56F000 read from guest memory); off by default until that is understood. **Build 210 (runs 305-311):** without the restore, the far blur (PS 5E91DF66, LEQUAL at 0.9598) is tested against a depth that holds only the clear and the sky, so it blurs the whole picture: the general softness (console capture 5182: sharpness 330 -> 14 at that pass). Run 242's verdict came from an emulator picture run, whose depth read-backs have mixed-up bytes (run 311), so it does not count; the 10x5 texture only feeds colour. State `i` turns the restore on; gameplay 11's toggle compares it on the console. **Gameplay 11 (console, build 211p):** the same on the console: after 5E91DF66 the sharpness falls x1/18 in all five level captures, and the depth under it is the clear plus a few particles while the scene's depth (base 1536) reads right. `i` was not tried (the toggle was never pressed); gameplay 12 has it in the automatic cycle.
2a. **The emulator can now show post-processed pictures:** `LSWTCS_GLRESOLVECPU=N` (resolves through the CPU from replay N); the composite's output is right, the final shot is still cropped. **Build 214:** the composite's noise of runs 305-323 came from the game's clear rectangles drawn as geometry: with them as GL clears (`LSWTCS_GLCLEARQUAD`, default) run 328's composite is a clean scene (sharpness 622); the same build with `=0` (run 329) is noise again (201). One pair, but it matches the on/off switch; the console's pictures never had the noise. geometry fixed by the GPU copies on the CPU (item 9, gameplay 3). Colour: k_16_16_16_16 targets -32...32 (build 162) and the resolve copy's exponent bias (build 165, item 10): the HDR scene was 2,048 times too dark. Seen right in the emulator's 320 columns (run 208); not yet on the console.
1. **Black picture from ~144 s (console and emulator): the level's geometry is not drawn.** Console 7b had four `[GLDUMPAT]` rounds.
   - Rounds 1-2 (replays ~840 and ~1560, the intro cutscene) had pictures. Each frame had 1,158 MRT (nrt=3) draws and 1,910 plain draws, and draw #1000 had 200-326 k lit px. The composite chain therefore works.
   - From replay 2400 to the end (6840) every frame is the same: 1001-1005 draws, 109 plain, 18-22 MRT. Loading had finished: the resource queue was empty from frame ~2760.
   - So the G-buffer is nearly empty; no pass is lost after drawing.
   - Occlusion queries ruled out (builds 116-118, emulator).
     - The packet stream has no `EVENT_WRITE_ZPD` (0x5B) and no ZPASS/VIZQUERY events.
     - The ~800 colour-off 16x16 point draws (VS `CF3046249BD855C7`) come every frame, even on the legal screen.
   - The emulator reaches the same constant frame.
   - Next: the camera constants of the MRT draws (black vs cutscene), the scene's per-frame object count, and the pad input.
   - Other candidates: camera or visibility state (state word 12), and the dropped memexport VS.
   - The emulator's resolve copies are also cropped at x=319 (problem 2).
2. **Emulator resolve/sampling crop** (texture-side reads of render targets see 320 px, runs 105-120); the console does not show it. Emulator cannot judge final pictures until understood.
3. **Rare `nouveau_bo_del` crash with a NULL device** (console 7, 11 s, not repeated in console 7b): a buffer released twice; suspect the texture-storage pool's last-reference path (`LSWTCS_BOPOOL=0` off).
   **Build 202: the pool is off by default** (`LSWTCS_BOPOOL=1` on). With guest threads off the turn during a load (states j, x) the same double free (`nouveau_bo_del` <- `pushbuf_flush` <- `arena_fence`) came in 3 of 4 emulator runs with the pool and 0 of 3 without (runs 282-289). The race itself is not located.
   Seen again without the pool: emulator run 308 (default states, ~20 s) and **console gameplay 14 session 1** (217p, handheld,
   131 s, the level loading, 12 replays after a switch to state 14; same stack through `arena_fence`). Sightings so far: 2 of ~15
   console sessions.
   **Located (4 December 2026, runs 342-348, `LSWTCS_BOSTALE`):** the BO is Mesa's old shader code segment. `nvc0_draw_vbo`
   lists `screen->text` in the 3D bufctx's TEXT bin (no reference) before validating; a program upload there that finds the
   segment full makes `nvc0_screen_resize_text_area` replace it, leaving the pushbuf the old one's last reference; a submit before
   that validation ends deletes it, the validation's `nouveau_pushbuf_validate` takes the stale TEXT entry (refcnt 0 -> 1 on the
   freed block), and the next submit deletes it again. A forced submit at that point crashes 3 of 3 runs (both signatures seen:
   the console's NULL device, and runs 284/289's `free(map_addr)`); holding the old segment (`LSWTCS_TEXTKEEP=1`, off by
   default) removes it (0 of 3 forced windows). Fix: Mesa should refresh the TEXT bins after a resize (a TCS-side Mesa edit), or
   the runtime keeps `LSWTCS_TEXTKEEP` on once the console agrees.
4. **Heap headroom:** 176 MB vs ~190-200 MB estimated; the console's `[LOTRHEAP]` minimum decides.
5. **"Skip (Y)" (answered in the emulator, run 167):** Y at poll 541 skips the intro cutscene ("Load Successful" follows). Not yet checked on the console.
6. **State word 0x83114BE4 stays 12** while the game runs on; 12 is also the value through the level in run 177, so it is a normal in-game state, not a stall (written by `sub_8274AEC0`).
7. ~~The 7e3 HDR target as R11F_G11F_B10F breaks the composite~~ (build 229, state `^`): **not shown.** Runs 388 and 390 (with `^`) were noisy and 387, 389 clean, but build 230's runs 396-398 were noisy without `^` too (5 noisy of 7 at `--warm 90`): the emulator's composite noise (problem 2). The console judges `^` (gameplay 22).
8. **GPU submits stuck in nvservices (console 265p, 8 December; 268p: they follow our SD writes; handheld only so far: 0 in LOTR's two docked sessions, 237p, and 0 of 3 docked in TCS):** `nvGpuChannelKickoff` blocked 0.5-15 s in the ioctl's svc
   (50 times, 39.6 s in a 12-minute session), mostly in loads and boot, the GPU idle; 269p: in play, small-file test writes came with ~5 s stuck a minute against ~1.5 s without (one round each). Build 270 packs the shader caches (`LSWTCS_SDPACK`); console 270p's A/B (handheld, a new player): stuck submits 0.59 s a phase with the packs against 4.29 s with files (B - A +3.70 s, 90 % +2.44 .. +4.95; outside loads 0.02 against 3.57 s), on by default from build 271. What remains: loads, and the boot with old cache files (269p: 51.5 s; 270p's empty caches: 0 in the first two minutes), which build 271's `LSWTCS_SDPACK_MIGRATE` addresses; the largest beside the loading-screen
   prebuild and a busy guest worker. Cause not shown (core 3 contention, or nvservices' own work). Tests staged: `LSWTCS_CORE3AB`,
   `LSWTCS_GLLOADHELP=0`.
10. **The game stopped presenting once in the emulator (run 497, build 270a, 9 December):** ~150 s in, right after new
   shaders with a button press in the level; audio on, the main guest thread running; the shader packs idle. Not seen
   in 9 runs after, nor in console 270p (13.7 min with the packs, A/B) or runs 507-510. If it recurs: `emu_run.py --gdb-at S` for the threads.
9. **Guest heap free list corrupted (console 265p session 1, 235 s):** the game's free (`sub_82431948` -> `sub_8242CA80`) met a
   garbage link in the main heap. Writer unknown. A second case of corrupted game data in run 493 (emulator, build 268,
   92 s): a garbage name pointer in a resource's hash table (`sub_8249A1D8` -> `sub_8242D760`), same update chain.
7. XGTile low-pointer diagnostics (`[XGTILEBAD]`, skip off by default) and `[LOTRALLOCBAD]` are kept as diagnostics.

## Open problem (7 December 2026): the host heap fills in long sessions

Linked GL programs keep ~495 KB each ([HEAPGL] "heap kept per link"); the open world brings ~1750 programs (~870 MB) and the heap (3090 MB) runs out after ~23 min docked: std::bad_alloc in the ring walk -> abort. GLPROGLIST's boot preload makes it come sooner. Not fixed: needs program eviction under memory pressure or a smaller per-program footprint. Shader compile waits are also the largest stutter (play session 1: 161 s of program hold in 23 min). Build 238: idle programs evicted below 400 MB free (evict_programs, LSWTCS_GLEVICTMB/LSWTCS_GLEVICTIDLE); emulator-forced eviction clean, console unverified. Open-world test (240p, 7 December): eviction deleted 2395 programs but heap free did not rise (796 -> 186 MB, then a plateau; free unchanged right after a 256-program check); the 495 KB per link was total growth divided by links, not a per-program cost; ~700 programs recompiled. What fills the heap is open: [HEAPGL] big blocks grew 1630 -> 2367 MB.

- **Bulk SD card work in the background can hang the console (build 262p, 8 December 2026):** copying thousands of small cache
  files from a low-priority thread while the game booted ended twice in a black screen with HOME dead (power button held 20 s);
  the emulator copied the same kind of folder in 25 s without trouble. Most likely cause, not proven. Do bulk file work only where
  a wait is expected, and try it on the console in a short session first.
