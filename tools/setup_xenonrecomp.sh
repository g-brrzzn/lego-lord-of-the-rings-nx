#!/bin/sh
# Copies XenonRecomp's six submodules (not in this repo's Git) from the TCS checkout, read-only there.
# Pins: XenonRecomp/PROVENANCE.md. Usage: sh tools/setup_xenonrecomp.sh [<TCS repo>]
set -e
TCS=${1:-$TCS_ROOT}
DST=$(dirname "$0")/../XenonRecomp/thirdparty
for m in fmt libmspack simde tiny-AES-c tomlplusplus xxHash; do
  [ -d "$DST/$m" ] && continue
  (cd "$TCS/XenonRecomp/thirdparty" && tar --exclude=.git -cf - "$m") | (cd "$DST" && tar -xf -)
  echo "copied $m"
done
