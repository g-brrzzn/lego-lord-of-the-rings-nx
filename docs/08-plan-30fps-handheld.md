# Plan: 30 frames/s, stable, in handheld (written 4 December 2026, after gameplay 16)

The maintainer's goal: **at least 30 frames/s, stable, in handheld**, with the GPU at no more than 460.8 MHz (memory 1600 MHz, state 7).
Stable means every frame within 33.3 ms in the heavy scenes, paced by a 30 frames/s lock (`LSWTCS_FPS_CAP=30`; the port's
limiter defaults to 60). So each serial chain below needs a median of ~28 ms, leaving room for spikes.

## The open world (console 245p, 7 December 2026, handheld, still views at 8,483 / 8,907 / 11,160 recorded draws)

| Chain | ms a frame at 8,483 draws (73 ms frame, 13.6 frames/s) | Note |
|---|---|---|
| **The guest turn: sched 7 39.4 + sched 1 26.3** | **~66 of 73; held 95-98 %** (`[PARALLEL]`) | the wall; ~39 ms of it our walk and record, ~27 the game's submission |
| Main thread (free) | 30.3 CPU + 39.7 waiting on the D3D lock (held by sched 7) | waits for the turn's render job |
| Render thread replay | 66 wall, 51.6 CPU; idle at every post | ~7 ms of slack; plan 18.4 ms |
| GPU draws..present | 45.7, idle gap 30.3 | not the limit |
| Mesa's worker | 33 CPU | core 2 |

30 frames/s there needs the turn and the render replay both under ~30 ms (-55 %). Letters on the render thread alone (key memo,
`$`) moved nothing (progress log "Console test 245p analysed").

**245p-turn (lighter spot, ~5,930 draws, 57.5 ms frame, 17.1 frames/s):** turn 50.7 ms (sched 7 33.1 + sched 1 17.6), render
replay 50.5 (35.6 CPU, ~15 ms waiting for Mesa's glthread: queue full and finishes), main 34.3 CPU + 19.4 lock wait. `W` (the walk
off the turn on core 3) lost 33 %: the game waits for the walk wherever it runs, so only less walk work helps. The CPU at 1785 MHz
gave +27.5 % (21.8 frames/s; the maintainer keeps handheld at 1224 unless the player chooses). Route: the three chains together, each
-35 to -40 %: (1) glthread finishes and Mesa's worker (census first; E6 deko3d removes both), (2) walk and record per draw (B1),
(3) main thread (E1).

**Runs 431-434 (emulator census of glthread finishes):** per replay one glGenFramebuffers (a hand-over view's framebuffer remade,
fixed by letter `;`), two FenceSync and two ClientWaitSync (arena and GPU-queue cap), one arena map; the first of them waits for
Mesa's whole queue. `;$` leaves none (2.6 -> ~0.15 ms waited a replay in the emulator). Console test 246p-sync measures what that
takes off the render replay (frames/s should not move while the turn and main tie with it); the queue-full waits remain.

**246p-sync (console):** `;$` -3 to -4 ms of render replay, frames/s unchanged. At ~9,800 recorded draws the turn is 75 ms (game
code ~29, our walk / record / prepare ~46), render 56 CPU + Mesa 36, main 39: 30 frames/s there needs every chain -40 to -56 %.
The maintainer (7 December): a higher clock is acceptable only if it reaches 30. Test 247p-clocks measures CPU 1785 and GPU 768 (the
docked clocks) in a level, where the Prologue was at 24.98 frames/s with the main thread's span 38.7 ms and the GPU 30.1 ms.

**Build 248 (fewer draws, every chain at once):** the frame's GL draws by pass kind (`tools/glpass_kinds.py`): open world shadow
cascades 36 %, depth pre-pass 17 %, G-buffer 25 %, a 512x512 scene render with mips 17 %; the Prologue level shadows 54 %.
Letters `"` (every cascade skipped at record) and `\` (all but the nearest) price the shadows on our side; test 248p-shadows
(replaces 247p-clocks, keeps `>` and `>'`) measures them in the open world and a level. If the price is large, the next step is
cutting cascades through the game's own settings (NuLightDescNextGen; the renderer's instance not found yet), which also saves the
game's code and our walk for those draws; then the 512x512 render.

