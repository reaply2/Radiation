// Tools that use the window of a running editor.
#include "core/platform.h"
#include "mcp/server.h"

#include <algorithm>
#include <cmath>
#include <thread>

namespace spline::mcp {
namespace {

using namespace schema;

Result<EditorLink*> attached(Workspace& ws) {
    if (ws.editor()) return ws.editor();
    return Error{ErrorCode::unsupported, "this tool needs a running editor.", "", "Start spline-mcp with --attach instead of --headless."};
}

std::string base64(std::string_view data) {
    static const char digits[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve((data.size() + 2) / 3 * 4);
    for (std::size_t i = 0; i < data.size(); i += 3) {
        const std::size_t left = std::min<std::size_t>(data.size() - i, 3);
        std::uint32_t bits = 0;
        for (std::size_t k = 0; k < 3; ++k) bits = bits << 8 | (k < left ? static_cast<std::uint8_t>(data[i + k]) : 0u);
        for (std::size_t k = 0; k < 4; ++k) out += k <= left ? digits[bits >> (18 - 6 * k) & 63] : '=';
    }
    return out;
}

Result<json> take_screenshot(Workspace& ws, const json& args) {
    const auto editor = attached(ws);
    if (!editor) return editor.error();
    std::filesystem::path file;
    if (args.contains("save_as")) {
        const auto path = ws.writable(args["save_as"].get<std::string>(), ".png");
        if (!path) return path.error();
        file = *path;
    }
    Shot shot;
    shot.map_only = args.value("area", "map") == "map";
    if (args.contains("from")) shot.from = Vec3{args["from"][0], args["from"][1], args["from"][2]};
    shot.yaw = args.value("yaw", 0.0);
    shot.pitch = args.value("pitch", 0.0);
    Result<Image> image = Image();
    if (auto s = (*editor)->on_main([&] { image = (*editor)->picture(shot); }); !s) return s.error();
    if (!image) return image.error();
    if (const int side = args.value("max_side", 1280); std::max(image->width, image->height) > side) image = shrink(*image, side);
    const std::string png = encode_png(*image);
    json out{{"width", image->width}, {"height", image->height}};
    if (file.empty()) {
        out["image_png"] = base64(png);
    } else {
        const FileStamp none; // never replaces a file
        if (auto s = save_file(file, png, {.backups = 0, .expected = &none}); !s) return s.error();
        out["path"] = path_to_utf8(file);
    }
    return out;
}

Result<json> list_editor_actions(Workspace& ws, const json&) {
    const auto editor = attached(ws);
    if (!editor) return editor.error();
    json actions;
    if (auto s = (*editor)->on_main([&] { actions = (*editor)->actions(); }); !s) return s.error();
    return json{{"actions", actions}};
}

Result<json> invoke_editor_action(Workspace& ws, const json& args) {
    const auto editor = attached(ws);
    if (!editor) return editor.error();
    Status done;
    std::size_t before = 0, after = 0;
    std::uint64_t version = 0;
    json out;
    const auto look = [&] {
        const UndoStack& history = (*editor)->document().history();
        after = history.position();
        out = {{"modified", history.modified() || (*editor)->script().modified || (*editor)->bots().modified}, {"state", (*editor)->state()}, {"changes", json::array()}};
        // What the action did to the map, by the names of the undo steps.
        if (version == (*editor)->version()) {
            for (std::size_t i = before; i < after; ++i) out["changes"].push_back(history.label(i));
            for (std::size_t i = after; i < before && i < history.size(); ++i) out["changes"].push_back("Undone: " + history.label(i));
        }
    };
    if (auto s = (*editor)->on_main([&] {
            before = (*editor)->document().history().position();
            version = (*editor)->version();
            done = (*editor)->invoke(args["id"]);
        });
        !s) return s.error();
    if (!done) return done.error();
    // The next frame shows what it did.
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    // After file.quit nobody answers any more.
    if (auto s = (*editor)->on_main(look); !s) return json{{"changes", json::array()}, {"modified", false}};
    return out;
}

Result<json> capture_frame_stats(Workspace& ws, const json& args) {
    const auto editor = attached(ws);
    if (!editor) return editor.error();
    std::vector<double> all;
    // In small parts, so that the window still answers in between.
    for (int left = args.value("frames", 60); left > 0; left -= 10) {
        if (auto s = (*editor)->on_main([&] {
                const auto part = (*editor)->frame_times(std::min(left, 10));
                all.insert(all.end(), part.begin(), part.end());
            });
            !s) return s.error();
    }
    if (all.empty()) return Error{ErrorCode::internal, "no frame was drawn.", "", ""};
    std::sort(all.begin(), all.end());
    const auto at = [&](double share) { return all[std::min(static_cast<std::size_t>(share * static_cast<double>(all.size())), all.size() - 1)]; };
    return json{{"frames", all.size()}, {"median_ms", at(0.5)}, {"p95_ms", at(0.95)}, {"p99_ms", at(0.99)}, {"max_ms", all.back()}};
}

} // namespace

std::vector<Tool> editor_tools() {
    std::vector<Tool> tools;
    const json size = integer("", 0, INT32_MAX);
    tools.push_back({"take_screenshot", "Take a picture of the editor", "Draws the 3D view or the whole window and returns it as a picture, or saves it. Needs an attached editor. It can look from any place without moving the user's camera.",
                     object({{"area", choice("map when left out", {"map", "window"})}, {"from", vector("Look from here instead of from the user's camera")}, {"yaw", number("Degrees. 0 looks along +X, 90 along +Y")},
                             {"pitch", number("Degrees. Positive looks up")}, {"max_side", integer("Makes a larger picture smaller. 1280 when left out", 16, 8192)}, {"save_as", text("Save as a new .png file instead of returning it")}}),
                     object({{"width", size}, {"height", size}, {"path", text("")}}, {"width", "height"}), false, false, take_screenshot});
    const json action = object({{"id", text("")}, {"name", text("")}, {"help", text("")}, {"keys", text("")}, {"enabled", flag("")}, {"on", flag("Only for options")}}, {"id", "name", "enabled"});
    tools.push_back({"list_editor_actions", "Commands of the editor", "Every command in the menus of the attached editor, with its keys and whether it can be used now.", object({}), object({{"actions", list("", action)}}, {"actions"}), true, false,
                     list_editor_actions});
    tools.push_back({"invoke_editor_action", "Use a command of the editor", "Does what a menu item of the attached editor does, for the current selection. Returns the undo steps that it made.", object({{"id", text("An id from list_editor_actions")}}, {"id"}),
                     object({{"changes", list("Undo steps", text(""))}, {"modified", flag("The map has unsaved changes")}, {"state", any_object("Selection and camera")}}, {"changes", "modified"}), false, true, invoke_editor_action});
    tools.push_back({"capture_frame_stats", "Measure frames", "Draws the current view of the attached editor again and again, without waiting for the screen, and measures each frame.",
                     object({{"frames", integer("60 when left out", 1, 1000)}}),
                     object({{"frames", size}, {"median_ms", number("")}, {"p95_ms", number("")}, {"p99_ms", number("")}, {"max_ms", number("")}}, {"frames", "median_ms", "p99_ms"}), true, false, capture_frame_stats});
    return tools;
}

} // namespace spline::mcp
