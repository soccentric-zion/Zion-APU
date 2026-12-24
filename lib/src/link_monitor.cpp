/**
 * @file link_monitor.cpp
 * @brief Link liveness state machine.
 * @author sandesh ghimire
 * @copyright (C) SOCCENTRIC LLC
 */
#include "zion/apu/link_monitor.hpp"

#include <limits>

namespace zion::apu
{

const char* to_string(link::LinkState s) noexcept
{
    switch (s) {
    case link::LinkState::Down:
        return "down";
    case link::LinkState::Handshake:
        return "handshake";
    case link::LinkState::Up:
        return "up";
    case link::LinkState::Degraded:
        return "degraded";
    case link::LinkState::Lost:
        return "lost";
    }
    return "unknown";
}

LinkMonitor::LinkMonitor(std::uint32_t period_ms, std::uint32_t miss_threshold) noexcept
    : period_ms_(period_ms == 0 ? 1 : period_ms), miss_threshold_(miss_threshold == 0 ? 1 : miss_threshold)
{
}

bool LinkMonitor::set_state(State s) noexcept
{
    if (state_ == s)
        return false;
    state_ = s;
    ++transitions_;
    return true;
}

void LinkMonitor::restart_window(std::uint64_t now_ms) noexcept
{
    consecutive_miss_ = 0;
    deadline_ms_ = now_ms + period_ms_;
}

bool LinkMonitor::start(std::uint64_t now_ms) noexcept
{
    have_seq_ = false;
    restart_window(now_ms);
    return set_state(State::Handshake);
}

bool LinkMonitor::stop() noexcept
{
    return set_state(State::Down);
}

bool LinkMonitor::on_rx(std::uint64_t now_ms) noexcept
{
    if (state_ == State::Down)
        return false;
    ++rx_count_;
    last_rx_ms_ = now_ms;
    restart_window(now_ms);
    switch (state_) {
    case State::Handshake:
    case State::Degraded:
        return set_state(State::Up);
    case State::Lost:
        have_seq_ = false;
        return set_state(State::Handshake);
    default:
        return false;
    }
}

bool LinkMonitor::on_goodbye(std::uint64_t now_ms) noexcept
{
    if (state_ == State::Down)
        return false;
    ++rx_count_;
    last_rx_ms_ = now_ms;
    have_seq_ = false;
    restart_window(now_ms);
    return set_state(State::Handshake);
}

bool LinkMonitor::tick(std::uint64_t now_ms) noexcept
{
    if (state_ == State::Down)
        return false;
    while (now_ms >= deadline_ms_) {
        ++consecutive_miss_;
        ++total_miss_;
        deadline_ms_ += period_ms_;
    }
    if (consecutive_miss_ >= miss_threshold_)
        return set_state(State::Lost);
    if (consecutive_miss_ > 0 && state_ == State::Up)
        return set_state(State::Degraded);
    return false;
}

void LinkMonitor::reconfigure(std::uint64_t now_ms, std::uint32_t period_ms, std::uint32_t miss_threshold) noexcept
{
    if (period_ms != 0)
        period_ms_ = period_ms;
    if (miss_threshold != 0)
        miss_threshold_ = miss_threshold;
    if (state_ != State::Down)
        restart_window(now_ms);
}

void LinkMonitor::note_seq(std::uint32_t seq) noexcept
{
    if (have_seq_ && seq != static_cast<std::uint32_t>(peer_last_seq_ + 1u))
        ++seq_gaps_;
    peer_last_seq_ = seq;
    have_seq_ = true;
}

bool LinkMonitor::note_boot(std::uint32_t boot_id) noexcept
{
    const bool restarted = have_boot_ && peer_boot_id_ != boot_id;
    if (restarted) {
        ++peer_restarts_;
        have_seq_ = false;
    }
    peer_boot_id_ = boot_id;
    have_boot_ = true;
    return restarted;
}

std::uint32_t LinkMonitor::ms_to_deadline(std::uint64_t now_ms) const noexcept
{
    if (state_ == State::Down)
        return std::numeric_limits<std::uint32_t>::max();
    if (deadline_ms_ <= now_ms)
        return 0;
    const std::uint64_t d = deadline_ms_ - now_ms;
    return d > std::numeric_limits<std::uint32_t>::max() ? std::numeric_limits<std::uint32_t>::max()
                                                         : static_cast<std::uint32_t>(d);
}

} // namespace zion::apu
