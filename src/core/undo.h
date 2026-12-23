#pragma once
// One undo history per document. Maps, graphs and waypoints all use it.
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace spline {

class Command {
public:
    virtual ~Command() = default;
    virtual void undo() = 0;
    virtual void redo() = 0;
    virtual std::size_t memory_bytes() const = 0;
    const std::string& label() const { return label_; }

protected:
    explicit Command(std::string label) : label_(std::move(label)) {}

private:
    std::string label_;
};

class UndoStack {
public:
    explicit UndoStack(std::size_t memory_limit = std::size_t{512} << 20) : limit_(memory_limit) {}

    // Records a command that has already been applied. Drops the redo branch.
    void push(std::unique_ptr<Command> command);
    bool undo(); // false when there is nothing to undo
    bool redo();
    bool can_undo() const { return position_ > 0; }
    bool can_redo() const { return position_ < steps_.size(); }

    // Names the state of the document. Coming back to a state gives the same
    // number, and a new edit never does.
    std::uint64_t state() const { return position_ == 0 ? first_state_ : steps_[position_ - 1].state; }
    void mark_saved() { saved_ = state(); }
    // For a save that ran in the background while the user went on.
    void mark_saved(std::uint64_t saved_state) { saved_ = saved_state; }
    bool modified() const { return saved_ != state(); }

    // For the history list. Entries before position() are applied.
    std::size_t size() const { return steps_.size(); }
    std::size_t position() const { return position_; }
    const std::string& label(std::size_t index) const { return steps_[index].command->label(); }
    std::size_t memory_bytes() const { return memory_; }

private:
    struct Step {
        std::unique_ptr<Command> command;
        std::uint64_t state; // after this step
    };
    std::vector<Step> steps_;
    std::size_t position_ = 0;
    std::uint64_t first_state_ = 0, next_state_ = 1, saved_ = 0;
    std::size_t memory_ = 0;
    std::size_t limit_;
};

} // namespace spline
