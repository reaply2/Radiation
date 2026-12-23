#include "core/undo.h"

namespace spline {

void UndoStack::push(std::unique_ptr<Command> command) {
    if (saved_ > static_cast<std::ptrdiff_t>(position_)) saved_ = -1;
    while (commands_.size() > position_) {
        memory_ -= commands_.back()->memory_bytes();
        commands_.pop_back();
    }
    memory_ += command->memory_bytes();
    commands_.push_back(std::move(command));
    ++position_;

    // Always keep the newest step, even when it is over the limit by itself.
    std::size_t drop = 0;
    while (memory_ > limit_ && drop + 1 < commands_.size()) {
        memory_ -= commands_[drop]->memory_bytes();
        ++drop;
    }
    if (drop > 0) {
        commands_.erase(commands_.begin(), commands_.begin() + static_cast<std::ptrdiff_t>(drop));
        position_ -= drop;
        saved_ = saved_ < static_cast<std::ptrdiff_t>(drop) ? -1 : saved_ - static_cast<std::ptrdiff_t>(drop);
    }
}

bool UndoStack::undo() {
    if (!can_undo()) return false;
    commands_[--position_]->undo();
    return true;
}

bool UndoStack::redo() {
    if (!can_redo()) return false;
    commands_[position_++]->redo();
    return true;
}

void UndoStack::mark_saved() { saved_ = static_cast<std::ptrdiff_t>(position_); }

} // namespace spline
