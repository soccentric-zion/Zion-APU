#include "ipi_transport.hpp"
#include "plugin_helpers.hpp"
#include "shm_method.hpp"
#include "zion/apu/transport.hpp"
#include "zion/apu/zp_proto.h"

namespace zion::ipc
{
namespace
{
static std::uint32_t ipi_msg_flags(const IpcOptions& opt)
{
    std::string r;
    return static_cast<std::uint32_t>(ZP_FLAG_POLLED) |
           (ipi_available(opt, r) ? static_cast<std::uint32_t>(ZP_FLAG_DOORBELL) : 0u);
}
class IpiMsgMethod final : public ShmMethod
{
  public:
    explicit IpiMsgMethod(const IpcOptions& opt)
        : ShmMethod(ZP_METHOD_IPI_MSG, "ipi-msg", opt.shm_spec(ZP_METHOD_IPI_MSG), 64u, ipi_msg_flags(opt),
                    "IPI message shared ring not configured (set --ipi-msg-map mem:ADDR:SIZE or --shm-dir in sim; "
                    "address TODO verify)",
                    "doorbell/polled IPI message ring"),
          opt_(opt)
    {
    }
    bool open(std::string& err) override
    {
        if (!ShmMethod::open(err))
            return false;
        std::string derr;
        if (ipi_available(opt_, derr)) {
            doorbell_ = make_ipi_transport(opt_, derr);
        }
        return true;
    }
    void close() noexcept override
    {
        if (doorbell_) {
            doorbell_->close();
            doorbell_.reset();
        }
        ShmMethod::close();
    }
    int send(const std::vector<std::uint8_t>& frame, std::string& err) override
    {
        const int rc = ShmMethod::send(frame, err);
        if (rc == 0 && doorbell_) {
            const std::uint8_t bell = 0x5Au;
            (void)doorbell_->send(&bell, 1u);
        }
        return rc;
    }

  private:
    IpcOptions opt_;
    std::unique_ptr<zion::apu::Transport> doorbell_;
};
} // namespace
std::unique_ptr<IpcMethod> make_method_ipi_msg(const IpcOptions& opt)
{
    return std::make_unique<IpiMsgMethod>(opt);
}
} // namespace zion::ipc
