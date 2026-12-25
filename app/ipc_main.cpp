/**
 * @file ipc_main.cpp
 * @brief zion-ipc: one CLI for list/info/send/ping/stream/bench/stress/all IPC methods.
 * @author sandesh ghimire
 * @copyright (C) SOCCENTRIC LLC
 */
#include <getopt.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

#include "zion/apu/ipc/client.hpp"
#include "zion/apu/zp_proto.h"

using namespace zion::ipc;

namespace
{

void usage(const char* a0)
{
    std::fprintf(stderr,
                 "usage: %s [options] <list|info METHOD|send|ping|stream|bench|stress|all> [METHOD]\n\n"
                 "commands:\n"
                 "  list                 all 12 methods, availability and reason\n"
                 "  info METHOD          capabilities/availability for one method\n"
                 "  send|ping|stream|bench|stress [METHOD]\n"
                 "  all                  run all methods and print a comparison table\n\n"
                 "options:\n"
                 "  --method NAME|ID     method (default rpmsg; optional positional for run commands)\n"
                 "  --size N             payload bytes (default 32)\n"
                 "  --count N            frames/messages (default 10; send=1)\n"
                 "  --rate N             packets/s pacing (0 = unthrottled)\n"
                 "  --timeout MS         per operation timeout (default 2000)\n"
                 "  --direction D        apu2rpu | rpu2apu | both  (default apu2rpu)\n"
                 "  --output FMT         table | csv | json  (default table)\n"
                 "  --transport T        sim | rpmsg  (default sim)\n"
                 "  --bind PATH --peer PATH                 sim control sockets\n"
                 "  --shm-dir DIR                           sim shared-memory directory\n"
                 "  --rpmsg-ctrl NODE --rpmsg-dev NODE --rpmsg-name NAME --rpmsg-src N --rpmsg-dst N\n"
                 "  --ddr-map SPEC --ocm-map SPEC --tcm-map SPEC --ipi-msg-map SPEC --libmetal-map SPEC\n"
                 "      SPEC = file:PATH or mem:0xADDR:0xSIZE\n"
                 "  --ipi-dev DEV --ipi-bind PATH --ipi-peer PATH\n"
                 "  --help\n",
                 a0);
}

std::string json_esc(const std::string& s)
{
    std::string o;
    for (char c : s) {
        if (c == '"' || c == '\\') {
            o += '\\';
            o += c;
        } else if (c == '\n')
            o += "\\n";
        else
            o += c;
    }
    return o;
}

bool parse_u32(const char* s, std::uint32_t& out)
{
    if (!s || !*s)
        return false;
    char* end = nullptr;
    errno = 0;
    unsigned long long v = std::strtoull(s, &end, 0);
    if (errno || !end || *end)
        return false;
    out = static_cast<std::uint32_t>(v);
    return true;
}

std::uint32_t method_from_name(const std::string& s)
{
    for (std::uint32_t id : all_method_ids()) {
        if (s == zp_method_name(id))
            return id;
    }
    std::uint32_t v = 0;
    if (parse_u32(s.c_str(), v) && v >= 1 && v <= ZP_METHOD_COUNT)
        return v;
    if (s == "ipi")
        return ZP_METHOD_IPI_IRQ;
    if (s == "mailbox")
        return ZP_METHOD_AXI_MAILBOX;
    if (s == "fifo")
        return ZP_METHOD_AXIS_FIFO;
    if (s == "dma")
        return ZP_METHOD_AXI_DMA;
    return 0;
}

const char* flags_str(std::uint32_t f)
{
    if (f & ZP_FLAG_IRQ)
        return "irq";
    if (f & ZP_FLAG_DOORBELL)
        return "polled+doorbell";
    if (f & ZP_FLAG_POLLED)
        return "polled";
    return "-";
}

const char* dir_str(std::uint32_t d)
{
    switch (d) {
    case ZP_DIR_APU2RPU:
        return "apu2rpu";
    case ZP_DIR_RPU2APU:
        return "rpu2apu";
    case ZP_DIR_BOTH:
        return "both";
    default:
        return "?";
    }
}

void print_list(const std::string& fmt, const std::vector<std::pair<std::uint32_t, IpcCaps>>& v)
{
    if (fmt == "json") {
        std::cout << "[";
        for (std::size_t i = 0; i < v.size(); ++i) {
            const auto& [id, c] = v[i];
            if (i)
                std::cout << ",";
            std::cout << "{\"method\":" << id << ",\"name\":\"" << zp_method_name(id)
                      << "\",\"available\":" << (c.available ? "true" : "false") << ",\"max_payload\":" << c.max_payload
                      << ",\"flags\":\"" << flags_str(c.flags) << "\",\"reason\":\"" << json_esc(c.reason) << "\"}";
        }
        std::cout << "]\n";
    } else if (fmt == "csv") {
        std::cout << "id,method,available,max_payload,flags,reason\n";
        for (const auto& [id, c] : v) {
            std::cout << id << "," << zp_method_name(id) << "," << (c.available ? "yes" : "no") << "," << c.max_payload
                      << "," << flags_str(c.flags) << ",\"" << c.reason << "\"\n";
        }
    } else {
        std::printf("%-3s %-12s %-9s %-8s %-15s %s\n", "ID", "METHOD", "STATUS", "MAX", "MODE", "REASON");
        for (const auto& [id, c] : v) {
            std::printf("%-3u %-12s %-9s %-8u %-15s %s\n", id, zp_method_name(id),
                        c.available ? "available" : "unavailable", c.max_payload, flags_str(c.flags), c.reason.c_str());
        }
    }
}

void print_result(const std::string& fmt, const RunResult& r)
{
    if (fmt == "json") {
        std::cout << "{\"method\":" << r.method << ",\"name\":\"" << r.name
                  << "\",\"available\":" << (r.available ? "true" : "false") << ",\"ok\":" << (r.ok ? "true" : "false")
                  << ",\"reason\":\"" << json_esc(r.reason) << "\",\"error\":\"" << json_esc(r.error)
                  << "\",\"direction\":\"" << dir_str(r.direction) << "\",\"sent\":" << r.sent
                  << ",\"received\":" << r.received << ",\"lost\":" << r.lost << ",\"corrupted\":" << r.corrupted
                  << ",\"timeouts\":" << r.timeouts << ",\"bytes\":" << r.bytes << ",\"duration_ms\":" << r.duration_ms
                  << ",\"min_us\":" << r.min_us << ",\"avg_us\":" << r.avg_us << ",\"p99_us\":" << r.p99_us
                  << ",\"max_us\":" << r.max_us << ",\"throughput_mbps\":" << r.throughput_mbps
                  << ",\"throughput_pps\":" << r.throughput_pps << "}\n";
    } else if (fmt == "csv") {
        std::cout << r.method << "," << r.name << "," << (r.available ? "yes" : "no") << "," << (r.ok ? "ok" : "fail")
                  << ",\"" << r.reason << "\",\"" << r.error << "\"," << dir_str(r.direction) << "," << r.sent << ","
                  << r.received << "," << r.lost << "," << r.corrupted << "," << r.timeouts << "," << r.bytes << ","
                  << r.duration_ms << "," << r.min_us << "," << r.avg_us << "," << r.p99_us << "," << r.max_us << ","
                  << r.throughput_mbps << "," << r.throughput_pps << "\n";
    } else {
        std::printf("method: %s (%u)\n", r.name.c_str(), r.method);
        std::printf("status: %s%s%s\n", r.available ? "available" : "unavailable", r.ok ? ", ok" : ", failed",
                    r.reason.empty() ? "" : (", reason=" + r.reason).c_str());
        if (!r.error.empty())
            std::printf("error: %s\n", r.error.c_str());
        std::printf("direction: %s  sent: %u  received: %u  lost: %u  corrupted: %u  timeouts: %u\n",
                    dir_str(r.direction), r.sent, r.received, r.lost, r.corrupted, r.timeouts);
        std::printf("latency_us: min=%.2f avg=%.2f p99=%.2f max=%.2f\n", r.min_us, r.avg_us, r.p99_us, r.max_us);
        std::printf("throughput: %.3f Mbps  %.1f pps  duration_ms=%.3f  bytes=%llu\n", r.throughput_mbps,
                    r.throughput_pps, r.duration_ms, static_cast<unsigned long long>(r.bytes));
    }
}

void print_table(const std::string& fmt, const std::vector<RunResult>& rs)
{
    if (fmt == "json") {
        std::cout << "[";
        for (std::size_t i = 0; i < rs.size(); ++i) {
            if (i)
                std::cout << ",";
            const auto& r = rs[i];
            std::cout << "{\"method\":" << r.method << ",\"name\":\"" << r.name
                      << "\",\"available\":" << (r.available ? "true" : "false")
                      << ",\"ok\":" << (r.ok ? "true" : "false") << ",\"reason\":\"" << json_esc(r.reason)
                      << "\",\"error\":\"" << json_esc(r.error) << "\",\"min_us\":" << r.min_us
                      << ",\"avg_us\":" << r.avg_us << ",\"p99_us\":" << r.p99_us << ",\"max_us\":" << r.max_us
                      << ",\"throughput_mbps\":" << r.throughput_mbps << ",\"throughput_pps\":" << r.throughput_pps
                      << ",\"lost\":" << r.lost << ",\"corrupted\":" << r.corrupted << ",\"timeouts\":" << r.timeouts
                      << "}";
        }
        std::cout << "]\n";
        return;
    }
    if (fmt == "csv") {
        std::cout << "method,available,ok,min_us,avg_us,p99_us,max_us,throughput_mbps,throughput_pps,lost,corrupted,"
                     "timeouts,reason,error\n";
        for (const auto& r : rs) {
            std::cout << r.name << "," << (r.available ? "yes" : "no") << "," << (r.ok ? "yes" : "no") << ","
                      << r.min_us << "," << r.avg_us << "," << r.p99_us << "," << r.max_us << "," << r.throughput_mbps
                      << "," << r.throughput_pps << "," << r.lost << "," << r.corrupted << "," << r.timeouts << ",\""
                      << r.reason << "\",\"" << r.error << "\"\n";
        }
        return;
    }
    std::printf("%-12s %-11s %-7s %10s %10s %10s %10s %10s %8s %8s %8s %s\n", "METHOD", "STATUS", "RESULT", "MIN_US",
                "AVG_US", "P99_US", "MAX_US", "MBPS", "LOST", "CORRUPT", "TIMEOUT", "REASON/ERROR");
    for (const auto& r : rs) {
        std::string note = r.reason;
        if (!r.ok && !r.error.empty())
            note = r.error;
        std::printf("%-12s %-11s %-7s %10.2f %10.2f %10.2f %10.2f %10.3f %8u %8u %8u %s\n", r.name.c_str(),
                    r.available ? "available" : "unavailable", r.ok ? "ok" : "fail", r.min_us, r.avg_us, r.p99_us,
                    r.max_us, r.throughput_mbps, r.lost, r.corrupted, r.timeouts, note.c_str());
    }
}

} // namespace

