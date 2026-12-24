#pragma once
// Lists of what is in the map: entities, layers, sets and the undo history.
#include "ui/editor.h"

namespace spline {

class Outliner {
public:
    explicit Outliner(Editor& editor) : editor_(editor) {}
    void draw();
    void draw_history();

private:
    void draw_objects();
    void draw_layers();
    void draw_groups();
    void draw_sets();

    Editor& editor_;
    char text_[128] = {}, set_name_[64] = {};
    std::vector<std::uint32_t> shown_; // entity indices
    std::string shown_text_;
    std::uint64_t shown_state_ = UINT64_MAX, shown_document_ = UINT64_MAX;
    std::size_t history_size_ = 0;
};

} // namespace spline
