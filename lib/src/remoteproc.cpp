/**
 * @file remoteproc.cpp
 * @brief remoteproc sysfs implementation.
 * @author sandesh ghimire
 * @copyright (C) Soccentric LLC
 */
#include "zion/apu/remoteproc.hpp"

#include <sys/stat.h>

#include <cerrno>
#include <cstring>
#include <fstream>

namespace zion::apu
{

bool SysfsRemoteproc::exists() const
{
    struct stat st {
    };
    return ::stat((path_ + "/state").c_str(), &st) == 0;
}

std::string SysfsRemoteproc::read_attr(const char* attr) const
{
    std::ifstream f(path_ + "/" + attr);
    std::string s;
    if (!f || !std::getline(f, s))
        return "unknown";
    while (!s.empty() && (s.back() == '\n' || s.back() == '\r' || s.back() == ' '))
        s.pop_back();
    return s.empty() ? "unknown" : s;
}

std::string SysfsRemoteproc::state() const
{
    return read_attr("state");
}
std::string SysfsRemoteproc::firmware() const
{
    return read_attr("firmware");
}

bool SysfsRemoteproc::write_attr(const char* attr, const std::string& value, std::string& err)
{
    const std::string p = path_ + "/" + attr;
    std::ofstream f(p, std::ios::out | std::ios::trunc);
    if (!f) {
        err = "cannot open " + p + ": " + std::strerror(errno);
        return false;
    }
    f << value << "\n";
    f.flush();
    if (!f) {
        err = "write to " + p + " failed: " + std::strerror(errno);
        return false;
    }
    return true;
}

bool SysfsRemoteproc::set_firmware(const std::string& name, std::string& err)
{
    return write_attr("firmware", name, err);
}
bool SysfsRemoteproc::start(std::string& err)
{
    return write_attr("state", "start", err);
}
bool SysfsRemoteproc::stop(std::string& err)
{
    return write_attr("state", "stop", err);
}

} // namespace zion::apu
