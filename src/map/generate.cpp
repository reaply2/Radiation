#include "map/generate.h"

#include "map/brush_geometry.h"

#include <algorithm>
#include <random>

namespace spline {

TestMapSpec test_map_size(char size) {
    if (size == 'M') return {10000, 200, 600, 2};
    if (size == 'L') return {16000, 1000, 1500, 3};
    return {1000, 20, 60, 1};
}

MapContent generate_test_map(const TestMapSpec& spec) {
    MapContent map;
    map.renumber = true;
    std::mt19937_64 random(spec.seed);
    // The standard distributions differ between libraries, so this does not use them.
    const auto pick = [&](int count) { return static_cast<int>(random() % static_cast<std::uint64_t>(count)); };

    std::vector<ShaderId> shaders;
    for (int i = 0; i < 64; ++i) shaders.push_back(map.shaders.intern("spline_test/wall_" + std::to_string(i)));
    const ShaderId caulk = map.shaders.intern("common/caulk");

    const auto add_entity = [&](std::string classname) -> Entity& {
        Entity& entity = map.entities.emplace_back();
        entity.id = map.next_id++;
        entity.keys.push_back({"classname", std::move(classname), {}, {}, {}});
        return entity;
    };
    const auto add_block = [&](Entity& entity, std::variant<Brush, Patch, RawBlock> data) {
        auto primitive = std::make_shared<Primitive>();
        primitive->id = map.next_id++;
        primitive->data = std::move(data);
        entity.primitives.push_back(std::move(primitive));
    };

    // Objects sit in cells of a grid, so brushes do not overlap much.
    constexpr int cells = 96, cell = 512;
    const auto place = [&](std::size_t i) {
        const int n = static_cast<int>(i);
        return Vec3{static_cast<double>((n % cells - cells / 2) * cell), static_cast<double>((n / cells % cells - cells / 2) * cell),
                    static_cast<double>(n / (cells * cells) * cell)};
    };
    const auto make_brush = [&](std::size_t i) {
        const Vec3 at = place(i);
        const Vec3 size{static_cast<double>(32 + 8 * pick(48)), static_cast<double>(32 + 8 * pick(48)), static_cast<double>(16 + 8 * pick(40))};
        Brush brush = make_box(at, at + size, caulk);
        for (Face& face : brush.faces) {
            if (pick(3) != 0) face.shader = shaders[static_cast<std::size_t>(pick(64))];
            face.tex[0] = pick(128);
            face.tex[1] = pick(128);
            face.tex[2] = pick(4) == 0 ? 90 : 0;
        }
        if (pick(4) == 0) { // cut one corner off
            const Vec3 top = at + size;
            const double cut = 8 + 8 * pick(2);
            brush.faces.push_back(make_face({top.x - cut, top.y, at.z}, {top.x, top.y - cut, at.z}, {top.x - cut, top.y, top.z}, caulk, brush.format));
        }
        if (pick(2) == 0) {
            for (Face& face : brush.faces) face.flags[0] = contents_detail;
        }
        return brush;
    };

    map.entities.reserve(spec.entities);
    Entity& world = add_entity("worldspawn");
    world.keys.push_back({"_ambient", "10", {}, {}, {}});
    const std::size_t others = spec.entities > 0 ? spec.entities - 1 : 0;
    const std::size_t brush_entities = std::min(others / 5, spec.brushes / 4);
    for (std::size_t i = brush_entities; i < spec.brushes; ++i) add_block(world, make_brush(i));
    for (std::size_t i = 0; i < spec.patches; ++i) {
        const Vec3 at = place(i * 7) + Vec3{0, 0, 448};
        Patch patch;
        patch.shader = shaders[static_cast<std::size_t>(pick(64))];
        patch.width = 3 + 2 * pick(3);
        patch.height = 3;
        for (int x = 0; x < patch.width; ++x) {
            for (int y = 0; y < patch.height; ++y) {
                patch.points.push_back({at + Vec3{x * 32.0, y * 32.0, static_cast<double>(8 * pick(5))}, x * 0.5, y * 0.5});
            }
        }
        add_block(world, std::move(patch));
    }
    std::size_t live = brush_entities;
    for (std::size_t i = 0; i < others; ++i) {
        if (i < brush_entities) {
            Entity& entity = add_entity("func_static");
            entity.keys.push_back({"targetname", "static_" + std::to_string(i), {}, {}, {}});
            add_block(entity, make_brush(i));
            continue;
        }
        const char* const classes[] = {"light", "info_player_deathmatch", "target_relay", "misc_gamemodel"};
        // No more in the running game than a server likes, see limits.h. The others are lights.
        const int kind = pick(4) * (live < 380);
        live += kind != 0 && kind != 3;
        Entity& entity = add_entity(classes[kind]);
        const Vec3 at = place(i * 5) + Vec3{256, 256, 400};
        entity.keys.push_back({"origin", std::to_string(static_cast<int>(at.x)) + " " + std::to_string(static_cast<int>(at.y)) + " " + std::to_string(static_cast<int>(at.z)), {}, {}, {}});
        if (kind == 0) entity.keys.push_back({"light", std::to_string(100 + pick(400)), {}, {}, {}});
        if (kind == 2 && brush_entities > 0) entity.keys.push_back({"target", "static_" + std::to_string(pick(static_cast<int>(brush_entities))), {}, {}, {}});
        if (kind == 3) entity.keys.push_back({"model", "models/spline_test/crate.md3", {}, {}, {}});
    }
    return map;
}

} // namespace spline
