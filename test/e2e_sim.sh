#!/usr/bin/env bash
# End-to-end: real zion-apud <-> real zion-rpu-sim (the RPU protocol engine) over Unix datagram sockets.
# usage: e2e_sim.sh <zion-apud> <zion-apuctl> <zion-rpu-sim>
# Exits 77 (CTest "skipped") when the simulator binary is not available.
set -u
APUD=${1:?zion-apud}; CTL=${2:?zion-apuctl}; SIM=${3:-}
if [[ -z "$SIM" || ! -x "$SIM" ]]; then
    echo "SKIP: zion-rpu-sim not provided (set ZION_APU_RPU_SIM)"; exit 77
fi
# Unix socket paths are limited to ~108 bytes: work in a short directory.
D=$(mktemp -d "${TMPDIR:-/tmp}/zapu-e2e.XXXXXX")
if (( ${#D} > 60 )); then rm -rf "$D"; D=$(mktemp -d ./zapu-e2e.XXXXXX); fi  # long $TMPDIR: use a path relative to the cwd
cleanup() { kill "${APU_PID:-}" "${SIM_PID:-}" 2>/dev/null; wait 2>/dev/null; rm -rf "$D"; }
trap cleanup EXIT
fail() { echo "FAIL: $*"; echo "--- apud log"; cat "$D/apu.log"; echo "--- rpu log"; cat "$D/rpu.log"; exit 1; }

"$SIM" --bind "$D/rpu.sock" --peer "$D/apu.sock" --runtime-s 30 > "$D/rpu.log" 2>&1 & SIM_PID=$!
"$APUD" -c /nonexistent --transport sim --sim-bind "$D/apu.sock" --sim-peer "$D/rpu.sock" \
        --control "$D/c.sock" > "$D/apu.log" 2>&1 & APU_PID=$!

wait_for() { # <description> <command...>
    local d=$1; shift
    for _ in $(seq 1 100); do "$@" >/dev/null 2>&1 && return 0; sleep 0.1; done
    fail "timeout waiting for: $d"
}
ctl() { "$CTL" -s "$D/c.sock" "$@"; }
link_is_up() { ctl status 2>/dev/null | grep -qE '^link.state +up'; }

wait_for "link up" link_is_up
# the RPU's own Hello may have been sent before we were listening; it is re-sent each heartbeat period
rpu_hello_seen() { ctl status | grep -qE '^rpu.build +[^ ]*-sim'; }
wait_for "RPU Hello (build id) seen by the APU" rpu_hello_seen
wait_for "RPU heartbeat logged by the APU" grep -q "rx Heartbeat from RPU" "$D/apu.log"
wait_for "APU heartbeat logged by the RPU" grep -q "rx Heartbeat seq=" "$D/rpu.log"
wait_for "RPU status" bash -c "'$CTL' -s '$D/c.sock' rpu-status | grep -q 'rpu.state *up'"
ctl set-output 0x30 0x10 | grep -q 'result *Ok' || fail "set-output rejected"
wait_for "RPU drove output" grep -q "outputs now 0x00000010" "$D/rpu.log"
ctl set-output 0x01 0x01 | grep -q NotPermitted || fail "write to an input pin was not refused"
ctl set-config hb_ms=1 | grep -q BadArgument || fail "out-of-range config was not refused"
ctl set-config io_report_period_ms=1 >/dev/null
ctl metrics | grep -q 'zion_apu_heartbeats_rx_total' || fail "metrics missing"

# RPU dies -> APU must notice; RPU returns -> link recovers
kill -STOP "$SIM_PID"
wait_for "link degraded/lost after RPU hang" bash -c "! '$CTL' -s '$D/c.sock' status | grep -qE '^link.state +up'"
kill -CONT "$SIM_PID"
wait_for "link recovered" link_is_up

kill -TERM "$APU_PID"; wait "$APU_PID" 2>/dev/null
grep -q "rx Goodbye" "$D/rpu.log" || fail "RPU did not see Goodbye on APU shutdown"
echo "PASS e2e_sim"
