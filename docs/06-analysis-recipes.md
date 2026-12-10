# Analysis recipes (console and emulator logs)

2 December 2026. These are the moves that found things in console gameplay 10 (build 208p), when earlier passes had found
only "no state shown". They are written down so the next analysis can start from them cheaply. Each entry says what to run,
what it showed, and why it works.

## 1. Before reading an A/B, check that the states really switched back

- **Run:** `python tools/placement_report.py <stdout.log>`.
- **What it reads:** every `[THREADS]` line (one per 60 s hwprof window). Each line gives core, mask, priority and CPU for
  every thread, tagged with the A/B state it was taken in. Guest threads away from mask 7 / priority 0x3B are flagged.
- **What it found:** the main thread stayed on core 1 (`c1/m2`) in every bm window after a bmWyz window, while z was off.
  So every window after the level load was contaminated, and "no state shown" was an artifact of that.
- **Why it works:** an A/B that moves threads (y, z, j, W, x) is only valid if the move is undone. The windows' numbers
  cannot tell you that; the placement snapshot can.
- **Rule:** before trusting any per-state number, check that what a state changes is gone in the next state's windows.
- **Without hwprof:** from build 209, `[PLACEMENT] guest thread N back from its free state: ... home | NOT HOME` checks this each
  time y or z ends. It works in the emulator too. hwprof cannot do that there: with hwprof on, the emulator stops drawing
  (run 269; run 303 never left frame 0).

## 2. Look at a metric over time before grouping it by state

- **Run:** `python tools/glprof_states.py <stdout.log> --list`. It prints each `[GLPROF]` interval (60 replays) in order,
  with its state, then medians per state.
- **What it found:** `other` was ~1 ms in all states before replay ~3700. After that it was 20-37 ms in all states except
  the free-main ones. A step at one moment that does not follow the state means something was left behind (here, the
  placement), not that a state had an effect.
- **Medians per state are the second step, not the first.**

## 3. Compare one stage between two sessions, then subtract

- **Method:** run `glprof_states.py --max-replay 90` on both sessions' logs. Compare stage by stage.
- **What it found:** gameplay 9 to gameplay 10, only `other` (1.8 to 24 ms) and the upload moved. Every other stage was
  the same. That turns "the render thread got slower" into one question: what runs outside the named stages?
- **Look up what the stages cover in the code:** `other` = replay time outside every RpScope. That includes preemption,
  so a placement problem lands there.

## 4. Use the emulator as a control

- **What it found:** in emulator runs 271-302, `other` stayed at 0.6-2.1 ms under every build, pool setting and PGO
  setting. So the console-only cost was in scheduling or hardware (cores, priorities), not in the code path.
- **Rule:** a cost that is console-only points at placement, priorities, the GPU or memory, not at logic.

## 5. hwprof: weight by count, and resolve the call site, not the leaf

- **Run:** `python tools/hwprof_where.py <hwprof.txt> <elf> <thread> <function> --tag N [--frame 1] [--chains]`.
- **The `count` field:** each `s` line has a `count` field (the profiler aggregates identical samples). Scripts that count
  lines undercount hot loops and blocked waits; in this case it was 110 lines against 462 samples.
- **Static header functions:** functions such as `XXH3_hashLong_64b_default` exist once per translation unit.
  - The symbol name does not say which caller it belongs to.
  - Use `--frame 1` (the return address) and then `aarch64-none-elf-addr2line -f -C -i -e <elf> <addr>` on the top address.
  - Here this gave `gl_backend.cpp:4457`, the frozen-scene detector.
- **Batch addresses:** run addr2line once on all of them. One call per address took over 10 minutes.
- **Per-state profiles:** the `--tag` of hwprof samples is the A/B profile tag (see the `[ABCYCLE]` lines), so one
  session gives a profile per state: `tools/hwprof_report.py --state`.

## 6. Read the scheduler's own lines for priority inversions

- **The pattern:**
  - `[CSLONG]` and `[CSBLOCK]` name the critical section, the holder's scheduler id and its lr.
  - Group them before and after a suspected point in time; here, 9 of 10 `[CSLONG]` came after the leak.
  - Map the holder's lr to its guest function.
- **What it found:** a spinning waiter (100,000 `sched_yield_turn`) on the same core as the thread its holder waits for
  (the render thread, behind VdSwap) slows that thread, which makes the wait longer.

## 7. Placement facts on Horizon (used to reason about the above)

- **Preemption:** threads at priority 0x3B (59) on cores 0-2 share a core in turns of about 10 ms. Priority 0x2B is not
  time-sliced; the code comment in kernel_stubs.cpp state y relies on this.
- **Reported priority:** `svcGetThreadPriority` returns the current priority, so a thread holding a mutex that a 0x2B
  thread waits on may show 0x2B (priority inheritance). This is not checked for our case.
