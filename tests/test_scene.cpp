#include "map/brush_geometry.h"
#include "map/edit.h"
#include "map/generate.h"
#include "map/mesh.h"
#include "map/scene.h"
#include "model_builder.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <array>
#include <random>

using namespace spline;

namespace {

Vec3 corner(const Mesh& mesh, std::size_t i) {
    const float* p = mesh.vertices[mesh.indices[i]].position;
    return {p[0], p[1], p[2]};
}

Primitive wrap(std::variant<Brush, Patch, RawBlock> data) {
    Primitive p;
    p.id = 1;
    p.data = std::move(data);
    return p;
}

} // namespace

TEST_CASE("Brush meshes are closed and face outwards", "[mesh]") {
    Mesh mesh;
    build_mesh(wrap(make_box({0, 0, 0}, {64, 32, 16}, 3)), mesh);
    CHECK(mesh.vertices.size() == 24);
    CHECK(mesh.indices.size() == 36);
    CHECK(mesh.edges.size() == 24); // 12 edges, each once
    REQUIRE(mesh.parts.size() == 1);
    CHECK(mesh.parts[0].shader == 3);
    double volume = 0;
    for (std::size_t i = 0; i < mesh.indices.size(); i += 3) volume += dot(corner(mesh, i), cross(corner(mesh, i + 1), corner(mesh, i + 2))) / 6;
    CHECK(volume == Catch::Approx(64 * 32 * 16)); // positive only when counter-clockwise from outside
}

TEST_CASE("Texture coordinates follow q3map2", "[mesh]") {
    // The top side with shift 8 16, no rotation, scale 0.5: u = x * 2 + 8, v = -y * 2 + 16.
    Face top = make_face({0, 0, 64}, {0, 64, 64}, {64, 0, 64}, 0, FaceFormat::quake);
    REQUIRE(top.plane().normal == Vec3{0, 0, 1});
    top.tex = {8, 16, 0, 0.5, 0.5};
    TextureProjection map = texture_projection(top, FaceFormat::quake);
    CHECK(dot(map.s, {10, 0, 64}) + map.s0 == Catch::Approx(28));
    CHECK(dot(map.t, {0, 10, 64}) + map.t0 == Catch::Approx(-4));
    top.tex[2] = 90;
    map = texture_projection(top, FaceFormat::quake);
    CHECK(dot(map.s, {0, 10, 0}) + map.s0 == Catch::Approx(28));
    top.tex = {0, 0, 0, 0, 0}; // a scale of 0 means 1
    CHECK(texture_projection(top, FaceFormat::quake).s == Vec3{1, 0, 0});
    top.tex = {1, 0, 0, 4, 0, -1, 0, 8, 0, 2, 2};
    CHECK(dot(texture_projection(top, FaceFormat::valve220).s, {10, 0, 0}) + 4 == Catch::Approx(9));
    const TextureProjection matrix = texture_projection(make_face({0, 0, 64}, {0, 64, 64}, {64, 0, 64}, 0, FaceFormat::brush_primitives), FaceFormat::brush_primitives);
    CHECK_FALSE(matrix.in_pixels);
    CHECK(length(matrix.s) == Catch::Approx(1.0 / 64));
}

TEST_CASE("Patches become smooth surfaces", "[mesh]") {
    Patch patch;
    patch.width = patch.height = 3;
    for (int x = 0; x < 3; ++x) {
        for (int y = 0; y < 3; ++y) patch.points.push_back({{x * 64.0, y * 64.0, x == 1 ? 64.0 : 0.0}, x * 0.5, y * 0.5});
    }
    Mesh mesh;
    build_mesh(wrap(patch), mesh);
    double top = 0;
    for (const MeshVertex& v : mesh.vertices) {
        top = std::max(top, static_cast<double>(v.position[2]));
        CHECK(v.in_pixels == 0);
    }
    CHECK(top == Catch::Approx(32).margin(1)); // a quadratic curve reaches half way to its middle point
    CHECK(mesh.indices.size() % 3 == 0);
    Patch far = patch; // found by a fuzzer: a bend that no int holds
    far.points[4].position.z = 1e75;
    build_mesh(wrap(far), mesh);
    CHECK(mesh.indices.size() == 16u * 16 * 6);
    patch.points.resize(8); // broken sizes must not read past the end
    patch.width = 2, patch.height = 4;
    build_mesh(wrap(patch), mesh);
    CHECK(mesh.indices.empty());
}

