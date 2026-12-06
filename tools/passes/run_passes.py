"""Run the generated-code passes on a fresh XenonRecomp output, in TCS's order, and record or check the result.

    python tools/passes/run_passes.py [--raw DIR] [--out DIR] [--nv DIR]        build out/ and nv/ from raw/
    python tools/passes/run_passes.py --check [...]                              byte-exact check

Defaults: raw = private/gen/m03 (tools/regen.py output), out = private/gen/output, nv = private/gen/output_nv.
raw is never changed. Steps (each tool has its own --check):

  1. copy raw -> out
  2. prepare_context.py        TCS's runtime-facing edits to ppc_context.h (PPC_HOST, dispatch table, GIL prologue)
  2b. timebase_mftb.py         mftb -> lsw_guest_timebase() (50 MHz; Horizon forbids reading cntvct_el0 at EL0)
  3. fold_recomp_output.py     every remaining `base + EXPR` through PPC_HOST
  4. check_empty_ops.py        0 empty operations expected (the generator implements every instruction; no fill)
  5. pass_livein_regs.py       registers passed to functions that read register locals first (SEH funclets etc.)
  6. tune_context.py           quiet float compares; --fold-fast (no region table); --vec-rev (constant shuffle)
  7. widen_guest_ptr_checks.py guard patches with fixed pointer ranges (none in LOTR yet: expects 0)
  7b. xma_mmio.py              XMA register stwbrx -> lswtcs_xma_mmio_store (the decoder sees kick/lock/clear)
  8. make_nonvolatile_output.py out -> nv: guest memory without volatile, barriers at loop headers and fences
  9. dirty_pages.py           nv: guest stores mark their 4 KB page (lsw_page_clean), stack stores excepted
 10. parallel_guest.py        nv: per-thread quantum counter (ctx.gil_ctr), hardware fences at sync/lwsync/eieio (state m)
 11. stack_fast.py            nv: stack accesses (r1 + N) as base + sp + N without the fold, sp a function-local copy of r1
 12. base_fold.py             nv: other `reg + N` accesses as base + fold(reg) + N (pointers share their fold)
 13. quantum_tramp.py         nv: the prologue's quantum call through an asm trampoline (leaf functions need no frame)
 14. flush_mask.py            nv: the FZ toggles read lsw_flush_mask (0 = FZ stays off, no `msr fpcr`; LSWTCS_FPCRFIXED, letter '!')

The manifest (private/gen/passes_manifest.json: SHA-256 of raw, out and nv files) is written after a build. --check
reruns 1-14 into a temporary folder and compares every file byte for byte with out/ and nv/, and the raw hashes with
the manifest. Generated code and hashes stay under private/.
"""
import argparse, hashlib, json, pathlib, shutil, subprocess, sys, tempfile

ROOT = pathlib.Path(__file__).resolve().parents[2]
P = ROOT / "tools" / "passes"
MANIFEST = ROOT / "private" / "gen" / "passes_manifest.json"


def run(*args, ok=(0,)):
    r = subprocess.run([sys.executable, *map(str, args)], capture_output=True, text=True)
    out = (r.stdout + r.stderr).strip()
    print(f"  {pathlib.Path(args[0]).name} {' '.join(str(a) for a in args[1:] if str(a).startswith('--'))}: "
          + (out.splitlines()[-1] if out else "") )
    if r.returncode not in ok:
        print(out[-3000:])
        sys.exit(f"{args[0]} failed ({r.returncode})")
    return out


def hashes(d):
    return {p.name: hashlib.sha256(p.read_bytes()).hexdigest() for p in sorted(d.iterdir()) if p.is_file()}


