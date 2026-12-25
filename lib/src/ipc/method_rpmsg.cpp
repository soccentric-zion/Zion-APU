#include "plugin_helpers.hpp"
#include "zion/apu/zp_proto.h"
namespace zion::ipc
{
namespace
{
class RpmsgMethod final : public IpcMethod
{
  public:
    std::uint32_t id() const noexcept override { return ZP_METHOD_RPMSG; }
    std::string name() const override { return "rpmsg"; }
    IpcCaps capabilities() const override
    {
        IpcCaps c;
        c.available = true;
        c.max_payload = 496u - ZP_HDR_SIZE;
        return c;
    }
    bool open(std::string&) override { return true; }
    void close() noexcept override {}
    int send(const std::vector<std::uint8_t>&, std::string& err) override
    {
        err = "rpmsg data uses the control transport directly";
        return -1;
    }
    int receive(std::vector<std::uint8_t>&, std::string& err) override
    {
        err = "rpmsg data uses the control transport directly";
        return -1;
    }
};
} // namespace
std::unique_ptr<IpcMethod> make_method_rpmsg(const IpcOptions&)
{
    return std::make_unique<RpmsgMethod>();
}
} // namespace zion::ipc