TEST_CASE("The tree finds the same boxes as a plain search", "[bvh]") {
    std::mt19937 random(4);
    const auto number = [&](int n) { return static_cast<double>(static_cast<int>(random() % static_cast<unsigned>(n)) - n / 2); };
    std::vector<Aabb> boxes(500);
    for (Aabb& box : boxes) {
        const Vec3 at{number(4000), number(4000), number(1000)};
        box.add(at);
        box.add(at + Vec3{number(100) + 60, number(100) + 60, number(100) + 60});
    }
    boxes[17] = {};
    Bvh tree;
    tree.build(boxes);
    for (int round = 0; round < 3; ++round) {
        for (int i = 0; i < 100; ++i) {
            const Ray ray{{number(5000), number(5000), number(2000)}, normalized({number(100) + 0.5, number(100), number(100)})};
            std::vector<std::uint32_t> found, expected;
            tree.cast(ray, [&](std::uint32_t item, double) {
                if (hit_box(ray, boxes[item]) >= 0) found.push_back(item);
                return -1.0;
            });
            for (std::uint32_t b = 0; b < boxes.size(); ++b) {
                if (hit_box(ray, boxes[b]) >= 0) expected.push_back(b);
            }
            std::sort(found.begin(), found.end());
            CHECK(found == expected);
            Frustum frustum;
            for (Plane& plane : frustum.planes) plane = {normalized({number(100) + 0.5, number(100), number(100)}), 800};
            found.clear();
            tree.visible(frustum, found);
            for (std::uint32_t b = 0; b < boxes.size(); ++b) {
                const bool inside = !boxes[b].empty() && std::all_of(frustum.planes.begin(), frustum.planes.end(), [&](const Plane& p) { return p.distance_to(boxes[b].center()) < 0; });
                if (inside) CHECK(std::find(found.begin(), found.end(), b) != found.end());
            }
        }
        for (Aabb& box : boxes) {
            if (!box.empty()) box = {box.min + Vec3{50, 0, 9}, box.max + Vec3{70, 0, 9}};
        }
        // New things stand beside the tree, and one that was empty comes back.
        boxes[17] = {{0, 0, 0}, {64, 64, 64}};
        tree.add(17);
        tree.add(17);
        for (int i = 0; i < 20; ++i) {
            tree.add(static_cast<std::uint32_t>(boxes.size()));
            const Vec3 at{number(4000), number(4000), number(1000)};
            boxes.push_back({at, at + Vec3{70, 80, 90}});
        }
        tree.refit(boxes);
    }
}

TEST_CASE("The scene follows edits and undo", "[scene]") {
    MapDocument doc(generate_test_map({200, 10, 40, 3}));
    Scene scene;
    CHECK(scene.sync(doc.content()).updated.size() == 200 + 10 + 32); // 39 entities, 7 of them with brushes
    CHECK_FALSE(scene.sync(doc.content()).any());
    const ObjectId id = doc.content().entities[0].primitives[5]->id;
    const Aabb before = scene.objects()[*scene.find(id)].bounds;
    MapEdit edit(doc, "Move");
    REQUIRE(edit.translate(std::array{id}, {8, 0, 0}));
    edit.commit();
    const auto changes = scene.sync(doc.content());
    CHECK(changes.updated == std::vector<std::uint32_t>{*scene.find(id)});
    CHECK(scene.objects()[*scene.find(id)].bounds.min.x == Catch::Approx(before.min.x + 8));
    MapEdit remove(doc, "Delete");
    REQUIRE(remove.remove_primitives(std::array{id}));
    remove.commit();
    CHECK(scene.sync(doc.content()).removed.size() == 1);
    CHECK_FALSE(scene.find(id));
    doc.history().undo();
    doc.history().undo();
    scene.sync(doc.content());
    CHECK(scene.objects()[*scene.find(id)].bounds.min.x == Catch::Approx(before.min.x));
}

TEST_CASE("Clicks find brushes, patches, entities and models", "[scene]") {
    MapDocument doc;
    const ObjectId world = doc.content().entities[0].id;
    MapEdit edit(doc, "Add");
    const auto near_box = *edit.add_primitive(world, make_box({0, 0, 0}, {64, 64, 64}, 0));
    const auto far_box = *edit.add_primitive(world, make_box({200, 0, 0}, {264, 64, 64}, 0));
    const auto light = *edit.add_entity("light");
    REQUIRE(edit.set_key(light, "origin", "32 300 32"));
    const auto prop = *edit.add_entity("misc_model");
    REQUIRE(edit.set_key(prop, "origin", "0 0 500"));
    REQUIRE(edit.set_key(prop, "model", "models/plate.md3"));
    REQUIRE(edit.set_key(prop, "modelscale", "2"));
    edit.commit();
    Scene scene;
    scene.sync(doc.content());

    const auto hits = scene.pick({{-100, 32, 32}, {1, 0, 0}});
    REQUIRE(hits.size() == 2);
    CHECK(scene.objects()[hits[0].object].id == near_box);
    CHECK(hits[0].distance == Catch::Approx(100));
    CHECK(near_box != far_box);
    CHECK(doc.content().entities[0].primitives[0]->brush()->faces[static_cast<std::size_t>(hits[0].side)].plane().normal == Vec3{-1, 0, 0});
    CHECK(scene.objects()[hits[1].object].id == far_box);
    // A light without a colour of its own is white, as in q3map2.
    CHECK(scene.objects()[*scene.find(light)].color == decltype(SceneObject::color){1, 1, 1});
    // A camera inside a brush can click through it.
    CHECK(scene.pick({{32, 32, 32}, {1, 0, 0}}).size() == 1);
    CHECK(scene.objects()[scene.pick({{32, 200, 32}, {0, 1, 0}})[0].object].id == light);
    CHECK(scene.pick({{0, 0, 1000}, {0, 1, 0}}).empty());

    CHECK(scene.pick({{30, 30, 600}, {0, 0, -1}}).size() == 1); // only the box below, the model is still a small cube
    scene.set_model("models/plate.md3", std::make_shared<const Model>(*parse_model(make_model())));
    const auto model_hits = scene.pick({{30, 30, 600}, {0, 0, -1}});
    REQUIRE(model_hits.size() == 2);
    CHECK(scene.objects()[model_hits[0].object].id == prop);
    CHECK(model_hits[0].distance == Catch::Approx(100));
}
