#include "plugin_helpers.hpp"
#include "shm_method.hpp"
#include "zion/apu/zp_proto.h"
namespace zion::ipc
{
std::unique_ptr<IpcMethod> make_method_tcm(const IpcOptions& opt)
{
    return std::make_unique<ShmMethod>(ZP_METHOD_TCM, "tcm", opt.shm_spec(ZP_METHOD_TCM), ZP_MAX_PAYLOAD,
                                       ZP_FLAG_POLLED,
                                       "no APU-accessible TCM mapping configured (R5 ATCM 0x0 / BTCM 0x20000 are "
                                       "RPU-local in lscript.ld; APU access path TODO verify)");
}
} // namespace zion::ipc
