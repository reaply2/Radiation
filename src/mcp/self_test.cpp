// Uses every tool the way a client does, through the protocol, and checks what
// really happened. A tool or edit operation without a test here fails the run.
#include "mcp/self_test.h"

#include "build/compile.h"
#include "core/log.h"
#include "core/platform.h"
#include "mcp/server.h"
#include "vfs/pk3_writer.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <random>
#include <stdexcept>

namespace spline::mcp {
namespace {

namespace fs = std::filesystem;

void check(bool ok, const std::string& what) {
    if (!ok) throw std::runtime_error(what);
}

struct Skip {
    std::string reason;
};

// Stands in for the window. The tests of the real window use the same tools.
class FakeEditor final : public EditorLink {
public:
    Status on_main(const std::function<void()>& function) override {
        function();
        return {};
    }
    MapDocument& document() override { return map_; }
    fs::path path() const override { return path_; }
    std::optional<FileStamp> stamp() const override { return stamp_; }
    std::uint64_t version() const override { return version_; }
    void before_change() override {}
    void after_change() override { ++changes; }
    void saved(const fs::path& path, const FileStamp& stamp, std::uint64_t state, std::uint64_t) override {
        path_ = path;
        stamp_ = stamp;
        map_.history().mark_saved(state);
    }
    Status open(const fs::path&) override { return Error{ErrorCode::conflict, "there are unsaved changes.", "", ""}; }
    bool busy() const override { return false; }
    ScriptState script() const override {
        ScriptState s;
        s.catalogue = catalogue;
        s.graph = script_.graph();
        s.stamp = script_stamp_;
        s.state = script_.history().state();
        s.modified = script_.history().modified();
        return s;
    }
    Status edit_script(const std::string& label, Graph graph) override {
        return script_.edit(label, [&](Graph& g) -> Status {
            g = std::move(graph);
            return {};
        });
    }
    void script_saved(const FileStamp& stamp, std::uint64_t state, std::uint64_t) override {
        script_stamp_ = stamp;
        script_.history().mark_saved(state);
    }
    BotState bots() const override { return {bots_.data(), bots_opened_, {}, bots_.history().state(), bots_.history().modified()}; }
    Status edit_bots(const std::string& label, BotData data) override {
        return bots_.edit(label, [&](BotData& d) -> Status {
            d = std::move(data);
            return {};
        });
    }
    void bots_saved(OpenedBots now, std::uint64_t state, std::uint64_t) override {
        bots_opened_ = std::move(now);
        bots_.history().mark_saved(state);
    }
    UndoStack& history(Part part) override { return part == Part::script ? script_.history() : part == Part::bots ? bots_.history() : map_.history(); }
    void step(bool undo, Part part) override {
        if (part == Part::script) undo ? script_.undo() : script_.redo();
        else if (part == Part::bots) undo ? bots_.undo() : bots_.redo();
        else static_cast<void>(undo ? map_.history().undo() : map_.history().redo());
    }
    json state() const override { return {{"selection", json::array()}}; }
    json actions() const override { return json::array({{{"id", "edit.undo"}, {"name", "Undo"}, {"enabled", true}}}); }
    Status invoke(const std::string& id) override {
        if (id != "edit.undo") return Error{ErrorCode::not_found, "no such command.", id, ""};
        map_.history().undo();
        return {};
    }
    Result<Image> picture(const Shot& shot) override {
        Image image;
        image.width = shot.map_only ? 40 : 80;
        image.height = 20;
        image.rgba.assign(static_cast<std::size_t>(image.width * image.height) * 4, 255);
        if (shot.from) image.rgba[0] = 0;
        return image;
    }
    std::vector<double> frame_times(int count) override { return std::vector<double>(static_cast<std::size_t>(count), 2.0); }
    bool may_launch() const override { return launch; }

    int changes = 0;
    std::shared_ptr<const ScriptCatalogue> catalogue;
    bool launch = false;

private:
    MapDocument map_;
    fs::path path_;
    std::optional<FileStamp> stamp_, script_stamp_;
    GraphDocument script_;
    BotDocument bots_;
    OpenedBots bots_opened_;
    std::uint64_t version_ = 1;
};

class Bench {
public:
    Bench() : folder_(fs::temp_directory_path() / ("spline_self_test_" + std::to_string(std::random_device{}()))) {
        const fs::path game = folder_ / "game" / "etmain";
        fs::create_directories(game);
        fs::create_directories(folder_ / "project" / "maps");
        Pk3Writer pak;
        good(pak.add("scripts/common.shader", "textures/common/caulk\n{\n\tsurfaceparm nodraw\n}\n"));
        good(pak.add("textures/self_test/wall.tga", "x"));
        good(save_file(game / "pak0.pk3", pak.finish()));
        WorkspaceConfig config;
        config.roots = {folder_ / "project"};
        config.assets = {folder_ / "game"};
        GameProfile profile;
        profile.name = "test";
        profile.base_path = folder_ / "game";
        profile.home_path = folder_ / "home";
        profile.executable = executable_path(); // which ends at once when it gets the game's arguments
        config.profiles = {profile};
        config.program_folder = executable_path().parent_path();
        config_ = config;
        start(std::move(config));
    }
    void start(WorkspaceConfig config) {
        server_.reset();
        auto workspace = Workspace::open(std::move(config));
        if (!workspace) throw std::runtime_error(workspace.error().text());
        workspace_ = std::move(*workspace);
        server_ = std::make_unique<Server>(*workspace_);
        server_->check_outputs(true);
    }
    // Starts over with an editor or with other rights.
    void attach(EditorLink* editor, bool launch = false) {
        WorkspaceConfig config = config_;
        config.editor = editor;
        config.allow_launch = launch;
        start(std::move(config));
    }
    ~Bench() {
        server_.reset();
        workspace_.reset();
        std::error_code ec;
        fs::remove_all(folder_, ec);
    }
    Bench(const Bench&) = delete;
    Bench& operator=(const Bench&) = delete;

