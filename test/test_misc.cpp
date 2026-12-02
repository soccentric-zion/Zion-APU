/**
 * @file test_misc.cpp
 * @brief Logger, metrics, sd_notify, transports and control server tests.
 * @author sandesh ghimire
 * @copyright (C) Soccentric LLC
 */
#include <gtest/gtest.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#include <cstring>

#include "test_util.hpp"
#include "zion/apu/control.hpp"
#include "zion/apu/logger.hpp"
#include "zion/apu/metrics.hpp"
#include "zion/apu/sdnotify.hpp"
#include "zion/apu/transport.hpp"

using namespace zion::apu;

// ---- logger -------------------------------------------------------------------------------

TEST(Logger, LevelFilterAndTap)
{
    Logger::Options o;
    o.level = LogLevel::Warn;
    o.file = "";
    Logger lg(o);
    std::vector<std::string> got;
    lg.set_tap([&](LogLevel, const std::string& m) { got.push_back(m); });
    lg.log(LogLevel::Info, "hidden");
    lg.log(LogLevel::Warn, "shown");
    lg.logf(LogLevel::Error, "n=%d", 7);
    ASSERT_EQ(got.size(), 2u);
    EXPECT_EQ(got[0], "shown");
    EXPECT_EQ(got[1], "n=7");
}

TEST(Logger, ParseLevelAndEscape)
{
    LogLevel l;
    EXPECT_TRUE(parse_level("DeBuG", l));
    EXPECT_EQ(l, LogLevel::Debug);
    EXPECT_TRUE(parse_level("warning", l));
    EXPECT_EQ(l, LogLevel::Warn);
    EXPECT_FALSE(parse_level("loud", l));
    EXPECT_EQ(json_escape("a\"b\\c\n\x01"), "a\\\"b\\\\c\\n\\u0001");
}

TEST(Logger, FileSinkWritesJson)
{
    test::TempDir d;
    Logger::Options o;
    o.sink = LogSink::File;
    o.file = d.file("log.json");
    o.format = LogFormat::Json;
    o.timestamps = false;
    {
        Logger lg(o);
        lg.log(LogLevel::Info, "hello \"world\"");
    }
    EXPECT_EQ(d.read("log.json"), "{\"level\":\"INFO\",\"ident\":\"zion-apud\",\"msg\":\"hello \\\"world\\\"\"}");
}

// ---- metrics ------------------------------------------------------------------------------

TEST(Metrics, CountersGaugesAndRenderers)
{
    Metrics m;
    m.describe("hb_total", "Heartbeats", true);
    m.inc("hb_total");
    m.inc("hb_total", 4);
    m.set("state", 2.5);
    EXPECT_EQ(m.get("hb_total"), 5.0);
    EXPECT_EQ(m.get("missing"), 0.0);
    const auto p = m.prometheus();
    EXPECT_NE(p.find("# TYPE zion_apu_hb_total counter"), std::string::npos);
    EXPECT_NE(p.find("zion_apu_hb_total 5\n"), std::string::npos);
    EXPECT_NE(p.find("zion_apu_state 2.5\n"), std::string::npos);
    EXPECT_EQ(m.json(), "{\"hb_total\":5,\"state\":2.5}");
}

// ---- sd_notify ----------------------------------------------------------------------------

TEST(SdNotify, SendsDatagramAndRejectsWithoutSocket)
{
    EXPECT_FALSE(sd_notify("READY=1", ""));
    test::TempDir d;
    const std::string path = d.file("n.sock");
    const int s = ::socket(AF_UNIX, SOCK_DGRAM, 0);
    ASSERT_GE(s, 0);
    sockaddr_un a{};
    a.sun_family = AF_UNIX;
    ASSERT_LT(path.size(), sizeof(a.sun_path));
    std::memcpy(a.sun_path, path.c_str(), path.size());
    ASSERT_EQ(::bind(s, reinterpret_cast<sockaddr*>(&a), sizeof(a)), 0);
    EXPECT_TRUE(sd_notify("READY=1", path.c_str()));
    char buf[64] = {};
    EXPECT_EQ(::recv(s, buf, sizeof(buf), MSG_DONTWAIT), 7);
    EXPECT_STREQ(buf, "READY=1");
    ::close(s);
}

