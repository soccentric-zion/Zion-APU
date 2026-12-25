/**
 * @file plugin.hpp
 * @brief Common plugin interface for the APU-side IPC benchmark methods.
 * @author sandesh ghimire
 * @copyright (C) SOCCENTRIC LLC
 */
#ifndef ZION_APU_IPC_PLUGIN_HPP
#define ZION_APU_IPC_PLUGIN_HPP

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace zion::ipc
{

struct IpcOptions {
    std::string transport = "sim"; /* sim | rpmsg */
    std::string sim_bind = "/tmp/zion-ipc-apu.sock";
    std::string sim_peer = "/tmp/zion-ipc-rpu.sock";
    std::string rpmsg_ctrl = "/dev/rpmsg_ctrl0";
    std::string rpmsg_dev;
    std::string rpmsg_name = "zion-bench";
    std::uint32_t rpmsg_src = 0xFFFFFFFFu; /* RPMSG_ADDR_ANY */
    std::uint32_t rpmsg_dst = 1026u;       /* TODO(verify) with rpmsg_char/OpenAMP on target */
    std::string shm_dir;                   /* sim: shared file directory */
    std::string ddr_map;                   /* file:PATH or mem:0xADDR:0xSIZE */
    std::string ocm_map;
    std::string tcm_map;
    std::string ipi_msg_map;
    std::string libmetal_map;
    std::string ipi_dev;  /* board IPI char device (TODO verify) */
    std::string ipi_bind; /* sim IPI socket */
    std::string ipi_peer;
    bool sim() const noexcept { return transport == "sim"; }
    std::string sim_shm_path(std::uint32_t method) const;
    std::string shm_spec(std::uint32_t method) const;
};

struct IpcCaps {
    bool available = false;
    std::string reason;
    std::uint32_t max_payload = 0;
    std::uint32_t flags = 0;
};

class IpcMethod
{
  public:
    virtual ~IpcMethod() = default;
    virtual std::uint32_t id() const noexcept = 0;
    virtual std::string name() const = 0;
    virtual IpcCaps capabilities() const = 0;
    virtual bool open(std::string& err) = 0;
    virtual void close() noexcept = 0;
    /** Send one complete wire frame. @return 0 ok, <0 -errno-style error. */
    virtual int send(const std::vector<std::uint8_t>& frame, std::string& err) = 0;
    /** Receive one complete wire frame. @return 1 got frame, 0 none, <0 error. */
    virtual int receive(std::vector<std::uint8_t>& out, std::string& err) = 0;
    virtual int fd() const noexcept { return -1; }
};

std::unique_ptr<IpcMethod> make_method(std::uint32_t id, const IpcOptions& opt);
std::vector<std::uint32_t> all_method_ids();

} // namespace zion::ipc
#endif
