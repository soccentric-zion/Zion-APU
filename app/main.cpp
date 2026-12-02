/**
 * @file main.cpp
 * @brief zion-apud: APU-side daemon for the Zion RPMsg/FlatBuffers link.
 * @author sandesh ghimire
 * @copyright (C) Soccentric LLC
 */
#include <getopt.h>
#include <signal.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>

#include "zion/apu/daemon.hpp"

using namespace zion::apu;

namespace
{

Daemon* g_daemon = nullptr;

void on_signal(int sig)
{
    if (g_daemon == nullptr)
        return;
    switch (sig) {
    case SIGHUP:
        g_daemon->request_reload();
        break;
    case SIGUSR1:
        g_daemon->request_dump();
        break;
    default:
        g_daemon->request_stop();
        break;
    }
}

void usage(const char* a0)
{
    std::fprintf(stderr,
                 "zion-apud %s - Zion APU <-> RPU link daemon\n\n"
                 "usage: %s [options]\n"
                 "  -c, --config PATH     configuration file (default /etc/zion/zion-apud.conf)\n"
                 "      --check-config    validate the configuration and exit\n"
                 "      --print-config    print the effective configuration and exit\n"
                 "  -v, --verbose         debug logging (overrides general.log_level)\n"
                 "      --log-format F    text | json\n"
                 "      --transport T     rpmsg | sim (overrides link.transport)\n"
                 "      --sim-bind PATH   sim transport: our socket\n"
                 "      --sim-peer PATH   sim transport: the RPU simulator's socket\n"
                 "      --control PATH    control socket path\n"
                 "  -V, --version         print version and exit\n"
                 "  -h, --help\n\n"
                 "signals: SIGTERM/SIGINT stop, SIGHUP reload, SIGUSR1 dump status to the log\n",
                 kVersion, a0);
}

} // namespace

int main(int argc, char** argv)
{
    static const option opts[] = {
        {"config", required_argument, nullptr, 'c'},   {"check-config", no_argument, nullptr, 1},
        {"print-config", no_argument, nullptr, 2},     {"verbose", no_argument, nullptr, 'v'},
        {"log-format", required_argument, nullptr, 3}, {"transport", required_argument, nullptr, 4},
        {"sim-bind", required_argument, nullptr, 5},   {"sim-peer", required_argument, nullptr, 6},
        {"control", required_argument, nullptr, 7},    {"version", no_argument, nullptr, 'V'},
        {"help", no_argument, nullptr, 'h'},           {nullptr, 0, nullptr, 0}};
    std::string cfg_path = "/etc/zion/zion-apud.conf";
    bool cfg_explicit = false, check = false, print = false, verbose = false;
    std::string log_format, transport, sim_bind, sim_peer, control;
    int c;
    while ((c = getopt_long(argc, argv, "c:vVh", opts, nullptr)) != -1) {
        switch (c) {
        case 'c':
            cfg_path = optarg;
            cfg_explicit = true;
            break;
        case 1:
            check = true;
            break;
        case 2:
            print = true;
            break;
        case 'v':
            verbose = true;
            break;
        case 3:
            log_format = optarg;
            break;
        case 4:
            transport = optarg;
            break;
        case 5:
            sim_bind = optarg;
            break;
        case 6:
            sim_peer = optarg;
            break;
        case 7:
            control = optarg;
            break;
        case 'V':
            std::printf("zion-apud %s (%s)\n", kVersion, ZION_APU_BUILD_ID);
            return 0;
        case 'h':
            usage(argv[0]);
            return 0;
        default:
            usage(argv[0]);
            return 2;
        }
    }

    ConfigResult cr = load_config(cfg_path, cfg_explicit);
    Config& cfg = cr.config;
    if (verbose)
        cfg.log_level = LogLevel::Debug;
    if (log_format == "json")
        cfg.log_format = LogFormat::Json;
    else if (log_format == "text")
        cfg.log_format = LogFormat::Text;
    else if (!log_format.empty()) {
        std::fprintf(stderr, "bad --log-format\n");
        return 2;
    }
    if (transport == "rpmsg")
        cfg.transport = TransportKind::Rpmsg;
    else if (transport == "sim")
        cfg.transport = TransportKind::Sim;
    else if (!transport.empty()) {
        std::fprintf(stderr, "bad --transport\n");
        return 2;
    }
    if (!sim_bind.empty())
        cfg.sim_bind = sim_bind;
    if (!sim_peer.empty())
        cfg.sim_peer = sim_peer;
    if (!control.empty())
        cfg.control_socket = control;
    // overrides may fix or break validity: validate the final result
    cr.errors.clear();
    validate_config(cr);

    Logger::Options lo;
    lo.level = cfg.log_level;
    lo.format = cfg.log_format;
    lo.sink = cfg.log_sink;
    lo.file = cfg.log_file;
    Logger log(lo);

    for (const auto& w : cr.warnings)
        ZLOG_WARN(log, "config: %s", w.c_str());
    for (const auto& e : cr.errors)
        ZLOG_ERROR(log, "config: %s", e.c_str());
    if (!cr.ok())
        return 78; // EX_CONFIG
    if (print) {
        std::fputs(dump_config(cfg).c_str(), stdout);
        return 0;
    }
    if (check) {
        std::puts("configuration OK");
        return 0;
    }

    Daemon::Deps deps;
    deps.config_path = cfg_explicit || cr.warnings.empty() ? cfg_path : "";
    Daemon d(cfg, log, std::move(deps));
    g_daemon = &d;

    struct sigaction sa {
    };
    sa.sa_handler = on_signal;
    sigemptyset(&sa.sa_mask);
    for (int s : {SIGTERM, SIGINT, SIGHUP, SIGUSR1})
        sigaction(s, &sa, nullptr);
    signal(SIGPIPE, SIG_IGN);

    std::string err;
    if (!d.start(err)) {
        ZLOG_ERROR(log, "startup failed: %s", err.c_str());
        return 1;
    }
    const int rc = d.run();
    d.shutdown();
    g_daemon = nullptr;
    return rc;
}
