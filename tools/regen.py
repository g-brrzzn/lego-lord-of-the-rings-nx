#!/usr/bin/env python3
"""Regenerate the recompiled C++ with this repo's XenonRecomp build.

Usage: python tools/regen.py [--out private/gen/<dir>] [--exe XenonRecomp.exe]

Writes a temporary copy of recomp/lotr_locals.toml (paths relative to private/, since XenonRecomp prefixes them
with the config's folder; chosen output folder) under private/, runs
XenonRecomp with it and XenonUtils/ppc_context.h, and saves the log next to the output as <dir>.log. Prints a summary
of the log: unrecognized instructions by mnemonic and switch-case-outside-function lines.
"""
import argparse, collections, os, pathlib, re, subprocess, sys, time

ROOT = pathlib.Path(__file__).resolve().parent.parent


def summarize(log_text):
    unk = collections.Counter(re.findall(r"Unrecognized instruction at 0x[0-9A-F]+: (\S+)", log_text))
    outside = len(re.findall(r"outside", log_text))
    other = [l for l in log_text.splitlines()
             if l.strip() and not l.startswith("Recompiling functions") and "Unrecognized instruction" not in l
             and "outside" not in l]
    return unk, outside, other


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", default="private/gen/output_locals_raw")
    ap.add_argument("--exe", default=str(ROOT / "XenonRecomp/build/XenonRecomp/XenonRecomp.exe"))
    ap.add_argument("--config", default=str(ROOT / "recomp/lotr_locals.toml"))
    a = ap.parse_args()
    out = (ROOT / a.out).resolve()
    out.mkdir(parents=True, exist_ok=True)
    cfg_src = pathlib.Path(a.config).resolve()
    text = cfg_src.read_text()
    def absol(key, base):
        nonlocal text
        m = re.search(rf'^{key}\s*=\s*"([^"]*)"', text, re.M)
        if m:
            p = (base / m.group(1)).resolve()
            rel = pathlib.Path(os.path.relpath(p, ROOT / "private")).as_posix()
            text = text.replace(m.group(0), f'{key} = "{rel}"')
    absol("file_path", cfg_src.parent)
    absol("switch_table_file_path", cfg_src.parent)
    text = re.sub(r'^out_directory_path\s*=.*$', f'out_directory_path = "{pathlib.Path(os.path.relpath(out, ROOT / "private")).as_posix()}"', text, flags=re.M)
    tmp = ROOT / "private/_regen.toml"
    tmp.write_text(text)
    ctx = ROOT / "XenonRecomp/XenonUtils/ppc_context.h"
    t0 = time.time()
    r = subprocess.run([a.exe, str(tmp), str(ctx)], capture_output=True, text=True, errors="replace")
    log = r.stdout + r.stderr
    (out.parent / (out.name + ".log")).write_text(log)
    unk, outside, other = summarize(log)
    print(f"exit {r.returncode}, {time.time()-t0:.1f}s, out {out}")
    print(f"unrecognized: {sum(unk.values())} ({len(unk)} mnemonics) {dict(unk.most_common())}")
    print(f"'outside' lines: {outside}")
    for l in other[:20]:
        print("  other:", l)
    return r.returncode


if __name__ == "__main__":
    sys.exit(main())
