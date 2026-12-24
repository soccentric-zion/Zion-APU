/**
 * @file daemon.cpp
 * @brief zion-apud core.
 * @author sandesh ghimire
 * @copyright (C) SOCCENTRIC LLC
 */
#include "zion/apu/daemon.hpp"

#include <poll.h>
#include <sys/eventfd.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cinttypes>
#include <cstdlib>
#include <ctime>
#include <fstream>
#include <limits>
#include <sstream>

#include "zion/apu/sdnotify.hpp"

namespace zion::apu
{

namespace
{

constexpr std::uint32_t kCapabilities = 0; // the APU side advertises none yet
constexpr std::uint32_t kPendingTimeoutMs = 2000;
// zl_cfg_defaults() on the RPU: a value equal to these needs no initial SetConfig.
constexpr std::uint32_t kRpuDefaultHeartbeatMs = 1000;
constexpr std::uint32_t kRpuDefaultMissThreshold = 3;

std::uint64_t mono_ms()
{
    timespec ts{};
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return static_cast<std::uint64_t>(ts.tv_sec) * 1000u + static_cast<std::uint64_t>(ts.tv_nsec) / 1000000u;
}

std::uint32_t make_boot_id()
{
    std::uint32_t v = 0;
    std::ifstream f("/dev/urandom", std::ios::binary);
    if (f)
        f.read(reinterpret_cast<char*>(&v), sizeof(v));
    if (v == 0)
        v = static_cast<std::uint32_t>(mono_ms() ^ static_cast<std::uint64_t>(::getpid()) << 8);
    return v;
}

std::vector<std::string> split(const std::string& s)
{
    std::istringstream in(s);
    std::vector<std::string> out;
    for (std::string w; in >> w;)
        out.push_back(w);
    return out;
}

bool parse_u32(const std::string& s, std::uint32_t& v)
{
    if (s.empty())
        return false;
    errno = 0;
    char* end = nullptr;
    const unsigned long long x = std::strtoull(s.c_str(), &end, 0);
    if (errno != 0 || *end != '\0' || x > 0xFFFFFFFFull)
        return false;
    v = static_cast<std::uint32_t>(x);
    return true;
}

std::string err_json(const std::string& m)
{
    return "{\"ok\":false,\"error\":\"" + json_escape(m) + "\"}";
}

} // namespace

Daemon::Daemon(Config cfg, Logger& log, Deps deps)
    : cfg_(std::move(cfg)), log_(log), deps_(std::move(deps)), link_(cfg_.heartbeat_period_ms, cfg_.miss_threshold)
{
    rxbuf_.resize(4096);
    boot_id_ = make_boot_id();
    if (!deps_.clock_ms)
        deps_.clock_ms = mono_ms;
    metrics_.describe("link_state", "Link state: 0 down 1 handshake 2 up 3 degraded 4 lost", false);
    metrics_.describe("heartbeats_tx_total", "Heartbeats sent to the RPU", true);
    metrics_.describe("heartbeats_rx_total", "Heartbeats received from the RPU", true);
    metrics_.describe("heartbeats_missed_total", "Heartbeat periods that elapsed with no message from the RPU", true);
    metrics_.describe("messages_tx_total", "Messages sent", true);
    metrics_.describe("messages_rx_total", "Valid messages received", true);
    metrics_.describe("rx_invalid_total", "Received buffers rejected by the verifier", true);
    metrics_.describe("tx_errors_total", "Send failures", true);
    metrics_.describe("tx_dropped_total", "Messages dropped because the transport had no room", true);
    metrics_.describe("link_transitions_total", "Link state changes", true);
    metrics_.describe("peer_restarts_total", "RPU restarts detected through boot_id", true);
    metrics_.describe("seq_gaps_total", "RPU heartbeat sequence discontinuities", true);
    metrics_.describe("transport_reopens_total", "Transport (re)open attempts", true);
    metrics_.describe("rpu_io_samples_total", "IoSample messages received", true);
    metrics_.describe("rpu_load_percent", "RPU CPU load reported in its heartbeat", false);
    metrics_.describe("rpu_uptime_ms", "RPU uptime reported in its heartbeat", false);
    metrics_.describe("rpu_inputs", "RPU debounced input levels", false);
    metrics_.describe("rpu_outputs", "RPU driven output levels", false);
    metrics_.describe("failover_phase", "Failover phase: 0 idle 1 stopping 2 settling 3 booting 4 running 5 failed",
                      false);
    metrics_.describe("failovers_total", "Switches from the current to the previous firmware image", true);
    metrics_.describe("uptime_seconds", "Daemon uptime", false);
}

Daemon::~Daemon()
{
    if (started_)
        shutdown();
    if (wake_fd_ >= 0)
        ::close(wake_fd_);
}

std::uint64_t Daemon::now_ms() const
{
    return deps_.clock_ms();
}

void Daemon::wake() noexcept
{
    if (wake_fd_ >= 0) {
        const std::uint64_t one = 1;
        (void)!::write(wake_fd_, &one, sizeof(one));
    }
}

bool Daemon::start(std::string& err)
{
    wake_fd_ = ::eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);
    if (wake_fd_ < 0) {
        err = "eventfd failed";
        return false;
    }
    if (!deps_.transport)
        deps_.transport = make_transport(cfg_);
    if (!deps_.transport) {
        err = "no transport";
        return false;
    }
    start_ms_ = now_ms();

