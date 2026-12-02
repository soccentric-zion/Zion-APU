/**
 * @file test_codec.cpp
 * @brief Codec round-trip, malformed input and fuzz-lite tests.
 * @author sandesh ghimire
 * @copyright (C) Soccentric LLC
 */
#include <gtest/gtest.h>

#include <random>

#include "zion/apu/codec.hpp"

using namespace zion::apu;

namespace
{
Envelope roundtrip(const Envelope& e)
{
    auto buf = encode(e);
    EXPECT_FALSE(buf.empty());
    auto r = decode(buf);
    EXPECT_TRUE(r.ok()) << to_string(r.error);
    return r.ok() ? *r.env : Envelope{};
}
} // namespace

TEST(Codec, Heartbeat)
{
    auto e = roundtrip(make_heartbeat(77, 123456789012ULL, 0xFFFFFFFEu, 99, link::LinkState::Degraded, 5, 42));
    EXPECT_EQ(e.msg_id, 77u);
    EXPECT_EQ(e.ts_ms, 123456789012ULL);
    ASSERT_EQ(e.payload.type, link::Payload::Heartbeat);
    const auto* h = e.payload.AsHeartbeat();
    EXPECT_EQ(h->seq, 0xFFFFFFFEu);
    EXPECT_EQ(h->peer_state, link::LinkState::Degraded);
    EXPECT_EQ(h->load_pct, 42);
}

TEST(Codec, HelloCarriesVersionAndBuild)
{
    auto e = roundtrip(make_hello(1, 2, "abc1234", 0xCAFEBABEu, 0x1F));
    const auto* h = e.payload.AsHello();
    ASSERT_NE(h, nullptr);
    EXPECT_EQ(h->role, link::Role::Apu);
    EXPECT_EQ(h->proto_version, kProtoVersion);
    EXPECT_EQ(h->build, "abc1234");
    EXPECT_EQ(h->boot_id, 0xCAFEBABEu);
    EXPECT_EQ(h->capabilities, 0x1Fu);
    ASSERT_NE(h->fw_version, nullptr);
    EXPECT_EQ(h->fw_version->minor(), 1);
}

TEST(Codec, ControlMessages)
{
    auto so = roundtrip(make_set_output(3, 0, 0xF0, 0x50));
    EXPECT_EQ(so.payload.AsSetOutput()->mask, 0xF0u);
    EXPECT_EQ(so.payload.AsSetOutput()->value, 0x50u);
    auto sc = roundtrip(make_set_config(4, 0, 500, 4, 250, 20));
    EXPECT_EQ(sc.payload.AsSetConfig()->io_period_us, 250u);
    EXPECT_EQ(roundtrip(make_get_status(5, 0)).payload.type, link::Payload::GetStatus);
    auto ak = roundtrip(make_ack(6, 0, 9, link::Result::NotPermitted, "nope"));
    EXPECT_EQ(ak.payload.AsAck()->ref_id, 9u);
    EXPECT_EQ(ak.payload.AsAck()->detail, "nope");
    EXPECT_EQ(roundtrip(make_goodbye(7, 0, "bye")).payload.AsGoodbye()->reason, "bye");
    EXPECT_TRUE(roundtrip(make_hello_ack(8, 0, true, 1)).payload.AsHelloAck()->accepted);
}

TEST(Codec, StatusWithTasks)
{
    Envelope e = make_envelope(1, 2);
    link::StatusT s;
    s.role = link::Role::Rpu;
    s.state = link::LinkState::Up;
    s.faults = 2;
    for (int i = 0; i < 4; ++i) {
        auto t = std::make_unique<link::TaskInfoT>();
        t->name = "task" + std::to_string(i);
        t->stack_hwm_words = 100u + static_cast<unsigned>(i);
        s.tasks.push_back(std::move(t));
    }
    e.payload.Set(std::move(s));
    auto back = roundtrip(e);
    const auto* st = back.payload.AsStatus();
    ASSERT_EQ(st->tasks.size(), 4u);
    EXPECT_EQ(st->tasks[3]->name, "task3");
    EXPECT_EQ(st->faults, 2u);
}

TEST(Codec, OversizedMessageIsRejectedOnEncode)
{
    auto e = make_ack(1, 1, 1, link::Result::Ok, std::string(2000, 'x'));
    EXPECT_TRUE(encode(e).empty());
}

TEST(Codec, DecodeRejectsEmptyAndOversized)
{
    EXPECT_EQ(decode(nullptr, 0).error, DecodeError::Empty);
    std::vector<std::uint8_t> big(kMaxWireBytes + 1, 0);
    EXPECT_EQ(decode(big).error, DecodeError::TooBig);
}

TEST(Codec, DecodeRejectsGarbage)
{
    std::vector<std::uint8_t> zeros(64, 0), ones(64, 0xFF);
    EXPECT_FALSE(decode(zeros).ok());
    EXPECT_FALSE(decode(ones).ok());
}

TEST(Codec, EveryTruncationIsRejected)
{
    auto buf = encode(make_heartbeat(1, 1, 1, 1, link::LinkState::Up, 1, 1));
    ASSERT_FALSE(buf.empty());
    for (std::size_t n = 0; n < buf.size(); ++n) {
        EXPECT_FALSE(decode(buf.data(), n).ok()) << "len " << n;
    }
}

TEST(Codec, WrongFileIdentifierIsRejected)
{
    auto buf = encode(make_get_status(1, 1));
    buf[4] ^= 0xFF;
    EXPECT_EQ(decode(buf).error, DecodeError::VerifyFailed);
}

TEST(Codec, FuzzLiteNeverCrashes)
{
    auto good = encode(make_hello(1, 2, "fuzz", 3, 4));
    std::mt19937 rng(12345);
    int accepted = 0;
    for (int i = 0; i < 20000; ++i) {
        auto m = good;
        int flips = 1 + static_cast<int>(rng() % 4);
        while (flips-- > 0)
            m[rng() % m.size()] ^= static_cast<std::uint8_t>(1u << (rng() % 8));
        auto r = decode(m);
        if (r.ok()) {
            ++accepted;
            (void)payload_name(*r.env);
        }
    }
    for (int i = 0; i < 5000; ++i) {
        std::vector<std::uint8_t> m(1 + rng() % kMaxWireBytes);
        for (auto& b : m)
            b = static_cast<std::uint8_t>(rng());
        (void)decode(m);
    }
    SUCCEED() << accepted << " mutations still decoded";
}
