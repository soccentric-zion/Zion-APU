/**
 * @file transport.hpp
 * @brief Message transports: Linux rpmsg_char, Unix datagram simulator, in-memory loopback.
 * @author sandesh ghimire
 * @copyright (C) SOCCENTRIC LLC
 *
 * All transports are message oriented (one send = one receive) and expose a pollable fd
 * so the daemon's epoll loop treats them uniformly.
 */
#ifndef ZION_APU_TRANSPORT_HPP
#define ZION_APU_TRANSPORT_HPP

#include <cstddef>
#include <cstdint>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "zion/apu/config.hpp"

namespace zion::apu
{

class Transport
{
  public:
    virtual ~Transport() = default;
    /** Open/bind. On failure returns false and fills @p err. Safe to call again after close(). */
    virtual bool open(std::string& err) = 0;
    virtual void close() noexcept = 0;
    virtual bool is_open() const noexcept = 0;
    /** Pollable descriptor, -1 if closed. */
    virtual int fd() const noexcept = 0;
    /** @return 0 on success, -errno on failure (-EAGAIN: no buffer, retry later). */
    virtual int send(const std::uint8_t* data, std::size_t len) = 0;
    /** @return length (>0), 0 if nothing pending, <0 -errno (fatal: caller should close and reopen). */
    virtual int recv(std::uint8_t* buf, std::size_t cap) = 0;
    virtual std::string describe() const = 0;
};

/** Linux rpmsg_char: creates an endpoint through /dev/rpmsg_ctrlN, talks through /dev/rpmsgM. */
class RpmsgTransport final : public Transport
{
  public:
    struct Options {
        std::string ctrl = "/dev/rpmsg_ctrl0";
        std::string dev; ///< explicit data device; empty = create via ctrl and discover
        std::string endpoint_name = "zion-link";
        std::uint32_t src = 1025;
        std::uint32_t dst = 1024;
        std::string sysfs_root = "/sys/class/rpmsg";
        std::string dev_root = "/dev";
    };
    explicit RpmsgTransport(Options o);
    ~RpmsgTransport() override;
    bool open(std::string& err) override;
    void close() noexcept override;
    bool is_open() const noexcept override { return fd_ >= 0; }
    int fd() const noexcept override { return fd_; }
    int send(const std::uint8_t* data, std::size_t len) override;
    int recv(std::uint8_t* buf, std::size_t cap) override;
    std::string describe() const override;

    /** Find /dev/rpmsgN whose sysfs "name" equals @p name. Empty if none. Public for tests. */
    static std::string find_endpoint_device(const std::string& sysfs_root, const std::string& dev_root,
                                            const std::string& name);

  private:
    Options opt_;
    int ctrl_fd_ = -1;
    int fd_ = -1;
    bool ept_created_ = false;
    std::string dev_path_;
};

/** Unix datagram sockets; pairs with Zion-RPU's zion-rpu-sim. */
class UnixDgramTransport final : public Transport
{
  public:
    UnixDgramTransport(std::string bind_path, std::string peer_path);
    ~UnixDgramTransport() override;
    bool open(std::string& err) override;
    void close() noexcept override;
    bool is_open() const noexcept override { return fd_ >= 0; }
    int fd() const noexcept override { return fd_; }
    int send(const std::uint8_t* data, std::size_t len) override;
    int recv(std::uint8_t* buf, std::size_t cap) override;
    std::string describe() const override;

  private:
    std::string bind_, peer_;
    int fd_ = -1;
};

/** In-memory pair for tests: whatever one end sends the other receives. */
class LoopbackTransport final : public Transport
{
  public:
    static std::pair<std::unique_ptr<LoopbackTransport>, std::unique_ptr<LoopbackTransport>> make_pair();
    ~LoopbackTransport() override;
    bool open(std::string& err) override;
    void close() noexcept override;
    bool is_open() const noexcept override { return open_; }
    int fd() const noexcept override { return efd_; }
    int send(const std::uint8_t* data, std::size_t len) override;
    int recv(std::uint8_t* buf, std::size_t cap) override;
    std::string describe() const override { return "loopback"; }

    /** Test controls. */
    void set_drop_outgoing(bool drop) { drop_out_ = drop; }
    std::size_t sent_count() const { return sent_; }

  private:
    struct Shared {
        std::mutex mu;
        std::deque<std::vector<std::uint8_t>> q[2];
    };
    LoopbackTransport(std::shared_ptr<Shared> s, int side);
    void signal_peer();
    std::shared_ptr<Shared> sh_;
    int side_;
    int efd_ = -1;
    LoopbackTransport* peer_ = nullptr;
    bool open_ = false;
    bool drop_out_ = false;
    std::size_t sent_ = 0;
};

/** Build the transport selected by @p c. */
std::unique_ptr<Transport> make_transport(const Config& c);

} // namespace zion::apu

#endif // ZION_APU_TRANSPORT_HPP