**248p and build 249 (no shadows by default):** in the open world `"` gave +12.1 % (16.62 -> 18.63 frames/s, shown): render replay
-9.7 ms, Mesa -6.8, GPU -6.3, sched 7 -5.2, sched 1 unchanged (the walk still parses the cascades); the turn (46.4 ms) still holds
the frame. `>` +27.7 %, `>'` the same (GPU 768 gives nothing here), best `>'\` 22.9: no state reaches 30 in the open world. The maintainer
prefers no shadows, so `"` is the default from build 249. The game-side cut (the light descs' cascade count) did not stop the
cascades (run 439; that count is only for dynamic cascades, off in every desc). Next: `|` skips the open world's 512x512 render
(~538 draws, ~24 % of what remains; test 249p-reflect), and a story level is measured with and without shadows (none in 248p).
Remaining route in the open world: the walk's parse of skipped draws (sched 1, 18 ms) and the game's own code (~29 ms of the turn).

## Where each chain stands now (gameplay 24, 233p, handheld, full scale, still view after the script: 21.2 frames/s, 45 ms)

| Chain | Now, ms a frame | Target | Route | Source |
|---|---|---|---|---|
| GPU (draws..present) | 42-45 (`gpu_load` 76-97 %) | <= 31 | 3/4 scale measured 30.6 (gameplay 18; the maintainer's picture call), A3, resolves | `[GLGPU]`, `[GLSPAN]`, `[CLOCK]` |
| Main thread's CPU (span 43) | 39-40 | <= 31 | flat profile (top function 2.4 %): CPU clock `<` 1224 (~33) / `>` 1785 (~23), codegen | `[THREADCPU]`, `tools/hwprof_classes.py` |
| Render thread: replay wall + present | 38 + 2.7 | <= 31 | `fence` 9.3 = waiting for Mesa's worker (core 2, preempted by XAudio 14.6 at 0x2B): `@`, `$` | `[GLPROF]`, `[CHAIN]` |
| The turn: sched 7 22.5 + sched 1 10.6 | ~33 | <= 31 | clock; B items | `[THREADCPU]` |
| CPU in total | ~129 in 45 ms | ~120 in 33 ms (4 cores) | clock; the fourth core | `[THREADCPU]` |

- **Three chains sit at 43-45 ms together** (GPU, main, render), so no single cut shows in frames/s; measure each on its own
  metric. At 1020 MHz the main thread would need -25 % of a flat guest-code profile (67 % guest code: loads 61 %, stores 24 % of
  its leaf instructions; ctx-based loads/stores ~23 %, entry code 17 %): not in reach by codegen alone.
- **Build 234 (gameplay 25):** `<` / `>` the CPU at 1224 / 1785 MHz (clkrst; off by default, an overclock in handheld: the maintainer's
  call); `@` the free XAudio thread on core 3 (4-core forwarder) so Mesa's worker has core 2; `$` the glthread pipeline per
  state (`LSWTCS_GLPIPE`; one frame more of latency).

## Where each chain stood (gameplay 16, 221p, handheld, level, still view, state 1i375: ~20 frames/s, ~49 ms a frame)

| Chain (runs in parallel with the others) | Now, ms a frame | Target | Gap | Source |
|---|---|---|---|---|
| GPU work (draws..present) | 44.0 | <= 28 | **-16** | `[GLSPAN]` |
| Main thread's CPU (free guest thread) | 38.1 | <= 28 | **-10** | `[THREADCPU]` |
| The turn: sched 7 25.6 + sched 1 13.1 + others ~1 (one at a time) | ~40 | <= 28 | **-12** | `[THREADCPU]` |
| Render thread's CPU (+ mesa_worker 15.3 on its own core) | 25.9 | <= 28 | ~0, watch | `[THREADCPU]` |
| XAudio guest thread (free) | 11.9 | <= 28 | none | `[THREADCPU]` |

- All three of GPU, main and turn must fall about a quarter to a third. Fixing one alone moves the limit to the next: none of
  them alone gets past ~25 frames/s.
- CPU in total: ~131 ms per frame now (2.7 cores busy); at 30 frames/s even after the cuts ~110 ms in 33 ms = 3.3 cores. **30
  frames/s needs the fourth core** (the 4-core forwarder, mask 0xF) and a placement that uses it.
- The still view is not the worst case. The plan's yardstick adds a played stretch (the scripted walk and a fight) and reports
  the share of frames over 33.3 ms, not only frames/s.
- The main thread's ~8.7 ms a frame wait on the game's D3D lock is VdSwap's one-frame-in-flight hold (recipe 27): it shrinks by
  itself when the GPU gets faster. Not a target.

## A. GPU: -16 ms

**A1. Static internal resolution for the 3D scene (first, largest).** A scale `s` (A/B state + `LSWTCS_RESSCALE=0.70..1.0`) applied
to every EDRAM render target, viewport, scissor, resolve rectangle and resolve texture, the depth restore and the tile stitch
(rows 512/208 become 512s/208s), presented scaled up to 1280x720.
- Expected (gameplay 15's GPU bench: ~30 of the 44 ms scale with pixels: pixel shaders ~20, resolve copies ~7.5, part of the
  textures; ~14 ms do not: vertices ~9.4 and the rest): 90 % (1152x648) ~38 ms; 85 % (1088x612) ~36; **80 % (1024x576) ~33; 75 %
  (960x540) ~31; 70 % (896x504) ~29.** Estimates, not measured.
- Risks: shaders that fetch by texel (not normalised) coordinates, half-texel offsets taken from the game's own constants
  (1/1280: a slight blur or shift), the HUD drawn into the scaled target (softer HUD; a later step can draw the last target at
  native size), the restore and stitch arithmetic, resolve textures' declared sizes.
- The maintainer picks the lowest acceptable picture from console captures at each scale.
- **Built (223, progress log "Build 223"):** states `8` (14/16), `6` (12/16), `9` (10/16), `LSWTCS_RESSCALE`; storage at the
  scale, guest units elsewhere, edges mapped at the GL calls. Gameplay 18 measures it (handheld).
- **Measured (gameplay 18, handheld):** GPU draws..present 43.1 ms full, 36.2 at 7/8, 30.6 at 3/4, 26.0 at 5/8 (the estimates
  held), but frames/s only +4-6 % (19.9 -> 20.8 / 21.0 / ~21-22): the GPU then idles 10-20 ms a frame and the frame waits on the
  main thread (C). A black band at the bottom at 7/8 and 5/8 (viewport truncation) is fixed in build 224a. The maintainer picks the
  scale from the captures; the scale pays only once main and the turn are near 28 ms.

**A2. Adaptive resolution (after A1 works).** Feasible: the replay already times the GPU per frame (`LSWTCS_GLGPUSPAN`). A
controller picks one of a few fixed levels (100/90/80/70 %): down a level when the GPU exceeds ~30 ms two frames running, up a
level after ~1 s under ~24 ms; changes only between frames; render targets kept per level (run 355: the scene textures are 288 MB at full
size, 162 at 3/4, 112 at 5/8, and a change copies all of them in 38-161 ms of emulator CPU; gameplay 16's console heap had 225-336
MB free in the level, so keeping every level resident does not fit: change rarely, with hysteresis). Light scenes stay sharp, heavy ones drop. One or two builds once A1 is right.
- **Gameplay 18 against reallocating:** a change on the console holds the game 200-340 ms (copies 160-276 ms of CPU), and after
  one the heap's top block fell to 2 MB and a texture allocation failed (`GL_OUT_OF_MEMORY`). So A2 should not reallocate:
  keep the storage at full size (the default's footprint), draw into its top-left `s` part (viewport and scissor as A1 maps
  them), and let samplers see only that part, as the hand-over's views already do for rows (`lsw_gl_texture_sample_height`,
  mesa_handover_edits.py; a width twin is needed). A change is then a few numbers between frames, no copy, no allocation.
  Unverified: the Mesa edit for width, and content drawn once at another scale (it would need a redraw or a rescaled copy).

