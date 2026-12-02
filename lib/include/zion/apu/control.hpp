/**
 * @file control.hpp
 * @brief Line-oriented control socket (Unix stream): "command args\n" -> one JSON line.
 * @author sandesh ghimire
 * @copyright (C) Soccentric LLC
 *
 * Owned and polled by the daemon's loop (no threads). A command handler may answer
 * immediately or keep the client id and call respond() later (e.g. waiting for an RPU Ack).
 */
#ifndef ZION_APU_CONTROL_HPP
#define ZION_APU_CONTROL_HPP

#include <poll.h>

#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <vector>

#include "zion/apu/logger.hpp"

namespace zion::apu
{

class ControlServer
{
  public:
    using ClientId = int;
    /** Called for each complete line. Return true if answered synchronously via respond(). */
    using Handler = std::function<void(ClientId, const std::string& line)>;

    ControlServer(std::string path, std::uint32_t mode, Logger& log);
    ~ControlServer();
    ControlServer(const ControlServer&) = delete;
    ControlServer& operator=(const ControlServer&) = delete;

    bool start(std::string& err);
    void stop() noexcept;
    bool running() const noexcept { return listen_fd_ >= 0; }

    void set_handler(Handler h) { handler_ = std::move(h); }

    /** Append this server's descriptors to @p fds for poll(). */
    void add_pollfds(std::vector<pollfd>& fds) const;
    /** Service ready descriptors from a poll() result. */
    void service(const std::vector<pollfd>& fds);

    /** Send one JSON line to a client (no-op if it disconnected). */
    void respond(ClientId id, const std::string& json_line);
    bool has_client(ClientId id) const { return clients_.count(id) != 0; }
    std::size_t client_count() const { return clients_.size(); }

    static constexpr std::size_t kMaxLine = 1024;
    static constexpr std::size_t kMaxClients = 16;

  private:
    void accept_clients();
    void read_client(int fd);
    void drop(int fd);

    std::string path_;
    std::uint32_t mode_;
    Logger& log_;
    int listen_fd_ = -1;
    std::map<int, std::string> clients_; ///< fd -> partial input
    Handler handler_;
};

} // namespace zion::apu

#endif // ZION_APU_CONTROL_HPP
