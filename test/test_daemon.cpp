/**
 * @file test_daemon.cpp
 * @brief Daemon integration tests: scripted fake RPU over a loopback transport, injected clock.
 * @author sandesh ghimire
 * @copyright (C) SOCCENTRIC LLC
 */
#include <gtest/gtest.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#include <cstring>

#include "test_util.hpp"
#include "zion/apu/daemon.hpp"

using namespace zion::apu;
using S = link::LinkState;

namespace
{

/** Plays the RPU: answers like the real firmware does, but under test control. */
struct FakeRpu {
    std::unique_ptr<LoopbackTransport> t;
    std::vector<EnvelopePtr> rx;
    bool auto_ack_hello = true;
    bool auto_reply = true; // GetStatus / SetOutput / SetConfig
    link::Result config_result = link::Result::Ok;
    std::uint32_t seq = 0, boot_id = 0xB007;

    explicit FakeRpu(std::unique_ptr<LoopbackTransport> tr) : t(std::move(tr))
    {
        std::string err;
        EXPECT_TRUE(t->open(err));
    }
    void send(const Envelope& e)
    {
        auto b = encode(e);
        ASSERT_FALSE(b.empty());
        t->send(b.data(), b.size());
    }
    void send_hello()
    {
        Envelope e = make_envelope(1, 0);
        link::HelloT h;
        h.role = link::Role::Rpu;
        h.proto_version = kProtoVersion;
        h.fw_version = std::make_unique<link::Version>(1, 2, 3, 0);
        h.build = "fake";
        h.capabilities = 0xF;
        h.boot_id = boot_id;
        e.payload.Set(std::move(h));
        send(e);
    }
    void send_heartbeat(std::uint64_t up = 0)
    {
        send(make_heartbeat(100 + seq, up, seq, up, S::Up, 0, 7));
        ++seq;
    }
    void pump()
    {
        std::uint8_t buf[1024];
        for (int n; (n = t->recv(buf, sizeof(buf))) > 0;) {
            auto r = decode(buf, static_cast<std::size_t>(n));
            if (!r.ok())
                continue;
            Envelope& e = *r.env;
            if (auto_ack_hello && e.payload.type == link::Payload::Hello) {
                Envelope a = make_envelope(2, 0);
                link::HelloAckT ak;
                ak.role = link::Role::Rpu;
                ak.proto_version = kProtoVersion;
                ak.accepted = true;
                ak.boot_id = boot_id;
                a.payload.Set(std::move(ak));
                send(a);
            }
            if (auto_reply) {
                if (e.payload.type == link::Payload::GetStatus) {
                    Envelope s = make_envelope(e.msg_id, 5);
                    link::StatusT st;
                    st.role = link::Role::Rpu;
                    st.state = S::Up;
                    st.io_period_us = 1000;
                    auto ti = std::make_unique<link::TaskInfoT>();
                    ti->name = "io";
                    st.tasks.push_back(std::move(ti));
                    s.payload.Set(std::move(st));
                    send(s);
                } else if (e.payload.type == link::Payload::SetOutput) {
                    send(make_ack(3, 0, e.msg_id, link::Result::Ok, ""));
                } else if (e.payload.type == link::Payload::SetConfig) {
                    send(make_ack(4, 0, e.msg_id, config_result, config_result == link::Result::Ok ? "" : "no"));
                }
            }
            rx.push_back(std::move(r.env));
        }
    }
    int count(link::Payload p) const
    {
        int n = 0;
        for (const auto& e : rx)
            n += (e->payload.type == p);
        return n;
    }
    const Envelope* last(link::Payload p) const
    {
        for (auto it = rx.rbegin(); it != rx.rend(); ++it)
            if ((*it)->payload.type == p)
                return it->get();
        return nullptr;
    }
};

struct Harness {
    test::TempDir dir;
    std::uint64_t now = 10000;
    Logger log;
    std::vector<std::string> lines;
    Config cfg;
    std::unique_ptr<FakeRpu> rpu;
    std::unique_ptr<Daemon> d;
    LoopbackTransport* daemon_transport = nullptr;

