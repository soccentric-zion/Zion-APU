/**
 * @file test_remoteproc_failover.cpp
 * @brief Remoteproc sysfs access and failover state machine tests.
 * @author sandesh ghimire
 * @copyright (C) Soccentric LLC
 */
#include <gtest/gtest.h>

#include <set>

#include "test_util.hpp"
#include "zion/apu/failover.hpp"
#include "zion/apu/remoteproc.hpp"

using namespace zion::apu;

TEST(Remoteproc, ReadsAndWritesSysfsFiles)
{
    test::TempDir d;
    d.write("remoteproc0/state", "offline\n");
    d.write("remoteproc0/firmware", "old.elf\n");
    SysfsRemoteproc rp(d.file("remoteproc0"));
    EXPECT_TRUE(rp.exists());
    EXPECT_EQ(rp.state(), "offline");
    EXPECT_EQ(rp.firmware(), "old.elf");
    std::string err;
    EXPECT_TRUE(rp.set_firmware("new.elf", err));
    EXPECT_EQ(d.read("remoteproc0/firmware"), "new.elf");
    EXPECT_TRUE(rp.start(err));
    EXPECT_EQ(d.read("remoteproc0/state"), "start");
    EXPECT_TRUE(rp.stop(err));
    EXPECT_EQ(d.read("remoteproc0/state"), "stop");
}

TEST(Remoteproc, MissingDevice)
{
    SysfsRemoteproc rp("/nonexistent/remoteproc9");
    EXPECT_FALSE(rp.exists());
    EXPECT_EQ(rp.state(), "unknown");
    std::string err;
    EXPECT_FALSE(rp.start(err));
    EXPECT_FALSE(err.empty());
}

namespace
{

struct FakeRp : IRemoteproc {
    std::string st = "offline", fw;
    std::vector<std::string> log;
    bool fail_start = false, stuck = false, present = true;
    bool exists() const override { return present; }
    std::string state() const override { return st; }
    std::string firmware() const override { return fw; }
    bool set_firmware(const std::string& n, std::string&) override
    {
        fw = n;
        log.push_back("fw:" + n);
        return true;
    }
    bool start(std::string& e) override
    {
        if (fail_start) {
            e = "start refused";
            return false;
        }
        st = "running";
        log.push_back("start");
        return true;
    }
    bool stop(std::string&) override
    {
        log.push_back("stop");
        if (!stuck)
            st = "offline";
        return true;
    }
};

struct Fixture : ::testing::Test {
    FakeRp rp;
    Logger log{[] {
        Logger::Options o;
        o.level = LogLevel::Fatal;
        return o;
    }()};
    std::set<std::string> files{"/fw/cur.elf", "/fw/prev.elf"};
    Failover::Params params()
    {
        Failover::Params p;
        p.fw_dir = "/fw";
        p.current = "cur.elf";
        p.previous = "prev.elf";
        p.boot_deadline_ms = 1000;
        p.max_attempts = 2;
        p.settle_ms = 100;
        p.stop_timeout_ms = 500;
        return p;
    }
    Failover make()
    {
        return Failover(params(), rp, log, [this](const std::string& f) { return files.count(f) != 0; });
    }
    static void run(Failover& f, std::uint64_t from, std::uint64_t to)
    {
        for (std::uint64_t t = from; t <= to; t += 10)
            f.tick(t);
    }
};

} // namespace

TEST_F(Fixture, ConfirmedOnFirstBoot)
{
    auto f = make();
    f.begin(0);
    run(f, 0, 200);
    EXPECT_EQ(f.phase(), Failover::Phase::Booting);
    EXPECT_EQ(rp.fw, "cur.elf");
    f.on_link_up(300);
    EXPECT_EQ(f.phase(), Failover::Phase::Running);
    EXPECT_EQ(f.failovers(), 0u);
    EXPECT_EQ(f.attempts(), 0u);
}