TEST(SdNotify, WatchdogFromEnvironment)
{
    ::unsetenv("WATCHDOG_USEC");
    EXPECT_EQ(sd_watchdog_ms(), 0u);
    ::setenv("WATCHDOG_USEC", "30000000", 1);
    EXPECT_EQ(sd_watchdog_ms(), 30000u);
    ::setenv("WATCHDOG_USEC", "garbage", 1);
    EXPECT_EQ(sd_watchdog_ms(), 0u);
    ::unsetenv("WATCHDOG_USEC");
}

// ---- transports ---------------------------------------------------------------------------

TEST(Transport, LoopbackDeliversInOrderBothWays)
{
    auto [a, b] = LoopbackTransport::make_pair();
    std::string err;
    ASSERT_TRUE(a->open(err));
    ASSERT_TRUE(b->open(err));
    const std::uint8_t m1[] = {1, 2, 3}, m2[] = {9};
    EXPECT_EQ(a->send(m1, 3), 0);
    EXPECT_EQ(a->send(m2, 1), 0);
    std::uint8_t buf[16];
    EXPECT_EQ(b->recv(buf, sizeof(buf)), 3);
    EXPECT_EQ(buf[2], 3);
    EXPECT_EQ(b->recv(buf, sizeof(buf)), 1);
    EXPECT_EQ(b->recv(buf, sizeof(buf)), 0);
    EXPECT_EQ(b->send(m2, 1), 0);
    EXPECT_EQ(a->recv(buf, sizeof(buf)), 1);
    a->set_drop_outgoing(true);
    EXPECT_EQ(a->send(m1, 3), 0);
    EXPECT_EQ(b->recv(buf, sizeof(buf)), 0);
    a->close();
    EXPECT_EQ(a->send(m1, 3), -ENOTCONN);
}

TEST(Transport, UnixDgramPair)
{
    test::TempDir d;
    UnixDgramTransport a(d.file("a.sock"), d.file("b.sock")), b(d.file("b.sock"), d.file("a.sock"));
    std::string err;
    ASSERT_TRUE(a.open(err)) << err;
    const std::uint8_t m[] = {7, 7};
    EXPECT_EQ(a.send(m, 2), -EAGAIN); // peer not bound yet: not fatal
    ASSERT_TRUE(b.open(err)) << err;
    EXPECT_EQ(a.send(m, 2), 0);
    std::uint8_t buf[8];
    EXPECT_EQ(b.recv(buf, sizeof(buf)), 2);
    EXPECT_EQ(b.recv(buf, sizeof(buf)), 0);
    a.close();
    EXPECT_FALSE(a.is_open());
}

TEST(Transport, UnixDgramRejectsOverlongPath)
{
    UnixDgramTransport a(std::string(200, 'x'), "y");
    std::string err;
    EXPECT_FALSE(a.open(err));
    EXPECT_FALSE(err.empty());
}

TEST(Transport, RpmsgDiscoversEndpointByName)
{
    test::TempDir d;
    d.write("sys/rpmsg_ctrl0/name", "");
    d.write("sys/rpmsg0/name", "other\n");
    d.write("sys/rpmsg1/name", "zion-link\n");
    EXPECT_EQ(RpmsgTransport::find_endpoint_device(d.file("sys"), "/dev", "zion-link"), "/dev/rpmsg1");
    EXPECT_EQ(RpmsgTransport::find_endpoint_device(d.file("sys"), "/dev", "nope"), "");
    EXPECT_EQ(RpmsgTransport::find_endpoint_device("/nonexistent", "/dev", "zion-link"), "");
}

