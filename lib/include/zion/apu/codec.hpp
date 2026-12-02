/**
 * @file codec.hpp
 * @brief FlatBuffers encode/decode of zion-link envelopes (flatc object API).
 * @author sandesh ghimire
 * @copyright (C) Soccentric LLC
 *
 * decode() always runs the FlatBuffers verifier first; nothing reads a field of an
 * unverified buffer. Messages larger than kMaxWireBytes are rejected in both directions
 * (the RPMsg buffer limit).
 */
#ifndef ZION_APU_CODEC_HPP
#define ZION_APU_CODEC_HPP

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "zion_link_generated.h"

namespace zion::apu
{

constexpr std::size_t kMaxWireBytes = 496;
constexpr std::uint16_t kProtoVersion = 1;

using Envelope = zion::link::EnvelopeT;
using EnvelopePtr = std::unique_ptr<Envelope>;
namespace link = zion::link;

enum class DecodeError { None, Empty, TooBig, VerifyFailed, NoPayload };

const char* to_string(DecodeError e) noexcept;

/** Encode @p env. Returns an empty vector if the result would exceed kMaxWireBytes. */
std::vector<std::uint8_t> encode(const Envelope& env);

struct DecodeResult {
    EnvelopePtr env;
    DecodeError error = DecodeError::None;
    bool ok() const noexcept { return error == DecodeError::None && env != nullptr; }
};

DecodeResult decode(const std::uint8_t* data, std::size_t len);
inline DecodeResult decode(const std::vector<std::uint8_t>& v)
{
    return decode(v.data(), v.size());
}

/** Short name of the payload carried by @p env ("Heartbeat", ...). */
const char* payload_name(const Envelope& env) noexcept;

// ---- builders --------------------------------------------------------------

Envelope make_envelope(std::uint32_t msg_id, std::uint64_t ts_ms);
Envelope make_hello(std::uint32_t msg_id, std::uint64_t ts_ms, const std::string& build, std::uint32_t boot_id,
                    std::uint32_t capabilities);
Envelope make_hello_ack(std::uint32_t msg_id, std::uint64_t ts_ms, bool accepted, std::uint32_t boot_id);
Envelope make_heartbeat(std::uint32_t msg_id, std::uint64_t ts_ms, std::uint32_t seq, std::uint64_t uptime_ms,
                        link::LinkState peer_state, std::uint32_t peer_last_seq, std::uint8_t load_pct);
Envelope make_get_status(std::uint32_t msg_id, std::uint64_t ts_ms);
Envelope make_set_output(std::uint32_t msg_id, std::uint64_t ts_ms, std::uint32_t mask, std::uint32_t value);
Envelope make_set_config(std::uint32_t msg_id, std::uint64_t ts_ms, std::uint16_t heartbeat_period_ms,
                         std::uint8_t miss_threshold, std::uint32_t io_period_us, std::uint16_t io_report_period_ms);
Envelope make_goodbye(std::uint32_t msg_id, std::uint64_t ts_ms, const std::string& reason);
Envelope make_ack(std::uint32_t msg_id, std::uint64_t ts_ms, std::uint32_t ref_id, link::Result r,
                  const std::string& detail);

} // namespace zion::apu

#endif // ZION_APU_CODEC_HPP
