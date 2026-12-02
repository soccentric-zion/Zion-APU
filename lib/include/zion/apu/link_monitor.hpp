/**
 * @file link_monitor.hpp
 * @brief Link liveness state machine; same rules as zl_link.c on the RPU.
 * @author sandesh ghimire
 * @copyright (C) Soccentric LLC
 *
 * Down -> Handshake -> Up <-> Degraded -> Lost -> Handshake ...
 * Time is passed in (milliseconds on any monotonic clock); the class owns no timer.
 */
#ifndef ZION_APU_LINK_MONITOR_HPP
#define ZION_APU_LINK_MONITOR_HPP

#include <cstdint>

#include "zion/apu/codec.hpp"

namespace zion::apu
{

class LinkMonitor
{
  public:
    using State = link::LinkState;

    explicit LinkMonitor(std::uint32_t period_ms = 1000, std::uint32_t miss_threshold = 3) noexcept;

    State state() const noexcept { return state_; }
    std::uint32_t period_ms() const noexcept { return period_ms_; }
    std::uint32_t miss_threshold() const noexcept { return miss_threshold_; }

    /** Down -> Handshake. @return true if the state changed. */
    bool start(std::uint64_t now_ms) noexcept;
    /** any -> Down. */
    bool stop() noexcept;
    /** A valid message arrived. Lost -> Handshake, Handshake/Degraded -> Up. */
    bool on_rx(std::uint64_t now_ms) noexcept;
    /** The peer said Goodbye: back to Handshake. */
    bool on_goodbye(std::uint64_t now_ms) noexcept;
    /** Advance time; counts missed periods. */
    bool tick(std::uint64_t now_ms) noexcept;
    void reconfigure(std::uint64_t now_ms, std::uint32_t period_ms, std::uint32_t miss_threshold) noexcept;

    /** Heartbeat sequence tracking (gap = sequence discontinuity). */
    void note_seq(std::uint32_t seq) noexcept;
    /** @return true if the peer's boot id changed (peer restarted). */
    bool note_boot(std::uint32_t boot_id) noexcept;

    /** Milliseconds until the next miss would be counted (0 if due, UINT32_MAX when Down). */
    std::uint32_t ms_to_deadline(std::uint64_t now_ms) const noexcept;

    std::uint32_t consecutive_miss() const noexcept { return consecutive_miss_; }
    std::uint32_t total_miss() const noexcept { return total_miss_; }
    std::uint32_t rx_count() const noexcept { return rx_count_; }
    std::uint32_t seq_gaps() const noexcept { return seq_gaps_; }
    std::uint32_t peer_last_seq() const noexcept { return peer_last_seq_; }
    std::uint32_t peer_restarts() const noexcept { return peer_restarts_; }
    std::uint32_t transitions() const noexcept { return transitions_; }
    std::uint64_t last_rx_ms() const noexcept { return last_rx_ms_; }

  private:
    bool set_state(State s) noexcept;
    void restart_window(std::uint64_t now_ms) noexcept;

    State state_ = State::Down;
    std::uint32_t period_ms_;
    std::uint32_t miss_threshold_;
    std::uint64_t deadline_ms_ = 0;
    std::uint64_t last_rx_ms_ = 0;
    std::uint32_t consecutive_miss_ = 0, total_miss_ = 0, rx_count_ = 0, seq_gaps_ = 0;
    std::uint32_t peer_last_seq_ = 0, peer_boot_id_ = 0, peer_restarts_ = 0, transitions_ = 0;
    bool have_seq_ = false, have_boot_ = false;
};

const char* to_string(link::LinkState s) noexcept;

} // namespace zion::apu

#endif // ZION_APU_LINK_MONITOR_HPP
