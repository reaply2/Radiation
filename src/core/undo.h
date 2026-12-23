#pragma once
// One undo history per document. Maps, graphs and waypoints all use it.
#include <cstddef>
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
    bool can_redo() const { return position_ < commands_.size(); }

    void mark_saved();
    bool modified() const { return saved_ != static_cast<std::ptrdiff_t>(position_); }

    // For the history list. Entries before position() are applied.
    std::size_t size() const { return commands_.size(); }
    std::size_t position() const { return position_; }
    const std::string& label(std::size_t index) const { return commands_[index]->label(); }
    std::size_t memory_bytes() const { return memory_; }

private:
    std::vector<std::unique_ptr<Command>> commands_;
    std::size_t position_ = 0;
    std::ptrdiff_t saved_ = 0; // -1 when the saved state can no longer be reached
    std::size_t memory_ = 0;
    std::size_t limit_;
};

} // namespace spline
