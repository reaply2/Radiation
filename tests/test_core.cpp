#include "core/color_text.h"
#include "core/jobs.h"
#include "core/log.h"
#include "core/math.h"
#include "core/platform.h"
#include "core/undo.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <numeric>
#include <stdexcept>

using namespace spline;

TEST_CASE("Colours in texts are read as the game reads them", "[core][colors]") {
    const auto runs = color_runs("Hi ^1red ^^6x^");
    REQUIRE(runs.size() == 3);
    CHECK((runs[0].text == "Hi " && runs[0].code == 0));
    CHECK((runs[1].text == "red ^" && runs[1].code == '1')); // the first ^ of two is only a letter
    CHECK((runs[2].text == "x^" && runs[2].code == '6'));
}

TEST_CASE("Colours are put into a text without breaking it", "[core][colors]") {
    CHECK(without_colors("^1a^7b^") == "ab^");
    CHECK(text_color('6') == std::array<std::uint8_t, 3>{255, 0, 255});
    CHECK(text_color('q') == text_color('1')); // ColorIndex looks at five bits
    std::string s = "Hello all";
    CHECK(insert_color(s, 6, 6, '6') == 8);
    CHECK(s == "Hello ^6all");
    // Another click replaces the colour, wherever the cursor is around the code.
    for (const std::size_t at : {std::size_t{6}, std::size_t{7}, std::size_t{8}}) {
        insert_color(s, at, at, '2');
        CHECK(s == "Hello ^2all");
    }
    // Only the marked word, and the rest keeps its colour.
    s = "^3one two three";
    insert_color(s, 6, 9, '1');
    CHECK(s == "^3one ^1two^3 three");
    s = "one two";
    insert_color(s, 7, 4, '1');
    CHECK(s == "one ^1two");
    s.clear();
    CHECK(insert_color(s, 5, 9, '1') == 2);
    CHECK(s == "^1");
}

TEST_CASE("Planes use the winding of the map format", "[core][math]") {
    // The top side of a box as q3map2 and Radiant write it.
    const Plane top = Plane::from_points({0, 0, 64}, {0, 64, 64}, {64, 0, 64});
    CHECK(top.normal == Vec3{0, 0, 1});
    CHECK(top.dist == Catch::Approx(64));
    CHECK_FALSE(Plane::from_points({0, 0, 0}, {1, 1, 1}, {2, 2, 2}).valid());
}

TEST_CASE("Boxes grow and intersect", "[core][math]") {
    Aabb box;
    CHECK(box.empty());
    CHECK(box.size() == Vec3{});
    box.add(Vec3{1, 2, 3});
    box.add(Vec3{-1, 5, 3});
    CHECK(box.size() == Vec3{2, 3, 0});
    Aabb other;
    CHECK_FALSE(box.intersects(other));
    other.add(Vec3{0, 3, 3});
    CHECK(box.intersects(other));
}

TEST_CASE("Paths keep non-ASCII characters", "[core]") {
    const std::string name = "C:/M\xC3\xA4ps/\xE6\x97\xA5\xE6\x9C\xAC/a b.map";
    CHECK(path_to_utf8(path_from_utf8(name)) == name);
    CHECK(ascii_lower("Textures/ABC\xC3\x84") == "textures/abc\xC3\x84");
    CHECK(iequals("Common/Caulk", "common/CAULK"));
    CHECK_FALSE(iequals("caulk", "caulk2"));
}

TEST_CASE("Jobs run, report, fail and cancel", "[core][jobs]") {
    JobSystem jobs(4);
    std::atomic<int> count{0};
    std::vector<JobPtr> list;
    for (int i = 0; i < 200; ++i) list.push_back(jobs.submit("add", [&](Job&) { ++count; }));
    for (const auto& job : list) job->wait();
    CHECK(count == 200);

    const auto bad = jobs.submit("bad", [](Job&) { throw std::runtime_error("disk full"); });
    bad->wait();
    CHECK(bad->state() == JobState::failed);
    CHECK(bad->message() == "disk full");

    std::atomic<bool> started{false};
    const auto slow = jobs.submit("slow", [&](Job& job) {
        started = true;
        while (!job.cancel_requested()) std::this_thread::yield();
    });
    while (!started) std::this_thread::yield();
    slow->cancel();
    slow->wait();
    CHECK(slow->state() == JobState::cancelled);
}

