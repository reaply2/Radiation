#pragma once
#include <filesystem>
#include <functional>
#include <memory>
#include <vector>

namespace spline {

// Calls back from its own thread, a moment after files below these folders
// were added, removed or written. Several changes in a row give one call.
class FolderWatcher {
public:
    FolderWatcher(const std::vector<std::filesystem::path>& folders, std::function<void()> changed);
    ~FolderWatcher();
    FolderWatcher(const FolderWatcher&) = delete;
    FolderWatcher& operator=(const FolderWatcher&) = delete;

private:
    struct State;
    std::unique_ptr<State> state_;
};

} // namespace spline
