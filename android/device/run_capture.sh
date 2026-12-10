#!/system/bin/sh
# On the device: boots an installed virtual Mac detached from adb and records what macOS
# sends the virtual GPU (HV_PVG_CAPTURE, android/host/pvg_capture.c). Nothing is drawn yet.
#   ./run_capture.sh [MACHINE_DIR] [CAPTURE_DIR] [RAM_MB] [CPUS]
# The guest's UART goes to CAPTURE_DIR/uart.log, hengevm's own output to CAPTURE_DIR/hengevm.log.
# Stop it with: kill $(cat CAPTURE_DIR/pid)
cd "$(dirname "$0")" || exit 1
DIR="${1:-mac}"
CAP="${2:-capture}"
RAM="${3:-2048}"
CPUS="${4:-2}"
[ -f "$DIR/machine.json" ] || { echo "no machine in $DIR"; exit 2; }
ECID=$(sed -n 's/.*"ecid": *\([0-9]*\).*/\1/p' "$DIR/machine.json")
mkdir -p "$CAP"
export HV_PVG_CAPTURE="$PWD/$CAP"
export HV_KERNEL_BOOT_ARGS="${HV_KERNEL_BOOT_ARGS:-serial=3 -v}"
setsid nohup ./hengevm --rom AVPBooter.vmapple2.bin --disk "$DIR/disk.img" --aux "$DIR/auxiliary.bin" \
    --ecid "$ECID" --ram "$RAM" --cpus "$CPUS" --boot-display "$CAP/boot-display.ppm" \
    > "$CAP/uart.log" 2> "$CAP/hengevm.log" < /dev/null &
echo $! > "$CAP/pid"
echo "started: pid $! (ECID $ECID, $RAM MB, $CPUS CPUs; logs in $CAP)"
