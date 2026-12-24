# KV260 bring-up — Zion-APU

This is the Linux-side checklist for bringing up the APU <-> RPU link on a Kria KV260
(K26 SOM). The RPU side is in [Zion-RPU](https://github.com/soccentric-zion/Zion-RPU);
the PL reference design and address map are in
[Zion-FPGA-Reference-Design](https://github.com/soccentric-zion/Zion-FPGA-Reference-Design).

The host unit/integration/e2e tests run without hardware. The RPMsg transport
(`/dev/rpmsg_ctrl0`, endpoint creation, remoteproc sysfs) and the cross-build have not
been exercised on a KV260 yet — treat this checklist as the first hardware pass.

## Prerequisites

- A Zion image from `meta-zion` (installs `zion-apud`, `zion-apuctl`, the config, unit and
  tmpfiles snippet, and the RPU firmware recipe).
- Kernel support for `rpmsg_char` and ZynqMP remoteproc; the expected nodes are
  `/dev/rpmsg_ctrl0` and `/sys/class/remoteproc/remoteproc0` (or your board's index).
- The RPU firmware image in `/lib/firmware/zion-link-rpu.elf` (built by Zion-RPU with
  the AMD BSP). The optional previous image is `/lib/firmware/zion-link-rpu.prev.elf`.
- Device-tree/remoteproc carve-outs matching `Zion-RPU/app/xilinx_r5/include/zion_rpu_board.h`:
  image `0x3ED00000` (256 KiB), vring TX `0x3ED40000`, vring RX `0x3ED44000`, shared pool
  `0x3ED48000` (1 MiB), IPI/notify IDs 1 (TX) and 2 (RX).
- The RPU endpoint name `zion-link` and address `1024` (the APU config defaults use
  `endpoint_name = zion-link`, `rpmsg_dst = 1024`, `rpmsg_src = 1025`).

## Install and start

```bash
# from the built package/image (or make install on target)
mkdir -p /etc/zion /lib/firmware
install -m 0644 etc/zion-apud.conf /etc/zion/zion-apud.conf
install -m 0644 /path/to/zion-link-rpu.elf /lib/firmware/
systemctl daemon-reload
zion-apud --check-config -c /etc/zion/zion-apud.conf
```

With the shipped config `[remoteproc] manage = false`: load/start the RPU firmware
separately (for example `echo zion-link-rpu.elf > /sys/class/remoteproc/remoteproc0/firmware`
and `echo start > /sys/class/remoteproc/remoteproc0/state`, or via `zion-rpu-loader`),
then enable the daemon:

```bash
systemctl enable --now zion-apud
journalctl -u zion-apud -f
```

To let `zion-apud` load, restart and fail over between current/previous images, set
`manage = true` in `[remoteproc]` and install both firmware names. The unit orders itself
after `zion-rpu-loader.service`; the daemon still retries transport open every
`link.reconnect_ms` if the endpoint is not up yet.

## Verify the link

```bash
zion-apuctl status | grep -E 'link.state|rpu.build|transport'
zion-apuctl rpu-status
zion-apuctl set-output 0x30 0x10
zion-apuctl set-config hb_ms=500 miss=4
zion-apuctl metrics
```

Expected:

- `link.state` becomes `up` after the Hello/HelloAck exchange and stays `up` while both
  sides heartbeat.
- `rpu.build` shows the RPU build id; `rpu.fw` shows the firmware version from `VERSION`.
- `rpu-status` returns the RPU task table, I/O period/jitter/overruns, heap and faults.
- `set-output` only accepts the RPU's writable output mask; writes to input pins return
  `NotPermitted`.
- `metrics` exposes `zion_apu_heartbeats_tx_total`, `zion_apu_heartbeats_rx_total`,
  `zion_apu_link_state`, etc.
- The RPMsg endpoint appears under `/sys/class/rpmsg/rpmsgN/name` with `zion-link`
  (N != the ctrl device) while connected.

## Failover / recovery checks

- `kill -STOP` the RPU firmware (or stop the remoteproc) -> APU logs `degraded` then
  `lost` after `miss_threshold` periods; when it returns, the link re-handshakes and
  comes back `up`.
- With `manage = true`, a firmware that never heartbeats within `boot_deadline_ms` is
  retried `max_attempts` times, then the daemon switches to `firmware_previous`; if both
  fail, the core is left stopped and `status.failover.phase` is `failed`.
- A bad transport/remoteproc path is logged at WARN once and retried every
  `reconnect_ms` without flooding the journal.

## Troubleshooting

| Symptom | Check |
|---|---|
| `transport not ready` repeating | `/dev/rpmsg_ctrl0` exists, `rpmsg_char` loaded, remoteproc running, endpoint name matches `zion-link` |
| Link stays `handshake` | RPU did not answer `Hello`; check RPU UART log, resource table/vring addresses, and IPI interrupts |
| Link flaps `degraded`/`lost` | heartbeat period/miss mismatch, RPU not scheduled, or vring/IRQ issue; compare `rpu-status` active config with APU `status.link` |
| `set-output` times out | RPU link is down or firmware does not implement control; check `rpu-status` and RPU log |
| `zion-apuctl` permission denied | control socket is root:zion 0660 and `/run/zion-apud` is root:zion 0750; use the `zion` group (as created by the image) or `sudo` |
| `restart-rpu` says disabled | `[remoteproc] manage = false`; enable it and restart the daemon |

## Build checks for the target

```bash
make aarch64                       # cross-build zion-apud / zion-apuctl (host flatc required)
make test RPU_SIM=../Zion-RPU/build/app/host/zion-rpu-sim
make sanitize
make lint
```

The 64-bit cross-build uses `cmake/toolchain-aarch64.cmake` and
`scripts/build-aarch64.sh`; the host `flatc` generates the schema while the headers are
architecture-independent.
