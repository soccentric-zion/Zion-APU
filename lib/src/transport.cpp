/**
 * @file transport.cpp
 * @brief Transport implementations.
 * @author sandesh ghimire
 * @copyright (C) SOCCENTRIC LLC
 */
#include "zion/apu/transport.hpp"

#include <dirent.h>
#include <fcntl.h>
#include <poll.h>
#include <sys/eventfd.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

#include <cerrno>
#include <cstring>
#include <fstream>

namespace zion::apu
{

namespace
{

// <linux/rpmsg.h> may be absent from older sysroots; the ABI below is stable (since Linux 4.11).
struct rpmsg_ept_info {
    char name[32];
    std::uint32_t src;
    std::uint32_t dst;
};
constexpr unsigned long kCreateEpt = _IOW(0xb5, 0x1, rpmsg_ept_info);
constexpr unsigned long kDestroyEpt = _IO(0xb5, 0x2);

std::string errno_str(const char* what, int e)
{
    return std::string(what) + ": " + std::strerror(e);
}

std::string read_trim(const std::string& path)
{
    std::ifstream f(path);
    std::string s;
    std::getline(f, s);
    while (!s.empty() && (s.back() == '\n' || s.back() == '\r' || s.back() == ' '))
        s.pop_back();
    return s;
}

void mkdir_parent(const std::string& path)
{
    auto pos = path.find_last_of('/');
    if (pos == std::string::npos || pos == 0)
        return;
    const std::string dir = path.substr(0, pos);
    std::string cur;
    for (std::size_t i = 0; i <= dir.size(); ++i) {
        if (i == dir.size() || dir[i] == '/') {
            if (!cur.empty())
                ::mkdir(cur.c_str(), 0755);
        }
        if (i < dir.size())
            cur += dir[i];
    }
}

} // namespace

// ---- RpmsgTransport -------------------------------------------------------------

RpmsgTransport::RpmsgTransport(Options o) : opt_(std::move(o))
{
}
RpmsgTransport::~RpmsgTransport()
{
    close();
}

std::string RpmsgTransport::find_endpoint_device(const std::string& sysfs_root, const std::string& dev_root,
                                                 const std::string& name)
{
    DIR* d = ::opendir(sysfs_root.c_str());
    if (d == nullptr)
        return {};
    std::string found;
    while (const dirent* e = ::readdir(d)) {
        const std::string n = e->d_name;
        if (n.rfind("rpmsg", 0) != 0 || n.rfind("rpmsg_ctrl", 0) == 0)
            continue;
        if (read_trim(sysfs_root + "/" + n + "/name") == name) {
            found = dev_root + "/" + n;
            break;
        }
    }
    ::closedir(d);
    return found;
}

bool RpmsgTransport::open(std::string& err)
{
    close();
    if (!opt_.dev.empty()) {
        dev_path_ = opt_.dev;
    } else {
        ctrl_fd_ = ::open(opt_.ctrl.c_str(), O_RDWR | O_CLOEXEC);
        if (ctrl_fd_ < 0) {
            err = errno_str(("cannot open " + opt_.ctrl).c_str(), errno);
            return false;
        }
        rpmsg_ept_info info{};
        std::strncpy(info.name, opt_.endpoint_name.c_str(), sizeof(info.name) - 1);
        info.src = opt_.src;
        info.dst = opt_.dst;
        if (::ioctl(ctrl_fd_, kCreateEpt, &info) != 0) {
            err = errno_str("RPMSG_CREATE_EPT_IOCTL", errno);
            close();
            return false;
        }
        ept_created_ = true;
        // the device node is created asynchronously by udev/devtmpfs
        for (int i = 0; i < 50 && dev_path_.empty(); ++i) {
            dev_path_ = find_endpoint_device(opt_.sysfs_root, opt_.dev_root, opt_.endpoint_name);
            if (dev_path_.empty())
                ::usleep(20 * 1000);
        }
        if (dev_path_.empty()) {
            err = "endpoint '" + opt_.endpoint_name + "' created but no device appeared under " + opt_.sysfs_root;
            close();
            return false;
        }
    }
    fd_ = ::open(dev_path_.c_str(), O_RDWR | O_NONBLOCK | O_CLOEXEC);
    if (fd_ < 0) {
        err = errno_str(("cannot open " + dev_path_).c_str(), errno);
        close();
        return false;
    }
    return true;
}

void RpmsgTransport::close() noexcept
{
    if (fd_ >= 0) {
        ::close(fd_);
        fd_ = -1;
    }
    if (ctrl_fd_ >= 0) {
        if (ept_created_) {
            // RPMSG_DESTROY_EPT_IOCTL is issued on /dev/rpmsg_ctrlN, not on the endpoint node.
            (void)::ioctl(ctrl_fd_, kDestroyEpt); // best effort on teardown
        }
        ::close(ctrl_fd_);
        ctrl_fd_ = -1;
    }
    ept_created_ = false;
    dev_path_.clear();
}

int RpmsgTransport::send(const std::uint8_t* data, std::size_t len)
{
    if (fd_ < 0)
        return -ENOTCONN;
    const ssize_t n = ::write(fd_, data, len);
    if (n == static_cast<ssize_t>(len))
        return 0;
    return n < 0 ? -errno : -EIO;
}

int RpmsgTransport::recv(std::uint8_t* buf, std::size_t cap)
{
    if (fd_ < 0)
        return -ENOTCONN;
    const ssize_t n = ::read(fd_, buf, cap);
    if (n >= 0)
        return static_cast<int>(n);
    return (errno == EAGAIN || errno == EWOULDBLOCK) ? 0 : -errno;
}

std::string RpmsgTransport::describe() const
{
    return "rpmsg(" + (dev_path_.empty() ? opt_.ctrl : dev_path_) + ", ept=" + opt_.endpoint_name + ")";
}

// ---- UnixDgramTransport ---------------------------------------------------------

UnixDgramTransport::UnixDgramTransport(std::string b, std::string p) : bind_(std::move(b)), peer_(std::move(p))
{
}
UnixDgramTransport::~UnixDgramTransport()
{
    close();
}

bool UnixDgramTransport::open(std::string& err)
{
    close();
    sockaddr_un a{};
    a.sun_family = AF_UNIX;
    if (bind_.size() >= sizeof(a.sun_path) || peer_.size() >= sizeof(a.sun_path)) {
        err = "socket path too long";
        return false;
    }
    mkdir_parent(bind_);
    fd_ = ::socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    if (fd_ < 0) {
        err = errno_str("socket", errno);
        return false;
    }
    std::memcpy(a.sun_path, bind_.c_str(), bind_.size());
    ::unlink(bind_.c_str());
    if (::bind(fd_, reinterpret_cast<sockaddr*>(&a), sizeof(a)) != 0) {
        err = errno_str(("bind " + bind_).c_str(), errno);
        close();
        return false;
    }
    return true;
}

void UnixDgramTransport::close() noexcept
{
    if (fd_ >= 0) {
        ::close(fd_);
        fd_ = -1;
        ::unlink(bind_.c_str());
    }
}

int UnixDgramTransport::send(const std::uint8_t* data, std::size_t len)
{
    if (fd_ < 0)
        return -ENOTCONN;
    sockaddr_un a{};
    a.sun_family = AF_UNIX;
    std::memcpy(a.sun_path, peer_.c_str(), peer_.size());
    const ssize_t n = ::sendto(fd_, data, len, MSG_DONTWAIT, reinterpret_cast<sockaddr*>(&a), sizeof(a));
    if (n == static_cast<ssize_t>(len))
        return 0;
    // peer not up yet (ENOENT/ECONNREFUSED) behaves like a full ring: not fatal
    if (n < 0 && (errno == ENOENT || errno == ECONNREFUSED))
        return -EAGAIN;
    return n < 0 ? -errno : -EIO;
}

int UnixDgramTransport::recv(std::uint8_t* buf, std::size_t cap)
{
    if (fd_ < 0)
        return -ENOTCONN;
    const ssize_t n = ::recv(fd_, buf, cap, MSG_DONTWAIT);
    if (n >= 0)
        return static_cast<int>(n);
    return (errno == EAGAIN || errno == EWOULDBLOCK) ? 0 : -errno;
}

std::string UnixDgramTransport::describe() const
{
    return "sim(" + bind_ + " -> " + peer_ + ")";
}

// ---- LoopbackTransport ----------------------------------------------------------

LoopbackTransport::LoopbackTransport(std::shared_ptr<Shared> s, int side) : sh_(std::move(s)), side_(side)
{
}

std::pair<std::unique_ptr<LoopbackTransport>, std::unique_ptr<LoopbackTransport>> LoopbackTransport::make_pair()
{
    auto sh = std::make_shared<Shared>();
    std::unique_ptr<LoopbackTransport> a(new LoopbackTransport(sh, 0));
    std::unique_ptr<LoopbackTransport> b(new LoopbackTransport(sh, 1));
    a->peer_ = b.get();
    b->peer_ = a.get();
    return {std::move(a), std::move(b)};
}

LoopbackTransport::~LoopbackTransport()
{
    LoopbackTransport::close();
    if (peer_ != nullptr)
        peer_->peer_ = nullptr;
}

bool LoopbackTransport::open(std::string& err)
{
    if (efd_ < 0)
        efd_ = ::eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);
    if (efd_ < 0) {
        err = errno_str("eventfd", errno);
        return false;
    }
    open_ = true;
    return true;
}

