/**
 * @file codec.cpp
 * @brief FlatBuffers encode/decode.
 * @author sandesh ghimire
 * @copyright (C) SOCCENTRIC LLC
 */
#include "zion/apu/codec.hpp"

#include <cstdio>

#ifndef ZION_APU_VERSION
#define ZION_APU_VERSION "0.1.0"
#endif

namespace zion::apu
{

namespace
{
std::unique_ptr<link::Version> apu_fw_version()
{
    unsigned major = 0, minor = 0, patch = 0;
    (void)std::sscanf(ZION_APU_VERSION, "%u.%u.%u", &major, &minor, &patch);
    return std::make_unique<link::Version>(static_cast<std::uint8_t>(major & 0xFFu),
                                           static_cast<std::uint8_t>(minor & 0xFFu),
                                           static_cast<std::uint8_t>(patch & 0xFFu), 0);
}
} // namespace

const char* to_string(DecodeError e) noexcept
{
    switch (e) {
    case DecodeError::None:
        return "none";
    case DecodeError::Empty:
        return "empty";
    case DecodeError::TooBig:
        return "too-big";
    case DecodeError::VerifyFailed:
        return "verify-failed";
    case DecodeError::NoPayload:
        return "no-payload";
    }
    return "?";
}

std::vector<std::uint8_t> encode(const Envelope& env)
{
    flatbuffers::FlatBufferBuilder fbb(256);
    fbb.Finish(link::Envelope::Pack(fbb, &env), link::EnvelopeIdentifier());
    if (fbb.GetSize() > kMaxWireBytes)
        return {};
    return std::vector<std::uint8_t>(fbb.GetBufferPointer(), fbb.GetBufferPointer() + fbb.GetSize());
}

DecodeResult decode(const std::uint8_t* data, std::size_t len)
{
    DecodeResult r;
    if (data == nullptr || len == 0) {
        r.error = DecodeError::Empty;
        return r;
    }
    if (len > kMaxWireBytes) {
        r.error = DecodeError::TooBig;
        return r;
    }
    flatbuffers::Verifier v(data, len);
    if (!link::VerifyEnvelopeBuffer(v)) {
        r.error = DecodeError::VerifyFailed;
        return r;
    }
    const link::Envelope* root = link::GetEnvelope(data);
    // The verifier accepts a union type tag whose value is absent: treat that as invalid.
    if (root->payload_type() != link::Payload::NONE && root->payload() == nullptr) {
        r.error = DecodeError::VerifyFailed;
        return r;
    }
    if (root->payload_type() == link::Payload::NONE) {
        r.error = DecodeError::NoPayload;
        return r;
    }
    r.env.reset(root->UnPack());
    return r;
}

const char* payload_name(const Envelope& env) noexcept
{
    return link::EnumNamePayload(env.payload.type);
}

Envelope make_envelope(std::uint32_t msg_id, std::uint64_t ts_ms)
{
    Envelope e;
    e.msg_id = msg_id;
    e.ts_ms = ts_ms;
    return e;
}

Envelope make_hello(std::uint32_t msg_id, std::uint64_t ts_ms, const std::string& build, std::uint32_t boot_id,
                    std::uint32_t capabilities)
{
    Envelope e = make_envelope(msg_id, ts_ms);
    link::HelloT h;
    h.role = link::Role::Apu;
    h.proto_version = kProtoVersion;
    h.fw_version = apu_fw_version();
    h.build = build;
    h.capabilities = capabilities;
    h.boot_id = boot_id;
    e.payload.Set(std::move(h));
    return e;
}

Envelope make_hello_ack(std::uint32_t msg_id, std::uint64_t ts_ms, bool accepted, std::uint32_t boot_id)
{
    Envelope e = make_envelope(msg_id, ts_ms);
    link::HelloAckT a;
    a.role = link::Role::Apu;
    a.proto_version = kProtoVersion;
    a.accepted = accepted;
    a.boot_id = boot_id;
    e.payload.Set(std::move(a));
    return e;
}

Envelope make_heartbeat(std::uint32_t msg_id, std::uint64_t ts_ms, std::uint32_t seq, std::uint64_t uptime_ms,
                        link::LinkState peer_state, std::uint32_t peer_last_seq, std::uint8_t load_pct)
{
    Envelope e = make_envelope(msg_id, ts_ms);
    link::HeartbeatT h;
    h.seq = seq;
    h.uptime_ms = uptime_ms;
    h.peer_state = peer_state;
    h.peer_last_seq = peer_last_seq;
    h.load_pct = load_pct;
    e.payload.Set(std::move(h));
    return e;
}

Envelope make_get_status(std::uint32_t msg_id, std::uint64_t ts_ms)
{
    Envelope e = make_envelope(msg_id, ts_ms);
    e.payload.Set(link::GetStatusT());
    return e;
}

Envelope make_set_output(std::uint32_t msg_id, std::uint64_t ts_ms, std::uint32_t mask, std::uint32_t value)
{
    Envelope e = make_envelope(msg_id, ts_ms);
    link::SetOutputT s;
    s.mask = mask;
    s.value = value;
    e.payload.Set(std::move(s));
    return e;
}

Envelope make_set_config(std::uint32_t msg_id, std::uint64_t ts_ms, std::uint16_t heartbeat_period_ms,
                         std::uint8_t miss_threshold, std::uint32_t io_period_us, std::uint16_t io_report_period_ms)
{
    Envelope e = make_envelope(msg_id, ts_ms);
    link::SetConfigT s;
    s.heartbeat_period_ms = heartbeat_period_ms;
    s.miss_threshold = miss_threshold;
    s.io_period_us = io_period_us;
    s.io_report_period_ms = io_report_period_ms;
    e.payload.Set(std::move(s));
    return e;
}

Envelope make_goodbye(std::uint32_t msg_id, std::uint64_t ts_ms, const std::string& reason)
{
    Envelope e = make_envelope(msg_id, ts_ms);
    link::GoodbyeT g;
    g.reason = reason;
    e.payload.Set(std::move(g));
    return e;
}

Envelope make_ack(std::uint32_t msg_id, std::uint64_t ts_ms, std::uint32_t ref_id, link::Result r,
                  const std::string& detail)
{
    Envelope e = make_envelope(msg_id, ts_ms);
    link::AckT a;
    a.ref_id = ref_id;
    a.result = r;
    a.detail = detail;
    e.payload.Set(std::move(a));
    return e;
}

} // namespace zion::apu
