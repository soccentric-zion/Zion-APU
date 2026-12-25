/**
 * @file test_ipc.cpp
 * @brief Unit tests for the shared IPC protocol, method registry and client options.
 * @author sandesh ghimire
 * @copyright (C) SOCCENTRIC LLC
 */
#include <gtest/gtest.h>

#include <cstring>
#include <vector>

#include "zion/apu/ipc/client.hpp"
#include "zion/apu/ipc/plugin.hpp"
#include "zion/apu/zp_proto.h"

using namespace zion::ipc;

TEST(IpcProto, FrameRoundTripAndCrc)
{
    const std::uint8_t payload[6] = {10, 20, 30, 40, 50, 60};
    std::uint8_t buf[128];
    const int n = zp_frame_encode(ZP_MSG_DATA, ZP_METHOD_DDR, ZP_FLAG_POLLED, 99u, 7u, payload, sizeof(payload), buf,
                                  sizeof(buf));
    ASSERT_EQ(n, static_cast<int>(ZP_HDR_SIZE + sizeof(payload)));
    zp_hdr_t h{};
    const std::uint8_t* p = nullptr;
    ASSERT_EQ(zp_frame_decode(buf, static_cast<std::size_t>(n), &h, &p), ZP_OK);
    EXPECT_EQ(h.type, ZP_MSG_DATA);
    EXPECT_EQ(h.method, ZP_METHOD_DDR);
    EXPECT_EQ(h.seq, 99u);
    EXPECT_EQ(h.session, 7u);
    EXPECT_EQ(h.len, sizeof(payload));
    ASSERT_NE(p, nullptr);
    EXPECT_EQ(std::memcmp(p, payload, sizeof(payload)), 0);

    buf[ZP_HDR_SIZE + 1] ^= 0x01;
    EXPECT_EQ(zp_frame_decode(buf, static_cast<std::size_t>(n), &h, &p), ZP_ERR_CRC);
    EXPECT_EQ(zp_frame_decode(buf, ZP_HDR_SIZE - 1u, &h, &p), ZP_ERR_BOUNDS);
    EXPECT_EQ(zp_frame_encode(ZP_MSG_DATA, 0, 0, 0, 0, payload, ZP_MAX_PAYLOAD + 1u, buf, sizeof(buf)), ZP_ERR_BOUNDS);
}

TEST(IpcProto, SharedRingPushPopAndBounds)
{
    zp_shm_t shm;
    zp_shm_init(&shm, ZP_METHOD_DDR);
    EXPECT_EQ(shm.magic, ZP_SHM_MAGIC);
    std::uint8_t frame[16] = {1, 2, 3, 4};
    std::uint8_t out[16];
    EXPECT_EQ(zp_shm_pop(&shm, 0, out, sizeof(out)), 0);
    for (std::uint32_t i = 0; i < ZP_SHM_SLOTS; ++i) {
        EXPECT_EQ(zp_shm_push(&shm, 0, frame, sizeof(frame)), 0);
    }
    EXPECT_EQ(zp_shm_push(&shm, 0, frame, sizeof(frame)), -1);
    for (std::uint32_t i = 0; i < ZP_SHM_SLOTS; ++i) {
        EXPECT_EQ(zp_shm_pop(&shm, 0, out, sizeof(out)), static_cast<int>(sizeof(frame)));
    }
    EXPECT_EQ(zp_shm_pop(&shm, 0, out, sizeof(out)), 0);
}

TEST(IpcMethods, RegistryHasAllTwelveAndReportsUnavailableReasons)
{
    IpcOptions opt;
    opt.transport = "sim";
    opt.shm_dir = "/tmp/zion-ipc-test-shm";
    IpcClient client(opt);
    auto m = client.list_methods();
    ASSERT_EQ(m.size(), 12u);
    for (std::uint32_t i = 0; i < 12u; ++i) {
        EXPECT_EQ(m[i].first, i + 1u);
    }
    EXPECT_TRUE(m[6].second.available);  /* rpmsg */
    EXPECT_FALSE(m[8].second.available); /* bram */
    EXPECT_NE(m[8].second.reason.find("PL"), std::string::npos);
    EXPECT_FALSE(m[9].second.available);  /* axi mailbox */
    EXPECT_FALSE(m[11].second.available); /* axi dma */
    EXPECT_NE(m[11].second.reason.find("DMA"), std::string::npos);
}

TEST(IpcMethods, BoardModeWithoutAddressesReportsUnavailable)
{
    IpcOptions opt;
    opt.transport = "rpmsg";
    IpcClient client(opt);
    EXPECT_FALSE(client.method_caps(ZP_METHOD_DDR).available);
    EXPECT_NE(client.method_caps(ZP_METHOD_DDR).reason.find("DDR"), std::string::npos);
    EXPECT_FALSE(client.method_caps(ZP_METHOD_TCM).available);
    EXPECT_NE(client.method_caps(ZP_METHOD_IPI_IRQ).reason.find("IPI"), std::string::npos);
    EXPECT_TRUE(client.method_caps(ZP_METHOD_RPMSG).available);
}

TEST(IpcMethods, MemSpecParsingAndShmCapabilities)
{
    IpcOptions opt;
    opt.transport = "rpmsg";
    opt.ddr_map = "mem:0x3EE48000:0x100000";
    IpcClient client(opt);
    IpcCaps c = client.method_caps(ZP_METHOD_DDR);
    EXPECT_TRUE(c.available);
    EXPECT_GT(c.max_payload, 0u);
    opt.ddr_map = "mem:0x1000:0x10";
    IpcClient bad(opt);
    EXPECT_FALSE(bad.method_caps(ZP_METHOD_DDR).available);
}
