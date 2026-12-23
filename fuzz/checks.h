#pragma once
// What the fuzzers and the smoke test check for any input.
#include "map/brush_geometry.h"
#include "map/check.h"
#include "map/io.h"
#include "map/mesh.h"
#include "vfs/image.h"
#include "vfs/map_sets.h"
#include "vfs/model.h"
#include "vfs/pk3.h"
#include "vfs/shader_script.h"

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <string>

namespace spline::fuzz {

[[noreturn]] inline void fail(const std::string& why) {
    std::fprintf(stderr, "fuzz check failed: %s\n", why.c_str());
    std::abort();
}

inline void check_map_text(std::string_view input) {
    auto parsed = parse_map(std::string(input));
    if (!parsed) return;
    if (const std::string text = write_map(parsed->map); text != input) {
        fail("an unedited map changed. It was:\n" + std::string(input) + "\n--- now ---\n" + text);
    }
    static_cast<void>(check_map(parsed->map));
    Mesh mesh;
    for (const Entity& entity : parsed->map.entities) {
        for (const PrimitivePtr& p : entity.primitives) build_mesh(*p, mesh);
    }
    MapContent edited = parsed->map;
    for (Entity& entity : edited.entities) {
        for (KeyValue& kv : entity.keys) {
            if (kv.comment.empty()) kv.raw = {};
        }
        for (PrimitivePtr& p : entity.primitives) {
            if (std::holds_alternative<RawBlock>(p->data)) continue;
            auto copy = std::make_shared<Primitive>(*p);
            copy->raw = {};
            p = std::move(copy);
        }
    }
    const auto again = parse_map(write_map(edited));
    if (!again) fail("the rewritten map does not parse: " + again.error().text() + "\n" + std::string(input));
    std::string reason;
    if (!same_meaning(edited, again->map, &reason)) fail("the rewritten map means something else: " + reason + "\n" + std::string(input));
}

inline void check_pk3_file(const std::filesystem::path& path) {
    const auto archive = Pk3::open(path, {.max_entries = 4096, .max_file_size = 1u << 20});
    if (!archive) return;
    for (const Pk3Entry& entry : (*archive)->entries()) {
        if (!is_safe_asset_name(entry.name)) fail("an unsafe name got through");
        const auto data = (*archive)->read(entry);
        if (data && data->size() != entry.size) fail("wrong size");
    }
}

// Images, models and shader scripts share one fuzzer. Their first bytes tell them apart.
inline void check_asset(std::string_view input) {
    if (const auto image = decode_image(input)) {
        if (image->rgba.size() != static_cast<std::size_t>(image->width) * static_cast<std::size_t>(image->height) * 4) fail("wrong image size");
        static_cast<void>(shrink(*image, 32));
    }
    static_cast<void>(read_bsp_names(input));
    static_cast<void>(parse_model(input));
    static_cast<void>(parse_shader_script(std::string(input)));
}

} // namespace spline::fuzz
