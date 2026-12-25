# APU <-> RPU IPC benchmark app (`zion-ipc`)

`zion-ipc` is the APU-side CLI for exercising every APU <-> RPU communication method. It uses a
versioned wire header (`lib/include/zion/apu/zp_proto.h`, byte-identical in Zion-RPU) carrying
type, sequence, session, length and CRC32, and a separate `zion-bench` RPMsg control channel.
The daemon `zion-apud` and the existing `zion-link` protocol are unchanged.

## CLI

```text
zion-ipc [options] list
zion-ipc [options] info METHOD
zion-ipc [options] send|ping|stream|bench|stress [METHOD]
zion-ipc [options] all
```

Options: `--method NAME|ID`, `--size N`, `--count N`, `--rate N`, `--timeout MS`,
`--direction apu2rpu|rpu2apu|both`, `--output table|csv|json`, `--transport sim|rpmsg`.
Mapping/IPI options: `--shm-dir DIR` (sim), `--ddr-map`, `--ocm-map`, `--tcm-map`,
`--ipi-msg-map`, `--libmetal-map` (`file:PATH` or `mem:0xADDR:0xSIZE`), `--ipi-dev`,
`--ipi-bind/--ipi-peer`, `--rpmsg-ctrl/--rpmsg-dev/--rpmsg-name/--rpmsg-src/--rpmsg-dst`.

`list` and `all` always show all 12 methods. An unavailable method is reported as
`unavailable` with the reason, never omitted. Results include min/avg/p99/max latency,
throughput, lost, corrupted and timeout counts. `direction=both` runs both directions and
combines the counters.

## Host quick start

```bash
make -C ../Zion-RPU build
make build
D=$(mktemp -d); mkdir -p "$D/shm"
./../Zion-RPU/build/app/host/zion-rpu-ipc-sim --bind "$D/rpu.sock" --peer "$D/apu.sock" \
    --shm-dir "$D/shm" --ipi-bind "$D/ipir.sock" --ipi-peer "$D/ipia.sock" &
./build/app/zion-ipc --bind "$D/apu.sock" --peer "$D/rpu.sock" --shm-dir "$D/shm" \
    --ipi-bind "$D/ipia.sock" --ipi-peer "$D/ipir.sock" list
./build/app/zion-ipc ... --method rpmsg --count 10 ping
./build/app/zion-ipc ... --size 32 --count 100 --output table all
```

## Method status and board configuration

| # | Method | Status | Configuration / TODO(verify) |
|---|---|---|---|
| 1 | IPI interrupt | Available if an IPI backend exists | APU `--ipi-dev` or sim sockets. ZynqMP IPI user-space device / BSP API is **TODO(verify)**; no register address or IRQ ID is assumed here. |
| 2 | IPI polled | Same as 1 | Same backend; polled receive mode. |
| 3 | IPI message buffers | Available if shared ring configured | `--ipi-msg-map`; 32-byte frames, small payload, optional IPI doorbell, polled fallback. Address **TODO(verify)**. |
| 4 | OCM | Available if mapped | `--ocm-map mem:0xADDR:0xSIZE`. OCM base/range **TODO(verify)** from TRM/device tree. |
| 5 | TCM | Available if APU mapping exists | R5 linker uses ATCM `0x0`/BTCM `0x20000`; no APU access path is defined in the repos (**TODO verify**). |
| 6 | DDR | Available if carved out | `--ddr-map mem:0xADDR:0xSIZE`. Must be a separate reserved DDR region, not the RPMsg pool `0x3ED48000`. Address **TODO(verify)**. |
| 7 | RPMsg/OpenAMP | Available | Uses `zion-bench` RPMsg endpoint (`--rpmsg-name`), default APU source `ANY`, RPU dest `1026` (**TODO verify** with rpmsg_char/OpenAMP). |
| 8 | libmetal shared memory + IPI | Unavailable unless built with libmetal | Linux UIO/device-tree mapping and RPU libmetal init **TODO(verify)**. |
| 9 | BRAM | **Unavailable** | No BRAM IP in `projects/zion` (`ip.list` empty); no address/IRQ/DT node. |
| 10 | AXI Mailbox | **Unavailable** | No AXI Mailbox IP/address/IRQ in the reference design. |
| 11 | AXI Stream FIFO | **Unavailable** | `axis_fifo` in catalog but not instantiated in the Zion design. |
| 12 | AXI DMA | **Unavailable** | DMA window `0xA0010000` is reserved and `CAPS.DMA_PRESENT = 0`; no DMA IP instantiated. |

### Cache and memory notes

The shared-memory plugins use a single-producer/single-consumer ring in a mapped region and
`__atomic_thread_fence` barriers. On the APU, board mappings use `/dev/mem` with `O_SYNC`; whether
that is non-cacheable on the target and whether the region must instead be mapped through a
kernel/UIO driver is **TODO(verify)**. The RPU side must clean/invalidate D-cache lines around
the ring (the host simulator has no cache). No board address is hard-coded without a source.

### Board test steps (after Yocto image with `zion-ipc` and the updated RPU firmware)

```bash
# 1. Start RPU firmware (zion-rpu-loader or remoteproc) and check both endpoints exist
zion-apuctl status
# expected: zion-link running (existing behaviour unchanged)

# 2. Discover methods and why any are unavailable
zion-ipc --transport rpmsg list
# expected: 12 rows; PL BRAM/mailbox/FIFO/DMA unavailable with the reasons above

# 3. RPMsg method
zion-ipc --transport rpmsg --method rpmsg --count 100 --size 256 ping

# 4. DDR shared memory (once the carve-out address is verified and supplied)
zion-ipc --transport rpmsg --method ddr --ddr-map mem:0x<ADDR>:0x<SIZE> --count 100 bench
zion-ipc --transport rpmsg --method ddr --ddr-map mem:0x<ADDR>:0x<SIZE> \
         --direction rpu2apu --count 100 bench
```

### Untested on hardware

The host simulator and unit tests cover framing, CRC, bounds, shared ring, RPMsg path and
server state machine. The following are **not** run on a KV260/KR260 here:
- real RPMsg `zion-bench` endpoint creation/addresses;
- actual ZynqMP IPI device/register access and interrupt delivery (methods 1–3);
- `/dev/mem` non-cacheable mapping and real OCM/DDR/TCM carve-outs (methods 4–6);
- RPU cache maintenance and OpenAMP second-endpoint dispatch;
- libmetal/UIO setup (method 8);
- any PL method (9–12 are unavailable because the reference design has no such IP).
