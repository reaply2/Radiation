#include "mcp/transport.h"

#include "core/log.h"
#include "core/platform.h"

#include <condition_variable>
#include <deque>
#include <thread>

namespace spline::mcp {
namespace {

constexpr std::size_t max_message = 64 << 20;

struct Queue {
    std::mutex mutex;
    std::condition_variable wake;
    std::deque<std::string> messages; // an empty one stands for a message that was too long
    bool closed = false;
};

// Reads lines until the client closes the pipe.
void read_messages(Queue& queue, Server& server, const ReadSome& read) {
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
    for (long count; (count = read(buffer.data(), static_cast<unsigned>(buffer.size()))) > 0;) {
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

} // namespace

bool serve(Server& server, const ReadSome& read, const WriteAll& write) {
    // The reader may still wait for the client after a failed write, so what it
    // uses must live until it ends. The caller closes the connection then.
    Queue queue;
    std::thread reader([&] { read_messages(queue, server, read); });
    bool good = true;
    for (;;) {
        std::string message;
        {
            std::unique_lock lock(queue.mutex);
            queue.wake.wait(lock, [&] { return !queue.messages.empty() || queue.closed; });
            if (queue.messages.empty()) break;
            message = std::move(queue.messages.front());
            queue.messages.pop_front();
        }
        const std::optional<std::string> reply = message.empty() ? parse_error("The message is larger than 64 MB.") : server.handle(message);
        if (!reply || !good) continue;
        good = write(*reply + "\n");
        if (!good) log::error("mcp", "the client closed the output");
    }
    reader.join();
    return good;
}

json make_hello(const WorkspaceConfig& config) {
    json roots = json::array(), assets = json::array();
    for (const auto& folder : config.roots) roots.push_back(path_to_utf8(folder));
    for (const auto& folder : config.assets) assets.push_back(path_to_utf8(folder));
    return {{"spline_attach", 1}, {"roots", roots}, {"assets", assets}};
}

Result<WorkspaceConfig> read_hello(std::string_view line) {
    const Error wrong{ErrorCode::unsupported, "this program does not speak the same language.", "", "Use the spline-mcp that came with this editor."};
    const json hello = json::parse(line, nullptr, false);
    if (!hello.is_object() || hello.value("spline_attach", json()) != 1) return wrong;
    WorkspaceConfig config;
    for (const auto& [key, list] : {std::pair("roots", &config.roots), std::pair("assets", &config.assets)}) {
        const json folders = hello.value(key, json::array());
        if (!folders.is_array() || folders.size() > 1000) return wrong;
        for (const json& folder : folders) {
            if (!folder.is_string()) return wrong;
            list->push_back(path_from_utf8(folder.get<std::string>()));
        }
    }
    return config;
}

} // namespace spline::mcp