TEST_F(Fixture, StopsARunningCoreBeforeLoading)
{
    rp.st = "running";
    auto f = make();
    f.begin(0);
    EXPECT_EQ(f.phase(), Failover::Phase::Stopping);
    run(f, 0, 300);
    ASSERT_GE(rp.log.size(), 3u);
    EXPECT_EQ(rp.log[0], "stop");
    EXPECT_EQ(rp.log[1], "fw:cur.elf");
    EXPECT_EQ(rp.log[2], "start");
}

TEST_F(Fixture, RetriesThenFallsBackToPrevious)
{
    auto f = make();
    f.begin(0);
    run(f, 0, 3000); // never confirm: current x2 (~2.3 s), then previous is booting
    EXPECT_EQ(f.image(), Failover::Image::Previous);
    EXPECT_EQ(f.failovers(), 1u);
    EXPECT_EQ(rp.fw, "prev.elf");
    f.on_link_up(6010);
    EXPECT_EQ(f.phase(), Failover::Phase::Running);
    int cur = 0;
    for (auto& l : rp.log)
        cur += (l == "fw:cur.elf");
    EXPECT_EQ(cur, 2); // exactly max_attempts tries of the bad image
}

TEST_F(Fixture, GivesUpWhenBothImagesFail)
{
    auto f = make();
    f.begin(0);
    run(f, 0, 20000);
    EXPECT_EQ(f.phase(), Failover::Phase::Failed);
    EXPECT_EQ(rp.st, "offline"); // left stopped
    EXPECT_EQ(f.total_failures(), 4u);
}

TEST_F(Fixture, HeartbeatLostWhileRunningRestarts)
{
    auto f = make();
    f.begin(0);
    run(f, 0, 200);
    f.on_link_up(250);
    ASSERT_EQ(f.phase(), Failover::Phase::Running);
    f.on_link_lost(5000);
    EXPECT_EQ(f.phase(), Failover::Phase::Stopping); // restart of the same image
    EXPECT_EQ(f.image(), Failover::Image::Current);
    run(f, 5000, 5400);
    EXPECT_EQ(f.phase(), Failover::Phase::Booting);
    f.on_link_up(5500);
    EXPECT_EQ(f.phase(), Failover::Phase::Running);
}

TEST_F(Fixture, MissingCurrentImageUsesPrevious)
{
    files.erase("/fw/cur.elf");
    auto f = make();
    f.begin(0);
    run(f, 0, 300);
    EXPECT_EQ(f.image(), Failover::Image::Previous);
    EXPECT_EQ(rp.fw, "prev.elf");
}

TEST_F(Fixture, NoImagesAtAllFails)
{
    files.clear();
    auto f = make();
    f.begin(0);
    EXPECT_EQ(f.phase(), Failover::Phase::Failed);
    EXPECT_FALSE(f.last_error().empty());
}

TEST_F(Fixture, NoRemoteprocFails)
{
    rp.present = false;
    auto f = make();
    f.begin(0);
    EXPECT_EQ(f.phase(), Failover::Phase::Failed);
}

TEST_F(Fixture, StartFailureCountsAsFailedAttempt)
{
    rp.fail_start = true;
    auto f = make();
    f.begin(0);
    run(f, 0, 3000);
    EXPECT_EQ(f.phase(), Failover::Phase::Failed);
    EXPECT_GE(f.total_failures(), 2u);
}

TEST_F(Fixture, CoreThatWillNotStopDoesNotWedgeTheMachine)
{
    rp.st = "running";
    rp.stuck = true;
    auto f = make();
    f.begin(0);
    run(f, 0, 900); // stop timeout (500) + settle (100), then it tries to start anyway
    EXPECT_EQ(f.phase(), Failover::Phase::Booting);
}

TEST_F(Fixture, DeadlineHelperTracksPhase)
{
    auto f = make();
    EXPECT_EQ(f.ms_to_deadline(0), UINT32_MAX);
    f.begin(0);
    EXPECT_LE(f.ms_to_deadline(0), 100u);
    run(f, 0, 150);
    EXPECT_EQ(f.phase(), Failover::Phase::Booting);
    EXPECT_GT(f.ms_to_deadline(200), 0u);
}
