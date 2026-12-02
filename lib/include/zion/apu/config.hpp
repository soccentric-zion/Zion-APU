/**
 * @file config.hpp
 * @brief INI configuration for zion-apud with validation.
 * @author sandesh ghimire
 * @copyright (C) Soccentric LLC
 */
#ifndef ZION_APU_CONFIG_HPP
#define ZION_APU_CONFIG_HPP

#include <cstdint>
#include <map>
#include <string>
#include <vector>

#include "zion/apu/logger.hpp"

namespace zion::apu
{

enum class TransportKind { Rpmsg, Sim, Loopback };

struct Config {
    // [general]
    LogLevel log_level = LogLevel::Info;
    LogFormat log_format = LogFormat::Text;
    LogSink log_sink = LogSink::Stderr;
    std::string log_file;

    // [link]
    TransportKind transport = TransportKind::Rpmsg;
    std::string endpoint_name = "zion-link";
    std::string rpmsg_ctrl = "/dev/rpmsg_ctrl0";
    std::string rpmsg_dev;          ///< explicit /dev/rpmsgN; empty = discover by endpoint name
    std::uint32_t rpmsg_src = 1025; ///< fixed local RPMsg address: keeps the address the RPU learns stable across
                                    ///< daemon restarts (0xFFFFFFFF = kernel assigns)
    std::uint32_t rpmsg_dst = 1024; ///< RPU endpoint address (ZL_RPU_EPT_ADDR in Zion-RPU)
    std::string sim_bind = "/run/zion-apud/apu.sock";
    std::string sim_peer = "/run/zion-apud/rpu.sock";
    std::uint32_t heartbeat_period_ms = 1000;
    std::uint32_t miss_threshold = 3;
    bool log_peer_heartbeats = true; ///< print every received heartbeat at INFO
    std::uint32_t reconnect_ms = 2000;

    // [remoteproc]
    bool rproc_manage = false; ///< opt-in: start/stop/swap firmware (see Failover)
    std::string rproc_path = "/sys/class/remoteproc/remoteproc0";
    std::string fw_current = "zion-link-rpu.elf";
    std::string fw_previous = "zion-link-rpu.prev.elf";
    std::string fw_dir = "/lib/firmware";
    std::uint32_t boot_deadline_ms = 10000;
    std::uint32_t max_attempts = 3;
    std::uint32_t settle_ms = 500; ///< wait after stop before the next start

    // [control]
    bool control_enabled = true;
    std::string control_socket = "/run/zion-apud/control.sock";
    std::uint32_t control_mode = 0660;

    // [rpu]  initial values pushed to the RPU after the link comes up (0 = leave RPU defaults)
    std::uint32_t rpu_io_period_us = 0;
    std::uint32_t rpu_io_report_period_ms = 0;
};

struct ConfigResult {
    Config config;
    std::vector<std::string> errors;   ///< fatal: config must not be used
    std::vector<std::string> warnings; ///< unknown keys etc.
    bool ok() const noexcept { return errors.empty(); }
};

/** Parse INI text. Never throws; problems are reported in the result. */
ConfigResult parse_config(const std::string& text);
/** Read and parse a file. A missing file yields defaults plus a warning if @p required is false. */
ConfigResult load_config(const std::string& path, bool required);
/** Cross-field validation (ranges, paths). Appends to result.errors. */
void validate_config(ConfigResult& r);
/** Render the effective configuration (for `zion-apud --print-config`). */
std::string dump_config(const Config& c);

const char* to_string(TransportKind k) noexcept;

} // namespace zion::apu

#endif // ZION_APU_CONFIG_HPP