    if (cfg_.control_enabled) {
        control_ = std::make_unique<ControlServer>(cfg_.control_socket, cfg_.control_mode, log_);
        control_->set_handler([this](ControlServer::ClientId id, const std::string& l) { handle_command(id, l); });
        if (!control_->start(err))
            return false;
        ZLOG_INFO(log_, "control socket %s", cfg_.control_socket.c_str());
    }

    if (cfg_.rproc_manage) {
        if (!deps_.remoteproc)
            deps_.remoteproc = std::make_unique<SysfsRemoteproc>(cfg_.rproc_path);
        Failover::Params p;
        p.fw_dir = cfg_.fw_dir;
        p.current = cfg_.fw_current;
        p.previous = cfg_.fw_previous;
        p.boot_deadline_ms = cfg_.boot_deadline_ms;
        p.max_attempts = cfg_.max_attempts;
        p.settle_ms = cfg_.settle_ms;
        failover_ = std::make_unique<Failover>(p, *deps_.remoteproc, log_);
        failover_->begin(now_ms());
        ZLOG_INFO(log_, "remoteproc management enabled: current=%s previous=%s", p.current.c_str(), p.previous.c_str());
    } else {
        ZLOG_INFO(log_, "remoteproc management disabled (attach only); set [remoteproc] manage = true to enable");
    }

    watchdog_ms_ = sd_watchdog_ms();
    open_transport();
    started_ = true;
    sd_notify("READY=1\nSTATUS=zion-apud " + std::string(kVersion) + " running");
    ZLOG_INFO(log_, "zion-apud %s started (boot_id=%08x, transport=%s)", kVersion, boot_id_,
              deps_.transport->describe().c_str());
    return true;
}

void Daemon::open_transport()
{
    metrics_.inc("transport_reopens_total");
    std::string err;
    if (deps_.transport->open(err)) {
        last_open_error_.clear();
        ZLOG_INFO(log_, "transport open: %s", deps_.transport->describe().c_str());
        peer_ = PeerInfo{};
        hello_acked_ = false;
        on_link_change(link_.start(now_ms())); // entering Handshake sends Hello
        next_hb_ms_ = now_ms() + cfg_.heartbeat_period_ms;
        send_heartbeat();
    } else {
        // log a changed reason at WARN, repeats at DEBUG: an RPU that is not running yet must not flood the journal
        if (err != last_open_error_) {
            ZLOG_WARN(log_, "transport not ready (%s); retrying every %u ms", err.c_str(), cfg_.reconnect_ms);
            last_open_error_ = err;
        } else {
            ZLOG_DEBUG(log_, "transport still not ready (%s)", err.c_str());
        }
        next_open_ms_ = now_ms() + cfg_.reconnect_ms;
    }
}

void Daemon::close_transport(const char* why)
{
    ZLOG_WARN(log_, "transport closed: %s", why);
    deps_.transport->close();
    on_link_change(link_.stop());
    next_open_ms_ = now_ms() + cfg_.reconnect_ms;
}

