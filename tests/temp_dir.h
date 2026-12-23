#pragma once
#include "core/file_io.h"
#include "core/platform.h"

#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <string>

// A new empty folder that is removed at the end. The name has a space and
// non-ASCII letters on purpose, because user folders do too.
class TempDir {
public:
    TempDir() {
        static std::atomic<int> counter{0};
        const auto now = std::chrono::steady_clock::now().time_since_epoch().count();
        path_ = std::filesystem::temp_directory_path() /
                spline::path_from_utf8("spline t\xC3\xA9st " + std::to_string(now) + "_" + std::to_string(counter++));
        std::filesystem::create_directories(path_);
    }
    ~TempDir() {
        std::error_code ec;
        std::filesystem::remove_all(path_, ec);
    }
    TempDir(const TempDir&) = delete;
    TempDir& operator=(const TempDir&) = delete;

    const std::filesystem::path& path() const { return path_; }
    std::filesystem::path operator/(std::string_view name) const { return path_ / spline::path_from_utf8(name); }

    void write(std::string_view name, std::string_view contents) const {
        const auto file = *this / name;
        std::filesystem::create_directories(file.parent_path());
        std::ofstream(file, std::ios::binary).write(contents.data(), static_cast<std::streamsize>(contents.size()));
    }
    std::string read(std::string_view name) const {
        auto text = spline::read_file(*this / name, 1u << 30);
        return text ? *text : "<cannot read>";
    }

private:
    std::filesystem::path path_;
};
