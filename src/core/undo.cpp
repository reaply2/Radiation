#include "core/undo.h"

namespace spline {

void UndoStack::push(std::unique_ptr<Command> command) {
    while (steps_.size() > position_) {
        memory_ -= steps_.back().command->memory_bytes();
        steps_.pop_back();
    }
    memory_ += command->memory_bytes();
    steps_.push_back({std::move(command), next_state_++});
    ++position_;

    // Always keep the newest step, even when it is over the limit by itself.
    std::size_t drop = 0;
    while (memory_ > limit_ && drop + 1 < steps_.size()) {
        memory_ -= steps_[drop].command->memory_bytes();
        ++drop;
    }
    if (drop > 0) {
        first_state_ = steps_[drop - 1].state;
        steps_.erase(steps_.begin(), steps_.begin() + static_cast<std::ptrdiff_t>(drop));
        position_ -= drop;
    }
}

bool UndoStack::undo() {
    if (!can_undo()) return false;
    steps_[--position_].command->undo();
    return true;
}

bool UndoStack::redo() {
    if (!can_redo()) return false;
    steps_[position_++].command->redo();
    return true;
}

} // namespace spline
