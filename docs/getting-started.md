# Getting started with Zion-APU

## Prerequisites

- Docker usable without sudo, and Make (`make setup` checks this and adds the buildx and compose plugins).
- For host builds, CMake and a C/C++ toolchain.
- A Zion-RPU build for the simulator and end-to-end test.

## Build

```bash
make build           # host build of zion-apud and zion-apuctl
make docker-build    # the same inside the dev container
make aarch64         # cross-build for the Cortex-A53
```

## Run

Start the simulator from a Zion-RPU build, then the daemon (socket paths under `/tmp/zion`):

```bash
mkdir -p /tmp/zion
../Zion-RPU/build/app/host/zion-rpu-sim --bind /tmp/zion/rpu.sock --peer /tmp/zion/apu.sock &
./build/app/zion-apud --transport sim --sim-bind /tmp/zion/apu.sock --sim-peer /tmp/zion/rpu.sock --control /tmp/zion/ctl.sock -c /nonexistent
```

On a KV260 see [bring-up](../doc/bringup-kv260.md).

## Test

```bash
make test       # unit and integration tests
make e2e        # against the RPU simulator (build Zion-RPU first)
make sanitize   # ASan + UBSan
make lint
```

## Troubleshooting

- `transport not ready` repeating: check `/dev/rpmsg_ctrl0`, the `rpmsg_char` module, remoteproc and the endpoint name `zion-link`.
- Link stays in `handshake`: check the RPU UART log, resource table and IPI interrupts.
- `zion-apuctl` permission denied: use the `zion` group or `sudo`.

More in [doc/bringup-kv260.md](../doc/bringup-kv260.md#troubleshooting).