    explicit Harness(const std::function<void(Config&)>& tweak = nullptr, std::unique_ptr<IRemoteproc> rp = nullptr,
                     std::function<void(Daemon::Deps&)> deps_tweak = nullptr)
        : log([] {
              Logger::Options o;
              o.level = LogLevel::Debug;
              return o;
          }())
    {
        log.set_tap([this](LogLevel, const std::string& m) { lines.push_back(m); });
        cfg.heartbeat_period_ms = 1000;
        cfg.miss_threshold = 3;
        cfg.control_socket = dir.file("c.sock");
        cfg.transport = TransportKind::Loopback;
        if (tweak)
            tweak(cfg);
        auto pair = LoopbackTransport::make_pair();
        daemon_transport = pair.first.get();
        rpu = std::make_unique<FakeRpu>(std::move(pair.second));
        Daemon::Deps deps;
        deps.transport = std::move(pair.first);
        deps.remoteproc = std::move(rp);
        deps.clock_ms = [this] { return now; };
        if (deps_tweak)
            deps_tweak(deps);
        d = std::make_unique<Daemon>(cfg, log, std::move(deps));
        std::string err;
        EXPECT_TRUE(d->start(err)) << err;
    }
    void spin(int rounds = 3)
    {
        for (int i = 0; i < rounds; ++i) {
            d->step(0);
            rpu->pump();
        }
    }
    void advance(std::uint64_t ms, std::uint64_t slice = 100)
    {
        for (std::uint64_t t = 0; t < ms; t += slice) {
            now += slice;
            spin(2);
        }
    }
    void bring_up()
    {
        rpu->send_hello();
        rpu->send_heartbeat();
        spin();
        ASSERT_EQ(d->link().state(), S::Up);
    }
    bool logged(const std::string& needle) const
    {
        for (const auto& l : lines)
            if (l.find(needle) != std::string::npos)
                return true;
        return false;
    }
    /** One control round trip. */
    std::string ctl(const std::string& cmd, int rounds = 8)
    {
        const int fd = ::socket(AF_UNIX, SOCK_STREAM, 0);
        sockaddr_un a{};
        a.sun_family = AF_UNIX;
        const std::string p = dir.file("c.sock");
        std::memcpy(a.sun_path, p.c_str(), p.size());
        if (::connect(fd, reinterpret_cast<sockaddr*>(&a), sizeof(a)) != 0) {
            ::close(fd);
            return "CONNECT-FAILED";
        }
        const std::string line = cmd + "\n";
        EXPECT_EQ(::write(fd, line.data(), line.size()), static_cast<ssize_t>(line.size()));
        std::string resp;
        for (int i = 0; i < rounds && resp.find('\n') == std::string::npos; ++i) {
            spin(1);
            pollfd pf{fd, POLLIN, 0};
            if (::poll(&pf, 1, 5) > 0) {
                char buf[8192];
                const ssize_t n = ::read(fd, buf, sizeof(buf));
                if (n > 0)
                    resp.append(buf, static_cast<std::size_t>(n));
            }
        }
        ::close(fd);
        return resp;
    }
};

bool has(const std::string& s, const std::string& n)
{
    return s.find(n) != std::string::npos;
}

} // namespace

TEST(Daemon, SendsHelloAndHeartbeatOnStart)
{
    Harness h;
    h.rpu->auto_ack_hello = false; // a silent peer: we stay in Handshake
    h.spin();
    EXPECT_EQ(h.rpu->count(link::Payload::Hello), 1);
    EXPECT_EQ(h.rpu->count(link::Payload::Heartbeat), 1);
    EXPECT_EQ(h.rpu->last(link::Payload::Hello)->payload.AsHello()->role, link::Role::Apu);
    EXPECT_EQ(h.d->link().state(), S::Handshake);
}

