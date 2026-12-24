#pragma once
// The guided first map: a list of steps that notices what is done.
#include "ui/actions.h"
#include "ui/play.h"

namespace spline {

class Guide {
public:
    Guide(Editor& editor, Play& play, Actions& actions) : editor_(editor), play_(play), actions_(actions) {}
    void draw(); // its own window
    bool open = false;
    // Which steps are done, in their order.
    std::vector<bool> done();

private:
    Editor& editor_;
    Play& play_;
    Actions& actions_;
    std::vector<bool> known_;
    std::array<std::uint64_t, 4> seen_{UINT64_MAX, 0, 0, 0};
};

} // namespace spline