void Daemon::send(const Envelope& env)
{
    if (!deps_.transport->is_open())
        return;
    const auto buf = encode(env);
    if (buf.empty()) {
        metrics_.inc("tx_errors_total");
        ZLOG_ERROR(log_, "encode of %s failed or too large", payload_name(env));
        return;
    }
    const int rc = deps_.transport->send(buf.data(), buf.size());
    if (rc == 0) {
        metrics_.inc("messages_tx_total");
    } else if (rc == -EAGAIN || rc == -ENOBUFS) {
        metrics_.inc("tx_dropped_total");
        ZLOG_DEBUG(log_, "tx %s dropped (no room: %d)", payload_name(env), rc);
    } else {
        metrics_.inc("tx_errors_total");
        ZLOG_WARN(log_, "tx %s failed: %d", payload_name(env), rc);
        if (rc == -ENOTCONN || rc == -EBADF || rc == -ENODEV || rc == -EPIPE || rc == -EIO) {
            close_transport("send failed");
        }
    }
}

void Daemon::send_hello()
{
    send(make_hello(next_id(), now_ms() - start_ms_, ZION_APU_BUILD_ID, boot_id_, kCapabilities));
}

void Daemon::send_heartbeat()
{
    const std::uint64_t up = now_ms() - start_ms_;
    send(make_heartbeat(next_id(), up, hb_seq_++, up, link_.state(), link_.peer_last_seq(), 0));
    metrics_.inc("heartbeats_tx_total");
    ZLOG_DEBUG(log_, "tx Heartbeat seq=%u", hb_seq_ - 1);
}

void Daemon::on_link_change(bool changed)
{
    if (!changed)
        return;
    const auto s = link_.state();
    metrics_.inc("link_transitions_total");
    ZLOG_INFO(log_, "link: %s", to_string(s));
    if (s == link::LinkState::Handshake && deps_.transport->is_open()) {
        hello_acked_ = false;
        send_hello();
    }
    if (s == link::LinkState::Up) {
        push_initial_config();
        if (failover_)
            failover_->on_link_up(now_ms());
    }
    if ((s == link::LinkState::Lost || s == link::LinkState::Down) && failover_)
        failover_->on_link_lost(now_ms());
}

void Daemon::push_initial_config()
{
    const bool link_cfg =
        cfg_.heartbeat_period_ms != kRpuDefaultHeartbeatMs || cfg_.miss_threshold != kRpuDefaultMissThreshold;
    const bool io_cfg = cfg_.rpu_io_period_us != 0 || cfg_.rpu_io_report_period_ms != 0;
    if (!link_cfg && !io_cfg)
        return;
    send(make_set_config(next_id(), now_ms() - start_ms_,
                         link_cfg ? static_cast<std::uint16_t>(cfg_.heartbeat_period_ms) : 0,
                         link_cfg ? static_cast<std::uint8_t>(cfg_.miss_threshold) : 0, cfg_.rpu_io_period_us,
                         static_cast<std::uint16_t>(cfg_.rpu_io_report_period_ms)));
    ZLOG_INFO(log_, "pushed initial RPU config (hb=%u miss=%u io_period_us=%u io_report_period_ms=%u)",
              link_cfg ? cfg_.heartbeat_period_ms : 0u, link_cfg ? cfg_.miss_threshold : 0u, cfg_.rpu_io_period_us,
              cfg_.rpu_io_report_period_ms);
}

void Daemon::pump_rx()
{
    if (!deps_.transport->is_open())
        return;
    for (int guard = 0; guard < 64; ++guard) {
        const int n = deps_.transport->recv(rxbuf_.data(), rxbuf_.size());
        if (n == 0)
            return;
        if (n < 0) {
            close_transport("receive failed");
            return;
        }
        auto r = decode(rxbuf_.data(), static_cast<std::size_t>(n));
        if (r.ok()) {
            metrics_.inc("messages_rx_total");
            on_message(*r.env);
        } else if (r.error == DecodeError::NoPayload) {
            ZLOG_DEBUG(log_, "rx envelope with unknown/empty payload ignored");
        } else {
            metrics_.inc("rx_invalid_total");
            ZLOG_WARN(log_, "rx invalid message (%s, %d bytes)", to_string(r.error), n);
        }
    }
}

