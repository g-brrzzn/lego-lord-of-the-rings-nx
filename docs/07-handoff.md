# Handoff: where the work stands and where it goes next (10 December 2026, build 280: the game's language from the Switch's; release 0.1.1 published)

For the next Claude session. Read `CLAUDE.md` and its reading list first; this file is the short "you are here". Update it
(not a new file) at each hand-over; the complete history stays in `progress-log.md`.

## Where it stands

- **Release 0.2.1 (19 December 2026): the web installer.** The NRO has no game shader; the installer page
  (`g-brrzzn/lego-lord-of-the-rings-nx-installer`, clone at `lotr-ultimate/installer`) makes them, the variants and the
  game folder from the player's disc. To make its release: `tools/make_release.py` there with `--train-dicts 131072` and
  every log that names run-time variants (progress-log, "Release 0.2.1"); test with `test/full_node.mjs --reference`
  and in Edge (not the app's browser pane: no nested module workers). Not yet on a console: the installer's card.
- **Build 280: the game's language** follows the Switch's system language (`LSWTCS_LANGUAGE=auto`, or a code; `en` = the
  old American English). 13 text languages, 4 dubbed cutscene tracks (eng, fre, ger, mex). Emulator: every mapping gives the
  expected game number (runs 556-565). On the console: the text and the voices in French, and a save across languages, not
  seen yet. Released as 0.1.1 (10 December 2026, run 566).
- **Build 275, staged 275p (replaces 274p):** `LSWTCS_GLPREBUILD=600` (boot builds only the first 600 saved programs; 273p built
  3,190 and never drew 2,603) plus `LSWTCS_GLHISTORY=30` for the pops. Read heap free and program waits against 273p; if no new
  waits, make it the default.
- **30 frames/s candidates (9 December, 273p numbers: p50 31.4 ms, p90 38.9, 24 % of windows over 33.3):** (1) the main thread's
  hottest guest functions in native C++ behind a guard (E1, doc 08; main 23.8 ms CPU a frame); (2) the game's busy-waits in its D3D
  layer as real waits (E4); (3) the walk/record per draw on the turn (put_block compare/copy, the zero fill, pm4_extract_ib ~20 %;
  idea 6 below); (4) GPU in the open world: the sky late (E5, ~3 ms), PS 4AC0A42C (4.2-4.6 ms for one additive draw), adaptive
  resolution for the p90 (A2). First step for (1)-(2): a fresh hwprof census of the main thread in the open world.
- **Build 279b: Load Game dates fixed** (NtOpenFile on a save folder + NtQueryDirectoryFile, both were missing); release 0.1.0
  rebuilt (NRO f6445b1c).
- **Build 279: LOTR's own save container** (it shared TCS's ID); LOTR's saves moved out of TCS's container at boot
  (`[SAVEMOVE]`); whether LOTR shows save dates is open (`[TIMEFIELDS]` on the console). Release 0.1.0 rebuilt on 279.
- **Build 278 (default): 5/8 scale (`9`) and `LSWTCS_GLPREBUILD=600` built in** (every measured frames/s gain in
  the default). Release 0.1.0's zip still to rebuild with the final NRO.
- **Build 277p run (console gameplay 277p, 9 December):** 5/8 scale +7.5 % frames/s, shown (a visual trade: undecided);
  `c` (PS 4AC0A42C off) nothing; open-world GPU bench: pixel-bound (pixels off -13.8 of 25.8 ms), resolve copies -5.2 ms every
  round (next GPU target); hot order + flush + PGO retrain: no CPU change against 273p; the prebuild cap: 436 MB free, 0 refused
  programs, fewer compile hitches (kept).