**A3. Vertex fetch (~9.4 ms that resolution does not touch).** The translated vertex shader fetches each vertex with 8 scalar
`texelFetch` from `xe_shared_memory_tbo` and swaps endian at run time. Fetch four words at a time and fix the endian swap per
fetch constant when the program is built (part of the program key). Estimate -3 to -5 ms, not measured. The translator lives in
the TCS tree: copy what changes into this repo (never write to TCS).

**A4. The stretched triangles (side session `locate-the-stretched-blu`).** Huge triangles over the screen with a blur pixel
shader also cost fill; fixing them is a picture fix first.
- **Fixed (build 225 as letter `0`, in the default since 226, `LSWTCS_VSIMEM=0` = off):** draws run the VS microcode copied at its
  IM_LOAD. Gameplay 19: 0.26 % of draws changed, GPU draws..present -1.6 ms, but frames/s -0.9 % (shown) from sched 1's +0.8 ms
  (the copy's hash and a per-draw compare, both made cheaper in 226): the frame waits on the CPU, so the GPU's gain does not show.

**A5. Then by price:** PS 4AC0A42C (one additive full-screen draw, 4.2-4.6 ms) and the resolve copies scale with A1; what is left
gets priced again with the GPU bench at the chosen scale.
- **Build 235 (`*`, gameplay 25):** the G-buffer's tile copies (rows 0-512 and 512-720 of three targets into their stitched
  composites) handed over as one per target; expected -1 to -1.5 ms of GPU, not measured. PS 4AC0A42C (program 1127) is cheap a
  pixel (one sample, ~40 ALU) over 384 vertices of overlapping blended triangles: fill, so only resolution cuts it.