- **Off-core moves:** `lsw_offcore_begin*` / `lsw_offcore_end` must nest. Before build 209 they saved one placement per
  thread, so a nested move (W's walk inside a free borrow) lost the outer one.

## 8. Visual bugs: from a screenshot to one draw

- **Sharpness per draw:** take the per-draw dumps of a capture (`dumpps_r<replay>_<draw>_<ps>.png`, `post_*`). Measure
  the variance of a Laplacian at a few points (player, ground near, ground far) after each pass. The pass where it drops
  is the culprit. Here, draw #3152 (PS 5E91DF66) took the variance from ~630 to ~180.
- **What a full-screen pass does, from the capture:**
  - `[GLCAPVP]` gives its VS constants; here the quad sat at z 0.9598.
  - `[GLDRAWCAP]` gives `zctl`, the depth/stencil control; here the depth test was on.
  - The fetch-constant words (`f6=`) give each sampler's filter, from bits 19-24 of word 3; here one point sampler and one
    linear sampler.
  - Together they say "depth-tested far blur", which tells what to check: depth and stencil under the quad.
- **Stretched triangles:**
  - `[VFBOUNDS]` names draws whose indices read past the vertex fetch size, with the VS key.
  - Search every capture's `[GLDRAWCAP]` list for that VS key, so you know whether it appears in both the bad shots and the
    good ones.
  - With `LSWTCS_VFETCHCLAMP` on, out-of-range vertices read 0, which pulls triangles to the origin: streaks that meet at
    one point.

## 9. Ask what the GPU spends per pass before cutting effects

- **Where to look:** `[GLGPU]` (on GPU-profiled frames) lists the most expensive programs per frame. Read normal frames,
  not the capture frame: capture frames include compiles and dumps (10 s of "GPU").
- **What it showed:**
  - In gameplay 10, normal level frames took 45-80 ms of GPU.
  - Resolves took ~10 ms (39 per frame).
  - Program 1304 (PS 6A920C7F) took ~5-6 ms over ~300 draws, and program 1171 (PS 4AC0A42C) ~3.8 ms for one draw.
  - The post chain (composite, the far blur, 4236C21C) did not reach the top 10 (each under ~0.7 ms).

## 10. Before skipping a pass to "turn it off", check that nothing reads it later

- `LSWTCS_GLSKIPPS=<ps hash>` skips a pixel shader's draws. With the far blur (PS 5E91DF66) skipped, the composite itself turned
  into noise (runs 305, 307): the composite reads, in a later frame, what that pass wrote. A skip shows what a pass feeds, not
  how the picture looks without it. Measure the step before the skipped pass too.

## 11. A depth-tested full-screen pass that hits everything: dump what it is tested against

- **Run:** a `picture` test (`LSWTCS_GLDUMPPS` = the pass's PS); since build 210 each per-shader dump comes with `[GLDUMPZ]`
  (depth histogram, stencil, a few points) and `dumpz_*.png`.
- **What it found:** under the far blur, only the clear (0.99998) and the sky: no scene. Then list the frame's draws by depth
  base (an awk over `[GLDRAWCAP]` printing `dep=`, `msaa=` and `pitch=` when they change) and the resolves (`RESOLVE src=4` is a
  depth copy). A draw whose **colour base equals the depth base** (`col=1328/0 dep=1328`) is the 360's EDRAM depth restore:
  colour and depth share EDRAM there, but are separate host textures here.

## 12. In the emulator, depth read back to the CPU is wrong

- `glReadPixels` of a depth target on Ryubing returns a depth with mixed-up bytes: a perspective ground reads as repeating
  dark-to-light bands (run 311). `picture` runs resolve through `glReadPixels`, so every depth copy in them is wrong too.
- **Rule:** never judge a depth-derived effect (depth of field, fog, soft particles, depth restore) from an emulator picture.
  Structure still shows ("no geometry at all under this pass"); values do not. Judge it on the console, in place (a state
  letter on the A/B toggle).
- **The exact mix-up (build 211):** the depth read gives ((Z & 0xFFFF) << 8 | S) / 0xFFFFFF and the stencil read gives Z >> 16.
  `LSWTCS_DEPTHREADFIX=1` (in `profiles/lotr-quick.env`) undoes it. How it was found: a value seen everywhere (0.99998) that
  is "almost 1" by exactly one byte (0xFFFF00 / 0xFFFFFF), then one point checked by hand against the value known to be there.
  A suspicious constant is worth writing out in hex.
- **What stays wrong in the emulator:** reads of a render target right after more drawing into it can be stale (two dumps of
  one target, before and after a tile was drawn, came out identical), and the level's composite is sometimes noise.

## 13. Get the depth convention from the game's own constants

- `[POSTCONST]` gives a post pass's shader constants. Here the combine's VS had 22.457 (a focus distance), the amount was
  sat(2.4499 d - 1.4499), and the circle of confusion 22.457 amount - 20: in focus at d = 0.9554, which is z ~22 for a normal
  depth with near ~1, and the far blur's quad sat at 0.9598 (z ~25). So the game expects a normal depth (far ~1), and the far
  blur should only touch what lies beyond the focus. A pass whose numbers only make sense one way tells you what the depth
  buffer should hold.

## 14. Before blaming a test for a state that never ran, read what the tester pressed

- `[PAD] press 0x... (held 0x...)` logs the first 60 presses with every button held. HidNpadButton bits: A 0x1, B 0x2, X 0x4,
  Y 0x8, left stick 0x10, right stick 0x20, L 0x40, R 0x80, ZL 0x100, ZR 0x200, Plus 0x400, Minus 0x800.
- **What it found (gameplay 11):** no `[ABTOGGLE]` line, and no L, R or left-stick bit in the whole session; the captures were
  0x300 + 0x20 (ZL + ZR + right stick). The toggle was never pressed, so its state was never seen. A test that depends on a
  combo should not: put the state in the automatic cycle.

## 15. A guard that undoes "leaks": check it can tell a leak from a move under way

- The hwprof placement guard put threads back home 30 times in gameplay 11, always at exactly z's or W's own placement, in
  z or W windows. A "leak" that matches a live state's placement and appears only in that state's windows is the state itself.
- **Cause:** the "moved now" mark used `CUR_THREAD_HANDLE` (0xFFFF8000, the same pseudo-handle for every thread), while the guard
  looked up real handles. On Horizon, store `threadGetCurHandle()` wherever another thread will compare the handle.

## 16. Is the console's depth read-back right? Check the points against the scene's shape

- `[GLDUMPZ]` prints six points (centre, lower centre, bottom, bottom left, upper right, top). In a level view the scene's own
  depth must rise towards the horizon (bottom < centre < top, normal depth). Gameplay 11 (r4547): 0.950, 0.962, 0.970, 0.993: right,
  while the emulator gives repeating bands (recipe 12). The 4x4 probe at start-up says "neither" on both platforms, so it is
  not the judge.

## 17. Read the hot source lines of the turn holders, not only the hot functions

- **Run:** `tools/hwprof_report.py <dir> --elf <elf> --state <STATE>` (the A/B state's name, as in `[ABCYCLE]`), then
  `tools/hwprof_where.py <hwprof.txt> <elf> <thread name> <function> --tag <tag>` on the top function of each thread that holds
  the turn.
- **What it found (gameplay 11):** sched 1 held the turn 77 % of the time, 57 % of it in `gpu_record_draw_impl`, and 90 % of that
  on two lines: the `[VFBOUNDS]` index scan that the profile had turned on for every frame. A function name hides a diagnostic
  inlined in it; a line does not.

## 18. Count draws that can change nothing

- `[GLDRAWCAP]` gives each draw's `cmask` (RB_COLOR_MASK), `zctl` (RB_DEPTHCONTROL: bit 0 stencil, 1 depth test, 2 depth write)
  and `ps=y/n`. A draw with `cmask=0`, no depth write and no stencil writes nothing on the host. Gameplay 11: ~1,000 a level frame
  (VS CF3046249BD855C7, points in a 16x16 scissor), 35-45 % of the frame's draws and 3.5-21 ms of GPU. Build 213 skips them.

## 19. A host thread's CPU that is its own loop, not its work

- In `tools/hwprof_report.py`, a runtime thread whose samples sit in its own loop function (not in the library it drives) is
  polling or scanning. Then `tools/hwprof_where.py ... <thread> <loop function> --inline 3` prints the whole inline chain of the
  hottest addresses.
- **What it found (gameplay 11):** the xma thread used 20 % of a core, 21 % of its samples in `worker_main` itself and none in
  the decoder; 94.6 % of those were the atomic loads of `is_enabled()` and `is_allocated()` over all 320 XMA contexts (two scans a
  pass, ~5 allocated), woken by every kick (~2,100 a second) although the default synchronous kick had already decoded. In the
  emulator the same thread was only 0.3 ms per replay: a scan of cold memory costs ten times more on the console.
- **Clear quads:** `[GLGPU]` "rects" per level frame is the game's clear rectangles (`vp=...8192x8192` in `[GLDRAWCAP]`); with
  `cmask`, `zctl` and `ps=n` it tells which ones write depth or stencil (recipe 18 drops the rest).

## 20. After a CPU gain, check whether the GPU became the ceiling

- A state that shortens the frame on the CPU side gains only down to the GPU's own time. `tools/state_metrics.py <run>
  --from-replay N` gives `[GLGPU]` ms (timer queries on sampled frames) and `[CLOCK] gpu_load` per state; compare the GPU ms with
  the state's frame time (dt p50 from `ab_windows.py`).
- **What it found (gameplay 12):** bmyz1's frame was 52 ms and the GPU's 45 ms in every state, so the next CPU gain in handheld
  can buy at most ~15 %; the GPU split of one frame (`[GLGPU] replay` line: plain, rects, resolves, present) then ranks the GPU
  work (resolves 9.3 ms over 39 copies came out as the largest block after the scene's draws).
- **Read the window order too:** a state whose first window falls before the level (intro, 23.3 fps) inflates its spread; start
  `--from` at the level (heavy frames per 15 s bucket from frames.log).

## 21. Who limits the frame: a thread's CPU against its wall time

- **Read together, per state:** `[THREADCPU]` (CPU ms per replay of each thread), `[GLPROF]` `replay=` (the render thread's wall
  time per replay), `[CHAIN]` "game (posted..next swap)" (the main thread's frame span) and `[GLGPU]` (GPU ms).
- **What it found (gameplay 13, state 1):** the render thread used 29 ms of CPU in a 50 ms replay, so ~20 ms a frame it waited on
  the GPU (45 ms); main used 42.8 ms of CPU in a 44.5 ms span. The frame (52 ms) followed the GPU; main was next. State 14 cut
  main's span to 40.6 ms with the same CPU (less waiting for a core) and changed nothing in frames/s: a CPU gain hidden behind the
  GPU, to be measured where the GPU is faster (docked).
- **Rule:** a state that shortens a thread's span but not the frame is not "no effect"; name the stage that set the frame, and
  say in which mode the gain can show.

## 22. Check what a GPU timer stamp holds before crediting a GPU change

- `[GLGPU]` times the work between two stamps. The clear rectangles turned into `glClearBuffer` (build 214) stayed inside the
  draw's stamp, so "program 8, 12 draws, 3.4 ms" in gameplay 13 was the clears themselves (`[CLEARQUAD]`: ~11 converted a frame);
  a resolve's stamp holds the copy and the resolve's own EDRAM clears (`do_resolve`).
- **What it showed:** rects 2.2-3.5 ms (gameplay 11, drawn) against 4.0-4.2 ms (gameplays 12-13, cleared): on this GPU a full
  1280x720 depth-stencil clear costs ~0.3 ms either way (memory-bound; no compression on this Mesa path, TCS log 39-40). The
  conversion's estimated gain was never there.
- **Rule:** before a GPU change, write down which stamp its cost sits in and what else that stamp holds; after it, compare that
  stamp across sessions.

## 23. A still view after the script gives tight A/B windows

- **What happened (gameplay 13):** nobody touched the pad after the script, so the character stood in one view for 150 s. The
  windows' spread fell to 0.13-0.31 frames/s (gameplay 12, free play: ~1-3), and 2-3 windows a state gave +-3 % intervals.
- **Rule:** for speed questions, ask for the pad to be left alone after the script; free play is for stutters and stability.
  Build 217's `LSWTCS_SHOTSTATES` takes the pictures a state needs in that still view, with no button press.

## 24. Price a cut from its own stamps over many frames, not by analogy

- **What happened (build 218):** the four dead depth clears (bases 512 and 1024) were priced at ~4 x 0.28 ms a frame because
  other full-target clears cost that. Their own `[GLPASS]` passes (one clear each, `draws 0/0/1/0`, `d 512/0` or `d 1024/0`),
  averaged over gameplay 13's 48 logged replays (182 passes), cost **0.025 ms** each: ~0.1 ms a frame, not 1.1. The cut was
  built first and priced after.
- **Also seen there:** pass 52 (the composite, one draw) reads 0.04 ms and its resolve 1.63 ms; a stamp holds everything since
  the previous one, so a short pass's cost may land in the next stamp (a hypothesis; the GPU bench below can tell).
- **Rule:** before building a GPU cut, average the target's own passes over all logged replays
  (`grep "[GLPASS]" | awk` on the pass's signature); for a firm number, run the GPU bench (`LSWTCS_GPUBENCH=N`, one frame drawn
  again per change, `tools/bench_report.py`), which removes scene noise.

## 25. A value identical in two distant frames is a stale copy

- **What happened (gameplay 14, state 1i):** under the far blur, the restored depth at (640,600) and (200,600) read 0.99742 and
  0.99690 at replay 1,299 (before the level) and again at replay 5,689 (in the level, the camera elsewhere), while the G-buffer
  there read 0.9495. The upper rows matched the G-buffer. The second tile's own resolve texture had not been written since
  stitching sent its resolves into the composite, and the restore still drew it.
- **Rule:** when a pass reads a copy, compare `[GLDUMPZ]`/`[POSTDBG]` points across two captures far apart: the same value in
  different scenes means a copy nobody refreshes. Then look for a cache flag (`direct`, `stale`, epochs) the reader ignores.

## 26. A rare double free: generations at the holder, then force the window

- **What happened (open problem 3, runs 342-348):** a driver object reached its final deletion twice, about once in seven
  console sessions. Recording each object's generation at creation and each container entry's generation at insertion
  (`LSWTCS_BOSTALE`) turned "freed twice" into names: the entry (Mesa's 3D bufctx TEXT bin, made in `nvc0_draw_vbo`), the
  freer (`pushbuf_flush`, after `nvc0_screen_resize_text_area`) and the window between them. Forcing a submit at the window's
  start (`=2`) made the rare crash come in 3 of 3 runs with the console's exact registers; holding the object across the window
  made it go away (0 of 3 windows).
- **Rule:** for a use-after-free in reference-counted code, wrap the containers' insert and acquire points, compare generations
  at acquire (a mismatch names both holder and freer, even when the address was reused and nothing crashes), then force the
  suspected window open to turn a 1-in-N crash into a yes/no test. Write the report synchronously: a fault in the emulator
  loses the async log's last lines.

## 27. A thread's lock wait: name the lock, then ask what its holder waits on

- **Run:** `tools/hwprof_where.py <hwprof.txt> <elf> <waiting thread> svcArbitrateLock --chains --depth 7` names the guest function
  that enters the lock; then the holder's (from `[CSLONG]` or an earlier GDB sample) `svcWaitProcessWideKeyAtomic --chains`: a chain
  through `VdSwap` <- `gpu_d3d12_present` is the one-frame-in-flight hold. `--frame 1` on memset/memcmp/memmove gives their call-site
  lines (`stl_construct.h:110` is a value-initialised `emplace_back`).
- **Convert with care:** host threads and a guest thread's samples off the turn come at the wall rate (share x frame time = ms a
  frame); a turn holder's samples come ~4x denser, so divide before converting.
- **Correction (gameplay 23):** for the free main thread, blocked samples were over-represented: 19 % in svcArbitrateLock would be
  ~9 ms a frame, but its span minus its `[THREADCPU]` CPU was ~4.4 ms and `[CSWAIT]` measured 1.8 ms on the lock. Size a wait by
  span minus CPU or a timer (`[CSWAIT]`, recipe 39), never by sample share alone.
- **What it found (gameplay 15):** main waited 17.5 % of wall time (~8.7 ms a frame) on CS 83010AB4; its holder waited 14.9 %
  (~7.4 ms) inside VdSwap's hold with the section held: in handheld the main thread's lock wait was the GPU bound, not CPU to cut.

## 28. An A/B that starts at the script's end is load-matched only if every state lost the same windows

- **What happened (gameplay 16):** the capture's freeze and the gaps after it dropped two of the base's first windows and none
  of the new state's, whose first windows ran in that slower stretch (17.7 and 18.9 frames/s): +0.9 % (not shown) from the
  script's end, +2.7 % (90 %: +1.1 to +4.3) from 300 s, where every state had only clean windows.
- **Rule:** read `ab_windows.py`'s "dropped ... windows" line and the windows in order; if the drops fall on one state early on,
  start after the last early drop and say so, next to the result from the script's end. Back the call with a mechanism metric
  (`[GLSPAN]` idle gap, `[GLPROF]` stages) that does not depend on the window choice.

## 29. Before splitting a function's time from sampled chains, measure how often the chains reach it

- **Run:** `tools/hwprof_inclusive.py <hwprof.txt> <elf> <thread> <function>`: its "not reached" share is the samples whose chain
  never shows the function. hwprof keeps 8 frames, so a deep frame loop is out of reach for most samples.
- **What it found (gameplay 15):** the main thread's chains reached its tick (sub_825070B8) in 2.7 % of its samples: too few for a
  split by subsystem, and the reached ones lean to shallow paths. Native timers replaced it (C1: `LSWTCS_TICKPROF`, build 223).
- **Then check the timed root's share of the thread:** `[TICKPROF]` prints "% of the window in the root". Run 355 timed run 31's
  "tick" sub_825070B8 and got ~30 % (mostly lock waits); the update above it was no better (run 356); the frame two levels up,
  sub_8277D1D8, reads 98-102 % (run 357), and the CPU sits in 82769148 and 82495BA8, which a GDB stack of the tick never showed.
- **Rule:** report a sampled split only with its reach; under ~50 % reach, time the subtree instead, from a root whose share of
  the thread's wall time is ~100 %.

## 30. A GPU cut that does not raise frames/s: read the idle gap and the main thread's frame; a scale: read the edges

- **Run:** `tools/span_states.py <stdout.log> --from-line <script's end>` (per state: `[GLSPAN]` draws..present, idle gap,
  swap-to-swap; `[THREADCPU]`), `tools/tick_states.py` (the main thread's frame per state, `[TICKPROF]`), then `ab_windows.py`.
- **What it found (gameplay 18, A1):** draws..present 43.1 -> 36.2 / 30.6 / 26.0 ms (full, 7/8, 3/4, 5/8) while swap-to-swap
  stayed 47-49 ms and the idle gap grew 2.3 -> 20.2 ms; frames/s +4-6 %. The main thread's frame (TICKPROF root) was 48-52 ms of
  wall, 41-43 of CPU, at every scale: it held the frame. The plan had estimated ~25 frames/s at 3/4; the waits in main's frame
  (~7 ms beyond its CPU) had not been counted.
- **Edges of a scaled picture:** `tools/edge_rows.py <captures>`: the last rows' brightness and dark share. A black band at 7/8
  and 5/8 but not at 3/4 meant a rounding that differs between scales: list each pass's size times the scale (180 x 7/8 = 157.5,
  x 3/4 = 135, x 5/8 = 112.5) and find the call that rounds differently from the storage (the viewport truncated, the storage
  and scissor rounded to nearest). The composite's dump (`LSWTCS_GLDUMPPS`) showing the band first puts it at or before it.
- **Rule:** before counting on a GPU cut, check that the GPU is the chain with no idle gap; after it, report the idle gap with the
  frames/s. For any scale, every guest edge goes through one rounding function, viewport included; check the captures' edges at
  each scale, not only the middle.

## 31. An inclusive share from scanned stacks: check that its callees can be called from it

- **Run:** `tools/hwprof_inclusive.py <hwprof.txt> <elf> <thread> <function>` lists the frames found just under the function.
  If those include code the function cannot call (a guest `sub_` under `steady_clock::now`, a libc helper calling the game),
  the chains carry stale return addresses: hwprof scans stack words for anything that follows a call, and a frame's unwritten
  slots still hold return addresses from earlier, deeper calls.
- **What it found (gameplay 18):** `free_report` read 6.9 % of the main thread's samples inclusive and `steady_clock::now` 4.8 %,
  with `sub_82522978` the top "callee" of the clock; self time (pc in the function) was 0.15 % and 0.44 %. Together with
  `free_switch` the real cost was ~1.3 % (build 224 cut its clock read).
- **Rule:** for host helpers called often from many places, quote self time (`pc` in it, plus its own callees checked by hand);
  quote an inclusive share only when its callee list makes sense.

## 32. A vertex over-read: ask which stride the buffer fits, and group the draws by VS address

- **Run:** `python tools/vfbounds_strides.py <stdout.log>` on `[VFBOUNDS]` lines (every frame: `LSWTCS_VFBOUNDS_EVERY=1`). For each
  over-reading draw: fetch size / (max index + base + 1). An exact multiple of a stride other than the VS's means the buffer
  and the indices agree with each other and the VS is the odd one out.
- **Then ask whether the VS address holds more than one microcode.** One address with several keys and strides is a D3D shader
  slot patched in place per stream stride; a draw with another patch's stride read the slot after D3D re-patched it.
- **Rule out the cheap explanations first:** `LSWTCS_VSSTALE=1` compares the bytes at the VS address with the translation used
  (the shader memos); and check that the attribute offsets of the VS (its GLSL's `xe_var_vfetch_address + N`) can fit the
  smaller stride at all (949E25BE reads words 6 and 7: no 16-byte patch of it exists).
- **What it found (run 360):** the slot at 840433A0 held 4 microcodes (strides 6, 7, 10, 11 words); F67EE481 (11 words) drew 112
  times from a buffer of exactly 24 bytes a vertex: D3D re-patches the slot in place (`sub_82D20D20`), and the walk read a later
  patch. Then ask who let D3D reuse the slot (`LSWTCS_SLOTPATCH=1`); a plausible culprit can still be wrong: the BlockOnFence
  hook's GET = put for fence 0 is a real lie, yet removing it (run 361) left the over-reads (200 of 6,134 frames).
- **Then find the draw's own IM_LOAD, and compare the bytes at the draw with the bytes at that IM_LOAD** (not only at the
  segment's submit): the GPU runs the copy the IM_LOAD made, while a walk that keeps only the address reads the memory at the
  draw. Print the IM_LOADs walked in the IB before the draw and the packets around the segment boundary: a draw with none
  inherits the shader from an earlier segment. **What it found (runs 373-376):** every over-reading draw inherited the VS from
  the previous segment; D3D re-patched the slot once that segment's fence passed (its fence means "the IM_LOAD has run");
  `[VSIMEM]` counted 29,037 such draws in run 375, all 116 over-read details among them, and giving draws the IM_LOAD's copy
  (`LSWTCS_VSIMEM=1`) took the over-reads from 200 of 6,032 frames to 0 of 6,000.

## 33. A timer tree's deepest node: its "self" is inclusive; check the depth before naming the hot spot

- A calling-context tree with a depth cap (`lotr_tick_prof.inc`, `kDepth`) times no children of a node at the last level, so
  that node's "self" (wall time outside timed callees) is its whole inclusive time. Count the levels of the path before calling
  it own time: `d7` with `kDepth` 8 is the last level.
- Then split it with sampled chains below it (`tools/hwprof_under.py --under FN`), counting the function's own samples (leaf in
  it) apart from its callees': own samples always reach it, so a small own share is real even when the chains reach it rarely.
- **What it found (gameplay 19):** 82811780 (8.4 ms a tick, one call) and 825C2D40 (4.5) were at depth 7. Build 224 had read
  emulator run 379 as "the list walk itself is the cost, its timed callees stay small"; hwprof below it put the walk's own code at
  ~1 % and 828110C0 (processing the entries that pass) at 75 %. Build 226 raised `kDepth` to 14, and run 381 hit the limit again
  (822D0AE8 and 82522978 at depth 13) while timing ~70,000 calls a tick: deeper paths cost calls and nodes without end. For own
  time at any depth, keep a flat per-function table beside the tree (the tree for paths, the table for where time sits).

## 34. A sleep on the limiting thread: read what it waits for, then try a finer sleep

- In the limiting thread's timer tree, a node whose wall time is far above its CPU time and whose own time is a kernel sleep
  (KeDelayExecutionThread through a Sleep wrapper) is a wait. Read the loop around the call: if it re-checks a condition another
  thread sets (a counter, a flag), the sleep's length is only how late it notices, and Sleep(1) costs up to a millisecond a pass
  on a host whose sleeps are exact.
- Shorten the sleep for that thread only, as an A/B state, and compare the wait's node and the frame.
- **What it found (build 227):** the main thread's update slept 1 ms at a time once a frame (82CFC408, 1.39 ms a frame on the
  console in gameplay 19) while a counter beside the D3D lock was ahead of another; 100 us sleeps (state `+`) took the wait from
  1.36 to 0.40 ms a frame in emulator run 383 and the main thread's frame from 30.5 to 29.4 ms. The console decides.

## 35. Black or noisy surfaces: read the draws' texture units before the shaders

- A surface that draws black but keeps its highlights (studs, an inscription, specular) lost its base texture, not its lighting.
  Each capture's `[GLDRAWCAP]` line ends with the draw's units: `u<unit>:f<fetch> fmt<Xenos format> <w>x<h> ... base<address>`
  and how it was bound: nothing (guest memory), `RESOLVED` (a host render-target copy), `CUBE-FROM-2D`, `DUMMY` (the black
  1x1), `DIM-MISMATCH`, `NOT-TEXTURE`.
- Count them per capture: `grep -a -o "fmt[0-9]* [0-9]*x[0-9]* dim[0-9]/[0-9] swz[0-7]* base[0-9A-F]* \(RESOLVED\|DUMMY\|DIM-MISMATCH\)" stdout.log | sort | uniq -c`.
  A block-compressed format (18 DXT1, 19 DXT2_3, 20 DXT4_5, 49 DXN, 51-53, 58-61) can never be `RESOLVED`; `DUMMY` on a draw
  that shows is black by construction. Then group the suspect binds by pixel shader and check the picture where those draw.
- **What it found (build 228):** 705 binds of the 2048x2048 DXT1 at 0D08E000 as `RESOLVED` across gameplay 19's captures (pixel
  shaders 38AFB130 and 4881FE1E): the fetch was sized at 4 bytes a pixel, so a resolve 5.5 MB further on counted as its row 699.
  The emulator's scene copy then showed the black rock and fallen object textured and lit.

