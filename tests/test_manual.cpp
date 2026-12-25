// The manual must have a page with a text and a picture for everything.
#include "core/platform.h"
#include "script/lesson.h"
#include "script/manual.h"
#include "temp_dir.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>

using namespace spline;

namespace {

const std::filesystem::path texts = std::filesystem::path(SPLINE_DATA).parent_path() / "docs" / "manual";
const std::filesystem::path catalogue = std::filesystem::path(SPLINE_DATA) / "catalogue";

} // namespace

TEST_CASE("The manual has a text and a picture for every node, and no dead links", "[manual]") {
    const auto manual = make_manual(texts, catalogue);
    REQUIRE(manual);
    for (const std::string& problem : manual->problems) FAIL_CHECK(problem);
    CHECK(manual->pages.size() > 250);

    const auto scripts = ScriptCatalogue::load(catalogue);
    REQUIRE(scripts);
    const auto lessons = Lessons::load(catalogue, *scripts);
    REQUIRE(lessons);
    for (const Lesson& lesson : lessons->all()) {
        if (lesson.node.empty()) continue;
        INFO(lesson.id);
        CHECK(std::find(manual->pictures.begin(), manual->pictures.end(), "nodes/" + lesson.id + ".png") != manual->pictures.end());
    }
    for (const ManualPage& page : manual->pages) {
        INFO(page.id);
        CHECK(!page.title.empty());
        CHECK(!page.group.empty());
        CHECK(!page.text.empty());
        CHECK(page.html.size() > 200);
    }
}

TEST_CASE("The pages of the manual are written with their pictures", "[manual]") {
    TempDir dir;
    const auto manual = make_manual(texts, catalogue);
    REQUIRE(manual);
    REQUIRE(write_manual(*manual, texts, dir.path() / "a b"));
    for (const char* file : {"index.html", "manual.css", "manual.js", "node-gotomarker.html", "pictures/window.png"}) {
        INFO(file);
        CHECK(std::filesystem::exists(dir.path() / "a b" / file));
    }
}

TEST_CASE("A path becomes an address that a browser understands", "[manual]") {
#ifdef _WIN32
    CHECK(url_of_file(path_from_utf8("C:/My maps/a#b.html")) == "file:///C:/My%20maps/a%23b.html");
    CHECK(url_of_file(path_from_utf8("C:/\xc3\xa4/a.html")) == "file:///C:/%C3%A4/a.html");
#else
    CHECK(url_of_file(path_from_utf8("/my maps/a#b.html")) == "file:///my%20maps/a%23b.html");
#endif
}
