#pragma once
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace spline {

// Paths are UTF-8 at every boundary (JSON, logs, map files) and native inside.
std::filesystem::path path_from_utf8(std::string_view text);
std::string url_of_file(const std::filesystem::path& file); // file:///C:/My%20maps/a.html
std::string path_to_utf8(const std::filesystem::path& path); // forward slashes

// ASCII only, which is how the game compares names.
char ascii_lower(char c);
std::string ascii_lower(std::string_view text);
bool iequals(std::string_view a, std::string_view b);

struct HardwareInfo {
    std::string cpu;
    unsigned logical_cores = 0;
    std::uint64_t memory_bytes = 0;
    std::string os;
    // Identifies the machine model for benchmark comparison. It is built from
    // the fields above only, never from a host name or serial number.
    std::string fingerprint;
};

const HardwareInfo& hardware_info();
std::uint64_t process_memory_bytes();
std::uint32_t process_id();
bool process_runs(std::uint32_t id);

// The command line as UTF-8. On Windows argv loses characters outside the
// system code page, so this reads the wide command line instead.
std::vector<std::string> command_line_utf8(int argc, char** argv);

std::filesystem::path executable_path(); // of this program

std::uint64_t hash64(std::string_view data); // FNV-1a, not for security

} // namespace spline
