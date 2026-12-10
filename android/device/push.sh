#!/bin/bash
# From the PC: copies the Android build and the device scripts to the phone over adb.
#   ADB=/path/to/adb android/device/push.sh [DEST]   (default /data/local/tmp/henge)
# On Windows (Git Bash), local paths go to adb.exe in Windows form and the
# phone's paths are kept from MSYS's path conversion.
set -e
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
ADB="${ADB:-$ROOT/../toolchain/platform-tools/adb}"
DEST="${1:-/data/local/tmp/henge}"
B="$ROOT/build/android"
export MSYS_NO_PATHCONV=1
local_path() { if command -v cygpath >/dev/null; then cygpath -w "$1"; else echo "$1"; fi; }
"$ADB" shell mkdir -p "$DEST"
for f in hengevm test_classify test_jit_region test_operands test_jit test_mem test_mmu test_exc test_devices; do
    [ -f "$B/$f" ] && "$ADB" push "$(local_path "$B/$f")" "$DEST/$f" >/dev/null && echo "pushed $f"
done
for s in run_tests.sh install.sh; do "$ADB" push "$(local_path "$ROOT/android/device/$s")" "$DEST/$s" >/dev/null; done
"$ADB" shell chmod 755 "$DEST/hengevm" "$DEST/run_tests.sh" "$DEST/install.sh" "$DEST/test_classify" "$DEST/test_jit_region" \
    "$DEST/test_operands" "$DEST/test_jit" "$DEST/test_mem" "$DEST/test_mmu" "$DEST/test_exc" "$DEST/test_devices"
echo "on the phone: $DEST"
