/**
 * @file config.cpp
 * @brief INI parser and validation.
 * @author sandesh ghimire
 * @copyright (C) Soccentric LLC
 */
#include "zion/apu/config.hpp"

#include <cerrno>
#include <cstdlib>
#include <fstream>
#include <sstream>

namespace zion::apu
{

namespace
{

std::string trim(const std::string& s)
{
    const char* ws = " \t\r\n";
    auto b = s.find_first_not_of(ws);
    if (b == std::string::npos)
        return "";
    auto e = s.find_last_not_of(ws);
    return s.substr(b, e - b + 1);
}

std::string unquote(const std::string& s)
{
    if (s.size() >= 2 && ((s.front() == '"' && s.back() == '"') || (s.front() == '\'' && s.back() == '\''))) {
        return s.substr(1, s.size() - 2);
    }
    return s;
}

bool to_u32(const std::string& v, std::uint32_t& out, int base = 0)
{
    if (v.empty())
        return false;
    errno = 0;
    char* end = nullptr;
    unsigned long long x = std::strtoull(v.c_str(), &end, base);
    if (errno != 0 || end == v.c_str() || *end != '\0' || x > 0xFFFFFFFFull)
        return false;
    out = static_cast<std::uint32_t>(x);
    return true;
}

bool to_bool(const std::string& v, bool& out)
{
    if (v == "true" || v == "yes" || v == "on" || v == "1") {
        out = true;
        return true;
    }
    if (v == "false" || v == "no" || v == "off" || v == "0") {
        out = false;
        return true;
    }
    return false;
}

} // namespace

const char* to_string(TransportKind k) noexcept
{
    switch (k) {
    case TransportKind::Rpmsg:
        return "rpmsg";
    case TransportKind::Sim:
        return "sim";
    case TransportKind::Loopback:
        return "loopback";
    }
    return "?";
}

ConfigResult parse_config(const std::string& text)
{
    ConfigResult r;
    Config& c = r.config;
    std::istringstream in(text);
    std::string line, section;
    int ln = 0;

    auto err = [&](const std::string& m) { r.errors.push_back("line " + std::to_string(ln) + ": " + m); };
    auto warn = [&](const std::string& m) { r.warnings.push_back("line " + std::to_string(ln) + ": " + m); };

    while (std::getline(in, line)) {
        ++ln;
        std::string t = trim(line);
        if (t.empty() || t[0] == '#' || t[0] == ';')
            continue;
        if (t.front() == '[') {
            if (t.back() != ']') {
                err("malformed section header");
                continue;
            }
            section = trim(t.substr(1, t.size() - 2));
            continue;
        }
        auto eq = t.find('=');
        if (eq == std::string::npos) {
            err("expected key = value");
            continue;
        }
        std::string key = trim(t.substr(0, eq));
        std::string val = trim(t.substr(eq + 1));
        // strip trailing inline comment when the value is unquoted
        if (!val.empty() && val.front() != '"' && val.front() != '\'') {
            auto h = val.find(" #");
            if (h != std::string::npos)
                val = trim(val.substr(0, h));
        }
        val = unquote(val);
        const std::string k = section + "." + key;
        std::uint32_t u = 0;
        bool b = false;

#define U32(name, field)                                                                                               \
    if (k == name) {                                                                                                   \
        if (!to_u32(val, u))                                                                                           \
            err(k + ": not a number: " + val);                                                                         \
        else                                                                                                           \
            c.field = u;                                                                                               \
        continue;                                                                                                      \
    }
#define BOOL(name, field)                                                                                              \
    if (k == name) {                                                                                                   \
        if (!to_bool(val, b))                                                                                          \
            err(k + ": not a boolean: " + val);                                                                        \
        else                                                                                                           \
            c.field = b;                                                                                               \
        continue;                                                                                                      \
    }
#define STR(name, field)                                                                                               \
    if (k == name) {                                                                                                   \
        c.field = val;                                                                                                 \
        continue;                                                                                                      \
    }

        if (k == "general.log_level") {
            if (!parse_level(val, c.log_level))
                err(k + ": unknown level: " + val);
            continue;
        }
        if (k == "general.log_format") {
            if (val == "text")
                c.log_format = LogFormat::Text;
            else if (val == "json")
                c.log_format = LogFormat::Json;
            else
                err(k + ": expected text|json");
            continue;
        }
        if (k == "general.log_sink") {
            if (val == "stderr")
                c.log_sink = LogSink::Stderr;
            else if (val == "syslog")
                c.log_sink = LogSink::Syslog;
            else if (val == "file")
                c.log_sink = LogSink::File;
            else
                err(k + ": expected stderr|syslog|file");
            continue;
        }
        STR("general.log_file", log_file)

        if (k == "link.transport") {
            if (val == "rpmsg")
                c.transport = TransportKind::Rpmsg;
            else if (val == "sim")
                c.transport = TransportKind::Sim;
            else if (val == "loopback")
                c.transport = TransportKind::Loopback;
            else
                err(k + ": expected rpmsg|sim|loopback");
            continue;
        }
        STR("link.endpoint_name", endpoint_name)
        STR("link.rpmsg_ctrl", rpmsg_ctrl)
        STR("link.rpmsg_dev", rpmsg_dev)
        U32("link.rpmsg_src", rpmsg_src)
        U32("link.rpmsg_dst", rpmsg_dst)
        STR("link.sim_bind", sim_bind)
        STR("link.sim_peer", sim_peer)
        U32("link.heartbeat_period_ms", heartbeat_period_ms)
        U32("link.miss_threshold", miss_threshold)
        BOOL("link.log_peer_heartbeats", log_peer_heartbeats)
        U32("link.reconnect_ms", reconnect_ms)

        BOOL("remoteproc.manage", rproc_manage)
        STR("remoteproc.path", rproc_path)
        STR("remoteproc.firmware_dir", fw_dir)
        STR("remoteproc.firmware_current", fw_current)
        STR("remoteproc.firmware_previous", fw_previous)
        U32("remoteproc.boot_deadline_ms", boot_deadline_ms)
        U32("remoteproc.max_attempts", max_attempts)
        U32("remoteproc.settle_ms", settle_ms)

        BOOL("control.enabled", control_enabled)
        STR("control.socket", control_socket)
        if (k == "control.mode") {
            if (!to_u32(val, u, 8))
                err(k + ": expected octal mode");
            else
                c.control_mode = u;
            continue;
        }

        U32("rpu.io_period_us", rpu_io_period_us)
        U32("rpu.io_report_period_ms", rpu_io_report_period_ms)

#undef U32
#undef BOOL
#undef STR
        warn("unknown key " + k);
    }
    validate_config(r);
    return r;
}

void validate_config(ConfigResult& r)
{
    const Config& c = r.config;
    auto bad = [&](const std::string& m) { r.errors.push_back(m); };
    if (c.heartbeat_period_ms < 100 || c.heartbeat_period_ms > 60000)
        bad("link.heartbeat_period_ms must be 100..60000");
    if (c.miss_threshold < 2 || c.miss_threshold > 20)
        bad("link.miss_threshold must be 2..20");
    if (c.endpoint_name.empty() || c.endpoint_name.size() > 31)
        bad("link.endpoint_name must be 1..31 characters");
    if (c.reconnect_ms < 100)
        bad("link.reconnect_ms must be >= 100");
    if (c.transport == TransportKind::Sim && (c.sim_bind.empty() || c.sim_peer.empty()))
        bad("link.sim_bind and link.sim_peer are required for the sim transport");
    if (c.log_sink == LogSink::File && c.log_file.empty())
        bad("general.log_file required when log_sink = file");
    if (c.rproc_manage) {
        if (c.fw_current.empty())
            bad("remoteproc.firmware_current required when remoteproc.manage = true");
        if (c.boot_deadline_ms < 1000)
            bad("remoteproc.boot_deadline_ms must be >= 1000");
        if (c.max_attempts < 1 || c.max_attempts > 10)
            bad("remoteproc.max_attempts must be 1..10");
    }
    if (c.fw_current.find('/') != std::string::npos || c.fw_previous.find('/') != std::string::npos)
        bad("remoteproc.firmware_current/previous are file names inside firmware_dir, not paths");
    if (c.rpu_io_period_us != 0 && (c.rpu_io_period_us < 100 || c.rpu_io_period_us > 100000))
        bad("rpu.io_period_us must be 0 or 100..100000");
    if (c.rpu_io_report_period_ms != 0 && (c.rpu_io_report_period_ms < 10 || c.rpu_io_report_period_ms > 10000))
        bad("rpu.io_report_period_ms must be 0 or 10..10000");
}

ConfigResult load_config(const std::string& path, bool required)
{
    std::ifstream f(path);
    if (!f) {
        ConfigResult r;
        if (required) {
            r.errors.push_back("cannot read config file " + path);
        } else {
            r.warnings.push_back("no config file at " + path + ", using defaults");
            validate_config(r);
        }
        return r;
    }
    std::stringstream ss;
    ss << f.rdbuf();
    return parse_config(ss.str());
}

std::string dump_config(const Config& c)
{
    std::ostringstream o;
    o << "[general]\nlog_level = " << to_string(c.log_level)
      << "\nlog_format = " << (c.log_format == LogFormat::Json ? "json" : "text") << "\nlog_sink = "
      << (c.log_sink == LogSink::Syslog ? "syslog"
          : c.log_sink == LogSink::File ? "file"
                                        : "stderr")
      << "\nlog_file = " << c.log_file << "\n\n[link]\ntransport = " << to_string(c.transport)
      << "\nendpoint_name = " << c.endpoint_name << "\nrpmsg_ctrl = " << c.rpmsg_ctrl << "\nrpmsg_dev = " << c.rpmsg_dev
      << "\nrpmsg_src = " << c.rpmsg_src << "\nrpmsg_dst = " << c.rpmsg_dst << "\nsim_bind = " << c.sim_bind
      << "\nsim_peer = " << c.sim_peer << "\nheartbeat_period_ms = " << c.heartbeat_period_ms
      << "\nmiss_threshold = " << c.miss_threshold
      << "\nlog_peer_heartbeats = " << (c.log_peer_heartbeats ? "true" : "false")
      << "\nreconnect_ms = " << c.reconnect_ms << "\n\n[remoteproc]\nmanage = " << (c.rproc_manage ? "true" : "false")
      << "\npath = " << c.rproc_path << "\nfirmware_dir = " << c.fw_dir << "\nfirmware_current = " << c.fw_current
      << "\nfirmware_previous = " << c.fw_previous << "\nboot_deadline_ms = " << c.boot_deadline_ms
      << "\nmax_attempts = " << c.max_attempts << "\nsettle_ms = " << c.settle_ms
      << "\n\n[control]\nenabled = " << (c.control_enabled ? "true" : "false") << "\nsocket = " << c.control_socket
      << "\nmode = " << std::oct << c.control_mode << std::dec << "\n\n[rpu]\nio_period_us = " << c.rpu_io_period_us
      << "\nio_report_period_ms = " << c.rpu_io_report_period_ms << "\n";
    return o.str();
}

} // namespace zion::apu
