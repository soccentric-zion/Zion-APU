#!/usr/bin/env bash
# End-to-end: zion-ipc <-> zion-rpu-ipc-sim over Unix sockets + shared-memory files.
# usage: e2e_ipc.sh <zion-ipc> <zion-rpu-ipc-sim>
# Exits 77 (CTest skipped) when the simulator binary is unavailable.
set -u
IPC=${1:?zion-ipc}; SIM=${2:-}
if [[ -z "$SIM" || ! -x "$SIM" ]]; then
    echo "SKIP: zion-rpu-ipc-sim not provided (set ZION_APU_IPC_SIM)"; exit 77
fi
D=$(mktemp -d "${TMPDIR:-/tmp}/zipc-e2e.XXXXXX")
if (( ${#D} > 60 )); then rm -rf "$D"; D=$(mktemp -d ./zipc-e2e.XXXXXX); fi
cleanup() { kill "${SIM_PID:-}" 2>/dev/null; wait 2>/dev/null; rm -rf "$D"; }
trap cleanup EXIT
fail() { echo "FAIL: $*"; echo "--- sim log"; cat "$D/sim.log"; exit 1; }
mkdir -p "$D/shm"
"$SIM" --bind "$D/rpu.sock" --peer "$D/apu.sock" --shm-dir "$D/shm" \
       --ipi-bind "$D/ipir.sock" --ipi-peer "$D/ipia.sock" --runtime-s 30 > "$D/sim.log" 2>&1 & SIM_PID=$!
sleep 0.2
run() { "$IPC" --bind "$D/apu.sock" --peer "$D/rpu.sock" --shm-dir "$D/shm" \
                 --ipi-bind "$D/ipia.sock" --ipi-peer "$D/ipir.sock" "$@"; }
run list | grep -q 'bram.*unavailable' || fail "bram not reported unavailable"
run list | grep -q 'rpmsg.*available' || fail "rpmsg not available"
run --method rpmsg --count 3 ping | grep -q 'status: available, ok' || fail "rpmsg ping failed"
run --method ddr --size 32 --count 3 bench | grep -q 'status: available, ok' || fail "ddr apu2rpu bench failed"
run --method ddr --size 32 --count 3 --direction rpu2apu bench | grep -q 'status: available, ok' || fail "ddr rpu2apu bench failed"
run --method ddr --size 32 --count 2 --direction both bench | grep -q 'status: available, ok' || fail "ddr both failed"
run --method ipi-irq --size 4 --count 2 ping | grep -q 'status: available, ok' || fail "ipi-irq ping failed"
run --method ipi-msg --size 32 --count 2 ping | grep -q 'status: available, ok' || fail "ipi-msg ping failed"
run --size 32 --count 3 --output csv all | grep -q 'axi-dma,no,no' || fail "all csv missing axi-dma unavailable"
run --method rpmsg --count 3 --output json ping | grep -q '"ok":true' || fail "json output missing ok"
echo "PASS e2e_ipc"
