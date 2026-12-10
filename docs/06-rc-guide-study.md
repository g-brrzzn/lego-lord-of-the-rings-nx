# rc-guide links, checked against LOTR (1 December 2026)

The maintainer's list from the #rc-guide channel. TCS studied most of it on 6 November 2026 (`$TCS_ROOT/docs/reviews/CPU_ROADMAP.md`,
"torchlight-nx study", "renut-nx, katamari-nx and mkdd-nx study", "rc-guide material study") and adopted: PGO (-11 % main-thread
CPU per guest call), 460.8 MHz handheld GPU, guest memory without `volatile`, 2 MB guest pages, the fast address fold, hot-function
order. LOTR has these from TCS (PGO: build 188 p1, not yet measured on the console). This note covers what is new since, and what
the material means for LOTR's own bottleneck. Techniques only: nfsmw-nx, sa2-nx and the renut base are GPL-3; renut-nx and
katamari-nx show no licence. No code taken.

## What matters most for LOTR

**They run guest threads in parallel; LOTR serializes them.** nfsmw-nx (three cores at 90/99/93 % at 30 FPS), renut-nx and the
renut base run guest threads as real host threads. LOTR's level is bound by the turn: gameplay 6 measured ~150 ms of guest CPU a
frame, the turn held 98-100 % of the time, 3+ threads waiting 59-66 % of it. TCS's "Route 1" lists what must change; their docs
say how they did each part:
- atomics: `stwcx.` as a compare-and-swap of the reserved value. **Already so in LOTR's output** (`__sync_bool_compare_and_swap`).
- barriers: the generator drops `sync`/`lwsync`/`eieio`; ARM needs `dmb ish` there in parallel. renut: guest polling loops need
  barriers, or GCC makes them infinite (LOTR builds the non-volatile output, so this applies).
- kernel objects: one lock inside the stubs; critical sections on futexes (renut base census: 433 critical-section waits/s,
  0.15 % handle-lookup contention).
- waits: sleep/wake only under the lock, every wait with a timeout and a log (nfsmw: a lost wake-up and an untimed audio wait hung
  3 of 7 runs).
- libnx has one exception stack per process: concurrent faults swapped registers in nfsmw (fix: a pool of 8).
- Horizon priorities: only 0x3B is time-sliced; other priorities hold their core while busy (nfsmw platform notes).
- the GPU path: one walker at a time under a lock (TCS runs 17-18).

## Smaller items

| Item | Source, their number | LOTR | Verdict |
|---|---|---|---|
| EDRAM depth restore, 7e3 clamp, compressed depth decompressed before a read, resolves that keep their target, zero-level textures watched, DXT3A, invariant `gl_Position` for depth-equal passes | renut base "universal fixes" | depth restore found here independently (runs 238-242), 7e3 clamp is state `a` | Read `ultimate-fixes.md` as a checklist for the open picture faults (the depth-of-field blur) |
| Texture fingerprints backing off to every 32 frames | nfsmw: 66 to 4.2 us a draw (PC, menu) | the walk is ~55 % page hashing; TCS's `E` (age skip) shimmered | Only for texture pages, with a check sample; `quick_test perf` |
| Timers sampled 1 in 128 packets | nfsmw: per-packet timing was a quarter of the ring thread's CPU (PC) | the walk's per-packet clock reads not audited | Audit, cheap |
| Single-writer counters not atomic | nfsmw: 83,000 `fetch_add` a frame = 1.1 ms on the A57 | hot-path diagnostic counters not audited | Audit, cheap |
| No logging from hot threads; `log_level` warn | nfsmw issue 18 (no numbers) | async log, ~30 lines/s outside captures (gameplay 7) | Already fine |
| Codegen: REV64+EXT, dead ctx stores, read-only constants, single floats, flush-mode flow | renut: site counts; -0.73 % est. for constants; -22.8 % `msr fpcr` sites | TCS: one-TBL reversal neutral; flow proof under 0.5 % | Small; batch them, then retrain PGO (any codegen change drops the counts; SASRT lost 9 % FPS that way) |
| Machine copies, hand natives past katamari's gate (console profile, limiting thread, >= 2 %, removable cost) | renut base: copies in place -4.1 % game thread; natives 7-26 % of their own function | profile not taken in LOTR's level | After route 1 and PGO |
| PGO + LTO | renut base: +9.2 % FPS (SASRT) | p1 built | Measure on the console (gameplay 8) |

## Tools

- **sys-autopilot** (Atmosphère sysmodule, HTTP on port 4150, MCP endpoint): screenshots, a virtual Pro Controller, SD card
  list/read/upload/hash. Would let Claude copy builds and logs and drive console tests. Plain HTTP, LAN only, static token.
  The maintainer's install and decision.
- **In-game debug server** (SwitchWakerHD): TCP 6543 inside the game, log streaming, peek/poke, input, PNG capture, deploy with
  CRC. Ours to write if live logs or memory are needed beyond sys-autopilot.
- **ChanseyIsTheBest/ryujinx:** PRMT, quiet start, homebrew address-space fixes; nothing on the texture cache, so it does not
  explain open problem 2. No binary (build from source).
- sys-botbase, SaltyNX overlays: not needed (our counters and `LSWTCS_HWPROF`).

## Not now

- Rebasing onto the renut base (ReXGlue SDK + deko3d): another stack; the base has not run on a console itself.
- deko3d: LOTR's level is bound by the CPU turn, not the GPU.
- Media compression (H.265/Opus stand-ins: SA2 2,400 to 1,166 MiB): for release size, later.
- 3DS and GameCube guides, controller applet (co-op): later or not applicable.
