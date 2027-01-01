# Zion-APU

Linux side of the link between the application and real-time processors on AMD Kria KV260.

The Kria chip has Cortex-A53 cores (APU), which run Linux, and Cortex-R5F cores (RPU), which run real-time firmware. The `zion-apud` daemon connects to the [Zion-RPU](https://github.com/soccentric-zion/Zion-RPU) firmware, monitors it and passes on commands. Local programs and the `zion-apuctl` command reach it through a Unix socket. You can try both sides on a PC with a simulator.

## Features

- RPMsg link to the RPU, with FlatBuffers messages
- Heartbeat monitoring and reconnection
- Read RPU status, set outputs and change its settings
- Optional start, stop and restart of the RPU through remoteproc
- Metrics, and a configuration reload without a restart
- `zion-ipc`, a tool that measures twelve Linux communication methods
- systemd service and Debian package

## Status

Version 0.1.0. Unit and end-to-end tests run on a PC against the simulator. The RPMsg link has **not been tested on a KV260**, and no successful ARM64 build is recorded.

## Requirements

- Linux, Git and GNU Make
- For a build on the host: a C++17 compiler, and CMake 3.16 or newer. FlatBuffers is downloaded if it is missing
- Or Docker, which provides all build tools
- On the target: a KV260 running the Zion image

## Quick start

This runs both sides on a PC, without a board:

```bash
git clone https://github.com/soccentric-zion/Zion-APU.git
git clone https://github.com/soccentric-zion/Zion-RPU.git
make -C Zion-RPU sim
make -C Zion-APU build
mkdir -p /tmp/zion

Zion-RPU/build/app/host/zion-rpu-sim --bind /tmp/zion/rpu.sock --peer /tmp/zion/apu.sock &
Zion-APU/build/app/zion-apud --transport sim \
  --sim-bind /tmp/zion/apu.sock --sim-peer /tmp/zion/rpu.sock \
  --control /tmp/zion/ctl.sock -c Zion-APU/etc/zion-apud.conf &

Zion-APU/build/app/zion-apuctl -s /tmp/zion/ctl.sock status
Zion-APU/build/app/zion-apuctl -s /tmp/zion/ctl.sock rpu-status
```

For a board, follow the [KV260 guide](doc/bringup-kv260.md).

## Usage

| `zion-apuctl` command | Purpose |
|---|---|
| `status`, `rpu-status` | State of the daemon or the RPU |
| `watch` | Follow changes |
| `set-output MASK VALUE` | Change RPU outputs |
| `set-config` | Change RPU settings |
| `metrics`, `metrics-json` | Show counters |
| `reload` | Read the configuration again |
| `restart-rpu`, `shutdown-rpu` | Control the RPU; only when `remoteproc` management is on |

## Configuration

The daemon reads `/etc/zion/zion-apud.conf`. The example is [etc/zion-apud.conf](etc/zion-apud.conf).

| Section | Controls |
|---|---|
| `general` | Logging |
| `link` | RPMsg or simulator transport, endpoint and heartbeat |
| `remoteproc` | Whether the daemon manages the RPU; off by default |
| `control` | Path and permissions of the control socket |
| `rpu` | Settings sent to the RPU |

`zion-apud --check-config` validates the file, and `--print-config` shows the values in use.

## Commands

| Command | Purpose |
|---|---|
| `make` | Build in Docker |
| `make build` | Build on the host |
| `make test` | Run the unit tests |
| `make e2e` | Run the end-to-end tests; needs the simulator from a `Zion-RPU` folder beside this one |
| `make sanitize`, `make coverage` | Tests with memory checks or coverage |
| `make lint` | Check the code |
| `make format` | Format the code |
| `make aarch64` | Cross-build for the board |
| `make package` | Build the Debian package |
| `make schema-sync` | Compare the message schema with Zion-RPU |
| `make help` | List all targets |

## Testing

`make test` and `make e2e` need no board. `make docker-test` runs the tests in Docker. `make coverage` requires 80% line coverage.

## Repository layout

| Path | Contents |
|---|---|
| `app/` | The `zion-apud`, `zion-apuctl` and `zion-ipc` programs |
| `schema/` | FlatBuffers messages shared with Zion-RPU |
| `etc/` | Example configuration |
| `test/` | Unit and end-to-end tests |
| `docker/` | Build container |
| `doc/` | Architecture, protocol and board guides |
| `docs/` | Overview and the system diagram |

## How it fits

![How Zion-APU fits in](docs/diagrams/system.drawio.svg)

`zion-apud` talks to the Cortex-R5F firmware of Zion-RPU over RPMsg with FlatBuffers messages. meta-zion builds it into the image, and Zion-Deploy can copy it to a board over SSH.

## Documentation

- [Getting started](docs/getting-started.md)
- [Overview](docs/overview.md)
- [Architecture](doc/architecture.md)
- [Protocol](doc/protocol.md)
- [KV260 guide](doc/bringup-kv260.md)
- [IPC benchmark](doc/ipc-benchmark.md)
- [Changelog](CHANGELOG.md)

## Contributing

See [CONTRIBUTING.md](CONTRIBUTING.md). Report security problems as described in [SECURITY.md](SECURITY.md), not in a public issue.

## License

Dual licensed: AGPL-3.0-only ([LICENSE](LICENSE)) or a [proprietary license](LICENSE-PROPRIETARY.md). Third-party code keeps its own license.
