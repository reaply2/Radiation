#include "core/platform.h"

#include <array>
#include <cstdio>
#include <fstream>
#include <thread>

#if defined(_WIN32)
#include <windows.h>
// windows.h must come first.
#include <psapi.h>
#include <shellapi.h>
#if defined(_MSC_VER)
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "advapi32.lib")
#endif
#else
#include <cerrno>
#include <csignal>
#include <sys/utsname.h>
#include <unistd.h>
#endif

namespace spline {

std::filesystem::path path_from_utf8(std::string_view text) {
    return std::filesystem::path(std::u8string(reinterpret_cast<const char8_t*>(text.data()), text.size()));
}

std::string url_of_file(const std::filesystem::path& file) {
    std::string out = "file://";
    const std::string path = path_to_utf8(file);
    if (!path.starts_with("//")) out += path.starts_with("/") ? "" : "/"; // //server/folder has its host already
    else out.resize(5);
    for (const char c : path) {
        const auto u = static_cast<unsigned char>(c);
        if ((u >= 'a' && u <= 'z') || (u >= 'A' && u <= 'Z') || (u >= '0' && u <= '9') || std::string_view("/:-_.~").find(c) != std::string_view::npos) out += c;
        else out += '%', out += "0123456789ABCDEF"[u >> 4], out += "0123456789ABCDEF"[u & 15];
    }
    return out;
}

std::string path_to_utf8(const std::filesystem::path& path) {
    const std::u8string text = path.generic_u8string();
    return {reinterpret_cast<const char*>(text.data()), text.size()};
}

char ascii_lower(char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c + ('a' - 'A')) : c; }

std::string ascii_lower(std::string_view text) {
    std::string out(text);
    for (char& c : out) c = ascii_lower(c);
    return out;
}

bool iequals(std::string_view a, std::string_view b) {
    if (a.size() != b.size()) return false;
    for (std::size_t i = 0; i < a.size(); ++i) {
        if (ascii_lower(a[i]) != ascii_lower(b[i])) return false;
    }
    return true;
}

std::uint64_t hash64(std::string_view data) {
    std::uint64_t h = 14695981039346656037ull;
    for (const char c : data) {
        h ^= static_cast<unsigned char>(c);
        h *= 1099511628211ull;
    }
    return h;
}

namespace {

HardwareInfo read_hardware() {
    HardwareInfo info;
    info.logical_cores = std::thread::hardware_concurrency();
#if defined(_WIN32)
    std::array<char, 128> name{};
    DWORD size = static_cast<DWORD>(name.size() - 1);
    if (RegGetValueA(HKEY_LOCAL_MACHINE, "HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0",
                     "ProcessorNameString", RRF_RT_REG_SZ, nullptr, name.data(), &size) == ERROR_SUCCESS) {
        info.cpu = name.data();
    }
    MEMORYSTATUSEX memory{};
    memory.dwLength = sizeof(memory);
    if (GlobalMemoryStatusEx(&memory)) info.memory_bytes = memory.ullTotalPhys;
    std::array<char, 32> build{};
    size = static_cast<DWORD>(build.size() - 1);
    RegGetValueA(HKEY_LOCAL_MACHINE, "SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion", "CurrentBuildNumber",
                 RRF_RT_REG_SZ, nullptr, build.data(), &size);
    info.os = std::string("Windows build ") + build.data();
#else
    std::ifstream cpu("/proc/cpuinfo");
    for (std::string line; std::getline(cpu, line);) {
        if (line.rfind("model name", 0) == 0 && line.find(':') != std::string::npos) {
            info.cpu = line.substr(line.find(':') + 2);
            break;
        }
    }
    info.memory_bytes = static_cast<std::uint64_t>(sysconf(_SC_PHYS_PAGES)) *
                        static_cast<std::uint64_t>(sysconf(_SC_PAGE_SIZE));
    utsname name{};
    if (uname(&name) == 0) info.os = std::string(name.sysname) + " " + name.release;
#endif
    while (!info.cpu.empty() && info.cpu.back() == ' ') info.cpu.pop_back();
    if (info.cpu.empty()) info.cpu = "unknown";
    // Whole gigabytes, so a firmware update that reserves a little memory does
    // not make the same machine look new.
    const std::string key = info.cpu + "|" + std::to_string(info.logical_cores) + "|" +
                            std::to_string((info.memory_bytes + (1ull << 29)) >> 30);
    std::array<char, 17> hex{};
    std::snprintf(hex.data(), hex.size(), "%016llx", static_cast<unsigned long long>(hash64(key)));
    info.fingerprint = hex.data();
    return info;
}

} // namespace

const HardwareInfo& hardware_info() {
    static const HardwareInfo info = read_hardware();
    return info;
}

std::uint64_t process_memory_bytes() {
#if defined(_WIN32)
    PROCESS_MEMORY_COUNTERS counters{};
    if (K32GetProcessMemoryInfo(GetCurrentProcess(), &counters, sizeof(counters))) return counters.WorkingSetSize;
    return 0;
#else
    std::ifstream statm("/proc/self/statm");
    std::uint64_t total = 0, resident = 0;
    statm >> total >> resident;
    return resident * static_cast<std::uint64_t>(sysconf(_SC_PAGE_SIZE));
#endif
}

std::filesystem::path executable_path() {
#if defined(_WIN32)
    std::wstring path(32768, L'\0');
    path.resize(GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size())));
    return path;
#else
    std::error_code ec;
    return std::filesystem::read_symlink("/proc/self/exe", ec);
#endif
}

std::uint32_t process_id() {
#if defined(_WIN32)
    return GetCurrentProcessId();
#else
    return static_cast<std::uint32_t>(getpid());
#endif
}

bool process_runs(std::uint32_t id) {
#if defined(_WIN32)
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, id);
    if (!process) return GetLastError() == ERROR_ACCESS_DENIED;
    DWORD code = 0;
    const bool runs = GetExitCodeProcess(process, &code) && code == STILL_ACTIVE;
    CloseHandle(process);
    return runs;
#else
    return kill(static_cast<pid_t>(id), 0) == 0 || errno == EPERM;
#endif
}

std::vector<std::string> command_line_utf8(int argc, char** argv) {
    std::vector<std::string> out;
#if defined(_WIN32)
    (void)argc;
    (void)argv;
    int count = 0;
    wchar_t** wide = CommandLineToArgvW(GetCommandLineW(), &count);
    if (wide) {
        for (int i = 0; i < count; ++i) {
            const std::u8string text = std::filesystem::path(wide[i]).u8string();
            out.emplace_back(reinterpret_cast<const char*>(text.data()), text.size());
        }
        LocalFree(wide);
    }
#else
    out.assign(argv, argv + argc);
#endif
    return out;
}

} // namespace spline
