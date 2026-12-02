/**
 * @file logger.hpp
 * @brief Small thread-safe logger: text or JSON lines, stderr/file/syslog sinks.
 * @author sandesh ghimire
 * @copyright (C) Soccentric LLC
 *
 * When stderr is the journal (JOURNAL_STREAM set) lines carry a "<N>" syslog priority
 * prefix so journald records the right severity without linking libsystemd.
 */
#ifndef ZION_APU_LOGGER_HPP
#define ZION_APU_LOGGER_HPP

#include <cstdarg>
#include <cstdio>
#include <functional>
#include <mutex>
#include <string>
#include <vector>

namespace zion::apu
{

enum class LogLevel { Debug = 0, Info = 1, Warn = 2, Error = 3, Fatal = 4 };

enum class LogFormat { Text, Json };
enum class LogSink { Stderr, Syslog, File };

const char* to_string(LogLevel l) noexcept;
/** Parse "debug|info|warn|error|fatal" (case-insensitive). Returns false on unknown input. */
bool parse_level(const std::string& s, LogLevel& out) noexcept;

class Logger
{
  public:
    struct Options {
        LogLevel level = LogLevel::Info;
        LogFormat format = LogFormat::Text;
        LogSink sink = LogSink::Stderr;
        std::string file; ///< used when sink == File
        std::string ident = "zion-apud";
        bool timestamps = true;
    };

    Logger();
    explicit Logger(Options o);
    ~Logger();
    Logger(const Logger&) = delete;
    Logger& operator=(const Logger&) = delete;

    void configure(const Options& o);
    LogLevel level() const noexcept { return opt_.level; }
    void set_level(LogLevel l) noexcept { opt_.level = l; }
    bool enabled(LogLevel l) const noexcept { return l >= opt_.level; }

    void log(LogLevel l, const std::string& msg);
    void logf(LogLevel l, const char* fmt, ...) __attribute__((format(printf, 3, 4)));

    /** Test hook: also deliver every emitted line to @p fn (after filtering). */
    void set_tap(std::function<void(LogLevel, const std::string&)> fn);

    /** Process-wide logger used by components that are not handed one explicitly. */
    static Logger& global();

  private:
    void open_sink();
    void close_sink();
    std::string render(LogLevel l, const std::string& msg) const;

    Options opt_;
    std::mutex mu_;
    std::FILE* fp_ = nullptr;
    bool syslog_open_ = false;
    bool journal_ = false;
    std::function<void(LogLevel, const std::string&)> tap_;
};

#define ZLOG_DEBUG(lg, ...)                                                                                            \
    do {                                                                                                               \
        if ((lg).enabled(::zion::apu::LogLevel::Debug))                                                                \
            (lg).logf(::zion::apu::LogLevel::Debug, __VA_ARGS__);                                                      \
    } while (0)
#define ZLOG_INFO(lg, ...)                                                                                             \
    do {                                                                                                               \
        if ((lg).enabled(::zion::apu::LogLevel::Info))                                                                 \
            (lg).logf(::zion::apu::LogLevel::Info, __VA_ARGS__);                                                       \
    } while (0)
#define ZLOG_WARN(lg, ...)                                                                                             \
    do {                                                                                                               \
        if ((lg).enabled(::zion::apu::LogLevel::Warn))                                                                 \
            (lg).logf(::zion::apu::LogLevel::Warn, __VA_ARGS__);                                                       \
    } while (0)
#define ZLOG_ERROR(lg, ...)                                                                                            \
    do {                                                                                                               \
        if ((lg).enabled(::zion::apu::LogLevel::Error))                                                                \
            (lg).logf(::zion::apu::LogLevel::Error, __VA_ARGS__);                                                      \
    } while (0)

/** Escape a string for inclusion in a JSON string literal (no surrounding quotes). */
std::string json_escape(const std::string& s);

} // namespace zion::apu

#endif // ZION_APU_LOGGER_HPP
