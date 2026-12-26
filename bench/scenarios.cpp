#include "bench/scenarios.h"

#include "bench/script_graph.h"
#include "bots/nav_generate.h"
#include "bots/routes.h"
#include "core/platform.h"
#include "map/brush_geometry.h"
#include "map/check.h"
#include "map/edit.h"
#include "map/generate.h"
#include "map/io.h"
#include "script/script_file.h"
#include "script/simulate.h"
#include "script/text_sync.h"
#include "vfs/pk3_writer.h"
#include "vfs/vfs.h"

#include <chrono>
#include <memory>
#include <random>
#include <stdexcept>

namespace spline::bench {
namespace {

namespace fs = std::filesystem;

template <class Body>
double time_ms(const Body& body) {
    const auto start = std::chrono::steady_clock::now();
    body();
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
}

template <class T>
void require(const Result<T>& result) {
    if (!result) throw std::runtime_error(result.error().text());
}

// A folder that goes away with the scenario.
struct Folder {
    Folder() : path(fs::temp_directory_path() / ("spline_bench_" + std::to_string(std::random_device{}()))) { fs::create_directories(path); }
    ~Folder() {
        std::error_code ec;
        fs::remove_all(path, ec);
    }
    Folder(const Folder&) = delete;
    Folder& operator=(const Folder&) = delete;
    fs::path path;
};

std::shared_ptr<MapDocument> document(char size) {
    auto parsed = parse_map(write_map(generate_test_map(test_map_size(size))));
    require(parsed);
    return std::make_shared<MapDocument>(std::move(parsed->map));
}

std::vector<ObjectId> world_brushes(const MapDocument& doc, std::size_t count) {
    std::vector<ObjectId> ids;
    for (const PrimitivePtr& p : doc.content().entities[0].primitives) {
        if (p->brush() && ids.size() < count) ids.push_back(p->id);
    }
    return ids;
}

std::function<double()> open_map(char size) {
    auto folder = std::make_shared<Folder>();
    const fs::path file = folder->path / "map.map";
    require(save_file(file, write_map(generate_test_map(test_map_size(size)))));
    return [folder, file] {
        return time_ms([&] {
            const auto loaded = load_map_file(file);
            require(loaded);
        });
    };
}

// Undo and redo alternate, and every sample times one of them.
std::function<double()> undo_redo(std::size_t brushes) {
    auto doc = document('L');
    MapEdit edit(*doc, "Move");
    require(edit.translate(world_brushes(*doc, brushes), {8, 0, 0}));
    edit.commit();
    return [doc, undo = false]() mutable {
        undo = !undo;
        return time_ms([&] { undo ? doc->history().undo() : doc->history().redo(); });
    };
}

// The work the editor does for one mouse move while brushes are dragged.
std::function<double()> drag(std::size_t brushes) {
    auto doc = document('L');
    return [doc, ids = world_brushes(*doc, brushes)] {
        return time_ms([&] {
            MapEdit edit(*doc, "Move");
            require(edit.translate(ids, {1, 0, 0}));
            for (const ObjectId id : ids) {
                const auto at = doc->locate(id);
                if (!build_shape(*doc->content().entities[at.entity].primitives[at.primitive]->brush()).usable()) {
                    throw std::runtime_error("a brush lost its shape");
                }
            }
            edit.commit();
        });
    };
}

std::shared_ptr<Folder> asset_folder(std::size_t count) {
    static const char* const folders[] = {"textures/walls", "textures/wood", "textures/metal_misc", "models/furniture", "sound/world", "scripts"};
    static const char* const words[] = {"brick", "dark", "plank", "rust", "door", "window", "trim", "chair", "wall", "stone", "snow", "sand"};
    static const char* const endings[] = {".tga", ".jpg", ".md3", ".wav", ".shader"};
    std::mt19937 random(7);
    Pk3Writer pak;
    for (std::size_t i = 0; i < count; ++i) {
        const std::string name = std::string(folders[random() % 6]) + "/" + words[random() % 12] + "_" + words[random() % 12] + "_" +
                                 std::to_string(i) + endings[random() % 5];
        require(pak.add(name, ""));
    }
    auto folder = std::make_shared<Folder>();
    fs::create_directories(folder->path / "etmain");
    require(save_file(folder->path / "etmain" / "pak0.pk3", pak.finish(), {.backups = 0}));
    return folder;
}

std::shared_ptr<const Vfs> mount(const Folder& folder) {
    GameProfile profile;
    profile.base_path = folder.path;
    auto vfs = Vfs::mount(profile);
    require(vfs);
    return *vfs;
}

std::shared_ptr<const ScriptCatalogue> script_catalogue() {
    auto loaded = ScriptCatalogue::load(executable_path().parent_path() / "data" / "catalogue");
    require(loaded);
    return std::make_shared<const ScriptCatalogue>(std::move(*loaded));
}

std::vector<Scenario> make() {
    std::vector<Scenario> list;
    list.push_back({"open_map_m", "Read and parse map M from disk", 0, 30, [] { return open_map('M'); }});
    list.push_back({"open_map_l", "Read and parse map L from disk", 2000, 30, [] { return open_map('L'); }});
    list.push_back({"save_map_l", "Write map L, read it back to verify it, and replace the file safely", 0, 20, [] {
                        auto folder = std::make_shared<Folder>();
                        return [folder, doc = document('L')] {
                            return time_ms([&] { require(save_map_file(folder->path / "map.map", doc->content())); });
                        };
                    }});
    list.push_back({"check_map_l", "Rebuild every brush of map L and run all checks", 0, 20, [] {
                        return [doc = document('L')] {
                            return time_ms([&] {
                                if (!check_map(doc->content()).empty()) throw std::runtime_error("the test map has problems");
                            });
                        };
                    }});
    list.push_back({"drag_1_brush_l", "Move one brush of map L and rebuild its shape", 16, 200, [] { return drag(1); }});
    list.push_back({"drag_1000_brushes_l", "Move 1,000 brushes of map L and rebuild their shapes. The target covers the whole frame, and drawing is not included yet.",
                    16, 100, [] { return drag(1000); }});
    list.push_back({"undo_1_brush_l", "Undo or redo moving one brush of map L", 16, 200, [] { return undo_redo(1); }});
    list.push_back({"undo_all_l", "Undo or redo moving every world brush of map L", 16, 100, [] { return undo_redo(SIZE_MAX); }});
    list.push_back({"mount_50k_assets", "Read the file list of a pk3 with 50,000 files", 0, 15, [] {
                        return [folder = asset_folder(50000)] { return time_ms([&] { static_cast<void>(mount(*folder)); }); };
                    }});
    list.push_back({"search_50k_assets", "Search 50,000 asset names with several kinds of query", 50, 100, [] {
                        auto folder = asset_folder(50000);
                        return [folder, vfs = mount(*folder), i = std::size_t{0}]() mutable {
                            static const char* const queries[] = {"w", "wall", "textures brick dark", "zzzz", "plank_door tga", "499"};
                            const char* query = queries[i++ % 6];
                            return time_ms([&] { static_cast<void>(vfs->search(query, 200)); });
                        };
                    }});
    list.push_back({"generate_waypoints_m", "Make the waypoints for map M, with a ground of 16,384 units under its middle", 10000, 5, [] {
                        // Map M alone is blocks in the air, and nobody could walk far.
                        auto map = std::make_shared<MapContent>(document('M')->content());
                        auto ground = std::make_shared<Primitive>();
                        ground->id = map->next_id++;
                        ground->data = make_box({-8192, -8192, -16}, {8192, 8192, 0}, map->shaders.intern("common/caulk"));
                        map->entities[0].primitives.push_back(std::move(ground));
                        Entity& spawn = map->entities.emplace_back();
                        spawn.id = map->next_id++;
                        spawn.keys = {{"classname", "team_CTF_redspawn", {}, {}, {}}, {"origin", "-32 -32 32", {}, {}, {}}};
                        return [map, jobs = std::make_shared<JobSystem>()] {
                            return time_ms([&] {
                                const auto made = generate_waypoints(NavWorld::build(*map, surface_by_name), *map, {}, {}, *jobs);
                                require(made);
                                if (made->nav.points.size() < 2000) throw std::runtime_error("too few waypoints: " + std::to_string(made->nav.points.size()));
                            });
                        };
                    }});
    list.push_back({"check_waypoints_10000", "Look for problems in 10,000 waypoints of map M, as after each edit", 0, 20, [] {
                        const auto doc = document('M');
                        auto world = std::make_shared<const NavWorld>(NavWorld::build(doc->content(), surface_by_name));
                        return [world, nav = test_waypoints(10000, Aabb({-4096, -4096, 0}, {4096, 4096, 512}))] {
                            return time_ms([&] { static_cast<void>(check_ways(nav, WayGraph(nav, world.get()), {world.get(), nullptr, {}})); });
                        };
                    }});
    list.push_back({"compile_graph_2000", "Turn a script graph with 2,000 nodes into a script", 50, 200, [] {
                        return [catalogue = script_catalogue(), graph = test_graph(2000)] {
                            CompiledGraph made;
                            const double time = time_ms([&] { made = compile_graph(graph, *catalogue, GameKind::etlegacy); });
                            for (const GraphProblem& p : made.problems) {
                                if (p.severity == Severity::error) throw std::runtime_error("the test graph has a problem: " + p.message);
                            }
                            return time;
                        };
                    }});
    list.push_back({"check_graph_2000", "Find the problems of that script, as after each edit", 0, 100, [] {
                        const auto catalogue = script_catalogue();
                        const Graph graph = test_graph(2000);
                        return [catalogue, graph, made = compile_graph(graph, *catalogue, GameKind::etlegacy)] {
                            return time_ms([&] { static_cast<void>(check_graph(graph, made, {.catalogue = catalogue.get()})); });
                        };
                    }});
    list.push_back({"open_script_2000", "Read that script and its graph file, and make the graph", 0, 100, [] {
                        const auto catalogue = script_catalogue();
                        const Graph graph = test_graph(2000);
                        const std::string text = compile_graph(graph, *catalogue, GameKind::etlegacy).text;
                        return [catalogue, text, file = write_graph_file(graph, text)] {
                            return time_ms([&] { static_cast<void>(join_script(text, file, *catalogue, GameKind::etlegacy)); });
                        };
                    }});
    list.push_back({"sync_text_2000", "Bring one changed line of that script into the graph, as after each pause while typing", 0, 100, [] {
                        const auto catalogue = script_catalogue();
                        const Graph graph = test_graph(2000);
                        std::string text = compile_graph(graph, *catalogue, GameKind::etlegacy).text;
                        const std::size_t at = text.find("wait ", text.size() / 2);
                        if (at == std::string::npos) throw std::runtime_error("the test graph has no wait");
                        text.insert(at + 5, "1");
                        return [catalogue, graph, text] {
                            return time_ms([&] {
                                if (sync_text(graph, text, *catalogue, GameKind::etlegacy).state != TextSync::State::done) throw std::runtime_error("the text does not fit");
                            });
                        };
                    }});
    list.push_back({"simulate_2000", "Test run that script for one minute, with an event for ten script names", 0, 50, [] {
                        const auto catalogue = script_catalogue();
                        SimOptions options;
                        options.with.catalogue = catalogue.get();
                        for (int i = 0; i < 10; ++i) options.events.push_back({1000, "thing_" + std::to_string(i * 9), "trigger", "go"});
                        return [catalogue, options, script = compile_graph(test_graph(2000), *catalogue, GameKind::etlegacy).script] {
                            return time_ms([&] { static_cast<void>(simulate_script(script, options)); });
                        };
                    }});
    return list;
}

} // namespace

const std::vector<Scenario>& scenarios() {
    static const std::vector<Scenario> list = make();
    return list;
}

} // namespace spline::bench