## 36. A host thread's wall above its CPU: name what its waits sit under, and test letters on CPU when frames/s is noisy

- **Waits:** `tools/hwprof_where.py <hwprof.txt> <elf> render svcWaitProcessWideKeyAtomic --chains --depth 7` groups a thread's
  blocked samples by their callers. `_mesa_glthread_finish` under a `_mesa_marshal_Get*` (or FenceSync, ReadPixels, MapBuffer) is
  a glthread sync: the thread stops until Mesa's worker drains the queue, so the two threads stop overlapping. The stack holds 8
  frames, so the GL call's own caller may be cut off: grep the source for that GL call on the frame's path.
- **What it found (gameplay 21):** 65 % of the render thread's waits were glthread finishes under glGetIntegerv, from
  `clear_quad_issue` reading viewport, scissor and depth range at every clear quad, while the replay took 38-41 ms of wall at
  every scale (frames.log `replay_ms`). Build 230 keeps those states in a shadow.
- **CPU per letter:** with 3-5 windows a state frames/s intervals are wide, but `[THREADCPU]` windows of one thread are tight.
  `tools/threadcpu_fit.py <stdout.log> --factors '!,6' --from-line <the script's end>` fits a 2x2 with a time trend (and guest calls
  as covariate): gameplay 21's `!` was -4.0 to -4.6 % of the main thread's CPU (shown) while its frames/s interval crossed 0.

