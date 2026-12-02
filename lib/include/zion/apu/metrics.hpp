/**
 * @file metrics.hpp
 * @brief Counters/gauges with JSON and Prometheus text renderers.
 * @author sandesh ghimire
 * @copyright (C) Soccentric LLC
 */
#ifndef ZION_APU_METRICS_HPP
#define ZION_APU_METRICS_HPP

#include <cstdint>
#include <map>
#include <mutex>
#include <string>

namespace zion::apu
{

class Metrics
{
  public:
    void inc(const std::string& name, std::uint64_t by = 1);
    void set(const std::string& name, double value);
    void describe(const std::string& name, const std::string& help, bool counter);
    double get(const std::string& name) const;
    std::map<std::string, double> snapshot() const;

    /** Prometheus text exposition format, metric names prefixed with "zion_apu_". */
    std::string prometheus() const;
    /** Flat JSON object of all metrics. */
    std::string json() const;

  private:
    struct Info {
        std::string help;
        bool counter = false;
    };
    mutable std::mutex mu_;
    std::map<std::string, double> values_;
    std::map<std::string, Info> info_;
};

} // namespace zion::apu

#endif // ZION_APU_METRICS_HPP