TEST(Daemon, ResendsHelloUntilAcknowledged)
{
    Harness h;
    h.rpu->auto_ack_hello = false;
    h.spin();
    EXPECT_EQ(h.rpu->count(link::Payload::Hello), 1);
    h.advance(1000);
    h.advance(1000);
    EXPECT_GE(h.rpu->count(link::Payload::Hello), 3);
    const int before = h.rpu->count(link::Payload::Hello);
    Envelope a = make_envelope(2, 0);
    link::HelloAckT ak;
    ak.role = link::Role::Rpu;
    ak.proto_version = kProtoVersion;
    ak.accepted = true;
    a.payload.Set(std::move(ak));
    h.rpu->send(a);
    h.spin();
    h.advance(2000);
    EXPECT_EQ(h.rpu->count(link::Payload::Hello), before);
}

TEST(Daemon, ReachesUpAndAnswersHello)
{
    Harness h;
    h.bring_up();
    EXPECT_EQ(h.rpu->count(link::Payload::HelloAck), 1);
    EXPECT_TRUE(h.logged("rx Hello: RPU fw 1.2.3 build=fake"));
    EXPECT_TRUE(h.logged("link: up"));
}

TEST(Daemon, SendsHeartbeatsPeriodicallyWithIncreasingSequence)
{
    Harness h;
    h.bring_up();
    for (int i = 0; i < 5; ++i) {
        h.advance(1000);
        h.rpu->send_heartbeat();
        h.spin();
    }
    EXPECT_GE(h.rpu->count(link::Payload::Heartbeat), 5);
    std::uint32_t prev = 0;
    bool first = true;
    for (const auto& e : h.rpu->rx) {
        if (e->payload.type != link::Payload::Heartbeat)
            continue;
        const auto seq = e->payload.AsHeartbeat()->seq;
        if (!first) {
            EXPECT_EQ(seq, prev + 1);
        }
        prev = seq;
        first = false;
    }
}

TEST(Daemon, PrintsEveryPeerHeartbeatToTheLog)
{
    Harness h;
    h.bring_up();
    for (int i = 0; i < 3; ++i) {
        h.advance(1000);
        h.rpu->send_heartbeat(static_cast<std::uint64_t>(i) * 1000);
        h.spin();
    }
    int n = 0;
    for (const auto& l : h.lines)
        n += has(l, "rx Heartbeat from RPU: seq=");
    EXPECT_GE(n, 4);
    EXPECT_EQ(h.d->metrics().get("heartbeats_rx_total"), static_cast<double>(n));
}

TEST(Daemon, PeerHeartbeatLoggingCanBeDisabled)
{
    Harness h([](Config& c) { c.log_peer_heartbeats = false; });
    h.bring_up();
    for (const auto& l : h.lines)
        EXPECT_FALSE(has(l, "rx Heartbeat from RPU"));
    EXPECT_EQ(h.d->metrics().get("heartbeats_rx_total"), 1.0);
}

TEST(Daemon, DetectsLossAndRecovers)
{
    Harness h;
    h.bring_up();
    h.rpu->auto_ack_hello = false; // the RPU hangs: it no longer answers our Hello probes either
    h.advance(1100);
    EXPECT_EQ(h.d->link().state(), S::Degraded);
    h.advance(2200);
    EXPECT_EQ(h.d->link().state(), S::Lost);
    EXPECT_GE(h.d->link().total_miss(), 3u);
    h.rpu->send_heartbeat();
    h.spin();
    EXPECT_EQ(h.d->link().state(), S::Handshake); // re-handshake after loss
    h.rpu->auto_ack_hello = true;
    h.rpu->send_hello();
    h.spin();
    EXPECT_EQ(h.d->link().state(), S::Up);
    // we keep sending while the peer is gone, and re-announce with Hello during Lost
    EXPECT_GE(h.rpu->count(link::Payload::Hello), 2);
}

TEST(Daemon, CountsInvalidMessagesWithoutDisturbingTheLink)
{
    Harness h;
    h.bring_up();
    const std::uint8_t junk[] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16};
    h.rpu->t->send(junk, sizeof(junk));
    h.spin();
    EXPECT_EQ(h.d->metrics().get("rx_invalid_total"), 1.0);
    EXPECT_EQ(h.d->link().state(), S::Up);
}

