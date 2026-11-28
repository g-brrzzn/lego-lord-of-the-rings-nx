"""Copy the TCS port's Switch platform layer and runtime into this repo, with a provenance line in each file.

Copies the Git-tracked files of `source/switch`, `source/LSWTCSRuntime` and the run profiles from the TCS checkout
(read only there) to the same paths here. Each copied text file gets one first line (after a shebang) naming its TCS
path and the date; LICENSE files are copied unchanged. Left out:
  - source/switch/icon.jpg            cut from TCS's cover art (game art stays out of Git)
  - source/switch/game_units.txt      TCS's unit grouping by its own hot guest calls
  - source/switch/hot_order.ld        TCS's section order by its own sampled guest functions (an empty file replaces it)
  - source/switch/tools/fold_recomp_output.py, make_nonvolatile_output.py   already in tools/passes/
Refuses to overwrite a file that exists here unless --force (after the first import, changes live in this repo's Git).

    python tools/import_tcs_sources.py [--tcs <TCS repo>] [--force]      (TCS repo default: TCS_ROOT in private/paths.env)
"""
import argparse, datetime, pathlib, subprocess, sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
SKIP = {"source/switch/icon.jpg", "source/switch/game_units.txt", "source/switch/hot_order.ld",
        "source/switch/tools/fold_recomp_output.py", "source/switch/tools/make_nonvolatile_output.py"}
SLASH = {".c", ".cc", ".cpp", ".h", ".hpp", ".inc"}
HASH = {".py", ".sh", ".cmake", ".txt", ".env"}


def tcs_root():
    env = ROOT / "private/paths.env"
    for line in env.read_text().splitlines() if env.exists() else []:
        if line.startswith("TCS_ROOT="):
            v = line.split("=", 1)[1].strip()
            return v if not v.startswith("/c/") else "C:/" + v[3:]   # MSYS spelling from build_switch.sh
    return None


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--tcs", default=tcs_root(), help="the TCS checkout (default: TCS_ROOT in private/paths.env)")
    ap.add_argument("--force", action="store_true")
    a = ap.parse_args()
    tcs = pathlib.Path(a.tcs)
    files = subprocess.run(["git", "-C", str(tcs), "ls-files", "source/switch", "source/LSWTCSRuntime",
                            "profiles/player.env", "profiles/emulator.env", "profiles/hardware-ab.env"],
                           capture_output=True, text=True, check=True).stdout.split()
    date = "27 November 2026"
    n = 0
    for rel in files:
        if rel in SKIP:
            continue
        src, dst = tcs / rel, ROOT / rel
        if dst.exists() and not a.force:
            sys.exit(f"{dst} exists; use --force to overwrite")
        dst.parent.mkdir(parents=True, exist_ok=True)
        data = src.read_bytes()
        suffix = pathlib.Path(rel).suffix.lower()
        name = pathlib.Path(rel).name
        note = f"Copied from the TCS port (lswtcs-nx), {rel}, on {date}."
        if suffix in SLASH or name == "CMakeLists.txt" or suffix in HASH:
            text = data.decode("utf-8", errors="surrogateescape").replace("\r\n", "\n")
            line = (f"// {note}\n" if suffix in SLASH else f"# {note}\n")
            if text.startswith("#!"):
                first, _, rest = text.partition("\n")
                text = first + "\n" + line + rest
            else:
                text = line + text
            data = text.encode("utf-8", errors="surrogateescape")
        dst.write_bytes(data)
        n += 1
    hot = ROOT / "source/switch/hot_order.ld"
    if not hot.exists():
        hot.write_bytes(b"/* Section order for the linker (tools/make_hot_order.py from a LOTR console profile). Empty until\n"
                        b"   LOTR has one; TCS's order named TCS's guest functions. */\n")
    print(f"copied {n} files from {tcs}")


if __name__ == "__main__":
    main()
