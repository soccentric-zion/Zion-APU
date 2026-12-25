#ifndef ZION_APU_IPC_IPI_TRANSPORT_HPP
#define ZION_APU_IPC_IPI_TRANSPORT_HPP
#include <memory>
#include <string>
#include "zion/apu/ipc/plugin.hpp"
namespace zion::apu
{
class Transport;
}
namespace zion::ipc
{
bool ipi_available(const IpcOptions& opt, std::string& reason);
std::unique_ptr<zion::apu::Transport> make_ipi_transport(const IpcOptions& opt, std::string& err);
class IpiMethod : public IpcMethod
{
  public:
    IpiMethod(std::uint32_t id, const IpcOptions& opt);
    std::uint32_t id() const noexcept override { return id_; }
    std::string name() const override;
    IpcCaps capabilities() const override;
    bool open(std::string& err) override;
    void close() noexcept override;
    int send(const std::vector<std::uint8_t>& frame, std::string& err) override;
    int receive(std::vector<std::uint8_t>& out, std::string& err) override;
    int fd() const noexcept override;

  private:
    std::uint32_t id_;
    IpcOptions opt_;
    std::unique_ptr<zion::apu::Transport> t_;
};
} // namespace zion::ipc
#endif
