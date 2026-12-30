#include "map/edit.h"
#include "map/generate.h"
#include "map/io.h"
#include "map/mesh.h"
#include "map/scene.h"
#include "map/shapes.h"
#include "map/texture.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <random>

using namespace spline;
using Catch::Approx;

namespace {

double total(const std::vector<Brush>& brushes) {
    double sum = 0;
    for (const Brush& b : brushes) {
        const BrushShape shape = build_shape(b);
        REQUIRE(shape.problem == BrushProblem::none);
        sum += volume(shape);
    }
    return sum;
}

Aabb bounds(const std::vector<Brush>& brushes) {
    Aabb box;
    for (const Brush& b : brushes) box.add(build_shape(b).bounds);
    return box;
}

void check_box(const Aabb& a, const Aabb& b, double margin = 0.01) {
    for (int i = 0; i < 3; ++i) {
        CHECK(a.min[i] == Approx(b.min[i]).margin(margin));
        CHECK(a.max[i] == Approx(b.max[i]).margin(margin));
    }
}

std::array<double, 2> uv(const Face& face, FaceFormat format, Vec3 p) {
    const TextureProjection t = texture_projection(face, format);
    return {dot(t.s, p) + t.s0, dot(t.t, p) + t.t0};
}

void check_uv(std::array<double, 2> a, std::array<double, 2> b, double margin = 1e-4) {
    CHECK(a[0] == Approx(b[0]).margin(margin));
    CHECK(a[1] == Approx(b[1]).margin(margin));
}

constexpr FaceFormat formats[] = {FaceFormat::quake, FaceFormat::brush_primitives, FaceFormat::valve220};
const Aabb cube{{0, 0, 0}, {128, 128, 128}};

} // namespace

TEST_CASE("Every shape is solid, fills its box and faces its heading", "[map][shapes]") {
    const Aabb box{{-64, 32, 16}, {192, 160, 112}};
    for (const FaceFormat format : formats) {
        for (const ShapeKind kind : {ShapeKind::block, ShapeKind::ramp, ShapeKind::stairs, ShapeKind::cylinder, ShapeKind::cone, ShapeKind::arch}) {
            for (int h = 0; h < 4; ++h) {
                CAPTURE(static_cast<int>(kind), h);
                ShapeSpec spec;
                spec.kind = kind;
                spec.box = box;
                spec.format = format;
                spec.heading = static_cast<Heading>(h);
                const auto brushes = make_shape(spec);
                REQUIRE_FALSE(brushes.empty());
                CHECK(total(brushes) > 0);
                // A cone and a ring with 16 sides stay a little inside the round shape.
                check_box(bounds(brushes), box, 0.2);
                if (kind == ShapeKind::ramp || kind == ShapeKind::stairs) {
                    // The high end lies in the direction of the heading.
                    const Vec3 way[] = {{1, 0, 0}, {0, 1, 0}, {-1, 0, 0}, {0, -1, 0}};
                    Vec3 top;
                    int count = 0;
                    for (const Brush& b : brushes) {
                        for (const Vec3& p : corners_of(build_shape(b))) {
                            if (p.z == Approx(112)) top = top + (p - box.center()), ++count;
                        }
                    }
                    CHECK(count > 0);
                    CHECK(dot(top, way[h]) > 0);
                }
            }
        }
    }
    ShapeSpec stairs;
    stairs.kind = ShapeKind::stairs;
    stairs.box = box;
    CHECK(make_shape(stairs).size() == 6); // 96 high in steps of 16
    CHECK(make_shape({}).empty());
}

