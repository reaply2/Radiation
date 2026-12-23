// spline-mcp: the MCP server over standard input and output.
#include "core/build_info.h"
#include "core/crash.h"
#include "core/log.h"
#include "core/platform.h"
#include "core/local_socket.h"
#include "mcp/transport.h"

#include <cstdio>
#include <cstdlib>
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
    "spline-mcp --attach [--root <project folder>] [options]\n"
    "  --headless         works on files, without a window\n"
    "  --attach           works in the editor that is open. The user allows it in its preferences\n"
    "  --allow-launch     launch_game may start the game of a profile. With --attach the preferences decide\n"
    "  --root <folder>    tools may read and save here. Can be repeated\n"
    "  --assets <folder>  tools may read here. Can be repeated\n"
    "  --config <file>    game profiles, see docs/mcp.md\n"
    "  --verbose          write more to the log on stderr\n"
    "  --version\n";

long read_some(char* buffer, unsigned size) {
#if defined(_WIN32)
    return _read(0, buffer, size);
#else
    return static_cast<long>(::read(0, buffer, size));
#endif
}

int fail(const std::string& message) {
    std::fprintf(stderr, "%s\n", message.c_str());
    return 2;
}

bool write_all(std::string_view text) {
    if (std::fwrite(text.data(), 1, text.size(), stdout) == text.size() && std::fflush(stdout) == 0) return true;
    // The client is gone, and the reader may wait for it forever.
    log::error("mcp", "the client closed the output");
    std::_Exit(1);
}

// The server runs inside the editor. This program only passes the lines on.
int run_attached(const mcp::WorkspaceConfig& config, const std::string& name) {
    auto connected = connect_locally(name);
    if (!connected) return fail(connected.error().text());
    LocalConnection& editor = **connected;
    // Relative folders mean something else in the editor.
    mcp::WorkspaceConfig absolute = config;
    for (auto* folders : {&absolute.roots, &absolute.assets}) {
        for (auto& folder : *folders) folder = std::filesystem::absolute(folder);
    }
    if (!editor.write(mcp::make_hello(absolute).dump() + "\n")) return fail("The editor closed the connection.");
    log::info("mcp", "attached to the editor");
    std::thread sender([&] {
        std::vector<char> buffer(1 << 16);
        for (long count; (count = read_some(buffer.data(), static_cast<unsigned>(buffer.size()))) > 0;) {
            if (!editor.write({buffer.data(), static_cast<std::size_t>(count)})) break;
        }
        editor.write({&mcp::end_of_input, 1});
    });
    std::vector<char> buffer(1 << 16);
    for (long count; (count = editor.read(buffer.data(), static_cast<unsigned>(buffer.size()))) > 0;) write_all({buffer.data(), static_cast<std::size_t>(count)});
    // The editor closed, or it answered everything after our client had closed.
    log::info("mcp", "the connection to the editor ended");
    std::_Exit(0); // the sender may wait for the client forever
}

} // namespace

int main(int argc, char** argv) {
    report_crashes_to_stderr();
    const std::vector<std::string> args = command_line_utf8(argc, argv);
    mcp::WorkspaceConfig config;
    bool headless = false, attach = false, verbose = false;
    std::string name = mcp::attach_name;
    for (std::size_t i = 1; i < args.size(); ++i) {
        const std::string& arg = args[i];
        const bool more = i + 1 < args.size();
        if (arg == "--headless") {
            headless = true;
        } else if (arg == "--attach") {
            attach = true;
        } else if (arg == "--attach-name" && more) { // for tests
            name = args[++i];
        } else if (arg == "--allow-launch") {
            config.allow_launch = true;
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
            auto profiles = read_profiles(path_from_utf8(args[++i]));
            if (!profiles) return fail(profiles.error().text());
            config.profiles = std::move(*profiles);
        } else {
            return fail(usage);
        }
    }
    if (headless == attach) return fail("Give either --headless or --attach.");
    log::set_level(verbose ? log::Level::debug : log::Level::info);
#if defined(_WIN32)
    _setmode(0, _O_BINARY);
    _setmode(1, _O_BINARY);
#else
    std::signal(SIGPIPE, SIG_IGN);
#endif
    if (attach) return run_attached(config, name);
    config.program_folder = executable_path().parent_path();
    auto workspace = mcp::Workspace::open(std::move(config));
    if (!workspace) return fail(workspace.error().text());
    log::info("mcp", std::string("spline-mcp ") + build_info().version + " is ready");

    mcp::Server server(**workspace);
    if (!mcp::serve(server, read_some, write_all)) return 1;
    return 0;
}
