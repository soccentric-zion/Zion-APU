# Zion APU <-> RPU wire protocol

The single contract is [`schema/zion_link.fbs`](../schema/zion_link.fbs). Zion-APU and
Zion-RPU carry byte-identical copies; `make schema-sync` verifies them.

## Framing

- Transport: one OpenAMP RPMsg endpoint named `zion-link`.
- One RPMsg payload carries exactly one FlatBuffers `Envelope` with identifier `ZLNK`.
- Maximum payload: **496 bytes** (512-byte vring buffer minus the 16-byte RPMsg header).
  Both codecs reject larger buffers in both directions.
- Version: `PROTO_VERSION = 1` (`kProtoVersion` / `ZL_PROTO_VERSION`). Breaking changes
  bump it; additive fields/members are appended at the end only.

## Envelope and payloads

Every message has `Envelope.msg_id`, `Envelope.ts_ms` (sender uptime) and a `Payload`
union:

| Payload | Direction | Purpose |
|---|---|---|
| `Hello` | both | role, protocol version, firmware version, build id, capability bits, boot id |
| `HelloAck` | both | accepted/rejected protocol version, responder role and boot id |
| `Goodbye` | both | graceful shutdown/reset reason |
| `Heartbeat` | both | sequence, uptime, sender's view of peer state, last peer sequence, load |
| `IoSample` | RPU -> APU | debounced inputs, driven outputs, edge mask, sample sequence, microsecond timestamp |
| `SetOutput` | APU -> RPU | output pin mask and value |
| `SetConfig` | APU -> RPU | heartbeat period, miss threshold, I/O period, I/O report period; `0` means unchanged |
| `GetStatus` | APU -> RPU | request an RPU `Status` |
| `Status` | RPU -> APU | counters, I/O timing, heap, faults, task table, active config |
| `Ack` | both | `ref_id` + `Result` (`Ok`, `Unsupported`, `BadArgument`, `Busy`, `NotPermitted`, `Internal`) + detail |
| `Log` | RPU -> APU | forward a firmware log line with severity |

`Status` sent in reply to `GetStatus` reuses the request's `msg_id` (there is no separate
reference field); `Ack.ref_id` echoes the acknowledged request's `msg_id`.

## Session, handshake and liveness

1. When the endpoint is bound, each side starts its link state machine in `Handshake`
   and sends `Hello` followed by a first `Heartbeat`.
2. `Hello` is re-sent every heartbeat period until a `HelloAck` is received. Each side
   answers the peer's `Hello` with a `HelloAck` (`accepted = false` when the peer's
   `proto_version` does not match).
3. The peer's `boot_id` change in `Hello`/`HelloAck` is counted as a peer restart and
   resets heartbeat sequence-gap tracking.
4. Any valid decoded message resets the miss window. Both sides run the same state
   machine:

```
Down -> Handshake -> Up <-> Degraded -> Lost -> Handshake ...
```

- Each full period without a valid message counts a miss.
- The first miss in `Up` moves to `Degraded`.
- `miss_threshold` consecutive misses move to `Lost`.
- A message in `Lost` moves to `Handshake` and re-sends `Hello`.
- `Goodbye` resets the session back to `Handshake` without transiently entering `Up`.
- Heartbeat `seq` discontinuities increment a sequence-gap counter (2^32 wrap is normal).

The state machine logic is mirrored in `lib/src/link_monitor.cpp` (APU) and
`lib/src/zl_link.c` (RPU).

## Control behaviour

- `SetOutput`: the RPU validates that every bit in `mask` is inside the writable output
  mask; a forbidden pin returns `Ack(NotPermitted)` and changes nothing. Accepted changes
  are applied by the RPU I/O task at its next tick.
- `SetConfig`: fields with value `0` are unchanged. The RPU validates the whole request
  atomically; out-of-range values return `Ack(BadArgument)` and change nothing. The APU
  applies a control `set-config` locally only after the RPU replies `Ok`, and remembers
  it for re-push after reconnect. On link-up the APU sends a `SetConfig` for non-default
  link timing or configured `[rpu]` I/O settings; a rejection from the RPU is logged.
- `GetStatus`: returns `Status` with link state, counters, I/O timing, heap, faults and
  task high-water marks/runtime.
- `IoSample`: the RPU reports edges subject to `io_report_period_ms` rate limiting and
  sends an idle snapshot every 5 s while the link is `Up` or `Degraded`.
- APU-side control messages received by the APU are answered with
  `Ack(Unsupported, "APU does not accept control")`.

## Version compatibility

Receivers verify the FlatBuffers envelope (including the `ZLNK` identifier) before
reading any field. Unknown/empty payloads are ignored per protocol rules. A `Hello` with
a mismatched protocol version is answered with `HelloAck(accepted = false)` and sets the
incompatible-peer flag.