TEST_CASE("A room is closed, keeps its inside free and hides its outside", "[map][shapes]") {
    ShapeSpec spec;
    spec.kind = ShapeKind::room;
    spec.box = {{0, 0, 0}, {512, 384, 192}};
    spec.wall = 16;
    spec.shader = 1, spec.floor = 2, spec.ceiling = 3, spec.hidden = 9;
    const auto walls = make_shape(spec);
    REQUIRE(walls.size() == 6);
    check_box(bounds(walls), {{-16, -16, -16}, {528, 400, 208}});
    CHECK(total(walls) == Approx(544.0 * 416 * 224 - 512.0 * 384 * 192));
    const Brush inside = make_box(spec.box.min, spec.box.max, 0);
    int seen[10] = {};
    for (const Brush& wall : walls) {
        CHECK_FALSE(overlap(wall, inside));
        for (const Face& face : wall.faces) ++seen[face.shader];
    }
    CHECK(seen[1] == 4);
    CHECK(seen[2] == 1);
    CHECK(seen[3] == 1);
    CHECK(seen[9] == 30);
}

TEST_CASE("Cutting and taking away keep the volume", "[map][shapes]") {
    std::mt19937 random(7);
    std::uniform_real_distribution<double> any(-1, 1);
    const Brush box = make_box(cube.min, cube.max, 1);
    for (int i = 0; i < 300; ++i) {
        const Vec3 n = normalized({any(random), any(random), any(random)});
        const Plane plane{n, dot(n, {64 + 50 * any(random), 64 + 50 * any(random), 64 + 50 * any(random)})};
        const auto back = cut(box, plane, 2), front = cut(box, {-plane.normal, -plane.dist}, 2);
        REQUIRE(back);
        REQUIRE(front);
        CHECK(volume(build_shape(*back)) + volume(build_shape(*front)) == Approx(128.0 * 128 * 128).epsilon(1e-3));
    }
    CHECK_FALSE(cut(box, {{0, 0, 1}, -5}, 0));
    CHECK(cut(box, {{0, 0, 1}, 500}, 0)->faces.size() == 6);

    // A doorway: two tall pieces beside it and one above it.
    const Brush wall = make_box({0, 0, 0}, {256, 16, 128}, 1);
    const auto pieces = subtract(wall, make_box({96, -8, 0}, {160, 24, 96}, 0), 5);
    REQUIRE(pieces.size() == 3);
    CHECK(total(pieces) == Approx(256.0 * 16 * 128 - 64.0 * 16 * 96));
    CHECK(build_shape(pieces[0]).bounds.size().z == Approx(128));
    CHECK(subtract(wall, make_box({500, 0, 0}, {600, 10, 10}, 0), 5).size() == 1);
    CHECK(subtract(wall, make_box({256, 0, 0}, {300, 16, 128}, 0), 5).front() == wall); // only touches
    CHECK(subtract(wall, make_box({-1, -1, -1}, {300, 200, 200}, 0), 5).empty());
    for (int i = 0; i < 100; ++i) {
        const Vec3 at{64 + 60 * any(random), 64 + 60 * any(random), 64 + 60 * any(random)};
        std::vector<Vec3> points;
        for (int k = 0; k < 8; ++k) points.push_back(at + Vec3{40 * any(random), 40 * any(random), 40 * any(random)});
        const auto hole = make_hull(points, 0, FaceFormat::quake);
        REQUIRE(hole);
        const auto rest = subtract(box, *hole, 1);
        const double left = total(rest);
        CHECK(left < 128.0 * 128 * 128);
        CHECK(left > 128.0 * 128 * 128 - volume(build_shape(*hole)) * 1.01 - 1);
        for (const Brush& piece : rest) CHECK_FALSE(overlap(piece, *hole));
    }
}

TEST_CASE("Hollow and merge", "[map][shapes]") {
    ShapeSpec spec;
    spec.kind = ShapeKind::cylinder;
    spec.box = {{0, 0, 0}, {256, 256, 128}};
    const auto solid = make_shape(spec);
    const auto walls = hollow(solid[0], 8);
    REQUIRE(walls);
    CHECK(walls->size() == 18);
    CHECK(total(*walls) < total(solid));
    CHECK_FALSE(hollow(make_box({0, 0, 0}, {16, 16, 16}, 0), 8));

    const Brush a = make_box({0, 0, 0}, {64, 64, 64}, 3), b = make_box({64, 0, 0}, {128, 64, 64}, 4), c = make_box({64, 0, 64}, {128, 64, 128}, 4);
    const Brush* two[] = {&a, &b};
    const auto joined = merge(two);
    REQUIRE(joined);
    check_box(build_shape(*joined).bounds, {{0, 0, 0}, {128, 64, 64}});
    for (const Face& face : joined->faces) CHECK(face.shader == (face.plane().normal.x > 0.5 ? 4u : 3u));
    const Brush* bent[] = {&a, &b, &c};
    CHECK_FALSE(merge(bent));
    const Brush* one[] = {&a};
    CHECK_FALSE(merge(one));
}

