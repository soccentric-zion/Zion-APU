/**
 * @file failover.cpp
 * @brief Firmware failover state machine.
 * @author sandesh ghimire
 * @copyright (C) Soccentric LLC
 */
#include "zion/apu/failover.hpp"

#include <sys/stat.h>

#include <limits>

namespace zion::apu
{

const char* to_string(Failover::Phase p) noexcept
{
    switch (p) {
    case Failover::Phase::Idle:
        return "idle";
    case Failover::Phase::Stopping:
        return "stopping";
    case Failover::Phase::Settling:
        return "settling";
    case Failover::Phase::Booting:
        return "booting";
    case Failover::Phase::Running:
        return "running";
    case Failover::Phase::Failed:
        return "failed";
    }
    return "?";
}

const char* to_string(Failover::Image i) noexcept
{
    return i == Failover::Image::Current ? "current" : "previous";
}

Failover::Failover(Params p, IRemoteproc& rp, Logger& log, std::function<bool(const std::string&)> file_exists)
    : p_(std::move(p)), rp_(rp), log_(log), exists_(std::move(file_exists))
{
    if (!exists_) {
        exists_ = [](const std::string& path) {
            struct stat st {
            };
            return ::stat(path.c_str(), &st) == 0;
        };
    }
}

std::string Failover::current_image_name() const
{
    return name_of(image_);
}

bool Failover::image_usable(Image i) const
{
    const std::string n = name_of(i);
    return !n.empty() && exists_(p_.fw_dir + "/" + n);
}

void Failover::begin(std::uint64_t now_ms)
{
    image_ = Image::Current;
    attempts_ = 0;
    last_error_.clear();
    if (!rp_.exists()) {
        last_error_ = "remoteproc not present";
        ZLOG_ERROR(log_, "failover: %s", last_error_.c_str());
        phase_ = Phase::Failed;
        return;
    }
    if (!image_usable(Image::Current)) {
        ZLOG_WARN(log_, "failover: firmware '%s' not found in %s", p_.current.c_str(), p_.fw_dir.c_str());
        if (image_usable(Image::Previous)) {
            image_ = Image::Previous;
            ++failovers_;
        } else {
            last_error_ = "no usable firmware image";
            phase_ = Phase::Failed;
            return;
        }
    }
    begin_stop(now_ms);
}

void Failover::begin_stop(std::uint64_t now_ms)
{
    const std::string st = rp_.state();
    if (st == "running" || st == "suspended" || st == "crashed") {
        std::string err;
        if (!rp_.stop(err)) {
            ZLOG_WARN(log_, "failover: stop failed: %s", err.c_str());
        }
        phase_ = Phase::Stopping;
        phase_started_ms_ = now_ms;
        return;
    }
    phase_ = Phase::Settling;
    phase_started_ms_ = now_ms;
}

void Failover::do_start(std::uint64_t now_ms)
{
    std::string err;
    const std::string name = name_of(image_);
    ++attempts_;
    if (!rp_.set_firmware(name, err) || !rp_.start(err)) {
        last_error_ = err;
        ZLOG_ERROR(log_, "failover: cannot start %s image '%s': %s", to_string(image_), name.c_str(), err.c_str());
        fail_attempt(now_ms, "start-failed");
        return;
    }
    phase_ = Phase::Booting;
    phase_started_ms_ = now_ms;
    deadline_ms_ = now_ms + p_.boot_deadline_ms;
    ZLOG_INFO(log_, "failover: started %s image '%s' (attempt %u/%u), heartbeat deadline %u ms", to_string(image_),
              name.c_str(), attempts_, p_.max_attempts, p_.boot_deadline_ms);
}

void Failover::fail_attempt(std::uint64_t now_ms, const char* why)
{
    ++total_failures_;
    ZLOG_WARN(log_, "failover: %s image '%s' failed (%s), attempt %u/%u", to_string(image_), name_of(image_).c_str(),
              why, attempts_, p_.max_attempts);
    if (attempts_ >= p_.max_attempts) {
        if (image_ == Image::Current && image_usable(Image::Previous)) {
            image_ = Image::Previous;
            attempts_ = 0;
            ++failovers_;
            ZLOG_ERROR(log_, "failover: switching to previous image '%s'", p_.previous.c_str());
        } else {
            std::string err;
            (void)rp_.stop(err);
            phase_ = Phase::Failed;
            last_error_ = "no image reached a heartbeat";
            ZLOG_ERROR(log_, "failover: giving up, RPU left stopped");
            return;
        }
    }
    begin_stop(now_ms);
}

void Failover::on_link_up(std::uint64_t now_ms)
{
    if (phase_ == Phase::Booting) {
        phase_ = Phase::Running;
        attempts_ = 0;
        phase_started_ms_ = now_ms;
        ZLOG_INFO(log_, "failover: %s image '%s' confirmed by heartbeat", to_string(image_), name_of(image_).c_str());
    }
}

void Failover::on_link_lost(std::uint64_t now_ms)
{
    if (phase_ == Phase::Running) {
        attempts_ = 0;
        // the image was good; allow the same retry budget before moving to the previous one
        ++attempts_;
        fail_attempt(now_ms, "heartbeat lost while running");
    }
}

void Failover::tick(std::uint64_t now_ms)
{
    switch (phase_) {
    case Phase::Stopping: {
        const std::string st = rp_.state();
        if (st == "offline" || st == "unknown" || st == "detached") {
            phase_ = Phase::Settling;
            phase_started_ms_ = now_ms;
        } else if (now_ms - phase_started_ms_ >= p_.stop_timeout_ms) {
            ZLOG_ERROR(log_, "failover: core did not stop within %u ms (state=%s); trying to start anyway",
                       p_.stop_timeout_ms, st.c_str());
            phase_ = Phase::Settling;
            phase_started_ms_ = now_ms;
        }
        break;
    }
    case Phase::Settling:
        if (now_ms - phase_started_ms_ >= p_.settle_ms)
            do_start(now_ms);
        break;
    case Phase::Booting:
        if (now_ms >= deadline_ms_)
            fail_attempt(now_ms, "no heartbeat before deadline");
        break;
    default:
        break;
    }
}

std::uint32_t Failover::ms_to_deadline(std::uint64_t now_ms) const noexcept
{
    constexpr std::uint32_t kNone = std::numeric_limits<std::uint32_t>::max();
    std::uint64_t target = 0;
    switch (phase_) {
    case Phase::Booting:
        target = deadline_ms_;
        break;
    case Phase::Settling:
        target = phase_started_ms_ + p_.settle_ms;
        break;
    case Phase::Stopping:
        return 100; // poll the state
    default:
        return kNone;
    }
    return target <= now_ms ? 0 : static_cast<std::uint32_t>(target - now_ms);
}

} // namespace zion::apu