**A6. Status after gameplay 25 (build 236):** 3/4 (`6`) is the default by the maintainer's choice, `*` too (GPU -1.39 ms, shown). Gameplay 26
measures the GPU and frames/s at 3/4 with the CPU at 1020 / 1224 / 1785 MHz.

## B. The turn: -12 ms (sched 7 + sched 1, one at a time)

**B1. The PM4 walk and draw record (~19.5 ms of the ~40: sched 1 ~85 % of its 13.1, sched 7 ~1/3 of its 25.6).** Each cut is an
A/B letter, priced first in the emulator by `[THREADCPU]` and hwprof, then confirmed on the console. Shares of sched 1's time
(gameplay 15):
- `pm4_extract_ib` ~20 % (~2.7 ms);
- `put_block`'s compare and copy of constant blocks ~11 % (~1.5 ms): match more blocks by `cb_token`;
- `gpu_shm_track` 7.8 %, `pack_floats` 7.4 %, `fill_fetch_derived` 3.8 %;
- the record's zero fill at `emplace_back` (1,760 B a draw), and `get_shader`'s microcode compare.

Goal: -6 to -8 ms.

**B2. Free one of the two turn threads** (run it beside the turn, as the main thread and XAudio already are: +72 % in gameplay 9).
First take its kernel-call census (`LSWTCS_IMPCOUNT=1`) and make what it calls safe. This splits the ~40 ms over two cores, the
largest single CPU lever. Risk high: ordering faults show only on the console, and the walk has a lock. History: the async walker
was slower (run 232: the game waited for the walk anyway); state `j` (job workers free) failed three times.

**B3. A fresh PGO profile.** The console build uses the profile trained in run 295 (build 199, emulator). Retrain on the current
code with the level and a fight. A few % on all guest code (main and turn); low risk; one long build.
**Done 6 December (233p, runs 404-405):** trained on build 232's code with the default state alone; gameplay 24 reads it across
sessions against gameplay 23 (main 42.8 ms of CPU a replay, 344.1 ns per guest call).
**Gameplay 24:** the main thread's CPU a replay unchanged at the frame (42.6 / 42.0 / 43.2 ms against 42.8 / 42.5 / 43.0, time
matched); the emulator-trained profile gives no visible gain here. `4` -1.7 % frames/s (shown loss), `+` nothing. The render thread's
replay (39.3 ms + 2.65 present) is now within ~3 ms of the 45 ms frame, so the main thread and the render thread both need cuts.

## C. The main thread: -10 ms

**C1. Measure first:** inclusive time per subsystem of the main tick (`sub_825070B8` calls `sub_824E5FB0`, `825698C0`, `82572208`,
`824DE198`, `8250D190`, ...; progress log run 31), from hwprof's call chains. New tool `tools/hwprof_inclusive.py`. The profile by
leaf function is flat (top 2.3 %), so the cut has to come from a subsystem or from code generation.
- **Built (223):** hwprof's chains reach the tick in only 2.7 % of the main thread's samples (recipe 29), so native timers instead
  (`LSWTCS_TICKPROF=1`, `[TICKPROF]`), rooted at the main thread's whole frame sub_8277D1D8 (the tick holds only ~30 % of the thread;
  the frame 98-102 %, run 357) and three levels down. Emulator run 357: 82769148 ~45 % and 82495BA8 ~40 % of main's CPU, the
  update (with the tick) small. Their insides are reached through function pointers, not yet timed. Gameplay 18 measures it.
