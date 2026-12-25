#ifndef ZION_APU_IPC_PLUGIN_HELPERS_HPP
#define ZION_APU_IPC_PLUGIN_HELPERS_HPP
#include "zion/apu/ipc/plugin.hpp"
namespace zion::ipc
{
std::unique_ptr<IpcMethod> make_method_ipi_irq(const IpcOptions&);
std::unique_ptr<IpcMethod> make_method_ipi_poll(const IpcOptions&);
std::unique_ptr<IpcMethod> make_method_ipi_msg(const IpcOptions&);
std::unique_ptr<IpcMethod> make_method_ocm(const IpcOptions&);
std::unique_ptr<IpcMethod> make_method_tcm(const IpcOptions&);
std::unique_ptr<IpcMethod> make_method_ddr(const IpcOptions&);
std::unique_ptr<IpcMethod> make_method_rpmsg(const IpcOptions&);
std::unique_ptr<IpcMethod> make_method_libmetal(const IpcOptions&);
std::unique_ptr<IpcMethod> make_method_bram(const IpcOptions&);
std::unique_ptr<IpcMethod> make_method_axi_mailbox(const IpcOptions&);
std::unique_ptr<IpcMethod> make_method_axis_fifo(const IpcOptions&);
std::unique_ptr<IpcMethod> make_method_axi_dma(const IpcOptions&);
bool parse_mem_spec(const std::string& spec, std::uint64_t& base, std::uint64_t& size, std::string& err);
} // namespace zion::ipc
#endif