void Daemon::on_message(const Envelope& env)
{
    const std::uint64_t t = now_ms();
    if (env.payload.type == link::Payload::Goodbye) {
        // Goodbye is a liveness event, but it must not be fed through on_rx():
        // from Handshake/Degraded that would briefly report Up (and trigger
        // initial config/failover confirmation) before returning to Handshake.
        ZLOG_INFO(log_, "rx Goodbye: %s", env.payload.AsGoodbye()->reason.c_str());
        on_link_change(link_.on_goodbye(t));
        return;
    }
    on_link_change(link_.on_rx(t));
    switch (env.payload.type) {
    case link::Payload::Hello: {
        const auto* h = env.payload.AsHello();
        if (link_.note_boot(h->boot_id)) {
            metrics_.inc("peer_restarts_total");
            ZLOG_WARN(log_, "RPU restarted (boot_id %08x)", h->boot_id);
        }
        peer_.hello = true;
        peer_.build = h->build;
        peer_.boot_id = h->boot_id;
        peer_.capabilities = h->capabilities;
        peer_.proto = h->proto_version;
        if (h->fw_version) {
            peer_.major = h->fw_version->major();
            peer_.minor = h->fw_version->minor();
            peer_.patch = h->fw_version->patch();
        }
        const bool ok = h->proto_version == kProtoVersion;
        ZLOG_INFO(log_, "rx Hello: RPU fw %u.%u.%u build=%s proto=%u caps=0x%x%s", peer_.major, peer_.minor,
                  peer_.patch, peer_.build.c_str(), peer_.proto, peer_.capabilities,
                  ok ? "" : " (INCOMPATIBLE protocol)");
        send(make_hello_ack(next_id(), t - start_ms_, ok, boot_id_));
        break;
    }
    case link::Payload::HelloAck: {
        const auto* a = env.payload.AsHelloAck();
        hello_acked_ = true;
        (void)link_.note_boot(a->boot_id);
        ZLOG_INFO(log_, "rx HelloAck accepted=%d", a->accepted ? 1 : 0);
        if (!a->accepted)
            ZLOG_ERROR(log_, "RPU rejected protocol version %u", kProtoVersion);
        break;
    }
    case link::Payload::Heartbeat: {
        const auto* h = env.payload.AsHeartbeat();
        link_.note_seq(h->seq);
        metrics_.inc("heartbeats_rx_total");
        peer_.last_hb_uptime_ms = h->uptime_ms;
        peer_.load_pct = h->load_pct;
        if (cfg_.log_peer_heartbeats) {
            ZLOG_INFO(log_, "rx Heartbeat from RPU: seq=%u uptime=%" PRIu64 "ms load=%u%% rpu_sees_us=%s", h->seq,
                      h->uptime_ms, h->load_pct, to_string(h->peer_state));
        }
        break;
    }
    case link::Payload::IoSample: {
        const auto* s = env.payload.AsIoSample();
        peer_.last_inputs = s->inputs;
        peer_.last_outputs = s->outputs;
        peer_.last_io_ts_us = s->ts_us;
        ++peer_.io_samples;
        metrics_.inc("rpu_io_samples_total");
        ZLOG_INFO(log_, "rx IoSample: inputs=0x%08x outputs=0x%08x edges=0x%08x seq=%u", s->inputs, s->outputs,
                  s->edges, s->sample_seq);
        break;
    }
    case link::Payload::Status:
        answer_pending(env.msg_id, Pending::Kind::Status, rpu_status_json(*env.payload.AsStatus()));
        break;
    case link::Payload::Ack: {
        const auto* a = env.payload.AsAck();
        std::string j = std::string("{\"ok\":") + (a->result == link::Result::Ok ? "true" : "false") +
                        ",\"result\":\"" + link::EnumNameResult(a->result) + "\",\"detail\":\"" +
                        json_escape(a->detail) + "\"}";
        if (!answer_pending(a->ref_id, Pending::Kind::Ack, j, a->result == link::Result::Ok)) {
            if (a->result == link::Result::Ok) {
                ZLOG_DEBUG(log_, "rx Ack for unsolicited/expired msg_id=%u: Ok", a->ref_id);
            } else {
                ZLOG_WARN(log_, "RPU rejected request msg_id=%u: %s (%s)", a->ref_id, link::EnumNameResult(a->result),
                          a->detail.c_str());
            }
        }
        break;
    }
    case link::Payload::Log: {
        const auto* l = env.payload.AsLog();
        LogLevel lv = LogLevel::Info;
        switch (l->severity) {
        case link::Severity::Debug:
            lv = LogLevel::Debug;
            break;
        case link::Severity::Info:
            lv = LogLevel::Info;
            break;
        case link::Severity::Warn:
            lv = LogLevel::Warn;
            break;
        case link::Severity::Error:
            lv = LogLevel::Error;
            break;
        case link::Severity::Fatal:
            lv = LogLevel::Fatal;
            break;
        }
        log_.log(lv, "[rpu] " + l->text);
        break;
    }
    case link::Payload::SetOutput:
    case link::Payload::SetConfig:
    case link::Payload::GetStatus:
        // control messages are APU -> RPU only
        send(make_ack(next_id(), t - start_ms_, env.msg_id, link::Result::Unsupported, "APU does not accept control"));
        break;
    default:
        break;
    }
}

