/**
 * @file failover.hpp
 * @brief Heartbeat-driven firmware current/previous failover (runs on Linux, never on the R5).
 * @author sandesh ghimire
 * @copyright (C) Soccentric LLC
 *
 * A hung R5 cannot take part in its own recovery, so the deadline lives here.
 *
 *   begin():  stop core if running -> settle -> set firmware -> start   (image = current)
 *   Booting:  link Up before boot_deadline_ms  -> Running (image confirmed good)
 *             deadline passes                  -> attempt failed
 *   Running:  link Lost                        -> attempt failed
 *   attempt failed: retry the same image until max_attempts, then switch current -> previous,
 *             then give up (phase Failed, core left stopped).
 *
 * Non-blocking: call tick() from the daemon loop; time is injected.
 * Only constructed when [remoteproc] manage = true.
 */
#ifndef ZION_APU_FAILOVER_HPP
#define ZION_APU_FAILOVER_HPP

#include <cstdint>
#include <functional>
#include <string>

#include "zion/apu/config.hpp"
#include "zion/apu/logger.hpp"
#include "zion/apu/remoteproc.hpp"

namespace zion::apu
{

class Failover
{
  public:
    enum class Phase { Idle, Stopping, Settling, Booting, Running, Failed };
    enum class Image { Current, Previous };

    struct Params {
        std::string fw_dir;
        std::string current, previous;
        std::uint32_t boot_deadline_ms = 10000;
        std::uint32_t max_attempts = 2;
        std::uint32_t settle_ms = 500;
        std::uint32_t stop_timeout_ms = 3000;
    };

    /** @p file_exists lets tests avoid touching the filesystem. */
    Failover(Params p, IRemoteproc& rp, Logger& log, std::function<bool(const std::string&)> file_exists = nullptr);

    void begin(std::uint64_t now_ms);
    void on_link_up(std::uint64_t now_ms);
    void on_link_lost(std::uint64_t now_ms);
    void tick(std::uint64_t now_ms);

    Phase phase() const noexcept { return phase_; }
    Image image() const noexcept { return image_; }
    std::uint32_t attempts() const noexcept { return attempts_; }
    std::uint32_t failovers() const noexcept { return failovers_; }
    std::uint32_t total_failures() const noexcept { return total_failures_; }
    std::uint32_t ms_to_deadline(std::uint64_t now_ms) const noexcept;
    std::string current_image_name() const;
    std::string last_error() const { return last_error_; }

  private:
    void fail_attempt(std::uint64_t now_ms, const char* why);
    void begin_stop(std::uint64_t now_ms);
    bool image_usable(Image i) const;
    std::string name_of(Image i) const { return i == Image::Current ? p_.current : p_.previous; }
    void do_start(std::uint64_t now_ms);

    Params p_;
    IRemoteproc& rp_;
    Logger& log_;
    std::function<bool(const std::string&)> exists_;
    Phase phase_ = Phase::Idle;
    Image image_ = Image::Current;
    std::uint32_t attempts_ = 0, failovers_ = 0, total_failures_ = 0;
    std::uint64_t phase_started_ms_ = 0, deadline_ms_ = 0;
    std::string last_error_;
};

const char* to_string(Failover::Phase p) noexcept;
const char* to_string(Failover::Image i) noexcept;

} // namespace zion::apu

#endif // ZION_APU_FAILOVER_HPP