void LoopbackTransport::close() noexcept
{
    open_ = false;
    if (efd_ >= 0) {
        ::close(efd_);
        efd_ = -1;
    }
}

void LoopbackTransport::signal_peer()
{
    if (peer_ != nullptr && peer_->efd_ >= 0) {
        const std::uint64_t one = 1;
        (void)!::write(peer_->efd_, &one, sizeof(one));
    }
}

int LoopbackTransport::send(const std::uint8_t* data, std::size_t len)
{
    if (!open_)
        return -ENOTCONN;
    ++sent_;
    if (drop_out_)
        return 0;
    {
        std::lock_guard<std::mutex> lk(sh_->mu);
        sh_->q[1 - side_].emplace_back(data, data + len);
    }
    signal_peer();
    return 0;
}

int LoopbackTransport::recv(std::uint8_t* buf, std::size_t cap)
{
    if (!open_)
        return -ENOTCONN;
    std::lock_guard<std::mutex> lk(sh_->mu);
    auto& q = sh_->q[side_];
    if (q.empty()) {
        std::uint64_t v;
        (void)!::read(efd_, &v, sizeof(v)); // clear readiness
        return 0;
    }
    auto m = std::move(q.front());
    q.pop_front();
    const std::size_t n = m.size() < cap ? m.size() : cap;
    std::memcpy(buf, m.data(), n);
    if (!q.empty()) {
        const std::uint64_t one = 1;
        (void)!::write(efd_, &one, sizeof(one));
    }
    return static_cast<int>(n);
}

std::unique_ptr<Transport> make_transport(const Config& c)
{
    switch (c.transport) {
    case TransportKind::Rpmsg: {
        RpmsgTransport::Options o;
        o.ctrl = c.rpmsg_ctrl;
        o.dev = c.rpmsg_dev;
        o.endpoint_name = c.endpoint_name;
        o.src = c.rpmsg_src;
        o.dst = c.rpmsg_dst;
        return std::make_unique<RpmsgTransport>(std::move(o));
    }
    case TransportKind::Sim:
        return std::make_unique<UnixDgramTransport>(c.sim_bind, c.sim_peer);
    case TransportKind::Loopback: {
        auto p = LoopbackTransport::make_pair();
        return std::move(p.first); // standalone loopback: sends go nowhere useful, for smoke tests
    }
    }
    return nullptr;
}

} // namespace zion::apu
