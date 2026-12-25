/**
 * @file client.hpp
 * @brief APU-side IPC benchmark client: control channel, method selection, stats.
 * @author sandesh ghimire
 * @copyright (C) SOCCENTRIC LLC
 */
#ifndef ZION_APU_IPC_CLIENT_HPP
#define ZION_APU_IPC_CLIENT_HPP

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "zion/apu/ipc/plugin.hpp"

namespace zion::ipc
{

struct RunOptions {
    std::uint32_t method = 7; /* default: rpmsg */
    std::uint32_t test = 1;   /* ping */
    std::uint32_t size = 32;
    std::uint32_t count = 10;
    std::uint32_t rate_pps = 0;
    std::uint32_t direction = 0; /* 0 apu->rpu, 1 rpu->apu, 2 both */
    std::uint32_t timeout_ms = 2000;
};

struct RunResult {
    std::uint32_t method = 0;
    std::string name;
    bool available = true;
    std::string reason;
    bool ok = false;
    std::string error;
    std::uint32_t direction = 0;
    std::uint32_t sent = 0;
    std::uint32_t received = 0;
    std::uint32_t lost = 0;
    std::uint32_t corrupted = 0;
    std::uint32_t timeouts = 0;
    std::uint64_t bytes = 0;
    double duration_ms = 0.0;
    double min_us = 0.0;
    double avg_us = 0.0;
    double p99_us = 0.0;
    double max_us = 0.0;
    double throughput_mbps = 0.0;
    double throughput_pps = 0.0;
};

class IpcClient
{
  public:
    explicit IpcClient(IpcOptions opt);
    ~IpcClient();
    IpcClient(const IpcClient&) = delete;
    IpcClient& operator=(const IpcClient&) = delete;

    const IpcOptions& options() const noexcept { return opt_; }
    IpcCaps method_caps(std::uint32_t method) const;
    std::vector<std::pair<std::uint32_t, IpcCaps>> list_methods() const;

    bool connect(std::string& err, std::uint32_t timeout_ms = 1000);
    void close() noexcept;
    RunResult run(const RunOptions& ro);

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
    IpcOptions opt_;
};

} // namespace zion::ipc
#endif