- **Build 276p (not run; in 277p): PGO retrained (the flush change had broken 381 of 1,280 functions' profile in a unit;
  check one unit without `-w` after any generated-code change).** Was: build 276 (not staged): the flush toggles compiled out (`LSW_FPCR_CONST`, NRO
  -2.3 MB; runs 525-526 clean) and the hot guest functions together (`LSW_HOT_ORDER`,
  `tools/hot_order.py`: 1,942 functions, 95 % of 8 sessions' guest samples, 4.31 MB). Emulator run 524 clean. Read on the
  console: ns per guest call and main-thread CPU against 273p. The main thread's guest code: guest memory ~46 %, context 27 %
  (arguments by design), 9.6 % on function entries (progress log, "by memory kind").
- **Memory reviewed (9 December, no build):** no leak, free heap levels off at ~200-330 MB since build 253; program waits 4 % of
  hitch time. Optional later: prebuild only the level's saved programs (~300-400 MB headroom). Next front: 30 frames/s in the
  open world (doc 08).
- **Build 274, staged 274p (progress log):** restaged without the A/B (not repeated; batching stays default). Was: `LSWTCS_WRITEAB` again (273p: card write
  time 3.6 against 70.6 s a minute; hitches 1.4 against 13.7 s, but only 2 + 2 minutes clean of captures: not shown). Read
  `tools/sdio_report.py` (captures left out). If it holds, the write batching stays default (on since 274) and the next card
  items are Mesa's nvc0 appends and the log's volume. `LSWTCS_GLHISTORY=30`: ZL + ZR pressed after a one-frame
  texture pop; read `hist_<replay>/` frame by frame (blurry-then-sharp = the game's mip streaming; black or wrong = ours).
  Memory is tight late in a session (279 MB free, 1,331 programs not compiled for low memory in 273p): worth a look.
- ~~Build 273, staged 273p:~~ (done)  one handheld launch, ~20-25 min of play. `LSWTCS_WRITEAB` alternates by minute
  our small writes batched (A) and as before (B); read with `tools/sdio_report.py` (stuck submits in play, hitch time). If A
  wins: `LSWTCS_WRITEBATCH` on by default, then look at Mesa's nvc0 appends (single writes of up to 6.7 s in 272p) and at log
  volume (XMA lines every 5 s). The first launch also packs Mesa's GLSL entries (272's migration bug): check `lsw_glsl.pack`
  grows and the compile threads' opens fall in `[SDIO]`. Defaults since 273: migration and `LSWTCS_NVC0BUF`.
- **272p analysed:** packs boot reader 2.8 s against 89 s from files; nvc0 load 0.067 against 0.19-0.25 ms/KB; our log and
  lists take 30-55 s of card write time a minute; one 10 s freeze in play in the minute of a 7.2 s log write.
- ~~Build 272 (progress log), staged 272p (replaces 271p):~~ (done, see above) six handheld launches. Launch 1 migrates the old caches into the
  packs, then odd launches read files and even ones packs (`LSWTCS_SDPACK_BOOTAB`; `tools/boot_ab.py` on the six log folders).
  `[SDIO]` counts every card call per thread and minute (`LSWTCS_SDIO`). `LSWTCS_NVC0BUF` reads Mesa's `lsw_nvc0.bin` with a
  256 KB buffer (emulator 291 -> 51 ms; 269p console 3.0 s). Launch 6 is ~10-15 min of play, docked after optional. Read:
  the boot table; `[SDIO]` in play (`order.bin`/`levels.bin` rewrites every 32 programs: batch them if they come with stuck
  submits); `[NVC0DISK]` time; hitches by cause in warm play (`tools/hitch_context.py`, `tools/hitch_causes.py`). If the packs'
  launches boot faster: MIGRATE on by default. If NVC0BUF's load is shorter: on by default.

- **Build 271 (progress log):** console 270p measured the packs: stuck submits 0.59 s a phase with packs against 4.29 s with
  files (90 % +2.44 .. +4.95 s; `tools/sdpack_report.py`, recipe 61), so `LSWTCS_SDPACK` is on by default. Next cost: the boot
  with old cache files (269p: the reader 109 s for 3,184 files, frame 300 at 122 s; per file 16 -> 34 ms as the flat
  `glprogs2` folder grew). `LSWTCS_SDPACK_MIGRATE=1` packs every entry read from an old file; a 512 KB read-ahead serves
  in-order pack reads. Emulator: reader 31.8 s from files -> 1.3 s from the pack. **Staged: 271p** (migrate on): two launches
  handheld, the second should boot much faster. If it does: MIGRATE on by default; then consider removing the old folders
  (a rename is one write; deleting is thousands). Docked stuck submits still never measured with writes.
- **Plan for the next console test (9 December, proposed; replaces 271p's two-launch request if accepted):**
  1. **Boot A/B over launches** (as TCS's `LSWTCS_BOOTAB`, log141): the first launch migrates; then launches alternate reading
     the old files and reading the packs (a counter file on the card), 5-6 launches to the open world, ~1.5 min each. Paired
     launches because TCS's boot stall varied 20x between launches at the same reads (run131). Answers: the reader's time and
     frame 300 (sure to drop), and whether the boot's stuck submits follow the reads (TCS: no, at 1,962 files).
  2. **A census of what we still write in play** (`[SDWRITES]` a minute by site: `order.bin`, `levels.bin`, `bopool.bin`, hwprof,
     logs, `lsw_nvc0.bin`, the packs): the A phases' last stuck submits sat in loads; see what is left to batch.
  3. ~~One perf A/B: `LSWTCS_GLPIPE=1`~~ **wrong: already measured in LOTR as state `$` (245p: frames/s equal, Mesa's worker +7-8
     ms CPU, a frame of latency; progress log "The pipeline `$` cut nothing").** The "never tried in LOTR" in idea 2 below was
     stale and was repeated; corrected on 9 December. The play part instead reads warm-cache hitches by cause.
  4. Optional ~10 min docked: stuck submits docked, and docked frames/s (not measured since 237p).
  Meanwhile, without the console: price the sky pass (`tools/glpass_sum.py`, docs/08 E5) and pick E1's first native functions.
- **`docs/09-for-tcs-and-playbook.md` (new):** the list of what LOTR found that TCS and the playbook could use; add to it at each
  measured gain or new technique (9 December). Written there only when asked.

- **Build 270 (progress log):** the shader caches packed into one append-only file each (`sd_pack.cpp`; Mesa via a link
  wrap, ours in `program_list_save` and the boot reader), off by default (`LSWTCS_SDPACK=1`). Console 269p (short,
  handheld): small-file test writes came with ~5 s stuck a minute in play against ~1.5 s without, one round each.
  **Staged: 270p** with `SDPACK_AB=60` and a new player (both phases write a lot): `[SDPACK]` phase lines give the stuck
  submits per phase. If A is clearly lower: SDPACK on by default; then consider moving the old files into the packs (boot
  reads ~2,000 small files each). Open: run 497's one-off emulator hang (learnings, open problem 10).
- **Build 269 (progress log):** console 268p found the stuck submits with the GPU idle and the whole GPU service unresponsive, and
  per minute they follow our SD card writes (shader caches at boot and in new areas, hwprof, logs). **Staged: 269p** with
  `LSWTCS_SDSTRESS=60` (none / small files / appends in turn) as `env.txt`: a quiet, warm area for ~15 min answers whether writes
  cause them. If small files do: pack or defer the shader-cache writes (Mesa's per-program files, our `glcache/*.bin`). Buttons:
  swap only in menus (`g_pad_menu`). GPU bench: 28.9 ms a frame handheld (fits 30 frames/s; stutters are what is left).
- **Build 268 (progress log):** menus confirm with the Switch's A (`LSWTCS_PADLAYOUT` default `auto`, as TCS); "Xbox 360" in
  all 39 lines of the language table (the ¬ separator, U+00AC); `[KICKWATCH]` reports each channel's last fence while a submit
  hangs 400 ms+ (is the GPU busy or idle?). **Staged: 268p** with the test env as `sd/lotr/env.txt` itself (MIXAB phases,
  `GLWAITMS=50`, GPU bench from 22 min): 265p and 267p lost their test lines three sessions running because the extra file was
  never copied over `env.txt`. Plan, in order: (1) stuck submits: read `[KICKWATCH]` + `tools/mixab_report.py`, then act on
  the cause (core 3, worker 1, or the GPU still busy); (2) program holds in new areas: `GLWAITMS=50` as default if it holds;
  (3) GPU bench -> the handheld 30 frames/s plan (`docs/08`); (4) crashes with corrupted game data: 265p's heap free list, and
  run 493's string compare (`sub_8242D760` from `sub_8249A1D8`, a garbage name pointer at entry+116, emulator, 92 s).
- **Build 265 (progress log):** `LSWTCS_CORE3AB=60` alternates guest threads between cores 0-3 and 0-2 and counts submits of
  100 ms+ per phase (`[CORE3AB]`). **Staged: 265p** (NRO bdf9de28; replaces 264p, never tested): two new-player sessions, with
  and without `LSWTCS_BODEFER=0`, both with `LSWTCS_CORE3AB=60`. Next for stutters: find the game's own shader compiler (an
  emulator hook on D3D shader creates), then decide on a compile cache; a smaller GLSL waits for the console numbers.
- **Console 263p + build 264 (progress log):** 263p played 10.5 min with no crash (the 262p black screen gone): 4.2 hitches of
  250 ms+ a minute in play (260p cold 10.8, 251p 6.9). The big load hitches (9.2, 5.2, 3.7 s) were Mesa freeing buffers the GPU
  still used: libdrm on the Switch waits in the last release (~21 s of the render thread in the first three minutes). Build 264
  holds those buffers and releases them after a later submit sees the fence pass (`LSWTCS_BODEFER`, `=0` off, `=2` test mode
  that defers every submitted buffer). **Staged: 264p** (NRO 154dc863); console: a new-player session with it and one with `LSWTCS_BODEFER=0`.
  Open: 1-2 s submits (`[GPUSUBMIT]`) in play, not explained (recipe 55).
- **Build 263 (progress log):** 262p hung the console at boot twice (black screen, HOME dead); the GLSL cache copy of build
  261-262 is the likely cause and is removed. **Staged: 263p** (NRO fe50081a). Fallback in the read-me: `LSWTCS_GLSLONCE=0`,
  `LSWTCS_GLWAITCOLDMS=0`.
- **Build 262 (progress log):** for new players: Mesa's GLSL optimised once (`LSWTCS_GLSLONCE`, -28 % worker time a cold
  program in the emulator), a bounded wait while builds are slow (`LSWTCS_GLWAITCOLDMS`, frames held instead of the game
  stopping), `LSWTCS_NEWPLAYER=1` test mode. Most guest shaders are compiled at run time by the game's own HLSL compiler, so
  no disc file can seed a first boot. **Staged: 262p** (NRO f7191fc7); console: a new-player session and a normal one.
- **Build 261 (progress log):** 260p's extra stutters were the cache folder move of build 254 (both caches empty: ~630 ms a
  program against 33 ms in 252p). 261 copies the old folder's caches into `sdmc:/lotr/mesacache` once (`LSWTCS_CACHEMIGRATE`).
  **Staged: 261p** (NRO 9a083097). New players still start cold: see "New players" below.
- **Console 260p, cold session (progress log, 8 December):** native inflate 0.30 against 0.97 ms a call (3.2x); the game's hitch
  time -60 % against 251p; programs 85 % of the time lost because both shader caches started empty (~630 ms a program). Waiting
  for a warm second session on the same card.
- **Stutters (progress log, builds 254-258):** the console's hitch time was programs 53/35 %, fence 14/23 %, plan 9/15 %. Done:
  shader caches in `sdmc:/lotr/mesacache` (254; the first console session after it is cold), LOTR's level names (255), the
  level's saved programs below the memory floor and re-read from the card (256), `LSWTCS_GLWAITMS` bounded wait (257, default
  off until the console says), `[HITCH]` lines with plan parts and what each interval made (257), worker 1 building saved
  programs during loading screens and menus (258, `LSWTCS_GLLOADHELP`), native inflate (260). **Staged: 260p** (NRO 45d4cf33). Its console session
  answers: hitches by cause vs 251p/252p (`tools/hitch_causes.py`), what fence hitches made, whether plan hitches are untile.
  Dropped after checking the record: nvc0 pre-warm draw, the pipeline `$`, the GPU bench (done), TCS's packed program file.
  Open: the nvc0 table's 16 MB cap needs our own Mesa build (the libraries are in the TCS checkout).
  **Re-read (build 259):** fence/plan/GPU-wait hitches were the game's own time (streaming loads: decompression workers
  8244C688, XAudio); console hitch time = programs 52/35 % + game 39/50 %. Next for the game part: host zlib for the guest's
  inflate (sub_8244B640): **done in build 260** (`tt_inflate.h`, TT's DEFLATE has types 0/2 swapped; identical output on
  every verified call, 2.6x faster in the emulator, `LSWTCS_NATIVEINFLATE=0` = the guest's code). `LSWTCS_GAMEARGS` passes
  engine switches (SOAKTEST showed nothing).
- **Debug strings (progress log, build 258 section):** no debug menu; engine switches (`SOAKTEST` likely dead); level-script
  commands `GoToNewLevel`/`CompleteLevel` at 0x82F0D204. To test later levels in the emulator, use a save with levels unlocked.
- **Heap (progress log "Who holds the heap"):** `[BIGSITES]` maps the big blocks: guest window 598 MB, Mesa buffers 553 (the
  512 MB `g_shm` mirror), textures/RTs 352, thread stacks ~190 (8 MB each), XMA decoders 182 (now ~20 with build 253), Mesa screen
  64. Build 253 staged (NRO b69ee4fd). Next candidates: which threads could take smaller stacks; whether `g_shm` can cover less.
- **Latest (progress log "Console play session of build 251p"):** cutscenes fixed on the console (3D LUT, build 251); 0 over-reads
  in 75 checked frames (fans: build 250's memexport fix, second clean session). Speed handheld while playing: ~27.9 frames/s at the
  open world's draw count (~3,400), ~34.8 at ~2,300 draws (a story level, most likely). **Open: a crash at 826 s** in Mesa's
  compressed texture upload (memcpy into an unmapped staging mapping, render thread, `create_texture`), during a texture burst
  with ~147 MB heap free. Build 252 adds the faulting mapping and the upload in progress to crash.log; next crash names them.
  Release 0.1.0 still held; its zip must be rebuilt with the final NRO.
- **Open problem: intermittent visual faults (progress log "Console 249p, second session").** 249p's first session (open world,
  not a story level) showed triangles fanning from the screen centre after the area load, with `[VFBOUNDS]` over-reads (0 in every
  other session); the second session had neither. Candidate: pages past a vertex range never tracked. Open world with the new
  default 20.1 frames/s (`<"` 15.4: overclock +30 %; `'` nothing; `|` +5.7 %; shadows on 17.3).
- **PRIORITY, the heap (progress log "Console open-world detail test analysed"):** long sessions still risk running out of host
  heap. Program eviction deletes programs but heap free does not rise (2395 deleted; free 796 -> 186 MB in 615 s handheld, then a
  plateau; no crash this time). The "495 KB per link" estimate was wrong. Find what grows: `[HEAPGL]` big blocks 1630 -> 2367 MB
  (Mesa BOs? textures ~186 MB, render targets ~180 MB) and small allocations. Steps: (1) emulator loop compiling and deleting the
  same programs, reading `lsw_heap_free_mb` (done, runs 424-426: deleted programs' memory IS reused by rpmalloc, a fresh compile
  after the deletes costs ~0.5 MB net instead of ~3.3 MB; the residue of ~0.5 MB per fresh program remains); (2) per-kind big-block
  counters over a session; (3) A/B eviction (`LSWTCS_GLEVICTMB=0`): it rebuilt ~700 programs (compile waits) for no visible memory gain.
- **248p-shadows analysed (progress log "Console test 248p-shadows analysed"):** open world still (~6,200 recorded draws): default
  16.62 frames/s, `"` 18.63 (+12.1 %, shown), `\` (near cascade kept) +7.9 %, `>` 21.23 (+27.7 %), `>'` = `>` (GPU 768 gives nothing:
  CPU-bound), `>'\` 22.88; heavier spot (~8,300 draws) 12.67 default, 16.86 with `>`. No state reaches 30. With `"` the render replay
  falls 9.7 ms, sched 7 5.2, Mesa 6.8, GPU 6.3, but sched 1 (the walk's parse) stays 18.1: the turn (46.4 ms) still holds the frame.
  No story level was entered (no large `[LOADEP]`). No shadows preferred: **`"` is in the default from build 249** (off:
  `LSWTCS_ABSTATES=MPSHBIkwregdqnbmyz1i375@*6<` or `LSWTCS_SHADOWSKIP=0`).
- **The game-side cascade cut failed (build 249, run 439; progress log "Build 249"):** NuLightDescNextGen's count +896 = 0 on every
  loaded and copied desc left 3 cascade groups (every desc has the dynamic-cascades flag +883 = 0, so that count is not read; 242p's
  ranges +752 changed nothing either). Reverted. The renderer's own cascade source is still unknown (sub_82538810 writes a similar
  block in another struct; not followed).
