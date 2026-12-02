/**
 * @file test_link_monitor.cpp
 * @brief Link state machine tests (mirror of the RPU's zl_link tests).
 * @author sandesh ghimire
 * @copyright (C) Soccentric LLC
 */
#include <gtest/gtest.h>

#include "zion/apu/link_monitor.hpp"

using namespace zion::apu;
using S = link::LinkState;

TEST(LinkMonitor, DownIsInert)
{
    LinkMonitor l(1000, 3);
    EXPECT_EQ(l.state(), S::Down);
    EXPECT_FALSE(l.tick(100000));
    EXPECT_FALSE(l.on_rx(100000));
    EXPECT_EQ(l.state(), S::Down);
}

TEST(LinkMonitor, HappyPath)
{
    LinkMonitor l(1000, 3);
    EXPECT_TRUE(l.start(0));
    EXPECT_EQ(l.state(), S::Handshake);
    EXPECT_TRUE(l.on_rx(100));
    EXPECT_EQ(l.state(), S::Up);
    EXPECT_FALSE(l.on_rx(1100));
    EXPECT_FALSE(l.tick(1500));
}

TEST(LinkMonitor, DegradeRecoverAndLose)
{
    LinkMonitor l(1000, 3);
    l.start(0);
    l.on_rx(0);
    EXPECT_FALSE(l.tick(999));
    EXPECT_TRUE(l.tick(1000));
    EXPECT_EQ(l.state(), S::Degraded);
    EXPECT_FALSE(l.tick(2000));
    EXPECT_TRUE(l.on_rx(2100));
    EXPECT_EQ(l.state(), S::Up);
    EXPECT_EQ(l.total_miss(), 2u);
    EXPECT_TRUE(l.tick(2100 + 3000));
    EXPECT_EQ(l.state(), S::Lost);
}

TEST(LinkMonitor, LostThenRxReHandshakes)
{
    LinkMonitor l(1000, 2);
    l.start(0);
    l.on_rx(0);
    l.tick(2000);
    ASSERT_EQ(l.state(), S::Lost);
    EXPECT_TRUE(l.on_rx(2500));
    EXPECT_EQ(l.state(), S::Handshake);
    EXPECT_TRUE(l.on_rx(2600));
    EXPECT_EQ(l.state(), S::Up);
}

TEST(LinkMonitor, HandshakeTimesOut)
{
    LinkMonitor l(1000, 2);
    l.start(0);
    EXPECT_FALSE(l.tick(1000));
    EXPECT_TRUE(l.tick(2000));
    EXPECT_EQ(l.state(), S::Lost);
}

TEST(LinkMonitor, SequenceGapsAndWrap)
{
    LinkMonitor l;
    l.start(0);
    l.note_seq(10);
    l.note_seq(11);
    EXPECT_EQ(l.seq_gaps(), 0u);
    l.note_seq(14);
    EXPECT_EQ(l.seq_gaps(), 1u);
    l.note_seq(0xFFFFFFFFu);
    l.note_seq(0);
    EXPECT_EQ(l.seq_gaps(), 2u); // only the 14 -> 0xFFFFFFFF jump; the wrap itself is fine
}

TEST(LinkMonitor, BootIdChangeMeansPeerRestart)
{
    LinkMonitor l;
    EXPECT_FALSE(l.note_boot(5));
    EXPECT_FALSE(l.note_boot(5));
    EXPECT_TRUE(l.note_boot(6));
    EXPECT_EQ(l.peer_restarts(), 1u);
}

TEST(LinkMonitor, GoodbyeStopReconfigureAndDeadline)
{
    LinkMonitor l(1000, 3);
    l.start(0);
    l.on_rx(0);
    EXPECT_EQ(l.ms_to_deadline(400), 600u);
    EXPECT_TRUE(l.on_goodbye(10));
    EXPECT_EQ(l.state(), S::Handshake);
    l.on_rx(20);
    l.reconfigure(20, 200, 2);
    EXPECT_TRUE(l.tick(420));
    EXPECT_EQ(l.state(), S::Lost);
    EXPECT_TRUE(l.stop());
    EXPECT_EQ(l.ms_to_deadline(0), UINT32_MAX);
}
