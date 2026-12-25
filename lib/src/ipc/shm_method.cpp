#include "shm_method.hpp"

#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cerrno>
#include <cstring>

#include "plugin_helpers.hpp"

namespace zion::ipc
{

ShmMethod::ShmMethod(std::uint32_t id, std::string name, std::string spec, std::uint32_t max_payload,
                     std::uint32_t flags, std::string missing_reason, std::string peer_hint)
    : id_(id), name_(std::move(name)), spec_(std::move(spec)), max_payload_(max_payload), flags_(flags),
      missing_reason_(std::move(missing_reason)), peer_hint_(std::move(peer_hint))
{
}

ShmMethod::~ShmMethod()
{
    cleanup();
}

IpcCaps ShmMethod::capabilities() const
{
    IpcCaps c;
    if (spec_.empty()) {
        c.available = false;
        c.reason = missing_reason_.empty() ? "no shared-memory region configured" : missing_reason_;
        return c;
    }
    if (spec_.rfind("mem:", 0) == 0) {
        std::uint64_t base = 0, size = 0;
        std::string err;
        if (!parse_mem_spec(spec_, base, size, err)) {
            c.available = false;
            c.reason = err;
            return c;
        }
    } else if (spec_.rfind("file:", 0) != 0) {
        c.available = false;
        c.reason = "shared region must be file:PATH or mem:ADDR:SIZE";
        return c;
    }
    c.available = true;
    c.max_payload = max_payload_ > ZP_MAX_PAYLOAD ? ZP_MAX_PAYLOAD : max_payload_;
    c.flags = flags_;
    return c;
}

bool ShmMethod::open(std::string& err)
{
    close();
    if (!capabilities().available) {
        err = capabilities().reason;
        return false;
    }
    if (spec_.rfind("file:", 0) == 0) {
        is_file_ = true;
        file_path_ = spec_.substr(5);
        fd_ = ::open(file_path_.c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0666);
        if (fd_ < 0) {
            err = std::string("open ") + file_path_ + ": " + std::strerror(errno);
            close();
            return false;
        }
        struct stat st {
        };
        if (::fstat(fd_, &st) != 0) {
            err = std::string("fstat: ") + std::strerror(errno);
            close();
            return false;
        }
        if (static_cast<std::size_t>(st.st_size) < ZP_SHM_REGION_SIZE) {
            if (::ftruncate(fd_, static_cast<off_t>(ZP_SHM_REGION_SIZE)) != 0) {
                err = std::string("ftruncate: ") + std::strerror(errno);
                close();
                return false;
            }
        }
        map_size_ = ZP_SHM_REGION_SIZE;
        map_ = ::mmap(nullptr, map_size_, PROT_READ | PROT_WRITE, MAP_SHARED, fd_, 0);
    } else {
        std::uint64_t base = 0, size = 0;
        std::string perr;
        (void)parse_mem_spec(spec_, base, size, perr);
        is_file_ = false;
        fd_ = ::open("/dev/mem", O_RDWR | O_SYNC | O_CLOEXEC);
        if (fd_ < 0) {
            err = std::string("open /dev/mem: ") + std::strerror(errno) +
                  " (TODO verify non-cacheable APU mapping for shared memory)";
            close();
            return false;
        }
        map_size_ = ZP_SHM_REGION_SIZE;
        map_ = ::mmap(nullptr, map_size_, PROT_READ | PROT_WRITE, MAP_SHARED, fd_, static_cast<off_t>(base));
    }
    if (map_ == MAP_FAILED) {
        err = std::string("mmap shared region: ") + std::strerror(errno);
        map_ = nullptr;
        close();
        return false;
    }
    shm_ = static_cast<zp_shm_t*>(map_);
    if (shm_->magic != ZP_SHM_MAGIC || shm_->version != ZP_VERSION || shm_->method != id_) {
        err = "shared region for " + name_ + " is not initialised by the RPU" +
              (peer_hint_.empty() ? "" : " (" + peer_hint_ + ")");
        close();
        return false;
    }
    return true;
}

void ShmMethod::close() noexcept
{
    cleanup();
}

void ShmMethod::cleanup() noexcept
{
    if (map_ != nullptr && map_ != MAP_FAILED) {
        (void)::munmap(map_, map_size_);
    }
    map_ = nullptr;
    shm_ = nullptr;
    map_size_ = 0;
    if (fd_ >= 0) {
        ::close(fd_);
        fd_ = -1;
    }
}

int ShmMethod::send(const std::vector<std::uint8_t>& frame, std::string& err)
{
    if (shm_ == nullptr) {
        err = "method not open";
        return -1;
    }
    if (frame.empty() || frame.size() > ZP_SHM_FRAME_MAX) {
        err = "frame bounds";
        return -1;
    }
    if (zp_shm_push(shm_, 0, frame.data(), static_cast<std::uint32_t>(frame.size())) != 0) {
        err = "ring full";
        return -EAGAIN;
    }
    return 0;
}

int ShmMethod::receive(std::vector<std::uint8_t>& out, std::string& err)
{
    if (shm_ == nullptr) {
        err = "method not open";
        return -1;
    }
    std::uint8_t buf[ZP_SHM_FRAME_MAX];
    const int n = zp_shm_pop(shm_, 1, buf, sizeof(buf));
    if (n < 0) {
        err = "corrupt ring slot";
        return -1;
    }
    if (n == 0) {
        return 0;
    }
    out.assign(buf, buf + n);
    return 1;
}

} // namespace zion::ipc
