#include "core/log.h"

#include "core/result.h"

#include <atomic>
#include <cstdio>
#include <mutex>
#include <string>

namespace spline {

const char* to_string(ErrorCode code) {
    switch (code) {
    case ErrorCode::invalid_argument: return "invalid_argument";
    case ErrorCode::not_found: return "not_found";
    case ErrorCode::already_exists: return "already_exists";
    case ErrorCode::access_denied: return "access_denied";
    case ErrorCode::io: return "io";
    case ErrorCode::too_large: return "too_large";
    case ErrorCode::corrupt: return "corrupt";
    case ErrorCode::unsupported: return "unsupported";
    case ErrorCode::conflict: return "conflict";
    case ErrorCode::cancelled: return "cancelled";
    case ErrorCode::internal: return "internal";
    }
    return "internal";
}

std::string Error::text() const {
    std::string out = where.empty() ? message : where + ": " + message;
    if (!hint.empty()) {
        out += " " + hint;
    }
    return out;
}

} // namespace spline

namespace spline::log {
namespace {

std::atomic<Level> g_level{Level::info};
std::mutex g_mutex;
Sink g_sink;

} // namespace

const char* to_string(Level level) {
    switch (level) {
    case Level::debug: return "debug";
    case Level::info: return "info";
    case Level::warning: return "warning";
    case Level::error: return "error";
    }
    return "error";
}

void set_level(Level minimum) { g_level = minimum; }

void set_sink(Sink sink) {
    const std::lock_guard lock(g_mutex);
    g_sink = std::move(sink);
}

void write(Level level, std::string_view channel, std::string_view message) {
    if (level < g_level.load(std::memory_order_relaxed)) {
        return;
    }
    const std::lock_guard lock(g_mutex);
    if (g_sink) {
        g_sink(level, channel, message);
        return;
    }
    std::string line = "[";
    line.append(to_string(level)).append("] ").append(channel).append(": ").append(message).append("\n");
    std::fwrite(line.data(), 1, line.size(), stderr);
}

} // namespace spline::log
