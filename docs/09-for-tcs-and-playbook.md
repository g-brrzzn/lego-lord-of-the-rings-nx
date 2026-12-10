# What LOTR found that TCS and the recomp playbook could use (kept from 9 December 2026)

Gains and techniques found here that the TCS port and the recomp playbook could reuse. Nothing here is written to `$TCS_ROOT`
or `$PLAYBOOK_ROOT` without approval.
Each entry says what it is, the evidence and its strength, where it lives here, and where it would go. Add an entry whenever a
change measures better on the console or a technique finds something; update its status when the evidence changes.

Status words: **measured** (console, 90 % interval clears 0), **suggestive** (console, not shown), **emulator** (works, speed not
measured), **method** (an analysis or test technique).

## For TCS (same runtime, same Mesa 20.1, same card)

| # | What | Evidence | Here | TCS today |
|---|---|---|---|---|
| T1 | **Shader-cache writes packed** into one append-only file per cache (Mesa's GLSL entries through `-Wl,--wrap=disk_cache_put,--wrap=disk_cache_get`; our saved programs in `program_list_save`); zlib level 1, CRC per record, 256 KB appends every 15 s and on HOME; torn tail cut at open | **measured** (270p, handheld A/B, a new player): stuck GPU submits 0.59 against 4.29 s a minute (+3.70 s, 90 % +2.44 .. +4.95), outside loads 0.02 against 3.57; 502 entries in 3.4 s of appends against 476 files in 134 s | `sd_pack.cpp`, build 270-271; progress log "Console 270p" | log141's `glprogs2/pack.bin` is a *read* pack, rewritten whole, off by default; new programs and Mesa's entries are still one small file each. TCS has slow submits in 42 of 43 handheld sessions |
| T2 | **The old files moved into the packs as they are read** (`LSWTCS_SDPACK_MIGRATE`), a 512 KB read-ahead for in-order pack reads, headers scanned in 256 KB reads | **emulator** (runs 507-510: reader 31.8 s -> 1.3 s for 2,007 programs); console 271p staged | `sd_pack.cpp`, `gl_backend.cpp` `read_list` | log141 wrote its pack on `bg_files` on core 3, which never finished on the console (run131); LOTR's `bg_files` is on core 1 and the appends completed in 270p |
| T3 | **A flat card folder costs more per file as it grows**: the boot reader's time per saved program went 16 -> 34 ms as `glprogs2` went 2,014 -> 3,184 files (109 s at 269p) | **suggestive** (across sessions, the reader thread not profiled) | progress log "Console 270p", recipe 61 | TCS's `glprogs2` has the same layout (1,962 files in run131: 25-30 s) |
| T4 | **Small-file writes drive the handheld stuck submits** (the GPU idle, a zero-timeout fence query blocked too: the GPU service as a whole stuck); appends to one file barely do | **measured** for the shader caches (T1); 268p per-minute dose-response; 269p `LSWTCS_SDSTRESS` one round each | `[KICKWATCH]` (build 268), `log_async.cpp` SDSTRESS | TCS closed its slow submits as "a known handheld issue"; its run131 showed boot *reads* do not cause them (20x variation at the same reads). Both fit: writes, not reads |
| T5 | **Mesa's `lsw_nvc0.bin` read through stdio with newlib's 1 KB buffer** (the edit in `mesa_nvc0disk_edits.py`, shared with TCS): ~4,300 reads for 8 MB at boot; a 256 KB buffer through `-Wl,--wrap=fopen` (or `setvbuf` in the edit itself) | **console** 272p: 0.067 ms/KB against 0.19-0.25 in 12 earlier sessions (~2 s off a boot of 14 MB); emulator 291 -> 51 ms | `sd_io.cpp` `LSWTCS_NVC0BUF` | the same edit, the same buffer |
| T6 | **`order.bin` / `levels.bin` rewritten every 32 programs used** as a temp file, a delete and a rename (9-12 small-file operations a minute in a warm emulator session) | **emulator** census; console census in 272p | `gl_backend.cpp` `note_program_use`, `note_level_use` | TCS has the same code (log70, log78) |
| T7 | **The async log writer writes every 50 ms in ~1 KB pieces** (`log_async.cpp`, from TCS): 272p 750-1,300 writes a minute, 16-35 s of card time, single writes up to 7 s; batched (quarter ring, 10 s, HOME) in LOTR 273 | **console census** 272p; A/B in 273p | `log_async.cpp` writer_main, `LSWTCS_WRITEBATCH` | the same file |
| T8 | **Our small card writes batched** (log rings written at a quarter full / 10 s / HOME; small lists saved once a minute in one write): console 273p A/B by minute, card write time 3.6 against 70.6 s a minute, hitch time 1.4 against 13.7 s (not shown once capture minutes are dropped) | **console** (card time shown; stalls suggestive) | `sd_io.cpp` `LSWTCS_WRITEBATCH`, `log_async.cpp`, `gl_backend.cpp` `lists_tick` | `log_async.cpp` is TCS's own |
| T9 | **The hot order's patterns miss PGO's sections**: TCS's `hot_order.ld` names `.text.__imp__sub_X` only; under `-fprofile-use` GCC puts hot functions in `.text.hot.X` and never-run ones in `.text.unlikely.X`, which the pattern does not match, so those stay where they were. `tools/hot_order.py` names all three and normalises several sessions | LOTR build 276 (layout checked: 1,940 of 1,942 under 5 MB); gain not measured | `tools/hot_order.py` | `make_hot_order.py`, `.text.X` only |

## For the recomp playbook (game-neutral)

Ported on 10 December 2026 (recomp-playbook guides 01, 03-09, 11, marked "(LOTR)"): P1-P11 and the measured items of
docs/04 (thread identity, waits, heap sizing, folders and file times, save container, XMA, clocks, cores, resolution, Xenos
replay details, method). The port's report tools stay here: they read this port's log lines.

| # | What | Evidence | Here | Playbook guide |
|---|---|---|---|---|
| P1 | **Never write many small files on the Switch's SD card while the GPU works**: pack caches into append-only files, batch the writes, flush on focus loss | T1, T4 | `sd_pack.cpp` | 07 (GPU, video, caches) |
| P2 | **Provoke the suspect on purpose, in timed phases, where nothing else happens** (`LSWTCS_SDSTRESS`: none / small files / appends) before believing a per-minute correlation | **method** (269p) | recipe 59, `log_async.cpp` | 05 (triage) or 11 |
| P3 | **A system service that stops answering**: report every channel's last fence while a submit hangs; a zero-timeout query that blocks too means the service, not the GPU; then line up our own resource use per minute beside it | **method** (268p) | recipe 59, `tools/hwprof_nvcalls.py` | 07 |
| P4 | **In-session A/B of a write path** (phase A one way, phase B the other, 60 s each), the report binned by log position when the phase lines carry no frame number; check the phases are matched on what drives the metric before reading it | **method** (270p) | recipe 61, `tools/sdpack_report.py` | the A/B section |
| P5 | **A cache format change: cold/warm pairs, on and off, then over the old format**, counting entries written, read back, compiled again | **method** (runs 499-510) | recipe 60 | 07 |
| P6 | **A "new player" mode** (`LSWTCS_NEWPLAYER=1`: empty caches in a folder of their own, the real ones untouched; `=2` keeps it for a warm second run): the first-session experience on demand, on the console and the emulator | **method** (build 262) | `gl_backend.cpp` `new_player_setup` | 05 or 07 |
| P7 | **One cost lined up across every archived session** when it depends on something that only grows (a cache folder): finds growth faster than the count | **method** (270p) | recipe 61 | analysis section |
| P8 | **Boot A/B over launches** (a counter file on the card; odd launches one way, even the other; the first launch that converts a cache left out): a boot is one sample, and TCS's boot stall varied 20x between launches at the same reads | **method** (TCS log141; LOTR build 272) | `sd_pack.cpp` `LSWTCS_SDPACK_BOOTAB`, `tools/boot_ab.py` | the A/B section |
| P9 | **Card traffic census at libnx's own calls** (`-Wl,--wrap=fsFileRead,fsFileWrite,fsFsCreateFile,fsFsRenameFile,fsFsDeleteFile,fsFsOpenFile,fsFileFlush`): per thread and minute, from any library (newlib, Mesa, the guest's file layer, logs); enabled after env.txt is applied | **method** (build 272) | `sd_io.cpp` `LSWTCS_SDIO` | 05 or 07 |
| P10 | **Samples on a function's first instruction measure code fetch**: count them before calling the first instruction (a counter, a stack store) a hot spot. 273p: 9.6 % of the main thread's guest code; the "hot" counter load was 83 % at instruction 0 | **method** (recipe 63) | `docs/06` 63 | - |
| P11 | **A generated-code change silently drops the PGO profile of every function it touches** when warnings are off (`-w`): check one unit without `-w` (recipe 64) and retrain if needed. LOTR 276: a header change (four inline methods made empty) dropped the profile of 30 % of a unit's functions | **method**, LOTR 276p (381 -> 0 after retraining) | `docs/06` 64 | - |

- **(277p, 9 December 2026)** In-session 5/8 against 3/4 internal scale on a pixel-bound handheld frame: +7.5 % frames/s (90 %
  interval +1.4 to +13.5 %), the median frame unchanged and the gain in the slow frames; a prebuild cap at boot (600 of ~3,200
  saved programs) freed ~150 MB with fewer compile hitches. Both apply to TCS if its handheld frame is pixel-bound; ask first.