TEST(Daemon, DetectsPeerRestartViaBootId)
{
    Harness h;
    h.bring_up();
    h.rpu->boot_id = 0xB008;
    h.rpu->send_hello();
    h.spin();
    EXPECT_EQ(h.d->link().peer_restarts(), 1u);
    EXPECT_TRUE(h.logged("RPU restarted"));
}

TEST(Daemon, ForwardsRpuLogMessages)
{
    Harness h;
    h.bring_up();
    Envelope e = make_envelope(9, 0);
    link::LogT l;
    l.severity = link::Severity::Warn;
    l.text = "sensor timeout";
    e.payload.Set(std::move(l));
    h.rpu->send(e);
    h.spin();
    EXPECT_TRUE(h.logged("[rpu] sensor timeout"));
}

TEST(Daemon, GoodbyeOnShutdown)
{
    Harness h;
    h.bring_up();
    h.d->shutdown();
    h.rpu->pump();
    EXPECT_EQ(h.rpu->count(link::Payload::Goodbye), 1);
}

TEST(Daemon, PeerGoodbyeReturnsToHandshake)
{
    Harness h;
    h.bring_up();
    h.rpu->auto_ack_hello = false;
    h.rpu->send(make_goodbye(1, 0, "reset"));
    h.spin();
    EXPECT_EQ(h.d->link().state(), S::Handshake);
}

TEST(Daemon, GoodbyeInHandshakeDoesNotTransientlyGoUp)
{
    Harness h([](Config& c) {
        c.rpu_io_period_us = 500;
        c.rpu_io_report_period_ms = 20;
    });
    h.rpu->auto_ack_hello = false; // the peer only says Goodbye
    // Stay in Handshake (the peer has not sent anything yet).
    EXPECT_EQ(h.d->link().state(), S::Handshake);
    const auto before = h.d->link().transitions();
    h.rpu->send(make_goodbye(1, 0, "reset"));
    h.spin();
    EXPECT_EQ(h.d->link().state(), S::Handshake);
    EXPECT_EQ(h.d->link().transitions(), before);         // no Up transition
    EXPECT_EQ(h.rpu->count(link::Payload::SetConfig), 0); // initial config only on Up
}

TEST(Daemon, GoodbyeInDegradedGoesStraightToHandshake)
{
    Harness h;
    h.bring_up();
    h.rpu->auto_ack_hello = false; // do not let the fake peer re-handshake automatically
    h.advance(1100);               // one missed period -> Degraded
    ASSERT_EQ(h.d->link().state(), S::Degraded);
    const auto before = h.d->link().transitions();
    h.rpu->send(make_goodbye(1, 0, "reset"));
    h.spin();
    EXPECT_EQ(h.d->link().state(), S::Handshake);
    EXPECT_EQ(h.d->link().transitions(), before + 1u); // one transition, not Degraded->Up->Handshake
}

TEST(DaemonControl, PingVersionStatusMetrics)
{
    Harness h;
    h.bring_up();
    EXPECT_TRUE(has(h.ctl("ping"), "\"pong\":true"));
    EXPECT_TRUE(has(h.ctl("version"), "\"proto\":1"));
    const auto st = h.ctl("status");
    EXPECT_TRUE(has(st, "\"state\":\"up\""));
    EXPECT_TRUE(has(st, "\"fw\":\"1.2.3\""));
    EXPECT_TRUE(has(st, "\"build\":\"fake\""));
    const auto m = h.ctl("metrics");
    EXPECT_TRUE(has(m, "zion_apu_link_state 2"));
    EXPECT_TRUE(has(m, "zion_apu_heartbeats_rx_total"));
    EXPECT_TRUE(has(h.ctl("metrics-json"), "\"link_state\":2"));
    EXPECT_TRUE(has(h.ctl("bogus"), "unknown command"));
    EXPECT_TRUE(has(h.ctl("log-level nonsense"), "usage"));
    EXPECT_TRUE(has(h.ctl("log-level warn"), "\"ok\":true"));
    EXPECT_EQ(h.log.level(), LogLevel::Warn);
}

