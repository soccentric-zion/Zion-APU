/**
 * @file ctl.cpp
 * @brief zion-apuctl: command line client for zion-apud's control socket.
 * @author sandesh ghimire
 * @copyright (C) Soccentric LLC
 */
#include <getopt.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#include <cctype>
#include <cerrno>
#include <cstdlib>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace
{

void usage(const char* a0)
{
    std::fprintf(stderr,
                 "usage: %s [-s SOCKET] [-t SECONDS] [--raw] <command> [args]\n\n"
                 "commands:\n"
                 "  ping | version | status | rpu-status | metrics | metrics-json\n"
                 "  set-output MASK VALUE          drive RPU output pins (hex or decimal)\n"
                 "  set-config [hb_ms=N] [miss=N] [io_us=N] [report_ms=N]\n"
                 "  log-level debug|info|warn|error\n"
                 "  reload                         re-read the configuration file\n"
                 "  restart-rpu | shutdown-rpu     (only when [remoteproc] manage = true)\n"
                 "  watch                          repeat 'status' once a second\n"
                 "default socket: /run/zion-apud/control.sock\n",
                 a0);
}

// ---- tiny JSON flattener: prints "a.b.c: value" lines ----------------------------------------

struct Scan {
    const std::string& s;
    std::size_t i = 0;
    void ws()
    {
        while (i < s.size() && std::isspace(static_cast<unsigned char>(s[i])))
            ++i;
    }
};

std::string parse_string(Scan& sc)
{
    std::string out;
    ++sc.i; // opening quote
    while (sc.i < sc.s.size() && sc.s[sc.i] != '"') {
        char ch = sc.s[sc.i++];
        if (ch == '\\' && sc.i < sc.s.size()) {
            const char e = sc.s[sc.i++];
            switch (e) {
            case 'n':
                out += '\n';
                break;
            case 't':
                out += '\t';
                break;
            case 'r':
                out += '\r';
                break;
            case 'u': {
                if (sc.i + 4 <= sc.s.size()) {
                    out += static_cast<char>(std::strtol(sc.s.substr(sc.i, 4).c_str(), nullptr, 16));
                    sc.i += 4;
                }
                break;
            }
            default:
                out += e;
            }
        } else {
            out += ch;
        }
    }
    ++sc.i; // closing quote
    return out;
}

void flatten(Scan& sc, const std::string& prefix, std::vector<std::pair<std::string, std::string>>& out)
{
    sc.ws();
    if (sc.i >= sc.s.size())
        return;
    const char c = sc.s[sc.i];
    if (c == '{') {
        ++sc.i;
        for (;;) {
            sc.ws();
            if (sc.i >= sc.s.size() || sc.s[sc.i] == '}') {
                ++sc.i;
                return;
            }
            if (sc.s[sc.i] == ',') {
                ++sc.i;
                continue;
            }
            const std::string key = parse_string(sc);
            sc.ws();
            if (sc.i < sc.s.size() && sc.s[sc.i] == ':')
                ++sc.i;
            flatten(sc, prefix.empty() ? key : prefix + "." + key, out);
        }
    } else if (c == '[') {
        ++sc.i;
        int idx = 0;
        for (;;) {
            sc.ws();
            if (sc.i >= sc.s.size() || sc.s[sc.i] == ']') {
                ++sc.i;
                return;
            }
            if (sc.s[sc.i] == ',') {
                ++sc.i;
                continue;
            }
            flatten(sc, prefix + "[" + std::to_string(idx++) + "]", out);
        }
    } else if (c == '"') {
        out.emplace_back(prefix, parse_string(sc));
    } else {
        const std::size_t b = sc.i;
        while (sc.i < sc.s.size() && sc.s[sc.i] != ',' && sc.s[sc.i] != '}' && sc.s[sc.i] != ']')
            ++sc.i;
        out.emplace_back(prefix, sc.s.substr(b, sc.i - b));
    }
}

bool json_ok(const std::string& j)
{
    return j.find("\"ok\":true") != std::string::npos;
}

int roundtrip(const std::string& sock, const std::string& cmd, int timeout_s, std::string& resp)
{
    const int fd = ::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0) {
        std::perror("socket");
        return 1;
    }
    sockaddr_un a{};
    a.sun_family = AF_UNIX;
    if (sock.size() >= sizeof(a.sun_path)) {
        std::fprintf(stderr, "socket path too long\n");
        return 1;
    }
    std::memcpy(a.sun_path, sock.c_str(), sock.size());
    if (::connect(fd, reinterpret_cast<sockaddr*>(&a), sizeof(a)) != 0) {
        std::fprintf(stderr, "zion-apuctl: cannot connect to %s: %s (is zion-apud running?)\n", sock.c_str(),
                     std::strerror(errno));
        ::close(fd);
        return 1;
    }
    const std::string line = cmd + "\n";
    if (::write(fd, line.data(), line.size()) != static_cast<ssize_t>(line.size())) {
        std::perror("write");
        ::close(fd);
        return 1;
    }
    resp.clear();
    for (;;) {
        pollfd p{fd, POLLIN, 0};
        const int r = ::poll(&p, 1, timeout_s * 1000);
        if (r <= 0) {
            std::fprintf(stderr, "zion-apuctl: timed out\n");
            ::close(fd);
            return 1;
        }
        char buf[4096];
        const ssize_t n = ::read(fd, buf, sizeof(buf));
        if (n <= 0)
            break;
        resp.append(buf, static_cast<std::size_t>(n));
        if (resp.find('\n') != std::string::npos)
            break;
    }
    ::close(fd);
    while (!resp.empty() && (resp.back() == '\n' || resp.back() == '\r'))
        resp.pop_back();
    return resp.empty() ? 1 : 0;
}

