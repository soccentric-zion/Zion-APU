/**
 * @file metrics.cpp
 * @brief Metrics renderers.
 * @author sandesh ghimire
 * @copyright (C) Soccentric LLC
 */
#include "zion/apu/metrics.hpp"

#include <cmath>
#include <cstdio>

namespace zion::apu
{

void Metrics::inc(const std::string& name, std::uint64_t by)
{
    std::lock_guard<std::mutex> lk(mu_);
    values_[name] += static_cast<double>(by);
}

void Metrics::set(const std::string& name, double value)
{
    std::lock_guard<std::mutex> lk(mu_);
    values_[name] = value;
}

void Metrics::describe(const std::string& name, const std::string& help, bool counter)
{
    std::lock_guard<std::mutex> lk(mu_);
    info_[name] = Info{help, counter};
    values_.emplace(name, 0.0);
}

double Metrics::get(const std::string& name) const
{
    std::lock_guard<std::mutex> lk(mu_);
    auto it = values_.find(name);
    return it == values_.end() ? 0.0 : it->second;
}

std::map<std::string, double> Metrics::snapshot() const
{
    std::lock_guard<std::mutex> lk(mu_);
    return values_;
}

static std::string num(double v)
{
    char b[48];
    if (std::floor(v) == v && std::fabs(v) < 1e15)
        std::snprintf(b, sizeof(b), "%.0f", v);
    else
        std::snprintf(b, sizeof(b), "%.6g", v);
    return b;
}

std::string Metrics::prometheus() const
{
    std::lock_guard<std::mutex> lk(mu_);
    std::string o;
    for (const auto& kv : values_) {
        const std::string full = "zion_apu_" + kv.first;
        auto it = info_.find(kv.first);
        if (it != info_.end()) {
            o += "# HELP " + full + " " + it->second.help + "\n";
            o += "# TYPE " + full + (it->second.counter ? " counter\n" : " gauge\n");
        }
        o += full + " " + num(kv.second) + "\n";
    }
    return o;
}

std::string Metrics::json() const
{
    std::lock_guard<std::mutex> lk(mu_);
    std::string o = "{";
    bool first = true;
    for (const auto& kv : values_) {
        if (!first)
            o += ",";
        first = false;
        o += "\"" + kv.first + "\":" + num(kv.second);
    }
    return o + "}";
}

} // namespace zion::apu
