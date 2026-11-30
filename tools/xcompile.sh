#!/bin/bash
# Cross-compile NativeDock with Zig's bundled MinGW-w64 (syntax / API check on Linux).
# Usage: tools/xcompile.sh [link]
set -u
ZIG=${ZIG:-/tmp/zigpkg/ziglang/zig}
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
OUT=/tmp/nd-build
mkdir -p "$OUT"
SRCS=$(find "$ROOT/src" -name '*.cpp' | sort)
FLAGS=(-target x86_64-windows-gnu -std=c++17 -O1 -Wall -Wextra -Wno-unused-parameter
       -DUNICODE -D_UNICODE -DWINVER=0x0A00 -DWIN32_LEAN_AND_MEAN -DNOMINMAX
       -I"$ROOT/src")
rc=0
pids=()
for s in $SRCS; do
  o="$OUT/$(basename "$s" .cpp).o"
  "$ZIG" c++ "${FLAGS[@]}" -c "$s" -o "$o" > "$OUT/$(basename "$s" .cpp).log" 2>&1 &
  pids+=($!)
done
fail=0
for p in "${pids[@]}"; do wait "$p" || fail=1; done
for s in $SRCS; do
  n=$(basename "$s" .cpp)
  if grep -q "error" "$OUT/$n.log"; then
    echo "=== $n ==="; grep -E "error|warning: unused|note:" "$OUT/$n.log" | head -40; rc=1
  fi
done
if [ $fail -ne 0 ] && [ $rc -eq 0 ]; then rc=1; fi
if [ "${1:-}" = "link" ] && [ $rc -eq 0 ]; then
  # Resource script (icon + manifest) with Zig's bundled resource compiler.
  "$ZIG" rc /i "$ROOT/resources" /fo "$OUT/app.res" "$ROOT/resources/app.rc" > "$OUT/rc.log" 2>&1
  rrc=$?
  RES=()
  if [ $rrc -eq 0 ]; then RES=("$OUT/app.res"); else echo "=== rc ==="; head -20 "$OUT/rc.log"; fi
  "$ZIG" c++ "${FLAGS[@]}" "$OUT"/*.o "${RES[@]}" -mwindows -o "$OUT/NativeDock.exe" \
     -ld2d1 -ldwrite -ld3d11 -ldxgi -ldwmapi -lwindowscodecs -lshcore -luser32 -lgdi32 -lshell32 -lshlwapi \
     -lole32 -loleaut32 -luuid -lcomdlg32 -lcomctl32 -ladvapi32 -lversion > "$OUT/link.log" 2>&1
  lrc=$?
  if [ $lrc -ne 0 ]; then echo "=== link ==="; head -60 "$OUT/link.log"; rc=$lrc; else echo "LINK OK: $OUT/NativeDock.exe"; fi
fi
exit $rc