TEST_CASE("Sides and corners can be moved", "[map][shapes]") {
    Brush box = make_box(cube.min, cube.max, 1);
    std::size_t top = 0;
    for (std::size_t i = 0; i < 6; ++i) {
        if (box.faces[i].plane().normal.z > 0.5) top = i;
    }
    box.faces[top].shader = 7;
    REQUIRE(move_side(box, top, 32, false));
    CHECK(build_shape(box).bounds.max.z == Approx(160));
    const Brush before = box;
    CHECK_FALSE(move_side(box, top, -160, false));
    CHECK(box == before);

    const Vec3 corner{128, 128, 160};
    REQUIRE(move_corners(box, std::span(&corner, 1), {0, 0, -64}, true));
    const BrushShape shape = build_shape(box);
    CHECK(shape.problem == BrushProblem::none);
    CHECK(volume(shape) < 128 * 128 * 160);
    bool found = false;
    for (const Vec3& p : corners_of(shape)) found |= length(p - Vec3{128, 128, 96}) < 0.01;
    CHECK(found);
    int tops = 0;
    for (const Face& face : box.faces) tops += face.shader == 7;
    CHECK(tops == 2); // the top bends into two sides, and both keep its texture
}

TEST_CASE("Textures stay on surfaces that move, turn, grow and mirror", "[map][texture]") {
    const Transform changes[] = {Transform::move({13, -7, 100}), Transform::rotate({0, 0, 1}, 90, {10, 20, 30}), Transform::rotate({0, 0, 1}, 30, {}),
                                 Transform::rotate({1, 2, 0}, 25, {64, 64, 64}), Transform::scale({2, 2, 2}, {5, 5, 5}), Transform::scale({-1, 1, 1}, {64, 0, 0})};
    for (const FaceFormat format : formats) {
        for (std::size_t n = 0; n < std::size(changes); ++n) {
            CAPTURE(static_cast<int>(format), n);
            Brush brush = make_box(cube.min, cube.max, 0, format);
            for (Face& face : brush.faces) shift_texture(face, format, {}, {}, 11, 5);
            const Brush before = brush;
            transform(brush, changes[n], true);
            const BrushShape old = build_shape(before), now = build_shape(brush);
            REQUIRE(now.problem == BrushProblem::none);
            for (std::size_t i = 0; i < 6; ++i) {
                for (const Vec3& p : old.sides[i]) {
                    // The old format cannot shear, which a turn around a slanted axis needs.
                    if (format == FaceFormat::quake && n == 3) continue;
                    check_uv(uv(before.faces[i], format, p), uv(brush.faces[i], format, changes[n].apply(p)), 0.02);
                }
            }
        }
    }
    Brush brush = make_box(cube.min, cube.max, 0);
    const Brush start = brush;
    for (int i = 0; i < 4; ++i) transform(brush, Transform::rotate({0, 0, 1}, 90, {64, 64, 0}), true);
    for (std::size_t i = 0; i < 6; ++i) CHECK(brush.faces[i].points == start.faces[i].points);
}

