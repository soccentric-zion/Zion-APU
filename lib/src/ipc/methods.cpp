#include "plugin_helpers.hpp"
#include "zion/apu/zp_proto.h"

namespace zion::ipc
{
std::vector<std::uint32_t> all_method_ids()
{
    return {ZP_METHOD_IPI_IRQ, ZP_METHOD_IPI_POLL,    ZP_METHOD_IPI_MSG,   ZP_METHOD_OCM,
            ZP_METHOD_TCM,     ZP_METHOD_DDR,         ZP_METHOD_RPMSG,     ZP_METHOD_LIBMETAL,
            ZP_METHOD_BRAM,    ZP_METHOD_AXI_MAILBOX, ZP_METHOD_AXIS_FIFO, ZP_METHOD_AXI_DMA};
}
std::unique_ptr<IpcMethod> make_method(std::uint32_t id, const IpcOptions& opt)
{
    switch (id) {
    case ZP_METHOD_IPI_IRQ:
        return make_method_ipi_irq(opt);
    case ZP_METHOD_IPI_POLL:
        return make_method_ipi_poll(opt);
    case ZP_METHOD_IPI_MSG:
        return make_method_ipi_msg(opt);
    case ZP_METHOD_OCM:
        return make_method_ocm(opt);
    case ZP_METHOD_TCM:
        return make_method_tcm(opt);
    case ZP_METHOD_DDR:
        return make_method_ddr(opt);
    case ZP_METHOD_RPMSG:
        return make_method_rpmsg(opt);
    case ZP_METHOD_LIBMETAL:
        return make_method_libmetal(opt);
    case ZP_METHOD_BRAM:
        return make_method_bram(opt);
    case ZP_METHOD_AXI_MAILBOX:
        return make_method_axi_mailbox(opt);
    case ZP_METHOD_AXIS_FIFO:
        return make_method_axis_fifo(opt);
    case ZP_METHOD_AXI_DMA:
        return make_method_axi_dma(opt);
    default:
        return nullptr;
    }
}
} // namespace zion::ipc