std::string Daemon::rpu_status_json(const link::StatusT& s) const
{
    std::ostringstream o;
    o << "{\"ok\":true,\"rpu\":{\"uptime_ms\":" << s.uptime_ms << ",\"state\":\"" << to_string(s.state)
      << "\",\"heartbeats_tx\":" << s.heartbeats_tx << ",\"heartbeats_rx\":" << s.heartbeats_rx
      << ",\"heartbeats_missed\":" << s.heartbeats_missed << ",\"io_period_us\":" << s.io_period_us
      << ",\"io_jitter_max_us\":" << s.io_jitter_max_us << ",\"io_overruns\":" << s.io_overruns
      << ",\"free_heap\":" << s.free_heap << ",\"faults\":" << s.faults
      << ",\"heartbeat_period_ms\":" << s.heartbeat_period_ms << ",\"miss_threshold\":" << unsigned(s.miss_threshold)
      << ",\"io_report_period_ms\":" << s.io_report_period_ms << ",\"tasks\":[";
    bool first = true;
    for (const auto& t : s.tasks) {
        if (!t)
            continue;
        if (!first)
            o << ",";
        first = false;
        o << "{\"name\":\"" << json_escape(t->name) << "\",\"stack_hwm_words\":" << t->stack_hwm_words
          << ",\"runtime_pct\":" << unsigned(t->runtime_pct) << "}";
    }
    o << "]}}";
    return o.str();
}

std::string Daemon::status_json() const
{
    const std::uint64_t t = now_ms();
    std::ostringstream o;
    o << "{\"ok\":true,\"version\":\"" << kVersion << "\",\"build\":\"" << ZION_APU_BUILD_ID
      << "\",\"uptime_ms\":" << (t - start_ms_) << ",\"boot_id\":" << boot_id_ << ",\"transport\":\""
      << json_escape(deps_.transport ? deps_.transport->describe() : "") << "\",\"link\":{\"state\":\""
      << to_string(link_.state()) << "\",\"heartbeat_period_ms\":" << link_.period_ms()
      << ",\"miss_threshold\":" << link_.miss_threshold() << ",\"consecutive_miss\":" << link_.consecutive_miss()
      << ",\"total_miss\":" << link_.total_miss() << ",\"rx\":" << link_.rx_count()
      << ",\"seq_gaps\":" << link_.seq_gaps() << ",\"peer_restarts\":" << link_.peer_restarts()
      << ",\"transitions\":" << link_.transitions() << "},\"rpu\":{\"hello\":" << (peer_.hello ? "true" : "false")
      << ",\"fw\":\"" << unsigned(peer_.major) << "." << unsigned(peer_.minor) << "." << unsigned(peer_.patch)
      << "\",\"build\":\"" << json_escape(peer_.build) << "\",\"uptime_ms\":" << peer_.last_hb_uptime_ms
      << ",\"load_pct\":" << unsigned(peer_.load_pct) << ",\"inputs\":" << peer_.last_inputs
      << ",\"outputs\":" << peer_.last_outputs << ",\"io_samples\":" << peer_.io_samples << "}";
    if (failover_) {
        o << ",\"failover\":{\"phase\":\"" << to_string(failover_->phase()) << "\",\"image\":\""
          << to_string(failover_->image()) << "\",\"firmware\":\"" << json_escape(failover_->current_image_name())
          << "\",\"attempts\":" << failover_->attempts() << ",\"failovers\":" << failover_->failovers()
          << ",\"failures\":" << failover_->total_failures() << "}";
    }
    o << "}";
    return o.str();
}

