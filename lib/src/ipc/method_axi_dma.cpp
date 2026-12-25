#include "plugin_helpers.hpp"
#include "zion/apu/zp_proto.h"
namespace zion::ipc
{
namespace
{
class UnavailableMethod final : public IpcMethod
{
  public:
    std::uint32_t id() const noexcept override { return ZP_METHOD_AXI_DMA; }
    std::string name() const override { return "axi-dma"; }
    IpcCaps capabilities() const override
    {
        IpcCaps c;
        c.available = false;
        c.reason =
            "PL AXI DMA not present in Zion reference design (DMA window 0xA0010000 reserved, CAPS.DMA_PRESENT=0)";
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
std::unique_ptr<IpcMethod> make_method_axi_dma(const IpcOptions&)
{
    return std::make_unique<UnavailableMethod>();
}
} // namespace zion::ipc