def build(raw, out, nv, report):
    if out.exists():
        shutil.rmtree(out)
    shutil.copytree(raw, out)
    run(P / "prepare_context.py", out)
    run(P / "timebase_mftb.py", out)
    run(P / "fold_recomp_output.py", out)
    run(P / "check_empty_ops.py", out, "--check")
    run(P / "pass_livein_regs.py", out, "--report", report)
    run(P / "tune_context.py", "--output-dir", out)
    run(P / "tune_context.py", "--output-dir", out, "--fold-fast")
    run(P / "tune_context.py", "--output-dir", out, "--vec-rev")
    run(P / "widen_guest_ptr_checks.py", out)
    run(P / "xma_mmio.py", out)
    run(P / "make_nonvolatile_output.py", out, nv)
    run(P / "dirty_pages.py", nv)
    run(P / "parallel_guest.py", nv)
    run(P / "stack_fast.py", nv)
    run(P / "base_fold.py", nv)
    run(P / "quantum_tramp.py", nv)
    run(P / "flush_mask.py", nv)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--raw", type=pathlib.Path, default=ROOT / "private/gen/m03")
    ap.add_argument("--out", type=pathlib.Path, default=ROOT / "private/gen/output")
    ap.add_argument("--nv", type=pathlib.Path, default=ROOT / "private/gen/output_nv")
    ap.add_argument("--check", action="store_true")
    a = ap.parse_args()
    if not a.check:
        print(f"passes: {a.raw} -> {a.out}, {a.nv}")
        build(a.raw, a.out, a.nv, ROOT / "private/gen/livein_report.txt")
        man = {"raw": hashes(a.raw), "out": hashes(a.out), "nv": hashes(a.nv)}
        MANIFEST.write_text(json.dumps(man, indent=0, sort_keys=True))
        print(f"manifest: {sum(len(v) for v in man.values())} files -> {MANIFEST}")
        return 0
    # check: each tool's own state, then a rebuild compared byte for byte
    print("tool checks on", a.out)
    run(P / "prepare_context.py", a.out, "--check")
    run(P / "fold_recomp_output.py", a.out, "--check")
    run(P / "check_empty_ops.py", a.out, "--check")
    run(P / "pass_livein_regs.py", a.out, "--check")
    run(P / "tune_context.py", "--output-dir", a.out, "--check")
    run(P / "tune_context.py", "--output-dir", a.out, "--fold-fast", "--check")
    run(P / "tune_context.py", "--output-dir", a.out, "--vec-rev", "--check")
    run(P / "widen_guest_ptr_checks.py", a.out, "--check")
    run(P / "dirty_pages.py", a.nv, "--check")
    run(P / "parallel_guest.py", a.nv, "--check")
    run(P / "stack_fast.py", a.nv, "--check")
    run(P / "base_fold.py", a.nv, "--check")
    run(P / "quantum_tramp.py", a.nv, "--check")
    run(P / "flush_mask.py", a.nv, "--check")
    man = json.loads(MANIFEST.read_text())
    bad = [n for n, h in hashes(a.raw).items() if man["raw"].get(n) != h] + [n for n in man["raw"] if not (a.raw / n).exists()]
    if bad:
        print(f"raw differs from the manifest in {len(bad)} files, e.g. {bad[:3]}")
        return 1
    with tempfile.TemporaryDirectory(dir=ROOT / "private") as t:
        t = pathlib.Path(t)
        print("rebuild into", t)
        build(a.raw, t / "out", t / "nv", t / "report.txt")
        diffs = 0
        for name, d, ref in (("out", t / "out", a.out), ("nv", t / "nv", a.nv)):
            h_new, h_old = hashes(d), hashes(ref)
            dn = sorted(set(h_new) ^ set(h_old)) + [n for n in h_new if n in h_old and h_new[n] != h_old[n]]
            dm = [n for n in h_new if man[name].get(n) != h_new[n]]
            print(f"  {name}: {len(h_new)} files, {len(dn)} differ from {ref.name}, {len(dm)} differ from the manifest")
            diffs += len(dn) + len(dm)
    print("byte-exact" if not diffs else f"{diffs} differences")
    return 0 if not diffs else 1


if __name__ == "__main__":
    sys.exit(main())
