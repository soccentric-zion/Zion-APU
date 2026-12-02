/**
 * @file remoteproc.hpp
 * @brief Linux remoteproc sysfs control for the R5F core.
 * @author sandesh ghimire
 * @copyright (C) Soccentric LLC
 *
 * The sysfs root is injectable so unit tests run against a temp directory. Lifecycle
 * mutation is only ever invoked when [remoteproc] manage = true.
 */
#ifndef ZION_APU_REMOTEPROC_HPP
#define ZION_APU_REMOTEPROC_HPP

#include <string>

namespace zion::apu
{

/** Narrow interface so Failover can be tested with a fake. */
class IRemoteproc
{
  public:
    virtual ~IRemoteproc() = default;
    virtual bool exists() const = 0;
    /** "offline", "running", "suspended", "crashed", "detached", ... or "unknown". */
    virtual std::string state() const = 0;
    virtual std::string firmware() const = 0;
    virtual bool set_firmware(const std::string& name, std::string& err) = 0;
    virtual bool start(std::string& err) = 0;
    virtual bool stop(std::string& err) = 0;
};

class SysfsRemoteproc final : public IRemoteproc
{
  public:
    explicit SysfsRemoteproc(std::string path) : path_(std::move(path)) {}
    bool exists() const override;
    std::string state() const override;
    std::string firmware() const override;
    bool set_firmware(const std::string& name, std::string& err) override;
    bool start(std::string& err) override;
    bool stop(std::string& err) override;
    const std::string& path() const { return path_; }

  private:
    bool write_attr(const char* attr, const std::string& value, std::string& err);
    std::string read_attr(const char* attr) const;
    std::string path_;
};

} // namespace zion::apu

#endif // ZION_APU_REMOTEPROC_HPP
