#!/system/bin/sh
# On the device (adb shell): runs the engine's tests, as `make test` does on the Mac.
# A test keeps a whole HvCpu (2 MB of TLB and more) on its stack, hence the stack limit.
cd "$(dirname "$0")" || exit 1
ulimit -s 65520 2>/dev/null || ulimit -s unlimited 2>/dev/null
fail=0
for t in test_classify test_jit_region test_operands test_jit test_mem test_mmu test_exc test_devices; do
    echo "== $t"
    ./$t || { echo "!! $t failed ($?)"; fail=1; }
done
[ $fail = 0 ] && echo "== all tests passed"
exit $fail