TEST(DaemonControl, RpuStatusRoundTrip)
{
    Harness h;
    h.bring_up();
    const auto r = h.ctl("rpu-status");
    EXPECT_TRUE(has(r, "\"ok\":true")) << r;
    EXPECT_TRUE(has(r, "\"io_period_us\":1000"));
    EXPECT_TRUE(has(r, "\"name\":\"io\""));
}

TEST(DaemonControl, RpuStatusTimesOutWhenRpuIsSilent)
{
    Harness h;
    h.bring_up();
    h.rpu->auto_reply = false;
    const int fd = ::socket(AF_UNIX, SOCK_STREAM, 0);
    sockaddr_un a{};
    a.sun_family = AF_UNIX;
    const std::string p = h.dir.file("c.sock");
    std::memcpy(a.sun_path, p.c_str(), p.size());
    ASSERT_EQ(::connect(fd, reinterpret_cast<sockaddr*>(&a), sizeof(a)), 0);
    ASSERT_GT(::write(fd, "rpu-status\n", 11), 0);
    h.spin();
    h.advance(2500, 100);
    char buf[256] = {};
    pollfd pf{fd, POLLIN, 0};
    ASSERT_GT(::poll(&pf, 1, 100), 0);
    ASSERT_GT(::read(fd, buf, sizeof(buf)), 0);
    EXPECT_TRUE(has(buf, "timeout"));
    ::close(fd);
}

TEST(DaemonControl, SetOutputAckedByRpu)
{
    Harness h;
    h.bring_up();
    EXPECT_TRUE(has(h.ctl("set-output 0xF0 0x50"), "\"result\":\"Ok\""));
    const auto* so = h.rpu->last(link::Payload::SetOutput);
    ASSERT_NE(so, nullptr);
    EXPECT_EQ(so->payload.AsSetOutput()->mask, 0xF0u);
    EXPECT_EQ(so->payload.AsSetOutput()->value, 0x50u);
    EXPECT_TRUE(has(h.ctl("set-output nope"), "usage"));
}

TEST(DaemonControl, ControlRefusedWhileLinkDown)
{
    Harness h; // never brought up: Handshake, not Down - stop the transport to force Down
    h.d->shutdown();
    EXPECT_EQ(h.ctl("ping"), "CONNECT-FAILED");
}

TEST(DaemonControl, SetConfigAppliesLocallyOnlyAfterRpuAccepts)
{
    Harness h;
    h.bring_up();
    h.rpu->config_result = link::Result::BadArgument;
    EXPECT_TRUE(has(h.ctl("set-config hb_ms=200 miss=4"), "BadArgument"));
    EXPECT_EQ(h.d->link().period_ms(), 1000u);
    h.rpu->config_result = link::Result::Ok;
    EXPECT_TRUE(has(h.ctl("set-config hb_ms=200 miss=4"), "\"result\":\"Ok\""));
    EXPECT_EQ(h.d->link().period_ms(), 200u);
    EXPECT_EQ(h.d->link().miss_threshold(), 4u);
    EXPECT_TRUE(has(h.ctl("set-config"), "usage"));
    EXPECT_TRUE(has(h.ctl("set-config bogus=1"), "unknown key"));
}

TEST(DaemonControl, RemoteprocCommandsRefusedByDefault)
{
    Harness h;
    h.bring_up();
    EXPECT_TRUE(has(h.ctl("restart-rpu"), "disabled"));
    EXPECT_TRUE(has(h.ctl("shutdown-rpu"), "disabled"));
}

TEST(Daemon, PushesInitialRpuConfigWhenLinkComesUp)
{
    Harness h([](Config& c) {
        c.rpu_io_period_us = 500;
        c.rpu_io_report_period_ms = 20;
    });
    h.bring_up();
    const auto* sc = h.rpu->last(link::Payload::SetConfig);
    ASSERT_NE(sc, nullptr);
    EXPECT_EQ(sc->payload.AsSetConfig()->io_period_us, 500u);
    EXPECT_EQ(sc->payload.AsSetConfig()->io_report_period_ms, 20u);
}