TEST_CASE("Texture tools: fit, align, turn, scale and wrap", "[map][texture]") {
    const TextureSize size{256, 128};
    for (const FaceFormat format : formats) {
        CAPTURE(static_cast<int>(format));
        Brush brush = make_box({0, 0, 0}, {200, 100, 50}, 0, format);
        const BrushShape shape = build_shape(brush);
        for (std::size_t i = 0; i < 6; ++i) {
            Face& face = brush.faces[i];
            const auto range = [&] {
                std::array<double, 4> r{1e9, -1e9, 1e9, -1e9};
                for (const auto& [s, t] : texture_outline(face, format, shape.sides[i], size)) r = {std::min(r[0], s), std::max(r[1], s), std::min(r[2], t), std::max(r[3], t)};
                return r;
            };
            fit_texture(face, format, shape.sides[i], size, 2, 1);
            auto r = range();
            CHECK(r[1] - r[0] == Approx(2).margin(1e-3));
            CHECK(r[3] - r[2] == Approx(1).margin(1e-3));
            shift_texture(face, format, shape.sides[i], size, 64, 0);
            CHECK(range()[0] == Approx(r[0] + 0.25).margin(1e-3));
            align_texture(face, format, shape.sides[i], size, TextureEdge::left);
            CHECK(std::abs(std::remainder(range()[0], 1)) < 1e-3);
            align_texture(face, format, shape.sides[i], size, TextureEdge::bottom);
            CHECK(std::abs(std::remainder(range()[3], 1)) < 1e-3);
            r = range();
            scale_texture(face, format, shape.sides[i], 2, 2);
            CHECK(range()[1] - range()[0] == Approx(1).margin(1e-3));
            scale_texture(face, format, shape.sides[i], 0.5, 0.5);
            for (int k = 0; k < 4; ++k) turn_texture(face, format, shape.sides[i], 90);
            CHECK(range()[0] == Approx(r[0]).margin(1e-2));
            CHECK(range()[2] == Approx(r[2]).margin(1e-2));
        }
        // Around a corner the picture goes on without a seam.
        for (std::size_t a = 0; a < 6; ++a) {
            for (std::size_t b = 0; b < 6; ++b) {
                if (std::abs(dot(brush.faces[a].plane().normal, brush.faces[b].plane().normal)) > 0.5) continue;
                Face to = brush.faces[b];
                wrap_texture(brush.faces[a], to, format, shape.sides[b]);
                int shared = 0;
                for (const Vec3& p : shape.sides[a]) {
                    for (const Vec3& q : shape.sides[b]) {
                        if (length(p - q) > 0.01) continue;
                        ++shared;
                        check_uv(uv(brush.faces[a], format, p), uv(to, format, p), 0.01);
                    }
                }
                CHECK(shared == 2);
            }
        }
    }
}

TEST_CASE("Curves: caps, thickness and lines", "[map][patch]") {
    const Aabb box{{0, 0, 0}, {128, 128, 64}};
    for (const CurveKind kind : {CurveKind::sheet, CurveKind::pipe, CurveKind::quarter, CurveKind::end_cap, CurveKind::cone}) {
        CAPTURE(static_cast<int>(kind));
        Patch patch = make_curve(kind, box, Heading::north, 1);
        Primitive p;
        p.data = patch;
        Mesh mesh;
        build_mesh(p, mesh);
        CHECK(mesh.indices.size() > 0);
        if (kind != CurveKind::sheet) check_box(mesh.bounds, box);
        const std::size_t triangles = mesh.indices.size();
        for (const PatchLines which : {PatchLines::columns, PatchLines::rows}) {
            const int width = patch.width, height = patch.height;
            REQUIRE(add_lines(patch, which));
            CHECK(patch.width * patch.height > width * height);
            REQUIRE(remove_lines(patch, which));
            CHECK(patch.width == width);
            CHECK(patch.height == height);
        }
        CHECK(triangles > 0);
        for (const Patch& part : thicken(patch, 8)) CHECK(part.points.size() == static_cast<std::size_t>(part.width * part.height));
        fit_texture(patch, 2, 1);
        CHECK(patch.at(patch.width - 1, 0).s == Approx(2));
    }
    CHECK(make_caps(make_curve(CurveKind::pipe, box, Heading::east, 0)).size() == 2);
    CHECK(make_caps(make_curve(CurveKind::cone, box, Heading::east, 0)).size() == 1);
    CHECK(thicken(make_curve(CurveKind::pipe, box, Heading::east, 0), 8).size() == 3); // back and two rings
    CHECK(thicken(make_curve(CurveKind::sheet, box, Heading::east, 0), 8).size() == 5);
    // Splitting a curve does not change its shape.
    Patch patch = make_curve(CurveKind::quarter, box, Heading::east, 0);
    const Vec3 middle = (patch.at(0, 0).position + patch.at(1, 0).position * 2 + patch.at(2, 0).position) * 0.25;
    REQUIRE(add_lines(patch, PatchLines::columns));
    CHECK(length(patch.at(2, 0).position - middle) < 0.01);
    while (patch.width < max_patch_size) REQUIRE(add_lines(patch, PatchLines::columns));
    CHECK_FALSE(add_lines(patch, PatchLines::columns));
}