int main(int argc, char** argv)
{
    IpcOptions opt;
    RunOptions ro;
    std::string fmt = "table";
    std::string method_opt;
    bool count_set = false, size_set = false, timeout_set = false, dir_set = false;
    static const option opts[] = {{"method", required_argument, nullptr, 1000},
                                  {"size", required_argument, nullptr, 1001},
                                  {"count", required_argument, nullptr, 1002},
                                  {"rate", required_argument, nullptr, 1003},
                                  {"timeout", required_argument, nullptr, 1004},
                                  {"direction", required_argument, nullptr, 1005},
                                  {"output", required_argument, nullptr, 1006},
                                  {"format", required_argument, nullptr, 1006},
                                  {"transport", required_argument, nullptr, 1007},
                                  {"bind", required_argument, nullptr, 1008},
                                  {"peer", required_argument, nullptr, 1009},
                                  {"shm-dir", required_argument, nullptr, 1010},
                                  {"rpmsg-ctrl", required_argument, nullptr, 1011},
                                  {"rpmsg-dev", required_argument, nullptr, 1012},
                                  {"rpmsg-name", required_argument, nullptr, 1013},
                                  {"rpmsg-src", required_argument, nullptr, 1014},
                                  {"rpmsg-dst", required_argument, nullptr, 1015},
                                  {"ddr-map", required_argument, nullptr, 1016},
                                  {"ocm-map", required_argument, nullptr, 1017},
                                  {"tcm-map", required_argument, nullptr, 1018},
                                  {"ipi-msg-map", required_argument, nullptr, 1019},
                                  {"libmetal-map", required_argument, nullptr, 1020},
                                  {"ipi-dev", required_argument, nullptr, 1021},
                                  {"ipi-bind", required_argument, nullptr, 1022},
                                  {"ipi-peer", required_argument, nullptr, 1023},
                                  {"help", no_argument, nullptr, 'h'},
                                  {nullptr, 0, nullptr, 0}};
    int c;
    while ((c = getopt_long(argc, argv, "h", opts, nullptr)) != -1) {
        switch (c) {
        case 1000:
            method_opt = optarg;
            break;
        case 1001:
            if (!parse_u32(optarg, ro.size)) {
                std::fprintf(stderr, "bad --size\n");
                return 2;
            }
            size_set = true;
            break;
        case 1002:
            if (!parse_u32(optarg, ro.count)) {
                std::fprintf(stderr, "bad --count\n");
                return 2;
            }
            count_set = true;
            break;
        case 1003:
            if (!parse_u32(optarg, ro.rate_pps)) {
                std::fprintf(stderr, "bad --rate\n");
                return 2;
            }
            break;
        case 1004:
            if (!parse_u32(optarg, ro.timeout_ms)) {
                std::fprintf(stderr, "bad --timeout\n");
                return 2;
            }
            timeout_set = true;
            break;
        case 1005: {
            std::string d = optarg;
            dir_set = true;
            if (d == "apu2rpu")
                ro.direction = ZP_DIR_APU2RPU;
            else if (d == "rpu2apu")
                ro.direction = ZP_DIR_RPU2APU;
            else if (d == "both")
                ro.direction = ZP_DIR_BOTH;
            else {
                std::fprintf(stderr, "bad --direction (apu2rpu|rpu2apu|both)\n");
                return 2;
            }
            break;
        }
        case 1006:
            fmt = optarg;
            if (fmt != "table" && fmt != "csv" && fmt != "json") {
                std::fprintf(stderr, "bad --output\n");
                return 2;
            }
            break;
        case 1007:
            opt.transport = optarg;
            break;
        case 1008:
            opt.sim_bind = optarg;
            break;
        case 1009:
            opt.sim_peer = optarg;
            break;
        case 1010:
            opt.shm_dir = optarg;
            break;
        case 1011:
            opt.rpmsg_ctrl = optarg;
            break;
        case 1012:
            opt.rpmsg_dev = optarg;
            break;
        case 1013:
            opt.rpmsg_name = optarg;
            break;
        case 1014:
            if (!parse_u32(optarg, opt.rpmsg_src)) {
                std::fprintf(stderr, "bad --rpmsg-src\n");
                return 2;
            }
            break;
        case 1015:
            if (!parse_u32(optarg, opt.rpmsg_dst)) {
                std::fprintf(stderr, "bad --rpmsg-dst\n");
                return 2;
            }
            break;
        case 1016:
            opt.ddr_map = optarg;
            break;
        case 1017:
            opt.ocm_map = optarg;
            break;
        case 1018:
            opt.tcm_map = optarg;
            break;
        case 1019:
            opt.ipi_msg_map = optarg;
            break;
        case 1020:
            opt.libmetal_map = optarg;
            break;
        case 1021:
            opt.ipi_dev = optarg;
            break;
        case 1022:
            opt.ipi_bind = optarg;
            break;
        case 1023:
            opt.ipi_peer = optarg;
            break;
        case 'h':
            usage(argv[0]);
            return 0;
        default:
            usage(argv[0]);
            return 2;
        }
    }
    if (optind >= argc) {
        usage(argv[0]);
        return 2;
    }
    const std::string cmd = argv[optind++];
    std::string method_arg = method_opt;
    if (optind < argc && method_arg.empty())
        method_arg = argv[optind++];

    IpcClient client(opt);
    if (cmd == "list") {
        print_list(fmt, client.list_methods());
        return 0;
    }
    if (cmd == "info") {
        if (method_arg.empty()) {
            std::fprintf(stderr, "info needs METHOD\n");
            return 2;
        }
        std::uint32_t id = method_from_name(method_arg);
        if (!id) {
            std::fprintf(stderr, "unknown method: %s\n", method_arg.c_str());
            return 2;
        }
        std::vector<std::pair<std::uint32_t, IpcCaps>> v{{id, client.method_caps(id)}};
        print_list(fmt, v);
        return 0;
    }
    bool is_all = (cmd == "all");
    std::uint32_t test = ZP_TEST_BENCH;
    if (cmd == "send")
        test = ZP_TEST_SEND;
    else if (cmd == "ping")
        test = ZP_TEST_PING;
    else if (cmd == "stream")
        test = ZP_TEST_STREAM;
    else if (cmd == "bench")
        test = ZP_TEST_BENCH;
    else if (cmd == "stress")
        test = ZP_TEST_STRESS;
    else if (!is_all) {
        std::fprintf(stderr, "unknown command: %s\n", cmd.c_str());
        usage(argv[0]);
        return 2;
    }
    ro.test = test;
    if (!method_arg.empty()) {
        ro.method = method_from_name(method_arg);
        if (!ro.method) {
            std::fprintf(stderr, "unknown method: %s\n", method_arg.c_str());
            return 2;
        }
    }
    if (!count_set)
        ro.count = (cmd == "send") ? 1u : (is_all ? 20u : 10u);
    if (!size_set)
        ro.size = 32u;
    if (!timeout_set)
        ro.timeout_ms = 2000u;
    if (!dir_set)
        ro.direction = ZP_DIR_APU2RPU;

    std::string err;
    if (!client.connect(err, ro.timeout_ms)) {
        std::fprintf(stderr, "zion-ipc: %s\n", err.c_str());
        return 1;
    }
    if (is_all) {
        std::vector<RunResult> rs;
        for (std::uint32_t id : all_method_ids()) {
            RunOptions r = ro;
            r.method = id;
            const IpcCaps cap = client.method_caps(id);
            if (!size_set && cap.available && cap.max_payload > 0u && r.size > cap.max_payload) {
                r.size = cap.max_payload;
            }
            rs.push_back(client.run(r));
        }
        print_table(fmt, rs);
        return 0;
    }
    if (method_arg.empty())
        ro.method = ZP_METHOD_RPMSG;
    RunResult r = client.run(ro);
    print_result(fmt, r);
    if (!r.available)
        return 4;
    return r.ok ? 0 : 3;
}