TEST(Transport, RpmsgOpenFailsCleanlyWithoutDevice)
{
    RpmsgTransport::Options o;
    o.ctrl = "/nonexistent/rpmsg_ctrl0";
    RpmsgTransport t(o);
    std::string err;
    EXPECT_FALSE(t.open(err));
    EXPECT_NE(err.find("rpmsg_ctrl0"), std::string::npos);
    EXPECT_FALSE(t.is_open());
    EXPECT_EQ(t.send(nullptr, 0), -ENOTCONN);
}

TEST(Transport, RpmsgOpensExplicitDeviceNode)
{
    test::TempDir d;
    d.write("rpmsg0", "");
    RpmsgTransport::Options o;
    o.dev = d.file("rpmsg0");
    RpmsgTransport t(o);
    std::string err;
    EXPECT_TRUE(t.open(err)) << err;
    EXPECT_TRUE(t.is_open());
    t.close();
}

// ---- control server -----------------------------------------------------------------------

namespace
{
int connect_to(const std::string& path)
{
    const int fd = ::socket(AF_UNIX, SOCK_STREAM, 0);
    sockaddr_un a{};
    a.sun_family = AF_UNIX;
    std::memcpy(a.sun_path, path.c_str(), path.size());
    if (::connect(fd, reinterpret_cast<sockaddr*>(&a), sizeof(a)) != 0) {
        ::close(fd);
        return -1;
    }
    return fd;
}
void service(ControlServer& s)
{
    std::vector<pollfd> fds;
    s.add_pollfds(fds);
    ::poll(fds.data(), fds.size(), 50);
    s.service(fds);
}
} // namespace

TEST(Control, EchoesLinesAndHandlesPartialInput)
{
    test::TempDir d;
    Logger lg([] {
        Logger::Options o;
        o.level = LogLevel::Fatal;
        return o;
    }());
    ControlServer s(d.file("c.sock"), 0600, lg);
    std::string err;
    ASSERT_TRUE(s.start(err)) << err;
    s.set_handler([&](ControlServer::ClientId id, const std::string& l) { s.respond(id, "{\"echo\":\"" + l + "\"}"); });
    const int c = connect_to(d.file("c.sock"));
    ASSERT_GE(c, 0);
    service(s);
    EXPECT_EQ(s.client_count(), 1u);
    ASSERT_EQ(::write(c, "hel", 3), 3);
    service(s);
    ASSERT_EQ(::write(c, "lo\nsecond\n", 10), 10);
    service(s);
    char buf[128] = {};
    ::usleep(20000);
    const ssize_t n = ::read(c, buf, sizeof(buf));
    ASSERT_GT(n, 0);
    EXPECT_NE(std::string(buf).find("{\"echo\":\"hello\"}\n{\"echo\":\"second\"}\n"), std::string::npos);
    ::close(c);
    service(s);
    service(s);
    EXPECT_EQ(s.client_count(), 0u);
}

TEST(Control, DropsClientsSendingOverlongLines)
{
    test::TempDir d;
    Logger lg([] {
        Logger::Options o;
        o.level = LogLevel::Fatal;
        return o;
    }());
    ControlServer s(d.file("c.sock"), 0600, lg);
    std::string err;
    ASSERT_TRUE(s.start(err));
    s.set_handler([](ControlServer::ClientId, const std::string&) {});
    const int c = connect_to(d.file("c.sock"));
    service(s);
    const std::string big(ControlServer::kMaxLine + 100, 'a');
    ASSERT_GT(::write(c, big.data(), big.size()), 0);
    for (int i = 0; i < 5; ++i)
        service(s); // the server reads in 512-byte slices
    EXPECT_EQ(s.client_count(), 0u);
    ::close(c);
}

TEST(Control, StartFailsOnBadPath)
{
    Logger lg([] {
        Logger::Options o;
        o.level = LogLevel::Fatal;
        return o;
    }());
    ControlServer s(std::string(300, 'p'), 0600, lg);
    std::string err;
    EXPECT_FALSE(s.start(err));
}
