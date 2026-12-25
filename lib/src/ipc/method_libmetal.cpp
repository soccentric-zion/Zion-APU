#include "plugin_helpers.hpp"
#include "shm_method.hpp"
#include "zion/apu/zp_proto.h"
namespace zion::ipc
{
std::unique_ptr<IpcMethod> make_method_libmetal(const IpcOptions& opt)
{
    (void)opt;
#ifdef ZION_IPC_HAVE_LIBMETAL
    if (!opt.shm_spec(ZP_METHOD_LIBMETAL).empty()) {
        return std::make_unique<ShmMethod>(ZP_METHOD_LIBMETAL, "libmetal", opt.shm_spec(ZP_METHOD_LIBMETAL),
                                           ZP_MAX_PAYLOAD, ZP_FLAG_POLLED | ZP_FLAG_DOORBELL,
                                           "libmetal mapping not configured (UIO/device-tree TODO verify)");
    }
#endif
    return std::make_unique<ShmMethod>(
        ZP_METHOD_LIBMETAL, "libmetal", std::string(), 0u, 0u,
        "libmetal not linked or mapping/IPI not configured (Linux UIO/device-tree TODO verify)");
}
} // namespace zion::ipc
