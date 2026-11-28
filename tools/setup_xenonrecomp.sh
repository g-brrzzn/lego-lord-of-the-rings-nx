#!/bin/sh
# Copies XenonRecomp's six submodules (not in this repo's Git) from the TCS checkout, read-only there.
# Pins: XenonRecomp/PROVENANCE.md. Usage: sh tools/setup_xenonrecomp.sh [<TCS repo>]
# Without an argument the TCS checkout comes from private/paths.env (TCS_ROOT=...).
set -e
[ -f "$(dirname "$0")/../private/paths.env" ] && . "$(dirname "$0")/../private/paths.env"
TCS=${1:-$TCS_ROOT}
[ -n "$TCS" ] || { echo "no TCS checkout: pass it or set TCS_ROOT in private/paths.env"; exit 1; }
DST=$(dirname "$0")/../XenonRecomp/thirdparty
for m in fmt libmspack simde tiny-AES-c tomlplusplus xxHash; do
  [ -d "$DST/$m" ] && continue
  (cd "$TCS/XenonRecomp/thirdparty" && tar --exclude=.git -cf - "$m") | (cd "$DST" && tar -xf -)
  echo "copied $m"
done
