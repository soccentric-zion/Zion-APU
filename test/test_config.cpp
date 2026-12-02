/**
 * @file test_config.cpp
 * @brief Configuration parser and validation tests.
 * @author sandesh ghimire
 * @copyright (C) Soccentric LLC
 */
#include <gtest/gtest.h>

#include "test_util.hpp"
#include "zion/apu/config.hpp"

using namespace zion::apu;

TEST(Config, DefaultsAreValid)
{
    auto r = parse_config("");
    EXPECT_TRUE(r.ok());
    EXPECT_EQ(r.config.heartbeat_period_ms, 1000u);
    EXPECT_FALSE(r.config.rproc_manage);
    EXPECT_EQ(r.config.endpoint_name, "zion-link");
}

TEST(Config, ParsesSectionsCommentsAndInlineComments)
{
    auto r = parse_config(
        "# comment\n; also comment\n[general]\nlog_level = debug   # inline\nlog_format = json\n"
        "[link]\ntransport = sim\nheartbeat_period_ms = 250\nmiss_threshold=5\nsim_bind = \"/tmp/a b.sock\"\n"
        "[remoteproc]\nmanage = yes\n[control]\nmode = 0600\n");
    ASSERT_TRUE(r.ok()) << (r.errors.empty() ? "" : r.errors[0]);
    EXPECT_EQ(r.config.log_level, LogLevel::Debug);
    EXPECT_EQ(r.config.log_format, LogFormat::Json);
    EXPECT_EQ(r.config.transport, TransportKind::Sim);
    EXPECT_EQ(r.config.heartbeat_period_ms, 250u);
    EXPECT_EQ(r.config.miss_threshold, 5u);
    EXPECT_EQ(r.config.sim_bind, "/tmp/a b.sock");
    EXPECT_TRUE(r.config.rproc_manage);
    EXPECT_EQ(r.config.control_mode, 0600u);
}

TEST(Config, ReportsErrorsWithLineNumbers)
{
    auto r = parse_config("[link]\nheartbeat_period_ms = abc\nnonsense line\n[general]\nlog_level = loud\n");
    EXPECT_FALSE(r.ok());
    ASSERT_GE(r.errors.size(), 3u);
    EXPECT_NE(r.errors[0].find("line 2"), std::string::npos);
}

TEST(Config, UnknownKeysOnlyWarn)
{
    auto r = parse_config("[link]\nfuture_key = 1\n");
    EXPECT_TRUE(r.ok());
    ASSERT_EQ(r.warnings.size(), 1u);
    EXPECT_NE(r.warnings[0].find("link.future_key"), std::string::npos);
}

TEST(Config, ValidationRanges)
{
    EXPECT_FALSE(parse_config("[link]\nheartbeat_period_ms = 10\n").ok());
    EXPECT_FALSE(parse_config("[link]\nmiss_threshold = 1\n").ok());
    EXPECT_FALSE(parse_config("[link]\nendpoint_name =\n").ok());
    EXPECT_FALSE(parse_config("[general]\nlog_sink = file\n").ok());
    EXPECT_FALSE(parse_config("[remoteproc]\nmanage = true\nboot_deadline_ms = 10\n").ok());
    EXPECT_FALSE(parse_config("[remoteproc]\nfirmware_current = /etc/passwd\n").ok());
    EXPECT_FALSE(parse_config("[rpu]\nio_period_us = 5\n").ok());
    EXPECT_TRUE(parse_config("[rpu]\nio_period_us = 500\nio_report_period_ms = 20\n").ok());
}

TEST(Config, DumpRoundTrips)
{
    auto a = parse_config("[link]\nheartbeat_period_ms = 400\nmiss_threshold = 4\n[remoteproc]\nmanage = true\n");
    ASSERT_TRUE(a.ok());
    auto b = parse_config(dump_config(a.config));
    ASSERT_TRUE(b.ok()) << (b.errors.empty() ? "" : b.errors[0]);
    EXPECT_EQ(dump_config(a.config), dump_config(b.config));
}

TEST(Config, MissingFile)
{
    EXPECT_FALSE(load_config("/definitely/not/here.conf", true).ok());
    auto r = load_config("/definitely/not/here.conf", false);
    EXPECT_TRUE(r.ok());
    EXPECT_FALSE(r.warnings.empty());
}

TEST(Config, LoadsFromFile)
{
    zion::apu::test::TempDir d;
    d.write("c.conf", "[link]\nheartbeat_period_ms = 300\n");
    auto r = load_config(d.file("c.conf"), true);
    ASSERT_TRUE(r.ok());
    EXPECT_EQ(r.config.heartbeat_period_ms, 300u);
}
