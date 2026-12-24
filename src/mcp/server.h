#pragma once
// The MCP protocol, without input and output. handle() takes one message and
// gives the answer, so tests can use it directly.
//
// Revision 2026-07-28 keeps no session: every request names its version in
// _meta. Older clients send "initialize" first, and are answered in their way.
#include "mcp/schema.h"
#include "mcp/workspace.h"

#include <atomic>
#include <functional>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace spline::mcp {

struct Tool {
    std::string name, title, description;
    json input, output;
    bool read_only = false;   // changes nothing, not even an open document
    bool destructive = false; // may replace something that undo does not cover
    // An "image_png" in the answer is base64 and goes to the client as a picture.
    std::function<Result<json>(Workspace&, const json&)> run;
};

// Tools of later milestones, so clients can tell "not yet" from "wrong name".
struct PlannedTool {
    const char* name;
    int milestone;
};
const std::vector<PlannedTool>& planned_tools();

std::vector<Tool> map_tools();
std::vector<Tool> script_tools();
std::vector<Tool> bot_tools();
std::vector<Tool> system_tools();
std::vector<Tool> play_tools();   // compile, launch, pictures
std::vector<Tool> editor_tools(); // only while attached to an editor
const std::vector<Tool>& all_tools();

// The operations apply_edits knows. Each needs a self-test, like a tool.
const std::vector<std::string>& edit_operations();

constexpr const char* protocol_version = "2026-07-28";

class Server {
public:
    explicit Server(Workspace& workspace) : workspace_(workspace) {}

    // The answer, or nothing for notifications and cancelled requests.
    std::optional<std::string> handle(std::string_view message);
    // May be called from the reading thread while handle() works.
    void note_cancellation(std::string_view message);

    // Turns an answer that breaks its own schema into an error. For tests.
    void check_outputs(bool on) { check_outputs_ = on; }

private:
    json dispatch(const json& request);
    json call_tool(const json& params);
    Result<json> run_tool(const Tool& tool, const json& arguments);

    Workspace& workspace_;
    bool legacy_ = false; // the client sent "initialize"
    bool check_outputs_ = false;
    std::mutex mutex_;
    std::set<std::string> cancelled_; // ids as JSON text
};

std::string parse_error(const std::string& why);

} // namespace spline::mcp
