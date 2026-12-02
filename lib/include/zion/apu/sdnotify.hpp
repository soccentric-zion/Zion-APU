/**
 * @file sdnotify.hpp
 * @brief Minimal sd_notify(3) client (no libsystemd dependency).
 * @author sandesh ghimire
 * @copyright (C) Soccentric LLC
 */
#ifndef ZION_APU_SDNOTIFY_HPP
#define ZION_APU_SDNOTIFY_HPP

#include <cstdint>
#include <string>

namespace zion::apu
{

/** Send a state string ("READY=1", "WATCHDOG=1", "STATUS=...") to $NOTIFY_SOCKET. False if not under systemd. */
bool sd_notify(const std::string& state, const char* socket_override = nullptr);
/** Watchdog interval in ms from $WATCHDOG_USEC (0 = disabled). Half of it is the recommended ping period. */
std::uint32_t sd_watchdog_ms();

} // namespace zion::apu

#endif // ZION_APU_SDNOTIFY_HPP
