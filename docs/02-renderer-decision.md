# Renderer: Mesa/OpenGL first, deko3d later (decision of 27 November 2026)

## The question

Should LOTR start on deko3d (the Switch's native GPU library) instead of the OpenGL-on-Mesa path TCS ships?

## What TCS measured (console, November 2026)

- **Deko3D study** (TCS `docs/reviews/CPU_ROADMAP.md`, 3 November): no large gain on its own.
  - Pixel shaders are the same code either way: deko3d's compiler `uam` is nouveau's codegen.
  - ZCULL can be had on Mesa, and gave nothing there (every depth-writing draw has an alpha test).
  - The part that could differ is per-draw CPU and driver cost.
- **Since run 102** (8 November), docked heavy frames are limited by the chain from the game's frame to the GPU:
  - render-thread replay 13-16 ms;
  - Mesa worker 10-12 ms;
  - the walker hand-off.
  deko3d removes most of the GL front end and driver CPU cost. So for docked, deko3d is a real lever: estimated up to
  about +20 % in heavy scenes, **UNVERIFIED**.
- **Handheld** is GPU-bound (pixel shaders about 60 % of the frame). deko3d does not change that; render resolution
  does.
- **TCS's deko prototype** (`source/switch/source/deko_backend.cpp`, 835 lines) is unfinished:
  - cold launch passed 0 of 3;
  - EDRAM and resource ownership are not done;
  - there is no shader compiler on the console: `uam` runs on the PC, and the game makes shader variants at run time
    (1,017 programs against 509 sources). Deko needs an offline catalogue covering every variant, or `uam` built for
    the console.

## Decision

**Start on the TCS Mesa/GL path.** Reasons:
1. **Reuse is the biggest saving.** The PM4 walker, recorder, Xenia shader translator, GL replay, resolve hand-over,
   tile merging, shader caches and every measured GL/Mesa fix carry over. The XDK changed (D3D9 21119 against 6132),
   but the GPU (Xenos) and PM4 did not. The game's D3D runtime emits the same packets.
2. **deko3d's gain is in docked CPU cost, which only matters once the game runs.** It cannot be measured for LOTR before
   then, and handheld (where most play happens) would not gain from it.
3. **deko3d's blockers are not LOTR-specific:** the shader catalogue, EDRAM and resource ownership. Solving them is a
   project of its own, best done once, shared by both ports.

## When to revisit

Build the deko3d backend when all of these hold:
- LOTR reaches bounded gameplay (milestone H2) on Mesa;
- a docked console session shows the render thread + Mesa worker on the critical path (`[GLSPAN]` idle gaps,
  render-thread CPU per heavy frame), as in TCS run 102;
- the shader catalogue question has an answer: offline coverage measured, or `uam` on the console.

**Design rule from day one:** keep the renderer behind TCS's existing frame ABI (`lsw_gpu_frame.h`, immutable frame
records). Never add a second frame or ownership model, so a deko3d executor can replace the GL replay without touching
the walker or the game side.

## Handheld lever to plan for instead

Render resolution, fixed and then dynamic. TCS analysis of 26 November 2026, **UNVERIFIED**:
- at 80 % per axis, about -18 to -22 % of heavy-frame GPU time;
- measure first with a scissor bench (80 % × 80 % of the viewport), about 1 h of work;
- TCS's renderer has only integer scale factors today (`DrawTarget::msx/msy` for MSAA). A fractional scale touches
  render targets, resolves, hand-over views, resolved-texture sampling, present and points/lines: 1-2 weeks.