- **Console (gameplay 18, full scale):** the frame 51.8 ms of wall, CPU 43.2: 82769148 CPU 20.6 ms, 82496408 > 82495BA8 CPU 20.5,
  the update 2.0 (8.2 wall with the tick's waits), the same at every scale. The next timers go on their indirect targets
  (console hwprof): 82769148 -> 82812FF8, 825F6540, 8260F198, 826255C8, 82BE8018, ...; 82495BA8 -> 82762BD8 (83 %) > 82762898 >
  8273B658. Timed wrappers nest at run time, so listing those functions shows them under their callers.
- **Built (224):** a calling-context tree (each node one exact path of timed callers), seven levels below the root, ~560 functions
  (build 223's 240 plus every function with >= 0.2 % of main's console samples, which includes those indirect targets), ~0.75 MB
  instead of ~4.5 MB, cheaper per call, A/B letter `V`; `tools/tick_paths.py`. Emulator run 379 (emulator ms): under 82495BA8 one
  call a frame of **82811780 (a walk of a linked list) holds ~4 ms of its own time**, 825C2D40 2.3 (x7); under 82769148 the time
  spreads over 82812FF8 3.7 (827F5160 x1,522 a frame), 8260F198 2.6, 825F6540 2.4. Gameplay 19 (staged) gives the console's tree.
- **Console (gameplay 19, still view, `V` windows):** frame 53.5 ms wall (CPU 46.7); 82769148 23.4 (82812FF8 6.1, 8260F198 5.3,
  825F6540 3.8, 826255C8 1.6), 82495BA8 22.8 (> 82762898 20.8: **82811780 8.4 in one call**, 825C2D40 4.5 (x7), 8273B658 4.8), the
  update 7.4 wall, 2.3 CPU. The timers cost -2.2 % frames/s (shown): keep them to a letter. Both leads sat at the tree's last
  level (depth 7), so their "self" was inclusive (recipe 33); hwprof below them: 82811780's own walk ~1 %, **828110C0 75 %**
  (processing the entries that pass: > 8280FDE8 > 8280EAA0) and 827EF230 23 %; 825C2D40 > 825B8438 96 %. **Built (226):**
  thirteen levels (`kDepth` 14) and the 42 functions below the two. Emulator run 381: both leads end in **8249F5E0 > 82523758 >
  82522978** (888 instructions; under 82811780 through 828110C0 > 8280FDE8's loop of 8280EAA0 x1,528 > ... > 822D0AE8 x569, under
  825C2D40 through 825B8438), again at the last level; and ~70,000 timed calls a tick (too costly; table full). Next: a flat
  per-function table at any depth, a shallower tree, fewer high-rate leaves; then read 82522978 for the cut (C2).
- **Built (227):** that table (`[TICKFLAT]`, `tools/tick_flat.py`), the tree at nine levels, `LSWTCS_TICKPROF_SKIP`. Emulator run
  382: **own time is flat**: the largest, 82522978 (render-list entries per object part, x838 a frame), is ~4 % of the frame; the
  next are the update's 1 ms sleep, 82809C78, 8249F5E0, each 2-4 %. No single function to rewrite pays 14 ms: C2 has to come from
  many small cuts, fewer objects, or code generation for all guest code. A first small cut: state `+` (the update's 1 ms sleeps
  at 100 us; emulator run 383: the wait 1.36 -> 0.40 ms a frame). Gameplay 20 measures it and the console's flat table.
- **Console (gameplay 20, 227p):** `+` -1.0 % (90 %: -4.4 to +2.5, not shown, 4-5 windows a state; gameplay 21 measures it
  again with two states); the timers `V` -5.2 % (shown). The console's flat table agrees with the emulator: 82522978 2.92 ms own
  a frame (x991), 82809C78 2.21, 8249F5E0 1.65, 824FCA28 1.37, 82452068 1.31, then ~1.2 ms each for the update's sleep,
  82512620 and the D3D lock 824E5FB0; the render-list path (8280EAA0 inclusive 9.4 ms) is the largest group. Main ~42.9 ms of CPU
  a replay. C2's first target is that path (natively, or fewer object parts a frame).
- **The CPU budget (gameplay 20):** per replay render 26.6 ms, main 41.5-42.7, sched 7 26.5-26.9, sched 1 15.1, mesa_worker 15.2,
  sched 10 12.9-14.1, arena_copy 4.4: ~143 ms of CPU a frame, where 30 frames/s on 4 cores allows at most 133. So besides the
  main thread's 42 -> 33 ms, the total has to fall ~15 %. The main thread waits 21.3 % of its samples in svcArbitrateLock (the D3D
  lock through VdSwap's one-frame hold): at full scale the GPU bounds it first.
- **Build 229 (code generation for all guest code, a first piece):** state `!` (`LSWTCS_FPCRFIXED=1`, `tools/passes/flush_mask.py`):
  FZ stays off and the 66,851 generated flush toggles never write FPCR (3.74 % of the main thread's samples sat at an `msr fpcr`
  in gameplay 20; it helps every guest thread). Gameplay 21 (restaged) runs it at full scale and at 3/4. G1 (`^`, the 7e3 HDR
  target as R11F_G11F_B10F) broke the composite in the emulator and is out; the G-buffer is RGBA8, so G1 could only touch the
  HDR target's passes anyway.
- **Console (gameplay 21, 229p):** `!` -4.0 to -4.6 % of the main thread's CPU (shown; in the default since build 230), 3/4 +6.8
  to +7.6 % frames/s (shown). **A third chain:** at 3/4 the GPU took 30 ms but the frame 44-46 ms, and the render thread's replay
  38-41 ms of wall at every scale: the replay sits on the frame's path (main -> D3D lock -> VdSwap's hold -> replay). Its waits were
  mostly glthread finishes forced by a glGet at every clear quad (fixed in build 230, `~` = old). So 30 frames/s needs main CPU
  <= ~30 ms, the replay <= ~33 ms of wall and the GPU <= ~33 ms (3/4 or adaptive), together. G1 (`^`) is back in the console
  test: its emulator verdict did not hold (the composite was noise without it too).
