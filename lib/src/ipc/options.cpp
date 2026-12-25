#include "zion/apu/ipc/plugin.hpp"

#include <cerrno>
#include <cstdlib>
#include <cstring>

#include "zion/apu/zp_proto.h"

namespace zion::ipc
{

std::string IpcOptions::sim_shm_path(std::uint32_t method) const
{
    if (shm_dir.empty()) {
        return {};
    }
    return shm_dir + "/" + zp_method_name(method) + ".shm";
}

std::string IpcOptions::shm_spec(std::uint32_t method) const
{
    if (sim()) {
        const std::string p = sim_shm_path(method);
        return p.empty() ? std::string() : ("file:" + p);
    }
    switch (method) {
    case ZP_METHOD_IPI_MSG:
        return ipi_msg_map;
    case ZP_METHOD_OCM:
        return ocm_map;
    case ZP_METHOD_TCM:
        return tcm_map;
    case ZP_METHOD_DDR:
        return ddr_map;
    case ZP_METHOD_LIBMETAL:
        return libmetal_map;
    default:
        return {};
    }
}

bool parse_mem_spec(const std::string& spec, std::uint64_t& base, std::uint64_t& size, std::string& err)
{
    if (spec.rfind("mem:", 0) != 0) {
        err = "not a mem:0xADDR:0xSIZE spec";
        return false;
    }
    const std::string rest = spec.substr(4);
    const std::size_t colon = rest.find(':');
    if (colon == std::string::npos) {
        err = "missing :SIZE in mem spec";
        return false;
    }
    try {
        std::size_t e1 = 0, e2 = 0;
        base = std::stoull(rest.substr(0, colon), &e1, 0);
        size = std::stoull(rest.substr(colon + 1), &e2, 0);
        if (e1 != colon || e2 != rest.size() - colon - 1 || size == 0) {
            err = "bad number in mem spec";
            return false;
        }
    } catch (...) {
        err = "exception parsing mem spec";
        return false;
    }
    if (size < ZP_SHM_REGION_SIZE) {
        err = "mem region smaller than required shared ring";
        return false;
    }
    return true;
}

} // namespace zion::ipc
