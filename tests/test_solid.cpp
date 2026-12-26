#include "map/solid.h"
#include "map/blocker.h"
#include "map/building.h"
#include "map/check.h"
#include "map/scene.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>

using namespace spline;

namespace {

KeyValue kv(std::string key, std::string value) {
    KeyValue out;
    out.key = std::move(key), out.value = std::move(value);
    return out;
}

void add_box(Model& model, Vec3 low, Vec3 high, const std::string& shader = "models/test/wood") {
    if (model.surfaces.empty() || model.surfaces.back().shader != shader) model.surfaces.push_back({shader, {}, {}});
    Model::Surface& s = model.surfaces.back();
    const auto first = static_cast<std::uint32_t>(s.vertices.size());
    for (int i = 0; i < 8; ++i) {
        const Vec3 p{i & 1 ? high.x : low.x, i & 2 ? high.y : low.y, i & 4 ? high.z : low.z};
        s.vertices.push_back({{static_cast<float>(p.x), static_cast<float>(p.y), static_cast<float>(p.z)}, {}, {}});
        model.bounds.add(p);
    }
    for (const std::uint32_t c : {0u, 2u, 1u, 1u, 2u, 3u, 4u, 5u, 6u, 5u, 7u, 6u, 0u, 1u, 4u, 1u, 5u, 4u, 2u, 6u, 3u, 3u, 6u, 7u, 0u, 4u, 2u, 2u, 4u, 6u, 1u, 3u, 5u, 3u, 7u, 5u}) s.indices.push_back(first + c);
}

Model chair() {
    Model m;
    for (const double x : {0.0, 18.0}) {
        for (const double y : {0.0, 18.0}) add_box(m, {x, y, 0}, {x + 2, y + 2, 18});
    }
    add_box(m, {0, 0, 18}, {20, 20, 20});
    add_box(m, {0, 18, 20}, {20, 20, 44});
    return m;
}

bool inside(const std::vector<Brush>& parts, Vec3 p) {
    return std::any_of(parts.begin(), parts.end(), [&](const Brush& b) { return std::all_of(b.faces.begin(), b.faces.end(), [&](const Face& f) { return f.plane().distance_to(p) < 0.01; }); });
}

} // namespace

TEST_CASE("Invisible blocks stop what their texture says", "[solid][blocker]") {
    const Blocks players{true, false, false}, thrown{true, false, true}, all{true, true, true}, shots{false, true, true};
    for (const Blocks b : {players, thrown, all, shots}) CHECK(blocks_of(blocker_surface(b)) == b);
    CHECK(blocks_of("textures/Common/ClipWeap_metal") == all);
    CHECK_FALSE(blocks_of("common/caulk"));
    CHECK_FALSE(blocks_of("common/clipmonster"));
    // Nothing impossible comes out.
    CHECK(possible({false, true, false}, GameKind::etlegacy) == shots);
    CHECK(possible({false, true, false}, GameKind::et260b) == all);
    CHECK(possible({false, false, false}, GameKind::etlegacy) == shots);
    CHECK(possible({false, false, true}, GameKind::etlegacy) == thrown);
    CHECK(possible({true, true, false}, GameKind::etlegacy) == all);

    MapDocument document;
    ObjectId id = 0, wedge = 0, plain = 0;
    const auto edit = [&](const std::function<Status(MapEdit&)>& change) {
        MapEdit e(document, "Test");
        REQUIRE(change(e));
        e.commit();
    };
    edit([&](MapEdit& e) -> Status {
        const auto made = add_blocker(document, e, {{-64, 0, 0}, {64, 16, 128}}, players);
        if (!made) return made.error();
        id = *made;
        CHECK_FALSE(add_blocker(document, e, {{0, 0, 0}, {0, 16, 16}}, players));
        ShapeSpec ramp;
        ramp.kind = ShapeKind::ramp;
        ramp.box = {{200, 0, 0}, {300, 64, 64}};
        const auto slope = add_shape(document, e, ramp, {"common/clipshot", "", ""});
        if (!slope) return slope.error();
        wedge = primitives_of(document.content(), document, *slope)[0];
        ShapeSpec box;
        box.box = {{400, 0, 0}, {464, 64, 64}};
        const auto block = add_shape(document, e, box, {"test/wall", "", ""});
        if (!block) return block.error();
        plain = (*block)[0];
        return {};
    });
    const auto stops = [&](ObjectId which) {
        const auto at = document.locate(which);
        return blocks_of(document.content(), *document.content().entities[at.entity].primitives[at.primitive]);
    };
    CHECK(stops(id) == players);
    // The wall is no invisible block, and stays what it is.
    const std::vector<ObjectId> both{id, plain};
    edit([&](MapEdit& e) { return set_blocks(document, e, both, shots); });
    CHECK(stops(id) == shots);
    CHECK_FALSE(stops(plain));

    const auto told = [&](GameKind game) {
        std::vector<ObjectId> out;
        for (const MapProblem& p : check_map(document.content(), {}, nullptr, game)) if (p.message.find("does nothing") != std::string::npos) out.push_back(p.object);
        return out;
    };
    CHECK(told(GameKind::etlegacy) == std::vector{wedge});
    CHECK(told(GameKind::et260b).size() == 2);

    // Only the copy for the compiler changes.
    MapContent copy = document.content();
    std::vector<std::string> notes;
    CHECK(add_bullet_walls(copy, GameKind::et260b, &notes) == 0);
    CHECK(notes.size() == 1);
    notes.clear();
    const std::size_t before = copy.entities[0].primitives.size();
    CHECK(add_bullet_walls(copy, GameKind::etlegacy, &notes) == 1);
    CHECK(notes.size() == 1); // the slope
    CHECK(copy.entities[0].primitives.size() == before - 1);
    const Entity& wall = copy.entities.back();
    CHECK(wall.classname() == "func_fakebrush");
    CHECK(*wall.find("origin") == "0 8 64");
    CHECK(*wall.find("mins") == "-64 -8 -64");
    CHECK(*wall.find("maxs") == "64 8 64");
    CHECK(*wall.find("contents") == "67108864");
    CHECK(document.content().entities[0].primitives.size() == before);
}

