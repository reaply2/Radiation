#pragma once
// Thread-safe logging. The default sink is stderr, so stdout stays free for
// the MCP protocol.
#include <functional>
#include <string_view>

namespace spline::log {

enum class Level { debug, info, warning, error };

const char* to_string(Level level);

using Sink = std::function<void(Level, std::string_view channel, std::string_view message)>;

void set_level(Level minimum);
// Replaces the sink. An empty function restores stderr.
void set_sink(Sink sink);
void write(Level level, std::string_view channel, std::string_view message);

inline void debug(std::string_view channel, std::string_view message) { write(Level::debug, channel, message); }
inline void info(std::string_view channel, std::string_view message) { write(Level::info, channel, message); }
inline void warning(std::string_view channel, std::string_view message) { write(Level::warning, channel, message); }
inline void error(std::string_view channel, std::string_view message) { write(Level::error, channel, message); }

} // namespace spline::log