TEST_CASE("Turning objects also turns entities", "[map][edit]") {
    MapDocument doc;
    MapEdit edit(doc, "Make");
    const ObjectId lamp = *edit.add_entity("misc_model");
    REQUIRE(edit.set_key(lamp, "origin", "64 0 8"));
    REQUIRE(edit.set_key(lamp, "angle", "10"));
    const ObjectId list[] = {lamp};
    REQUIRE(edit.transform(list, Transform::rotate({0, 0, 1}, 90, {}), true));
    const Entity& entity = doc.content().entities[1];
    CHECK(*entity.find("origin") == "0 64 8");
    CHECK(*entity.find("angle") == "100");
    const Transform before = entity_transform(entity), tilt = Transform::rotate({1, 1, 0}, 40, {});
    REQUIRE(edit.transform(list, tilt, true));
    const Transform after = entity_transform(entity);
    for (const Vec3 v : {Vec3{1, 0, 0}, Vec3{0, 1, 0}, Vec3{0, 0, 1}}) CHECK(length(after.direction(v) - tilt.direction(before.direction(v))) < 1e-3);
    CHECK_FALSE(edit.transform(list, Transform::scale({0, 1, 1}, {}), true));
}

TEST_CASE("Copies, removal, replacement and layers can be undone and saved", "[map][edit]") {
    MapDocument doc;
    std::vector<ObjectId> all;
    {
        MapEdit edit(doc, "Make");
        const ObjectId world = doc.content().entities[0].id;
        const ObjectId wall = *edit.add_primitive(world, make_box({0, 0, 0}, {64, 64, 64}, edit.shader("a/b")));
        const ObjectId door = *edit.add_entity("func_door"), button = *edit.add_entity("func_button");
        REQUIRE(edit.set_key(door, "targetname", "gate"));
        REQUIRE(edit.set_key(button, "target", "gate"));
        const ObjectId leaf = *edit.add_primitive(door, make_box({64, 0, 0}, {128, 8, 64}, edit.shader("a/c")));
        static_cast<void>(*edit.add_primitive(button, make_box({200, 0, 0}, {208, 8, 8}, edit.shader("a/c"))));
        all = {wall, door, button};
        edit.commit();
        static_cast<void>(leaf);
    }
    const std::string start = write_map(doc.content());
    MapEdit edit(doc, "Copy");
    const auto copies = edit.insert(copy_objects(doc.content(), all), {0, 256, 0});
    REQUIRE(copies);
    CHECK(copies->size() == 3);
    REQUIRE(doc.content().entities.size() == 5);
    CHECK(*doc.content().entities[3].find("targetname") == "gate_2");
    CHECK(*doc.content().entities[4].find("target") == "gate_2");
    CHECK(bounds_of(*doc.content().entities[3].primitives[0]).min.y == Approx(256));
    // The same through text, as the clipboard does it.
    const auto text = parse_map(write_map(copy_objects(doc.content(), all)));
    REQUIRE(text);
    CHECK(text->map.entities.size() == 3);

    const int layer = edit.add_layer("Second \"floor\"", {1, 2, 3});
    CHECK(layer == 1);
    REQUIRE(edit.set_layer(*copies, layer));
    const auto again = parse_map(write_map(doc.content()));
    REQUIRE(again);
    std::string reason;
    if (!same_meaning(doc.content(), again->map, &reason)) FAIL(reason);
    CHECK(again->map.layers[1].name == "Second floor");
    REQUIRE(edit.remove_layer(layer));
    CHECK(doc.content().entities[3].layer == 0);
    CHECK_FALSE(edit.remove_layer(0));

    const ObjectId wall = all[0];
    const auto halves = edit.replace(wall, {make_box({0, 0, 0}, {32, 64, 64}, 0), make_box({32, 0, 0}, {64, 64, 64}, 0)});
    REQUIRE(halves);
    CHECK(halves->front() == wall);
    CHECK(doc.content().entities[0].primitives.size() == 3);
    // An entity without its last brush means nothing in the game.
    const ObjectId leaf[] = {doc.content().entities[1].primitives[0]->id};
    REQUIRE(edit.remove(leaf));
    CHECK(doc.content().entities.size() == 4);
    edit.commit();
    REQUIRE(doc.history().undo());
    CHECK(write_map(doc.content()) == start);
    REQUIRE(doc.history().redo());
    CHECK(doc.content().entities.size() == 4);
}