// ---- control commands ---------------------------------------------------------------------

bool Daemon::answer_pending(std::uint32_t msg_id, Pending::Kind kind, const std::string& json, bool ok)
{
    for (auto it = pending_.begin(); it != pending_.end(); ++it) {
        if (it->msg_id == msg_id && it->kind == kind) {
            if (ok && it->on_ok)
                it->on_ok();
            if (control_)
                control_->respond(it->client, json);
            pending_.erase(it);
            return true;
        }
    }
    return false;
}

void Daemon::expire_pending()
{
    const std::uint64_t t = now_ms();
    for (auto it = pending_.begin(); it != pending_.end();) {
        if (t >= it->deadline_ms) {
            if (control_)
                control_->respond(it->client, err_json("timeout waiting for RPU"));
            it = pending_.erase(it);
        } else {
            ++it;
        }
    }
}

void Daemon::handle_command(ControlServer::ClientId id, const std::string& line)
{
    const auto w = split(line);
    if (w.empty())
        return;
    const std::string& cmd = w[0];
    auto reply = [&](const std::string& j) { control_->respond(id, j); };
    const std::uint64_t up = now_ms() - start_ms_;

    if (cmd == "ping")
        return reply("{\"ok\":true,\"pong\":true}");
    if (cmd == "version") {
        return reply(std::string("{\"ok\":true,\"version\":\"") + kVersion + "\",\"build\":\"" + ZION_APU_BUILD_ID +
                     "\",\"proto\":" + std::to_string(kProtoVersion) + "}");
    }
    if (cmd == "status")
        return reply(status_json());
    if (cmd == "metrics") {
        update_gauges();
        return reply("{\"ok\":true,\"text\":\"" + json_escape(metrics_.prometheus()) + "\"}");
    }
    if (cmd == "metrics-json") {
        update_gauges();
        return reply("{\"ok\":true,\"metrics\":" + metrics_.json() + "}");
    }
    if (cmd == "reload") {
        request_reload();
        return reply("{\"ok\":true,\"detail\":\"reload scheduled\"}");
    }
    if (cmd == "log-level") {
        LogLevel lv;
        if (w.size() != 2 || !parse_level(w[1], lv))
            return reply(err_json("usage: log-level debug|info|warn|error"));
        log_.set_level(lv);
        return reply("{\"ok\":true}");
    }
    if (cmd == "rpu-status") {
        if (link_.state() == link::LinkState::Down)
            return reply(err_json("link down"));
        const std::uint32_t mid = next_id();
        pending_.push_back({id, mid, now_ms() + kPendingTimeoutMs, Pending::Kind::Status, nullptr});
        send(make_get_status(mid, up));
        return;
    }
    if (cmd == "set-output") {
        std::uint32_t mask = 0, value = 0;
        if (w.size() != 3 || !parse_u32(w[1], mask) || !parse_u32(w[2], value))
            return reply(err_json("usage: set-output <mask> <value>"));
        if (link_.state() == link::LinkState::Down)
            return reply(err_json("link down"));
        const std::uint32_t mid = next_id();
        pending_.push_back({id, mid, now_ms() + kPendingTimeoutMs, Pending::Kind::Ack, nullptr});
        send(make_set_output(mid, up, mask, value));
        return;
    }
    if (cmd == "set-config") {
        std::uint32_t hb = 0, miss = 0, io = 0, rpt = 0;
        for (std::size_t i = 1; i < w.size(); ++i) {
            const auto eq = w[i].find('=');
            std::uint32_t v = 0;
            if (eq == std::string::npos || !parse_u32(w[i].substr(eq + 1), v))
                return reply(err_json("usage: set-config [hb_ms=N] [miss=N] [io_us=N] [report_ms=N]"));
            const std::string k = w[i].substr(0, eq);
            if (k == "hb_ms")
                hb = v;
            else if (k == "miss")
                miss = v;
            else if (k == "io_us")
                io = v;
            else if (k == "report_ms")
                rpt = v;
            else
                return reply(err_json("unknown key " + k));
        }
        if (w.size() == 1)
            return reply(err_json("usage: set-config [hb_ms=N] [miss=N] [io_us=N] [report_ms=N]"));
        if (hb > 0xFFFF || miss > 0xFF || rpt > 0xFFFF)
            return reply(err_json("value out of range"));
        if (link_.state() == link::LinkState::Down)
            return reply(err_json("link down"));
        const std::uint32_t mid = next_id();
        // keep our own liveness expectations in step with the RPU, but only once it accepted the change
        std::function<void()> on_ok;
        if (hb != 0 || miss != 0)
            on_ok = [this, hb, miss] {
                if (hb != 0)
                    cfg_.heartbeat_period_ms = hb;
                if (miss != 0)
                    cfg_.miss_threshold = miss;
                link_.reconfigure(now_ms(), hb, miss);
            };
        pending_.push_back({id, mid, now_ms() + kPendingTimeoutMs, Pending::Kind::Ack, std::move(on_ok)});
        send(make_set_config(mid, up, static_cast<std::uint16_t>(hb), static_cast<std::uint8_t>(miss), io,
                             static_cast<std::uint16_t>(rpt)));
        return;
    }
    if (cmd == "restart-rpu") {
        if (!failover_)
            return reply(err_json("remoteproc management is disabled ([remoteproc] manage = false)"));
        failover_->begin(now_ms());
        ZLOG_WARN(log_, "RPU restart requested over the control socket");
        if (failover_->phase() == Failover::Phase::Failed)
            return reply(err_json("cannot restart: " + failover_->last_error()));
        return reply("{\"ok\":true,\"detail\":\"restart scheduled\"}");
    }
    if (cmd == "shutdown-rpu") {
        if (!failover_ || !deps_.remoteproc)
            return reply(err_json("remoteproc management is disabled"));
        std::string e;
        const bool ok = deps_.remoteproc->stop(e);
        ZLOG_WARN(log_, "RPU stop requested over the control socket: %s", ok ? "ok" : e.c_str());
        return reply(ok ? "{\"ok\":true}" : err_json(e));
    }
    if (cmd == "quit")
        return reply("{\"ok\":true}");
    reply(err_json("unknown command '" + cmd +
                   "' (ping version status rpu-status metrics metrics-json set-output "
                   "set-config log-level reload restart-rpu shutdown-rpu)"));
}