TEST(Daemon, PushesHeartbeatConfigWhenNonDefault)
{
    Harness h([](Config& c) {
        c.heartbeat_period_ms = 400;
        c.miss_threshold = 4;
    });
    h.bring_up();
    const auto* sc = h.rpu->last(link::Payload::SetConfig);
    ASSERT_NE(sc, nullptr);
    EXPECT_EQ(sc->payload.AsSetConfig()->heartbeat_period_ms, 400u);
    EXPECT_EQ(sc->payload.AsSetConfig()->miss_threshold, 4u);
    EXPECT_EQ(sc->payload.AsSetConfig()->io_period_us, 0u);
    EXPECT_EQ(sc->payload.AsSetConfig()->io_report_period_ms, 0u);
}

TEST(Daemon, RemembersControlSetConfigAcrossReconnect)
{
    Harness h;
    h.bring_up();
    h.rpu->config_result = link::Result::Ok;
    ASSERT_TRUE(has(h.ctl("set-config hb_ms=200 miss=4"), "\"result\":\"Ok\""));
    EXPECT_EQ(h.d->link().period_ms(), 200u);
    // Lose the link, then recover: the new timing must be pushed again.
    h.rpu->auto_ack_hello = false;
    h.advance(3000);
    ASSERT_EQ(h.d->link().state(), S::Lost);
    h.rpu->auto_ack_hello = true;
    h.rpu->send_hello();
    h.rpu->send_heartbeat();
    h.spin();
    ASSERT_EQ(h.d->link().state(), S::Up);
    const auto* sc = h.rpu->last(link::Payload::SetConfig);
    ASSERT_NE(sc, nullptr);
    EXPECT_EQ(sc->payload.AsSetConfig()->heartbeat_period_ms, 200u);
    EXPECT_EQ(sc->payload.AsSetConfig()->miss_threshold, 4u);
}

TEST(Daemon, LogsRejectedUnsolicitedConfigAck)
{
    Harness h([](Config& c) { c.rpu_io_period_us = 500; });
    h.rpu->config_result = link::Result::BadArgument;
    h.bring_up();
    EXPECT_TRUE(h.logged("RPU rejected request"));
    EXPECT_TRUE(h.logged("BadArgument"));
}

TEST(Daemon, ReloadAppliesLogLevelAndHeartbeat)
{
    test::TempDir cfgdir;
    cfgdir.write("a.conf", "[general]\nlog_level = debug\n[link]\nheartbeat_period_ms = 1000\n");
    Harness h(nullptr, nullptr, [&](Daemon::Deps& d) { d.config_path = cfgdir.file("a.conf"); });
    h.bring_up();
    cfgdir.write("a.conf", "[general]\nlog_level = error\n[link]\nheartbeat_period_ms = 400\nmiss_threshold = 4\n");
    h.d->request_reload();
    h.spin();
    EXPECT_EQ(h.log.level(), LogLevel::Error);
    EXPECT_EQ(h.d->link().period_ms(), 400u);
    const auto* sc = h.rpu->last(link::Payload::SetConfig);
    ASSERT_NE(sc, nullptr);
    EXPECT_EQ(sc->payload.AsSetConfig()->heartbeat_period_ms, 400u);
}

TEST(Daemon, BadReloadIsRejectedAndOldConfigKept)
{
    test::TempDir cfgdir;
    cfgdir.write("a.conf", "[link]\nheartbeat_period_ms = 1000\n");
    Harness h(nullptr, nullptr, [&](Daemon::Deps& d) { d.config_path = cfgdir.file("a.conf"); });
    h.bring_up();
    cfgdir.write("a.conf", "[link]\nheartbeat_period_ms = 5\n");
    h.d->request_reload();
    h.spin();
    EXPECT_EQ(h.d->link().period_ms(), 1000u);
    EXPECT_TRUE(h.logged("reload rejected"));
}

// ---- transport reconnect ------------------------------------------------------------------