TEST_CASE("Layers of an existing file can be renamed and added", "[map][edit]") {
    const std::string file = "// my map\n//@$& layerdef \"Main\" -1 1 1 1\n//@$& layerdef \"Roof\" -1 255 0 0\n// entity 0\n{\n\"classname\" \"worldspawn\"\n}\n//@$& layer 1\n// entity 1\n{\n\"classname\" \"light\"\n\"origin\" \"0 0 0\"\n}\n";
    MapDocument doc(std::move(parse_map(file)->map));
    REQUIRE(doc.content().layers.size() == 2);
    MapEdit edit(doc, "Layers");
    Layer roof = doc.content().layers[1];
    roof.name = "Top";
    REQUIRE(edit.edit_layer(1, roof));
    CHECK(edit.add_layer("Cellar", {0, 0, 255}) == 2);
    edit.commit();
    const std::string text = write_map(doc.content());
    CHECK(text.find("Roof") == std::string::npos);
    CHECK(text.find("// my map") != std::string::npos);
    const auto again = parse_map(text);
    std::string reason;
    if (!same_meaning(doc.content(), again->map, &reason)) FAIL(reason);
    CHECK(again->map.entities[1].layer == 1);
    REQUIRE(doc.history().undo());
    CHECK(write_map(doc.content()) == file);
}

TEST_CASE("Hidden objects leave the scene and come back", "[map][scene]") {
    MapDocument doc;
    MapEdit edit(doc, "Make");
    const ObjectId world = doc.content().entities[0].id;
    const ObjectId a = *edit.add_primitive(world, make_box({0, 0, 0}, {64, 64, 64}, edit.shader("x")));
    const ObjectId b = *edit.add_primitive(world, make_box({100, 0, 0}, {164, 64, 64}, 0));
    const ObjectId lamp = *edit.add_entity("light");
    REQUIRE(edit.set_key(lamp, "origin", "0 0 100"));
    edit.commit();
    Scene scene;
    Scene::Hidden hidden;
    scene.sync(doc.content(), &hidden);
    CHECK((scene.find(a) && scene.find(b) && scene.find(lamp)));
    hidden.objects = {a, lamp};
    CHECK(scene.sync(doc.content(), &hidden).removed.size() == 2);
    CHECK_FALSE(scene.find(a));
    CHECK(scene.pick({{32, 32, 200}, {0, 0, -1}}).empty());
    hidden.objects.clear();
    hidden.layers = {true};
    scene.sync(doc.content(), &hidden);
    CHECK_FALSE(scene.find(b));
    hidden.layers.clear();
    CHECK(scene.sync(doc.content(), &hidden).updated.size() == 3);
    CHECK(scene.pick({{32, 32, 200}, {0, 0, -1}}).size() == 1);
}