## 37. After a cut on one chain, ask which chain the frame now waits on: the render thread's state at each post

- **Run:** `tools/chain_states.py <stdout.log> --from-line <the script's end>`: per state the medians of `[CHAIN]`'s swap-to-swap,
  the game's span (posted..next swap), the replay and "render idle when posted".
- **Read:** idle at ~100 % of posts and the game's span equal to swap-to-swap = the game side (the main thread and its waits) sets
  the frame; the replay and the GPU finish inside it. Then split the main thread's span into its CPU (`[THREADCPU]`) and its waits
  (hwprof, recipe 27), and check whether the lock's holder waits or works.
- **What it found (gameplay 22):** the clear-quad fix cut the replay by 14 ms and frames/s did not move: idle 60/60 in every state,
  game span 49.2 of 49.5 ms; main = 42.7 ms CPU + ~6.6 ms on the D3D lock, whose holder (sched 7) was busy with the walk, not in
  VdSwap's hold.

## 38. Before tuning a dedup or a cache, count its outcomes per kind

- **Run:** add counters for each way out (token match, equal compare, differing compare, no candidate, bytes compared) per kind, and
  print them with the existing diagnostics (`LSWTCS_PREPPROF=1`'s `[RECPROF]`); one emulator `play` gives the counts (counts, unlike
  times, are the console's too).
- **What it found (run 400):** the constant blocks' tokens matched for the system, PS and bool blocks, but a new token meant a
  differing block for VS floats in 96 % of compares, fetch constants in 100 % and derived data in 99.8 %: those compares were pure
  cost, so build 231 skips them. Also: quick_test's `perf --states` needs whole state strings (`1i375` alone drops the base letters,
  run 399).