namespace
{
/** Transport whose open() fails a configurable number of times first. */
class Flaky final : public Transport
{
  public:
    explicit Flaky(int fail_first) : fails_(fail_first) {}
    bool open(std::string& err) override
    {
        ++opens;
        if (fails_ > 0) {
            --fails_;
            err = "not ready";
            return false;
        }
        open_ = true;
        return true;
    }
    void close() noexcept override { open_ = false; }
    bool is_open() const noexcept override { return open_; }
    int fd() const noexcept override { return -1; }
    int send(const std::uint8_t*, std::size_t) override
    {
        ++sent;
        return 0;
    }
    int recv(std::uint8_t*, std::size_t) override { return 0; }
    std::string describe() const override { return "flaky"; }
    int opens = 0, sent = 0;

  private:
    int fails_;
    bool open_ = false;
};
} // namespace

TEST(Daemon, RetriesTransportOpenUntilItSucceeds)
{
    test::TempDir dir;
    std::uint64_t now = 5000;
    Logger log([] {
        Logger::Options o;
        o.level = LogLevel::Fatal;
        return o;
    }());
    Config cfg;
    cfg.control_socket = dir.file("c.sock");
    cfg.reconnect_ms = 500;
    auto fl = std::make_unique<Flaky>(2);
    Flaky* raw = fl.get();
    Daemon::Deps deps;
    deps.transport = std::move(fl);
    deps.clock_ms = [&] { return now; };
    Daemon d(cfg, log, std::move(deps));
    std::string err;
    ASSERT_TRUE(d.start(err));
    EXPECT_EQ(raw->opens, 1);
    EXPECT_FALSE(raw->is_open());
    for (int i = 0; i < 30 && !raw->is_open(); ++i) {
        now += 100;
        d.step(0);
    }
    EXPECT_TRUE(raw->is_open());
    EXPECT_EQ(raw->opens, 3);
    EXPECT_EQ(d.link().state(), S::Handshake);
    EXPECT_GE(raw->sent, 2); // Hello + Heartbeat
}

// ---- managed remoteproc + failover through the daemon -------------------------------------

namespace
{
struct DaemonRp : IRemoteproc {
    std::string st = "offline", fw;
    std::vector<std::string> log;
    bool exists() const override { return true; }
    std::string state() const override { return st; }
    std::string firmware() const override { return fw; }
    bool set_firmware(const std::string& n, std::string&) override
    {
        fw = n;
        log.push_back("fw:" + n);
        return true;
    }
    bool start(std::string&) override
    {
        st = "running";
        log.push_back("start");
        return true;
    }
    bool stop(std::string&) override
    {
        st = "offline";
        log.push_back("stop");
        return true;
    }
};
} // namespace

TEST(DaemonFailover, FallsBackToPreviousImageWhenCurrentNeverHeartbeats)
{
    test::TempDir fw;
    fw.write("cur.elf", "x");
    fw.write("prev.elf", "x");
    auto rp = std::make_unique<DaemonRp>();
    DaemonRp* rpp = rp.get();
    Harness h(
        [&](Config& c) {
            c.rproc_manage = true;
            c.fw_dir = fw.path();
            c.fw_current = "cur.elf";
            c.fw_previous = "prev.elf";
            c.boot_deadline_ms = 1000;
            c.max_attempts = 1;
            c.settle_ms = 100;
        },
        std::move(rp));
    // current image: silent -> deadline -> previous image
    h.advance(1600, 50); // current: start ~0.1 s, deadline ~1.1 s, then previous is started
    EXPECT_EQ(rpp->fw, "prev.elf");
    EXPECT_TRUE(has(h.ctl("status"), "\"image\":\"previous\""));
    // previous image boots and heartbeats
    h.bring_up();
    const auto st = h.ctl("status");
    EXPECT_TRUE(has(st, "\"phase\":\"running\"")) << st;
    EXPECT_TRUE(has(st, "\"failovers\":1"));
    EXPECT_EQ(h.d->metrics().get("failovers_total"), 0.0); // gauges refresh on demand
    EXPECT_TRUE(has(h.ctl("metrics-json"), "\"failovers_total\":1"));
}

