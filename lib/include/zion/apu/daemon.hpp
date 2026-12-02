/**
 * @file daemon.hpp
 * @brief zion-apud core: link handshake, bidirectional heartbeat, RPU control, failover.
 * @author sandesh ghimire
 * @copyright (C) Soccentric LLC
 *
 * Single-threaded poll loop. run() blocks until request_stop(); step() runs one iteration
 * and is what the unit tests drive. request_stop()/request_reload() are async-signal-safe.
 */
#ifndef ZION_APU_DAEMON_HPP
#define ZION_APU_DAEMON_HPP

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "zion/apu/codec.hpp"
#include "zion/apu/config.hpp"
#include "zion/apu/control.hpp"
#include "zion/apu/failover.hpp"
#include "zion/apu/link_monitor.hpp"
#include "zion/apu/logger.hpp"
#include "zion/apu/metrics.hpp"
#include "zion/apu/remoteproc.hpp"
#include "zion/apu/transport.hpp"

namespace zion::apu
{

constexpr const char* kVersion = ZION_APU_VERSION;

class Daemon
{
  public:
    struct Deps {
        std::unique_ptr<Transport> transport;    ///< default: make_transport(config)
        std::unique_ptr<IRemoteproc> remoteproc; ///< default: SysfsRemoteproc(config.rproc_path)
        std::function<std::uint64_t()> clock_ms; ///< default: CLOCK_MONOTONIC
        std::string config_path;                 ///< for reload; empty = reload unsupported
    };

    Daemon(Config cfg, Logger& log, Deps deps);
    ~Daemon();
    Daemon(const Daemon&) = delete;
    Daemon& operator=(const Daemon&) = delete;

    /** Open control socket, start timers, notify systemd READY. Returns false on a fatal setup error. */
    bool start(std::string& err);
    /** Run until request_stop(). Returns the process exit code. */
    int run();
    /** One loop iteration, waiting at most @p max_wait_ms. */
    void step(int max_wait_ms);
    /** Say Goodbye, close everything, notify systemd STOPPING. */
    void shutdown();

    void request_stop() noexcept
    {
        stop_.store(true);
        wake();
    }
    void request_reload() noexcept
    {
        reload_.store(true);
        wake();
    }
    void request_dump() noexcept
    {
        dump_.store(true);
        wake();
    }
    bool stopping() const noexcept { return stop_.load(); }

    Metrics& metrics() { return metrics_; }
    const LinkMonitor& link() const { return link_; }
    const Config& config() const { return cfg_; }
    std::uint64_t now_ms() const;

    /** Local view as one JSON object (what `status` returns). */
    std::string status_json() const;

  private:
    struct Pending {
        ControlServer::ClientId client;
        std::uint32_t msg_id;
        std::uint64_t deadline_ms;
        enum class Kind { Status, Ack } kind;
        std::function<void()> on_ok; ///< run when the RPU acknowledges with Result::Ok
    };
    struct PeerInfo {
        bool hello = false;
        std::string build;
        std::uint32_t boot_id = 0, capabilities = 0;
        std::uint8_t major = 0, minor = 0, patch = 0;
        std::uint16_t proto = 0;
        std::uint64_t last_hb_uptime_ms = 0;
        std::uint8_t load_pct = 0;
        std::uint32_t last_inputs = 0, last_outputs = 0, io_samples = 0;
        std::uint64_t last_io_ts_us = 0;
    };

    void wake() noexcept;
    void open_transport();
    void close_transport(const char* why);
    void pump_rx();
    void on_message(const Envelope& env);
    void on_link_change(bool changed);
    void send(const Envelope& env);
    void send_hello();
    void send_heartbeat();
    void timers();
    void handle_command(ControlServer::ClientId id, const std::string& line);
    void answer_pending(std::uint32_t msg_id, Pending::Kind kind, const std::string& json, bool ok = false);
    void expire_pending();
    void do_reload();
    void push_initial_config();
    void update_gauges();
    std::string rpu_status_json(const link::StatusT& s) const;
    std::uint32_t next_wait_ms() const;
    std::uint32_t next_id() { return next_msg_id_++; }

    Config cfg_;
    Logger& log_;
    Deps deps_;
    Metrics metrics_;
    LinkMonitor link_;
    std::unique_ptr<ControlServer> control_;
    std::unique_ptr<Failover> failover_;

    PeerInfo peer_;
    std::vector<Pending> pending_;
    std::uint32_t boot_id_ = 0, next_msg_id_ = 1, hb_seq_ = 0;
    std::uint64_t start_ms_ = 0, next_hb_ms_ = 0, next_open_ms_ = 0, next_watchdog_ms_ = 0;
    std::uint32_t watchdog_ms_ = 0;
    bool configured_peer_ = false;
    bool started_ = false;
    bool transport_wanted_ = true;
    std::string last_open_error_;
    bool hello_acked_ = false; ///< peer acknowledged our Hello; re-sent every heartbeat period until then

    int wake_fd_ = -1;
    std::atomic<bool> stop_{false}, reload_{false}, dump_{false};
    std::vector<std::uint8_t> rxbuf_;
};

} // namespace zion::apu

#endif // ZION_APU_DAEMON_HPP
