// Our own trees and rocks.
#include "vfs/plants.h"

#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <set>

using namespace spline;

TEST_CASE("Every plant is a good model that stands on the ground", "[plants][models]") {
    std::set<std::string> names;
    for (const Plant& p : plants()) {
        INFO(p.file);
        CHECK(names.insert(p.file).second);
        CHECK(find_plant(std::string(plant_folder) + p.file + ".md3") == &p);
        const Model model = make_plant(p);
        REQUIRE_FALSE(model.surfaces.empty());
        CHECK(write_model(model) == write_model(make_plant(p)));
        const auto read = parse_model(write_model(model));
        REQUIRE(read);
        REQUIRE(read->surfaces.size() == model.surfaces.size());
        std::size_t triangles = 0;
        for (std::size_t s = 0; s < model.surfaces.size(); ++s) {
            const Model::Surface &made = model.surfaces[s], &got = read->surfaces[s];
            CHECK(got.shader == made.shader);
            CHECK(made.vertices.size() < 1000); // SHADER_MAX_VERTEXES of the game
            REQUIRE(got.indices == made.indices);
            REQUIRE(got.vertices.size() == made.vertices.size());
            triangles += made.indices.size() / 3;
            for (std::size_t i = 0; i < made.vertices.size(); ++i) {
                double turned = 0;
                for (std::size_t k = 0; k < 3; ++k) {
                    CHECK(std::abs(got.vertices[i].position[k] - made.vertices[i].position[k]) < 0.02);
                    turned += got.vertices[i].normal[k] * made.vertices[i].normal[k];
                }
                CHECK(turned > 0.99);
            }
        }
        CHECK(triangles <= 700);
        CHECK(model.bounds.min.z <= 0);
        CHECK(model.bounds.min.z > -60);
        CHECK(model.bounds.max.z > 15);
    }
    CHECK_FALSE(find_plant("models/spline/none.md3"));
    CHECK_FALSE(find_plant("models/spline/"));
}
