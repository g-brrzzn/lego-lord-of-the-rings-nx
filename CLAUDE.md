# LEGO The Lord of the Rings (Xbox 360) → Nintendo Switch: instructions for Claude

Read these first, in order:
1. this file;
2. `docs/00-feasibility.md`;
3. `docs/01-knowledge-from-tcs.md`;
4. `docs/02-renderer-decision.md`;
5. `docs/03-plan.md`;
6. `docs/04-learnings-and-problems.md` (what fixed things, mistakes not to repeat, open problems);
7. the end of `docs/progress-log.md`;
8. `docs/05-test-toolbox.md` (quick emulator test kinds, `tools/quick_test.py`: use the shortest kind that answers the question,
   only when a question needs it).
9. `docs/06-analysis-recipes.md` before analysing a console session or a run's logs (checks that found things: placement
   leaks across A/B windows, a metric over time before per state, hwprof call sites weighted by count, per-draw sharpness).
   Add to it when an analysis finds a new move worth repeating.
10. `docs/07-handoff.md`: where the work stands, what is staged for the console, the ranked next ideas. Read it right after
   the progress log's end; update it at each hand-over.
11. `docs/08-plan-30fps-handheld.md`: the plan for the goal (30 frames/s stable in handheld, GPU <= 460.8 MHz): budget
   per chain, GPU (resolution, adaptive, vertex fetch), turn and main-thread CPU cuts, order.
12. `docs/09-for-tcs-and-playbook.md`: what LOTR found that TCS and the recomp playbook could use. Add an entry at every
   measured gain or new technique; port only on request.

## What this project is

A static recompilation port, built the same way as our **LEGO Star Wars: The Complete Saga** port (lswtcs-nx):
- XenonRecomp turns the PowerPC code into C++, built for the Switch's ARM64;
- a runtime provides the Xbox 360's kernel, memory, threads, files, audio and input;
- graphics go through OpenGL on Mesa/Nouveau.
It is not an emulator.

**Since 0.2.0 the port is built on renut_nx_ultimate_base** (ReXGlue codegen, the Renut renderer on deko3d, the
SDK's Horizon layer), not on the TCS runtime: the layout below and docs 00-09 describe 0.1.x. The rebase's plan, runs and
timings are in `docs/ultimate-rebase-plan.md` and `docs/ultimate-rebase-timing.md`; building is `docs/building.md`; the
base's own docs start at `docs/README.md`. LOTR's game layer is `app/src/lotr_*`, its player settings
`app/katamari_switch.toml` (written as `sdmc:/switch/lotr/lotr.toml`) and the built-in ones `app/katamari_switch_defaults.toml`.

- Local paths (the TCS checkout, the playbook, the disc image) are in `private/paths.env` (not in Git): `TCS_ROOT`,
  `PLAYBOOK_ROOT`, `DISC_ISO`.
- The TCS port lives at `$TCS_ROOT` (github.com/lswtcs-nx/lswtcs-nx). **Read it freely; never write to it from
  this project.** Copy what you need into this repo, with a header comment naming the TCS file it came from.
- The game-neutral techniques are in `$PLAYBOOK_ROOT` (public: github.com/g-brrzzn/recomp-playbook).
  Guides 05 (emulator, crash triage), 07 (GPU, video, caches) and 11 (memory and threads) matter most here.

## Replies

- In Portuguese, plainly; say what is unverified.
- Brief updates with numbers:
  - how feasible it looks;
  - what fraction of a milestone is done;
  - once the game runs, performance relative to the previous build, measured on the console.
- Repo docs are in short, evidence-qualified English.
- **Public text is neutral, with no people in it** (docs, comments, commits, README, profiles): no chat words, no
  name, no "X asked / said / wants", and no stand-in agent ("the maintainer", "the user"). Decisions are facts:
  "No shadows in the default from build 249.", "Logs: gameplay 22." Author credits in the README stay.

## Rules (from the TCS port; each cost us time once)

- **Nothing is installed, published or contacted without explicit approval.** The remote is the private GitHub repo
  `g-brrzzn/lego-lord-of-the-rings-nx` (since 28 November 2026; renamed from `lego-lord-of-the-rings` on 7 December 2026). Since 5 December 2026 `main` is pushed after each
  local commit: check the diff for game data and personal paths first; never
  force-push, never push side-session branches.
- **No game data in Git:** XEX, DAT files, images, generated code, saves, keys and personal paths stay under
  `private/` (ignored).
- **Measure on the console.**
  - The emulator (Ryubing) only tells you "nothing broke".
  - One console pass has about ±10 % noise. Claim a gain only when the 90 % interval clears 0 (in-session A/B,
    load-matched); otherwise say "suggestive, not shown".
  - Across sessions, compare CPU by ns per guest call.
- **Handheld is GPU-bound, docked is CPU-bound** (the chain from the game's frame to the GPU). Say which mode a build
  needs before asking for a session.
- **Batch console tests:** one session answers several questions through in-session A/B switches (TCS:
  `LSWTCS_ABCYCLE` + state letters). Stage with a hash manifest and a test request (TCS `tools/stage_run.py`; generic
  version `recomp-playbook/tools/stage_console.py`).
- **Locate a crash before fixing it:**
  - the Ryujinx log's `PrintGuestStackTrace` and registers;
  - then `aarch64-none-elf-addr2line -f -C -i -e <elf> <offsets>`.
  No fix before the faulting instruction and the bad value are known. Keep the ELF of every tested build.
- **Announce emulator batches of about an hour or more** before starting (duration, and a shorter option). Watch runs
  for stalls and cut them when frames stop.
- **Edits containing backslashes** (`\n` in C strings) go through the Write/Edit tools or a script file, never a Bash
  heredoc: the heredoc silently breaks them.
- **Logs and runs:**
  - Keep the complete run history in `docs/progress-log.md`; never shorten it.
  - Archive analysed logs under `private/runs/runN-buildN`: ELF as a hardlink, NTFS LZX-compressed.
- **Defaults:** the default build includes every change that measured better; give each a switch to turn it off.
  Never frame measured defaults as pending decisions.
- **Build:** at most 2 compile jobs (15 GB RAM).
- **Concrete techniques** (measured on the console, or proven to work) are proposed for recomp-playbook. Write there
  only on request.

## Layout

| Path | What |
|---|---|
| `docs/` | feasibility, knowledge from TCS, renderer decision, plan, progress log |
| `recomp/` | XenonRecomp config (`lotr_locals.toml`) and `switches.toml` |
| `tools/` | this project's tools (switch finder, XEX imports, XDVDFS reader, XEX probe) |
| `private/` | not in Git: `default.xex`, the disc's file list, the decompressed image, generated code (`private/gen/`), logs |

The disc image (the user's own copy): `$DISC_ISO` in `private/paths.env`.
`tools/xdvdfs.py` lists and extracts it, with no download needed.
