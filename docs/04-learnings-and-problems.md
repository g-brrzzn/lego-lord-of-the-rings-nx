# Learnings, mistakes and open problems (30 November 2026, runs 128-200, consoles 4-7, gameplay 1-2)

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
10. **Resolve copies ignored their exponent bias (gameplay 3-4, runs 207-208).** RB_COPY_DEST_INFO bits 16-21 scale every colour resolve by 2^bias (Xenia `resolve.xesli`). LOTR copies its 7e3 HDR scene (target bias +2) with +11 into k_16_16_16_16 and reads it as integers times 2^-13; the bloom chain (k_16_16_16_16 targets) is copied with -5 and read times 2^5. Without the bias: blobs (32 times too bright) and then, with the -32...32 range fixed alone, black (2,048 times too dark). Found by printing formats, biases and pixel values per resolve (`[POSTDBG]`), after two console rounds of guessing from pictures. Fix `LSWTCS_GLCOPYBIAS=0` off, `LSWTCS_GLRGBA16RANGE=0` off.
11. **LOTR never had TCS's measured settings.** TCS applies them through its player profile (`LSWTCS_ABCYCLE=6`, one state); LOTR's profiles set `ABCYCLE=0`. Gameplay 4 in-session A/B: `MPSHBIkwregdqn` x1.42 frames per second in the level (90 % interval 1.41-1.43). Now LOTR's default without ABCYCLE. The audio letters A X U N broke LOTR's audio in the emulator (run 202); L needs `LSWTCS_SPINREAL=1` from boot.

## Techniques that worked
- Diff the console log against the emulator log at the same point (job pushes, draw counts) before reading code: it points at the divergence.
- Per-function print hooks (`lotr_game_hooks.inc`), counters, and `addr2line -f -C -i -e <kept ELF>` on the crash offsets of the console's `crash.log`.
- This GDB has no Python: to see a generated function's locals, copy its generated text into the hooks file with one print added (run 137).
- Ask the game's own heap queries (`sub_8242CE98/CF40`) instead of guessing sizes (`[LOTRHEAP]`).
- Per-pass render-target measurements (`LSWTCS_GLDUMPAT`) on a capture frame; the console writes the same files.
- Census before cause: `[VFBOUNDS]` (indices x stride vs fetch size, one frame in 300) turned "garbled scene" into a number (99 % of draws over) and then into a test for each fix (0-2 %).
- For an emulated GPU side effect, keep a ring of what it wrote (address range, frame) and ask the census whether a bad buffer came from it.
- When a picture is wrong in a chain of passes, print the numbers each pass hands on (formats, biases, a few pixel values) instead of reading pictures: two console rounds went to guessing from pictures, one emulator run with `[POSTDBG]` settled it.
- Before porting a TCS mechanism, check how TCS turns it on (profiles), not only the code: LOTR ran without TCS's measured settings for its whole life.
- Stage console tests with `tools/stage_console.py` (hashes, kept ELF, test request) and a Portuguese `LEIA-ME.md`.

- **Per-thread "last function entered" with a stack walk** (`tools/gen_fn_counts.py`, `[LASTFN]`): every counted function stores its address, LR and r1 per scheduler id; the 10 s dump walks the guest back chain (saved LR at [prev sp - 8]). Found both run-170 deadlocks without a debugger (Ryubing's GDB stub crashed the run).
- `tools/ppcdis.py ADDR...` prints a generated function's PowerPC listing; `--callers ADDR` lists direct callers.

## Mistakes (so they are not repeated)
- "No ZPD packets in the stream" (runs 151-153) was measured before the game ever reached the level; a census only rules out what the run reached.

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

## Open problems
0. **Level performance (console, handheld):** gameplay 4: 131 ms per frame (7.6 frames/s) with the default state, CPU-bound (GPU ~57 ms); the walk's page hashing is the largest single item (57 % of the walk thread). Earlier: GPU 396 ms per frame (gameplay 1), 242-283 ms (gameplay 2, build 148, aligned merge on but rarely formed; build 149 adds gaps, not yet on the console). Stretched triangles from the dropped copies probably cost fill too (build 161, not measured); shadow passes 2.2 M vertices (122 ms); ~100 ns per vertex in the G-buffer pass.
0b. **Level picture (console):** geometry fixed by the GPU copies on the CPU (item 9, gameplay 3). Colour: k_16_16_16_16 targets -32...32 (build 162) and the resolve copy's exponent bias (build 165, item 10): the HDR scene was 2,048 times too dark. Seen right in the emulator's 320 columns (run 208); not yet on the console.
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
4. **Heap headroom:** 176 MB vs ~190-200 MB estimated; the console's `[LOTRHEAP]` minimum decides.
5. **"Skip (Y)" (answered in the emulator, run 167):** Y at poll 541 skips the intro cutscene ("Load Successful" follows). Not yet checked on the console.
6. **State word 0x83114BE4 stays 12** while the game runs on; 12 is also the value through the level in run 177, so it is a normal in-game state, not a stall (written by `sub_8274AEC0`).
7. XGTile low-pointer diagnostics (`[XGTILEBAD]`, skip off by default) and `[LOTRALLOCBAD]` are kept as diagnostics.
