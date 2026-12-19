# Console A/B for the legal-screen crop, and shader caches in the package (prepared 28 November 2026, nothing built or staged)

## 1. Multi-state crop A/B: CLOSED (console 4 showed the legal screen complete on hardware; the profile was removed; kept as a record)

Question for the console: does the cropped picture (only columns < 320 of the DXT1 texture) appear on hardware, and if so which switch removes it?
Emulator facts: FBO readback of RT0 is right; shader sampling, `glBlitFramebuffer` and `glGetTexImage` return the crop; Vulkan instead of OpenGL in Ryubing changes nothing (run 137).

What exists in the source (checked 28 November 2026, `gl_rt.inc`, `gl_backend.cpp`):

| Switch | In build 100? | Read when | Per-state at run time? |
|---|---|---|---|
| `LSWTCS_BLITFB` (framebuffer blit for the 1:1 copy) | yes (commit 4082c66) | `static const bool` at the first resolve copy | no: needs a letter that sets a global |
| `LSWTCS_RTRECREATE` (new storage for each colour target each replay) | yes (117fa8e) | `static const bool` at replay start | no: same |
| `LSWTCS_FORGETFBO` (default on; `=0` keeps FBOs of freed textures) | yes (0949998) | `static` lambda in `forget_fbo_on()` | no: same |
| `LSWTCS_RTH` (target height) | **no, build 107 only** (378e953) | lazy accessor, first use | no, and not safe to switch: targets are created at that height, and run 136 (1024) drew 0 px; leave it out of the A/B |

`ab_cycle_tick()` (`gl_backend.cpp` ~3339) only knows its letters (M A W Y D K t R G C P H X T N U L J Z F e g p d I k h w r n f B c q v E Q O o S); none of the four above. Unknown letters are ignored, so the profile runs on build 100/107 but all four states behave like `M`: useless there.

Needed in a newer build (small, no behaviour change at default; est. 30 lines):
1. Three globals (`g_blitfb_ab`, `g_rtrecreate_ab`, `g_forgetfbo_off_ab`, default from the env as now) replacing the `static const bool` reads, set in `ab_cycle_tick()` by letters `b`, `a`, `l` (all three free; `V` is taken by GLUNTILECHECK). `FORGETFBO` is read in `host_tex_free`, so a state change takes effect on the next freed texture.
2. The active state in the diagnostics: add `g_ab_state` to the `[GLRESOLVE]` and `[GLDIVERGE]` printf lines (and to the `shot_*.png` log line), otherwise a capture at replay 400 cannot be attributed to a state.
3. The capture replays (`LSWTCS_SHOTAT`) are fixed replay numbers; with a 20 s cycle in random order the state at each is arbitrary. Better: capture the first N replays of each state change (e.g. 3 replays after each `[ABCYCLE]` line) while the legal screen is up. Alternative with no code: `LSWTCS_ABTOGGLE=Mb,Ma,Ml` (L+R+click steps through) with the tester photographing each state, but the A/B cycle with logged captures needs no hands.

One command restages with whatever build is current (nothing is touched until it is run; `build/switch` must be the build that has the letters):

```powershell
python tools/stage_console.py private/console/stage-cropab.json cropab --read private/console/read.md
```

The config writes into the same `private/console/sd` mirror and `keep/`; run it only when the user is about to test (it overwrites the staged NRO and env.txt).
Without the code change (build 100): the alternative is one launch per setting through `env.txt` (`LSWTCS_BLITFB=1`, `LSWTCS_RTRECREATE=1`, `LSWTCS_FORGETFBO=0`: all in build 100), three extra 3-4 minute runs, which the tester finds costly.
Handheld mode (GPU-bound) is fine for this test: it measures a picture, not speed.

## 2. Shader caches in the console package

What the emulator runs write in `private/emu/ryubing-1.3.3/portable/sdcard/lotr/glprogs2/` (28 November 2026):

| File | Size | What | Valid on the console? |
|---|---|---|---|
| `xlate.bin` | 5.3 MB (249 translations) | guest shader to GLSL/bindings, written by the app's own translator (CPU only) | **Only for the exact NRO**: the header version is a hash of the NRO build ID plus the settings that change the GLSL (`gl_xlate_cache.cc`). Hardware independent, but any rebuild invalidates it, and a file from another build is discarded and started over at boot. So it must come from an emulator run of the very NRO that is staged. Load time in the emulator: 32.6 ms for 249 records; what it saves is the translation CPU time on first use, not the Mesa compile. |
| `*.glsl3` | 193 files, 13 MB total | GLSL text of every program the game used; the boot scan (`gl_backend.cpp` ~1111) queues them for compile before the game asks (`[GLPROG] ... 191 boot-queued`) | Plain text, hardware independent (they are inputs to Mesa). Whether a file from another build is still right depends on the translator output; not verified. Programs compile on a worker, so this removes first-use hitches, not the boot wait. |
| `order.bin`, `levels.bin` | 1.3 KB | use order and level lists for the boot queue | portable together with the glsl3 files |
| `mesacache/` (Mesa binary cache, `MESA_GLSL_CACHE_DIR=sdmc:/lswtcs/mesacache` in `gl_backend.cpp:195`: an absolute TCS path, so on the console it lands in `sdmc:/lswtcs/`, not `sdmc:/lotr/`; unverified whether that matters, worth a check of the card after the first run) | not produced by the emulator (no such folder; `[GLPROG] ... 0 from binary cache, 0 binaries written`) | compiled GPU binaries | No: tied to the Mesa build and the GPU (nouveau on the Switch), so it can only be made by a console run; the first console session creates it and later ones reuse it. |

Where the boot time goes is not measured: the black boot is >1 min on the console, and nothing here says how much of it is shader work versus reading GAME.DAT. Gain from shipping `xlate.bin` + `glsl3`: **unverified**; expectation: small for the first boot (translation CPU is 249 translations; the Mesa compiles of 191 queued programs, ~230 ms of worker time each in the emulator log, still happen on the console), larger for hitches in play. Only the console can show it (`[GLPROG]` and `[XLATECACHE]` lines in stdout.log).

Decision: **not added to the staging config.** Reason: the staged build (100) never wrote this cache and the files in the emulator tree come from build 107; `xlate.bin` would be thrown away at boot. After the next stable build is chosen, run it once in the emulator with the same NRO, then add to the config:

```json
"files": [
  {"src": "../emu/ryubing-1.3.3/portable/sdcard/lotr/glprogs2/*.glsl3", "dest": "lotr/glprogs2"},
  {"src": "../emu/ryubing-1.3.3/portable/sdcard/lotr/glprogs2/xlate.bin", "dest": "lotr/glprogs2"},
  {"src": "../emu/ryubing-1.3.3/portable/sdcard/lotr/glprogs2/order.bin", "dest": "lotr/glprogs2"}
]
```

(The stager copies by glob and verifies hashes; the SD tree grows by about 18 MB, 195 files.) Risk: a half-written `xlate.bin` from a killed emulator run (the log says "a cut record at the end dropped", handled by the loader).
