#include "plugin_helpers.hpp"
#include "shm_method.hpp"
#include "zion/apu/zp_proto.h"
namespace zion::ipc
{
std::unique_ptr<IpcMethod> make_method_ddr(const IpcOptions& opt)
{
    return std::make_unique<ShmMethod>(ZP_METHOD_DDR, "ddr", opt.shm_spec(ZP_METHOD_DDR), ZP_MAX_PAYLOAD,
                                       ZP_FLAG_POLLED,
                                       "DDR shared region not configured (set --ddr-map mem:0xADDR:0xSIZE; carve-out "
                                       "address TODO verify from device tree)");
}
} // namespace zion::ipc