// ---- loop -----------------------------------------------------------------------------------

void Daemon::update_gauges()
{
    metrics_.set("link_state", static_cast<double>(static_cast<int>(link_.state())));
    metrics_.set("heartbeats_missed_total", link_.total_miss());
    metrics_.set("seq_gaps_total", link_.seq_gaps());
    metrics_.set("peer_restarts_total", link_.peer_restarts());
    metrics_.set("rpu_load_percent", peer_.load_pct);
    metrics_.set("rpu_uptime_ms", static_cast<double>(peer_.last_hb_uptime_ms));
    metrics_.set("rpu_inputs", peer_.last_inputs);
    metrics_.set("rpu_outputs", peer_.last_outputs);
    metrics_.set("uptime_seconds", static_cast<double>(now_ms() - start_ms_) / 1000.0);
    if (failover_) {
        metrics_.set("failover_phase", static_cast<double>(static_cast<int>(failover_->phase())));
        metrics_.set("failovers_total", failover_->failovers());
    }
}

void Daemon::timers()
{
    const std::uint64_t t = now_ms();

    if (!deps_.transport->is_open()) {
        if (t >= next_open_ms_)
            open_transport();
    } else {
        on_link_change(link_.tick(t));
        if (t >= next_hb_ms_) {
            if (!hello_acked_)
                send_hello(); // our Hello may have been sent before the RPU was listening
            send_heartbeat();
            next_hb_ms_ += link_.period_ms();
            if (next_hb_ms_ <= t)
                next_hb_ms_ = t + link_.period_ms();
        }
    }
    if (failover_)
        failover_->tick(t);
    expire_pending();

    if (watchdog_ms_ != 0 && t >= next_watchdog_ms_) {
        sd_notify("WATCHDOG=1");
        next_watchdog_ms_ = t + watchdog_ms_ / 2;
    }
}