TEST_CASE("A chair gets a seat, a back and legs that stop players", "[solid]") {
    const Model m = chair();
    const auto parts = solid_parts(m, {1, 1, 1}, false, {}, 3);
    CHECK(parts.size() >= 2);
    CHECK(parts.size() <= 12);
    for (const Brush& b : parts) {
        CHECK(build_shape(b).problem == BrushProblem::none);
        CHECK(b.faces[0].shader == 3);
    }
    CHECK(inside(parts, {10, 10, 19}));  // the seat
    CHECK(inside(parts, {10, 19, 35}));  // the back
    CHECK(inside(parts, {1, 1, 9}));     // a leg
    CHECK_FALSE(inside(parts, {10, 8, 30})); // one can still sit
    CHECK_FALSE(inside(parts, {10, 10, 8}));
    // Everything that is drawn is also solid.
    for (const auto& v : m.surfaces[0].vertices) CHECK(inside(parts, {v.position[0], v.position[1], v.position[2]}));
    CHECK(solid_parts(m, {1, 1, 1}, true, {}, 3).size() == 1);
    CHECK(solid_parts(m, {1, 1, 1}, false, {true}, 3).empty()); // only leaves
    CHECK(solid_parts({}, {1, 1, 1}, false, {}, 3).empty());
}

TEST_CASE("Strange models do no harm", "[solid]") {
    Model flat;
    flat.surfaces.push_back({"a", {{{0, 0, 0}, {}, {}}, {{64, 0, 0}, {}, {}}, {{0, 64, 0}, {}, {}}, {{NAN, 0, 0}, {}, {}}, {{1e30f, 0, 0}, {}, {}}}, {0, 1, 2, 0, 1, 3, 0, 1, 4, 0, 0, 0}});
    const auto parts = solid_parts(flat, {1, 1, 1}, false, {}, 0);
    REQUIRE_FALSE(parts.empty());
    for (const Brush& b : parts) CHECK(build_shape(b).usable()); // it got some thickness
    Model heap; // many loose pieces
    for (int i = 0; i < 60; ++i) add_box(heap, {i % 8 * 30.0, i / 8 * 30.0, 0}, {i % 8 * 30.0 + 4, i / 8 * 30.0 + 4, 4});
    CHECK(solid_parts(heap, {1, 1, 1}, false, {}, 0).size() <= 12);
}

TEST_CASE("Models without a collision setting are told about, and one click helps", "[solid]") {
    MapContent map;
    map.entities.emplace_back();
    map.entities[0].id = 1, map.entities[0].keys = {kv("classname", "worldspawn")};
    Entity e;
    e.id = 2, e.keys = {kv("classname", "misc_model"), kv("model", "models/furniture/chair/a.md3"), kv("origin", "10 0 0")};
    map.entities.push_back(e);
    const auto soft = [&] {
        const auto problems = check_map(map, {});
        return std::count_if(problems.begin(), problems.end(), [](const MapProblem& p) { return p.fix == Fix::make_solid; });
    };
    CHECK(soft() == 1);
    CHECK_FALSE(has_solids(map));
    map.entities[1].keys.push_back(kv("_solid", "none"));
    CHECK(soft() == 0); // wanted
    CHECK_FALSE(has_solids(map));
    map.entities[1].keys.back().value = "shape";
    CHECK(has_solids(map));
    map.entities[1].keys.back() = kv("spawnflags", "2");
    CHECK(soft() == 0); // q3map2 does it
    map.entities[1].keys.pop_back();
    auto clip = std::make_shared<Primitive>();
    clip->id = 3, clip->data = make_box({0, -10, -10}, {20, 10, 40}, map.shaders.intern("common/clip"));
    map.entities[0].primitives.push_back(clip);
    CHECK(soft() == 0); // made by hand
}

// With models of the game: SPLINE_GAME=<folder of the game>
TEST_CASE("Shapes of real models", "[.][real_solid]") {
    const char* game = std::getenv("SPLINE_GAME");
    REQUIRE(game);
    GameProfile profile;
    profile.base_path = game;
    const auto vfs = Vfs::mount(profile);
    REQUIRE(vfs);
    const ShaderIndex shaders = ShaderIndex::build(**vfs, profile.kind);
    for (const std::string_view name : (*vfs)->names()) {
        if (!name.ends_with(".md3") && !name.ends_with(".mdc")) continue;
        if (!name.starts_with("models/mapobjects/") && !name.starts_with("models/furniture/")) continue;
        const auto model = parse_model(*(*vfs)->read(name));
        if (!model) continue;
        std::vector<bool> soft;
        std::size_t triangles = 0;
        for (const auto& s : model->surfaces) soft.push_back(is_soft(&shaders, s.shader)), triangles += s.indices.size() / 3;
        const auto from = std::chrono::steady_clock::now();
        const auto parts = solid_parts(*model, {1, 1, 1}, false, soft, 0);
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - from).count();
        std::size_t sides = 0;
        for (const Brush& b : parts) {
            sides += b.faces.size();
            CHECK(build_shape(b).usable());
        }
        std::printf("%-70s %6zu triangles %2zu parts %3zu sides %6.1f ms\n", std::string(name).c_str(), triangles, parts.size(), sides, ms);
    }
}