TEST_CASE("parallel_for covers every index once, also inside a job", "[core][jobs]") {
    JobSystem jobs(3);
    std::vector<std::atomic<int>> hits(10000);
    const auto body = [&](std::size_t begin, std::size_t end) {
        for (std::size_t i = begin; i < end; ++i) ++hits[i];
    };
    jobs.parallel_for(hits.size(), 64, body);
    std::vector<JobPtr> nested;
    for (int i = 0; i < 6; ++i) nested.push_back(jobs.submit("nested", [&](Job&) { jobs.parallel_for(hits.size(), 100, body); }));
    for (const auto& job : nested) {
        job->wait();
        CHECK(job->state() == JobState::succeeded);
    }
    CHECK(std::all_of(hits.begin(), hits.end(), [](const auto& h) { return h == 7; }));
    jobs.parallel_for(0, 1, [](std::size_t, std::size_t) { FAIL("nothing to do"); });
    CHECK_THROWS_AS(jobs.parallel_for(100, 1, [](std::size_t b, std::size_t) { if (b == 50) throw std::runtime_error("x"); }), std::runtime_error);
}

TEST_CASE("Results reach the main thread only when it asks", "[core][jobs]") {
    JobSystem jobs(2);
    std::thread::id ran_on;
    jobs.submit("work", [&](Job&) { jobs.post_to_main([&] { ran_on = std::this_thread::get_id(); }); })->wait();
    CHECK(ran_on == std::thread::id{});
    CHECK(jobs.run_main_queue() == 1);
    CHECK(ran_on == std::this_thread::get_id());
}

namespace {
class SetValue final : public Command {
public:
    SetValue(int& target, int value, std::size_t memory = 10)
        : Command("set " + std::to_string(value)), target_(target), before_(target), after_(value), memory_(memory) {
        target = value;
    }
    void undo() override { target_ = before_; }
    void redo() override { target_ = after_; }
    std::size_t memory_bytes() const override { return memory_; }

private:
    int& target_;
    int before_, after_;
    std::size_t memory_;
};
} // namespace

TEST_CASE("Undo history tracks the saved state", "[core][undo]") {
    int value = 0;
    UndoStack undo;
    CHECK_FALSE(undo.undo());
    undo.push(std::make_unique<SetValue>(value, 1));
    undo.push(std::make_unique<SetValue>(value, 2));
    CHECK(undo.modified());
    undo.mark_saved();
    CHECK_FALSE(undo.modified());
    CHECK(undo.undo());
    CHECK(value == 1);
    CHECK(undo.modified());
    CHECK(undo.redo());
    CHECK_FALSE(undo.modified());
    CHECK(undo.undo());
    undo.push(std::make_unique<SetValue>(value, 3)); // the saved state is gone for good
    CHECK_FALSE(undo.can_redo());
    CHECK(undo.modified());
    CHECK(undo.undo());
    CHECK(undo.undo());
    CHECK(value == 0);
    CHECK(undo.modified());
}

TEST_CASE("Undo history drops the oldest steps when memory runs out", "[core][undo]") {
    int value = 0;
    UndoStack undo(100);
    for (int i = 1; i <= 50; ++i) undo.push(std::make_unique<SetValue>(value, i));
    CHECK(undo.memory_bytes() <= 100);
    CHECK(undo.size() == 10);
    while (undo.undo()) {}
    CHECK(value == 40);
    CHECK(undo.modified()); // the state at load time cannot be reached
    undo.push(std::make_unique<SetValue>(value, 99, 1000)); // one huge step still undoes
    CHECK(undo.undo());
    CHECK(value == 40);
}
