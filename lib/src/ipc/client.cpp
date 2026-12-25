#include "zion/apu/ipc/client.hpp"

#include <poll.h>

#include <algorithm>
#include <numeric>
#include <unistd.h>
#include <cerrno>
#include <chrono>
#include <cstring>
#include <random>
#include <thread>

#include "zion/apu/transport.hpp"
#include "zion/apu/zp_proto.h"

namespace zion::ipc
{
namespace
{

std::uint64_t now_us()
{
    using namespace std::chrono;
    return static_cast<std::uint64_t>(duration_cast<microseconds>(steady_clock::now().time_since_epoch()).count());
}

std::uint64_t now_ms()
{
    return now_us() / 1000u;
}

void fill_payload(std::vector<std::uint8_t>& p, std::uint32_t seq, std::uint32_t len)
{
    p.resize(len);
    for (std::uint32_t i = 0; i < len; ++i) {
        p[i] = static_cast<std::uint8_t>((seq * 31u + i) & 0xFFu);
    }
}

double percentile(std::vector<std::uint64_t>& v, double p)
{
    if (v.empty())
        return 0.0;
    std::sort(v.begin(), v.end());
    std::size_t idx = static_cast<std::size_t>((static_cast<double>(v.size()) * p) / 100.0);
    if (idx >= v.size())
        idx = v.size() - 1;
    return static_cast<double>(v[idx]);
}

} // namespace

struct IpcClient::Impl {
    std::unique_ptr<apu::Transport> link;
    std::uint32_t session = 0;
    std::uint32_t ctl_seq = 1;

    bool send_ctl(uint8_t type, uint16_t flags, uint32_t seq, const void* payload, uint32_t len, std::string& err)
    {
        std::vector<std::uint8_t> frame(ZP_HDR_SIZE + len);
        const int n = zp_frame_encode(type, 0u, flags, seq, session, payload, len, frame.data(), frame.size());
        if (n < 0) {
            err = "encode failed";
            return false;
        }
        frame.resize(static_cast<std::size_t>(n));
        const int rc = link ? link->send(frame.data(), frame.size()) : -1;
        if (rc != 0) {
            err = "control send failed";
            return false;
        }
        return true;
    }

    bool recv_ctl(std::uint32_t timeout_ms, std::vector<std::uint8_t>& frame)
    {
        if (!link)
            return false;
        const std::uint64_t deadline = now_ms() + timeout_ms;
        for (;;) {
            const std::uint64_t left = (deadline > now_ms()) ? (deadline - now_ms()) : 0;
            if (left == 0 && now_ms() >= deadline)
                return false;
            pollfd p{link->fd(), POLLIN, 0};
            const int wait = static_cast<int>(left > 20 ? 20 : left);
            const int pr = ::poll(&p, 1, wait);
            if (pr > 0 && (p.revents & POLLIN)) {
                std::uint8_t buf[ZP_HDR_SIZE + ZP_MAX_PAYLOAD];
                const int n = link->recv(buf, sizeof(buf));
                if (n > 0) {
                    frame.assign(buf, buf + n);
                    return true;
                }
                if (n < 0)
                    return false;
            }
            if (now_ms() >= deadline)
                return false;
        }
    }