- **Console (gameplay 22, 230p):** the clear-quad fix cut the replay 41.7 -> 27.1 ms (27.1 -> 25.8 at 3/4), frames/s unchanged
  (`~` -0.2 %, not shown); `^` +0.6 % (not shown, stays off); 3/4 +3.8 to +4.0 % (shown). **Now the main thread alone sets the
  frame** (`[CHAIN]`: render idle at 100 % of posts, game span = swap-to-swap 49.5 ms): 42.7 ms of CPU + ~6.6 ms on the D3D lock,
  held by sched 7 while it runs D3D code and the PM4 walk and record (it no longer waits in VdSwap). So the budget is now one
  number: **the main thread's span 49 -> 33 ms**, by its own CPU (C2, B3) and by the lock's hold (B1 on sched 7). 3/4 cut all guest
  threads' ns per call 4.1 % (shown): GPU traffic slows the CPU, so GPU-side cuts pay twice.
- **Build 231 (B1, first pieces):** the record's zero fill over the head and tail only (`&` = old) and the constant path (`=` =
  old: run packing, compares skipped where they never match). `[CSWAIT]` measures the main thread's D3D-lock wait per state, so
  gameplay 23 shows whether a shorter turn shortens the main thread's span. The lock's holder is sub_824EB080 > 824EAD68 (sched 7).
- **Console (gameplay 23, 231p):** both cuts shown on the turn (sched 1 ~-10 %, sched 7 ~-6 % CPU) and on the main thread's lock
  wait (2.9 -> 1.8 ms a replay); frames/s +3.0 % together (shown). **Correction:** the main thread's span is ~43 ms of its own CPU
  in 47 ms; the "6.6 ms lock wait" of gameplay 22 was hwprof's over-sampling of a blocked free thread. **The budget is now the main
  thread's own CPU, 43 -> ~32 ms**: B3 (PGO retrain) and C2 first; the turn and the lock have ~2 ms left to give.