    static void good(const Status& status) {
        if (!status) throw std::runtime_error(status.error().text());
    }

    json request(const std::string& method, json params) {
        params["_meta"] = {{"io.modelcontextprotocol/protocolVersion", protocol_version}, {"io.modelcontextprotocol/clientCapabilities", json::object()}};
        const auto reply = server_->handle(json{{"jsonrpc", "2.0"}, {"id", ++id_}, {"method", method}, {"params", std::move(params)}}.dump());
        check(reply.has_value(), method + " gave no answer");
        const json answer = json::parse(*reply);
        if (answer.contains("error")) throw std::runtime_error(answer["error"]["message"].get<std::string>());
        return answer["result"];
    }
    json call(const std::string& tool, json arguments = json::object()) {
        const json result = request("tools/call", {{"name", tool}, {"arguments", std::move(arguments)}});
        content = result["content"];
        if (result["isError"].get<bool>()) throw std::runtime_error(tool + ": " + result["content"][0]["text"].get<std::string>());
        return result["structuredContent"];
    }
    std::string failure(const std::string& tool, json arguments) {
        const json result = request("tools/call", {{"name", tool}, {"arguments", std::move(arguments)}});
        check(result["isError"].get<bool>(), tool + " should have refused this");
        return result["content"][0]["text"];
    }
    json finish(const json& started) {
        for (int i = 0; i < 600; ++i) {
            const json job = call("get_job", {{"job_id", started["job_id"]}, {"wait_ms", 1000}});
            if (job["state"] == "succeeded") return job["result"];
            check(job["state"] == "queued" || job["state"] == "running", "the job ended as " + job["state"].get<std::string>() + ": " + job["message"].get<std::string>());
        }
        throw std::runtime_error("the job never finished");
    }

    // A new map with one box. Returns the document id and sets box and world.
    std::string map_with_box() {
        const json made = call("create_map");
        world = made["world_id"];
        const std::string id = made["document_id"];
        box = edit(id, {{{"op", "add_box"}, {"min", {0, 0, 0}}, {"max", {64, 64, 64}}, {"texture", "common/caulk"}}})["created"][0]["id"];
        return id;
    }
    json edit(const std::string& id, json edits) { return call("apply_edits", {{"document_id", id}, {"edits", std::move(edits)}}); }
    json objects(const std::string& id, bool detail = false) {
        return call("query_map", {{"document_id", id}, {"kind", "objects"}, {"detail", detail}})["items"];
    }
    json entities(const std::string& id) { return call("query_map", {{"document_id", id}, {"kind", "entities"}})["items"]; }

