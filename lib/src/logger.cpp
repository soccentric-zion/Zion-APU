/**
 * @file logger.cpp
 * @brief Logger implementation.
 * @author sandesh ghimire
 * @copyright (C) Soccentric LLC
 */
#include "zion/apu/logger.hpp"

#include <syslog.h>
#include <unistd.h>

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <ctime>

namespace zion::apu
{

const char* to_string(LogLevel l) noexcept
{
    switch (l) {
    case LogLevel::Debug:
        return "DEBUG";
    case LogLevel::Info:
        return "INFO";
    case LogLevel::Warn:
        return "WARN";
    case LogLevel::Error:
        return "ERROR";
    case LogLevel::Fatal:
        return "FATAL";
    }
    return "?";
}

bool parse_level(const std::string& s, LogLevel& out) noexcept
{
    std::string v(s);
    std::transform(v.begin(), v.end(), v.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (v == "debug")
        out = LogLevel::Debug;
    else if (v == "info")
        out = LogLevel::Info;
    else if (v == "warn" || v == "warning")
        out = LogLevel::Warn;
    else if (v == "error")
        out = LogLevel::Error;
    else if (v == "fatal")
        out = LogLevel::Fatal;
    else
        return false;
    return true;
}

std::string json_escape(const std::string& s)
{
    std::string o;
    o.reserve(s.size() + 8);
    for (char ch : s) {
        const auto c = static_cast<unsigned char>(ch);
        switch (c) {
        case '"':
            o += "\\\"";
            break;
        case '\\':
            o += "\\\\";
            break;
        case '\n':
            o += "\\n";
            break;
        case '\r':
            o += "\\r";
            break;
        case '\t':
            o += "\\t";
            break;
        default:
            if (c < 0x20) {
                char b[8];
                std::snprintf(b, sizeof(b), "\\u%04x", c);
                o += b;
            } else {
                o += static_cast<char>(c);
            }
        }
    }
    return o;
}

static int syslog_prio(LogLevel l)
{
    switch (l) {
    case LogLevel::Debug:
        return LOG_DEBUG;
    case LogLevel::Info:
        return LOG_INFO;
    case LogLevel::Warn:
        return LOG_WARNING;
    case LogLevel::Error:
        return LOG_ERR;
    case LogLevel::Fatal:
        return LOG_CRIT;
    }
    return LOG_INFO;
}

Logger::Logger()
{
    open_sink();
}
Logger::Logger(Options o) : opt_(std::move(o))
{
    open_sink();
}
Logger::~Logger()
{
    close_sink();
}

Logger& Logger::global()
{
    static Logger g;
    return g;
}

void Logger::configure(const Options& o)
{
    std::lock_guard<std::mutex> lk(mu_);
    close_sink();
    opt_ = o;
    open_sink();
}

void Logger::set_tap(std::function<void(LogLevel, const std::string&)> fn)
{
    std::lock_guard<std::mutex> lk(mu_);
    tap_ = std::move(fn);
}

void Logger::open_sink()
{
    journal_ = std::getenv("JOURNAL_STREAM") != nullptr;
    if (opt_.sink == LogSink::Syslog) {
        openlog(opt_.ident.c_str(), LOG_PID, LOG_DAEMON);
        syslog_open_ = true;
    } else if (opt_.sink == LogSink::File && !opt_.file.empty()) {
        fp_ = std::fopen(opt_.file.c_str(), "a");
        if (fp_ == nullptr) {
            std::fprintf(stderr, "zion-apud: cannot open log file %s, using stderr\n", opt_.file.c_str());
        }
    }
}

void Logger::close_sink()
{
    if (fp_ != nullptr) {
        std::fclose(fp_);
        fp_ = nullptr;
    }
    if (syslog_open_) {
        closelog();
        syslog_open_ = false;
    }
}

std::string Logger::render(LogLevel l, const std::string& msg) const
{
    char ts[40] = "";
    if (opt_.timestamps) {
        timespec t{};
        clock_gettime(CLOCK_REALTIME, &t);
        tm tmv{};
        gmtime_r(&t.tv_sec, &tmv);
        char base[24];
        std::strftime(base, sizeof(base), "%Y-%m-%dT%H:%M:%S", &tmv);
        std::snprintf(ts, sizeof(ts), "%s.%03ldZ", base, t.tv_nsec / 1000000L);
    }
    if (opt_.format == LogFormat::Json) {
        std::string o = "{";
        if (opt_.timestamps)
            o += "\"ts\":\"" + std::string(ts) + "\",";
        o += "\"level\":\"" + std::string(to_string(l)) + "\",\"ident\":\"" + json_escape(opt_.ident) +
             "\",\"msg\":\"" + json_escape(msg) + "\"}";
        return o;
    }
    std::string o;
    if (opt_.timestamps)
        o += std::string(ts) + " ";
    o += std::string(to_string(l)) + " " + msg;
    return o;
}

void Logger::log(LogLevel l, const std::string& msg)
{
    if (!enabled(l))
        return;
    std::lock_guard<std::mutex> lk(mu_);
    if (tap_)
        tap_(l, msg);
    if (opt_.sink == LogSink::Syslog && syslog_open_) {
        syslog(syslog_prio(l), "%s", msg.c_str());
        return;
    }
    std::FILE* out = (opt_.sink == LogSink::File && fp_ != nullptr) ? fp_ : stderr;
    std::string line = render(l, msg);
    if (out == stderr && journal_ && opt_.format == LogFormat::Text) {
        std::fprintf(out, "<%d>%s\n", syslog_prio(l), line.c_str());
    } else {
        std::fprintf(out, "%s\n", line.c_str());
    }
    std::fflush(out);
}

void Logger::logf(LogLevel l, const char* fmt, ...)
{
    if (!enabled(l))
        return;
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    log(l, buf);
}

} // namespace zion::apu