namespace
{
/** Transport with a scripted receive queue and an injectable receive error. */
class QueueTransport final : public Transport
{
  public:
    bool open(std::string&) override
    {
        open_ = true;
        return true;
    }
    void close() noexcept override { open_ = false; }
    bool is_open() const noexcept override { return open_; }
    int fd() const noexcept override { return -1; }
    int send(const std::uint8_t*, std::size_t) override { return open_ ? 0 : -ENOTCONN; }
    int recv(std::uint8_t* buf, std::size_t cap) override
    {
        if (fail_recv)
            return -EIO;
        if (q.empty())
            return 0;
        auto m = std::move(q.front());
        q.pop_front();
        const std::size_t n = m.size() < cap ? m.size() : cap;
        std::memcpy(buf, m.data(), n);
        return static_cast<int>(n);
    }
    std::string describe() const override { return "queue"; }
    void push(const Envelope& e)
    {
        auto b = encode(e);
        q.emplace_back(b.begin(), b.end());
    }
    bool fail_recv = false;

  private:
    std::deque<std::vector<std::uint8_t>> q;
    bool open_ = false;
};
} // namespace

TEST(DaemonFailover, TransportCloseWhileRunningTriggersFailover)
{
    test::TempDir fw;
    fw.write("cur.elf", "x");
    auto rp = std::make_unique<DaemonRp>();
    DaemonRp* rpp = rp.get();
    auto tr = std::make_unique<QueueTransport>();
    QueueTransport* trp = tr.get();
    Logger log([] {
        Logger::Options o;
        o.level = LogLevel::Fatal;
        return o;
    }());
    Config cfg;
    cfg.control_enabled = false;
    cfg.rproc_manage = true;
    cfg.fw_dir = fw.path();
    cfg.fw_current = "cur.elf";
    cfg.fw_previous = "";
    cfg.boot_deadline_ms = 5000;
    cfg.settle_ms = 100;
    std::uint64_t now = 10000;
    Daemon::Deps deps;
    deps.transport = std::move(tr);
    deps.remoteproc = std::move(rp);
    deps.clock_ms = [&] { return now; };
    Daemon d(cfg, log, std::move(deps));
    std::string err;
    ASSERT_TRUE(d.start(err));
    for (int i = 0; i < 6; ++i) {
        now += 50;
        d.step(0);
    }
    Envelope hello = make_envelope(1, 0);
    link::HelloT h;
    h.role = link::Role::Rpu;
    h.proto_version = kProtoVersion;
    h.boot_id = 7;
    hello.payload.Set(std::move(h));
    trp->push(hello);
    trp->push(make_heartbeat(2, 0, 0, 0, S::Up, 0, 0));
    d.step(0);
    ASSERT_EQ(d.link().state(), S::Up);
    ASSERT_NE(d.status_json().find("\"phase\":\"running\""), std::string::npos);
    trp->fail_recv = true;
    d.step(0);
    EXPECT_EQ(d.link().state(), S::Down);
    EXPECT_NE(d.status_json().find("\"phase\":\"settling\""), std::string::npos);
    EXPECT_FALSE(rpp->log.empty()); // stop was requested for the running core
    d.request_stop();
}

TEST(DaemonFailover, ControlCanRestartAndStopTheCore)
{
    test::TempDir fw;
    fw.write("cur.elf", "x");
    auto rp = std::make_unique<DaemonRp>();
    DaemonRp* rpp = rp.get();
    Harness h(
        [&](Config& c) {
            c.rproc_manage = true;
            c.fw_dir = fw.path();
            c.fw_current = "cur.elf";
            c.fw_previous = "";
            c.boot_deadline_ms = 5000;
            c.settle_ms = 100;
        },
        std::move(rp));
    h.advance(500, 50);
    h.bring_up();
    EXPECT_TRUE(has(h.ctl("shutdown-rpu"), "\"ok\":true"));
    EXPECT_EQ(rpp->st, "offline");
    EXPECT_TRUE(has(h.ctl("restart-rpu"), "restart scheduled"));
    h.advance(500, 50);
    EXPECT_EQ(rpp->st, "running");
}
