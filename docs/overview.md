# Zion-APU

Linux-side half of the Zion APU <-> RPU link for the AMD Zynq UltraScale+ (Kria KV260 / K26).

`zion-apud` runs on the Cortex-A53 cores. It talks to the Cortex-R5F firmware in
[Zion-RPU](https://github.com/soccentric-zion/Zion-RPU) over an OpenAMP **RPMsg** endpoint, using
**FlatBuffers** messages. Both sides send a heartbeat to each other and log what they receive.

```
 Linux (A53)                                          FreeRTOS (R5F)
 zion-apud  <---- RPMsg endpoint "zion-link" ---->    zion-link-rpu.elf
  heartbeat, status, set-output, set-config            heartbeat, real-time I/O, status
```

AGPL-3.0 licensed. Part of the [Zion](https://github.com/soccentric-zion) platform.

## What it does

- **Bidirectional heartbeat.** Sends a `Heartbeat` every period and logs every one it receives from the RPU
  (`rx Heartbeat from RPU: seq=12 uptime=12000ms load=3% rpu_sees_us=up`).
- **Handshake and liveness.** `Hello`/`HelloAck` (protocol version, firmware version, build id, boot id), then
  a link state machine `Down -> Handshake -> Up <-> Degraded -> Lost` shared with the RPU. Detects RPU restarts.
- **RPU control.** Read the RPU's status (`rpu-status`), drive its output pins (`set-output`), change its
  heartbeat and I/O timing (`set-config`). The RPU validates everything; out-of-range or forbidden requests come back as an `Ack` error.
- **I/O reporting.** Logs `IoSample` messages (debounced inputs, edges, outputs) from the RPU's real-time loop.
- **Firmware failover (opt-in).** With `[remoteproc] manage = true` the daemon loads the RPU firmware,
  waits for a heartbeat, and falls back to the previous image if none arrives. Off by default.
- **Operations.** systemd `Type=notify` service with watchdog and hardening, INI config with validation and live
  reload (`SIGHUP`), JSON/text logs, Prometheus/JSON metrics, a control socket and the `zion-apuctl` CLI.

## Quick start (no hardware)

The RPU's protocol engine also builds for the host (`zion-rpu-sim`), so the whole link can be tried on a PC:

```bash
git clone https://github.com/soccentric-zion/Zion-RPU && make -C Zion-RPU build
git clone https://github.com/soccentric-zion/Zion-APU && make -C Zion-APU build

mkdir -p /tmp/zion
./Zion-RPU/build/app/host/zion-rpu-sim --bind /tmp/zion/rpu.sock --peer /tmp/zion/apu.sock --toggle-ms 700 &
./Zion-APU/build/app/zion-apud --transport sim --sim-bind /tmp/zion/apu.sock --sim-peer /tmp/zion/rpu.sock \
    --control /tmp/zion/ctl.sock -c /nonexistent
```

In another terminal:

```bash
./Zion-APU/build/app/zion-apuctl -s /tmp/zion/ctl.sock status
./Zion-APU/build/app/zion-apuctl -s /tmp/zion/ctl.sock rpu-status
./Zion-APU/build/app/zion-apuctl -s /tmp/zion/ctl.sock set-output 0x30 0x10
```

## On the KV260

See [doc/bringup-kv260.md](../doc/bringup-kv260.md). In short: the image from `meta-zion` installs `zion-apud`,
`zion-apuctl`, the config and the unit; the R5 firmware goes in `/lib/firmware/zion-link-rpu.elf`;

```bash
systemctl enable --now zion-apud
journalctl -u zion-apud -f
zion-apuctl status
```

## `zion-apuctl`

| Command | Effect |
|---|---|
| `ping`, `version` | liveness / versions |
| `status` | link state, counters, RPU identity, failover state |
| `rpu-status` | asks the RPU for its own status (tasks, jitter, heap, faults) |
| `set-output MASK VALUE` | drive RPU output pins (hex or decimal) |
| `set-config [hb_ms=N] [miss=N] [io_us=N] [report_ms=N]` | change RPU timing; applied locally only after the RPU accepts it |
| `metrics`, `metrics-json` | Prometheus text / JSON counters and gauges |
| `log-level LEVEL`, `reload` | runtime log level, re-read the config file |
| `restart-rpu`, `shutdown-rpu` | only with `[remoteproc] manage = true` |
| `watch` | `status` once a second |

`--raw` prints the JSON reply instead of the human-readable form.

## IPC benchmark CLI (`zion-ipc`)

`zion-ipc` exercises all 12 APU <-> RPU communication methods (IPI, OCM, TCM, DDR, RPMsg,
libmetal, PL BRAM/Mailbox/AXIS FIFO/AXI DMA) with a shared versioned CRC framing header and a
control channel. It reports unavailable methods with the reason instead of skipping them. See
[doc/ipc-benchmark.md](../doc/ipc-benchmark.md).

```bash
zion-ipc list
zion-ipc --method rpmsg --count 100 ping
zion-ipc --output table all
```

## Configuration

`/etc/zion/zion-apud.conf` (INI). Every key has a default; see [etc/zion-apud.conf](../etc/zion-apud.conf) for the full,
commented list. Validate with `zion-apud --check-config`; print the effective result with `--print-config`.

## Build and test

```bash
make build        # host build
make test         # unit + integration tests (RPU_SIM=<zion-rpu-sim> adds the end-to-end test)
make sanitize     # tests under ASan + UBSan
make coverage     # gcov, fails under 80 % lines
make lint         # clang-format, cppcheck, clang-tidy
make package      # .deb of the host build
make docker-build # same inside the reproducible container (docker/)
```

Dependencies: CMake >= 3.16, a C++17 compiler, FlatBuffers (`flatc` + headers; fetched automatically when absent) and
GoogleTest (tests only; fetched when absent).

## Layout

```
lib/        zion_apu_lib: codec, link monitor, transports, remoteproc, failover, config, logger, metrics, control, daemon
app/        zion-apud, zion-apuctl (thin composition roots)
schema/     zion_link.fbs  (identical copy lives in Zion-RPU; CI checks they match)
test/       unit, integration (fake RPU over loopback, injected clock) and end-to-end tests
systemd/    unit and tmpfiles snippet        etc/   default configuration
doc/        architecture, protocol, KV260 bring-up
```

## Status and limits

- Unit, integration and end-to-end tests run on the host. The RPMsg transport itself (`/dev/rpmsg_ctrl0`, endpoint
  creation, remoteproc sysfs) has been exercised only against fakes: **it has not been run on a KV260 yet.**
- The cross-build for aarch64 is scripted (`make aarch64`) and has not been run in this repository's CI container yet.
- The RPMsg addressing model (fixed local address 1025, RPU at 1024) follows OpenAMP conventions and must be confirmed
  against the kernel and firmware versions on the board; see [doc/bringup-kv260.md](../doc/bringup-kv260.md).

## Contributing

See the organisation's [contributing guide](https://github.com/soccentric-zion/.github/blob/main/CONTRIBUTING.md).
Any change to `schema/zion_link.fbs` must land in both Zion-APU and Zion-RPU together.

## License

Dual licensed.

- **AGPL-3.0-only:** free for personal use, education, research and prototyping. You can also ship it if you publish your source as the [AGPL](../LICENSE) requires.
- **Production license:** for products that keep their source closed, contact info@soccentric.com.

Third-party code in this repository keeps its own license.
