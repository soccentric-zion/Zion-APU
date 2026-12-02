/**
 * @file sdnotify.cpp
 * @brief sd_notify client.
 * @author sandesh ghimire
 * @copyright (C) Soccentric LLC
 */
#include "zion/apu/sdnotify.hpp"

#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#include <cerrno>
#include <cstddef>
#include <cstdlib>
#include <cstring>

namespace zion::apu
{

bool sd_notify(const std::string& state, const char* socket_override)
{
    const char* path = socket_override != nullptr ? socket_override : std::getenv("NOTIFY_SOCKET");
    if (path == nullptr || path[0] == '\0')
        return false;
    sockaddr_un addr{};
    addr.sun_family = AF_UNIX;
    const std::size_t n = std::strlen(path);
    if (n >= sizeof(addr.sun_path))
        return false;
    std::memcpy(addr.sun_path, path, n);
    if (addr.sun_path[0] == '@')
        addr.sun_path[0] = '\0'; // abstract socket
    const int fd = ::socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    if (fd < 0)
        return false;
    const socklen_t len = static_cast<socklen_t>(offsetof(sockaddr_un, sun_path) + n);
    const ssize_t r = ::sendto(fd, state.data(), state.size(), MSG_NOSIGNAL, reinterpret_cast<sockaddr*>(&addr), len);
    ::close(fd);
    return r == static_cast<ssize_t>(state.size());
}

std::uint32_t sd_watchdog_ms()
{
    const char* v = std::getenv("WATCHDOG_USEC");
    if (v == nullptr)
        return 0;
    char* end = nullptr;
    errno = 0;
    const unsigned long long us = std::strtoull(v, &end, 10);
    if (errno != 0 || end == v || us == 0)
        return 0;
    return static_cast<std::uint32_t>(us / 1000ull);
}

} // namespace zion::apu
