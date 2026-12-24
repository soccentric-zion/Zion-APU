# Zion-APU architecture

`zion-apud` is the Linux (Cortex-A53) half of the Zion APU <-> RPU link. It owns the
RPMsg endpoint, the shared link state machine, the control socket, metrics, logging,
and optional remoteproc failover. The RPU firmware in
[Zion-RPU](https://github.com/soccentric-zion/Zion-RPU) is the other half.

## Components

| Component | Files | Responsibility |
|---|---|---|
| Codec | `lib/src/codec.cpp` | FlatBuffers encode/decode of `Envelope` (`ZLNK`), verifier gate, 496-byte wire limit |
| Link monitor | `lib/src/link_monitor.cpp` | `Down -> Handshake -> Up <-> Degraded -> Lost` state machine, misses, sequence gaps, boot-id restart detection |
| Transports | `lib/src/transport.cpp` | `RpmsgTransport` (`/dev/rpmsg_ctrlN` + `/dev/rpmsgM`), `UnixDgramTransport` (host simulator), `LoopbackTransport` (tests) |
| Remoteproc | `lib/src/remoteproc.cpp` | sysfs reader/writer for `/sys/class/remoteproc/remoteprocN` (`state`, `firmware`) |
| Failover | `lib/src/failover.cpp` | Opt-in current/previous firmware state machine driven by heartbeats |
| Config | `lib/src/config.cpp` | INI parser, range validation, `--print-config` rendering |
| Daemon | `lib/src/daemon.cpp` | Poll loop: transport I/O, handshake/heartbeats, control commands, timers, reload, metrics |
| Control server | `lib/src/control.cpp` | Unix stream socket, one JSON line per command, supports delayed replies (RPU Ack/Status) |
| Logger / metrics | `lib/src/logger.cpp`, `lib/src/metrics.cpp` | Text/JSON lines, stderr/syslog/file sink, Prometheus/JSON metrics |
| sd_notify | `lib/src/sdnotify.cpp` | Minimal `READY=1`/`WATCHDOG=1`/`STOPPING=1` client without libsystemd |
| Apps | `app/main.cpp`, `app/ctl.cpp` | `zion-apud` daemon and `zion-apuctl` thin control client |

## Runtime model

`Daemon` is single-threaded. `step()` builds a `poll()` set from the wake eventfd, the
transport fd, and the control socket/clients, services I/O, drains `rxbuf_`, then runs
timers and control reload/dump requests. `run()` loops `step(1000)` until a signal sets
the stop request. `request_stop()`, `request_reload()` and `request_dump()` only set
atomics and write to the eventfd, so the signal handler stays async-signal-safe.

Timers are driven by an injected monotonic-millisecond clock (tests inject a fake clock):

- heartbeat: every `link.heartbeat_period_ms` (or the latest accepted `SetConfig` period)
- link misses: `LinkMonitor::tick()` against the same period/miss threshold
- pending control replies: 2 s timeout (`timeout waiting for RPU`)
- transport reopen: every `link.reconnect_ms` while the transport is closed
- systemd watchdog: ping at half of `$WATCHDOG_USEC`

## Startup and shutdown

`Daemon::start()`:

1. opens the control socket (unless `[control] enabled = false`) and installs the command handler
2. constructs `Failover` only when `[remoteproc] manage = true` and starts it
3. opens the transport (retries later if not ready)
4. sends `Hello` + first `Heartbeat`, notifies systemd `READY=1`

`shutdown()` sends `Goodbye` if the transport is open, closes the transport, stops the
link and control server, and notifies systemd `STOPPING=1`.

## Configuration and reload

`load_config()` reads `/etc/zion/zion-apud.conf` (or `-c PATH`). Missing default config
uses all defaults with a warning; an explicitly requested missing or invalid file is an
error (exit code 78). `SIGHUP` or control `reload` re-reads the file. Only log level,
peer-heartbeat logging, link heartbeat/miss timing and `[rpu]` I/O pushes are applied
live; transport, socket and remoteproc settings require a restart. An invalid reload is
rejected and the old configuration stays active.

## Failover (opt-in)

With `[remoteproc] manage = true`, `Failover` stops a running core, settles, loads the
current firmware and starts it. A link `Up` before `boot_deadline_ms` confirms the image;
a deadline or a `Lost` link counts as a failed attempt. After `max_attempts` the daemon
switches from current to previous, then gives up with the core stopped. Control commands
`restart-rpu` and `shutdown-rpu` are only available in this mode.

## Tests

The host suite covers codec round trips/malformed/fuzz input, config parsing/validation,
the link state machine, remoteproc sysfs access, failover transitions, transports, the
control server, the daemon loop with a scripted fake RPU over `LoopbackTransport`, and an
end-to-end run against Zion-RPU's `zion-rpu-sim` (`test/e2e_sim.sh`).
