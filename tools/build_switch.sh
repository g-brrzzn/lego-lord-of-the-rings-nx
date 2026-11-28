#!/bin/sh
# Configure and build the Switch NRO (build/switch/lotr.nro, 56.8 MB on 28 November 2026) with devkitA64, as TCS's docs/BUILDING.md does.
# Runs itself under devkitPro's MSYS2 bash when started from elsewhere (Git Bash):
#   sh tools/build_switch.sh [target] [extra cmake -D options...]     target: lotr_nro (default), lotr, GameCode
# Needs private/paths.env with TCS_ROOT=<the TCS checkout> (third-party sources used read-only, see CMakeLists.txt) and
# the generated code: tools/regen.py, then tools/passes/run_passes.py. At most 2 compile jobs (15 GB RAM).
set -e
if [ -z "$DEVKITPRO" ]; then
  exec /c/devkitPro/msys2/usr/bin/bash.exe -lc "cd '$(cd "$(dirname "$0")/.." && pwd -W)' && sh tools/build_switch.sh $*"
fi
ROOT=$(cd "$(dirname "$0")/.." && pwd)
. "$ROOT/private/paths.env"
TARGET=${1:-lotr_nro}
[ $# -gt 0 ] && shift
BUILD="$ROOT/build/switch"
if [ ! -f "$BUILD/CMakeCache.txt" ]; then
  "$DEVKITPRO/portlibs/switch/bin/aarch64-none-elf-cmake" -G "Unix Makefiles" -S "$ROOT/source/switch" -B "$BUILD" \
    -DCMAKE_BUILD_TYPE=Release -DLSW_DEPS_ROOT="$TCS_ROOT/source" -DLSW_DEKO_BACKEND=OFF \
    -DLSW_GAME_UNITY_BATCH_SIZE=5 -DLSW_GAME_PCH=ON -DLSW_RPMALLOC=ON -DLSW_GUEST_NONVOLATILE=ON "$@"
fi
cmake --build "$BUILD" --target "$TARGET" --parallel 2
