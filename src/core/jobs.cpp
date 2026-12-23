#include "core/jobs.h"

#include "core/log.h"
#include "core/profile.h"

#include <algorithm>
#include <exception>

namespace spline {

const char* to_string(JobState state) {
    switch (state) {
    case JobState::queued: return "queued";
    case JobState::running: return "running";
    case JobState::succeeded: return "succeeded";
    case JobState::failed: return "failed";
    case JobState::cancelled: return "cancelled";
    }
    return "failed";
}

std::string Job::message() const {
    const std::lock_guard lock(mutex_);
    return message_;
}

void Job::wait() const {
    std::unique_lock lock(mutex_);
    done_.wait(lock, [this] { return finished(); });
}

void Job::report(float progress, std::string message) {
    progress_.store(std::clamp(progress, 0.0f, 1.0f), std::memory_order_relaxed);
    const std::lock_guard lock(mutex_);
    message_ = std::move(message);
}

void Job::finish(JobState state, std::string message) {
    {
        const std::lock_guard lock(mutex_);
        if (!message.empty()) message_ = std::move(message);
        if (state == JobState::succeeded) progress_ = 1.0f;
        state_.store(state, std::memory_order_release);
    }
    done_.notify_all();
}

JobSystem::JobSystem(unsigned threads) {
    if (threads == 0) threads = std::max(2u, std::thread::hardware_concurrency()) - 1;
    threads_.reserve(threads);
    for (unsigned i = 0; i < threads; ++i) threads_.emplace_back([this] { worker(); });
}

JobSystem::~JobSystem() {
    std::deque<Item> dropped;
    {
        const std::lock_guard lock(mutex_);
        stop_ = true;
        dropped.swap(queue_);
        for (const JobPtr& job : running_) job->cancel();
    }
    wake_.notify_all();
    for (Item& item : dropped) item.job->finish(JobState::cancelled, "The program is closing.");
    for (std::thread& t : threads_) t.join();
}

JobPtr JobSystem::submit(std::string name, Function function) {
    auto job = std::make_shared<Job>(std::move(name));
    bool accepted = false;
    {
        const std::lock_guard lock(mutex_);
        if (!stop_) {
            queue_.push_back({job, std::move(function)});
            accepted = true;
        }
    }
    if (accepted) {
        wake_.notify_one();
    } else {
        job->finish(JobState::cancelled, "The program is closing.");
    }
    return job;
}

void JobSystem::worker() {
    for (;;) {
        Item item;
        {
            std::unique_lock lock(mutex_);
            wake_.wait(lock, [this] { return stop_ || !queue_.empty(); });
            if (stop_) return;
            item = std::move(queue_.front());
            queue_.pop_front();
            running_.push_back(item.job);
        }
        Job& job = *item.job;
        if (job.cancel_requested()) {
            job.finish(JobState::cancelled, "Cancelled before it started.");
        } else {
            SPLINE_ZONE("job");
            job.state_.store(JobState::running, std::memory_order_release);
            JobState state = JobState::succeeded;
            std::string message;
            try {
                item.function(job);
                if (job.cancel_requested()) state = JobState::cancelled;
            } catch (const std::exception& e) {
                state = job.cancel_requested() ? JobState::cancelled : JobState::failed;
                message = e.what();
            } catch (...) {
                state = JobState::failed;
                message = "Unknown error.";
            }
            if (state == JobState::failed) log::error("jobs", job.name() + ": " + message);
            item.function = nullptr; // free captures before anyone waiting continues
            job.finish(state, std::move(message));
        }
        const std::lock_guard lock(mutex_);
        running_.erase(std::find(running_.begin(), running_.end(), item.job));
    }
}

void JobSystem::parallel_for(std::size_t count, std::size_t grain,
                             const std::function<void(std::size_t, std::size_t)>& body) {
    if (count == 0) return;
    grain = std::max<std::size_t>(grain, 1);
    const std::size_t chunks = (count + grain - 1) / grain;
    if (chunks == 1 || threads_.empty()) {
        body(0, count);
        return;
    }
    // Shared, because a helper may start after this call has already returned.
    struct Shared {
        std::atomic<std::size_t> next{0};
        std::size_t done = 0;
        std::exception_ptr error;
        std::mutex mutex;
        std::condition_variable all_done;
    };
    auto shared = std::make_shared<Shared>();
    const auto* body_ptr = &body; // used only while a chunk is claimed, so body is still alive
    const auto run = [shared, body_ptr, count, grain, chunks] {
        for (;;) {
            const std::size_t chunk = shared->next.fetch_add(1, std::memory_order_relaxed);
            if (chunk >= chunks) return;
            std::exception_ptr error;
            try {
                (*body_ptr)(chunk * grain, std::min(count, (chunk + 1) * grain));
            } catch (...) {
                error = std::current_exception();
            }
            const std::lock_guard lock(shared->mutex);
            if (error && !shared->error) shared->error = error;
            if (++shared->done == chunks) shared->all_done.notify_all();
        }
    };
    const std::size_t helpers = std::min<std::size_t>(threads_.size(), chunks - 1);
    for (std::size_t i = 0; i < helpers; ++i) submit("parallel_for", [run](Job&) { run(); });
    run();
    std::unique_lock lock(shared->mutex);
    shared->all_done.wait(lock, [&] { return shared->done == chunks; });
    if (shared->error) std::rethrow_exception(shared->error);
}

void JobSystem::post_to_main(std::function<void()> function) {
    const std::lock_guard lock(main_mutex_);
    main_queue_.push_back(std::move(function));
    if (wake_main_) wake_main_();
}

void JobSystem::set_wake(std::function<void()> wake) {
    const std::lock_guard lock(main_mutex_);
    wake_main_ = std::move(wake);
}

std::size_t JobSystem::run_main_queue() {
    std::vector<std::function<void()>> work;
    {
        const std::lock_guard lock(main_mutex_);
        work.swap(main_queue_);
    }
    for (auto& function : work) function();
    return work.size();
}

} // namespace spline
