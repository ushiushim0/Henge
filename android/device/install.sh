#!/system/bin/sh
# On the device: installs macOS on a new virtual Mac, detached from adb (the
# restore takes a long time, and the USB cable may come out meanwhile).
#   ./install.sh IPSW [MACHINE_DIR] [RAM_MB] [CPUS]
# The guest's UART (pl011), which shows the restore kernel's log (boot-args
# serial=3), goes to MACHINE_DIR/uart.log; hengevm's and the restore tools'
# own output to MACHINE_DIR/install.log. Watch with: tail -f MACHINE_DIR/*.log
cd "$(dirname "$0")" || exit 1
IPSW="$1"
DIR="${2:-mac}"
RAM="${3:-2048}"
CPUS="${4:-2}"
[ -f "$IPSW" ] || { echo "usage: $0 IPSW [MACHINE_DIR] [RAM_MB] [CPUS]"; exit 2; }
[ -f AVPBooter.vmapple2.bin ] || ./hengevm --fetch-rom AVPBooter.vmapple2.bin || exit 1
[ -f "$DIR/machine.json" ] || ./hengevm --make-machine "$DIR" >/dev/null || exit 1
ECID=$(sed -n 's/.*"ecid": *\([0-9]*\).*/\1/p' "$DIR/machine.json")
echo "installing $IPSW on $DIR (ECID $ECID, $RAM MB, $CPUS CPUs)"
export HV_RESTORE_BOOT_ARGS="${HV_RESTORE_BOOT_ARGS:-serial=3 -v}"
export TMPDIR="$PWD/$DIR"
setsid nohup ./hengevm --rom AVPBooter.vmapple2.bin --disk "$DIR/disk.img" --aux "$DIR/auxiliary.bin" \
    --ecid "$ECID" --ram "$RAM" --cpus "$CPUS" --install "$IPSW" --boot-display "$DIR/boot-display.ppm" \
    > "$DIR/uart.log" 2> "$DIR/install.log" < /dev/null &
echo "started: pid $! (logs: $DIR/uart.log, $DIR/install.log)"
