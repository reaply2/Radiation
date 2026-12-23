#include "bench/runner.h"
#include "mcp/self_test.h"
#include "mcp/server.h"
#include "temp_dir.h"
#include "vfs/shader_index.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

using namespace spline;
using namespace spline::mcp;

namespace {

struct Session {
    Session() {
        std::filesystem::create_directories(dir / "project");
        WorkspaceConfig config;
        config.roots = {dir / "project"};
        workspace = std::move(*Workspace::open(config));
        server = std::make_unique<Server>(*workspace);
        server->check_outputs(true);
    }
    json raw(const std::string& message) {
        const auto reply = server->handle(message);
        return reply ? json::parse(*reply) : json();
    }
    json send(const std::string& method, json params = json::object(), bool modern = true, json id = 1) {
        if (modern) params["_meta"] = {{"io.modelcontextprotocol/protocolVersion", "2026-07-28"}, {"io.modelcontextprotocol/clientCapabilities", json::object()}};
        return raw(json{{"jsonrpc", "2.0"}, {"id", std::move(id)}, {"method", method}, {"params", params}}.dump());
    }
    TempDir dir;
    std::unique_ptr<Workspace> workspace;
    std::unique_ptr<Server> server;
};

} // namespace

TEST_CASE("The 2026-07-28 protocol needs no handshake", "[mcp]") {
    Session s;
    const json discover = s.send("server/discover")["result"];
    CHECK(discover["resultType"] == "complete");
    CHECK(discover["supportedVersions"] == json::array({"2026-07-28"}));
    CHECK(discover["_meta"]["io.modelcontextprotocol/serverInfo"]["name"] == "spline-mcp");
    CHECK(discover.contains("ttlMs"));
    CHECK(discover.contains("cacheScope"));
    const json list = s.send("tools/list")["result"];
    CHECK(list["tools"].size() == all_tools().size());
    for (const json& tool : list["tools"]) {
        INFO(tool["name"]);
        CHECK(tool["inputSchema"]["type"] == "object");
        CHECK(tool["outputSchema"]["type"] == "object");
        CHECK(tool["annotations"].contains("readOnlyHint"));
        CHECK(tool["annotations"].contains("destructiveHint"));
        CHECK_FALSE(tool["description"].get<std::string>().empty());
    }
    const json call = s.send("tools/call", {{"name", "get_status"}, {"arguments", json::object()}}, true, "text id");
    CHECK(call["id"] == "text id");
    CHECK(call["result"]["isError"] == false);
    CHECK(json::parse(call["result"]["content"][0]["text"].get<std::string>()) == call["result"]["structuredContent"]);
}

TEST_CASE("Requests without a usable version are refused", "[mcp]") {
    Session s;
    CHECK(s.send("tools/list", json::object(), false)["error"]["code"] == -32602);
    json meta{{"io.modelcontextprotocol/protocolVersion", "2099-01-01"}, {"io.modelcontextprotocol/clientCapabilities", json::object()}};
    const json wrong = s.raw(json{{"jsonrpc", "2.0"}, {"id", 5}, {"method", "tools/list"}, {"params", {{"_meta", meta}}}}.dump());
    CHECK(wrong["error"]["code"] == -32022);
    CHECK(wrong["error"]["data"]["supported"] == json::array({"2026-07-28"}));
    CHECK(wrong["error"]["data"]["requested"] == "2099-01-01");
    meta = {{"io.modelcontextprotocol/protocolVersion", "2026-07-28"}};
    CHECK(s.raw(json{{"jsonrpc", "2.0"}, {"id", 5}, {"method", "tools/list"}, {"params", {{"_meta", meta}}}}.dump())["error"]["code"] == -32602);
}

TEST_CASE("Older clients can use initialize", "[mcp]") {
    Session s;
    const json hello = s.send("initialize", {{"protocolVersion", "2025-11-25"}, {"capabilities", json::object()}, {"clientInfo", {{"name", "test"}, {"version", "1"}}}}, false)["result"];
    CHECK(hello["protocolVersion"] == "2025-11-25");
    CHECK(hello["serverInfo"]["name"] == "spline-mcp");
    CHECK_FALSE(hello.contains("resultType"));
    CHECK(s.raw(R"({"jsonrpc":"2.0","method":"notifications/initialized"})").is_null());
    CHECK(s.send("ping", json::object(), false)["result"] == json::object());
    CHECK(s.send("tools/list", json::object(), false)["result"]["tools"].size() == all_tools().size());
    CHECK(s.send("tools/call", {{"name", "get_status"}}, false)["result"]["isError"] == false);
}

