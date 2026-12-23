#pragma once
// Background work. Workers never touch the UI or OpenGL. They hand results back
// through post_to_main, which the main thread drains once per frame.
#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace spline {

enum class JobState { queued, running, succeeded, failed, cancelled };
const char* to_string(JobState state);

class Job {
public:
    explicit Job(std::string name) : name_(std::move(name)) {}

    const std::string& name() const { return name_; }
    JobState state() const { return state_.load(std::memory_order_acquire); }
    bool finished() const { return state() >= JobState::succeeded; }
    float progress() const { return progress_.load(std::memory_order_relaxed); }
    std::string message() const;
    void cancel() { cancel_.store(true, std::memory_order_relaxed); }
    // Must not be called from inside a job, because all workers could end up waiting.
    void wait() const;

    // For the running function.
    bool cancel_requested() const { return cancel_.load(std::memory_order_relaxed); }
    void report(float progress, std::string message);

private:
    friend class JobSystem;
    void finish(JobState state, std::string message);

    std::string name_;
    std::atomic<JobState> state_{JobState::queued};
    std::atomic<float> progress_{0};
    std::atomic<bool> cancel_{false};
    mutable std::mutex mutex_;
    mutable std::condition_variable done_;
    std::string message_;
};

using JobPtr = std::shared_ptr<Job>;

class JobSystem {
public:
    // The function fails the job by throwing. The message becomes Job::message().
    using Function = std::function<void(Job&)>;

    explicit JobSystem(unsigned threads = 0); // 0 picks one less than the core count
    ~JobSystem(); // cancels everything and waits
    JobSystem(const JobSystem&) = delete;
    JobSystem& operator=(const JobSystem&) = delete;

    JobPtr submit(std::string name, Function function);
    // Runs body(begin, end) over [0, count) on the workers and the calling
    // thread. Safe to call from inside a job. Rethrows the first exception.
    void parallel_for(std::size_t count, std::size_t grain, const std::function<void(std::size_t, std::size_t)>& body);

    void post_to_main(std::function<void()> function);
    // Called from any thread after post_to_main, so a sleeping window can wake up.
    void set_wake(std::function<void()> wake);
    std::size_t run_main_queue(); // main thread only

    unsigned thread_count() const { return static_cast<unsigned>(threads_.size()); }

private:
    struct Item {
        JobPtr job;
        Function function;
    };
    void worker();

    std::mutex mutex_;
    std::condition_variable wake_;
    std::deque<Item> queue_;
    std::vector<JobPtr> running_;
    bool stop_ = false;
    std::vector<std::thread> threads_;

    std::mutex main_mutex_;
    std::vector<std::function<void()>> main_queue_;
    std::function<void()> wake_main_;
};

} // namespace spline
