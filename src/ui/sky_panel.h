#pragma once
// The window for the light of the sky. See map/sky.h
#include "map/sky.h"
#include "ui/viewport.h"

namespace spline {

class SkyPanel {
public:
    SkyPanel(Editor& editor, Viewports& views) : editor_(editor), views_(views) {}

    void draw();
    bool shown = false;
    std::function<void()> compile;
    std::function<void()> find_skies; // shows sky textures in Assets
    const std::vector<std::string>& skies(); // on something in this map, as on a brush

private:
    void change(const SkyLight& light); // one undo step for a whole drag

    Editor& editor_;
    Viewports& views_;
    std::vector<std::string> skies_;
    std::uint64_t seen_state_ = UINT64_MAX, seen_document_ = UINT64_MAX;
    const void* seen_assets_ = nullptr;
    std::string chosen_;
    bool dragging_ = false;
};

} // namespace spline