**C2. Then either:**
- a subsystem's hot helpers done natively (copies, math, a crowd or animation loop if the army is simulated there); or
- code generation for all guest code. Gameplay 6's samples: guest-memory loads 26 %, function entry and exit 19 %. B3 helps here too.

**C3. The docked session (gameplay 17, staged) helps here:** docked, the GPU has room, so docked frames/s is the CPU ceiling with
no GPU in the way.

## Order and checkpoints

1. **Now:** gameplay 17 (docked, staged): the CPU ceiling. Meanwhile, build A1 (static scale; emulator checks for "nothing broke")
   and C1 (analysis only).
2. **Gameplay 18 (handheld):** A1 at 85 / 75 % against 100 %, captures at each scale for the maintainer's choice; the first B1 cuts as letters.
3. B1 batch, B3 PGO, then A2 (adaptive) on the chosen floor; C2 from C1's answer; B2 only if the turn is still over budget.

Gameplay 18 changed the order: with A1 the GPU reaches ~26-31 ms, and the main thread (~42 ms of CPU, 48-52 ms of wall a frame)
holds the frame at ~21 frames/s, below the ~25 estimated. C (main) and B (turn) come next; A2 after them, without reallocation.

Expected path (estimates): A1 at 75-80 % gives GPU ~31-33 ms, and the CPU then limits at ~25 frames/s. With B1 + B3, the turn
~30 ms and main ~35 ms (~28 frames/s). Main -7 ms more (C) gives 30.

Feasibility: GPU side high (resolution is a sure lever, adaptive is standard). CPU side medium: the turn has named targets, but
the main thread's flat profile is the main risk to "stable 30". Docked (better GPU) will reach 30 first if the CPU part works.

## D. Detail and draw distance (6 December 2026; the maintainer: distant level of detail looked worth a try, as the game turns open world after the short opening)

The one picture cut that can also shorten the main thread: fewer detailed characters and objects mean less animation, CPU skinning
(`NuCpuSkinLod`) and draw records, as well as fewer vertices for the GPU.

**What the game has (found 6 December, progress log "Console gameplay 25 analysed"):**
- Plain-text settings inside GAME*.DAT, read at level load: the crowd characters' LOD distances (`KrawlieLODDistHigh 4`, `Med 16`,
  `Low 32`, `VLow 64`, `ExLow 250` beside the crowd's `AnimSet "Krawly_..."` lines; 5+ files), `special_draw_distance` per level
  (15) and `default_special_draw_distance 18`, `global_farclip 1000` (cutscenes).
- Engine keys in the XEX with no data hit yet: `farclip_360`, `farclip_hack`, `LOD Cross Fade Distance Factor`, `Use Override LOD
  Distances`, `%s LOD Distance %d`, `Resolution LOD`, `Quality Scalar (PS3)`, `Quality Scalar (Wii)`, `God Rays High Quality`,
  `Grass Cull Texture`, `ForceMaxDetail`, `GadgetClipDistance` (several read like a debug menu's tunables). The game also shipped on
  Wii, so lower-detail paths exist in the engine; whether the 360 code honours the PS3/Wii scalars is unknown.

**Steps:**
1. **D1. Read the files:** list every DAT entry with these keys (`tools/xdvdfs.py` + the DAT reader) and their values per level and
   area, the open world's hub included.
2. **D2. Find the variables:** the code that parses `KrawlieLODDist*` and `special_draw_distance` (the strings' guest addresses in
   the generated code, or a watch on the parsed values), so a runtime switch can scale them in guest memory per A/B state (an in-
   session A/B; a file patch would apply only at the next level load).
3. **D3. A/B on the console:** e.g. crowd LOD distances x0.5 and special draw distance x0.7 as letters; measure the main thread's
   CPU, the GPU and frames/s; the maintainer judges captures. Then the farclip and the debug-menu scalars if D2 finds them.
4. **D4. The open world:** a session in the hub (free play) to price what the open world adds over the Prologue (unmeasured).

**Status (240p open-world test, 7 December):** farclip caps (800, 400) and crowd LOD x0.25 cut no draws in the open world; the
farclip only moves the far plane (the sky goes black). Section D's cheap levers are spent; fewer objects needs the game's own
culling or spawn counts.

**Status (build 237):** D2 done for three values: crowd LOD distances (sub_827EBD68 stores 5 floats at component + 184), farclip
(u16 at `[0x83123774] + 8`) and special_draw_distance (u8 at `+ 92`), letters `-`, `/`, `:` (x0.5 each; `lotr_detail.inc`),
in gameplay 26. Unexplored handlers listed in the progress log ("Build 237"). The CPU at 1224 MHz (`<`) is in the default by
The maintainer's choice (handheld up to 1224; never 1785 behind the player's back).