TEST_CASE("Converting a map to Valve 220 leaves every texture in its place", "[shapes][texture][format]") {
    MapContent map = generate_test_map({300, 10, 20, 7});
    std::mt19937 random(3);
    const auto pick = [&](double low, double high) { return low + (high - low) * static_cast<double>(random() % 10000) / 10000; };
    for (Entity& entity : map.entities) {
        for (PrimitivePtr& p : entity.primitives) {
            if (!p->brush()) continue;
            auto copy = std::make_shared<Primitive>(*p);
            for (Face& f : std::get<Brush>(copy->data).faces) {
                for (Vec3& at : f.points) at = at + Vec3{pick(-9, 9), pick(-9, 9), pick(-9, 9)}; // slopes
                f.tex = {pick(-900, 900), pick(-900, 900), pick(-360, 360), pick(0.1, 3) * (random() % 4 ? 1 : -1), random() % 20 ? pick(-3, -0.1) : 0};
                f.has_flags = true, f.flags = {134217728, 0, 0};
            }
            copy->raw = {};
            p = std::move(copy);
        }
    }
    MapDocument document(std::move(map));
    const MapContent before = document.content();
    const std::string text = write_map(before);
    {
        MapEdit edit(document, "Convert");
        REQUIRE(edit.set_brush_format(FaceFormat::valve220));
        edit.commit();
    }
    const auto again = parse_map(write_map(document.content()));
    REQUIRE(again);
    CHECK(again->map.brush_format == FaceFormat::valve220);
    std::size_t sides = 0;
    double worst = 0;
    for (std::size_t e = 0; e < before.entities.size(); ++e) {
        REQUIRE(again->map.entities[e].primitives.size() == before.entities[e].primitives.size());
        for (std::size_t i = 0; i < before.entities[e].primitives.size(); ++i) {
            const Brush *a = before.entities[e].primitives[i]->brush(), *b = again->map.entities[e].primitives[i]->brush();
            REQUIRE(!a == !b);
            if (!a) continue;
            REQUIRE(a->faces.size() == b->faces.size());
            for (std::size_t f = 0; f < a->faces.size(); ++f, ++sides) {
                CHECK(a->faces[f].points == b->faces[f].points);
                CHECK(b->faces[f].flags == a->faces[f].flags);
                const TextureProjection p = texture_projection(a->faces[f], a->format), q = texture_projection(b->faces[f], b->format);
                for (const Vec3 at : {Vec3{0, 0, 0}, Vec3{8192, -8192, 4096}, a->faces[f].points[1]}) {
                    worst = std::max({worst, std::abs(dot(p.s, at) + p.s0 - dot(q.s, at) - q.s0), std::abs(dot(p.t, at) + p.t0 - dot(q.t, at) - q.t0)});
                }
            }
        }
    }
    CHECK(sides > 1000);
    CHECK(worst < 1e-6); // pixels
    document.history().undo();
    CHECK(document.content().brush_format == FaceFormat::quake);
    CHECK(write_map(document.content()) == text);
    document.history().redo();
    CHECK(document.content().brush_format == FaceFormat::valve220);
    MapEdit back(document, "Back");
    CHECK_FALSE(back.set_brush_format(FaceFormat::quake));
    CHECK_FALSE(back.set_brush_format(FaceFormat::brush_primitives));
}

TEST_CASE("An empty map takes any format, and a straight wall keeps short numbers", "[shapes][format]") {
    MapDocument document;
    MapEdit edit(document, "Format");
    REQUIRE(edit.set_brush_format(FaceFormat::valve220));
    CHECK(edit.add_primitive(document.content().entities[0].id, make_box({0, 0, 0}, {8, 8, 8}, 0, FaceFormat::valve220)));
    CHECK_FALSE(edit.add_primitive(document.content().entities[0].id, make_box({0, 0, 0}, {8, 8, 8}, 0)));
    for (Face face : make_box({0, 0, 0}, {64, 64, 64}, 0).faces) {
        const Face fresh = make_face(face.points[0], face.points[1], face.points[2], 0, FaceFormat::valve220);
        to_valve220(face);
        CHECK(face.tex == fresh.tex);
    }
}
