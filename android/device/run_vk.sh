#!/system/bin/sh
# On the device: boots an installed virtual Mac detached from adb with the Vulkan replayer
# (hengevm built with PVG_VK=1). Guest RAM is a memfd so the replayer can map guest pages again,
# and what the display shows is written to RUN_DIR/screen-NNNN.png every HV_PVG_SHOT_SECS seconds.
#   ./run_vk.sh [MACHINE_DIR] [RUN_DIR] [RAM_MB] [CPUS]
# Logs: RUN_DIR/uart.log (the guest's UART), RUN_DIR/hengevm.log. Stop it with: kill $(cat RUN_DIR/pid)
cd "$(dirname "$0")" || exit 1
DIR="${1:-mac}"
RUN="${2:-vk}"
RAM="${3:-2048}"
CPUS="${4:-2}"
[ -f "$DIR/machine.json" ] || { echo "no machine in $DIR"; exit 2; }
ECID=$(sed -n 's/.*"ecid": *\([0-9]*\).*/\1/p' "$DIR/machine.json")
mkdir -p "$RUN" vkcache
export HV_RAM_FILE=memfd HV_RAM_NO_PREFAULT=1
export HV_PVG_SHOT="$PWD/$RUN/screen" HV_PVG_SHOT_SECS="${HV_PVG_SHOT_SECS:-5}"
export HV_PVG_VK_CACHE="$PWD/vkcache"
export HV_KERNEL_BOOT_ARGS="${HV_KERNEL_BOOT_ARGS:-serial=3 -v}"
setsid nohup ./hengevm --rom AVPBooter.vmapple2.bin --disk "$DIR/disk.img" --aux "$DIR/auxiliary.bin" \
    --ecid "$ECID" --ram "$RAM" --cpus "$CPUS" --boot-display "$RUN/boot-display.ppm" \
    > "$RUN/uart.log" 2> "$RUN/hengevm.log" < /dev/null &
echo $! > "$RUN/pid"
echo "started: pid $! (ECID $ECID, $RAM MB, $CPUS CPUs; logs and screens in $RUN)"
