#include "plugin_helpers.hpp"
#include "zion/apu/zp_proto.h"
namespace zion::ipc
{
namespace
{
class UnavailableMethod final : public IpcMethod
{
  public:
    std::uint32_t id() const noexcept override { return ZP_METHOD_AXI_MAILBOX; }
    std::string name() const override { return "axi-mailbox"; }
    IpcCaps capabilities() const override
    {
        IpcCaps c;
        c.available = false;
        c.reason =
            "PL AXI Mailbox not present in Zion reference design (no IP, address or IRQ in address-map.md/zion_bd.tcl)";
        return c;
    }
    bool open(std::string& err) override
    {
        err = capabilities().reason;
        return false;
    }
    void close() noexcept override {}
    int send(const std::vector<std::uint8_t>&, std::string& err) override
    {
        err = capabilities().reason;
        return -1;
    }
    int receive(std::vector<std::uint8_t>&, std::string& err) override
    {
        err = capabilities().reason;
        return -1;
    }
};
} // namespace
std::unique_ptr<IpcMethod> make_method_axi_mailbox(const IpcOptions&)
{
    return std::make_unique<UnavailableMethod>();
}
} // namespace zion::ipc
