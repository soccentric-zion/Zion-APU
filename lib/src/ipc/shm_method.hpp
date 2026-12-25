#ifndef ZION_APU_IPC_SHM_METHOD_HPP
#define ZION_APU_IPC_SHM_METHOD_HPP
#include <cstdint>
#include <string>
#include "zion/apu/ipc/plugin.hpp"
#include "zion/apu/zp_proto.h"
namespace zion::ipc
{
class ShmMethod : public IpcMethod
{
  public:
    ShmMethod(std::uint32_t id, std::string name, std::string spec, std::uint32_t max_payload, std::uint32_t flags,
              std::string missing_reason, std::string peer_hint = {});
    ~ShmMethod() override;
    std::uint32_t id() const noexcept override { return id_; }
    std::string name() const override { return name_; }
    IpcCaps capabilities() const override;
    bool open(std::string& err) override;
    void close() noexcept override;
    int send(const std::vector<std::uint8_t>& frame, std::string& err) override;
    int receive(std::vector<std::uint8_t>& out, std::string& err) override;

  protected:
    void cleanup() noexcept;
    std::uint32_t id_;
    std::string name_;
    std::string spec_;
    std::uint32_t max_payload_;
    std::uint32_t flags_;
    std::string missing_reason_;
    std::string peer_hint_;
    zp_shm_t* shm_ = nullptr;
    void* map_ = nullptr;
    std::size_t map_size_ = 0;
    int fd_ = -1;
    bool is_file_ = false;
    std::string file_path_;
};
} // namespace zion::ipc
#endif