void print_human(const std::string& cmd, const std::string& resp)
{
    Scan sc{resp};
    std::vector<std::pair<std::string, std::string>> kv;
    flatten(sc, "", kv);
    if (cmd == "metrics") {
        for (const auto& p : kv)
            if (p.first == "text") {
                std::fputs(p.second.c_str(), stdout);
                return;
            }
    }
    for (const auto& p : kv) {
        if (p.first == "ok")
            continue;
        std::printf("%-32s %s\n", p.first.c_str(), p.second.c_str());
    }
}

} // namespace

int main(int argc, char** argv)
{
    std::string sock = "/run/zion-apud/control.sock";
    int timeout_s = 5;
    bool raw = false;
    static const option opts[] = {{"socket", required_argument, nullptr, 's'},
                                  {"timeout", required_argument, nullptr, 't'},
                                  {"raw", no_argument, nullptr, 'r'},
                                  {"help", no_argument, nullptr, 'h'},
                                  {nullptr, 0, nullptr, 0}};
    int c;
    while ((c = getopt_long(argc, argv, "+s:t:rh", opts, nullptr)) != -1) {
        switch (c) {
        case 's':
            sock = optarg;
            break;
        case 't':
            timeout_s = std::atoi(optarg);
            break;
        case 'r':
            raw = true;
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
    std::string cmd = argv[optind++];
    for (int i = optind; i < argc; ++i) {
        cmd += ' ';
        cmd += argv[i];
    }

    if (cmd == "watch") {
        for (;;) {
            std::string r;
            if (roundtrip(sock, "status", timeout_s, r) != 0)
                return 1;
            std::printf("\033[2J\033[H");
            print_human("status", r);
            std::fflush(stdout);
            ::sleep(1);
        }
    }
    std::string resp;
    if (roundtrip(sock, cmd, timeout_s, resp) != 0)
        return 1;
    if (raw)
        std::puts(resp.c_str());
    else
        print_human(cmd.substr(0, cmd.find(' ')), resp);
    return json_ok(resp) ? 0 : 3;
}