## 39. A lock wait: time it at the lock, and check it against the thread's span minus its CPU

- **Run:** `tools/cswait_states.py <stdout.log> --from-line <script end>` (`--build231` for that build's mis-scaled lines): the
  waiter's contended critical-section waits per state, with the holder's scheduler id and Enter lr in the raw `[CSWAIT]` line.
  Then `[CHAIN]`'s game span minus `[THREADCPU]` CPU bounds every wait together.
- **What it found (gameplay 23):** the main thread on the D3D lock 1.83 ms a replay (2.9 with both turn cuts off), held by sched 7
  in sub_824EB080; span 47.2 - CPU 42.8 = 4.4 ms off the CPU in all. hwprof's 19 % of samples ("~9 ms") was over-sampling.

## 40. A build change across sessions: match the windows by time, and read CPU a replay before ns per call

- **Run:** the default state's `[THREADCPU]` lines after the script, in both sessions, over the same seconds from launch (the scene
  changes with time: gameplay 24's main thread used 42-43 ms a replay before 470 s and 39-40 ms after 520 s). Compare the main
  thread's CPU a replay and all guest threads' CPU a replay first; ns per guest call only when guest calls per replay match.
- **What it found (gameplay 24 against 23, the PGO retrain):** main 42.6 / 42.0 / 43.2 ms against 42.8 / 42.5 / 43.0, all guest
  ~96 ms in both: no change. Guest calls per replay rose 5 % (293-299 k against 276-282 k), so ns per call read -5.7 % with no
  saving at the frame.

## 41. A flat thread: classify its samples before hunting a function

- **Run:** `tools/hwprof_classes.py <run folder> --elf <elf> --sched 0 --state <default state>`: blocked / runtime / guest code;
  guest code by place (entry, body, exit) and by the leaf instruction's kind; immediate-offset loads and stores by base register.
- **What it found (gameplay 24, main thread):** 67 % guest code, loads 61 % and stores 24 % of it, ~23 % on ctx (x0/x19), entry
  code 17 %, the top function 2.4 %: no function to rewrite; the levers are the clock and codegen. **Pitfall:** a guest function
  has two names at one address (`__imp__sub_X`, the weak `sub_X(PPCContext&, ...)`); naming by nm's first match put 24.7 % of
  the samples under "wrappers" until the tool preferred the `__imp__` name.

## 42. Price the GPU per pass and per program before choosing a cut; check what the plan already does

- **Run:** `tools/glpass_sum.py <stdout.log> --from <first level replay>` (mean draw and resolve ms a replay per pass index, or
  `--by sig` per target signature) and the `[GLGPU]   program` lines of the last frames (ms and draws per pixel shader).
- **What it found (gameplay 24):** the G-buffer pass 12.5 of 42.2 ms, its 8 resolves 2.2, one blended draw 2.6-3.9. The capture
  (`capture_passes.py`) shows the recorded list, where the G-buffer appears twice (two tiles); `[GLDRAW] ... untiled: 1 tile groups,
  ~550 tile repeats skipped` showed the plan already draws it once. **Rule:** read the plan's own counters before building a cut
  against what a capture shows.
- **Pitfall (build 235):** a held operation that every other operation flushes never survives a group with mixed work: the group's
  depth resolve, between the colour copies, flushed them in every frame (emulator run 410). Flush only on a real conflict (same
  target or destination), and print who flushed (`[REGIONHAND] held copies made early: <why>`) from the first build.

## 43. A clock or a cut that "gives little": find the next wall before judging it

- **What happened (gameplay 25):** the CPU at 1785 MHz gave +11 % frames/s, which looked small. `tools/chain_states.py` showed the
  game's span 46.6 -> 30.5 ms and present 0.9 -> 21.6 ms: the main thread got faster, and the GPU (42 ms) held the frame instead.
- **Rule:** read the chain spans per state (game span, wait for the previous frame, present, replay) next to frames/s; a cut that
  moves the wall shows its value only once the next chain is cut too.
- **Also seen:** a stage of `[GLPROF]` can grow while another shrinks by the same amount (`*`: resolve 0.5 -> 9.1 ms, fence 9.0 ->
  2.1): a wait for the worker moved, nothing was added. Compare the replay total before blaming a stage.

## 44. Find where a game setting from the data files lands in memory (build 237)

- **Find the key's string** in the decompressed image (`private/image.bin`, file offset = guest address - 0x82000000; whole
  strings only: the byte before is 0).
- **Two ways the code reaches it:** (1) `lis rX,hi` + `addi rY,rX,lo` in the generated code's comments (hi = (addr + 0x8000) >> 16
  as a signed 16-bit value, lo = addr - (hi << 16)); a scan over `private/gen/output_nv/ppc_recomp.*.cpp` that pairs an `addi` with
  a `lis` of the same register in the 60 lines before finds the comparing function; (2) a big-endian pointer to the string in the
  image: TT's text keys sit in tables of (string, handler) pairs, so the next word is the function that parses the value.
- **Then `tools/ppcdis.py <handler>`:** the store after the parse call gives the field (e.g. `sth r3,8([0x83123774])` for farclip).
  A value read only at load (the crowd LOD floats) needs the parse hooked to remember where it went; a live struct can be rewritten
  each frame, after checking that the value is still the one last written.

## 45. Does a fix do what it claims? Read its metric right before and right after it acts; and a capture's A/B state before blaming the build (240p)

- Program eviction printed "heap now N MB free" in the same line as the deletion count: 256 programs deleted and free 378 -> 378 MB.
  A trend over the session (free kept falling) could not separate "eviction works but growth is faster" from "eviction frees
  nothing"; the before/after pair at the action could. Log the metric at the action, not only on a timer.
- An estimate made by dividing a total by a count ("495 KB per linked program" = heap growth / links) is not a per-item cost: it
  moved to 171-260 KB in another session. Test it by removing items and watching the total.
- A visual bug in a capture: look up the A/B state at the capture's replay (`[ABCYCLE] state ... from replay N`) first. The "black
  circle in the sky" was taken in the farclip-800 state: the test's own letter, not a renderer bug.

## 46. A GPU A/B in free play: same draws, different scene time; read windows in order and GPU per draw (242p)

- Free play mixes scenes of very different GPU weight, and even a still view varies: in 242p the GPU went 28.7 -> 36 ms inside one
  default window with the same 3,300 draws. A state with 3 windows that happen to be light ones makes every other state look worse.
- Do: `tools/glgpu_windows.py <stdout.log> --base STATE` (windows in time order: GPU ms, draws, ms per 1000 draws; per-state mean of
  ms per 1000 draws with a 90 % interval). Check first that the letter can act at all: read what it writes (242p: soft shadows and
  god rays were already off, so `(` and `#` wrote nothing) and whether draws or passes change per state.