**Gameplay 26 (237p):** no effect in the Prologue: its farclip is 40000 (no clip), special_draw_distance 0, and only 2 crowd LOD
floats are set; frames/s +0.2 to +1.5 %, none shown. Off; retest in the open world (D4). With 1224 MHz the frame is the main
thread's (span 38.7 ms, CPU 32.7, GPU 30): the plan's next target is its span (-5.4 ms for 30 frames/s).

**Other ideas from the research (unpriced):** shadow maps at lower resolution or fewer cascades (the passes ~3.7 ms, partly vertex
work); the additive effect PS 4AC0A42C (2.6-3.9 ms, fill) at lower resolution or off; post chain (bloom/blur) at lower resolution.

## E. Ideas from other Xbox 360 -> Switch recomps (7 December 2026; the maintainer: record these leads and continue on them the next day)

Source: `nx-mod/xbox360-nx` (NFS:MW on the Switch, `docs/performance-history.md`, `docs/native-renderer.md`); details in the progress
log ("Other Xbox 360 -> Switch recomps researched"). Ranked; each gets an A/B switch and a console measure like everything else.

| # | Idea | Chain | Their result | First step here | Status |
|---|---|---|---|---|---|
| E1 | Native C++ replacements of the hottest main-thread guest functions, behind a guard (both run for the first 50k-200k calls, then 1 in 4,096; original result used; first difference turns the native one off; keep FMA shapes; compare only registers read later) | main thread (holds handheld at 1224: span 38.7 ms, CPU 32.7) | +4 % average, frames >= 60 ms -70 % | pick 2-3 functions by own time (tick trees 223-227: 82811780 linked-list walk ~4 ms under 82495BA8; 82769148), write the guard once | todo |
| E2 | Shadow cuts: no vegetation (alpha-tested draws) in shadow maps, cheaper 3x3 PCF, shadow pass without loading old contents; plus the game's own knobs (soft shadow samples/enable, shadow map ranges) | GPU | part of 60 -> 33 ms | fields via `tools/str_xref.py` (recipe 44), letters `(` `)` `|` `#` in 242p | game knobs: nothing to cut in the open world (soft shadows and god rays already off; 242p); the frame there is held by the render thread and Mesa, not the GPU. Shadow-pass cuts on our side (vegetation, PCF) not tried |
| E3 | Texture cache limit: theirs grew ~20 MB / 40 s without one (streamed textures at new addresses); 512 MB cap, release unused for 120 frames | memory (the heap crash) | crash gone | log GL texture count and bytes over a session against heap free; compare with evict_textures | done (7 Dec): ours is bounded (185 MB, evicted); ~700 MB of heap growth unexplained, Mesa programs suspected |
| E4 | The game's busy-waits in its D3D layer replaced by real waits | main thread CPU | part of step 5 | hwprof: main-thread samples in 0x82D00000-0x82D30000 loops | todo |
| E5 | Sky dome drawn later in the frame (early depth rejects it) | GPU | ~3 ms | price LOTR's sky pass with `tools/glpass_sum.py` | todo (tomorrow) |
| E6 | deko3d renderer with a shader library built on the PC from the disc | stutter, memory, docked CPU | same average GPU, no pipeline stalls, higher floor, NRO -37 % | re-read `docs/02-renderer-decision.md` against their `docs/HowToDeko3d.md`, sa2-nx's guide, Thorhax's reference | large; decide after E1-E5 |
| E7 | The D3D state of each draw passed as one marker instead of ~14 PM4 packets | main thread + replay parse | part of step 7 | needs the game's D3D state dump hooked | later |

Already done or tried (no need to repeat): one pass instead of tiling, resolves without copies, ZCULL (no gain: alpha-tested depth
writers), inlining/LTO and function ordering (no gain in TCS), PGO, reduced internal scale, GPU at 460.8 MHz, constants by
differences.

