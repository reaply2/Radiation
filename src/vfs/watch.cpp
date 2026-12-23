#include "vfs/watch.h"

#include <condition_variable>
#include <mutex>
#include <thread>

#if defined(_WIN32)
#include <windows.h>
#endif

namespace fs = std::filesystem;

namespace spline {

#if defined(_WIN32)

struct FolderWatcher::State {
    HANDLE stop = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    std::vector<HANDLE> handles;
    std::thread thread;
};

FolderWatcher::FolderWatcher(const std::vector<fs::path>& folders, std::function<void()> changed) : state_(std::make_unique<State>()) {
    state_->handles.push_back(state_->stop);
    for (const fs::path& folder : folders) {
        if (state_->handles.size() == MAXIMUM_WAIT_OBJECTS) break;
        const HANDLE handle = FindFirstChangeNotificationW(folder.c_str(), TRUE, FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_DIR_NAME | FILE_NOTIFY_CHANGE_LAST_WRITE | FILE_NOTIFY_CHANGE_SIZE);
        if (handle != INVALID_HANDLE_VALUE) state_->handles.push_back(handle);
    }
    state_->thread = std::thread([state = state_.get(), changed = std::move(changed)] {
        bool pending = false;
        for (;;) {
            const DWORD count = static_cast<DWORD>(state->handles.size());
            const DWORD which = WaitForMultipleObjects(count, state->handles.data(), FALSE, pending ? 400 : INFINITE);
            if (which == WAIT_OBJECT_0 || which == WAIT_FAILED) return;
            if (which == WAIT_TIMEOUT) {
                pending = false;
                changed();
            } else if (which < WAIT_OBJECT_0 + count) {
                pending = true;
                if (!FindNextChangeNotification(state->handles[which - WAIT_OBJECT_0])) return;
            }
        }
    });
}

FolderWatcher::~FolderWatcher() {
    SetEvent(state_->stop);
    state_->thread.join();
    for (std::size_t i = 1; i < state_->handles.size(); ++i) FindCloseChangeNotification(state_->handles[i]);
    CloseHandle(state_->stop);
}

#else

// Compares names, sizes and times every few seconds. Slower to notice than
// inotify, but it needs no watch for each folder.
struct FolderWatcher::State {
    std::mutex mutex;
    std::condition_variable wake;
    bool stop = false;
    std::thread thread;
};

FolderWatcher::FolderWatcher(const std::vector<fs::path>& folders, std::function<void()> changed) : state_(std::make_unique<State>()) {
    state_->thread = std::thread([state = state_.get(), folders, changed = std::move(changed)] {
        const auto look = [&] {
            std::size_t sum = 0;
            for (const fs::path& folder : folders) {
                std::error_code ec;
                fs::recursive_directory_iterator it(folder, fs::directory_options::skip_permission_denied, ec), end;
                for (; !ec && it != end; it.increment(ec)) {
                    std::error_code ignored;
                    if (!it->is_regular_file(ignored)) continue;
                    sum += fs::hash_value(it->path()) ^ (static_cast<std::size_t>(it->file_size(ignored)) * 31 + static_cast<std::size_t>(it->last_write_time(ignored).time_since_epoch().count()));
                }
            }
            return sum;
        };
        std::size_t before = look();
        std::unique_lock lock(state->mutex);
        while (!state->wake.wait_for(lock, std::chrono::seconds(5), [&] { return state->stop; })) {
            const std::size_t now = look();
            if (now != before) changed();
            before = now;
        }
    });
}

FolderWatcher::~FolderWatcher() {
    {
        const std::lock_guard lock(state_->mutex);
        state_->stop = true;
    }
    state_->wake.notify_all();
    state_->thread.join();
}

#endif

} // namespace spline
