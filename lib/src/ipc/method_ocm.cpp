#include "plugin_helpers.hpp"
#include "shm_method.hpp"
#include "zion/apu/zp_proto.h"
namespace zion::ipc
{
std::unique_ptr<IpcMethod> make_method_ocm(const IpcOptions& opt)
{
    return std::make_unique<ShmMethod>(ZP_METHOD_OCM, "ocm", opt.shm_spec(ZP_METHOD_OCM), ZP_MAX_PAYLOAD,
                                       ZP_FLAG_POLLED,
                                       "OCM mapping not configured (set --ocm-map mem:0xADDR:0xSIZE; OCM base/range "
                                       "TODO verify from TRM/device tree)");
}
} // namespace zion::ipc
