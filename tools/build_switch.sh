#!/bin/sh
# Configure and build the Switch NRO (build/switch/lotr.nro, 56.8 MB on 28 November 2026) with devkitA64, as TCS's docs/BUILDING.md does.
# Runs itself under devkitPro's MSYS2 bash when started from elsewhere (Git Bash):
#   sh tools/build_switch.sh [target] [extra cmake -D options...]     target: lotr_nro (default), lotr, GameCode
# Needs private/paths.env with TCS_ROOT=<the TCS checkout> (third-party sources used read-only, see CMakeLists.txt) and
# the generated code: tools/regen.py, then tools/passes/run_passes.py. At most 2 compile jobs (15 GB RAM).
set -e
if [ -z "$DEVKITPRO" ]; then
  # 28 November 2026: from Git Bash this re-exec fails (CMake sees the build folder as C:/... and refuses its cache). Works:
  #   /c/devkitPro/msys2/usr/bin/bash.exe -lc 'cd /c/Users/.../lotr360-nx && sh tools/build_switch.sh'
  exec /c/devkitPro/msys2/usr/bin/bash.exe -lc "cd '$(cd "$(dirname "$0")/.." && pwd)' && sh tools/build_switch.sh $*"
fi
ROOT=$(cygpath -u "$(cd "$(dirname "$0")/.." && pwd)")   # /c/... form, as in CMakeCache.txt (a C:/ form makes CMake refuse the cache)
. "$ROOT/private/paths.env"
TARGET=${1:-lotr_nro}
[ $# -gt 0 ] && shift
# LSW_BUILD_DIR (relative to the repository): another build folder, e.g. build/switch-pgo for the PGO builds (generate and use must
# share one folder: the .gcda names hold the object paths). Extra -D options only apply when that folder is configured the first time.
BUILD="$ROOT/${LSW_BUILD_DIR:-build/switch}"
if [ ! -f "$BUILD/CMakeCache.txt" ]; then
  "$DEVKITPRO/portlibs/switch/bin/aarch64-none-elf-cmake" -G "Unix Makefiles" -S "$ROOT/source/switch" -B "$BUILD" \
    -DCMAKE_BUILD_TYPE=Release -DLSW_DEPS_ROOT="$TCS_ROOT/source" -DLSW_DEKO_BACKEND=OFF \
    -DLSW_GAME_UNITY_BATCH_SIZE=5 -DLSW_GAME_PCH=ON -DLSW_RPMALLOC=ON -DLSW_GUEST_NONVOLATILE=ON "$@"
fi
cd "$BUILD"   # 28 November 2026: from another folder, CMake saw the build folder as C:/... and refused the cache
cmake --build . --target "$TARGET" --parallel 2