- Then ask whether the GPU holds the frame at all (`tools/span_states.py`: swap-to-swap against GPU and each thread's CPU a replay);
  242p: swap 55 ms, GPU 29-50, render thread 35 ms CPU: a GPU cut could not show in frames/s.

## 47. No thread's CPU reaches the frame: read the turn's held share and who waits for whom (245p)

- **Read together, per state, in a still view:** `[CHAIN]`'s "render idle when posted" (60/60 = the render thread is not on the
  path, however close its replay is to the frame), `[PARALLEL]` "turn held N %" in the heavy ticks and which threads wait for it,
  `[CSWAIT]` (the main thread's lock wait and its holder), `[THREADCPU]` of the turn threads (sched 7 + sched 1 + others).
- **What it found (245p, open world, 8,483 draws, 73 ms frame):** the render thread's replay was 66 ms but idle at every post; the
  turn was held 95-98 %, sched 7 waited for it ~40 % of the time; sched 7 + sched 1 = ~66 ms of turn CPU; the main thread (30 ms of
  CPU) waited ~40 ms on the D3D lock that sched 7 holds. The frame is the turn. Letters on the render thread (key memo, glthread
  pipeline) moved nothing, as this predicts.
- **Then split the turn** with `tools/hwprof_classes.py --sched N` per turn thread: guest code against our runtime (walk, record).
  245p: ~39 ms of the 66 were our walk and record.

## 48. The render thread waits in `_mesa_glthread_finish`: count the finishes per GL call in the emulator, then find the churn (runs 431-433)

- **Why the emulator:** hwprof on the console loses the GL caller (cut off the 8-frame stack in 91 % of 245p-turn's samples).
  `LSWTCS_GLSYNCLOG=1` counts every call glthread cannot queue (`[GLSYNC] per replay`, top 8 every 60 replays); the counts hold
  for the console, the times only rank. Run it with the console profile's diagnostics on (GPU timers query too).
  `tools/glsync_states.py <run> --tail N` gives them per A/B state.
- **Read it as a queue:** the replay's first finish waits for all of Mesa's queued work; the ones after find the queue nearly
  empty. A call with a high ms but count 1 a replay is that first finish; removing it moves the wait to the next one, so a cut
  shows only when every finish of the replay goes (or moves to the worker).
- **Object made every frame?** `glGen*` a replay in a still view means something is made and dropped every frame.
  `LSWTCS_GLFBOLOG=1` prints `[GLFBO]` (textures made / freed, framebuffers made, with size, format and caller offset from
  `fbo_log_now`: add its `nm` address, then `addr2line`). Run 432: the same two 1280x720 RGBA8 views got a new framebuffer on
  alternate replays, with no texture freed: a cache entry dropped (`forget_fbos_of`) for an object that lives on.

## 49. Every chain scales with draws: split the frame's draws by pass kind before cutting per-draw cost (246p-sync, build 248)

- **When:** the turn, the render replay and the main thread all grow ~10 ms per 1000 draws and no single runtime function is large
  (246p-sync: the biggest, pm4_extract_ib, ~9 ms of a 75 ms turn). Per-draw micro-cuts then give a few percent each; fewer draws
  cut every chain at once.
- **How:** `tools/glpass_kinds.py <run>` on a run with `[GLPASS]` (LSWTCS_GLDIAG=1): GL draws per replay by pass kind (shadow
  cascades, depth pre-pass, G-buffer, early scene render, other) and the median shares. 246p-sync's open world (~3,460 GL draws):
  shadows 36 %, pre-pass 17 %, G-buffer 25 %, a 512x512 scene render with a mip chain 17 % (probably the water reflection); the
  emulator's Prologue level: shadows 54 % (1,034 of 1,796). The pass list (`grep "[GLPASS] replay N "`) shows the resolve targets
  (the cascades land in a 960-wide atlas; the early render in 512x512 then 256 / 128 / 64).
- **Price before searching the game's knob:** skipping a kind's draws at record (build 248's `"` and `\` for the cascades) gives the
  price of our side (record, prepare, replay) in one console session; the game still issues them, so a cut through the game's own
  settings saves more (its code and our walk too). A knob in the serialized data can be a default that no instance overrides
  (242p's in-game shadow ranges `5 0 0 0 0` on every light desc), so check the logged values before building a letter on it.

## 50. A black (or wrong) frame on the console: diff its pixel shaders against a good frame's, then read the odd draw's units (build 251)

- **When:** a capture (ZL + ZR + right stick) shows the frame black or wrong but the frame still draws (`frames.log` draws normal).
  Resolve dumps (`res_*`) are raw tiled memory: no use for this.
- **How:** parse `[GLDRAWCAP] ==== replay N` blocks of each capture (draw index, vs=, ps=), take a good capture of a similar
  place, and list the composite chain's pixel shaders in both (LOTR: 1B9B267C composite, 5E91DF66 far blur, 4236C21C, 651C7D6C).
  A shader present in every bad frame and no good one, at the same slot (same targets, the same resolve after it), is the
  suspect; its record's unit list (`u0:f6 fmt6 256x256 dim1/1 ... RESOLVED|DUMMY|DIM-MISMATCH|NOT-TEXTURE`) says what it read.
  `DUMMY` = the decoder gave no texture (zeros). Build 251: the cutscenes' composite 23948A51 read a 3D LUT as `DUMMY` (the
  decoder refused `k3D`), so every such cutscene was black.
- **Before guessing a subsystem** (video, lighting): the `[CUTLOG]` hooks showed the FMV player opened only the load screen's movie.

## 51. Frames/s over a play session: count frame serials, not replays; tell areas apart by draws (build 251p's play session)

- **When:** a free play session (no A/B, no script) and the question "how fast is it in the open world / in a level".
- **How:** `tools/fps_stretches.py <frames.log>`: 30 s windows of frames/s from the second column (the game frame's serial; the
  first counts replays, which can repeat a frame), the slowest 1 s slot and the median draws. With no level names in the log,
  the draw count separates areas: LOTR's open world ~3,200-3,600 draws, a story level ~2,100-2,500 (`--from/--to` gives one
  stretch's mean). Windows with p10 of 1-5 are loads or first visits (shader builds): report them apart, not in the mean.
- **Comparing sessions in different places:** `tools/fps_by_draws.py a/frames.log b/frames.log` gives frames/s per 500-draw band;
  same band, same speed means a "faster" session was a lighter place, not a faster build. Check the pad (`[PADREC]` logs only
  changes: no lines = standing still) before reading a fast stretch as play.
- **Say what is unproven:** which area a stretch is, unless a capture, `[LOADEP]` or the player's notes name it.

## 52. Who holds the heap: `[BIGSITES]` call sites of big blocks, then symbolise the chains (build 253)

- **When:** heap free is low and `[HEAPGL]` "big blocks from newlib" is most of the heap in use.
- **How:** run with `LSWTCS_BIGSITES=40` (emulator `quick_test.py play --env LSWTCS_BIGSITES=40` is enough: the bulk is there
  from boot), take the last `[BIGSITES]` table, and pass each line's offsets to
  `aarch64-none-elf-addr2line -f -C -e <elf>` (in devkitPro's msys2 `/opt/devkitpro/devkitA64/bin`). The frames after the allocator
  name the owner (a Mesa path, ffmpeg's `av_malloc`, `threadCreate` for stacks, our own vectors).
- **Read it with the counts:** "N blocks, M made" tells a one-time pool (made = live) from churn (made >> live); a site with many
  equal blocks made at boot (build 253: 320 XMA decoders, ~25 used) is a candidate for making on demand.

## 53. Stutters by cause, then check the caches actually grow (build 254)

- **When:** "it stutters" with no other clue.
- **How:** `tools/hitch_causes.py <stdout.log>` sorts `[HITCH]` time by its largest replay part. If "program" leads, read
  `[NVC0DISK] ... N saved this session` and `[NVC0DEDUP] ... KB kept` at the end: 0 saved with ~16383 KB kept means the in-memory
  table is full (build 254: TCS's shared file filled it), and `cannot write` means the cache folder is missing. A warm session should
  load what the cold one saved and its `[GLPROG]` worker time per program should drop (emulator: 232 -> 102 ms).
- **Then split fence and plan (build 257+):** the same tool prints, per cause, the plan's parts (dead, clears, untile ms) and what
  each hitch's interval made (nvc0 translations new / from disk, buffers, textures, programs). A plan hitch with untile high is the
  untile planner; a fence hitch that made nvc0 translations points at the driver translating at first draw (glthread worker); one
  that made nothing is the GPU or the worker's queue. Emulator run 464: plan = untile, fence made nothing.
- **But first check the replay was the cause (build 259):** a hitch whose replay is under 30 % of the time lost is the game's own
  time (the tool files it as "outside the replay (game)"); read its file reads and busiest thread. On the console that was
  39-50 % of the time lost (streaming loads, decompression workers 8244C688), and it had been read as fence/plan/GPU wait.

## 54. A new player's first session, again and again; and where the shaders come from (build 262)

- **When:** judging stutters a new player meets (empty caches), without losing the card's warm caches.
- **How:** `LSWTCS_NEWPLAYER=1` puts the Mesa caches, the program list, `bopool.bin` and no translation cache in an emptied
  `sdmc:/lotr/newplayer`. With `LSWTCS_GLTIMING=1` each program prints compile and link ms (`[GLPROGT]`); the worker time per
  program in the last `[GLPROG] N compiled (M ms ...)` line is the number to compare (emulator, cold: 182 ms, warm 6 ms).
  `MESA_GLSL_CACHE_DISABLE=true` is the older way (also stops the nvc0 file, keeps the program list).
- **Where the guest shaders come from:** `LSWTCS_UCODEDUMP=1` appends each new microcode to `sdmc:/lotr/ucode_dump.bin`;
  `tools/ucode_where.py <dump> private/image.bin [files]` finds them byte for byte. Run 479: 38 of 453 in the executable; the
  rest are made at run time by the game's own HLSL compiler (TT's material shaders, ATI's compiler "AtiSSM" in the image), so
  no file on the disc holds them. `[SHADERNEW]` also prints the guest address now.

## 55. A load hitch "waiting for Mesa's GL thread": find what that thread waited on, by function, per window (build 264)

- **When:** `[GLSYNCLONG]` / `[GLSTALL]` say a GL call (MapBufferRange, BindBufferRange) waited seconds for Mesa's GL thread,
  and `[HITCH]` files it under upload or bind.
- **How:** symbolise the GL threads' top stacks per hwprof window (render and `mesa_worker`), then count one suspect
  function's samples in every window with `tools/hwprof_infunc.py <run> <elf> <function>`; samples per thread are ~8.7 ms
  each (60 s / ~7,000), not the nominal 2 ms. Pair each `[GPUSUBMIT] kickoff took N ms` with the `[HITCH]` after it to see
  what else ran (its `cpu ms` list).
- **Found (263p):** the render thread spent ~13.8, 5.3 and 2.0 s (windows 0-2, the level loads) in `nouveau_bo_ref`: libdrm on
  the Switch waits in a buffer's last release until the GPU is done with it, and Mesa frees buffers as soon as their fence is
  flushed, so each free drained the GPU (MapBufferRange 9.2 and 5.2 s). Play windows: ~0. 251p: 5.7 s in window 0. Build
  264 holds such buffers and releases them after a later submit sees the fence pass (`LSWTCS_BODEFER`, `[BODEFER]`).
- **Not explained yet:** in play, kickoffs of 1-2 s (`[GPUSUBMIT]`) with nothing in `nouveau_bo_ref`; 6 of the 12 of 1 s or
  more came with one guest worker (`guest_8244C688/8`) using 0.5-2.4 s of CPU in the same hitch (the guest threads have mask
  0xF on the forwarder launch, so they may run on core 3 beside the system services). Suggestive, not shown.

## 56. Time a guest function (and what it calls) with a hand hook

To learn what a guest function costs (not only how often it runs): add `PPC_FUNC(sub_X)` in `lotr_game_hooks.inc` that reads
`std::chrono::steady_clock` around `__imp__sub_X(ctx, base)`, and logs args (r3-r10, a key read with `PPC_LOAD_U32`), a hash of
the args for a repeat rate, and the time spent in an inner hooked function (difference of its running total across the call).
Then regenerate `lotr_fn_counts.inc` (`python tools/gen_fn_counts.py 82480000 82640000 82CA8000 82CAE000 --timed
tools/tick_prof_fns.txt`): the generator skips functions hooked by hand, so the counting wrapper does not clash. Map the
summary lines to `[LEVEL]` lines by log line number to split boot from level loads. Build 266 (runs 485-486) used it to show the
game's shader creates cost 0.3 ms a pair, which ended a cache plan.

## 57. Stutters by context, and a stuck system call found from the leaf of its samples (console 265p)

`python tools/hitch_context.py <stdout.log>` puts each `[HITCH]` in a load (`[LOADEP]` swap ranges with 1 MB+ read), a menu or
frozen scene (`[MENUPROBE]`, which also catches most cutscenes) or play, and lists the worst outside loads with their replay
parts and thread CPU. When a replay part is a wait (`fence`, "FenceSync waited for Mesa's GL thread"), pair it with
`[GPUSUBMIT]` lines by log order (the kickoff line comes before the `[HITCH]` that contains it). Then
`python tools/hwprof_leaf_under.py <run> <elf> nvGpuChannelKickoff --windows 1,2`: a leaf in an unnamed svc stub under `nvIoctl2`
means the process waits for the system service, not for its own code. Found with it: 265p's 0.5-15 s submits, 39.6 s a session.
Always check `[NX] env` first: a session without the requested lines answers none of the A/B questions.
For factors that cannot be A/B letters (thread placement, worker roles), `LSWTCS_MIXAB` rotates them in timed phases inside one
session and `tools/mixab_report.py` compares them per minute of each phase, with the loads column beside them (the stuck submits
follow the loads).

## 58. Find where a piece of game text lives before patching it

A memory scan for the text after it shows on screen (`LSWTCS_TEXTSCAN=N`: every N frames all mapped guest memory searched in
ASCII and UTF-16 both orders) can find nothing when the game keeps loaded text in an internal form. Scan the disc files instead,
in large chunks, with a loose pattern (`(XBOX|Xbox)(.{0,3})360` and the bytes between counted): LOTR's language table is a UTF-8
CSV in GAME.DAT that joins words with U+00AC (C2 AC, the LEGO fonts' non-breaking space), which no plain-space needle meets.
Then count the `[TEXTPATCH]` lines against the hits in the file (39 of 39 in run 492).

## 59. A system service that stops answering: what our process was doing, minute by minute

When a system call hangs with the hardware idle (`[KICKWATCH]`: the GPU's last fence done, a zero-timeout query blocked for seconds),
the service is stuck, not the device. First `python tools/hwprof_nvcalls.py <hwprof.txt> <elf> --windows 0,1,2`: which of our
threads were inside that service's calls at the time (a map or allocation call beside the kickoff would be the suspect). Then put
another resource's use per hwprof window beside the stuck seconds per window (time from `[CLOCK] t=...ms`, the same clock as the
window bounds): for 268p, samples in `fsFile*`/`fsFs*` per minute rose and fell with the stuck seconds (writes 1,500-2,000 -> ~0 s,
7,000-11,500 -> 11-28 s). A dose-response over windows is a lead, not a cause when loads bring both: make the suspect happen on
purpose in timed phases (`LSWTCS_SDSTRESS`) where nothing else does.

## 60. A cache format change: cold/warm pairs, on and off, then over the old format

A change in how a cache is written (build 270's packs) can lose entries silently: the game still runs, only slower the next
time. One `level` run says nothing (run 498 wrote 0 entries: everything was cached). The order that showed it works:
1. **Cold with the change** (`LSWTCS_NEWPLAYER=1`: an empty folder of its own): entries written, appends, failures.
2. **Warm over it** (`LSWTCS_NEWPLAYER=2` keeps the folder): entries read back ("from the pack"), bad CRCs, cut records.
3. **The same pair with the change off**: how many programs a warm run still compiles anyway (runs 502-503: 48 of 622). Compare
   the warm runs' new entries with that, not with 0: a cold run whose stalls let the script skip more of a scene leaves more
   new programs for the warm one (run 501: 221 new, all explained by the path taken).
4. **With the change, warm over the old format, twice:** the first writes only the new entries in the new format (no old-style
   file appears: count the folder's files), the second finds nothing new (runs 504-505: 0 new, 627 from cache).
Count the folders on the emulator's SD (`private/emu/ryubing-1.3.3/portable/sdcard/lotr/newplayer`) after each run.

## 61. A phase A/B whose lines carry no replay: bin by log position, match the phases, then read one cost across all sessions

`python tools/sdpack_report.py <stdout.log> --skip 2` (console 270p). The `[SDPACK]` phase lines give seconds only, so every
other line (`[GPUSUBMIT]`, `[HITCH]`, `[LOADEP]`, `[KICKWATCH]`) belongs to the phase whose end line follows it; a submit is "in a
load" when the replay last seen falls in a `[LOADEP]` swap range. Before reading the effect, check the phases are matched on
what drives the metric: here new entries (84 against 95 a phase) and loads (0.33 against 0.40). Then the effect with a 90 %
interval over phases (stuck submits +3.70 s a phase, +2.44 .. +4.95). Leave the boot out (`--skip`): it is one phase of its
own kind. Second move: when a cost grows with something that only grows (a cache folder), line it up across every archived
session (`for d in private/runs/console-*`): the boot reader's time per file went 16 -> 34 ms as `glprogs2` went 2,014 -> 3,184
files, a growth faster than the count that pointed at the folder itself.

## 62. Who uses the SD card: a census at libnx's calls, per thread and minute, then the minutes set against stuck submits

`python tools/sdio_report.py <stdout.log>` on a session run with `LSWTCS_SDIO=1` (console 272p). Wrapping libnx's own file
calls catches every library (newlib stdio, Mesa, the guest's file layer, our log). Read write *time* and the *longest* write
per thread, not bytes: 272p's log writer moved 1 MB a minute but spent 16-35 s doing it in ~1 KB writes, and `bg_files`
spent 15-22 s on two small lists rewritten as temp + delete + rename. Then compare minutes: few, short writes against no stuck
submits in play is a hint only (loads share those minutes); turn it into an in-session A/B (`LSWTCS_WRITEAB`, the same tool).
Also check the census for a cache that a fix was meant to retire: 272p's compile threads still opened ~1,600 Mesa files a
minute, which showed the migration had never run.

## 63. Guest code by what it waits on: the leaf instruction's base register, and samples on a function's first instruction

When a guest thread's profile is flat, classify each guest-code sample by its leaf instruction instead of by function: a load
or store through the context register (the prologue's `mov xN, x0`), through the guest base (`mov xN, x1`), through `sp`, or
through another pointer; then the context accesses by field offset (get the offsets from the cross compiler with
`offsetof`, since the config can keep every field). Then count samples on each function's first instruction: in 273p it was
9.6 % of the main thread's guest code, which is the cost of reaching code (instruction fetch), not whatever instruction
happens to come first (there, the quantum counter's load, which looked like a 5 % hot spot). A share like that points at code
layout (`tools/hot_order.py`), not at the instruction.

## 64. After any change to the generated code: does the PGO profile still match?

The game code compiles with `-w`, so GCC's "number of counters in profile data for function ... does not match" never shows and
the build looks clean. Take one unit's compile line from `build/switch-pgo3/CMakeFiles/GameCode.dir/flags.make` (defines,
includes, flags minus `-w`, plus `-include .../cmake_pch.hxx`), compile it to its own object path (the `.gcda` is found by that
path), count the messages, then put the object back. Build 276b: 381 of 1,280 functions in game_7, exactly those with flush
toggles; after the retrain, 0. A change that adds no branch (dirty_pages.py's marks) keeps the profile; one that removes or adds
branches (an `if` in an inlined helper) does not.

## Tools added for these

| Tool | What it does |
|---|---|
| `tools/placement_report.py` | Thread placement per A/B window; flags guest threads away from their start placement |
| `tools/glprof_states.py` | Render stages per state (`--list`: every interval in order) |
| `tools/hwprof_where.py` | One thread's samples inside one function, by source line or caller chain, weighted by count; `--inline N`: the inline chain of the N hottest addresses |
| `tools/ab_windows.py --skip-gaps 1.0` | Per-state frames/s; drops windows holding a capture's freeze; `--mode handheld\|docked` (build 217's `# mode` lines), `--to` |
| `tools/state_metrics.py` | Per-state `[GLGPU]` GPU ms and `gpu_load` from stdout.log |
| `tools/sharpness.py` | Laplacian variance of pictures (whole and 3x3 grid): the step where it drops is the pass that softens |
| `tools/capture_passes.py` | One capture frame's passes, clear rectangles and resolves; flags depth clears no draw uses |
| `tools/bench_report.py` | GPU bench rounds (`LSWTCS_GPUBENCH`): each change's GPU ms against the same frame drawn plainly |
| `tools/hwprof_infunc.py` | Samples per hwprof window and thread whose stack passes through a named function, with approximate seconds (recipe 55) |
| `tools/ucode_where.py` | Finds dumped guest microcode (`LSWTCS_UCODEDUMP=1`) byte for byte in the image or disc files (recipe 54) |
| `tools/hwprof_inclusive.py` | One function's samples split by the callee each went through, with the share its chains never reach (recipe 29) |
| `tools/tick_tree.py` | A guest function's direct callees N levels down, from the generated code (the list C1 times) |
| `tools/span_states.py` | Per state: `[GLSPAN]` GPU ms (draws..present, idle gap, swap-to-swap) and `[THREADCPU]` per thread (recipe 30) |
| `tools/tick_states.py` | Per state: `[TICKPROF]` root frame wall/CPU and its first-level parts (recipe 30) |
| `tools/edge_rows.py` | The last rows (or columns) of pictures: brightness and dark share, for edge bands (recipe 30) |
| `tools/tick_paths.py` | `[TICKPROF]` calling-context tree (build 224) folded to a median tree per state, and the paths with the most self time |
| `tools/vfbounds_strides.py` | `[VFBOUNDS]` over-reads by VS address: the stride each buffer fits exactly, and VS addresses with several microcodes (recipe 32) |
| `tools/vfbounds_states.py` | `[VFBOUNDS]` over-read frames and `[VSIMEM]` (draws given the IM_LOAD's copy) per A/B state (build 225, letter 0) |
| `tools/hwprof_under.py` | Inclusive hwprof samples per guest function of one thread, `--under FN`: only the functions below FN, any depth; `--list` for the timer list (recipe 33) |
| `tools/tick_flat.py` | `[TICKFLAT]` (build 227) folded to a median per state: own ms, inclusive ms and calls a tick per function at any depth; skip candidates for `LSWTCS_TICKPROF_SKIP` |
| `tools/threadcpu_fit.py` | Per-letter effects on one thread's `[THREADCPU]` CPU ms (and all guest threads' ns per call), a 2x2 or more with a time trend and a 90 % interval (recipe 36) |
| `tools/chain_states.py` | Medians of `[CHAIN]` spans per A/B state and the share of posts that found the render thread idle: which chain holds the frame (recipe 37) |
| `tools/cswait_states.py` | `[CSWAIT]` per A/B state: one waiter's contended critical-section ms a replay, per window and median; `--build231` rescales that build's lines (recipe 39) |
| `tools/hwprof_classes.py` | One thread's hwprof samples by class (blocked, runtime, guest code), guest code by place and leaf-instruction kind, and loads/stores by base register (recipe 41) |
| `tools/glpass_sum.py` | GPU ms per pass (draws and resolves) averaged over a run's logged replays, by pass index or target signature (recipe 42) |
| `tools/glgpu_windows.py` | `[GLGPU]` per A/B window in time order (GPU ms, draws, ms per 1000 draws) and a per-state mean of ms per 1000 draws against `--base` (recipe 46) |
| `tools/glgpu_parts.py` | `[GLGPU]` frame parts (GPU total, plain draws, clear rectangles, resolves) per A/B state from window medians, with a rough 90 % interval against `--base` |
| `tools/still_windows.py` | A/B windows in time order from frames.log (state, frames/s, draws, replay, camera turn/move): the still blocks to compare states in (recipe 47) |
| `tools/window_chains.py` | Per A/B window in time order: `[GLPROF]` stages, `[THREADCPU]` of render/main/sched 1/sched 7/Mesa, `[GLSPAN]` GPU and idle gap (recipe 47) |
| `tools/glsync_states.py` | `[GLSYNC]` (LSWTCS_GLSYNCLOG=1) per A/B state: glthread finishes per GL call, count and ms a replay, first line after each switch dropped (recipe 48) |
| `tools/glpass_kinds.py` | GL draws per replay by pass kind from `[GLPASS]` (shadow cascades, pre-pass, G-buffer, early scene render, other) and median shares (recipe 49) |
| `tools/hwprof_lines.py` | Runtime hot lines of one or more threads (`--sched 1,7`), named by the real function's line (inlines folded), and library leaves (memmove, memcmp, memset, memchr) by calling line; `--fn` narrows to one function |
| `tools/hitch_causes.py` | `[HITCH]` time lost by its largest replay part (program, fence, plan, gpuwait, ...), loads included (recipe 53) |
| `tools/fps_by_draws.py` | Game frames/s per 500-draw band for one or more sessions, loads left out (recipe 51) |
| `tools/fps_stretches.py` | Game frames/s from frames.log in time windows (frame serials), the slowest 1 s slot and median draws; `--from/--to` for one stretch (recipe 51) |
| `tools/mixab_report.py` | Per `[MIXAB]` phase (build 267): minutes, frames/s, loads, hitches, seconds lost and stuck submits per minute; the halves compared (recipe 57) |
| `tools/hitch_context.py` | `[HITCH]` per context (load, menu or frozen scene, play) with the worst outside loads (recipe 57) |
| `tools/hwprof_leaf_under.py` | Leaf functions of the hwprof samples under a function, per window and thread: blocked in a svc or busy (recipe 57) |
| `tools/hwprof_nvcalls.py` | Per thread, the nvservices / nouveau calls hwprof samples sat in (outermost) and their caller, per window (recipe 59) |
| `tools/sdpack_report.py` | Per `[SDPACK]` A/B phase (build 270): entries packed or files written and their time, loads, stuck submits (in a load or in play), hitches; A against B with a 90 % interval, `--skip N` for the boot (recipe 61) |
| `tools/sdio_report.py` | Per `[SDIO]` minute (build 272): card writes and their time (all, the log writer, `bg_files`), the longest write, creates/renames/deletes, stuck submits in loads and in play, hitch time; `LSWTCS_WRITEAB` phases A against B with a 90 % interval (recipe 62) |
| `tools/boot_ab.py` | One row per launch of an `LSWTCS_SDPACK_BOOTAB` session (build 272): the boot reader (files / pack), frame 300, stuck submits and hitches in the first 120 s; files against packs (recipe 62) |
| `tools/hwprof_hotinsn.py` | One function's hottest instructions in hwprof.txt with the instructions before each and the generated source line (recipe 63) |
| `tools/hot_order.py` | The section-ordering file for ld: the guest functions holding a share of several console sessions' guest samples, hottest first, with PGO's `.text.hot`/`.text.unlikely` names (build 276, recipe 63) |
| `tools/str_xref.py` | A string of the image: its address, big-endian pointers to it (with the next word, a handler in key tables) and the generated functions that build it with lis + addi (recipe 44) |