    bool wait_ctl_type(uint8_t type, uint32_t timeout_ms, zp_hdr_t& out_h, std::vector<std::uint8_t>& out_payload,
                       bool& got_corrupt)
    {
        got_corrupt = false;
        const std::uint64_t deadline = now_ms() + timeout_ms;
        while (now_ms() < deadline) {
            std::vector<std::uint8_t> f;
            if (!recv_ctl(static_cast<std::uint32_t>(std::max<std::uint64_t>(1, deadline - now_ms())), f)) {
                return false;
            }
            const uint8_t* payload = nullptr;
            zp_hdr_t h;
            const int rc = zp_frame_decode(f.data(), f.size(), &h, &payload);
            if (rc != ZP_OK) {
                got_corrupt = true;
                continue;
            }
            if (h.type == type) {
                out_h = h;
                out_payload.assign(payload, payload + h.len);
                return true;
            }
        }
        return false;
    }
};

IpcClient::IpcClient(IpcOptions opt) : impl_(std::make_unique<Impl>()), opt_(std::move(opt))
{
}

IpcClient::~IpcClient()
{
    close();
}

IpcCaps IpcClient::method_caps(std::uint32_t method) const
{
    auto m = make_method(method, opt_);
    return m ? m->capabilities() : IpcCaps{};
}

std::vector<std::pair<std::uint32_t, IpcCaps>> IpcClient::list_methods() const
{
    std::vector<std::pair<std::uint32_t, IpcCaps>> out;
    for (std::uint32_t id : all_method_ids()) {
        out.emplace_back(id, method_caps(id));
    }
    return out;
}

bool IpcClient::connect(std::string& err, std::uint32_t timeout_ms)
{
    close();
    if (opt_.sim()) {
        impl_->link = std::make_unique<apu::UnixDgramTransport>(opt_.sim_bind, opt_.sim_peer);
    } else {
        apu::RpmsgTransport::Options o;
        o.ctrl = opt_.rpmsg_ctrl;
        o.dev = opt_.rpmsg_dev;
        o.endpoint_name = opt_.rpmsg_name;
        o.src = opt_.rpmsg_src;
        o.dst = opt_.rpmsg_dst;
        impl_->link = std::make_unique<apu::RpmsgTransport>(std::move(o));
    }
    if (!impl_->link->open(err)) {
        return false;
    }
    impl_->session =
        static_cast<std::uint32_t>((now_us() ^ (static_cast<std::uint64_t>(::getpid()) << 16)) & 0xFFFFFFFFu);
    if (impl_->session == 0)
        impl_->session = 1;
    zp_hello_t hello{};
    hello.role = 1u; /* APU */
    hello.version = ZP_VERSION;
    const std::uint64_t deadline = now_ms() + timeout_ms;
    std::string serr;
    for (;;) {
        (void)impl_->send_ctl(ZP_MSG_HELLO, 0u, impl_->ctl_seq++, &hello, sizeof(hello), serr);
        zp_hdr_t h{};
        std::vector<std::uint8_t> p;
        bool corrupt = false;
        if (impl_->wait_ctl_type(ZP_MSG_HELLO_ACK, 100, h, p, corrupt)) {
            return true;
        }
        if (now_ms() >= deadline) {
            err = "no HELLO_ACK from RPU benchmark server (is zion-rpu-ipc-sim / firmware bench endpoint running?)";
            close();
            return false;
        }
    }
}

void IpcClient::close() noexcept
{
    if (impl_->link) {
        impl_->link->close();
        impl_->link.reset();
    }
}

RunResult IpcClient::run(const RunOptions& ro)
{
    RunResult res;
    res.method = ro.method;
    res.name = zp_method_name(ro.method);
    res.direction = ro.direction;
    if (ro.direction == ZP_DIR_BOTH) {
        RunOptions a = ro;
        a.direction = ZP_DIR_APU2RPU;
        RunOptions b = ro;
        b.direction = ZP_DIR_RPU2APU;
        RunResult r1 = run(a);
        RunResult r2 = run(b);
        RunResult out = r1;
        out.direction = ZP_DIR_BOTH;
        out.ok = r1.ok && r2.ok;
        if (!r1.available || !r2.available) {
            out.available = r1.available && r2.available;
            out.reason = !r1.available ? r1.reason : r2.reason;
        }
        if (!r1.ok && r1.error.empty())
            out.error = r2.error;
        out.sent = r1.sent + r2.sent;
        out.received = r1.received + r2.received;
        out.lost = r1.lost + r2.lost;
        out.corrupted = r1.corrupted + r2.corrupted;
        out.timeouts = r1.timeouts + r2.timeouts;
        out.bytes = r1.bytes + r2.bytes;
        out.duration_ms = r1.duration_ms + r2.duration_ms;
        out.min_us = (r1.min_us == 0.0) ? r2.min_us : ((r2.min_us == 0.0) ? r1.min_us : std::min(r1.min_us, r2.min_us));
        out.max_us = std::max(r1.max_us, r2.max_us);
        out.avg_us = (r1.avg_us + r2.avg_us) / 2.0;
        out.p99_us = std::max(r1.p99_us, r2.p99_us);
        if (out.duration_ms > 0.0) {
            out.throughput_mbps = (static_cast<double>(out.bytes) * 8.0) / (out.duration_ms * 1000.0);
            out.throughput_pps = static_cast<double>(out.received) * 1000.0 / out.duration_ms;
        }
        return out;
    }

    auto local = make_method(ro.method, opt_);
    if (!local) {
        res.available = false;
        res.reason = "unknown method";
        return res;
    }
    IpcCaps lc = local->capabilities();
    if (!lc.available) {
        res.available = false;
        res.reason = lc.reason;
        return res;
    }
    if (!impl_->link) {
        std::string err;
        if (!connect(err)) {
            res.ok = false;
            res.error = err;
            return res;
        }
    }

    const std::uint32_t session = ++impl_->session;
    zp_start_t st{};
    st.test = ro.test;
    st.method = ro.method;
    st.size = ro.size;
    st.count = ro.count;
    st.rate_pps = ro.rate_pps;
    st.direction = ro.direction;
    st.timeout_ms = ro.timeout_ms;
    st.flags = lc.flags;
    const std::uint32_t start_seq = impl_->ctl_seq++;
    std::string err;
    if (!impl_->send_ctl(ZP_MSG_START, 0u, start_seq, &st, sizeof(st), err)) {
        res.ok = false;
        res.error = err;
        return res;
    }
    zp_hdr_t h{};
    std::vector<std::uint8_t> payload;
    bool corrupt = false;
    if (!impl_->wait_ctl_type(ZP_MSG_START_ACK, ro.timeout_ms, h, payload, corrupt) ||
        payload.size() != sizeof(zp_start_ack_t)) {
        res.ok = false;
        res.error = corrupt ? "corrupted START_ACK" : "timeout waiting for START_ACK";
        res.timeouts = 1;
        return res;
    }
    zp_start_ack_t ack{};
    std::memcpy(&ack, payload.data(), sizeof(ack));
    if (ack.result != ZP_OK) {
        res.available = (ack.result != ZP_ERR_UNAVAILABLE);
        res.ok = false;
        res.reason = ack.reason;
        res.error = std::string("RPU rejected method: ") + zp_result_name(ack.result) +
                    (ack.reason[0] ? std::string(" (") + ack.reason + ")" : "");
        return res;
    }
    const std::uint32_t max_payload = ack.max_payload ? ack.max_payload : lc.max_payload;
    if (ro.size > max_payload) {
        res.ok = false;
        res.error = "size exceeds negotiated max payload";
        return res;
    }
    const bool rpmsg_method = (ro.method == ZP_METHOD_RPMSG);
    if (!rpmsg_method) {
        if (!local->open(err)) {
            res.ok = false;
            res.error = "local method open: " + err;
            return res;
        }
    }

    auto send_data = [&](uint8_t type, uint32_t seq, const std::vector<std::uint8_t>& p, std::string& e) -> bool {
        std::vector<std::uint8_t> frame(ZP_HDR_SIZE + p.size());
        const int n = zp_frame_encode(type, static_cast<uint16_t>(ro.method), static_cast<uint16_t>(lc.flags), seq,
                                      session, p.empty() ? nullptr : p.data(), static_cast<uint32_t>(p.size()),
                                      frame.data(), frame.size());
        if (n < 0) {
            e = "encode failed";
            return false;
        }
        frame.resize(static_cast<std::size_t>(n));
        if (rpmsg_method) {
            if (impl_->link->send(frame.data(), frame.size()) != 0) {
                e = "control send busy";
                return false;
            }
            return true;
        }
        const std::uint64_t deadline = now_ms() + ro.timeout_ms + 100;
        for (;;) {
            const int rc = local->send(frame, e);
            if (rc == 0)
                return true;
            if (rc != -EAGAIN && rc != -EINTR)
                return false;
            if (now_ms() >= deadline) {
                e = "method send timeout";
                return false;
            }
            std::this_thread::sleep_for(std::chrono::microseconds(50));
        }
    };

    auto recv_data = [&](uint8_t expected_type, std::uint32_t timeout_ms, zp_hdr_t& rh,
                         std::vector<std::uint8_t>& rp) -> int {
        const std::uint64_t deadline = now_ms() + timeout_ms;
        for (;;) {
            std::vector<std::uint8_t> f;
            bool got = false;
            if (rpmsg_method) {
                got = impl_->recv_ctl(static_cast<std::uint32_t>(
                                          std::max<std::uint64_t>(1, deadline > now_ms() ? deadline - now_ms() : 1)),
                                      f);
            } else {
                std::string e;
                const int r = local->receive(f, e);
                if (r < 0)
                    return ZP_ERR_CORRUPT;
                got = (r > 0);
                if (!got) {
                    if (now_ms() >= deadline)
                        return ZP_ERR_TIMEOUT;
                    std::this_thread::sleep_for(std::chrono::microseconds(50));
                    continue;
                }
            }
            if (!got) {
                if (now_ms() >= deadline)
                    return ZP_ERR_TIMEOUT;
                continue;
            }
            const uint8_t* pp = nullptr;
            const int rc = zp_frame_decode(f.data(), f.size(), &rh, &pp);
            if (rc != ZP_OK) {
                res.corrupted++;
                continue;
            }
            if (rh.session != session)
                continue;
            if (rh.type == ZP_MSG_ABORT)
                return ZP_ERR_STATE;
            if (expected_type != 0 && rh.type != expected_type) {
                if (rh.type == ZP_MSG_RESULT) {
                    /* leave for caller? simple: ignore non-matching; for RPU2APU server sends RESULT after data */
                }
                continue;
            }
            rp.assign(pp, pp + rh.len);
            return ZP_OK;
        }
    };

    const std::uint64_t t0 = now_us();
    std::vector<std::uint64_t> lat;
    std::uint64_t last_send = t0;
    bool failed = false;

    if (ro.direction == ZP_DIR_APU2RPU) {
        std::vector<std::uint8_t> p;
        for (std::uint32_t i = 0; i < ro.count; ++i) {
            fill_payload(p, i, ro.size);
            if (ro.rate_pps > 0 && i > 0) {
                const std::uint64_t interval_us = 1000000ull / ro.rate_pps;
                const std::uint64_t target = last_send + interval_us;
                if (now_us() < target) {
                    std::this_thread::sleep_for(std::chrono::microseconds(target - now_us()));
                }
            }
            const std::uint64_t s = now_us();
            last_send = s;
            if (!send_data(ZP_MSG_DATA, i, p, err)) {
                res.timeouts++;
                res.lost++;
                res.error = err;
                failed = true;
                break;
            }
            res.sent++;
            res.bytes += p.size();
            zp_hdr_t rh{};
            std::vector<std::uint8_t> rp;
            const int rc = recv_data(ZP_MSG_DATA_ACK, ro.timeout_ms, rh, rp);
            if (rc != ZP_OK) {
                if (rc == ZP_ERR_TIMEOUT)
                    res.timeouts++;
                res.lost++;
                res.error = (rc == ZP_ERR_TIMEOUT) ? "timeout waiting for DATA_ACK" : "data receive error";
                failed = true;
                break;
            }
            if (rh.seq != i || rp != p) {
                res.corrupted++;
            } else {
                res.received++;
                const std::uint64_t e = now_us();
                lat.push_back(e >= s ? e - s : 0);
            }
        }
        std::vector<std::uint8_t> empty;
        (void)impl_->send_ctl(ZP_MSG_END, 0u, impl_->ctl_seq++, &empty, 0u, err);
        zp_hdr_t eh{};
        std::vector<std::uint8_t> ep;
        bool c = false;
        (void)impl_->wait_ctl_type(ZP_MSG_END_ACK, ro.timeout_ms, eh, ep, c);
        if (impl_->wait_ctl_type(ZP_MSG_RESULT, ro.timeout_ms, eh, ep, c) && ep.size() == sizeof(zp_result_t)) {
            zp_result_t sr{};
            std::memcpy(&sr, ep.data(), sizeof(sr));
            res.corrupted += sr.corrupted;
            res.lost += sr.lost;
        }
    } else if (ro.direction == ZP_DIR_RPU2APU) {
        zp_hdr_t rh{};
        std::vector<std::uint8_t> rp;
        for (std::uint32_t i = 0; i < ro.count; ++i) {
            const int rc = recv_data(ZP_MSG_DATA, ro.timeout_ms, rh, rp);
            if (rc != ZP_OK) {
                if (rc == ZP_ERR_TIMEOUT)
                    res.timeouts++;
                res.error = (rc == ZP_ERR_TIMEOUT) ? "timeout waiting for RPU DATA" : "data receive error";
                failed = true;
                break;
            }
            res.received++;
            res.bytes += rp.size();
            if (!send_data(ZP_MSG_DATA_ACK, rh.seq, rp, err)) {
                res.timeouts++;
                res.error = err;
                failed = true;
                break;
            }
            res.sent++;
        }
        zp_hdr_t eh{};
        std::vector<std::uint8_t> ep;
        bool c = false;
        if (impl_->wait_ctl_type(ZP_MSG_RESULT, ro.timeout_ms, eh, ep, c) && ep.size() == sizeof(zp_result_t)) {
            zp_result_t sr{};
            std::memcpy(&sr, ep.data(), sizeof(sr));
            res.lost += sr.lost;
            res.corrupted += sr.corrupted + (c ? 1u : 0u);
            res.timeouts += sr.timeouts;
            res.min_us = static_cast<double>(sr.min_us);
            res.avg_us = static_cast<double>(sr.avg_us);
            res.p99_us = static_cast<double>(sr.p99_us);
            res.max_us = static_cast<double>(sr.max_us);
        } else if (!failed) {
            res.error = "timeout waiting for RESULT";
            res.timeouts++;
        }
        res.bytes = static_cast<std::uint64_t>(res.received) * ro.size;
    }

    if (!rpmsg_method)
        local->close();
    const std::uint64_t t1 = now_us();
    res.duration_ms = static_cast<double>(t1 - t0) / 1000.0;
    if (ro.direction == ZP_DIR_APU2RPU) {
        res.avg_us = lat.empty() ? 0.0
                                 : static_cast<double>(std::accumulate(lat.begin(), lat.end(), std::uint64_t{0})) /
                                       static_cast<double>(lat.size());
        res.min_us = lat.empty() ? 0.0 : static_cast<double>(*std::min_element(lat.begin(), lat.end()));
        res.max_us = lat.empty() ? 0.0 : static_cast<double>(*std::max_element(lat.begin(), lat.end()));
        res.p99_us = percentile(lat, 99.0);
    }
    res.lost = std::max(res.lost, ro.count > res.received ? ro.count - res.received : 0u);
    res.ok = !failed && res.timeouts == 0 && res.corrupted == 0 && res.received == ro.count;
    if (res.duration_ms > 0.0) {
        res.throughput_mbps = (static_cast<double>(res.bytes) * 8.0) / (res.duration_ms * 1000.0);
        res.throughput_pps = static_cast<double>(res.received) * 1000.0 / res.duration_ms;
    }
    return res;
}

} // namespace zion::ipc
