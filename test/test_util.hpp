/**
 * @file test_util.hpp
 * @brief Shared helpers for the zion-apu tests.
 * @author sandesh ghimire
 * @copyright (C) Soccentric LLC
 */
#ifndef ZION_APU_TEST_UTIL_HPP
#define ZION_APU_TEST_UTIL_HPP

#include <unistd.h>

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>

namespace zion::apu::test
{

/** Short-lived scratch directory. $ZION_TEST_TMPDIR overrides the base (Unix socket paths are limited to ~108 bytes).
 */
class TempDir
{
  public:
    TempDir()
    {
        const char* base = std::getenv("ZION_TEST_TMPDIR");
        std::filesystem::path b =
            base != nullptr ? std::filesystem::path(base) : std::filesystem::temp_directory_path();
        std::filesystem::create_directories(b);
        for (int i = 0;; ++i) {
            auto p = b / ("zapu" + std::to_string(::getpid()) + "_" + std::to_string(i));
            if (std::filesystem::create_directory(p)) {
                path_ = p;
                break;
            }
        }
    }
    ~TempDir()
    {
        std::error_code ec;
        std::filesystem::remove_all(path_, ec);
    }
    TempDir(const TempDir&) = delete;
    TempDir& operator=(const TempDir&) = delete;
    std::string path() const { return path_.string(); }
    std::string file(const std::string& name) const { return (path_ / name).string(); }
    void write(const std::string& name, const std::string& content) const
    {
        std::filesystem::create_directories((path_ / name).parent_path());
        std::ofstream(path_ / name) << content;
    }
    std::string read(const std::string& name) const
    {
        std::ifstream f(path_ / name);
        std::string s;
        std::getline(f, s);
        return s;
    }

  private:
    std::filesystem::path path_;
};

} // namespace zion::apu::test

#endif