- **Staged: final test 249p-reflect (progress log "Build 249"; read-me `private/console/LEIA-ME.md`, copy
  `keep/LEIA-ME-reflect-249p.md`; request `keep/TEST_REQUEST_r249p.md`; NRO a5a492d0, env.txt d06fdcea; play env `env-jogo.txt`
  fda4e483).** The default is now no shadows + CPU 1785 (overclock approved). States every 20 s: default (`">`), `|`
  (the open world's 512x512 reflection render skipped; only after a frame with 100+ such draws: runs 440-441), `'` (GPU 768),
  `<` (1224 MHz), shadows back. Open world still ~3 min, a story level still ~5 min (name asked), free play ~3 min. Read: frames/s
  per state per place, the chains, `[EARLYSKIP]`, `[GLPASS]` `vp`, `[LOADEP]`, `[CLOCK]` (thermal drops at 1785?), the water's look.
  After it the repository is published with an honest README.
- **Where the frame's draws go (build 248, `tools/glpass_kinds.py`, recipe 49):** open world (~3,460 GL draws): shadow cascades
  36 %, depth pre-pass 17 %, G-buffer 25 %, a 512x512 scene render with mips (probably water reflection) 17 %; the Prologue level:
  shadows 54 %. Every chain scales with draws, so these are the cuts that move all three chains. The cascades are cut on our side
  (`"`, default from 249); the game-side cut failed twice (progress log "Build 249"); the 512x512 render is letter `|` (249p).
- **246p-sync analysed (progress log "Console test 246p-sync analysed"):** frames/s equal in all states (11.7 at ~9,800 recorded
  draws, 17.3 at ~6,070), as predicted. `;$` cuts the render replay 3-4 ms and the glthread waits 5.3 -> 0.4 ms a replay; `;` alone
  moves the wait to FenceSync. Both stay letters. The turn at ~9,800 draws: 75 ms (game code ~29, our walk/record/prepare ~46; no
  function over ~9 ms: pm4_extract_ib). `tools/hwprof_lines.py` (new) gives hot lines and library callers per thread.
- **Runs 431-434 (emulator): the render thread's glthread finishes.** The replay's first finish waits for Mesa's whole queue: a
  glGenFramebuffers every replay (a hand-over view's framebuffer dropped and remade), then FenceSync (arena and GPU-queue cap). `;`
  removes the first and the wait moves to FenceSync (2.3 ms in the emulator); `;$` leaves no finish a replay (2.6 -> ~0.15 ms).
  So `$` alone could not show in 245p. Recipe 48.
- **245p analysed (progress log "Console test 245p analysed"): the open world's frame is the guest turn.** Still views at 8,483 /
  8,907 / 11,160 recorded draws: 13.6 / 13.1 / 10.5 frames/s in every state (windows agree within 0.4 %). The key memo cut no plan
  time (off by default from build 246, source changed, not built yet); `$` nothing. The render thread is idle at every post (~7 ms
  of slack); the turn is held 95-98 % (`[PARALLEL]`): sched 7 39.4 + sched 1 26.3 ms CPU of the 73 ms frame, ~39 ms of it our walk
  and record; the main thread (30 ms CPU) waits ~40 ms on the D3D lock sched 7 holds. 242p's "render thread is the path" was wrong
  (docs/04 Mistakes, recipe 47).
- **245p-turn analysed (progress log "Console test 245p-turn analysed"):** still view at ~5,930 draws: default 17.1 frames/s, `>`
  (CPU 1785) 21.8 (+27.5 %, shown), `W` 11.4 (-33 %, shown loss: the game waits for the walk anyway; third loss for walking
  elsewhere), `W>` 14.7. At 1224 MHz three CPU chains tie: the turn 50.7 ms, the render replay 50.5 (CPU 35.6; ~15 ms waiting for
  Mesa's glthread: queue full and finishes), main 34.3 CPU + 19.4 lock wait. One chain cut alone cannot show. Superseded on the
  card by 246p-sync.
  Open: whether an opt-in "performance mode" (CPU 1785 in handheld, the player chooses it) is wanted; default stays 1224.
- **242p combined test analysed (progress log "Console combined test 242p analysed"):** in the open world soft shadows and god rays
  are already off, so `(` `)` `#` had nothing to cut; no letter changed draws or passes; GPU per state is noise (2-5 windows); the
  frame (55 ms) is held by the render thread (~35 ms CPU a replay) and Mesa's worker (~25), not the GPU (29-50 ms). No visible
  difference with `[` / `]` (not adopted); the card still has 242p and its env.txt (restore the play env.txt,
  hash 56c04d39..., before free play).
- **Emulator run 430:** `W` still works on build 245's code (0 crash lines, ~6,600 IBs off the turn per 5 s); no speed verdict in
  the Prologue. Build 246 is built (emulator runs 432-434) and 246p staged.
- **Next work, open world (docs/08 "The open world"):** all three CPU chains must fall together (-35 to -40 % at 1224 MHz).
  (1) The render chain: census done (runs 431-434), `;$` removes every finish a replay in the emulator; 246p-sync measures it on the
  console. Left: the queue-full waits (Mesa's worker is the GL chain's other half; E6 deko3d removes both) and `$`'s frame of latency. (2) The turn: cheaper walk and record per draw (B1:
  pm4_extract_ib 21.5 % of sched 1, gpu_record_draw_impl, gpu_shm_track, prepare_full, pack_floats); moving the walk elsewhere lost
  three times (run 232, gameplay 11, 245p-turn), so only less work counts. (3) The main thread's own 34 ms (E1). The plan (11-18 ms)
  split across two threads stays an idea. Earlier list, still valid:
  the render thread's replay (`[GLPROF]` bind 7.0 ms, program 4.5 ms a replay in 242p) and E1 guarded native replacements of the main thread; E5 price the sky pass (`tools/glpass_sum.py` on a capture); post-process volume
  flags only through the code that reads them (build 244's writes into PostEffect instances crashed the game, reverted; progress log
  "Build 244 (reverted)"); crowd at the Wii scale (zone +84 -> +92);
  E3 texture count vs heap; then E1 guarded native replacements.
- **Superseded (not run): 241p foliage and grass test** (`profiles/lotr-console-foliage.env`, read-me `keep/LEIA-ME-foliage-241p.md`):
  states default, `[` (alpha-tested textures +1 mip), `]` (+2), `{` (grass far clip x0.5), `}` (x0.25) every 20 s; the A/B toggle
  (L + R + left stick) holds `]` then `[` for a side-by-side look. Read: frames/s and `[GLGPU]` per state in draws-matched windows,
  `[DETAIL] grass` lines (are there patches in Hobbiton, what far clip), the verdict on the look. After it, the play env.txt
  goes back (`profiles/lotr-console-play.env`; if `[`/`]` is liked, put it in the play default).
- **Game knobs found, not used yet (progress log "Build 241"):** crowd zone `Quality Scalar (PS3/Wii)` (+88/+84) and
  `Max No. Krawlies` (+92) for battle levels; soft shadows (sample count, enable) and shadow map ranges; god rays quality;
  `tools/str_xref.py` finds a string's users.
- **Detail letters done, no effect:** farclip caps `.` `?` and crowd LOD `_` cut no draws even in the open world (draws-matched
  equal). The farclip is the projection's far plane, not a CPU cull: the cap clipped the sky (the reported black circle, shot_5758 in
  state `.`). Off everywhere. Fewer objects would need the game's culling or spawn counts (crowd size: spawner +92, not reached).
- **Visual notes (7 December):** foliage and capes jagged (no AA at 3/4 scale; alpha-to-coverage or post AA would cost
  GPU); black cutscenes (sessions 1-2) still not located.
- **On the card: 239p play build (progress log "Build 239"):** 238's eviction + unused preloaded programs evicted too, preload floor
  back to 512 MB, `[SPLIT]` (1 <-> 2 views) and `[PADS] player 2 pressed Start` lines, frames.log `# views N`. Split screen in
  session 1: 18.5 against 33 frames/s (draws doubled). Read per view count next time.
- **On the card: 238p play build (progress log "Build 238"):** idle GL programs evicted below 400 MB free (`LSWTCS_GLEVICTMB`,
  `LSWTCS_GLEVICTIDLE`); emulator-forced eviction ran clean (runs 415-416); console unverified. When its logs come: did a long
  session survive, `[GLEVICT]` counts, program-hold stutters after evictions, the heap trend; then the black cutscenes.
- **Session 1 explored (progress log "Play session 1 explored further"):** docked the main thread holds the frame (33.3 ms
  p50, replay 22); frame time ~+10 ms per 1000 draws (1000-2000 draws 50 frames/s, 3000-4000 26, 5000-7000 17.5). Capture 36846 (a
  cutscene, 29 s before the out-of-memory abort) is total garbage (stretched flat triangles): memory suspected, unverified; check
  cutscenes in 238p's logs.
- **PRIORITY (play sessions 1-2, progress log "Play sessions 1-2 analysed"): long sessions crash when the host heap runs out**
  (~23 min docked in the open world; 4.5 min when every saved program was compiled at boot). Linked GL programs keep ~495 KB each
  (~870 MB for 1750). Build program eviction under memory pressure (and/or cut the 495 KB a link keeps); then the stutters: shader
  compile waits are the largest (161 s of 23 min). Black cutscenes not located yet (need a time stamp or capture; then A/B `6`, `*`
  off). Co-op works (player 2 read). Docked co-op 19-30 frames/s. Mitigation on the card: `LSWTCS_GLKEEPMB=1200` in the play profile.
- **On the card now: a build to play (237p + `profiles/lotr-console-play.env`, progress log "A build to play"):** the default
  state alone, no script, no automatic captures, logs on, local co-op on (untested in LOTR). When its logs come back: frames/s
  by part of the game (open world!), handheld vs docked, co-op/split screen, audio, hitches, crashes.
- **Gameplay 26 analysed (237p, progress log "Console gameplay 26 analysed"):** the default `1i375@*6<` makes 24.98 frames/s after
  the script (1020 MHz: 21.92; 1224 = +14 %, shown). **The main thread holds the frame:** game span 38.7 ms, its own CPU 32.7, so
  ~6 ms of waits; GPU 30 ms and render replay 28 ms have room. 30 frames/s needs -5.4 ms of the main thread's span. The draw-
  distance letters did nothing in the Prologue (farclip there is 40000 = no clip, special 0, crowd LOD 2 floats): off; for the open
  world. **Nothing is staged now.** Best next steps, in order: (1) split the main thread's 6 ms of non-CPU time in its span at 1224
  (turn waits, the D3D lock, VdSwap; `[CHAIN]`, `[CSWAIT]` with `tools/cswait_states.py`, recipe 27) and cut the largest;
  (2) the main thread's CPU (32.7 ms; flat guest code, recipe 41): hwprof.txt of this session at 1224; (3) D4, a session in the
  open world (hub) with `-` `/` `:` to price distances there.
- **Next after gameplay 26 (docs/08 section D):** if a letter helps, try other scales (x0.7, x0.3) and follow the unexplored keys
  (`global_farclip` handler 0x8293B410, `Resolution LOD` sub_827EF6F8, `LOD Cross Fade Distance Factor` sub_82721030,
  `GadgetClipDistance` sub_82753718, `Use Override LOD Distances` sub_825BA468); D4: a session in the open world (the hub after the
  Prologue), where distances should matter more. Progress documented for a new session (6 December).
- **Gameplay 25 analysed:** `>@` +11.3 %, `<@` +6.1 % (shown): at 1785 the main thread fell to 27.4 ms of CPU and the GPU (42 ms)
  held the frame. `*` GPU -1.39 ms (shown), `@` render replay -7 ms (shown): both default in 236. Open: `*` moved a worker wait into
  the resolves (progress log). **Detail/draw distance:** the crowd LOD distances and draw distances are plain text in GAME*.DAT;
  plan in docs/08 section D (of interest: the game turns open world). Cutscenes and audio under play were never measured:
  the script skips cutscenes (a manual session would answer it).
- **Where the frame goes (gameplay 24):** GPU 42-45 ms, main 40 ms of CPU, render replay 38 + 2.7 ms: three chains at 43-45 ms.
  The main thread's guest code is flat (`tools/hwprof_classes.py`, recipe 41): 30 frames/s at 1020 MHz would need -25 % of it.
  6 December: clocks may be tested, but the non-clock cuts go on. GPU per pass (`tools/glpass_sum.py`): G-buffer 12.5 ms,
  its resolves 2.2, PS 4AC0A42C 2.6-3.9 (fill), clear rectangles 3.0 (memory-bound). Untiling already merges the G-buffer.
- **Gameplay 24 analysed (233p, handheld, 688 s):** `4` -1.7 % frames/s (shown loss: main +1.6 % CPU, lock wait -0.7 ms), `+`
  nothing (-0.2 %): both stay off. Default 21.16 frames/s after the script (20.43 over 248-465 s against gameplay 23's 20.19). **The
  PGO retrain did not change the main thread's CPU at the frame** (42.6 / 42.0 / 43.2 ms against 42.8 / 42.5 / 43.0 in time-matched
  windows); ns per call -5.7 % only because the scene made 5 % more calls. 233p stays the console build (profile matches the code).
  The render thread's replay (39.3 + 2.65 ms present) is now close to the 45 ms frame: cutting main alone stops paying near ~42 ms.
- **Gameplay 24 staged with 233p (handheld, 4-core forwarder):** build 232's code with the **PGO profile retrained on it** (run 404:
  the emulator, run 295's script, the default state only; the old profile in `private/pq-199`). States `1i375`, `1i3754`, `1i375+`,
  `1i3754+` (core 3 for the main and render threads; 100 us sleeps); `[CSWAIT]` per window. Read it with `tools/ab_windows.py`,
  `tools/chain_states.py`, `tools/threadcpu_fit.py --factors '4,+'` and `tools/cswait_states.py`; the PGO across sessions against
  gameplay 23's default (main 42.8 ms of CPU a replay, 344.1 ns per guest call). A winner of `4`/`+` goes into the default.
- **Gameplay 23 analysed (231p, handheld, ended at 465 s):** both turn cuts shown (sched 1 -4.6 % and -5.5 %, sched 7 -3.8 % and
  -2.5 % CPU; the main thread's D3D-lock wait -0.50 and -0.58 ms from 2.9 to 1.8 ms a replay); frames/s +3.0 % for both together
  (shown), 20.19 in the default. **The main thread's span (47.2 ms) is ~43 ms of its own CPU**: hwprof had overstated its waits
  (19 % of samples, ~9 ms "by share", against ~4.4 ms of span minus CPU). The next cut has to come from the main thread's own CPU:
  PGO retrain, then C2. `[CSWAIT]`'s ms were wrong in build 231 (divided by the running replay total; fixed in the source for 232,
  `tools/cswait_states.py --build231` rescales).
- **Build 231 (gameplay 23 staged, 231p, handheld):** two exact cuts on the turn threads that hold the D3D lock: the record's zero
  fill only over the head and tail (`&` = old), and the constant path (`=` = old: float constants packed by runs, 13 M packs checked
  equal; `put_block` skips compares that never match for VS floats, fetch and derived blocks). `[CSWAIT]` names the lock's holder
  (emulator: sched 7 in sub_824EB080 > 824EAD68, the main thread waiting in sub_824E5FB0). States `1i375`, `1i375&`, `1i375=`,
  `1i375&=`. **The PGO retrain (~2 h of machine time) is for 6 December, as chosen.**
- **Gameplay 22 analysed (230p, handheld, the full 15 min):** default 19.66 frames/s; `~` -0.2 % and `^` +0.6 % (neither shown),
  3/4 +3.8 to +4.0 % (shown). The clear-quad fix cut the render thread's replay 41.7 -> 27.1 ms and changed nothing in frames/s:
  **the main thread holds the frame** (`[CHAIN]`: the render thread idle at 100 % of posts, the game's span = swap-to-swap 49.5 ms;
  recipe 37). Its 49 ms: 42.7 ms of CPU plus ~6.6 ms waiting for the D3D lock, whose holder (sched 7) is busy running D3D code and
  the PM4 walk and record inside D3D's ring and fence waits, no longer waiting in VdSwap. 3/4 also cut all guest threads' ns per call
  4.1 % (shown). `^` stays off.
- **Last commit:** gameplay 21 analysed and build 230 (progress log's last two sections). **Gameplay 21 (229p):** `!` cut the main
  thread's CPU 4.0-4.6 % (shown; frames/s not shown), 3/4 +6.8 to +7.6 % frames/s (shown), the black-object fix and the Ring
  confirmed in the captures; the session ended at 516 s. The render thread's replay took 38-41 ms of wall at every scale: 65 % of
  its waits were Mesa glthread finishes forced by `clear_quad_issue`'s glGet calls. **Build 230:** `!` in the default
  (`LSWTCS_FPCRFIXED=0` = off); clear quads read apply_state's shadow instead of glGet (`~` or `LSWTCS_CLEARQUAD_GLGET=1` = old;
  65,536 checked equal, run 392); LOTR's memcpy 82C858A0 native (`%` or `LSWTCS_NATIVECRT=0` = old; 33.5 M copies equal, run 395).
  The emulator's composite was noise in runs 396-398 with or without either change, so build 229's verdict on `^` did not hold.
  **Gameplay 22 staged (230p, handheld, 15 min):** `1i375`, `1i375~`, `1i3756`, `1i375~6`, `1i375^`; captures of `1i375`, `1i375^`,
  `1i3756`.
- **Build 229 before it:** two cuts for gameplay 21. **`!`** (`LSWTCS_FPCRFIXED=1`;
  `tools/passes/flush_mask.py`, step 14 of `run_passes.py`): FZ stays off and the generated flush toggles never write FPCR
  (gameplay 20: 3.74 % of the main thread's samples at an `msr fpcr`); emulator: picture clean (run 389), no speed difference
  (run 391; its JIT does not price `msr fpcr`). **`^`** (`LSWTCS_RT7E3R11=1`): the 7e3 HDR target as R11F_G11F_B10F; it broke the
  composite in both emulator runs with it (388, 390), cause not found, out of gameplay 21. **Gameplay 21 restaged with 229p:** a
  2x2 of `!` and the 3/4 scale (`1i375`, `1i375!`, `1i3756`, `1i375!6`), captures of `1i375` and `1i375!6`.
- **Build 228 before it:** **the black objects fixed** (gl_rt.inc `texture_source`: a
  block-compressed fetch never takes resolved data; `LSWTCS_TEXSRC_BC=1` = old). The 2048x2048 DXT1 texture at 0D08E000 was
  sized at 4 bytes a pixel, so the 1280x720 resolve at 0D604000 counted as its row 699 and the texture became a black composed
  target: rocks and fallen objects in the level, the Ring in the intro drew black. Emulator: those objects textured and lit in
  the scene copy and in a clean composite (run 387, `--warm 90`; runs 384-385's composites were emulator noise, the known
  warm-up problem). The combo buttons alone no longer end the input script (`LSWTCS_SCRIPT_COMBOTAKE=1` = old). Gameplay 20 analysed
  before it (section "Console gameplay 20"): `+` -1.0 % not shown, `V` -5.2 % shown, the console's flat table.
- **Build 227 before it:** the timers' flat table of own time per function at any depth
  (`[TICKFLAT]`, `tools/tick_flat.py`), the tree at nine levels, `LSWTCS_TICKPROF_SKIP`; state `+` (the free main thread's 1 ms
  guest sleeps at 100 us; `LSWTCS_FINESLEEP=1`); env.txt lines up to 4,095 characters. Emulator runs 382-383: 0 crash lines; own
  time flat (largest 82522978 ~4 % of the frame); `+` took the update's sleep from 1.36 to 0.40 ms a frame (emulator).
  Build 226 before it: the stretched-triangle fix in the default (`LSWTCS_VSIMEM=0` = off),
  cheaper (no per-draw compare unless `LSWTCS_VSIMEM_COUNT=1`; repeated IM_LOADs matched by one memcmp); the timer tree thirteen
  levels deep (`kDepth` 14) with 42 more functions below 82811780 and 825C2D40; `tools/hwprof_under.py`. Emulator run 381: 0 crash lines; the deep timers time ~70,000 calls a tick and fill the node table, so 226 is not staged for the console as built.
  Before it, gameplay 19 analysed (section "Console gameplay 19"). Build 225: the side session merged, the fix as letter `0`;
  emulator run 380. Build 224 before it: the main-thread timers as a calling-context tree, seven levels below
  the root sub_8277D1D8, ~560 functions, ~0.75 MB, A/B letter `V` (or `LSWTCS_TICKPROF=1`), read with `tools/tick_paths.py`;
  `free_report` reads the clock once every 256 calls (`LSWTCS_FREEREPORT_EVERY=1` = old). Emulator run 379: tree whole, 0 crash
  lines. Build 224a before it: A1's viewport edges round as `sc_map` (the band; `LSWTCS_RESVPTRUNC=1` = old). Build 223: A1
  (states `8` 7/8, `6` 3/4, `9` 5/8, `LSWTCS_RESSCALE`) and C1. Default states `MPSHBIkwregdqnbmyz1i375`.
- **Gameplay 18 (223p, handheld) answered A1 and C1:** GPU draws..present 43.1 ms full, 36.2 at 7/8, 30.6 at 3/4, 26.0 at 5/8;
  frames/s 19.9 -> 20.8 / 21.0 / ~21-22 (+4-6 %, shown for 7/8 and 3/4): the GPU idles 10-20 ms and **the main thread holds the
  frame** (48-52 ms wall, ~42 CPU; 82769148 CPU ~20.6 ms and 82495BA8 ~20.5, ~95 % of it, at every scale). The turn (sched 7 ~25
  + sched 1 ~13 ms, one at a time) is right behind. One `GL_OUT_OF_MEMORY` after a scale change (heap top block 2 MB).
- **Console speed (handheld, level, still view, frames/s):** gameplay 13 (216p): bmyz 14.2, bmyz1 18.6; **gameplay 14 (217p):
  bmyz1 18.0, bmyz147 18.8** (147 against 14: +5.1 %, 90 %: +0.7 to +9.4). **Docked: never measured** (gameplay 14's docked
  part was not run).
- **Who limits the handheld frame (gameplay 14):** GPU 46-47 ms a frame (44.1 with 7), main thread span 47 ms in 1, 43.7 in 14,
  41.7 in 147 (CPU ~43 ms in all). With 7 the GPU and the main thread are close: a further handheld gain needs both.
- **State 7 (memory 1600 MHz in handheld) is in the default since build 220** (shown twice: +5.1 %, +8.2 %); it costs some
  battery; it can be turned off on request (`LSWTCS_ABSTATES=MPSHBIkwregdqnbmyz1i3`).
- **Main thread's lock wait (gameplay 15, state 7):** ~8.7 ms a frame on CS 83010AB4, while its holder (sched 7) sits ~7.4 ms a
  frame in VdSwap's one-frame-in-flight hold: in handheld that wait is the GPU bound, not CPU to cut (recipe 27).
- **The console launches from a sphaira forwarder with "CPU Cores: 4"** (process mask 0xF). Builds must keep working with mask 0x7
  (hbmenu); `4` falls back to 1 there.
- **Gameplay 16 analysed:** 5 +2.7 % from 300 s (shown; +0.9 % from the script's end, not load-matched), GPU idle gap 3.2 -> 0.5
  ms; handheld GPU now busy ~44 of ~46.5 ms. 5 is in the default (first built in 223). One clean session with TEXTKEEP. Captures still show the old stretched
  triangles; shadows changing size were also reported (not looked at).
- **Gameplay 19 (225p, handheld) analysed:** no crash. The capture combo ended the script at 78.7 s (pressed by hand); still
  view 270-640 s. Base 19.00 frames/s; `V` (timers) -2.2 % shown; `0` (fix) -0.9 % shown (sched 1 +0.8 ms; GPU -1.6 ms but the
  frame waits on the CPU); 7/8 +1.0 % not shown. Fix: 0.26 % of draws changed, over-reads only in base windows; band at 7/8 gone.
  Main tree: frame 53.5 ms wall; 82811780 8.4 and 825C2D40 4.5 sat at the tree's last level (inclusive, recipe 33); hwprof below:
  828110C0 75 % of 82811780 (a thin wrapper of 8280FDE8 > 8280EAA0), 825B8438 96 % of 825C2D40. Gameplay 17 (docked, 221p) was
  never run: docked is still unmeasured.
- **Gameplay 20 (227p, handheld) analysed:** the capture combo ended the script at 138.5 s (Ring cutscene); level from ~204 s;
  log ends at 405.7 s, no crash. Base 19.18 frames/s; `+` -1.0 % (90 %: -4.4 to +2.5, not shown; 4-5 windows a state); `V`
  -5.2 % (shown). Main ~42.9 ms CPU a replay (50.3 with `V`). Console flat table: no function over ~6 % of the frame;
  82522978 2.92 ms own, 82809C78 2.21, 8249F5E0 1.65; the render-list path ~9.4 ms inclusive. Captures: the Ring and rocks black
  (the bug fixed in build 228), no stretched triangles.
- **Gameplay 21 staged (228p, handheld, 15 min, `private/console/LEIA-ME.md`):** `...1i375` (default, with the black-object
  fix) and `...1i375+`, every 15 s; captures of both. The combo buttons alone no longer end the script. Read: the captures (no
  black rocks, fallen objects or Ring; `[TEXSRCBC]` lines), `ab_windows.py --from <script end> --skip-gaps 1.0` (`+` against
  base, ~2x gameplay 20's windows), base frames/s against gameplay 20's 19.18 (across sessions: suggestive only).

## New players: the cold first session (plan, 8 December 2026)

A new card has no cache: each program costs ~630 ms of worker time on the console (260p) against 33 ms warm (252p), and the
first hours need ~1,200-2,000 programs. Shipping caches is out (built from the game's shaders: game data). In order:
1. **Measure where the 630 ms goes** (one cold console session, or `MESA_GLSL_CACHE_DISABLE` + `LSWTCS_NVC0DISK=0` to fake it):
   time the GLSL front end (compile and link, Mesa's IR optimisation loop), the TGSI step and nv50_ir apart. With the GLSL cache
   only, a program cost ~95-115 ms, so the front end looks like ~500 ms: the main target.
2. **Cheaper GLSL to compile** (if 1 says front end): smaller generated source (`lsw_glsl_fold.h`, dead constants and branches
   out before Mesa sees them), fewer and shorter Mesa optimisation passes on first build. Check against picture dumps.
3. **No freeze for a cold program:** when the caches are cold, the bounded wait (`LSWTCS_GLWAITMS`, build 257) on by default, so a
   draw whose program is not ready is held for a few frames (short pop-in) instead of stopping the frame for 300-700 ms.
4. **More cores while cold:** worker 1 on during play, not only loading screens, while the cold queue is long.
5. **Research: a first-boot preparation step from the player's own disc:** find where the game keeps its shader microcode (the
   DAT files or the XEX), and the state combinations the game uses, so a "preparing shaders" screen can build them before play.
   Only numbers (hashes, combinations) could ship with the port, never shader code. Days of work, uncertain.

Status 8 December (build 262): steps 1-3 done, 4 needed nothing, 5 not feasible as planned (see progress log). Next for new
players: the GPU cost of GLSL-once on the console; caching the game's own HLSL compiles; a smaller generated GLSL
(redundant fetch-constant and endian code per vertex fetch) if the console's compile/link split says so.
Status 8 December (build 264): 263p's remaining big stutters for a new player were level loads waiting on buffer frees (fixed in
264, not measured on the console yet) and 1-2 s GPU submits in play (open; a test with the guest threads kept off core 3 would
check the one lead).
Status 8 December (build 266): caching the game's own shader compiles is dropped: the game builds its shaders from data at
0.3 ms a pair (emulator, runs 485-486), not with a costly compiler. What remains for new players is our side: 264/265p on the
console, then a smaller generated GLSL if the console's compile/link split says so.
265p's request now has a third session: the GPU bench (`LSWTCS_GPUBENCH=20`, normal caches, a level and the open world) to
re-price the handheld GPU per item under today's defaults (gameplay 15's prices predate no-shadows and 3/4 scale).
Status 8 December, 265p played (two sessions, the extra lines missing): the largest stutter is GPU submits stuck in nvservices
(39.6 s in 12 min; up to 14.8 s at boot), then program holds in a level new to the card. One crash: the game's main heap free
list corrupted (first time). Re-staged with ready-made env files (`env-sessao1/2/3.txt`): core-3 A/B + `GLWAITMS=50`, the same
without the loading-screen prebuild, the GPU bench.
Status 8 December (build 267): replaced by one session: 267p + `env-teste.txt` (`LSWTCS_MIXAB=60`: cores 0-3/0-2 x compile
worker 1 on/idle in 60 s phases; `LSWTCS_GLWAITMS=50`; the GPU bench from 22 min). Read it with `tools/mixab_report.py`, then
`tools/bench_report.py --from-replay` for the bench. `build/switch-pgo3` no longer carries `LSW_RELEASE_VERSION` (pass it for a
release).

## Open threads (check these first)

- **Asked 5 December, passed over twice (do not ask again unless it comes up):** the lowest acceptable scale from the captures (`private/console/gameplay18-capturas/`:
  full from gameplay 16, 7/8, 3/4, 5/8; the band in two of them is fixed in 224a), and whether gameplay 18 was closed at ~8.3 min
  (log ends at 500.5 s, right after the 31st scale change, no crash.log) or froze.
- **C1's tree (build 226, thirteen levels):** Emulator run 381 (emulator ms, inflated by ~70,000 timed calls a
  tick; the table filled): 82811780 calls 828110C0 only twice a tick; 828110C0 > 8280FDE8 loops 8280EAA0 x1,528 > 8280DE40 >
  82809C78 x588 > 822D0AE8 x569; 825C2D40 > 825B8438 > ... > 8249F5E0 > 82523758 > 82522978 (888 instructions). **Both leads end
  in 8249F5E0 > 82523758 > 82522978** (822D0AE8 calls 8249F5E0), and 822D0AE8 / 82522978 sat again at the last level (depth 13).
  The console's tree (gameplay 19, depth 7): 82769148 23.4 ms,
  82495BA8 22.8 (82811780 8.4, 825C2D40 4.5, 8273B658 4.8). The cut (C2) goes where the deep tree puts the own time: a native
  version of that code, or skipping work, each as a letter.
- **A2 (adaptive) without reallocation:** a change costs 200-340 ms on the console and fragments the heap (docs/08 A2's design:
  full-size storage, draw into the scaled part, samplers see only that part; needs a sample-width twin of the Mesa edit).
- **TICKPROF's cost:** gameplay 19: `V` -2.2 % frames/s (shown), main 46.7 ms of CPU a replay against 42.4. Keep them to a letter
  in sessions that measure frames/s; build 226 times more calls (deeper), so expect a little more.
- **The stretched triangles: fixed, in the default since build 226** (`LSWTCS_VSIMEM=0` = off). Gameplay 19: 0.26 % of draws
  given the IM_LOAD's copy, over-reads only in base windows, -0.9 % frames/s in build 225's form (shown); 226's cheaper form is
  not measured on the console. No manual capture fell in a `0` window: the next session's captures confirm the picture.

- **The driver crash is located** (side session, branch `claude/elated-knuth-be1637`, commit 2e0a917, merged into main for build 221):
  Mesa's old shader code segment re-acquired from the 3D bufctx TEXT entry after a resize; `LSWTCS_TEXTKEEP=1` removed it in 3 of 3
  forced emulator runs. Emulator run 349 (build 220) hit the same signature in the menus.

- **Also waiting:** a docked session some day (never measured). Idea 2b (higher GPU clock) is dropped: no clock above
  460.8 MHz in handheld. Check every log for `[BOSTALE] armed: mode 4` and any crash (TEXTKEEP; gameplays 16 and 18 clean).
- **The driver crash (open problem 3)** came back in gameplay 14 session 1 (131 s, level load): `nouveau_bo_del` with a NULL
  device <- `pushbuf_flush` <- `arena_fence`. 2 of ~15 console sessions. **Located 4 December (runs 342-348, progress log
  "Open problem 3 located"):** Mesa's old shader code segment, freed by a submit inside a draw's validation after a code-segment
  resize and taken back from the 3D bufctx's TEXT entry. Candidate fix `LSWTCS_TEXTKEEP=1` (merged into main for build 221, on in gameplay 16's profile; off by default in code; emulator: 0 of 3 forced
  windows crash); the proper fix is a Mesa edit (TCS side). Diagnostics: `LSWTCS_BOSTALE=1` (`=2` forces the window).
- **Where the console logs land:** copied from `sdmc:/lotr/logs/<date>` to `private/logs/<date>`, sometimes `glprogs2` beside it; find the
  newest with `ls -t private/logs`. A `crash.log`, if any, comes beside it. Move them into `private/runs/...` before analysing
  (a shell whose cwd is inside the folder blocks the move).
- **State 3's question:** on the console, rows 512-720 of the restored depth read 0.997 with the stale part (gameplay 14); in the
  emulator, skipping the part leaves them 0 (run 340). Gameplay 15's `[GLDUMPZ] draw ... 5E91DF66` lines in 1i3's capture
  answer it: (640,600) near the G-buffer's value = state 3 right, put it in the default; 0 = the composite lacks the second
  tile there too (look at `stitch_row` / the region's composition in gl_rt.inc).

## Gotchas met in this stretch

- Headless Ryubing ignores `Config.json`'s `system_language`: pass `--system-language NAME` (`quick_test.py` / `emu_run.py`).
- `quick_test.py --states` applies only to `perf`; for `play` pass `--env LSWTCS_ABSTATES=... --env LSWTCS_ABCYCLE=8`.
- `emu_run.py` stops at the script's `done`: `LSWTCS_SHOTSTATES` needs `LSWTCS_SHOTSTATES_ANYTIME=1` in emulator tests, and
  `LSWTCS_GPUBENCH_AFTER` never opens there.
- `hitch_report.py` takes the `stdout.log` path, not the folder; `hwprof_report.py --state` needs the full state name;
  `state_metrics.py` takes the run folder and `--from-replay`.
- Start `ab_windows.py --from` at the script's end (`[SCRIPT] done in N s`): the still view is load-matched.
- The emulator's process mask is 0x7 and its mode is fixed: states `4` and `7` can only be checked on the console.
- The console's build is the PGO one in `build/switch-pgo3`; rebuild it after any source change before staging.
- A `[GLGPU]` stamp holds everything since the previous stamp (recipes 22, 24): price a GPU cut from its own passes over many
  replays, or with the GPU bench.
- addr2line is `/c/devkitPro/msys2/opt/devkitpro/devkitA64/bin/aarch64-none-elf-addr2line.exe`.
- Edits with backslashes in C strings: the Edit tool, never a Bash heredoc.

## Next (after gameplay 23)

The frame is the main thread's 47 ms, ~43 ms of it its own CPU. 30 frames/s needs ~33 ms: -10 ms of main-thread CPU (with the GPU at
3/4 or adaptive, which already fits).
1. **PGO retrain (B3): done (233p, runs 404-405); gameplay 24: no change at the frame.** To redo it after code changes: `build/switch-pgo3` with `LSW_PGO=generate`
   (NACP `0.0.1-pgoN`), the emulator with `tests/scripts/lotr_train_emu.txt` and the default state alone (progress log, "PGO
   retrained"), copy the stream from the emulated SD's `lotr/pgo`, empty `private/pq`, `tools/pgo_merge.py <streams> --profile-dir
   private/pq`, `LSW_PGO=use`. ~40 min, ~10 min, ~7 min.
1b. **State 4: measured, a loss (gameplay 24: -1.7 % frames/s); stays off. Was:** the free main and render threads may also use core 3 (today mask 7: they
   share cores 0-2 with the turn and with core 2's pinned host threads, ~35 ms a frame of Mesa worker, XAudio, arena copy). In
   gameplays 13-14 it cut the main thread's span 8 % while the GPU held the frame; now the main thread holds it (47.2 ms span,
   42.8 CPU, ~1.3 ms unexplained), so it can show. A/B states default vs `4`.
2. **Main thread's own CPU (C2):** the render-list path (8280EAA0 > ... > 82522978, ~9.4 ms inclusive a frame in gameplay 20); with
   hwprof's flat profile, code generation for all guest code (guest-memory loads 26 %, entry/exit 19 % of samples in gameplay 6).
3. **The D3D lock (now ~1.8 ms):** smaller than thought; sub_824EB080 > 824EAD68 on sched 7. Further turn cuts (pm4_extract_ib,
   gpu_shm_track, put_block's copy) still shorten it, worth ~0.5 ms each at most.
4. **GPU bandwidth helps the CPU:** 3/4 cut ns per guest call 4.1 % (gameplay 22).
4b. **Shader program files on the card (from TCS):** LOTR keeps one file per GL program binary (`sdmc:/lotr/glprogs2`, 1,941 files,
   95 MB in the emulator); TCS traced its menu stutter (GPU submits stalling 100-600 ms) to the same layout and tests one zlib file
   in log141. Load times and hitches, not steady frames/s: port it if their console A/B shows it.
5. **Open answers** (scale floor; closed or froze) were passed over twice: do not ask again unless they come up.

## Ranked next ideas

**The goal (4 December): 30 frames/s stable in handheld, GPU at most 460.8 MHz (no higher clock: idea 2b is dropped).**
The plan with the budget per chain and the order is `docs/08-plan-30fps-handheld.md`; it supersedes the order below.

Handheld (GPU 44-47 ms a level frame; the main thread's span ~42-47 ms right behind it):
1. **Price the handheld GPU's work per item with the GPU bench first** (staged in gameplay 15, 300 s after the script, every 20
   s): resolves off, resolve copies off, copies with a clear after off, dead clears off, clear rectangles off, trivial pixel shaders, textures unbound, pixels off.
   `python tools/bench_report.py <stdout.log>`. Then cut the largest. Suspects from `[GLPASS]` (unpriced): the two 1280x720
   k_8_8_8_8 resolves at 1.63 ms each (passes 52 and 54; the composite 1B9B267C and far blur 5E91DF66 draws before them read
   0.04-0.08 ms, so their cost may sit in the resolve's stamp), the shadow passes' clears (1.45 + 0.42 + 0.43 ms; pass 19 is the
   unconverted 6-vertex clear #2186 right before clear #2187 on the same depth target, so one of them may be redundant), the
   G-buffer resolves' colour clears (`clr c1` on #821-823 and #1420-1422). The frame's list: `python tools/capture_passes.py
   <stdout.log> --capture N`. State 2 (dead depth clears) is built: ~0.1 ms, not worth a window on its own.
2. **Two frames in flight (`LSWTCS_GLPIPE=1`): measured in 245p as state `$`, no gain (this line said "never tried" until 9 December):** the render thread would plan frame N+1 while the GPU draws
   frame N (TCS hardware: median 39.7 -> 35.8 ms, p90 unchanged, one frame of input latency noticed). A latency trade: needs approval
   once gameplay 16's `[GLSPAN]` shows how long the GPU idles; check it in the emulator with state 5 off first (both touch the upload).
2b. **GPU clock in handheld (needs approval first):** the handheld GPU is the ceiling (~44 ms of work, idle ~0.5 ms with 5).
   Configuration 0x9222000B (CPU 1020, GPU 768, memory 1600 MHz) instead of 0x92220007 (GPU 460.8) as a new A/B state, the
   clock read back by `[CLOCK]`: more battery and heat on the device: needs approval. Whether apm accepts it in handheld is unverified.
3. **PS 4AC0A42C, 4.2-4.6 ms for one additive draw** (128 triangles over the screen): a lower-resolution pass would be a visual
   change (needs approval).
4. Internal resolution in handheld: built as A1 (build 223), measured in gameplay 18; the floor is decided on the captures.

Docked / CPU (main thread ~43 ms of CPU a frame; docked is likely bound by it):
5. **State 4 in the default** if a docked session shows a gain (gameplay 14's docked part was not run; handheld neutral twice).
6. **The walk's CPU on the turn** (docked): sched 1 ~85 % walk/record, sched 7 ~1/3; the turn ~80 % busy in handheld (estimate).
   Lines from gameplay 15 (share of sched 1's turn samples): `put_block`'s compare 5.3 % and copy 5.7 % (lsw_gpu_frame.h:159/164;
   more blocks matched by `cb_token` would skip both), the record's zero fill at `emplace_back` 4.7 % (kernel_stubs.cpp:7303;
   zero only the fields not always written), pad 1.8 %, get_shader's compare 1.8 %, pm4_extract_ib ~20 %. In handheld main's wait
   on CS 83010AB4 is mostly VdSwap's hold (recipe 27), so this is for docked. The async walker was worse (run 232).
7. **Core 3 for host threads:** `LSWTCS_CORE3=1` moves the XMA worker, file writer and log writer there; untested with the
   forwarder.
8. Main thread's own CPU (42.8 ms): hwprof per function in state 1 (recipe 17), the stretched triangles (VS 949E25BE, 2x
   over-read from the memexport copy), state `j` (job workers free; failed in runs 274/282/283).

## How to build and check

- Emulator build: `/c/devkitPro/msys2/usr/bin/bash.exe -lc 'cd <repo root, as a /c/... path> && sh tools/build_switch.sh lotr_nro'`
  (plain `sh` fails on a CMakeCache path mismatch). Never renormalise line endings (25-minute GameCode rebuild).
- PGO console build: in `build/switch-pgo3`, set `-DLSW_NACP_VERSION=0.0.1-rNNNp` with devkitPro's cmake, then
  `LSW_BUILD_DIR=build/switch-pgo3 sh tools/build_switch.sh lotr_nro` through the same bash.
- Emulator check: `python tools/quick_test.py play --secs 45 --env LSWTCS_ABSTATES=A,B --env LSWTCS_ABCYCLE=8` (~5-7 min).
  `docs/05-test-toolbox.md`. One emulator run at a time across sessions (check `tasklist | grep -i ryujinx` first).
- Timers: regenerate the wrappers with `python tools/gen_fn_counts.py 82480000 82640000 82CA8000 82CAE000 --timed
  tools/tick_prof_fns.txt` after changing the list (`tools/tick_tree.py --fn <root> --levels 3`; the root keeps id 0).
- Stage: copy the last `private/console/stage-pgoNNN.json`, edit name and play text, `python tools/stage_console.py
  private/console/stage-pgoNNN.json rNNNp`; hash the `sd/` files into `LEIA-ME.md`; keep the old read-me in `keep/`.

## Rules that bite (full list in CLAUDE.md)

- Commit, then push `main` (since 5 December; check the diff for game data and personal paths; never force, never side
  branches). Nothing installed or contacted without approval.
- Emulator fps are not console fps; claim a console gain only when the 90 % interval clears 0.
- Each new default keeps an off switch; measured defaults are not "pending decisions".
- Backslashes in edits: Write/Edit tools or a script file, never a Bash heredoc.
- Never shorten `progress-log.md`; new analysis moves go to `06-analysis-recipes.md`.
- At most 2 compile jobs.
- Price a GPU cut from its own passes over all logged replays (recipe 24) before building it.
