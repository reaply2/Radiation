// spline-mcp: the MCP server over standard input and output.
#include "core/build_info.h"
#include "core/crash.h"
#include "core/log.h"
#include "core/platform.h"
#include "mcp/server.h"

#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <thread>

#if defined(_WIN32)
#include <fcntl.h>
#include <io.h>
#else
#include <csignal>
#include <unistd.h>
#endif

using namespace spline;

namespace {

constexpr const char* usage =
    "spline-mcp --headless --root <project folder> [options]\n"
    "  --root <folder>    tools may read and save here. Can be repeated\n"
    "  --assets <folder>  tools may read here. Can be repeated\n"
    "  --config <file>    game profiles, see docs/mcp.md\n"
    "  --verbose          write more to the log on stderr\n"
    "  --version\n";

constexpr std::size_t max_message = 64 << 20;

long read_some(char* buffer, unsigned size) {
#if defined(_WIN32)
    return _read(0, buffer, size);
#else
    return static_cast<long>(::read(0, buffer, size));
#endif
}

struct Queue {
    std::mutex mutex;
    std::condition_variable wake;
    std::deque<std::string> messages; // an empty one stands for a message that was too long
    bool closed = false;
};

// Reads lines until the client closes the pipe.
void read_messages(Queue& queue, mcp::Server& server) {
    std::string line;
    bool too_long = false;
    std::vector<char> buffer(1 << 16);
    const auto deliver = [&] {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (!line.empty() || too_long) {
            if (too_long) line.clear();
            else server.note_cancellation(line);
            const std::lock_guard lock(queue.mutex);
            queue.messages.push_back(std::move(line));
            queue.wake.notify_one();
        }
        line = {};
        too_long = false;
    };
    for (long count; (count = read_some(buffer.data(), static_cast<unsigned>(buffer.size()))) > 0;) {
        std::string_view data(buffer.data(), static_cast<std::size_t>(count));
        while (!data.empty()) {
            const std::size_t end = data.find('\n');
            if (!too_long) line.append(data.substr(0, end));
            if (line.size() > max_message) {
                too_long = true;
                line = {};
            }
            if (end == std::string_view::npos) break;
            deliver();
            data.remove_prefix(end + 1);
        }
    }
    deliver();
    const std::lock_guard lock(queue.mutex);
    queue.closed = true;
    queue.wake.notify_one();
}

int fail(const std::string& message) {
    std::fprintf(stderr, "%s\n", message.c_str());
    return 2;
}

} // namespace

int main(int argc, char** argv) {
    report_crashes_to_stderr();
    const std::vector<std::string> args = command_line_utf8(argc, argv);
    mcp::WorkspaceConfig config;
    bool headless = false, verbose = false;
    for (std::size_t i = 1; i < args.size(); ++i) {
        const std::string& arg = args[i];
        const bool more = i + 1 < args.size();
        if (arg == "--headless") {
            headless = true;
        } else if (arg == "--verbose") {
            verbose = true;
        } else if (arg == "--version") {
            std::printf("spline-mcp %s (%s, %s)\n", build_info().version, build_info().commit, build_info().type);
            return 0;
        } else if (arg == "--root" && more) {
            config.roots.push_back(path_from_utf8(args[++i]));
        } else if (arg == "--assets" && more) {
            config.assets.push_back(path_from_utf8(args[++i]));
        } else if (arg == "--config" && more) {
            auto profiles = mcp::read_profiles(path_from_utf8(args[++i]));
            if (!profiles) return fail(profiles.error().text());
            config.profiles = std::move(*profiles);
        } else {
            return fail(usage);
        }
    }
    if (!headless) return fail("Only --headless works so far. Attaching to a running editor comes with milestone 4.");
    log::set_level(verbose ? log::Level::debug : log::Level::info);
    auto workspace = mcp::Workspace::open(std::move(config));
    if (!workspace) return fail(workspace.error().text());

#if defined(_WIN32)
    _setmode(0, _O_BINARY);
    _setmode(1, _O_BINARY);
#else
    std::signal(SIGPIPE, SIG_IGN);
#endif
    log::info("mcp", std::string("spline-mcp ") + build_info().version + " is ready");

    mcp::Server server(**workspace);
    Queue queue;
    std::thread reader([&] { read_messages(queue, server); });
    for (;;) {
        std::string message;
        {
            std::unique_lock lock(queue.mutex);
            queue.wake.wait(lock, [&] { return !queue.messages.empty() || queue.closed; });
            if (queue.messages.empty()) break;
            message = std::move(queue.messages.front());
            queue.messages.pop_front();
        }
        const std::optional<std::string> reply = message.empty() ? mcp::parse_error("The message is larger than 64 MB.") : server.handle(message);
        if (!reply) continue;
        const std::string line = *reply + "\n";
        if (std::fwrite(line.data(), 1, line.size(), stdout) != line.size() || std::fflush(stdout) != 0) {
            // The client is gone, and the reader may wait forever.
            log::error("mcp", "the client closed the output");
            std::_Exit(1);
        }
    }
    reader.join();
    return 0;
}
