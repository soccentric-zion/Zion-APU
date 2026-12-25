#include "ipi_transport.hpp"

#include <fcntl.h>
#include <unistd.h>

#include <cerrno>
#include <cstring>

#include "plugin_helpers.hpp"
#include "zion/apu/transport.hpp"
#include "zion/apu/zp_proto.h"

namespace zion::ipc
{
namespace
{

class FdTransport final : public zion::apu::Transport
{
  public:
    explicit FdTransport(std::string path) : path_(std::move(path)) {}
    ~FdTransport() override { close(); }
    bool open(std::string& err) override
    {
        close();
        fd_ = ::open(path_.c_str(), O_RDWR | O_NONBLOCK | O_CLOEXEC);
        if (fd_ < 0) {
            err = "open " + path_ + ": " + std::strerror(errno) +
                  " (ZynqMP IPI has no default user-space device; backend/API TODO verify)";
            return false;
        }
        return true;
    }
    void close() noexcept override
    {
        if (fd_ >= 0) {
            ::close(fd_);
            fd_ = -1;
        }
    }
    bool is_open() const noexcept override { return fd_ >= 0; }
    int fd() const noexcept override { return fd_; }
    int send(const std::uint8_t* data, std::size_t len) override
    {
        if (fd_ < 0)
            return -ENOTCONN;
        const ssize_t n = ::write(fd_, data, len);
        if (n == static_cast<ssize_t>(len))
            return 0;
        return n < 0 ? -errno : -EIO;
    }
    int recv(std::uint8_t* buf, std::size_t cap) override
    {
        if (fd_ < 0)
            return -ENOTCONN;
        const ssize_t n = ::read(fd_, buf, cap);
        if (n >= 0)
            return static_cast<int>(n);
        return (errno == EAGAIN || errno == EWOULDBLOCK) ? 0 : -errno;
    }
    std::string describe() const override { return "ipi(" + path_ + ")"; }

  private:
    std::string path_;
    int fd_ = -1;
};

} // namespace

bool ipi_available(const IpcOptions& opt, std::string& reason)
{
    if (!opt.ipi_dev.empty() || !opt.ipi_bind.empty() || !opt.ipi_peer.empty()) {
        return true;
    }
    reason = "IPI backend not configured (ZynqMP IPI user-space access/BSP API TODO verify; set --ipi-dev or "
             "--ipi-bind/--ipi-peer in sim)";
    return false;
}

std::unique_ptr<zion::apu::Transport> make_ipi_transport(const IpcOptions& opt, std::string& err)
{
    std::unique_ptr<zion::apu::Transport> t;
    if (!opt.ipi_bind.empty() && !opt.ipi_peer.empty()) {
        t = std::make_unique<zion::apu::UnixDgramTransport>(opt.ipi_bind, opt.ipi_peer);
    } else if (!opt.ipi_dev.empty()) {
        t = std::make_unique<FdTransport>(opt.ipi_dev);
    } else {
        err = "no IPI backend configured";
        return nullptr;
    }
    if (!t->open(err)) {
        return nullptr;
    }
    return t;
}

IpiMethod::IpiMethod(std::uint32_t id, const IpcOptions& opt) : id_(id), opt_(opt)
{
}

std::string IpiMethod::name() const
{
    return id_ == ZP_METHOD_IPI_IRQ ? "ipi-irq" : "ipi-poll";
}

IpcCaps IpiMethod::capabilities() const
{
    IpcCaps c;
    std::string reason;
    if (!ipi_available(opt_, reason)) {
        c.available = false;
        c.reason = reason;
        return c;
    }
    c.available = true;
    c.max_payload = 4u;
    c.flags = (id_ == ZP_METHOD_IPI_IRQ) ? ZP_FLAG_IRQ : ZP_FLAG_POLLED;
    return c;
}

bool IpiMethod::open(std::string& err)
{
    close();
    if (!capabilities().available) {
        err = capabilities().reason;
        return false;
    }
    t_ = make_ipi_transport(opt_, err);
    return t_ != nullptr;
}

void IpiMethod::close() noexcept
{
    if (t_) {
        t_->close();
        t_.reset();
    }
}

int IpiMethod::send(const std::vector<std::uint8_t>& frame, std::string& err)
{
    if (!t_) {
        err = "method not open";
        return -1;
    }
    const int rc = t_->send(frame.data(), frame.size());
    if (rc != 0) {
        err = (rc == -EAGAIN) ? "IPI send busy" : ("IPI send failed (" + std::to_string(rc) + ")");
        return rc < 0 ? rc : -1;
    }
    return 0;
}

int IpiMethod::receive(std::vector<std::uint8_t>& out, std::string& err)
{
    if (!t_) {
        err = "method not open";
        return -1;
    }
    std::uint8_t buf[ZP_HDR_SIZE + ZP_MAX_PAYLOAD];
    const int n = t_->recv(buf, sizeof(buf));
    if (n > 0) {
        out.assign(buf, buf + n);
        return 1;
    }
    if (n < 0) {
        err = "IPI receive failed";
        return n;
    }
    return 0;
}

int IpiMethod::fd() const noexcept
{
    return t_ ? t_->fd() : -1;
}

std::unique_ptr<IpcMethod> make_method_ipi_irq(const IpcOptions& opt)
{
    return std::make_unique<IpiMethod>(ZP_METHOD_IPI_IRQ, opt);
}
std::unique_ptr<IpcMethod> make_method_ipi_poll(const IpcOptions& opt)
{
    return std::make_unique<IpiMethod>(ZP_METHOD_IPI_POLL, opt);
}

} // namespace zion::ipc
