#include "mcp/server.h"

#include "core/build_info.h"
#include "core/log.h"
#include "core/profile.h"

#include <algorithm>

namespace spline::mcp {
namespace {

constexpr const char* version_key = "io.modelcontextprotocol/protocolVersion";
constexpr const char* capabilities_key = "io.modelcontextprotocol/clientCapabilities";
constexpr const char* server_key = "io.modelcontextprotocol/serverInfo";
constexpr int list_ttl_ms = 3600 * 1000; // the tools only change with a new build

enum : int {
    code_parse = -32700,
    code_request = -32600,
    code_method = -32601,
    code_params = -32602,
    code_internal = -32603,
    code_version = -32022,
};

struct RpcError {
    int code;
    std::string message;
    json data;
};

json server_info() { return {{"name", "spline-mcp"}, {"title", "SplineEditor"}, {"version", build_info().version}}; }

const char* instructions =
    "Test and benchmark SplineEditor, a map editor for Wolfenstein: Enemy Territory. Open or create a map to get a "
    "document_id, look at it with query_map, change it with apply_edits, and write it with save_map. Nothing reaches the "
    "disk before save_map. Tools that take long return a job_id for get_job. Paths are relative to the project folder.";

// Names and texts from old maps may not be UTF-8. Broken bytes are replaced.
std::string to_text(const json& value) { return value.dump(-1, ' ', false, json::error_handler_t::replace); }

json describe(const Tool& tool) {
    return {{"name", tool.name},
            {"title", tool.title},
            {"description", tool.description},
            {"inputSchema", tool.input},
            {"outputSchema", tool.output},
            {"annotations",
             {{"readOnlyHint", tool.read_only}, {"destructiveHint", tool.destructive}, {"idempotentHint", tool.read_only}, {"openWorldHint", false}}}};
}

json tool_failure(const std::string& text) {
    return {{"content", json::array({{{"type", "text"}, {"text", text}}})}, {"isError", true}};
}

std::string answer(const json& id, const json& body) {
    json out = body;
    out["jsonrpc"] = "2.0";
    out["id"] = id;
    return to_text(out);
}

json error_body(int code, const std::string& message, const json& data = nullptr) {
    json error{{"code", code}, {"message", message}};
    if (!data.is_null()) error["data"] = data;
    return {{"error", std::move(error)}};
}

} // namespace

std::string parse_error(const std::string& why) { return answer(nullptr, error_body(code_parse, why)); }

const std::vector<Tool>& all_tools() {
    static const std::vector<Tool> tools = [] {
        std::vector<Tool> list = system_tools();
        for (Tool& tool : script_tools()) list.push_back(std::move(tool));
        for (Tool& tool : bot_tools()) list.push_back(std::move(tool));
        for (auto part : {map_tools(), play_tools(), editor_tools()}) {
            for (Tool& tool : part) list.push_back(std::move(tool));
        }
        std::sort(list.begin(), list.end(), [](const Tool& a, const Tool& b) { return a.name < b.name; });
        return list;
    }();
    return tools;
}

std::optional<std::string> Server::handle(std::string_view message) {
    SPLINE_ZONE("Server::handle");
    const json request = json::parse(message, nullptr, false);
    if (request.is_discarded()) return parse_error("The message is not valid JSON.");
    const auto invalid = [](const json& id, const char* why) { return answer(id, error_body(code_request, why)); };
    if (!request.is_object()) return invalid(nullptr, "A message must be one JSON object. Batches are not supported.");
    const auto id = request.find("id");
    const bool good_id = id != request.end() && (id->is_string() || id->is_number_integer());
    const json reply_id = good_id ? *id : json(nullptr);
    if (request.value("jsonrpc", json()) != "2.0") return invalid(reply_id, "\"jsonrpc\" must be \"2.0\".");
    if (!request.contains("method")) {
        // An answer. This server never asks anything, so there is nothing to match it with.
        if (request.contains("result") || request.contains("error")) return std::nullopt;
        return invalid(reply_id, "\"method\" is missing.");
    }
    if (!request["method"].is_string()) return invalid(reply_id, "\"method\" must be a string.");
    if (id == request.end()) return std::nullopt; // a notification
    if (!good_id) return invalid(nullptr, "\"id\" must be a string or a whole number.");
    if (request.contains("params") && !request["params"].is_object()) return answer(reply_id, error_body(code_params, "\"params\" must be an object."));

    const std::string key = to_text(reply_id);
    const auto cancelled = [&] {
        const std::lock_guard lock(mutex_);
        return cancelled_.erase(key) > 0;
    };
    if (cancelled()) return std::nullopt;
    json body;
    try {
        body = {{"result", dispatch(request)}};
    } catch (const RpcError& e) {
        body = error_body(e.code, e.message, e.data);
    } catch (const std::exception& e) {
        log::error("mcp", std::string("request failed: ") + e.what());
        body = error_body(code_internal, "Internal error. The server log on stderr has the details.");
    }
    if (cancelled()) return std::nullopt;
    return answer(reply_id, body);
}

void Server::note_cancellation(std::string_view message) {
    // Looks before parsing, because most messages are something else.
    if (message.find("notifications/cancelled") == std::string_view::npos) return;
    const json note = json::parse(message, nullptr, false);
    if (!note.is_object() || note.contains("id") || note.value("method", json()) != "notifications/cancelled") return;
    const json params = note.value("params", json::object());
    if (!params.is_object() || !params.contains("requestId")) return;
    const std::lock_guard lock(mutex_);
    // Ids of requests that were answered already would pile up.
    if (cancelled_.size() > 1000) cancelled_.clear();
    cancelled_.insert(to_text(params["requestId"]));
}

json Server::dispatch(const json& request) {
    const std::string method = request["method"];
    const json params = request.value("params", json::object());
    const json meta = params.value("_meta", json::object());

    if (method == "initialize") {
        const json wanted = params.value("protocolVersion", json());
        legacy_ = true;
        return {{"protocolVersion", wanted == "2025-06-18" ? "2025-06-18" : "2025-11-25"},
                {"capabilities", {{"tools", json::object()}}},
                {"serverInfo", server_info()},
                {"instructions", instructions}};
    }

    const bool modern = meta.is_object() && meta.contains(version_key);
    if (!modern && !legacy_) {
        throw RpcError{code_params, std::string("params._meta needs \"") + version_key + "\". Clients for older revisions must send \"initialize\" first.",
                       {{"supported", json::array({protocol_version})}}};
    }
    if (modern) {
        if (meta[version_key] != protocol_version) {
            throw RpcError{code_version, "This protocol version is not supported.", {{"supported", json::array({protocol_version})}, {"requested", meta[version_key]}}};
        }
        if (!meta.contains(capabilities_key) || !meta[capabilities_key].is_object()) {
            throw RpcError{code_params, std::string("params._meta needs \"") + capabilities_key + "\".", nullptr};
        }
    }
    const auto finish = [&](json result) {
        if (modern) {
            result["resultType"] = "complete";
            result["_meta"][server_key] = server_info();
        }
        return result;
    };

    if (method == "tools/call") return finish(call_tool(params));
    if (method == "tools/list") {
        if (params.contains("cursor")) throw RpcError{code_params, "This cursor is not valid. The list has one page.", nullptr};
        json tools = json::array();
        for (const Tool& tool : all_tools()) tools.push_back(describe(tool));
        json result{{"tools", std::move(tools)}};
        if (modern) result.update({{"ttlMs", list_ttl_ms}, {"cacheScope", "public"}});
        return finish(std::move(result));
    }
    if (method == "server/discover" && modern) {
        return finish({{"supportedVersions", json::array({protocol_version})},
                       {"capabilities", {{"tools", json::object()}}},
                       {"instructions", instructions},
                       {"ttlMs", list_ttl_ms},
                       {"cacheScope", "public"}});
    }
    if (method == "ping" && !modern) return json::object();
    throw RpcError{code_method, "Unknown method \"" + method + "\".", nullptr};
}

// The map of the editor belongs to the main thread. Tools that change it run
// there. The others get a copy, so that a long answer does not stop the window.
Result<json> Server::run_tool(const Tool& tool, const json& arguments) {
    EditorLink* editor = workspace_.editor();
    if (!editor || arguments.value("document_id", json()) != editor_document) return tool.run(workspace_, arguments);
    const bool history = arguments.value("kind", json()) == "history";
    const bool live = history || tool.name == "apply_edits" || tool.name == "undo" || tool.name == "redo";
    if (!live) {
        if (auto s = workspace_.borrow_editor_map(false); !s) return s.error();
        auto result = tool.run(workspace_, arguments);
        workspace_.return_editor_map();
        return result;
    }
    Result<json> result = json();
    std::exception_ptr failure;
    const auto done = editor->on_main([&] {
        try {
            if (auto s = workspace_.borrow_editor_map(true); !s) result = s.error();
            else result = tool.run(workspace_, arguments);
        } catch (...) {
            failure = std::current_exception();
        }
        workspace_.return_editor_map();
        if (!history) editor->after_change();
    });
    if (failure) std::rethrow_exception(failure);
    return done ? std::move(result) : Result<json>(done.error());
}

json Server::call_tool(const json& params) {
    const auto name = params.find("name");
    if (name == params.end() || !name->is_string()) throw RpcError{code_params, "\"name\" must be the name of a tool.", nullptr};
    const auto& tools = all_tools();
    const auto tool = std::find_if(tools.begin(), tools.end(), [&](const Tool& t) { return t.name == name->get_ref<const std::string&>(); });
    if (tool == tools.end()) {
        for (const PlannedTool& planned : planned_tools()) {
            if (*name == planned.name) {
                throw RpcError{code_params, std::string("\"") + planned.name + "\" is planned for milestone " + std::to_string(planned.milestone) + " and does not exist yet.", nullptr};
            }
        }
        throw RpcError{code_params, "Unknown tool \"" + name->get<std::string>() + "\".", nullptr};
    }
    const json arguments = params.value("arguments", json::object());
    // Wrong arguments are a tool error, so that the model sees them and can try again.
    if (const std::string problem = validate(tool->input, arguments); !problem.empty()) return tool_failure("Wrong arguments: " + problem);
    Result<json> result = run_tool(*tool, arguments);
    if (!result) return tool_failure(result.error().text());
    std::string picture;
    if (const auto it = result->find("image_png"); it != result->end()) {
        picture = it->get<std::string>();
        result->erase(it);
    }
    if (check_outputs_) {
        if (const std::string problem = validate(tool->output, *result); !problem.empty()) {
            throw RpcError{code_internal, tool->name + " gave an answer that breaks its schema: " + problem, nullptr};
        }
    }
    json content = json::array({{{"type", "text"}, {"text", to_text(*result)}}});
    if (!picture.empty()) content.push_back({{"type", "image"}, {"data", std::move(picture)}, {"mimeType", "image/png"}});
    return {{"content", std::move(content)}, {"structuredContent", *result}, {"isError", false}};
}

} // namespace spline::mcp