std::uint32_t Daemon::next_wait_ms() const
{
    const std::uint64_t t = now_ms();
    std::uint32_t w = 1000;
    auto upd = [&](std::uint64_t at) {
        const std::uint32_t d = at <= t ? 0u : static_cast<std::uint32_t>(std::min<std::uint64_t>(at - t, 1000));
        w = std::min(w, d);
    };
    if (!deps_.transport->is_open())
        upd(next_open_ms_);
    else {
        upd(next_hb_ms_);
        w = std::min(w, link_.ms_to_deadline(t));
    }
    if (failover_)
        w = std::min(w, failover_->ms_to_deadline(t));
    if (!pending_.empty())
        w = std::min<std::uint32_t>(w, 100);
    if (watchdog_ms_ != 0)
        upd(next_watchdog_ms_);
    return w;
}

void Daemon::step(int max_wait_ms)
{
    std::vector<pollfd> fds;
    fds.push_back({wake_fd_, POLLIN, 0});
    const std::size_t transport_idx = fds.size();
    const bool have_t = deps_.transport->is_open();
    if (have_t)
        fds.push_back({deps_.transport->fd(), POLLIN, 0});
    const std::size_t control_begin = fds.size();
    if (control_)
        control_->add_pollfds(fds);

    const std::uint32_t w =
        std::min<std::uint32_t>(next_wait_ms(), static_cast<std::uint32_t>(std::max(0, max_wait_ms)));
    const int rc = ::poll(fds.data(), fds.size(), static_cast<int>(w));
    if (rc > 0) {
        if ((fds[0].revents & POLLIN) != 0) {
            std::uint64_t v;
            (void)!::read(wake_fd_, &v, sizeof(v));
        }
        if (have_t && fds[transport_idx].revents != 0)
            pump_rx();
        if (control_) {
            std::vector<pollfd> cf(fds.begin() + static_cast<std::ptrdiff_t>(control_begin), fds.end());
            control_->service(cf);
        }
    }
    // always drain: a loopback/sim peer may have queued data without waking us this round
    if (deps_.transport->is_open())
        pump_rx();
    timers();
    if (reload_.exchange(false))
        do_reload();
    if (dump_.exchange(false)) {
        update_gauges();
        ZLOG_INFO(log_, "dump: %s", status_json().c_str());
    }
}

void Daemon::do_reload()
{
    if (deps_.config_path.empty()) {
        ZLOG_WARN(log_, "reload requested but no config file is in use");
        return;
    }
    ConfigResult r = load_config(deps_.config_path, true);
    for (const auto& e : r.errors)
        ZLOG_ERROR(log_, "reload rejected: %s", e.c_str());
    if (!r.ok())
        return;
    // Only settings that are safe to change live are applied; the rest need a restart.
    cfg_.log_level = r.config.log_level;
    log_.set_level(cfg_.log_level);
    cfg_.log_peer_heartbeats = r.config.log_peer_heartbeats;
    if (r.config.heartbeat_period_ms != cfg_.heartbeat_period_ms || r.config.miss_threshold != cfg_.miss_threshold) {
        cfg_.heartbeat_period_ms = r.config.heartbeat_period_ms;
        cfg_.miss_threshold = r.config.miss_threshold;
        link_.reconfigure(now_ms(), cfg_.heartbeat_period_ms, cfg_.miss_threshold);
        if (link_.state() == link::LinkState::Up || link_.state() == link::LinkState::Degraded) {
            send(make_set_config(next_id(), now_ms() - start_ms_, static_cast<std::uint16_t>(cfg_.heartbeat_period_ms),
                                 static_cast<std::uint8_t>(cfg_.miss_threshold), 0, 0));
        }
    }
    cfg_.rpu_io_period_us = r.config.rpu_io_period_us;
    cfg_.rpu_io_report_period_ms = r.config.rpu_io_report_period_ms;
    if (link_.state() == link::LinkState::Up)
        push_initial_config();
    ZLOG_INFO(log_, "configuration reloaded (log level, heartbeat, RPU I/O settings; other keys need a restart)");
}

int Daemon::run()
{
    while (!stop_.load())
        step(1000);
    return 0;
}

void Daemon::shutdown()
{
    if (!started_)
        return;
    started_ = false;
    sd_notify("STOPPING=1");
    if (deps_.transport && deps_.transport->is_open()) {
        send(make_goodbye(next_id(), now_ms() - start_ms_, "daemon shutdown"));
        deps_.transport->close();
    }
    (void)link_.stop();
    if (control_)
        control_->stop();
    ZLOG_INFO(log_, "zion-apud stopped");
}

} // namespace zion::apu