TEST_CASE("Bad messages get the right error", "[mcp]") {
    Session s;
    CHECK(s.raw("{oops")["error"]["code"] == -32700);
    CHECK(s.raw("{oops")["id"].is_null());
    CHECK(s.raw("[]")["error"]["code"] == -32600);
    CHECK(s.raw("{\"id\":1,\"method\":\"ping\"}")["error"]["code"] == -32600);
    CHECK(s.raw(R"({"jsonrpc":"2.0","id":1.5,"method":"x"})")["error"]["code"] == -32600);
    CHECK(s.raw(R"({"jsonrpc":"2.0","id":1,"method":7})")["error"]["code"] == -32600);
    CHECK(s.raw(R"({"jsonrpc":"2.0","id":1,"method":"x","params":[1]})")["error"]["code"] == -32602);
    CHECK(s.raw(R"({"jsonrpc":"2.0","id":1,"result":{}})").is_null());
    CHECK(s.send("resources/list")["error"]["code"] == -32601);
    CHECK(s.send("tools/call", {{"name", "nope"}})["error"]["code"] == -32602);
    CHECK(s.send("tools/call", {{"name", "launch_game"}})["error"]["message"].get<std::string>().find("milestone 4") != std::string::npos);
    CHECK(s.send("tools/call", json::object())["error"]["code"] == -32602);
    const json wrong = s.send("tools/call", {{"name", "open_map"}, {"arguments", {{"file", "x"}}}})["result"];
    CHECK(wrong["isError"] == true);
    CHECK_FALSE(wrong.contains("structuredContent"));
    CHECK(s.send("tools/call", {{"name", "open_map"}, {"arguments", 5}})["result"]["isError"] == true);
    std::string deep(100000, '[');
    CHECK(s.raw(deep)["error"]["code"] == -32700);
}

TEST_CASE("A cancelled request gets no answer", "[mcp]") {
    Session s;
    s.server->note_cancellation(R"({"jsonrpc":"2.0","method":"notifications/cancelled","params":{"requestId":7}})");
    CHECK(s.send("server/discover", json::object(), true, 7).is_null());
    CHECK(s.send("server/discover", json::object(), true, 8).contains("result"));
}

TEST_CASE("Tools stay inside the configured folders", "[mcp][security]") {
    TempDir dir;
    dir.write("project/maps/ok.map", "x");
    dir.write("project/game/etmain/pak0.pk3", "x");
    dir.write("project/game/etmain/maps/readme.txt", "x");
    dir.write("project-other/secret.map", "x");
    dir.write("assets/a.map", "x");
    WorkspaceConfig config;
    config.roots = {dir / "project"};
    config.assets = {dir / "assets"};
    GameProfile profile;
    profile.name = "g";
    profile.base_path = dir / "project/game";
    config.profiles = {profile};
    const auto ws = std::move(*Workspace::open(config));
    CHECK(ws->readable("maps/ok.map"));
    CHECK(ws->readable(path_to_utf8(dir / "assets/a.map")));
    CHECK(ws->writable("maps/new.map", ".map"));
    CHECK(ws->writable("maps/../b.map", ".map"));
    for (const char* bad : {"../project-other/secret.map", "maps/../../x.map", "", "C:/Windows/win.ini", "/etc/passwd", "a\nb.map"}) {
        INFO(bad);
        CHECK_FALSE(ws->readable(bad));
        CHECK_FALSE(ws->writable(bad, ".map"));
    }
    CHECK_FALSE(ws->writable(path_to_utf8(dir / "assets/a.map"), ".map"));
    CHECK_FALSE(ws->writable("maps/ok.txt", ".map"));
    CHECK_FALSE(ws->writable("game/etmain/maps/x.map", ".map")); // the install is read-only
#if defined(_WIN32)
    CHECK_FALSE(ws->readable("maps/ok.map:stream"));
    CHECK_FALSE(ws->readable("//server/share/a.map"));
    CHECK_FALSE(ws->readable("\\\\?\\C:\\a.map"));
#else
    std::filesystem::create_symlink(dir / "project-other", dir / "project/link");
    CHECK_FALSE(ws->readable("link/secret.map"));
#endif
    // Unless the project folder is a folder inside the install, chosen on purpose.
    config.roots = {dir / "project/game/etmain/maps"};
    CHECK((*Workspace::open(config))->writable("x.map", ".map"));
    config.roots = {dir / "nothing"};
    CHECK_FALSE(Workspace::open(config));
}

