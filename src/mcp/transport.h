#pragma once
// Moves protocol messages, one per line, between a client and a Server.
#include "mcp/server.h"

#include <functional>
#include <string_view>

namespace spline::mcp {

using ReadSome = std::function<long(char*, unsigned)>;     // 0 or less at the end
using WriteAll = std::function<bool(std::string_view)>;    // false when the client is gone

// Answers until the client closes its side. Reads on a thread of its own, so
// that a client can cancel a request that is being answered.
// Returns false when the client went away while an answer was being written.
bool serve(Server& server, const ReadSome& read, const WriteAll& write);

// The first line that spline-mcp sends to an editor.
json make_hello(const WorkspaceConfig& config);
Result<WorkspaceConfig> read_hello(std::string_view line);
constexpr char end_of_input = '\4'; // the last byte of a connection. No JSON contains it
constexpr const char* attach_name = "SplineEditor";

} // namespace spline::mcp