    const fs::path& folder() const { return folder_; }
    json box, world, content;
    const WorkspaceConfig& config() const { return config_; }

private:
    fs::path folder_;
    std::unique_ptr<Workspace> workspace_;
    std::unique_ptr<Server> server_;
    int id_ = 0;
    WorkspaceConfig config_;
};

bool near(const json& a, double b) { return std::abs(a.get<double>() - b) < 0.001; }

struct Entry {
    SelfTest test;
    void (*run)(Bench&);
};

const std::vector<Entry>& entries() {
    static const std::vector<Entry> list{
        {{"info", {"get_capabilities", "get_status", "list_profiles"}},
         [](Bench& b) {
             const json about = b.call("get_capabilities");
             check(about["mode"] == "headless", "the mode is wrong");
             b.map_with_box();
             const json status = b.call("get_status");
             check(status["documents"].size() == 1 && status["documents"][0]["modified"] == true, "the open document is missing");
             const json profiles = b.call("list_profiles")["profiles"];
             check(profiles.size() == 1 && profiles[0]["ready"] == true, "the test profile is not ready");
         }},
        {{"validate_assets", {"validate_assets", "get_job"}},
         [](Bench& b) {
             const std::string id = b.map_with_box();
             b.edit(id, {{{"op", "add_box"}, {"min", {0, 0, 0}}, {"max", {8, 8, 8}}, {"texture", "self_test/WALL"}},
                         {{"op", "add_box"}, {"min", {0, 0, 0}}, {"max", {8, 8, 8}}, {"texture", "self_test/missing"}},
                         {{"op", "add_entity"}, {"classname", "misc_model"}, {"keys", {{"model", "models/none.md3"}}}}});
             const json result = b.finish(b.call("validate_assets", {{"document_id", id}, {"profile", "test"}}));
             check(result["missing"].size() == 2, "expected one missing texture and one missing model");
             check(result["missing"][0]["name"] == "self_test/missing" && result["missing"][0]["uses"] == 6, "the missing texture is wrong");
             check(result["missing"][1]["name"] == "models/none.md3", "the missing model is wrong");
         }},
        {{"save_and_open", {"create_map", "save_map", "open_map", "close_map"}},
         [](Bench& b) {
             const std::string id = b.map_with_box();
             const json saved = b.call("save_map", {{"document_id", id}, {"path", "maps/a.map"}});
             const fs::path file = b.folder() / "project" / "maps" / "a.map";
             check(fs::file_size(file) == saved["bytes"].get<std::uintmax_t>(), "the file has the wrong size");
             check(b.call("get_status")["documents"][0]["modified"] == false, "the document still counts as modified");
             const json opened = b.call("open_map", {{"path", "maps/a.map"}});
             check(opened["stats"]["brushes"] == 1, "the brush did not come back");
             check(near(b.objects(opened["document_id"])[0]["bounds"]["max"][0], 64), "the brush has the wrong size");
             b.failure("save_map", {{"document_id", id}, {"path", "../outside.map"}});
             b.failure("save_map", {{"document_id", id}, {"path", "maps/a.cfg"}});
             Bench::good(save_file(file, "// another program\n", {.backups = 0}));
             b.failure("save_map", {{"document_id", id}});
             const json forced = b.call("save_map", {{"document_id", id}, {"overwrite", true}});
             check(fs::exists(path_from_utf8(forced["backup"].get<std::string>())), "there is no backup");
             b.edit(id, {{{"op", "set_key"}, {"id", b.world}, {"key", "message"}, {"value", "x"}}});
             b.failure("close_map", {{"document_id", id}});
             b.call("close_map", {{"document_id", id}, {"discard_changes", true}});
             b.failure("query_map", {{"document_id", id}, {"kind", "summary"}});
         }},
        {{"query_map", {"query_map"}},
         [](Bench& b) {
             const std::string id = b.map_with_box();
             b.edit(id, {{{"op", "add_entity"}, {"classname", "light"}, {"keys", {{"origin", "1 2 3"}}}}, {{"op", "add_entity"}, {"classname", "target_relay"}, {"keys", {{"target", "nobody"}}}}});
             const auto query = [&](json args) {
                 args["document_id"] = id;
                 return b.call("query_map", args);
             };
             const json summary = query({{"kind", "summary"}})["items"][0];
             check(summary["classes"]["light"] == 1 && summary["textures"]["common/caulk"] == 6, "the summary is wrong");
             check(query({{"kind", "entities"}, {"classname", "LIGHT"}})["total"] == 1, "the class filter is wrong");
             check(query({{"kind", "entities"}, {"key", "origin"}, {"value", "1 2 3"}})["total"] == 1, "the key filter is wrong");
             check(query({{"kind", "entities"}, {"offset", 1}, {"limit", 1}})["items"].size() == 1, "paging is wrong");
             check(query({{"kind", "objects"}, {"texture", "caulk"}, {"box", {{"min", {60, 0, 0}}, {"max", {99, 1, 1}}}}})["total"] == 1, "the box filter is wrong");
             check(query({{"kind", "objects"}, {"box", {{"min", {90, 0, 0}}, {"max", {99, 1, 1}}}}})["total"] == 0, "the box filter finds too much");
             check(query({{"kind", "objects"}, {"detail", true}})["items"][0]["sides"][0]["polygon"].size() == 4, "a side of the box is not a square");
             check(query({{"kind", "problems"}})["total"] == 1, "the missing target was not found");
             check(query({{"kind", "history"}})["total"] == 2, "the history is wrong");
         }},
        {{"edit_entities", {"apply_edits", "edit:add_entity", "edit:set_key", "edit:remove_key", "edit:move_to_entity"}},
         [](Bench& b) {
             const std::string id = b.map_with_box();
             const json made = b.edit(id, {{{"op", "add_entity"}, {"classname", "script_mover"}, {"as", "tank"}, {"keys", {{"targetname", "tank"}, {"speed", "10"}}}},
                                           {{"op", "move_to_entity"}, {"ids", {b.box}}, {"entity_id", "$tank"}},
                                           {{"op", "set_key"}, {"id", "$tank"}, {"key", "speed"}, {"value", "20"}},
                                           {{"op", "remove_key"}, {"id", "$tank"}, {"key", "targetname"}}});
             const json tank = b.entities(id)[1];
             check(tank["id"] == made["created"][0]["id"] && tank["brushes"] == 1, "the brush did not move to the entity");
             check(tank["keys"] == json({{"classname", "script_mover"}, {"speed", "20"}}), "the keys are wrong");
             b.failure("apply_edits", {{"document_id", id}, {"edits", {{{"op", "remove"}, {"ids", {b.box}}}, {{"op", "set_key"}, {"id", 999}, {"key", "a"}, {"value", "b"}}}}});
             check(b.objects(id).size() == 1, "a failed call still changed the map");
         }},
        {{"edit_brushes", {"edit:add_box", "edit:add_brush", "edit:translate", "edit:set_texture", "edit:set_layer", "edit:remove"}},
         [](Bench& b) {
             const std::string id = b.map_with_box();
             const auto side = [](json points) { return json{{"points", std::move(points)}, {"texture", "a/b"}}; };
             b.edit(id, {{{"op", "add_brush"}, {"sides", {side({{0, 0, 0}, {64, 0, 0}, {0, 64, 0}}), side({{0, 0, 0}, {0, 0, 64}, {64, 0, 0}}), side({{0, 0, 0}, {0, 64, 0}, {0, 0, 64}}), side({{64, 0, 0}, {0, 0, 64}, {0, 64, 0}})}}}});
             const json pyramid = b.objects(id, true)[1];
             check(pyramid["shape"] == "none" && pyramid["sides"][0]["polygon"].size() == 3, "the pyramid has the wrong shape");
             b.edit(id, {{{"op", "translate"}, {"ids", {b.box}}, {"offset", {0, 0, 32}}}, {{"op", "set_texture"}, {"ids", {b.box}}, {"texture", "new/one"}}, {{"op", "set_layer"}, {"ids", {b.box}}, {"layer", 0}}});
             const json box = b.objects(id)[0];
             check(near(box["bounds"]["min"][2], 32) && box["textures"] == json::array({"new/one"}), "the box did not change as asked");
             b.edit(id, {{{"op", "remove"}, {"ids", {b.box, pyramid["id"]}}}});
             check(b.objects(id).empty(), "the brushes are still there");
             b.failure("apply_edits", {{"document_id", id}, {"edits", {{{"op", "add_box"}, {"min", {0, 0, 0}}, {"max", {0, 8, 8}}, {"texture", "a"}}}}});
         }},
        {{"build", {"edit:add_shape", "edit:duplicate", "edit:turn", "edit:mirror", "edit:resize", "edit:carve", "edit:split", "edit:hollow", "edit:join", "edit:make_entity", "edit:set_detail", "edit:connect"}},
         [](Bench& b) {
             const std::string id = b.call("create_map")["document_id"];
             const auto count = [&](json box) { return b.call("query_map", {{"document_id", id}, {"kind", "objects"}, {"box", std::move(box)}})["total"].get<int>(); };
             const json made = b.edit(id, {{{"op", "add_shape"}, {"shape", "room"}, {"min", {0, 0, 0}}, {"max", {256, 256, 128}}, {"texture", "a/wall"}, {"floor", "a/floor"}, {"as", "room"}},
                                           {{"op", "resize"}, {"ids", {"$room"}}, {"axis", "x"}, {"end", "high"}, {"distance", 64}},
                                           {{"op", "carve"}, {"ids", {"$room"}}, {"min", {320, 96, 0}}, {"max", {336, 160, 112}}}})["created"];
             check(made.size() == 1, "a room is not one object");
             check(b.objects(id).size() == 8, "the wall did not become three brushes around the door");
             check(count({{"min", {322, 100, 4}}, {"max", {334, 156, 100}}}) == 0, "the door is not open");
             check(count({{"min", {322, 10, 4}}, {"max", {334, 80, 100}}}) == 1, "the wall beside the door is gone");
             const json parts = b.edit(id, {{{"op", "add_shape"}, {"shape", "block"}, {"min", {1000, 0, 0}}, {"max", {1064, 32, 32}}, {"texture", "a/b"}, {"as", "block"}},
                                            {{"op", "turn"}, {"ids", {"$block"}}, {"axis", "z"}, {"degrees", 90}, {"center", {1000, 0, 0}}},
                                            {{"op", "mirror"}, {"ids", {"$block"}}, {"axis", "x"}, {"center", {1000, 0, 0}}},
                                            {{"op", "split"}, {"ids", {"$block"}}, {"normal", {0, 1, 0}}, {"distance", 16}, {"as", "half"}}})["created"];
             check(parts.size() == 3 && count({{"min", {1001, 1, 1}}, {"max", {1031, 63, 31}}}) == 2, "turning, mirroring or splitting went wrong");
             const json joined = b.edit(id, {{{"op", "join"}, {"ids", {parts[1]["id"], parts[2]["id"]}}, {"as", "whole"}},
                                             {{"op", "duplicate"}, {"ids", {"$whole"}}, {"offset", {0, 0, 512}}, {"as", "copy"}},
                                             {{"op", "set_detail"}, {"ids", {"$copy"}}, {"detail", true}},
                                             {{"op", "make_entity"}, {"ids", {"$copy"}}, {"classname", "func_door"}, {"as", "door"}},
                                             {{"op", "hollow"}, {"ids", {"$whole"}}, {"thickness", 4}},
                                             {{"op", "add_entity"}, {"classname", "trigger_multiple"}, {"as", "trigger"}},
                                             {{"op", "connect"}, {"id", "$trigger"}, {"entity_id", "$door"}}});
             check(count({{"min", {900, 0, 0}}, {"max", {1100, 100, 40}}}) == 6, "the hollow block does not have six walls");
             const json entities = b.entities(id);
             const auto by_class = [&](const char* name) { return *std::find_if(entities.begin(), entities.end(), [&](const json& e) { return e["classname"] == name; }); };
             check(by_class("func_door")["keys"]["targetname"] == by_class("trigger_multiple")["keys"]["target"], "the trigger does not start the door");
             for (const char* shape : {"ramp", "stairs", "spiral_stairs", "cylinder", "cone", "arch", "ball", "rock", "curved_sheet", "curved_pipe", "curved_corner", "curved_half", "curved_cone"})
                 b.edit(id, {{{"op", "add_shape"}, {"shape", shape}, {"min", {0, 1000, 0}}, {"max", {128, 1128, 128}}, {"texture", "a/b"}, {"heading", "north"}}});
             b.failure("apply_edits", {{"document_id", id}, {"edits", {{{"op", "carve"}, {"ids", {made[0]["id"]}}, {"min", {5000, 0, 0}}, {"max", {5008, 8, 8}}}}}});
         }},
        {{"undo_redo", {"undo", "redo"}},
         [](Bench& b) {
             const std::string id = b.map_with_box();
             b.edit(id, {{{"op", "remove"}, {"ids", {b.box}}}});
             check(b.call("undo", {{"document_id", id}})["stats"]["brushes"] == 1, "undo did not bring the brush back");
             check(b.call("redo", {{"document_id", id}})["stats"]["brushes"] == 0, "redo did not remove the brush");
             const json all = b.call("undo", {{"document_id", id}, {"steps", 10}});
             check(all["labels"].size() == 2 && all["modified"] == false, "undoing everything did not reach the start");
             b.failure("undo", {{"document_id", id}});
         }},
        {{"roundtrip_file", {"roundtrip_file"}},
         [](Bench& b) {
             Bench::good(save_file(b.folder() / "project" / "odd.map",
                                   "// note\r\n{\r\n\"classname\" \"worldspawn\"\r\n{\r\nterrainDef\r\n{\r\nx\r\n}\r\n}\r\n{\r\n( 0 0 0 ) ( 1 0 0 ) ( 0 1 0 ) a 0.10 0 0 1 1 0 0 0\r\n}\r\n}"));
             const json result = b.call("roundtrip_file", {{"path", "odd.map"}});
             check(result["ok"] == true, "the file did not survive");
             check(result["stats"]["unknown_blocks"] == 1, "the unknown block was not kept");
         }},
        {{"list_script_nodes", {"list_script_nodes"}},
         [](Bench& b) {
             const json found = b.call("list_script_nodes", {{"query", "wait"}, {"kind", "action"}});
             check(found["total"].get<int>() >= 1 && found["nodes"][0]["name"] == "wait" && !found["nodes"][0]["settings"].empty(), "waiting is not found");
             const auto total = [&](const char* game) { return b.call("list_script_nodes", {{"game", game}, {"limit", 1}})["total"].get<int>(); };
             check(total("etlegacy") > 100 && total("et260b") > 100 && total("etlegacy") != total("et260b"), "the lists of the two games are wrong");
             const json flow = b.call("list_script_nodes", {{"kind", "flow"}, {"query", "branch"}})["nodes"];
             check(!flow.empty() && flow[0]["out_pins"].size() == 2, "the flow nodes have no pins");
         }},
        {{"scripts", {"import_script", "compile_graph", "validate_script", "simulate_event"}},
         [](Bench& b) {
             const std::string script = "// my gate\ngame_manager\n{\n\tspawn\n\t{\n\t\tglobalaccum 1 set 0 // none yet\n\t}\n}\n\ngate\n{\n\ttrigger open\n\t{\n\t\twait 1000\n\t\taccum 0 inc 1\n\t}\n}\n";
             Bench::good(save_file(b.folder() / "project" / "maps" / "gate.script", script));
             const json read = b.call("import_script", {{"path", "maps/gate.script"}});
             check(read["unchanged_when_saved"] == true && read["errors"] == 0 && read["script_names"] == json::array({"game_manager", "gate"}), "the script was not read right");
             check(b.call("compile_graph", {{"graph", read["graph"]}})["script"] == script, "the graph does not give the same script");
             check(b.call("roundtrip_file", {{"path", "maps/gate.script"}})["ok"] == true, "the script file did not survive");

             const json run = b.call("simulate_event", {{"path", "maps/gate.script"}, {"seconds", 5}, {"events", {{{"script_name", "gate"}, {"event", "trigger"}, {"param", "open"}, {"time", 1}}}}});
             check(run["numbers"]["gate"][0] == 1 && run["stopped_by_error"] == false, "the test run did not count");
             check(std::any_of(run["steps"].begin(), run["steps"].end(), [](const json& s) { return s["kind"] == "waiting" && s["line"] == 14; }), "the test run did not wait in line 14");
             b.failure("simulate_event", {{"path", "maps/gate.script"}, {"events", {{{"script_name", "nobody"}, {"event", "death"}}}}});

             // A new graph, with a flow node and a named number.
             json graph{{"nodes", {{{"id", 1}, {"kind", "event"}, {"name", "trigger"}, {"block", "gate"}, {"args", {"try"}}},
                                   {{"id", 2}, {"kind", "flow"}, {"name", "branch"}, {"args", {"$opened", "==", "0"}}},
                                   {{"id", 3}, {"kind", "action"}, {"name", "wm_announce"}, {"args", {"The gate opens!"}}}}},
                        {"wires", {{1, 0, 2, 0}, {2, 0, 3, 0}}},
                        {"variables", {{{"name", "opened"}, {"owner", "gate"}}}}};
             const json made = b.call("compile_graph", {{"graph", graph}, {"save_as", "maps/new.script"}});
             check(made["errors"] == 0 && made["script"].get<std::string>().find("wm_announce \"The gate opens!\"") != std::string::npos && made["numbers"].size() == 1, "the new graph is wrong: " + made.dump());
             check(fs::exists(b.folder() / "project" / "maps" / "new.script.graph"), "the graph was not saved");
             check(b.call("import_script", {{"path", "maps/new.script"}})["graph"]["variables"].size() == 1, "the saved graph lost its number");
             b.failure("compile_graph", {{"text", script}, {"save_as", "maps/new.script"}});
             b.failure("compile_graph", {{"graph", graph}, {"save_as", "../new.script"}});
             graph["wires"].push_back({1, 0, 3, 0});
             b.failure("compile_graph", {{"graph", graph}});

             const json bad = b.call("validate_script", {{"text", "gate\n{\n\tspawn\n\t{\n\t\tnot_an_action 1\n\t}\n}\n"}});
             check(bad["loads"] == false && bad["problems"][0]["line"] == 5, "the unknown action was not found");
             b.failure("compile_graph", {{"text", "gate\n{\n\tspawn\n\t{\n\t\tnot_an_action 1\n\t}\n}\n"}, {"save_as", "maps/bad.script"}});
             check(!fs::exists(b.folder() / "project" / "maps" / "bad.script"), "a script with mistakes was saved");

             FakeEditor editor;
             auto catalogue = ScriptCatalogue::load(b.config().program_folder / "data" / "catalogue");
             if (!catalogue) throw std::runtime_error(catalogue.error().text());
             editor.catalogue = std::make_shared<const ScriptCatalogue>(std::move(*catalogue));
             b.failure("compile_graph", {{"text", script}, {"in_editor", true}});
             b.attach(&editor);
             check(b.call("compile_graph", {{"document_id", "editor"}, {"text", script}, {"in_editor", true}})["changed_editor"] == true, "the editor did not take the script");
             check(b.call("import_script", {{"document_id", "editor"}})["script_names"].size() == 2, "the script of the editor cannot be read");
             b.call("undo", {{"document_id", "editor"}, {"script", true}});
             check(b.call("import_script", {{"document_id", "editor"}})["node_count"] == 0, "undo did not take the script back");
             b.call("redo", {{"document_id", "editor"}, {"script", true}});
             check(!b.call("save_map", {{"document_id", "editor"}, {"path", "maps/both.map"}}).contains("script_problem"), "the script was not saved");
             const auto saved = read_file(b.folder() / "project" / "maps" / "both.script", 100000);
             check(saved && *saved == script, "the script was not saved with its map");
         }},
        {{"compile_map", {"compile_map"}},

         [](Bench& b) {
             if (find_compiler(b.config().profiles[0], b.config().program_folder).empty()) throw Skip{"q3map2 is not beside this program"};
             const std::string id = b.call("create_map")["document_id"];
             b.edit(id, {{{"op", "add_shape"}, {"shape", "room"}, {"min", {-128, -128, 0}}, {"max", {128, 128, 128}}, {"texture", "self_test/wall"}, {"as", "room"}},
                         {{"op", "add_entity"}, {"classname", "info_player_deathmatch"}, {"keys", {{"origin", "0 0 32"}}}}});
             const json good = b.finish(b.call("compile_map", {{"document_id", id}, {"profile", "test"}, {"name", "Test Room"}, {"make_playable", true}, {"from_scratch", true}}));
             check(good["ok"] == true && good["leaked"] == false, "the closed room did not compile: " + good.dump());
             check(fs::exists(path_from_utf8(good["bsp"].get<std::string>())) && good["bsp"].get<std::string>().find(path_to_utf8(b.folder())) == 0, "the map is not in the home folder");
             b.edit(id, {{{"op", "carve"}, {"ids", {2}}, {"min", {-32, -32, 100}}, {"max", {32, 32, 200}}}});
             const json open = b.finish(b.call("compile_map", {{"document_id", id}, {"profile", "test"}, {"name", "Test Room"}}));
             check(open["leaked"] == true && open["leak_line"].size() >= 2, "the hole was not found");
         }},
        {{"launch_game", {"launch_game"}},
         [](Bench& b) {
             const json args{{"profile", "test"}, {"map", "room"}};
             check(b.failure("launch_game", args).find("turned off") != std::string::npos, "it starts without permission");
             b.attach(nullptr, true);
             b.failure("launch_game", {{"profile", "test"}, {"map", "../room +exec x"}});
             b.failure("launch_game", {{"profile", "none"}, {"map", "room"}});
             const json result = b.finish(b.call("launch_game", args));
             check(result.contains("exit_code"), "the program did not run");
         }},
        {{"editor", {"list_editor_actions", "invoke_editor_action", "capture_frame_stats", "take_screenshot", "compare_screenshot"}},
         [](Bench& b) {
             for (const char* tool : {"list_editor_actions", "capture_frame_stats", "take_screenshot"}) b.failure(tool, json::object());
             FakeEditor editor;
             b.attach(&editor);
             check(b.call("get_capabilities")["mode"] == "attached" && b.call("get_status")["editor"]["modified"] == false, "the editor is not there");
             b.edit("editor", {{{"op", "add_box"}, {"min", {0, 0, 0}}, {"max", {64, 64, 64}}, {"texture", "a/b"}}});
             check(editor.changes == 1 && editor.document().history().position() == 1, "the edit did not reach the editor");
             check(b.objects("editor").size() == 1 && b.call("query_map", {{"document_id", "editor"}, {"kind", "history"}})["total"] == 1, "the map of the editor cannot be read");
             b.failure("save_map", {{"document_id", "editor"}});
             check(b.call("save_map", {{"document_id", "editor"}, {"path", "maps/shown.map"}})["modified"] == false && !editor.document().history().modified(), "saving did not reach the editor");
             b.failure("close_map", {{"document_id", "editor"}});
             b.failure("open_map", {{"path", "maps/shown.map"}, {"in_editor", true}});
             check(b.call("list_editor_actions")["actions"].size() == 1, "the commands are missing");
             const json undone = b.call("invoke_editor_action", {{"id", "edit.undo"}});
             check(undone["changes"].size() == 1 && undone["modified"] == true, "the command did nothing");
             b.failure("invoke_editor_action", {{"id", "none"}});
             check(b.call("capture_frame_stats", {{"frames", 25}})["frames"] == 25, "the frame count is wrong");
             b.call("take_screenshot");
             check(b.content.size() == 2 && b.content[1]["type"] == "image", "there is no picture");
             b.call("take_screenshot", {{"save_as", "one.png"}});
             b.failure("take_screenshot", {{"save_as", "one.png"}});
             b.call("take_screenshot", {{"save_as", "two.png"}, {"from", {0, 0, 0}}});
             check(b.call("compare_screenshot", {{"before", "one.png"}, {"after", "one.png"}})["same"] == true, "a picture differs from itself");
             const json other = b.call("compare_screenshot", {{"before", "one.png"}, {"after", "two.png"}, {"save_as", "diff.png"}});
             check(other["same"] == false && other["area"] == json::array({0, 0, 1, 1}) && fs::exists(b.folder() / "project" / "diff.png"), "the difference is wrong");
             check(b.failure("launch_game", {{"profile", "test"}, {"map", "room"}}).find("Preferences") != std::string::npos, "the game starts without permission");
         }},
        {{"waypoints", {"load_waypoints", "generate_waypoints", "validate_waypoints", "find_route"}},
         [](Bench& b) {
             const std::string doc = b.call("create_map")["document_id"];
             const auto spawn = [](const char* team, const char* at) { return json{{"op", "add_entity"}, {"classname", team}, {"keys", {{"origin", at}}}}; };
             b.edit(doc, {{{"op", "add_box"}, {"min", {-512, -512, -16}}, {"max", {512, 512, 0}}, {"texture", "a/b"}}, spawn("team_CTF_redspawn", "-400 0 32"), spawn("team_CTF_bluespawn", "400 0 32")});
             b.failure("generate_waypoints", {{"document_id", doc}}); // it has no file
             b.call("save_map", {{"document_id", doc}, {"path", "bots.map"}});
             const json made = b.finish(b.call("generate_waypoints", {{"document_id", doc}, {"suggest_goals", true}}));
             check(made["added"].get<int>() > 4 && fs::exists(b.folder() / "project" / "bots.way"), "no waypoints were made");
             const json read = b.call("load_waypoints", {{"path", "bots.way"}});
             check(read["waypoints"] == made["waypoints"] && read["points"].size() == read["waypoints"].get<std::size_t>(), "the file has other waypoints");
             check(b.call("validate_waypoints", {{"document_id", doc}})["errors"] == 0, "the waypoints have errors");
             const json route = b.call("find_route", {{"path", "bots.map"}, {"from", {-400, 0, 24}}, {"to", {400, 0, 24}}, {"team", "axis"}});
             check(route["found"] == true && route["length"].get<double>() > 500, "there is no route");
             b.failure("find_route", {{"path", "bots.map"}, {"from", "NOTHING"}, {"to", {0, 0, 0}}});
             check(b.call("roundtrip_file", {{"path", "bots.way"}})["ok"] == true, "the file does not come back the same");
         }},
        {{"jobs", {"cancel_job"}},
         [](Bench& b) {
             const json job = b.call("run_benchmark", {{"names", {"undo_1_brush_l", "drag_1_brush_l", "open_map_l"}}, {"samples", 1000}});
             b.call("cancel_job", {{"job_id", job["job_id"]}});
             for (int i = 0; i < 120; ++i) {
                 const json state = b.call("get_job", {{"job_id", job["job_id"]}, {"wait_ms", 1000}})["state"];
                 check(state != "succeeded", "the job finished in spite of the cancellation");
                 if (state == "cancelled" || state == "failed") return;
             }
             throw std::runtime_error("the job did not stop");
         }},
        {{"benchmarks", {"list_benchmarks", "run_benchmark", "compare_benchmarks"}},
         [](Bench& b) {
             check(b.call("list_benchmarks")["benchmarks"].size() >= 5, "benchmarks are missing");
             json started;
             // Another run may be active, for example when a client started one.
             started = b.call("run_benchmark", {{"names", {"undo_1_brush_l"}}, {"samples", 5}, {"save_as", "bench.json"}});
             json result;
             try {
                 result = b.finish(started);
             } catch (const std::exception& e) {
                 if (std::string(e.what()).find("already running") != std::string::npos) throw Skip{"another benchmark is running"};
                 throw;
             }
             check(result["results"][0]["samples"] == 5, "the sample count is wrong");
             const json same = b.call("compare_benchmarks", {{"before", "bench.json"}, {"after", started["job_id"]}});
             check(same["slower"].empty() && same["rows"].size() == 1, "a result differs from itself");
             result["build_type"] = "other";
             Bench::good(save_file(b.folder() / "project" / "other.json", result.dump()));
             b.failure("compare_benchmarks", {{"before", "other.json"}, {"after", "bench.json"}});
             b.call("compare_benchmarks", {{"before", "other.json"}, {"after", "bench.json"}, {"force", true}});
         }},
        {{"self_test", {"run_self_test"}},
         [](Bench& b) {
             const json result = b.finish(b.call("run_self_test", {{"names", {"undo_redo"}}}));
             check(result["passed"] == 1 && result["failed"] == 0, "the inner run did not pass");
         }},
    };
    return list;
}

} // namespace

const std::vector<SelfTest>& self_tests() {
    static const std::vector<SelfTest> list = [] {
        std::vector<SelfTest> out;
        for (const Entry& entry : entries()) out.push_back(entry.test);
        return out;
    }();
    return list;
}

std::vector<std::string> uncovered() {
    std::vector<std::string> wanted;
    for (const Tool& tool : all_tools()) wanted.push_back(tool.name);
    for (const std::string& op : edit_operations()) wanted.push_back("edit:" + op);
    std::erase_if(wanted, [](const std::string& name) {
        return std::any_of(self_tests().begin(), self_tests().end(), [&](const SelfTest& t) { return std::find(t.covers.begin(), t.covers.end(), name) != t.covers.end(); });
    });
    return wanted;
}

json run_self_tests(const std::vector<std::string>& names, Job* job) {
    json tests = json::array();
    std::map<std::string, int> count{{"pass", 0}, {"fail", 0}, {"skipped", 0}};
    const auto add = [&](const std::string& name, const std::vector<std::string>& covers, const char* outcome, const std::string& reason, double ms) {
        json item{{"name", name}, {"covers", covers}, {"outcome", outcome}, {"ms", ms}};
        if (!reason.empty()) item["reason"] = reason;
        tests.push_back(std::move(item));
        ++count[outcome];
    };
    std::size_t done = 0;
    for (const Entry& entry : entries()) {
        if (!names.empty() && std::find(names.begin(), names.end(), entry.test.name) == names.end()) continue;
        if (job) {
            if (job->cancel_requested()) break;
            job->report(static_cast<float>(done++) / static_cast<float>(names.empty() ? entries().size() : names.size()), entry.test.name);
        }
        const auto start = std::chrono::steady_clock::now();
        const auto ms = [&] { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count(); };
        try {
            Bench bench;
            entry.run(bench);
            add(entry.test.name, entry.test.covers, "pass", "", ms());
        } catch (const Skip& skip) {
            add(entry.test.name, entry.test.covers, "skipped", skip.reason, ms());
        } catch (const std::exception& e) {
            add(entry.test.name, entry.test.covers, "fail", e.what(), ms());
        }
    }
    if (names.empty()) {
        const auto missing = uncovered();
        std::string list;
        for (const std::string& name : missing) list += (list.empty() ? "" : ", ") + name;
        add("coverage", {}, missing.empty() ? "pass" : "fail", missing.empty() ? "" : "no self-test uses: " + list, 0);
        for (const PlannedTool& tool : planned_tools()) {
            add(tool.name, {tool.name}, "skipped", "Planned for milestone " + std::to_string(tool.milestone) + ".", 0);
        }
    }
    return {{"ok", count["fail"] == 0}, {"passed", count["pass"]}, {"failed", count["fail"]}, {"skipped", count["skipped"]}, {"tests", tests}};
}

} // namespace spline::mcp
