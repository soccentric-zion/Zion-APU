/**
 * @file control.cpp
 * @brief Control socket server.
 * @author sandesh ghimire
 * @copyright (C) Soccentric LLC
 */
#include "zion/apu/control.hpp"

#include <fcntl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

#include <cerrno>
#include <cstring>

namespace zion::apu
{

namespace
{
void mkdirs_for(const std::string& path)
{
    auto pos = path.find_last_of('/');
    if (pos == std::string::npos || pos == 0)
        return;
    std::string cur;
    const std::string dir = path.substr(0, pos);
    for (std::size_t i = 0; i <= dir.size(); ++i) {
        if (i == dir.size() || dir[i] == '/') {
            if (!cur.empty())
                ::mkdir(cur.c_str(), 0750);
        }
        if (i < dir.size())
            cur += dir[i];
    }
}
} // namespace

ControlServer::ControlServer(std::string path, std::uint32_t mode, Logger& log)
    : path_(std::move(path)), mode_(mode), log_(log)
{
}

ControlServer::~ControlServer()
{
    stop();
}

bool ControlServer::start(std::string& err)
{
    stop();
    sockaddr_un a{};
    a.sun_family = AF_UNIX;
    if (path_.empty() || path_.size() >= sizeof(a.sun_path)) {
        err = "invalid control socket path";
        return false;
    }
    mkdirs_for(path_);
    listen_fd_ = ::socket(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    if (listen_fd_ < 0) {
        err = std::string("socket: ") + std::strerror(errno);
        return false;
    }
    std::memcpy(a.sun_path, path_.c_str(), path_.size());
    ::unlink(path_.c_str());
    if (::bind(listen_fd_, reinterpret_cast<sockaddr*>(&a), sizeof(a)) != 0 || ::listen(listen_fd_, 8) != 0) {
        err = std::string("bind/listen ") + path_ + ": " + std::strerror(errno);
        stop();
        return false;
    }
    ::chmod(path_.c_str(), static_cast<mode_t>(mode_));
    return true;
}

void ControlServer::stop() noexcept
{
    for (auto& kv : clients_)
        ::close(kv.first);
    clients_.clear();
    if (listen_fd_ >= 0) {
        ::close(listen_fd_);
        listen_fd_ = -1;
        ::unlink(path_.c_str());
    }
}

void ControlServer::add_pollfds(std::vector<pollfd>& fds) const
{
    if (listen_fd_ >= 0)
        fds.push_back({listen_fd_, POLLIN, 0});
    for (const auto& kv : clients_)
        fds.push_back({kv.first, POLLIN, 0});
}

void ControlServer::service(const std::vector<pollfd>& fds)
{
    for (const auto& p : fds) {
        if (p.revents == 0)
            continue;
        if (p.fd == listen_fd_) {
            accept_clients();
        } else if (clients_.count(p.fd) != 0) {
            if ((p.revents & (POLLERR | POLLNVAL)) != 0)
                drop(p.fd);
            else
                read_client(p.fd);
        }
    }
}

void ControlServer::accept_clients()
{
    for (;;) {
        const int c = ::accept4(listen_fd_, nullptr, nullptr, SOCK_NONBLOCK | SOCK_CLOEXEC);
        if (c < 0)
            return;
        if (clients_.size() >= kMaxClients) {
            ZLOG_WARN(log_, "control: too many clients, rejecting");
            ::close(c);
            continue;
        }
        clients_[c];
    }
}

void ControlServer::read_client(int fd)
{
    char buf[512];
    const ssize_t n = ::read(fd, buf, sizeof(buf));
    if (n == 0 || (n < 0 && errno != EAGAIN && errno != EINTR)) {
        drop(fd);
        return;
    }
    if (n < 0)
        return;
    std::string& in = clients_[fd];
    in.append(buf, static_cast<std::size_t>(n));
    std::size_t pos;
    while ((pos = in.find('\n')) != std::string::npos) {
        std::string line = in.substr(0, pos);
        in.erase(0, pos + 1);
        while (!line.empty() && (line.back() == '\r' || line.back() == ' '))
            line.pop_back();
        if (!line.empty() && handler_)
            handler_(fd, line);
        if (clients_.count(fd) == 0)
            return; // handler closed it
    }
    if (in.size() > kMaxLine) {
        respond(fd, "{\"ok\":false,\"error\":\"line too long\"}");
        drop(fd);
    }
}

void ControlServer::respond(ClientId id, const std::string& json_line)
{
    if (clients_.count(id) == 0)
        return;
    const std::string out = json_line + "\n";
    std::size_t off = 0;
    while (off < out.size()) {
        const ssize_t n = ::send(id, out.data() + off, out.size() - off, MSG_NOSIGNAL | MSG_DONTWAIT);
        if (n < 0) {
            if (errno == EINTR)
                continue;
            drop(id); // slow or dead client: drop rather than block the daemon
            return;
        }
        off += static_cast<std::size_t>(n);
    }
}

void ControlServer::drop(int fd)
{
    if (clients_.erase(fd) != 0)
        ::close(fd);
}

} // namespace zion::apu