TEST_CASE("Profiles come from a file", "[mcp]") {
    TempDir dir;
    dir.write("ok.json", R"({"profiles": [ // comments are fine
        {"name": "Legacy", "game": "etlegacy", "base_path": "C:/ET", "mod": "legacy"}]})");
    const auto profiles = read_profiles(dir / "ok.json");
    REQUIRE(profiles);
    CHECK((*profiles)[0].mod == "legacy");
    dir.write("bad.json", R"({"profiles": [{"name": "x", "game": "quake", "base_path": ""}]})");
    CHECK(read_profiles(dir / "bad.json").error().message.find("game") != std::string::npos);
    dir.write("worse.json", "{");
    CHECK_FALSE(read_profiles(dir / "worse.json"));
}

TEST_CASE("Text that is not UTF-8 does not break an answer", "[mcp]") {
    Session s;
    s.dir.write("project/old.map", "{\n\"classname\" \"worldspawn\"\n\"message\" \"M\xFChle\"\n}\n");
    const json opened = s.send("tools/call", {{"name", "open_map"}, {"arguments", {{"path", "old.map"}}}})["result"];
    REQUIRE(opened["isError"] == false);
    const json args{{"document_id", opened["structuredContent"]["document_id"]}, {"kind", "entities"}};
    const json found = s.send("tools/call", {{"name", "query_map"}, {"arguments", args}});
    CHECK(found["result"]["structuredContent"]["items"][0]["keys"]["message"] == "M\xEF\xBF\xBDhle");
    const json saved = s.send("tools/call", {{"name", "save_map"}, {"arguments", {{"document_id", args["document_id"]}}}});
    CHECK(saved["result"]["isError"] == false);
    CHECK(s.dir.read("project/old.map").find("M\xFChle") != std::string::npos);
}

TEST_CASE("Every tool and edit operation has a self-test, and they pass", "[mcp][self_test]") {
    CHECK(uncovered().empty());
    const json result = run_self_tests({}, nullptr);
    for (const json& test : result["tests"]) {
        if (test["outcome"] == "fail") FAIL_CHECK(test["name"].get<std::string>() << ": " << test["reason"].get<std::string>());
    }
    CHECK(result["ok"] == true);
}

TEST_CASE("Benchmark results compare only like with like", "[bench]") {
    const auto make = [](const char* build, double ms) {
        return json{{"commit", "c"}, {"build_type", build}, {"sanitizer", ""}, {"compiler", "x"}, {"driver", "none"}, {"hardware", {{"fingerprint", "f"}}},
                    {"results", json::array({{{"name", "a"}, {"median_ms", ms}}})}};
    };
    CHECK((*bench::compare(make("release", 10), make("release", 10.9), false))["slower"].empty());
    CHECK((*bench::compare(make("release", 10), make("release", 11.5), false))["slower"] == json::array({"a"}));
    CHECK(bench::compare(make("release", 10), make("debug", 10), false).error().code == ErrorCode::conflict);
    CHECK(bench::compare(make("release", 10), make("debug", 10), true));
    CHECK_FALSE(bench::compare(json::object(), json::object(), true));
    const std::vector<double> values{1, 2, 3, 4, 5, 6, 7, 8, 9, 10};
    CHECK(bench::percentile(values, 0.5) == 5);
    CHECK(bench::percentile(values, 0.95) == 10);
    CHECK(bench::percentile({}, 0.5) == 0);
}

TEST_CASE("Shader scripts give their names", "[vfs]") {
    const auto names = shader_names("// c { \ntextures/a/b\n{\n\tqer_editorimage x\n\t{\n\tmap $lightmap // }\n\t}\n}\n/* skip\n{ */ \"textures/c d\"\n{\n}\ntextures/last{\n{\n}");
    REQUIRE(names);
    CHECK(*names == std::vector<std::string>{"textures/a/b", "textures/c d", "textures/last{"});
    CHECK_FALSE(shader_names("a\n{\n"));
    CHECK_FALSE(shader_names("}"));
}
